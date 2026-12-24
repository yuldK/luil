#include "luil/net/http_body.h"

#include "luil/text/utf8_text.h"
#include "net/http_engine_rules.h"
#include "net/http_utf16_text.h"

#include <CoreFoundation/CoreFoundation.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

// macOS의 기본 charset 변환기다. utf-16은 손으로, 나머지는 CoreFoundation의 표(`CFStringCreateWithBytes`)가 옮긴다.
//  - 이름은 IANA 이름이라 CoreFoundation이 그대로 안다. 다만 서버가 흔히 쓰는 별칭 셋은 Windows의 변환 계약과
//    같은 문자 집합으로 돌린다: EUC-KR은 확장 한글(CP949), Shift-JIS는 CP932, Latin-1은 CP1252다 (Android와 같은
//    표를 본다 — net/http_engine_rules.h).
//  - CoreFoundation은 표에 없는 바이트에서 NULL을 돌려준다. 그때는 끊어 옮기며 그 바이트를 대체 문자로 바꾸고
//    그 사실을 `error`에 적는다. 앞 바이트를 기억해야 읽는 부호화는 끊을 수 없어 빈 글과 이유를 준다.
namespace luil::net {
    namespace {
        // 이름을 CoreFoundation의 부호화로 옮긴다. 모르는 이름은 `kCFStringEncodingInvalidId`다.
        [[nodiscard]] CFStringEncoding find_encoding(const std::u8string_view charset)
        {
            const std::u8string_view name { trimmed_charset(charset) };
            if (name.empty())
                return kCFStringEncodingInvalidId;
            // CoreFoundation의 `euc-kr`은 KS X 1001의 2350자만 읽어 확장 한글에서 실패한다. 서버가 euc-kr이라 적고
            // 보내는 바이트는 대개 CP949라 Windows(949)와 같은 표로 읽는다. 나머지 둘도 같은 이유다.
            switch (find_charset_family(name))
            {
            case charset_family::korean:
                return kCFStringEncodingDOSKorean;
            case charset_family::japanese:
                return kCFStringEncodingDOSJapanese;
            case charset_family::latin1:
                return kCFStringEncodingWindowsLatin1;
            case charset_family::other:
                break;
            }
            // IANA 이름은 인쇄 가능한 ASCII다. 그 밖의 바이트가 든 이름은 묻지 않는다.
            std::string ascii {};
            for (const char8_t byte : name)
            {
                if (byte < 0x21u || byte > 0x7Eu)
                    return kCFStringEncodingInvalidId;
                ascii.push_back(static_cast<char>(lower_ascii(byte)));
            }
            const CFStringRef label { CFStringCreateWithBytes(nullptr, reinterpret_cast<const UInt8*>(ascii.data()), static_cast<CFIndex>(ascii.size()), kCFStringEncodingASCII, false) };
            if (label == nullptr)
                return kCFStringEncodingInvalidId;
            const CFStringEncoding encoding { CFStringConvertIANACharSetNameToEncoding(label) };
            CFRelease(label);
            return encoding;
        }

        // 조각 하나를 CoreFoundation의 표로 옮긴다. 표에 없는 바이트나 짝 없는 surrogate가 있으면 빈 optional이다.
        [[nodiscard]] std::optional<std::u8string> decode_table(const std::span<const std::uint8_t> bytes, const CFStringEncoding encoding)
        {
            const CFStringRef text { CFStringCreateWithBytes(nullptr, bytes.data(), static_cast<CFIndex>(bytes.size()), encoding, false) };
            if (text == nullptr)
                return std::nullopt;
            // `CFStringGetCString`은 NUL에서 멈춘다. 길이를 재고 바이트로 꺼낸다.
            const CFRange range { 0, CFStringGetLength(text) };
            CFIndex needed { 0 };
            const CFIndex measured { CFStringGetBytes(text, range, kCFStringEncodingUTF8, 0, false, nullptr, 0, &needed) };
            std::u8string output(static_cast<std::size_t>(needed), u8'\0');
            const CFIndex converted { measured == range.length ? CFStringGetBytes(text, range, kCFStringEncodingUTF8, 0, false, reinterpret_cast<UInt8*>(output.data()), needed, nullptr) : 0 };
            CFRelease(text);
            // 짝 없는 surrogate는 UTF-8로 옮기지 못한다 (`lossByte`가 0이라 거기서 멈춘다).
            if (converted != range.length || text::utf8_is_valid(output) == false)
                return std::nullopt;
            return output;
        }

        // 아무 데서나 끊어 옮겨도 뜻이 같은 부호화인가. 앞 바이트를 기억하는 것(ISO-2022·UTF-7·HZ)과 여러 바이트
        // 단위(UTF-16·32)는 아니다. 별칭이 여럿이라 CoreFoundation이 말하는 IANA 이름으로 가른다.
        [[nodiscard]] bool can_resume_decoding(const CFStringEncoding encoding)
        {
            const CFStringRef label { CFStringConvertEncodingToIANACharSetName(encoding) };
            if (label == nullptr)
                return true;
            std::array<char, 64> buffer {};
            if (CFStringGetCString(label, buffer.data(), static_cast<CFIndex>(buffer.size()), kCFStringEncodingASCII) == false)
                return true;
            std::string name { buffer.data() };
            for (char& byte : name)
                byte = static_cast<char>(lower_ascii(static_cast<char8_t>(byte)));
            return name.starts_with("iso-2022") == false && name.starts_with("utf-") == false && name.starts_with("hz") == false;
        }

        // CoreFoundation의 표로 옮긴다. 표에 없는 바이트는 대체 문자로 바꾸고 `error`에 적는다.
        [[nodiscard]] std::u8string transcode_table(const std::span<const std::uint8_t> bytes, const CFStringEncoding encoding, const std::u8string_view charset, std::u8string& error)
        {
            if (bytes.size() > static_cast<std::size_t>(std::numeric_limits<CFIndex>::max()))
            {
                error = charset_error(u8"The body is too large to convert from ", charset, u8".");
                return {};
            }
            if (std::optional<std::u8string> whole { decode_table(bytes, encoding) }; whole.has_value())
                return std::move(*whole);
            if (can_resume_decoding(encoding) == false)
            {
                error = charset_error(u8"Failed to convert the body from ", charset, u8": an invalid byte sequence.");
                return {};
            }

            bool replaced { false };
            const auto decode_part = [encoding](const std::span<const std::uint8_t> part) {
                return decode_table(part, encoding);
            };
            std::u8string output { decode_replacing_invalid(bytes, decode_part, replaced) };
            if (replaced)
                error = lossy_charset_note(charset);
            return output;
        }
    }

    http_text_transcoder codepage_text_transcoder()
    {
        return [](const std::span<const std::uint8_t> bytes, const std::u8string_view charset, std::u8string& error) -> std::u8string {
            const utf16_order order { find_utf16_order(charset) };
            if (order != utf16_order::none)
                return bytes.empty() ? std::u8string {} : transcode_utf16(bytes, order, charset, error);
            const CFStringEncoding encoding { find_encoding(charset) };
            if (encoding == kCFStringEncodingInvalidId || CFStringIsEncodingAvailable(encoding) == false)
            {
                error = charset_error(u8"Unsupported charset: ", charset, u8".");
                return {};
            }
            if (bytes.empty())
                return {};
            return transcode_table(bytes, encoding, charset, error);
        };
    }
}

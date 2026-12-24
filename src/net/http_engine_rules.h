#pragma once

#include "luil/net/http_message.h"
#include "net/http_request_rules.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <string>
#include <string_view>
#include <system_error>

// 전송을 직접 모는 백엔드(Android·macOS·iOS)가 함께 쓰는 순수 규칙이다. OS 호출이 없어 어느 플랫폼에서나 시험한다
// (http_engine_rules_tests.cpp). WinHTTP 백엔드는 이 판정을 OS에 맡기므로 쓰지 않는다.
namespace luil::net {
    [[nodiscard]] inline char8_t lower_ascii(const char8_t byte) noexcept
    {
        return byte >= u8'A' && byte <= u8'Z' ? static_cast<char8_t>(byte - u8'A' + u8'a') : byte;
    }

    [[nodiscard]] inline bool same_ascii_ci(const std::u8string_view left, const std::u8string_view right) noexcept
    {
        if (left.size() != right.size())
            return false;
        for (std::size_t index { 0 }; index < left.size(); ++index)
            if (lower_ascii(left[index]) != lower_ascii(right[index]))
                return false;
        return true;
    }

    // 헤더에서 온 charset 이름의 앞뒤 공백과 탭을 뗀다.
    [[nodiscard]] inline std::u8string_view trimmed_charset(std::u8string_view charset) noexcept
    {
        while (charset.empty() == false && (charset.front() == u8' ' || charset.front() == u8'\t'))
            charset.remove_prefix(1);
        while (charset.empty() == false && (charset.back() == u8' ' || charset.back() == u8'\t'))
            charset.remove_suffix(1);
        return charset;
    }

    // 이름이 말하는 표보다 넓은 표로 읽는 charset 묶음이다.
    enum class charset_family
    {
        // 묶음에 없다. 이름 그대로 플랫폼의 표에 맡긴다.
        other,
        // EUC-KR은 확장 한글까지 읽는다 (CP949).
        korean,
        // Shift_JIS는 CP932다.
        japanese,
        // ISO-8859-1이라 적고 windows-1252를 보내는 서버가 흔하다 (0x80~0x9F에 따옴표가 든다).
        latin1,
    };

    struct charset_alias
    {
        std::u8string_view name {};
        charset_family family { charset_family::other };
    };

    // Android와 macOS·iOS의 변환기가 함께 보는 별칭표다. Windows의 표(net/winhttp/http_text_transcode.cpp)와 같은 문자
    // 집합으로 읽어야 한다 (http_text_transcode_tests.cpp가 견준다). `latin-1`은 Windows 표에 없는 이름이다.
    inline constexpr std::array<charset_alias, 24> charset_aliases {
        charset_alias { u8"euc-kr", charset_family::korean },
        charset_alias { u8"ks_c_5601-1987", charset_family::korean },
        charset_alias { u8"ks_c_5601-1989", charset_family::korean },
        charset_alias { u8"ksc5601", charset_family::korean },
        charset_alias { u8"ksc_5601", charset_family::korean },
        charset_alias { u8"korean", charset_family::korean },
        charset_alias { u8"cp949", charset_family::korean },
        charset_alias { u8"windows-949", charset_family::korean },
        charset_alias { u8"uhc", charset_family::korean },
        charset_alias { u8"shift_jis", charset_family::japanese },
        charset_alias { u8"shift-jis", charset_family::japanese },
        charset_alias { u8"sjis", charset_family::japanese },
        charset_alias { u8"x-sjis", charset_family::japanese },
        charset_alias { u8"ms_kanji", charset_family::japanese },
        charset_alias { u8"cp932", charset_family::japanese },
        charset_alias { u8"windows-31j", charset_family::japanese },
        charset_alias { u8"iso-8859-1", charset_family::latin1 },
        charset_alias { u8"iso8859-1", charset_family::latin1 },
        charset_alias { u8"iso_8859-1", charset_family::latin1 },
        charset_alias { u8"latin1", charset_family::latin1 },
        charset_alias { u8"latin-1", charset_family::latin1 },
        charset_alias { u8"l1", charset_family::latin1 },
        charset_alias { u8"cp819", charset_family::latin1 },
        charset_alias { u8"csisolatin1", charset_family::latin1 },
    };

    [[nodiscard]] inline charset_family find_charset_family(const std::u8string_view charset) noexcept
    {
        const std::u8string_view name { trimmed_charset(charset) };
        for (const charset_alias& entry : charset_aliases)
            if (same_ascii_ci(name, entry.name))
                return entry.family;
        return charset_family::other;
    }

    // 깨진 바이트를 대체 문자로 바꿔 옮긴 글과 함께 남기는 말이다 (Windows 변환기와 같은 글이다).
    //  - 헤더는 밖에서 오는 값이라 ASCII만 옮기고 나머지는 `?`다.
    [[nodiscard]] inline std::u8string lossy_charset_note(const std::u8string_view charset)
    {
        std::u8string message { u8"Some bytes are not valid " };
        for (const char8_t byte : charset)
            message.push_back(byte >= 0x20u && byte < 0x7Fu ? byte : u8'?');
        message += u8"; they were replaced.";
        return message;
    }

    [[nodiscard]] inline bool is_scheme_character(const char8_t byte) noexcept
    {
        return (byte >= u8'a' && byte <= u8'z') || (byte >= u8'A' && byte <= u8'Z') || (byte >= u8'0' && byte <= u8'9') || byte == u8'+' || byte == u8'-' || byte == u8'.';
    }

    // URL의 출처다 (scheme·host·port). 재지정이 다른 출처로 가는지 견주는 데 쓴다.
    struct url_origin
    {
        bool valid { false };
        bool secure { false };
        std::u8string host {};
        unsigned int port { 0 };
    };

    // 절대 http·https URL을 출처까지만 가른다. 경로와 질의는 플랫폼의 URL 해석기가 읽는다.
    //
    // 선을 건드리기 **전**에 거절할 것을 가르는 자리다 (`send`가 동기 실패로 답한다). 여기서 통과한 것을
    // 플랫폼이 거절하면 답으로 온다.
    //  - **authority의 역슬래시는 거절한다.** 접속을 정하는 해석기가 `\`에서 호스트를 끝내면
    //    `https://other\@host/`의 호스트가 여기서는 `host`, 선에서는 `other`가 되어, 같은 출처로 판정한 앱의
    //    비밀 헤더가 `other`로 나간다. 두 해석이 갈릴 수 있는 글은 받지 않는다.
    [[nodiscard]] inline url_origin parse_origin(const std::u8string_view url, http_error& failure)
    {
        url_origin origin {};
        const std::size_t scheme_end { url.find(u8':') };
        const bool has_scheme { scheme_end != std::u8string_view::npos && scheme_end > 0 && std::all_of(url.begin(), url.begin() + static_cast<std::ptrdiff_t>(scheme_end), is_scheme_character) };
        if (has_scheme == false)
        {
            failure = make_http_error(http_error_kind::invalid_url, u8"The URL is not an absolute http or https URL.");
            return origin;
        }

        const std::u8string_view scheme { url.substr(0, scheme_end) };
        if (same_ascii_ci(scheme, u8"https"))
            origin.secure = true;
        else if (same_ascii_ci(scheme, u8"http") == false)
        {
            failure = make_http_error(http_error_kind::unsupported_scheme, u8"Only http and https URLs are supported.");
            return origin;
        }

        const std::u8string_view rest { url.substr(scheme_end + 1u) };
        if (rest.starts_with(u8"//") == false)
        {
            failure = make_http_error(http_error_kind::invalid_url, u8"The URL has no authority.");
            return origin;
        }
        for (const char8_t byte : url)
        {
            if (byte <= 0x20u || byte == 0x7Fu)
            {
                failure = make_http_error(http_error_kind::invalid_url, u8"The URL contains a space or a control character.");
                return origin;
            }
        }

        std::u8string_view authority { rest.substr(2) };
        authority = authority.substr(0, authority.find_first_of(u8"/?#"));
        if (authority.find(u8'\\') != std::u8string_view::npos)
        {
            failure = make_http_error(http_error_kind::invalid_url, u8"The URL authority contains a backslash.");
            return origin;
        }
        if (const std::size_t at { authority.rfind(u8'@') }; at != std::u8string_view::npos)
            authority.remove_prefix(at + 1u);

        std::u8string_view host { authority };
        std::u8string_view port_text {};
        if (host.starts_with(u8'['))
        {
            const std::size_t close { host.find(u8']') };
            if (close == std::u8string_view::npos)
            {
                failure = make_http_error(http_error_kind::invalid_url, u8"The URL host is not valid.");
                return origin;
            }
            if (close + 1u < host.size())
            {
                if (host[close + 1u] != u8':')
                {
                    failure = make_http_error(http_error_kind::invalid_url, u8"The URL host is not valid.");
                    return origin;
                }
                port_text = host.substr(close + 2u);
            }
            host = host.substr(0, close + 1u);
        }
        else if (const std::size_t colon { host.rfind(u8':') }; colon != std::u8string_view::npos)
        {
            port_text = host.substr(colon + 1u);
            host = host.substr(0, colon);
        }
        if (host.empty())
        {
            failure = make_http_error(http_error_kind::invalid_url, u8"The URL has no host.");
            return origin;
        }

        origin.port = origin.secure ? 443u : 80u;
        if (port_text.empty() == false)
        {
            unsigned int port { 0 };
            const auto* const first { reinterpret_cast<const char*>(port_text.data()) };
            const auto [end, error] { std::from_chars(first, first + port_text.size(), port) };
            if (error != std::errc {} || end != first + port_text.size() || port == 0 || port > 65535u)
            {
                failure = make_http_error(http_error_kind::invalid_url, u8"The URL port is not valid.");
                return origin;
            }
            origin.port = port;
        }
        origin.host = host;
        origin.valid = true;
        return origin;
    }

    [[nodiscard]] inline bool same_origin(const url_origin& left, const url_origin& right) noexcept
    {
        return left.valid && right.valid && left.secure == right.secure && left.port == right.port && same_ascii_ci(left.host, right.host);
    }
}

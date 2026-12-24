#pragma once

#include "luil/text/utf8_text.h"
#include "net/http_engine_rules.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>

// 플랫폼의 변환기에 맡기지 않고 손으로 옮기는 UTF-16이다. Android와 macOS·iOS의 기본 변환기가 함께 쓰고, OS 호출이
// 없어 어느 플랫폼에서나 시험한다 (http_engine_rules_tests.cpp).
//  - Windows의 변환기(net/winhttp/http_text_transcode.cpp)는 실패에 Win32 코드를 적으므로 제 변환을 둔다. 읽는
//    이름과 옮긴 글, 거절하는 바이트는 같아야 한다 (http_text_transcode_tests.cpp가 견준다).
namespace luil::net {
    enum class utf16_order
    {
        none,
        little,
        big,
    };

    struct utf16_name
    {
        std::u8string_view name {};
        utf16_order order { utf16_order::none };
    };

    // Windows 백엔드의 표와 같은 이름이다. 바이트 차례를 말하지 않은 이름은 little endian으로 받는다.
    inline constexpr std::array<utf16_name, 6> utf16_names {
        utf16_name { u8"utf-16", utf16_order::little },
        utf16_name { u8"utf-16le", utf16_order::little },
        utf16_name { u8"ucs-2", utf16_order::little },
        utf16_name { u8"unicode", utf16_order::little },
        utf16_name { u8"utf-16be", utf16_order::big },
        utf16_name { u8"unicodefffe", utf16_order::big },
    };

    [[nodiscard]] inline utf16_order find_utf16_order(const std::u8string_view charset) noexcept
    {
        const std::u8string_view name { trimmed_charset(charset) };
        for (const utf16_name& entry : utf16_names)
            if (same_ascii_ci(name, entry.name))
                return entry.order;
        return utf16_order::none;
    }

    // 변환하지 못한 까닭에 charset 이름을 끼운 오류 글이다.
    [[nodiscard]] inline std::u8string charset_error(const std::u8string_view prefix, const std::u8string_view charset, const std::u8string_view suffix)
    {
        std::u8string message { prefix };
        append_charset(message, charset);
        message += suffix;
        return message;
    }

    // utf-16 바이트를 손으로 모은다. 규칙은 Windows 백엔드와 같다.
    //  - 길이가 홀수면 거절한다. 마지막 반쪽을 버리면 잘린 것이 온전한 답으로 보인다.
    //  - BOM이 이름을 이기고, 글에서는 떼어 낸다.
    //  - 짝 없는 surrogate는 거절한다 (Windows의 엄격한 변환과 같다).
    //  - 거절하면 빈 글이고 `error`가 찬다. 옮겼으면 `error`를 건드리지 않는다.
    [[nodiscard]] inline std::u8string transcode_utf16(const std::span<const std::uint8_t> bytes, utf16_order order, const std::u8string_view charset, std::u8string& error)
    {
        if (bytes.size() % 2u != 0u)
        {
            error = charset_error(u8"The body has an odd byte count for ", charset, u8".");
            return {};
        }

        std::size_t index { 0 };
        if (bytes.size() >= 2u && bytes[0] == 0xFFu && bytes[1] == 0xFEu)
        {
            order = utf16_order::little;
            index = 2u;
        }
        else if (bytes.size() >= 2u && bytes[0] == 0xFEu && bytes[1] == 0xFFu)
        {
            order = utf16_order::big;
            index = 2u;
        }

        const auto unit_at = [&bytes, order](const std::size_t at) noexcept {
            const auto first { static_cast<char16_t>(bytes[at]) };
            const auto second { static_cast<char16_t>(bytes[at + 1u]) };
            return order == utf16_order::big ? static_cast<char16_t>((first << 8u) | second) : static_cast<char16_t>((second << 8u) | first);
        };

        std::u8string text {};
        text.reserve(bytes.size());
        while (index < bytes.size())
        {
            const char16_t unit { unit_at(index) };
            index += 2u;
            char32_t codepoint { unit };
            if (unit >= 0xD800u && unit <= 0xDBFFu)
            {
                const char16_t trail { index < bytes.size() ? unit_at(index) : char16_t { 0 } };
                if (trail < 0xDC00u || trail > 0xDFFFu)
                {
                    error = charset_error(u8"Failed to convert the body from ", charset, u8": an unpaired surrogate.");
                    return {};
                }
                index += 2u;
                codepoint = 0x10000u + ((static_cast<char32_t>(unit) - 0xD800u) << 10u) + (static_cast<char32_t>(trail) - 0xDC00u);
            }
            else if (unit >= 0xDC00u && unit <= 0xDFFFu)
            {
                error = charset_error(u8"Failed to convert the body from ", charset, u8": an unpaired surrogate.");
                return {};
            }
            text += text::utf8_encode(codepoint);
        }
        return text;
    }
}

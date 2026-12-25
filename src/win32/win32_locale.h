#pragma once

#include "win32/utf8.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace luil::win32 {
    // OS가 준 값을 바꾸는 순수 함수다. test가 PC의 지역 설정과 무관하게 친다 (docs/i18n-adoption-design.md).

    // `LOCALE_IFIRSTDAYOFWEEK`의 값을 요일로 바꾼다. 0이 월요일, 6이 일요일이다. 그 밖의 값은 빈 값이다.
    [[nodiscard]] inline std::optional<std::chrono::weekday> weekday_from_locale_first_day(const std::uint32_t value) noexcept
    {
        if (value > 6u)
            return std::nullopt;
        // `weekday`의 생성자는 0을 일요일로 읽는다.
        return std::chrono::weekday { (value + 1u) % 7u };
    }

    // `GetUserPreferredUILanguages`의 목록(이름마다 NUL, 끝에 NUL 하나 더)을 태그로 나눈다. 앞이 먼저다.
    //  - 빈 이름에서 멈춘다. UTF-8로 바꾸지 못한 이름은 건너뛴다.
    [[nodiscard]] inline std::vector<std::u8string> language_tags_from_multi_string(const std::wstring_view list)
    {
        std::vector<std::u8string> tags {};
        std::size_t begin { 0 };
        while (begin < list.size())
        {
            const std::size_t end { list.find(L'\0', begin) };
            const std::wstring_view name { end == std::wstring_view::npos ? list.substr(begin) : list.substr(begin, end - begin) };
            if (name.empty())
                break;
            if (auto converted { utf16_to_utf8(name).value }; converted.has_value())
                tags.push_back(std::move(*converted));
            if (end == std::wstring_view::npos)
                break;
            begin = end + 1u;
        }
        return tags;
    }

    // 대체 글꼴을 고를 언어다 (`ko-KR` 꼴). 표시 언어의 첫 태그라 한자처럼 언어마다 자형이 갈리는 글자가 화면의 언어를 따른다.
    //  - 지역 서식의 이름은 표시 언어와 다를 수 있어 표시 언어가 없을 때만 쓴다. 둘 다 없으면 빈 글이다.
    [[nodiscard]] inline std::string fallback_font_language(const std::span<const std::u8string> display_languages, const std::wstring_view regional_format)
    {
        if (display_languages.empty() == false)
            return std::string { display_languages.front().begin(), display_languages.front().end() };
        // 로케일 이름은 ASCII다. 좁히는 것으로 충분하다.
        std::string language {};
        language.reserve(regional_format.size());
        for (const wchar_t unit : regional_format)
            language.push_back(static_cast<char>(unit));
        return language;
    }
}

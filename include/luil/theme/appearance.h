#pragma once

#include "luil/generated/accent_defaults.h"

#include <optional>
#include <string>
#include <string_view>

namespace luil {
    // 화면 테마 선호다.
    // `system`은 OS 설정을 따르며, 실제 팔레트 선택은 표시 계층이 고대비 여부와 함께 해석한다.
    enum class theme_preference
    {
        system,
        light,
        dark,
    };

    // 앱 단위 외양 설정이다.
    // 외양은 사용자·기기 단위 값이라 이것이 기준 계층이고,
    // 더 좁은 범위는 `appearance_overrides`로만 덮어쓴다.
    struct appearance_settings
    {
        theme_preference theme { theme_preference::system };
        // 키 컬러 id다.
        // 스타일의 강조색 목록(`accents_of`)에 없으면 표시 계층이 그 테마의 기본색으로 물러서고 저장된 값은 그대로 둔다.
        //  - 빈 id도 테마의 기본색이다. 테마마다 다른 대표색을 따르려는 앱은 비워 둔다.
        std::u8string accent_id { default_accent_id };

        [[nodiscard]] bool operator==(const appearance_settings&) const noexcept = default;
    };

    // 좁은 범위가 덮어쓴 외양만 담는다.
    // 값이 없는 항목은 앱 설정을 따르며, 직렬화할 때도 정의된 키만 남는다.
    struct appearance_overrides
    {
        std::optional<theme_preference> theme {};
        // 빈 문자열은 정의로 보지 않는다.
        //  - 고를 수 있는 색은 항상 id가 있다.
        std::optional<std::u8string> accent_id {};

        [[nodiscard]] bool operator==(const appearance_overrides&) const noexcept = default;
        // 모든 항목이 "앱 설정 따름"이다.
        // 저장 측이 외양 항목을 통째로 생략할지 정하는 판정이다.
        [[nodiscard]] bool empty() const noexcept;
    };

    // 앱 단위 외양 위에 override를 얹은 유효 값이다.
    // 표시 계층은 이 결과만 본다.
    [[nodiscard]] appearance_settings apply_overrides(const appearance_settings& base, const appearance_overrides& overrides);

    // UI와 코드 본문에 쓸 글꼴 가족 이름이다.
    // 비어 있으면 내장 글꼴이고, 설치되지 않은 이름도 표시만 내장 글꼴로 되돌아간다.
    //  - 설정 값은 그대로 둔다.
    //  - 다른 PC로 옮겼다 돌아올 수 있다.
    struct font_settings
    {
        // 창의 모든 글자다.
        std::u8string ui_family {};
        // 고정폭이 필요한 본문이다.
        // 열이 맞아야 읽히는 곳이라 따로 고른다.
        std::u8string code_family {};

        [[nodiscard]] bool operator==(const font_settings&) const noexcept = default;
    };

    // 좁은 범위가 덮어쓴 글꼴만 담는다.
    // 테마·키 컬러와 같은 계층이며, 값이 없는 항목은 앱 설정을 따른다.
    // **빈 문자열도 정의다**.
    //  - "여기서는 내장 글꼴을 쓴다"는 뜻이라 앱 설정을 따르는 것과 구별해야 한다.
    struct font_overrides
    {
        std::optional<std::u8string> ui_family {};
        std::optional<std::u8string> code_family {};

        [[nodiscard]] bool operator==(const font_overrides&) const noexcept = default;
        // 모든 항목이 "앱 설정 따름"이다.
        // 저장 측이 글꼴 항목을 통째로 생략할지 정하는 판정이다.
        [[nodiscard]] bool empty() const noexcept;
    };

    [[nodiscard]] font_settings apply_overrides(const font_settings& base, const font_overrides& overrides);

    // JSON에 적는 이름이다 (`"system"`·`"light"`·`"dark"`).
    [[nodiscard]] std::u8string_view theme_preference_name(theme_preference preference) noexcept;
    // 이름을 선호로 되돌린다.
    // 모르는 이름이면 false이고 대상은 건드리지 않는다.
    [[nodiscard]] bool parse_theme_preference(std::u8string_view name, theme_preference& target) noexcept;
}

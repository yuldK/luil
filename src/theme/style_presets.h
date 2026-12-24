#pragma once

#include "luil/theme/ui_theme.h"

#include <string_view>

namespace luil {
    // 내장 스타일의 파일(LUIL_STYLE)이 적은 강조색 목록이다. 적지 않았으면 카탈로그를 따르는 목록이다.
    [[nodiscard]] accent_list default_style_accents();

    // 프리셋 파일이 이름 붙인 강조색의 이름을 라이브러리 언어로 고른 것이다 (`accent_label`의 뒷단). 그런 항목이 없으면 빈 글이다.
    //  - id와 `ko` 이름이 모두 같은 항목만 찾는다. 앱이 같은 id에 자기 이름을 붙인 항목은 앱의 글이 그대로 선다.
    //  - 상수 표를 읽을 뿐이라 잠금이나 할당이 없다.
    [[nodiscard]] std::u8string_view preset_accent_label(const accent_definition& accent) noexcept;
}

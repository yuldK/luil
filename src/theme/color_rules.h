#pragma once

#include "luil/theme/ui_style.h"

namespace luil {
    // 강조색의 글자 역할을 색 규칙에 맞춘 값이다 (docs/theme-preset-design.md의 "어긴 색은 보정한다").
    //  - 옮기는 것은 `soft`와 `emphasis_foreground`의 밝기뿐이다. 이미 지킨 색은 바이트까지 그대로다.
    //  - `scheme`의 중립 색과 tone에 대고 잰다. 목록은 보지 않는다.
    [[nodiscard]] accent_definition correct_accent(const ui_color_scheme& scheme, accent_definition accent) noexcept;

    // 색 테마가 든 목록의 항목을 모두 보정한다. 카탈로그를 따르는 목록은 그대로 둔다. 카탈로그의 색을 고치면 그 목록이
    // 카탈로그를 따른다는 뜻이 사라진다.
    void correct_accents(ui_color_scheme& scheme);

    // 이 목록에서 id가 뜻하는 강조색이다 (`accent_for`의 몸통). 물러서는 차례는 테마의 기본색, 라이브러리 기본색이다.
    [[nodiscard]] accent_definition resolve_accent(const accent_list& accents, std::u8string_view id) noexcept;
}

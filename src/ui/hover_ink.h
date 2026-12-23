#pragma once

#include "luil/theme/ui_theme.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_interaction.h"

namespace luil {
    // 포인터의 hover·눌림 채움이 깔리는가다. `draw_hover_fill`이 그리는 조건과 같다.
    [[nodiscard]] inline bool hover_fill_shown(const interaction_snapshot& interaction, const ui_element_id& id, const bool enabled) noexcept
    {
        return enabled && (interaction.pressed == id || interaction.hovered == id);
    }

    // hover·눌림·키보드 강조의 채움(`button_hover_background`·`button_pressed_background`) 위에 서는 글·글리프·선의 색이다.
    // `filled`는 그 채움이 깔렸는가이고 `rest`는 채움이 없을 때의 색이다. 고대비의 채움은 highlight라 짝인
    // `button_hover_foreground`만 읽힌다. 바탕만 바꾸고 글을 두면 글이 바탕에 묻힌다.
    //  - 본문 글자(`primary_foreground`)는 테마를 묻지 않고 짝 역할을 따른다.
    //  - 보조 글자·선·강조 표시는 고대비에서만 짝 색이 된다. 그 밖의 테마는 옅은 알파 채움이라 쉼의 색이 그대로 읽힌다.
    [[nodiscard]] inline ui_color ink_over_hover_fill(const draw_context& context, const bool filled, const ui_color rest) noexcept
    {
        if (filled && (context.theme == color_theme::high_contrast || rest == context.palette.primary_foreground))
            return context.palette.button_hover_foreground;
        return rest;
    }
}

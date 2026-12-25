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

    // 놓을 자리 채움(`drop_target_background`) 위에서도 짝 색으로 그리는가다. 고대비에서는 이 채움도 온전한 highlight다.
    // 그 밖의 테마는 강조색의 옅은 알파라 본문 글자까지 쉼의 색 그대로 둔다. `ink_over_hover_fill`의 `filled`에는
    // 채움이 섰는지가 아니라 이 답을 넣는다.
    [[nodiscard]] inline bool drop_fill_takes_pair(const draw_context& context, const bool drop_here) noexcept
    {
        return drop_here && context.theme == color_theme::high_contrast;
    }

    // 고대비의 채움이 깔린 행이 삼각형에게 줄 팔레트다. 삼각형은 끄는 동안 행의 채움을 보지 않고 쉼의 두 글자색으로 그린다.
    [[nodiscard]] inline ui_color_palette paired_glyph_palette(const ui_color_palette& palette) noexcept
    {
        ui_color_palette paired { palette };
        paired.primary_foreground = palette.button_hover_foreground;
        paired.secondary_foreground = palette.button_hover_foreground;
        return paired;
    }

    // 고대비의 highlight 채움 위에 선 표 행의 부품(삼각형, 체크 상자)에게 줄 팔레트다. 부품은 행의 채움을 보지 못하고
    // 쉼의 색으로 그린다. 글리프, 상자의 테, 채운 상자는 짝 글자색이 되고 채운 상자 위의 체크는 채움 바탕색으로 판다.
    [[nodiscard]] inline ui_color_palette paired_part_palette(const ui_color_palette& palette) noexcept
    {
        ui_color_palette paired { paired_glyph_palette(palette) };
        paired.control_border = palette.button_hover_foreground;
        paired.accent = palette.button_hover_foreground;
        paired.accent_foreground = palette.button_hover_background;
        return paired;
    }
}

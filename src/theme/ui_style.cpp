#include "luil/theme/ui_style.h"

#include "luil/generated/ui_style.h"

namespace luil {
    const neutral_color_palette& ui_style::neutral_for(const color_theme theme) const noexcept
    {
        return theme == color_theme::light ? light : dark;
    }

    ui_style compose_style(const ui_color_scheme& colors, const ui_shape_style& shape)
    {
        return {
            .dark = colors.dark,
            .light = colors.light,
            .tones = colors.tones,
            .metrics = shape.metrics,
            .tab_bar = shape.tab_bar,
            .popup = shape.popup,
            .text = shape.text,
            .accents = colors.accents,
        };
    }

    ui_color_scheme color_scheme_of(const ui_style& style)
    {
        return {
            .dark = style.dark,
            .light = style.light,
            .tones = style.tones,
            .accents = style.accents,
        };
    }

    ui_shape_style shape_style_of(const ui_style& style)
    {
        return {
            .metrics = style.metrics,
            .tab_bar = style.tab_bar,
            .popup = style.popup,
            .text = style.text,
        };
    }

    ui_color palette_color(const ui_color_palette& palette, const palette_role role) noexcept
    {
        switch (role)
        {
        case palette_role::window_background:
            return palette.window_background;
        case palette_role::surface_background:
            return palette.surface_background;
        case palette_role::input_background:
            return palette.input_background;
        case palette_role::tooltip_background:
            return palette.tooltip_background;
        case palette_role::notice_background:
            return palette.notice_background;
        case palette_role::caption_background:
            return palette.caption.background;
        case palette_role::button_hover_background:
            return palette.button_hover_background;
        case palette_role::accent_soft:
            return palette.accent_soft;
        }
        return palette.window_background;
    }

    const ui_style& default_ui_style() noexcept
    {
        return generated::default_style;
    }

    ui_color_palette color_palette_for(const ui_style& style, const color_theme theme, const accent_definition& accent) noexcept
    {
        // 고대비는 접근성 설정이라 앱의 스타일보다 세다.
        // 실제 시스템 색을 아는 platform은 `high_contrast_palette_for`를 직접 부른다.
        if (theme == color_theme::high_contrast)
            return high_contrast_palette_for(high_contrast_colors {});
        return compose_palette(style.neutral_for(theme), accent.for_theme(theme), style.tones);
    }
}

#include "luil/theme/ui_style.h"

#include "host/frame_state.h"
#include "luil/theme/ui_theme.h"
#include "luil/ui/check_element.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>

namespace {
    [[nodiscard]] std::uint32_t alpha_of(const luil::ui_color color) noexcept
    {
        return color >> 24U;
    }

    // 내장값과 확실히 다른 값으로 세운 스타일이다.
    // 바탕·글자·tone·치수를 한 벌 바꿔, 어느 하나라도 새지 않는지 팔레트에서 본다.
    [[nodiscard]] luil::ui_style custom_style()
    {
        luil::ui_style style { luil::default_ui_style() };
        style.dark.window_background = luil::make_ui_color(26, 27, 38);
        style.dark.surface_background = luil::make_ui_color(36, 40, 59);
        style.dark.primary_foreground = luil::make_ui_color(192, 202, 245);
        style.dark.caption.background = luil::make_ui_color(22, 22, 30);
        style.light.window_background = luil::make_ui_color(250, 250, 255);
        style.light.error_accent = luil::make_ui_color(200, 0, 0);
        style.dark.syntax_string = luil::make_ui_color(9, 99, 199);
        style.light.syntax_function = luil::make_ui_color(120, 30, 10);
        style.tones.row_selection = 0.5f;
        style.tones.pressed = 0.9f;
        style.metrics.body_font_size = 14.0f;
        style.metrics.control_corner_radius = 0.0f;
        return style;
    }

    // 모든 역할이 서로 다른 색인 중립 팔레트다. 팔레트는 색만 담으므로 역할이 늘어도 저절로 채워진다.
    [[nodiscard]] luil::neutral_color_palette filled_palette(const luil::ui_color first) noexcept
    {
        std::array<luil::ui_color, sizeof(luil::neutral_color_palette) / sizeof(luil::ui_color)> colors {};
        for (std::size_t index { 0 }; index < colors.size(); ++index)
            colors[index] = first + static_cast<luil::ui_color>(index);
        return std::bit_cast<luil::neutral_color_palette>(colors);
    }

    [[nodiscard]] luil::accent_tones filled_tones() noexcept
    {
        std::array<float, sizeof(luil::accent_tones) / sizeof(float)> tones {};
        for (std::size_t index { 0 }; index < tones.size(); ++index)
            tones[index] = static_cast<float>(index + 1) / 64.0f;
        return std::bit_cast<luil::accent_tones>(tones);
    }

    // 아래의 구조적 바인딩은 칸 수를 고정한다. 형에 칸이 늘면 컴파일이 멈추므로, 채우지 않은 새 칸이 양쪽에서
    // 똑같이 기본값이라 왕복 시험이 그냥 지나가는 일이 없다.
    [[nodiscard]] luil::ui_metrics filled_metrics()
    {
        luil::ui_metrics metrics {};
        auto& [body_font_size, small_font_size, control_corner_radius, row_corner_radius, font_weights, controls] { metrics };
        body_font_size = 17.0f;
        small_font_size = 15.0f;
        control_corner_radius = 7.0f;
        row_corner_radius = 9.0f;

        auto& [body_text, small_text, button_text, selected_tab, selected_choice, title] { font_weights };
        body_text = luil::font_weight::medium;
        small_text = luil::font_weight::light;
        button_text = luil::font_weight::semibold;
        selected_tab = luil::font_weight::bold;
        selected_choice = luil::font_weight::extra_bold;
        title = luil::font_weight::black;

        auto& [control_height, choice_height, row_height, header_height, menu_item_height, slider_row_height
            , check_size, switch_width, switch_height, knob_size, input_clear_size, input_spin_width
            , tab_close_size, expander_width, accent_swatch_size, accent_swatch_gap, min_hit_size] { controls };
        control_height = 61.0f;
        choice_height = 62.0f;
        row_height = 63.0f;
        header_height = 64.0f;
        menu_item_height = 65.0f;
        slider_row_height = 66.0f;
        check_size = 67.0f;
        switch_width = 68.0f;
        switch_height = 69.0f;
        knob_size = 70.0f;
        input_clear_size = 71.0f;
        input_spin_width = 72.0f;
        tab_close_size = 73.0f;
        expander_width = 74.0f;
        accent_swatch_size = 75.0f;
        accent_swatch_gap = 76.0f;
        min_hit_size = 77.0f;
        return metrics;
    }

    // 모든 칸이 기본값이 아닌 스타일이다.
    [[nodiscard]] luil::ui_style filled_style()
    {
        luil::ui_style style {};
        auto& [dark, light, tones, metrics, tab_bar, popup, text, slider, progress, choice_group, accents] { style };
        dark = filled_palette(0xFF102030u);
        light = filled_palette(0xFFA0B0C0u);
        tones = filled_tones();
        metrics = filled_metrics();

        auto& [variant, close_visibility, indicator_placement, bar_background, selected_background] { tab_bar };
        variant = luil::tab_bar_variant::flat;
        close_visibility = luil::tab_close_visibility::selected_or_hovered;
        indicator_placement = luil::tab_indicator_placement::close_slot;
        bar_background = luil::palette_role::notice_background;
        selected_background = luil::palette_role::accent_soft;

        auto& [corner] { popup };
        corner = luil::popup_corner::square;

        auto& [line_break, wrap_policy] { text };
        line_break = luil::single_line_break::paragraphs;
        wrap_policy = luil::line_break_policy::unicode;

        auto& [slider_outline] { slider };
        slider_outline = luil::track_outline::none;
        auto& [progress_outline] { progress };
        progress_outline = luil::track_outline::none;
        auto& [choice_outline, selected_edge] { choice_group };
        choice_outline = luil::track_outline::none;
        selected_edge = luil::segment_edge::accent;

        accents = luil::make_accent_list({ .default_id = u8"brand", .remove = { u8"blue" }, .items = { luil::accent_key { u8"brand", u8"브랜드", luil::make_ui_color(200, 69, 44) } } });
        return style;
    }
}

TEST_CASE("The built-in style is the generated one and carries the documented defaults", "[theme][style]")
{
    const luil::ui_style& style { luil::default_ui_style() };
    // 중립 색은 JSON(assets/style.json)에서 온다 — 전에 코드에 박혀 있던 값 그대로다.
    REQUIRE(style.dark.window_background == luil::make_ui_color(30, 30, 30));
    REQUIRE(style.dark.surface_background == luil::make_ui_color(45, 45, 48));
    REQUIRE(style.dark.primary_foreground == luil::make_ui_color(255, 255, 255));
    REQUIRE(style.dark.caption.close_button_hover_background == luil::make_ui_color(196, 43, 28));
    REQUIRE(style.light.window_background == luil::make_ui_color(248, 248, 248));
    REQUIRE(style.light.primary_foreground == luil::make_ui_color(31, 31, 31));
    REQUIRE(style.light.caption.background == luil::make_ui_color(240, 240, 240));
    // 새 중립 역할은 전경색의 알파 변형이다 (전에 element가 발명하던 0.55·0.25).
    REQUIRE(style.dark.control_border == luil::with_alpha(style.dark.primary_foreground, 0.55f));
    REQUIRE(style.dark.group_border == luil::with_alpha(style.dark.primary_foreground, 0.25f));
    REQUIRE(style.light.control_border == luil::with_alpha(style.light.primary_foreground, 0.55f));
    REQUIRE(style.light.group_border == luil::with_alpha(style.light.primary_foreground, 0.25f));
    // JSON의 tone·치수는 struct의 기본값과 같다 — 둘이 갈리면 "채우지 않은 context"와
    // "내장 스타일"이 다른 그림을 낸다.
    REQUIRE(style.tones == luil::accent_tones {});
    REQUIRE(style.metrics == luil::ui_metrics {});
    REQUIRE(luil::ui_metrics {}.body_font_size == 12.0f);
    REQUIRE(luil::ui_metrics {}.small_font_size == 11.0f);
    REQUIRE(luil::ui_metrics {}.control_corner_radius == 3.0f);
    REQUIRE(luil::ui_metrics {}.row_corner_radius == 4.0f);
    // 컴포넌트 굵기는 처음부터의 그림이다. 고른 선택지만 굵다 — 전에는 덧칠로 굵혔다.
    REQUIRE(luil::ui_font_weights {}.body_text == luil::font_weight::regular);
    REQUIRE(luil::ui_font_weights {}.small_text == luil::font_weight::regular);
    REQUIRE(luil::ui_font_weights {}.button_text == luil::font_weight::regular);
    REQUIRE(luil::ui_font_weights {}.selected_tab == luil::font_weight::regular);
    REQUIRE(luil::ui_font_weights {}.selected_choice == luil::font_weight::semibold);
    REQUIRE(luil::ui_font_weights {}.title == luil::font_weight::regular);
    // 컴포넌트 스타일도 struct의 기본값(처음부터의 모양)과 같다.
    REQUIRE(style.tab_bar == luil::tab_bar_style {});
    REQUIRE(luil::tab_bar_style {}.variant == luil::tab_bar_variant::underline);
    REQUIRE(luil::tab_bar_style {}.close_visibility == luil::tab_close_visibility::always);
    // popup은 OS 기본 모서리다 — 지원하는 OS는 새 모양, 아니면 처음부터의 모양이다.
    REQUIRE(style.popup == luil::popup_style {});
    REQUIRE(luil::popup_style {}.corner == luil::popup_corner::system);
    // 한 줄 도우미는 줄바꿈을 공백 하나로 그린다 — shaping 구성과 끈 구성이 같은 그림이다.
    REQUIRE(style.text == luil::text_style {});
    REQUIRE(luil::text_style {}.line_break == luil::single_line_break::space);
    // 옅은 트랙은 셋 다 컨트롤 테두리 색의 테를 두른다.
    REQUIRE(style.slider == luil::slider_style {});
    REQUIRE(style.progress == luil::progress_style {});
    REQUIRE(style.choice_group == luil::choice_group_style {});
    REQUIRE(luil::slider_style {}.outline == luil::track_outline::control_border);
    REQUIRE(luil::progress_style {}.outline == luil::track_outline::control_border);
    REQUIRE(luil::choice_group_style {}.outline == luil::track_outline::control_border);
    REQUIRE(luil::choice_group_style {}.selected_edge == luil::segment_edge::divider);
    // 이 칸을 적지 않은 프리셋도 같은 기본값이다.
    for (const luil::style_preset_info& info : luil::shape_styles())
    {
        const std::shared_ptr<const luil::ui_shape_style> shape { luil::find_shape_style(info.id) };
        REQUIRE(shape != nullptr);
        CHECK(shape->slider == luil::slider_style {});
        CHECK(shape->progress == luil::progress_style {});
        CHECK(shape->choice_group == luil::choice_group_style {});
    }
}

TEST_CASE("The built-in style carries the six syntax colors of the design", "[theme][style][syntax]")
{
    // assets/style.json의 구문 색이 생성값으로 그대로 오고, 빠지면 본문색으로 채우는 규칙(생성 script test)과 어긋나지 않는다.
    const luil::ui_style& style { luil::default_ui_style() };
    REQUIRE(style.dark.syntax_keyword == luil::make_ui_color(0x6c, 0xb2, 0xf2));
    REQUIRE(style.dark.syntax_string == luil::make_ui_color(0xdb, 0xa1, 0x84));
    REQUIRE(style.dark.syntax_comment == luil::make_ui_color(0x8d, 0xbb, 0x78));
    REQUIRE(style.dark.syntax_number == luil::make_ui_color(0xb5, 0xce, 0xa8));
    REQUIRE(style.dark.syntax_type == luil::make_ui_color(0x4e, 0xc9, 0xb0));
    REQUIRE(style.dark.syntax_function == luil::make_ui_color(0xdc, 0xdc, 0xaa));
    REQUIRE(style.light.syntax_keyword == luil::make_ui_color(0x00, 0x00, 0xff));
    REQUIRE(style.light.syntax_string == luil::make_ui_color(0xa3, 0x15, 0x15));
    REQUIRE(style.light.syntax_comment == luil::make_ui_color(0x00, 0x6b, 0x00));
    REQUIRE(style.light.syntax_number == luil::make_ui_color(0x0a, 0x6b, 0x4a));
    REQUIRE(style.light.syntax_type == luil::make_ui_color(0x1d, 0x6c, 0x84));
    REQUIRE(style.light.syntax_function == luil::make_ui_color(0x6e, 0x53, 0x20));
    // 고대비는 스타일의 구문 색을 쓰지 않고 시스템 글자색 하나다.
    const luil::ui_color_palette high_contrast { luil::color_palette_for(luil::color_theme::high_contrast) };
    REQUIRE(high_contrast.syntax_keyword == high_contrast.primary_foreground);
    REQUIRE(high_contrast.syntax_comment == high_contrast.primary_foreground);
}

TEST_CASE("A palette role names the color it carries in every theme", "[theme][style]")
{
    for (const luil::color_theme theme : { luil::color_theme::dark, luil::color_theme::light, luil::color_theme::high_contrast })
    {
        const luil::ui_color_palette palette { luil::color_palette_for(theme) };
        REQUIRE(luil::palette_color(palette, luil::palette_role::window_background) == palette.window_background);
        REQUIRE(luil::palette_color(palette, luil::palette_role::surface_background) == palette.surface_background);
        REQUIRE(luil::palette_color(palette, luil::palette_role::input_background) == palette.input_background);
        REQUIRE(luil::palette_color(palette, luil::palette_role::tooltip_background) == palette.tooltip_background);
        REQUIRE(luil::palette_color(palette, luil::palette_role::notice_background) == palette.notice_background);
        REQUIRE(luil::palette_color(palette, luil::palette_role::caption_background) == palette.caption.background);
        REQUIRE(luil::palette_color(palette, luil::palette_role::button_hover_background) == palette.button_hover_background);
        REQUIRE(luil::palette_color(palette, luil::palette_role::accent_soft) == palette.accent_soft);
    }
}

TEST_CASE("A style answers the neutral palette by theme and folds high contrast onto dark", "[theme][style]")
{
    const luil::ui_style style { custom_style() };
    REQUIRE(style.neutral_for(luil::color_theme::dark) == style.dark);
    REQUIRE(style.neutral_for(luil::color_theme::light) == style.light);
    // 고대비는 중립 색을 쓰지 않는다. 답이 비지 않도록 dark를 돌려줄 뿐이다.
    REQUIRE(style.neutral_for(luil::color_theme::high_contrast) == style.dark);
}

TEST_CASE("A custom style's neutral colors reach the palette and the accent stays the user's", "[theme][style]")
{
    const luil::ui_style style { custom_style() };
    const luil::accent_definition blue { luil::accent_for(u8"blue") };

    SECTION("dark")
    {
        const luil::ui_color_palette palette { luil::color_palette_for(style, luil::color_theme::dark, blue) };
        REQUIRE(palette.window_background == style.dark.window_background);
        REQUIRE(palette.surface_background == style.dark.surface_background);
        REQUIRE(palette.primary_foreground == style.dark.primary_foreground);
        REQUIRE(palette.caption.background == style.dark.caption.background);
        // 구문 색도 스타일의 것이다.
        REQUIRE(palette.syntax_string == style.dark.syntax_string);
        REQUIRE(palette.syntax_keyword == style.dark.syntax_keyword);
        // 키 컬러는 스타일이 아니라 사용자 설정이다.
        REQUIRE(palette.accent == blue.dark.accent);
        REQUIRE(palette.accent_soft == blue.dark.soft);
        // tone도 스타일의 것이다.
        REQUIRE(palette.row_selection_background == luil::with_alpha(blue.dark.soft, 0.5f));
        REQUIRE(palette.accent_pressed == luil::with_alpha(blue.dark.accent, 0.9f));
    }

    SECTION("light")
    {
        const luil::ui_color_palette palette { luil::color_palette_for(style, luil::color_theme::light, blue) };
        REQUIRE(palette.window_background == style.light.window_background);
        REQUIRE(palette.error_accent == style.light.error_accent);
        REQUIRE(palette.syntax_function == style.light.syntax_function);
        REQUIRE(palette.danger_button_background == luil::with_alpha(style.light.error_accent, style.tones.danger_button));
        REQUIRE(palette.accent == blue.light.accent);
    }

    SECTION("내장 스타일 경로와 스타일 경로는 같은 답이다")
    {
        for (const luil::color_theme theme : { luil::color_theme::dark, luil::color_theme::light, luil::color_theme::high_contrast })
            REQUIRE(luil::color_palette_for(theme, blue) == luil::color_palette_for(luil::default_ui_style(), theme, blue));
    }
}

TEST_CASE("High contrast ignores the style", "[theme][style]")
{
    // 접근성 설정은 앱의 스타일보다 세다 — 스타일이 무엇이든 시스템 색 fallback이다.
    const luil::ui_style style { custom_style() };
    const luil::accent_definition blue { luil::accent_for(u8"blue") };
    const luil::ui_color_palette palette { luil::color_palette_for(style, luil::color_theme::high_contrast, blue) };
    REQUIRE(palette == luil::high_contrast_palette_for(luil::high_contrast_colors {}));
    REQUIRE(palette.window_background != style.dark.window_background);
}

TEST_CASE("compose_palette folds neutral colors, the accent and the tones into one palette", "[theme][style]")
{
    const luil::neutral_color_palette& neutral { luil::default_ui_style().dark };
    const luil::accent_color_set accent { luil::accent_for(u8"blue").dark };

    SECTION("기본 tone은 element가 쓰던 숫자 그대로다")
    {
        const luil::ui_color_palette palette { luil::compose_palette(neutral, accent) };
        REQUIRE(palette.accent_pressed == luil::with_alpha(accent.accent, 0.70f));
        REQUIRE(palette.soft_button_background == luil::with_alpha(accent.soft, 0.25f));
        REQUIRE(palette.soft_button_hover_background == luil::with_alpha(accent.hover, 0.35f));
        REQUIRE(palette.active_toggle_background == luil::with_alpha(accent.soft, 0.22f));
        REQUIRE(palette.selection_background == luil::with_alpha(accent.soft, 0.35f));
        REQUIRE(palette.row_selection_background == luil::with_alpha(accent.soft, 0.18f));
        REQUIRE(palette.drop_target_background == luil::with_alpha(accent.accent, 0.30f));
        REQUIRE(palette.danger_button_background == luil::with_alpha(neutral.error_accent, 0.20f));
        REQUIRE(palette.danger_button_hover_background == luil::with_alpha(neutral.error_accent, 0.32f));
        REQUIRE(palette.danger_button_pressed_background == luil::with_alpha(neutral.error_accent, 0.42f));
        // 옅은 선택 위의 글자는 본문 글자다.
        REQUIRE(palette.selection_foreground == neutral.primary_foreground);
        // 중립 역할은 그대로 지나간다.
        REQUIRE(palette.control_border == neutral.control_border);
        REQUIRE(palette.group_border == neutral.group_border);
        // 내장 색은 비활성 caption 색을 적지 않아 합성이 그 칸만 채운다.
        REQUIRE(neutral.caption.inactive_foreground == 0u);
        REQUIRE(palette.caption.inactive_foreground != 0u);
        luil::caption_color_palette expected_caption { neutral.caption };
        expected_caption.inactive_foreground = palette.caption.inactive_foreground;
        REQUIRE(palette.caption == expected_caption);
        REQUIRE(palette.notice_background == neutral.notice_background);
        REQUIRE(palette.raised_background == neutral.raised_background);
        REQUIRE(palette.thumb_background == neutral.thumb_background);
    }

    SECTION("떠 있는 판은 트랙보다 밝다")
    {
        // 선택 묶음의 고른 칸이 트랙(`input_background`) 위에서 눌려 들어가 보이지 않게 한다.
        // 라이트는 불투명한 흰 판, 다크는 트랙보다 진한 전경색 알파다.
        const luil::neutral_color_palette& light { luil::default_ui_style().neutral_for(luil::color_theme::light) };
        REQUIRE(light.thumb_background == light.surface_background);
        const luil::neutral_color_palette& dark { luil::default_ui_style().neutral_for(luil::color_theme::dark) };
        REQUIRE((dark.thumb_background & 0x00FFFFFFu) == (dark.primary_foreground & 0x00FFFFFFu));
        REQUIRE(alpha_of(dark.thumb_background) > alpha_of(dark.input_background));
    }

    SECTION("올라온 바탕은 뜻 없는 중립색이고 notice와 갈린다")
    {
        // 배지·묶음 머리행·토스트의 몸이 경고처럼 읽히지 않게 색상을 싣지 않는다.
        for (const luil::color_theme theme : { luil::color_theme::dark, luil::color_theme::light })
        {
            const luil::neutral_color_palette& defaults { luil::default_ui_style().neutral_for(theme) };
            const luil::ui_color raised { defaults.raised_background };
            const std::uint32_t red { (raised >> 16u) & 0xFFu };
            const std::uint32_t green { (raised >> 8u) & 0xFFu };
            const std::uint32_t blue { raised & 0xFFu };
            REQUIRE(alpha_of(raised) == 0xFFu);
            REQUIRE(std::max({ red, green, blue }) - std::min({ red, green, blue }) <= 8u);
            REQUIRE(raised != defaults.notice_background);
        }
    }

    SECTION("tone을 바꾸면 파생 역할만 따라온다")
    {
        luil::accent_tones tones {};
        tones.drop_target = 1.0f;
        tones.active_toggle = 0.0f;
        const luil::ui_color_palette palette { luil::compose_palette(neutral, accent, tones) };
        REQUIRE(palette.drop_target_background == accent.accent);
        REQUIRE(alpha_of(palette.active_toggle_background) == 0u);
        REQUIRE(palette.accent == accent.accent);
        REQUIRE(palette.window_background == neutral.window_background);
    }

    SECTION("동적 합성과 내장 경로는 같은 규칙이다")
    {
        const luil::accent_definition blue { luil::accent_for(u8"blue") };
        REQUIRE(luil::compose_palette(neutral, accent) == luil::color_palette_for(luil::color_theme::dark, blue));
    }
}

TEST_CASE("Splitting a style into colors and shape and composing them again loses nothing", "[theme][style][compose]")
{
    const luil::ui_style filled { filled_style() };

    SECTION("시험하는 스타일은 모든 칸이 기본값과 다르다")
    {
        const luil::ui_style defaults {};
        const auto& [dark, light, tones, metrics, tab_bar, popup, text, slider, progress, choice_group, accents] { filled };
        REQUIRE(dark != defaults.dark);
        REQUIRE(light != defaults.light);
        REQUIRE(dark != light);
        REQUIRE(tones != defaults.tones);
        REQUIRE(metrics != defaults.metrics);
        REQUIRE(tab_bar != defaults.tab_bar);
        REQUIRE(popup != defaults.popup);
        REQUIRE(text != defaults.text);
        REQUIRE(slider != defaults.slider);
        REQUIRE(progress != defaults.progress);
        REQUIRE(choice_group != defaults.choice_group);
        REQUIRE(accents != defaults.accents);
    }

    SECTION("나눠서 합치면 처음 스타일이다")
    {
        REQUIRE(luil::compose_style(luil::color_scheme_of(filled), luil::shape_style_of(filled)) == filled);
        const luil::ui_style& built_in { luil::default_ui_style() };
        REQUIRE(luil::compose_style(luil::color_scheme_of(built_in), luil::shape_style_of(built_in)) == built_in);
    }

    SECTION("합쳐서 나누면 처음 색과 모양이다")
    {
        luil::ui_color_scheme colors {};
        auto& [dark, light, tones, accents] { colors };
        dark = filled.dark;
        light = filled.light;
        tones = filled.tones;
        accents = filled.accents;

        luil::ui_shape_style shape {};
        auto& [metrics, tab_bar, popup, text, slider, progress, choice_group] { shape };
        metrics = filled.metrics;
        tab_bar = filled.tab_bar;
        popup = filled.popup;
        text = filled.text;
        slider = filled.slider;
        progress = filled.progress;
        choice_group = filled.choice_group;

        const luil::ui_style composed { luil::compose_style(colors, shape) };
        REQUIRE(luil::color_scheme_of(composed) == colors);
        REQUIRE(luil::shape_style_of(composed) == shape);
    }
}

TEST_CASE("Colors and shape are chosen apart and combine into one style", "[theme][style][compose]")
{
    const luil::ui_style& built_in { luil::default_ui_style() };
    const luil::ui_style other { filled_style() };
    const luil::accent_definition blue { luil::accent_for(u8"blue") };
    const luil::ui_style recolored { luil::compose_style(luil::color_scheme_of(other), luil::shape_style_of(built_in)) };
    const luil::ui_style reshaped { luil::compose_style(luil::color_scheme_of(built_in), luil::shape_style_of(other)) };

    SECTION("팔레트는 고른 색 테마만 따른다")
    {
        for (const luil::color_theme theme : { luil::color_theme::dark, luil::color_theme::light })
        {
            REQUIRE(luil::color_palette_for(recolored, theme, blue) == luil::color_palette_for(other, theme, blue));
            REQUIRE(luil::color_palette_for(reshaped, theme, blue) == luil::color_palette_for(built_in, theme, blue));
            REQUIRE(luil::color_palette_for(recolored, theme, blue) != luil::color_palette_for(reshaped, theme, blue));
        }
    }

    SECTION("컨트롤 크기와 컴포넌트 모양은 고른 모양 세트만 따른다")
    {
        REQUIRE(luil::shape_style_of(recolored) == luil::shape_style_of(built_in));
        REQUIRE(luil::shape_style_of(reshaped) == luil::shape_style_of(other));
        const luil::check_config check {};
        const float built_in_height { luil::check_element::height_for(check, built_in.metrics) };
        const float other_height { luil::check_element::height_for(check, other.metrics) };
        REQUIRE(built_in_height != other_height);
        REQUIRE(luil::check_element::height_for(check, recolored.metrics) == built_in_height);
        REQUIRE(luil::check_element::height_for(check, reshaped.metrics) == other_height);
    }

    SECTION("고대비 팔레트는 어느 색 테마를 골라도 같다")
    {
        REQUIRE(luil::color_palette_for(recolored, luil::color_theme::high_contrast, blue)
            == luil::color_palette_for(reshaped, luil::color_theme::high_contrast, blue));
    }
}

TEST_CASE("with_alpha keeps the color and clamps the alpha", "[theme]")
{
    // 합성이 tone을 얹는 함수와 그리기가 역할색을 겹치는 함수가 같은 것이라 상수식이어야 한다.
    STATIC_REQUIRE(luil::with_alpha(0xFF123456u, 0.0f) == 0x00123456u);
    STATIC_REQUIRE(luil::with_alpha(0x00123456u, 1.0f) == 0xFF123456u);
    STATIC_REQUIRE(luil::with_alpha(0xFF123456u, 1.5f) == 0xFF123456u);
    STATIC_REQUIRE(luil::with_alpha(0xFF123456u, -1.0f) == 0x00123456u);
    STATIC_REQUIRE(luil::with_alpha(0xFF123456u, 0.5f) == 0x80123456u);
}

TEST_CASE("Backgrounds are judged by luminance, not by the theme's name", "[theme][style]")
{
    REQUIRE(luil::relative_luminance(luil::make_ui_color(0, 0, 0)) == 0.0f);
    REQUIRE(luil::relative_luminance(luil::make_ui_color(255, 255, 255)) > 0.999f);
    REQUIRE(luil::relative_luminance(luil::make_ui_color(30, 30, 30)) < luil::relative_luminance(luil::make_ui_color(128, 128, 128)));
    // 알파는 보지 않는다.
    REQUIRE(luil::relative_luminance(luil::make_ui_color(30, 30, 30, 0)) == luil::relative_luminance(luil::make_ui_color(30, 30, 30)));

    // 내장 두 테마는 이름과 값이 일치한다.
    REQUIRE(luil::is_dark_background(luil::default_ui_style().dark.window_background));
    REQUIRE(luil::is_dark_background(luil::default_ui_style().light.window_background) == false);
    REQUIRE(luil::is_dark_background(luil::make_ui_color(0, 0, 0)));
    REQUIRE(luil::is_dark_background(luil::make_ui_color(255, 255, 255)) == false);
    // 중간 회색은 검은 글자가 더 잘 읽히는 쪽이다.
    REQUIRE(luil::is_dark_background(luil::make_ui_color(128, 128, 128)) == false);
    // 앱이 "dark"에 밝은 바탕을 두면 값이 답이다.
    luil::ui_style inverted { luil::default_ui_style() };
    inverted.dark.window_background = luil::make_ui_color(245, 245, 245);
    REQUIRE(luil::is_dark_background(inverted.dark.window_background) == false);
}

TEST_CASE("The frame palette comes from the frame's style and falls back to the built-in one", "[win32][style]")
{
    const luil::accent_definition blue { luil::accent_for(u8"blue") };
    luil::frame_state state {};
    state.theme = luil::color_theme::dark;
    state.accent_id = u8"blue";

    SECTION("스타일이 없으면 내장 스타일이다")
    {
        REQUIRE(&luil::frame_style(state) == &luil::default_ui_style());
        REQUIRE(luil::frame_palette(state) == luil::color_palette_for(luil::color_theme::dark, blue));
    }

    SECTION("실린 스타일은 그리기와 창 테두리가 함께 보는 팔레트가 된다")
    {
        const luil::ui_style style { custom_style() };
        state.style = &style;
        REQUIRE(&luil::frame_style(state) == &style);
        const luil::ui_color_palette palette { luil::frame_palette(state) };
        REQUIRE(palette.window_background == style.dark.window_background);
        REQUIRE(palette.accent == blue.dark.accent);
        state.theme = luil::color_theme::light;
        REQUIRE(luil::frame_palette(state).window_background == style.light.window_background);
    }

    SECTION("고대비는 시스템 색이다 — 스타일이 실려 있어도")
    {
        const luil::ui_style style { custom_style() };
        state.style = &style;
        state.theme = luil::color_theme::high_contrast;
        state.high_contrast.window_background = luil::make_ui_color(255, 255, 255);
        state.high_contrast.window_foreground = luil::make_ui_color(0, 0, 0);
        REQUIRE(luil::frame_palette(state) == luil::high_contrast_palette_for(state.high_contrast));
        REQUIRE(luil::frame_palette(state).window_background == luil::make_ui_color(255, 255, 255));
    }
}

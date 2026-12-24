// 글꼴을 싣는 raster다. codicon 글꼴을 읽는 길이 platform 자산이라 Windows test 묶음에 둔다 (glyph_element_tests.cpp와 같다).
#include "luil/ui/caption_element.h"

#include "luil/generated/codicons.h"
#include "luil/text/fonts.h"
#include "luil/theme/ui_style.h"
#include "luil/theme/ui_theme.h"

#include "host/font_registry.h"
#include "host/frame_state.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkTypeface.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace {
    // 제목은 파랑, 보조 글은 빨강, 아이콘은 초록으로 그려 세 잉크를 가른다.
    struct inks
    {
        int title { 0 };
        int title_right { -1 };
        int subtitle { 0 };
        int subtitle_left { 100000 };
        int icon { 0 };
        // 아이콘 칸(왼쪽 40) 안의 파랑이다.
        int icon_slot_title { 0 };
    };

    [[nodiscard]] luil::ui_color_palette marked_palette(const luil::color_theme theme)
    {
        luil::ui_color_palette palette { luil::color_palette_for(theme) };
        palette.caption.background = luil::make_ui_color(255, 255, 255);
        palette.caption.foreground = luil::make_ui_color(0, 0, 255);
        palette.secondary_foreground = luil::make_ui_color(255, 0, 0);
        palette.accent = luil::make_ui_color(0, 170, 0);
        return palette;
    }

    [[nodiscard]] inks render(luil::caption_config config, const float width, const luil::ui_color_palette& palette)
    {
        const sk_sp<SkTypeface> ui { luil::configured_ui_typeface() };
        REQUIRE(ui != nullptr);
        const sk_sp<SkTypeface> codicons { luil::load_codicon_typeface() };
        REQUIRE(codicons != nullptr);
        luil::caption_element caption { std::move(config) };
        caption.arrange({ .slot = { 0.0f, 0.0f, width, 0.0f }, .scale = 1.0f });
        // 창 버튼의 글리프도 caption 글자색이다. 버튼 왼쪽까지만 센다.
        const int limit { static_cast<int>(width) - 3 * 42 };

        SkBitmap bitmap {};
        bitmap.allocN32Pixels(static_cast<int>(width), 36);
        SkCanvas canvas { bitmap };
        canvas.clear(SK_ColorWHITE);
        luil::draw_context context { .canvas = canvas, .codicon_typeface = codicons.get(), .ui_typeface = ui.get(), .palette = palette, .scale = 1.0f };
        caption.draw(context, {});

        inks found {};
        for (int y { 0 }; y < 36; ++y)
        {
            for (int x { 0 }; x < limit; ++x)
            {
                const SkColor color { bitmap.getColor(x, y) };
                const int red { static_cast<int>(SkColorGetR(color)) };
                const int green { static_cast<int>(SkColorGetG(color)) };
                const int blue { static_cast<int>(SkColorGetB(color)) };
                if (blue > red + 40 && blue > green + 40)
                {
                    if (x < 40)
                        ++found.icon_slot_title;
                    else
                    {
                        ++found.title;
                        found.title_right = std::max(found.title_right, x);
                    }
                }
                else if (red > blue + 40 && red > green + 40)
                {
                    ++found.subtitle;
                    found.subtitle_left = std::min(found.subtitle_left, x);
                }
                else if (green > red + 40 && green > blue + 40)
                    ++found.icon;
            }
        }
        return found;
    }

    [[nodiscard]] luil::caption_config titled(std::u8string subtitle)
    {
        luil::caption_config config {};
        config.title = u8"luil demo";
        config.application_icon = luil::codicons::icon_rocket;
        config.subtitle = std::move(subtitle);
        return config;
    }
}

namespace {
    // 활성의 잉크(제목 파랑, 보조 글 빨강, 아이콘 자홍)와 비활성의 잉크(초록)를 가른다.
    struct activation_inks
    {
        int title { 0 };
        int subtitle { 0 };
        int icon { 0 };
        int inactive { 0 };
    };

    [[nodiscard]] activation_inks count_inks(const SkBitmap& bitmap, const int left, const int right)
    {
        activation_inks found {};
        for (int y { 0 }; y < bitmap.height(); ++y)
        {
            for (int x { left }; x < right; ++x)
            {
                const SkColor color { bitmap.getColor(x, y) };
                const int red { static_cast<int>(SkColorGetR(color)) };
                const int green { static_cast<int>(SkColorGetG(color)) };
                const int blue { static_cast<int>(SkColorGetB(color)) };
                if (blue > red + 40 && blue > green + 40)
                    ++found.title;
                else if (red > blue + 40 && red > green + 40)
                    ++found.subtitle;
                else if (green > red + 40 && green > blue + 40)
                    ++found.inactive;
                else if (red > green + 40 && blue > green + 40)
                    ++found.icon;
            }
        }
        return found;
    }

    [[nodiscard]] luil::ui_color_palette activation_palette()
    {
        luil::ui_color_palette palette { marked_palette(luil::color_theme::light) };
        palette.accent = luil::make_ui_color(220, 0, 220);
        palette.caption.inactive_foreground = luil::make_ui_color(0, 170, 0);
        palette.caption.button_hover_background = luil::make_ui_color(200, 200, 200);
        palette.caption.button_hover_foreground = luil::make_ui_color(0, 0, 0);
        palette.caption.close_button_hover_background = luil::make_ui_color(90, 90, 90);
        palette.caption.close_button_hover_foreground = luil::make_ui_color(255, 255, 255);
        return palette;
    }

    constexpr int activation_width { 600 };
    constexpr int activation_height { 36 };
    // 창 버튼 셋과 앱 단추 하나가 오른쪽 끝에서 42씩 차지한다.
    constexpr int activation_button_width { 42 };

    [[nodiscard]] SkBitmap render_activation(const bool window_active, const luil::interaction_snapshot& interaction, const luil::ui_color_palette& palette = activation_palette())
    {
        const sk_sp<SkTypeface> ui { luil::configured_ui_typeface() };
        REQUIRE(ui != nullptr);
        const sk_sp<SkTypeface> codicons { luil::load_codicon_typeface() };
        REQUIRE(codicons != nullptr);
        luil::caption_config config { titled(u8" — notes") };
        config.application_icon_color = [](const luil::ui_color_palette& colors) { return colors.accent; };
        config.app_buttons.push_back({
            .key = u8"settings",
            .glyph = luil::codicons::icon_rocket,
            .action = [](const luil::ui_action_context&) -> std::vector<luil::input_action> { return {}; },
        });
        luil::caption_element caption { std::move(config) };
        caption.arrange({ .slot = { 0.0f, 0.0f, static_cast<float>(activation_width), 0.0f }, .scale = 1.0f });

        SkBitmap bitmap {};
        bitmap.allocN32Pixels(activation_width, activation_height);
        SkCanvas canvas { bitmap };
        canvas.clear(SK_ColorWHITE);
        luil::draw_context context { .canvas = canvas, .codicon_typeface = codicons.get(), .ui_typeface = ui.get(), .palette = palette, .scale = 1.0f };
        context.window_active = window_active;
        caption.draw(context, interaction);
        return bitmap;
    }

    [[nodiscard]] bool same_pixels(const SkBitmap& left, const SkBitmap& right, const int from, const int to)
    {
        for (int y { 0 }; y < left.height(); ++y)
        {
            for (int x { from }; x < to; ++x)
            {
                if (left.getColor(x, y) != right.getColor(x, y))
                    return false;
            }
        }
        return true;
    }
}

TEST_CASE("An inactive window dims the caption text and glyphs only", "[caption][caption-subtitle][raster]")
{
    const int buttons_left { activation_width - 4 * activation_button_width };
    const SkBitmap active { render_activation(true, {}) };
    const SkBitmap inactive { render_activation(false, {}) };

    const activation_inks lit { count_inks(active, 0, buttons_left) };
    REQUIRE(lit.title > 0);
    REQUIRE(lit.subtitle > 0);
    REQUIRE(lit.icon > 0);
    REQUIRE(count_inks(active, 0, activation_width).inactive == 0);

    // 제목, 보조 글, 아이콘(앱이 고른 색까지)이 한 비활성 색이다.
    const activation_inks dimmed { count_inks(inactive, 0, activation_width) };
    REQUIRE(dimmed.title == 0);
    REQUIRE(dimmed.subtitle == 0);
    REQUIRE(dimmed.icon == 0);
    REQUIRE(count_inks(inactive, 0, 40).inactive > 0);
    REQUIRE(count_inks(inactive, 40, buttons_left).inactive > 0);
    // 앱 단추와 창 버튼 셋의 글리프도 저마다 비활성 색이다.
    for (int button { 0 }; button < 4; ++button)
    {
        INFO("button " << button);
        const int left { buttons_left + button * activation_button_width };
        REQUIRE(count_inks(active, left, left + activation_button_width).title > 0);
        REQUIRE(count_inks(inactive, left, left + activation_button_width).inactive > 0);
    }
    // 바탕은 그대로다.
    REQUIRE(inactive.getColor(buttons_left - 2, 1) == SK_ColorWHITE);
    REQUIRE(inactive.getColor(activation_width - 2, activation_height - 2) == active.getColor(activation_width - 2, activation_height - 2));
}

TEST_CASE("A palette without an inactive caption color still draws an inactive caption", "[caption][caption-subtitle][raster]")
{
    // 합성 없이 손으로 채운 팔레트다. 비활성 글자색, 그것도 없으면 캡션 글자색으로 그린다.
    const int buttons_left { activation_width - 4 * activation_button_width };
    luil::ui_color_palette palette { activation_palette() };
    palette.disabled_foreground = palette.caption.inactive_foreground;
    palette.caption.inactive_foreground = 0;
    const SkBitmap expected { render_activation(false, {}) };
    REQUIRE(count_inks(expected, 0, activation_width).inactive > 0);
    CHECK(same_pixels(render_activation(false, {}, palette), expected, 0, activation_width));

    palette.disabled_foreground = 0;
    const SkBitmap undimmed { render_activation(false, {}, palette) };
    CHECK(count_inks(undimmed, 0, 40).title > 0);
    CHECK(count_inks(undimmed, 40, buttons_left).title > 0);
    for (int button { 0 }; button < 4; ++button)
    {
        INFO("button " << button);
        const int left { buttons_left + button * activation_button_width };
        CHECK(count_inks(undimmed, left, left + activation_button_width).title > 0);
    }
}

TEST_CASE("A hovered caption button looks the same whether the window is active", "[caption][caption-subtitle][raster]")
{
    for (const luil::caption_button_hover hover : { luil::caption_button_hover::minimize, luil::caption_button_hover::close })
    {
        luil::interaction_snapshot interaction {};
        interaction.hovered = luil::caption_button_element_id(hover);
        const SkBitmap active { render_activation(true, interaction) };
        const SkBitmap inactive { render_activation(false, interaction) };
        const int slot { hover == luil::caption_button_hover::close ? 1 : 3 };
        const int left { activation_width - slot * activation_button_width };
        REQUIRE(same_pixels(active, inactive, left, left + activation_button_width));
    }
}

TEST_CASE("A frame carries the window activation into the caption", "[caption][caption-subtitle][raster]")
{
    const sk_sp<SkTypeface> ui { luil::configured_ui_typeface() };
    REQUIRE(ui != nullptr);
    luil::ui_style style { luil::default_ui_style() };
    style.dark.caption.foreground = luil::make_ui_color(0, 0, 255);
    style.dark.caption.inactive_foreground = luil::make_ui_color(0, 170, 0);
    const luil::ui_tree tree { luil::make_caption_tree(400.0f, 1.0f, titled(u8"")) };

    const auto draw = [&](const luil::frame_state& state) {
        SkBitmap bitmap {};
        bitmap.allocN32Pixels(400, activation_height);
        SkCanvas canvas { bitmap };
        luil::draw_frame(canvas, nullptr, ui.get(), state);
        return count_inks(bitmap, 0, 400);
    };
    luil::frame_state state {};
    state.width = 400;
    state.height = activation_height;
    state.style = &style;
    state.tree = &tree;

    // 채우지 않은 frame은 활성 모양이다.
    const activation_inks lit { draw(state) };
    REQUIRE(lit.title > 0);
    REQUIRE(lit.inactive == 0);

    state.window_active = false;
    const activation_inks dimmed { draw(state) };
    REQUIRE(dimmed.title == 0);
    REQUIRE(dimmed.inactive > 0);
}

TEST_CASE("A caption application icon takes the color its selector picks", "[caption][caption-subtitle][raster]")
{
    for (const luil::color_theme theme : { luil::color_theme::light, luil::color_theme::dark })
    {
        const luil::ui_color_palette palette { marked_palette(theme) };
        // 비우면 지금처럼 caption 글자색이다.
        const inks plain { render(titled(u8""), 800.0f, palette) };
        REQUIRE(plain.icon_slot_title > 0);
        REQUIRE(plain.icon == 0);

        luil::caption_config branded { titled(u8"") };
        branded.application_icon_color = [](const luil::ui_color_palette& colors) { return colors.accent; };
        const inks colored { render(std::move(branded), 800.0f, palette) };
        REQUIRE(colored.icon > 0);
        REQUIRE(colored.icon_slot_title == 0);
        // 제목은 그대로다.
        REQUIRE(colored.title == plain.title);
    }
}

TEST_CASE("A caption subtitle follows the title and gives way first", "[caption][caption-subtitle][raster]")
{
    const luil::ui_color_palette palette { marked_palette(luil::color_theme::light) };
    const inks alone { render(titled(u8""), 1000.0f, palette) };
    const inks wide { render(titled(u8" — notes about the build output.txt"), 1000.0f, palette) };
    REQUIRE(alone.title > 0);
    REQUIRE(wide.title == alone.title);
    REQUIRE(wide.subtitle > 0);
    REQUIRE(wide.subtitle_left > wide.title_right);

    // 글 자리 = 폭 - 창 버튼 126 - 간격 6 - 제목 시작 46. 제목 뒤에 30만 남긴다 — 보조 글이 줄고 제목은 그대로다.
    const float title_width { static_cast<float>(alone.title_right - 46 + 1) };
    const inks squeezed { render(titled(u8" — notes about the build output.txt"), 178.0f + title_width + 30.0f, palette) };
    REQUIRE(squeezed.title == alone.title);
    REQUIRE(squeezed.subtitle > 0);
    REQUIRE(squeezed.subtitle < wide.subtitle);

    // 제목도 들어가지 않으면 보조 글은 없고 제목이 준다.
    const inks narrow { render(titled(u8" — notes about the build output.txt"), 178.0f + title_width - 12.0f, palette) };
    REQUIRE(narrow.subtitle == 0);
    REQUIRE(narrow.title > 0);
    REQUIRE(narrow.title < alone.title);
}

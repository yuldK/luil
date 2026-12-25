#include "luil/theme/ui_style.h"
#include "luil/theme/ui_theme.h"
#include "luil/ui/breadcrumb_element.h"
#include "luil/ui/calendar_element.h"
#include "luil/ui/check_element.h"
#include "luil/ui/choice_group_element.h"
#include "luil/ui/color_picker_element.h"
#include "luil/ui/dialog_elements.h"
#include "luil/ui/draw_primitives.h"
#include "luil/ui/dropdown_element.h"
#include "luil/ui/group_element.h"
#include "luil/ui/grouped_list_element.h"
#include "luil/ui/label_element.h"
#include "luil/ui/list_element.h"
#include "luil/ui/markdown_element.h"
#include "luil/ui/menu_bar_element.h"
#include "luil/ui/menu_element.h"
#include "luil/ui/panel_element.h"
#include "luil/ui/progress_element.h"
#include "luil/ui/scrollbar_element.h"
#include "luil/ui/slider_element.h"
#include "luil/ui/tab_bar_element.h"
#include "luil/ui/table_element.h"
#include "luil/ui/text_area_element.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_tree.h"
#include "luil/ui/virtual_list_element.h"
#include "desktop_controls.h"
#include "raster_probe.h"

#include "include/core/SkFontMetrics.h"
#include "include/core/SkPath.h"
#include "include/core/SkRect.h"
#include "include/core/SkTypeface.h"
#include "include/utils/SkCustomTypeface.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// 글자·선·성공에 쓰는 팔레트 역할이 실제 그림에 닿는지 본다. 고대비는 기본 테마와 팔레트의 짝이 갈리므로 두 쪽을 함께 건다.
namespace {
    using luil_test::desktop_metrics;
    using luil_test::desktop_slot;

    constexpr float raster_scale { 2.0f };
    constexpr int frame_width { 480 };
    constexpr int frame_height { 200 };

    constexpr luil::ui_color marker { luil::make_ui_color(255, 0, 0) };
    constexpr luil::ui_color second_marker { luil::make_ui_color(0, 200, 0) };

    // 서로 겹치지 않는 시스템 색이다. 어느 색이 남았는지로 어느 역할로 그렸는지 안다.
    [[nodiscard]] luil::high_contrast_colors system_colors()
    {
        luil::high_contrast_colors colors {};
        colors.window_background = luil::make_ui_color(255, 255, 255);
        colors.window_foreground = luil::make_ui_color(0, 0, 0);
        colors.highlight_background = luil::make_ui_color(55, 0, 110);
        colors.highlight_foreground = luil::make_ui_color(255, 255, 0);
        colors.emphasis = luil::make_ui_color(0, 0, 159);
        colors.disabled_foreground = luil::make_ui_color(96, 96, 96);
        colors.button_background = luil::make_ui_color(255, 255, 255);
        colors.button_foreground = luil::make_ui_color(0, 0, 0);
        return colors;
    }

    // 밝은 바탕과 검은 바탕의 고대비다. 채움과 쉼의 글자색이 서로 가까운 쪽이 두 벌에서 반대다.
    [[nodiscard]] std::vector<luil::high_contrast_colors> system_color_sets()
    {
        luil::high_contrast_colors black { system_colors() };
        black.window_background = luil::make_ui_color(0, 0, 0);
        black.window_foreground = luil::make_ui_color(255, 255, 255);
        black.highlight_background = luil::make_ui_color(26, 235, 255);
        black.highlight_foreground = luil::make_ui_color(0, 0, 0);
        black.button_background = black.window_background;
        black.button_foreground = black.window_foreground;
        return { system_colors(), black };
    }

    // 글자마다 같은 직사각형인 글꼴이다. core test에는 OS 글꼴이 없어 글자색을 보려면 직접 지어야 한다.
    [[nodiscard]] sk_sp<SkTypeface> block_typeface()
    {
        SkFontMetrics metrics {};
        metrics.fAscent = -0.8f;
        metrics.fDescent = 0.2f;
        const SkPath block { SkPath::Rect(SkRect::MakeLTRB(0.05f, -0.65f, 0.45f, 0.0f)) };
        SkCustomTypefaceBuilder builder {};
        builder.setMetrics(metrics);
        for (SkGlyphID glyph { 0 }; glyph < 128; ++glyph)
            builder.setGlyph(glyph, 0.5f, block);
        return builder.detach();
    }

    [[nodiscard]] luil::testing::raster_frame draw_tree(
        const luil::ui_tree& tree, const luil::ui_color_palette& palette, const luil::color_theme theme, const luil::interaction_snapshot& interaction)
    {
        luil::testing::raster_frame frame { frame_width, frame_height, palette, raster_scale };
        frame.set_theme(theme);
        frame.set_typeface(block_typeface());
        frame.draw(tree, interaction);
        return frame;
    }

    [[nodiscard]] luil::ui_tree arranged(std::unique_ptr<luil::ui_element> element, const luil::rect_f& slot)
    {
        return luil::make_arranged_tree(std::move(element), slot, raster_scale, {}, &desktop_metrics());
    }

    [[nodiscard]] luil::rect_f inner(const luil::rect_f& box, const float inset)
    {
        return { box.x + inset, box.y + inset, box.width - 2.0f * inset, box.height - 2.0f * inset };
    }

    // `id`에 포인터를 올린 고대비 그림에서 채움은 highlight이고 그 위에는 창 글자색도 hotlight도 남지 않는다.
    void require_hover_pair(const luil::ui_tree& tree, const luil::ui_element_id& id)
    {
        const luil::high_contrast_colors colors { system_colors() };
        const luil::ui_element* const element { tree.find(id) };
        REQUIRE(element != nullptr);
        luil::interaction_snapshot interaction {};
        interaction.hovered = id;
        const luil::testing::raster_frame frame { draw_tree(tree, luil::high_contrast_palette_for(colors), luil::color_theme::high_contrast, interaction) };
        // 테는 채움의 바깥 경계라 안쪽만 본다.
        const luil::rect_f area { inner(element->bounds(), 4.0f) };
        REQUIRE(frame.count_color(area, colors.highlight_background) > 0);
        CHECK(frame.count_color(area, colors.highlight_foreground) > 0);
        CHECK(frame.count_color(area, colors.window_foreground) == 0);
        CHECK(frame.count_color(area, colors.emphasis) == 0);
    }

    [[nodiscard]] luil::ui_action nothing()
    {
        return [](const luil::ui_action_context&) -> std::vector<luil::input_action> { return {}; };
    }

    [[nodiscard]] std::chrono::year_month_day day_of(const int day)
    {
        return std::chrono::year { 2000 } / std::chrono::March / std::chrono::day { static_cast<unsigned>(day) };
    }

    const luil::ui_element_id subject { luil::application_element_kind(0), u8"subject" };
}

TEST_CASE("High contrast draws what sits on a hover fill in the highlight pair", "[ui][raster][high-contrast]")
{
    SECTION("menu items")
    {
        luil::menu_config config {};
        config.border = false;
        config.select = [](std::u8string_view) -> luil::input_action { return luil::make_app_action(0); };
        config.items = {
            { .key = u8"check", .label = u8"wrap", .kind = luil::menu_item_kind::check, .checked = true, .shortcut_text = u8"ctrl" },
            { .key = u8"radio", .label = u8"radio", .kind = luil::menu_item_kind::radio, .checked = true },
            { .key = u8"more", .label = u8"more", .children = { { .key = u8"child", .label = u8"child" } } },
        };
        const luil::ui_tree tree { arranged(std::make_unique<luil::menu_element>(std::move(config)), { 0.0f, 0.0f, 400.0f, 190.0f }) };
        for (const char8_t* const key : { u8"check", u8"radio", u8"more" })
            require_hover_pair(tree, { luil::ui_element_kind::menu_item, key });
    }

    SECTION("a menu bar item")
    {
        luil::menu_bar_config config {};
        config.owner = u8"bar";
        config.items = { { .key = u8"file", .label = u8"File" } };
        config.set_state = [](const luil::menu_bar_state&) -> luil::input_action { return luil::make_app_action(0); };
        const luil::ui_tree tree { arranged(std::make_unique<luil::menu_bar_element>(std::move(config)), { 0.0f, 0.0f, 400.0f, 56.0f }) };
        require_hover_pair(tree, { luil::ui_element_kind::menu_bar_item, u8"file" });
    }

    SECTION("a checked check box")
    {
        luil::check_config config {};
        config.owner = u8"wrap";
        config.label = u8"wrap";
        config.checked = true;
        config.toggle = nothing();
        const luil::ui_tree tree { arranged(std::make_unique<luil::check_element>(std::move(config)), { 0.0f, 0.0f, 300.0f, 48.0f }) };
        require_hover_pair(tree, { luil::ui_element_kind::check, u8"wrap" });

        // 채운 네모는 짝 글자색이고 그 위의 체크는 채움 바탕색으로 판다.
        const luil::high_contrast_colors colors { system_colors() };
        luil::interaction_snapshot interaction {};
        interaction.hovered = { luil::ui_element_kind::check, u8"wrap" };
        const luil::testing::raster_frame frame { draw_tree(tree, luil::high_contrast_palette_for(colors), luil::color_theme::high_contrast, interaction) };
        // 네모는 줄 왼쪽에서 4 떨어져 세로 가운데에 선다.
        const float side { luil::check_box_size * raster_scale };
        const luil::rect_f line { tree.find(interaction.hovered)->bounds() };
        const luil::rect_f mark { line.x + 4.0f * raster_scale, line.y + (line.height - side) / 2.0f, side, side };
        CHECK(frame.count_color(mark, colors.highlight_foreground) > 0);
        CHECK(frame.count_color(inner(mark, 4.0f), colors.highlight_background) > 0);
    }

    SECTION("radio choices and an unselected toggle segment")
    {
        for (const luil::choice_style style : { luil::choice_style::radio, luil::choice_style::toggle })
        {
            luil::choice_group_config config {};
            config.owner = u8"pick";
            config.style = style;
            config.items = { { .value = u8"one", .label = u8"one" }, { .value = u8"two", .label = u8"two" } };
            config.selected = u8"one";
            config.select = [](std::u8string_view) -> luil::input_action { return luil::make_app_action(0); };
            // 빈 글꼴 관리자는 글 폭을 0으로 재므로 칸이 받은 폭을 나눠 갖게 한다.
            config.width = luil::choice_width::fill;
            const luil::ui_tree tree { arranged(std::make_unique<luil::choice_group_element>(std::move(config)), { 0.0f, 0.0f, 400.0f, 100.0f }) };
            // 고른 라디오 칸의 고리·점도 채움 위에서는 짝 색이다. 고른 토글 칸은 hover 채움이 서지 않는다.
            if (style == luil::choice_style::radio)
                require_hover_pair(tree, { luil::ui_element_kind::choice, u8"one" });
            require_hover_pair(tree, { luil::ui_element_kind::choice, u8"two" });
        }
    }

    SECTION("a plain button with trailing text")
    {
        luil::text_button_config config {};
        config.text = u8"open";
        config.trailing_text = u8"ctrl";
        auto button { std::make_unique<luil::text_button_element>(subject, std::move(config)) };
        button->set_action(luil::ui_trigger::left_click, nothing());
        const luil::ui_tree tree { arranged(std::move(button), { 0.0f, 0.0f, 300.0f, 56.0f }) };
        require_hover_pair(tree, subject);
    }

    SECTION("a dropdown")
    {
        luil::dropdown_config config {};
        config.owner = u8"font";
        config.text = u8"mono";
        config.toggle = nothing();
        const luil::ui_tree tree { arranged(std::make_unique<luil::dropdown_element>(std::move(config)), { 0.0f, 0.0f, 300.0f, 56.0f }) };
        require_hover_pair(tree, { luil::ui_element_kind::dropdown, u8"font" });
    }

    SECTION("a date field")
    {
        luil::date_field_config config {};
        config.owner = u8"due";
        config.value = day_of(9);
        config.set_open = [](bool) -> luil::input_action { return luil::make_app_action(0); };
        const luil::ui_tree tree { arranged(std::make_unique<luil::date_field_element>(std::move(config)), { 0.0f, 0.0f, 300.0f, 56.0f }) };
        require_hover_pair(tree, { luil::ui_element_kind::date_field, u8"due" });
    }

    SECTION("a color field")
    {
        luil::color_field_config config {};
        config.owner = u8"ink";
        config.value = { 120.0f, 1.0f, 1.0f, 1.0f };
        config.set_open = [](bool) -> luil::input_action { return luil::make_app_action(0); };
        const luil::ui_tree tree { arranged(std::make_unique<luil::color_field_element>(std::move(config)), { 0.0f, 0.0f, 300.0f, 56.0f }) };
        require_hover_pair(tree, { luil::ui_element_kind::color_field, u8"ink" });
    }

    SECTION("a calendar day that is today")
    {
        luil::calendar_config config {};
        config.owner = u8"cal";
        config.cursor = day_of(9);
        config.today = day_of(9);
        config.select = [](std::chrono::year_month_day) -> luil::input_action { return luil::make_app_action(0); };
        const luil::ui_tree tree { luil::make_arranged_tree(std::make_unique<luil::calendar_element>(std::move(config)), { 0.0f, 0.0f, 450.0f, 500.0f }, raster_scale, {}, &desktop_metrics()) };
        const luil::high_contrast_colors colors { system_colors() };
        const luil::ui_element_id id { luil::calendar_element::day_id(u8"cal", day_of(9)) };
        const luil::ui_element* const day { tree.find(id) };
        REQUIRE(day != nullptr);
        luil::interaction_snapshot interaction {};
        interaction.hovered = id;
        luil::testing::raster_frame frame { 460, 520, luil::high_contrast_palette_for(colors), raster_scale };
        frame.set_theme(luil::color_theme::high_contrast);
        frame.set_typeface(block_typeface());
        frame.draw(tree, interaction);
        const luil::rect_f area { inner(day->bounds(), 3.0f) };
        REQUIRE(frame.count_color(area, colors.highlight_background) > 0);
        CHECK(frame.count_color(area, colors.highlight_foreground) > 0);
        CHECK(frame.count_color(area, colors.window_foreground) == 0);
        CHECK(frame.count_color(area, colors.emphasis) == 0);
    }

    SECTION("a soft danger button")
    {
        luil::text_button_config config {};
        config.text = u8"drop";
        config.trailing_text = u8"ctrl";
        config.visual = luil::text_button_visual::danger;
        auto button { std::make_unique<luil::text_button_element>(subject, std::move(config)) };
        button->set_action(luil::ui_trigger::left_click, nothing());
        const luil::ui_tree tree { arranged(std::move(button), { 0.0f, 0.0f, 300.0f, 56.0f }) };
        require_hover_pair(tree, subject);
    }
}

TEST_CASE("The soft danger button label reads the role of its state", "[ui][raster][danger]")
{
    constexpr luil::ui_color third_marker { luil::make_ui_color(0, 0, 255) };
    luil::ui_color_palette palette { luil::color_palette_for(luil::color_theme::dark) };
    palette.danger_button_foreground = marker;
    palette.danger_button_hover_foreground = second_marker;
    palette.danger_button_pressed_foreground = third_marker;
    const luil::rect_f slot { 0.0f, 0.0f, 300.0f, 56.0f };
    luil::text_button_config config {};
    config.text = u8"drop";
    config.visual = luil::text_button_visual::danger;
    auto button { std::make_unique<luil::text_button_element>(subject, std::move(config)) };
    button->set_action(luil::ui_trigger::left_click, nothing());
    const luil::ui_tree tree { arranged(std::move(button), slot) };
    luil::interaction_snapshot hovering {};
    hovering.hovered = subject;
    luil::interaction_snapshot pressing {};
    pressing.pressed = subject;

    CHECK(draw_tree(tree, palette, luil::color_theme::dark, {}).count_color(slot, marker) > 0);
    CHECK(draw_tree(tree, palette, luil::color_theme::dark, hovering).count_color(slot, second_marker) > 0);
    CHECK(draw_tree(tree, palette, luil::color_theme::dark, pressing).count_color(slot, third_marker) > 0);

    // 합성 없이 손으로 채워 역할이 빈 팔레트는 오류색으로 그린다.
    palette.danger_button_foreground = 0;
    palette.danger_button_hover_foreground = 0;
    palette.danger_button_pressed_foreground = 0;
    palette.error_accent = marker;
    CHECK(draw_tree(tree, palette, luil::color_theme::dark, {}).count_color(slot, marker) > 0);
    CHECK(draw_tree(tree, palette, luil::color_theme::dark, hovering).count_color(slot, marker) > 0);
    CHECK(draw_tree(tree, palette, luil::color_theme::dark, pressing).count_color(slot, marker) > 0);
}

TEST_CASE("High contrast outlines the progress and slider tracks", "[ui][raster][high-contrast]")
{
    const luil::high_contrast_colors colors { system_colors() };
    const luil::ui_color_palette contrast { luil::high_contrast_palette_for(colors) };
    luil::ui_color_palette dark { luil::color_palette_for(luil::color_theme::dark) };
    dark.control_border = marker;
    const luil::rect_f slot { 20.0f, 20.0f, 200.0f, 48.0f };

    SECTION("progress")
    {
        const luil::ui_tree tree { arranged(std::make_unique<luil::progress_element>(subject, luil::progress_config {}), slot) };
        const luil::testing::raster_frame outlined { draw_tree(tree, contrast, luil::color_theme::high_contrast, {}) };
        CHECK(outlined.count_color(slot, colors.window_foreground) > 0);
        const luil::testing::raster_frame plain { draw_tree(tree, dark, luil::color_theme::dark, {}) };
        CHECK(plain.count_color(slot, marker) > 0);
    }

    SECTION("slider")
    {
        const luil::ui_tree tree { arranged(std::make_unique<luil::slider_element>(subject, luil::slider_config {}), slot) };
        const luil::testing::raster_frame outlined { draw_tree(tree, contrast, luil::color_theme::high_contrast, {}) };
        CHECK(outlined.count_color(slot, colors.window_foreground) > 0);
        const luil::testing::raster_frame plain { draw_tree(tree, dark, luil::color_theme::dark, {}) };
        CHECK(plain.count_color(slot, marker) > 0);
    }
}

TEST_CASE("High contrast draws scroll thumbs without alpha", "[ui][raster][high-contrast]")
{
    const luil::high_contrast_colors colors { system_colors() };
    const luil::ui_color_palette contrast { luil::high_contrast_palette_for(colors) };

    SECTION("a scrollbar")
    {
        luil::scrollbar_config config {};
        config.scroll = [](float) -> luil::input_action { return luil::make_app_action(0); };
        config.content_height = 400.0f;
        config.viewport_height = 90.0f;
        const luil::rect_f slot { 0.0f, 0.0f, 24.0f, 180.0f };
        const luil::ui_tree tree { arranged(std::make_unique<luil::scrollbar_element>(subject, std::move(config)), slot) };
        const luil::testing::raster_frame resting { draw_tree(tree, contrast, luil::color_theme::high_contrast, {}) };
        CHECK(resting.count_color(slot, colors.window_foreground) > 0);
        luil::interaction_snapshot hovering {};
        hovering.hovered = subject;
        const luil::testing::raster_frame hovered { draw_tree(tree, contrast, luil::color_theme::high_contrast, hovering) };
        CHECK(hovered.count_color(slot, colors.highlight_background) > 0);
        CHECK(hovered.count_color(slot, colors.window_foreground) == 0);
    }

    SECTION("the position mark of an overflowing menu")
    {
        luil::menu_config config {};
        config.border = false;
        config.maximum_height = 60.0f;
        for (const char8_t* const key : { u8"a", u8"b", u8"c", u8"d", u8"e" })
            config.items.push_back({ .key = key });
        const luil::rect_f slot { 0.0f, 0.0f, 200.0f, 120.0f };
        const luil::ui_tree tree { arranged(std::make_unique<luil::menu_element>(std::move(config)), slot) };
        const luil::testing::raster_frame frame { draw_tree(tree, contrast, luil::color_theme::high_contrast, {}) };
        CHECK(frame.count_color({ slot.width - 10.0f, 0.0f, 10.0f, slot.height }, colors.window_foreground) > 0);
    }
}

namespace {
    // 글리프 코드 자리까지 닿는 같은 모양의 글꼴이다. 글리프의 색을 보려면 codicon 자리에 싣는다.
    [[nodiscard]] sk_sp<SkTypeface> block_glyph_typeface()
    {
        SkFontMetrics metrics {};
        metrics.fAscent = -0.8f;
        metrics.fDescent = 0.2f;
        const SkPath block { SkPath::Rect(SkRect::MakeLTRB(0.05f, -0.65f, 0.45f, 0.0f)) };
        SkCustomTypefaceBuilder builder {};
        builder.setMetrics(metrics);
        for (int glyph = 0xea60; glyph < 0xed00; ++glyph)
            builder.setGlyph(static_cast<SkGlyphID>(glyph), 0.5f, block);

        return builder.detach();
    }

    // 위로는 흘렀고 아래로는 끝까지 흘린 창의 가장자리를 그린다.
    class scrolled_edges final : public luil::ui_element
    {
    public:
        scrolled_edges()
            : luil::ui_element { { luil::application_element_kind(0) } }
        {
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
        }

        void draw(luil::draw_context& context, const luil::interaction_snapshot&) const override
        {
            luil::draw_scroll_edges(context, bounds(), 100.0f, 100.0f, { .shadows = true });
        }
    };

    // `hovered`에 포인터를 올린 고대비 그림이다. 글과 글리프를 모두 그린다.
    [[nodiscard]] luil::testing::raster_frame hovered_high_contrast(const luil::ui_tree& tree, const luil::ui_element_id& hovered)
    {
        luil::interaction_snapshot interaction {};
        interaction.hovered = hovered;
        luil::testing::raster_frame frame { frame_width, frame_height, luil::high_contrast_palette_for(system_colors()), raster_scale };
        frame.set_theme(luil::color_theme::high_contrast);
        frame.set_typeface(block_typeface());
        frame.set_codicon_typeface(block_glyph_typeface());
        frame.draw(tree, interaction);
        return frame;
    }

    // `shown`의 자리는 채움이 highlight이고 그 위에는 창 글자색도 hotlight도 남지 않는다. `require_hover_pair`와 같은
    // 규칙이고, 올리는 것과 보는 것이 다를 수 있다.
    void require_pair_within(const luil::ui_tree& tree, const luil::testing::raster_frame& frame, const luil::ui_element_id& shown)
    {
        const luil::high_contrast_colors colors { system_colors() };
        const luil::ui_element* const element { tree.find(shown) };
        REQUIRE(element != nullptr);
        const luil::rect_f area { inner(element->bounds(), 4.0f) };
        CHECK(frame.count_color(area, colors.highlight_foreground) > 0);
        CHECK(frame.count_color(area, colors.window_foreground) == 0);
        CHECK(frame.count_color(area, colors.emphasis) == 0);
    }

    void require_row_pair(const luil::ui_tree& tree, const luil::ui_element_id& id)
    {
        const luil::testing::raster_frame frame { hovered_high_contrast(tree, id) };
        const luil::ui_element* const element { tree.find(id) };
        REQUIRE(element != nullptr);
        REQUIRE(frame.count_color(inner(element->bounds(), 4.0f), system_colors().highlight_background) > 0);
        require_pair_within(tree, frame, id);
    }
}

TEST_CASE("A disabled calendar uses the disabled ink instead of fading", "[ui][raster][calendar][high-contrast]")
{
    for (const bool high_contrast : { false, true })
    {
        CAPTURE(high_contrast);
        const luil::ui_color_palette palette {
            high_contrast ? luil::high_contrast_palette_for(system_colors()) : luil::color_palette_for(luil::color_theme::dark)
        };
        luil::calendar_config config {};
        config.owner = u8"cal";
        config.cursor = day_of(9);
        config.today = day_of(9);
        config.value = day_of(9);
        config.select = [](std::chrono::year_month_day) -> luil::input_action { return luil::make_app_action(0); };
        auto calendar { std::make_unique<luil::calendar_element>(std::move(config)) };
        calendar->set_enabled(false);
        const luil::ui_tree tree { luil::make_arranged_tree(std::move(calendar), { 0.0f, 0.0f, 450.0f, 500.0f }, raster_scale, {}, &desktop_metrics()) };
        luil::testing::raster_frame frame { 460, 520, palette, raster_scale };
        frame.set_theme(high_contrast ? luil::color_theme::high_contrast : luil::color_theme::dark);
        frame.set_typeface(block_typeface());
        frame.draw(tree, {});

        // 고른 날의 채움은 강조색이 아니라 비활성 글색이다. 고대비의 색은 불투명이라 그 색이 그대로 남는다 — 흐리는
        // 층이 있으면 남지 않는다.
        const luil::ui_element* const day { tree.find(luil::calendar_element::day_id(u8"cal", day_of(9))) };
        REQUIRE(day != nullptr);
        CHECK(frame.count_color(inner(day->bounds(), 3.0f), palette.accent) == 0);
        if (high_contrast)
            CHECK(frame.count_color(inner(day->bounds(), 8.0f), palette.disabled_foreground) > 0);
        // 달 제목·요일·날 숫자도 비활성 글색이다.
        const luil::rect_f all { 0.0f, 0.0f, 460.0f, 520.0f };
        CHECK(frame.count_color(all, palette.primary_foreground) == 0);
        CHECK(frame.count_color(all, palette.secondary_foreground) == 0);
    }
}

TEST_CASE("High contrast draws no translucent shadow and keeps an edge where the shadow was the only one", "[ui][raster][high-contrast]")
{
    const luil::ui_color_palette palette { luil::high_contrast_palette_for(system_colors()) };

    SECTION("a panel that floats on its shadow alone")
    {
        luil::panel_config config {};
        config.shadow = 0.5f;
        auto panel { std::make_unique<luil::panel_element>(luil::ui_element_id { luil::application_element_kind(0) }, std::move(config)) };
        const luil::ui_tree tree { arranged(std::move(panel), { 40.0f, 40.0f, 100.0f, 100.0f }) };
        const luil::testing::raster_frame frame { draw_tree(tree, palette, luil::color_theme::high_contrast, {}) };
        CHECK(frame.pixel_at(38, 90) == palette.window_background);
        CHECK(frame.pixel_at(90, 142) == palette.window_background);
        CHECK(frame.pixel_at(40, 90) == palette.control_border);
    }

    SECTION("scroll edge shadows become divider lines on the sides that still scroll")
    {
        const luil::rect_f slot { 0.0f, 0.0f, 100.0f, 100.0f };
        const luil::ui_tree tree { arranged(std::make_unique<scrolled_edges>(), slot) };
        const luil::testing::raster_frame frame { draw_tree(tree, palette, luil::color_theme::high_contrast, {}) };
        CHECK(frame.pixel_at(50, 0) == palette.divider);
        CHECK(frame.pixel_at(50, 6) == palette.window_background);
        CHECK(frame.pixel_at(50, 93) == palette.window_background);
        // 끝까지 흘린 아래쪽에는 선이 없다.
        CHECK(frame.pixel_at(50, 99) == palette.window_background);
    }
}

TEST_CASE("A folded breadcrumb without a button still draws the ellipsis", "[ui][raster][breadcrumb]")
{
    luil::breadcrumb_config config {};
    config.owner = u8"path";
    for (const char8_t* const key : { u8"first", u8"second", u8"third", u8"here" })
        config.segments.push_back({ .key = key, .label = key });
    config.navigate = [](const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
    const luil::rect_f slot { 0.0f, 0.0f, 90.0f, 28.0f };
    const luil::ui_tree tree { arranged(std::make_unique<luil::breadcrumb_element>(std::move(config)), slot) };
    REQUIRE(static_cast<const luil::breadcrumb_element&>(*tree.root()).collapsed() > 0u);
    REQUIRE(tree.find(luil::breadcrumb_collapsed_id(u8"path")) == nullptr);

    const luil::high_contrast_colors colors { system_colors() };
    luil::testing::raster_frame frame { frame_width, frame_height, luil::high_contrast_palette_for(colors), 1.0f };
    frame.set_theme(luil::color_theme::high_contrast);
    frame.set_codicon_typeface(block_glyph_typeface());
    frame.draw(tree, {});
    // 접은 자리(맨 앞 폭 24)에 바탕과 다른 점이 있다.
    const int plain { frame.count_color({ 0.0f, 0.0f, 24.0f, 28.0f }, colors.window_background) };
    REQUIRE(plain < 24 * 28);
}

TEST_CASE("High contrast draws rows, headers and tabs on a hover fill in the highlight pair", "[ui][raster][high-contrast]")
{
    const luil::rect_f slot { 0.0f, 0.0f, 400.0f, 160.0f };

    SECTION("a breadcrumb segment")
    {
        luil::breadcrumb_config config {};
        config.owner = u8"path";
        config.segments = { { .key = u8"root", .label = u8"root", .glyph = 0xeb06 }, { .key = u8"here", .label = u8"here" } };
        config.navigate = [](const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
        const luil::ui_tree tree { arranged(std::make_unique<luil::breadcrumb_element>(std::move(config)), { 0.0f, 0.0f, 400.0f, 56.0f }) };
        require_row_pair(tree, luil::breadcrumb_segment_id(u8"path", u8"root"));
    }

    SECTION("a group header")
    {
        luil::group_config config {};
        config.owner = u8"more";
        config.title = u8"more";
        config.collapsed = true;
        config.toggle = nothing();
        const luil::ui_tree tree { arranged(std::make_unique<luil::group_element>(std::move(config)), { 0.0f, 0.0f, 400.0f, 80.0f }) };
        require_row_pair(tree, { luil::ui_element_kind::group_header, u8"more" });
    }

    SECTION("a grouped list header")
    {
        luil::grouped_list_config config {};
        config.owner = u8"files";
        config.activate = [](const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
        std::vector<luil::list_group> groups {};
        groups.push_back({ .key = u8"today", .title = u8"today" });
        const luil::ui_tree tree { arranged(std::make_unique<luil::grouped_list_element>(std::move(config), std::move(groups)), slot) };
        require_row_pair(tree, { luil::ui_element_kind::list_header, u8"today" });
    }

    SECTION("a list row with a gripper, a triangle and an icon")
    {
        luil::list_config config {};
        config.owner = u8"files";
        config.items = { { .key = u8"src", .label = u8"src", .icon = 0xea83, .expansion = luil::list_expansion::collapsed } };
        config.select = [](const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
        config.toggle = [](const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
        config.reorder = [](const std::u8string&, const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
        const luil::ui_tree tree { arranged(std::make_unique<luil::list_element>(std::move(config)), slot) };
        const luil::ui_element_id row { luil::ui_element_kind::list_row, u8"src" };
        require_row_pair(tree, row);
        const luil::testing::raster_frame frame { hovered_high_contrast(tree, row) };
        const luil::ui_element* const triangle { tree.find({ luil::ui_element_kind::list_expander, u8"src" }) };
        REQUIRE(triangle != nullptr);
        CHECK(frame.count_color(triangle->bounds(), system_colors().highlight_foreground) > 0);
    }

    SECTION("a virtual list row with a triangle")
    {
        luil::virtual_list_config config {};
        config.owner = u8"tree";
        config.items = { { .key = u8"src", .label = u8"src", .expansion = luil::list_expansion::collapsed } };
        config.select = [](const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
        config.set_expanded = [](const std::u8string&, bool) -> luil::input_action { return luil::make_app_action(0); };
        const luil::ui_tree tree { arranged(std::make_unique<luil::virtual_list_element>(std::move(config)), slot) };
        const luil::ui_element_id row { luil::virtual_list_row_id(u8"tree", u8"src") };
        require_row_pair(tree, row);
        const luil::testing::raster_frame frame { hovered_high_contrast(tree, row) };
        const luil::ui_element* const triangle { tree.find(luil::virtual_list_expander_id(u8"tree", u8"src")) };
        REQUIRE(triangle != nullptr);
        CHECK(frame.count_color(triangle->bounds(), system_colors().highlight_foreground) > 0);
    }

    SECTION("a table header cell and a table row with a triangle")
    {
        luil::table_config config {};
        config.owner = u8"table";
        config.columns = { { .key = u8"name", .header = u8"name", .width = 150.0f, .sort = luil::sort_direction::ascending } };
        config.rows.items = { { .key = u8"src", .label = u8"src", .expansion = luil::list_expansion::collapsed } };
        config.rows.select = [](const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
        config.rows.set_expanded = [](const std::u8string&, bool) -> luil::input_action { return luil::make_app_action(0); };
        config.tree_column = u8"name";
        config.cell_text = [](const luil::virtual_list_item& row, std::size_t, const luil::table_column&) { return row.label; };
        config.sort_request = [](const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
        const luil::ui_tree tree { arranged(std::make_unique<luil::table_element>(std::move(config)), slot) };
        require_row_pair(tree, { luil::ui_element_kind::table_header_cell, u8"table\u001fname" });

        const luil::ui_element_id row { luil::virtual_list_row_id(u8"table", u8"src") };
        require_row_pair(tree, row);
        const luil::testing::raster_frame frame { hovered_high_contrast(tree, row) };
        const luil::ui_element* const triangle { tree.find({ luil::ui_element_kind::table_expander, u8"table\u001fsrc" }) };
        REQUIRE(triangle != nullptr);
        CHECK(frame.count_color(triangle->bounds(), system_colors().highlight_foreground) > 0);
    }

    SECTION("tabs with an icon, a dot and a close button")
    {
        luil::tab_bar_config config {};
        config.owner = u8"tabs";
        config.items = {
            { .key = u8"a", .label = u8"a", .icon = 0xea83, .closable = true, .badge = luil::tab_badge {} },
            { .key = u8"b", .label = u8"b", .closable = true, .indicator = luil::tab_indicator { .kind = luil::tab_indicator_kind::ring } },
            { .key = u8"c", .label = u8"c" },
        };
        config.selected = u8"c";
        config.tab_width = 66.0f;
        config.select = [](const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
        config.close = [](const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
        const luil::ui_tree tree { arranged(std::make_unique<luil::tab_bar_element>(std::move(config)), { 0.0f, 0.0f, 460.0f, 70.0f }) };
        require_row_pair(tree, { luil::ui_element_kind::tab, u8"a" });
        require_row_pair(tree, { luil::ui_element_kind::tab, u8"b" });
    }

    SECTION("the button that opens the tabs that do not fit")
    {
        luil::tab_bar_config config {};
        config.owner = u8"tabs";
        for (const char8_t* const key : { u8"a", u8"b", u8"c", u8"d" })
            config.items.push_back({ .key = key, .label = key });
        config.selected = u8"a";
        config.tab_width = 100.0f;
        config.overflow = nothing();
        const luil::ui_tree tree { arranged(std::make_unique<luil::tab_bar_element>(std::move(config)), { 0.0f, 0.0f, 400.0f, 70.0f }) };
        require_row_pair(tree, { luil::ui_element_kind::tab_overflow, u8"tabs" });
    }
}

namespace {
    // `target`에 놓으려고 끄는 중이다. 포인터는 그 위에 있고, 따라다니는 상자는 보는 자리와 겹치지 않게 아래로 뺀다.
    [[nodiscard]] luil::interaction_snapshot dropping_on(const luil::ui_element_id& target)
    {
        luil::interaction_snapshot interaction {};
        interaction.hovered = target;
        luil::drag_visual drag {};
        drag.payload.dragged_owner = u8"elsewhere";
        drag.hovered_drop_target = target;
        drag.x = 200.0f;
        drag.y = 130.0f;
        interaction.drag = drag;
        return interaction;
    }

    [[nodiscard]] luil::testing::raster_frame draw_with_glyphs(
        const luil::ui_tree& tree, const luil::ui_color_palette& palette, const luil::color_theme theme, const luil::interaction_snapshot& interaction)
    {
        luil::testing::raster_frame frame { frame_width, frame_height, palette, raster_scale };
        frame.set_theme(theme);
        frame.set_typeface(block_typeface());
        frame.set_codicon_typeface(block_glyph_typeface());
        frame.draw(tree, interaction);
        return frame;
    }

    // 놓을 자리로 선 `id`의 글과 글리프가 고대비에서는 highlight의 짝이고, 그 밖의 테마에서는 짝 색을 쓰지 않는다.
    void require_drop_pair(const luil::ui_tree& tree, const luil::ui_element_id& id)
    {
        const luil::high_contrast_colors colors { system_colors() };
        const luil::ui_element* const element { tree.find(id) };
        REQUIRE(element != nullptr);
        const luil::rect_f area { inner(element->bounds(), 4.0f) };
        const luil::testing::raster_frame contrast { draw_with_glyphs(tree, luil::high_contrast_palette_for(colors), luil::color_theme::high_contrast, dropping_on(id)) };
        REQUIRE(contrast.count_color(area, colors.highlight_background) > 0);
        require_pair_within(tree, contrast, id);

        // 옅은 알파 채움 위에서는 쉼의 색이 그대로 읽힌다.
        for (const luil::color_theme theme : { luil::color_theme::dark, luil::color_theme::light })
        {
            CAPTURE(static_cast<int>(theme));
            luil::ui_color_palette palette { luil::color_palette_for(theme) };
            palette.button_hover_foreground = marker;
            CHECK(draw_with_glyphs(tree, palette, theme, dropping_on(id)).count_color(area, marker) == 0);
        }
    }
}

TEST_CASE("High contrast draws rows and tabs on a drop target fill in the highlight pair", "[ui][raster][high-contrast][drop-target]")
{
    const luil::rect_f slot { 0.0f, 0.0f, 400.0f, 120.0f };
    const luil::high_contrast_colors colors { system_colors() };
    const luil::ui_color_palette contrast { luil::high_contrast_palette_for(colors) };

    SECTION("list rows with a gripper, a triangle and an icon")
    {
        luil::list_config config {};
        config.owner = u8"files";
        config.items = {
            { .key = u8"src", .label = u8"src", .icon = 0xea83, .expansion = luil::list_expansion::collapsed },
            { .key = u8"doc", .label = u8"doc", .icon = 0xea83, .expansion = luil::list_expansion::collapsed },
        };
        config.selected = u8"doc";
        config.select = [](const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
        config.toggle = [](const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
        config.reorder = [](const std::u8string&, const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
        const luil::ui_tree tree { arranged(std::make_unique<luil::list_element>(std::move(config)), slot) };
        // 놓을 자리의 채움은 고른 행에도 선다.
        for (const char8_t* const key : { u8"src", u8"doc" })
        {
            const luil::ui_element_id row { luil::ui_element_kind::list_row, key };
            require_drop_pair(tree, row);
            const luil::ui_element* const triangle { tree.find({ luil::ui_element_kind::list_expander, key }) };
            REQUIRE(triangle != nullptr);
            const luil::testing::raster_frame frame { draw_with_glyphs(tree, contrast, luil::color_theme::high_contrast, dropping_on(row)) };
            CHECK(frame.count_color(triangle->bounds(), colors.highlight_foreground) > 0);
        }
    }

    SECTION("virtual list rows with a triangle and the cursor")
    {
        luil::virtual_list_config config {};
        config.owner = u8"tree";
        config.items = {
            { .key = u8"src", .label = u8"src", .expansion = luil::list_expansion::collapsed },
            { .key = u8"doc", .label = u8"doc", .expansion = luil::list_expansion::collapsed },
        };
        config.selected = u8"doc";
        config.cursor = u8"src";
        config.select = [](const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
        config.set_expanded = [](const std::u8string&, bool) -> luil::input_action { return luil::make_app_action(0); };
        const luil::ui_tree tree { arranged(std::make_unique<luil::virtual_list_element>(std::move(config)), slot) };
        for (const char8_t* const key : { u8"src", u8"doc" })
        {
            const luil::ui_element_id row { luil::virtual_list_row_id(u8"tree", key) };
            require_drop_pair(tree, row);
            const luil::ui_element* const triangle { tree.find(luil::virtual_list_expander_id(u8"tree", key)) };
            REQUIRE(triangle != nullptr);
            const luil::testing::raster_frame frame { draw_with_glyphs(tree, contrast, luil::color_theme::high_contrast, dropping_on(row)) };
            CHECK(frame.count_color(triangle->bounds(), colors.highlight_foreground) > 0);
        }

        // 채움이 행 전체라 커서 테도 그 위에 선다. 초점 색은 채움과 같은 highlight다.
        const luil::ui_element* const row { tree.find(luil::virtual_list_row_id(u8"tree", u8"src")) };
        REQUIRE(row != nullptr);
        luil::interaction_snapshot focused { dropping_on(row->id()) };
        focused.focused = { luil::ui_element_kind::virtual_list, u8"tree" };
        focused.focus_visible = true;
        const luil::testing::raster_frame frame { draw_with_glyphs(tree, contrast, luil::color_theme::high_contrast, focused) };
        const luil::rect_f side { row->bounds().x, row->bounds().y + 8.0f, 4.0f, row->bounds().height - 16.0f };
        CHECK(frame.count_color(side, colors.highlight_foreground) > 0);
    }

    SECTION("content the app builds for a row keeps its own colors")
    {
        luil::virtual_list_config config {};
        config.owner = u8"tree";
        config.items = { { .key = u8"src", .label = u8"src", .expansion = luil::list_expansion::collapsed } };
        config.select = [](const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
        config.set_expanded = [](const std::u8string&, bool) -> luil::input_action { return luil::make_app_action(0); };
        config.build_row = [](const luil::virtual_list_item& item, std::size_t, bool) -> std::unique_ptr<luil::ui_element> {
            return std::make_unique<luil::label_element>(luil::ui_element_id { luil::application_element_kind(0), item.key }, luil::label_config { .text = item.label });
        };
        const luil::ui_tree tree { arranged(std::make_unique<luil::virtual_list_element>(std::move(config)), slot) };
        const luil::ui_element* const label { tree.find({ luil::application_element_kind(0), u8"src" }) };
        const luil::ui_element* const triangle { tree.find(luil::virtual_list_expander_id(u8"tree", u8"src")) };
        REQUIRE(label != nullptr);
        REQUIRE(triangle != nullptr);
        const luil::testing::raster_frame frame { draw_with_glyphs(tree, contrast, luil::color_theme::high_contrast, dropping_on(luil::virtual_list_row_id(u8"tree", u8"src"))) };
        CHECK(frame.count_color(inner(label->bounds(), 4.0f), colors.window_foreground) > 0);
        CHECK(frame.count_color(triangle->bounds(), colors.highlight_foreground) > 0);
    }

    SECTION("tabs of every shape with an icon, a mark and a close button")
    {
        for (const luil::tab_bar_variant variant : { luil::tab_bar_variant::underline, luil::tab_bar_variant::connected, luil::tab_bar_variant::flat })
        {
            CAPTURE(static_cast<int>(variant));
            luil::tab_bar_config config {};
            config.owner = u8"tabs";
            config.style = luil::tab_bar_style { .variant = variant, .indicator_placement = luil::tab_indicator_placement::icon_corner };
            config.items = {
                { .key = u8"a", .label = u8"a", .icon = 0xea83, .closable = true, .indicator = luil::tab_indicator { .kind = luil::tab_indicator_kind::ring } },
                { .key = u8"b", .label = u8"b", .icon = 0xea83, .closable = true, .indicator = luil::tab_indicator { .kind = luil::tab_indicator_kind::ring } },
            };
            config.selected = u8"b";
            config.tab_width = 100.0f;
            config.select = [](const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
            config.close = [](const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
            config.reorder = [](const std::u8string&, const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
            const luil::ui_tree tree { arranged(std::make_unique<luil::tab_bar_element>(std::move(config)), { 0.0f, 0.0f, 460.0f, 70.0f }) };
            for (const char8_t* const key : { u8"a", u8"b" })
            {
                const luil::ui_element_id tab { luil::ui_element_kind::tab, key };
                require_drop_pair(tree, tab);
                // 아이콘 모서리 표시의 테는 표시를 받치는 채움의 색이다. 탭 바탕색이면 짝 색의 표시가 그 위에서 묻힌다.
                //  - 포인터의 hover가 다른 요소에 남아 있어도 같다.
                const luil::rect_f box { tree.find(tab)->bounds() };
                // 아이콘과 표시만 드는 자리다. 이어진 모양의 채움은 둥근 판이라 그 모서리를 비킨다.
                const luil::rect_f icon { box.x + 24.0f, box.y + 26.0f, 32.0f, 26.0f };
                luil::interaction_snapshot elsewhere { dropping_on(tab) };
                elsewhere.hovered = {};
                for (const luil::interaction_snapshot& interaction : { dropping_on(tab), elsewhere })
                {
                    const luil::testing::raster_frame frame { draw_with_glyphs(tree, contrast, luil::color_theme::high_contrast, interaction) };
                    CHECK(frame.count_color(icon, colors.highlight_foreground) > 0);
                    CHECK(frame.count_color(icon, colors.window_background) == 0);
                }
            }
        }
    }
}

TEST_CASE("Row and cell cursor outlines use the focus ring color", "[ui][raster][focus]")
{
    const luil::rect_f slot { 0.0f, 0.0f, 400.0f, 160.0f };
    // 강조색과 초점 색이 갈리는 팔레트다. 테가 어느 역할로 섰는지 안다.
    luil::ui_color_palette palette { luil::color_palette_for(luil::color_theme::dark) };
    palette.accent = second_marker;
    palette.focus_ring = marker;

    const auto focused = [](const char8_t* const owner) {
        luil::interaction_snapshot interaction {};
        interaction.focused = { luil::ui_element_kind::virtual_list, owner };
        interaction.focus_visible = true;
        return interaction;
    };

    SECTION("a virtual list row")
    {
        luil::virtual_list_config config {};
        config.owner = u8"tree";
        config.items = { { .key = u8"src", .label = u8"src" } };
        config.cursor = u8"src";
        config.select = [](const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
        const luil::ui_tree tree { arranged(std::make_unique<luil::virtual_list_element>(std::move(config)), slot) };
        const luil::ui_element* const row { tree.find(luil::virtual_list_row_id(u8"tree", u8"src")) };
        REQUIRE(row != nullptr);
        const luil::testing::raster_frame frame { draw_tree(tree, palette, luil::color_theme::dark, focused(u8"tree")) };
        CHECK(frame.count_color(row->bounds(), marker) > 0);
        CHECK(frame.count_color(row->bounds(), second_marker) == 0);
    }

    SECTION("a table cell")
    {
        luil::table_config config {};
        config.owner = u8"table";
        config.columns = { { .key = u8"name", .header = u8"name", .width = 150.0f } };
        config.rows.items = { { .key = u8"src", .label = u8"src" } };
        config.rows.cursor = u8"src";
        config.rows.select = [](const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
        config.cell_column = u8"name";
        config.cell_text = [](const luil::virtual_list_item& row, std::size_t, const luil::table_column&) { return row.label; };
        const luil::ui_tree tree { arranged(std::make_unique<luil::table_element>(std::move(config)), slot) };
        const luil::ui_element* const row { tree.find(luil::virtual_list_row_id(u8"table", u8"src")) };
        REQUIRE(row != nullptr);
        const luil::testing::raster_frame frame { draw_tree(tree, palette, luil::color_theme::dark, focused(u8"table")) };
        CHECK(frame.count_color(row->bounds(), marker) > 0);
        CHECK(frame.count_color(row->bounds(), second_marker) == 0);

        // 고대비의 hover 채움은 초점 색과 같은 highlight라 테는 짝 색이다.
        luil::interaction_snapshot hovering { focused(u8"table") };
        hovering.hovered = row->id();
        const luil::high_contrast_colors colors { system_colors() };
        const luil::testing::raster_frame contrast { draw_tree(tree, luil::high_contrast_palette_for(colors), luil::color_theme::high_contrast, hovering) };
        // 테는 칸의 왼쪽 끝에서 두 논리 픽셀 안에 선다. 글은 그 안에 없다.
        const luil::rect_f side { row->bounds().x, row->bounds().y + 8.0f, 4.0f, row->bounds().height - 16.0f };
        CHECK(contrast.count_color(side, colors.highlight_foreground) > 0);
    }

    SECTION("a table header cell")
    {
        luil::table_config config {};
        config.owner = u8"table";
        config.columns = { { .key = u8"name", .header = u8"name", .width = 150.0f } };
        config.rows.items = { { .key = u8"src", .label = u8"src" } };
        config.sort_request = [](const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
        config.header_column = u8"name";
        config.move_header_column = [](const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
        const luil::ui_tree tree { arranged(std::make_unique<luil::table_element>(std::move(config)), slot) };
        const luil::ui_element* const header { tree.find({ luil::ui_element_kind::table_header_cell, u8"table\u001fname" }) };
        REQUIRE(header != nullptr);
        // 테는 칸의 왼쪽 끝에서 두 논리 픽셀 안에 선다. 글은 그 안에 없다.
        const luil::rect_f side { header->bounds().x, header->bounds().y + 8.0f, 4.0f, header->bounds().height - 16.0f };
        const luil::testing::raster_frame frame { draw_tree(tree, palette, luil::color_theme::dark, focused(u8"table")) };
        CHECK(frame.count_color(side, marker) > 0);

        // 정렬하는 칸에 포인터가 오르면 고대비의 채움이 초점 색과 같다.
        luil::interaction_snapshot hovering { focused(u8"table") };
        hovering.hovered = header->id();
        const luil::high_contrast_colors colors { system_colors() };
        const luil::testing::raster_frame contrast { draw_tree(tree, luil::high_contrast_palette_for(colors), luil::color_theme::high_contrast, hovering) };
        CHECK(contrast.count_color(side, colors.highlight_foreground) > 0);
    }
}

TEST_CASE("High contrast keeps the trailing text of a filled button readable", "[ui][raster][high-contrast]")
{
    // 고대비의 보조 글자색은 창 글자색이라 라벨과 겹칠 수 있다. 따로 칠해 꼬리 글에 남았는지만 본다.
    luil::ui_color_palette palette { luil::high_contrast_palette_for(system_colors()) };
    palette.secondary_foreground = marker;

    struct subject_button
    {
        luil::text_button_visual visual { luil::text_button_visual::normal };
        bool default_button { false };
    };

    const subject_button kinds[] {
        { luil::text_button_visual::accent, false },
        { luil::text_button_visual::accent, true },
        { luil::text_button_visual::danger, false },
    };
    for (const subject_button& kind : kinds)
    {
        luil::text_button_config config {};
        config.text = u8"go";
        config.trailing_text = u8"ctrl";
        config.visual = kind.visual;
        config.default_button = kind.default_button;
        auto button { std::make_unique<luil::text_button_element>(subject, std::move(config)) };
        button->set_action(luil::ui_trigger::left_click, nothing());
        const luil::rect_f slot { 0.0f, 0.0f, 300.0f, 56.0f };
        const luil::ui_tree tree { arranged(std::move(button), slot) };
        luil::interaction_snapshot hovering {};
        hovering.hovered = subject;
        for (const luil::interaction_snapshot& interaction : { luil::interaction_snapshot {}, hovering })
        {
            const luil::testing::raster_frame frame { draw_tree(tree, palette, luil::color_theme::high_contrast, interaction) };
            CHECK(frame.count_color(inner(slot, 4.0f), marker) == 0);
        }
    }
}

TEST_CASE("Disabled fields draw their hint and glyph in the disabled color", "[ui][raster][disabled]")
{
    luil::ui_color_palette palette { luil::color_palette_for(luil::color_theme::dark) };
    palette.disabled_foreground = marker;
    palette.placeholder_foreground = second_marker;
    const luil::rect_f slot { 0.0f, 0.0f, 300.0f, 56.0f };

    SECTION("the one line field")
    {
        for (const bool enabled : { true, false })
        {
            luil::text_input_config config {};
            config.placeholder = u8"search";
            config.leading_glyph = U'q';
            auto field { std::make_unique<luil::text_input_element>(subject, luil::text_input_view {}, std::move(config)) };
            field->set_enabled(enabled);
            const luil::ui_tree tree { arranged(std::move(field), slot) };
            const luil::testing::raster_frame frame { draw_tree(tree, palette, luil::color_theme::dark, {}) };
            CHECK((frame.count_color(slot, second_marker) > 0) == enabled);
            CHECK((frame.count_color(slot, marker) > 0) == (enabled == false));
        }
    }

    SECTION("the multiline field")
    {
        for (const bool enabled : { true, false })
        {
            luil::text_area_config config {};
            config.placeholder = u8"memo";
            auto field { std::make_unique<luil::text_area_element>(subject, luil::text_input_view {}, std::move(config)) };
            field->set_enabled(enabled);
            const luil::rect_f tall { 0.0f, 0.0f, 300.0f, 120.0f };
            const luil::ui_tree tree { arranged(std::move(field), tall) };
            const luil::testing::raster_frame frame { draw_tree(tree, palette, luil::color_theme::dark, {}) };
            CHECK((frame.count_color(tall, second_marker) > 0) == enabled);
            CHECK((frame.count_color(tall, marker) > 0) == (enabled == false));
        }
    }

    SECTION("an empty dropdown and date field")
    {
        luil::dropdown_config dropdown {};
        dropdown.owner = u8"font";
        dropdown.placeholder = u8"font";
        auto closed { std::make_unique<luil::dropdown_element>(std::move(dropdown)) };
        closed->set_enabled(false);
        CHECK(draw_tree(arranged(std::move(closed), slot), palette, luil::color_theme::dark, {}).count_color(slot, marker) > 0);

        luil::date_field_config date {};
        date.owner = u8"due";
        date.placeholder = u8"due";
        auto field { std::make_unique<luil::date_field_element>(std::move(date)) };
        field->set_enabled(false);
        CHECK(draw_tree(arranged(std::move(field), slot), palette, luil::color_theme::dark, {}).count_color(slot, marker) > 0);
    }
}

TEST_CASE("Link text reads the link role", "[ui][raster][link]")
{
    luil::ui_color_palette palette { luil::color_palette_for(luil::color_theme::dark) };
    palette.link_foreground = marker;
    palette.primary_foreground = second_marker;
    const luil::rect_f slot { 0.0f, 0.0f, 300.0f, 56.0f };

    SECTION("a link button takes the body color while hovered")
    {
        luil::text_button_config config {};
        config.text = u8"more";
        config.visual = luil::text_button_visual::link;
        auto button { std::make_unique<luil::text_button_element>(subject, std::move(config)) };
        button->set_action(luil::ui_trigger::left_click, nothing());
        const luil::ui_tree tree { arranged(std::move(button), slot) };
        const luil::testing::raster_frame resting { draw_tree(tree, palette, luil::color_theme::dark, {}) };
        CHECK(resting.count_color(slot, marker) > 0);
        luil::interaction_snapshot hovering {};
        hovering.hovered = subject;
        const luil::testing::raster_frame hovered { draw_tree(tree, palette, luil::color_theme::dark, hovering) };
        CHECK(hovered.count_color(slot, second_marker) > 0);
        CHECK(hovered.count_color(slot, marker) == 0);
    }

    // 링크 조각은 배치가 잰 글 폭으로 선다. 빈 글꼴 관리자는 폭 0을 재므로 지은 글꼴의 폭(0.5 em)을 재는 측정기를 준다.
    const luil::text_measurer measurer { [](const std::u8string_view text, const float size) { return 0.5f * size * static_cast<float>(text.size()); } };

    SECTION("a link inside the one line field")
    {
        luil::text_input_view value {};
        value.text = u8"site";
        luil::text_input_config config {};
        config.links = std::make_shared<const std::vector<luil::text_link>>(std::vector<luil::text_link> { { 0, 4, u8"https://example.com" } });
        auto field { std::make_unique<luil::text_input_element>(subject, value, std::move(config)) };
        field->arrange({ .slot = slot, .scale = raster_scale, .measurer = &measurer });
        const luil::ui_tree tree { std::move(field) };
        const luil::testing::raster_frame frame { draw_tree(tree, palette, luil::color_theme::dark, {}) };
        CHECK(frame.count_color(slot, marker) > 0);
    }

    SECTION("a markdown link")
    {
        luil::markdown_config config {};
        config.text = u8"[site](https://example.com)";
        auto body { std::make_unique<luil::markdown_element>(subject, std::move(config)) };
        body->arrange({ .slot = slot, .scale = raster_scale, .measurer = &measurer });
        const luil::ui_tree tree { std::move(body) };
        const luil::testing::raster_frame frame { draw_tree(tree, palette, luil::color_theme::dark, {}) };
        CHECK(frame.count_color(slot, marker) > 0);
    }
}

TEST_CASE("The keyboard focus ring reads the focus ring role", "[ui][raster][focus-ring]")
{
    luil::ui_color_palette palette { luil::color_palette_for(luil::color_theme::dark) };
    palette.focus_ring = marker;
    luil::text_button_config config {};
    config.text = u8"open";
    auto button { std::make_unique<luil::text_button_element>(subject, std::move(config)) };
    button->set_action(luil::ui_trigger::left_click, nothing());
    const luil::ui_tree tree { arranged(std::move(button), { 40.0f, 40.0f, 200.0f, 56.0f }) };
    luil::interaction_snapshot focused {};
    focused.focused = subject;
    focused.focus_visible = true;
    const luil::testing::raster_frame frame { draw_tree(tree, palette, luil::color_theme::dark, focused) };
    CHECK(frame.count_color({ 0.0f, 0.0f, 300.0f, 140.0f }, marker) > 0);
}

TEST_CASE("Empty tracks stand out from every background and the value stays apart", "[ui][raster][track]")
{
    for (const luil::color_theme theme : { luil::color_theme::dark, luil::color_theme::light })
    {
        const luil::ui_color_palette built { luil::color_palette_for(theme) };
        for (const luil::ui_color layer : { built.window_background, built.surface_background, built.raised_background })
        {
            // 프레임의 바탕색이 창 바탕이라, 다른 바탕은 그 색을 창 바탕 자리에 둔다. 내장 바탕은 모두 불투명하다.
            luil::ui_color_palette palette { built };
            palette.window_background = layer;
            INFO("theme " << static_cast<int>(theme) << " background " << layer);
            const auto apart = [layer](const luil::ui_color pixel) {
                const float a { luil::relative_luminance(pixel) };
                const float b { luil::relative_luminance(layer) };
                return (std::max(a, b) + 0.05f) / (std::min(a, b) + 0.05f) >= 3.0f;
            };
            const luil::rect_f slot { 20.0f, 20.0f, 200.0f, 48.0f };

            luil::slider_config slider {};
            slider.value = 0.5f;
            const luil::ui_tree slid { arranged(std::make_unique<luil::slider_element>(subject, slider), slot) };
            const luil::testing::raster_frame slid_frame { draw_tree(slid, palette, theme, {}) };
            // 트랙의 윗줄과 가운뎃줄이다. 채운 쪽은 왼쪽 4분의 1, 빈 쪽은 오른쪽 4분의 1 자리다.
            const int track_top { static_cast<int>(slot.y + (slot.height - luil::slider_track_thickness * raster_scale) / 2.0f) };
            const int track_middle { static_cast<int>(slot.y + slot.height / 2.0f) };
            const int filled_x { static_cast<int>(slot.x + slot.width / 4.0f) };
            const int empty_x { static_cast<int>(slot.x + slot.width * 3.0f / 4.0f) };
            CHECK(apart(slid_frame.pixel_at(empty_x, track_top)));
            CHECK(slid_frame.pixel_at(filled_x, track_top) == palette.accent);
            CHECK(slid_frame.pixel_at(filled_x, track_middle) == palette.accent);
            CHECK(slid_frame.pixel_at(empty_x, track_middle) != palette.accent);

            // 비활성 채움은 비치는 색이다. 테가 겹쳐 채운 쪽의 가장자리만 진해지지 않는다.
            auto off { std::make_unique<luil::slider_element>(subject, slider) };
            off->set_enabled(false);
            const luil::ui_tree off_tree { arranged(std::move(off), slot) };
            const luil::testing::raster_frame off_frame { draw_tree(off_tree, palette, theme, {}) };
            CHECK(off_frame.pixel_at(filled_x, track_top) == off_frame.pixel_at(filled_x, track_middle));
            CHECK(off_frame.pixel_at(empty_x, track_top) != off_frame.pixel_at(empty_x, track_middle));

            const luil::progress_config progress {};
            const luil::ui_tree bar { arranged(std::make_unique<luil::progress_element>(subject, progress), slot) };
            const luil::testing::raster_frame bar_frame { draw_tree(bar, palette, theme, {}) };
            const int bar_top { static_cast<int>(slot.y + (slot.height - luil::progress_element::height_for(progress) * raster_scale) / 2.0f) };
            CHECK(apart(bar_frame.pixel_at(empty_x, bar_top)));

            luil::choice_group_config group {};
            group.owner = u8"pick";
            group.style = luil::choice_style::toggle;
            group.width = luil::choice_width::fill;
            group.items = { { .value = u8"one" }, { .value = u8"two" } };
            group.selected = u8"one";
            const luil::ui_tree choices { arranged(std::make_unique<luil::choice_group_element>(std::move(group)), slot) };
            const luil::testing::raster_frame choice_frame { draw_tree(choices, palette, theme, {}) };
            const luil::rect_f track { choices.root()->bounds() };
            CHECK(apart(choice_frame.pixel_at(empty_x, static_cast<int>(track.y))));
        }
    }
}

namespace {
    const luil::rect_f track_slot { 20.0f, 20.0f, 200.0f, 48.0f };

    // 트랙과 고른 칸이 읽는 역할마다 다른 불투명한 색을 둔 팔레트다. 화소 하나로 어느 역할이 그렸는지 안다.
    [[nodiscard]] luil::ui_color_palette track_palette()
    {
        luil::ui_color_palette palette { luil::color_palette_for(luil::color_theme::dark) };
        palette.window_background = luil::make_ui_color(10, 20, 30);
        palette.input_background = luil::make_ui_color(40, 50, 60);
        palette.control_border = marker;
        palette.divider = second_marker;
        palette.thumb_background = luil::make_ui_color(0, 0, 255);
        palette.accent = luil::make_ui_color(255, 0, 255);
        palette.disabled_foreground = luil::make_ui_color(0, 255, 255);
        return palette;
    }

    // 불투명한 표식 팔레트와 고대비 두 벌이다.
    struct track_look
    {
        luil::ui_color_palette palette {};
        luil::color_theme theme { luil::color_theme::dark };
    };

    [[nodiscard]] std::vector<track_look> track_looks()
    {
        std::vector<track_look> looks { { track_palette(), luil::color_theme::dark } };
        for (const luil::high_contrast_colors& colors : system_color_sets())
            looks.push_back({ luil::high_contrast_palette_for(colors), luil::color_theme::high_contrast });
        return looks;
    }

    // 지점 표식은 `control_border`로 그려 테의 화소와 섞인다. 자석을 두지 않는다.
    [[nodiscard]] luil::slider_config quarter_slider()
    {
        luil::slider_config config {};
        config.value = 0.25f;
        return config;
    }

    [[nodiscard]] luil::progress_config quarter_progress()
    {
        luil::progress_config config {};
        config.value = 0.25f;
        return config;
    }

    // 왼쪽 칸을 고른 두 칸의 묶음이다. 글이 비어 칸 안에는 판만 선다.
    [[nodiscard]] luil::choice_group_config two_segments()
    {
        luil::choice_group_config config {};
        config.owner = u8"pick";
        config.style = luil::choice_style::toggle;
        config.width = luil::choice_width::fill;
        config.items = { { .value = u8"one" }, { .value = u8"two" } };
        config.selected = u8"one";
        return config;
    }

    // `element`를 `style`로 배치해 그린 그림이다.
    [[nodiscard]] luil::testing::raster_frame styled_frame(std::unique_ptr<luil::ui_element> element, const luil::ui_style& style, const track_look& look, const bool enabled = true)
    {
        element->set_enabled(enabled);
        const luil::ui_tree tree { luil::make_arranged_tree(std::move(element), track_slot, raster_scale, {}, std::make_shared<const luil::ui_style>(style)) };
        return draw_tree(tree, look.palette, look.theme, {});
    }

    [[nodiscard]] bool same_picture(const luil::testing::raster_frame& left, const luil::testing::raster_frame& right)
    {
        for (int y { 0 }; y < frame_height; ++y)
            for (int x { 0 }; x < frame_width; ++x)
                if (left.pixel_at(x, y) != right.pixel_at(x, y))
                    return false;
        return true;
    }

    // 트랙을 그리는 세 요소다. `outline`은 config의 칸이다.
    [[nodiscard]] std::vector<std::unique_ptr<luil::ui_element>> track_elements(const std::optional<luil::track_outline> outline = {})
    {
        luil::slider_config slider { quarter_slider() };
        slider.outline = outline;
        luil::progress_config progress { quarter_progress() };
        progress.outline = outline;
        luil::choice_group_config group { two_segments() };
        group.outline = outline;
        std::vector<std::unique_ptr<luil::ui_element>> elements {};
        elements.push_back(std::make_unique<luil::slider_element>(subject, std::move(slider)));
        elements.push_back(std::make_unique<luil::progress_element>(subject, std::move(progress)));
        elements.push_back(std::make_unique<luil::choice_group_element>(std::move(group)));
        return elements;
    }

    // `track_elements`의 차례로 한 요소의 테만 없앤 스타일이다.
    [[nodiscard]] luil::ui_style without_outline(const std::size_t index)
    {
        luil::ui_style style { luil::default_ui_style() };
        (index == 0u ? style.slider.outline : index == 1u ? style.progress.outline : style.choice_group.outline) = luil::track_outline::none;
        return style;
    }
}

TEST_CASE("The default empty tracks and the selected segment draw their roles pixel by pixel", "[ui][raster][track][choice]")
{
    for (const track_look& look : track_looks())
        for (const bool enabled : { true, false })
        {
            const luil::ui_color_palette& palette { look.palette };
            CAPTURE(static_cast<int>(look.theme), palette.window_background, enabled);
            const luil::ui_color edge { enabled ? palette.control_border : palette.disabled_foreground };
            const luil::ui_color filled { enabled ? palette.accent : palette.disabled_foreground };
            const auto draw = [&](std::unique_ptr<luil::ui_element> element) {
                element->set_enabled(enabled);
                return draw_tree(arranged(std::move(element), track_slot), palette, look.theme, {});
            };

            // 트랙은 y 40~47이다. 테는 두 화소, 손잡이의 가운데는 x 76이다.
            const luil::testing::raster_frame slider { draw(std::make_unique<luil::slider_element>(subject, quarter_slider())) };
            CHECK(slider.pixel_at(21, 43) == filled);
            CHECK(slider.pixel_at(40, 40) == filled);
            for (const int x : { 90, 170 })
            {
                CHECK(slider.pixel_at(x, 39) == palette.window_background);
                CHECK(slider.pixel_at(x, 40) == edge);
                CHECK(slider.pixel_at(x, 41) == edge);
                CHECK(slider.pixel_at(x, 43) == palette.input_background);
                CHECK(slider.pixel_at(x, 47) == edge);
                CHECK(slider.pixel_at(x, 48) == palette.window_background);
            }
            CHECK(slider.pixel_at(218, 43) == edge);

            // 진행 막대의 트랙도 y 40~47이고 채움은 x 70까지다. 색은 활성 여부를 따르지 않는다.
            const luil::testing::raster_frame progress { draw(std::make_unique<luil::progress_element>(subject, quarter_progress())) };
            CHECK(progress.pixel_at(21, 43) == palette.accent);
            CHECK(progress.pixel_at(40, 40) == palette.accent);
            CHECK(progress.pixel_at(170, 39) == palette.window_background);
            CHECK(progress.pixel_at(170, 40) == palette.control_border);
            CHECK(progress.pixel_at(170, 43) == palette.input_background);
            CHECK(progress.pixel_at(170, 47) == palette.control_border);
            CHECK(progress.pixel_at(218, 43) == palette.control_border);
            const luil::testing::raster_frame empty { draw(std::make_unique<luil::progress_element>(subject, luil::progress_config {})) };
            CHECK(empty.pixel_at(21, 43) == palette.control_border);

            // 묶음의 트랙은 y 20~71이고 칸은 네 화소 안쪽이다. 왼쪽 칸은 x 24~117이다.
            const luil::testing::raster_frame group { draw(std::make_unique<luil::choice_group_element>(two_segments())) };
            CHECK(group.pixel_at(20, 46) == edge);
            CHECK(group.pixel_at(120, 20) == edge);
            CHECK(group.pixel_at(120, 21) == edge);
            CHECK(group.pixel_at(120, 22) == palette.input_background);
            CHECK(group.pixel_at(120, 46) == palette.input_background);
            CHECK(group.pixel_at(120, 71) == edge);
            CHECK(group.pixel_at(71, 24) == palette.divider);
            CHECK(group.pixel_at(71, 25) == palette.divider);
            CHECK(group.pixel_at(24, 46) == palette.divider);
            CHECK(group.pixel_at(71, 46) == (enabled ? palette.thumb_background : palette.input_background));
        }

    // 묶음은 켜져 있고 고른 칸만 잠겨도 판의 가장자리는 그대로다.
    luil::choice_group_config locked { two_segments() };
    locked.items.front().enabled = false;
    const luil::ui_color_palette palette { track_palette() };
    const luil::testing::raster_frame frame { draw_tree(arranged(std::make_unique<luil::choice_group_element>(std::move(locked)), track_slot), palette, luil::color_theme::dark, {}) };
    CHECK(frame.pixel_at(120, 20) == palette.control_border);
    CHECK(frame.pixel_at(71, 24) == palette.divider);
    CHECK(frame.pixel_at(71, 46) == palette.input_background);
}

TEST_CASE("Tracks without an outline leave only the faint fill", "[ui][raster][track][choice][style]")
{
    const track_look look { track_palette(), luil::color_theme::dark };
    const luil::ui_color fill { look.palette.input_background };
    for (const bool enabled : { true, false })
    {
        CAPTURE(enabled);
        const luil::testing::raster_frame slider { styled_frame(std::make_unique<luil::slider_element>(subject, quarter_slider()), without_outline(0), look, enabled) };
        const luil::rect_f empty_side { 90.0f, 20.0f, 140.0f, 48.0f };
        CHECK(slider.count_color(empty_side, look.palette.control_border) == 0);
        CHECK(slider.count_color(empty_side, look.palette.disabled_foreground) == 0);
        for (const int x : { 90, 170 })
        {
            CHECK(slider.pixel_at(x, 39) == look.palette.window_background);
            CHECK(slider.pixel_at(x, 40) == fill);
            CHECK(slider.pixel_at(x, 43) == fill);
            CHECK(slider.pixel_at(x, 47) == fill);
        }
        CHECK(slider.pixel_at(218, 43) == fill);
        CHECK(slider.pixel_at(40, 40) == (enabled ? look.palette.accent : look.palette.disabled_foreground));

        const luil::testing::raster_frame progress { styled_frame(std::make_unique<luil::progress_element>(subject, quarter_progress()), without_outline(1), look, enabled) };
        CHECK(progress.count_color(track_slot, look.palette.control_border) == 0);
        CHECK(progress.pixel_at(40, 40) == look.palette.accent);
        CHECK(progress.pixel_at(170, 39) == look.palette.window_background);
        CHECK(progress.pixel_at(170, 40) == fill);
        CHECK(progress.pixel_at(170, 47) == fill);
        CHECK(progress.pixel_at(218, 43) == fill);

        const luil::testing::raster_frame group { styled_frame(std::make_unique<luil::choice_group_element>(two_segments()), without_outline(2), look, enabled) };
        CHECK(group.count_color(track_slot, look.palette.control_border) == 0);
        CHECK(group.count_color(track_slot, look.palette.disabled_foreground) == 0);
        CHECK(group.pixel_at(20, 46) == fill);
        CHECK(group.pixel_at(120, 20) == fill);
        CHECK(group.pixel_at(120, 71) == fill);
        // 고른 칸의 판은 그대로다.
        CHECK(group.pixel_at(71, 24) == look.palette.divider);
        CHECK(group.pixel_at(71, 46) == (enabled ? look.palette.thumb_background : fill));
    }
}

TEST_CASE("High contrast keeps the track outline whatever the style chose", "[ui][raster][track][choice][style][high-contrast]")
{
    for (const luil::high_contrast_colors& colors : system_color_sets())
    {
        const track_look look { luil::high_contrast_palette_for(colors), luil::color_theme::high_contrast };
        for (const bool enabled : { true, false })
            for (std::size_t index { 0 }; index < 3u; ++index)
            {
                CAPTURE(index, enabled, look.palette.window_background);
                const luil::testing::raster_frame outlined { styled_frame(std::move(track_elements()[index]), luil::default_ui_style(), look, enabled) };
                CHECK(same_picture(styled_frame(std::move(track_elements()[index]), without_outline(index), look, enabled), outlined));
                CHECK(same_picture(styled_frame(std::move(track_elements(luil::track_outline::none)[index]), luil::default_ui_style(), look, enabled), outlined));
            }
    }
}

TEST_CASE("The track outline is chosen per element and a config overrides the style both ways", "[ui][raster][track][choice][style]")
{
    const track_look look { track_palette(), luil::color_theme::dark };
    for (std::size_t index { 0 }; index < 3u; ++index)
    {
        CAPTURE(index);
        const luil::testing::raster_frame outlined { styled_frame(std::move(track_elements()[index]), luil::default_ui_style(), look) };
        const luil::testing::raster_frame plain { styled_frame(std::move(track_elements()[index]), without_outline(index), look) };
        CHECK_FALSE(same_picture(outlined, plain));
        // 다른 요소의 값은 이 요소에 닿지 않는다.
        CHECK(same_picture(styled_frame(std::move(track_elements()[index]), without_outline((index + 1u) % 3u), look), outlined));
        CHECK(same_picture(styled_frame(std::move(track_elements(luil::track_outline::control_border)[index]), without_outline(index), look), outlined));
        CHECK(same_picture(styled_frame(std::move(track_elements(luil::track_outline::none)[index]), luil::default_ui_style(), look), plain));
    }
}

namespace {
    constexpr std::array<luil::segment_edge, 3> segment_edges { luil::segment_edge::divider, luil::segment_edge::control_border, luil::segment_edge::accent };

    [[nodiscard]] luil::ui_style with_selected_edge(const luil::segment_edge edge)
    {
        luil::ui_style style { luil::default_ui_style() };
        style.choice_group.selected_edge = edge;
        return style;
    }

    [[nodiscard]] float contrast_between(const luil::ui_color left, const luil::ui_color right)
    {
        const float a { luil::relative_luminance(left) };
        const float b { luil::relative_luminance(right) };
        return (std::max(a, b) + 0.05f) / (std::min(a, b) + 0.05f);
    }
}

TEST_CASE("The edge of the selected segment takes the chosen role", "[ui][raster][choice][style]")
{
    for (const track_look& look : track_looks())
        for (const luil::segment_edge edge : segment_edges)
        {
            CAPTURE(static_cast<int>(look.theme), look.palette.window_background, static_cast<int>(edge));
            luil::ui_color expected { look.palette.divider };
            if (edge == luil::segment_edge::control_border)
                expected = look.palette.control_border;
            else if (edge == luil::segment_edge::accent)
                expected = look.palette.accent;
            const luil::testing::raster_frame frame { styled_frame(std::make_unique<luil::choice_group_element>(two_segments()), with_selected_edge(edge), look) };
            CHECK(frame.pixel_at(71, 24) == expected);
            CHECK(frame.pixel_at(71, 25) == expected);
            CHECK(frame.pixel_at(24, 46) == expected);
            // 판의 채움, 트랙, 고르지 않은 칸은 그대로다.
            CHECK(frame.pixel_at(71, 46) == look.palette.thumb_background);
            CHECK(frame.pixel_at(120, 20) == look.palette.control_border);
            CHECK(frame.pixel_at(170, 24) == look.palette.input_background);
        }
}

TEST_CASE("The control border sets the selected segment apart from the track more than the default edge", "[ui][raster][choice][style]")
{
    for (const luil::color_theme theme : { luil::color_theme::dark, luil::color_theme::light })
    {
        const track_look look { luil::color_palette_for(theme), theme };
        const auto edge_contrast = [&look](const luil::segment_edge edge) {
            const luil::testing::raster_frame frame { styled_frame(std::make_unique<luil::choice_group_element>(two_segments()), with_selected_edge(edge), look) };
            return contrast_between(frame.pixel_at(71, 24), frame.pixel_at(120, 46));
        };
        CAPTURE(static_cast<int>(theme));
        CHECK(edge_contrast(luil::segment_edge::control_border) > edge_contrast(luil::segment_edge::divider));
    }
}

TEST_CASE("A disabled selected segment looks the same whatever edge the style chose", "[ui][raster][choice][style]")
{
    for (const track_look& look : track_looks())
        for (const bool whole_group : { true, false })
        {
            const auto draw = [&look, whole_group](const luil::segment_edge edge) {
                luil::choice_group_config config { two_segments() };
                config.items.front().enabled = whole_group;
                return styled_frame(std::make_unique<luil::choice_group_element>(std::move(config)), with_selected_edge(edge), look, whole_group == false);
            };
            CAPTURE(static_cast<int>(look.theme), look.palette.window_background, whole_group);
            const luil::testing::raster_frame fallback { draw(luil::segment_edge::divider) };
            CHECK(fallback.pixel_at(71, 24) == look.palette.divider);
            CHECK(same_picture(draw(luil::segment_edge::control_border), fallback));
            CHECK(same_picture(draw(luil::segment_edge::accent), fallback));
        }
}

TEST_CASE("A choice group config overrides the selected edge of the style", "[ui][raster][choice][style]")
{
    const track_look look { track_palette(), luil::color_theme::dark };
    for (const luil::segment_edge styled : segment_edges)
        for (const luil::segment_edge chosen : segment_edges)
        {
            CAPTURE(static_cast<int>(styled), static_cast<int>(chosen));
            luil::choice_group_config config { two_segments() };
            config.selected_edge = chosen;
            const luil::testing::raster_frame overridden { styled_frame(std::make_unique<luil::choice_group_element>(std::move(config)), with_selected_edge(styled), look) };
            CHECK(same_picture(overridden, styled_frame(std::make_unique<luil::choice_group_element>(two_segments()), with_selected_edge(chosen), look)));
        }
}

namespace {
    // `shown`에 포인터가 있고 `owner` 항목을 `list`에서 끄는 중이다. `target`이 있으면 거기에 놓을 수 있다. 따라다니는 상자는 화면 밖에 둔다.
    [[nodiscard]] luil::interaction_snapshot dragging_over(
        const luil::ui_element_id& shown, const luil::ui_element_id& list, const std::u8string& owner, const luil::ui_element_id& target = {})
    {
        luil::interaction_snapshot interaction {};
        interaction.hovered = shown;
        luil::drag_visual drag {};
        drag.payload.container = list;
        drag.payload.dragged_owner = owner;
        drag.hovered_drop_target = target;
        drag.x = 2000.0f;
        drag.y = 2000.0f;
        interaction.drag = drag;
        return interaction;
    }

    // 트리 열을 둔 두 행의 표다. `doc`이 고른 행이고 `src`에 커서가 선다. `frozen`이면 첫 열이 고정이라 트리 열은 레인에 선다.
    [[nodiscard]] luil::table_config tree_table(const bool frozen)
    {
        luil::table_config config {};
        config.owner = u8"table";
        config.columns = { { .key = u8"kind", .header = u8"kind", .width = 60.0f }, { .key = u8"name", .header = u8"name", .width = 100.0f } };
        config.frozen_columns = frozen ? 1u : 0u;
        config.rows.items = {
            { .key = u8"src", .label = u8"src", .expansion = luil::list_expansion::collapsed },
            { .key = u8"doc", .label = u8"doc", .expansion = luil::list_expansion::collapsed },
        };
        config.rows.selected = u8"doc";
        config.rows.cursor = u8"src";
        config.rows.select = [](const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
        config.rows.set_expanded = [](const std::u8string&, bool) -> luil::input_action { return luil::make_app_action(0); };
        config.tree_column = u8"name";
        config.cell_column = u8"name";
        config.cell_text = [](const luil::virtual_list_item& row, std::size_t, const luil::table_column&) { return row.label; };
        return config;
    }

    const luil::rect_f table_slot { 0.0f, 0.0f, 400.0f, 190.0f };
    const luil::ui_element_id table_body { luil::ui_element_kind::virtual_list, u8"table" };

    // 채움 위의 표 행에 창 글자색도 hotlight도 남지 않는다. 표가 행 위에 긋는 고정 열의 경계선도 함께 잰다.
    void require_table_row_pair(const luil::testing::raster_frame& frame, const luil::rect_f& row)
    {
        const luil::high_contrast_colors colors { system_colors() };
        const luil::rect_f area { inner(row, 4.0f) };
        CHECK(frame.count_color(area, colors.highlight_foreground) > 0);
        CHECK(frame.count_color(area, colors.window_foreground) == 0);
        CHECK(frame.count_color(area, colors.emphasis) == 0);
    }
}

TEST_CASE("High contrast draws table rows in the highlight pair while something is dragged", "[ui][raster][high-contrast][drop-target][table]")
{
    const luil::high_contrast_colors colors { system_colors() };
    const luil::ui_color_palette contrast { luil::high_contrast_palette_for(colors) };

    for (const bool frozen : { false, true })
    {
        CAPTURE(frozen);
        const luil::ui_tree tree { arranged(std::make_unique<luil::table_element>(tree_table(frozen)), table_slot) };
        for (const char8_t* const key : { u8"src", u8"doc" })
        {
            const luil::ui_element_id row { luil::virtual_list_row_id(u8"table", key) };
            const luil::ui_element* const dropped { tree.find(row) };
            REQUIRE(dropped != nullptr);
            const luil::testing::raster_frame onto { draw_with_glyphs(tree, contrast, luil::color_theme::high_contrast, dropping_on(row)) };
            REQUIRE(onto.count_color(inner(dropped->bounds(), 4.0f), colors.highlight_background) > 0);
            require_table_row_pair(onto, dropped->bounds());
            const luil::ui_element* const triangle { tree.find({ luil::ui_element_kind::table_expander, std::u8string { u8"table\u001f" } + key }) };
            REQUIRE(triangle != nullptr);
            for (const luil::color_theme theme : { luil::color_theme::dark, luil::color_theme::light })
            {
                CAPTURE(static_cast<int>(theme));
                luil::ui_color_palette palette { luil::color_palette_for(theme) };
                palette.button_hover_foreground = marker;
                // 옅은 알파 채움 위에서는 쉼의 색 그대로다.
                CHECK(draw_with_glyphs(tree, palette, theme, dropping_on(row)).count_color(dropped->bounds(), marker) == 0);
                // 지나는 행의 hover 채움 위에서는 본문 글자만 짝 역할을 따르고 삼각형은 쉼의 보조 글자색이다.
                const luil::testing::raster_frame passing { draw_with_glyphs(tree, palette, theme, dragging_over(row, table_body, u8"elsewhere")) };
                CHECK(passing.count_color(triangle->bounds(), marker) == 0);
            }
            const luil::testing::raster_frame frame { draw_with_glyphs(tree, contrast, luil::color_theme::high_contrast, dropping_on(row)) };
            CHECK(frame.count_color(triangle->bounds(), colors.highlight_foreground) > 0);
        }

        // 놓을 수 없는 행 위를 지날 때도 hover 채움은 온전하다.
        const luil::ui_element* const row { tree.find(luil::virtual_list_row_id(u8"table", u8"src")) };
        REQUIRE(row != nullptr);
        const luil::testing::raster_frame passing { draw_with_glyphs(tree, contrast, luil::color_theme::high_contrast, dragging_over(row->id(), table_body, u8"elsewhere")) };
        REQUIRE(passing.count_color(inner(row->bounds(), 4.0f), colors.highlight_background) > 0);
        require_table_row_pair(passing, row->bounds());

        // 끌려 나간 행의 채움은 흐려 쉼의 글자색이 읽힌다.
        const luil::testing::raster_frame source { draw_with_glyphs(tree, contrast, luil::color_theme::high_contrast, dragging_over(row->id(), table_body, u8"src")) };
        CHECK(source.count_color(inner(row->bounds(), 4.0f), colors.window_foreground) > 0);
        CHECK(source.count_color(inner(row->bounds(), 4.0f), colors.highlight_foreground) == 0);

        // 셀 커서 테도 놓을 자리의 채움 위에서는 짝 색이다. 테는 칸의 왼쪽 끝에서 두 논리 픽셀 안에 선다.
        const luil::ui_element* const header { tree.find({ luil::ui_element_kind::table_header_cell, u8"table\u001fname" }) };
        REQUIRE(header != nullptr);
        luil::interaction_snapshot focused { dropping_on(row->id()) };
        focused.focused = table_body;
        focused.focus_visible = true;
        const luil::testing::raster_frame cursor { draw_with_glyphs(tree, contrast, luil::color_theme::high_contrast, focused) };
        const luil::rect_f side { header->bounds().x, row->bounds().y + 8.0f, 4.0f, row->bounds().height - 16.0f };
        CHECK(cursor.count_color(side, colors.highlight_foreground) > 0);
    }

    // 가상 목록의 삼각형도 지나는 행의 채움 위에서는 짝 색이다.
    luil::virtual_list_config config {};
    config.owner = u8"tree";
    config.items = { { .key = u8"src", .label = u8"src", .expansion = luil::list_expansion::collapsed } };
    config.select = [](const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
    config.set_expanded = [](const std::u8string&, bool) -> luil::input_action { return luil::make_app_action(0); };
    const luil::ui_tree tree { arranged(std::make_unique<luil::virtual_list_element>(std::move(config)), table_slot) };
    const luil::ui_element_id row { luil::virtual_list_row_id(u8"tree", u8"src") };
    const luil::ui_element* const triangle { tree.find(luil::virtual_list_expander_id(u8"tree", u8"src")) };
    REQUIRE(triangle != nullptr);
    const luil::ui_element_id list { luil::ui_element_kind::virtual_list, u8"tree" };
    const luil::testing::raster_frame passing { draw_with_glyphs(tree, contrast, luil::color_theme::high_contrast, dragging_over(row, list, u8"elsewhere")) };
    CHECK(passing.count_color(triangle->bounds(), colors.highlight_foreground) > 0);
    CHECK(passing.count_color(triangle->bounds(), colors.window_foreground) == 0);
}

namespace {
    [[nodiscard]] float contrast_of(const luil::ui_color first, const luil::ui_color second)
    {
        const float a { luil::relative_luminance(first) };
        const float b { luil::relative_luminance(second) };
        return (std::max(a, b) + 0.05f) / (std::min(a, b) + 0.05f);
    }
}

TEST_CASE("High contrast draws the triangle of a passed list row in the highlight pair", "[ui][raster][high-contrast][drop-target][list]")
{
    luil::list_config config {};
    config.owner = u8"files";
    config.items = { { .key = u8"src", .label = u8"src", .expansion = luil::list_expansion::collapsed } };
    config.select = [](const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
    config.toggle = [](const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
    const luil::ui_tree tree { arranged(std::make_unique<luil::list_element>(std::move(config)), table_slot) };
    const luil::ui_element_id list { tree.root()->id() };
    const luil::ui_element_id row { luil::ui_element_kind::list_row, u8"src" };
    const luil::ui_element* const triangle { tree.find({ luil::ui_element_kind::list_expander, u8"src" }) };
    REQUIRE(triangle != nullptr);
    luil::interaction_snapshot hovering {};
    hovering.hovered = row;
    luil::interaction_snapshot pressing { hovering };
    pressing.pressed = row;

    for (const luil::high_contrast_colors& colors : system_color_sets())
    {
        CAPTURE(colors.window_background);
        const luil::ui_color_palette contrast { luil::high_contrast_palette_for(colors) };
        const auto drawn = [&](const luil::interaction_snapshot& interaction) { return draw_with_glyphs(tree, contrast, luil::color_theme::high_contrast, interaction); };
        // 가리키는 행, 누른 행, 놓을 수 없는데 끄며 지나는 행, 놓을 자리로 선 행이다.
        for (const luil::interaction_snapshot& interaction : { hovering, pressing, dragging_over(row, list, u8"elsewhere"), dropping_on(row) })
        {
            const luil::testing::raster_frame frame { drawn(interaction) };
            CHECK(frame.count_color(triangle->bounds(), colors.highlight_background) > 0);
            CHECK(frame.pixel_at(static_cast<int>(triangle->bounds().x + triangle->bounds().width / 2.0f), static_cast<int>(triangle->bounds().y + triangle->bounds().height / 2.0f))
                == colors.highlight_foreground);
        }

        // 끌려 나간 행의 채움은 흐려 쉼의 색이 읽힌다.
        CHECK(drawn(dragging_over(row, list, u8"src")).count_color(triangle->bounds(), colors.window_foreground) > 0);
    }

    // 다른 테마의 삼각형은 지나는 행에서도 쉼의 보조 글자색이다.
    for (const luil::color_theme theme : { luil::color_theme::dark, luil::color_theme::light })
    {
        CAPTURE(static_cast<int>(theme));
        luil::ui_color_palette palette { luil::color_palette_for(theme) };
        palette.button_hover_foreground = marker;
        CHECK(draw_with_glyphs(tree, palette, theme, dragging_over(row, list, u8"elsewhere")).count_color(triangle->bounds(), marker) == 0);
    }
}

TEST_CASE("High contrast keeps the frozen column line readable over a filled row", "[ui][raster][high-contrast][table][frozen-line]")
{
    for (const luil::row_fill_shape shape : { luil::row_fill_shape::selection, luil::row_fill_shape::full })
    {
        CAPTURE(static_cast<int>(shape));
        luil::table_config config { tree_table(true) };
        config.rows.hover_shape = shape;
        config.rows.scroll = [](float) -> luil::input_action { return luil::make_app_action(0); };
        // 첫 행이 본문 위로 조금 올라가 있다. 덧그은 선도 머리글까지 올라가면 안 된다.
        for (int extra { 0 }; extra < 6; ++extra)
            config.rows.items.push_back({ .key = u8"more" + std::u8string(static_cast<std::size_t>(extra) + 1u, u8'x') });
        config.rows.scroll_offset = 10.0f;
        const luil::ui_tree tree { arranged(std::make_unique<luil::table_element>(std::move(config)), table_slot) };
        const luil::ui_element* const row { tree.find(luil::virtual_list_row_id(u8"table", u8"src")) };
        const luil::ui_element* const header { tree.find({ luil::ui_element_kind::table_header, u8"table" }) };
        REQUIRE(row != nullptr);
        REQUIRE(header != nullptr);
        const luil::rect_f box { row->bounds() };
        const float header_bottom { header->bounds().y + header->bounds().height };
        REQUIRE(box.y < header_bottom);
        // 고정 열 60의 오른쪽 끝 한 논리 픽셀이 선이다.
        const int x { static_cast<int>(box.x + 59.0f * raster_scale) };
        const int bottom { static_cast<int>(box.y + box.height) };
        const int y { static_cast<int>((header_bottom + box.y + box.height) / 2.0f) };

        luil::interaction_snapshot hovering {};
        hovering.hovered = row->id();
        luil::interaction_snapshot pressing { hovering };
        pressing.pressed = row->id();
        const luil::interaction_snapshot passing { dragging_over(row->id(), table_body, u8"elsewhere") };

        for (const luil::high_contrast_colors& colors : system_color_sets())
        {
            CAPTURE(colors.window_background);
            const luil::ui_color_palette contrast { luil::high_contrast_palette_for(colors) };
            const auto drawn = [&](const luil::interaction_snapshot& interaction) { return draw_with_glyphs(tree, contrast, luil::color_theme::high_contrast, interaction); };
            CHECK(drawn({}).pixel_at(x, y) == colors.window_foreground);

            for (const luil::interaction_snapshot& interaction : { hovering, pressing, passing, dropping_on(row->id()) })
            {
                const luil::testing::raster_frame frame { drawn(interaction) };
                CHECK(frame.pixel_at(x - 3, y) == colors.highlight_background);
                CHECK(frame.pixel_at(x, y) == colors.highlight_foreground);
                CHECK(frame.pixel_at(x + 1, y) == colors.highlight_foreground);
                // 머리글과 다음 행의 구간은 쉼의 색이다.
                CHECK(frame.pixel_at(x, static_cast<int>(header->bounds().y + header->bounds().height / 2.0f)) == colors.window_foreground);
                CHECK(frame.pixel_at(x, bottom + 8) == colors.window_foreground);
            }

            // 고른 자리 모양의 채움은 행의 위아래 한 논리 픽셀을 비운다. 그 틈의 바탕은 창 바탕이라 선도 쉼의 색이다.
            const luil::ui_color gap { shape == luil::row_fill_shape::full ? colors.highlight_foreground : colors.window_foreground };
            CHECK(drawn(hovering).pixel_at(x, bottom - 1) == gap);

            // 끌려 나간 행의 채움은 흐려 선도 쉼의 색이다.
            CHECK(drawn(dragging_over(row->id(), table_body, u8"src")).pixel_at(x, y) == colors.window_foreground);
        }

        // 다른 테마의 선은 어느 상태에서도 `divider`다.
        for (const luil::color_theme theme : { luil::color_theme::dark, luil::color_theme::light })
        {
            CAPTURE(static_cast<int>(theme));
            luil::ui_color_palette palette { luil::color_palette_for(theme) };
            palette.divider = second_marker;
            for (const luil::interaction_snapshot& interaction : { hovering, pressing, passing, dropping_on(row->id()) })
                CHECK(draw_with_glyphs(tree, palette, theme, interaction).pixel_at(x, y) == second_marker);
        }
    }
}

TEST_CASE("The check box of a filled table row follows the row ink", "[ui][raster][high-contrast][table]")
{
    const luil::high_contrast_colors colors { system_colors() };
    const luil::ui_color_palette contrast { luil::high_contrast_palette_for(colors) };

    // `frozen`이면 첫 열이 고정이라 체크 칸은 레인에 선다.
    for (const bool frozen : { false, true })
    {
        CAPTURE(frozen);
        luil::table_config config { tree_table(frozen) };
        config.rows.selected.clear();
        config.check_column = u8"name";
        config.check_state_of = [](const luil::virtual_list_item& row, std::size_t) { return row.key == u8"doc" ? luil::check_state::checked : luil::check_state::unchecked; };
        config.toggle_check = [](const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
        const luil::ui_tree tree { arranged(std::make_unique<luil::table_element>(std::move(config)), table_slot) };

        for (const char8_t* const key : { u8"src", u8"doc" })
        {
            const luil::ui_element_id row { luil::virtual_list_row_id(u8"table", key) };
            const luil::ui_element* const box { tree.find({ luil::ui_element_kind::check, std::u8string { u8"table\u001f" } + key }) };
            REQUIRE(box != nullptr);
            const bool checked { std::u8string_view { key } == u8"doc" };
            // 네모는 줄 왼쪽에서 4 떨어져 세로 가운데에 선다.
            const float side { desktop_metrics().controls.check_size * raster_scale };
            const luil::rect_f mark { box->bounds().x + 4.0f * raster_scale, box->bounds().y + (box->bounds().height - side) / 2.0f, side, side };

            luil::interaction_snapshot hovering {};
            hovering.hovered = row;
            // 가리키는 행, 끄며 지나는 행, 놓을 자리로 선 행이다.
            for (const luil::interaction_snapshot& interaction : { hovering, dragging_over(row, table_body, u8"elsewhere"), dropping_on(row) })
            {
                const luil::testing::raster_frame frame { draw_with_glyphs(tree, contrast, luil::color_theme::high_contrast, interaction) };
                // 가장자리는 tree가 놓을 자리에 두르는 테의 자리라 안쪽만 본다.
                const luil::rect_f area { inner(box->bounds(), 4.0f) };
                CHECK(frame.count_color(area, colors.highlight_foreground) > 0);
                CHECK(frame.count_color(area, colors.window_foreground) == 0);
                CHECK(frame.count_color(area, colors.emphasis) == 0);
                // 채운 네모 위의 체크는 채움 바탕색으로 판다.
                if (checked)
                    CHECK(frame.count_color(inner(mark, 4.0f), colors.highlight_background) > 0);
            }

            // 기본 테마의 상자는 쉼의 색 그대로이고 hover 채움 위에서 3:1을 넘는다. 빈 상자의 테를 잰다.
            for (const luil::color_theme theme : { luil::color_theme::dark, luil::color_theme::light })
            {
                CAPTURE(static_cast<int>(theme));
                luil::ui_color_palette palette { luil::color_palette_for(theme) };
                const luil::testing::raster_frame frame { draw_with_glyphs(tree, palette, theme, hovering) };
                const int middle { static_cast<int>(mark.y + mark.height / 2.0f) };
                const luil::ui_color fill { frame.pixel_at(static_cast<int>(mark.x) - 4, middle) };
                if (checked == false)
                    CHECK(contrast_of(frame.pixel_at(static_cast<int>(mark.x), middle), fill) >= 3.0f);
                palette.button_hover_foreground = marker;
                CHECK(draw_with_glyphs(tree, palette, theme, hovering).count_color(box->bounds(), marker) == 0);
            }
        }
    }
}

TEST_CASE("High contrast draws the lines on a hovered header in the highlight pair", "[ui][raster][high-contrast][header-lines]")
{
    const luil::high_contrast_colors colors { system_colors() };
    const luil::ui_color_palette contrast { luil::high_contrast_palette_for(colors) };
    const auto hovered = [](const luil::ui_element_id& id) {
        luil::interaction_snapshot interaction {};
        interaction.hovered = id;
        return interaction;
    };
    // 상자의 아랫줄 가운데 화소다.
    const auto bottom_line = [](const luil::testing::raster_frame& frame, const luil::rect_f& box) {
        return frame.pixel_at(static_cast<int>(box.x + box.width / 2.0f), static_cast<int>(box.y + box.height) - 1);
    };

    SECTION("a table header cell")
    {
        // `frozen`이면 둘째 머리 칸은 레인에 선다.
        for (const bool frozen : { false, true })
        {
            CAPTURE(frozen);
            luil::table_config config { tree_table(frozen) };
            config.sort_request = [](const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
            const luil::ui_tree tree { arranged(std::make_unique<luil::table_element>(std::move(config)), table_slot) };
            for (const char8_t* const key : { u8"kind", u8"name" })
            {
                const luil::ui_element_id id { luil::ui_element_kind::table_header_cell, std::u8string { u8"table\u001f" } + key };
                const luil::ui_element* const cell { tree.find(id) };
                REQUIRE(cell != nullptr);
                const luil::rect_f box { cell->bounds() };
                // 열 사이의 세로 선은 칸의 오른쪽 끝 한 논리 픽셀이다.
                const int side_x { static_cast<int>(box.x + box.width) - 1 };
                const int side_y { static_cast<int>(box.y + box.height / 2.0f) };

                const luil::testing::raster_frame resting { draw_tree(tree, contrast, luil::color_theme::high_contrast, {}) };
                CHECK(resting.pixel_at(side_x, side_y) == colors.window_foreground);
                CHECK(bottom_line(resting, box) == colors.window_foreground);

                const luil::testing::raster_frame over { draw_tree(tree, contrast, luil::color_theme::high_contrast, hovered(id)) };
                CHECK(over.pixel_at(side_x, side_y) == colors.highlight_foreground);
                CHECK(bottom_line(over, box) == colors.highlight_foreground);
                CHECK(contrast_of(over.pixel_at(side_x, side_y), colors.highlight_background) >= 3.0f);

                // 다른 테마의 선은 `divider` 그대로이고 한 번만 긋는다.
                for (const luil::color_theme theme : { luil::color_theme::dark, luil::color_theme::light })
                {
                    CAPTURE(static_cast<int>(theme));
                    luil::ui_color_palette palette { luil::color_palette_for(theme) };
                    palette.button_hover_foreground = marker;
                    const luil::testing::raster_frame plain { draw_tree(tree, palette, theme, hovered(id)) };
                    CHECK(plain.count_color(box, marker) == 0);
                    const int middle { static_cast<int>(box.x + box.width / 2.0f) };
                    const int last { static_cast<int>(box.y + box.height) - 1 };
                    const luil::ui_color under { plain.pixel_at(middle, last - 2) };
                    const float alpha { static_cast<float>(palette.divider >> 24U) / 255.0f };
                    for (const std::uint32_t shift : { 0U, 8U, 16U })
                    {
                        const float below { static_cast<float>((under >> shift) & 0xffU) };
                        const float line { static_cast<float>((palette.divider >> shift) & 0xffU) };
                        const float drawn { static_cast<float>((plain.pixel_at(middle, last) >> shift) & 0xffU) };
                        CHECK(std::abs(drawn - (below + (line - below) * alpha)) <= 2.0f);
                    }
                }
            }
        }
    }

    SECTION("a header cell flowing under the frozen column")
    {
        // 고정 열은 0~60, `name`은 40만큼 흘러 20~120에 앉는다. 20~60은 고정 열 아래라 보이지 않는다.
        luil::table_config config { tree_table(true) };
        config.columns.push_back({ .key = u8"size", .header = u8"size", .width = 150.0f });
        config.sort_request = [](const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
        config.scroll_horizontal = [](float) -> luil::input_action { return luil::make_app_action(0); };
        config.scroll_x = 40.0f;
        const luil::ui_tree tree { arranged(std::make_unique<luil::table_element>(std::move(config)), table_slot) };
        const luil::ui_element_id flowing { luil::ui_element_kind::table_header_cell, u8"table\u001fname" };
        const luil::ui_element_id fixed { luil::ui_element_kind::table_header_cell, u8"table\u001fkind" };
        const luil::ui_element* const cell { tree.find(flowing) };
        const luil::ui_element* const frozen { tree.find(fixed) };
        REQUIRE(cell != nullptr);
        REQUIRE(frozen != nullptr);
        const float edge { frozen->bounds().x + frozen->bounds().width };
        REQUIRE(cell->bounds().x == edge - 40.0f * raster_scale);
        const int right { static_cast<int>(cell->bounds().x + cell->bounds().width) };
        const int line { static_cast<int>(cell->bounds().y + cell->bounds().height) - 1 };

        // 흐르는 칸을 가리키면 고정 구역의 선은 쉼의 색이고, 경계부터 칸 끝까지만 짝 색이다.
        const luil::testing::raster_frame over { draw_tree(tree, contrast, luil::color_theme::high_contrast, hovered(flowing)) };
        for (int x { 0 }; x < right + 20; ++x)
        {
            CAPTURE(x);
            const bool filled { x >= static_cast<int>(edge) && x < right };
            REQUIRE(over.pixel_at(x, line) == (filled ? colors.highlight_foreground : colors.window_foreground));
        }

        // 고정 칸을 가리키면 짝 색은 경계에서 끝난다.
        const luil::testing::raster_frame held { draw_tree(tree, contrast, luil::color_theme::high_contrast, hovered(fixed)) };
        for (int x { 0 }; x < right + 20; ++x)
        {
            CAPTURE(x);
            REQUIRE(held.pixel_at(x, line) == (x < static_cast<int>(edge) ? colors.highlight_foreground : colors.window_foreground));
        }
    }

    SECTION("a grouped list header")
    {
        luil::grouped_list_config config {};
        config.owner = u8"files";
        config.activate = [](const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
        std::vector<luil::list_group> groups {};
        groups.push_back({ .key = u8"today", .title = u8"today" });
        const luil::ui_tree tree { arranged(std::make_unique<luil::grouped_list_element>(std::move(config), std::move(groups)), table_slot) };
        const luil::ui_element_id id { luil::ui_element_kind::list_header, u8"today" };
        const luil::ui_element* const header { tree.find(id) };
        REQUIRE(header != nullptr);
        CHECK(bottom_line(draw_tree(tree, contrast, luil::color_theme::high_contrast, {}), header->bounds()) == colors.window_foreground);
        CHECK(bottom_line(draw_tree(tree, contrast, luil::color_theme::high_contrast, hovered(id)), header->bounds()) == colors.highlight_foreground);
        for (const luil::color_theme theme : { luil::color_theme::dark, luil::color_theme::light })
        {
            luil::ui_color_palette palette { luil::color_palette_for(theme) };
            palette.button_hover_foreground = marker;
            CHECK(draw_tree(tree, palette, theme, hovered(id)).count_color(header->bounds(), marker) == 0);
        }
    }
}

namespace {
    // 목록·popup을 연 칸 셋이다. `open`이 거짓이면 닫힌 칸이다.
    [[nodiscard]] std::unique_ptr<luil::ui_element> popup_field(const int kind, const bool open)
    {
        if (kind == 0)
        {
            luil::dropdown_config config {};
            config.owner = u8"field";
            config.text = u8"mono";
            config.open = open;
            config.toggle = nothing();
            return std::make_unique<luil::dropdown_element>(std::move(config));
        }
        if (kind == 1)
        {
            luil::date_field_config config {};
            config.owner = u8"field";
            config.value = day_of(9);
            config.open = open;
            config.set_open = [](bool) -> luil::input_action { return luil::make_app_action(0); };
            return std::make_unique<luil::date_field_element>(std::move(config));
        }
        luil::color_field_config config {};
        config.owner = u8"field";
        config.value = { 120.0f, 1.0f, 1.0f, 1.0f };
        config.open = open;
        config.set_open = [](bool) -> luil::input_action { return luil::make_app_action(0); };
        return std::make_unique<luil::color_field_element>(std::move(config));
    }
}

TEST_CASE("The border of an open field reads the focus ring role", "[ui][raster][focus-ring][open-field]")
{
    const luil::rect_f slot { 20.0f, 20.0f, 300.0f, 56.0f };
    for (const int kind : { 0, 1, 2 })
    {
        CAPTURE(kind);
        const luil::ui_tree open { arranged(popup_field(kind, true), slot) };
        const luil::ui_tree closed { arranged(popup_field(kind, false), slot) };
        const luil::ui_element_id id { open.root()->id() };
        const luil::rect_f box { open.root()->bounds() };
        // 테두리는 칸 안쪽 한 논리 픽셀이다. 왼쪽 변의 가운데를 잰다.
        const int x { static_cast<int>(box.x) };
        const int y { static_cast<int>(box.y + box.height / 2.0f) };

        for (const luil::color_theme theme : { luil::color_theme::dark, luil::color_theme::light })
        {
            luil::ui_color_palette marked { luil::color_palette_for(theme) };
            marked.accent = second_marker;
            marked.focus_ring = marker;
            CAPTURE(static_cast<int>(theme));
            CHECK(draw_tree(open, marked, theme, {}).pixel_at(x, y) == marker);
            CHECK(draw_tree(closed, marked, theme, {}).pixel_at(x, y) != marker);

            const luil::ui_color_palette built { luil::color_palette_for(theme) };
            for (const luil::ui_color layer : { built.window_background, built.surface_background, built.raised_background })
            {
                // 프레임의 바탕색이 창 바탕이라, 다른 바탕은 그 색을 창 바탕 자리에 둔다.
                luil::ui_color_palette palette { built };
                palette.window_background = layer;
                INFO("theme " << static_cast<int>(theme) << " background " << layer);
                CHECK(contrast_of(draw_tree(open, palette, theme, {}).pixel_at(x, y), layer) >= 3.0f);
            }
        }

        // 고대비의 초점 색은 hover 채움과 같은 highlight다. 채움 위의 테두리는 짝 색이라 묻히지 않는다.
        const luil::high_contrast_colors colors { system_colors() };
        const luil::ui_color_palette contrast { luil::high_contrast_palette_for(colors) };
        const luil::testing::raster_frame resting { draw_tree(open, contrast, luil::color_theme::high_contrast, {}) };
        CHECK(resting.pixel_at(x, y) == colors.highlight_background);
        CHECK(contrast_of(resting.pixel_at(x, y), colors.window_background) >= 3.0f);
        luil::interaction_snapshot hovering {};
        hovering.hovered = id;
        const luil::testing::raster_frame over { draw_tree(open, contrast, luil::color_theme::high_contrast, hovering) };
        CHECK(over.pixel_at(x, y) == colors.highlight_foreground);
        CHECK(contrast_of(over.pixel_at(x, y), colors.highlight_background) >= 3.0f);
    }
}

TEST_CASE("The border of a closed field stays readable over the hover fill", "[ui][raster][high-contrast][open-field]")
{
    const luil::rect_f slot { 20.0f, 20.0f, 300.0f, 56.0f };
    for (const int kind : { 0, 1, 2 })
    {
        CAPTURE(kind);
        const luil::ui_tree closed { arranged(popup_field(kind, false), slot) };
        const luil::rect_f box { closed.root()->bounds() };
        const int x { static_cast<int>(box.x) };
        const int y { static_cast<int>(box.y + box.height / 2.0f) };
        luil::interaction_snapshot hovering {};
        hovering.hovered = closed.root()->id();
        luil::interaction_snapshot pressing { hovering };
        pressing.pressed = closed.root()->id();

        for (const luil::high_contrast_colors& colors : system_color_sets())
        {
            CAPTURE(colors.window_background);
            const luil::ui_color_palette contrast { luil::high_contrast_palette_for(colors) };
            CHECK(draw_tree(closed, contrast, luil::color_theme::high_contrast, {}).pixel_at(x, y) == colors.window_foreground);
            for (const luil::interaction_snapshot& interaction : { hovering, pressing })
            {
                const luil::testing::raster_frame frame { draw_tree(closed, contrast, luil::color_theme::high_contrast, interaction) };
                CHECK(frame.pixel_at(x, y) == colors.highlight_foreground);
                CHECK(frame.pixel_at(x + 2, y) == colors.highlight_background);
            }
        }

        // 다른 테마의 닫힌 칸은 hover·눌림에서도 입력 칸 테두리의 색이다.
        for (const luil::color_theme theme : { luil::color_theme::dark, luil::color_theme::light })
        {
            CAPTURE(static_cast<int>(theme));
            luil::ui_color_palette palette { luil::color_palette_for(theme) };
            palette.input_border = second_marker;
            palette.button_hover_foreground = marker;
            for (const luil::interaction_snapshot& interaction : { hovering, pressing })
                CHECK(draw_tree(closed, palette, theme, interaction).pixel_at(x, y) == second_marker);
        }
    }
}

TEST_CASE("An open date field differs from a closed one when both borders share a color", "[ui][raster][high-contrast][open-field][calendar]")
{
    const luil::rect_f slot { 20.0f, 20.0f, 300.0f, 56.0f };
    const luil::ui_tree open { arranged(popup_field(1, true), slot) };
    const luil::ui_tree closed { arranged(popup_field(1, false), slot) };
    const luil::rect_f box { open.root()->bounds() };
    const int x { static_cast<int>(box.x) };
    const int y { static_cast<int>(box.y + box.height / 2.0f) };
    luil::interaction_snapshot hovering {};
    hovering.hovered = open.root()->id();

    for (const luil::high_contrast_colors& colors : system_color_sets())
    {
        CAPTURE(colors.window_background);
        const luil::ui_color_palette contrast { luil::high_contrast_palette_for(colors) };
        // 테두리는 한 논리 픽셀이고, 채움 위의 열린 칸만 안쪽으로 한 픽셀 더 두껍다.
        const luil::testing::raster_frame shown { draw_tree(open, contrast, luil::color_theme::high_contrast, hovering) };
        CHECK(shown.pixel_at(x + 2, y) == colors.highlight_foreground);
        CHECK(shown.pixel_at(x + 3, y) == colors.highlight_foreground);
        CHECK(shown.pixel_at(x + 4, y) == colors.highlight_background);
        CHECK(draw_tree(closed, contrast, luil::color_theme::high_contrast, hovering).pixel_at(x + 2, y) == colors.highlight_background);
        // 채움이 없으면 두 테두리의 색이 갈리므로 두께는 같다.
        CHECK(draw_tree(open, contrast, luil::color_theme::high_contrast, {}).pixel_at(x + 2, y) == colors.window_background);
    }

    // highlight가 창 글자색과 같은 고대비는 채움이 없어도 두 테두리의 색이 같다.
    luil::high_contrast_colors plain { system_colors() };
    plain.highlight_background = plain.window_foreground;
    plain.highlight_foreground = plain.window_background;
    const luil::ui_color_palette folded { luil::high_contrast_palette_for(plain) };
    CHECK(draw_tree(open, folded, luil::color_theme::high_contrast, {}).pixel_at(x + 2, y) == plain.window_foreground);
    CHECK(draw_tree(closed, folded, luil::color_theme::high_contrast, {}).pixel_at(x + 2, y) == plain.window_background);

    // 다른 테마는 두 색이 같은 팔레트여도 두께를 바꾸지 않는다.
    for (const luil::color_theme theme : { luil::color_theme::dark, luil::color_theme::light })
    {
        CAPTURE(static_cast<int>(theme));
        luil::ui_color_palette palette { luil::color_palette_for(theme) };
        palette.focus_ring = marker;
        palette.input_border = marker;
        for (const luil::interaction_snapshot& interaction : { luil::interaction_snapshot {}, hovering })
        {
            const luil::testing::raster_frame frame { draw_tree(open, palette, theme, interaction) };
            CHECK(frame.pixel_at(x, y) == marker);
            CHECK(frame.pixel_at(x + 2, y) != marker);
        }
    }
}

namespace {
    // 두 탭의 막대다. `selected`가 고른 탭이다. 아이콘과 닫기 단추까지 글리프를 고루 둔다.
    [[nodiscard]] luil::ui_tree two_tabs(const luil::tab_bar_variant variant, const char8_t* const selected)
    {
        luil::tab_bar_config config {};
        config.owner = u8"tabs";
        config.style = luil::tab_bar_style { .variant = variant };
        config.items = {
            { .key = u8"a", .label = u8"aaaa", .icon = 0xea83, .closable = true, .indicator = luil::tab_indicator { .kind = luil::tab_indicator_kind::dot } },
            { .key = u8"b", .label = u8"bbbb", .icon = 0xea83, .closable = true },
        };
        config.selected = selected;
        config.tab_width = 110.0f;
        config.select = [](const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
        config.close = [](const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
        config.reorder = [](const std::u8string&, const std::u8string&) -> luil::input_action { return luil::make_app_action(0); };
        return arranged(std::make_unique<luil::tab_bar_element>(std::move(config)), { 0.0f, 0.0f, 460.0f, 70.0f });
    }

    // 탭 안에서 글과 글리프만 드는 자리다. 모양마다 다른 테, 칸막이, 강조선을 비킨다.
    [[nodiscard]] luil::rect_f tab_content(const luil::ui_tree& tree, const char8_t* const key)
    {
        const luil::rect_f box { tree.find({ luil::ui_element_kind::tab, key })->bounds() };
        return { box.x + 18.0f, box.y + 20.0f, box.width - 32.0f, box.height - 34.0f };
    }
}

TEST_CASE("High contrast draws tab labels without alpha", "[ui][raster][high-contrast][tab]")
{
    for (const luil::tab_bar_variant variant : { luil::tab_bar_variant::underline, luil::tab_bar_variant::connected, luil::tab_bar_variant::flat })
    {
        CAPTURE(static_cast<int>(variant));
        const luil::ui_tree tree { two_tabs(variant, u8"b") };
        const luil::rect_f tab { tree.find({ luil::ui_element_kind::tab, u8"a" })->bounds() };
        // 아이콘 칸 뒤, 닫기 단추 앞이라 이름만 든다.
        const luil::rect_f content { tab_content(tree, u8"a") };
        const luil::rect_f label { content.x + 44.0f, content.y, 80.0f, content.height };
        for (const luil::high_contrast_colors& colors : system_color_sets())
        {
            CAPTURE(colors.window_background);
            const luil::ui_color_palette contrast { luil::high_contrast_palette_for(colors) };
            const luil::testing::raster_frame frame { draw_tree(tree, contrast, luil::color_theme::high_contrast, {}) };
            CHECK(frame.count_color(label, colors.window_foreground) > 0);
            // 고른 탭은 글의 진하기가 아니라 바탕과 선으로 갈린다.
            const luil::testing::raster_frame chosen { draw_tree(two_tabs(variant, u8"a"), contrast, luil::color_theme::high_contrast, {}) };
            const int lines { chosen.count_color(tab, colors.emphasis) + chosen.count_color(tab, colors.window_foreground) };
            CHECK(lines > frame.count_color(tab, colors.emphasis) + frame.count_color(tab, colors.window_foreground));
        }

        // 다른 테마는 고르지 않은 탭의 이름을 낮춘다.
        for (const luil::color_theme theme : { luil::color_theme::dark, luil::color_theme::light })
        {
            CAPTURE(static_cast<int>(theme));
            luil::ui_color_palette palette { luil::color_palette_for(theme) };
            palette.primary_foreground = marker;
            CHECK(draw_tree(tree, palette, theme, {}).count_color(label, marker) == 0);
        }
    }
}

TEST_CASE("High contrast draws the tab being dragged in the disabled color instead of fading it", "[ui][raster][high-contrast][tab][drag]")
{
    for (const luil::tab_bar_variant variant : { luil::tab_bar_variant::connected, luil::tab_bar_variant::flat })
    {
        for (const char8_t* const selected : { u8"a", u8"b" })
        {
            CAPTURE(static_cast<int>(variant), selected == std::u8string_view { u8"a" });
            const luil::ui_tree tree { two_tabs(variant, selected) };
            const luil::ui_element_id tab { luil::ui_element_kind::tab, u8"a" };
            const luil::ui_element_id bar { tree.root()->id() };
            const luil::rect_f content { tab_content(tree, u8"a") };
            const luil::rect_f other { tab_content(tree, u8"b") };
            // 포인터가 원래 자리에 머물 때와 밖으로 나갔을 때다.
            for (const luil::interaction_snapshot& interaction : { dragging_over(tab, bar, u8"a"), dragging_over({}, bar, u8"a") })
            {
                for (luil::high_contrast_colors colors : system_color_sets())
                {
                    // 글 가장자리의 섞인 회색과 겹치지 않는 비활성 색이다.
                    colors.disabled_foreground = luil::make_ui_color(0, 120, 0);
                    CAPTURE(colors.window_background, interaction.hovered == tab);
                    const luil::ui_color_palette contrast { luil::high_contrast_palette_for(colors) };
                    const luil::testing::raster_frame frame { draw_with_glyphs(tree, contrast, luil::color_theme::high_contrast, interaction) };
                    CHECK(frame.count_color(content, colors.disabled_foreground) > 0);
                    CHECK(frame.count_color(content, colors.window_foreground) == 0);
                    CHECK(frame.count_color(content, colors.emphasis) == 0);
                    // 비활성 글자색은 highlight 위에서 읽힌다는 보장이 없어 hover 채움을 깔지 않는다.
                    CHECK(frame.count_color(content, colors.highlight_background) == 0);
                    CHECK(frame.count_color(other, colors.window_foreground) > 0);
                    CHECK(frame.count_color(other, colors.disabled_foreground) == 0);
                }

                // 다른 테마는 탭 전체를 흐린다.
                for (const luil::color_theme theme : { luil::color_theme::dark, luil::color_theme::light })
                {
                    CAPTURE(static_cast<int>(theme));
                    luil::ui_color_palette palette { luil::color_palette_for(theme) };
                    palette.primary_foreground = marker;
                    palette.disabled_foreground = second_marker;
                    const luil::testing::raster_frame frame { draw_with_glyphs(tree, palette, theme, interaction) };
                    CHECK(frame.count_color(content, second_marker) == 0);
                    CHECK(frame.count_color(content, marker) == 0);
                }
            }
        }
    }
}

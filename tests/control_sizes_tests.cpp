#include "luil/app/color_picker_popup.h"
#include "luil/app/menu_popup.h"
#include "luil/theme/ui_style.h"
#include "luil/ui/app_message.h"
#include "luil/ui/breadcrumb_element.h"
#include "luil/ui/check_element.h"
#include "luil/ui/choice_group_element.h"
#include "luil/ui/color_picker_element.h"
#include "luil/ui/command_palette.h"
#include "luil/ui/dialog_elements.h"
#include "luil/ui/dropdown_element.h"
#include "luil/ui/font_scale.h"
#include "luil/ui/group_element.h"
#include "luil/ui/grouped_list_element.h"
#include "luil/ui/info_bar_element.h"
#include "luil/ui/list_element.h"
#include "luil/ui/menu_bar_element.h"
#include "luil/ui/menu_element.h"
#include "luil/ui/slider_element.h"
#include "luil/ui/tab_bar_element.h"
#include "luil/ui/table_element.h"
#include "luil/ui/theme_picker_element.h"
#include "luil/ui/ui_tree.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
    // 글자 배율 표를 세웠다가 되돌린다.
    struct font_scale_guard
    {
        explicit font_scale_guard(const float ratio)
        {
            std::vector<float> sizes {};
            for (int size = 0; size <= 64; ++size)
                sizes.push_back(static_cast<float>(size) * ratio);
            REQUIRE(luil::set_system_font_sizes(std::move(sizes)));
        }

        ~font_scale_guard()
        {
            static_cast<void>(luil::set_system_font_sizes({}));
        }
    };

    [[nodiscard]] luil::ui_style touch_style()
    {
        luil::ui_style style { luil::default_ui_style() };
        style.metrics.controls = luil::touch_control_sizes(48.0f);
        return style;
    }

    [[nodiscard]] luil::check_config check_of(const luil::check_style style)
    {
        luil::check_config config {};
        config.owner = u8"check";
        config.style = style;
        return config;
    }

    [[nodiscard]] luil::menu_config menu_of(const std::size_t count)
    {
        luil::menu_config config {};
        config.owner = u8"menu";
        for (std::size_t index = 0; index < count; ++index)
            config.items.push_back({ .key = std::u8string(index + 1u, u8'a'), .label = u8"item" });
        return config;
    }
}

TEST_CASE("Built-in control sizes follow the platform while the desktop keeps the public constants", "[ui][control-sizes]")
{
    STATIC_REQUIRE(luil::default_control_sizes(luil::control_platform::desktop) == luil::ui_control_sizes {});
    STATIC_REQUIRE(luil::desktop_control_sizes() == luil::ui_control_sizes {});

    // 상수로 자리를 잡은 데스크톱 화면이 그대로 맞으려면 두 값이 필드마다 같아야 한다.
    constexpr luil::ui_control_sizes desktop { luil::default_control_sizes(luil::control_platform::desktop) };
    REQUIRE(desktop.control_height == luil::text_button_height);
    REQUIRE(desktop.control_height == luil::dropdown_height);
    REQUIRE(desktop.control_height == luil::menu_bar_height);
    REQUIRE(desktop.control_height == luil::color_picker_hex_height);
    REQUIRE(desktop.control_height == luil::command_palette_field_height);
    REQUIRE(desktop.choice_height == luil::choice_toggle_height);
    REQUIRE(desktop.row_height == luil::check_row_height);
    REQUIRE(desktop.row_height == luil::choice_radio_row_height);
    REQUIRE(desktop.row_height == luil::list_header_height);
    REQUIRE(desktop.header_height == luil::group_header_height);
    REQUIRE(desktop.header_height == luil::table_header_height);
    REQUIRE(desktop.menu_item_height == luil::menu_item_height);
    REQUIRE(desktop.slider_row_height == luil::slider_row_height);
    REQUIRE(desktop.check_size == luil::check_box_size);
    REQUIRE(desktop.check_size == luil::choice_radio_ring_size);
    REQUIRE(desktop.switch_width == luil::check_switch_width);
    REQUIRE(desktop.switch_height == luil::check_switch_height);
    REQUIRE(desktop.knob_size == luil::slider_knob_size);
    REQUIRE(desktop.input_clear_size == luil::text_input_clear_size);
    REQUIRE(desktop.input_spin_width == luil::text_input_spin_width);
    REQUIRE(desktop.expander_width == luil::list_expander_width);

    for (const auto& [platform, height] : { std::pair { luil::control_platform::ios, 44.0f }, std::pair { luil::control_platform::android, 48.0f } })
    {
        const luil::ui_control_sizes sizes { luil::default_control_sizes(platform) };
        REQUIRE(sizes == luil::touch_control_sizes(height));
        for (const float line : { sizes.control_height, sizes.choice_height, sizes.row_height, sizes.header_height, sizes.menu_item_height, sizes.slider_row_height })
            REQUIRE(line == height);
        // 표시 부분은 데스크톱보다 크고 줄 안에 든다.
        REQUIRE(sizes.check_size > desktop.check_size);
        REQUIRE(sizes.switch_width > desktop.switch_width);
        REQUIRE(sizes.switch_height > desktop.switch_height);
        REQUIRE(sizes.knob_size > desktop.knob_size);
        REQUIRE(sizes.input_clear_size > desktop.input_clear_size);
        REQUIRE(sizes.tab_close_size > desktop.tab_close_size);
        REQUIRE(sizes.switch_height < height);
        REQUIRE(luil::min_hit_size_of(sizes, platform) == height);
        // 모바일에서 데스크톱 크기를 골라도 누름 자리는 플랫폼의 기본이다.
        REQUIRE(luil::min_hit_size_of(luil::desktop_control_sizes(), platform) == height);
    }
    REQUIRE(luil::min_hit_size_of(desktop, luil::control_platform::desktop) == 0.0f);

    luil::ui_control_sizes off {};
    off.min_hit_size = 0.0f;
    REQUIRE(luil::min_hit_size_of(off, luil::control_platform::android) == 0.0f);

    // 내장 스타일은 크기를 적지 않으므로 이 빌드의 플랫폼 기본이다.
    REQUIRE(luil::default_ui_style().metrics.controls == luil::default_control_sizes());
    REQUIRE(luil::ui_metrics {}.controls == luil::default_control_sizes());
}

TEST_CASE("Height functions and preferred sizes answer with the given style's control sizes", "[ui][control-sizes]")
{
    const luil::ui_style style { touch_style() };
    const luil::ui_metrics& metrics { style.metrics };
    const luil::measure_context measure { .metrics = &metrics, .style = &style };

    REQUIRE(luil::check_element::height_for(check_of(luil::check_style::checkbox), metrics) == 48.0f);
    REQUIRE(luil::check_element::height_for(check_of(luil::check_style::toggle_chip), metrics) == 48.0f);
    REQUIRE(luil::check_element::indicator_width_for(check_of(luil::check_style::toggle_switch), metrics) == 48.0f);
    luil::check_config boxed { check_of(luil::check_style::checkbox) };
    REQUIRE(luil::check_element::indicator_width_for(boxed, metrics) == 22.0f);
    // 앱이 상자 하나에 정한 크기는 스타일보다 앞선다.
    boxed.box_size = 18.0f;
    REQUIRE(luil::check_element::indicator_width_for(boxed, metrics) == 18.0f);

    luil::choice_group_config choices {};
    choices.items = { { u8"a", u8"A" }, { u8"b", u8"B" } };
    choices.style = luil::choice_style::radio;
    REQUIRE(luil::choice_group_element::height_for(choices, metrics) == 96.0f);
    choices.style = luil::choice_style::toggle;
    REQUIRE(luil::choice_group_element::height_for(choices, metrics) == 48.0f);

    REQUIRE(luil::group_element::height_for({ .content_height = 50.0f }, metrics) == 98.0f);
    REQUIRE(luil::slider_element::height_for({}, metrics) == 48.0f);
    REQUIRE(luil::breadcrumb_element::height_for({}, metrics) == 48.0f);
    REQUIRE(luil::menu_row_height(metrics) == 48.0f);
    REQUIRE(luil::menu_element::height_for(menu_of(3), metrics) == 3.0f * 48.0f + 2.0f * luil::menu_padding);

    const luil::text_button_element button { { luil::application_element_kind(0), u8"b" }, { .text = u8"OK" } };
    REQUIRE(button.preferred_size(measure, 400.0f)->height == 48.0f);

    // 색 고르기는 16진 칸이 견본보다 높아지면 그만큼 높다.
    luil::color_picker_config picker {};
    picker.hex.emplace();
    REQUIRE(luil::color_picker_element::size_for(picker, metrics).height == luil::color_picker_element::size_for(picker, { .controls = luil::desktop_control_sizes() }).height + 48.0f - luil::color_picker_swatch_size);

    // 스타일만 준 문맥도 그 스타일의 치수로 잰다. 따로 준 치수가 스타일보다 앞선다.
    REQUIRE(button.preferred_size({ .style = &style }, 400.0f)->height == 48.0f);
    const luil::ui_metrics desktop { .controls = luil::desktop_control_sizes() };
    REQUIRE(button.preferred_size({ .metrics = &desktop, .style = &style }, 400.0f)->height == 28.0f);

    // 치수를 주지 않으면 내장 스타일로 답한다.
    REQUIRE(luil::slider_element::height_for({}) == luil::default_ui_style().metrics.controls.slider_row_height);
    REQUIRE(luil::menu_row_height() == luil::menu_row_height(luil::default_ui_style().metrics));
}

TEST_CASE("Controls placed at the public constants shrink into the slot instead of covering neighbors", "[ui][control-sizes]")
{
    const luil::ui_style style { touch_style() };
    for (const float scale : { 1.0f, 1.25f, 2.0f })
    {
        const auto arranged = [&](luil::ui_element& element, const float height) {
            const luil::rect_f slot { 10.0f, 20.0f, 200.0f * scale, height * scale };
            element.arrange({ .slot = slot, .scale = scale, .metrics = &style.metrics, .style = &style });
            CAPTURE(scale, height);
            REQUIRE(element.bounds().y >= slot.y);
            REQUIRE(element.bounds().y + element.bounds().height <= Catch::Approx(slot.y + slot.height));
        };

        for (const luil::check_style look : { luil::check_style::checkbox, luil::check_style::radio, luil::check_style::toggle_switch })
        {
            luil::check_element check { check_of(look) };
            arranged(check, luil::check_row_height);
            // 스타일로 잡은 자리에서는 스타일의 높이다.
            arranged(check, luil::check_element::height_for(check_of(look), style.metrics));
            REQUIRE(check.bounds().height == Catch::Approx(48.0f * scale));
        }
        luil::check_element chip { check_of(luil::check_style::toggle_chip) };
        arranged(chip, luil::text_button_height);

        luil::choice_group_config choices {};
        choices.items = { { u8"a", u8"A" }, { u8"b", u8"B" }, { u8"c", u8"C" } };
        choices.style = luil::choice_style::radio;
        luil::choice_group_element radios { choices };
        arranged(radios, 3.0f * luil::choice_radio_row_height);
        REQUIRE(radios.children()[1]->bounds().y == Catch::Approx(20.0f + luil::choice_radio_row_height * scale));
        choices.style = luil::choice_style::toggle;
        luil::choice_group_element toggles { choices };
        arranged(toggles, luil::choice_toggle_height);

        luil::group_element group { { .owner = u8"g", .title = u8"G", .content_height = 40.0f }, nullptr };
        arranged(group, luil::group_header_height + 40.0f);

        std::vector<luil::list_group> groups {};
        groups.push_back({ .key = u8"a", .title = u8"A", .content_height = 30.0f });
        groups.push_back({ .key = u8"b", .title = u8"B", .content_height = 50.0f });
        luil::grouped_list_element list { { .owner = u8"l" }, std::move(groups) };
        arranged(list, 2.0f * luil::list_header_height + 80.0f);
        REQUIRE(list.content_height(style.metrics) == 176.0f);

        // 손잡이가 낮은 줄 안으로 줄면 도는 거리도 그 손잡이로 정해진다.
        luil::slider_element slider { { luil::application_element_kind(1), u8"s" }, { .maximum = 100.0f } };
        arranged(slider, luil::slider_row_height);
        REQUIRE(slider.travel() == Catch::Approx((200.0f - luil::slider_row_height) * scale));
        arranged(slider, 48.0f);
        REQUIRE(slider.travel() == Catch::Approx((200.0f - 22.0f) * scale));

        luil::accent_picker_element accents { {} };
        arranged(accents, luil::accent_picker_element::height_for({}, 200.0f, { .controls = luil::desktop_control_sizes() }));
        arranged(accents, luil::accent_picker_element::height_for({}, 200.0f, style.metrics));
    }
}

TEST_CASE("Text rows grow with the system text scale and drawn parts do not", "[ui][control-sizes]")
{
    const luil::ui_metrics metrics { .controls = luil::desktop_control_sizes() };
    {
        const font_scale_guard guard { 1.5f };
        REQUIRE(luil::scaled_control_height(28.0f) == Catch::Approx(42.0f));
        REQUIRE(luil::check_element::height_for({}, metrics) == Catch::Approx(36.0f));
        REQUIRE(luil::menu_row_height(metrics) == Catch::Approx(39.0f));
        // 입력 칸 아래의 오류 줄도 글이 서는 줄이다.
        luil::text_input_config input {};
        input.error = u8"error";
        REQUIRE(luil::text_input_element::error_height_for(input) == Catch::Approx(24.0f));
        REQUIRE(luil::slider_element::height_for({}, metrics) == 20.0f);
        REQUIRE(luil::check_element::indicator_width_for({}, metrics) == 14.0f);

        // 상수로 잡은 자리에서는 상수의 높이다. 키운 글자 때문에 이웃을 덮지 않는다.
        luil::check_element check { {} };
        check.arrange({ .slot = { 0.0f, 0.0f, 100.0f, luil::check_row_height }, .metrics = &metrics });
        REQUIRE(check.bounds().height == luil::check_row_height);
    }
    // 글자를 줄여도 누르는 줄은 낮아지지 않는다.
    const font_scale_guard guard { 0.8f };
    REQUIRE(luil::scaled_control_height(28.0f) == 28.0f);
}

TEST_CASE("Popups measure and arrange menus with the style they carry", "[ui][control-sizes][menu]")
{
    const auto style { std::make_shared<const luil::ui_style>(touch_style()) };
    luil::menu_popup_config config {};
    config.id = u8"menu";
    config.width = 200.0f;
    config.style = style;
    const luil::ui_popup popup { luil::make_menu_popup(menu_of(3), config) };
    REQUIRE(popup.height == 3.0f * 48.0f + 2.0f * luil::menu_padding);
    REQUIRE(popup.tree->root()->children()[2]->bounds().height == 48.0f);
    REQUIRE(popup.tree->root()->children()[2]->bounds().y == luil::menu_padding + 96.0f);

    // 하위 메뉴는 부모의 스타일로 높이와 상한을 센다. 적어도 그 스타일의 한 줄은 보인다.
    luil::menu_popup_config child {};
    child.id = u8"child";
    child.width = 100.0f;
    child.fit_to_limit = true;
    const luil::ui_popup placed { luil::make_submenu_popup(popup, u8"aa", menu_of(4), child, { 0.0f, 0.0f, 600.0f, 40.0f }) };
    REQUIRE(placed.height == 48.0f + 2.0f * luil::menu_padding);

    luil::command_palette_config palette {};
    palette.owner = u8"palette";
    const float height { luil::command_palette_height(palette, style->metrics) };
    const luil::ui_tree tree { luil::make_arranged_tree(luil::make_command_palette(palette, style->metrics), { 0.0f, 0.0f, 400.0f, height }, 1.0f, {}, style) };
    const luil::ui_element* const field { tree.find({ luil::ui_element_kind::command_palette_search, u8"palette" }) };
    const luil::ui_element* const menu { tree.find({ luil::ui_element_kind::menu, u8"palette" }) };
    REQUIRE(field != nullptr);
    REQUIRE(menu != nullptr);
    REQUIRE(field->bounds().height == 48.0f);
    REQUIRE(menu->bounds().y + menu->bounds().height == height - luil::command_palette_padding);
    REQUIRE(menu->children()[0]->bounds().height == 48.0f);
}

TEST_CASE("Input buttons take the style's size and stay inside a low field", "[ui][control-sizes][text-input]")
{
    const luil::ui_style style { touch_style() };
    luil::text_input_config config {};
    config.clear = [](const luil::ui_action_context&) { return std::vector<luil::input_action> {}; };
    REQUIRE(luil::text_input_element::trailing_width_for(config, style.metrics) == 32.0f + luil::text_input_icon_gap);
    luil::text_input_element input { { luil::application_element_kind(2), u8"input" }, {}, config };
    const auto clear_at = [&](const float height) {
        input.arrange({ .slot = { 0.0f, 0.0f, 200.0f, height }, .metrics = &style.metrics, .style = &style });
        return input.children()[0]->bounds();
    };
    REQUIRE(clear_at(48.0f) == luil::rect_f { 164.0f, 8.0f, 32.0f, 32.0f });
    REQUIRE(clear_at(28.0f) == luil::rect_f { 170.0f, 1.0f, 26.0f, 26.0f });
}

TEST_CASE("Tables and tabs read their part sizes from the style", "[ui][control-sizes][table]")
{
    const luil::ui_style style { touch_style() };

    // 머리글이 높아지면 본문이 그만큼 낮아 세로 막대가 먼저 선다. 앱이 미리 셈하는 답도 같은 치수를 쓴다.
    luil::table_config table {};
    table.owner = u8"table";
    luil::table_column name {};
    name.key = u8"name";
    name.width = 100.0f;
    table.columns.push_back(std::move(name));
    table.rows.scroll = [](float) { return luil::input_action { luil::app_message { 0 } }; };
    const float content { 160.0f };
    REQUIRE_FALSE(luil::table_scrollbars_for(table, content, 300.0f, 200.0f, 1.0f, { .controls = luil::desktop_control_sizes() }).vertical);
    REQUIRE(luil::table_scrollbars_for(table, content, 300.0f, 200.0f, 1.0f, style.metrics).vertical);

    luil::tab_bar_config tabs {};
    tabs.items.push_back({ .key = u8"a", .label = u8"A", .closable = true });
    tabs.close = [](const std::u8string&) { return luil::input_action { luil::app_message { 0 } }; };
    const auto close_box = [&](const float height) {
        const luil::ui_tree tree { luil::make_arranged_tree(std::make_unique<luil::tab_bar_element>(tabs), { 0.0f, 0.0f, 300.0f, height }, 1.0f, {}, nullptr, &style) };
        const luil::ui_element* const close { tree.find({ luil::ui_element_kind::tab_close, u8"a" }) };
        REQUIRE(close != nullptr);
        return close->bounds();
    };
    REQUIRE(close_box(48.0f).height == 28.0f);
    // 낮은 막대에서는 닫기 단추가 막대 안으로 줄어든다.
    REQUIRE(close_box(24.0f).height == 24.0f);
    REQUIRE(close_box(24.0f).y == 0.0f);
}

TEST_CASE("An info bar grows so that an enlarged action button stays inside", "[ui][control-sizes]")
{
    const luil::ui_style style { touch_style() };
    luil::info_bar_config config {};
    config.owner = u8"bar";
    config.message = u8"message";
    config.action_label = u8"Do";
    config.action = [](const luil::ui_action_context&) { return std::vector<luil::input_action> {}; };
    luil::info_bar_element bar { config };
    const luil::text_measurer measurer { [](const std::u8string_view text, const float size) { return static_cast<float>(text.size()) * size / 2.0f; } };
    const float height { bar.preferred_size({ .measurer = &measurer, .metrics = &style.metrics, .style = &style }, 600.0f)->height };
    bar.arrange({ .slot = { 0.0f, 0.0f, 600.0f, height }, .measurer = &measurer, .metrics = &style.metrics, .style = &style });
    const luil::rect_f action { bar.children()[0]->bounds() };
    REQUIRE(action.height == 48.0f);
    REQUIRE(action.y >= 0.0f);
    REQUIRE(action.y + action.height <= height);
}

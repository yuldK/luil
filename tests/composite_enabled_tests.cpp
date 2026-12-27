#include "luil/ui/app_bar_element.h"
#include "luil/ui/breadcrumb_element.h"
#include "luil/ui/calendar_element.h"
#include "luil/ui/caption_element.h"
#include "luil/ui/choice_group_element.h"
#include "luil/ui/color_picker_element.h"
#include "luil/ui/combo_box_element.h"
#include "luil/ui/dialog_elements.h"
#include "luil/ui/dock_element.h"
#include "luil/ui/group_element.h"
#include "luil/ui/grouped_list_element.h"
#include "luil/ui/info_bar_element.h"
#include "luil/ui/label_element.h"
#include "luil/ui/list_element.h"
#include "luil/ui/markdown_element.h"
#include "luil/ui/menu_bar_element.h"
#include "luil/ui/menu_element.h"
#include "luil/ui/rating_element.h"
#include "luil/ui/scroll_area_element.h"
#include "luil/ui/sheet_host_element.h"
#include "luil/ui/sidebar_element.h"
#include "luil/ui/split_button_element.h"
#include "luil/ui/tab_bar_element.h"
#include "luil/ui/table_element.h"
#include "luil/ui/teaching_tip_element.h"
#include "luil/ui/text_area_element.h"
#include "luil/ui/theme_picker_element.h"
#include "luil/ui/time_picker_element.h"
#include "luil/ui/toast_element.h"
#include "luil/ui/ui_tree.h"
#include "luil/ui/virtual_list_element.h"
#include "luil/ui/zoom_view_element.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// 부품을 스스로 조립하는 요소를 끄면 그 부품도 꺼진다. 비활성은 자식에게 저절로 번지지 않으므로 요소마다 전한다
// (docs/concepts/ui-element.md).
namespace {
    [[nodiscard]] luil::input_action nothing()
    {
        return luil::input_action {};
    }

    [[nodiscard]] luil::ui_action acting()
    {
        return [](const luil::ui_action_context&) { return std::vector<luil::input_action> { nothing() }; };
    }

    // 누르거나 끌거나 초점을 받는 자리인가.
    [[nodiscard]] bool takes_input(const luil::ui_element& element)
    {
        constexpr std::array triggers { luil::ui_trigger::left_click, luil::ui_trigger::right_click, luil::ui_trigger::double_click, luil::ui_trigger::middle_click, luil::ui_trigger::back_click, luil::ui_trigger::forward_click };
        for (const luil::ui_trigger trigger : triggers)
            if (element.action(trigger) != nullptr)
                return true;
        return element.drag() != nullptr || element.drop() != nullptr || element.pointer_drag() != nullptr || element.key_step() != nullptr
            || element.scroll() != nullptr || element.tab_stop();
    }

    void collect(const luil::ui_element& element, std::vector<std::u8string>& live, std::size_t& parts)
    {
        for (const auto& child : element.children())
        {
            if (child->visible() == false)
                continue;
            if (takes_input(*child))
            {
                ++parts;
                if (child->enabled())
                    live.push_back(std::u8string { child->id().owner } + u8"#" + std::u8string(1, static_cast<char8_t>(u8'0' + static_cast<unsigned>(child->id().kind) % 10u)));
            }
            collect(*child, live, parts);
        }
    }

    using factory = std::function<std::unique_ptr<luil::ui_element>()>;

    // 켜진 채로는 부품이 있고(시험이 비어 있지 않고), 끈 채로는 살아 있는 부품이 없어야 한다.
    void check_disabled_parts(const factory& make, const luil::rect_f slot = { 0.0f, 0.0f, 400.0f, 300.0f }, const luil::text_measurer* measurer = nullptr)
    {
        {
            auto element { make() };
            element->arrange({ .slot = slot, .scale = 1.0f, .measurer = measurer });
            std::vector<std::u8string> live {};
            std::size_t parts { 0 };
            collect(*element, live, parts);
            REQUIRE(live.empty() == false);
        }
        auto element { make() };
        element->set_enabled(false);
        element->arrange({ .slot = slot, .scale = 1.0f, .measurer = measurer });
        std::vector<std::u8string> live {};
        std::size_t parts { 0 };
        collect(*element, live, parts);
        std::string names {};
        for (const std::u8string& name : live)
            names.append(name.begin(), name.end()).append(" ");
        INFO("살아 있는 부품: " << names);
        REQUIRE(live.empty());
        const luil::ui_tree tree { std::move(element) };
        REQUIRE(tree.focus_order().empty());
    }

    [[nodiscard]] std::function<luil::input_action(const std::u8string&)> by_key()
    {
        return [](const std::u8string&) { return nothing(); };
    }

    [[nodiscard]] std::function<luil::input_action(float)> by_value()
    {
        return [](float) { return nothing(); };
    }

    [[nodiscard]] luil::virtual_list_config rows_config()
    {
        luil::virtual_list_config config {};
        config.owner = u8"rows";
        for (int index { 0 }; index < 40; ++index)
            config.items.push_back({ .key = std::u8string(1, static_cast<char8_t>(u8'A' + index)), .label = u8"row", .expansion = index == 0 ? luil::list_expansion::collapsed : luil::list_expansion::none });
        config.select = by_key();
        config.activate = by_key();
        config.set_expanded = [](const std::u8string&, bool) { return nothing(); };
        config.scroll = by_value();
        config.scroll_to = by_value();
        return config;
    }
}

TEST_CASE("Disabling a list disables the rows and the bar it assembles", "[ui][enabled][composite]")
{
    SECTION("list_element")
    {
        check_disabled_parts([] {
            luil::list_config config {};
            config.owner = u8"list";
            for (int index { 0 }; index < 40; ++index)
                config.items.push_back({ .key = std::u8string(1, static_cast<char8_t>(u8'A' + index)), .label = u8"row" });
            config.items.front().expansion = luil::list_expansion::collapsed;
            config.select = by_key();
            config.toggle = by_key();
            config.set_expanded = [](const std::u8string&, bool) { return nothing(); };
            config.scroll = by_value();
            config.scroll_to = by_value();
            return std::make_unique<luil::list_element>(std::move(config));
        });
    }

    SECTION("virtual_list_element")
    {
        check_disabled_parts([] { return std::make_unique<luil::virtual_list_element>(rows_config()); });
    }

    SECTION("table_element")
    {
        check_disabled_parts([] {
            luil::table_config config {};
            config.owner = u8"table";
            config.columns = { { .key = u8"name", .header = u8"이름", .width = 300.0f }, { .key = u8"size", .header = u8"크기", .width = 300.0f } };
            config.rows = rows_config();
            config.cell_text = [](const luil::virtual_list_item&, std::size_t, const luil::table_column&) { return std::u8string { u8"cell" }; };
            config.sort_request = by_key();
            config.resize_column = [](const std::u8string&, float) { return nothing(); };
            config.scroll_horizontal = by_value();
            config.scroll_horizontal_to = by_value();
            config.check_column = u8"name";
            config.check_state_of = [](const luil::virtual_list_item&, std::size_t) { return luil::check_state::unchecked; };
            config.toggle_check = by_key();
            return std::make_unique<luil::table_element>(std::move(config));
        });
    }

    SECTION("table_element column positions")
    {
        // 순서의 값은 누름도 초점도 받지 않고 보조 기술만 바꾼다.
        for (const bool enabled : { true, false })
        {
            luil::table_config config {};
            config.owner = u8"table";
            config.columns = { { .key = u8"name", .header = u8"이름", .width = 100.0f }, { .key = u8"size", .header = u8"크기", .width = 100.0f } };
            config.rows = rows_config();
            config.cell_text = [](const luil::virtual_list_item&, std::size_t, const luil::table_column&) { return std::u8string { u8"cell" }; };
            config.reorder_column = [](const std::u8string&, const std::u8string&) { return nothing(); };
            auto table { std::make_unique<luil::table_element>(std::move(config)) };
            table->set_enabled(enabled);
            table->arrange({ { 0.0f, 0.0f, 400.0f, 300.0f }, 1.0f });
            std::size_t positions { 0 };
            const std::function<void(const luil::ui_element&)> visit = [&](const luil::ui_element& element) {
                if (element.id().kind == luil::ui_element_kind::table_column_position)
                {
                    ++positions;
                    CHECK(element.enabled() == enabled);
                }
                for (const auto& child : element.children())
                    visit(*child);
            };
            visit(*table);
            REQUIRE(positions == 2u);
        }
    }

    SECTION("grouped_list_element")
    {
        check_disabled_parts([] {
            std::vector<luil::list_group> groups {};
            groups.push_back({ .key = u8"g", .title = u8"묶음" });
            return std::make_unique<luil::grouped_list_element>(luil::grouped_list_config { .owner = u8"grouped", .activate = [](const std::u8string&) { return nothing(); } }, std::move(groups));
        });
    }

    SECTION("group_element")
    {
        check_disabled_parts([] { return std::make_unique<luil::group_element>(luil::group_config { .owner = u8"group", .title = u8"묶음", .toggle = acting() }); });
    }
}

TEST_CASE("Disabling a bar or a menu disables the buttons it assembles", "[ui][enabled][composite]")
{
    SECTION("tab_bar_element")
    {
        check_disabled_parts(
            [] {
                luil::tab_bar_config config {};
                config.owner = u8"tabs";
                for (int index { 0 }; index < 12; ++index)
                    config.items.push_back({ .key = std::u8string(1, static_cast<char8_t>(u8'a' + index)), .label = u8"tab", .closable = true });
                config.selected = u8"a";
                config.min_tab_width = 100.0f;
                config.overflow_mode = luil::tab_overflow_mode::step;
                config.scroll_offset = 100.0f;
                config.select = by_key();
                config.close = by_key();
                config.scroll = by_value();
                config.overflow = acting();
                return std::make_unique<luil::tab_bar_element>(std::move(config));
            },
            { 0.0f, 0.0f, 600.0f, 32.0f });
    }

    SECTION("menu_element")
    {
        check_disabled_parts([] {
            luil::menu_config config {};
            config.owner = u8"menu";
            config.items = { { .key = u8"open", .label = u8"열기" } };
            config.select = by_key();
            return std::make_unique<luil::menu_element>(std::move(config));
        });
    }

    SECTION("menu_bar_element")
    {
        check_disabled_parts([] {
            luil::menu_bar_config config {};
            config.owner = u8"bar";
            config.items = { { .key = u8"file", .label = u8"파일" } };
            config.set_state = [](const luil::menu_bar_state&) { return nothing(); };
            return std::make_unique<luil::menu_bar_element>(std::move(config));
        });
    }

    SECTION("breadcrumb_element")
    {
        check_disabled_parts([] {
            luil::breadcrumb_config config {};
            config.owner = u8"crumbs";
            config.segments = { { .key = u8"a", .label = u8"a", .has_children = true }, { .key = u8"b", .label = u8"b" } };
            config.navigate = by_key();
            config.open_children = [](const std::u8string&, const luil::ui_action_context&) { return nothing(); };
            return std::make_unique<luil::breadcrumb_element>(std::move(config));
        });
    }

    SECTION("app_bar_element")
    {
        check_disabled_parts([] {
            luil::app_bar_config config {};
            config.title = u8"제목";
            config.navigation = luil::app_bar_button { .glyph = U'<', .label = u8"뒤로", .action = acting() };
            config.actions = { { .glyph = U'+', .label = u8"더하기", .action = acting() } };
            return std::make_unique<luil::app_bar_element>(std::move(config));
        });
    }

    SECTION("caption_element")
    {
        check_disabled_parts([] {
            luil::caption_config config {};
            config.title = u8"제목";
            config.app_buttons = { { .key = u8"pin", .glyph = U'+', .tooltip = u8"고정", .action = acting() } };
            return std::make_unique<luil::caption_element>(std::move(config));
        });
    }

    SECTION("split_button_element")
    {
        check_disabled_parts(
            [] {
                luil::split_button_config config {};
                config.owner = u8"split";
                config.look.text = u8"저장";
                config.invoke = acting();
                config.set_open = [](bool) { return nothing(); };
                return std::make_unique<luil::split_button_element>(std::move(config));
            },
            { 0.0f, 0.0f, 200.0f, 28.0f });
    }
}

TEST_CASE("Disabling a notice or a panel disables the controls it assembles", "[ui][enabled][composite]")
{
    SECTION("info_bar_element")
    {
        check_disabled_parts([] {
            luil::info_bar_config config {};
            config.owner = u8"info";
            config.message = u8"알림";
            config.action_label = u8"하기";
            config.action = acting();
            config.close = acting();
            return std::make_unique<luil::info_bar_element>(std::move(config));
        });
    }

    SECTION("teaching_tip_element")
    {
        check_disabled_parts([] {
            luil::teaching_tip_config config {};
            config.owner = u8"tip";
            config.title = u8"안내";
            config.body = u8"본문";
            config.primary = luil::teaching_tip_button { .text = u8"다음", .action = acting() };
            config.dismiss = [](luil::teaching_tip_dismiss_reason) { return nothing(); };
            return std::make_unique<luil::teaching_tip_element>(std::move(config));
        });
    }

    SECTION("toast_element")
    {
        check_disabled_parts(
            [] {
                luil::toast_config config {};
                config.id = u8"toast";
                config.text = u8"알림";
                config.action_label = u8"되돌리기";
                config.action = acting();
                config.shown_at = std::chrono::steady_clock::now();
                return std::make_unique<luil::toast_element>(std::move(config));
            },
            { 0.0f, 0.0f, 320.0f, 40.0f });
    }

    SECTION("toast_stack_element")
    {
        check_disabled_parts([] {
            luil::toast_config toast {};
            toast.id = u8"toast";
            toast.text = u8"알림";
            toast.action_label = u8"되돌리기";
            toast.action = acting();
            toast.shown_at = std::chrono::steady_clock::now();
            return std::make_unique<luil::toast_stack_element>(luil::toast_stack_config { .owner = u8"toasts" }, std::vector<luil::toast_config> { toast });
        });
    }

    SECTION("sidebar_element")
    {
        check_disabled_parts([] {
            luil::sidebar_config config {};
            config.owner = u8"side";
            config.toggle = acting();
            config.resize = [](float) { return nothing(); };
            return std::make_unique<luil::sidebar_element>(std::move(config));
        });
    }

    SECTION("sheet_host_element")
    {
        check_disabled_parts([] {
            luil::sheet_host_config config {};
            config.owner = u8"sheet";
            config.dismiss = [](luil::sheet_dismiss_reason) { return nothing(); };
            config.drag = by_value();
            config.settle = [](luil::sheet_detent) { return nothing(); };
            return std::make_unique<luil::sheet_host_element>(std::move(config));
        });
    }

    SECTION("scroll_area_element")
    {
        check_disabled_parts([] {
            luil::scroll_area_config config {};
            config.owner = u8"area";
            config.content_height = 1000.0f;
            config.scroll = by_value();
            config.scroll_to = by_value();
            return std::make_unique<luil::scroll_area_element>(std::move(config));
        });
    }

    SECTION("zoom_controls_element")
    {
        check_disabled_parts(
            [] {
                luil::zoom_controls_config config {};
                config.view.owner = u8"zoom";
                config.view.zoom_to = by_value();
                config.view.zoom_by = [](float, luil::zoom_point) { return nothing(); };
                config.viewport = { 100.0f, 100.0f };
                return std::make_unique<luil::zoom_controls_element>(std::move(config));
            },
            { 0.0f, 0.0f, 300.0f, 32.0f });
    }

    SECTION("dock_element")
    {
        check_disabled_parts([] {
            luil::dock_config config {};
            config.owner = u8"dock";
            luil::dock_node left { .key = u8"left", .panels = { u8"one" }, .selected = u8"one" };
            luil::dock_node right { .key = u8"right", .panels = { u8"two" }, .selected = u8"two" };
            config.layout.root.children = { left, right };
            config.panels = { { .key = u8"one", .label = u8"하나" }, { .key = u8"two", .label = u8"둘" } };
            config.change = [](luil::dock_command) { return nothing(); };
            return std::make_unique<luil::dock_element>(std::move(config));
        });
    }

    SECTION("dock_element with a header over a floating group")
    {
        check_disabled_parts([] {
            luil::dock_config config {};
            config.owner = u8"dock";
            config.layout.floating.push_back({ .group = { .key = u8"floating", .panels = { u8"one" }, .selected = u8"one" } });
            config.panels = { { .key = u8"one", .label = u8"하나" } };
            config.change = [](luil::dock_command) { return nothing(); };
            config.floating_header = [](const luil::dock_floating_context&) {
                return std::make_unique<luil::label_element>(luil::ui_element_id { luil::application_element_kind(0), u8"header" }, luil::label_config {});
            };
            return std::make_unique<luil::dock_element>(std::move(config));
        });
    }
}

TEST_CASE("Disabling a field or a picker disables the parts it assembles", "[ui][enabled][composite]")
{
    SECTION("text_input_element의 지우기·스핀 단추")
    {
        check_disabled_parts(
            [] {
                luil::text_input_config config {};
                config.clear = acting();
                config.number = luil::text_input_number { .range = { .minimum = 0.0, .maximum = 10.0 }, .change_to = [](std::u8string) { return nothing(); }, .spin_buttons = true };
                return std::make_unique<luil::text_input_element>(luil::ui_element_id { luil::application_element_kind(0), u8"number" }, luil::text_input_view { .text = u8"1" }, std::move(config));
            },
            { 0.0f, 0.0f, 200.0f, 28.0f });
    }

    SECTION("combo_box_element")
    {
        check_disabled_parts(
            [] {
                luil::combo_box_config config {};
                config.set_open = [](bool) { return nothing(); };
                return std::make_unique<luil::combo_box_element>(luil::ui_element_id { luil::application_element_kind(0), u8"combo" }, luil::text_input_view {}, std::move(config));
            },
            { 0.0f, 0.0f, 200.0f, 28.0f });
    }

    SECTION("text_area_element의 링크와 가로 막대")
    {
        check_disabled_parts([] {
            luil::text_area_config config {};
            config.wrap = false;
            config.scroll = by_value();
            config.scroll_horizontal = by_value();
            config.scroll_horizontal_to = by_value();
            config.links = std::make_shared<const std::vector<luil::text_link>>(std::vector<luil::text_link> { { .begin = 0, .end = 4, .destination = u8"https://example.com" } });
            config.activate_link = [](std::u8string_view) { return nothing(); };
            return std::make_unique<luil::text_area_element>(luil::ui_element_id { luil::application_element_kind(0), u8"area" }, luil::text_input_view { .text = u8"link and a very long line" }, std::move(config));
        });
    }

    SECTION("markdown_element의 링크")
    {
        // core 시험의 빈 글꼴로는 링크 폭이 0이다. 켜고 끌 때 모두 링크가 문서에 보이도록 잰다.
        const luil::text_measurer measure { [](const std::u8string_view text, const float size) { return static_cast<float>(text.size()) * size * 0.5f; } };
        check_disabled_parts(
            [] {
                luil::markdown_config config {};
                config.text = u8"[링크](https://example.com)";
                config.activate_link = [](std::u8string_view) { return nothing(); };
                return std::make_unique<luil::markdown_element>(luil::ui_element_id { luil::application_element_kind(0), u8"markdown" }, std::move(config));
            },
            { 0.0f, 0.0f, 400.0f, 300.0f }, &measure);
    }

    SECTION("calendar_element")
    {
        check_disabled_parts([] {
            luil::calendar_config config {};
            config.owner = u8"calendar";
            config.cursor = std::chrono::year { 2030 } / std::chrono::January / std::chrono::day { 15 };
            config.select = [](std::chrono::year_month_day) { return nothing(); };
            config.move_to = [](std::chrono::year_month_day) { return nothing(); };
            return std::make_unique<luil::calendar_element>(std::move(config));
        });
    }

    SECTION("color_picker_element")
    {
        check_disabled_parts([] {
            luil::color_picker_config config {};
            config.owner = u8"color";
            config.presets = { { .color = luil::make_ui_color(1, 2, 3) } };
            config.change_to = [](luil::hsv_color) { return nothing(); };
            return std::make_unique<luil::color_picker_element>(std::move(config));
        });
    }

    SECTION("rating_element")
    {
        check_disabled_parts([] {
            luil::rating_config config {};
            config.owner = u8"rating";
            config.change_to = by_value();
            return std::make_unique<luil::rating_element>(std::move(config));
        });
    }

    SECTION("choice_group_element")
    {
        check_disabled_parts([] {
            luil::choice_group_config config {};
            config.owner = u8"choice";
            config.items = { { .value = u8"a", .label = u8"가" } };
            config.select = by_key();
            return std::make_unique<luil::choice_group_element>(std::move(config));
        });
    }
}

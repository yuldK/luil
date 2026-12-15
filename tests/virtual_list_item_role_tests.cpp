#include "luil/ui/virtual_list_element.h"

#include "luil/theme/ui_theme.h"
#include "luil/ui/accessibility.h"
#include "luil/ui/app_message.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_interaction.h"
#include "luil/ui/ui_tree.h"
#include "raster_probe.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace {
    struct move_intent
    {
        std::u8string key {};
    };

    struct select_intent
    {
        std::u8string key {};
    };

    [[nodiscard]] std::chrono::steady_clock::time_point at(const int milliseconds)
    {
        return std::chrono::steady_clock::time_point {} + std::chrono::milliseconds { milliseconds };
    }

    template<typename message_type>
    [[nodiscard]] const message_type* message_at(const std::vector<luil::input_action>& actions, const std::size_t index)
    {
        if (index >= actions.size())
            return nullptr;
        const auto* const message { std::get_if<luil::app_message>(&actions[index]) };
        return message != nullptr ? message->get<message_type>() : nullptr;
    }

    [[nodiscard]] luil::virtual_list_item entry(const std::u8string& key, const std::optional<luil::access_role> role = std::nullopt)
    {
        luil::virtual_list_item item {};
        item.key = key;
        item.label = key;
        item.role = role;
        return item;
    }

    // 묶음 제목 둘과 구분 줄 하나가 항목 넷 사이에 선 목록이다.
    //  0 "최근"(제목) 1 a 2 b 3 ─(구분) 4 "고정"(제목) 5 c 6 d
    [[nodiscard]] luil::virtual_list_config grouped_config()
    {
        luil::virtual_list_config config {};
        config.owner = u8"groups";
        config.row_height = 20.0f;
        config.items = {
            entry(u8"최근", luil::access_role::header),
            entry(u8"a"),
            entry(u8"b"),
            entry(u8"rule", luil::access_role::separator),
            entry(u8"고정", luil::access_role::header),
            entry(u8"c"),
            entry(u8"d"),
        };
        config.items[3].label.clear();
        config.items[3].height = 9.0f;
        config.move = [](const std::u8string& key) { return luil::make_app_action(move_intent { key }); };
        config.select = [](const std::u8string& key) { return luil::make_app_action(select_intent { key }); };
        return config;
    }

    [[nodiscard]] std::shared_ptr<const luil::ui_tree> published(luil::virtual_list_config config, const float scale = 1.0f)
    {
        return std::make_shared<const luil::ui_tree>(
            luil::make_arranged_tree(std::make_unique<luil::virtual_list_element>(std::move(config)), { 0.0f, 0.0f, 200.0f * scale, 300.0f * scale }, scale));
    }

    [[nodiscard]] const luil::ui_element& row(const luil::ui_tree& tree, const std::u8string& key)
    {
        const luil::ui_element* const element { tree.find(luil::virtual_list_row_id(u8"groups", key)) };
        REQUIRE(element != nullptr);
        return *element;
    }

    [[nodiscard]] const luil::virtual_list_element& list_of(const luil::ui_tree& tree)
    {
        const luil::ui_element* const element { tree.find({ luil::ui_element_kind::virtual_list, u8"groups" }) };
        REQUIRE(element != nullptr);
        return static_cast<const luil::virtual_list_element&>(*element);
    }
}

TEST_CASE("Only header, group, static text and separator roles make a row a non-entry", "[ui][list][item-role]")
{
    REQUIRE(luil::virtual_list_item {}.role.has_value() == false);
    for (const luil::access_role role : { luil::access_role::header, luil::access_role::group, luil::access_role::static_text, luil::access_role::separator })
    {
        const luil::virtual_list_item item { entry(u8"x", role) };
        REQUIRE(luil::virtual_list_item_role(item, luil::access_role::list_item) == role);
        REQUIRE_FALSE(luil::virtual_list_item_is_entry(item));
        REQUIRE_FALSE(luil::virtual_list_item_selectable(item));
    }
    // 다른 값은 비운 것과 같다 — 항목의 역할은 목록의 `row_role`이 정한다.
    for (const luil::access_role role : { luil::access_role::button, luil::access_role::list_item, luil::access_role::tree_item, luil::access_role::none })
    {
        const luil::virtual_list_item item { entry(u8"x", role) };
        REQUIRE(luil::virtual_list_item_role(item, luil::access_role::data_item) == luil::access_role::data_item);
        REQUIRE(luil::virtual_list_item_is_entry(item));
        REQUIRE(luil::virtual_list_item_selectable(item));
    }
    // 흐린 항목은 항목이지만 고를 수 없다.
    luil::virtual_list_item dimmed { entry(u8"x") };
    dimmed.enabled = false;
    REQUIRE(luil::virtual_list_item_is_entry(dimmed));
    REQUIRE_FALSE(luil::virtual_list_item_selectable(dimmed));
}

TEST_CASE("Keyboard steps and type-ahead skip header and separator rows like disabled ones", "[ui][list][item-role]")
{
    const luil::virtual_list_config config { grouped_config() };
    const std::vector<luil::virtual_list_item>& items { config.items };
    REQUIRE(luil::virtual_list_step_target(items, std::nullopt, luil::value_step::increase, 1) == 1u);
    REQUIRE(luil::virtual_list_step_target(items, 2u, luil::value_step::increase, 1) == 5u);
    REQUIRE(luil::virtual_list_step_target(items, 5u, luil::value_step::decrease, 1) == 2u);
    REQUIRE(luil::virtual_list_step_target(items, 6u, luil::value_step::minimum, 1) == 1u);
    REQUIRE(luil::virtual_list_step_target(items, 1u, luil::value_step::maximum, 1) == 6u);
    // 제목 이름으로는 찾지 않는다.
    REQUIRE_FALSE(luil::virtual_list_search_target(items, std::nullopt, u8"최", true).has_value());

    // 실물 controller에서도 ↓가 제목을 건너뛴다.
    luil::virtual_list_config at_b { grouped_config() };
    at_b.cursor = u8"b";
    luil::interaction_controller controller {};
    controller.set_tree(published(std::move(at_b)));
    static_cast<void>(controller.process(luil::key_pressed_event { luil::key_code::tab, false, false, false, false, at(0) }));
    REQUIRE(controller.snapshot().focused == luil::ui_element_id { luil::ui_element_kind::virtual_list, u8"groups" });
    const std::vector<luil::input_action> down { controller.process(luil::key_pressed_event { luil::key_code::arrow_down, false, false, false, false, at(10) }) };
    REQUIRE(message_at<move_intent>(down, 0) != nullptr);
    REQUIRE(message_at<move_intent>(down, 0)->key == u8"c");
}

TEST_CASE("Header and separator rows read in their own role, carry no selection and have no actions", "[ui][list][item-role][accessibility]")
{
    luil::virtual_list_config config { grouped_config() };
    config.selected = u8"최근";
    config.double_click = [](const std::u8string& key) { return luil::make_app_action(select_intent { key }); };
    config.context_menu = [](const std::u8string& key, const luil::ui_action_context&) { return luil::make_app_action(select_intent { key }); };
    const std::shared_ptr<const luil::ui_tree> tree { published(std::move(config)) };

    const luil::ui_element& header { row(*tree, u8"최근") };
    const luil::access_info header_info { header.accessibility() };
    REQUIRE(header_info.role == luil::access_role::header);
    REQUIRE(header_info.name == u8"최근");
    // 앱이 제목 키를 골랐다고 주어도 골라진 것이 아니고, 고름 상태 자체가 없다 (SelectionItem이 서지 않는다).
    REQUIRE_FALSE(header_info.selected.has_value());
    REQUIRE(header.enabled());
    REQUIRE(header.action(luil::ui_trigger::left_click) == nullptr);
    REQUIRE(header.action(luil::ui_trigger::double_click) == nullptr);
    REQUIRE(header.action(luil::ui_trigger::right_click) == nullptr);

    const luil::access_info rule { row(*tree, u8"rule").accessibility() };
    REQUIRE(rule.role == luil::access_role::separator);
    REQUIRE(rule.name.empty());
    REQUIRE_FALSE(rule.selected.has_value());

    // 항목은 그대로다.
    const luil::ui_element& a { row(*tree, u8"a") };
    REQUIRE(a.accessibility().role == luil::access_role::list_item);
    REQUIRE(a.accessibility().selected == false);
    REQUIRE(a.action(luil::ui_trigger::left_click) != nullptr);

    REQUIRE(list_of(*tree).access_selected_indices().empty());
}

TEST_CASE("Set size and position count only the entries", "[ui][list][item-role][accessibility]")
{
    const std::shared_ptr<const luil::ui_tree> tree { published(grouped_config()) };
    const luil::access_item_model& items { *list_of(*tree).access_items() };
    REQUIRE(items.access_item_count() == 7u);
    REQUIRE(items.access_item_position_of(1u) == luil::access_item_position { 1u, 4u, 0 });
    REQUIRE(items.access_item_position_of(2u) == luil::access_item_position { 2u, 4u, 0 });
    REQUIRE(items.access_item_position_of(5u) == luil::access_item_position { 3u, 4u, 0 });
    REQUIRE(items.access_item_position_of(6u) == luil::access_item_position { 4u, 4u, 0 });
    // 제목·구분 줄은 자리가 없다.
    REQUIRE(items.access_item_position_of(0u) == luil::access_item_position { 0u, 0u, 0 });
    REQUIRE(items.access_item_position_of(3u) == luil::access_item_position { 0u, 0u, 0 });

    // 창 밖 줄의 대리(probe)도 같은 역할이다.
    const std::unique_ptr<luil::ui_element> probe { items.access_item_probe(4u) };
    REQUIRE(probe != nullptr);
    REQUIRE(probe->accessibility().role == luil::access_role::header);
    REQUIRE_FALSE(probe->accessibility().selected.has_value());

    // 고른 항목은 그대로 읽힌다.
    luil::virtual_list_config picked { grouped_config() };
    picked.selected = u8"c";
    const std::shared_ptr<const luil::ui_tree> selected_tree { published(std::move(picked)) };
    REQUIRE(list_of(*selected_tree).access_selected_indices() == std::vector<std::size_t> { 5u });
}

TEST_CASE("A default separator row draws a centered divider and a header stays undimmed", "[ui][list][item-role][raster]")
{
    for (const float scale : { 1.0f, 1.5f, 2.0f })
    {
        CAPTURE(scale);
        const std::shared_ptr<const luil::ui_tree> tree { published(grouped_config(), scale) };
        luil::testing::raster_frame frame { static_cast<int>(200.0f * scale), static_cast<int>(300.0f * scale), luil::color_palette_for(luil::color_theme::dark), scale };
        frame.draw(*tree, {});
        // 구분 줄은 논리 [60, 69)에 선다. 좌우 8을 비운 가로선 하나(한 획)다.
        const luil::rect_f rule { row(*tree, u8"rule").bounds() };
        const int middle_x { static_cast<int>(rule.x + rule.width / 2.0f) };
        int lines { 0 };
        for (int y = static_cast<int>(rule.y); y < static_cast<int>(rule.y + rule.height); ++y)
            if (frame.pixel_at(middle_x, y) != frame.pixel_at(static_cast<int>(rule.x + 2.0f * scale), y))
                ++lines;
        // 1.5배의 한 획은 두 줄에 걸쳐 섞인다.
        REQUIRE(lines >= 1);
        REQUIRE(lines <= (scale == 1.5f ? 2 : static_cast<int>(scale)));
    }
}

TEST_CASE("The left key of a tree list never parks the cursor on a header or dimmed parent", "[ui][list][item-role]")
{
    // 0 "최근"(제목) 1 a(가지) 2 a1 3 b(흐린 가지) 4 b1 — 제목 아래 항목은 한 단 깊다.
    const auto tree_config = [](const std::u8string& cursor) {
        luil::virtual_list_config config {};
        config.owner = u8"groups";
        config.row_height = 20.0f;
        config.items = { entry(u8"최근", luil::access_role::header), entry(u8"a"), entry(u8"a1"), entry(u8"b"), entry(u8"b1") };
        config.items[1].depth = 1;
        config.items[1].expansion = luil::list_expansion::collapsed;
        config.items[2].depth = 2;
        config.items[3].depth = 1;
        config.items[3].enabled = false;
        config.items[4].depth = 2;
        config.cursor = cursor;
        config.move = [](const std::u8string& key) { return luil::make_app_action(move_intent { key }); };
        config.set_expanded = [](const std::u8string& key, bool) { return luil::make_app_action(select_intent { key }); };
        return config;
    };

    // 항목인 부모로는 간다.
    const auto to_entry { list_of(*published(tree_config(u8"a1"))).step_tree(false) };
    REQUIRE(to_entry.has_value());
    REQUIRE(message_at<move_intent>(*to_entry, 0) != nullptr);
    REQUIRE(message_at<move_intent>(*to_entry, 0)->key == u8"a");
    // 부모가 제목 줄이면 갈 곳이 없다. 커서 메시지를 내지 않는다.
    REQUIRE_FALSE(list_of(*published(tree_config(u8"a"))).step_tree(false).has_value());
    // 흐린 가지도 설 자리가 아니다.
    REQUIRE_FALSE(list_of(*published(tree_config(u8"b1"))).step_tree(false).has_value());
}

TEST_CASE("A virtual list can be its own focus region stop", "[ui][list][focus-region]")
{
    auto list { std::make_unique<luil::virtual_list_element>(grouped_config()) };
    const auto id { list->id() };
    list->set_focus_region(true);
    const auto tree { luil::make_arranged_tree(std::move(list), { 0.0f, 0.0f, 200.0f, 300.0f }, 1.0f) };
    REQUIRE(tree.focus_order() == std::vector { id });
    CHECK(tree.next_focus_region({}, true) == id);
    CHECK(tree.next_focus_region({}, false) == id);
}

TEST_CASE("A disabled entry retains its selection property", "[ui][list][item-role][accessibility]")
{
    auto config { grouped_config() };
    config.items[1].enabled = false;
    config.selected = u8"a";
    const auto tree { published(std::move(config)) };
    const auto info { luil::access_info_of(row(*tree, u8"a")) };
    REQUIRE(info.role == luil::access_role::list_item);
    CHECK_FALSE(info.enabled);
    CHECK(info.selected == false);
    const auto probe { list_of(*tree).access_item_probe(1u) };
    REQUIRE(probe != nullptr);
    CHECK(probe->accessibility().selected == false);
    CHECK(list_of(*tree).access_selected_indices().empty());
}

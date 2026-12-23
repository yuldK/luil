#include "desktop_controls.h"

#include "luil/ui/app_message.h"
#include "luil/ui/table_element.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_interaction.h"
#include "luil/ui/ui_tree.h"
#include "luil/ui/virtual_list_element.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

// 키보드 컨텍스트 메뉴(Shift+F10·메뉴 키)가 초점 요소 안의 "지금 칸"을 겨냥한다 (`ui_element::keyboard_context_menu_target`).
namespace {
    using luil_test::desktop_metrics;
    using luil_test::desktop_slot;

    struct menu_intent
    {
        std::u8string key {};
        float x { 0.0f };
        float y { 0.0f };
        luil::action_origin origin { luil::action_origin::pointer };
    };

    struct move_intent
    {
        std::u8string key {};
    };

    [[nodiscard]] std::chrono::steady_clock::time_point at(const int milliseconds)
    {
        return std::chrono::steady_clock::time_point {} + std::chrono::milliseconds { milliseconds };
    }

    // 스무 행(높이 20)이 창 100에 들어 다섯 행이 보인다. 셋째 행은 꺼져 있다.
    [[nodiscard]] luil::virtual_list_config make_config(const std::optional<std::u8string> cursor, const float scroll_offset = 0.0f)
    {
        luil::virtual_list_config config {};
        config.owner = u8"files";
        config.row_height = 20.0f;
        for (int index = 0; index < 20; ++index)
        {
            const std::string key { "row-" + std::to_string(index) };
            luil::virtual_list_item item {};
            item.key = std::u8string { key.begin(), key.end() };
            item.label = item.key;
            item.enabled = index != 2;
            config.items.push_back(std::move(item));
        }
        if (cursor.has_value())
            config.cursor = *cursor;
        config.scroll_offset = scroll_offset;
        config.move = [](const std::u8string& key) { return luil::make_app_action(move_intent { key }); };
        config.scroll = [](const float) { return luil::input_action {}; };
        config.context_menu = [](const std::u8string& key, const luil::ui_action_context& context) {
            return luil::make_app_action(menu_intent { key, context.x, context.y, context.origin });
        };
        return config;
    }

    [[nodiscard]] std::shared_ptr<const luil::ui_tree> publish(luil::virtual_list_config config, const float scale = 1.0f)
    {
        return std::make_shared<const luil::ui_tree>(
            luil::make_arranged_tree(std::make_unique<luil::virtual_list_element>(std::move(config)), { 0.0f, 0.0f, 200.0f * scale, 100.0f * scale }, scale, {}, &desktop_metrics()));
    }

    [[nodiscard]] std::optional<menu_intent> menu_of(const std::vector<luil::input_action>& actions)
    {
        for (const luil::input_action& action : actions)
        {
            const auto* const message { std::get_if<luil::app_message>(&action) };
            if (message == nullptr)
                continue;
            if (const menu_intent* const value { message->get<menu_intent>() }; value != nullptr)
                return *value;
        }
        return std::nullopt;
    }

    [[nodiscard]] std::vector<luil::input_action> shift_f10(luil::interaction_controller& controller, const int time)
    {
        return controller.process(luil::key_pressed_event { .key = luil::key_code::f10, .shift = true, .time = at(time) });
    }

    // 초점을 목록에 세운다 (Tab — 목록이 자리다).
    void focus_list(luil::interaction_controller& controller)
    {
        static_cast<void>(controller.process(luil::key_pressed_event { .key = luil::key_code::tab, .time = at(1) }));
        REQUIRE(controller.snapshot().focused == luil::ui_element_id { luil::ui_element_kind::virtual_list, u8"files" });
    }
}

TEST_CASE("Shift+F10 opens the cursor row's menu at the row's center", "[ui][list][keyboard-context-menu]")
{
    for (const float scale : { 1.0f, 1.5f, 2.0f })
    {
        luil::interaction_controller controller {};
        const std::shared_ptr<const luil::ui_tree> tree { publish(make_config(u8"row-3"), scale) };
        controller.set_tree(tree);
        focus_list(controller);
        const luil::interaction_snapshot before { controller.snapshot() };

        const std::vector<luil::input_action> actions { shift_f10(controller, 10) };
        const auto menu { menu_of(actions) };
        REQUIRE(menu.has_value());
        REQUIRE(menu->key == u8"row-3");
        REQUIRE(menu->origin == luil::action_origin::keyboard_context_menu);
        const luil::rect_f row { tree->find(luil::virtual_list_row_id(u8"files", u8"row-3"))->bounds() };
        REQUIRE(menu->x == row.x + row.width / 2.0f);
        REQUIRE(menu->y == row.y + row.height / 2.0f);
        REQUIRE(menu->y == 70.0f * scale);
        // 메뉴만 연다. 커서를 옮기거나 고르는 메시지는 없고 초점도 그대로다.
        REQUIRE(actions.size() == 1u);
        REQUIRE(controller.snapshot().focused == before.focused);

        // 메뉴 키도 같다.
        const auto by_key { menu_of(controller.process(luil::key_pressed_event { .key = luil::key_code::context_menu, .time = at(20) })) };
        REQUIRE(by_key.has_value());
        REQUIRE(by_key->key == u8"row-3");
    }
}

TEST_CASE("A cursor row scrolled out of view opens its menu at the list's center", "[ui][list][keyboard-context-menu]")
{
    // 커서 행(19)은 창(0..100) 밖에서도 지어진다. 메뉴는 목록 창 가운데에 선다.
    luil::interaction_controller controller {};
    controller.set_tree(publish(make_config(u8"row-19")));
    focus_list(controller);
    const auto menu { menu_of(shift_f10(controller, 10)) };
    REQUIRE(menu.has_value());
    REQUIRE(menu->key == u8"row-19");
    REQUIRE(menu->x == 100.0f);
    REQUIRE(menu->y == 50.0f);

    // 반쯤 보이는 행은 보이는 몫의 가운데다 (스크롤 10이면 첫 행의 아래 절반 0..10).
    controller.set_tree(publish(make_config(u8"row-0", 10.0f)));
    const auto half { menu_of(shift_f10(controller, 20)) };
    REQUIRE(half.has_value());
    REQUIRE(half->key == u8"row-0");
    REQUIRE(half->y == 5.0f);
}

TEST_CASE("Without a usable cursor row the key opens nothing", "[ui][list][keyboard-context-menu]")
{
    // 커서가 꺼진 행이면 아무 일도 없다.
    luil::interaction_controller controller {};
    controller.set_tree(publish(make_config(u8"row-2")));
    focus_list(controller);
    REQUIRE_FALSE(menu_of(shift_f10(controller, 10)).has_value());

    // 메뉴가 없는 목록은 지금처럼 조상을 찾는다 (여기는 조상이 없어 아무 일도 없다).
    luil::virtual_list_config plain { make_config(u8"row-3") };
    plain.context_menu = nullptr;
    controller.set_tree(publish(std::move(plain)));
    REQUIRE(shift_f10(controller, 20).empty());
}

TEST_CASE("A table body opens the cursor row's menu from the keyboard", "[ui][table][keyboard-context-menu]")
{
    luil::table_config config {};
    config.owner = u8"grid";
    luil::table_column name {};
    name.key = u8"name";
    name.header = u8"Name";
    config.columns = { name };
    config.rows = make_config(u8"row-1");
    config.rows.owner = u8"grid";
    const std::shared_ptr<const luil::ui_tree> tree { std::make_shared<const luil::ui_tree>(
        luil::make_arranged_tree(std::make_unique<luil::table_element>(std::move(config)), { 0.0f, 0.0f, 200.0f, 200.0f }, 1.0f, {}, &desktop_metrics()))
    };
    luil::interaction_controller controller {};
    controller.set_tree(tree);
    static_cast<void>(controller.process(luil::key_pressed_event { .key = luil::key_code::tab, .time = at(1) }));
    REQUIRE(controller.snapshot().focused == luil::ui_element_id { luil::ui_element_kind::virtual_list, u8"grid" });
    const auto menu { menu_of(shift_f10(controller, 10)) };
    REQUIRE(menu.has_value());
    REQUIRE(menu->key == u8"row-1");
    // 머리글(28) 아래 둘째 행의 가운데다.
    REQUIRE(menu->y == luil::table_header_height + 30.0f);
}

#include "luil/ui/choice_group_element.h"
#include "luil/ui/info_bar_element.h"
#include "luil/ui/list_element.h"
#include "luil/ui/menu_element.h"
#include "luil/ui/split_button_element.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_interaction.h"
#include "luil/ui/ui_tree.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {
    constexpr luil::ui_element_kind kind_button { luil::application_element_kind(0) };

    struct pick_intent
    {
        std::u8string key {};
    };

    [[nodiscard]] luil::input_action pick(const std::u8string& key)
    {
        return luil::make_app_action(pick_intent { key });
    }

    [[nodiscard]] luil::ui_action press_action()
    {
        return [](const luil::ui_action_context&) -> std::vector<luil::input_action> { return { pick(u8"pressed") }; };
    }

    // 지을 때 손 모양을 거는 단추다 (luil의 누를 수 있는 자리들과 같다).
    class hand_button final : public luil::ui_element
    {
    public:
        explicit hand_button(std::u8string key)
            : ui_element { luil::ui_element_id { kind_button, std::move(key) } }
        {
            set_action(luil::ui_trigger::left_click, press_action());
            set_cursor(luil::ui_cursor::hand);
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }
    };

    [[nodiscard]] luil::ui_cursor cursor_over(const luil::ui_tree& tree, const luil::ui_element_id& id, const luil::interaction_snapshot& interaction = {})
    {
        const luil::ui_element* const element { tree.find(id) };
        REQUIRE(element != nullptr);
        const luil::rect_f box { element->bounds() };
        const float x { box.x + box.width / 2.0f };
        const float y { box.y + box.height / 2.0f };
        REQUIRE(tree.hit_test(x, y) == element);
        return tree.cursor_at(x, y, interaction);
    }

    [[nodiscard]] bool arrow_like(const luil::ui_cursor cursor)
    {
        return cursor == luil::ui_cursor::inherit || cursor == luil::ui_cursor::arrow;
    }
}

TEST_CASE("A disabled button with a tooltip drops the hand it was built with", "[ui][cursor][disabled-cursor]")
{
    const luil::ui_element_id id { kind_button, u8"save" };
    const auto build = [&](const bool enabled, const luil::ui_cursor disabled_cursor) {
        auto button { std::make_unique<hand_button>(u8"save") };
        button->set_enabled(enabled);
        button->set_tooltip(u8"Nothing to save");
        button->set_disabled_cursor(disabled_cursor);
        return luil::make_arranged_tree(std::move(button), { 0.0f, 0.0f, 120.0f, 32.0f }, 1.0f);
    };

    // 켜진 단추는 지금처럼 손 모양이다.
    REQUIRE(cursor_over(build(true, luil::ui_cursor::inherit), id) == luil::ui_cursor::hand);
    // 꺼진 단추는 hit는 되지만(툴팁이 선다) 손 모양이 아니다.
    const luil::ui_tree off { build(false, luil::ui_cursor::inherit) };
    REQUIRE(arrow_like(cursor_over(off, id)));
    REQUIRE(off.find(id)->tooltip() == u8"Nothing to save");
    REQUIRE(off.find(id)->interactive());
    // 요소가 꺼진 모양을 정하면 그것이 앞선다. 켜진 동안에는 쓰이지 않는다.
    REQUIRE(cursor_over(build(false, luil::ui_cursor::not_allowed), id) == luil::ui_cursor::not_allowed);
    REQUIRE(cursor_over(build(true, luil::ui_cursor::not_allowed), id) == luil::ui_cursor::hand);
}

TEST_CASE("Disabled menu items, split button parts, list rows and choice cells show no hand", "[ui][cursor][disabled-cursor]")
{
    SECTION("menu item")
    {
        luil::menu_config config {};
        config.owner = u8"menu";
        config.select = pick;
        luil::menu_item_config open {};
        open.key = u8"open";
        open.label = u8"Open";
        luil::menu_item_config locked { open };
        locked.key = u8"locked";
        locked.label = u8"Locked";
        locked.enabled = false;
        config.items = { open, locked };
        const luil::ui_tree tree { luil::make_arranged_tree(std::make_unique<luil::menu_element>(std::move(config)), { 0.0f, 0.0f, 200.0f, 200.0f }, 1.0f) };
        REQUIRE(cursor_over(tree, { luil::ui_element_kind::menu_item, u8"open" }) == luil::ui_cursor::hand);
        REQUIRE(arrow_like(cursor_over(tree, { luil::ui_element_kind::menu_item, u8"locked" })));
    }
    SECTION("split button")
    {
        const auto build = [](const bool enabled, const bool invoke_enabled) {
            luil::split_button_config config {};
            config.owner = u8"run";
            config.look.text = u8"Run";
            config.invoke = press_action();
            config.set_open = [](const bool open) { return pick(open ? u8"open" : u8"close"); };
            config.enabled = enabled;
            config.invoke_enabled = invoke_enabled;
            return luil::make_arranged_tree(std::make_unique<luil::split_button_element>(std::move(config)), { 0.0f, 0.0f, 160.0f, 32.0f }, 1.0f);
        };
        const luil::ui_element_id body { luil::ui_element_kind::split_button_body, u8"run" };
        const luil::ui_element_id arrow { luil::ui_element_kind::split_button_arrow, u8"run" };
        const luil::ui_tree on { build(true, true) };
        REQUIRE(cursor_over(on, body) == luil::ui_cursor::hand);
        REQUIRE(cursor_over(on, arrow) == luil::ui_cursor::hand);
        // 본체만 끄면 본체만 손을 놓는다. 메뉴는 그대로 열린다.
        const luil::ui_tree body_off { build(true, false) };
        REQUIRE(arrow_like(cursor_over(body_off, body)));
        REQUIRE(cursor_over(body_off, arrow) == luil::ui_cursor::hand);
        const luil::ui_tree off { build(false, true) };
        REQUIRE(arrow_like(cursor_over(off, body)));
        REQUIRE(arrow_like(cursor_over(off, arrow)));
    }
    SECTION("list row")
    {
        luil::list_config config {};
        config.owner = u8"files";
        config.select = pick;
        luil::list_item open {};
        open.key = u8"a";
        open.label = u8"A";
        luil::list_item locked {};
        locked.key = u8"b";
        locked.label = u8"B";
        locked.enabled = false;
        config.items = { open, locked };
        const luil::ui_tree tree { luil::make_arranged_tree(std::make_unique<luil::list_element>(std::move(config)), { 0.0f, 0.0f, 200.0f, 200.0f }, 1.0f) };
        REQUIRE(cursor_over(tree, { luil::ui_element_kind::list_row, u8"a" }) == luil::ui_cursor::hand);
        REQUIRE(arrow_like(cursor_over(tree, { luil::ui_element_kind::list_row, u8"b" })));
    }
    SECTION("choice group switched off as a whole")
    {
        const auto build = [](const bool enabled) {
            luil::choice_group_config config {};
            config.owner = u8"size";
            config.select = pick;
            luil::choice_item small {};
            small.value = u8"small";
            small.label = u8"Small";
            luil::choice_item large {};
            large.value = u8"large";
            large.label = u8"Large";
            config.items = { small, large };
            auto group { std::make_unique<luil::choice_group_element>(std::move(config)) };
            group->set_enabled(enabled);
            return luil::make_arranged_tree(std::move(group), { 0.0f, 0.0f, 200.0f, 200.0f }, 1.0f);
        };
        const luil::ui_element_id small { luil::ui_element_kind::choice, u8"small" };
        REQUIRE(cursor_over(build(true), small) == luil::ui_cursor::hand);
        REQUIRE(arrow_like(cursor_over(build(false), small)));
    }
    SECTION("info bar action")
    {
        const auto build = [](const bool enabled) {
            luil::info_bar_config config {};
            config.owner = u8"sync";
            config.message = u8"Sync failed";
            config.action_label = u8"Retry";
            config.action = press_action();
            config.action_tooltip = u8"Sign in to retry";
            config.action_enabled = enabled;
            return luil::make_arranged_tree(std::make_unique<luil::info_bar_element>(std::move(config)), { 0.0f, 0.0f, 400.0f, 60.0f }, 1.0f);
        };
        const luil::ui_tree on { build(true) };
        const luil::ui_tree off { build(false) };
        const luil::ui_element* action { nullptr };
        for (const luil::ui_element_id& id : on.focus_order())
            if (on.find(id)->access_name() == u8"Retry" || on.find(id)->tooltip() == u8"Sign in to retry")
                action = on.find(id);
        REQUIRE(action != nullptr);
        REQUIRE(cursor_over(on, action->id()) == luil::ui_cursor::hand);
        REQUIRE(arrow_like(cursor_over(off, action->id())));
    }
}

TEST_CASE("Pressed drags keep the grabbed element's shape", "[ui][cursor][disabled-cursor]")
{
    // 끌기 갈래는 hit 판정보다 앞이다. 잡은 쪽의 모양은 지금처럼 그쪽이 정한다.
    auto button { std::make_unique<hand_button>(u8"handle") };
    button->set_active_cursor(luil::ui_cursor::grabbing);
    luil::pointer_drag_target drag {};
    drag.on_move = [](const luil::ui_action_context&, const luil::ui_action_context&) { return std::vector<luil::input_action> {}; };
    button->set_pointer_drag_target(std::move(drag));
    const luil::ui_tree tree { luil::make_arranged_tree(std::move(button), { 0.0f, 0.0f, 120.0f, 32.0f }, 1.0f) };
    luil::interaction_snapshot interaction {};
    interaction.pressed = { kind_button, u8"handle" };
    REQUIRE(tree.cursor_at(60.0f, 16.0f, interaction) == luil::ui_cursor::grabbing);
}

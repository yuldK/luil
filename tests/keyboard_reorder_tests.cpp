#include "luil/messaging/channel.h"
#include "luil/messaging/latest_slot.h"
#include "luil/ui/accessibility.h"
#include "luil/ui/app_message.h"
#include "luil/ui/list_element.h"
#include "luil/ui/tab_bar_element.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_events.h"
#include "luil/ui/ui_interaction.h"
#include "luil/ui/ui_tree.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

// 목록 행과 탭의 순서를 키와 보조 기술로 바꾸는 길이다 (keyboard-reorder-design.md).
namespace {
    constexpr luil::ui_element_kind kind_panel { luil::application_element_kind(0) };
    constexpr luil::ui_element_kind kind_query_input { luil::application_element_kind(1) };

    struct reorder_intent
    {
        std::u8string moved {};
        std::u8string target {};
    };

    struct move_intent
    {
        std::u8string moved {};
        std::u8string target {};
        luil::drop_side side { luil::drop_side::before };
    };

    struct select_intent
    {
        std::u8string key {};
    };

    struct scroll_intent
    {
        float delta { 0.0f };
    };

    struct app_intent
    {
    };

    // 순서 바꾸기 조합을 앱이 쓰는가를 고르고, 따라가 들이는 요청을 받는 policy다.
    class reorder_policy final : public luil::interaction_policy
    {
    public:
        [[nodiscard]] std::vector<luil::input_action> on_key(const luil::ui_tree*, const luil::key_pressed_event&, const luil::interaction_snapshot&) override
        {
            if (takes_keys == false)
                return {};
            return { luil::input_action { luil::app_message { app_intent {} } } };
        }

        [[nodiscard]] std::vector<luil::input_action> on_focus_moved(const luil::ui_tree& tree, const luil::ui_element_id& focused) override
        {
            return luil::route_reveal(tree, focused);
        }

        [[nodiscard]] std::optional<luil::text_input_target> text_target_of(const luil::ui_element_kind kind) const override
        {
            if (kind == kind_query_input)
                return luil::text_input_target { 1 };
            return std::nullopt;
        }

        [[nodiscard]] luil::input_action make_text_edit_action(const luil::text_edit_request&) const override
        {
            return luil::input_action { luil::app_message { app_intent {} } };
        }

        bool takes_keys { false };
    };

    // 초점을 받는 최소 텍스트 칸이다.
    class test_text_input final : public luil::ui_element
    {
    public:
        using ui_element::ui_element;

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }

        [[nodiscard]] std::optional<std::size_t> offset_at(const float, const luil::text_measurer&) const override
        {
            return 0u;
        }

        [[nodiscard]] std::optional<luil::text_input_snapshot> text_input() const override
        {
            return luil::text_input_snapshot { u8"abc", 0u, 0u };
        }
    };

    // 옮길 수 있는 앱 element다. 안에 글 칸을 담는다.
    class movable_panel final : public luil::ui_element
    {
    public:
        explicit movable_panel(int& moves)
            : ui_element { luil::ui_element_id { kind_panel, u8"movable" } }
        {
            const auto count = [&moves](const bool) -> std::vector<luil::input_action> {
                ++moves;
                return {};
            };
            set_key_reorder_target(luil::key_reorder_target { .axis = luil::focus_axis::vertical, .on_move = count });
        }

        void add(std::unique_ptr<ui_element> child)
        {
            add_child(std::move(child));
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }
    };

    // 옮길 수 있다고 말하지만 옮기기를 답하지 않는 누를 수 있는 element다.
    class claiming_element final : public luil::ui_element
    {
    public:
        claiming_element()
            : ui_element { luil::ui_element_id { kind_panel, u8"claiming" } }
        {
            set_action(luil::ui_trigger::left_click, [](const luil::ui_action_context&) -> std::vector<luil::input_action> { return { luil::input_action { luil::app_message { app_intent {} } } }; });
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }

        [[nodiscard]] luil::access_info accessibility() const override
        {
            return { .role = luil::access_role::list_item, .name = u8"claiming", .move = luil::access_move { .previous = true, .next = true } };
        }
    };

    [[nodiscard]] luil::list_config make_list(const std::vector<std::u8string>& keys)
    {
        luil::list_config config {};
        config.owner = u8"list";
        config.row_height = 20.0f;
        for (const std::u8string& key : keys)
        {
            luil::list_item item {};
            item.key = key;
            item.label = key;
            config.items.push_back(std::move(item));
        }
        config.select = [](const std::u8string& key) { return luil::input_action { luil::app_message { select_intent { key } } }; };
        config.reorder = [](const std::u8string& moved, const std::u8string& target) { return luil::input_action { luil::app_message { reorder_intent { moved, target } } }; };
        return config;
    }

    [[nodiscard]] luil::tab_bar_config make_tabs(const std::vector<std::u8string>& keys)
    {
        luil::tab_bar_config config {};
        config.owner = u8"tabs";
        for (const std::u8string& key : keys)
        {
            luil::tab_item item {};
            item.key = key;
            item.label = key;
            config.items.push_back(std::move(item));
        }
        config.select = [](const std::u8string& key) { return luil::input_action { luil::app_message { select_intent { key } } }; };
        config.reorder = [](const std::u8string& moved, const std::u8string& target) { return luil::input_action { luil::app_message { reorder_intent { moved, target } } }; };
        return config;
    }

    [[nodiscard]] std::shared_ptr<const luil::ui_tree> list_tree(luil::list_config config, const float height = 200.0f)
    {
        return std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::make_unique<luil::list_element>(std::move(config)), { 0.0f, 0.0f, 200.0f, height }, 1.0f));
    }

    [[nodiscard]] std::shared_ptr<const luil::ui_tree> tab_tree(luil::tab_bar_config config)
    {
        return std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::make_unique<luil::tab_bar_element>(std::move(config)), { 0.0f, 0.0f, 800.0f, 36.0f }, 1.0f));
    }

    [[nodiscard]] luil::ui_element_id row_id(const std::u8string_view key)
    {
        return luil::ui_element_id { luil::ui_element_kind::list_row, std::u8string { key } };
    }

    [[nodiscard]] luil::ui_element_id tab_id(const std::u8string_view key)
    {
        return luil::ui_element_id { luil::ui_element_kind::tab, std::u8string { key } };
    }

    void focus(luil::interaction_controller& controller, const luil::ui_element_id& id)
    {
        static_cast<void>(controller.process(luil::access_focus_event { id }));
        REQUIRE(controller.snapshot().focused == id);
    }

    // Ctrl+Shift+화살표다.
    [[nodiscard]] luil::key_pressed_event chord(const luil::key_code key)
    {
        return luil::key_pressed_event { key, true, true };
    }

    // 입력을 닫아 pump를 끝내고 thread를 거둔다.
    struct pump_scope
    {
        messaging::channel<luil::raw_input_event>& inbox;
        std::thread& pump;

        ~pump_scope()
        {
            inbox.close();
            pump.join();
        }
    };

    // 액션 하나짜리 목록에서 앱 메시지 T를 꺼낸다.
    template<typename T>
    [[nodiscard]] const T* single_message(std::vector<luil::input_action>& actions)
    {
        if (actions.size() != 1)
            return nullptr;
        auto* const message { std::get_if<luil::app_message>(&actions[0]) };
        return message != nullptr ? message->get<T>() : nullptr;
    }

    void require_reorder(std::vector<luil::input_action> actions, const std::u8string_view moved, const std::u8string_view target)
    {
        const auto* const message { single_message<reorder_intent>(actions) };
        REQUIRE(message != nullptr);
        CHECK(message->moved == moved);
        CHECK(message->target == target);
    }

    [[nodiscard]] bool structure_changed(const luil::ui_tree& before, const luil::ui_tree& after, const luil::ui_element_id& parent)
    {
        const std::vector<luil::access_change> changes { luil::diff_access_snapshots(luil::make_access_snapshot(before), luil::make_access_snapshot(after)) };
        return std::ranges::any_of(changes, [&parent](const luil::access_change& change) { return change.kind == luil::access_change_kind::structure && change.id == parent; });
    }
}

TEST_CASE("Ctrl+Shift+arrows move the focused list row through the reorder message", "[ui][list][keyboard][reorder]")
{
    luil::interaction_controller controller {};
    controller.set_tree(list_tree(make_list({ u8"a", u8"b", u8"c" })));
    focus(controller, row_id(u8"b"));

    require_reorder(controller.process(chord(luil::key_code::arrow_down)), u8"b", u8"c");
    CHECK(controller.last_key_handled());
    CHECK(controller.snapshot().focused == row_id(u8"b"));
    CHECK(controller.snapshot().focus_visible);

    // 옮긴 결과가 실린 tree에서 초점은 같은 행을 따라간다.
    controller.set_tree(list_tree(make_list({ u8"a", u8"c", u8"b" })));
    CHECK(controller.snapshot().focused == row_id(u8"b"));
    require_reorder(controller.process(chord(luil::key_code::arrow_up)), u8"b", u8"c");
}

TEST_CASE("A move past the end of a list is swallowed", "[ui][list][keyboard][reorder]")
{
    luil::interaction_controller controller {};
    controller.set_tree(list_tree(make_list({ u8"a", u8"b" })));

    focus(controller, row_id(u8"a"));
    CHECK(controller.process(chord(luil::key_code::arrow_up)).empty());
    CHECK(controller.last_key_handled());

    focus(controller, row_id(u8"b"));
    CHECK(controller.process(chord(luil::key_code::arrow_down)).empty());
    CHECK(controller.last_key_handled());
}

TEST_CASE("An app shortcut on the same keys wins over the row reorder", "[ui][list][keyboard][reorder]")
{
    reorder_policy policy {};
    luil::interaction_controller controller { &policy };
    controller.set_tree(list_tree(make_list({ u8"a", u8"b", u8"c" })));
    focus(controller, row_id(u8"b"));

    policy.takes_keys = true;
    auto taken { controller.process(chord(luil::key_code::arrow_down)) };
    CHECK(single_message<app_intent>(taken) != nullptr);

    policy.takes_keys = false;
    require_reorder(controller.process(chord(luil::key_code::arrow_down)), u8"b", u8"c");
}

TEST_CASE("Turning the reorder keys off leaves the chord to the app", "[ui][list][tab][keyboard][reorder]")
{
    luil::list_config list { make_list({ u8"a", u8"b", u8"c" }) };
    list.reorder_keys = false;
    luil::interaction_controller controller {};
    controller.set_tree(list_tree(std::move(list)));
    focus(controller, row_id(u8"b"));
    CHECK(controller.process(chord(luil::key_code::arrow_down)).empty());
    CHECK(controller.last_key_handled() == false);

    luil::tab_bar_config tabs { make_tabs({ u8"a", u8"b", u8"c" }) };
    tabs.reorder_keys = false;
    controller.set_tree(tab_tree(std::move(tabs)));
    focus(controller, tab_id(u8"b"));
    CHECK(controller.process(chord(luil::key_code::arrow_right)).empty());
    CHECK(controller.last_key_handled() == false);
}

TEST_CASE("Only Ctrl+Shift with the arrows of the row's axis moves it", "[ui][list][keyboard][reorder]")
{
    luil::interaction_controller controller {};
    controller.set_tree(list_tree(make_list({ u8"a", u8"b", u8"c" })));
    focus(controller, row_id(u8"b"));

    const auto ignored = [&controller](const luil::key_pressed_event& event) {
        CHECK(controller.process(event).empty());
        CHECK(controller.last_key_handled() == false);
    };
    ignored(luil::key_pressed_event { luil::key_code::arrow_down, true, false });
    ignored(luil::key_pressed_event { luil::key_code::arrow_down, true, true, true });
    ignored(chord(luil::key_code::arrow_left));
    ignored(chord(luil::key_code::arrow_right));
    ignored(chord(luil::key_code::home));

    // Windows 키가 함께면 앱이나 OS의 것이다.
    luil::key_pressed_event windows { chord(luil::key_code::arrow_down) };
    windows.meta = true;
    ignored(windows);
}

TEST_CASE("One move is sent per published tree", "[ui][list][keyboard][reorder]")
{
    luil::interaction_controller controller {};
    controller.set_tree(list_tree(make_list({ u8"a", u8"b", u8"c" })));
    focus(controller, row_id(u8"a"));

    require_reorder(controller.process(chord(luil::key_code::arrow_down)), u8"a", u8"b");
    // 옛 tree에서 같은 메시지를 다시 보내면 첫 번째를 되돌린다.
    CHECK(controller.process(chord(luil::key_code::arrow_down)).empty());
    CHECK(controller.last_key_handled());

    // 앱이 순서를 바꾸지 않은 tree가 와도 다음 누름은 다시 청한다.
    controller.set_tree(list_tree(make_list({ u8"a", u8"b", u8"c" })));
    require_reorder(controller.process(chord(luil::key_code::arrow_down)), u8"a", u8"b");

    controller.set_tree(list_tree(make_list({ u8"b", u8"a", u8"c" })));
    require_reorder(controller.process(chord(luil::key_code::arrow_down)), u8"a", u8"c");
}

TEST_CASE("Key repeat waits for a tree that carries the move", "[ui][list][keyboard][reorder]")
{
    luil::interaction_controller controller {};
    controller.set_tree(list_tree(make_list({ u8"a", u8"b", u8"c", u8"d" })));
    focus(controller, row_id(u8"b"));

    luil::key_pressed_event repeat { chord(luil::key_code::arrow_down) };
    repeat.repeat = true;
    require_reorder(controller.process(chord(luil::key_code::arrow_down)), u8"b", u8"c");
    CHECK(controller.process(repeat).empty());

    // 옮기기 전에 지은 tree가 끼었다. 여기서 다시 보내면 앱이 둘을 차례로 적용해 첫 번째가 되돌아간다.
    for (int stale { 0 }; stale < 2; ++stale)
    {
        controller.set_tree(list_tree(make_list({ u8"a", u8"b", u8"c", u8"d" })));
        CHECK(controller.follow_moved_item().empty());
        CHECK(controller.process(repeat).empty());
        CHECK(controller.last_key_handled());
    }

    SECTION("the moved tree lets the held key go on")
    {
        controller.set_tree(list_tree(make_list({ u8"a", u8"c", u8"b", u8"d" })));
        // 입력 pump는 tree를 받을 때마다 따라가기를 부른다. 부르지 않는 host에서도 같다.
        const bool pumped { GENERATE(false, true) };
        if (pumped)
            CHECK(controller.follow_moved_item().empty());
        require_reorder(controller.process(repeat), u8"b", u8"d");
    }

    SECTION("a new press asks again for a move the app refused")
    {
        require_reorder(controller.process(chord(luil::key_code::arrow_down)), u8"b", u8"c");
        CHECK(controller.process(repeat).empty());
    }
}

TEST_CASE("A moved row that left the window is brought back into view", "[ui][list][keyboard][reorder]")
{
    const auto scrolled = [](const std::vector<std::u8string>& keys) {
        luil::list_config config { make_list(keys) };
        config.scroll = [](const float delta) { return luil::input_action { luil::app_message { scroll_intent { delta } } }; };
        // 두 줄만 보이는 창이다.
        return list_tree(std::move(config), 40.0f);
    };
    reorder_policy policy {};
    luil::interaction_controller controller { &policy };
    controller.set_tree(scrolled({ u8"a", u8"b", u8"c", u8"d" }));
    focus(controller, row_id(u8"b"));
    CHECK(controller.follow_moved_item().empty());

    require_reorder(controller.process(chord(luil::key_code::arrow_down)), u8"b", u8"c");
    CHECK(controller.follow_moved_item().empty());

    // 아직 옮기지 않은 tree에서는 기다린다.
    controller.set_tree(scrolled({ u8"a", u8"b", u8"c", u8"d" }));
    CHECK(controller.follow_moved_item().empty());

    controller.set_tree(scrolled({ u8"a", u8"c", u8"b", u8"d" }));
    auto revealed { controller.follow_moved_item() };
    const auto* const message { single_message<scroll_intent>(revealed) };
    REQUIRE(message != nullptr);
    CHECK(message->delta == 20.0f);
    // 한 번만 들인다. 그 뒤에 사람이 흘린 frame을 되돌리지 않는다.
    CHECK(controller.follow_moved_item().empty());
}

TEST_CASE("Ctrl+Shift+arrows move a row of a list on a popup surface", "[ui][list][keyboard][reorder][popup]")
{
    const auto popup = [](const std::vector<std::u8string>& keys) {
        luil::list_config config { make_list(keys) };
        config.scroll = [](const float delta) { return luil::input_action { luil::app_message { scroll_intent { delta } } }; };
        // 두 줄만 보이는 창이다.
        return luil::surface_tree_list { { u8"popup", list_tree(std::move(config), 40.0f) } };
    };
    reorder_policy policy {};
    luil::interaction_controller controller { &policy };
    controller.set_tree(list_tree(make_list({ u8"x", u8"y" })));
    controller.set_surface_trees(popup({ u8"a", u8"b", u8"c", u8"d" }));
    static_cast<void>(controller.process(luil::access_focus_event { row_id(u8"b"), u8"popup" }));
    REQUIRE(controller.snapshot().focused == row_id(u8"b"));
    REQUIRE(controller.snapshot().focused_surface == u8"popup");

    // popup은 keyboard focus를 받지 않아 주 창이 키를 나른다. 키의 표면은 비어 있다.
    require_reorder(controller.process(chord(luil::key_code::arrow_down)), u8"b", u8"c");
    CHECK(controller.follow_moved_item().empty());

    // 주 창의 tree는 popup의 옮김을 싣지 않는다.
    controller.set_tree(list_tree(make_list({ u8"x", u8"y" })));
    CHECK(controller.process(chord(luil::key_code::arrow_down)).empty());
    CHECK(controller.last_key_handled());
    CHECK(controller.follow_moved_item().empty());

    controller.set_surface_trees(popup({ u8"a", u8"c", u8"b", u8"d" }));
    auto revealed { controller.follow_moved_item() };
    const auto* const message { single_message<scroll_intent>(revealed) };
    REQUIRE(message != nullptr);
    CHECK(message->delta == 20.0f);
    CHECK(controller.snapshot().focused == row_id(u8"b"));
    CHECK(controller.snapshot().focused_surface == u8"popup");
    require_reorder(controller.process(chord(luil::key_code::arrow_down)), u8"b", u8"d");
}

TEST_CASE("The input pump brings a moved row that left the window back into view", "[ui][list][keyboard][reorder][pump]")
{
    const bool on_popup { GENERATE(false, true) };
    CAPTURE(on_popup);
    const std::u8string surface { on_popup ? u8"popup" : u8"" };

    messaging::channel<luil::raw_input_event> input_inbox { messaging::channel_options { 8, messaging::overflow_policy::drop_oldest, {} } };
    messaging::channel<luil::app_message> app_inbox { messaging::channel_options { 8, messaging::overflow_policy::reject_newest, {} } };
    messaging::latest_slot<std::shared_ptr<const luil::ui_tree>> tree_slot {};
    messaging::latest_slot<luil::surface_tree_list> surface_tree_slot {};
    messaging::latest_slot<luil::interaction_snapshot> interaction_slot {};
    // 두 줄만 보이는 창의 목록을 그 표면의 slot에 게시한다.
    const auto publish = [&](const std::vector<std::u8string>& keys) {
        luil::list_config config { make_list(keys) };
        config.scroll = [](const float delta) { return luil::input_action { luil::app_message { scroll_intent { delta } } }; };
        std::shared_ptr<const luil::ui_tree> tree { list_tree(std::move(config), 40.0f) };
        if (on_popup)
            static_cast<void>(surface_tree_slot.publish({ { surface, std::move(tree) } }));
        else
            static_cast<void>(tree_slot.publish(std::move(tree)));
    };

    publish({ u8"a", u8"b", u8"c", u8"d" });
    REQUIRE(input_inbox.post(luil::access_focus_event { row_id(u8"b"), surface }) == messaging::post_result::posted);
    REQUIRE(input_inbox.post(chord(luil::key_code::arrow_down)) == messaging::post_result::posted);

    reorder_policy policy {};
    std::thread pump {
        [&] { luil::run_ui_input_pump(input_inbox, tree_slot, surface_tree_slot, app_inbox, interaction_slot, {}, &policy, {}); }
    };
    // 단언이 실패해도 pump를 끝내고 거둔다.
    const pump_scope scope { input_inbox, pump };

    messaging::envelope<luil::app_message> received {};
    REQUIRE(app_inbox.receive_wait(received, std::chrono::seconds { 10 }) == messaging::receive_status::received);
    const auto* const moved { received.payload.get<reorder_intent>() };
    REQUIRE(moved != nullptr);
    CHECK(moved->moved == u8"b");
    CHECK(moved->target == u8"c");

    // 앱이 옮긴 tree를 게시한다. 더 들어오는 입력이 없어도 pump가 옮긴 행을 따라간다.
    publish({ u8"a", u8"c", u8"b", u8"d" });
    REQUIRE(app_inbox.receive_wait(received, std::chrono::seconds { 10 }) == messaging::receive_status::received);
    const auto* const scrolled { received.payload.get<scroll_intent>() };
    REQUIRE(scrolled != nullptr);
    CHECK(scrolled->delta == 20.0f);
}

TEST_CASE("The reorder chord does not act from inside a focused element of the item", "[ui][keyboard][reorder]")
{
    int moves { 0 };
    auto root { std::make_unique<movable_panel>(moves) };
    root->arrange({ { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f });
    auto box { std::make_unique<test_text_input>(luil::ui_element_id { kind_query_input, u8"query" }) };
    box->arrange({ { 0.0f, 0.0f, 200.0f, 24.0f }, 1.0f });
    box->set_action(luil::ui_trigger::left_click, [](const luil::ui_action_context&) -> std::vector<luil::input_action> { return {}; });
    root->add(std::move(box));

    reorder_policy policy {};
    luil::interaction_controller controller { &policy };
    controller.set_tree(std::make_shared<const luil::ui_tree>(std::move(root)));
    static_cast<void>(controller.process(luil::pointer_pressed_event { 20.0f, 12.0f, luil::pointer_button::left }));
    static_cast<void>(controller.process(luil::pointer_released_event { 20.0f, 12.0f, luil::pointer_button::left }));
    REQUIRE(controller.snapshot().focused_input == luil::ui_element_id { kind_query_input, u8"query" });

    static_cast<void>(controller.process(chord(luil::key_code::arrow_down)));
    CHECK(moves == 0);
}

TEST_CASE("A tree list moves a row among its siblings and skips disabled rows", "[ui][list][tree][keyboard][reorder]")
{
    const auto tree_list = [] {
        luil::list_config config { make_list({ u8"a", u8"a1", u8"a2", u8"b", u8"b1", u8"c", u8"d" }) };
        config.items[1].depth = 1;
        config.items[2].depth = 1;
        config.items[4].depth = 1;
        config.items[5].enabled = false;
        return list_tree(std::move(config));
    };
    luil::interaction_controller controller {};
    const auto move = [&controller, &tree_list](const std::u8string_view key, const luil::key_code arrow) {
        controller.set_tree(tree_list());
        focus(controller, row_id(key));
        return controller.process(chord(arrow));
    };

    // 자식을 건너뛰어 다음 형제로 간다.
    require_reorder(move(u8"a", luil::key_code::arrow_down), u8"a", u8"b");
    require_reorder(move(u8"b", luil::key_code::arrow_up), u8"b", u8"a");
    // 흐린 형제는 건너뛴다.
    require_reorder(move(u8"b", luil::key_code::arrow_down), u8"b", u8"d");
    require_reorder(move(u8"a1", luil::key_code::arrow_down), u8"a1", u8"a2");
    // 부모를 넘지 않는다.
    CHECK(move(u8"a1", luil::key_code::arrow_up).empty());
    CHECK(move(u8"a2", luil::key_code::arrow_down).empty());
    CHECK(move(u8"b1", luil::key_code::arrow_up).empty());
}

TEST_CASE("A reorderable list without select still takes keyboard focus", "[ui][list][keyboard][reorder]")
{
    const auto tab_stops = [](luil::list_config config) {
        config.select = {};
        const luil::list_element list { std::move(config) };
        return list.children()[0]->children()[0]->children()[0]->tab_stop();
    };
    CHECK(tab_stops(make_list({ u8"a", u8"b" })));

    luil::list_config off { make_list({ u8"a", u8"b" }) };
    off.reorder_keys = false;
    CHECK(tab_stops(std::move(off)) == false);

    luil::list_config plain { make_list({ u8"a", u8"b" }) };
    plain.reorder = {};
    CHECK(tab_stops(std::move(plain)) == false);

    luil::tab_bar_config tabs { make_tabs({ u8"a", u8"b" }) };
    tabs.select = {};
    luil::interaction_controller controller {};
    controller.set_tree(tab_tree(std::move(tabs)));
    static_cast<void>(controller.process(luil::key_pressed_event { luil::key_code::tab }));
    CHECK(controller.snapshot().focused == tab_id(u8"a"));
    require_reorder(controller.process(chord(luil::key_code::arrow_right)), u8"a", u8"b");
}

TEST_CASE("Ctrl+Shift+left and right move the focused tab", "[ui][tab][keyboard][reorder]")
{
    luil::interaction_controller controller {};
    controller.set_tree(tab_tree(make_tabs({ u8"a", u8"b", u8"c" })));
    focus(controller, tab_id(u8"b"));
    require_reorder(controller.process(chord(luil::key_code::arrow_right)), u8"b", u8"c");
    CHECK(controller.snapshot().focused == tab_id(u8"b"));

    controller.set_tree(tab_tree(make_tabs({ u8"a", u8"c", u8"b" })));
    require_reorder(controller.process(chord(luil::key_code::arrow_left)), u8"b", u8"c");

    // 세로 화살표는 탭 막대의 것이 아니다.
    controller.set_tree(tab_tree(make_tabs({ u8"a", u8"b", u8"c" })));
    CHECK(controller.process(chord(luil::key_code::arrow_down)).empty());
    CHECK(controller.last_key_handled() == false);

    focus(controller, tab_id(u8"a"));
    CHECK(controller.process(chord(luil::key_code::arrow_left)).empty());
    CHECK(controller.last_key_handled());
}

TEST_CASE("A tab bar with a move message names the side when moving by key", "[ui][tab][keyboard][reorder]")
{
    const auto moving = [] {
        luil::tab_bar_config config { make_tabs({ u8"a", u8"b", u8"c" }) };
        config.move = [](const std::u8string& moved, const std::u8string& target, const luil::drop_side side) {
            return luil::input_action { luil::app_message { move_intent { moved, target, side } } };
        };
        return tab_tree(std::move(config));
    };
    luil::interaction_controller controller {};
    controller.set_tree(moving());
    focus(controller, tab_id(u8"b"));

    auto right { controller.process(chord(luil::key_code::arrow_right)) };
    const auto* message { single_message<move_intent>(right) };
    REQUIRE(message != nullptr);
    CHECK(message->moved == u8"b");
    CHECK(message->target == u8"c");
    CHECK(message->side == luil::drop_side::after);

    controller.set_tree(moving());
    auto left { controller.process(chord(luil::key_code::arrow_left)) };
    message = single_message<move_intent>(left);
    REQUIRE(message != nullptr);
    CHECK(message->target == u8"a");
    CHECK(message->side == luil::drop_side::before);
}

TEST_CASE("Rows and tabs answer the move chord as their own key hint", "[ui][list][tab][keyboard][reorder]")
{
    const luil::list_element list { make_list({ u8"a", u8"b" }) };
    const std::vector<luil::key_hint> rows { list.children()[0]->children()[0]->children()[0]->key_hints() };
    REQUIRE(rows.size() == 2);
    CHECK(rows[0].keys == luil::key_chord { luil::key_code::arrow_up, true, true });
    CHECK(rows[1].keys == luil::key_chord { luil::key_code::arrow_down, true, true });
    CHECK(rows[0].identifier == u8"move-item");

    luil::interaction_controller controller {};
    const std::shared_ptr<const luil::ui_tree> tree { tab_tree(make_tabs({ u8"a", u8"b" })) };
    const std::vector<luil::key_hint> tabs { tree->find(tab_id(u8"a"))->key_hints() };
    REQUIRE(tabs.size() == 2);
    CHECK(tabs[0].keys == luil::key_chord { luil::key_code::arrow_left, true, true });
    CHECK(tabs[1].keys == luil::key_chord { luil::key_code::arrow_right, true, true });
}

TEST_CASE("Assistive technology moves rows and tabs through the same messages", "[ui][access][list][tab][reorder]")
{
    luil::list_config list { make_list({ u8"a", u8"b", u8"c" }) };
    // 키를 꺼도 보조 기술의 옮기기는 남는다.
    list.reorder_keys = false;
    const std::shared_ptr<const luil::ui_tree> tree { list_tree(std::move(list)) };
    const luil::ui_element& first { *tree->find(row_id(u8"a")) };
    const luil::access_info info { luil::access_info_of(first) };
    REQUIRE(info.move.has_value());
    CHECK(info.move->horizontal == false);
    CHECK(info.move->previous == false);
    CHECK(info.move->next);

    CHECK(luil::plan_access_request(first, { luil::access_command::move_previous }).has_value() == false);
    auto moved { luil::plan_access_request(first, { luil::access_command::move_next }) };
    REQUIRE(moved.has_value());
    require_reorder(std::move(*moved), u8"a", u8"b");
    // 같은 발행본의 두 번째 옮김은 아무것도 내지 않는다. 옛 순서로 셈해 앞의 옮김을 되돌리기 때문이다.
    const auto again { luil::plan_access_request(first, { luil::access_command::move_next }) };
    REQUIRE(again.has_value());
    CHECK(again->empty());
    // 새 발행본의 같은 행은 다시 옮긴다.
    luil::list_config republished { make_list({ u8"a", u8"b", u8"c" }) };
    const std::shared_ptr<const luil::ui_tree> next_tree { list_tree(std::move(republished)) };
    auto moved_again { luil::plan_access_request(*next_tree->find(row_id(u8"a")), { luil::access_command::move_next }) };
    REQUIRE(moved_again.has_value());
    require_reorder(std::move(*moved_again), u8"a", u8"b");

    const std::shared_ptr<const luil::ui_tree> tabs { tab_tree(make_tabs({ u8"a", u8"b" })) };
    const luil::ui_element& last { *tabs->find(tab_id(u8"b")) };
    const luil::access_info tab_info { luil::access_info_of(last) };
    REQUIRE(tab_info.move.has_value());
    CHECK(tab_info.move->horizontal);
    CHECK(tab_info.move->previous);
    CHECK(tab_info.move->next == false);
    auto moved_tab { luil::plan_access_request(last, { luil::access_command::move_previous }) };
    REQUIRE(moved_tab.has_value());
    require_reorder(std::move(*moved_tab), u8"b", u8"a");
    const auto tab_again { luil::plan_access_request(last, { luil::access_command::move_previous }) };
    REQUIRE(tab_again.has_value());
    CHECK(tab_again->empty());

    // 순서를 바꾸지 않는 목록의 행은 옮기기를 말하지 않는다.
    luil::list_config plain { make_list({ u8"a", u8"b" }) };
    plain.reorder = {};
    const std::shared_ptr<const luil::ui_tree> still { list_tree(std::move(plain)) };
    CHECK(luil::access_info_of(*still->find(row_id(u8"a"))).move.has_value() == false);
    CHECK(luil::plan_access_request(*still->find(row_id(u8"a")), { luil::access_command::move_next }).has_value() == false);

    // 옮기기를 답하지 않는 element는 클릭으로 대신하지 않는다.
    CHECK(luil::plan_access_request(claiming_element {}, { luil::access_command::move_next }).has_value() == false);
}

TEST_CASE("A reordered list and tab bar report a structure change", "[ui][access][list][tab][reorder]")
{
    CHECK(structure_changed(*list_tree(make_list({ u8"a", u8"b" })), *list_tree(make_list({ u8"b", u8"a" })), { luil::ui_element_kind::list, u8"list" }));
    CHECK(structure_changed(*tab_tree(make_tabs({ u8"a", u8"b" })), *tab_tree(make_tabs({ u8"b", u8"a" })), { luil::ui_element_kind::tab_bar, u8"tabs" }));
}

TEST_CASE("Control+Shift+arrows move items where Control is not the primary shortcut", "[ui][list][keyboard][reorder]")
{
    luil::interaction_controller controller {};
    controller.set_tree(list_tree(make_list({ u8"a", u8"b" })));
    focus(controller, row_id(u8"a"));

    // macOS 입력이 싣는 모양이다. 주 단축키는 Command라 Control은 물리 Control이다.
    luil::key_pressed_event event { chord(luil::key_code::arrow_down) };
    event.primary_shortcut = false;
    require_reorder(controller.process(event), u8"a", u8"b");
}

#include "luil/ui/ui_interaction.h"

#include "luil/ui/app_message.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_tree.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace {
    // test 정의 kind다.
    constexpr luil::ui_element_kind kind_panel { luil::application_element_kind(0) };
    constexpr luil::ui_element_kind kind_button { luil::application_element_kind(1) };
    constexpr luil::ui_element_kind kind_query_input { luil::application_element_kind(2) };

    constexpr luil::text_input_target query_target { 3 };

    struct handled_intent
    {
        std::u8string by {};
    };

    class test_panel final : public luil::ui_element
    {
    public:
        using ui_element::ui_element;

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

    class recording_policy final : public luil::interaction_policy
    {
    public:
        [[nodiscard]] std::optional<luil::text_input_target> text_target_of(const luil::ui_element_kind kind) const override
        {
            if (kind == kind_query_input)
                return query_target;
            return std::nullopt;
        }

        [[nodiscard]] luil::input_action make_text_edit_action(const luil::text_edit_request& request) const override
        {
            last_edit = request;
            return luil::input_action { luil::app_message { handled_intent { u8"text" } } };
        }

        [[nodiscard]] std::vector<luil::input_action> on_key(const luil::ui_tree*, const luil::key_pressed_event&, const luil::interaction_snapshot&) override
        {
            ++keys;
            return { luil::input_action { luil::app_message { handled_intent { u8"policy" } } } };
        }

        mutable luil::text_edit_request last_edit {};
        int keys { 0 };
    };

    [[nodiscard]] std::chrono::steady_clock::time_point at(const int milliseconds)
    {
        return std::chrono::steady_clock::time_point {} + std::chrono::milliseconds { milliseconds };
    }

    [[nodiscard]] luil::key_pressed_event select_all_key(const int milliseconds)
    {
        luil::key_pressed_event event { luil::key_code::key_a };
        event.control = true;
        event.time = at(milliseconds);
        return event;
    }

    [[nodiscard]] const handled_intent* intent_at(const std::vector<luil::input_action>& actions, const std::size_t index)
    {
        if (index >= actions.size())
            return nullptr;
        const auto* const message { std::get_if<luil::app_message>(&actions[index]) };
        return message != nullptr ? message->get<handled_intent>() : nullptr;
    }

    // Ctrl+A만 받는 처리기다. 다른 키는 소비하지 않는다.
    [[nodiscard]] luil::key_handler select_all_handler(std::u8string by, int* const calls = nullptr)
    {
        return [by = std::move(by), calls](const luil::key_pressed_event& event) -> std::optional<std::vector<luil::input_action>> {
            if (calls != nullptr)
                ++*calls;
            if (event.key != luil::key_code::key_a || event.control == false)
                return std::nullopt;
            return std::vector<luil::input_action> { luil::input_action { luil::app_message { handled_intent { by } } } };
        };
    }

    [[nodiscard]] luil::ui_action no_op_action()
    {
        return [](const luil::ui_action_context&) -> std::vector<luil::input_action> { return {}; };
    }

    struct row_tree
    {
        std::unique_ptr<test_panel> root {};
        test_panel* list {};
        test_panel* row {};
    };

    // root ⊃ 목록 ⊃ 행 ⊃ 단추. 초점은 단추에 선다 — 행 안의 부품에 초점이 있는 자리다.
    [[nodiscard]] row_tree make_row_tree()
    {
        row_tree tree {};
        tree.root = std::make_unique<test_panel>(luil::ui_element_id { luil::ui_element_kind::root });
        tree.root->arrange({ { 0.0f, 0.0f, 200.0f, 200.0f }, 1.0f });
        auto list { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"list" }) };
        list->arrange({ { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f });
        auto row { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"row" }) };
        row->arrange({ { 0.0f, 0.0f, 200.0f, 24.0f }, 1.0f });
        auto button { std::make_unique<test_panel>(luil::ui_element_id { kind_button, u8"button" }) };
        button->arrange({ { 170.0f, 2.0f, 20.0f, 20.0f }, 1.0f });
        button->set_action(luil::ui_trigger::left_click, no_op_action());
        tree.list = list.get();
        tree.row = row.get();
        row->add(std::move(button));
        list->add(std::move(row));
        tree.root->add(std::move(list));
        return tree;
    }

    // 단추에 Tab으로 초점을 준다.
    void focus_button(luil::interaction_controller& controller)
    {
        static_cast<void>(controller.process(luil::key_pressed_event { luil::key_code::tab, false, false, false, false, at(0) }));
        REQUIRE(controller.snapshot().focused == luil::ui_element_id { kind_button, u8"button" });
    }
}

TEST_CASE("A tree answers the path from an element up to the root", "[ui][interaction][keys]")
{
    row_tree built { make_row_tree() };
    const luil::ui_tree tree { std::move(built.root) };

    const std::vector<const luil::ui_element*> path { tree.ancestry_of({ kind_button, u8"button" }) };
    REQUIRE(path.size() == 4u);
    REQUIRE(path[0]->id() == luil::ui_element_id { kind_button, u8"button" });
    REQUIRE(path[1]->id() == luil::ui_element_id { kind_panel, u8"row" });
    REQUIRE(path[2]->id() == luil::ui_element_id { kind_panel, u8"list" });
    REQUIRE(path[3] == tree.root());

    // 없는 id는 길이 없다.
    REQUIRE(tree.ancestry_of({ kind_button, u8"missing" }).empty());
}

TEST_CASE("A hidden branch has no path because focus cannot stand there", "[ui][interaction][keys]")
{
    row_tree built { make_row_tree() };
    built.row->set_visible(false);
    const luil::ui_tree tree { std::move(built.root) };
    REQUIRE(tree.ancestry_of({ kind_button, u8"button" }).empty());
}

TEST_CASE("A key the focused part does not consume reaches the list around it", "[ui][interaction][keys]")
{
    row_tree built { make_row_tree() };
    built.list->set_key_handler(select_all_handler(u8"list"));
    recording_policy policy {};
    luil::interaction_controller controller { &policy };
    controller.set_tree(std::make_shared<const luil::ui_tree>(std::move(built.root)));
    focus_button(controller);

    const std::vector<luil::input_action> actions { controller.process(select_all_key(10)) };
    REQUIRE(intent_at(actions, 0) != nullptr);
    REQUIRE(intent_at(actions, 0)->by == u8"list");
    // 목록이 소비했으므로 앱 정책까지 가지 않는다.
    REQUIRE(policy.keys == 0);
    // 초점은 그대로다.
    REQUIRE(controller.snapshot().focused == luil::ui_element_id { kind_button, u8"button" });
}

TEST_CASE("The innermost handler that answers stops the key", "[ui][interaction][keys]")
{
    row_tree built { make_row_tree() };
    int list_calls { 0 };
    built.row->set_key_handler(select_all_handler(u8"row"));
    built.list->set_key_handler(select_all_handler(u8"list", &list_calls));
    luil::interaction_controller controller {};
    controller.set_tree(std::make_shared<const luil::ui_tree>(std::move(built.root)));
    focus_button(controller);

    const std::vector<luil::input_action> actions { controller.process(select_all_key(10)) };
    REQUIRE(intent_at(actions, 0) != nullptr);
    REQUIRE(intent_at(actions, 0)->by == u8"row");
    REQUIRE(list_calls == 0);
}

TEST_CASE("A handler for its own focus never hears keys from its descendants", "[ui][interaction][keys]")
{
    row_tree built { make_row_tree() };
    int own_calls { 0 };
    built.list->set_tab_stop(true);
    built.list->set_focused_key_handler(select_all_handler(u8"own", &own_calls));
    built.list->set_key_handler(select_all_handler(u8"list"));
    recording_policy policy {};
    luil::interaction_controller controller { &policy };
    controller.set_tree(std::make_shared<const luil::ui_tree>(std::move(built.root)));

    // 안쪽 단추에서 올라온 키는 보통 처리기만 받는다.
    static_cast<void>(controller.process(luil::access_focus_event { { kind_button, u8"button" }, {}, at(0) }));
    const std::vector<luil::input_action> inner { controller.process(select_all_key(10)) };
    REQUIRE(intent_at(inner, 0) != nullptr);
    REQUIRE(intent_at(inner, 0)->by == u8"list");
    REQUIRE(own_calls == 0);

    // 초점이 자신에 있으면 자신만의 처리기가 먼저고, 쓰지 않은 키는 그대로 흐른다.
    static_cast<void>(controller.process(luil::access_focus_event { { kind_panel, u8"list" }, {}, at(20) }));
    const std::vector<luil::input_action> outer { controller.process(select_all_key(30)) };
    REQUIRE(intent_at(outer, 0) != nullptr);
    REQUIRE(intent_at(outer, 0)->by == u8"own");
    REQUIRE(policy.keys == 0);
    static_cast<void>(controller.process(luil::key_pressed_event { luil::key_code::f5, false, false, false, false, at(40) }));
    REQUIRE(own_calls == 2);
    REQUIRE(policy.keys == 1);
}

TEST_CASE("An empty answer consumes the key and a missing answer passes it up", "[ui][interaction][keys]")
{
    row_tree built { make_row_tree() };
    int list_calls { 0 };
    // 행은 F5를 삼키고(빈 목록), 나머지는 흘린다.
    built.row->set_key_handler([](const luil::key_pressed_event& event) -> std::optional<std::vector<luil::input_action>> {
        if (event.key == luil::key_code::f5)
            return std::vector<luil::input_action> {};
        return std::nullopt;
    });
    built.list->set_key_handler(select_all_handler(u8"list", &list_calls));
    recording_policy policy {};
    luil::interaction_controller controller { &policy };
    controller.set_tree(std::make_shared<const luil::ui_tree>(std::move(built.root)));
    focus_button(controller);

    REQUIRE(controller.process(luil::key_pressed_event { luil::key_code::f5, false, false, false, false, at(10) }).empty());
    REQUIRE(list_calls == 0);
    REQUIRE(policy.keys == 0);

    const std::vector<luil::input_action> actions { controller.process(select_all_key(20)) };
    REQUIRE(intent_at(actions, 0) != nullptr);
    REQUIRE(intent_at(actions, 0)->by == u8"list");
    REQUIRE(list_calls == 1);
}

TEST_CASE("A key nobody consumes falls back to the app policy", "[ui][interaction][keys]")
{
    row_tree built { make_row_tree() };
    int list_calls { 0 };
    built.list->set_key_handler(select_all_handler(u8"list", &list_calls));
    recording_policy policy {};
    luil::interaction_controller controller { &policy };
    controller.set_tree(std::make_shared<const luil::ui_tree>(std::move(built.root)));
    focus_button(controller);

    const std::vector<luil::input_action> actions { controller.process(luil::key_pressed_event { luil::key_code::f5, false, false, false, false, at(10) }) };
    REQUIRE(list_calls == 1);
    REQUIRE(policy.keys == 1);
    REQUIRE(intent_at(actions, 0) != nullptr);
    REQUIRE(intent_at(actions, 0)->by == u8"policy");
}

TEST_CASE("A disabled ancestor is skipped and the one above it is still asked", "[ui][interaction][keys]")
{
    row_tree built { make_row_tree() };
    int row_calls { 0 };
    built.row->set_key_handler(select_all_handler(u8"row", &row_calls));
    built.row->set_enabled(false);
    built.list->set_key_handler(select_all_handler(u8"list"));
    luil::interaction_controller controller {};
    controller.set_tree(std::make_shared<const luil::ui_tree>(std::move(built.root)));
    focus_button(controller);

    const std::vector<luil::input_action> actions { controller.process(select_all_key(10)) };
    REQUIRE(row_calls == 0);
    REQUIRE(intent_at(actions, 0) != nullptr);
    REQUIRE(intent_at(actions, 0)->by == u8"list");
}

TEST_CASE("A focused text box takes Ctrl+A before the list around it", "[ui][interaction][keys]")
{
    auto root { std::make_unique<test_panel>(luil::ui_element_id { luil::ui_element_kind::root }) };
    root->arrange({ { 0.0f, 0.0f, 200.0f, 200.0f }, 1.0f });
    auto list { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"list" }) };
    list->arrange({ { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f });
    int list_calls { 0 };
    list->set_key_handler(select_all_handler(u8"list", &list_calls));
    auto box { std::make_unique<test_text_input>(luil::ui_element_id { kind_query_input, u8"query" }) };
    box->arrange({ { 0.0f, 0.0f, 200.0f, 24.0f }, 1.0f });
    box->set_action(luil::ui_trigger::left_click, no_op_action());
    list->add(std::move(box));
    root->add(std::move(list));

    recording_policy policy {};
    luil::interaction_controller controller { &policy };
    controller.set_tree(std::make_shared<const luil::ui_tree>(std::move(root)));
    static_cast<void>(controller.process(luil::pointer_pressed_event { 20.0f, 12.0f, luil::pointer_button::left, at(0) }));
    static_cast<void>(controller.process(luil::pointer_released_event { 20.0f, 12.0f, luil::pointer_button::left, at(5) }));
    REQUIRE(controller.snapshot().focused_input == luil::ui_element_id { kind_query_input, u8"query" });

    const std::vector<luil::input_action> actions { controller.process(select_all_key(10)) };
    REQUIRE(policy.last_edit.command == luil::text::text_edit_command::select_all);
    REQUIRE(intent_at(actions, 0) != nullptr);
    REQUIRE(intent_at(actions, 0)->by == u8"text");
    REQUIRE(list_calls == 0);
}

TEST_CASE("Ctrl Tab reaches app commands without moving keyboard focus", "[ui][interaction][keys]")
{
    row_tree built { make_row_tree() };
    recording_policy policy {};
    luil::interaction_controller controller { &policy };
    controller.set_tree(std::make_shared<const luil::ui_tree>(std::move(built.root)));
    focus_button(controller);
    const auto before { controller.snapshot().focused };
    for (const bool backward : { false, true })
    {
        const auto actions { controller.process(luil::key_pressed_event { .key = luil::key_code::tab, .control = true, .shift = backward }) };
        REQUIRE(intent_at(actions, 0) != nullptr);
        REQUIRE(intent_at(actions, 0)->by == u8"policy");
        REQUIRE(controller.snapshot().focused == before);
    }
}

TEST_CASE("Shift F10 opens the nearest enabled context menu at the focused control", "[ui][interaction][keys]")
{
    row_tree built { make_row_tree() };
    built.row->set_action(luil::ui_trigger::right_click, [](const luil::ui_action_context& context) {
        REQUIRE(context.x == 100.0f);
        REQUIRE(context.y == 12.0f);
        return std::vector<luil::input_action> { luil::make_app_action(handled_intent { u8"context" }) };
    });
    recording_policy policy {};
    luil::interaction_controller controller { &policy };
    controller.set_tree(std::make_shared<const luil::ui_tree>(std::move(built.root)));
    focus_button(controller);
    const auto actions { controller.process(luil::key_pressed_event { .key = luil::key_code::f10, .shift = true }) };
    REQUIRE(intent_at(actions, 0) != nullptr);
    REQUIRE(intent_at(actions, 0)->by == u8"context");
    REQUIRE(policy.keys == 0);
}

TEST_CASE("Ctrl Z in a focused text box is the box's own undo and never reaches the app", "[ui][interaction][keys][undo]")
{
    auto root { std::make_unique<test_panel>(luil::ui_element_id { luil::ui_element_kind::root }) };
    root->arrange({ { 0.0f, 0.0f, 200.0f, 200.0f }, 1.0f });
    auto box { std::make_unique<test_text_input>(luil::ui_element_id { kind_query_input, u8"query" }) };
    box->arrange({ { 0.0f, 0.0f, 200.0f, 24.0f }, 1.0f });
    box->set_action(luil::ui_trigger::left_click, no_op_action());
    root->add(std::move(box));

    recording_policy policy {};
    luil::interaction_controller controller { &policy };
    controller.set_tree(std::make_shared<const luil::ui_tree>(std::move(root)));
    static_cast<void>(controller.process(luil::pointer_pressed_event { 20.0f, 12.0f, luil::pointer_button::left, at(0) }));
    static_cast<void>(controller.process(luil::pointer_released_event { 20.0f, 12.0f, luil::pointer_button::left, at(5) }));
    REQUIRE(controller.snapshot().focused_input == luil::ui_element_id { kind_query_input, u8"query" });

    struct chord_case
    {
        luil::key_code key;
        bool shift;
        luil::text::text_edit_command expected;
    };
    // 앱 stack의 세 단축키가 칸에서는 칸의 되돌리기와 다시 실행이다. 칸의 기록이 비어도 앱으로 넘어가지 않는다.
    const chord_case cases[] {
        { luil::key_code::key_z, false, luil::text::text_edit_command::undo },
        { luil::key_code::key_z, true, luil::text::text_edit_command::redo },
        { luil::key_code::key_y, false, luil::text::text_edit_command::redo },
    };
    int milliseconds { 10 };
    for (const chord_case& value : cases)
    {
        luil::key_pressed_event event { value.key };
        event.control = true;
        event.shift = value.shift;
        event.time = at(milliseconds);
        milliseconds += 10;
        policy.last_edit = {};
        const std::vector<luil::input_action> actions { controller.process(event) };
        REQUIRE(actions.size() == 1u);
        REQUIRE(policy.last_edit.command == value.expected);
        REQUIRE(intent_at(actions, 0) != nullptr);
        REQUIRE(intent_at(actions, 0)->by == u8"text");
    }
    REQUIRE(policy.keys == 0);
}

TEST_CASE("Ctrl Z with a button focused reaches the app policy for its undo stack", "[ui][interaction][keys][undo]")
{
    row_tree built { make_row_tree() };
    recording_policy policy {};
    luil::interaction_controller controller { &policy };
    controller.set_tree(std::make_shared<const luil::ui_tree>(std::move(built.root)));
    focus_button(controller);

    luil::key_pressed_event event { luil::key_code::key_z };
    event.control = true;
    event.time = at(10);
    const std::vector<luil::input_action> actions { controller.process(event) };
    REQUIRE(policy.keys == 1);
    REQUIRE(intent_at(actions, 0) != nullptr);
    REQUIRE(intent_at(actions, 0)->by == u8"policy");
}

namespace {
    // 읽기 전용 글 칸이다. test_text_input과 같고 text_input 스냅숏만 읽기 전용이다.
    class test_read_only_input final : public luil::ui_element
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
            luil::text_input_snapshot snapshot { u8"abc", 0u, 0u };
            snapshot.read_only = true;
            return snapshot;
        }
    };

    // root ⊃ 목록 ⊃ 글 칸이다. 목록의 처리기는 묻힌 횟수만 센다.
    template<typename Input>
    [[nodiscard]] std::shared_ptr<const luil::ui_tree> text_box_tree(int* const list_calls)
    {
        auto root { std::make_unique<test_panel>(luil::ui_element_id { luil::ui_element_kind::root }) };
        root->arrange({ { 0.0f, 0.0f, 200.0f, 200.0f }, 1.0f });
        auto list { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"list" }) };
        list->arrange({ { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f });
        list->set_key_handler(select_all_handler(u8"list", list_calls));
        auto box { std::make_unique<Input>(luil::ui_element_id { kind_query_input, u8"query" }) };
        box->arrange({ { 0.0f, 0.0f, 200.0f, 24.0f }, 1.0f });
        box->set_action(luil::ui_trigger::left_click, no_op_action());
        list->add(std::move(box));
        root->add(std::move(list));
        return std::make_shared<const luil::ui_tree>(std::move(root));
    }

    void focus_text_box(luil::interaction_controller& controller)
    {
        static_cast<void>(controller.process(luil::pointer_pressed_event { 20.0f, 12.0f, luil::pointer_button::left, at(0) }));
        static_cast<void>(controller.process(luil::pointer_released_event { 20.0f, 12.0f, luil::pointer_button::left, at(5) }));
        REQUIRE(controller.snapshot().focused_input == luil::ui_element_id { kind_query_input, u8"query" });
    }

    [[nodiscard]] luil::key_pressed_event ctrl_key(const luil::key_code code, const int milliseconds, const bool shift = false)
    {
        luil::key_pressed_event event { code };
        event.control = true;
        event.shift = shift;
        event.time = at(milliseconds);
        return event;
    }
}

TEST_CASE("Ctrl+Z and Ctrl+Y reach the app on_key while a read-only text box has focus", "[ui][interaction][keys][read-only]")
{
    struct chord
    {
        luil::key_code key {};
        bool shift {};
    };
    // 읽기 전용 칸에는 칸 자신의 되돌릴 글이 없다. 되돌리기 키는 칸을 지나 목록을 거쳐 앱 정책까지 닿는다.
    {
        int list_calls { 0 };
        recording_policy policy {};
        luil::interaction_controller controller { &policy };
        controller.set_tree(text_box_tree<test_read_only_input>(&list_calls));
        focus_text_box(controller);

        int expected { 0 };
        for (const chord each : { chord { luil::key_code::key_z, false }, chord { luil::key_code::key_y, false }, chord { luil::key_code::key_z, true } })
        {
            const std::vector<luil::input_action> actions { controller.process(ctrl_key(each.key, 10 + expected, each.shift)) };
            ++expected;
            REQUIRE(intent_at(actions, 0) != nullptr);
            REQUIRE(intent_at(actions, 0)->by == u8"policy");
            REQUIRE(policy.keys == expected);
            REQUIRE(list_calls == expected);
        }
        // 칸은 되돌리기 명령을 내지 않았다.
        REQUIRE(policy.last_edit.command != luil::text::text_edit_command::undo);
        REQUIRE(policy.last_edit.command != luil::text::text_edit_command::redo);

        // 글을 바꾸는 나머지 키는 지금처럼 칸에서 끝난다.
        const luil::key_pressed_event edits[] {
            ctrl_key(luil::key_code::key_x, 20),
            ctrl_key(luil::key_code::key_v, 21),
            luil::key_pressed_event { .key = luil::key_code::delete_forward, .time = at(22) },
            luil::key_pressed_event { .key = luil::key_code::insert, .shift = true, .time = at(23) },
        };
        for (const luil::key_pressed_event& event : edits)
            REQUIRE(controller.process(event).empty());
        REQUIRE(policy.keys == expected);
        REQUIRE(list_calls == expected);
    }

    // 편집 칸은 그대로 자기 되돌리기를 낸다. 앱 정책까지 가지 않는다.
    {
        int list_calls { 0 };
        recording_policy policy {};
        luil::interaction_controller controller { &policy };
        controller.set_tree(text_box_tree<test_text_input>(&list_calls));
        focus_text_box(controller);

        struct own_undo
        {
            luil::key_code key;
            bool shift;
            luil::text::text_edit_command command;
        };
        const own_undo edits[] {
            { luil::key_code::key_z, false, luil::text::text_edit_command::undo },
            { luil::key_code::key_z, true, luil::text::text_edit_command::redo },
            { luil::key_code::key_y, false, luil::text::text_edit_command::redo },
        };
        int milliseconds { 10 };
        for (const own_undo& each : edits)
        {
            const std::vector<luil::input_action> actions { controller.process(ctrl_key(each.key, milliseconds++, each.shift)) };
            REQUIRE(intent_at(actions, 0) != nullptr);
            REQUIRE(intent_at(actions, 0)->by == u8"text");
            REQUIRE(policy.last_edit.command == each.command);
        }
        REQUIRE(policy.keys == 0);
        REQUIRE(list_calls == 0);
    }
}

namespace {
    // 서식 칸 플래그와 암호·읽기 전용을 고를 수 있는 글 칸이다. 글 "abc"를 모두 골라 둔다.
    class test_clipboard_input final : public luil::ui_element
    {
    public:
        test_clipboard_input(const luil::ui_element_id id, const bool to_parent, const bool secret, const bool read_only)
            : ui_element { id }
            , to_parent_ { to_parent }
            , secret_ { secret }
            , read_only_ { read_only }
        {
        }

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
            luil::text_input_snapshot snapshot { u8"abc", 3u, 0u };
            snapshot.clipboard_keys_to_parent = to_parent_;
            snapshot.secret = secret_;
            snapshot.read_only = read_only_;
            return snapshot;
        }

    private:
        bool to_parent_ {};
        bool secret_ {};
        bool read_only_ {};
    };

    // root ⊃ 목록 ⊃ 서식 칸 후보다. 목록의 처리기는 묻힌 횟수만 센다.
    [[nodiscard]] std::shared_ptr<const luil::ui_tree> clipboard_box_tree(const bool to_parent, const bool secret, const bool read_only, int* const list_calls)
    {
        auto root { std::make_unique<test_panel>(luil::ui_element_id { luil::ui_element_kind::root }) };
        root->arrange({ { 0.0f, 0.0f, 200.0f, 200.0f }, 1.0f });
        auto list { std::make_unique<test_panel>(luil::ui_element_id { kind_panel, u8"list" }) };
        list->arrange({ { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f });
        list->set_key_handler(select_all_handler(u8"list", list_calls));
        auto box { std::make_unique<test_clipboard_input>(luil::ui_element_id { kind_query_input, u8"query" }, to_parent, secret, read_only) };
        box->arrange({ { 0.0f, 0.0f, 200.0f, 24.0f }, 1.0f });
        box->set_action(luil::ui_trigger::left_click, no_op_action());
        list->add(std::move(box));
        root->add(std::move(list));
        return std::make_shared<const luil::ui_tree>(std::move(root));
    }

    // 복사·잘라내기·붙여넣기의 표준 조합 아홉이다.
    [[nodiscard]] std::vector<luil::key_pressed_event> clipboard_chords()
    {
        std::vector<luil::key_pressed_event> chords {};
        for (const luil::key_code code : { luil::key_code::key_c, luil::key_code::key_x, luil::key_code::key_v })
        {
            chords.push_back(ctrl_key(code, 10));
            chords.push_back(ctrl_key(code, 10, true));
        }
        chords.push_back(ctrl_key(luil::key_code::insert, 10));
        chords.push_back(luil::key_pressed_event { .key = luil::key_code::insert, .shift = true, .time = at(10) });
        chords.push_back(luil::key_pressed_event { .key = luil::key_code::delete_forward, .shift = true, .time = at(10) });
        return chords;
    }
}

TEST_CASE("A text box that hands clipboard keys to its parent lets them reach the handlers around it", "[ui][interaction][keys][rich-text]")
{
    // 플래그가 선 칸에서는 아홉 조합 모두 칸을 지나 목록과 앱 정책까지 닿는다.
    {
        int list_calls { 0 };
        recording_policy policy {};
        luil::interaction_controller controller { &policy };
        controller.set_tree(clipboard_box_tree(true, false, false, &list_calls));
        focus_text_box(controller);
        int expected { 0 };
        for (const luil::key_pressed_event& event : clipboard_chords())
        {
            const std::vector<luil::input_action> actions { controller.process(event) };
            ++expected;
            REQUIRE(intent_at(actions, 0) != nullptr);
            REQUIRE(intent_at(actions, 0)->by == u8"policy");
            REQUIRE(list_calls == expected);
            REQUIRE(policy.keys == expected);
        }
    }

    // 플래그가 꺼진 칸과 암호 칸은 지금처럼 칸에서 끝난다. 다른 편집 키는 플래그와 상관이 없다.
    for (const bool secret : { false, true })
    {
        int list_calls { 0 };
        recording_policy policy {};
        luil::interaction_controller controller { &policy };
        controller.set_tree(clipboard_box_tree(secret, secret, false, &list_calls));
        focus_text_box(controller);
        for (const luil::key_pressed_event& event : clipboard_chords())
            static_cast<void>(controller.process(event));
        REQUIRE(list_calls == 0);
        REQUIRE(policy.keys == 0);
    }
    {
        int list_calls { 0 };
        recording_policy policy {};
        luil::interaction_controller controller { &policy };
        controller.set_tree(clipboard_box_tree(true, false, false, &list_calls));
        focus_text_box(controller);
        const std::vector<luil::input_action> actions { controller.process(ctrl_key(luil::key_code::key_z, 10)) };
        REQUIRE(intent_at(actions, 0) != nullptr);
        REQUIRE(intent_at(actions, 0)->by == u8"text");
        REQUIRE(list_calls == 0);
    }

    // 읽기 전용 칸은 플래그가 서도 Ctrl+X·Ctrl+V를 삼킨다. 복사 키는 칸 밖에 닿는다.
    {
        int list_calls { 0 };
        recording_policy policy {};
        luil::interaction_controller controller { &policy };
        controller.set_tree(clipboard_box_tree(true, false, true, &list_calls));
        focus_text_box(controller);
        REQUIRE(controller.process(ctrl_key(luil::key_code::key_x, 10)).empty());
        REQUIRE(controller.process(ctrl_key(luil::key_code::key_v, 11)).empty());
        REQUIRE(list_calls == 0);
        REQUIRE(policy.keys == 0);
        const std::vector<luil::input_action> actions { controller.process(ctrl_key(luil::key_code::key_c, 12)) };
        REQUIRE(intent_at(actions, 0) != nullptr);
        REQUIRE(intent_at(actions, 0)->by == u8"policy");
        REQUIRE(list_calls == 1);
    }
}

// AltGr는 Ctrl+Alt로 온다. 글자 편집 단축키가 되면 글자를 치는 것만으로 글이 바뀐다.
TEST_CASE("A text box does not treat a letter typed with Ctrl and Alt as an editing shortcut", "[ui][interaction][keys]")
{
    for (const bool read_only : { false, true })
    {
        int list_calls { 0 };
        recording_policy policy {};
        luil::interaction_controller controller { &policy };
        controller.set_tree(clipboard_box_tree(false, false, read_only, &list_calls));
        focus_text_box(controller);
        int expected { 0 };
        for (const luil::key_code code : { luil::key_code::key_z, luil::key_code::key_y, luil::key_code::key_a, luil::key_code::key_c, luil::key_code::key_x, luil::key_code::key_v })
            for (const bool shift : { false, true })
            {
                luil::key_pressed_event chord { ctrl_key(code, 10, shift) };
                chord.alt = true;
                const std::vector<luil::input_action> actions { controller.process(chord) };
                ++expected;
                // 클립보드 요청도 편집 요청도 없이 칸 밖의 처리기에 닿는다.
                REQUIRE(actions.size() == 1u);
                REQUIRE(intent_at(actions, 0) != nullptr);
                REQUIRE(intent_at(actions, 0)->by != u8"text");
                REQUIRE(list_calls == expected);
            }
    }
}

// Alt+← 같은 조합은 앱의 "뒤로"다. 칸이 caret 이동으로 삼키면 칸에 초점이 있는 동안 그 단축키가 죽는다.
TEST_CASE("A text box lets navigation keys held with Alt reach the shortcuts around it", "[ui][interaction][keys]")
{
    int list_calls { 0 };
    recording_policy policy {};
    luil::interaction_controller controller { &policy };
    controller.set_tree(clipboard_box_tree(false, false, false, &list_calls));
    focus_text_box(controller);
    int expected { 0 };
    constexpr luil::key_code navigation[] {
        luil::key_code::arrow_left,
        luil::key_code::arrow_right,
        luil::key_code::arrow_up,
        luil::key_code::arrow_down,
        luil::key_code::home,
        luil::key_code::end,
        luil::key_code::page_up,
        luil::key_code::page_down,
    };
    for (const luil::key_code code : navigation)
        for (const bool shift : { false, true })
        {
            const luil::key_pressed_event chord { .key = code, .shift = shift, .alt = true, .time = at(10) };
            const std::vector<luil::input_action> actions { controller.process(chord) };
            ++expected;
            REQUIRE(intent_at(actions, 0) != nullptr);
            REQUIRE(intent_at(actions, 0)->by == u8"policy");
            REQUIRE(policy.keys == expected);
        }
}

#include "luil/ui/toast_element.h"

#include "luil/theme/ui_style.h"
#include "luil/ui/accessibility.h"
#include "luil/ui/dialog_elements.h"
#include "luil/ui/ui_interaction.h"
#include "luil/ui/ui_tree.h"
#include "desktop_controls.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace {
    using namespace std::chrono_literals;

    constexpr luil::ui_element_kind kind_panel { luil::application_element_kind(0) };
    constexpr luil::ui_element_kind kind_button { luil::application_element_kind(1) };

    // 토스트가 앱에 보내는 메시지의 대역이다.
    struct attention_message
    {
        std::u8string id {};
        bool attended { false };
    };

    struct pressed_message
    {
        std::u8string name {};
    };

    const luil::ui_element_id origin_id { kind_button, u8"origin" };
    const luil::ui_element_id other_id { kind_button, u8"other" };

    [[nodiscard]] luil::ui_element_id action_id(const char8_t* toast)
    {
        return { luil::ui_element_kind::toast_action, toast };
    }

    [[nodiscard]] luil::ui_element_id close_id(const char8_t* toast)
    {
        return { luil::ui_element_kind::toast_close, toast };
    }

    // 동작 단추와 닫기 단추, 주의 알림을 모두 가진 토스트다. duration이 0이면 계속 남는다.
    [[nodiscard]] luil::toast_config full_toast(const std::u8string& id, const std::chrono::milliseconds duration)
    {
        luil::toast_config config {};
        config.id = id;
        config.text = u8"항목을 지웠다";
        config.action_label = u8"실행 취소";
        config.action = luil::make_message_action(pressed_message { id + u8"/action" });
        config.dismiss = luil::make_message_action(pressed_message { id + u8"/close" });
        config.attention = [id](const bool attended) { return luil::make_app_action(attention_message { id, attended }); };
        config.shown_at = std::chrono::steady_clock::now();
        config.duration = duration;
        return config;
    }

    class screen_panel final : public luil::ui_element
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
            float left { 0.0f };
            for (const std::unique_ptr<ui_element>& child : children())
            {
                if (child->id().kind == luil::ui_element_kind::toast_stack)
                {
                    child->arrange(context.for_child(context.slot));
                    continue;
                }
                child->arrange(context.for_child({ left, 0.0f, 100.0f, 30.0f }));
                left += 110.0f;
            }
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }
    };

    [[nodiscard]] std::unique_ptr<luil::ui_element> plain_button(const luil::ui_element_id& id, luil::ui_action action)
    {
        auto button { std::make_unique<luil::text_button_element>(id, luil::text_button_config { .text = u8"단추" }) };
        button->set_action(luil::ui_trigger::left_click, std::move(action));
        return button;
    }

    // 단추 둘(`origin`, `other`)과 토스트 더미를 가진 800 x 600 화면이다. `other`는 명령을 내는 단추다.
    [[nodiscard]] std::shared_ptr<const luil::ui_tree> screen(std::vector<luil::toast_config> toasts, const bool trapped = false)
    {
        auto root { std::make_unique<screen_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
        root->add(plain_button(origin_id, luil::make_message_action(pressed_message { u8"origin" })));
        auto command { plain_button(other_id, [](const luil::ui_action_context&) -> std::vector<luil::input_action> { return { luil::input_action { luil::ui_command::focus_toasts } }; }) };
        if (trapped)
        {
            auto trap { std::make_unique<screen_panel>(luil::ui_element_id { kind_panel, u8"trap" }) };
            trap->add(std::move(command));
            trap->set_focus_trap(true);
            root->add(std::move(trap));
        }
        else
            root->add(std::move(command));
        if (toasts.empty() == false)
            root->add(std::make_unique<luil::toast_stack_element>(luil::toast_stack_config { .owner = u8"toasts" }, std::move(toasts)));
        return std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 800.0f, 600.0f }, 1.0f, {}, &luil_test::desktop_metrics()));
    }

    // F8이 토스트로 가는 명령이다.
    class command_policy final : public luil::interaction_policy
    {
    public:
        [[nodiscard]] std::vector<luil::input_action> on_key(const luil::ui_tree*, const luil::key_pressed_event& event, const luil::interaction_snapshot&) override
        {
            if (event.key == luil::key_code::f8)
                return { luil::input_action { luil::ui_command::focus_toasts } };
            return {};
        }
    };

    template<typename message_type>
    [[nodiscard]] std::vector<message_type> messages_of(const std::vector<luil::input_action>& actions)
    {
        std::vector<message_type> result {};
        for (const luil::input_action& action : actions)
            if (const auto* const message { std::get_if<luil::app_message>(&action) }; message != nullptr)
                if (const auto* const value { message->get<message_type>() }; value != nullptr)
                    result.push_back(*value);
        return result;
    }

    // 주의 알림만 "id+"·"id-" 글로 모은다.
    [[nodiscard]] std::vector<std::u8string> attention_of(const std::vector<luil::input_action>& actions)
    {
        std::vector<std::u8string> result {};
        for (const attention_message& message : messages_of<attention_message>(actions))
            result.push_back(message.id + (message.attended ? u8"+" : u8"-"));
        return result;
    }

    [[nodiscard]] bool has_command(const std::vector<luil::input_action>& actions)
    {
        return std::any_of(actions.begin(), actions.end(), [](const luil::input_action& action) { return std::holds_alternative<luil::ui_command>(action); });
    }

    [[nodiscard]] std::vector<luil::input_action> key(luil::interaction_controller& controller, const luil::key_code code, const bool shift = false)
    {
        return controller.process(luil::key_pressed_event { .key = code, .shift = shift, .time = std::chrono::steady_clock::now() });
    }

    [[nodiscard]] std::vector<luil::input_action> move_to(luil::interaction_controller& controller, const float x, const float y)
    {
        return controller.process(luil::pointer_moved_event { x, y, std::chrono::steady_clock::now() });
    }

    // 더미의 첫 장과 둘째 장의 몸 위 점이다 (오른쪽 아래, 폭 320, 여백 16, 간격 8).
    constexpr float first_toast_x { 500.0f };
    constexpr float first_toast_y { 564.0f };
    constexpr float second_toast_y { 516.0f };
}

TEST_CASE("Only persistent toasts put their buttons in the Tab order", "[ui][toast][focus]")
{
    const auto persistent { screen({ full_toast(u8"sticky", 0ms) }) };
    const std::vector<luil::ui_element_id> order { persistent->focus_order() };
    REQUIRE(order == std::vector<luil::ui_element_id> { origin_id, other_id, action_id(u8"sticky"), close_id(u8"sticky") });

    const auto expiring { screen({ full_toast(u8"timed", 600s) }) };
    REQUIRE(expiring->focus_order() == std::vector<luil::ui_element_id> { origin_id, other_id });
    // 멈춘 것은 만료가 없어진 것이 아니다.
    luil::toast_config paused { full_toast(u8"timed", 600s) };
    paused.paused = true;
    REQUIRE(screen({ paused })->focus_order().size() == 2u);
}

TEST_CASE("A dismissible toast puts its close button at the right end", "[ui][toast][toast-layout]")
{
    const auto tree { screen({ full_toast(u8"one", 0ms) }) };
    const luil::rect_f toast { tree->find({ luil::ui_element_kind::toast, u8"one" })->bounds() };
    const luil::rect_f close { tree->find(close_id(u8"one"))->bounds() };
    const luil::rect_f action { tree->find(action_id(u8"one"))->bounds() };
    REQUIRE(close.width == luil::toast_close_size);
    REQUIRE(close.x + close.width == toast.x + toast.width - 8.0f);
    REQUIRE(action.x + action.width == close.x - 4.0f);

    // 닫기만 있는 토스트도 단추를 만든다.
    luil::toast_config close_only {};
    close_only.id = u8"plain";
    close_only.dismiss = luil::make_message_action(pressed_message { u8"plain" });
    const luil::toast_element element { std::move(close_only) };
    REQUIRE(element.children().size() == 1);
    REQUIRE(element.children()[0]->id() == close_id(u8"plain"));
}

TEST_CASE("A toast's buttons stand under its alert in the access tree", "[ui][toast][access]")
{
    const luil::access_snapshot before { luil::make_access_snapshot(*screen({})) };
    const luil::access_snapshot after { luil::make_access_snapshot(*screen({ full_toast(u8"one", 600s) })) };
    const luil::ui_element_id toast { luil::ui_element_kind::toast, u8"one" };
    std::vector<std::u8string> names {};
    for (const luil::access_snapshot_entry& entry : after.entries)
        if (entry.parent == toast)
            names.push_back(entry.info.name);
    REQUIRE(names == std::vector<std::u8string> { u8"실행 취소", u8"닫기" });

    // 새 토스트는 live region 변화 하나로 읽힌다. 단추가 따로 알리지 않는다.
    const std::vector<luil::access_change> changes { luil::diff_access_snapshots(before, after) };
    REQUIRE(std::count_if(changes.begin(), changes.end(), [](const luil::access_change& change) { return change.kind == luil::access_change_kind::live_region; }) == 1);
}

TEST_CASE("The focus command enters an expiring toast and Esc goes back", "[ui][toast][focus]")
{
    command_policy policy {};
    luil::interaction_controller controller { &policy };
    controller.set_tree(screen({ full_toast(u8"a", 600s), full_toast(u8"b", 600s) }));
    static_cast<void>(key(controller, luil::key_code::tab));
    REQUIRE(controller.snapshot().focused == origin_id);

    const auto entered { key(controller, luil::key_code::f8) };
    // 명령은 controller가 쓰고 밖으로 내지 않는다.
    REQUIRE(has_command(entered) == false);
    REQUIRE(controller.snapshot().focused == action_id(u8"a"));
    REQUIRE(controller.snapshot().focus_visible);
    REQUIRE(attention_of(entered) == std::vector<std::u8string> { u8"a+" });

    // tree가 다시 와도 Tab 자리가 아닌 단추의 초점은 남고 Space가 실행한다.
    controller.set_tree(screen({ full_toast(u8"a", 600s), full_toast(u8"b", 600s) }));
    REQUIRE(controller.snapshot().focused == action_id(u8"a"));
    const auto pressed { messages_of<pressed_message>(key(controller, luil::key_code::space)) };
    REQUIRE(pressed.size() == 1);
    REQUIRE(pressed[0].name == u8"a/action");

    // Tab은 토스트 단추 사이를 돈다. 같은 토스트 안의 이동은 알림이 없다.
    REQUIRE(attention_of(key(controller, luil::key_code::tab)).empty());
    REQUIRE(controller.snapshot().focused == close_id(u8"a"));
    REQUIRE(attention_of(key(controller, luil::key_code::tab)) == std::vector<std::u8string> { u8"a-", u8"b+" });
    REQUIRE(controller.snapshot().focused == action_id(u8"b"));
    static_cast<void>(key(controller, luil::key_code::tab));
    static_cast<void>(key(controller, luil::key_code::tab));
    REQUIRE(controller.snapshot().focused == action_id(u8"a"));
    static_cast<void>(key(controller, luil::key_code::tab, true));
    REQUIRE(controller.snapshot().focused == close_id(u8"b"));

    // 토스트 안에서 다시 낸 명령은 돌아갈 자리를 바꾸지 않는다.
    static_cast<void>(key(controller, luil::key_code::f8));
    REQUIRE(controller.snapshot().focused == close_id(u8"b"));

    const auto left { key(controller, luil::key_code::escape) };
    REQUIRE(controller.snapshot().focused == origin_id);
    REQUIRE(attention_of(left) == std::vector<std::u8string> { u8"b-" });
    // 방문이 끝난 뒤의 Tab은 보통의 순서다.
    static_cast<void>(key(controller, luil::key_code::tab));
    REQUIRE(controller.snapshot().focused == other_id);
}

TEST_CASE("The focus command starts from the persistent button the Tab order reached", "[ui][toast][focus]")
{
    command_policy policy {};
    luil::interaction_controller controller { &policy };
    controller.set_tree(screen({ full_toast(u8"sticky", 0ms), full_toast(u8"timed", 600s) }));
    for (int press { 0 }; press < 3; ++press)
        static_cast<void>(key(controller, luil::key_code::tab));
    REQUIRE(controller.snapshot().focused == action_id(u8"sticky"));

    // 초점은 그대로이고, 그때부터 Tab이 만료가 있는 토스트의 단추에도 닿는다.
    static_cast<void>(key(controller, luil::key_code::f8));
    REQUIRE(controller.snapshot().focused == action_id(u8"sticky"));
    static_cast<void>(key(controller, luil::key_code::tab));
    static_cast<void>(key(controller, luil::key_code::tab));
    REQUIRE(controller.snapshot().focused == action_id(u8"timed"));

    // Esc는 명령을 낸 자리로 돌아간다.
    static_cast<void>(key(controller, luil::key_code::escape));
    REQUIRE(controller.snapshot().focused == action_id(u8"sticky"));
}

TEST_CASE("Closing the focused toast returns the focus to where it came from", "[ui][toast][focus]")
{
    command_policy policy {};
    luil::interaction_config config {};
    // 가까운 자리로 옮기는 설정이어도 명령으로 들어온 토스트는 온 자리로 돌아간다.
    config.focus_on_removal = luil::focus_removal::nearest;
    luil::interaction_controller controller { &policy, config };
    controller.set_tree(screen({ full_toast(u8"a", 600s), full_toast(u8"b", 600s) }));
    static_cast<void>(key(controller, luil::key_code::tab));
    static_cast<void>(key(controller, luil::key_code::f8));

    controller.set_tree(screen({ full_toast(u8"b", 600s) }));
    REQUIRE(controller.snapshot().focused == origin_id);
    // 사라진 토스트의 끝은 새 tree를 받은 뒤의 첫 판정에 온다.
    REQUIRE(attention_of(controller.refresh_hover_tracking()) == std::vector<std::u8string> { u8"a-" });

    // 온 자리가 없었으면 초점을 거둔다.
    luil::interaction_controller fresh { &policy, config };
    fresh.set_tree(screen({ full_toast(u8"a", 600s) }));
    static_cast<void>(key(fresh, luil::key_code::f8));
    REQUIRE(fresh.snapshot().focused == action_id(u8"a"));
    fresh.set_tree(screen({}));
    REQUIRE(fresh.snapshot().focused == luil::ui_element_id {});
}

TEST_CASE("A button can send the focus command", "[ui][toast][focus]")
{
    luil::interaction_controller controller {};
    controller.set_tree(screen({ full_toast(u8"a", 600s) }));
    static_cast<void>(move_to(controller, 150.0f, 15.0f));
    static_cast<void>(controller.process(luil::pointer_pressed_event { 150.0f, 15.0f, luil::pointer_button::left, std::chrono::steady_clock::now() }));
    const auto released { controller.process(luil::pointer_released_event { 150.0f, 15.0f, luil::pointer_button::left, std::chrono::steady_clock::now() }) };
    REQUIRE(has_command(released) == false);
    REQUIRE(controller.snapshot().focused == action_id(u8"a"));
    static_cast<void>(key(controller, luil::key_code::escape));
    REQUIRE(controller.snapshot().focused == other_id);
}

TEST_CASE("The focus command does nothing without a reachable toast button", "[ui][toast][focus]")
{
    command_policy policy {};
    luil::interaction_controller controller { &policy };
    controller.set_tree(screen({}));
    static_cast<void>(key(controller, luil::key_code::tab));
    REQUIRE(has_command(key(controller, luil::key_code::f8)) == false);
    REQUIRE(controller.snapshot().focused == origin_id);

    // 가둠(modal)이 서 있으면 그 밖의 토스트에는 가지 않는다.
    luil::interaction_controller modal { &policy };
    modal.set_tree(screen({ full_toast(u8"a", 600s) }, true));
    static_cast<void>(key(modal, luil::key_code::tab));
    REQUIRE(modal.snapshot().focused == other_id);
    static_cast<void>(key(modal, luil::key_code::f8));
    REQUIRE(modal.snapshot().focused == other_id);
}

TEST_CASE("A toast tells the app while the pointer or the focus is on it", "[ui][toast][attention]")
{
    command_policy policy {};
    luil::interaction_controller controller { &policy };
    controller.set_tree(screen({ full_toast(u8"a", 600s), full_toast(u8"b", 600s) }));

    REQUIRE(attention_of(move_to(controller, first_toast_x, first_toast_y)) == std::vector<std::u8string> { u8"a+" });
    REQUIRE(attention_of(move_to(controller, first_toast_x + 4.0f, first_toast_y)).empty());
    REQUIRE(attention_of(move_to(controller, first_toast_x, second_toast_y)) == std::vector<std::u8string> { u8"a-", u8"b+" });
    REQUIRE(attention_of(controller.process(luil::pointer_left_event {})) == std::vector<std::u8string> { u8"b-" });

    // 포인터와 초점이 겹쳐도 시작과 끝은 한 번씩이다.
    REQUIRE(attention_of(key(controller, luil::key_code::f8)) == std::vector<std::u8string> { u8"a+" });
    REQUIRE(attention_of(move_to(controller, first_toast_x, first_toast_y)).empty());
    REQUIRE(attention_of(controller.process(luil::pointer_left_event {})).empty());
    REQUIRE(attention_of(move_to(controller, first_toast_x, first_toast_y)).empty());
    REQUIRE(attention_of(key(controller, luil::key_code::escape)).empty());
    REQUIRE(attention_of(controller.process(luil::pointer_left_event {})) == std::vector<std::u8string> { u8"a-" });

    // 창이 뒤로 가면 초점을 거두므로 초점 쪽도 끝난다.
    static_cast<void>(key(controller, luil::key_code::f8));
    REQUIRE(attention_of(controller.process(luil::surface_focus_lost_event {})) == std::vector<std::u8string> { u8"a-" });

    // 포인터가 위에 있던 토스트가 사라져도 끝이 온다.
    static_cast<void>(move_to(controller, first_toast_x, first_toast_y));
    controller.set_tree(screen({}));
    REQUIRE(attention_of(controller.refresh_hover_tracking()) == std::vector<std::u8string> { u8"a-" });
}

TEST_CASE("A paused toast stays opaque and keeps acting", "[ui][toast]")
{
    luil::toast_config config { full_toast(u8"held", 1000ms) };
    config.shown_at = std::chrono::steady_clock::now() - 60s;
    config.paused = true;
    const std::chrono::steady_clock::time_point shown { config.shown_at };
    luil::toast_element toast { std::move(config) };

    REQUIRE(toast.opacity_at(shown + 999h) == 1.0f);
    REQUIRE(toast.next_update({ shown }, luil::interaction_snapshot {}).has_value() == false);
    REQUIRE(messages_of<pressed_message>((*toast.children()[0]->action(luil::ui_trigger::left_click))(luil::ui_action_context {})).size() == 1);
}

namespace {
    constexpr luil::ui_element_kind kind_input { luil::application_element_kind(2) };
    const luil::ui_element_id input_id { kind_input, u8"input" };

    // 입력 칸 하나와 토스트 더미를 가진 800 x 600 화면이다.
    [[nodiscard]] std::shared_ptr<const luil::ui_tree> input_screen(std::vector<luil::toast_config> toasts)
    {
        auto root { std::make_unique<screen_panel>(luil::ui_element_id { kind_panel, u8"root" }) };
        root->add(std::make_unique<luil::text_input_element>(input_id, luil::text_input_view { .text = u8"글" }, luil::text_input_config {}));
        root->add(std::make_unique<luil::toast_stack_element>(luil::toast_stack_config { .owner = u8"toasts" }, std::move(toasts)));
        return std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 800.0f, 600.0f }, 1.0f, {}, &luil_test::desktop_metrics()));
    }

    class input_policy final : public luil::interaction_policy
    {
    public:
        [[nodiscard]] std::optional<luil::text_input_target> text_target_of(const luil::ui_element_kind kind) const override
        {
            if (kind == kind_input)
                return luil::text_input_target { 1 };
            return std::nullopt;
        }

        [[nodiscard]] luil::input_action make_text_edit_action(const luil::text_edit_request&) const override
        {
            return luil::input_action { luil::app_message { pressed_message { u8"edit" } } };
        }
    };

    // 요소의 가운데를 왼쪽 단추로 누르고 뗀다.
    [[nodiscard]] std::vector<luil::input_action> press(luil::interaction_controller& controller, const luil::ui_tree& tree, const luil::ui_element_id& id)
    {
        const luil::rect_f box { tree.find(id)->bounds() };
        const float x { box.x + box.width / 2.0f };
        const float y { box.y + box.height / 2.0f };
        std::vector<luil::input_action> actions { controller.process(luil::pointer_pressed_event { x, y, luil::pointer_button::left, std::chrono::steady_clock::now() }) };
        for (luil::input_action& action : controller.process(luil::pointer_released_event { x, y, luil::pointer_button::left, std::chrono::steady_clock::now() }))
            actions.push_back(std::move(action));
        return actions;
    }
}

TEST_CASE("Pressing a button of an expiring toast leaves the focus in the input", "[ui][toast][focus]")
{
    input_policy policy {};
    for (const bool close : { true, false })
    {
        CAPTURE(close);
        luil::interaction_controller controller { &policy };
        const std::shared_ptr<const luil::ui_tree> tree { input_screen({ full_toast(u8"timed", 600s) }) };
        controller.set_tree(tree);
        static_cast<void>(press(controller, *tree, input_id));
        REQUIRE(controller.snapshot().focused_input == input_id);

        const auto pressed { messages_of<pressed_message>(press(controller, *tree, close ? close_id(u8"timed") : action_id(u8"timed"))) };
        REQUIRE(pressed.size() == 1);
        REQUIRE(pressed[0].name == (close ? u8"timed/close" : u8"timed/action"));
        REQUIRE(controller.snapshot().focused == input_id);
        REQUIRE(controller.snapshot().focused_input == input_id);
    }

    // 남는 토스트의 단추는 Tab의 자리라, 누르면 다른 단추처럼 초점을 받는다.
    luil::interaction_controller controller { &policy };
    const std::shared_ptr<const luil::ui_tree> tree { input_screen({ full_toast(u8"sticky", 0ms) }) };
    controller.set_tree(tree);
    static_cast<void>(press(controller, *tree, input_id));
    static_cast<void>(press(controller, *tree, close_id(u8"sticky")));
    REQUIRE(controller.snapshot().focused == close_id(u8"sticky"));
}

TEST_CASE("The toast buttons follow the control size of the style", "[ui][toast][toast-layout]")
{
    for (const float scale : { 1.0f, 2.0f })
    {
        CAPTURE(scale);
        luil::ui_metrics metrics {};
        metrics.controls = luil::touch_control_sizes(48.0f);
        const luil::measure_context context { .scale = scale, .metrics = &metrics };
        const luil::toast_config config { full_toast(u8"touch", 0ms) };
        // 단추 48의 위아래 4씩을 더한 높이다.
        REQUIRE(luil::toast_element::height_for(config, context, 320.0f) == 56.0f);
        // 단추가 없는 토스트는 그대로다.
        luil::toast_config plain {};
        plain.text = u8"저장했다";
        REQUIRE(luil::toast_element::height_for(plain, context, 320.0f) == luil::toast_height);

        luil::toast_stack_element stack { {}, { config } };
        stack.arrange({ .slot = { 0.0f, 0.0f, 800.0f * scale, 600.0f * scale }, .scale = scale, .metrics = &metrics });
        const luil::ui_element& toast { *stack.children()[0] };
        REQUIRE(toast.bounds().height == 56.0f * scale);
        const luil::rect_f action { toast.children()[0]->bounds() };
        const luil::rect_f close { toast.children()[1]->bounds() };
        REQUIRE(action.height == 48.0f * scale);
        REQUIRE(close.width == 48.0f * scale);
        REQUIRE(close.height == 48.0f * scale);
        REQUIRE(action.x + action.width == close.x - 4.0f * scale);
        REQUIRE(action.y == toast.bounds().y + 4.0f * scale);
    }
}

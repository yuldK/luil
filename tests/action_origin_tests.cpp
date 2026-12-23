#include "desktop_controls.h"

#include "luil/ui/accessibility.h"
#include "luil/ui/app_message.h"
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

// 액션 문맥이 싣는 입력의 출처(`origin`)와 실행 순간의 키보드 초점(`focused`), 가상 목록 행의 가운데 누름이다.
namespace {
    using luil_test::desktop_metrics;
    using luil_test::desktop_slot;

    constexpr luil::ui_element_kind kind_panel { luil::application_element_kind(0) };
    constexpr luil::ui_element_kind kind_button { luil::application_element_kind(1) };
    constexpr luil::ui_element_kind kind_tool { luil::application_element_kind(2) };

    struct ran
    {
        std::u8string name {};
        luil::ui_action_context context {};
    };

    struct row_message
    {
        std::u8string what {};
        std::u8string key {};
        luil::action_origin origin { luil::action_origin::pointer };
    };

    class panel final : public luil::ui_element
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
            for (const std::unique_ptr<ui_element>& child : children())
                if (child->arranged() == false)
                    child->arrange(context);
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }
    };

    [[nodiscard]] luil::ui_action record(std::u8string name)
    {
        return [name = std::move(name)](const luil::ui_action_context& context) -> std::vector<luil::input_action> {
            return { luil::make_app_action(ran { name, context }) };
        };
    }

    [[nodiscard]] std::optional<ran> ran_of(const std::vector<luil::input_action>& actions)
    {
        for (const luil::input_action& action : actions)
        {
            const auto* const message { std::get_if<luil::app_message>(&action) };
            if (message == nullptr)
                continue;
            if (const ran* const value { message->get<ran>() }; value != nullptr)
                return *value;
        }
        return std::nullopt;
    }

    [[nodiscard]] std::optional<row_message> row_of(const std::vector<luil::input_action>& actions)
    {
        for (const luil::input_action& action : actions)
        {
            const auto* const message { std::get_if<luil::app_message>(&action) };
            if (message == nullptr)
                continue;
            if (const row_message* const value { message->get<row_message>() }; value != nullptr)
                return *value;
        }
        return std::nullopt;
    }

    [[nodiscard]] std::chrono::steady_clock::time_point at(const int milliseconds)
    {
        return std::chrono::steady_clock::time_point {} + std::chrono::milliseconds { milliseconds };
    }

    // 왼쪽: 초점을 받는 단추 "open" (10,10)–(110,40). 오른쪽 위: 초점을 옮기지 않는 도구 막대 안의 "delete" 단추
    // (200,10)–(260,40). 단추는 컨텍스트 메뉴도 든다.
    [[nodiscard]] std::shared_ptr<const luil::ui_tree> make_tree()
    {
        auto root { std::make_unique<panel>(luil::ui_element_id { kind_panel, u8"root" }) };
        auto open { std::make_unique<panel>(luil::ui_element_id { kind_button, u8"open" }) };
        open->arrange(desktop_slot({ 10.0f, 10.0f, 100.0f, 30.0f }, 1.0f));
        open->set_action(luil::ui_trigger::left_click, record(u8"open"));
        open->set_action(luil::ui_trigger::right_click, record(u8"menu"));
        root->add(std::move(open));
        auto toolbar { std::make_unique<panel>(luil::ui_element_id { kind_panel, u8"toolbar" }) };
        toolbar->arrange(desktop_slot({ 190.0f, 0.0f, 100.0f, 50.0f }, 1.0f));
        auto remove { std::make_unique<panel>(luil::ui_element_id { kind_tool, u8"delete" }) };
        remove->arrange(desktop_slot({ 200.0f, 10.0f, 60.0f, 30.0f }, 1.0f));
        remove->set_action(luil::ui_trigger::left_click, record(u8"delete"));
        remove->set_preserve_pointer_focus(true);
        toolbar->add(std::move(remove));
        root->add(std::move(toolbar));
        return std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 400.0f, 300.0f }, 1.0f, {}, &desktop_metrics()));
    }

    [[nodiscard]] std::vector<luil::input_action> click(luil::interaction_controller& controller, const float x, const float y, const int time)
    {
        static_cast<void>(controller.process(luil::pointer_pressed_event { x, y, luil::pointer_button::left, at(time) }));
        return controller.process(luil::pointer_released_event { x, y, luil::pointer_button::left, at(time + 10) });
    }

    [[nodiscard]] std::vector<luil::input_action> key(luil::interaction_controller& controller, const luil::key_code code, const int time, const bool shift = false)
    {
        luil::key_pressed_event event { code, false, shift };
        event.time = at(time);
        return controller.process(event);
    }
} // namespace

TEST_CASE("The action context tells Enter, Space and the pointer apart", "[ui][interaction][action-origin]")
{
    luil::interaction_controller controller {};
    controller.set_tree(make_tree());

    const auto clicked { ran_of(click(controller, 20.0f, 20.0f, 0)) };
    REQUIRE(clicked.has_value());
    REQUIRE(clicked->context.origin == luil::action_origin::pointer);
    REQUIRE(controller.snapshot().focused == luil::ui_element_id { kind_button, u8"open" });

    const auto entered { ran_of(key(controller, luil::key_code::enter, 100)) };
    REQUIRE(entered.has_value());
    REQUIRE(entered->name == u8"open");
    REQUIRE(entered->context.origin == luil::action_origin::keyboard_enter);

    const auto spaced { ran_of(key(controller, luil::key_code::space, 200, true)) };
    REQUIRE(spaced.has_value());
    REQUIRE(spaced->context.origin == luil::action_origin::keyboard_space);
    REQUIRE(spaced->context.shift);

    // 컨텍스트 메뉴 키는 그 출처를 따로 싣는다 — 같은 액션이 오른쪽 클릭과 키를 가른다.
    const auto menu { ran_of(key(controller, luil::key_code::f10, 300, true)) };
    REQUIRE(menu.has_value());
    REQUIRE(menu->name == u8"menu");
    REQUIRE(menu->context.origin == luil::action_origin::keyboard_context_menu);
}

TEST_CASE("Assistive technology runs carry their origin and the surface focus", "[ui][accessibility][action-origin]")
{
    const std::shared_ptr<const luil::ui_tree> tree { make_tree() };
    luil::access_request request { luil::access_command::invoke };
    request.focused = luil::ui_element_id { kind_button, u8"open" };
    const std::optional<std::vector<luil::input_action>> planned { luil::plan_access_request(*tree->find({ kind_tool, u8"delete" }), request) };
    REQUIRE(planned.has_value());
    const auto invoked { ran_of(*planned) };
    REQUIRE(invoked.has_value());
    REQUIRE(invoked->context.origin == luil::action_origin::assistive_technology);
    REQUIRE(invoked->context.focused == luil::ui_element_id { kind_button, u8"open" });
}

TEST_CASE("A command from a place that keeps focus knows where the focus was", "[ui][interaction][action-origin]")
{
    luil::interaction_controller controller {};
    controller.set_tree(make_tree());

    // 초점이 없던 창에서는 빈 id다.
    const auto before { ran_of(click(controller, 210.0f, 20.0f, 0)) };
    REQUIRE(before.has_value());
    REQUIRE(before->context.focused == luil::ui_element_id {});

    // 단추에 초점을 둔 채 초점을 옮기지 않는 도구 막대의 단추를 누르면 그 단추가 명령을 시킨 자리다.
    static_cast<void>(click(controller, 20.0f, 20.0f, 1000));
    const auto command { ran_of(click(controller, 210.0f, 20.0f, 2000)) };
    REQUIRE(command.has_value());
    REQUIRE(command->name == u8"delete");
    REQUIRE(command->context.focused == luil::ui_element_id { kind_button, u8"open" });
    REQUIRE(command->context.focused_surface.empty());
    REQUIRE(controller.snapshot().focused == luil::ui_element_id { kind_button, u8"open" });

    // 누르면 초점을 받는 단추는 자기 자신이다.
    const auto self { ran_of(click(controller, 20.0f, 20.0f, 3000)) };
    REQUIRE(self->context.focused == luil::ui_element_id { kind_button, u8"open" });
}

namespace {
    [[nodiscard]] std::shared_ptr<const luil::ui_tree> make_list(const bool with_context)
    {
        luil::virtual_list_config config {};
        config.owner = u8"files";
        config.row_height = 20.0f;
        config.items = { { u8"a", u8"a" }, { u8"b", u8"b" }, { u8"c", u8"c", 0.0f, false } };
        config.cursor = u8"a";
        config.select = [](const std::u8string& key) { return luil::make_app_action(row_message { u8"select", key }); };
        config.move = [](const std::u8string& key) { return luil::make_app_action(row_message { u8"move", key }); };
        if (with_context)
            config.activate_with = [](const std::u8string& key, const luil::ui_action_context& context) {
                return luil::make_app_action(row_message { context.origin == luil::action_origin::keyboard_space ? u8"check" : u8"open", key, context.origin });
            };
        else
            config.activate = [](const std::u8string& key) { return luil::make_app_action(row_message { u8"activate", key }); };
        config.middle_click = [](const std::u8string& key) { return luil::make_app_action(row_message { u8"middle", key }); };
        return std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::make_unique<luil::virtual_list_element>(std::move(config)), { 0.0f, 0.0f, 200.0f, 200.0f }, 1.0f));
    }
} // namespace

TEST_CASE("A virtual list hands Enter and Space apart to activate_with", "[ui][interaction][action-origin]")
{
    luil::interaction_controller controller {};
    controller.set_tree(make_list(true));
    // 목록을 눌러 초점을 세운다.
    static_cast<void>(click(controller, 50.0f, 10.0f, 0));
    REQUIRE(controller.snapshot().focused == luil::ui_element_id { luil::ui_element_kind::virtual_list, u8"files" });

    const auto opened { row_of(key(controller, luil::key_code::enter, 100)) };
    REQUIRE(opened.has_value());
    REQUIRE(opened->what == u8"open");
    REQUIRE(opened->key == u8"a");
    REQUIRE(opened->origin == luil::action_origin::keyboard_enter);
    const auto checked { row_of(key(controller, luil::key_code::space, 200)) };
    REQUIRE(checked.has_value());
    REQUIRE(checked->what == u8"check");

    // 짝이 없으면 지금처럼 키만 받는다.
    luil::interaction_controller plain {};
    plain.set_tree(make_list(false));
    static_cast<void>(click(plain, 50.0f, 10.0f, 0));
    REQUIRE(row_of(key(plain, luil::key_code::enter, 100)).value().what == u8"activate");
}

TEST_CASE("A middle press on a virtual list row reaches the app without selecting", "[ui][interaction][action-origin]")
{
    luil::interaction_controller controller {};
    controller.set_tree(make_list(true));
    const auto middle = [&controller](const float y, const int time) {
        static_cast<void>(controller.process(luil::pointer_pressed_event { 50.0f, y, luil::pointer_button::middle, at(time) }));
        return controller.process(luil::pointer_released_event { 50.0f, y, luil::pointer_button::middle, at(time + 10) });
    };
    const std::vector<luil::input_action> actions { middle(30.0f, 0) };
    REQUIRE(actions.size() == 1u);
    const auto delivered { row_of(actions) };
    REQUIRE(delivered.has_value());
    REQUIRE(delivered->what == u8"middle");
    REQUIRE(delivered->key == u8"b");
    // 고르기도 커서도 초점도 바뀌지 않았다.
    REQUIRE(controller.snapshot().focused == luil::ui_element_id {});
    // 비활성 행에서는 나지 않는다.
    REQUIRE(middle(50.0f, 1000).empty());
}

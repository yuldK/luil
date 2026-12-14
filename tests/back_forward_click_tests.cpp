#include "luil/ui/modal_host_element.h"
#include "luil/ui/app_message.h"
#include "luil/ui/label_element.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_interaction.h"
#include "luil/ui/ui_tree.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <memory>
#include <utility>
#include <variant>
#include <vector>

namespace {
    // 자식을 담는 화면(페이지)이다.
    class page final : public luil::ui_element
    {
    public:
        page()
            : ui_element { luil::ui_element_id { luil::application_element_kind(0), u8"page" } }
        {
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }

        void add(std::unique_ptr<luil::ui_element> child)
        {
            add_child(std::move(child));
        }
    };

    [[nodiscard]] luil::ui_action message_action(const int value)
    {
        return [value](const luil::ui_action_context&) { return std::vector<luil::input_action> { luil::app_message { value } }; };
    }

    [[nodiscard]] std::unique_ptr<luil::ui_element> make_label(const char8_t* key, const luil::rect_f bounds)
    {
        auto label { std::make_unique<luil::label_element>(luil::ui_element_id { luil::application_element_kind(1), key }, luil::label_config {}) };
        label->set_bounds(bounds);
        return label;
    }

    [[nodiscard]] int message_of(const std::vector<luil::input_action>& actions)
    {
        REQUIRE(actions.size() == 1u);
        const auto* const message { std::get_if<luil::app_message>(&actions.front()) };
        REQUIRE(message != nullptr);
        const auto* const value { message->get<int>() };
        REQUIRE(value != nullptr);
        return *value;
    }

    [[nodiscard]] std::chrono::steady_clock::time_point at(const int milliseconds)
    {
        return std::chrono::steady_clock::time_point { std::chrono::milliseconds { milliseconds } };
    }

    [[nodiscard]] std::vector<luil::input_action> click(luil::interaction_controller& controller, const luil::pointer_button button, const float x, const float y, const float release_x, const float release_y)
    {
        static int time { 0 };
        time += 1000;
        static_cast<void>(controller.process(luil::pointer_pressed_event { .x = x, .y = y, .button = button, .time = at(time) }));
        return controller.process(luil::pointer_released_event { .x = release_x, .y = release_y, .button = button, .time = at(time + 20) });
    }

    // 뒤로·앞으로를 건 화면 안에 왼쪽 클릭 단추(0..100 × 0..50)와 글(0..100 × 60..100)이 있다.
    [[nodiscard]] std::shared_ptr<luil::ui_tree> make_tree(const bool button_has_own_back = false)
    {
        auto root { std::make_unique<page>() };
        root->set_bounds({ 0.0f, 0.0f, 200.0f, 200.0f });
        root->set_action(luil::ui_trigger::back_click, message_action(1));
        root->set_action(luil::ui_trigger::forward_click, message_action(2));
        auto button { make_label(u8"button", { 0.0f, 0.0f, 100.0f, 50.0f }) };
        button->set_action(luil::ui_trigger::left_click, message_action(7));
        if (button_has_own_back)
            button->set_action(luil::ui_trigger::back_click, message_action(9));
        root->add(std::move(button));
        root->add(make_label(u8"text", { 0.0f, 60.0f, 100.0f, 40.0f }));
        return std::make_shared<luil::ui_tree>(std::move(root));
    }
}

TEST_CASE("Back and forward clicks reach the nearest element that handles them", "[ui][pointer][back-forward]")
{
    luil::interaction_controller controller {};
    controller.set_tree(make_tree());
    // 단추는 왼쪽 클릭만 갖는다. 그 위의 뒤로·앞으로는 화면의 것이다.
    REQUIRE(message_of(click(controller, luil::pointer_button::back, 10.0f, 10.0f, 11.0f, 10.0f)) == 1);
    REQUIRE(message_of(click(controller, luil::pointer_button::forward, 10.0f, 10.0f, 10.0f, 10.0f)) == 2);
    // 화면의 빈 자리와 액션 없는 글 위도 같다.
    REQUIRE(message_of(click(controller, luil::pointer_button::back, 150.0f, 150.0f, 150.0f, 150.0f)) == 1);
    REQUIRE(message_of(click(controller, luil::pointer_button::back, 10.0f, 70.0f, 10.0f, 70.0f)) == 1);
    // 왼쪽 클릭은 그대로 단추의 것이다.
    REQUIRE(message_of(click(controller, luil::pointer_button::left, 10.0f, 10.0f, 10.0f, 10.0f)) == 7);

    // 자기 뒤로를 가진 단추가 먼저다.
    luil::interaction_controller nearest {};
    nearest.set_tree(make_tree(true));
    REQUIRE(message_of(click(nearest, luil::pointer_button::back, 10.0f, 10.0f, 10.0f, 10.0f)) == 9);
    REQUIRE(message_of(click(nearest, luil::pointer_button::forward, 10.0f, 10.0f, 10.0f, 10.0f)) == 2);
}

TEST_CASE("Back and forward clicks follow the middle click rules", "[ui][pointer][back-forward]")
{
    luil::interaction_controller controller {};
    controller.set_tree(make_tree(true));
    // 다른 element 위에서 떼면 클릭이 아니다 (단추 → 화면).
    REQUIRE(click(controller, luil::pointer_button::back, 10.0f, 10.0f, 150.0f, 150.0f).empty());
    // 끌기 문턱을 넘어 움직이면 취소된다 — 같은 element 위로 돌아와 떼도 클릭이 아니다.
    static_cast<void>(controller.process(luil::pointer_pressed_event { .x = 150.0f, .y = 150.0f, .button = luil::pointer_button::back, .time = at(100000) }));
    static_cast<void>(controller.process(luil::pointer_moved_event { .x = 190.0f, .y = 190.0f, .time = at(100010) }));
    REQUIRE(controller.process(luil::pointer_released_event { .x = 150.0f, .y = 150.0f, .button = luil::pointer_button::back, .time = at(100020) }).empty());

    // 다른 단추의 뗌은 누름을 끝내지 않는다.
    static_cast<void>(controller.process(luil::pointer_pressed_event { .x = 150.0f, .y = 150.0f, .button = luil::pointer_button::back, .time = at(200000) }));
    REQUIRE(controller.process(luil::pointer_released_event { .x = 150.0f, .y = 150.0f, .button = luil::pointer_button::forward, .time = at(200010) }).empty());
    REQUIRE(message_of(controller.process(luil::pointer_released_event { .x = 150.0f, .y = 150.0f, .button = luil::pointer_button::back, .time = at(200020) })) == 1);
}

TEST_CASE("Back and forward presses leave selection, focus and a left press alone", "[ui][pointer][back-forward]")
{
    // 아무도 뒤로를 갖지 않으면 아무 일도 없다.
    auto lone { make_label(u8"lone", { 0.0f, 0.0f, 100.0f, 100.0f }) };
    lone->set_action(luil::ui_trigger::left_click, message_action(7));
    luil::interaction_controller plain {};
    plain.set_tree(std::make_shared<luil::ui_tree>(std::move(lone)));
    REQUIRE(click(plain, luil::pointer_button::back, 10.0f, 10.0f, 10.0f, 10.0f).empty());
    REQUIRE(plain.snapshot().focused == luil::ui_element_id {});

    luil::interaction_controller controller {};
    controller.set_tree(make_tree());
    static_cast<void>(controller.process(luil::pointer_pressed_event { .x = 10.0f, .y = 10.0f, .button = luil::pointer_button::left, .time = at(300000) }));
    const auto pressed { controller.snapshot().pressed };
    REQUIRE(pressed != luil::ui_element_id {});
    // 왼쪽 누름 중의 뒤로 누름·뗌은 그 누름을 바꾸지 않는다.
    static_cast<void>(controller.process(luil::pointer_pressed_event { .x = 10.0f, .y = 10.0f, .button = luil::pointer_button::back, .time = at(300010) }));
    REQUIRE(controller.snapshot().pressed == pressed);
    REQUIRE(message_of(controller.process(luil::pointer_released_event { .x = 10.0f, .y = 10.0f, .button = luil::pointer_button::back, .time = at(300020) })) == 1);
    REQUIRE(controller.snapshot().pressed == pressed);
    REQUIRE(message_of(controller.process(luil::pointer_released_event { .x = 10.0f, .y = 10.0f, .button = luil::pointer_button::left, .time = at(300030) })) == 7);

    // 터치에는 뒤로 단추가 없다.
    luil::pointer_pressed_event touch_press { .x = 150.0f, .y = 150.0f, .button = luil::pointer_button::back, .time = at(400000) };
    touch_press.device = luil::pointer_device::touch;
    static_cast<void>(controller.process(touch_press));
    luil::pointer_released_event touch_release { .x = 150.0f, .y = 150.0f, .button = luil::pointer_button::back, .time = at(400010) };
    touch_release.device = luil::pointer_device::touch;
    REQUIRE(controller.process(touch_release).empty());
}

TEST_CASE("Back and forward cannot navigate the page behind a modal", "[ui][pointer][back-forward][modal]")
{
    auto root { std::make_unique<page>() };
    root->set_bounds({ 0.0f, 0.0f, 200.0f, 200.0f });
    root->set_action(luil::ui_trigger::back_click, message_action(1));
    root->set_action(luil::ui_trigger::forward_click, message_action(2));
    auto modal { std::make_unique<luil::modal_host_element>(luil::modal_host_config { .owner = u8"dialog" }) };
    modal->arrange({ { 0.0f, 0.0f, 200.0f, 200.0f }, 1.0f });
    root->add(std::move(modal));
    const auto tree { std::make_shared<const luil::ui_tree>(std::move(root)) };
    REQUIRE_FALSE(tree->within_focus_trap(tree->root()->id()));
    REQUIRE(tree->hit_test(10.0f, 10.0f) != nullptr);
    REQUIRE(tree->hit_test(10.0f, 10.0f)->id().kind == luil::ui_element_kind::modal_scrim);
    luil::interaction_controller controller {};
    controller.set_tree(tree);
    for (const auto button : { luil::pointer_button::back, luil::pointer_button::forward })
    {
        CHECK(click(controller, button, 10.0f, 10.0f, 10.0f, 10.0f).empty());
        controller.set_tree(make_tree());
        static_cast<void>(controller.process(luil::pointer_pressed_event { 10.0f, 10.0f, button, at(10) }));
        controller.set_tree(tree);
        controller.set_tree(make_tree());
        CHECK(controller.process(luil::pointer_released_event { 10.0f, 10.0f, button, at(30) }).empty());
        controller.set_tree(tree);
    }
}

TEST_CASE("Only the innermost modal receives navigation buttons", "[ui][pointer][back-forward][modal]")
{
    auto outer { std::make_unique<luil::modal_host_element>(luil::modal_host_config { .owner = u8"outer" }) };
    outer->set_action(luil::ui_trigger::back_click, message_action(1));
    outer->set_action(luil::ui_trigger::forward_click, message_action(2));
    auto inner { std::make_unique<luil::modal_host_element>(luil::modal_host_config { .owner = u8"inner" }) };
    inner->set_action(luil::ui_trigger::forward_click, message_action(3));
    outer->set_content(std::move(inner));
    outer->arrange({ { 0.0f, 0.0f, 500.0f, 400.0f }, 1.0f });
    luil::interaction_controller controller {};
    controller.set_tree(std::make_shared<const luil::ui_tree>(std::move(outer)));
    CHECK(click(controller, luil::pointer_button::back, 250.0f, 200.0f, 250.0f, 200.0f).empty());
    CHECK(message_of(click(controller, luil::pointer_button::forward, 250.0f, 200.0f, 250.0f, 200.0f)) == 3);
    CHECK(click(controller, luil::pointer_button::back, 5.0f, 5.0f, 5.0f, 5.0f).empty());
}

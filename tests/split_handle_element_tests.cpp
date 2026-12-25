#include "luil/ui/modal_host_element.h"
#include "luil/ui/split_handle_element.h"

#include "luil/ui/app_message.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_interaction.h"
#include "luil/ui/ui_tree.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <limits>
#include <memory>
#include <optional>
#include <variant>
#include <vector>

namespace {
    constexpr luil::ui_element_kind kind_handle { luil::application_element_kind(0) };

    // 길이 변화 메시지의 앱 쪽 정의다.
    struct length_intent
    {
        float delta { 0.0f };
    };

    [[nodiscard]] luil::split_resize_message_factory make_resize_factory()
    {
        return [](const float delta) { return luil::input_action { luil::app_message { length_intent { delta } } }; };
    }

    // 길이 바꾸기가 끝났다는 메시지의 앱 쪽 정의다.
    struct finish_intent
    {
    };

    [[nodiscard]] luil::split_finish_message_factory make_finish_factory()
    {
        return []() { return luil::input_action { luil::app_message { finish_intent {} } }; };
    }

    [[nodiscard]] std::size_t count_finish(const std::vector<luil::input_action>& actions)
    {
        std::size_t count { 0 };
        for (const luil::input_action& action : actions)
            if (const auto* const message { std::get_if<luil::app_message>(&action) }; message != nullptr && message->get<finish_intent>() != nullptr)
                ++count;
        return count;
    }

    // 배치는 담는 쪽의 몫이라 아무 자리나 준다 — 손잡이는 그것을 그대로 쓴다.
    [[nodiscard]] std::unique_ptr<luil::split_handle_element> make_handle(const luil::split_axis axis, const luil::split_grows grows, const float scale)
    {
        luil::split_handle_config config {};
        config.axis = axis;
        config.grows = grows;
        config.resize = make_resize_factory();
        auto handle { std::make_unique<luil::split_handle_element>(luil::ui_element_id { kind_handle }, config) };
        handle->arrange({ { 100.0f, 50.0f, 8.0f, 600.0f }, scale });
        return handle;
    }

    [[nodiscard]] std::vector<luil::input_action> drag(const luil::split_handle_element& handle, const float from_x, const float from_y, const float to_x, const float to_y)
    {
        const luil::ui_action_context from { handle.id(), from_x, from_y };
        const luil::ui_action_context to { handle.id(), to_x, to_y };
        return handle.pointer_drag()->on_move(from, to);
    }

    void require_delta(const std::vector<luil::input_action>& actions, const float expected)
    {
        REQUIRE(actions.size() == 1);
        const auto* const message { std::get_if<luil::app_message>(&actions[0]) };
        REQUIRE(message != nullptr);
        const auto* const intent { message->get<length_intent>() };
        REQUIRE(intent != nullptr);
        REQUIRE(intent->delta == expected);
    }

    constexpr luil::ui_element_kind kind_pane { luil::application_element_kind(1) };

    // 눌러지는 판이다. 손잡이가 떠난 자리를 덮는 것이 무엇인지가 이 test의 쟁점이다.
    class pane final : public luil::ui_element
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

    // 앞 판(길이 `width`)·손잡이(두께 8)·뒤 판이 가로로 선 화면이다.
    // 손잡이는 앞 판의 끝에 서므로 길이가 바뀌면 손잡이도 옮겨 간다.
    [[nodiscard]] std::shared_ptr<const luil::ui_tree> make_split_tree(const float width, const bool with_finish = false)
    {
        auto root { std::make_unique<pane>(luil::ui_element_id { luil::ui_element_kind::root }) };
        root->arrange({ { 0.0f, 0.0f, 800.0f, 600.0f }, 1.0f });

        auto front { std::make_unique<pane>(luil::ui_element_id { kind_pane, u8"front" }) };
        front->arrange({ { 0.0f, 0.0f, width, 600.0f }, 1.0f });
        front->set_action(luil::ui_trigger::left_click, [](const luil::ui_action_context&) { return std::vector<luil::input_action> {}; });
        root->add(std::move(front));

        luil::split_handle_config config {};
        config.resize = make_resize_factory();
        if (with_finish)
            config.finish = make_finish_factory();
        auto handle { std::make_unique<luil::split_handle_element>(luil::ui_element_id { kind_handle }, config) };
        handle->arrange({ { width, 0.0f, 8.0f, 600.0f }, 1.0f });
        root->add(std::move(handle));

        auto back { std::make_unique<pane>(luil::ui_element_id { kind_pane, u8"back" }) };
        back->arrange({ { width + 8.0f, 0.0f, 800.0f - width - 8.0f, 600.0f }, 1.0f });
        back->set_action(luil::ui_trigger::left_click, [](const luil::ui_action_context&) { return std::vector<luil::input_action> {}; });
        root->add(std::move(back));
        return std::make_shared<const luil::ui_tree>(std::move(root));
    }

    [[nodiscard]] std::chrono::steady_clock::time_point at(const int milliseconds)
    {
        return std::chrono::steady_clock::time_point {} + std::chrono::milliseconds { milliseconds };
    }

    // 액션 중 길이 변화의 합이다. 없으면 0이다.
    [[nodiscard]] float total_delta(const std::vector<luil::input_action>& actions)
    {
        float total { 0.0f };
        for (const luil::input_action& action : actions)
            if (const auto* const message { std::get_if<luil::app_message>(&action) }; message != nullptr)
                if (const auto* const intent { message->get<length_intent>() }; intent != nullptr)
                    total += intent->delta;
        return total;
    }
}

TEST_CASE("A split handle keeps dragging after the pane it resizes moves it away from the press", "[ui][split][interaction]")
{
    // 앱이 길이를 받아 tree를 다시 지으면 손잡이가 경계를 따라 옮겨 간다. 누른 자리는 곧 앞 판이 덮는다.
    // 누른 자리를 덮은 것으로 끌기를 끊으면 첫 이동 하나만 듣고 끝난다.
    float width { 100.0f };
    luil::interaction_controller controller {};
    controller.set_tree(make_split_tree(width));

    static_cast<void>(controller.process(luil::pointer_pressed_event { 104.0f, 300.0f, luil::pointer_button::left, at(0) }));

    const float first { total_delta(controller.process(luil::pointer_moved_event { 124.0f, 300.0f, at(16) })) };
    REQUIRE(first == 20.0f);
    width += first;
    controller.set_tree(make_split_tree(width));

    const float second { total_delta(controller.process(luil::pointer_moved_event { 144.0f, 300.0f, at(32) })) };
    REQUIRE(second == 20.0f);
    width += second;
    controller.set_tree(make_split_tree(width));

    // 되돌아와도 같은 손잡이가 듣는다.
    const float back { total_delta(controller.process(luil::pointer_moved_event { 134.0f, 300.0f, at(48) })) };
    REQUIRE(back == -10.0f);

    static_cast<void>(controller.process(luil::pointer_released_event { 134.0f, 300.0f, luil::pointer_button::left, at(64) }));
}

TEST_CASE("A split handle announces the end of a drag once when the pointer lets go", "[ui][split][interaction]")
{
    // 끄는 동안은 변화량만 온다. 끝난 길이를 저장할 때를 앱이 타이머로 짐작하지 않게, 뗄 때 한 번 알린다.
    float width { 100.0f };
    luil::interaction_controller controller {};
    controller.set_tree(make_split_tree(width, true));

    REQUIRE(count_finish(controller.process(luil::pointer_pressed_event { 104.0f, 300.0f, luil::pointer_button::left, at(0) })) == 0u);
    const std::vector<luil::input_action> moved { controller.process(luil::pointer_moved_event { 124.0f, 300.0f, at(16) }) };
    REQUIRE(count_finish(moved) == 0u);
    width += total_delta(moved);
    controller.set_tree(make_split_tree(width, true));
    REQUIRE(count_finish(controller.process(luil::pointer_moved_event { 140.0f, 300.0f, at(32) })) == 0u);

    REQUIRE(count_finish(controller.process(luil::pointer_released_event { 140.0f, 300.0f, luil::pointer_button::left, at(48) })) == 1u);
    // 뗀 뒤의 이동은 끌기가 아니다.
    REQUIRE(count_finish(controller.process(luil::pointer_moved_event { 160.0f, 300.0f, at(64) })) == 0u);
}

TEST_CASE("A split handle without a finish factory stays silent at the end", "[ui][split]")
{
    // 없는 것은 두지 않는다: 알릴 곳이 없으면 끝도 듣지 않는다.
    const auto handle { make_handle(luil::split_axis::horizontal, luil::split_grows::toward_end, 1.0f) };
    REQUIRE(handle->pointer_drag()->on_release == nullptr);
    const std::optional<std::vector<luil::input_action>> stepped { handle->key_step()->on_step(luil::value_step::increase) };
    REQUIRE(stepped.has_value());
    REQUIRE(count_finish(*stepped) == 0u);
}

TEST_CASE("A split handle key step is a whole resize that ends at once", "[ui][split][focus]")
{
    // 키 한 번이 곧 한 번의 바꾸기다 — 변화량 바로 뒤에 끝이 온다.
    luil::split_handle_config config {};
    config.resize = make_resize_factory();
    config.finish = make_finish_factory();
    const luil::split_handle_element handle { luil::ui_element_id { kind_handle }, config };
    const std::optional<std::vector<luil::input_action>> stepped { handle.key_step()->on_step(luil::value_step::increase_page) };
    REQUIRE(stepped.has_value());
    REQUIRE(stepped->size() == 2u);
    REQUIRE(total_delta(*stepped) == luil::split_handle_key_page_step);
    REQUIRE(count_finish(*stepped) == 1u);
    REQUIRE(std::get<luil::app_message>((*stepped)[1]).get<finish_intent>() != nullptr);

    // Home·End는 여전히 내 것이 아니다 — 끝도 내지 않는다.
    REQUIRE(handle.key_step()->on_step(luil::value_step::minimum).has_value() == false);
}

TEST_CASE("A split handle reports and takes a length only when the app gives a range", "[ui][split][accessibility]")
{
    struct set_length_intent
    {
        float value { 0.0f };
    };
    const auto access_set = [](const luil::split_handle_element& handle, const float value) {
        return handle.access_actions({ .command = luil::access_command::set_value, .value = value });
    };
    const auto length_of = [](const luil::input_action& action) {
        const auto* const message { std::get_if<luil::app_message>(&action) };
        REQUIRE(message != nullptr);
        const auto* const intent { message->get<set_length_intent>() };
        REQUIRE(intent != nullptr);
        return intent->value;
    };

    luil::split_handle_config config {};
    config.resize = make_resize_factory();
    config.finish = make_finish_factory();
    // 주지 않으면 값도 값 정하기도 없다.
    const luil::split_handle_element silent { luil::ui_element_id { kind_handle }, config };
    REQUIRE(silent.accessibility().range.has_value() == false);
    REQUIRE(access_set(silent, 100.0f).has_value() == false);

    config.grows = luil::split_grows::toward_start;
    config.key_step = 4.0f;
    config.range = luil::split_handle_range { .value = 200.0f, .minimum = 120.0f, .maximum = 320.0f };
    // 메시지가 없으면 읽기만 한다.
    const luil::split_handle_element readonly { luil::ui_element_id { kind_handle }, config };
    const std::optional<luil::access_range> read { readonly.accessibility().range };
    REQUIRE(read.has_value());
    REQUIRE(read->value == 200.0f);
    REQUIRE(read->minimum == 120.0f);
    REQUIRE(read->maximum == 320.0f);
    REQUIRE(read->step == 4.0f);
    REQUIRE(read->page == luil::split_handle_key_page_step);
    REQUIRE(access_set(readonly, 210.0f).has_value() == false);

    config.range->change_to = [](const float value) { return luil::input_action { luil::app_message { set_length_intent { value } } }; };
    const luil::split_handle_element handle { luil::ui_element_id { kind_handle }, config };
    // 값은 자라는 쪽과 상관없이 판의 길이 그대로이고, 바로 뒤에 끝이 온다.
    const auto set { access_set(handle, 250.0f) };
    REQUIRE(set.has_value());
    REQUIRE(set->size() == 2u);
    REQUIRE(length_of((*set)[0]) == 250.0f);
    REQUIRE(count_finish(*set) == 1u);
    // 범위 밖은 끝으로 다듬고, 지금 길이를 다시 정하면 할 일이 없다.
    REQUIRE(length_of(access_set(handle, 1000.0f)->front()) == 320.0f);
    REQUIRE(length_of(access_set(handle, 0.0f)->front()) == 120.0f);
    REQUIRE(access_set(handle, 200.0f)->empty());
    REQUIRE(access_set(handle, std::numeric_limits<float>::quiet_NaN()).has_value() == false);

    // 지금 길이가 범위 밖이면 알리는 범위를 지금 길이까지 넓힌다.
    config.range->value = 400.0f;
    const luil::split_handle_element over { luil::ui_element_id { kind_handle }, config };
    REQUIRE(over.accessibility().range->maximum == 400.0f);
    REQUIRE(access_set(over, 400.0f)->empty());

    // 어긋난 범위는 없는 것이다.
    config.range->maximum = 100.0f;
    const luil::split_handle_element inverted { luil::ui_element_id { kind_handle }, config };
    REQUIRE(inverted.accessibility().range.has_value() == false);
    config.range->maximum = std::numeric_limits<float>::infinity();
    const luil::split_handle_element unbounded { luil::ui_element_id { kind_handle }, config };
    REQUIRE(unbounded.accessibility().range.has_value() == false);

    // 끌 수 없는 손잡이는 값 정하기도 받지 않는다.
    config.range->maximum = 500.0f;
    config.resize = nullptr;
    const luil::split_handle_element fixed { luil::ui_element_id { kind_handle }, config };
    REQUIRE(fixed.accessibility().range.has_value());
    REQUIRE(access_set(fixed, 250.0f).has_value() == false);
}

TEST_CASE("A container can give a split handle its range after building it", "[ui][split][accessibility]")
{
    luil::split_handle_config config {};
    config.resize = make_resize_factory();
    luil::split_handle_element handle { luil::ui_element_id { kind_handle }, config };
    REQUIRE_FALSE(handle.accessibility().range.has_value());

    luil::split_handle_range range { .value = 200.0f, .minimum = 120.0f, .maximum = 320.0f };
    range.change_to = make_resize_factory();
    handle.set_range(range);
    const std::optional<luil::access_range> read { handle.accessibility().range };
    REQUIRE(read.has_value());
    CHECK(read->value == 200.0f);
    CHECK(read->minimum == 120.0f);
    CHECK(read->maximum == 320.0f);
    const auto set { handle.access_actions({ .command = luil::access_command::set_value, .value = 250.0f }) };
    REQUIRE(set.has_value());
    CHECK(set->size() == 1u);

    handle.set_range(std::nullopt);
    CHECK_FALSE(handle.accessibility().range.has_value());
    CHECK_FALSE(handle.access_actions({ .command = luil::access_command::set_value, .value = 250.0f }).has_value());
    // 끌기와 키는 그대로 남는다.
    CHECK(handle.pointer_drag() != nullptr);
    CHECK(handle.key_step() != nullptr);
}

TEST_CASE("A split handle without a resize factory ignores its finish factory", "[ui][split]")
{
    luil::split_handle_config config {};
    config.finish = make_finish_factory();
    const luil::split_handle_element handle { luil::ui_element_id { kind_handle }, config };
    REQUIRE(handle.pointer_drag() == nullptr);
    REQUIRE(handle.key_step() == nullptr);
}

TEST_CASE("A split handle turns a drag into logical length deltas", "[ui][split]")
{
    // 물리 이동을 배율로 나눈 값이 메시지에 실린다.
    // 배율 1에서는 나누기가 있으나 없으나 같은 값이라 여기서만 보면 놓친다.
    const auto plain { make_handle(luil::split_axis::horizontal, luil::split_grows::toward_end, 1.0f) };
    require_delta(drag(*plain, 480.0f, 300.0f, 490.0f, 300.0f), 10.0f);

    const auto scaled { make_handle(luil::split_axis::horizontal, luil::split_grows::toward_end, 1.25f) };
    require_delta(drag(*scaled, 480.0f, 300.0f, 490.0f, 300.0f), 8.0f);

    const auto doubled { make_handle(luil::split_axis::horizontal, luil::split_grows::toward_end, 2.0f) };
    require_delta(drag(*doubled, 480.0f, 300.0f, 490.0f, 300.0f), 5.0f);
}

TEST_CASE("A split handle that grows toward the start flips the sign", "[ui][split]")
{
    // 임자가 뒤 판이면 앞쪽으로 끌어야 넓어진다.
    // 부호를 element가 맞추므로 앱은 어느 쪽 판인지와 무관하게 "+ = 넓어짐"만 안다.
    const auto handle { make_handle(luil::split_axis::horizontal, luil::split_grows::toward_start, 2.0f) };
    require_delta(drag(*handle, 490.0f, 300.0f, 480.0f, 300.0f), 5.0f);
    require_delta(drag(*handle, 480.0f, 300.0f, 490.0f, 300.0f), -5.0f);
}

TEST_CASE("A vertical split handle reads the drag on its own axis", "[ui][split]")
{
    const auto handle { make_handle(luil::split_axis::vertical, luil::split_grows::toward_end, 2.0f) };
    require_delta(drag(*handle, 480.0f, 300.0f, 480.0f, 310.0f), 5.0f);

    // 가로 이동은 세로 손잡이가 볼 값이 아니다.
    REQUIRE(drag(*handle, 480.0f, 300.0f, 600.0f, 300.0f).empty());
}

TEST_CASE("A split handle stays quiet when the drag does not move it", "[ui][split]")
{
    // 끌기 중에는 메시지가 frame마다 오므로 0을 걸러내지 않으면 아무 일도 하지
    // 않는 메시지가 쏟아진다. 화면은 멀쩡해서 눈으로는 보이지 않는다.
    const auto handle { make_handle(luil::split_axis::horizontal, luil::split_grows::toward_end, 1.0f) };
    REQUIRE(drag(*handle, 480.0f, 300.0f, 480.0f, 300.0f).empty());
}

TEST_CASE("A split handle without a resize factory is not a drag target", "[ui][split]")
{
    // 없는 것은 두지 않는다: 끌 수 없으면 커서도 걸지 않으므로 hit의 임자도 아니다.
    const luil::split_handle_element handle { luil::ui_element_id { kind_handle }, luil::split_handle_config {} };
    REQUIRE(handle.pointer_drag() == nullptr);
    REQUIRE(handle.cursor() == luil::ui_cursor::inherit);
    REQUIRE(handle.interactive() == false);
    REQUIRE(handle.key_step() == nullptr);
    REQUIRE(handle.tab_stop() == false);
}

TEST_CASE("A split handle steps along its own axis and keeps the drag sign", "[ui][split][focus]")
{
    // 커서를 고르는 그 값이 화살표의 축도 고른다.
    const auto horizontal { make_handle(luil::split_axis::horizontal, luil::split_grows::toward_end, 1.0f) };
    REQUIRE(horizontal->key_step() != nullptr);
    REQUIRE(horizontal->key_step()->axis == luil::focus_axis::horizontal);

    const auto vertical { make_handle(luil::split_axis::vertical, luil::split_grows::toward_end, 1.0f) };
    REQUIRE(vertical->key_step()->axis == luil::focus_axis::vertical);

    const auto stepped = [](const luil::split_handle_element& handle, const luil::value_step step) {
        const std::optional<std::vector<luil::input_action>> actions { handle.key_step()->on_step(step) };
        REQUIRE(actions.has_value());
        return *actions;
    };

    require_delta(stepped(*horizontal, luil::value_step::increase), luil::split_handle_key_step);
    require_delta(stepped(*horizontal, luil::value_step::decrease), -luil::split_handle_key_step);
    require_delta(stepped(*horizontal, luil::value_step::increase_page), luil::split_handle_key_page_step);

    // 부호는 끌기와 같은 규약이다 — 앱은 언제나 "+ = 그 판이 넓어진다"만 안다.
    const auto reversed { make_handle(luil::split_axis::horizontal, luil::split_grows::toward_start, 1.0f) };
    require_delta(stepped(*reversed, luil::value_step::increase), -luil::split_handle_key_step);
}

TEST_CASE("A split handle does not answer Home and End", "[ui][split][focus]")
{
    // 손잡이는 길이를 담지 않아 "끝"이 어디인지 모른다.
    // 답할 값이 없으므로 그 키는 내 것이 아니고 그대로 앱으로 흐른다
    // (빈 목록으로 삼키는 것과 갈리는 자리다).
    const auto handle { make_handle(luil::split_axis::horizontal, luil::split_grows::toward_end, 1.0f) };
    REQUIRE(handle->key_step()->on_step(luil::value_step::minimum).has_value() == false);
    REQUIRE(handle->key_step()->on_step(luil::value_step::maximum).has_value() == false);
}

namespace {
    struct reset_intent
    {
    };

    [[nodiscard]] std::size_t count_reset(const std::vector<luil::input_action>& actions)
    {
        std::size_t count { 0 };
        for (const luil::input_action& action : actions)
            if (const auto* const message { std::get_if<luil::app_message>(&action) }; message != nullptr && message->get<reset_intent>() != nullptr)
                ++count;
        return count;
    }

    // 손잡이 하나만 선 화면이다 (x 100..108).
    [[nodiscard]] std::shared_ptr<const luil::ui_tree> make_reset_tree(const bool with_reset)
    {
        auto root { std::make_unique<pane>(luil::ui_element_id { luil::ui_element_kind::root }) };
        root->arrange({ { 0.0f, 0.0f, 800.0f, 600.0f }, 1.0f });
        luil::split_handle_config config {};
        config.resize = make_resize_factory();
        config.finish = make_finish_factory();
        if (with_reset)
            config.reset = []() { return luil::input_action { luil::app_message { reset_intent {} } }; };
        auto handle { std::make_unique<luil::split_handle_element>(luil::ui_element_id { kind_handle }, config) };
        handle->arrange({ { 100.0f, 0.0f, 8.0f, 600.0f }, 1.0f });
        root->add(std::move(handle));
        return std::make_shared<const luil::ui_tree>(std::move(root));
    }

    // 누르고(움직임 `wander`만큼 갔다 돌아와) 뗀 액션이다.
    [[nodiscard]] std::vector<luil::input_action> click_handle(luil::interaction_controller& controller, const float x, const int time, const float wander = 0.0f)
    {
        static_cast<void>(controller.process(luil::pointer_pressed_event { x, 300.0f, luil::pointer_button::left, at(time) }));
        if (wander != 0.0f)
        {
            static_cast<void>(controller.process(luil::pointer_moved_event { x + wander, 300.0f, at(time + 5) }));
            static_cast<void>(controller.process(luil::pointer_moved_event { x, 300.0f, at(time + 10) }));
        }
        return controller.process(luil::pointer_released_event { x, 300.0f, luil::pointer_button::left, at(time + 20) });
    }
}

TEST_CASE("Two still presses on a split handle reset it after each release still finishes", "[ui][split][interaction][split-reset]")
{
    luil::interaction_config config {};
    config.double_click_time = std::chrono::milliseconds { 500 };
    config.double_click_distance = 4.0f;
    {
        luil::interaction_controller controller { nullptr, config };
        controller.set_tree(make_reset_tree(true));
        const std::vector<luil::input_action> first { click_handle(controller, 104.0f, 0) };
        REQUIRE(count_finish(first) == 1u);
        REQUIRE(count_reset(first) == 0u);
        const std::vector<luil::input_action> second { click_handle(controller, 105.0f, 200) };
        REQUIRE(count_finish(second) == 1u);
        REQUIRE(count_reset(second) == 1u);
        // 끝 알림이 먼저, 되돌리기가 그 뒤다.
        REQUIRE(std::get<luil::app_message>(second.back()).get<reset_intent>() != nullptr);
        // 셋째 누름은 새 짝의 첫째다.
        REQUIRE(count_reset(click_handle(controller, 105.0f, 400)) == 0u);
    }
    // 두 번 누르기 거리를 넘어 움직인 누름은 짝이 되지 않는다 (돌아와 떼도).
    {
        luil::interaction_controller controller { nullptr, config };
        controller.set_tree(make_reset_tree(true));
        static_cast<void>(click_handle(controller, 104.0f, 0, 5.0f));
        REQUIRE(count_reset(click_handle(controller, 104.0f, 200)) == 0u);
        REQUIRE(count_reset(click_handle(controller, 104.0f, 400, 5.0f)) == 0u);
    }
    // 시간이 지나면 짝이 아니다.
    {
        luil::interaction_controller controller { nullptr, config };
        controller.set_tree(make_reset_tree(true));
        static_cast<void>(click_handle(controller, 104.0f, 0));
        REQUIRE(count_reset(click_handle(controller, 104.0f, 900)) == 0u);
    }
    // 비우면 지금과 같다 — 두 번 눌러도 끝 알림뿐이다.
    {
        luil::interaction_controller controller { nullptr, config };
        controller.set_tree(make_reset_tree(false));
        static_cast<void>(click_handle(controller, 104.0f, 0));
        const std::vector<luil::input_action> second { click_handle(controller, 104.0f, 200) };
        REQUIRE(count_finish(second) == 1u);
        REQUIRE(count_reset(second) == 0u);
    }
}

TEST_CASE("Enter and Space on a focused split handle reset it", "[ui][split][focus][split-reset]")
{
    const std::shared_ptr<const luil::ui_tree> tree { make_reset_tree(true) };
    luil::interaction_controller controller {};
    controller.set_tree(tree);
    static_cast<void>(controller.process(luil::key_pressed_event { luil::key_code::tab, false, false, false, false, at(0) }));
    REQUIRE(controller.snapshot().focused == luil::ui_element_id { kind_handle });
    REQUIRE(count_reset(controller.process(luil::key_pressed_event { luil::key_code::enter, false, false, false, false, at(10) })) == 1u);

    // Space도 같은 실행 키다. 앞의 Enter에 기대지 않도록 새 컨트롤러로 본다.
    luil::interaction_controller spaced {};
    spaced.set_tree(tree);
    static_cast<void>(spaced.process(luil::key_pressed_event { luil::key_code::tab, false, false, false, false, at(0) }));
    REQUIRE(spaced.snapshot().focused == luil::ui_element_id { kind_handle });
    REQUIRE(count_reset(spaced.process(luil::key_pressed_event { luil::key_code::space, false, false, false, false, at(10) })) == 1u);
    // 수정자와 함께면 앱 단축키라 되돌리지 않는다 (Ctrl+Space).
    REQUIRE(count_reset(spaced.process(luil::key_pressed_event { luil::key_code::space, true, false, false, false, at(20) })) == 0u);

    // 비운 손잡이는 Enter·Space에 할 일이 없다.
    const std::shared_ptr<const luil::ui_tree> plain { make_reset_tree(false) };
    REQUIRE(plain->find(luil::ui_element_id { kind_handle })->action(luil::ui_trigger::left_click) == nullptr);
    REQUIRE(plain->find(luil::ui_element_id { kind_handle })->action(luil::ui_trigger::double_click) == nullptr);
}

TEST_CASE("A split handle takes its key and page steps from the config", "[ui][split][focus]")
{
    luil::split_handle_config config {};
    config.resize = make_resize_factory();
    config.key_step = 2.0f;
    config.key_page_step = 20.0f;
    const luil::split_handle_element handle { luil::ui_element_id { kind_handle }, config };
    require_delta(*handle.key_step()->on_step(luil::value_step::increase), 2.0f);
    require_delta(*handle.key_step()->on_step(luil::value_step::decrease_page), -20.0f);

    // 0 이하·무한은 기본 상수다.
    config.key_step = -1.0f;
    config.key_page_step = std::numeric_limits<float>::infinity();
    const luil::split_handle_element fallback { luil::ui_element_id { kind_handle }, config };
    require_delta(*fallback.key_step()->on_step(luil::value_step::increase), luil::split_handle_key_step);
    require_delta(*fallback.key_step()->on_step(luil::value_step::increase_page), luil::split_handle_key_page_step);
}

TEST_CASE("A modal appearing during the second press prevents split reset", "[ui][split][interaction][split-reset][modal]")
{
    luil::interaction_config config {};
    config.double_click_time = std::chrono::milliseconds { 500 };
    luil::interaction_controller controller { nullptr, config };
    controller.set_tree(make_reset_tree(true));
    static_cast<void>(click_handle(controller, 104.0f, 0));
    static_cast<void>(controller.process(luil::pointer_pressed_event { 104.0f, 300.0f, luil::pointer_button::left, at(100) }));
    auto root { std::make_unique<pane>(luil::ui_element_id { luil::ui_element_kind::root }) };
    root->arrange({ { 0.0f, 0.0f, 800.0f, 600.0f }, 1.0f });
    luil::split_handle_config split {};
    split.resize = make_resize_factory();
    split.finish = make_finish_factory();
    split.reset = []()
    {
        return luil::input_action { luil::app_message { reset_intent {} } };
    };
    auto handle { std::make_unique<luil::split_handle_element>(luil::ui_element_id { kind_handle }, split) };
    handle->arrange({ { 100.0f, 0.0f, 8.0f, 600.0f }, 1.0f });
    root->add(std::move(handle));
    auto modal { std::make_unique<luil::modal_host_element>(luil::modal_host_config { .owner = u8"modal" }) };
    modal->arrange({ { 0.0f, 0.0f, 800.0f, 600.0f }, 1.0f });
    root->add(std::move(modal));
    const auto tree { std::make_shared<const luil::ui_tree>(std::move(root)) };
    REQUIRE_FALSE(tree->within_focus_trap({ kind_handle }));
    controller.set_tree(tree);
    const auto actions { controller.process(luil::pointer_released_event { 104.0f, 300.0f, luil::pointer_button::left, at(120) }) };
    CHECK(count_finish(actions) == 0u);
    CHECK(count_reset(actions) == 0u);
    controller.set_tree(make_reset_tree(true));
    CHECK(count_reset(click_handle(controller, 104.0f, 200)) == 0u);
    CHECK(count_reset(click_handle(controller, 104.0f, 300)) == 1u);
}

#include "android/android_input.h"

#include <catch2/catch_test_macros.hpp>

#include <android/input.h>
#include <android/keycodes.h>

#include <time.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <variant>
#include <vector>

namespace {
    constexpr luil::android::surface_mapping phone { 0.0f, 100.0f, 3.5f };

    [[nodiscard]] luil::android::motion_input motion(const std::int32_t action, const std::int64_t time_ns, std::vector<luil::android::motion_pointer> pointers)
    {
        luil::android::motion_input input {};
        input.source = AINPUT_SOURCE_TOUCHSCREEN;
        input.action = action;
        input.current = { time_ns, std::move(pointers) };
        return input;
    }

    [[nodiscard]] luil::android::motion_pointer finger(const std::int32_t id, const float x, const float y)
    {
        return { id, AMOTION_EVENT_TOOL_TYPE_FINGER, x, y };
    }

    [[nodiscard]] std::int32_t pointer_action(const std::int32_t action, const std::int32_t index)
    {
        return action | (index << AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT);
    }

    [[nodiscard]] luil::android::key_input key(const std::int32_t code, const std::int32_t meta = 0, const std::int32_t unicode = 0)
    {
        luil::android::key_input input {};
        input.action = AKEY_EVENT_ACTION_DOWN;
        input.key_code = code;
        input.meta_state = meta;
        input.unicode_char = unicode;
        input.time_ns = 5'000'000;
        return input;
    }

    template<typename event_type>
    [[nodiscard]] const event_type& as(const luil::raw_input_event& event)
    {
        REQUIRE(std::holds_alternative<event_type>(event));
        return std::get<event_type>(event);
    }
}

TEST_CASE("Android event times are on the steady clock", "[android][input]")
{
    // libc++의 steady_clock은 CLOCK_MONOTONIC이다. 그래서 이벤트 시각을 옮기기만 한다.
    timespec now {};
    REQUIRE(clock_gettime(CLOCK_MONOTONIC, &now) == 0);
    const std::int64_t monotonic { static_cast<std::int64_t>(now.tv_sec) * 1'000'000'000 + now.tv_nsec };
    const auto difference { std::chrono::steady_clock::now() - luil::android::event_time(monotonic) };
    REQUIRE(difference >= std::chrono::nanoseconds { 0 });
    REQUIRE(difference < std::chrono::milliseconds { 50 });
}

TEST_CASE("Android touches become presses in tree coordinates", "[android][input]")
{
    luil::android::input_translator translator {};
    auto events { translator.translate(motion(AMOTION_EVENT_ACTION_DOWN, 1'000'000, { finger(0, 110.0f, 300.0f) }), phone) };
    REQUIRE(events.size() == 1u);
    const auto& pressed { as<luil::pointer_pressed_event>(events[0]) };
    // 안전 영역의 원점만큼 뺀 자리이고, 배율은 밀도다.
    REQUIRE(pressed.x == 110.0f);
    REQUIRE(pressed.y == 200.0f);
    REQUIRE(pressed.device == luil::pointer_device::touch);
    REQUIRE(pressed.button == luil::pointer_button::left);
    REQUIRE(pressed.scale == 3.5f);
    REQUIRE(pressed.time == luil::android::event_time(1'000'000));

    events = translator.translate(motion(AMOTION_EVENT_ACTION_UP, 2'000'000, { finger(0, 112.0f, 302.0f) }), phone);
    REQUIRE(events.size() == 1u);
    REQUIRE(as<luil::pointer_released_event>(events[0]).y == 202.0f);
}

TEST_CASE("Only the indexed pointer goes down or up", "[android][input]")
{
    luil::android::input_translator translator {};
    static_cast<void>(translator.translate(motion(AMOTION_EVENT_ACTION_DOWN, 0, { finger(0, 10.0f, 110.0f) }), phone));
    auto events { translator.translate(motion(pointer_action(AMOTION_EVENT_ACTION_POINTER_DOWN, 1), 10, { finger(0, 12.0f, 110.0f), finger(5, 50.0f, 150.0f) }), phone) };
    REQUIRE(events.size() == 2u);
    REQUIRE(as<luil::pointer_moved_event>(events[0]).pointer_id == 0u);
    REQUIRE(as<luil::pointer_pressed_event>(events[1]).pointer_id == 5u);

    events = translator.translate(motion(pointer_action(AMOTION_EVENT_ACTION_POINTER_UP, 0), 20, { finger(0, 12.0f, 110.0f), finger(5, 52.0f, 150.0f) }), phone);
    REQUIRE(events.size() == 2u);
    REQUIRE(as<luil::pointer_released_event>(events[0]).pointer_id == 0u);
    REQUIRE(as<luil::pointer_moved_event>(events[1]).pointer_id == 5u);
}

TEST_CASE("Palm rejection cancels only the lifted contact", "[android][input]")
{
    luil::android::input_translator translator {};
    static_cast<void>(translator.translate(motion(AMOTION_EVENT_ACTION_DOWN, 0, { finger(0, 10.0f, 110.0f) }), phone));
    static_cast<void>(translator.translate(motion(pointer_action(AMOTION_EVENT_ACTION_POINTER_DOWN, 1), 10, { finger(0, 10.0f, 110.0f), finger(5, 50.0f, 150.0f) }), phone));
    auto canceled { motion(pointer_action(AMOTION_EVENT_ACTION_POINTER_UP, 1), 20, { finger(0, 10.0f, 110.0f), finger(5, 50.0f, 150.0f) }) };
    canceled.flags = 0x20; // MotionEvent.FLAG_CANCELED
    const auto events { translator.translate(canceled, phone) };
    REQUIRE(events.size() == 2u);
    REQUIRE(as<luil::pointer_moved_event>(events[0]).pointer_id == 0u);
    REQUIRE(as<luil::pointer_cancelled_event>(events[1]).pointer_id == 5u);
    REQUIRE(translator.cancel_all(luil::android::event_time(30)).size() == 1u);
}

TEST_CASE("A canceled mouse can press the same button again", "[android][input]")
{
    luil::android::input_translator translator {};
    const auto mouse = [](const std::int32_t action) { return motion(action, 0, { { 0, AMOTION_EVENT_TOOL_TYPE_MOUSE, 60.0f, 160.0f } }); };
    REQUIRE(translator.translate(mouse(AMOTION_EVENT_ACTION_DOWN), phone).size() == 1u);
    const auto canceled { translator.translate(mouse(AMOTION_EVENT_ACTION_CANCEL), phone) };
    REQUIRE(canceled.size() == 1u);
    REQUIRE(as<luil::pointer_cancelled_event>(canceled[0]).device == luil::pointer_device::mouse);
    REQUIRE(translator.translate(mouse(AMOTION_EVENT_ACTION_UP), phone).empty());
    const auto pressed { translator.translate(mouse(AMOTION_EVENT_ACTION_DOWN), phone) };
    REQUIRE(pressed.size() == 1u);
    REQUIRE(as<luil::pointer_pressed_event>(pressed[0]).button == luil::pointer_button::left);
}

TEST_CASE("Hardware dead keys compose or fall back to separate characters", "[android][input]")
{
    luil::android::input_translator translator {};
    translator.set_dead_key_combiner([](const char32_t accent, const char32_t character) {
        if (accent == U'´' && character == U'e')
            return U'é';
        if (accent == character)
            return accent;
        return char32_t {};
    });
    const auto dead { key(AKEYCODE_APOSTROPHE, 0, static_cast<std::int32_t>(0x80000000u | U'´')) };
    REQUIRE(translator.translate(dead).empty());
    const auto composed { translator.translate(key(AKEYCODE_E, 0, U'e')) };
    REQUIRE(composed.size() == 1u);
    REQUIRE(as<luil::character_typed_event>(composed[0]).character == U'é');
    REQUIRE(translator.translate(dead).empty());
    const auto separate { translator.translate(key(AKEYCODE_X, 0, U'x')) };
    REQUIRE(separate.size() == 2u);
    REQUIRE(as<luil::character_typed_event>(separate[0]).character == U'´');
    REQUIRE(as<luil::character_typed_event>(separate[1]).character == U'x');
    REQUIRE(translator.translate(dead).empty());
    static_cast<void>(translator.cancel_all(luil::android::event_time(10)));
    const auto unaccented { translator.translate(key(AKEYCODE_E, 0, U'e')) };
    REQUIRE(unaccented.size() == 1u);
    REQUIRE(as<luil::character_typed_event>(unaccented[0]).character == U'e');
}

TEST_CASE("Batched history arrives oldest first before the current sample", "[android][input]")
{
    luil::android::input_translator translator {};
    static_cast<void>(translator.translate(motion(AMOTION_EVENT_ACTION_DOWN, 0, { finger(0, 10.0f, 110.0f) }), phone));
    luil::android::motion_input input { motion(AMOTION_EVENT_ACTION_MOVE, 30, { finger(0, 40.0f, 110.0f) }) };
    input.history = { { 10, { finger(0, 20.0f, 110.0f) } }, { 20, { finger(0, 30.0f, 110.0f) } } };
    const auto events { translator.translate(input, phone) };
    REQUIRE(events.size() == 3u);
    REQUIRE(as<luil::pointer_moved_event>(events[0]).x == 20.0f);
    REQUIRE(as<luil::pointer_moved_event>(events[1]).x == 30.0f);
    REQUIRE(as<luil::pointer_moved_event>(events[2]).x == 40.0f);
    REQUIRE(as<luil::pointer_moved_event>(events[1]).time == luil::android::event_time(20));
    REQUIRE(as<luil::pointer_moved_event>(events[2]).in_contact);
}

TEST_CASE("A system cancel ends every contact without a release", "[android][input]")
{
    luil::android::input_translator translator {};
    static_cast<void>(translator.translate(motion(AMOTION_EVENT_ACTION_DOWN, 0, { finger(0, 10.0f, 110.0f) }), phone));
    const auto events { translator.translate(motion(AMOTION_EVENT_ACTION_CANCEL, 10, { finger(0, 10.0f, 110.0f) }), phone) };
    REQUIRE(events.size() == 1u);
    REQUIRE(as<luil::pointer_cancelled_event>(events[0]).device == luil::pointer_device::touch);
    // 끝난 접촉의 이동은 삼킨다.
    REQUIRE(translator.translate(motion(AMOTION_EVENT_ACTION_MOVE, 20, { finger(0, 30.0f, 110.0f) }), phone).empty());
}

TEST_CASE("A pen hovers, right clicks with the barrel and marks the eraser", "[android][input]")
{
    luil::android::input_translator translator {};
    luil::android::motion_input hover { motion(AMOTION_EVENT_ACTION_HOVER_MOVE, 0, { { 2, AMOTION_EVENT_TOOL_TYPE_STYLUS, 30.0f, 140.0f } }) };
    auto events { translator.translate(hover, phone) };
    REQUIRE(events.size() == 1u);
    REQUIRE(as<luil::pointer_moved_event>(events[0]).device == luil::pointer_device::pen);
    REQUIRE(as<luil::pointer_moved_event>(events[0]).in_contact == false);

    luil::android::motion_input down { motion(AMOTION_EVENT_ACTION_DOWN, 10, { { 2, AMOTION_EVENT_TOOL_TYPE_STYLUS, 30.0f, 140.0f } }) };
    down.button_state = AMOTION_EVENT_BUTTON_STYLUS_PRIMARY;
    events = translator.translate(down, phone);
    REQUIRE(events.size() == 1u);
    REQUIRE(as<luil::pointer_pressed_event>(events[0]).button == luil::pointer_button::right);
    events = translator.translate(motion(AMOTION_EVENT_ACTION_UP, 20, { { 2, AMOTION_EVENT_TOOL_TYPE_STYLUS, 30.0f, 140.0f } }), phone);
    REQUIRE(as<luil::pointer_released_event>(events[0]).button == luil::pointer_button::right);

    // 지우개 끝은 표식을 단 누름·뗌이다. 일반 컨트롤의 삼킴은 controller가 한다.
    events = translator.translate(motion(AMOTION_EVENT_ACTION_DOWN, 30, { { 2, AMOTION_EVENT_TOOL_TYPE_ERASER, 30.0f, 140.0f } }), phone);
    REQUIRE(events.size() == 1u);
    REQUIRE(as<luil::pointer_pressed_event>(events[0]).pen->eraser);
    REQUIRE(as<luil::pointer_pressed_event>(events[0]).button == luil::pointer_button::left);
    events = translator.translate(motion(AMOTION_EVENT_ACTION_UP, 40, { { 2, AMOTION_EVENT_TOOL_TYPE_ERASER, 30.0f, 140.0f } }), phone);
    REQUIRE(events.size() == 1u);
    REQUIRE(as<luil::pointer_released_event>(events[0]).pen->eraser);

    events = translator.translate(motion(AMOTION_EVENT_ACTION_HOVER_EXIT, 50, { { 2, AMOTION_EVENT_TOOL_TYPE_STYLUS, 30.0f, 140.0f } }), phone);
    REQUIRE(events.size() == 1u);
    REQUIRE(as<luil::pointer_left_event>(events[0]).device == luil::pointer_device::pen);
}

TEST_CASE("A pen carries folded pressure, polar tilt and historical axes in order", "[android][input][ink]")
{
    constexpr float pi { 3.14159265358979f };
    // θ 45도·φ 90도면 오른쪽으로 45도 누운 것이다.
    const luil::android::pen_tilt right { luil::android::pen_tilt_of(pi / 4.0f, pi / 2.0f) };
    REQUIRE(std::abs(right.x - 45.0f) < 0.01f);
    REQUIRE(std::abs(right.y) < 0.01f);
    // φ 0이면 tilt_y만 선다 (−tan θ · cos φ).
    const luil::android::pen_tilt toward { luil::android::pen_tilt_of(pi / 4.0f, 0.0f) };
    REQUIRE(std::abs(toward.x) < 0.01f);
    REQUIRE(std::abs(toward.y + 45.0f) < 0.01f);
    // θ 90도는 ±90에 닿는다. 유한하지 않은 값은 0이다.
    REQUIRE(std::abs(std::abs(luil::android::pen_tilt_of(pi / 2.0f, pi / 2.0f).x) - 90.0f) < 0.01f);
    REQUIRE(luil::android::pen_tilt_of(std::numeric_limits<float>::quiet_NaN(), 0.0f).x == 0.0f);

    luil::android::input_translator translator {};
    luil::android::motion_input down { motion(AMOTION_EVENT_ACTION_DOWN, 0, { { 3, AMOTION_EVENT_TOOL_TYPE_STYLUS, 30.0f, 140.0f, 1.2f, pi / 4.0f, pi / 2.0f } }) };
    auto events { translator.translate(down, phone) };
    const auto& pressed { as<luil::pointer_pressed_event>(events[0]) };
    // 1을 넘는 압력은 1로 접는다.
    REQUIRE(pressed.pen->pressure == 1.0f);
    REQUIRE(std::abs(pressed.pen->tilt_x - 45.0f) < 0.01f);

    // 과거 표본의 축 값이 오래된 것부터 이동 하나씩으로 나간다.
    luil::android::motion_input move { motion(AMOTION_EVENT_ACTION_MOVE, 30, { { 3, AMOTION_EVENT_TOOL_TYPE_STYLUS, 60.0f, 140.0f, 0.6f, 0.0f, 0.0f } }) };
    move.history.push_back({ 10, { { 3, AMOTION_EVENT_TOOL_TYPE_STYLUS, 40.0f, 140.0f, 0.2f, 0.0f, 0.0f } } });
    move.history.push_back({ 20, { { 3, AMOTION_EVENT_TOOL_TYPE_STYLUS, 50.0f, 140.0f, 0.4f, 0.0f, 0.0f } } });
    events = translator.translate(move, phone);
    REQUIRE(events.size() == 3u);
    REQUIRE(as<luil::pointer_moved_event>(events[0]).pen->pressure == 0.2f);
    REQUIRE(as<luil::pointer_moved_event>(events[1]).pen->pressure == 0.4f);
    REQUIRE(as<luil::pointer_moved_event>(events[2]).pen->pressure == 0.6f);
    REQUIRE(as<luil::pointer_moved_event>(events[0]).x == 40.0f);

    // 손가락에는 펜 값이 없다.
    events = translator.translate(motion(AMOTION_EVENT_ACTION_DOWN, 40, { finger(5, 10.0f, 110.0f) }), phone);
    REQUIRE(as<luil::pointer_pressed_event>(events[0]).pen.has_value() == false);
}

TEST_CASE("A mouse presses with buttons and scrolls in wheel detents", "[android][input]")
{
    luil::android::input_translator translator {};
    const auto mouse = [](const std::int32_t action, const std::int32_t button_state = 0, const std::int32_t action_button = 0) {
        luil::android::motion_input input { motion(action, 0, { { 0, AMOTION_EVENT_TOOL_TYPE_MOUSE, 60.0f, 160.0f } }) };
        input.source = AINPUT_SOURCE_MOUSE;
        input.button_state = button_state;
        input.action_button = action_button;
        return input;
    };
    auto events { translator.translate(mouse(AMOTION_EVENT_ACTION_HOVER_MOVE), phone) };
    REQUIRE(as<luil::pointer_moved_event>(events[0]).device == luil::pointer_device::mouse);
    // 버튼을 누를 때 오는 hover 끝은 창을 떠난 것이 아니다.
    REQUIRE(translator.translate(mouse(AMOTION_EVENT_ACTION_HOVER_EXIT, AMOTION_EVENT_BUTTON_PRIMARY), phone).empty());
    // 실제 마우스는 DOWN과 버튼 동작을 함께 보낸다. 누름·뗌은 한 번씩만 나간다.
    events = translator.translate(mouse(AMOTION_EVENT_ACTION_DOWN, AMOTION_EVENT_BUTTON_PRIMARY), phone);
    REQUIRE(as<luil::pointer_pressed_event>(events[0]).button == luil::pointer_button::left);
    REQUIRE(as<luil::pointer_pressed_event>(events[0]).y == 60.0f);
    REQUIRE(translator.translate(mouse(AMOTION_EVENT_ACTION_BUTTON_PRESS, AMOTION_EVENT_BUTTON_PRIMARY, AMOTION_EVENT_BUTTON_PRIMARY), phone).empty());
    events = translator.translate(mouse(AMOTION_EVENT_ACTION_BUTTON_RELEASE, 0, AMOTION_EVENT_BUTTON_PRIMARY), phone);
    REQUIRE(as<luil::pointer_released_event>(events[0]).button == luil::pointer_button::left);
    REQUIRE(translator.translate(mouse(AMOTION_EVENT_ACTION_UP), phone).empty());
    // 주입된 마우스(`input mouse tap`)는 버튼 상태 없이 DOWN·UP만 보낸다. 왼쪽이다.
    events = translator.translate(mouse(AMOTION_EVENT_ACTION_DOWN), phone);
    REQUIRE(as<luil::pointer_pressed_event>(events[0]).button == luil::pointer_button::left);
    events = translator.translate(mouse(AMOTION_EVENT_ACTION_UP), phone);
    REQUIRE(as<luil::pointer_released_event>(events[0]).button == luil::pointer_button::left);
    events = translator.translate(mouse(AMOTION_EVENT_ACTION_DOWN, AMOTION_EVENT_BUTTON_SECONDARY), phone);
    REQUIRE(as<luil::pointer_pressed_event>(events[0]).button == luil::pointer_button::right);
    REQUIRE(translator.translate(mouse(AMOTION_EVENT_ACTION_BUTTON_PRESS, AMOTION_EVENT_BUTTON_SECONDARY, AMOTION_EVENT_BUTTON_SECONDARY), phone).empty());

    luil::android::motion_input scroll { mouse(AMOTION_EVENT_ACTION_SCROLL) };
    scroll.vertical_scroll = 1.0f;
    scroll.horizontal_scroll = -0.5f;
    scroll.meta_state = AMETA_CTRL_ON;
    events = translator.translate(scroll, phone);
    REQUIRE(events.size() == 2u);
    REQUIRE(as<luil::mouse_wheel_event>(events[0]).delta == 120.0f);
    REQUIRE(as<luil::mouse_wheel_event>(events[0]).control);
    REQUIRE(as<luil::mouse_wheel_event>(events[1]).horizontal);
    REQUIRE(as<luil::mouse_wheel_event>(events[1]).delta == -60.0f);

    // 창이 사라지면 눌린 버튼은 화면 밖 뗌으로, hover는 이탈로 거둔다.
    events = translator.cancel_all(luil::android::event_time(100));
    REQUIRE(events.size() == 2u);
    REQUIRE(as<luil::pointer_released_event>(events[0]).button == luil::pointer_button::right);
    REQUIRE(std::holds_alternative<luil::pointer_left_event>(events[1]));
}

TEST_CASE("A touchpad cursor hovers, right clicks and drags like a mouse", "[android][input][touchpad]")
{
    luil::android::input_translator translator {};
    // 캡처하지 않은 터치패드는 마우스 source에 손가락 도구다.
    const auto pad = [](const std::int32_t action, const float x, const std::int32_t button_state = 0, const std::int32_t action_button = 0) {
        luil::android::motion_input input { motion(action, 0, { finger(0, x, 160.0f) }) };
        input.source = AINPUT_SOURCE_MOUSE;
        input.button_state = button_state;
        input.action_button = action_button;
        return input;
    };
    auto events { translator.translate(pad(AMOTION_EVENT_ACTION_HOVER_MOVE, 60.0f), phone) };
    REQUIRE(events.size() == 1u);
    REQUIRE(as<luil::pointer_moved_event>(events[0]).device == luil::pointer_device::mouse);

    // 두 손가락 클릭은 보조 버튼이다.
    events = translator.translate(pad(AMOTION_EVENT_ACTION_DOWN, 60.0f, AMOTION_EVENT_BUTTON_SECONDARY), phone);
    REQUIRE(events.size() == 1u);
    REQUIRE(as<luil::pointer_pressed_event>(events[0]).button == luil::pointer_button::right);
    REQUIRE(as<luil::pointer_pressed_event>(events[0]).device == luil::pointer_device::mouse);
    events = translator.translate(pad(AMOTION_EVENT_ACTION_UP, 60.0f), phone);
    REQUIRE(as<luil::pointer_released_event>(events[0]).button == luil::pointer_button::right);

    // 누른 채 끌면 마우스의 끌기다.
    static_cast<void>(translator.translate(pad(AMOTION_EVENT_ACTION_DOWN, 60.0f, AMOTION_EVENT_BUTTON_PRIMARY), phone));
    events = translator.translate(pad(AMOTION_EVENT_ACTION_MOVE, 200.0f, AMOTION_EVENT_BUTTON_PRIMARY), phone);
    REQUIRE(events.size() == 1u);
    REQUIRE(as<luil::pointer_moved_event>(events[0]).device == luil::pointer_device::mouse);
    REQUIRE(as<luil::pointer_moved_event>(events[0]).x == 200.0f);
    events = translator.translate(pad(AMOTION_EVENT_ACTION_UP, 200.0f), phone);
    REQUIRE(as<luil::pointer_released_event>(events[0]).button == luil::pointer_button::left);
}

TEST_CASE("A touchpad contact without a button stays a touch contact", "[android][input][touchpad]")
{
    luil::android::input_translator translator {};
    // 두 손가락 쓸기는 버튼 없이 눌러 끄는 흉내 손가락이다.
    const auto pad = [](const std::int32_t action, const float y, const std::int32_t button_state = 0) {
        luil::android::motion_input input { motion(action, 0, { finger(0, 60.0f, y) }) };
        input.source = AINPUT_SOURCE_MOUSE;
        input.button_state = button_state;
        return input;
    };
    auto events { translator.translate(pad(AMOTION_EVENT_ACTION_DOWN, 300.0f), phone) };
    REQUIRE(events.size() == 1u);
    REQUIRE(as<luil::pointer_pressed_event>(events[0]).device == luil::pointer_device::touch);
    events = translator.translate(pad(AMOTION_EVENT_ACTION_MOVE, 200.0f), phone);
    REQUIRE(events.size() == 1u);
    REQUIRE(as<luil::pointer_moved_event>(events[0]).device == luil::pointer_device::touch);
    events = translator.translate(pad(AMOTION_EVENT_ACTION_UP, 200.0f), phone);
    REQUIRE(as<luil::pointer_released_event>(events[0]).device == luil::pointer_device::touch);

    // 뗀 다음의 hover와 클릭은 다시 마우스다.
    events = translator.translate(pad(AMOTION_EVENT_ACTION_HOVER_MOVE, 200.0f), phone);
    REQUIRE(as<luil::pointer_moved_event>(events[0]).device == luil::pointer_device::mouse);
    events = translator.translate(pad(AMOTION_EVENT_ACTION_DOWN, 200.0f, AMOTION_EVENT_BUTTON_PRIMARY), phone);
    REQUIRE(as<luil::pointer_pressed_event>(events[0]).device == luil::pointer_device::mouse);
    events = translator.translate(pad(AMOTION_EVENT_ACTION_UP, 200.0f), phone);
    REQUIRE(as<luil::pointer_released_event>(events[0]).device == luil::pointer_device::mouse);

    // 취소도 누른 때의 길로 간다.
    static_cast<void>(translator.translate(pad(AMOTION_EVENT_ACTION_DOWN, 300.0f), phone));
    events = translator.translate(pad(AMOTION_EVENT_ACTION_CANCEL, 300.0f), phone);
    REQUIRE(events.size() == 1u);
    REQUIRE(as<luil::pointer_cancelled_event>(events[0]).device == luil::pointer_device::touch);
}

TEST_CASE("Leaving the window cancels a held touch", "[android][input]")
{
    luil::android::input_translator translator {};
    static_cast<void>(translator.translate(motion(AMOTION_EVENT_ACTION_DOWN, 0, { finger(3, 10.0f, 110.0f) }), phone));
    const auto events { translator.cancel_all(luil::android::event_time(10)) };
    REQUIRE(events.size() == 1u);
    REQUIRE(as<luil::pointer_cancelled_event>(events[0]).pointer_id == 3u);
    REQUIRE(translator.cancel_all(luil::android::event_time(20)).empty());
}

TEST_CASE("Gamepad buttons and the remaining media keys are left to the system", "[android][input][keys]")
{
    using luil::android::app_takes_key;
    // 모두 받겠다고 해도 게임패드 버튼과 미디어 키는 먹지 않는다. 먹으면 시스템이 대신할 키를 보내지 않는다.
    const luil::android::key_claims all { .popups_visible = true, .back_claimed = true, .volume_keys_claimed = true };
    for (std::int32_t key { AKEYCODE_BUTTON_A }; key <= AKEYCODE_BUTTON_MODE; ++key)
        REQUIRE(app_takes_key(key, all) == false);
    for (std::int32_t key { AKEYCODE_BUTTON_1 }; key <= AKEYCODE_BUTTON_16; ++key)
        REQUIRE(app_takes_key(key, all) == false);
    for (const std::int32_t key : { AKEYCODE_MEDIA_REWIND, AKEYCODE_MEDIA_FAST_FORWARD, AKEYCODE_MEDIA_RECORD, AKEYCODE_MEDIA_EJECT, AKEYCODE_MEDIA_SKIP_FORWARD })
        REQUIRE(app_takes_key(key, all) == false);
    // 방향 pad와 A의 대신 키는 앱의 것이다.
    REQUIRE(app_takes_key(AKEYCODE_DPAD_CENTER, all));
    REQUIRE(app_takes_key(AKEYCODE_DPAD_UP, all));
}

TEST_CASE("A cancelled back release does not go back", "[android][input][keys]")
{
    using luil::android::back_key_released;
    REQUIRE(back_key_released(AKEY_EVENT_ACTION_UP, 0));
    REQUIRE(back_key_released(AKEY_EVENT_ACTION_UP, AKEY_EVENT_FLAG_FROM_SYSTEM | AKEY_EVENT_FLAG_VIRTUAL_HARD_KEY));
    REQUIRE(back_key_released(AKEY_EVENT_ACTION_UP, AKEY_EVENT_FLAG_CANCELED) == false);
    REQUIRE(back_key_released(AKEY_EVENT_ACTION_UP, AKEY_EVENT_FLAG_FROM_SYSTEM | AKEY_EVENT_FLAG_CANCELED) == false);
    REQUIRE(back_key_released(AKEY_EVENT_ACTION_DOWN, 0) == false);
}

TEST_CASE("The system keeps its keys unless the app claims back or the volume keys", "[android][input][keys]")
{
    using luil::android::app_takes_key;
    const luil::android::key_claims none {};
    // 앱이 받겠다고 하지 않으면 뒤로 가기와 볼륨 키는 시스템의 것이다.
    REQUIRE(app_takes_key(AKEYCODE_BACK, none) == false);
    REQUIRE(app_takes_key(AKEYCODE_VOLUME_UP, none) == false);
    REQUIRE(app_takes_key(AKEYCODE_VOLUME_DOWN, none) == false);
    REQUIRE(app_takes_key(AKEYCODE_DPAD_DOWN, none));
    REQUIRE(app_takes_key(AKEYCODE_A, none));

    // 볼륨 키를 받겠다고 하면 올림·내림만 앱의 것이다. 뒤로 가기는 그대로다.
    const luil::android::key_claims volume { .volume_keys_claimed = true };
    REQUIRE(app_takes_key(AKEYCODE_VOLUME_UP, volume));
    REQUIRE(app_takes_key(AKEYCODE_VOLUME_DOWN, volume));
    REQUIRE(app_takes_key(AKEYCODE_BACK, volume) == false);

    // popup이 떠 있거나 앱이 뒤로 가기를 받겠다고 했으면 뒤로 가기는 앱의 것이다. 볼륨은 그대로다.
    REQUIRE(app_takes_key(AKEYCODE_BACK, { .popups_visible = true }));
    REQUIRE(app_takes_key(AKEYCODE_BACK, { .back_claimed = true }));
    REQUIRE(app_takes_key(AKEYCODE_VOLUME_UP, { .popups_visible = true, .back_claimed = true }) == false);

    // 음소거·미디어·카메라·전원·홈은 무엇을 받겠다고 해도 시스템의 것이다.
    const luil::android::key_claims all { true, true, true };
    for (const std::int32_t code : { AKEYCODE_VOLUME_MUTE, AKEYCODE_MUTE, AKEYCODE_MEDIA_PLAY_PAUSE, AKEYCODE_MEDIA_NEXT, AKEYCODE_HEADSETHOOK, AKEYCODE_CAMERA, AKEYCODE_FOCUS, AKEYCODE_POWER,
             AKEYCODE_HOME, AKEYCODE_APP_SWITCH
         })
        REQUIRE(app_takes_key(code, all) == false);
}

TEST_CASE("Claimed volume keys arrive as named keys and repeat while held", "[android][input][keys]")
{
    luil::android::input_translator translator {};
    auto events { translator.translate(key(AKEYCODE_VOLUME_UP)) };
    REQUIRE(events.size() == 1u);
    REQUIRE(as<luil::key_pressed_event>(events[0]).key == luil::key_code::volume_up);
    REQUIRE(as<luil::key_pressed_event>(events[0]).repeat == false);
    REQUIRE(as<luil::key_pressed_event>(translator.translate(key(AKEYCODE_VOLUME_DOWN))[0]).key == luil::key_code::volume_down);

    // 누르고 있으면 반복이 이어 온다. 뗌은 이벤트가 아니다 (luil에는 키 뗌이 없다).
    luil::android::key_input held { key(AKEYCODE_VOLUME_DOWN) };
    held.repeat_count = 3;
    events = translator.translate(held);
    REQUIRE(events.size() == 1u);
    REQUIRE(as<luil::key_pressed_event>(events[0]).key == luil::key_code::volume_down);
    REQUIRE(as<luil::key_pressed_event>(events[0]).repeat);
    luil::android::key_input released { key(AKEYCODE_VOLUME_DOWN) };
    released.action = AKEY_EVENT_ACTION_UP;
    REQUIRE(translator.translate(released).empty());
}

TEST_CASE("Android keys follow the Windows key and character split", "[android][input]")
{
    luil::android::input_translator translator {};
    // 이름 있는 키는 키다.
    auto events { translator.translate(key(AKEYCODE_DPAD_DOWN)) };
    REQUIRE(events.size() == 1u);
    REQUIRE(as<luil::key_pressed_event>(events[0]).key == luil::key_code::arrow_down);
    REQUIRE(as<luil::key_pressed_event>(translator.translate(key(AKEYCODE_F5))[0]).key == luil::key_code::f5);
    REQUIRE(as<luil::key_pressed_event>(translator.translate(key(AKEYCODE_TAB, AMETA_SHIFT_ON))[0]).shift);

    // 그냥 친 글자는 글자뿐이다. Ctrl과 함께면 단축키뿐이고 편집 역할을 Ctrl이 맡는다.
    events = translator.translate(key(AKEYCODE_A, 0, 'a'));
    REQUIRE(events.size() == 1u);
    REQUIRE(as<luil::character_typed_event>(events[0]).character == U'a');
    events = translator.translate(key(AKEYCODE_C, AMETA_CTRL_ON | AMETA_CTRL_LEFT_ON, 'c'));
    REQUIRE(events.size() == 1u);
    const auto& copy { as<luil::key_pressed_event>(events[0]) };
    REQUIRE(copy.key == luil::key_code::key_c);
    REQUIRE(copy.primary_shortcut_down());
    REQUIRE(copy.word_navigation_down());

    // Backspace는 Space처럼 누름이면서 글자다. 글자는 U+0008, Ctrl과 함께면 U+007F다
    // (Win32의 WM_KEYDOWN 뒤 WM_CHAR와 같다). 텍스트 칸에서는 controller가 키 쪽을 삼킨다.
    events = translator.translate(key(AKEYCODE_DEL));
    REQUIRE(events.size() == 2u);
    REQUIRE(as<luil::key_pressed_event>(events[0]).key == luil::key_code::backspace);
    REQUIRE(as<luil::key_pressed_event>(events[0]).control == false);
    REQUIRE(as<luil::character_typed_event>(events[1]).character == U'\b');
    events = translator.translate(key(AKEYCODE_DEL, AMETA_CTRL_ON));
    REQUIRE(events.size() == 2u);
    REQUIRE(as<luil::key_pressed_event>(events[0]).key == luil::key_code::backspace);
    REQUIRE(as<luil::key_pressed_event>(events[0]).word_navigation_down());
    REQUIRE(as<luil::character_typed_event>(events[1]).character == char32_t { 0x7F });

    // Space는 누름이면서 글자다.
    events = translator.translate(key(AKEYCODE_SPACE, 0, ' '));
    REQUIRE(events.size() == 2u);
    REQUIRE(as<luil::key_pressed_event>(events[0]).key == luil::key_code::space);
    REQUIRE(as<luil::character_typed_event>(events[1]).character == U' ');

    // 편집 전용 키는 Ctrl 단축키다.
    events = translator.translate(key(AKEYCODE_PASTE));
    REQUIRE(events.size() == 1u);
    REQUIRE(as<luil::key_pressed_event>(events[0]).key == luil::key_code::key_v);
    REQUIRE(as<luil::key_pressed_event>(events[0]).primary_shortcut_down());
    REQUIRE(as<luil::key_pressed_event>(translator.translate(key(AKEYCODE_COPY))[0]).key == luil::key_code::key_c);
    REQUIRE(as<luil::key_pressed_event>(translator.translate(key(AKEYCODE_CUT))[0]).key == luil::key_code::key_x);

    // 수정자 키 자체와 뗌은 이벤트가 아니다. 자동 반복은 표시한다.
    REQUIRE(translator.translate(key(AKEYCODE_SHIFT_LEFT, AMETA_SHIFT_ON)).empty());
    luil::android::key_input released { key(AKEYCODE_DPAD_DOWN) };
    released.action = AKEY_EVENT_ACTION_UP;
    REQUIRE(translator.translate(released).empty());
    luil::android::key_input repeated { key(AKEYCODE_DPAD_DOWN) };
    repeated.repeat_count = 2;
    REQUIRE(as<luil::key_pressed_event>(translator.translate(repeated)[0]).repeat);
}

TEST_CASE("A hardware keyboard's meta state rides on pointer events", "[android][input][modifiers]")
{
    luil::android::input_translator translator {};
    luil::android::motion_input down { motion(AMOTION_EVENT_ACTION_DOWN, 0, { finger(0, 10.0f, 110.0f) }) };
    down.meta_state = AMETA_CTRL_ON | AMETA_CTRL_LEFT_ON;
    auto events { translator.translate(down, phone) };
    REQUIRE(as<luil::pointer_pressed_event>(events[0]).control);
    REQUIRE(as<luil::pointer_pressed_event>(events[0]).alt == false);

    luil::android::motion_input up { motion(AMOTION_EVENT_ACTION_UP, 1'000'000, { finger(0, 10.0f, 110.0f) }) };
    up.meta_state = AMETA_SHIFT_ON | AMETA_ALT_ON;
    events = translator.translate(up, phone);
    REQUIRE(as<luil::pointer_released_event>(events[0]).shift);
    REQUIRE(as<luil::pointer_released_event>(events[0]).alt);
    REQUIRE(as<luil::pointer_released_event>(events[0]).control == false);

    // 키보드가 없으면 meta state가 비어 모두 거짓이다.
    luil::android::motion_input mouse { motion(AMOTION_EVENT_ACTION_DOWN, 2'000'000, { { 0, AMOTION_EVENT_TOOL_TYPE_MOUSE, 60.0f, 160.0f } }) };
    mouse.source = AINPUT_SOURCE_MOUSE;
    mouse.button_state = AMOTION_EVENT_BUTTON_PRIMARY;
    events = translator.translate(mouse, phone);
    const auto& pressed { as<luil::pointer_pressed_event>(events[0]) };
    REQUIRE(pressed.control == false);
    REQUIRE(pressed.shift == false);
    REQUIRE(pressed.alt == false);
}

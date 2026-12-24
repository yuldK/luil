#include "win32/surface_input.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <chrono>
#include <cstddef>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace {
    using namespace luil;
    using namespace luil::win32;

    [[nodiscard]] pointer_message make_message(const UINT message, const WPARAM word_parameter = 0)
    {
        pointer_message value {};
        value.message = message;
        value.word_parameter = word_parameter;
        value.x = 12.0f;
        value.y = 34.0f;
        value.time = std::chrono::steady_clock::time_point { std::chrono::milliseconds { 500 } };
        value.surface = u8"tools";
        return value;
    }
}

TEST_CASE("Wheel messages preserve control shift and horizontal direction", "[surface-input][zoom]")
{
    const auto translated { translate_pointer_message(make_message(WM_MOUSEHWHEEL, MAKEWPARAM(MK_CONTROL | MK_SHIFT, 120))) };
    REQUIRE(translated.has_value());
    const auto& wheel { std::get<mouse_wheel_event>(*translated) };
    REQUIRE(wheel.horizontal);
    REQUIRE(wheel.control);
    REQUIRE(wheel.shift);
    REQUIRE(wheel.delta == 120.0f);
    REQUIRE(wheel.x == 12.0f);
    REQUIRE(wheel.surface == u8"tools");
}

TEST_CASE("Pointer messages keep the surface tag and client coordinates", "[surface-input]")
{
    const auto moved { translate_pointer_message(make_message(WM_MOUSEMOVE)) };
    REQUIRE(moved.has_value());
    const auto* const value { std::get_if<pointer_moved_event>(&*moved) };
    REQUIRE(value != nullptr);
    REQUIRE(value->x == 12.0f);
    REQUIRE(value->y == 34.0f);
    REQUIRE(value->surface == u8"tools");
    REQUIRE(value->time == std::chrono::steady_clock::time_point { std::chrono::milliseconds { 500 } });
}

TEST_CASE("A second press arrives as an ordinary press", "[surface-input]")
{
    // 더블 클릭 판정은 interaction controller의 몫이라
    // 창 계층은 두 번째 누름을 같은 누름으로 넘긴다.
    const auto pressed { translate_pointer_message(make_message(WM_LBUTTONDBLCLK)) };
    REQUIRE(pressed.has_value());
    const auto* const value { std::get_if<pointer_pressed_event>(&*pressed) };
    REQUIRE(value != nullptr);
    REQUIRE(value->button == pointer_button::left);
    REQUIRE(value->shift == false);
}

TEST_CASE("Shift travels with the press", "[surface-input]")
{
    const auto pressed { translate_pointer_message(make_message(WM_RBUTTONDOWN, MK_SHIFT)) };
    REQUIRE(pressed.has_value());
    const auto* const value { std::get_if<pointer_pressed_event>(&*pressed) };
    REQUIRE(value != nullptr);
    REQUIRE(value->button == pointer_button::right);
    REQUIRE(value->shift);
}

TEST_CASE("Releases carry the matching button", "[surface-input]")
{
    const auto left { translate_pointer_message(make_message(WM_LBUTTONUP)) };
    REQUIRE(left.has_value());
    REQUIRE(std::get_if<pointer_released_event>(&*left) != nullptr);
    REQUIRE(std::get<pointer_released_event>(*left).button == pointer_button::left);

    const auto right { translate_pointer_message(make_message(WM_RBUTTONUP)) };
    REQUIRE(right.has_value());
    REQUIRE(std::get<pointer_released_event>(*right).button == pointer_button::right);
}

TEST_CASE("Wheel delta arrives in WHEEL_DELTA units", "[surface-input]")
{
    const auto up { translate_pointer_message(make_message(WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA))) };
    REQUIRE(up.has_value());
    const auto* const value { std::get_if<mouse_wheel_event>(&*up) };
    REQUIRE(value != nullptr);
    REQUIRE(value->delta == static_cast<float>(WHEEL_DELTA));
    REQUIRE(value->surface == u8"tools");

    // 아래로 굴리면 음수다.
    const auto down { translate_pointer_message(make_message(WM_MOUSEWHEEL, MAKEWPARAM(0, -WHEEL_DELTA))) };
    REQUIRE(down.has_value());
    REQUIRE(std::get<mouse_wheel_event>(*down).delta == -static_cast<float>(WHEEL_DELTA));
}

TEST_CASE("The X buttons become back and forward presses", "[surface-input]")
{
    // X1이 뒤로, X2가 앞으로다. 수식 키는 wparam의 낮은 낱말이다.
    const auto back { translate_pointer_message(make_message(WM_XBUTTONDOWN, MAKEWPARAM(MK_XBUTTON1 | MK_CONTROL, XBUTTON1))) };
    REQUIRE(back.has_value());
    REQUIRE(std::get<pointer_pressed_event>(*back).button == pointer_button::back);
    REQUIRE(std::get<pointer_pressed_event>(*back).control);
    const auto forward { translate_pointer_message(make_message(WM_XBUTTONUP, MAKEWPARAM(0, XBUTTON2))) };
    REQUIRE(forward.has_value());
    REQUIRE(std::get<pointer_released_event>(*forward).button == pointer_button::forward);
    const auto twice { translate_pointer_message(make_message(WM_XBUTTONDBLCLK, MAKEWPARAM(MK_XBUTTON2, XBUTTON2))) };
    REQUIRE(twice.has_value());
    REQUIRE(std::get<pointer_pressed_event>(*twice).button == pointer_button::forward);
    REQUIRE(pointer_button_of(WM_XBUTTONUP, MAKEWPARAM(0, XBUTTON1)) == pointer_button::back);
    // 가운데 단추는 그대로다.
    REQUIRE(pointer_button_of(WM_MBUTTONUP) == pointer_button::middle);
}

TEST_CASE("Unknown messages are left to the window", "[surface-input]")
{
    REQUIRE(translate_pointer_message(make_message(WM_MOUSELEAVE)).has_value() == false);
    REQUIRE(translate_pointer_message(make_message(WM_KEYDOWN)).has_value() == false);
    REQUIRE(pointer_button_of(WM_MOUSEMOVE) == pointer_button::none);
}

TEST_CASE("Named keys map to the shared vocabulary", "[surface-input]")
{
    REQUIRE(named_key_from_virtual(VK_UP) == key_code::arrow_up);
    REQUIRE(named_key_from_virtual(VK_TAB) == key_code::tab);
    REQUIRE(named_key_from_virtual(VK_ESCAPE) == key_code::escape);
    REQUIRE(named_key_from_virtual(VK_F1) == key_code::f1);
    REQUIRE(named_key_from_virtual(VK_F12) == key_code::f12);
    REQUIRE(named_key_from_virtual('S') == key_code::none);
}

TEST_CASE("Character keys only become events under Ctrl or Alt", "[surface-input]")
{
    // 그냥 치는 글자는 WM_CHAR로 흘러야 그 글자를 칠 수 있다.
    REQUIRE(modified_key_from_virtual('C', false, false, true) == key_code::none);
    REQUIRE(modified_key_from_virtual('C', true, false, true) == key_code::key_c);
    REQUIRE(modified_key_from_virtual('S', true, false, true) == key_code::key_s);
    REQUIRE(modified_key_from_virtual('7', true, false, true) == key_code::key_7);
    REQUIRE(modified_key_from_virtual(VK_SPACE, false, true, true) == key_code::space);
    // Space는 예외다. 초점을 가진 컨트롤을 실행하는 키라 수정자 없이도 온다 —
    // 텍스트 박스에서는 controller가 키 쪽을 흘려보내고 WM_CHAR만 먹는다.
    REQUIRE(modified_key_from_virtual(VK_SPACE, false, false, true) == key_code::space);
}

TEST_CASE("AltGr that types a character is not a Ctrl+Alt shortcut", "[surface-input]")
{
    using luil::win32::altgr_types_character;
    REQUIRE(altgr_types_character(true, true, 1, L'@'));
    REQUIRE(altgr_types_character(true, true, 1, L'\x20AC'));
    // 죽은 키는 다음 글자와 합쳐질 글자다.
    REQUIRE(altgr_types_character(true, true, -1, L'~'));

    // 배열이 그 키로 글자를 내지 않으면 단축키다. 제어 문자는 글자가 아니다.
    REQUIRE(altgr_types_character(true, true, 0, L'\0') == false);
    REQUIRE(altgr_types_character(true, true, 1, L'\x11') == false);
    REQUIRE(altgr_types_character(true, true, 1, L'\x7F') == false);
    // 왼쪽 Alt로 누른 조합과 Ctrl 없는 오른쪽 Alt는 AltGr가 아니다.
    REQUIRE(altgr_types_character(true, false, 1, L'@') == false);
    REQUIRE(altgr_types_character(false, true, 1, L'q') == false);
}

TEST_CASE("Platform-specific keys still travel in the platform band", "[surface-input]")
{
    // 이름이 없는 키(Pause)만 플랫폼 대역이다. 구두점·키패드는 이제 이름 키다.
    const key_code key { modified_key_from_virtual(VK_PAUSE, true, false, false) };
    REQUIRE(key == platform_key_code(VK_PAUSE));
    REQUIRE(platform_key_of(key) == VK_PAUSE);
}

TEST_CASE("Punctuation and keypad keys map to named keys under a shortcut modifier", "[surface-input][shortcut]")
{
    // 글자를 만드는 키라 영문자처럼 Ctrl·Alt와 함께일 때만 키다.
    REQUIRE(modified_key_from_virtual(VK_OEM_MINUS, false, false, true) == key_code::none);
    REQUIRE(modified_key_from_virtual(VK_OEM_MINUS, true, false, true) == key_code::minus);
    REQUIRE(modified_key_from_virtual(VK_OEM_PLUS, true, false, true) == key_code::equal);
    REQUIRE(modified_key_from_virtual(VK_OEM_COMMA, true, false, true) == key_code::comma);
    REQUIRE(modified_key_from_virtual(VK_OEM_PERIOD, false, true, true) == key_code::period);
    REQUIRE(modified_key_from_virtual(VK_OEM_2, true, false, true) == key_code::slash);
    REQUIRE(modified_key_from_virtual(VK_OEM_1, true, false, true) == key_code::semicolon);
    REQUIRE(modified_key_from_virtual(VK_OEM_7, true, false, true) == key_code::quote);
    REQUIRE(modified_key_from_virtual(VK_OEM_4, true, false, true) == key_code::bracket_left);
    REQUIRE(modified_key_from_virtual(VK_OEM_6, true, false, true) == key_code::bracket_right);
    REQUIRE(modified_key_from_virtual(VK_OEM_5, true, false, true) == key_code::backslash);
    REQUIRE(modified_key_from_virtual(VK_OEM_3, true, false, true) == key_code::grave);
    REQUIRE(modified_key_from_virtual(VK_NUMPAD0, true, false, true) == key_code::numpad_0);
    REQUIRE(modified_key_from_virtual(VK_NUMPAD9, true, false, true) == key_code::numpad_9);
    REQUIRE(modified_key_from_virtual(VK_ADD, true, false, true) == key_code::numpad_add);
    REQUIRE(modified_key_from_virtual(VK_SUBTRACT, true, false, true) == key_code::numpad_subtract);
    REQUIRE(modified_key_from_virtual(VK_MULTIPLY, true, false, true) == key_code::numpad_multiply);
    REQUIRE(modified_key_from_virtual(VK_DIVIDE, true, false, true) == key_code::numpad_divide);
    REQUIRE(modified_key_from_virtual(VK_DECIMAL, true, false, true) == key_code::numpad_decimal);
    // 키 잡기 모드는 글자 키 표식을 끄고 부른다 — 수정자 없이도 키다.
    REQUIRE(modified_key_from_virtual(VK_OEM_MINUS, false, false, false) == key_code::minus);
    REQUIRE(modified_key_from_virtual('N', false, false, false) == platform_key_code('N'));
}

TEST_CASE("Backspace is a key as well as a character", "[surface-input][shortcut]")
{
    // Space와 같다 — 수정자 없이도 키로 오고, 지우기는 WM_CHAR U+0008이 한다.
    REQUIRE(named_key_from_virtual(VK_BACK) == key_code::backspace);
}

TEST_CASE("Modifier keys themselves are not events", "[surface-input]")
{
    REQUIRE(modified_key_from_virtual(VK_SHIFT, false, false, false) == key_code::none);
    REQUIRE(modified_key_from_virtual(VK_CONTROL, true, false, false) == key_code::none);
    REQUIRE(modified_key_from_virtual(VK_MENU, false, true, false) == key_code::none);
}

TEST_CASE("Insert keeps its legacy clipboard meaning", "[surface-input]")
{
    // Ctrl+Insert·Shift+Insert는 수정자 없이도 같은 키다.
    REQUIRE(modified_key_from_virtual(VK_INSERT, false, false, false) == key_code::insert);
}

TEST_CASE("Pointer messages map onto the shared contact phases", "[surface-input][touch]")
{
    REQUIRE(pointer_phase_of(WM_POINTERDOWN) == pointer_phase::down);
    REQUIRE(pointer_phase_of(WM_POINTERUPDATE) == pointer_phase::update);
    REQUIRE(pointer_phase_of(WM_POINTERUP) == pointer_phase::up);
    REQUIRE(pointer_phase_of(WM_POINTERLEAVE) == pointer_phase::leave);
    // 들어옴은 추적기가 쓰지 않는다. 시퀀스를 소비만 한다.
    REQUIRE_FALSE(pointer_phase_of(WM_POINTERENTER).has_value());
    REQUIRE_FALSE(pointer_phase_of(WM_MOUSEMOVE).has_value());
}

TEST_CASE("Pointer times move onto the steady clock", "[surface-input][touch]")
{
    const std::chrono::steady_clock::time_point now { std::chrono::seconds { 100 } };
    // 성능 카운터: 주파수 1000에서 250 차이는 250ms 전이다.
    REQUIRE(pointer_counter_time(9'750, 10'000, 1'000, now) == now - std::chrono::milliseconds { 250 });
    // 값이 없거나 지금보다 뒤면 지금이다.
    REQUIRE(pointer_counter_time(0, 10'000, 1'000, now) == now);
    REQUIRE(pointer_counter_time(10'500, 10'000, 1'000, now) == now);
    // 큰 카운터도 넘치지 않는다.
    REQUIRE(pointer_counter_time(0xFFFF'FFFF'0000'0000ull, 0xFFFF'FFFF'0098'9680ull, 10'000'000ull, now) == now - std::chrono::seconds { 1 });

    // tick은 한 바퀴 돈 경계에서도 나이를 옳게 잰다.
    REQUIRE(pointer_tick_time(0xFFFF'FFF0u, 0x0000'0010u, now) == now - std::chrono::milliseconds { 32 });
    REQUIRE(pointer_tick_time(1'000u, 1'200u, now) == now - std::chrono::milliseconds { 200 });
    REQUIRE(pointer_tick_time(1'300u, 1'200u, now) == now);
}

TEST_CASE("Pen values follow the mask and history goes oldest first without repeats", "[surface-input][pen][ink]")
{
    POINTER_PEN_INFO pen {};
    pen.pressure = 512;
    pen.tiltX = 10;
    pen.tiltY = -20;
    // 마스크가 없으면 압력은 모르는 것이고 기울기는 0이다 (합성 입력·원격 연결).
    REQUIRE(pen_values_of(pen) == pen_values {});
    pen.penMask = PEN_MASK_PRESSURE | PEN_MASK_TILT_X | PEN_MASK_TILT_Y;
    const pen_values values { pen_values_of(pen) };
    REQUIRE(values.pressure == 0.5f);
    REQUIRE(values.tilt_x == 10.0f);
    REQUIRE(values.tilt_y == -20.0f);

    // 기록은 최근 것이 앞이고 0번이 현재 표본이다. 보낼 것은 1번부터 오래된 것 순서다.
    std::array<POINTER_PEN_INFO, 4> history {};
    history[0].pointerInfo.frameId = 13;
    history[1].pointerInfo.frameId = 12;
    history[2].pointerInfo.frameId = 11;
    history[3].pointerInfo.frameId = 10;
    REQUIRE(pen_history_order(history, std::nullopt) == std::vector<std::size_t> { 3, 2, 1 });
    // 이미 보낸 frameId(11)와 그 앞은 거른다.
    REQUIRE(pen_history_order(history, 11u) == std::vector<std::size_t> { 1 });
    REQUIRE(pen_history_order(history, 13u).empty());
    // 현재 표본만 있으면 보낼 기록이 없다.
    REQUIRE(pen_history_order(std::span { history.data(), 1 }, std::nullopt).empty());
    // frameId가 32비트 경계를 넘어도 순서가 맞다.
    history[0].pointerInfo.frameId = 1;
    history[1].pointerInfo.frameId = 0;
    history[2].pointerInfo.frameId = 0xFFFF'FFFFu;
    history[3].pointerInfo.frameId = 0xFFFF'FFFEu;
    REQUIRE(pen_history_order(history, 0xFFFF'FFFEu) == std::vector<std::size_t> { 2, 1 });
}

TEST_CASE("Mouse presses, moves and releases carry Ctrl, Shift and Alt", "[surface-input][modifiers]")
{
    // Ctrl·Shift는 wparam이, Alt는 창이 조회해 넣은 값이 싣는다.
    pointer_message press { make_message(WM_LBUTTONDOWN, MK_CONTROL) };
    press.alt = true;
    const auto pressed { translate_pointer_message(press) };
    REQUIRE(pressed.has_value());
    const auto& down { std::get<pointer_pressed_event>(*pressed) };
    REQUIRE(down.control);
    REQUIRE(down.shift == false);
    REQUIRE(down.alt);

    const auto moved { translate_pointer_message(make_message(WM_MOUSEMOVE, MK_LBUTTON | MK_SHIFT)) };
    REQUIRE(moved.has_value());
    const auto& move { std::get<pointer_moved_event>(*moved) };
    REQUIRE(move.control == false);
    REQUIRE(move.shift);
    REQUIRE(move.alt == false);

    // 클릭은 뗀 순간의 값으로 실행한다 — 누른 뒤 바꾼 수식 키가 뗌에 실린다.
    const auto released { translate_pointer_message(make_message(WM_LBUTTONUP, MK_CONTROL | MK_SHIFT)) };
    REQUIRE(released.has_value());
    const auto& up { std::get<pointer_released_event>(*released) };
    REQUIRE(up.control);
    REQUIRE(up.shift);
    REQUIRE(up.alt == false);
}

TEST_CASE("Native mouse hover and press carry the same surface DPI for tooltip hits", "[win32][input][tooltip]")
{
    luil::win32::pointer_message message {};
    message.message = WM_MOUSEMOVE;
    message.scale = 1.5f;
    const auto hover { luil::win32::translate_pointer_message(message) };
    REQUIRE(hover.has_value());
    REQUIRE(std::get<luil::pointer_moved_event>(*hover).scale == 1.5f);
    message.message = WM_LBUTTONDOWN;
    const auto press { luil::win32::translate_pointer_message(message) };
    REQUIRE(press.has_value());
    REQUIRE(std::get<luil::pointer_pressed_event>(*press).scale == 1.5f);
}

TEST_CASE("A lone Alt press and release is an Alt tap only while a menu bar can take it", "[surface-input][menu-bar]")
{
    // 첫 누름이 무장하고 뗌이 Alt 단독이다. 누르고 있는 동안의 반복은 무장을 그대로 둔다.
    luil::win32::alt_tap_tracker tracker {};
    tracker.key_down(VK_MENU, false, false, true);
    REQUIRE(tracker.armed());
    tracker.key_down(VK_MENU, true, false, true);
    REQUIRE(tracker.armed());
    REQUIRE(tracker.key_up(VK_MENU));
    REQUIRE(tracker.armed() == false);
    REQUIRE(tracker.key_up(VK_MENU) == false);

    // 막대가 없거나 키 잡기 중이면(`eligible` 거짓) 무장하지 않는다.
    tracker.key_down(VK_MENU, false, false, false);
    REQUIRE(tracker.key_up(VK_MENU) == false);

    // Ctrl과 함께인 Alt는 AltGr다.
    tracker.key_down(VK_MENU, false, true, true);
    REQUIRE(tracker.key_up(VK_MENU) == false);

    // 반복으로 시작한 누름은 무장하지 않는다 (창 밖에서 눌러 들고 온 Alt다).
    tracker.key_down(VK_MENU, true, false, true);
    REQUIRE(tracker.key_up(VK_MENU) == false);
}

TEST_CASE("Another key, a pointer press or a global hotkey cancels an armed Alt tap", "[surface-input][menu-bar]")
{
    luil::win32::alt_tap_tracker tracker {};
    // Alt+F처럼 다른 키가 끼면 Alt 단독이 아니다. 그 키의 뗌은 무장을 바꾸지 않는다.
    tracker.key_down(VK_MENU, false, false, true);
    tracker.key_down('F', false, false, true);
    REQUIRE(tracker.key_up('F') == false);
    REQUIRE(tracker.key_up(VK_MENU) == false);

    // Shift도 다른 키다.
    tracker.key_down(VK_MENU, false, false, true);
    tracker.key_down(VK_SHIFT, false, false, true);
    REQUIRE(tracker.key_up(VK_MENU) == false);

    // 마우스 누름·창 비활성·전역 단축키 눌림은 창이 `cancel`을 부른다 (`window_surface::cancel_alt_tap`).
    tracker.key_down(VK_MENU, false, false, true);
    REQUIRE(tracker.armed());
    tracker.cancel();
    REQUIRE(tracker.armed() == false);
    REQUIRE(tracker.key_up(VK_MENU) == false);

    // 풀린 뒤의 새 첫 누름은 다시 무장한다.
    tracker.key_down(VK_MENU, false, false, true);
    REQUIRE(tracker.key_up(VK_MENU));
}

TEST_CASE("A window with a menu bar swallows Alt and F10 releases and Alt characters but not Alt+Space", "[surface-input][menu-bar]")
{
    using luil::win32::swallow_system_key;
    // 막대가 있으면 메뉴 모드와 경고음을 막는다.
    REQUIRE(swallow_system_key(WM_SYSKEYUP, VK_MENU, true, false));
    REQUIRE(swallow_system_key(WM_SYSKEYUP, VK_F10, true, false));
    REQUIRE(swallow_system_key(WM_SYSCHAR, L'f', true, false));
    REQUIRE(swallow_system_key(WM_SYSCHAR, L'7', true, false));
    // Alt+Space는 시스템 메뉴라 넘긴다. 다른 키의 뗌도 OS의 것이다.
    REQUIRE(swallow_system_key(WM_SYSCHAR, L' ', true, false) == false);
    REQUIRE(swallow_system_key(WM_SYSKEYUP, 'F', true, false) == false);

    // 막대가 없으면 지금처럼 OS의 것이다.
    REQUIRE(swallow_system_key(WM_SYSKEYUP, VK_MENU, false, false) == false);
    REQUIRE(swallow_system_key(WM_SYSKEYUP, VK_F10, false, false) == false);
    REQUIRE(swallow_system_key(WM_SYSCHAR, L'f', false, false) == false);

    // 키 잡기 중이면 막대와 상관없이 둘 다 삼킨다 (Alt+Space까지 잡는 칸의 것이다).
    REQUIRE(swallow_system_key(WM_SYSKEYUP, VK_MENU, false, true));
    REQUIRE(swallow_system_key(WM_SYSCHAR, L' ', false, true));
    // 시스템 키 메시지가 아니면 삼키지 않는다.
    REQUIRE(swallow_system_key(WM_SYSKEYDOWN, VK_MENU, true, true) == false);
    REQUIRE(swallow_system_key(WM_KEYUP, VK_MENU, true, true) == false);
}

TEST_CASE("Menu keys send plain letters as keys the way key capture does", "[surface-input][menu-bar]")
{
    // 막대가 선 동안 창은 글자 키를 문자 키로 치지 않고 넘긴다 (`character_key` 거짓). 그러면 수식 키 없는 글자도 이름 키다.
    REQUIRE(modified_key_from_virtual('F', false, false, false) == key_code::key_f);
    REQUIRE(modified_key_from_virtual('3', false, false, false) == key_code::key_3);
    // 막대가 쉬면 지금처럼 문자 경로다.
    REQUIRE(modified_key_from_virtual('F', false, false, true) == key_code::none);
    // Alt 자체는 여전히 키가 아니다. Alt 단독은 뗌에서 창이 따로 보낸다.
    REQUIRE(modified_key_from_virtual(VK_MENU, false, true, false) == key_code::none);
}

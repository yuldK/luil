#include "win32/surface_input.h"

#include "host/key_mapping.h"

#include <windowsx.h>

#include <utility>

namespace luil::win32 {
    std::optional<raw_input_event> translate_pointer_message(const pointer_message& message)
    {
        switch (message.message)
        {
        case WM_MOUSEMOVE: {
            pointer_moved_event moved {};
            moved.x = message.x;
            moved.y = message.y;
            moved.time = message.time;
            moved.surface = message.surface;
            moved.scale = message.scale;
            // 끄는 동안의 콜백과 끌기의 시작이 이 순간의 수식 키를 받는다.
            moved.control = (message.word_parameter & MK_CONTROL) != 0;
            moved.shift = (message.word_parameter & MK_SHIFT) != 0;
            moved.alt = message.alt;
            return raw_input_event { std::move(moved) };
        }
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK:
        case WM_RBUTTONDOWN:
        case WM_RBUTTONDBLCLK:
        case WM_MBUTTONDOWN:
        case WM_MBUTTONDBLCLK:
        case WM_XBUTTONDOWN:
        case WM_XBUTTONDBLCLK: {
            pointer_pressed_event pressed {};
            pressed.x = message.x;
            pressed.y = message.y;
            pressed.button = pointer_button_of(message.message, message.word_parameter);
            pressed.time = message.time;
            // Shift+클릭은 텍스트 박스에서 선택을 그 자리까지 늘린다.
            pressed.shift = (message.word_parameter & MK_SHIFT) != 0;
            pressed.surface = message.surface;
            pressed.scale = message.scale;
            pressed.control = (message.word_parameter & MK_CONTROL) != 0;
            pressed.alt = message.alt;
            return raw_input_event { std::move(pressed) };
        }
        case WM_LBUTTONUP:
        case WM_RBUTTONUP:
        case WM_MBUTTONUP:
        case WM_XBUTTONUP: {
            pointer_released_event released {};
            released.x = message.x;
            released.y = message.y;
            released.button = pointer_button_of(message.message, message.word_parameter);
            released.time = message.time;
            released.surface = message.surface;
            // 클릭은 뗀 순간의 수식 키로 실행한다.
            released.control = (message.word_parameter & MK_CONTROL) != 0;
            released.shift = (message.word_parameter & MK_SHIFT) != 0;
            released.alt = message.alt;
            return raw_input_event { std::move(released) };
        }
        case WM_MOUSEHWHEEL:
        case WM_MOUSEWHEEL: {
            mouse_wheel_event wheel {};
            wheel.x = message.x;
            wheel.y = message.y;
            wheel.delta = static_cast<float>(GET_WHEEL_DELTA_WPARAM(message.word_parameter));
            wheel.time = message.time;
            wheel.surface = message.surface;
            wheel.control = (message.word_parameter & MK_CONTROL) != 0;
            wheel.shift = (message.word_parameter & MK_SHIFT) != 0;
            wheel.horizontal = message.message == WM_MOUSEHWHEEL;
            return raw_input_event { std::move(wheel) };
        }
        default:
            return std::nullopt;
        }
    }

    std::optional<pointer_phase> pointer_phase_of(const UINT message) noexcept
    {
        switch (message)
        {
        case WM_POINTERDOWN:
            return pointer_phase::down;
        case WM_POINTERUPDATE:
            return pointer_phase::update;
        case WM_POINTERUP:
            return pointer_phase::up;
        case WM_POINTERLEAVE:
            return pointer_phase::leave;
        default:
            return std::nullopt;
        }
    }

    std::chrono::steady_clock::time_point pointer_counter_time(
        const std::uint64_t message_count, const std::uint64_t now_count, const std::uint64_t frequency, const std::chrono::steady_clock::time_point now) noexcept
    {
        if (message_count == 0u || frequency == 0u || message_count > now_count)
            return now;
        // 곱하기 전에 초와 나머지로 나눠 64비트를 넘지 않게 한다.
        const std::uint64_t age { now_count - message_count };
        const std::uint64_t seconds { age / frequency };
        const std::uint64_t remainder { age % frequency };
        const std::chrono::nanoseconds elapsed { std::chrono::seconds { seconds } + std::chrono::nanoseconds { remainder * 1'000'000'000ull / frequency } };
        return now - std::chrono::duration_cast<std::chrono::steady_clock::duration>(elapsed);
    }

    std::chrono::steady_clock::time_point pointer_tick_time(const std::uint32_t message_tick, const std::uint32_t now_tick, const std::chrono::steady_clock::time_point now) noexcept
    {
        // 부호 없는 뺄셈은 tick이 한 바퀴 돈 경계에서도 나이를 옳게 낸다.
        // 반 바퀴를 넘는 나이는 지금보다 뒤의 값(시계 어긋남)으로 본다.
        const std::uint32_t age { now_tick - message_tick };
        if (age > 0x7FFFFFFFu)
            return now;
        return now - std::chrono::milliseconds { age };
    }

    pen_values pen_values_of(const POINTER_PEN_INFO& pen) noexcept
    {
        pen_values values {};
        if ((pen.penMask & PEN_MASK_PRESSURE) != 0)
            values.pressure = static_cast<float>(pen.pressure) / 1024.0f;
        if ((pen.penMask & PEN_MASK_TILT_X) != 0)
            values.tilt_x = static_cast<float>(pen.tiltX);
        if ((pen.penMask & PEN_MASK_TILT_Y) != 0)
            values.tilt_y = static_cast<float>(pen.tiltY);
        return values;
    }

    std::vector<std::size_t> pen_history_order(const std::span<const POINTER_PEN_INFO> entries, const std::optional<std::uint32_t> last_frame)
    {
        std::vector<std::size_t> order {};
        for (std::size_t index { entries.size() }; index > 1; --index)
        {
            const std::uint32_t frame { entries[index - 1].pointerInfo.frameId };
            if (last_frame.has_value() && static_cast<std::int32_t>(frame - *last_frame) <= 0)
                continue;
            order.push_back(index - 1);
        }
        return order;
    }

    pointer_button pointer_button_of(const UINT message, const WPARAM word_parameter) noexcept
    {
        if (message == WM_MBUTTONDOWN || message == WM_MBUTTONDBLCLK || message == WM_MBUTTONUP)
            return pointer_button::middle;
        // X1이 뒤로, X2가 앞으로다. 어느 단추인지는 wparam의 높은 낱말이다.
        if (message == WM_XBUTTONDOWN || message == WM_XBUTTONDBLCLK || message == WM_XBUTTONUP)
            return GET_XBUTTON_WPARAM(word_parameter) == XBUTTON2 ? pointer_button::forward : pointer_button::back;
        switch (message)
        {
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK:
        case WM_LBUTTONUP:
            return pointer_button::left;
        case WM_RBUTTONDOWN:
        case WM_RBUTTONDBLCLK:
        case WM_RBUTTONUP:
            return pointer_button::right;
        default:
            return pointer_button::none;
        }
    }

    key_code named_key_from_virtual(const WPARAM virtual_key) noexcept
    {
        switch (virtual_key)
        {
        case VK_UP:
            return key_code::arrow_up;
        case VK_DOWN:
            return key_code::arrow_down;
        case VK_RETURN:
            return key_code::enter;
        case VK_ESCAPE:
            return key_code::escape;
        case VK_LEFT:
            return key_code::arrow_left;
        case VK_RIGHT:
            return key_code::arrow_right;
        case VK_HOME:
            return key_code::home;
        case VK_END:
            return key_code::end;
        case VK_DELETE:
            return key_code::delete_forward;
        case VK_TAB:
            return key_code::tab;
        case VK_PRIOR:
            return key_code::page_up;
        case VK_NEXT:
            return key_code::page_down;
        // 글자(`WM_CHAR` U+0008)이면서 누름이다 (Space와 같다).
        case VK_BACK:
            return key_code::backspace;
        default:
            break;
        }
        if (virtual_key >= VK_F1 && virtual_key <= VK_F12)
        {
            constexpr key_code function_keys[] {
                key_code::f1,
                key_code::f2,
                key_code::f3,
                key_code::f4,
                key_code::f5,
                key_code::f6,
                key_code::f7,
                key_code::f8,
                key_code::f9,
                key_code::f10,
                key_code::f11,
                key_code::f12,
            };
            return function_keys[virtual_key - VK_F1];
        }
        return key_code::none;
    }

    key_code modified_key_from_virtual(const WPARAM virtual_key, const bool control, const bool alt, const bool character_key) noexcept
    {
        // Insert는 예전 클립보드 배치라 Ctrl이나 Shift와 함께일 때만 뜻이 있다.
        if (virtual_key == VK_INSERT)
            return key_code::insert;
        // Space는 글자이면서 **누름**이다. 초점을 가진 컨트롤을 실행하는 키라
        // 글자 키 관문 앞에서 꺼낸다 (keyboard-focus-design.md).
        //  - 텍스트 박스에서는 같은 Space가 키와 문자로 두 번 오고,
        //    controller가 키 쪽을 흘려보내 한 번만 먹는다.
        if (virtual_key == VK_SPACE)
            return key_code::space;
        if (character_key && control == false && alt == false)
            return key_code::none;
        // 수정자 키 자체는 이벤트가 아니다. 영문자·숫자는 공통 이름 키로,
        // 그 밖의 키는 플랫폼 대역으로 옮긴다.
        if (virtual_key == VK_SHIFT || virtual_key == VK_CONTROL || virtual_key == VK_MENU || virtual_key == VK_LWIN || virtual_key == VK_RWIN)
            return key_code::none;
        // 구두점·키패드는 이름 키다. 예전에는 플랫폼 대역으로 왔다 (keyboard-shortcut-design.md).
        if (const key_code named { named_key_from_win32_virtual(static_cast<std::uint32_t>(virtual_key)) }; named != key_code::none)
            return named;
        return platform_key_code(static_cast<std::uint32_t>(virtual_key));
    }

    bool altgr_types_character(const bool control, const bool right_alt, const int translated, const wchar_t first) noexcept
    {
        if (control == false || right_alt == false)
            return false;
        return translated < 0 || (translated > 0 && first >= L' ' && first != L'\x7F');
    }

    void alt_tap_tracker::key_down(const WPARAM virtual_key, const bool repeat, const bool control, const bool eligible) noexcept
    {
        if (virtual_key != VK_MENU)
        {
            armed_ = false;
            return;
        }
        // 누르고 있는 Alt의 반복은 같은 누름이다. 무장한 채로, 풀린 채로 둔다.
        if (repeat)
            return;
        armed_ = eligible && control == false;
    }

    bool alt_tap_tracker::key_up(const WPARAM virtual_key) noexcept
    {
        if (virtual_key != VK_MENU)
            return false;
        return std::exchange(armed_, false);
    }

    void alt_tap_tracker::cancel() noexcept
    {
        armed_ = false;
    }

    bool swallow_system_key(const UINT message, const WPARAM word_parameter, const bool menu_bar, const bool capturing) noexcept
    {
        if (message != WM_SYSKEYUP && message != WM_SYSCHAR)
            return false;
        if (capturing)
            return true;
        if (menu_bar == false)
            return false;
        if (message == WM_SYSKEYUP)
            return word_parameter == VK_MENU || word_parameter == VK_F10;
        return word_parameter != L' ';
    }
}

#include "android/android_input.h"

#include "host/key_mapping.h"

#include <android/input.h>
#include <android/keycodes.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace luil::android {
    namespace {
        // Win32의 WHEEL_DELTA다. 휠 한 눈금이 이만큼이다.
        constexpr float wheel_detent { 120.0f };
        // MotionEvent.FLAG_CANCELED는 Java API 33부터다. NDK input.h에는 아직 이름이 없다.
        constexpr std::int32_t motion_flag_canceled { 0x20 };
        constexpr std::uint32_t combining_accent { 0x80000000u };

        [[nodiscard]] bool has_meta(const std::int32_t meta_state, const std::int32_t flag) noexcept
        {
            return (meta_state & flag) != 0;
        }

        [[nodiscard]] pointer_device device_of(const std::int32_t tool_type) noexcept
        {
            switch (tool_type)
            {
            case AMOTION_EVENT_TOOL_TYPE_STYLUS:
            case AMOTION_EVENT_TOOL_TYPE_ERASER:
                return pointer_device::pen;
            case AMOTION_EVENT_TOOL_TYPE_MOUSE:
                return pointer_device::mouse;
            default:
                // 손가락과 모르는 도구(터치스크린)는 터치다.
                return pointer_device::touch;
            }
        }

        // 이름이 있는 키다. 수정자와 상관없이 키 이벤트다 (Win32 `named_key_from_virtual`).
        [[nodiscard]] key_code named_key(const std::int32_t key) noexcept
        {
            switch (key)
            {
            // 앱이 받겠다고 했을 때만 키 필터를 지나 여기 온다 (`app_takes_key`).
            case AKEYCODE_VOLUME_UP:
                return key_code::volume_up;
            case AKEYCODE_VOLUME_DOWN:
                return key_code::volume_down;
            case AKEYCODE_DPAD_UP:
                return key_code::arrow_up;
            case AKEYCODE_DPAD_DOWN:
                return key_code::arrow_down;
            case AKEYCODE_DPAD_LEFT:
                return key_code::arrow_left;
            case AKEYCODE_DPAD_RIGHT:
                return key_code::arrow_right;
            case AKEYCODE_ENTER:
            case AKEYCODE_NUMPAD_ENTER:
            case AKEYCODE_DPAD_CENTER:
                return key_code::enter;
            case AKEYCODE_ESCAPE:
                return key_code::escape;
            case AKEYCODE_MOVE_HOME:
                return key_code::home;
            case AKEYCODE_MOVE_END:
                return key_code::end;
            case AKEYCODE_FORWARD_DEL:
                return key_code::delete_forward;
            case AKEYCODE_TAB:
                return key_code::tab;
            case AKEYCODE_PAGE_UP:
                return key_code::page_up;
            case AKEYCODE_PAGE_DOWN:
                return key_code::page_down;
            // 글자(U+0008)이면서 누름이다 (Win32와 같이 Space의 규칙).
            case AKEYCODE_DEL:
                return key_code::backspace;
            default:
                break;
            }
            if (key >= AKEYCODE_F1 && key <= AKEYCODE_F12)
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
                return function_keys[key - AKEYCODE_F1];
            }
            return key_code::none;
        }

        [[nodiscard]] bool modifier_key(const std::int32_t key) noexcept
        {
            switch (key)
            {
            case AKEYCODE_SHIFT_LEFT:
            case AKEYCODE_SHIFT_RIGHT:
            case AKEYCODE_CTRL_LEFT:
            case AKEYCODE_CTRL_RIGHT:
            case AKEYCODE_ALT_LEFT:
            case AKEYCODE_ALT_RIGHT:
            case AKEYCODE_META_LEFT:
            case AKEYCODE_META_RIGHT:
            case AKEYCODE_CAPS_LOCK:
            case AKEYCODE_NUM_LOCK:
            case AKEYCODE_SCROLL_LOCK:
            case AKEYCODE_FUNCTION:
                return true;
            default:
                return false;
            }
        }

        // 이름 없는 키다. 수정자가 있을 때의 단축키와 플랫폼 대역 (Win32 `modified_key_from_virtual`).
        [[nodiscard]] key_code modified_key(const std::int32_t key, const bool shortcut, const bool character_key) noexcept
        {
            // Insert는 예전 클립보드 배치라 Ctrl이나 Shift와 함께일 때만 뜻이 있다.
            if (key == AKEYCODE_INSERT)
                return key_code::insert;
            // Space는 글자이면서 누름이다. 텍스트 칸에서는 controller가 키 쪽을 흘려보낸다.
            if (key == AKEYCODE_SPACE)
                return key_code::space;
            if (modifier_key(key))
                return key_code::none;
            if (key >= AKEYCODE_A && key <= AKEYCODE_Z)
                return shortcut ? alphanumeric_key_code(static_cast<std::uint32_t>('A' + (key - AKEYCODE_A))) : key_code::none;
            if (key >= AKEYCODE_0 && key <= AKEYCODE_9)
                return shortcut ? alphanumeric_key_code(static_cast<std::uint32_t>('0' + (key - AKEYCODE_0))) : key_code::none;
            // 글자를 만드는 키는 수정자가 있을 때만 키다. 그냥 치면 글자의 것이다.
            if (character_key && shortcut == false)
                return key_code::none;
            // 구두점·키패드는 이름 키다. 예전에는 플랫폼 대역으로 왔다 (keyboard-shortcut-design.md).
            if (const key_code named { named_key_from_android(key) }; named != key_code::none)
                return named;
            return static_cast<key_code>(static_cast<std::uint32_t>(key_code::first_platform_key) + static_cast<std::uint32_t>(key));
        }
    }

    pen_tilt pen_tilt_of(const float tilt, const float orientation) noexcept
    {
        if (std::isfinite(tilt) == false || std::isfinite(orientation) == false)
            return {};
        constexpr double degrees_per_radian { 180.0 / std::numbers::pi };
        // θ가 90도(펜이 누운 것)면 tan이 무한이라 atan이 ±90도로 닿는다. 그 축의 부호만 남는다.
        const double slope { std::tan(static_cast<double>(tilt)) };
        const double across { slope * std::sin(static_cast<double>(orientation)) };
        const double toward { -slope * std::cos(static_cast<double>(orientation)) };
        return { static_cast<float>(std::atan(across) * degrees_per_radian), static_cast<float>(std::atan(toward) * degrees_per_radian) };
    }

    std::chrono::steady_clock::time_point event_time(const std::int64_t nanoseconds) noexcept
    {
        return std::chrono::steady_clock::time_point { std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::nanoseconds { nanoseconds }) };
    }

    std::vector<raw_input_event> input_translator::translate(const motion_input& input, const surface_mapping& mapping)
    {
        std::vector<raw_input_event> events {};
        if (input.current.pointers.empty())
            return events;
        // 마우스는 접촉이 아니라 버튼으로 다룬다.
        if (routes_to_mouse(input))
        {
            translate_mouse(input, mapping, events);
            return events;
        }

        const std::int32_t action { input.action & AMOTION_EVENT_ACTION_MASK };
        const std::size_t action_index { static_cast<std::size_t>((input.action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT) };
        // S Pen의 옆 버튼은 STYLUS_PRIMARY로 온다. 일부 펜은 SECONDARY로 보낸다.
        const bool barrel { (input.button_state & (AMOTION_EVENT_BUTTON_STYLUS_PRIMARY | AMOTION_EVENT_BUTTON_SECONDARY)) != 0 };
        // 하드웨어 키보드의 수식 키다. 키보드가 없으면 meta state가 비어 거짓이다.
        const bool shift { has_meta(input.meta_state, AMETA_SHIFT_ON) };
        const bool control { has_meta(input.meta_state, AMETA_CTRL_ON) };
        const bool alt { has_meta(input.meta_state, AMETA_ALT_ON) };
        const auto sample_of = [&](const motion_frame& frame, const motion_pointer& pointer, const pointer_phase phase, const bool in_contact) {
            pointer_sample sample {};
            sample.phase = phase;
            sample.device = device_of(pointer.tool_type);
            sample.pointer_id = static_cast<std::uint32_t>(pointer.id);
            sample.in_contact = in_contact;
            sample.barrel = barrel;
            sample.eraser = pointer.tool_type == AMOTION_EVENT_TOOL_TYPE_ERASER;
            sample.shift = shift;
            sample.control = control;
            sample.alt = alt;
            sample.x = pointer.x - mapping.origin_x;
            sample.y = pointer.y - mapping.origin_y;
            sample.scale = mapping.scale;
            sample.time = event_time(frame.time_ns);
            // 펜만 압력과 기울기를 싣는다. 압력은 추적기가 0~1로 접는다.
            if (sample.device == pointer_device::pen)
            {
                sample.pressure = pointer.pressure;
                const pen_tilt tilt { pen_tilt_of(pointer.tilt, pointer.orientation) };
                sample.tilt_x = tilt.x;
                sample.tilt_y = tilt.y;
            }
            return sample;
        };

        // 묶여 온 과거 표본이 먼저다. 과거 표본은 이동에만 있다.
        const bool hovering { action == AMOTION_EVENT_ACTION_HOVER_MOVE };
        if (action == AMOTION_EVENT_ACTION_MOVE || hovering)
            for (const motion_frame& frame : input.history)
                for (const motion_pointer& pointer : frame.pointers)
                    accept(sample_of(frame, pointer, pointer_phase::update, hovering == false), events);

        const motion_frame& frame { input.current };
        for (std::size_t index { 0 }; index < frame.pointers.size(); ++index)
        {
            const motion_pointer& pointer { frame.pointers[index] };
            const bool indexed { index == action_index };
            switch (action)
            {
            case AMOTION_EVENT_ACTION_DOWN:
            case AMOTION_EVENT_ACTION_POINTER_DOWN:
                // 새로 닿은 것은 번호가 가리키는 하나뿐이다. 나머지는 그대로 닿아 있다.
                accept(sample_of(frame, pointer, indexed ? pointer_phase::down : pointer_phase::update, true), events);
                break;
            case AMOTION_EVENT_ACTION_MOVE:
                accept(sample_of(frame, pointer, pointer_phase::update, true), events);
                break;
            case AMOTION_EVENT_ACTION_UP:
            case AMOTION_EVENT_ACTION_POINTER_UP: {
                pointer_sample sample { sample_of(frame, pointer, indexed ? pointer_phase::up : pointer_phase::update, indexed == false) };
                sample.canceled = indexed && (input.flags & motion_flag_canceled) != 0;
                accept(sample, events);
                break;
            }
            case AMOTION_EVENT_ACTION_CANCEL: {
                // 시스템이 몸짓을 가져갔다 (뒤로 가기 제스처 등). 모든 접촉이 정상적인 뗌 없이 끝난다.
                pointer_sample sample { sample_of(frame, pointer, pointer_phase::up, false) };
                sample.canceled = true;
                accept(sample, events);
                break;
            }
            case AMOTION_EVENT_ACTION_HOVER_ENTER:
            case AMOTION_EVENT_ACTION_HOVER_MOVE:
                accept(sample_of(frame, pointer, pointer_phase::update, false), events);
                break;
            case AMOTION_EVENT_ACTION_HOVER_EXIT:
                accept(sample_of(frame, pointer, pointer_phase::leave, false), events);
                break;
            default:
                // 펜의 버튼 동작은 이어지는 이동의 버튼 상태로 다룬다 (추적기가 접촉 중 전환을 안다).
                break;
            }
        }
        return events;
    }

    void input_translator::accept(const pointer_sample& sample, std::vector<raw_input_event>& events)
    {
        const bool was_in_contact { tracker_.in_contact(sample.pointer_id) };
        for (raw_input_event& event : tracker_.accept(sample))
            events.push_back(std::move(event));
        const bool now_in_contact { tracker_.in_contact(sample.pointer_id) };
        if (was_in_contact == false && now_in_contact)
            contacts_.push_back(sample.pointer_id);
        else if (was_in_contact && now_in_contact == false)
            std::erase(contacts_, sample.pointer_id);
    }

    // 버튼으로 다루는 이벤트인가다. 한 이벤트의 포인터는 한 도구다.
    //  - 캡처하지 않은 터치패드의 커서는 마우스 source에 손가락 도구로 온다. 그 이동은 hover이고 클릭은 버튼을 싣는다.
    //  - 두 손가락 쓸기와 집기는 화면의 손가락을 흉내 낸 접촉이라 버튼 없이 시작한다. 터치로 다뤄야 스크롤과 확대가
    //    된다 — 마우스로 보면 쓸기가 왼쪽 끌기가 된다. 몸짓을 알려 주는 `classification`은 옛 판에 없어 버튼으로
    //    가른다. 누른 때 정한 길을 뗄 때까지 지킨다.
    bool input_translator::routes_to_mouse(const motion_input& input) noexcept
    {
        const std::int32_t tool_type { input.current.pointers.front().tool_type };
        if (tool_type == AMOTION_EVENT_TOOL_TYPE_MOUSE)
            return true;
        if (tool_type != AMOTION_EVENT_TOOL_TYPE_FINGER || (input.source & AINPUT_SOURCE_MOUSE) != AINPUT_SOURCE_MOUSE)
            return false;
        const std::int32_t action { input.action & AMOTION_EVENT_ACTION_MASK };
        if (action == AMOTION_EVENT_ACTION_DOWN)
            touchpad_contact_is_touch_ = input.button_state == 0;
        const bool touch { touchpad_contact_is_touch_ };
        if (action == AMOTION_EVENT_ACTION_UP || action == AMOTION_EVENT_ACTION_CANCEL)
            touchpad_contact_is_touch_ = false;
        return touch == false;
    }

    void input_translator::translate_mouse(const motion_input& input, const surface_mapping& mapping, std::vector<raw_input_event>& events)
    {
        const motion_pointer& pointer { input.current.pointers.front() };
        const float x { pointer.x - mapping.origin_x };
        const float y { pointer.y - mapping.origin_y };
        const std::chrono::steady_clock::time_point time { event_time(input.current.time_ns) };
        const bool shift { has_meta(input.meta_state, AMETA_SHIFT_ON) };
        const bool control { has_meta(input.meta_state, AMETA_CTRL_ON) };
        const bool alt { has_meta(input.meta_state, AMETA_ALT_ON) };
        const auto moved = [&] {
            pointer_moved_event event {};
            event.x = x;
            event.y = y;
            event.time = time;
            event.device = pointer_device::mouse;
            event.control = control;
            event.shift = shift;
            event.alt = alt;
            event.scale = mapping.scale;
            return raw_input_event { event };
        };

        switch (input.action & AMOTION_EVENT_ACTION_MASK)
        {
        case AMOTION_EVENT_ACTION_CANCEL:
            if (mouse_left_ || mouse_right_)
                events.push_back(raw_input_event { pointer_cancelled_event { pointer_device::mouse, 0, {}, time } });
            mouse_left_ = false;
            mouse_right_ = false;
            if (mouse_inside_)
                events.push_back(raw_input_event { pointer_left_event { {}, pointer_device::mouse } });
            mouse_inside_ = false;
            return;
        case AMOTION_EVENT_ACTION_HOVER_ENTER:
        case AMOTION_EVENT_ACTION_HOVER_MOVE:
        case AMOTION_EVENT_ACTION_MOVE:
            mouse_inside_ = true;
            events.push_back(moved());
            return;
        case AMOTION_EVENT_ACTION_HOVER_EXIT:
            // 버튼을 누를 때도 hover가 끝났다고 온다. 창을 떠난 것만 이탈이다.
            if (input.button_state != 0)
                return;
            mouse_inside_ = false;
            events.push_back(raw_input_event { pointer_left_event { {}, pointer_device::mouse } });
            return;
        case AMOTION_EVENT_ACTION_DOWN:
        case AMOTION_EVENT_ACTION_UP:
        case AMOTION_EVENT_ACTION_BUTTON_PRESS:
        case AMOTION_EVENT_ACTION_BUTTON_RELEASE: {
            // 실제 마우스는 DOWN 뒤에 버튼 동작(BUTTON_PRESS)을 함께 보내지만, 주입된 마우스
            // (`input mouse tap`)는 DOWN·UP만 보낸다. 먼저 온 쪽이 누름을 만들고 겹치는 것은 버린다.
            const std::int32_t action { input.action & AMOTION_EVENT_ACTION_MASK };
            const bool press { action == AMOTION_EVENT_ACTION_DOWN || action == AMOTION_EVENT_ACTION_BUTTON_PRESS };
            std::int32_t changed { input.action_button };
            if (action == AMOTION_EVENT_ACTION_DOWN)
                // 버튼 상태가 비어 있으면(주입) 왼쪽이다.
                changed = (input.button_state & AMOTION_EVENT_BUTTON_SECONDARY) != 0 && (input.button_state & AMOTION_EVENT_BUTTON_PRIMARY) == 0 ? AMOTION_EVENT_BUTTON_SECONDARY
                                                                                                                                                 : AMOTION_EVENT_BUTTON_PRIMARY;
            else if (action == AMOTION_EVENT_ACTION_UP)
                // 마지막 버튼을 뗐다. 아직 눌린 것으로 아는 버튼이 그것이다.
                changed = mouse_left_ ? AMOTION_EVENT_BUTTON_PRIMARY : AMOTION_EVENT_BUTTON_SECONDARY;
            pointer_button button { pointer_button::none };
            bool* held { nullptr };
            if (changed == AMOTION_EVENT_BUTTON_PRIMARY)
            {
                button = pointer_button::left;
                held = &mouse_left_;
            }
            else if (changed == AMOTION_EVENT_BUTTON_SECONDARY)
            {
                button = pointer_button::right;
                held = &mouse_right_;
            }
            // 가운데·옆 버튼은 luil에 뜻이 없다. 뗌만 오거나 누름이 겹치는 것은 버린다.
            if (held == nullptr || *held == press)
                return;
            *held = press;
            if (press)
            {
                pointer_pressed_event event {};
                event.x = x;
                event.y = y;
                event.button = button;
                event.time = time;
                event.shift = shift;
                event.device = pointer_device::mouse;
                event.scale = mapping.scale;
                event.control = control;
                event.alt = alt;
                events.push_back(raw_input_event { std::move(event) });
                return;
            }
            pointer_released_event event {};
            event.x = x;
            event.y = y;
            event.button = button;
            event.time = time;
            event.device = pointer_device::mouse;
            event.control = control;
            event.shift = shift;
            event.alt = alt;
            events.push_back(raw_input_event { std::move(event) });
            return;
        }
        case AMOTION_EVENT_ACTION_SCROLL: {
            // 휠 값은 한 눈금이 1이고 위·오른쪽이 양수다 — Win32 휠과 같은 방향이다.
            const auto wheel = [&](const float value, const bool horizontal) {
                mouse_wheel_event event {};
                event.x = x;
                event.y = y;
                event.delta = value * wheel_detent;
                event.time = time;
                event.control = control;
                event.shift = shift;
                event.horizontal = horizontal;
                return raw_input_event { std::move(event) };
            };
            if (input.vertical_scroll != 0.0f)
                events.push_back(wheel(input.vertical_scroll, false));
            if (input.horizontal_scroll != 0.0f)
                events.push_back(wheel(input.horizontal_scroll, true));
            return;
        }
        default:
            return;
        }
    }

    bool back_key_released(const std::int32_t action, const std::int32_t flags) noexcept
    {
        return action == AKEY_EVENT_ACTION_UP && (flags & AKEY_EVENT_FLAG_CANCELED) == 0;
    }

    bool app_takes_key(const std::int32_t key_code, const key_claims& claims) noexcept
    {
        switch (key_code)
        {
        case AKEYCODE_BACK:
            return claims.popups_visible || claims.back_claimed;
        case AKEYCODE_VOLUME_UP:
        case AKEYCODE_VOLUME_DOWN:
            return claims.volume_keys_claimed;
        case AKEYCODE_HOME:
        case AKEYCODE_VOLUME_MUTE:
        case AKEYCODE_MUTE:
        case AKEYCODE_CAMERA:
        case AKEYCODE_FOCUS:
        case AKEYCODE_POWER:
        case AKEYCODE_APP_SWITCH:
        case AKEYCODE_MEDIA_PLAY_PAUSE:
        case AKEYCODE_MEDIA_PLAY:
        case AKEYCODE_MEDIA_PAUSE:
        case AKEYCODE_MEDIA_STOP:
        case AKEYCODE_MEDIA_NEXT:
        case AKEYCODE_MEDIA_PREVIOUS:
        case AKEYCODE_MEDIA_REWIND:
        case AKEYCODE_MEDIA_FAST_FORWARD:
        case AKEYCODE_MEDIA_RECORD:
        case AKEYCODE_MEDIA_CLOSE:
        case AKEYCODE_MEDIA_EJECT:
        case AKEYCODE_MEDIA_AUDIO_TRACK:
        case AKEYCODE_MEDIA_TOP_MENU:
        case AKEYCODE_MEDIA_SKIP_FORWARD:
        case AKEYCODE_MEDIA_SKIP_BACKWARD:
        case AKEYCODE_MEDIA_STEP_FORWARD:
        case AKEYCODE_MEDIA_STEP_BACKWARD:
        case AKEYCODE_HEADSETHOOK:
            return false;
        default:
            break;
        }
        // 게임패드 버튼은 앱이 먹지 않아야 시스템이 대신할 키를 만든다 (A는 `DPAD_CENTER`, B는 `BACK`).
        // 만든 키는 다시 이 필터를 지난다.
        const bool gamepad { (key_code >= AKEYCODE_BUTTON_A && key_code <= AKEYCODE_BUTTON_MODE) || (key_code >= AKEYCODE_BUTTON_1 && key_code <= AKEYCODE_BUTTON_16) };
        return gamepad == false;
    }

    void input_translator::set_dead_key_combiner(dead_key_combiner combine)
    {
        combine_dead_key_ = std::move(combine);
    }

    std::vector<raw_input_event> input_translator::translate(const key_input& input)
    {
        std::vector<raw_input_event> events {};
        // 누름만 본다. 자동 반복은 반복 횟수로 온다.
        if (input.action != AKEY_EVENT_ACTION_DOWN)
            return events;
        const bool control { has_meta(input.meta_state, AMETA_CTRL_ON) };
        const bool shift { has_meta(input.meta_state, AMETA_SHIFT_ON) };
        const bool alt { has_meta(input.meta_state, AMETA_ALT_ON) };
        const bool meta { has_meta(input.meta_state, AMETA_META_ON) };
        const bool shortcut { control || alt || meta };
        const std::chrono::steady_clock::time_point time { event_time(input.time_ns) };
        // Backspace는 Space처럼 늘 누름이면서 글자다 (Win32의 WM_KEYDOWN 뒤 WM_CHAR U+0008). 텍스트 칸에서는
        // controller가 키 쪽을 삼켜 앱 단축키로 새지 않는다.
        const bool backspace { input.key_code == AKEYCODE_DEL };
        const bool character_key { backspace || input.unicode_char != 0 };

        // 편집 전용 키(복사·붙여넣기·잘라내기)는 Ctrl 단축키로 옮긴다. 이런 키가 있는 키보드에서
        // 텍스트 칸이 같은 명령을 받는다.
        const auto edit_key = [](const std::int32_t code) {
            switch (code)
            {
            case AKEYCODE_COPY:
                return key_code::key_c;
            case AKEYCODE_PASTE:
                return key_code::key_v;
            case AKEYCODE_CUT:
                return key_code::key_x;
            default:
                return key_code::none;
            }
        };
        if (const key_code edit { edit_key(input.key_code) }; edit != key_code::none)
        {
            pending_accent_ = {};
            key_pressed_event event { edit, true, shift, false, input.repeat_count > 0, time };
            event.primary_shortcut = true;
            event.word_navigation = control;
            events.push_back(raw_input_event { std::move(event) });
            return events;
        }

        key_code key { named_key(input.key_code) };
        // 키 잡기 모드에서는 글자 키도 수정자 없이 키다. 잡는 칸이 "N" 하나도 받아야 한다.
        if (key == key_code::none)
            key = modified_key(input.key_code, shortcut || key_capture_, character_key);
        if (shortcut || backspace || named_key(input.key_code) != key_code::none)
            pending_accent_ = {};
        if (key != key_code::none)
        {
            key_pressed_event event { key, control, shift, alt, input.repeat_count > 0, time };
            // 편집 역할은 Windows와 같이 Ctrl이 맡는다. Meta(검색·Windows 키)는 따로 둔다.
            event.primary_shortcut = control;
            event.word_navigation = control;
            event.meta = meta;
            events.push_back(raw_input_event { std::move(event) });
        }

        // 글자는 Alt·Meta 없이 친 것만이다. Ctrl+Backspace는 Win32처럼 U+007F다.
        //  - 키 잡기 모드에서는 글자를 보내지 않는다. 같은 키가 키로 이미 갔다.
        if (alt || meta || key_capture_)
            return events;
        if (backspace)
            events.push_back(raw_input_event { character_typed_event { control ? char32_t { 0x7F } : U'\b', time } });
        else if (input.unicode_char != 0 && control == false)
        {
            const auto unicode { static_cast<std::uint32_t>(input.unicode_char) };
            const char32_t character { static_cast<char32_t>(unicode & ~combining_accent) };
            const char32_t combined { pending_accent_ != 0 && combine_dead_key_ ? combine_dead_key_(pending_accent_, character) : char32_t {} };
            if (combined != 0)
            {
                pending_accent_ = {};
                events.push_back(raw_input_event { character_typed_event { combined, time } });
            }
            else
            {
                if (pending_accent_ != 0)
                    events.push_back(raw_input_event { character_typed_event { pending_accent_, time } });
                pending_accent_ = {};
                if ((unicode & combining_accent) != 0)
                    pending_accent_ = character;
                else
                    events.push_back(raw_input_event { character_typed_event { character, time } });
            }
        }
        return events;
    }

    std::vector<raw_input_event> input_translator::cancel_all(const std::chrono::steady_clock::time_point time)
    {
        pending_accent_ = {};
        touchpad_contact_is_touch_ = false;
        std::vector<raw_input_event> events {};
        for (const std::uint32_t id : contacts_)
            for (raw_input_event& event : tracker_.cancel(id, time, {}))
                events.push_back(std::move(event));
        contacts_.clear();
        // 눌려 있던 마우스 버튼은 화면 밖 합성 뗌으로 거둔다 (마우스의 기존 경로다).
        for (auto [held, button] : { std::pair { &mouse_left_, pointer_button::left }, std::pair { &mouse_right_, pointer_button::right } })
            if (*held)
            {
                *held = false;
                pointer_released_event event {};
                event.x = -10000.0f;
                event.y = -10000.0f;
                event.button = button;
                event.time = time;
                event.device = pointer_device::mouse;
                events.push_back(raw_input_event { std::move(event) });
            }
        if (mouse_inside_)
        {
            mouse_inside_ = false;
            events.push_back(raw_input_event { pointer_left_event { {}, pointer_device::mouse } });
        }
        return events;
    }
}

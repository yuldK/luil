#pragma once

#include "luil/ui/app_message.h"
#include "luil/ui/ui_element_id.h"
#include "luil/ui/ui_image.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace luil {
    enum class pointer_button
    {
        none,
        left,
        right,
        middle,
        // 마우스의 뒤로(X1)·앞으로(X2) 단추다. 가운데 단추처럼 선택·초점·끌기를 바꾸지 않고, 같은 자리에서 누르고 떼면
        // `ui_trigger::back_click`·`forward_click`이다.
        back,
        forward,
    };

    // 포인터를 낸 장치다 (touch-pen-input-design.md).
    // 끌어 스크롤하기와 길게 누르기는 터치에만 붙는다 — 장치를 추측하지 않으므로
    // 원격 연결이 터치를 마우스로 바꿔 보내면 그것은 마우스다.
    enum class pointer_device
    {
        mouse,
        touch,
        pen,
    };

    // 화면의 한 점이다 (가상 화면 물리 픽셀). 왼쪽·위에 놓인 모니터에서는 음수다.
    //  - 표면 좌표(client 물리 픽셀)와 달리 창이 어디 있든 같은 점을 가리킨다. 끌어 낸 항목을 놓은 자리에 새 창을 세울 때
    //    쓴다 (`ui_window::screen_anchor`, multi-window-design.md).
    struct screen_point
    {
        int x { 0 };
        int y { 0 };

        [[nodiscard]] bool operator==(const screen_point&) const noexcept = default;
    };

    // 포인터 밑에 실제로 보이는 것이다.
    //
    // 누른 채 끄는 포인터는 누른 표면이 잡고 있어서(Win32 마우스 캡처) 이벤트가 언제나 그 표면(`surface`)의 좌표로 온다.
    // 포인터가 그 창 밖으로 나가면 좌표만으로는 지금 무엇 위에 있는지 알 수 없으므로, 플랫폼이 화면에서 다시 찾아
    // 싣는다. 내부 끌기(drag & drop)가 다른 창의 tree에 놓이는 것이 이 값으로 선다.
    //  - 찾는 규칙은 OS의 Z 순서다. 그 점에서 **맨 위에 보이는 창**이 답이고, 그것이 이 앱의 표면이 아니면(다른 앱이
    //    덮고 있다, 바탕화면이다) `outside`다. 주 창 위에 뜬 보조 창이나 popup은 주 창보다 먼저 답한다.
    //  - 비어 있으면(`std::nullopt`) 플랫폼이 판정하지 않았다. 이벤트의 `surface`와 좌표가 곧 포인터 밑이다 — 캡처가
    //    없거나 판정할 수 없는 플랫폼·test가 그렇다.
    struct pointer_over
    {
        // 이 앱의 표면이 아니다 (바탕화면·다른 앱·작업 표시줄 위). 참이면 아래 셋은 뜻이 없다.
        bool outside { false };
        // 포인터 밑의 표면이다 (표면 표식의 통상 규칙 — 비면 주 창이다).
        std::u8string surface {};
        // 그 표면의 client 좌표다 (물리 픽셀).
        float x { 0.0f };
        float y { 0.0f };

        [[nodiscard]] bool operator==(const pointer_over&) const noexcept = default;
    };

    // 펜 하나의 표본 값이다 (ink-input-design.md). 펜이 낸 이동·누름·뗌만 싣는다.
    //  - pressure는 0~1이다. 장치가 알리지 않으면(Win32 `PEN_MASK_PRESSURE`가 없다) 비어 있다. 펜 hover의 압력은 0이다.
    //  - 기울기는 도(-90~90)이고 W3C Pointer Events의 tiltX·tiltY와 같다. 오른쪽·사용자 쪽으로 눕힌 것이 양수다.
    //  - eraser는 지우개 끝이다. hover에도 실린다. 접촉이면 일반 컨트롤은 실행하지 않는다 (잉크 캔버스만 받는다).
    struct pen_sample
    {
        std::optional<float> pressure {};
        float tilt_x { 0.0f };
        float tilt_y { 0.0f };
        bool eraser { false };

        [[nodiscard]] bool operator==(const pen_sample&) const noexcept = default;
    };

    // Win32 메시지의 최소 복사다.
    // `HWND`와 lparam 원문은 담지 않는다.
    // time은 UI thread가 기록하며 더블 클릭·tooltip·길게 누르기 판정의 기준이다.
    // interaction controller는 이 값만 읽고 시계를 직접 조회하지 않아 test가 결정적이다.
    //
    // 포인터 이벤트의 surface는 이벤트가 난 표면이다.
    // 비어 있으면 주 창이고, 값은 popup id다 (`ui_popup::id`).
    // 좌표는 그 표면의 client 좌표라 표면의 tree에 그대로 hit한다.
    //
    // 장치 정보는 뒤에 둔다. 앞 필드만 채운 기존 초기화가 그대로 마우스를 뜻한다.
    //  - `pointer_id`는 접촉 하나의 수명 동안만 안정적이다. 마우스는 0이다.
    struct pointer_moved_event
    {
        float x { 0.0f };
        float y { 0.0f };
        std::chrono::steady_clock::time_point time {};
        std::u8string surface {};
        pointer_device device { pointer_device::mouse };
        std::uint32_t pointer_id { 0 };
        // 펜촉·손가락이 닿아 있는가. 펜의 비접촉 이동(hover)을 접촉과 가른다.
        // 마우스는 버튼 상태를 싣지 않으므로 늘 거짓이다.
        bool in_contact { false };
        // 이 이동의 순간에 눌려 있던 수식 키다 (아래 누름·뗌과 같은 규약).
        // 끄는 동안의 콜백(`pointer_drag_target::on_move`)과 끌기가 시작되는 순간
        // (`drag_source::make_payload`)이 이 값을 받는다.
        bool control { false };
        bool shift { false };
        bool alt { false };
        // 이 이동의 화면 자리다. 모르는 플랫폼은 비운다.
        std::optional<screen_point> screen {};
        // 포인터 밑에 실제로 보이는 표면이다 (`pointer_over`). 캡처 중에만 플랫폼이 싣는다.
        std::optional<pointer_over> over {};
        // 커스텀 툴팁의 논리 좌표와 표면 좌표를 잇는 배율이다.
        float scale { 1.0f };
        // 펜의 표본 값이다 (`pen_sample`). 마우스·터치는 비어 있다. 앞 필드만 채운 기존 초기화가 그대로 펜 값 없음이다.
        std::optional<pen_sample> pen {};
    };

    struct pointer_pressed_event
    {
        float x { 0.0f };
        float y { 0.0f };
        pointer_button button { pointer_button::left };
        std::chrono::steady_clock::time_point time {};
        // Shift+클릭은 텍스트 박스에서 선택을 그 자리까지 늘린다.
        bool shift { false };
        std::u8string surface {};
        pointer_device device { pointer_device::mouse };
        std::uint32_t pointer_id { 0 };
        // 누른 표면의 물리 픽셀 / 논리 픽셀 배율이다.
        // 터치 판정 거리는 논리 픽셀이라 이 값으로 나눠 잰다. 누른 동안 고정된다.
        float scale { 1.0f };
        // 누른 순간에 눌려 있던 Ctrl·Alt다 (Shift는 위의 `shift`).
        //  - 수식 키는 키보드의 것이다. 터치·펜도 하드웨어 키보드가 있으면 싣고, 모르면 거짓이다.
        //  - 뒤에 두는 까닭은 장치 정보와 같다 — 앞 필드만 채운 기존 초기화가 그대로 "수식 키 없음"이다.
        bool control { false };
        bool alt { false };
        // 펜의 표본 값이다 (`pen_sample`). 마우스·터치는 비어 있다.
        std::optional<pen_sample> pen {};
        // 이 누름이 popup을 닫았다 (표면이 popup 밖 누름으로 닫자는 메시지를 냈다, menu-focus-fixes-design.md의 X-4).
        //  - 표면은 닫자는 메시지를 앱에 먼저 내고 누름을 입력 thread에 넣는다. 앱이 닫힌 frame을 먼저 게시하면 controller가
        //    누름을 받을 때 여는 요소는 이미 접혀 있다. 이 표식이 있으면 controller가 직전 tree에서 그 요소가 펼쳐 있었는지 본다.
        //  - 끝에 두는 까닭은 `pen`과 같다. 앞 필드만 채운 기존 초기화가 그대로 "닫지 않았다"다.
        bool closed_popup { false };
    };

    struct pointer_released_event
    {
        float x { 0.0f };
        float y { 0.0f };
        pointer_button button { pointer_button::left };
        std::chrono::steady_clock::time_point time {};
        std::u8string surface {};
        pointer_device device { pointer_device::mouse };
        std::uint32_t pointer_id { 0 };
        // 뗀 순간에 눌려 있던 수식 키다.
        // **클릭은 뗀 순간의 값으로 실행한다** — 누른 뒤에 Ctrl을 더 누르고 떼어도 Ctrl+클릭이고, 놓기(drop)가
        // 놓는 순간의 Ctrl로 복사·이동을 가르는 것과 같은 규칙이다.
        bool control { false };
        bool shift { false };
        bool alt { false };
        // 이 뗌을 클릭이나 놓기로 치지 않는다. 떼지 않았는데 포인터를 잃었거나(Win32 마우스 캡처를 다른 창이 가져갔다,
        // iOS가 마우스 접촉을 취소했다), 내용이 아닌 자리에서 뗐다(Win32 popup의 흘리기 칸).
        //  - 좌표와 수식 키는 뜻이 없다.
        //  - `button`이 쥔 접촉의 단추와 같아야 그 접촉을 끝낸다. 다르면 접촉은 남는다.
        //  - 누름이나 끌기를 쥔 접촉을 끝내면 함께 쥔 가운데·뒤로·앞으로 누름도 거둔다. 뒤이어 그 단추를 떼도 클릭이
        //    아니다. 정상적인 뗌은 그 누름을 남긴다.
        //  - `button`이 가운데·뒤로·앞으로면 그 단추의 누름만 거두고, 쥔 접촉은 남긴다.
        //  - 끝을 듣는 손잡이(`pointer_drag_target::on_release`)는 마지막 이동의 자리와 수식 키를 받는다 — 취소의 끝은
        //    마지막 이벤트의 값이라는 규약이다 (`pointer_cancelled_event`와 같다). 잉크 캔버스의 획은 버린다.
        //  - 마우스의 뗌에 싣는다. 터치·펜 접촉의 취소는 `pointer_cancelled_event`로 보낸다.
        bool cancelled { false };
        // 뗀 자리의 화면 자리와 그 밑의 표면이다 (`pointer_moved_event`와 같은 규약).
        //  - 받는 대상 없이 끝난 끌기를 앱이 놓은 자리에 새 창으로 세울 때 쓴다 (`drag_source::on_unclaimed_drop`).
        std::optional<screen_point> screen {};
        std::optional<pointer_over> over {};
        // 펜의 표본 값이다 (`pen_sample`). 마우스·터치는 비어 있다.
        std::optional<pen_sample> pen {};
    };

    // 터치·펜 접촉이 정상적인 뗌 없이 끝났다 (캡처 상실·OS 취소·접촉 중 버튼 전환).
    // **뗌이 아니다.** 클릭·우클릭·drop을 실행하지 않고 그 접촉의 몸짓만 거둔다.
    //  - 마우스는 지금처럼 화면 밖 합성 뗌으로 거둔다 — 그 경로를 바꾸지 않는다.
    struct pointer_cancelled_event
    {
        pointer_device device { pointer_device::touch };
        std::uint32_t pointer_id { 0 };
        std::u8string surface {};
        std::chrono::steady_clock::time_point time {};
        // 접촉 중 배럴 버튼이 바뀌어 거둔 취소다. 바로 뒤에 같은 포인터의 새 누름이 온다.
        //  - 잉크 캔버스는 이 취소를 그리던 획의 끝(`interrupted`)으로 받고, 시스템 취소(손바닥 판정·캡처 상실)는 버린다.
        bool button_switch { false };
    };

    // 포인터가 이 표면의 창을 벗어났다.
    // hover 강조가 창 밖에서 남지 않게 한다.
    //
    // 표식이 있어야 하는 이유는 popup이다. popup은 앵커 창 **위에** 떠 있어
    // 포인터가 그리로 들어가는 것이 앵커 창에서는 떠남이다 — 곧 이 이벤트는
    // "창 밖으로 나갔다"만이 아니라 "다른 표면으로 옮겨 갔다"로도 온다.
    // 표면을 가리지 않고 거두면 popup에 들어서는 순간 그 popup의 hover가
    // 지워지고, popup에서 나오면 주 창의 hover가 함께 지워진다.
    struct pointer_left_event
    {
        std::u8string surface {};
        pointer_device device { pointer_device::mouse };
    };

    // keyboard focus가 이 표면의 창을 떠났다.
    // 늦게 도착한 다른 창의 이벤트가 현재 텍스트 초점을 지우지 않도록
    // 어느 표면에서 떠났는지를 함께 나른다.
    struct surface_focus_lost_event
    {
        std::u8string surface {};
    };

    // keyboard focus가 이 표면의 창에 들어왔다 (상실의 짝).
    // controller는 이것으로 **활성 표면**을 안다 — 사용자가 지금 보고 있는 창이다.
    //  - `focused_surface`(논리 초점이 사는 표면)와는 다른 질문의 답이다. popup에
    //    초점이 서면 그 값은 popup id이고 활성 표면은 앵커 창이다.
    //  - popup은 `WS_EX_NOACTIVATE`라 창 초점을 받지 못하므로 popup id가 이
    //    이벤트에 실릴 일이 없다. 상실과 달리 붙은 popup에 퍼뜨리지 않는 이유다
    //    (active-surface-design.md).
    struct surface_focus_gained_event
    {
        std::u8string surface {};
    };

    struct mouse_wheel_event
    {
        float x { 0.0f };
        float y { 0.0f };
        // WHEEL_DELTA(120) 단위다.
        // 양수가 위로 굴림이다.
        float delta { 0.0f };
        // 스크롤로 내용이 흐른 뒤 hover를 다시 판정할 때의 기준 시각이다.
        std::chrono::steady_clock::time_point time {};
        std::u8string surface {};
        bool control { false };
        bool shift { false };
        bool horizontal { false };
    };

    // OS 파일 끌기가 이 표면에 들어왔다 (os-dragdrop-design.md).
    // 좌표는 그 표면의 client 물리 픽셀 — 포인터 이벤트와 같은 규약이다.
    // 경로 목록은 들어올 때 한 번 실리고, 끌리는 동안은 자리만 갱신된다.
    // 이 셋은 표시(수락 대상 강조)만 세운다 — 수락의 답과 놓기의 실행은
    // UI thread가 같은 tree에 직접 묻는다.
    struct file_drag_entered_event
    {
        float x { 0.0f };
        float y { 0.0f };
        std::vector<std::u8string> files {};
        std::u8string surface {};
        // 데이터 객체가 알린 형식 이름이다 (`drag_payload::formats`). 파일 없이 형식만 실린 끌기(가상 파일·URL)도 있다.
        std::vector<std::u8string> formats {};
    };

    struct file_drag_moved_event
    {
        float x { 0.0f };
        float y { 0.0f };
        std::u8string surface {};
    };

    // 끌기가 표면을 떠났거나 끝났다.
    // 놓기도 표시로는 떠남이다 — 실행은 UI thread가 이미 했다.
    struct file_drag_left_event
    {
        std::u8string surface {};
    };

    enum class key_code : std::uint32_t
    {
        none = 0,
        arrow_up,
        arrow_down,
        enter,
        f5,
        escape,
        // 텍스트 박스 편집용이다.
        // 초점을 가진 박스가 없으면 무시된다.
        arrow_left,
        arrow_right,
        home,
        end,
        delete_forward,
        // 글자 키는 단축키 수정자와 함께일 때만 키 이벤트로 만든다.
        // 그냥 치는 글자는 문자 입력(character_typed_event)의 것이다.
        key_a,
        key_c,
        key_v,
        key_x,
        key_y,
        key_z,
        // Ctrl+Insert는 복사, Shift+Insert는 붙여넣기, Shift+Delete는 잘라내기다.
        // 각 명령은 해당 Ctrl 또는 Shift 수정자와 함께 입력될 때 생성된다.
        insert,
        // 탐색·단축키의 기본 어휘다.
        tab,
        page_up,
        page_down,
        // space는 문자이면서 **누름**이다. 초점을 가진 컨트롤을 실행하는 키라
        // 글자 키와 달리 수정자 없이도 온다.
        //  - 텍스트 박스에 초점이 있으면 controller가 이 키를 흘려보내고
        //    문자(`character_typed_event`)만 먹는다. 같은 Space가 둘 다로 온다.
        space,
        f1,
        f2,
        f3,
        f4,
        f6,
        f7,
        f8,
        f9,
        f10,
        f11,
        f12,
        // 글자 단축키의 나머지 이름이다. 기존 이름 키의 값을 보존하려고 뒤에 둔다.
        key_b,
        key_d,
        key_e,
        key_f,
        key_g,
        key_h,
        key_i,
        key_j,
        key_k,
        key_l,
        key_m,
        key_n,
        key_o,
        key_p,
        key_q,
        key_r,
        key_s,
        key_t,
        key_u,
        key_w,
        key_0,
        key_1,
        key_2,
        key_3,
        key_4,
        key_5,
        key_6,
        key_7,
        key_8,
        key_9,
        zoom_in,
        zoom_out,
        // 휴대폰의 볼륨 키다. 앱이 받겠다고 했을 때만 온다 (`device_request::volume_keys`).
        //  - Windows 키보드의 볼륨 키는 지금처럼 플랫폼 대역(`platform_key_code`)으로 온다. 이 이름으로 바꾸면
        //    그 키를 이미 받고 있는 앱이 보는 값이 달라진다.
        volume_up,
        volume_down,
        // Backspace는 글자(`U'\b'`)이면서 **누름**이다 — Space와 같다. 수정자 없이도 키로 온다.
        //  - 텍스트 박스에 초점이 있으면 controller가 키 쪽을 삼키고 글자만 먹는다 (지우기는 글자 경로의 것이다).
        backspace,
        // 구두점과 키패드다. 글자를 만드는 키라 영문자처럼 **단축키 수정자와 함께일 때만** 키로 온다
        // (키 잡기 모드에서는 수정자 없이도 온다 — `ui_element::set_key_capture`).
        //  - 이름은 미국 배열의 자리다. 다른 배열에서 같은 자리의 키가 다른 글자를 만들어도 이 이름이다.
        //  - Win32 가상 키와 Android 키 코드의 매핑은 luil이 맡는다. 예전에 플랫폼 대역으로 오던 값이다.
        minus,
        equal,
        comma,
        period,
        slash,
        semicolon,
        quote,
        bracket_left,
        bracket_right,
        backslash,
        grave,
        numpad_0,
        numpad_1,
        numpad_2,
        numpad_3,
        numpad_4,
        numpad_5,
        numpad_6,
        numpad_7,
        numpad_8,
        numpad_9,
        numpad_add,
        numpad_subtract,
        numpad_multiply,
        numpad_divide,
        numpad_decimal,
        // Alt를 눌렀다 다른 키 없이 뗐다 (docs/menu-bar-design.md). 메뉴 막대를 세우는 키다.
        //  - "수정자 키 자체는 키가 아니다" 규약의 예외 하나다. 막대가 있는 창만 보내고(`alt == false`인 누름 하나),
        //    그 밖의 창의 Alt는 지금처럼 키가 아니다.
        //  - 가상 키가 없고 라벨도 없다. 단축키로 적거나 잡을 수 없다 (`shortcut_label`이 빈 글이다).
        //  - Android는 Alt 뗌을 보지 않아 보내지 않는다.
        alt_tap,
        // 컨텍스트 메뉴 키다 (Win32 `VK_APPS`, Android `AKEYCODE_MENU`). Shift+F10과 같은 길을 탄다 — 초점이 선 요소부터
        // 바깥으로 올라가 처음 만나는 `right_click` 액션을 요소 가운데 좌표로 실행한다.
        //  - 예전에는 Win32에서 플랫폼 대역(`platform_key_code(0x5D)`)으로 왔다.
        context_menu,
        // 이름 붙지 않은 나머지 키의 대역이다.
        // platform 가상 키(Win32 VK_*)를 이 값 위에 얹어 나른다 —
        // 이름 키에 없는 플랫폼 고유 단축키를 앱이 받는 경로다.
        // 문자를 만드는 키는 글자 키와 같은 규칙(단축키 수정자가 있을 때)으로 온다.
        first_platform_key = 0x1000,
    };

    // Win32의 영문자·숫자 VK는 ASCII와 같다. 공통 단축키는 이름 키로 바꾸고,
    // 종전 platform_key_code('S') 호출도 같은 값으로 이어 준다.
    [[nodiscard]] constexpr key_code alphanumeric_key_code(const std::uint32_t virtual_key) noexcept
    {
        constexpr key_code letters[] {
            key_code::key_a,
            key_code::key_b,
            key_code::key_c,
            key_code::key_d,
            key_code::key_e,
            key_code::key_f,
            key_code::key_g,
            key_code::key_h,
            key_code::key_i,
            key_code::key_j,
            key_code::key_k,
            key_code::key_l,
            key_code::key_m,
            key_code::key_n,
            key_code::key_o,
            key_code::key_p,
            key_code::key_q,
            key_code::key_r,
            key_code::key_s,
            key_code::key_t,
            key_code::key_u,
            key_code::key_v,
            key_code::key_w,
            key_code::key_x,
            key_code::key_y,
            key_code::key_z,
        };
        constexpr key_code digits[] {
            key_code::key_0,
            key_code::key_1,
            key_code::key_2,
            key_code::key_3,
            key_code::key_4,
            key_code::key_5,
            key_code::key_6,
            key_code::key_7,
            key_code::key_8,
            key_code::key_9,
        };
        if (virtual_key >= 'A' && virtual_key <= 'Z')
            return letters[virtual_key - 'A'];
        if (virtual_key >= '0' && virtual_key <= '9')
            return digits[virtual_key - '0'];
        return key_code::none;
    }

    // platform 가상 키를 key_code로/에서 옮긴다.
    // 영문자·숫자는 공통 이름 키다. 그 밖의 값은 Win32 가상 키 코드다.
    [[nodiscard]] constexpr key_code platform_key_code(const std::uint32_t virtual_key) noexcept
    {
        if (const key_code named { alphanumeric_key_code(virtual_key) }; named != key_code::none)
            return named;
        return static_cast<key_code>(static_cast<std::uint32_t>(key_code::first_platform_key) + virtual_key);
    }

    // 영문자·숫자 이름 키는 종전 VK 값을 돌려준다. 나머지 이름 키는 0이다.
    [[nodiscard]] constexpr std::uint32_t platform_key_of(const key_code key) noexcept
    {
        for (std::uint32_t virtual_key = 'A'; virtual_key <= 'Z'; ++virtual_key)
            if (alphanumeric_key_code(virtual_key) == key)
                return virtual_key;
        for (std::uint32_t virtual_key = '0'; virtual_key <= '9'; ++virtual_key)
            if (alphanumeric_key_code(virtual_key) == key)
                return virtual_key;
        const auto value { static_cast<std::uint32_t>(key) };
        const auto first { static_cast<std::uint32_t>(key_code::first_platform_key) };
        return value >= first ? value - first : 0u;
    }

    // 키 조합이다 — 명령의 단축키(`app_command::shortcut`)와 element가 스스로 쓰는 키(`ui_element::key_hints`)가 쓴다.
    //  - `control`은 주 단축키다. 주 단축키가 Command인 플랫폼(macOS)에서는 Command다 (`ui_platform::command_key_shortcuts`).
    struct key_chord
    {
        key_code key { key_code::none };
        bool control { false };
        bool shift { false };
        bool alt { false };
        [[nodiscard]] bool operator==(const key_chord&) const = default;
    };

    struct key_pressed_event
    {
        key_code key { key_code::none };
        bool control { false };
        bool shift { false };
        bool alt { false };
        // 누르고 있는 동안의 자동 반복이다.
        // 한 번만 반응할 단축키(창 전환 등)가 거른다.
        bool repeat { false };
        // UI thread가 게시 시점에 기록한 시각이다.
        // Tab이 초점을 텍스트 박스로 옮기면 이 값이 caret 깜빡임의 위상 기준이
        // 된다 — controller는 시계를 조회하지 않아 test가 결정적이다
        // (포인터 이벤트의 time과 같은 규칙이다).
        std::chrono::steady_clock::time_point time {};
        // 이 키를 나른 표면이다 (표면 표식의 통상 규칙 — 비면 주 창이다).
        //
        // **초점이 없을 때의 시작 표면**으로만 쓴다. Tab이 어느 tree에서 돌지,
        // Enter의 기본 버튼과 Esc의 가둠을 어느 tree에서 찾을지가 그것이다.
        //  - popup은 keyboard focus를 받지 못해 **앵커 창이 키를 나른다.** 그래서
        //    이 값이 초점의 표면과 다른 것이 popup에서는 정상이고, 검문으로 쓰면
        //    popup 안 텍스트 칸과 메뉴 탐색이 함께 죽는다. 논리 초점이 있으면
        //    그것이 이긴다 (key-surface-routing-design.md).
        std::u8string surface {};
        // 물리 수정키와 편집 의미를 갈라 둔다. 비어 있으면 기존 Windows 규칙인
        // Control을 쓴다. 다른 플랫폼의 입력 뒷단은 각 역할을 명시한다:
        // 예를 들어 macOS는 Command를 주 단축키, Option을 낱말 이동으로 보낸다.
        std::optional<bool> primary_shortcut {};
        std::optional<bool> word_navigation {};
        // Windows 키·Command 키다.
        bool meta { false };
        // 0이 아니면 처리한 뒤 "누가 받았는가"를 플랫폼에 돌려줄 표다 (`run_ui_input_pump`의 `report_key`).
        // Win32가 Alt 조합에 단다 — 받은 조합이면 뒤따르는 `WM_SYSCHAR`·`WM_SYSKEYUP`을 기본 처리(경고음·메뉴
        // 모드)에 넘기지 않으려는 것이다. 처리는 input thread의 일이라 UI thread는 이 표로 답을 기다린다.
        // 입력기 연결도 이 답을 쓴다. 키의 결과가 앱에 닿기 전에 시작한 조합을 앱이 바꾼 글로 보고 버리지 않는다.
        std::uint64_t report_ticket { 0 };

        // Shift를 뺀 수정자가 하나라도 눌렸는가. 눌렸으면 그 키는 앱 단축키라
        // 실행 키·기본 버튼·단계 키가 가로채지 않는다 — 물리 키와 역할 중 어느 쪽으로
        // 알려도 같은 판정이 되게 한곳에 둔다.
        [[nodiscard]] bool shortcut_modifier_down() const noexcept
        {
            return control || alt || meta || primary_shortcut_down();
        }

        [[nodiscard]] bool primary_shortcut_down() const noexcept
        {
            return primary_shortcut.value_or(control);
        }

        // 주 단축키를 맡지 않은 Meta가 눌렸는가. Windows 키, 주 역할을 Ctrl이 맡는데 함께 눌린 Command가 그것이다.
        //  - macOS는 Command를 주 단축키이자 `meta`로 싣는다. Meta가 눌리면 키를 흘리는 element는 `meta` 대신 이것을 봐야
        //    Command+A 같은 주 단축키가 닿는다 (`commands`의 조합 판정과 같은 규칙이다).
        [[nodiscard]] bool non_primary_meta_down() const noexcept
        {
            return meta && (primary_shortcut_down() == false || control);
        }

        [[nodiscard]] bool word_navigation_down() const noexcept
        {
            return word_navigation.value_or(control);
        }
    };

    // WM_CHAR가 만드는 문자 입력이다.
    // 텍스트 박스에 초점이 있을 때만 소비되고 그 밖에는 무시된다.
    // backspace는 U+0008로 온다.
    struct character_typed_event
    {
        char32_t character { 0 };
        // 문자가 들어온 시각이다 (키 이벤트의 `time`과 같은 규칙).
        //
        // 상호작용 상태 기계는 **시계를 조회하지 않는다** — 그래야 test가 시간을
        // 손으로 정할 수 있다. 그래서 "연달아 친 글자"처럼 시간이 필요한 판정은
        // 이 값으로만 잴 수 있다.
        std::chrono::steady_clock::time_point time {};
        // 0이 아니면 처리한 뒤 플랫폼에 돌려줄 표다 (`key_pressed_event::report_ticket`과 같은 규칙이고 같은 알림으로 간다).
        // 입력기 연결이 이 글자의 결과가 앱에 닿았는지 아는 데 쓴다.
        std::uint64_t report_ticket { 0 };
    };

    // 보조 기술이 논리 초점을 이 요소로 옮겨 달라고 청한다 (UIA의 SetFocus).
    // **좌표가 없는 유일한 입력 이벤트다** — 옮기는 것이 자리가 아니라 초점이라서다.
    // 그래서 이벤트가 요소를 이름으로 말하는 유일한 자리이기도 하다 (정체성 어휘가
    // `ui_element_id.h`로 나온 이유다 — accessibility-action-design.md).
    //  - 초점은 tree가 아니라 입력 상태라 UI thread가 직접 세울 수 없다. 실행
    //    (액션)은 표면이 그 자리에서 하고 초점만 이 길로 온다.
    struct access_focus_event
    {
        ui_element_id target {};
        std::u8string surface {};
        std::chrono::steady_clock::time_point time {};
    };

    // 표면에서 보이는 자리가 줄었다 (휴대폰의 소프트 키보드가 올라왔다).
    // 초점이 그 표면에 있으면 다시 드러내 달라는 뜻이다 — 키보드로 옮긴 초점의 자동 스크롤
    // (`interaction_policy::on_focus_moved`)과 같은 길을 탄다. 눌러서 잡은 초점도 드러낸다.
    // 눌렀을 때는 보이던 칸이 키보드 밑으로 들어갔을 수 있어서다.
    //  - 플랫폼은 줄어든 크기로 다시 지은 frame이 온 뒤에 보낸다. 그래야 줄어든 창으로 잰다.
    struct focus_reveal_event
    {
        std::u8string surface {};
    };

    // UI thread에서만 실행할 수 있는 창 명령이다.
    // 창 조작은 앱 상태가 아니므로 logic을 거치지 않는다.
    enum class ui_command
    {
        window_minimize,
        window_toggle_maximize,
        // 주 창을 테두리 없는 전체 화면으로 넣고 뺀다.
        // 최대화와 **다른 상태다**: 작업 표시줄 위까지 모니터를 덮고, 크기 조절
        // 가장자리도 캡션 끌기 띠도 그동안 없다. 앱은 이 명령만 내고, 어느 모니터를
        // 덮을지·나올 때 어디로 돌아갈지는 UI thread가 든다
        // (docs/concepts/window.md).
        //  - 주 창에만 듣는다. 보조 창(소유된 창·독립 창)은 대상이 아니다 — 화면을 덮는 창이 여럿이면 어느 것이 덮는지가
        //    앱 상태 밖에서 갈린다 (multi-window-design.md).
        window_toggle_fullscreen,
        window_close,
        // 초점 텍스트 칸의 터치 편집 메뉴다. 지원하는 host만 실행한다 (Android, iOS).
        text_edit_menu,
        // 앱을 끝낸다. 주 창의 닫힘을 앱이 받아 가도(`ui_frame::close`) 이 명령은 그 훅을 거치지 않는다.
        //  - `window_close`는 주 창을 닫자는 **요청**이라 훅이 있으면 훅으로 간다. 훅을 단 앱이 정말로 끝낼 때
        //    이것을 낸다 (multi-window-design.md).
        application_exit,
        // 토스트의 단추로 초점을 옮긴다. 창 조작이 아니라 입력 명령이다 (docs/info-bar-design.md).
        //  - interaction_controller가 입력을 처리하며 내는 액션(정책의 키 처리, tree의 누름)과, 시간이 차거나 새 tree를 받거나
        //    입력이 유실돼 내는 액션에서 받아 쓰고 UI thread로 넘기지 않는다. `app_host::post_ui_command`와 플랫폼이 UI
        //    thread에서 바로 실행하는 액션(tray 메뉴 등)에 실은 것은 controller를 거치지 않아 아무 일도 하지 않는다.
        //  - 이벤트 하나의 처리(`interaction_controller::process`)는 누름·뗌·키처럼 그 이벤트가 바로 부른 액션에서만 받는다. 뒤에
        //    잇는 액션(머무름, hover 영역, 초점을 떠난 가지, `interaction_policy::on_focus_moved`)과 떠 있는 tooltip 안의 단추가
        //    돌려준 것은 받지 않아 아무 일도 하지 않는다.
        focus_toasts,
    };

    // UI thread에서 실행해야 하는 **앱 정의** 명령이다 (파일 dialog, 클립보드 밖의 shell 실행 등).
    // 라이브러리는 command 값을 해석하지 않고 앱의
    // `app_delegate::execute_app_ui_command`에 그대로 넘긴다.
    // 인자가 필요한 명령(외부 열기 경로 등)은 `argument`에 싣는다.
    struct app_ui_command
    {
        std::uint32_t command { 0 };
        std::u8string argument {};

        [[nodiscard]] bool operator==(const app_ui_command&) const noexcept = default;
    };

    // 텍스트 입력 대상의 불투명 식별자다.
    // 앱이 값을 정의하고 interaction policy가 element kind를 이 값으로 옮긴다.
    // 라이브러리는 값을 해석하지 않는다.
    enum class text_input_target : std::uint32_t
    {
        none = 0,
    };

    // 초점을 가진 텍스트 박스의 선택 글을 클립보드에 넣는다.
    // 글은 입력 thread가 tree에서 읽어 담고, 실제 클립보드 접근은 UI thread의 몫이다.
    struct text_cut_snapshot
    {
        text_input_target target {};
        std::uint64_t request_id {};
        // 잘라내기를 누른 때의 초안 판본이다 (`text_input_view::edit_revision`). 0이면 뷰가 판본을 싣지 않은 것이라
        // `apply_text_edit`이 글과 선택만 견준다.
        std::uint64_t revision {};
        std::size_t caret {};
        std::size_t anchor {};
        std::u8string original {};
    };

    struct clipboard_copy_request
    {
        std::u8string text {};
        std::shared_ptr<const text_cut_snapshot> cut {};

        [[nodiscard]] bool operator==(const clipboard_copy_request&) const noexcept = default;
    };

    // 붙여넣기 한 번이 받는 글의 기본 상한이다 (UTF-16 코드 단위 수, 줄 끝 CRLF는 둘이다). 넘는 글은 일부만 넣지 않고
    // 통째로 받지 않는다.
    //  - 클립보드의 크기는 다른 프로세스가 정하고 붙여넣기는 UI thread에서 글을 옮겨 담는다. 긴 로그·문서·자료는 들어오고,
    //    잘못 복사한 수백 MB가 앱을 멈추지 않는 크기다.
    //  - 네 플랫폼의 클립보드 글이 모두 이 단위로 길이를 답할 수 있어 UTF-16으로 센다.
    inline constexpr std::size_t default_max_paste_units { 1024u * 1024u };
    // 상한을 두지 않는다.
    inline constexpr std::size_t unlimited_paste_units { std::numeric_limits<std::size_t>::max() };

    // 한 줄 칸에 붙여 넣는 글을 끊는 글자다 (CR, LF, 탭). 탭은 칸 사이를 옮기는 글자라 줄 바꿈처럼 본다.
    //  - UTF-8의 바이트와 UTF-16의 코드 단위에 그대로 물을 수 있다.
    [[nodiscard]] constexpr bool ends_single_line_paste(const char32_t unit) noexcept
    {
        return unit == U'\r' || unit == U'\n' || unit == U'\t';
    }

    // 한 줄 칸에 붙여 넣는 글이다. `text`에서 처음 끊는 글자 앞까지이고, 첫 글자부터 끊는 글자면 비었다.
    //  - 같은 클립보드가 플랫폼마다 다른 글이 되지 않게 한 곳에 둔다. 끝에 줄 바꿈이 붙은 암호와 토큰은 그 줄 바꿈 없이 들어간다.
    //  - 여러 줄 칸(`clipboard_paste_request::multiline`)의 글에는 쓰지 않는다.
    //  - 네 플랫폼(Windows·macOS·iOS·Android)의 붙여넣기가 모두 따른다.
    [[nodiscard]] constexpr std::u8string_view single_line_paste_text(const std::u8string_view text) noexcept
    {
        std::size_t end { 0 };
        while (end < text.size() && ends_single_line_paste(static_cast<char32_t>(text[end])) == false)
            ++end;
        return text.substr(0, end);
    }

    // 클립보드의 글을 그 텍스트 박스에 넣으라는 요청이다.
    // UI thread가 클립보드를 읽어 대상 target의 insert 메시지를 앱 경계에서 만들어 logic에 보낸다.
    struct clipboard_paste_request
    {
        text_input_target target { text_input_target::none };
        // 참이면 줄바꿈과 탭을 포함한 글을 자르지 않는다. 거짓이면 `single_line_paste_text`의 글만 넣는다.
        bool multiline { false };
        // 이 붙여넣기의 상한이다 (`default_max_paste_units`와 같은 단위). 비면 `interaction_policy::paste_limit_of`가 정한다.
        //  - 거절된 붙여넣기를 앱이 그래도 받으려 할 때 올려 `app_host::post_clipboard_request`에 넣는다.
        std::optional<std::size_t> max_units {};

        [[nodiscard]] bool operator==(const clipboard_paste_request&) const noexcept = default;
    };

    // 붙여넣으려던 글이 상한을 넘어 아무것도 넣지 않았다 (`app_delegate::make_paste_rejected_message`).
    struct clipboard_paste_rejection
    {
        text_input_target target { text_input_target::none };
        bool multiline { false };
        // 넣으려던 글의 길이와 그때의 상한이다 (UTF-16 코드 단위 수). 한 줄 칸은 첫 줄의 길이다.
        std::size_t units { 0 };
        std::size_t max_units { 0 };

        [[nodiscard]] bool operator==(const clipboard_paste_rejection&) const noexcept = default;
    };

    // 파일 목록을 클립보드에 넣는 뜻이다 (탐색기의 잘라내기·복사와 같은 규약).
    enum class file_clipboard_intent
    {
        copy,
        cut,
    };

    // 파일·폴더 절대 경로 목록을 클립보드에 넣는다 (OS 파일 관리자와 주고받는 잘라내기·복사).
    // 실제 클립보드 접근은 UI thread의 몫이다 — 이 요청을 액션으로 돌려주거나 logic thread에서
    // `app_host::post_clipboard_request`로 넣는다 (file-clipboard-design.md).
    //  - 경로는 UTF-8 절대 경로다. 하나라도 절대 경로가 아니면 아무것도 넣지 않는다.
    //  - **빈 목록은 클립보드를 비운다.** 잘라 둔 항목을 붙여 넣어 옮긴 뒤 같은 항목이 다시 붙지 않게 하는
    //    자리다 (탐색기도 잘라내기를 붙여 넣으면 클립보드를 비운다).
    //  - 파일을 옮기거나 지우지 않는다. 잘라내기는 받는 쪽에 "옮겨 달라"는 뜻만 싣는다.
    //  - 지원하지 않는 플랫폼(Android)에서는 아무 일도 없다.
    struct clipboard_files_copy_request
    {
        std::vector<std::u8string> paths {};
        file_clipboard_intent intent { file_clipboard_intent::copy };
        // 클립보드가 이 번호일 때만 쓴다 (`file_clipboard_content::sequence`·`clipboard_change::sequence`).
        //  - 잘라 온 것을 옮긴 뒤 비울 때 쓴다. 옮기는 사이 사용자가 다른 것을 복사했으면 번호가 달라져 그것을 지우지
        //    않는다.
        //  - 비어 있으면 언제나 쓴다.
        std::optional<std::uint32_t> expected_sequence {};

        [[nodiscard]] bool operator==(const clipboard_files_copy_request&) const noexcept = default;
    };

    // 클립보드의 파일 목록을 읽어 앱 메시지로 돌려 달라는 요청이다.
    // UI thread가 읽어 `app_delegate::make_file_clipboard_message`로 지은 메시지를 app inbox에 넣는다.
    struct clipboard_files_paste_request
    {
        // 요청을 가르는 앱 정의 표식이다 (어느 폴더에 붙여 넣으려던 것인가). 답에 그대로 실린다.
        std::uint32_t tag { 0 };

        [[nodiscard]] bool operator==(const clipboard_files_paste_request&) const noexcept = default;
    };

    // 클립보드에서 읽은 파일 목록이다 (`clipboard_files_paste_request`의 답).
    struct file_clipboard_content
    {
        // UTF-8 절대 경로다. 파일 목록이 없거나(글만 든 클립보드) 읽지 못하면 비어 있다.
        std::vector<std::u8string> paths {};
        // 넣은 쪽의 뜻이다. 뜻이 실려 있지 않으면 복사로 본다 (Win32 `Preferred DropEffect`가 없을 때).
        file_clipboard_intent intent { file_clipboard_intent::copy };
        // 이 플랫폼이 파일 클립보드를 다루는가. 거짓이면 `paths`는 늘 비어 있다 (Android).
        bool supported { true };
        // 요청의 표식이다.
        std::uint32_t tag { 0 };
        // 읽은 순간의 클립보드 번호다 (Win32 `GetClipboardSequenceNumber`). 붙여 넣어 옮긴 뒤 클립보드를 비울 때
        // `clipboard_files_copy_request::expected_sequence`로 돌려준다. 지원하지 않는 플랫폼은 0이다.
        std::uint32_t sequence { 0 };
        // Win32에서 파일 목록이 있었지만 전부 읽지 못했다. 일부만 옮기지 않도록 paths는 비우고 intent는 copy로 둔다.
        //  - 이때는 붙여넣거나 클립보드를 비우지 않는다. 파일이 없는 정상 응답과는 이 값으로 구별한다.
        bool incomplete { false };

        [[nodiscard]] bool operator==(const file_clipboard_content&) const noexcept = default;
    };

    // 클립보드의 내용이 바뀌었다 (이 앱이 넣은 것도 포함, `app_delegate::make_clipboard_changed_message`).
    // 앱이 잘라 둔 항목의 표시를 거둘 때를 아는 근거다 — 다른 프로그램이 클립보드를 가져갔으면 `owned`가 거짓이다.
    struct clipboard_change
    {
        // 지금 클립보드의 임자가 이 앱의 창인가 (Win32 `GetClipboardOwner`).
        bool owned { false };
        // 클립보드가 바뀔 때마다 느는 번호다 (Win32 `GetClipboardSequenceNumber`). 앞뒤 알림을 가른다.
        std::uint32_t sequence { 0 };
        // 지금 클립보드에 파일 목록이 있는가 (Win32 `CF_HDROP`).
        //  - `owned`만으로는 잘라 둔 파일이 남았는지 모른다. 같은 앱이 글을 복사하거나 클립보드를 비워도 임자는 이
        //    앱이다. 잘라 둔 표시는 `owned && has_files`이고 번호가 자기가 넣은 뒤의 것일 때만 남긴다.
        bool has_files { false };
        // 지금 클립보드에 그림이 있는가 (Win32 등록 형식 "PNG"나 `CF_DIB`, image-clipboard-design.md).
        //  - `CF_BITMAP`만 넣은 앱도 OS가 `CF_DIB`를 지어 주므로 참이다. "그림 붙여넣기" 단추를 켜고 끄는 근거다.
        bool has_image { false };

        [[nodiscard]] bool operator==(const clipboard_change&) const noexcept = default;
    };

    // 클립보드에서 읽은 그림 바이트의 꼴이다 (`clipboard_data::image_format`).
    enum class clipboard_image_format
    {
        // 그림이 없다.
        none,
        // 그림 파일 바이트다 (Win32 "PNG", Android의 image/* 내용). `decode_image_bytes`가 푼다.
        encoded,
        // Windows DIB다 (`CF_DIBV5`·`CF_DIB`, 파일 머리 없음). `decode_clipboard_image`가 코덱 없이 옮긴다.
        dib,
    };

    // 글과 그림을 **한 클립에** 넣는다 (image-clipboard-design.md). 하나씩 넣으면 뒤의 것이 앞의 것을 지운다.
    // 실제 클립보드 접근은 UI thread의 몫이다 — logic thread에서 `app_host::post_clipboard_request`로 넣는다.
    //  - 빈 칸의 형식은 넣지 않고, 모두 비면 아무 일도 없다. 넣은 결과는 돌아오지 않는다 (글·파일 복사와 같다).
    //  - Win32는 "PNG", `CF_DIBV5`, "HTML Format", `CF_UNICODETEXT` 순으로 넣고, 하나라도 실패하면 넣은 것도 거둔다.
    //  - 그림을 넣지 못하는 플랫폼(Android)은 글과 HTML 칸만 넣는다 (`ui_platform_capabilities::clipboard_image_copy`).
    struct clipboard_data_copy_request
    {
        std::u8string text {};
        // 그림이다. Win32는 `CF_DIBV5`(곱하지 않은 알파, 아래에서 위로)로 넣는다. 비면 그림 형식이 없다.
        ui_image image {};
        // 앱이 미리 지은 PNG(`encode_png`)다. `image`가 있을 때만 Win32 "PNG" 형식으로 그대로 넣는다.
        //  - 창 계층은 인코더를 링크하지 않는다. PNG를 원하는 앱만 logic thread에서 짓는다.
        //  - 앞 8바이트가 PNG 서명이 아니면 버린다.
        std::vector<std::uint8_t> png {};
        // 조각 HTML(UTF-8, 문서 머리 없음)이다 (`rich_text_to_html`, docs/rich-edit-exchange-design.md). 비면 HTML 형식을 넣지 않는다.
        //  - Win32는 "HTML Format"(CF_HTML 머리를 붙인 블록), Android는 `ClipData.newHtmlText`로 글과 한 항목에 넣는다.
        std::u8string html {};

        // 그림은 같은 값(같은 backing)인가로 견준다.
        [[nodiscard]] bool operator==(const clipboard_data_copy_request& other) const noexcept;
    };

    // 클립보드의 글과 그림을 함께 읽어 앱 메시지로 돌려 달라는 요청이다.
    // UI thread가 한 번 열어 읽고 `app_delegate::make_clipboard_data_message`로 지은 메시지를 app inbox에 넣는다.
    struct clipboard_data_paste_request
    {
        // 요청을 가르는 앱 정의 표식이다. 답에 그대로 실린다.
        std::uint32_t tag { 0 };
        // 글(`clipboard_data::text`)의 상한이다 (`default_max_paste_units`와 같은 단위). 상한을 넘는 글을 직접 처리하려는
        // 앱이 올리거나 `unlimited_paste_units`를 적는다.
        std::size_t max_units { default_max_paste_units };

        [[nodiscard]] bool operator==(const clipboard_data_paste_request&) const noexcept = default;
    };

    // `clipboard_data_paste_request`의 답이다. 그림은 풀지 않은 바이트로 온다 (`decode_clipboard_image`가 logic thread에서 푼다).
    // 그림이 없어도, 읽지 못해도 답은 온다.
    struct clipboard_data
    {
        // 줄바꿈과 탭을 지킨다. 없으면 비었다. 텍스트 칸 붙여넣기와 달리 파일 경로로 대신하지 않는다.
        std::u8string text {};
        clipboard_image_format image_format { clipboard_image_format::none };
        // 앱 메시지로 옮겨도 복사되지 않게 공유한다. `image_too_large`면 비었다.
        std::shared_ptr<const std::vector<std::uint8_t>> image {};
        // 그림은 있으나 `max_clipboard_image_bytes`(256 MiB)를 넘어 복사하지 않았다.
        //  - macOS·iOS는 PNG가 아닌 그림을 PNG로 옮긴다. 옮길 그림이 64 M 픽셀을 넘어도 풀지 않고 이것이 참이다.
        bool image_too_large { false };
        // 요청의 표식이다.
        std::uint32_t tag { 0 };
        // 읽은 순간의 클립보드 번호다 (Win32 `GetClipboardSequenceNumber`). Android는 0이다.
        std::uint32_t sequence { 0 };
        // 클립의 HTML 조각이다 (Win32 "HTML Format"의 조각, Android 항목의 `getHtmlText`). 비면 없었거나 읽지 못했다.
        //  - 거르지 않은 남의 HTML이다. 서식으로 읽을 때는 `rich_text_from_html`이 거른다.
        std::u8string html {};
        // 글이 요청의 `max_units`를 넘어 받지 않았다. `text`와 `html`은 비었다 (서식 조각만 넣는 일도 없게 한다).
        bool text_too_large { false };
        // `text_too_large`일 때 그 글의 길이다 (UTF-16 코드 단위 수).
        std::size_t text_units { 0 };

        [[nodiscard]] bool operator==(const clipboard_data&) const noexcept = default;
    };

    inline bool clipboard_data_copy_request::operator==(const clipboard_data_copy_request& other) const noexcept
    {
        return text == other.text && image.backing() == other.image.backing() && image.width() == other.image.width() && image.height() == other.image.height() && png == other.png
            && html == other.html;
    }

    // UI thread만 다룰 수 있는 클립보드 요청이다.
    //  - 여러 형식 요청(`clipboard_data_*`)은 `input_action`에 없다. 그림은 앱 상태라 logic thread가 쥐고 넣는다.
    using clipboard_request = std::variant<clipboard_copy_request, clipboard_paste_request, clipboard_files_copy_request, clipboard_files_paste_request,
        clipboard_data_copy_request, clipboard_data_paste_request>;

    // 지금 화면을 파일로 남긴다 (무손실 WebP).
    //
    // 클립보드 요청과 같은 갈래다 — UI thread만 할 수 있고 인자를 나른다. 앱
    // 상태가 아니므로 logic을 거치지 않는다.
    //  - 화면을 긁지 않고 그리기와 **같은 길**을 raster로 한 번 더 태운다. 창이
    //    가려져 있거나 최소화되어 있어도, 다른 desktop에 있어도 같은 그림이다.
    //  - Windows의 caption은 남기는 때의 창 활성 상태로 그린다. 활성이 아닌 창의 그림은 제목과 창 단추가 흐리고,
    //    활성화한 적 없는 창도 그렇다 (docs/caption-button-design.md).
    //  - 웹뷰는 합성이 우리 아래에 얹는 층이라 담기지 않는다.
    //  - 저장하지 못하면 `app_delegate::on_runtime_failure`가 이 경로와 함께 알린다. 성공은 알리지 않는다.
    //  - 남기기와 녹화를 하는 플랫폼인지는 `ui_platform_capabilities::screen_capture`가 말한다. 앱은 거짓이면 그 단추를 감춘다.
    struct capture_request
    {
        // 남길 파일 경로다 (UTF-8). 이미 있으면 덮어쓴다.
        std::u8string path {};
        // 찍을 표면이다. 비면 주 창이다 (보조 창·popup은 자기 id를 준다).
        //  - iOS는 popup을 주 화면 위에 겹쳐 그려 popup만 남기지 않는다. popup id를 주면 그 popup이 서 있는지만 확인하고,
        //    파일에는 주 화면과 떠 있는 popup이 모두 담긴다.
        std::u8string surface {};

        [[nodiscard]] bool operator==(const capture_request&) const noexcept = default;
    };

    enum class record_command
    {
        start,
        stop,
    };

    // 화면을 움직이는 그림으로 남긴다 (애니메이션 WebP).
    //
    // `capture_request`의 여러 장짜리다. 그리는 길도 같다 — 매 frame을 raster로
    // 한 번 더 태워 모으고, 멈출 때 한 번에 인코드한다.
    //  - **상한을 두지 않는다.** 몇 장까지 모을지, 언제 멈출지는 부르는 쪽이 안다.
    //    인코더가 프레임 전부를 한 번에 받으므로 멈출 때까지 메모리에 쌓이고,
    //    한 장이 너비×높이×4바이트다. 오래 켜 두면 그만큼 든다.
    //  - 첫 frame의 크기가 캔버스 크기다. 녹화 중 창 크기가 바뀌면 그 frame들은
    //    담기지 않는다. 멈출 때 파일은 저장하고 흘렸다고 알린다.
    //  - 저장하지 못했거나 frame을 흘렸으면 `app_delegate::on_runtime_failure`가 시작할 때의 경로와 함께 알린다.
    struct record_request
    {
        record_command command { record_command::start };
        // `start`일 때 남길 파일 경로다 (UTF-8). 이미 있으면 덮어쓴다.
        std::u8string path {};
        // 찍을 표면이다. 비면 주 창이다.
        //  - iOS는 이 값을 보지 않는다. 늘 주 화면과 겹친 popup을 함께 녹화하고, 녹화는 한 번에 하나다.
        std::u8string surface {};

        [[nodiscard]] bool operator==(const record_request&) const noexcept = default;
    };

    // 화면 남기기와 녹화는 같은 UI thread 큐로 간다. 입력 훅이 끝난 뒤에도 인자를 잃지 않는다.
    using capture_command = std::variant<capture_request, record_request>;

    // 플랫폼 햅틱(짧은 진동) 하나의 뜻이다 (device-request-design.md).
    // 진동의 모양은 플랫폼이 고른다. 사용자가 시스템에서 진동·터치 피드백을 껐으면 조용하다.
    enum class haptic_feedback
    {
        // 길게 눌러 메뉴가 열렸다.
        long_press,
        // 끌기를 시작했다.
        drag_start,
        // 경계·눈금에 닿았다 (끝에 닿음, 값이 한 칸 넘어감, 쪽이 넘어감).
        tick,
        // 동작이 받아들여졌다.
        confirm,
        // 동작이 거절됐다.
        reject,
    };

    // 햅틱을 한 번 낸다.
    // 앱 상태가 아니고 UI thread의 일도 아니라 logic을 거치지 않는다 — 플랫폼 host가 꽂은 출력
    // (`app_host::config::haptic`)으로 곧장 간다. 출력이 없는 플랫폼(Windows)에서는 아무 일도 없다.
    //  - element 액션이 다른 액션과 함께 돌려줄 수 있다 (끌기 손잡이가 눈금을 넘을 때 등).
    //  - logic thread나 그 밖의 thread에서는 `app_host::perform_haptic`을 부른다.
    struct haptic_request
    {
        haptic_feedback feedback { haptic_feedback::long_press };

        [[nodiscard]] bool operator==(const haptic_request&) const noexcept = default;
    };

    // element 액션과 interaction controller가 돌려주는 후속 조치다.
    // 액션은 상태를 직접 바꾸지 않고 이 메시지를 반환만 한다.
    // 앱 메시지는 `app_message`에 담겨 다니고 앱이 경계에서 복원한다.
    using input_action = std::variant<std::monostate, app_message, ui_command, app_ui_command, clipboard_copy_request, clipboard_paste_request, capture_request, record_request, haptic_request,
        clipboard_files_copy_request, clipboard_files_paste_request>;

    // 보조 기술이 요소를 눌렀다 (UIA Invoke·Toggle·Select).
    // 마우스 클릭처럼 정책 훅(`interaction_policy::on_click`)을 부른 뒤 액션을 낸다. 표면이 액션을 따로 배분하면 훅과 액션의
    // 앞뒤가 스케줄링에 달린다 — 그래서 액션을 함께 싣고 input thread의 한 길로 보낸다. 정책은 input thread의 것이다.
    //  - Tab의 자리가 아닌 요소도 부른다. 그런 요소는 초점이 서지 않아, 앱이 초점으로 대신 알 길이 없다.
    //  - 그 요소가 지금 tree에 없거나 비활성이면 훅은 부르지 않고 액션만 낸다.
    struct access_click_event
    {
        ui_element_id target {};
        std::u8string surface {};
        std::chrono::steady_clock::time_point time {};
        std::vector<input_action> actions {};
    };

    using raw_input_event
        = std::variant<pointer_moved_event, pointer_pressed_event, pointer_released_event, pointer_left_event, surface_focus_lost_event, surface_focus_gained_event, mouse_wheel_event,
            file_drag_entered_event, file_drag_moved_event, file_drag_left_event, key_pressed_event, character_typed_event, access_focus_event, pointer_cancelled_event, focus_reveal_event,
            access_click_event>;

    // intent 하나를 액션 값으로 싸는 도우미다.
    // `input_action { app_message { intent {} } }` 3중 중첩을 대신한다.
    template<typename intent_type>
    [[nodiscard]] input_action make_app_action(intent_type intent)
    {
        return input_action { app_message { std::move(intent) } };
    }

    // 휠 한 눈금이 움직이는 논리 픽셀이다.
    inline constexpr float input_wheel_scroll_step { 48.0f };
}

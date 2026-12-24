#pragma once

namespace luil {
    // 앱이 도는 화면의 형태다.
    enum class ui_form_factor
    {
        // 창을 띄우고 마우스·키보드가 기본인 데스크톱이다 (Windows).
        desktop,
        // 화면 하나를 앱이 덮고 터치가 기본인 휴대폰·태블릿이다 (Android).
        mobile,
    };

    // 플랫폼이 실제로 해 주는 기능이다 (device-request-design.md).
    // 앱의 요청(`ui_frame::device`·`ui_frame::webviews`·`capture_request` 따위)은 어느 플랫폼에서나 실을 수 있고, 하지 못하는
    // 플랫폼은 그 일을 하지 않는다. 앱은 이것으로 그 기능의 단추와 설정 항목을 화면에 둘지 고른다.
    //  - 기본값이 거짓인 칸은 플랫폼 host가 할 수 있는 것만 켠다.
    //  - 창과 표면의 넷(`webviews`·`screen_capture`·`topmost`·`fullscreen`)은 기본값이 참이고 하지 못하는 host가 끈다. 값을
    //    적지 않은 host가 되는 기능을 안 된다고 말하지 않게 한다.
    struct ui_platform_capabilities
    {
        // 화면 방향을 요청할 수 있다 (`device_request::orientation`).
        bool screen_orientation { false };
        // 시스템 막대를 숨기고 컷아웃 밑까지 그릴 수 있다 (`device_request::system_bars`, `draw_under_cutout`).
        bool system_bars { false };
        // 볼륨 키를 앱이 받을 수 있다 (`device_request::volume_keys`).
        bool volume_keys { false };
        // 햅틱을 낼 수 있다 (`haptic_request`, `app_host::perform_haptic`). iOS는 기기에 진동 장치가 있을 때만 참이다
        // (iPhone 참, iPad 거짓) — 앱은 거짓이면 "길게 누를 때 진동" 같은 설정을 감춘다. 사용자가 시스템에서 진동을
        // 껐으면 참이어도 요청이 조용하다. 거짓인 플랫폼도 요청은 받고 아무 일도 하지 않는다.
        bool haptics { false };
        // 작업 표시줄 단추에 진행률과 오버레이를 걸 수 있다 (`ui_frame::taskbar`, `ui_window::taskbar`). 참은 이 프로세스가
        // 요청을 셸에 낼 수 있다는 뜻이다 — 단추가 실제로 섰는지는 `win32::taskbar_report`(Win32·macOS)가 말한다.
        //  - Win32와 macOS(Dock 타일과 Dock 메뉴)가 참이다. Android·iOS는 거짓이다.
        //  - 점프 목록(`taskbar_request::jump_list`)도 이 값을 따른다. 목록이 셸에 닿았는지는 `win32::jump_list_report`(Win32·macOS)가 말한다.
        bool taskbar { false };
        // OS 알림을 올릴 수 있다 (`show_notification`). Windows는 앱 식별이 서고 알림 개체를 얻었을 때 참이다. 사용자가
        // 알림을 껐는지는 `notification_status`가 말한다.
        bool notifications { false };
        // 그림을 클립보드에 넣을 수 있다 (`clipboard_data_copy_request::image`, image-clipboard-design.md). Win32·macOS·iOS가 참이다.
        // 거짓인 플랫폼(Android)은 글 칸만 넣으므로 앱이 "그림 복사"를 감춘다. 읽기는 모든 플랫폼이 한다.
        bool clipboard_image_copy { false };
        // 알림 영역에 아이콘을 세울 수 있다 (`ui_frame::tray`, tray-icon-design.md). Win32에서 주 창이 섰으면 참이다.
        // 탐색기가 아직 없어도 참이고, 아이콘이 실제로 섰는지는 `win32::tray_report`(Win32·macOS)가 말한다.
        //  - macOS도 참이다 (메뉴 막대의 상태 항목). Android·iOS는 거짓이다.
        bool tray { false };
        // 앱이 뒤에 있어도 받는 전역 단축키를 걸 수 있다 (`ui_frame::hotkeys`, global-hotkey-design.md). Win32에서 주 창이 섰으면 참이다.
        // 조합이 실제로 걸렸는지는 `win32::hotkey_report`(Win32·macOS)가 항목마다 말한다 (다른 프로그램이 쓰는 조합은 걸리지 않는다).
        //  - macOS도 참이다 (`RegisterEventHotKey`). Android·iOS는 거짓이다.
        bool global_hotkeys { false };
        // 알림 영역 아이콘에 글(`tray_icon::text`)을 보이고, 툴팁과 따로 보조 기술 이름(`tray_icon::accessibility_name`)을
        // 둘 수 있다. macOS(메뉴 막대의 상태 항목)가 참이다.
        //  - 거짓인 플랫폼은 그 칸들을 받고 무시해 그림과 툴팁만 보인다. Win32 알림 영역은 글을 보일 자리가 없고 셸이
        //    툴팁을 이름으로 읽는다. Android·iOS는 `tray`부터 거짓이다.
        bool tray_text { false };
        // popup을 시스템 항목(알림 영역 아이콘)에 붙일 수 있다 (`ui_popup::system_anchor`, popup-system-anchor-design.md).
        //  - macOS가 참이다 (메뉴 막대의 상태 항목). 거짓인 플랫폼(Win32·Android·iOS)은 그런 popup을 만들지 않는다.
        bool system_item_popups { false };
        // 웹뷰를 세울 수 있다 (`ui_frame::webviews`, webview-composition-design.md). 참은 이 실행 파일에 웹뷰 host가 있다는
        // 뜻이다. 웹뷰가 실제로 섰는지는 `creation_failed` 사건이 말한다 (런타임이 없는 기계도 참이다).
        //  - 거짓인 곳은 Android와, 웹뷰나 Direct3D를 뺀 구성(`LUIL_ENABLE_WEBVIEW`·`LUIL_ENABLE_DIRECT3D`)의 Windows다.
        bool webviews { true };
        // 화면을 남기고 녹화할 수 있다 (`capture_request`·`record_request`). Android가 거짓이다.
        //  - 참이어도 요청이 실패할 수 있다. 실패는 `app_delegate::on_runtime_failure`가 `capture_failed`로 알린다.
        bool screen_capture { true };
        // 주 창을 다른 앱의 창 위에 늘 띄울 수 있다 (`ui_frame::topmost`). Windows와 macOS가 한다. Android가 거짓이다.
        //  - iOS는 값을 적지 않아 참이지만 읽지 않는다. 화면 형태(`ui_platform::form_factor`)로 가른다.
        bool topmost { true };
        // 주 창을 전체 화면으로 바꿀 수 있다 (`ui_frame::fullscreen`, `ui_command::window_toggle_fullscreen`,
        // `window_placement::fullscreen`). Windows와 macOS가 한다. Android가 거짓이다. 시스템 막대를 숨기는 것은 `system_bars`다.
        //  - iOS는 값을 적지 않아 참이지만 읽지 않는다. 화면 형태(`ui_platform::form_factor`)로 가른다.
        bool fullscreen { true };
        // `ui_webview::user_data_folder`마다 cookie·저장소·cache를 따로 둔다. **참일 때만 격리를 약속한다.**
        //  - 웹뷰를 세우는 Windows가 참이다.
        //  - macOS 13 이하와 iOS 16 이하의 WKWebView는 자리를 달리 적어도 저장소 하나를 함께 쓴다. macOS·iOS host는 값을
        //    적지 않아 어느 판에서나 거짓이다.
        bool webview_profile_isolation { false };

        [[nodiscard]] bool operator==(const ui_platform_capabilities&) const noexcept = default;
    };

    // 플랫폼이 UI에 알리는 성질이다.
    // 앱 host가 시작할 때 한 번 정하고, element와 앱이 읽는다. 앱은 이것으로 화면의 모양을
    // 고른다 — 데스크톱은 caption, 모바일은 앱 바 (app_bar_element).
    struct ui_platform
    {
        ui_form_factor form_factor { ui_form_factor::desktop };
        // 앱이 창의 caption(제목·최소화·최대화·닫기)을 직접 그리는가다.
        // 거짓이면 시스템이 상태 표시줄을 그리고 창 버튼이 없다. 그때 `caption_element`는
        // 자리를 차지하지 않는다 — 앱이 잊고 넣어도 모바일 화면에 데스크톱 chrome이 서지 않는다.
        //  - macOS의 시스템 제목 막대 창도 거짓이다. 그때는 시스템이 제목 막대와 창 단추를 그린다.
        bool window_caption { true };
        // popup 창의 모서리를 OS가 둥글게 잘라 줄 수 있는가다 (Windows 11의 DWM 모서리 선택).
        //  - 거짓이면 모든 popup이 직각과 처음부터의 경계(창 그림자 + 1px 선)로 물러선다. Windows 10 이하와 원격 데스크톱
        //    세션이 그렇다 — 원격 세션은 DWM 효과가 꺼져 둥근 창의 그림자·테두리가 그려지지 않아 경계가 사라진다.
        //  - 원격 연결이 붙고 떨어지면 host가 실행 중에 고쳐 적는다. 앱은 frame을 지을 때 읽는다 (`popup_corner_radius`).
        bool rounded_popup_corners { false };
        // 주 단축키가 Command인 플랫폼이다 (macOS). 단축키 글(`shortcut_label`)을 그 OS의 꼴(⌥⇧⌘ 기호, 수정자 뒤에 키)로 쓴다.
        //  - 조합의 값은 그대로다 (`key_chord::control`이 Command다). `parse_shortcut`은 두 꼴을 모두 읽어 저장한 값은 어느 플랫폼에서나 읽힌다.
        bool command_key_shortcuts { false };
        // 시스템 메뉴가 표준 단축키(Command+H, Option+Command+H, Command+M)를 앱보다 먼저 가져간다. macOS만 참일 수 있다
        // (`macos::application_config::standard_menu_items`). `system_reserved_chord`가 그 조합을 예약으로 답한다.
        bool standard_menu_shortcuts { false };
        ui_platform_capabilities capabilities {};

        [[nodiscard]] bool operator==(const ui_platform&) const noexcept = default;
    };

    // 앱 host가 시작할 때 정한다. 정하지 않으면 데스크톱이다.
    //  - logic thread가 첫 frame을 짓기 전에 정해야 한다. host는 스레드를 세우기 전에 부른다.
    void set_ui_platform(const ui_platform& platform) noexcept;

    // 지금 플랫폼의 성질이다. 어느 thread에서 불러도 된다.
    [[nodiscard]] ui_platform current_ui_platform() noexcept;
}

#pragma once

// 앱이 기기에 바라는 것과 권한의 값이다. `luil/app/app_host.h`가 들인다.

namespace luil {
    // 앱이 바라는 화면 방향이다 (device-request-design.md).
    enum class screen_orientation
    {
        // 시스템을 따른다 — 사용자의 자동 회전 설정과 앱 매니페스트가 정한다.
        system,
        // 세로다. 사용자가 자동 회전을 켰으면 거꾸로 든 세로로도 돈다.
        portrait,
        // 가로다. 사용자가 자동 회전을 켰으면 반대쪽 가로로도 돈다.
        landscape,
        // 이 요청이 처음 실린 순간의 방향에 고정한다. 기기를 돌려도 그대로다.
        //  - 고정한 방향은 요청이 이어지는 동안 그대로다. 다른 값을 실었다가 다시 실으면 그때의
        //    방향을 새로 읽는다.
        current,
    };

    // 시스템 막대(상태 표시줄·내비게이션 막대)의 표시다 (device-request-design.md).
    enum class system_bars_mode
    {
        // 보인다. 안전 영역이 막대를 비킨다.
        visible,
        // 숨긴다 (몰입 모드). 화면 가장자리에서 쓸면 막대가 내용 위에 잠시 나타났다가 다시 숨는다.
        //  - 숨기면 안전 영역이 막대만큼 넓어지고 창 metrics 메시지가 다시 간다. 잠시 나타난 막대는
        //    안전 영역을 바꾸지 않는다 — 쓸 때마다 내용이 튀지 않게.
        immersive,
    };

    // 앱이 기기의 화면·키에 바라는 것이다 (device-request-design.md).
    // 모든 값의 기본은 "플랫폼에 맡긴다"라서, 이 값을 건드리지 않는 앱은 동작이 같다.
    //  - 하지 못하는 플랫폼은 받고 무시한다. 무엇을 하는지는 `ui_platform::capabilities`가 말한다.
    //  - 앱 상태다. 매 frame 지금 바라는 값을 싣고, UI thread가 바뀐 것만 플랫폼에 옮긴다. 마지막
    //    frame의 값이 이긴다. 다른 thread가 바꾸려면 앱 메시지(`app_host::post_app_message`)로 상태를
    //    바꾼다.
    struct device_request
    {
        screen_orientation orientation { screen_orientation::system };
        system_bars_mode system_bars { system_bars_mode::visible };
        // 디스플레이 컷아웃(카메라 구멍)이 덮는 가장자리까지 그린다. 거짓이면 그 자리를 비킨다.
        //  - 막대와 따로 정한다. 몰입 모드에서도 거짓이면 컷아웃 자리는 비어 있고, 가로 화면에서는 막대가
        //    보여도 참이면 옆의 컷아웃 밑까지 그린다.
        bool draw_under_cutout { false };
        // 볼륨 올림·내림 키를 앱이 받는다 (`key_code::volume_up`·`volume_down`). 거짓이면 시스템이 소리 크기를
        // 바꾼다.
        //  - 뒤로 가기(`ui_frame::back`)처럼 받을 화면(쪽을 넘기는 콘텐츠)에 있는 동안만 싣는다.
        //  - 누르고 있으면 자동 반복(`key_pressed_event::repeat`)으로 이어 온다. luil에는 키 뗌 이벤트가 없어
        //    뗌은 앱에 가지 않고 시스템에도 가지 않는다.
        //  - 음소거·미디어·카메라·전원 키는 늘 시스템의 것이다. 앱이 보이지 않게 되면 저절로 시스템에 돌아간다.
        bool volume_keys { false };

        [[nodiscard]] bool operator==(const device_request&) const noexcept = default;
    };

    // 앱이 쓰기 전에 사용자에게 물어야 하는 권한이다 (device-request-design.md).
    enum class app_permission
    {
        // 같은 네트워크(LAN)의 기기에 연결한다 — 집 안 NAS의 SMB나 http. Android 17부터 targetSdk 37 이상인
        // 앱은 이것 없이 로컬 주소로 가는 연결이 막힌다 (`ACCESS_LOCAL_NETWORK`). iOS는 앱이 묻지 않는다 — 처음 로컬
        // 주소에 붙을 때 시스템이 Info.plist의 `NSLocalNetworkUsageDescription`으로 묻고, 앱은 늘 `not_required`를 받는다.
        local_network,
        // OS 알림을 올린다 (os-notification-design.md). Android 13부터 targetSdk 33 이상인 앱은 이것 없이 알림이
        // 보이지 않는다 (`POST_NOTIFICATIONS`). macOS는 처음 한 번 묻는다 (UserNotifications의 허락).
        // Windows는 늘 묻지 않는다. 끈 설정은 `notification_status`가 말한다.
        notifications,
    };

    // 권한의 지금 상태다.
    enum class permission_state
    {
        // 이 플랫폼·이 앱에서는 묻지 않아도 된다 (Windows, Android 16 이하, targetSdk 36 이하, iOS의 로컬 네트워크).
        not_required,
        granted,
        // 아직 받지 못했다 (묻지 않았거나 거절됐다).
        denied,
    };
}

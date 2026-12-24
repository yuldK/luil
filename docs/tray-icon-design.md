# 알림 영역(트레이) 아이콘

작업 표시줄 알림 영역에 앱 아이콘 하나를 세우고, 그림과 툴팁을 바꾸고, 누름·두 번 누름·오른쪽 클릭을 앱에 돌려주는 길이다. 앱은 `ui_frame::tray`에 지금 바라는 아이콘을 싣고, UI thread가 바뀐 것만 `Shell_NotifyIconW`로 옮긴다. 오른쪽 클릭 메뉴는 앱이 준 `menu_config`로 라이브러리가 시스템 메뉴를 띄운다. Win32와 macOS가 하고 Android·iOS는 unsupported다(받고 무시한다. 알림은 [OS 알림](os-notification-design.md)이 맡는다). 공개 형식은 `include/luil/app/tray_icon.h`의 `tray_icon`·`tray_icon_event`·`tray_icon_action`, `ui_frame::tray`, `ui_platform_capabilities::tray`, [window_delegate.h](../include/luil/app/window_delegate.h)의 `tray_status`·`tray_report`·`window_delegate::make_tray_message`다.

[작업 표시줄](taskbar-design.md)과 `TaskbarCreated` 방송(`shell_event::taskbar_created`)을 받는 길, 그림 변환(`icon_from_image`)을 함께 쓴다. 그 문서 결정 6의 숨은 주 창을 대신하는 표시도 이 아이콘이 맡는다.

## 문제

- 알림 영역을 만지는 코드가 없다. `src/`·`include/`·`examples/`·`tests/` 어디에도 `Shell_NotifyIconW`, `NOTIFYICONDATAW`가 없다.
- 앱이 직접 부를 수 없다. `Shell_NotifyIconW`는 콜백을 받을 `HWND`와 창 메시지 번호를 요구한다. 공개 헤더는 `HWND`를 드러내지 않고 창 프로시저 훅도 없다([win32_window.h](../include/luil/win32/win32_window.h)). 주 창의 `WM_APP` 번호는 [window_messages.h](../src/win32/window_messages.h)가 쥔다.
- 탐색기가 다시 뜨면 아이콘이 사라진다. 다시 달려면 `TaskbarCreated` 방송을 받아야 한다. 등록과 UIPI 허용(`allow_shell_events`)은 있지만 [application_window_shell.cpp](../src/win32/application_window_shell.cpp)의 `handle_shell_event`는 `taskbar_button_created`가 아니면 돌아간다.
- 오른쪽 클릭 메뉴를 세울 길이 없다. `ui_popup`은 표면 id 앵커만 있고 화면 좌표 앵커가 없다(`window_screen_anchor`는 `ui_window`의 것이다). popup 창은 `WS_EX_NOACTIVATE`(2640줄)라 다른 앱을 누를 때의 닫힘을 스스로 받지 못한다. 트레이 앱은 주 창을 숨긴(`main_hidden`) 채 메뉴를 띄우는 일이 흔한데, 숨은 창은 앵커가 될 수 없다.
- 그림은 반만 있다. 창 아이콘은 실행 파일 리소스 id(`window_config::icon_resource`, `create()`의 `LoadIconW`)뿐이다. 실행 중 지은 그림은 `make_icon`([icon_from_image.h](../src/win32/icon_from_image.h))이 `HICON`으로 옮기지만 작업 표시줄 오버레이만 쓴다. 알림 영역은 작업 표시줄의 테마(`SystemUsesLightTheme`)를 따르는데 코드는 앱 모드(`AppsUseLightTheme`, 174줄)만 읽는다.
- "닫으면 트레이로 숨기고 트레이에서 끝낸다"의 나머지는 이미 있다. `ui_frame::close`·`main_hidden`([ui_frame.h](../include/luil/app/ui_frame.h))과 `ui_command::application_exit`다. 빠진 것은 아이콘과 그 사건이다.

## 공개 형식

`include/luil/app/tray_icon.h`, namespace `luil`. core 검사 범위라([verify_core_portability.cmake](../cmake/verify_core_portability.cmake)) OS 헤더가 없다. `image_element.h`(`ui_image`)·`menu_element.h`(`menu_config`)·`ui_events.h`(`input_action`·`screen_point`)를 들인다. `app_host.h`와 `luil.h`가 include한다.

```cpp
namespace luil {
    enum class tray_icon_action
    {
        select,       // 왼쪽 클릭, 키보드로 고름(Enter·Space). NIN_SELECT·NIN_KEYSELECT
        double_click, // 왼쪽 두 번 클릭. 앞에 select가 하나 먼저 온다고 알려져 있다
        context,      // 오른쪽 클릭·Shift+F10·메뉴 키. `menu`가 있으면 오지 않는다
    };

    struct tray_icon_event
    {
        tray_icon_action action { tray_icon_action::select };
        bool keyboard { false }; // 키보드로 냈다
        screen_point point {};   // 셸이 준 화면 물리 좌표다 (아이콘 자리나 커서)
        bool operator==(const tray_icon_event&) const noexcept = default;
    };

    // 알림 영역의 아이콘 하나다. `ui_frame::tray`에 실으면 서고 빼면 사라진다.
    struct tray_icon
    {
        // 그림이다. 비면 창 아이콘(`window_config::icon_resource`, 없으면 시스템 기본)이다.
        ui_image icon {};
        // 밝은 작업 표시줄에서 쓸 그림이다. 비면 `icon`이다.
        ui_image light_icon {};
        // 고대비에서 쓸 그림이다. 비면 위 규칙을 따른다.
        ui_image high_contrast_icon {};
        // 툴팁이다. 비면 창 제목(macOS는 앱 이름)이다. 127 UTF-16 코드 단위에서 자른다 (Win32).
        std::u8string tooltip {};
        // 그림과 함께 보이는 글이다. 비면 그림만 보인다. `capabilities::tray_text`가 거짓이면 무시한다 (결정 11).
        std::u8string text {};
        // 글을 그림 옆에 둘지(`beside_icon`) 글만 둘지(`text_only`)다. 글이 비면 무시한다.
        tray_text_layout text_layout { tray_text_layout::beside_icon };
        // 보조 기술이 읽는 이름이다. 비면 `tooltip` → `text` → 앱 이름이다. Win32는 쓰지 않는다 (셸이 툴팁을 읽는다).
        std::u8string accessibility_name {};
        // 오른쪽 클릭 메뉴다. 있으면 라이브러리가 띄우고 고른 키를 `menu->select`로 낸다. 비면 `context` 사건이 온다.
        std::optional<menu_config> menu {};
        // 사건이다. UI thread에서 그 순간의 frame 것을 부른다. 비면 사건을 버린다.
        std::function<input_action(const tray_icon_event&)> activate {};
    };

    // ui_frame 끝:  std::optional<tray_icon> tray {};          비면 아이콘이 없다 (기본)
    // ui_platform_capabilities 끝:  bool tray { false };      Win32에서 셸에 낼 수 있으면 참
    //                              bool tray_text { false }; 글과 따로 선 보조 기술 이름을 하면 참 (macOS)
}
```

보고 형은 [window_delegate.h](../include/luil/app/window_delegate.h)의 `jump_list_report` 옆에 둔다.

```cpp
namespace luil {
    enum class tray_status
    {
        off,     // 요청이 없다. 셸에 걸린 것이 없다
        waiting, // 요청이 있으나 셸이 받지 않았다 (탐색기가 아직 없다). TaskbarCreated를 기다린다
        shown,   // 아이콘이 섰다 (Windows 11은 넘침 칸에 숨어 있을 수 있다)
        failed,  // 셸 호출이나 그림 변환이 실패했거나 툴팁이 올바른 UTF-8이 아니다. error에 까닭이 있다
    };

    struct tray_report
    {
        tray_status status { tray_status::off };
        std::u8string error {};
        [[nodiscard]] bool operator==(const tray_report&) const = default;
    };
    // window_delegate::make_tray_message(const tray_report&)  기본은 빈 메시지
}
```

비공개 파일은 둘이다. `src/host/tray_sync.h`·`.cpp`(core)는 바라는 아이콘과 적용한 아이콘을 견줘 할 호출(더하기·바꾸기·지우기)을 낸다. `src/win32/tray_icon_win32.h`·`.cpp`는 `NOTIFYICONDATAW`를 짓고, 콜백을 풀고(`tray_event_of`), 메뉴를 짓고(`make_tray_menu`), `Shell_NotifyIconW`를 함수 객체 seam 뒤에서 부른다. 그림은 `make_icon`을 그대로 쓴다.

- `tray_sync`는 `update(wanted, appearance)`로 호출 하나를 내고, 플랫폼이 그 결과(성공·실패·시간 초과)를 곧바로 `completed(call, outcome)`로 되돌린다. 시간 초과면 `completed`가 섰는지 떠 보는 바꾸기를 이어서 낸다. 작업 표시줄의 `taskbar_sync`와 달리 결과가 다음 할 일을 바꾸기 때문이다 (결정 9). 그림 고르기(`choose_tray_image`)도 여기서 셈한다.
- seam은 `tray_shell_function`(`tray_shell_result(DWORD message, const NOTIFYICONDATAW&)`)이다. 결과에 실패 순간의 `GetLastError()`를 실어 test가 `ERROR_TIMEOUT`을 넣는다. 주 창은 내부 구현이라 test가 seam을 넘길 자리가 없어, 새 주 창이 쓸 셸 호출을 프로세스 전체에서 갈아 끼우는 `scoped_tray_shell`을 둔다 (결정 10).

## 규칙

**선언 모델.** [작업 표시줄](taskbar-design.md)과 같다. 앱은 frame마다 지금 바라는 아이콘을 싣는다. UI thread는 `snapshot_wake_message`에서 `synchronize_taskbar()` 다음에 마지막으로 적용한 것과 견주어 바뀐 것만 보낸다. 툴팁·글·보조 기술 이름은 값, 그림은 `ui_image::backing()` 포인터로 견준다. 글 칸은 `tray_sync { true }`(macOS)만 보고, Win32의 기본 `tray_sync`는 읽지 않는다. 메뉴와 `activate`는 견주지 않는다. 사건이 올 때 그 순간의 frame에서 읽는다.

| 바뀐 것 | 셸 호출 |
| --- | --- |
| 없음 → 있음 | `NIM_ADD` 다음 `NIM_SETVERSION(NOTIFYICON_VERSION_4)` |
| 고른 그림·툴팁·아이콘 크기 | `NIM_MODIFY` (바뀐 칸의 `NIF_ICON`·`NIF_TIP`만, `NIF_SHOWTIP`은 늘) |
| 있음 → 없음 | `NIM_DELETE` |

- 식별은 주 창 `HWND`와 `uID` 1이다. `NIF_GUID`는 쓰지 않는다 (결정 3).
- 더하기의 플래그는 `NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP`이다. NOTIFYICON_VERSION_4는 `NIF_SHOWTIP`이 없으면 표준 툴팁을 띄우지 않는다. 바꾸기에서 빠지면 툴팁이 꺼질 수 있어 바꾸기에도 늘 싣는다. 콜백 번호는 `tray_callback_message`(`WM_APP + 7`, 주 창)다.
- `NIM_ADD`가 실패하면(자동 시작 직후라 탐색기가 없는 경우) `waiting`이다. 다음 `TaskbarCreated`에서 다시 더한다. 그 사이 요청이 바뀌어도 다시 더하지 않는다. `waiting`의 까닭은 `error`에 적지 않는다. `MODIFY`·`DELETE` 실패는 `failed`로 한 번 알리고 재시도하지 않는다. 실패는 다음 셸 호출까지 보고에 남는다.
- 탐색기가 바빠 `NIM_ADD`가 `ERROR_TIMEOUT`으로 실패해도 아이콘은 섰을 수 있다고 알려져 있다. 이때는 방송이 오지 않으므로 곧바로 `NIM_MODIFY`를 한 번 해 보고, 성공하면 선 것으로 본다. 셸은 마지막 오류를 HRESULT 꼴로 남기기도 해서(없는 아이콘을 지우면 `0x80004005`) `ERROR_TIMEOUT`과 `HRESULT_FROM_WIN32(ERROR_TIMEOUT)`을 다 시간 초과로 본다. 실패하면 `waiting`으로 두고 다음 요청 변화에서 다시 더한다.
- `TaskbarCreated`가 오면 적용 기록을 지우고 요청이 있으면 처음부터 다시 더한다. `HWND_BROADCAST`는 숨은 소유자 없는 최상위 창에도 간다고 알려져 있어 숨은 주 창도 받는다고 본다. 여러 번 와도 같은 일을 한다.
- 관리자 권한으로 도는 앱은 탐색기가 보내는 콜백이 UIPI에 막힌다. `create()`가 `allow_shell_events` 다음에 `tray_callback_message`도 `ChangeWindowMessageFilterEx(MSGFLT_ALLOW)`로 연다(`window_messages.h`의 `allow_tray_callback`). 콜백은 사건 번호와 좌표만 싣는다.
- 끝날 때 `NIM_DELETE`한다. `WM_CLOSE`·`WM_ENDSESSION`에서 `clear_instance_mark()` 옆이고, `WM_DESTROY`는 host가 이미 없어도 지운다(이미 지웠으면 할 일이 없다). 지우지 않으면 마우스가 지나갈 때까지 유령 아이콘이 남는다.

**그림.** `make_icon(image, size, error)`로 옮긴다. 핸들은 교체·지우기·창 파괴까지 쥔다.

- 크기는 `GetSystemMetricsForDpi(SM_CXSMICON, dpi)`이고 `dpi`는 주 모니터(`MONITOR_DEFAULTTOPRIMARY`)의 `GetDpiForMonitor`다. 알림 영역은 주 작업 표시줄에 있고 주 창은 숨었거나 다른 모니터에 있을 수 있다. `WM_DISPLAYCHANGE`·`WM_SETTINGCHANGE`·`WM_DPICHANGED`에서 다시 읽고, 크기가 바뀌면 그림만 다시 짓는다.
- 고르는 순서는 고대비면 `high_contrast_icon`, 작업 표시줄이 밝으면 `light_icon`, 그 밖은 `icon`이다. 빈 칸은 다음 순서로 물러선다. 고대비는 이미 있는 `read_high_contrast_enabled()`, 밝기는 새로 읽는 `HKCU\...\Themes\Personalize`의 `SystemUsesLightTheme`다(값이 없으면 어두움). `WM_SETTINGCHANGE`·`WM_THEMECHANGED` case에서 다시 읽고 고른 그림이 바뀌면 `NIM_MODIFY`한다.
- 셋이 다 비면 창 아이콘을 `LoadImageW(instance, icon_resource, IMAGE_ICON, size, size, 0)`로 그 크기에 맞춰 읽는다. 리소스가 없으면 `IDI_APPLICATION`이다. 시스템 기본은 공유 아이콘이라 `CopyImage`로 그 크기의 사본을 지어 쥔다(공유 핸들을 `DestroyIcon`하지 않게). 변환이 실패하면 이전 그림을 두고 `failed`로 알린다. 처음 더할 때는 이전 그림이 없어 창 아이콘으로 세우고 `failed`로 알린다.

**툴팁과 접근성.** 툴팁은 셸이 아이콘의 접근 이름으로 읽는다. luil의 UIA 계층은 닿지 않는다.

- 비면 창 제목(`caption.title`, 그것도 비면 `luil`)이다. 라이브러리가 짓는 글이 없어 [기본 문구](default-text-design.md)에 더할 함수가 없다.
- `szTip`은 끝 NUL을 넣어 128 `wchar_t`다. 127 코드 단위에서 자르되 서로게이트 쌍을 가르지 않는다. 잘못된 UTF-8은 창 제목으로 물러서고 `error`에 적는다(보고는 `failed`다. 아이콘은 제목으로 선다).
- 대조는 앱이 준 툴팁 값으로 한다. 창 제목은 주 창을 만들 때 한 번 읽는다.
- 배율·움직임 줄이기에 걸리는 일은 없다. 셸이 그리고 움직이지 않는다. 고대비는 위 그림 순서가 맡는다.

**사건.** NOTIFYICON_VERSION_4 콜백은 `LOWORD(lParam)`이 사건, `HIWORD(lParam)`이 `uID`, `wParam`이 화면 좌표다(`GET_X_LPARAM`·`GET_Y_LPARAM`). `tray_event_of`가 순수 함수로 푼다.

| 셸 사건 | `tray_icon_event` |
| --- | --- |
| `NIN_SELECT` | `select` |
| `NIN_KEYSELECT` (Enter·Space) | `select`, `keyboard` |
| `WM_LBUTTONDBLCLK` | `double_click` |
| `WM_CONTEXTMENU` (오른쪽 클릭·Shift+F10·메뉴 키) | 메뉴가 있으면 메뉴, 없으면 `context` |
| 그 밖(`WM_MOUSEMOVE`·`NIN_POPUPOPEN` 등)과 다른 `uID` | 없음 |

- Enter에 `NIN_KEYSELECT`가 두 번 온다고 알려져 있다. `GetDoubleClickTime()` 안의 두 번째 `NIN_KEYSELECT`는 버린다(`tray_keyselect_gate`). 버린 것은 기준 시각을 옮기지 않는다.
- `activate`가 낸 `input_action`은 `dispatch_action`이 나른다. 던지면 `report_runtime_error`다(`request_main_close`와 같다).
- 라이브러리는 사건에서 창을 앞으로 세우지 않는다. 앱이 `main_hidden`을 끄고 `focus_request::activate`를 싣는다. 아이콘을 누른 프로세스는 셸이 앞으로 설 권한을 준다고 알려져 있다.

**메뉴.** 시스템 메뉴다(결정 1). `WM_CONTEXTMENU`에서 그 순간의 frame에 `menu`가 있으면 띄운다.

- `make_tray_menu`가 `menu_item_config`를 `CreatePopupMenu`·`InsertMenuItemW`로 옮긴다. `MFT_RADIOCHECK`는 `AppendMenuW`의 플래그로 실을 수 없어 `MENUITEMINFOW`로 넣는다. `separator_above`는 앞의 `MFT_SEPARATOR`(그 메뉴의 첫 항목이면 두지 않는다), `enabled == false`는 `MFS_GRAYED`, `check`·`radio`의 `checked`는 `MFS_CHECKED`(라디오는 `MFT_RADIOCHECK`), `children`은 하위 메뉴, `shortcut_text`는 `label\t단축키`다. 글의 `&`는 `&&`로 바꿔 밑줄 글자로 읽히지 않게 한다. `access_key`가 든 항목은 아래 "다른 기능과의 관계"의 규칙으로 `&`를 둔다. `icon` 글리프와 `owner`·`open_submenu`·`after_select`는 쓰지 않는다(시스템 메뉴는 스스로 닫힌다). 명령 번호는 하위 메뉴까지 펼친 항목 순서 + 1이고 그 번호로 키를 찾는다. 하위 메뉴를 여는 항목도 번호를 하나 차지한다.
- 띄우기는 `SetForegroundWindow(주 창)` → `TrackPopupMenuEx(TPM_RETURNCMD | TPM_RIGHTBUTTON, 콜백 좌표)` → `PostMessageW(주 창, WM_NULL)`이다. 앞으로 세우지 않으면 바깥을 눌러도 메뉴가 닫히지 않는 것이 이 API의 알려진 규칙이다.
- 메뉴가 떠 있는 동안 UI thread는 메뉴의 modal 루프에서 메시지를 계속 푼다. 고른 키는 연 순간의 `menu_config` 사본의 `select`로 낸다. 그 사이 frame에서 `tray`가 빠지면 `EndMenu()`로 닫는다. 떠 있는 동안 온 오른쪽 클릭은 메뉴를 겹쳐 띄우지 않는다. 루프 안에서 창이 끝났을 수 있어 돌아온 뒤 창과 host를 다시 본다.
- 메뉴는 OS가 그린다. 배율·고대비·키보드 탐색·보조 기술은 OS 메뉴의 것이다. 문서화된 길로는 다크 모드를 따르지 않아 어두운 테마에서도 밝게 선다.

**풍선과 닫기 정책.** `NIF_INFO` 풍선은 쓰지 않는다. [OS 알림](os-notification-design.md) 결정 1이 풍선을 고르지 않았고 알림은 `show_notification`이다. "닫으면 트레이로"는 라이브러리가 정하지 않는다 (결정 8).

## 결정

**1. 오른쪽 클릭 메뉴.** 라이브러리가 `tray_icon::menu`(`menu_config`)를 시스템 `HMENU`로 옮겨 `TrackPopupMenuEx`로 띄운다. 앞으로 세우기, 바깥 눌러 닫기, 모니터와 배율, 키보드, 보조 기술, 고대비를 OS가 맡고 숨은 주 창으로도 선다. Windows의 luil popup은 화면 좌표 앵커가 없고 활성화되지 않아 다른 앱을 누를 때 스스로 닫히지 못한다. 그래서 메뉴 모양은 앱 테마를 따르지 않고, 다크 모드에서도 밝으며, 항목 아이콘 글리프가 빠진다.

**2. 콜백을 받는 창.** 셸의 콜백과 방송을 주 창 `HWND`가 받는다. 주 창은 숨어도 앱이 끝날 때까지 살고, 방송은 이미 `handle_shell_event`로 온다. 메시지 전용 창(`HWND_MESSAGE`)은 방송을 받지 못해 탐색기 재시작 뒤 아이콘을 잃는다.

**3. 아이콘 식별.** `HWND`와 `uID` 1로 알린다. 앱 식별과 무관하게 서고 실행 파일을 옮겨도 막히지 않는다. 셸은 `NIF_GUID`를 실행 파일 경로에 묶어, 빌드 폴더와 설치본처럼 경로가 다른 같은 앱의 `NIM_ADD`가 실패한다. Windows 11의 "늘 보이기" 설정은 실행 파일 경로와 `uID`에 묶인다고 알려져 있다.

**4. 그림의 원천과 변형.** `ui_image` 셋(기본·밝은 작업 표시줄·고대비)을 받아 라이브러리가 고르고, 다 비면 창 아이콘 리소스다. frame의 테마는 앱 모드라 작업 표시줄이 어두운데 앱이 밝은 경우를 앱이 가리지 못하므로, 라이브러리가 `SystemUsesLightTheme`를 읽는다. 실행 중 지은 그림(숫자 배지)도 쓸 수 있다. [작업 표시줄](taskbar-design.md) 결정 4와 같은 원천이다.

**5. 사건을 넘기는 길.** `tray_icon::activate` 함수가 `input_action`을 낸다. `ui_frame::close`·`menu_config::select`와 같은 모양이라 메뉴 선택과 길이 같고, delegate를 넓히지 않는다.

**6. 아이콘 수.** 한 앱에 하나다(`std::optional<tray_icon>`). `uID`가 1로 고정되고 대조가 짧다. 여러 개를 받으려면 칸의 형식이 바뀐다.

**7. 상태 보고.** `window_delegate::make_tray_message(const tray_report&)`가 상태가 바뀔 때 한 번 알린다. `taskbar_report`와 같은 모양이다. 알리지 않으면 탐색기가 없을 때와 실패가 디버거 출력에만 남는다.

**8. 닫으면 트레이로.** 라이브러리는 이 정책을 주지 않는다. 앱이 `ui_frame::close`에서 `main_hidden`을 켜고, 끝내기와 숨기기를 고른다. 라이브러리에 칸을 두면 닫기·숨기기·끝내기 규칙이 두 자리에 갈린다.

**9. 호출 결과를 대조에 되돌리는 길.** 플랫폼이 호출마다 결과(성공·실패·시간 초과)를 `tray_sync::completed(call, outcome)`로 곧바로 되돌리고, 시간 초과면 그 답으로 떠 보는 바꾸기를 받는다. 더하기의 실패와 시간 초과가 다음 할 일을 바꾸기 때문이다. `waiting`의 두 갈래(방송을 기다림, 다음 요청 변화를 기다림)와 떠 보기가 모두 core에 있어 Win32 없이 시험한다. 그래서 `taskbar_sync`와 모양이 다르다.

**10. ctest가 실제 알림 영역을 만지지 않게 하는 길.** `tray_icon_win32.h`의 `scoped_tray_shell`이 새 주 창이 쓸 셸 호출을 프로세스 전체에서 갈아 끼운다. 주 창 프로시저를 지나는 test가 `win32_window.cpp`의 배선(콜백 case, 닫을 때 지우기)을 가짜 셸로 본다. 비공개 헤더라 앱에는 보이지 않는다. 창을 만들기 전에 세우고 창이 사라진 뒤에 거둬야 한다.

**11. 상태 항목의 글.** 메뉴 막대처럼 그림 옆에 글을 둘 수 있는 셸은 글을 보이고, 못 하는 셸은 그 칸을 읽지 않는다.

- 공개 칸은 `tray_icon`의 `text`·`text_layout`·`accessibility_name`이고 지원 여부는 `ui_platform_capabilities::tray_text`다. 툴팁·글·보조 기술 이름이 따로 선다. 이름이 비면 툴팁 → 글 → 앱 이름으로 물러선다.
- 글이 비면 `text_layout`도 보지 않는다. sync는 빈 글의 꼴을 늘 `beside_icon`으로 적어 꼴만 바뀐 빈 글이 호출을 내지 않는다. 이때 macOS 단추는 정사각형(`NSSquareStatusItemLength`, `NSImageOnly`)이다.
- `tray_call`에 글 칸 표지 `label`과 `title`·`layout`·`accessibility_name`이 있다. 바꾸기는 바뀐 칸의 표지만 켜지만 값은 늘 온 요청의 것이다(이름은 툴팁·글에 기대므로 플랫폼이 다시 고른다). 글만 바뀌면 `modify+label` 하나다. 셸 재시작은 글까지 처음부터 더한다.
- 글을 하지 않는 sync(기본 생성, Win32)는 글 칸을 읽지 않는다. 더하기는 `add+icon+tip`이고 글·꼴·이름만 바뀐 요청은 호출이 없다. Win32 알림 영역은 글을 보일 자리가 없고, 셸이 툴팁을 접근 이름으로 읽어 이름을 따로 둘 길도 없다.
- macOS는 같은 `NSStatusItem`의 길이(`NSVariableStatusItemLength`)·`title`·`imagePosition`(`NSImageLeading`·`NSNoImage`)만 바꾼다. 항목을 다시 만들지 않아 단추의 target·action과 메뉴 걸기가 그대로다. 글꼴은 `menuBarFontOfSize:0`이고, 너비는 AppKit이 글에 맞춰 점 단위로 재고, 색은 메뉴 막대의 밝기를 따르며, 배율은 AppKit이 그릴 때 맞춘다. 올바르지 않은 UTF-8 글은 그림만 보이고 `failed`로 알린다.
- Win32 앱은 같은 요청으로 글을 보이지 못한다. 앱은 `tray_text`가 거짓이면 글을 툴팁이나 그림(배지)으로 옮긴다.

## 플랫폼

### Win32

- `application_window`가 `tray_icon_host` 하나를 쥔다. `create()`가 `allow_shell_events(window_)` 다음에 콜백 번호의 UIPI를 열고 주 창·instance·`icon_resource`·제목을 넘긴다. `Shell_NotifyIconW`는 `shell32`라 새로 링크할 것이 없다. smoke 모드는 host가 없어 적용 자리에 오지 않는다.
- 능력 플래그는 `publish_platform()`에 한 줄이다. 주 창이 섰으면 참이다. 탐색기가 없어도 참이고 실제 상태는 보고가 말한다. tray는 상수 참이고 `clipboard_image_copy`가 첫 호출의 표지라, "이미 같으면 돌아간다" 가드를 고치지 않아도 첫 호출에 게시된다. hotkey는 같은 방식이나 가드에 항을 더해 대칭을 맞춘다.
- 레이어드 표시와 Direct3D 합성 주 창도 같다. 아이콘은 창 표면과 무관하다.
- 한계: Windows 11은 새 아이콘을 넘침 칸에 두고 앱이 보이게 할 공개 길이 없다. 사용자가 설정에서 꺼낸다.

### macOS

- 메뉴 막대의 상태 항목(`NSStatusItem`)으로 세운다 ([tray_icon_macos.h](../src/macos/tray_icon_macos.h)). 어떤 호출을 할지는 Win32와 같은 core의 `tray_sync`가 고른다.
- 탐색기 재시작도 셸 시간 초과도 없어 보고는 `off`·`shown`·`failed`만 낸다(`waiting`이 없다). 보고는 앱 delegate가 `window_delegate`를 구현했을 때만 닿는다.
- 사건 규칙은 Win32와 같다. 메뉴가 있으면 오른쪽 클릭은 메뉴를 띄우고 `context`를 내지 않는다.
- 글(`text`)과 따로 선 보조 기술 이름을 한다(`tray_text`가 참, 결정 11). 단추 꼴은 `tray_layout_of`, 이름의 물러섬은 `tray_accessibility_source`가 순수 함수로 고른다.

### Android

- unsupported다. 알림 영역 아이콘에 해당하는 것이 없다. 상태 표시줄 아이콘은 알림이 만들고 알림은 [OS 알림](os-notification-design.md)이 맡는다. JNI도 Java도 쓰지 않는다.
- host는 `ui_frame::tray`를 읽지 않는다. 받고 무시하고 로그도 없다(`taskbar`와 같다). [android_app.cpp](../src/android/android_app.cpp)의 `set_ui_platform`은 필드를 이름으로 적으므로 `tray`는 손대지 않아도 거짓이다.

## 다른 기능과의 관계

- **작업 표시줄.** 주 창이 숨으면 작업 표시줄 단추가 없으므로 진행률은 앱이 `tooltip`에, 배지 숫자는 앱이 그린 `icon`에 싣는다([taskbar-design.md](taskbar-design.md) 결정 6).
- **전역 단축키.** [전역 단축키](global-hotkey-design.md)도 주 창 프로시저에서 받는다. `win32_window.cpp`의 같은 자리에서 tray 다음에 처리한다.
- **접근 키.** `make_tray_menu`는 [메뉴 막대](menu-bar-design.md)의 `menu_item_config::access_key`(`char32_t`, 영문자나 숫자 하나, 대소문자 무시)를 옮긴다. 라벨에 있으면 처음 나오는 그 글자 앞에 `&`를 두고, 없으면 라벨 뒤에 `(&F)` 꼴로 붙인다. 그 밖의 `&`는 `&&`다. 영문자·숫자가 아닌 접근 키는 없는 것이다.

## 확인

- [tray_sync_tests.cpp](../tests/tray_sync_tests.cpp)(core): 바라는 상태에서 고른 호출. 바뀐 칸만 바꾸기, 그림 고르기의 물러섬 순서, 더하기 실패는 `shell_restarted`까지 다시 하지 않기, 시간 초과의 떠 보기, 바꾸기 실패를 같은 요청으로 다시 하지 않기. `[text]`는 글을 하는 sync와 하지 않는 sync의 호출이다(결정 11).
- [tray_icon_tests.cpp](../tests/tray_icon_tests.cpp): 가짜 `Shell_NotifyIconW`로 `NOTIFYICONDATAW`의 칸, 툴팁 자르기와 물러섬, `tray_event_of`의 표, 겹친 `NIN_KEYSELECT` 버리기, `make_tray_menu`를 `GetMenuItemInfoW`로 되읽은 글·상태·접근 키 자리. 숨긴 주 창에 진짜 `tray_callback_message`를 보내 `activate`에 닿는지와 창이 닫힐 때 `NIM_DELETE`가 나가는지는 `scoped_tray_shell`로 본다(결정 10).
- `tray_icon_tests.cpp`의 `[.tray-live]`만 실제 `Shell_NotifyIconW`를 부른다. 사용자의 알림 영역을 만지므로 ctest가 돌리지 않는다.
- [window_messages_tests.cpp](../tests/window_messages_tests.cpp): `tray_callback_message`의 번호가 겹치지 않고 `allow_tray_callback`이 없는 창에도 조용하다.
- [macos_tray_tests.cpp](../tests/macos_tray_tests.cpp)(core): `tray_layout_of`의 꼴과 `tray_accessibility_source`의 물러섬. [macos_tray_host_tests.mm](../tests/macos_tray_host_tests.mm): 글을 바꿔도 같은 `NSStatusItem`이고 누름이 `activate`에 닿는다. 메뉴 막대가 없는 세션이면 건너뛴다.
- [windows_page_tests.cpp](../tests/windows_page_tests.cpp): 데모의 알림 영역 구역에서 요청·보고·사건이 줄에 닿는다.

## 범위 밖

- luil 테마 메뉴(결정 1)와 화면 좌표 앵커 popup. 항목에 붙는 luil popup은 macOS가 [시스템 항목 앵커](popup-system-anchor-design.md)로 한다 (Win32는 아직이다).
- 여러 아이콘(결정 6), `NIF_GUID`(결정 3).
- 풍선(`NIF_INFO`)과 풍선 사건. 알림은 [OS 알림](os-notification-design.md)이다.
- 툴팁 대신 앱이 그리는 풍부한 창(`NIN_POPUPOPEN`), 아이콘 깜빡임·움직임. 앱은 그림을 바꿔 상태를 보인다.
- Windows 11 넘침 칸에서 아이콘을 꺼내는 일. 공개 길이 없다.
- 닫으면 트레이로 숨기는 라이브러리 정책(결정 8).
- Android 상태 표시줄 아이콘.

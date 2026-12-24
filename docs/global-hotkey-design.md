# 전역 단축키

앱이 뒤에 있거나 창이 최소화·숨김이어도 받는 키 조합을 OS에 걸고, 눌림을 앱에 돌려주고, 못 걸었을 때 까닭을 알려 주는 길이다. 앱은 `ui_frame::hotkeys`에 지금 바라는 단축키 목록을 싣고, UI thread가 바뀐 것만 `RegisterHotKey`·`UnregisterHotKey`로 옮긴다. 조합은 앱 안 단축키와 같은 `key_chord`다. Win32와 macOS가 하고 Android·iOS는 unsupported다(받고 무시한다). 공개 형식은 새 헤더 `include/luil/app/global_hotkey.h`의 `global_hotkey`, `ui_frame::hotkeys`, `ui_platform_capabilities::global_hotkeys`, [window_delegate.h](../include/luil/app/window_delegate.h)의 `hotkey_status`·`hotkey_report`·`window_delegate::make_hotkey_message`다.

눌림을 받는 창은 [알림 영역 아이콘](tray-icon-design.md)과 같은 주 창이다. `WM_HOTKEY`는 시스템 번호라 [작업 표시줄](taskbar-design.md)이 정한 `WM_APP` 번호표에 넣지 않는다.

## 문제

- 전역 키를 거는 코드가 없다. `src/`·`include/`·`tests/`·`examples/` 어디에도 `RegisterHotKey`, `WM_HOTKEY`가 없다.
- 앱 안 단축키는 앱이 앞에 있을 때만 온다. 키는 초점 표면의 `WM_KEYDOWN`으로 와서 `post_key_event`([window_surface.cpp](../src/win32/window_surface.cpp) 1393줄)가 `key_pressed_event`로 만든다. 다른 앱이 앞이거나 주 창이 `main_hidden`이면 오지 않는다.
- 앱이 직접 걸 수 없다. `RegisterHotKey`는 눌림을 받을 `HWND`와 창 안에서 겹치지 않는 번호(0..0xBFFF)를 요구한다. 공개 헤더는 `HWND`를 드러내지 않고 창 프로시저 훅도 없다([win32_window.h](../include/luil/win32/win32_window.h)). 창이 사라질 때 풀어야 한다.
- 키 이름이 OS에 닿지 않는다. VK에서 `key_code`로 가는 표는 둘이다. `named_key_from_virtual`([surface_input.cpp](../src/win32/surface_input.cpp) 163줄)은 방향·F1~F12 따위를, `named_key_from_win32_virtual`([key_mapping.cpp](../src/host/key_mapping.cpp) 4줄)은 구두점·키패드를 낸다. 반대 방향은 영문자·숫자·플랫폼 대역(`platform_key_of`, [ui_events.h](../include/luil/ui/ui_events.h) 445줄)뿐이다.
- 실패가 정상 경로다. 다른 프로그램이 쓰는 조합은 `ERROR_HOTKEY_ALREADY_REGISTERED`로 실패한다. 호출이 UI thread에서 일어나 앱에 동기 반환이 없고 결과를 돌려줄 길이 필요하다.
- 조합의 형은 이미 있다. `key_chord`([commands.h](../include/luil/ui/commands.h) 11줄)는 문자열 왕복(`shortcut_label`·`parse_shortcut`)과 키 잡기 칸까지 갖췄다. 빠진 것은 걸기·받기·결과다.

## 공개 형식

`include/luil/app/global_hotkey.h`, namespace `luil`. core 검사 범위라([verify_core_portability.cmake](../cmake/verify_core_portability.cmake)) OS 헤더가 없다. `commands.h`(`key_chord`)와 `ui_events.h`(`input_action`)를 들인다. `app_host.h`와 `luil.h`가 include한다. 고리는 없다. `app_host.h`가 이 헤더를 들이고, 이 헤더가 `commands.h`→`menu_element.h`→`ui_element.h`를 들이는데 그 사슬에 `app_host.h`를 다시 들이는 곳이 없다(`ui` 헤더 가운데 `combo_box_element.h`만 `app_host.h`를 들인다).

```cpp
namespace luil {
    // 전역 단축키 하나다. `ui_frame::hotkeys`에 실으면 걸리고 빼면 풀린다.
    struct global_hotkey
    {
        // 앱이 정한 키다. 목록 안에서 겹치지 않는다. 비었거나 앞 항목과 같으면 걸지 않는다 (`invalid_id`).
        std::u8string id {};
        // 조합이다. Ctrl·Shift·Alt와 키 하나다 (결정 1). 앱 안 단축키(`app_command::shortcut`)와 같은 값을 쓴다.
        key_chord chord {};
        // 눌렀을 때 UI thread에서 부른다. 눌린 순간의 frame에 실린 같은 id의 것이다. 비면 눌림을 버린다.
        //  - 한 번 눌러 한 번 온다. 누르고 있어도 반복하지 않고 뗌 사건은 없다.
        std::function<input_action()> pressed {};
    };

    // ui_frame 끝(`tray` 뒤):  std::vector<global_hotkey> hotkeys {};         비면 건 것이 없다 (기본)
    // ui_platform_capabilities 끝(`tray` 뒤):  bool global_hotkeys { false };  Win32는 늘 참 (실제 걸림은 보고가 말한다)
}
```

보고 형은 [window_delegate.h](../include/luil/app/window_delegate.h)의 `tray_report` 옆에 둔다.

```cpp
namespace luil {
    enum class hotkey_status
    {
        registered,     // 걸렸다
        conflict,       // 다른 프로그램이나 같은 목록의 앞 항목이 이미 쓴다 (ERROR_HOTKEY_ALREADY_REGISTERED)
        reserved,       // OS가 예약한 조합이다 (`system_reserved_chord`, F12)
        needs_modifier, // 글자·이동·편집 키는 Ctrl이나 Alt와 함께여야 한다
        invalid_key,    // 키가 없거나 Win32 가상 키로 옮길 수 없다
        invalid_id,     // id가 비었거나 앞 항목과 겹친다
        failed,         // 그 밖의 OS 실패다. error에 까닭이 있다
    };

    struct hotkey_report
    {
        std::u8string id {};
        hotkey_status status { hotkey_status::registered };
        std::u8string error {}; // failed일 때의 영문 진단이다 (win32_error.h의 make_last_error)
        [[nodiscard]] bool operator==(const hotkey_report&) const = default;
    };
    // window_delegate::make_hotkey_message(const hotkey_report&)  기본은 빈 메시지
}
```

비공개 파일은 셋이다. `src/host/hotkey_sync.h`·`.cpp`(core)는 바라는 목록과 적용한 목록을 견줘 할 호출(풀기 먼저, 걸기 나중)과 OS를 부르지 않고 정해지는 결과(걸러낸 항목), OS 번호와 id의 장부를 낸다. 창이 부르는 입구는 다섯이다. `update(목록, 키 잡는 중인가)`는 대조하고(참이면 건 것을 모두 푸는 호출을 내고 거짓이 되면 다시 건다), `completed(호출, 결과, 진단)`은 걸기 호출마다 OS의 답(걸림·충돌·실패)을 곧바로 되돌려 알릴 결과를 받으며(`tray_sync::completed`와 같은 틀이다, 결정 9), `reactivated()`는 주 창이 활성화됐을 때 `conflict`·`failed` 항목을 다음 `update`에서 다시 걸게 하고(tray의 `shell_restarted`처럼 창이 알리고 sync가 기록을 고친다), `release_all()`은 끝날 때 모두 푸는 호출을 내고, `id_of(번호)`는 눌림의 번호를 id로 푼다. 걸 키를 거르는 `classify_hotkey_chord(chord)`도 core에 있다(결정 8). `src/host/key_mapping.h`·`.cpp` 끝에 `win32_virtual_from_key(key_code)`(0이면 없음)를 더한다. 플랫폼 header 없이 값으로 적어 core test가 앞의 두 표와 왕복을 잠근다. `src/win32/hotkey_win32.h`·`.cpp`는 `RegisterHotKey`·`UnregisterHotKey`를 함수 객체 seam(`hotkey_api`) 뒤에서 부르고 오류 번호를 `hotkey_status`로 옮기며 바뀐 항목만 보고한다(`hotkey_host`). 새 주 창이 쓸 OS 호출을 프로세스 전체에서 갈아 끼우는 `scoped_hotkey_api`가 있다(결정 9).

## 규칙

**선언 모델.** [작업 표시줄](taskbar-design.md)·[알림 영역 아이콘](tray-icon-design.md)과 같다. 앱은 frame마다 지금 바라는 목록을 싣는다. UI thread는 `snapshot_wake_message`에서 `synchronize_tray()` 다음에 `synchronize_hotkeys()`를 불러 마지막으로 적용한 것과 견주고 바뀐 것만 OS에 보낸다. 견주는 값은 id와 chord다. `pressed`는 견주지 않고 눌림이 올 때 그 순간의 frame에서 읽는다.

| 바뀐 것 | OS 호출 |
| --- | --- |
| 없음 → 있음 | `RegisterHotKey(주 창, 번호, 수정자 \| MOD_NOREPEAT, VK)` |
| chord가 바뀜 | `UnregisterHotKey(옛 번호)` 다음 새 번호로 `RegisterHotKey` |
| 있음 → 없음 | `UnregisterHotKey` |

- 한 번의 대조는 풀기를 모두 한 뒤에 건다. 두 id가 조합을 맞바꾸는 frame이 서로 막지 않는다. chord를 바꿔 새 조합이 실패하면 옛 조합은 이미 풀렸다. 앱이 새 조합을 바랐으니 옛 조합이 몰래 살아 있지 않게 한다.
- 같은 목록 안의 같은 조합은 앞 항목만 걸고 뒤 항목은 OS를 부르지 않고 `conflict`로 알린다. OS가 같은 창의 둘째 번호를 어떻게 답하는지에 기대지 않는다(같은 창의 둘째 번호에도 `ERROR_HOTKEY_ALREADY_REGISTERED`를 답한다). 같은 조합은 가상 키로 옮긴 뒤에 가른다. 플랫폼 대역으로 적은 Enter와 `enter`는 같은 조합이다. 앞 항목이 이기므로 건 항목 앞에 같은 조합의 새 항목이 서면 건 쪽을 풀고 앞 항목을 건다(결정 10).
- OS 번호는 라이브러리가 1부터 차례로 매기고 풀어도 다시 쓰지 않는다(0xBFFF 다음은 1로 돌아 살아 있는 번호를 건너뛴다). 풀기 직전에 게시된 `WM_HOTKEY`가 늦게 도착해도 다른 id의 눌림으로 읽히지 않는다. 장부에 없는 번호와 시스템의 `IDHOT_*`는 무시한다.
- 받는 창은 주 창이다([알림 영역 아이콘](tray-icon-design.md) 결정 2). 주 창이 숨거나(`main_hidden`) 최소화돼도 `HWND`가 살아 있어 눌림이 온다고 알려져 있다. 숨김 동안 요청을 쥐기만 하는 작업 표시줄 단추와 달리 숨김이 등록을 잃게 하지 않는다. `host_`가 없는 smoke 모드는 걸지 않는다.
- 걸고 푸는 일은 UI thread의 창 프로시저 안에서만 한다. 끝날 때(`WM_CLOSE`·`WM_ENDSESSION`·`WM_DESTROY`, tray의 지우기 옆) 모두 풀고 더는 눌림을 받지 않는다. 창이 파괴되면 OS도 거둔다고 알려져 있으나 명시적으로 푼다.

**눌림.** `WM_HOTKEY`의 `wParam`이 OS 번호다. 장부에서 id를 찾고 그 순간의 frame에서 같은 id의 `pressed`를 찾아 부른다. 낸 `input_action`은 `dispatch_action`이 나르고(`ui_frame::close`와 같다) 던지면 `report_runtime_error`다. frame에 그 id가 없으면 버린다.

- `MOD_NOREPEAT`는 늘 켠다. 자동 반복이 필요한 소비자가 생기면 `repeat` 칸을 끝에 더한다(범위 밖).
- 라이브러리는 눌림에서 창을 앞으로 세우지 않는다. 앱이 `main_hidden`을 끄고 `focus_request::activate`를 싣는다. 눌린 프로세스에 앞으로 설 권한이 남는다고 알려져 있으나 frame이 늦게 와도 남는지는 알려져 있지 않다.
- 앱이 앞에 있어도 같은 길이다. 걸린 조합은 OS가 키 입력 단계에서 가져가 `WM_KEYDOWN`이 오지 않는다. 같은 조합을 `app_command`로도 둔 앱은 앱 안 쪽이 죽으므로 앱이 먼저 견준다(`effective_shortcuts`). 합성 `key_pressed_event`는 없다(결정 4).
- Alt+글자를 전역으로 걸면 메뉴 막대(`menu-bar-design.md`)의 같은 접근 키는 그 동안 열리지 않는다. OS가 글자 키를 가져가 막대가 받지 못한다. 앱이 겹치지 않게 고른다.

**키.** 걸 키는 `key_code`이고 VK는 `win32_virtual_from_key`가 낸다.

| `key_code` | VK |
| --- | --- |
| 영문자·숫자 | `'A'`~`'Z'`·`'0'`~`'9'` (`platform_key_of`) |
| 플랫폼 대역(`first_platform_key` 이상) | 값에서 `first_platform_key`를 뺀 것(F13~F24·미디어·브라우저 키 등) |
| F1~F12, 방향·Home·End·PageUp·PageDown·Insert·Delete·Tab·Enter·Esc·Space·Backspace | `named_key_from_virtual`·`modified_key_from_virtual`의 역 |
| 구두점·키패드 | `named_key_from_win32_virtual`의 역 |
| `none`·`zoom_in`·`zoom_out`·`volume_up`·`volume_down` | 없음, `invalid_key` (앞 셋은 키가 아니거나 글자에서 짓는 키, 뒤 둘은 휴대폰 키다) |

- 수정자 VK(0x10~0x12, 0x5B·0x5C, 0xA0~0xA5)와 1~0xFE 밖의 대역 값도 `invalid_key`다. 앱 안 경로도 수정자 키를 이벤트로 삼지 않는다. 앞으로 `key_code`에 더해질 이름 키(menu_bar의 Alt 단독 따위)는 표에 없어 같은 길로 `invalid_key`다.
- 자판 배열은 VK 기준이다. `RegisterHotKey`는 스캔 코드를 받지 않는다. 앱 안 키 이벤트도 같은 VK라 키 잡기 칸이 잡은 chord가 그대로 걸린다. [키보드 단축키](keyboard-shortcut-design.md)의 "이름은 미국 배열의 자리"는 `VK_OEM_*`의 자리를 말한 것이라 이 기능이 새로 만든 문제가 아니다. 걸린 뒤 사용자가 배열을 바꾸면 같은 VK가 다른 글자일 수 있다(결정 2).

**막는 조합.** 걸기 전에 라이브러리가 거른다. OS를 부르지 않는다. 순서는 `invalid_id` → `invalid_key` → `reserved` → `needs_modifier` → 같은 목록의 `conflict` → OS이고 먼저 맞는 것이 답이다. 키는 가상 키로 옮긴 뒤에 가른다(결정 8).

- `reserved`: `system_reserved_chord`가 참인 조합(Alt+F4·Alt+Tab·Alt+Esc·Ctrl+Esc·Alt+Space·Ctrl+Alt+Delete)과 F12다. Alt+F4를 전역으로 가로채면 어느 앱도 못 닫는다. 키 잡기 칸이 같은 목록을 예약 키로 보인다. `RegisterHotKey` 문서가 F12를 디버거 몫으로 예약한다고 알려져 있어 수정자와 상관없이 막는다.
- `needs_modifier`: 글자를 만들거나 이동·편집에 쓰는 키(영문자·숫자·구두점·키패드·방향·Home·End·PageUp·PageDown·Insert·Delete·Backspace·Enter·Tab·Space·Esc)는 Ctrl이나 Alt가 있어야 한다. Shift만이거나 수정자가 없으면 시스템 전체에서 그 키가 앱으로만 가 타자가 막힌다. F1~F11과 플랫폼 대역의 F13~F24·Pause·PrintScreen·ScrollLock·브라우저·미디어·실행 키(0xA6~0xB7)는 수정자 없이도 된다. 그 밖의 플랫폼 대역 키는 `OEM_102`처럼 글자를 만드는 것이 있어 Ctrl이나 Alt가 필요하다(결정 7).

**키 잡기 중.** `interaction_snapshot::key_capture`([ui_element.h](../include/luil/ui/ui_element.h) 985줄)가 참인 동안 `synchronize_hotkeys()`는 걸린 것을 모두 풀고(알리지 않는다) 거짓이 되면 다시 건다. 키 잡기 칸은 다음 키를 모두 받는다고 약속하는데([키보드 단축키](keyboard-shortcut-design.md)) 걸린 조합은 OS가 먼저 가져가 칸에 오지 않아서다. 앱이 할 일은 없다. 풀린 사이 다른 프로그램이 조합을 잡으면 되걸 때 `conflict`로 알린다. 잡는 동안 새로 실은 항목은 걸지 않고 끝난 뒤의 처음 시도로 알린다(결정 11). 걸지 못해 `conflict`·`failed`로 남은 항목은 잡기가 끝나도 되걸지 않고 활성화를 기다린다. 목록이 비어 있으면 발행본을 읽지 않는다(풀 것만 푼다). 인터랙션 발행도 wake를 깨우므로([application_window_repaint.cpp](../src/win32/application_window_repaint.cpp)의 `posting_changes_every_surface`가 같은 발행본을 본다) 별도 신호가 없다.

**다시 걸기와 보고.** `conflict`·`failed` 항목은 요청이 같으면 frame마다 다시 걸지 않는다. 주 창이 활성화될 때(`WM_ACTIVATE`가 `WA_INACTIVE`가 아닐 때) 그런 항목을 한 번씩 다시 건다(결정 6). 보고는 항목마다 시도 결과가 바뀔 때 한 번이다. 처음 시도, chord를 바꾼 시도, 다시 걸어 결과가 달라진 때가 그렇다. 항목을 빼면 알리지 않는다. 훅은 데스크톱 창의 `window_delegate`에 있다.

- 라이브러리가 걸러 정한 결과가 OS를 부른 결과보다 먼저 알려진다. 한 frame의 보고 순서는 목록 차례가 아니다.
- 빈 id와 겹친 id의 항목은 그 id로 알린다. 같은 id가 목록에 둘이면 첫째의 결과와 둘째의 `invalid_id`가 같은 id로 따로 온다. 앱은 `invalid_id`가 오면 목록의 id를 고친다.
- OS 번호가 다 쓰이면(동시에 49151개를 걸어야 한다) 걸지 않고 `failed`와 영문 진단으로 알린다.

**접근성·배율·테마·고대비·움직임 줄이기·기본 문구.** 해당 없다. 그리는 것이 없고 UIA tree에 서지 않으며 라이브러리가 짓는 글이 없다(`error`는 영문 진단이다). 사용자에게 단축키를 알리는 것은 앱의 화면 글이다(`shortcut_label`). 키를 시스템 전체에서 가져가는 기능이라 앱은 사용자가 켜는 설정 뒤에 두기를 권한다.

## 결정

**1. 조합의 모양.** `key_chord` 그대로(Ctrl·Shift·Alt와 키 하나) 받는다. 앱 안 단축키와 같은 형이라 `parse_shortcut`·`shortcut_label`·키 잡기 칸이 그대로 통한다. Windows 키 조합은 걸지 못한다. `RegisterHotKey` 문서가 그 조합을 OS 몫으로 둔다고 알려져 있고, 많은 조합이 이미 셸에 걸려 있다.

**2. 키를 가르는 기준.** VK로 가른다. 앱 안 키 이벤트와 같은 VK라 키 잡기 칸이 잡은 chord가 그대로 걸린다. 스캔 코드로 자리를 정하면 같은 chord가 앱 안과 밖에서 다른 키를 뜻한다. 걸린 뒤 배열을 바꾸면 같은 VK가 다른 글자일 수 있고, 구두점 조합은 비미국 배열에서 기대한 자리가 아닐 수 있다.

**3. 눌림을 넘기는 길.** `global_hotkey::pressed` 함수가 `input_action`을 낸다. 걸기와 동작이 한 곳에 있고 `tray_icon::activate`·`ui_frame::close`와 같은 모양이며([알림 영역 아이콘](tray-icon-design.md) 결정 5), 앱 메시지도 `ui_command`도 낼 수 있다. 플랫폼 중립인 `app_delegate`에는 Android가 부르지 않는 훅을 두지 않는다.

**4. 앱이 앞에 있을 때.** 그때도 `pressed`로만 온다. 합성 `key_pressed_event`를 함께 내면 한 번 눌러 두 번 일하게 되고, 앱이 활성일 때만 풀면 그 사이 다른 프로그램이 조합을 잡을 수 있다. 같은 조합을 `app_command`로도 둔 앱은 앱 안 쪽이 죽으므로 앱이 먼저 견준다.

**5. 결과 보고의 거칠기.** `hotkey_status`의 일곱 값으로 알린다. 앱이 까닭마다 사용자 글을 달리 쓸 수 있어야 하기 때문이다("다른 프로그램이 쓰고 있다", "Ctrl이나 Alt를 함께 누르라").

**6. 충돌 뒤 다시 걸기.** 주 창이 활성화될 때 한 번 다시 건다. 사용자가 다른 프로그램을 끄고 이 창을 열면 앱 코드 없이 자리를 잡는다. 활성화가 없는 트레이 앱은 충돌이 풀려도 다음 활성화나 요청 변화까지 모른다.

**7. 막는 조합.** 라이브러리가 `reserved`·`needs_modifier`를 걸러낸다. `Shift+A`나 Space를 걸면 그 키가 시스템 전체에서 앱으로만 가므로, 앱의 실수가 사용자 PC 전체의 입력 장애가 되지 않게 한다. F키·미디어 키처럼 단독으로 쓰는 키는 허용한다. 수정자 없는 글자 키를 가로채야 하는 도구는 쓰지 못한다.

**8. 걸러내는 기준과 순서.** 가상 키로 옮긴 뒤에 가르고, 위 "막는 조합"의 순서에서 먼저 맞는 것이 답이다. `key_code`로 가르면 플랫폼 대역의 값으로 적은 Alt+F4·F12나 수정자 없는 Enter(`first_platform_key + 0x0D`)가 거르는 표를 우회한다. 같은 키를 두 이름으로 적어도 같은 조합으로 겹침이 가려진다. 예약 조합의 표가 `system_reserved_chord`와 가상 키 표 두 곳에 있어 한쪽에 더하면 다른 쪽도 고친다. core test가 모든 이름 키 × 수정자 8조합에서 둘이 어긋나지 않는지 잠근다.

**9. ctest가 개발자 PC의 키를 쥐지 않게 하는 길.** ctest는 `scoped_hotkey_api`가 갈아 낀 가짜 OS만 부른다. 실제 `RegisterHotKey`를 부르면 도는 동안 개발자 PC의 키를 쥐고, 다른 프로그램이 그 조합을 쥐고 있으면 test가 실패한다. 가짜는 시스템 전체에서 (수정자, 가상 키)가 하나씩만 걸리는 것까지 흉내 낸다(`MOD_NOREPEAT`는 정체성에 넣지 않는다). 실제 호출은 숨은 `[.hotkey-live]`만 하고 손으로 돌린다. OS 자신은 F12를 막지 않는다. `reserved`로 막는 것은 라이브러리의 선택이다.

**10. 같은 조합이 겹칠 때 누가 이기는가.** 목록 차례가 정한다. 앞 항목이 걸고 뒤 항목은 OS를 부르지 않고 `conflict`다. 건 항목 앞에 새 항목이 서면 건 쪽을 풀고(`conflict`로 알린다) 새 항목을 걸며, 앞 항목이 빠지면 뒤 항목이 걸린다. 같은 목록이 지난 frame과 상관없이 늘 같은 결과를 낸다. 목록을 재배열하면 걸린 조합이 옮겨 갈 수 있다.

**11. 키 잡기 중에 새로 실은 항목.** 걸지 않고 키 잡기가 끝난 뒤의 처음 시도로 건다. 잡는 동안 걸면 OS가 그 조합을 먼저 가져가 잡는 칸이 받지 못한다. 라이브러리가 걸러 정하는 결과(`reserved`·`needs_modifier`·`invalid_*`)는 OS를 부르지 않으므로 바로 알리고, 걸림 여부의 보고는 끝난 뒤에 온다.

## 플랫폼

### Win32

- 주 창이 `hotkey_host` 하나(`hotkeys_`)를 쥐고 창을 만들 때 주 창 `HWND`와 OS 호출을 넘긴다. 거는 일은 `host_`가 선 뒤 frame이 올 때 한다. `RegisterHotKey`는 `user32`라 새로 링크할 것이 없다. 능력 플래그는 `publish_platform()`에 한 줄이고, 그 함수의 "이미 같으면 돌아간다" 조건에도 항이 있다. 늘 참이다(`clipboard_image_copy`와 같다).
- 레이어드 표시와 Direct3D 합성 주 창도 같다. 등록은 창 표면과 무관하다.
- 알려진 한계: 관리자 권한 창이 앞일 때 낮은 권한 앱의 조합은 UIPI로 오지 않는다. 잠금 화면·UAC 보안 데스크톱·다른 세션에서는 오지 않는다. 다른 프로그램이 먼저 건 조합은 못 건다. 저수준 키 훅을 쓰는 프로그램이 먼저 가져갈 수 있다.

### macOS

- `RegisterEventHotKey`로 걸고 앱 event target의 `kEventHotKeyPressed`로 받는다 ([hotkey_macos.h](../src/macos/hotkey_macos.h)). 손쉬운 사용 권한이 들지 않는다. 어떤 호출을 할지는 Win32와 같은 core의 `hotkey_sync`가 고른다.
- 조합은 Windows 식으로 옮긴다. Ctrl이 Command, Alt가 Option이다. 미리 거르는 조합(`reserved`)은 Windows의 표에 Command+Q·Command+Tab을 더하고, host가 표준 메뉴 항목을 세웠으면(`application_config::standard_menu_items`) Command+H·Option+Command+H·Command+M도 더한 것이다. 표를 따로 두지 않고 가상 키를 이름 키로 되돌려 `system_reserved_chord`에 묻는다. macOS가 따로 쥔 나머지 조합은 Carbon이 `conflict`로 답한다.
- 보고는 앱 delegate가 `window_delegate`를 구현했을 때만 닿는다.

### Android

- unsupported다. 앱이 뒤에 있을 때 키를 받는 길은 `AccessibilityService`의 키 필터나 입력기 서비스뿐이고 둘 다 `Service` 하위 클래스를 요구해 Java 클래스를 써야 한다(Java 소스 0줄 방침, [android-design.md](android-design.md)). 앞에 있는 동안의 하드웨어 키보드 단축키는 기존 키 이벤트 길이 처리한다.
- host는 `ui_frame::hotkeys`를 읽지 않는다. 받고 무시하고 로그도 없다(`taskbar`·`tray`와 같다). [android_app.cpp](../src/android/android_app.cpp) 550줄의 `set_ui_platform`은 필드를 이름으로 적으므로 `global_hotkeys`는 손대지 않아도 거짓이다. 보고 훅이 Win32 헤더에만 있어 Android는 `unsupported` 보고를 따로 내지 않는다. 앱은 능력으로 가른다. JNI도 Java도 쓰지 않는다.

## 다른 기능과의 관계

- **알림 영역 아이콘.** 받는 창은 tray가 정한 주 창이다. 새 창도 새 메시지 번호도 만들지 않는다.
- **메뉴 막대.** 메뉴 막대의 Alt 단독 판정은 "Alt를 누른 뒤 뗄 때까지 다른 키가 없었다"인데, 걸린 Alt 조합의 글자 키는 OS가 가져가 창에 오지 않는다. 그대로 두면 뒤이은 Alt 뗌이 메뉴 막대를 세운다. 그래서 `case WM_HOTKEY`는 눌림을 보내기 전에 주 창과 모든 보조 창·도킹 표면의 `window_surface::cancel_alt_tap()`을 부른다. 무장은 키보드 초점 표면에 서는데 그 표면은 주 창이 아닐 수 있고 `WM_HOTKEY`는 주 창으로만 오기 때문이다. 메뉴 막대의 이름 키 `alt_tap`은 VK가 없어 `invalid_key`로 걸러진다.

## 확인

- [hotkey_sync_tests.cpp](../tests/hotkey_sync_tests.cpp)(core): 대조 규칙(풀기 먼저, 번호를 다시 쓰지 않음, 겹침, 다시 걸기, 키 잡기), 걸러내는 조합과 `system_reserved_chord`의 일치, `win32_virtual_from_key`와 `key_mapping` 표의 왕복.
- [global_hotkey_tests.cpp](../tests/global_hotkey_tests.cpp)(`luil_tests`): 모든 VK가 앱 안 경로의 표와 왕복하는지, chord의 `MOD_*`·VK 변환, OS 오류 번호의 상태 변환을 본다.
  - 창 프로시저 길은 [tray_icon_tests.cpp](../tests/tray_icon_tests.cpp)와 같은 틀(`run_application_window`, frame을 주는 driver, 보고를 받는 delegate)에서 `WM_HOTKEY`를 게시해 본다. 새 주 창의 OS 호출은 `scoped_hotkey_api`가 가짜로 바꾼다(결정 9). OS의 실제 키 경로는 보지 않는다.
  - 숨은 `[.hotkey-live]`는 드문 조합(Ctrl+Alt+Shift+F13)을 실제 OS에 걸어 창 사이의 충돌과 풀기를 잰다. 개발자 PC의 키를 잠깐 쥐므로 ctest는 돌리지 않는다.
- [device_request_tests.cpp](../tests/device_request_tests.cpp): 기본 능력이 `global_hotkeys == false`인 것.
- [windows_page_tests.cpp](../tests/windows_page_tests.cpp)·[mobile_demo_page_tests.cpp](../tests/mobile_demo_page_tests.cpp): 데모의 전역 단축키 구역이 요청·보고·눌림을 줄에 보이는 것과, 능력이 거짓일 때의 안내 줄.
- 진짜 키를 눌러 `WM_HOTKEY`가 오는 길은 입력 데스크톱에서만 선다. 격리 데스크톱에서는 걸림과 충돌까지만 볼 수 있다.

## 범위 밖

- Windows 키 조합(결정 1), 스캔 코드 기준(결정 2).
- 뗌 사건과 자동 반복(`repeat` 칸), 누르는 동안만 켜지는 기능. 저수준 키 훅(`WH_KEYBOARD_LL`)은 키 로거와 같은 권한이라 쓰지 않는다.
- 한 id에 chord 여럿, 앱 안 `app_command`와 전역 조합의 충돌 helper, 조합을 고르는 중에 미리 검사하는 순수 함수(지금은 보고의 `reserved`·`needs_modifier`가 대신한다).
- 다시 걸기 타이머와 `retry` 칸(결정 6).
- 사용자 설정의 저장(앱의 몫이다. 문자열은 `shortcut_label`이 왕복한다), 창 앞세우기 정책, 다른 프로그램이 걸어 둔 조합을 알아내는 일.
- Android의 전역 키.

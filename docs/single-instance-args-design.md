# 둘째 인스턴스의 인자 넘기기

같은 이름의 두 번째 실행이 첫 실행에 명령 줄 인자와 작업 폴더를 넘기는 길이다. 둘째는 첫째의 주 창에 `WM_COPYDATA`로 보내고, 첫째는 파일 드롭처럼 `window_delegate` 콜백으로 앱에 건넨다. 첫 창을 앞으로 세울 권한도 둘째가 미리 넘긴다. macOS는 잠금 파일과 Unix 소켓으로 같은 일을 하고 Android·iOS는 `unsupported`다. 공개 형식은 [platform_services.h](../include/luil/app/platform_services.h)의 `instance_arguments`·`instance_send_options`·`single_instance::send_to_primary`와 [window_delegate.h](../include/luil/app/window_delegate.h)의 `window_delegate::on_instance_arguments`, [win32_window.h](../include/luil/win32/win32_window.h)의 `window_environment::instance`다.

## 문제

- 둘째가 첫째에 닿을 길이 없다. `single_instance`는 이름 있는 뮤텍스 `Local\luil-instance:<이름>`으로 첫째 여부만 가른다([platform_services_win32.cpp](../src/win32/platform_services_win32.cpp)의 생성자는 `ERROR_ALREADY_EXISTS`만 본다). 데이터를 나르는 길이 없다.
- 앱이 직접 짤 수도 없다. 주 창의 `HWND`와 프로시저는 공개 헤더에 없다. 앱은 파이프나 숨은 창을 따로 세우고 첫 창을 찾는 법, 크기 상한, 관리자 권한 창의 UIPI, 앞으로 세우기 권한을 앱마다 다시 푼다.
- 쓰임은 모두 "새 프로세스 + 인자"다. 탐색기에서 연결된 파일을 여는 것과 점프 목록의 작업이 그렇다. 알림 클릭은 [OS 알림](os-notification-design.md)의 COM 활성화기가 받아 이 길을 쓰지 않는다. 지금 데모는 둘째도 막지 않고 제목만 바꿔 띄운다([demo_main.cpp](../examples/demo_main.cpp)의 `single_instance`).
- 첫째는 앞 창이 아니어서 스스로 앞으로 서지 못한다. `focus_request::activate`는 앞 창이 아니면 OS가 막고 단추만 깜빡인다([ui_frame.h](../include/luil/app/ui_frame.h)). 둘째는 사용자의 동작으로 떴으므로 그 권한을 첫째에 넘겨 줄 수 있다.

## 공개 형식

`platform_services.h`는 `<chrono>`만 더한다. `include/luil/app`은 core 검사 범위라([verify_core_portability.cmake](../cmake/verify_core_portability.cmake)) OS 헤더가 없다. 새 공개 헤더는 없어 `luil.h`를 고치지 않는다.

```cpp
namespace luil {
    // 둘째가 첫째에 건넨 값이다. 라이브러리는 해석하지 않는다 (경로를 풀지도, 열지도 않는다).
    struct instance_arguments
    {
        // 보낸 쪽이 준 목록 그대로다. 실행 파일 경로(argv[0])는 앱이 넣어야 들어간다.
        std::vector<std::u8string> arguments {};
        // 보낸 프로세스의 작업 폴더다. 상대 경로를 풀 때 쓴다. 보내는 쪽이 늘 채운다.
        std::u8string working_directory {};
    };

    struct instance_send_options
    {
        // 첫 창이 설 때까지의 기다림과 답을 기다림을 합친 시한이다.
        std::chrono::milliseconds timeout { 3000 };
        // 첫째의 보이는 주 창을 앞으로 세운다 (규칙).
        bool activate { true };
    };

    class single_instance
    {
        // ... 기존 멤버
        [[nodiscard]] std::u8string_view name() const noexcept;
        // 첫째에 인자를 보내고 앱이 받을 때까지 기다린다. 둘째(`primary() == false`)가 어느 thread에서나 부른다.
        [[nodiscard]] platform_result send_to_primary(std::span<const std::u8string> arguments, const instance_send_options& options = {}) const;
    };
}

namespace luil {
    class window_delegate
    {
        // 같은 이름의 둘째가 보낸 인자다. UI thread의 주 창 프로시저 안에서 불린다. true면 앱이 받았다는 뜻이다.
        [[nodiscard]] virtual bool on_instance_arguments(app_host& host, const instance_arguments& arguments)
        {
            return false;
        }
    };
}

namespace luil::win32 {
    struct window_environment
    {
        // ... driver, policy, delegate
        // 이 프로세스의 단일 인스턴스다. 첫째이면 주 창이 인자를 받는다. 창보다 오래 살아야 한다.
        const single_instance* instance { nullptr };
        // 관리자 권한으로 도는 첫째가 낮은 권한 프로세스의 인자도 받는다 (결정 6).
        bool instance_from_lower_integrity { false };
    };
}
```

앱의 모양은 이렇다. 둘째는 인자를 보내고 끝내고, 첫째는 `environment.instance = &instance`로 받을 준비를 한다.

```cpp
const luil::single_instance instance { u8"my-app" };
if (instance.primary() == false)
    return instance.send_to_primary(std::span { arguments->data() + 1, arguments->size() - 1 }).ok() ? 0 : 3;
```

`win32_window.h`는 `platform_services.h`를 include한다. 비공개 파일은 `src/win32/instance_message.h`·`.cpp`다. 운반 형식의 짓기(`encode_instance_message`)와 읽기(`decode_instance_message`), 창 속성 이름(`instance_property_name`), 상한 상수가 든다. OS 호출이 없는 순수 변환이라 보내는 쪽과 받는 쪽이 같은 규칙을 쓰고 한 test로 본다. UIPI 열기 `allow_instance_message(HWND)`는 [window_messages.h](../src/win32/window_messages.h)의 `allow_shell_events` 옆에 둔다.

## 규칙

**보내기.** 아래 순서다.

1. 입력을 본다. 인자가 잘못된 UTF-8이거나 NUL을 품었거나, 항목이 4096개를 넘거나, 실을 크기가 256 KiB를 넘거나, 이름이 UTF-16 241 코드 단위를 넘으면 `failed`다. 아무것도 보내지 않는다. 객체가 서지 못했거나(빈 이름, 뮤텍스 오류: `status()`가 `ok`가 아니다) 옮겨 간 뒤의 빈 객체여도 `failed`다. 이름을 거르는 것은 첫째 여부를 보기 전이라 첫째 객체도 같은 답을 받는다.
2. `primary()`이면 `not_found`다. 보낼 첫째가 없다.
3. 시한 안에서 50 ms마다 첫 창을 찾는다. `EnumWindows`로 최상위 창을 훑어 `GetPropW(창, L"luil-instance:<이름>")`가 있는 첫 창이다. 숨은 창도 훑는다. 시한이 지나도 없으면 `not_found`다.
4. `activate`면 그 창의 프로세스에 `AllowSetForegroundWindow`를 건다. 둘째가 사용자 동작으로 뜬 것이 아니면 OS가 거절한다. 그래도 보내고 결과에 싣지 않는다.
5. `SendMessageTimeoutW(WM_COPYDATA, SMTO_ABORTIFHUNG | SMTO_BLOCK)`로 보내 답을 받는다. 부른 thread는 그동안 다른 메시지를 풀지 않는다. 그 사이 창이 사라졌으면(`ERROR_INVALID_WINDOW_HANDLE`) 50 ms 쉬고 3으로 돌아간다. 시한은 처음 하나라 돌아가도 늘어나지 않고, 쉴 틈이 없으면 `not_found`다.

| 상황 | 결과 |
| --- | --- |
| 첫째의 앱이 true | `ok` |
| 앱이 false, 또는 모양이 거절됨 | `failed` (받지 않았다) |
| 시한 안에 첫 창이 없다, 이 객체가 첫째 | `not_found` |
| 시한이 지났거나 첫째가 응답 없음 | `failed` (시한. 첫째가 나중에 받았을 수 있다) |
| `ERROR_ACCESS_DENIED` | `failed` (UIPI. 첫째가 더 높은 권한이다) |
| 입력 위반 | `failed` |

시한이 지난 보내기는 첫째가 나중에 받을 수 있다고 알려져 있다. 앱은 같은 인자를 되보내려면 중복을 견뎌야 한다.

**받기.**

- **표식.** `run()`이 `on_started` 뒤 창을 보이기 전에 주 창에 `SetPropW(L"luil-instance:<이름>", 1)`을 건다. 표식이 서면 받을 준비가 된 것이다(host와 delegate가 있다). `environment.instance`가 비었거나 첫째가 아니거나 host가 없는 smoke 모드거나 delegate가 없으면 걸지 않는다. 이름이 비었거나 241 코드 단위를 넘어 표식을 지을 수 없을 때도 걸지 않고 디버그 출력에 까닭을 남긴다. 같은 자리에서 `instance_from_lower_integrity`가 켜져 있으면 `allow_instance_message`를 건다(결정 6). host를 거두기 직전(`WM_CLOSE`·`WM_ENDSESSION`·`WM_DESTROY`)에 먼저 표식을 지운다. 닫기를 앱이 막아 창이 남으면 표식도 남는다.
- **받는 자리.** `application_window::handle_window_message`의 `case WM_COPYDATA`다. 주 창만 받는다. 표식이 없거나 `dwData`가 표식 상수가 아니면 기본 처리로 넘긴다.
- **검증.** 모양이 맞지 않으면 FALSE다. `lpData`는 이 호출 안에서만 유효해 그 안에서 `instance_arguments`로 옮긴다.
- **콜백.** UI thread에서 `on_file_dropped`처럼 불린다. 던진 예외는 삼키고(디버그 출력에 남긴다) false로 본다. 보낸 쪽이 끝나기를 기다리므로 곧 돌아와야 한다. 앱은 `host.post_app_message_ticketed`로 게시하고 표가 0이 아닌지를 답한다([file-watch-design.md](file-watch-design.md)의 `deliver`와 같다). 대화 상자나 막는 호출을 하지 않는다. 받은 메시지는 크기 조절 루프나 UIA 호출 안에도 도착하는데([window_messages.h](../src/win32/window_messages.h) 22~25줄) 게시만 하는 콜백은 안전하다.
- **앞으로 세우기.** 콜백 뒤 표지가 켜져 있고 주 창이 보이면(`IsWindowVisible`) 최소화는 `SW_RESTORE`로 되살리고 `SetForegroundWindow`를 부른다. 이 세 줄은 `advance_focus_request`의 활성화와 같아 helper 하나(`bring_window_forward(HWND)`, `application_window_activation.cpp`의 익명 namespace)로 합친다. 숨은 주 창(`ui_frame::main_hidden`)은 보이게 하지 않는다. 콜백이 true를 답하든 false를 답하든 같다. 보이게 하는 것은 앱이 메시지로 `main_hidden`을 풀고 `focus_request::activate`를 같이 싣는다.

**운반 형식.** `COPYDATASTRUCT`의 `dwData`는 표식 상수 `instance_message_tag`이고 형식 판을 값에 담는다. `lpData`는 UTF-16이다. 첫 코드 단위가 표지(bit 0은 앞으로 세우기, 나머지 비트는 0이어야 하고 아니면 거절한다)이고, 이어 작업 폴더와 인자가 각각 NUL로 끝난다. 인자 개수는 싣지 않고 끝까지 NUL로 끊어 읽는다. 인자가 없으면 작업 폴더의 NUL에서 끝나고, 빈 인자 하나는 NUL 하나라 이 둘이 갈린다. 글자 단위가 OS의 글과 같고 짝 없는 surrogate를 [utf8.h](../src/win32/utf8.h)가 걸러 준다. 크기는 256 KiB 이하, 항목은 4096개 이하다. 한 명령 줄이 32,767자를 넘을 수 없어 실제 크기는 상한 안에 든다. 항목 수는 한 글자 인자 만여 개로 넘길 수 있으나 파일 연결이나 점프 목록의 쓰임은 미치지 못한다. 보내는 쪽이 막고 받는 쪽도 거절한다. `WM_APP` 번호표는 프로세스 안 신호용이라 쓰지 않는다.

**신뢰.** 같은 데스크톱의 어느 프로세스든(UIPI가 막지 않는 한) 표식 창에 보낼 수 있고, 받는 쪽은 보낸 프로세스를 알 길이 없다. 라이브러리는 모양만 검사한다. 앱은 이 인자를 명령 줄과 같이 믿을 수 없는 입력으로 다룬다. 파일 연결이나 URL 프로토콜로 뜬 둘째의 인자는 문서와 웹 링크에서 온다([open_url](platform-services-design.md)이 scheme 허용 목록을 둔 이유와 같다). 뮤텍스는 세션 단위이고 창은 데스크톱 단위다. 같은 세션의 다른 데스크톱에 첫째가 있으면 `not_found`다.

**둘째의 순서.** (1) `single_instance`를 만든다. 첫째이면 평소대로 뜨고 `environment.instance`를 단다. (2) 둘째이면 argv[0]을 뺀 인자를 `send_to_primary`로 보낸다. (3) `ok`면 끝낸다. `failed`(받지 않았다)는 앱이 자기 창을 따로 열지 끝낼지 정한다. (4) `not_found`는 첫째가 막 끝났을 수 있다. 이 객체가 뮤텍스 핸들을 쥔 채라([platform_services_win32.cpp](../src/win32/platform_services_win32.cpp) 156줄 주석) 첫째가 끝나도 이 객체는 둘째로 남는다. 놓고 새로 만들면, 첫째가 이미 끝났을 때 새 객체가 첫째다. 되풀이할지는 앱의 몫이다.

화면이 없는 기능이라 배율·테마·고대비·움직임 줄이기와 닿지 않는다. 앞으로 선 창의 UIA 초점은 OS의 활성화를 따라 옮겨 간다.

## 결정

**1. 첫 창을 찾는 법.** 주 창에 이름 표식(창 속성)을 걸고 `EnumWindows`와 `GetPropW`로 찾는다. 창 클래스 이름과 무관하고, 숨은 주 창도 찾으며, 찾은 창이 곧 앞으로 세울 창이다. 따로 메시지 전용 창을 세우면 받은 것을 주 창으로 넘기는 연결이 더 든다. 이름은 속성 이름의 한계(255자)에 묶인다.

**2. 첫째가 이름을 아는 법.** `window_environment::instance`에 `single_instance` 포인터를 준다. 이름을 두 번 적지 않아 어긋날 수 없고, 첫째일 때만 표식이 선다. 이름 글을 따로 받으면 오타가 조용히 `not_found`가 된다. 그 객체는 창보다 오래 살아야 한다.

**3. 인자의 모양.** 인자 목록과 보낸 쪽 작업 폴더를 늘 싣는다. 목록은 경계가 살아 첫째가 따옴표 규칙으로 다시 쪼개지 않고, `launch_program`·`command_line_arguments()`와 모양이 같다. 어느 인자가 경로인지 라이브러리가 모르므로, 작업 폴더가 없으면 상대 경로가 첫째의 작업 폴더에서 풀려 틀린다. NUL을 품은 인자는 보내지 못한다.

**4. 소비의 뜻.** 콜백은 `bool`을 답한다. true는 `ok`, false는 `failed`다. 둘째는 거절되면 자기 창을 열 수 있어 인자가 조용히 사라지지 않는다. 기본 구현이 false라, `environment.instance`를 달고 콜백을 만들지 않은 앱에 보내면 늘 `failed`다(창은 앞으로 선다).

**5. 앞으로 세우기.** 둘째가 권한을 넘기고 첫째의 라이브러리가 콜백 직후 보이는 주 창을 세운다. 앱이 아무것도 하지 않아도 더블 클릭이 창을 보이고, 둘째가 아직 살아 있는 동안 세워 권한이 확실하다. 다르게 하려는 앱은 `activate = false`로 보내고 자기 `focus_request`를 쓴다.

**6. 관리자 권한 첫째의 UIPI.** 기본은 닫고 `instance_from_lower_integrity`를 켠 앱만 `ChangeWindowMessageFilterEx(WM_COPYDATA, MSGFLT_ALLOW)`로 연다. 셸 메시지와 달리 값을 싣는 메시지라, 열면 샌드박스 안의 프로세스를 포함해 낮은 권한 프로세스가 높은 권한 앱에 인자를 먹일 수 있다. 앱이 그 위험을 알고 켠다. 켜지 않은 관리자 권한 첫째에 보낸 둘째는 접근 거부 `failed`를 받는다.

**7. 첫 창이 아직 없을 때.** 시한(기본 3초) 동안 50 ms마다 다시 찾는다. 첫째가 막 떠서 `on_started`가 느린 경우를 덮는다. 첫째가 끝나는 중이거나 이름이 어긋나면 시한만큼 기다린 뒤에야 `not_found`다.

**8. 점프 목록.** 점프 목록은 `taskbar_request::jump_list`로 따로 있다([점프 목록](jump-list-design.md)). 고른 작업이 띄운 프로세스가 같은 `send_to_primary`를 쓰는 또 하나의 보내는 쪽이라 이 API에는 점프 목록을 위한 칸이 없다.

## 플랫폼

### Win32

- 보내는 쪽은 [platform_services_win32.cpp](../src/win32/platform_services_win32.cpp)에 든다. `state`가 이름을 쥔다. 작업 폴더는 `GetCurrentDirectoryW`로 읽는다. 호출은 `EnumWindows`·`GetPropW`·`GetWindowThreadProcessId`·`AllowSetForegroundWindow`·`SendMessageTimeoutW`이고 모두 user32라 새로 링크하는 것이 없다.
- 받는 쪽은 [application_window_activation.cpp](../src/win32/application_window_activation.cpp)의 `application_window::receive_instance_message`다. 받는 것이 주 창뿐이라 보조 창·popup과 공유하는 표면 계층(`window_surface.cpp`)에는 자리가 없다.
- 창 속성 이름은 뮤텍스 이름에서 `Local\`을 뺀 `luil-instance:<이름>`이다. 속성 이름은 대소문자를 가리지 않는 원자라 이름이 대소문자만 다른 두 앱은 뮤텍스가 달라도 표식이 같다고 알려져 있다. 이름은 뮤텍스와 달리 241 코드 단위로 묶인다. 생성자는 그대로다.
- 레이어드 표시와 Direct3D 합성 창은 같다. 창이 아니라 메시지만 쓴다.

### Android

`send_to_primary`는 `unsupported`를 답하고 `name()`은 받은 이름을 돌려준다. `primary()`가 늘 참이어도 `not_found`보다 `unsupported`가 먼저다. `window_delegate`의 훅은 데스크톱 host만 부른다. Android의 `app_delegate`에는 이 훅이 없다. 받을 길이 없는 까닭은 셋이다.

- OS가 앱마다 프로세스를 하나로 묶는다([platform-services-design.md](platform-services-design.md)). 둘째 프로세스가 생기지 않고, 앱을 다시 여는 요청은 Activity의 Intent로 온다.
- 살아 있는 Activity가 새 Intent를 받으려면 `onNewIntent`가 필요하다. `GameActivityCallbacks`([GameActivity.h](../third_party/game-activity-prep/include/game-activity/GameActivity.h) 162~298줄)에 새 Intent 콜백이 없다. 4.4.2 AAR의 `GameActivity.class`도 `getIntent`만 있고 `onNewIntent`가 없다.
- 재정의하려면 Activity 하위 클래스(Java)가 든다. [Java 0줄 방침](android-design.md#java-소스-방침)과 부딪히므로 하지 않는다. 매니페스트의 `singleTask`([Android 플랫폼 구조](android-design.md))는 Activity를 하나로 묶을 뿐 새 Intent를 네이티브에 건네지 않는다.

시작할 때의 Intent(`Activity.getIntent()`)는 JNI로 읽을 수 있다. 이 문서의 길이 아니라 [OS 알림](os-notification-design.md)의 콜드 스타트 몫이다.

### macOS

뮤텍스와 창 속성 대신 잠금 파일과 Unix 소켓이다. 상태 값과 입력 규칙은 Win32와 같다. 소스는 [single_instance_macos.mm](../src/macos/single_instance_macos.mm), 운반 형식은 [instance_message.h](../src/macos/instance_message.h), 받는 자리는 [single_instance_receiver.h](../src/macos/single_instance_receiver.h)다.

- **첫째 여부.** 사용자 임시 폴더(`confstr(_CS_DARWIN_USER_TEMP_DIR)`, 환경 변수가 아니다)의 `luil-instance-<이름의 SHA-256 앞 12바이트 16진>.lock`에 `flock(LOCK_EX | LOCK_NB)`을 건다. 잡으면 첫째다. 같은 사용자의 프로세스끼리만 보이고, 같은 프로세스의 두 객체도 서로 막아 한 프로세스에 첫째와 둘째를 세울 수 있다. 이름은 바이트로 해시해 대소문자만 다른 이름도 다르다(Windows 창 속성과 다른 점). 빈 이름·잘못된 UTF-8은 서지 못한 객체(`failed`)다.
- 끝나는 첫째는 잠금을 쥔 채로 잠금 파일을 지운다. 그 사이 옛 파일을 연 쪽은 잠근 뒤 경로의 파일 번호가 다른 것을 보고 다시 연다. 둘이 다른 파일을 잠가 둘 다 첫째가 되지 않는다. 프로세스가 죽으면 OS가 잠금을 놓고 남은 파일은 다음 첫째가 다시 쓴다.
- **표식.** 첫째의 host가 `macos::set_instance_receiver(instance, 받는 함수)`를 부르면 같은 이름의 `.sock`(권한 0600)을 열고 배경 thread가 받기 시작한다. Windows의 `SetPropW` 자리다. 부르기 전에는 소켓이 없어 둘째는 시한까지 찾다가 `not_found`다. `clear_instance_receiver`나 `single_instance`가 없어지면 소켓을 지운다. 잠금을 쥔 첫째만 소켓을 열므로 남은 소켓 파일(죽은 첫째의 것)은 지우고 연다.
- **보내기.** 입력 검사와 `not_found`의 차례가 Win32와 같다(이름 241 UTF-16 코드 단위 상한도 같다. 한 이름이 두 플랫폼에서 같은 답을 받게 한다). 작업 폴더는 `getcwd`다. 시한 안에서 50 ms마다 소켓에 잇는다. 없거나(`ENOENT`) 죽은 첫째의 것(`ECONNREFUSED`)이면 다시 찾는다. 이은 뒤 다 쓰고 답 한 바이트를 같은 시한까지 기다린다. 시한이 지나면 `failed`이고 첫째는 나중에 받을 수 있다. 답 없이 끊기면 받는 자리가 닫힌 것이라 다시 찾는다.
- **앞으로 세우기.** `activate`면 둘째가 macOS 14부터 첫째의 프로세스(`LOCAL_PEERPID`)에 앞 창 자리를 넘긴다(`NSApp`의 `yieldActivationToApplication:`, 둘째에 `NSApplication`이 있을 때). 표지는 받는 함수의 둘째 인자로 가고 세우는 것은 host의 몫이다.
- **받기.** 배경 thread가 받은 연결마다 보낸 사용자(`getpeereid`)가 같은지 보고, 머리와 몸을 2초 안에 읽어 모양을 본다. 모양이 틀리면 거절을 답한다. 맞으면 그 인자를 dispatch main queue에 넘겨 **메인 thread**에서 받는 함수를 부르고 그 답을 보낸 쪽에 돌려준다. 빈 함수와 던진 예외는 거절이다. 배경 thread는 메인 thread를 기다리지 않으므로 메인 thread가 막혀도 받는 자리를 닫는 일은 막히지 않는다.
- **운반 형식.** 머리 8바이트(`L` `I` `N` 판, 몸의 바이트 수 little endian)와 몸이다. 몸은 Win32와 같은 모양을 UTF-8로 싣는다: 표지 1바이트(bit 0은 앞으로 세우기), 작업 폴더 NUL, 인자 NUL…. 몸은 256 KiB, 항목은 4096개 이하다. 답은 한 바이트(1 받음, 0 거절)다.
- **신뢰.** 소켓은 그 사용자만 열 수 있는 임시 폴더에 있고 받는 쪽이 사용자를 한 번 더 본다. 같은 사용자의 어느 프로세스든 보낼 수 있는 것은 Win32와 같다. 앱은 이 인자를 명령 줄과 같이 믿을 수 없는 입력으로 다룬다.
- 앱 번들을 Finder에서 다시 열면 LaunchServices가 둘째 프로세스를 띄우지 않고 떠 있는 앱에 문서 열기를 보낸다. 이 길은 명령 줄이나 `open -n`으로 띄운 둘째의 몫이다. 문서 열기 이벤트를 받는 것은 범위 밖이다.

## 다른 기능과의 관계

- **OS 알림.** 알림 눌림은 COM 활성화기가 받는다([OS 알림](os-notification-design.md) 결정 4). 첫째가 끝나는 중에 COM이 띄운 둘째만 `-luil-notification` 인자를 이 길로 넘기고, 앱은 `notification_launch`로 걸러낸다.
- **점프 목록.** 항목의 인자 따옴표는 `win32::quote_argument`를 쓴다. 실행 파일은 셸 링크의 경로 칸에 따로 싣는다([점프 목록](jump-list-design.md)).

## 확인

- [instance_message_tests.cpp](../tests/instance_message_tests.cpp): 운반 형식의 왕복, 상한, 깨진 모양의 거절, 속성 이름과 241 코드 단위 경계.
- [platform_services_tests.cpp](../tests/platform_services_tests.cpp): 시험이 다른 thread에 세운 숨은 창(표식 + `WM_COPYDATA`를 기록하는 프로시저)으로 `send_to_primary`의 결과 표를 본다. 같은 thread의 창은 `SendMessageTimeoutW`가 시한 없이 프로시저를 바로 부르므로 시한 시험에 쓸 수 없다. 이름에는 프로세스 번호를 붙이고, 앞 창을 가져가지 않게 `activate = false`로 보낸다. 표지가 오는지 보는 한 번만 켜 보내며, 시험 창은 활성화되지 않는다.
- [win32_window_tests.cpp](../tests/win32_window_tests.cpp): 실제 주 창에서 콜백이 창을 만든 thread에서 불리는지, 콜백의 답·예외와 보낸 쪽의 결과, `instance`가 비거나 창이 닫히면 `not_found`인지, 숨은 주 창이 숨은 채로 남는지.
- [window_messages_tests.cpp](../tests/window_messages_tests.cpp): 없는 창에 `allow_instance_message`가 던지지 않는다.
- [macos_instance_message_tests.cpp](../tests/macos_instance_message_tests.cpp): macOS 운반 형식을 같은 경우로 본다. [macos_single_instance_tests.cpp](../tests/macos_single_instance_tests.cpp): 실제 잠금과 소켓으로 본다. 다른 프로세스에서 보내는 경우는 이 실행 파일을 숨은 test 하나로 다시 띄워 만든다.
- [windows_page_tests.cpp](../tests/windows_page_tests.cpp): 데모의 `둘째 인스턴스 인자` 줄. 데모를 `--send-to-first`로 띄우면 나머지 인자를 첫째에 보내고 끝난다. 창은 데스크톱 단위라 첫째와 둘째를 같은 데스크톱에서 띄워야 한다.

## 범위 밖

- Windows의 이름 있는 파이프·소켓. luil은 주 창을 늘 만들고 `main_hidden`으로 숨기므로 창 없는 프로세스는 없다.
- 첫째가 둘째에 글을 돌려주는 답. `bool` 하나뿐이다.
- 인자의 해석: 경로 절대화, 파일 열기, scheme 검사. 앱의 몫이다.
- 이름 둘 이상, 첫째 열거, 세션·데스크톱·사용자를 넘는 전달.
- Android의 새 Intent 받기와 `Activity.getIntent()` 읽기.
- OS의 앞 창 규칙을 넘는 편법(`AttachThreadInput` 등).

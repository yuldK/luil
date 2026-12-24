# 작업 표시줄 점프 목록

작업 표시줄 단추를 오른쪽 클릭하면 서는 점프 목록에 앱이 작업(task)을 싣는 길이다. 작업 하나는 "이 실행 파일을 이 인자로 띄운다"는 셸 링크다. 앱이 떠 있으면 새로 뜬 프로세스가 [인자 넘기기](single-instance-args-design.md)의 `single_instance::send_to_primary`로 첫째에 인자를 넘기고 끝난다. 앱은 `ui_frame::taskbar`의 새 칸 `jump_list`에 지금 바라는 목록을 싣고, UI thread가 바뀌었을 때만 `ICustomDestinationList`로 다시 짓는다. Win32와 macOS(Dock 메뉴, 아래 "macOS" 절)가 하고 Android·iOS는 `unsupported`다(받고 무시한다). 공개 형식은 [taskbar.h](../include/luil/app/taskbar.h)의 `taskbar_jump_task`·`taskbar_jump_list`·`taskbar_request::jump_list`와 [window_delegate.h](../include/luil/app/window_delegate.h)의 `jump_list_report`·`window_delegate::make_jump_list_message`다.

진행률·오버레이는 [작업 표시줄](taskbar-design.md)이 다룬다. 작업이 떠 있는 앱에 닿는 길은 [인자 넘기기](single-instance-args-design.md)가, 앱 식별은 [OS 알림](os-notification-design.md)의 `window_config::identity`가 준다.

## 문제

- 점프 목록을 짓는 코드가 없다. `src/`·`include/`·`examples/`·`tests/` 어디에도 `ICustomDestinationList`, `IShellLinkW`, `AddUserTasks`가 없다.
- 앱이 직접 짤 수는 있으나 맞추기 어렵다. 목록은 창이 아니라 앱 식별(AUMID)에 묶인다. 식별을 단 앱은 같은 id를 `SetAppID`로 줘야 하고, 어긋나면 목록이 다른 단추에 붙거나 보이지 않는다. 식별은 라이브러리가 `run_application_window` 안에서 건다([os-notification-design.md](os-notification-design.md)의 "앱 식별(Windows)"). 앱이 `wWinMain`에서 따로 지으면 이 순서와 id를 앱마다 다시 맞춘다.
- 목록은 프로세스 밖에 남는다. 셸이 사용자 프로필에 적어 두고 앱이 꺼진 뒤에도, 탐색기가 다시 뜬 뒤에도 보인다. 진행률·오버레이처럼 창이 사라지면 함께 사라지는 상태가 아니라, "지금 바라는 것"과 "지워 달라"를 갈라 말할 길이 든다.
- 작업은 새 프로세스다. 인자 넘기기가 서기 전에는 떠 있는 앱에 닿지 않고 창이 하나 더 떴다. 이제 `send_to_primary`가 있어 앱이 그 길을 쓰면 닿는다.

## 공개 형식

`include/luil/app/taskbar.h`, namespace `luil`. core 검사 범위라([verify_core_portability.cmake](../cmake/verify_core_portability.cmake)) OS 헤더가 없다. `<optional>`·`<vector>`만 더한다.

```cpp
namespace luil {
    // 점프 목록의 작업 하나다. 누르면 셸이 이 앱의 실행 파일을 `arguments`로 새로 띄운다.
    struct taskbar_jump_task
    {
        // 목록에 보이는 글이다. 비면 안 된다.
        std::u8string title {};
        // 실행 파일 뒤에 붙일 인자다. 따옴표는 라이브러리가 붙인다 (argv 경계가 그대로 산다).
        std::vector<std::u8string> arguments {};
        // 마우스를 올리면 보이는 설명이다. 비면 없다.
        std::u8string description {};
        // 아이콘 파일(.ico·.exe·.dll)의 절대 경로와 그 안의 번호다. 경로가 비면 이 실행 파일의 `icon_index`번이다.
        std::u8string icon_path {};
        int icon_index { 0 };

        [[nodiscard]] bool operator==(const taskbar_jump_task&) const = default;
    };

    struct taskbar_jump_list
    {
        // 셸의 "작업" 범주에 위에서 아래로 선다. 비면 이 앱의 목록을 지운다.
        std::vector<taskbar_jump_task> tasks {};

        [[nodiscard]] bool operator==(const taskbar_jump_list&) const = default;
    };

    struct taskbar_request
    {
        taskbar_progress progress {};
        taskbar_overlay overlay {};
        // 비어 있으면 셸의 점프 목록을 만지지 않는다 (기본). 값이 있으면 그 목록으로 다시 짓고, 작업이 없으면 지운다.
        // 주 창(`ui_frame::taskbar`)의 것만 읽는다. 독립 창(`ui_window::taskbar`)의 것은 읽지 않는다.
        std::optional<taskbar_jump_list> jump_list {};
    };
}
```

보고 형은 [window_delegate.h](../include/luil/app/window_delegate.h)의 `taskbar_report` 옆에 둔다.

```cpp
namespace luil {
    enum class jump_list_status
    {
        applied,     // 작업 목록을 지었다
        removed,     // 목록을 지웠다
        unavailable, // 셸 개체(ICustomDestinationList)를 만들지 못했다
        failed,      // 요청이 규칙 밖이거나 셸 호출이 실패했다. error에 까닭이 있다
    };

    struct jump_list_report
    {
        jump_list_status status { jump_list_status::applied };
        // 지은 작업 수다. 지웠거나 실패했으면 0이다.
        std::size_t tasks { 0 };
        std::u8string error {};
    };
    // window_delegate::make_jump_list_message(const jump_list_report&)  기본은 빈 메시지
}
```

앱의 모양은 이렇다. 첫째는 목록을 싣고, 작업이 띄운 둘째는 인자를 첫째에 넘기고 끝낸다.

```cpp
luil::taskbar_jump_list list {};
list.tasks.push_back({ .title = u8"새 메모", .arguments = { u8"--new-note" } });
frame->taskbar.jump_list = list;
```

비공개 파일은 `src/win32/jump_list.h`·`.cpp`다. 요청을 셸 링크 값으로 옮기는 순수 변환(`make_jump_task_links`)과 셸에 내는 `jump_list_writer`가 든다. 무엇을 할지(다시 짓기·지우기·그대로)는 core의 `src/host/taskbar_sync.h`에 있는 `jump_list_sync`가 고른다.

## 규칙

**선언 모델.** 진행률·오버레이와 같다. 앱은 frame마다 지금 바라는 목록을 그대로 싣고, UI thread가 `synchronize_taskbar`에서 주 창 단추를 맞춘 다음 마지막으로 낸 목록과 값으로 견준다. 같으면 아무것도 하지 않는다.

| 요청 | 셸에 하는 일 |
| --- | --- |
| 비어 있음 (`std::nullopt`, 기본) | 없다. 앞 실행이 지은 목록도 그대로 둔다 |
| 작업이 있는 목록 | 마지막으로 낸 것과 다르면 다시 짓는다 |
| 작업이 없는 목록 | 마지막으로 낸 것과 다르면 지운다 |

- 처음 낸 것은 없다고 본다. 그래서 첫 frame의 목록은 앞 실행이 지은 것과 같아도 한 번 다시 짓는다(셸에는 읽는 길이 없다). 빈 목록도 첫 번에 한 번 지운다.
- 값이 있다가 비어 있음으로 돌아가면 아무것도 하지 않고 마지막으로 낸 기록을 쥔다. 그 뒤 같은 목록이 다시 와도 호출이 없다.
- 비교는 값이다. 작업의 글·인자·아이콘 칸이 하나라도 다르면 목록 전체를 다시 짓는다. 셸에는 항목 하나만 바꾸는 길이 없다.
- 셸 호출은 사용자 프로필의 파일을 쓴다. 앱은 목록을 자주 바꾸지 않는다. 라이브러리는 바뀔 때마다 그대로 낸다(묶어 늦추지 않는다).
- 호출이 실패해도 낸 것으로 기록하고 재시도하지 않는다. 다음 변화에서 다시 한다. 보고는 셸에 낸 일마다 한 번이다.

**단추와 무관하다.** 목록은 창이 아니라 앱 식별에 묶이고 셸이 파일로 쥔다. 그래서 진행률과 달리 `TaskbarButtonCreated`를 기다리지 않고, 주 창이 숨은 동안(`main_hidden`)에도 낸다. 탐색기가 다시 떠도 다시 내지 않는다. 같은 앱의 독립 창 단추도 같은 식별이라 같은 목록을 보인다. 라이브러리는 끝날 때 목록을 지우지 않는다. 꺼진 앱의 단추(고정한 단추)에서도 작업을 누를 수 있어야 해서다([OS 알림](os-notification-design.md)이 식별 항목을 남기는 까닭과 같다).

**작업 짓기.** 작업마다 `IShellLinkW`(`CLSID_ShellLink`)를 짓는다.

- 경로는 이 프로세스의 실행 파일(`GetModuleFileNameW`)이다. 다른 프로그램을 띄우는 작업은 없다.
- 인자는 `win32::quote_argument`([command_line.h](../src/win32/command_line.h))로 하나씩 감싸 빈칸으로 잇는다. `CommandLineToArgvW`가 같은 목록으로 되읽는다. 작업 폴더는 정하지 않는다. 상대 경로 인자는 뜻이 없다.
- 제목은 링크의 `IPropertyStore`에 `PKEY_Title`(`VT_LPWSTR`)로 싣는다. 제목이 없는 셸 링크는 목록에 글이 서지 않는다. 설명은 `SetDescription`, 아이콘은 `SetIconLocation(경로, 번호)`이고 경로가 비면 실행 파일이다.
- `PKEY_Title` 값은 `propkey.h`가 내는 것과 같은 상수를 `jump_list.cpp`에 둔다. `PROPVARIANT`는 `CoTaskMemAlloc`으로 손수 짓고 `PropVariantClear`로 푼다. 그래서 `propsys`·`shlwapi`를 링크하지 않는다([작업 표시줄](taskbar-design.md)이 적은 `propsys`는 쓰지 않는다).

**검사.** 셸을 부르기 전에 모두 본다. 하나라도 어기면 셸을 부르지 않고 `failed`다.

- 작업마다 제목이 비지 않았다. 모든 글(제목·인자·설명·아이콘 경로)이 올바른 UTF-8이고 NUL이 없다.
- 이은 인자 줄과 설명은 1023 UTF-16 코드 단위 이하다. 셸 링크의 글 칸 상한(`INFOTIPSIZE`, 끝 NUL 포함 1024)이다. 아이콘 경로는 `MAX_PATH` 미만이다. 제목은 따로 묶지 않는다(셸이 자른다).
- 작업 수는 묶지 않는다. 셸은 화면 높이와 설정에 맞는 수만 보이고 나머지는 잘린다고 알려져 있다.

**다시 짓기.** 아래 순서다. 중간에 실패하면 `AbortList`로 거두고 `failed`다.

1. `CoCreateInstance(CLSID_DestinationList)`. 실패하면 `unavailable`이다. UI thread의 STA(`run_application_window`가 세운다)에서 부른다.
2. 앱 식별이 있으면 `SetAppID(identity.id)`. 없으면 부르지 않고 셸이 실행 파일에서 짓는 기본 식별을 쓴다(결정 5).
3. `BeginList`. 사용자가 지운 항목 목록이 오지만 작업 범주는 사용자가 지울 수 없어 읽지 않는다.
4. `CLSID_EnumerableObjectCollection`에 링크를 차례로 넣고 `AddUserTasks`.
5. `CommitList`. 성공하면 `applied`이고 `tasks`가 작업 수다.

**지우기.** 앱 식별이 있으면 `DeleteList(identity.id)`다. 없으면 `DeleteList`에 넘길 id가 없으므로 `BeginList`·`CommitList`로 빈 목록을 짓는다. 둘 다 `removed`다. 지은 목록이 없는 id를 `DeleteList`해도 성공한다. 그래서 첫 빈 목록이 앞 실행의 목록 없이 와도 `failed`가 아니다.

**인자의 길.** 작업은 앱의 실행 파일을 새로 띄우는 것이라 라이브러리가 인자를 해석하거나 첫째로 보내지 않는다. 앱은 같은 인자를 두 곳에서 받는다.

- 앱이 떠 있으면 새 프로세스가 둘째다. 앱이 `send_to_primary`로 첫째에 넘기면 첫째의 `window_delegate::on_instance_arguments`로 온다. 첫째는 앞으로 선다([인자 넘기기](single-instance-args-design.md) 결정 5).
- 앱이 꺼져 있으면 새 프로세스가 첫째다. 앱은 명령 줄(`command_line_arguments()`)로 같은 인자를 읽는다.
- 둘 다 명령 줄과 같이 믿을 수 없는 입력이다. 같은 데스크톱의 다른 프로세스도 같은 인자로 앱을 띄울 수 있다.

**접근성·배율·테마·움직임 줄이기.** 목록은 셸이 그리고 읽는다. luil은 글과 아이콘 자리만 준다. 고대비·배율·테마는 셸이 따른다. 제목과 설명은 보조 기술이 읽는 글이라 앱이 사람이 읽는 글로 준다.

## 결정

**1. 담는 자리.** `taskbar_request::jump_list`에 싣는다. 진행률·오버레이와 같은 frame 칸이고 적용 자리(`synchronize_taskbar`)도 같아, 앱이 작업 표시줄의 바라는 상태를 한 곳에서 짓는다. 독립 창의 `ui_window::taskbar`에도 같은 칸이 생기지만 주 창의 것만 읽는다.

**2. 손대지 않음과 지움.** `std::optional<taskbar_jump_list>`로 가른다. 비어 있으면 셸을 손대지 않고, 작업이 없는 목록이면 지운다. 목록이 프로세스 밖에 남으므로 둘을 가르지 않으면 앞 실행의 목록을 지울 길이 없거나, 점프 목록을 쓰지 않는 앱도 시작마다 셸을 부른다.

**3. 항목의 종류.** 작업(`AddUserTasks`)만 싣는다. 사용자가 항목을 지울 수 없는 범주라 `BeginList`가 돌려주는 지운 항목을 다룰 일이 없다. 사용자 범주는 사용자가 지운 항목을 다시 넣으면 `AppendCategory`가 실패해 지운 목록을 앱에 돌려줘야 하고, 최근 목록은 파일 형식 등록이 든다. 그래서 구분선과 범주가 없다.

**4. 아이콘의 원천.** 파일 경로와 번호(`SetIconLocation`)로 받고, 경로가 비면 실행 파일이다. 셸이 아이콘 자원을 직접 읽어 배율마다 알맞은 크기를 고르고, 요청을 값으로 견줄 수 있다. 실행 중에 지은 그림은 쓰지 못한다. 목록이 프로세스 밖에 남아 임시 `.ico`를 지울 때를 정할 수 없기 때문이다.

**5. 앱 식별(AUMID).** `window_config::identity.id`가 있으면 `SetAppID(id)`를 늘 부르고, 없으면 부르지 않는다. 식별을 단 앱은 단추와 같은 id에 목록이 붙고, 식별 없는 앱은 셸이 실행 파일에서 지은 기본 식별에 붙는다. 레지스트리 식별 항목이 없어도 `SetAppID`만으로 목록이 선다. 식별 없는 앱의 목록은 실행 파일 경로에 묶여, 실행 파일을 옮기면 따라가지 않는다.

**6. 상태 보고.** `window_delegate::make_jump_list_message(const jump_list_report&)`가 셸에 낸 일마다 한 번 알린다. `ICustomDestinationList`에는 읽는 길이 없어 알리지 않으면 앱이 실패를 모른다. `taskbar_report`는 단추마다 상태가 바뀔 때 오는 것이라 단추와 무관한 목록의 일을 섞지 않는다.

**7. 능력 플래그.** `ui_platform_capabilities::taskbar`를 그대로 쓴다. 참은 작업 표시줄 요청(진행률·오버레이·점프 목록)을 셸에 낼 수 있다는 뜻이고, 플랫폼과 COM 조건이 같아 값이 같다. 셸 개체가 따로라 드물게 하나만 서는 경우는 플래그가 가르지 못하고 보고의 `unavailable`이 말한다.

**8. 데모 작업의 인자.** 데모의 작업은 인자 넘기기의 `--send-to-first`를 앞에 단다(`--send-to-first jump:note`). 작업을 누르면 둘째가 떠 첫째의 창 페이지 `둘째 인스턴스 인자` 줄에 `[jump:note]`가 선다. 데모가 꺼져 있을 때 누르면 그 실행이 첫째라 `not_found`(종료 코드 3)로 끝나고 창이 뜨지 않는다.

## 플랫폼

### Win32

- `application_window`가 `jump_list_writer` 하나를 쥔다. `create()`가 `config_.identity.id`와 실행 파일 경로로 설정한다. smoke 모드는 host가 없어 적용 자리에 오지 않는다.
- 적용 자리는 [application_window_shell.cpp](../src/win32/application_window_shell.cpp)의 `synchronize_taskbar`다. 주 창 단추를 맞춘 다음, 독립 창을 훑기 전에 `frame->taskbar.jump_list`로 `jump_list_writer::apply`를 부르고 보고를 `make_jump_list_message`로 게시한다. 이 함수는 게시 wake와 단추 생성 메시지가 부르는데, 값 비교라 단추 생성에서 다시 짓지 않는다.
- 셸 개체는 호출마다 만들고 놓는다. 쥐어 둘 상태가 없고 목록을 바꾸는 일이 드물다. 모두 `ComPtr`이고 새로 링크할 라이브러리는 없다(`ole32`·`shell32`는 이미 있다).
- 레이어드 표시와 Direct3D 합성 창은 같다. 창을 쓰지 않는다.

### Android

- unsupported다. host는 `ui_frame::taskbar`를 통째로 읽지 않으므로 `jump_list`도 받고 무시한다. 로그도 없다. 능력 플래그(`taskbar`)는 거짓이다.
- 가까운 기능은 런처 숏컷(`ShortcutManager`)이다. JNI로 부를 수는 있으나 숏컷이 여는 Intent를 살아 있는 Activity가 받으려면 `onNewIntent`가 든다. `GameActivity`에 그 콜백이 없고 하위 클래스는 Java라 [Java 0줄 방침](android-design.md)과 부딪힌다([인자 넘기기](single-instance-args-design.md)의 Android 절과 같은 까닭). 범위 밖이다.

### macOS

- 점프 목록은 Dock 메뉴다. [dock_macos.h](../src/macos/dock_macos.h)의 `dock_host`가 같은 `jump_list_sync`로 목록이 바뀌었을 때만 `NSMenu`를 새로 짓고, host(`macos_app.mm`)의 `applicationDockMenu:`가 `dock_menu()`를 돌려준다. 작업마다 항목 하나이고 설명은 툴팁이다. 아이콘 칸은 읽지 않는다.
- 항목을 고르면 이 실행 파일을 작업의 인자로 새로 띄운다. 번들(.app)이면 `NSWorkspace`에 새 인스턴스(`createsNewApplicationInstance`)를, 맨 실행 파일이면 `NSTask`다. 떠 있는 첫째에 넘기는 일은 Windows와 같이 앱의 `single_instance`가 한다(macOS의 `single_instance`는 아직 없어 지금은 둘째가 그대로 뜬다).
- 메뉴는 앱이 떠 있는 동안만 있다. Windows처럼 앱이 끝난 뒤에 남지 않는다. 보고는 `jump_list_report`의 `applied`·`removed`·`failed`이고 `unavailable`은 없다. 제목이 비었거나 NUL·잘못된 UTF-8이 든 목록은 `failed`이고 앞서 지은 메뉴가 남는다.

## 다른 기능과의 관계

- **작업 표시줄.** `jump_list_sync`는 진행률·오버레이의 `taskbar_sync`·`taskbar_button`과 따로 돈다. 진행률·오버레이의 기본값 판정(`is_default`)은 점프 목록을 보지 않고, 단추 보고(`taskbar_report`)는 진행률·오버레이만 말한다.
- **인자 넘기기.** 작업이 띄운 프로세스는 [인자 넘기기](single-instance-args-design.md)의 `send_to_primary`와 `on_instance_arguments`로 첫째에 닿는다. 부르는 것은 앱이다.
- **OS 알림.** [OS 알림](os-notification-design.md)의 `window_config::identity`를 읽기만 한다.

## 확인

- [taskbar_sync_tests.cpp](../tests/taskbar_sync_tests.cpp)(core): `jump_list_sync`가 다시 짓기·지우기·그대로를 고르는 규칙. 비어 있음은 호출이 없고, 비어 있음을 지난 뒤 같은 목록도 호출이 없다.
- [jump_list_tests.cpp](../tests/jump_list_tests.cpp)(`luil_tests`): 작업이 셸 링크 값으로 옮겨지는 것, 인자 따옴표가 `CommandLineToArgvW`로 같은 목록이 되는 것, 규칙 밖 요청을 셸 앞에서 거절하는 것. 셸 호출 순서와 실패 때의 `AbortList`는 가짜 `ICustomDestinationList`를 꽂은 `jump_list_writer`로 본다.
  - 숨은 `[.jump-list-live]`는 `luil.test.jumplist` 식별로 실제 목록을 짓고 지운다. 사용자 프로필에 쓰므로 ctest는 돌리지 않는다. 중간에 멈추면 `[.jump-list-live-cleanup]`이 같은 id를 지운다.
- [windows_page_tests.cpp](../tests/windows_page_tests.cpp): 데모의 채우기·비우기가 요청에 실리고 보고가 반영 줄에 닿는 것, 독립 창 요청에는 목록이 없는 것.
- 셸 개체는 데스크톱과 무관하게 사용자 프로필에 쓴다. 격리 데스크톱에서 데모의 `점프 목록 채우기`를 눌러도 실제 `luil.Demo` 목록이 생긴다고 보고 `점프 목록 비우기`로 지운다.

## 범위 밖

- 구분선, 사용자 범주, 최근·자주 목록(결정 3). 파일 형식 등록과 `SHAddToRecentDocs`.
- 실행 중에 지은 그림의 아이콘(결정 4).
- 앱 제거 때 목록 지우기. 앱은 빈 목록을 실어 지운다. 제거기처럼 창이 없는 프로세스의 길은 없다.
- 작업이 띄운 프로세스의 인자 해석과 첫째로 보내기. 앱의 몫이다(인자 넘기기의 둘째 순서).
- Android 런처 숏컷.

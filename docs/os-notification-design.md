# OS 알림

앱 창 밖, 운영 체제의 알림 자리(Windows 토스트와 알림 센터, Android 알림 창, macOS 알림 센터)에 알림을 올리고 바꾸고 거둔다. 사용자가 누르면 앱이 앞으로 서고 누른 알림의 id가 앱 메시지로 온다. 창 안에 그리는 [toast_element](../include/luil/ui/toast_element.h)와는 다른 기능이다. 공개 형식은 새 헤더 `include/luil/app/notification.h`의 `notification`·`notification_event`·`notification_availability`와 자유 함수 `show_notification`·`close_notification`·`close_all_notifications`·`notification_status`·`notification_launch`, `app_delegate::make_notification_message`, `app_permission::notifications`, `ui_platform_capabilities::notifications`, Win32의 `window_config::identity`(`win32::app_identity`)와 `win32::unregister_app_identity`다.

Windows 쪽은 앱 식별(AUMID)도 이 기능이 세운다.

## 문제

- 알림을 올리는 코드가 없다. `src/`·`include/`에 WinRT(`Windows.UI.Notifications`), `RoGetActivationFactory`, AUMID 설정이 없고, Android 쪽에도 `NotificationManager` 호출이 없다.
- 앱이 직접 짜기 어렵다. Windows는 패키지 없는 앱이 토스트를 올리려면 앱 식별을 OS에 등록해야 하고, 클릭을 받으려면 이벤트가 오는 thread 풀에서 UI thread로 넘겨야 한다. 주 창 프로시저는 공개 헤더에 없다([win32_window.h](../include/luil/win32/win32_window.h)). Android는 `PendingIntent`가 Activity를 둘 세우지 않게 짓는 법과, Java 없이 누른 알림을 알아내는 법을 앱마다 푼다.
- 권한 틀은 있으나 값이 없다. `app_permission`은 `local_network` 하나뿐이다([device_request.h](../include/luil/app/device_request.h)). Android 13부터 알림에는 `POST_NOTIFICATIONS`가 든다.
- 창 앞세우기만으로는 안 된다. `focus_request::activate`는 앞 창이 아니면 OS가 막는다([ui_frame.h](../include/luil/app/ui_frame.h)). 알림 클릭은 OS가 주는 별도 활성화 길이다.

## 공개 형식

`include/luil/app/notification.h`, namespace `luil`. `include/luil/app`은 core 검사 범위라 OS 헤더가 없다. [platform_services.h](../include/luil/app/platform_services.h)처럼 선언은 여기, 정의는 플랫폼 층에 있다. `luil.h`가 include한다.

```cpp
namespace luil {
    struct notification
    {
        // 앱이 정한 키다. ASCII 글자·숫자와 `.` `_` `-`로 1~64자다. 같은 id로 다시 올리면 그 알림을 바꾼다.
        //  - OS의 활성화 인자로 나가고 눌림 사건이 이것만 돌려준다. 사용자 글을 담지 않는다.
        std::u8string id {};
        std::u8string title {};
        std::u8string body {}; // 비어도 된다
        // 알림 옆 그림이다. 비면 없다. 긴 변이 256 px를 넘으면 줄여 보낸다.
        ui_image image {};
        // 소리 없이 올린다.
        bool silent { false };
    };

    enum class notification_event_kind
    {
        activated, // 사용자가 눌렀다
        dismissed, // 사용자가 닫았다 (Windows만)
        failed,    // 올린 뒤 OS가 거절했다 (Windows만)
    };

    struct notification_event
    {
        notification_event_kind kind { notification_event_kind::activated };
        std::u8string id {};
        bool launched { false };       // activated: 이 클릭이 꺼져 있던 앱을 띄웠다
        std::u8string error {};        // failed: 진단 영문
        std::uint32_t lost_before { 0 }; // 이 사건 앞에서 버린 사건 수 (결정 8)
    };

    enum class notification_availability
    {
        available,
        blocked,           // 사용자·정책이 이 앱의 알림을 껐다
        permission_needed, // `app_permission::notifications`를 받아야 한다
        unsupported,       // 이 플랫폼·구성에는 길이 없다 (Windows 앱 식별이 없거나 서지 않았다)
    };

    // 모두 어느 thread에서나 부른다.
    [[nodiscard]] notification_availability notification_status();
    [[nodiscard]] platform_result show_notification(const notification& value);
    [[nodiscard]] platform_result close_notification(std::u8string_view id);
    [[nodiscard]] platform_result close_all_notifications();
    // 이 실행이 알림 클릭으로 뜬 것인가 (Windows의 활성화 표식). 앱은 이때 인자를 파일로 읽지 않는다. Android는 늘 거짓이다.
    [[nodiscard]] bool notification_launch(std::span<const std::u8string> arguments) noexcept;
}
```

- `app_delegate`(app_delegate.h 132줄 `make_permission_message` 뒤)에 `[[nodiscard]] virtual app_message make_notification_message(const notification_event& event)`를 더한다. 기본은 빈 메시지다. UI thread에서 불린다.
- `app_permission`은 끝에 `notifications`, `ui_platform_capabilities`는 끝에 `bool notifications { false }`를 더한다.
- Win32는 `window_config` 끝에 `app_identity identity {}`를 더한다.

```cpp
namespace luil::win32 {
    struct app_identity
    {
        // AUMID다. 비면 앱 식별을 세우지 않는다 (지금과 같다). 128자 이하, 공백 없음, `회사.제품` 꼴을 권한다.
        std::u8string id {};
        std::u8string display_name {}; // 알림의 앱 이름. 비면 caption.title
        std::u8string icon_path {};    // 앱 아이콘 파일(.png·.ico)의 절대 경로. 비면 적지 않는다
        bool activator { true };       // 꺼진 앱도 알림 클릭으로 띄운다 (결정 4)
    };
    // 앱 식별의 레지스트리 항목을 지운다. 앱의 제거 길에서 부른다. 없으면 `not_found`다.
    [[nodiscard]] platform_result unregister_app_identity(std::u8string_view id);
}
```

비공개 파일은 이렇다.

| 파일 | 몫 |
| --- | --- |
| `src/host/notification_queue.h`·`.cpp` (core) | 사건 대기열, 되보내기와 유실 수(결정 8), 큐를 비우며 앱에 내는 `deliver_notification_events`. 두 플랫폼이 같이 쓰는 id 규칙·UTF-8 검사·자르기(`prepare_notification_text`)와 Android 요청 번호도 여기 둔다. OS 헤더가 없다 |
| `src/win32/toast_payload.h`·`.cpp` | 토스트 XML을 짓는 순수 함수. 이스케이프·그림 주소·활성화 인자 |
| `src/win32/app_identity.h`·`.cpp` | AUMID 검증, 레지스트리 항목 짓기·쓰기·지우기, 활성화기 CLSID |
| `src/win32/notification_win32.h`·`.cpp` | 식별 적용(프로세스 AUMID), WinRT 호출, 이벤트 연결, 임시 그림, COM 활성화기. 헤더는 주 창이 잇는 비공개 자리다 |
| `src/android/notification_android.cpp` | 채널·`Notification.Builder`·`PendingIntent`를 JNI로 부른다 |
| `src/macos/notification_rules.h`·`.cpp` | macOS의 AppKit을 모르는 몫. 설정→공개 답·권한 상태, 알림→요청 값, 응답→사건, 띄운 눌림 가리기(`notification_launch_tracker`), 받는 자리가 서기 전의 사건 쥐기(`notification_relay`). core test에서 돈다 |
| `src/macos/notification_macos.mm`·`notification_center.h` | `UNUserNotificationCenter` 호출과 delegate. 헤더는 AppKit host가 잇는 비공개 자리다(받는 자리, 권한 조회·묻기) |

## 규칙

**올리기.** 아래 순서로 본다. id가 규칙 밖이거나 글이 잘못된 UTF-8이면 `failed`이고 OS를 부르지 않는다. 제목은 256, 본문은 1024 코드 포인트를 넘으면 앞의 255·1023개에 `…`을 달아 상한 안에 둔다. 이 상한은 라이브러리가 정한 것이다. `notification_status()`가 `available`이 아니면 `blocked`·`permission_needed`는 `failed`, `unsupported`는 `unsupported`다(결정 9). 같은 id는 바꾸기다. Windows는 tag(id)와 group(`luil`), Android는 tag(id)와 번호 0이다. `close_notification`은 그 하나를, `close_all_notifications`는 이 앱의 것을 모두 거둔다. 앱이 거둔 알림은 사건이 없다.

**토스트 XML.** `toast_payload`가 글로 짓고 `XmlDocument::LoadXml`로 읽는다. 템플릿은 `ToastGeneric`이고 `<text>` 둘(본문이 비면 하나), 그림이 있으면 `<image placement="appLogoOverride">`, `silent`이면 `<audio silent="true"/>`다. 글의 `& < > " '`는 개체 참조로 바꾸고, XML 1.0이 받지 않는 글자(탭·줄바꿈·복귀 밖의 U+0000~U+001F, U+FFFE·U+FFFF)는 뺀다. 짝 없는 surrogate는 UTF-8 검사에서 이미 걸린다. `launch` 속성에는 `luil:<id>`만 싣는다. 그림 주소는 `file:///` 절대 경로이고 공백·`#`·`%`를 백분율 부호화한다.

**thread.** 공개 함수는 어느 thread에서나 부른다. 부른 thread에 COM apartment가 없으면 프로세스에 MTA 사용 표를 한 번 올린다(`CoIncrementMTAUsage`). UI thread의 STA(`com_sta_scope`)에서는 그대로 부른다. Windows의 `Activated`·`Dismissed`·`Failed`는 thread 풀에서 온다. 처리기는 `FtmBase`를 단 agile 개체라 STA로 마샬되지 않는다. 그 처리기는 사건을 `notification_queue`에 넣고 주 창에 `notification_event_message`(`WM_APP + 6`, [window_messages.h](../src/win32/window_messages.h) 표 끝)를 게시하기만 한다. UI thread가 그 메시지에서 큐를 비우며 `make_notification_message`를 부르고 `post_app_message_ticketed`로 게시한다. 앱 상태를 thread 풀에서 만지는 길은 없다. 라이브러리는 올린 `ToastNotification`을 거둘 때까지 쥐어 처리기가 살아 있게 한다. 이 전역 상태는 정적 소멸을 하지 않는다. 프로세스가 끝날 때의 정적 소멸은 COM이 내려간 뒤일 수 있어 그때 WinRT 개체를 놓지 않는다. 주 창이 사건을 받는 자리에서 떨어지면(`detach_notification_window`, host를 거두기 전) 쥔 토스트의 처리기를 푼다.

**사건.** `Dismissed`의 까닭이 `UserCanceled`면 `dismissed`이고, `ApplicationHidden`(앱이 거둠)과 `TimedOut`(알림 센터로 옮겨 감)은 사건이 없다. `Failed`는 HRESULT 글을 실은 `failed`다. 눌림은 결정 4의 길로 온다. 눌림 사건 뒤 라이브러리는 보이는 주 창을 앞으로 세운다. 최소화는 되살린다. [인자 넘기기](single-instance-args-design.md) 결정 5와 같은 helper다. 숨은 주 창(`ui_frame::main_hidden`)은 보이게 하지 않는다. 앞 창을 빼앗지 않는 OS 규칙은 넘지 않는다. OS가 막으면 작업 표시줄 단추만 깜빡인다.

**앱 식별(Windows).** `identity.id`가 있으면 `run_application_window`가 `application_window`를 짓기 전에 한다(창보다 먼저여야 작업 표시줄 묶음이 맞는다). id가 규칙 밖이면 시작 실패다(잘못된 터치 설정과 같다). 규칙은 1~128 UTF-16 코드 단위, 올바른 UTF-8, 공백·제어 문자·백슬래시 없음이다. 백슬래시는 레지스트리 키의 구분자라 id가 하위 키로 갈린다. smoke test(`window_config::smoke_test`)는 id를 검사만 하고 적용하지 않는다.

1. `SetCurrentProcessExplicitAppUserModelID(id)`. 이 프로세스의 창은 모두 이 id로 묶인다.
2. `HKCU\Software\Classes\AppUserModelId\<id>`에 `DisplayName`, `IconUri`(있으면), `CustomActivator`(`activator`면)를 쓴다. 값이 같으면 쓰지 않는다. `DisplayName`은 `display_name`, 비면 caption 제목, 그것도 비면 id다. 이번 설정이 뺀 `IconUri`·`CustomActivator`는 앞 실행이 쓴 값을 지운다.
3. `activator`면 `HKCU\Software\Classes\CLSID\{clsid}\LocalServer32`에 `"<실행 파일>" -luil-notification`을 쓴다. CLSID는 AUMID에서 이름 기반 UUID(v5)로 짓는다. 앱이 GUID를 고르지 않아 데모의 값을 베낀 두 앱이 부딪히지 않는다.

쓰기에 실패하면 시작은 이어지고 `notification_status()`가 `unsupported`, `show_notification`이 그 오류 글로 `failed`다. 라이브러리는 항목을 스스로 지우지 않는다. 앱이 꺼진 뒤에도 알림 센터의 알림이 앱을 가리켜야 해서다. 지우는 것은 앱의 제거 길(`unregister_app_identity`)이다. 실행 파일을 옮기면 다음 실행이 경로를 고쳐 쓴다. `run_application_window` 전에 `show_notification`을 부르면 식별이 아직 없어 `unsupported`다.

**COM 활성화기.** `run()`이 `on_started` 뒤, 사건 받는 창을 단 다음에 `CoRegisterClassObject(clsid, CLSCTX_LOCAL_SERVER, REGCLS_MULTIPLEUSE)`로 `INotificationActivationCallback`을 짓는 클래스 개체를 건다(`register_notification_activator`). `window_environment::instance`가 있고 첫째가 아니면 걸지 않는다. 둘째가 걸면 COM이 어느 쪽으로 보낼지 모른다. host를 거두기 전에 `CoRevokeClassObject`로 푼다. 푸는 자리는 사건 받는 창을 떼는 `detach_notification_window` 안이라 host를 멈추는 세 자리의 줄이 하나씩이다. 걸지 못하면 떠 있는 동안의 눌림은 `Activated`로 받는다. UI thread STA(`run_application_window`가 세운다)에서 건 개체라 `Activate`가 UI thread의 메시지 펌프로 온다. `Activate`는 `invokedArgs`의 `luil:<id>`를 읽어 큐에 넣고 곧 돌아온다. 활성화기를 걸면 `Activated`는 잇지 않는다. 같은 눌림이 두 길로 오지 않게 하려는 것이다. 명령 줄에 `-luil-notification`이나 COM이 덧붙이는 `-Embedding`(`/Embedding`도, 대소문자 무시)이 있으면 `notification_launch`가 참이고, 그 실행의 첫 눌림은 `launched`다. `run_application_window`가 식별을 세울 때 명령 줄을 읽어 둔다.

**그림.** Windows는 `encode_png`([image_encode.h](../include/luil/ui/image_encode.h) 30줄)로 `%TEMP%\luil-notifications\<AUMID>\<id>-<번호>.png`에 쓴다. 같은 id를 바꾸거나 거두면 옛 파일을 지운다. 시작할 때 `ToastNotificationHistory::GetHistory`에 없는 id의 파일을 지운다. 알림 센터에 남은 알림이 그림을 잃지 않게 종료 때는 지우지 않는다. Android는 `Bitmap.createBitmap(int[], w, h, ARGB_8888)`로 `setLargeIcon`에 싣는다. 256 px 상한은 바인더 거래 크기를 넘지 않게 하려는 것이다.

**Android.** `application_context()`([java_vm.h](../src/android/java_vm.h) 27줄)로 부르므로 Activity 없이 어느 thread에서나 된다.

- 채널은 하나(`luil.default`, `IMPORTANCE_DEFAULT`)이고 첫 `show`에서 만든다. 이름은 앱 이름(`PackageManager.getApplicationLabel`)이다. `silent`는 API 31부터 `setSilent(true)`이고 그 아래는 채널 소리를 따른다.
- 작은 아이콘은 `ApplicationInfo.icon`이다. 단색 실루엣으로 그려져 모양이 뭉개질 수 있다. 앱 자원을 모르는 라이브러리가 고를 수 있는 유일한 값이다. 매니페스트에 `android:icon`이 없어 그 값이 0이면 framework 자원 `android.R.drawable.ic_dialog_info`를 쓴다([notification_icon.cpp](../src/android/notification_icon.cpp)). `setSmallIcon(0)`은 아이콘을 null로 두고, targetSdk가 22를 넘는 앱에서 `notify`가 그 알림을 `IllegalArgumentException`으로 거절하기 때문이다. 번호는 판마다 같다는 보장이 없어 박지 않고 `android/R$drawable`의 정적 필드를 JNI로 읽는다. `ic_dialog_info`는 API 1부터 공개 자원이고 꽉 찬 원판에서 "i"를 투명하게 뚫은 그림이라, 알파만 남기는 그리기에서도 원 안의 빈 "i"로 모양이 선다. 시스템의 기본 앱 아이콘 `sym_def_app_icon`은 뚫린 데가 없어 덩어리가 되고, `stat_notify_chat`·`stat_sys_warning`은 대화·경고라는 뜻이 실려 고르지 않았다. 그 값도 못 얻으면 `show_notification`은 `failed`이고 진단 글이 앱 아이콘과 framework 아이콘이 함께 없다고 말한다. 앱 정보를 읽지 못한 실패는 따로 `Failed to read the app icon for the notification.`이다. 앱 아이콘이 있으면 framework는 읽지 않는다.
- 본문은 `BigTextStyle`, `setAutoCancel(true)`다.
- 누르면 `PendingIntent.getActivity(context, 요청 번호, intent, FLAG_IMMUTABLE | FLAG_UPDATE_CURRENT)`가 뜬다. intent는 `getLaunchIntentForPackage`가 지은 런처 intent(MAIN/LAUNCHER, `FLAG_ACTIVITY_NEW_TASK`)에 extra `luil.notification.id`를 더한 것이다. task가 살아 있으면 그 task가 앞으로 온다.
- 시스템은 task를 시작한 intent와 새 intent가 `filterEquals`로 다르면 같은 task에 Activity를 하나 더 세운다. 그러면 처음 상태의 앱이 쓰던 화면을 덮는다. 그래서 알림의 intent를 홈 아이콘의 intent와 같게 둔다([notification_intent.cpp](../src/android/notification_intent.cpp)). 비교에 드는 data·identifier·category에 id를 넣지 않고, `getLaunchIntentForPackage`가 채운 패키지도 비운다. Android 13까지는 패키지만 달라도 다른 intent다. 앱이 딥 링크처럼 다른 intent로 시작됐을 때도 맨 위의 Activity를 다시 쓰도록 `FLAG_ACTIVITY_SINGLE_TOP`을 더한다. 계약대로 Activity가 `singleTask`면 둘째가 서지 않지만([Android 플랫폼 구조](android-design.md)), 그 요구를 빠뜨린 앱에서도 화면이 덮이지 않게 둔다.
- extra는 그 비교에 들지 않으므로 알림마다 PendingIntent를 가르는 것은 요청 번호뿐이다. 요청 번호는 id의 해시이고, 올라 있는 다른 알림이 그 번호를 쓰면 하나씩 올려 빈 번호를 쓴다(`choose_notification_request_code`). 쓴 번호는 알림의 `extras`에 `luil.notification.request`로 적고 `getActiveNotifications`로 다시 읽는다. 알림이 프로세스보다 오래 남으므로 프로세스 안의 표로는 가르지 못한다.
- 콜드 스타트는 첫 `APP_CMD_GAINED_FOCUS`에서 한 번(`start()` 밖, 한 번 플래그) `Activity.getIntent()`의 extra를 JNI로 읽어 `launched` 눌림으로 낸다. 초점이 오기 전에는 사건이 앱에 가지 않는다. `FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY`가 있으면(최근 앱에서 다시 연 것) 읽지 않는다. 읽은 뒤 `removeExtra`로 지워 Activity가 다시 서도 같은 프로세스에서 두 번 내지 않는다. 시스템이 프로세스만 거두고 task를 남겼으면 Activity가 처음의 intent로 다시 서므로, 알림을 눌러도 앱만 앞으로 오고 `launched`는 없다.
- `notification_status()`는 `areNotificationsEnabled()`와 채널 importance가 `NONE`인지를 본다. 꺼져 있고 `POST_NOTIFICATIONS`가 필요한데 없으면 `permission_needed`, 아니면 `blocked`다. 방해 금지 중에도 알림 창에는 들어가므로 `available`이다.

**권한.** `android_permission_name`([device_request.cpp](../src/android/device_request.cpp) 46줄)에 `notifications` case를 더한다. 기기와 targetSdk가 둘 다 33 이상이면 `android.permission.POST_NOTIFICATIONS`, 아니면 `nullptr`(`not_required`)이다. 묻기와 답은 `local_network`와 같은 길이다([기기 요청](device-request-design.md)의 권한 절). targetSdk 33 미만 앱이 33 이상 기기에서 돌면 시스템이 첫 채널을 만들 때 스스로 묻는다. 이때 `permission`은 `not_required`이고 답 전까지 `notification_status()`가 `blocked`다. Windows는 늘 `not_required`이고 끈 설정은 `notification_status()`가 말한다.

**접근성·배율·테마·움직임 줄이기.** 알림은 OS가 그리고 읽는다. luil은 글과 그림만 준다. Windows의 고대비·배율은 셸이 따른다. 움직임 줄이기도 셸 몫이다.

## 결정

**1. Windows 구현 길.** Windows SDK의 WinRT `Windows.UI.Notifications`를 ABI 헤더와 WRL로 직접 부른다. 런타임 재배포가 없고 정적 런타임(`/MT`)과 맞는다. Windows App SDK는 런타임 설치와 부트스트랩이 들고, `Shell_NotifyIcon` 풍선은 트레이 아이콘이 먼저 서야 하고 그림·갱신·사건이 빈약하다. C++/WinRT 헤더는 예외로 오류를 알리고 컴파일이 무거워 쓰지 않으므로 코드가 장황하다.

**2. 앱 식별 등록.** 라이브러리가 시작마다 `HKCU\Software\Classes\AppUserModelId\<id>`를 쓴다(규칙). 이 항목만으로 시작 메뉴 바로가기나 설치기 없이 빌드 폴더의 실행 파일이 토스트를 올리고, 사용자 권한만 든다. 항목은 남으므로 앱이 제거 길에서 지운다. 식별을 단 프로세스는 이전에 고정한 바로가기(속성 없음)와 작업 표시줄 단추가 갈려 사용자가 다시 고정해야 하고, `IconUri`는 이미지 파일 경로만 받아 실행 파일 리소스를 가리키지 못한다.

**3. 활성화기 CLSID.** AUMID에서 이름 기반 UUID(v5)로 짓는다. 같은 id면 늘 같고, 앱이 GUID를 다루지 않아 예제의 값을 베낀 두 앱이 서로의 실행 파일을 띄우는 일이 없다. 이름 공간은 `{6C75696C-9A1E-4B5C-8D27-3E51A06B94C2}`(`app_identity.h`의 `activator_namespace`), 이름은 AUMID의 UTF-8 바이트, SHA-1은 advapi32의 CryptoAPI(`CALG_SHA1`)다. 이름 공간을 바꾸면 모든 앱의 CLSID가 바뀌므로 고정한다.

**4. 클릭 활성화(Windows).** 앱이 꺼진 뒤의 클릭도 COM 활성화기로 받는다. 앱이 떠 있으면 COM이 첫째의 등록 개체로 바로 보내고, 꺼져 있으면 `LocalServer32`로 새 프로세스를 띄워 그 프로세스가 `run()`의 등록 뒤 `Activate`를 받는다. 프로세스 안 이벤트(`Activated`)만으로는 앱이 꺼진 뒤의 클릭을 받을 곳이 없고, URL scheme을 등록하면 웹 페이지의 링크도 앱을 띄울 수 있다. 첫째가 등록에 실패했거나 끝나는 중이면 COM이 띄운 둘째가 앱의 [인자 넘기기](single-instance-args-design.md)로 표식 인자를 첫째에 넘기고 눌림은 잃는다.

**5. Android 클릭 payload.** 누르면 앱을 앞으로 세우고, 꺼진 앱이면 시작 intent의 extra에서 id를 읽는다(규칙). 살아 있는 앱을 누르면 앞으로 오지만 사건이 없다. 새 intent를 받으려면 `onNewIntent`가 드는데 `GameActivityCallbacks`([GameActivity.h](../third_party/game-activity-prep/include/game-activity/GameActivity.h) 162~298줄)에 그 콜백이 없고 하위 클래스는 Java다. `getActiveNotifications`로 사라진 알림을 보는 것으로는 사용자가 밀어 지운 것과 가를 수 없다.

**6. 기능 범위.** 올리기·같은 id 바꾸기·거두기·무음·그림까지다. Android의 단추·답장·삭제 감지·예약은 `BroadcastReceiver` 하위 클래스(Java)가 들어 unsupported다. 진행률은 두 플랫폼 모두 Java 없이 되지만(`setProgress`, 토스트 데이터 바인딩) 바뀌는 상태라 갱신 규약이 따로 필요해 두지 않았다.

**7. 그림.** `ui_image`로 받아 Windows는 임시 PNG, Android는 Bitmap으로 보낸다(규칙). [작업 표시줄 오버레이](taskbar-design.md)와 같은 원천이다. 파일 경로로 받으면 Android가 쓰지 못하고, 실행 중에 지은 그림을 앱이 파일로 써야 한다. 그래서 라이브러리가 임시 파일 정리와 크기 상한을 진다.

**8. 유실.** UI thread가 사건을 inbox에 넣지 못하면(reject_newest, `post_app_message_ticketed`가 0) 큐에 되돌려 다음 `snapshot_wake_message`에서 다시 낸다. inbox가 차면 logic이 frame을 내므로 다시 낼 때가 온다. 큐가 64개를 넘으면 가장 오래된 것을 버리고 다음 사건의 `lost_before`에 세어, [파일 감시](file-watch-design.md) 결정 1처럼 조용한 유실이 없다. Android는 콜드 스타트 사건 하나뿐이라 같은 큐를 `APP_CMD_GAINED_FOCUS`에서 다시 비운다.

**9. 막힘.** 사용자가 알림을 끈 앱의 `show_notification`은 `failed`이고 까닭은 `notification_status()`가 말한다. 앱이 "알림이 꺼져 있다"를 보일 수 있게 하려는 것이다. Windows는 `ToastNotifier::get_Setting`이 `Enabled`가 아니면 `blocked`이고, `get_Setting`이 실패하면 막혔는지 알 수 없어 `available`로 보고 올린다. 집중 지원은 공개 API로 읽을 수 없어, `ok`인데 배너 없이 알림 센터로만 갈 수 있다.

**10. 공개 API 모양.** 자유 함수와 `app_delegate` 훅이다. `open_url`·`make_permission_message`와 같은 모양이고, 콜드 스타트 사건처럼 앱 객체가 서기 전의 사건도 host가 들고 있다가 낸다. 앱이 쥐는 객체로 두면 그 수명이 창 수명인 식별·활성화기와 어긋난다. 그래서 프로세스 전역 상태(식별, 쥔 토스트)가 라이브러리 안에 하나 있다.

**11. 활성화기를 끈 식별의 종료.** `app_identity::activator`가 거짓이면 주 창이 사건 받는 자리에서 떨어질 때 이 앱의 알림을 모두 거둔다(`ClearWithId`). 앱이 꺼진 뒤의 클릭을 받을 곳이 없어 눌러도 아무 일이 없는 알림이 남기 때문이다. 활성화기를 켠 앱(기본)은 거두지 않는다.

## 플랫폼

### Win32

- `notification_win32.cpp`가 공개 함수를 정의한다. `IToastNotificationManagerStatics`로 `CreateToastNotifierWithId(aumid)`, `IToastNotificationFactory`로 토스트를 짓고 `put_Tag`·`put_Group` 뒤 `Show`다. 거두기는 `IToastNotificationManagerStatics2::get_History`의 `Remove(tag, group, aumid)`·`Clear(aumid)`다. 링크에 `runtimeobject`를 더한다([src/CMakeLists.txt](../src/CMakeLists.txt) 646~667줄 목록).
- [win32_window.cpp](../src/win32/win32_window.cpp)에서 잇는 자리는 `run_application_window`의 식별 적용, `run()`의 `on_started` 뒤 사건 받는 곳(주 창 `HWND`) 등록과 활성화기 등록, `handle_window_message`의 `notification_event_message` case와 `snapshot_wake_message`의 다시 내기, host를 멈추는 세 자리 앞의 해제다. 능력은 [application_window_appearance.cpp](../src/win32/application_window_appearance.cpp)의 `publish_platform()`이 `notifications` 한 줄로 알린다. 그 값은 식별이 서고 팩토리를 얻었을 때 참이다.
- 레이어드 표시와 Direct3D 합성 창은 같다. 창을 그리지 않는다.

### Android

- 모두 기존 framework 클래스 호출이라 Java 소스는 0줄이다([Android 플랫폼 구조](android-design.md)의 Java 소스 방침). `NotificationChannel`은 API 26이라 minSdk 26(examples/android/app/build.gradle.kts 40줄)과 맞는다.
- [android_app.cpp](../src/android/android_app.cpp)에서 잇는 자리: `refresh_permissions`의 고정 목록(1024줄), `permission_book`의 칸과 `state` switch(1800~1815줄), `APP_CMD_GAINED_FOCUS` 분기(760줄 이후)의 콜드 스타트 읽기와 큐 비우기, 함수 `take_launch_notification`이다. `start()` 안은 `set_ui_platform`의 `.notifications = true` 한 줄뿐이다.
- 알림을 위해 main 매니페스트를 고치지 않는다. Activity의 `launchMode`는 알림이 아니라 Activity 하나 계약이 정한다([Android 플랫폼 구조](android-design.md)). mobile demo flavor 매니페스트에만 `POST_NOTIFICATIONS`를 더한다.
- 살아 있는 앱의 눌림 사건, `dismissed`, `failed`, 단추·답장·예약은 unsupported다(결정 5·6).

### macOS

UserNotifications(`UNUserNotificationCenter`, macOS 10.14+)를 부르고, 최소 판 11이라 `UNNotificationPresentationOptionBanner`·`List`를 그대로 쓴다. 옛 `NSUserNotificationCenter`는 11부터 폐기라 쓰지 않는다.

- **앱 번들.** 알림 센터는 번들 식별자가 있는 앱 번들에서만 선다. 맨 실행 파일에서 `currentNotificationCenter`를 부르면 예외가 나므로, `[NSBundle mainBundle]`의 식별자가 없거나 번들 경로가 `.app`이 아니면 알림 센터를 건드리지 않고 `notification_status()`가 `unsupported`, 공개 함수가 `unsupported`다(id 검사는 그 앞이다). 서명이 없는 번들은 알림 센터가 받지 않을 수 있어 예제는 ad-hoc 서명한다([빌드 체계](concepts/build-system.md#macos)). Windows의 앱 식별 등록에 해당하는 일은 번들의 Info.plist가 한다.
- **같은 번들 식별자의 옛 사본.** 알림 센터는 번들 식별자로 앱을 찾는다. 같은 식별자로 등록된 번들이 여럿이고 그 가운데 지운 빌드(옛 작업 폴더)가 LaunchServices에 남아 있으면, 올리기는 `ok`이고 알림 센터가 "전달됨"으로 세면서도 배너와 목록에 보이지 않을 수 있다. 지운 사본의 등록을 `lsregister -u <경로>`로 거두면 다시 보인다. 라이브러리가 고칠 일이 아니라 개발 기계의 일이다.
- **올리기.** 요청 id가 알림 id이고 같은 id의 요청은 알림 센터가 바꾸기로 다룬다. 제목·본문은 같은 규칙으로 자르고(`prepare_notification_text`), `silent`가 아니면 기본 소리를 단다. 그림은 긴 변 256 px PNG로 임시 폴더(`$TMPDIR/luil-notifications/<id>-<UUID>.png`)에 써서 `UNNotificationAttachment`로 붙인다. 알림 센터가 받으면 그 파일을 제 저장소로 옮기므로 라이브러리가 지울 것이 없고, 붙이기나 올리기가 실패하면 지운다. 그림을 붙이지 못하면 그림 없이 올린다(Android와 같다). 알림 센터의 답(`addNotificationRequest`의 완료)을 5초까지 기다려 `ok`·`failed`를 돌려준다. 답이 늦으면 `failed`이고 진단 글이 알림이 뒤늦게 뜰 수 있다고 말한다. 메인 thread에서 부르면 기다리지 않고 넘긴 것으로 `ok`다 — iOS는 앱이 앞에 있으면 답하기 전에 메인 thread에서 `willPresentNotification`을 부르므로, 메인 thread가 기다리면 서로 막혀 5초를 다 쓰고 `failed`가 된다. 그때의 거절은 표준 오류에 남긴다.
- **거두기.** `close_notification`은 그 id의 전달된 알림과 대기 요청을, `close_all_notifications`는 이 앱의 것을 모두 거둔다. 알림 센터가 답을 주지 않는 호출이라 늘 `ok`다.
- **상태와 권한.** `getNotificationSettings`를 5초까지 기다려 읽는다. 아직 묻지 않았으면 `permission_needed`, 거절이면 `blocked`, 허락(조용한 허락 포함)이면 `available`이다. 허락했어도 배너(`alertSetting`)와 알림 센터(`notificationCenterSetting`)를 모두 껐으면 보일 자리가 없어 `blocked`다. 답이 오지 않으면 결정 9의 Windows 규칙처럼 `available`로 보고 올린다. `notification_status()`는 묻지 않는다.
- **묻기는 앱이 한다.** `show_notification`도 허락을 묻지 않는다. 묻지 않은 앱의 올리기는 `failed`이고 앱은 `app_permission::notifications`를 묻는다. Android의 `POST_NOTIFICATIONS`와 같은 길이다. 올리기가 묻게 하면 앱이 모르는 순간에 OS 대화가 뜨고, 앱이 그 답을 `make_permission_message`로 받지 못한다. `notification_center.h`의 `notification_permission`(조회)과 `request_notification_permission`(`requestAuthorization`, 배너와 소리)을 host가 `app_host::config::permission`·`request_permission`에 잇는다. 묻기의 답은 메인 thread에서 오고 host가 `make_permission_message`로 낸다. 앱 번들이 아니면 `not_required`다.
- **사건.** delegate(`UNUserNotificationCenterDelegate`)는 알림 센터를 처음 쓸 때 건다. 앱이 앞에 있어도 배너를 띄우고 알림 센터에 남기며 소리는 올릴 때 단 것만 낸다(`willPresentNotification`). 응답(`didReceiveNotificationResponse`)은 메인 thread로 옮겨 사건으로 낸다. 기본 동작(알림 누름)과 그 밖의 동작은 `activated`, 닫음(`UNNotificationDismissActionIdentifier`)은 `dismissed`다. 닫음은 범주의 `CustomDismissAction`이 있어야 오므로 라이브러리는 모든 알림에 범주 `luil.default` 하나를 단다. 단추는 달지 않는다(결정 6). id 규칙 밖의 응답(라이브러리가 올리지 않은 알림)은 버린다. `failed` 사건은 없다. 거절은 올리기의 답으로 이미 돌려준다.
- **받는 자리.** 사건은 `notification_center.h`의 `set_notification_receiver`로 건 함수에 메인 thread에서 간다. host는 그 사건을 제 `notification_queue`에 넣고 `deliver_notification_events`로 `make_notification_message`를 불러 게시하고, 눌림이면 주 창을 앞으로 세운다(Windows와 같은 몫). 자리가 서기 전의 사건은 `notification_relay`가 결정 8의 규칙(64개, `lost_before`)으로 쥐었다가 걸 때 차례대로 낸다.
- **꺼진 앱의 눌림.** 알림 센터는 꺼진 앱의 알림을 누르면 앱을 띄우고 시작 뒤 delegate에 응답을 준다. 그래서 host는 `[NSApp run]` 전에 받는 자리를 건다(그때 delegate가 선다). 시작을 마치기 전(`NSApplicationDidFinishLaunchingNotification` 전)에 온 눌림, 그리고 마칠 때 AppKit이 알림으로 떴다고 알린(`NSApplicationLaunchUserNotificationKey`) 실행의 첫 눌림이 `launched`다. `notification_launch`는 늘 거짓이다. 인자로 오는 표식이 없다.
- **thread.** 공개 함수는 어느 thread에서나 부른다. 알림 센터의 완료 처리기는 다른 thread로 오므로 메인 thread에서 기다려도 막히지 않는다. 다만 올리기는 delegate를 거치므로 메인 thread에서 기다리지 않는다(위의 "올리기"). 받는 자리·띄운 눌림 표식은 메인 thread에서만 만진다. 전역 상태는 정적 소멸을 하지 않는다.
- **능력.** `ui_platform_capabilities::notifications`는 앱 번들일 때 참이다(`set_ui_platform`, macos_app.mm가 `notification_center_available()`을 싣는다). 권한이 없어도 참이다. 능력은 길이 있는지이고 권한은 `permission`이 말한다(Android와 같다).

## 다른 기능과의 관계

- **인자 넘기기.** 알림 눌림은 `send_to_primary`를 쓰지 않는다. 떠 있는 첫째는 COM으로 받는다(결정 4). 첫째가 끝나는 중의 경합에서만 COM이 띄운 둘째가 앱의 [인자 넘기기](single-instance-args-design.md) 길로 `-luil-notification` 인자를 넘기고, 앱은 `notification_launch`로 걸러낸다.
- **점프 목록.** [점프 목록](jump-list-design.md) 결정 5가 `identity.id`를 `SetAppID`에 쓴다.
- **기본 문구.** 라이브러리 기본 문구가 없다. 제목·본문은 앱이, 표시 이름은 앱이나 caption 제목이, 채널 이름은 앱 이름이 준다. [default-text](default-text-design.md) 규칙의 "앱이 아니면 만들 수 없는 글"이라 `default_text.h`를 include하지 않는다.

## 확인

- `tests/toast_payload_tests.cpp`(`luil_tests`): XML 이스케이프와 제어 문자 빼기, `launch`에 `luil:<id>`만 실리는지, 빈 본문·`silent`의 요소, 그림 주소의 부호화.
- `tests/app_identity_tests.cpp`(`luil_tests`): AUMID 규칙, 레지스트리 경로와 값, CLSID가 id마다 고정된 UUID v5인지, `notification_launch`의 표식. 등록·해제 왕복은 `luil.test.<pid>` id로 HKCU에 쓰고 test가 지운다. 시작할 때 남은 `luil.test.*`를 먼저 지운다. 숨은 test 둘(`[.notification-live]`·`[.notification-live-cleanup]`)은 실제 토스트를 올리고 거두므로 ctest가 돌리지 않는다.
- `tests/notification_queue_tests.cpp`(core): 순서, 거절된 사건을 되돌려 먼저 내는지, 64개 상한과 `lost_before`, 빈 메시지와 던지는 훅, id 규칙, 제목·본문 자르기, 잘못된 UTF-8의 거절.
- `tests/android_notification_icon_tests.cpp`(Android `luil_core_tests`, 기기 셸): 가짜 JNIEnv 표로 작은 아이콘 고르기를 본다. 앱 아이콘, `ic_dialog_info`, `missing`의 차례와 호출마다 넣은 실패(`unreadable`·`missing`)에서 예외와 지역 틀이 남지 않는지다.
- `tests/android_jni_order_tests.cpp`(Android `luil_core_tests`, 기기 셸): 알림 intent를 바꾸는 호출이 패키지 비우기와 `FLAG_ACTIVITY_SINGLE_TOP`뿐인지, 올라 있는 알림에서 id와 요청 번호를 읽는지, 호출마다 넣은 실패에서 예외가 남지 않는지를 본다. 겹친 번호를 옮기는 규칙은 `tests/notification_queue_tests.cpp`가 어느 플랫폼에서나 본다.
- `tests/device_request_tests.cpp`(core): `notifications`가 기기 API와 targetSdk가 모두 33 이상일 때만 `POST_NOTIFICATIONS`인지, 기본 능력이 거짓인지.
- `tests/win32_window_tests.cpp`(`run_placement_probe` 틀): 비공개 진입점으로 다른 thread에서 넣은 사건의 훅이 창을 만든 thread에서 불리는지, 숨은 주 창이 보이지 않는지, 규칙 밖 `identity`가 시작 실패인지.
- `tests/macos_notification_tests.cpp`(macOS `luil_core_tests`): 설정 → 공개 답과 권한 상태, 요청 값, 응답 → 사건, 띄운 눌림 가리기, 받는 자리가 서기 전의 사건 쥐기. 알림 센터를 부르지 않고 권한도 묻지 않는다.
- 자동 test는 `Show`를 부르지 않는다. 격리 데스크톱에는 셸이 없어 토스트가 그려지지 않는다고 보고, 알림 서비스는 세션 단위라 거기서 올린 토스트가 사용자 화면에 뜰 수도 있다.
- 데모의 알림 구역(`examples/demo/toasts_page.cpp`, `examples/mobile_demo/device_page.cpp`)은 core test에도 묶여 플랫폼을 부르지 않는다. 페이지는 intent만 던지고 셸이 공개 함수를 불러 답과 상태를 넘긴다. `demo_main.cpp`의 `--unregister-app-identity`는 식별을 지우고 끝낸다.

## 범위 밖

- 단추·인라인 답장·진행률·예약·배지 숫자(결정 6). 여러 채널과 채널 설정 화면.
- Android의 살아 있는 앱 눌림 사건과 닫힘 감지(Java 필요).
- 앱 식별의 자동 정리, 시작 메뉴 바로가기, 설치기 연동.
- 실행 파일 아이콘을 `IconUri`용 파일로 뽑는 일. 앱이 파일을 준다.
- 집중 지원 상태 읽기. 공개 API가 없다.
- 점프 목록([점프 목록](jump-list-design.md)이 다룬다).

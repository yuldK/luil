#pragma once

#include "luil/app/app_delegate.h"
#include "luil/app/app_host.h"
#include "luil/app/renderer_policy.h"
#include "luil/ui/ui_interaction.h"

// GameActivity의 native_app_glue가 정의하는 앱 상태다 (game-activity/native_app_glue).
// 앱의 `android_main`이 받은 것을 그대로 넘긴다.
struct android_app;

namespace luil::android {
    // Android 앱 하나의 설정이다.
    struct application_config
    {
        // 렌더러다. `automatic`은 Vulkan을 먼저 쓰고, 만들거나 그리다 실패하면 CPU로
        // 물러선다. 한 번 물러서면 그 Activity가 끝날 때까지 Vulkan을 다시 쓰지 않는다
        // (창이 다시 생겨도 CPU다). `gpu`는 Vulkan을 세우지 못하면 앱에 알리고 Activity를 끝낸다.
        renderer_mode renderer { renderer_mode::automatic };
        // Vulkan 렌더러를 **만들 때** 실패시킨다 (smoke test). Windows `window_config`의
        // `simulate_direct3d_failure`와 같은 자리다.
        bool simulate_gpu_failure { false };
        // Vulkan으로 이만큼 그린 뒤 다음 frame을 실패시킨다 (0이면 하지 않는다).
        // `simulate_direct3d_loss_after_frames`와 같다.
        int simulate_gpu_loss_after_frames { 0 };
        // 터치 몸짓의 시작 설정이다 (touch-pen-input-design.md).
        //  - 길게 눌러 메뉴가 열릴 때의 햅틱은 Android의 관례라 켜서 시작한다 (`long_press_haptic`). 사용자가 시스템에서
        //    터치 피드백을 껐으면 울리지 않는다. 앱이 끄려면 이 값을 거짓으로 둔다.
        touch_gesture_config touch { .long_press_haptic = true };
        // 길게 누름·이동 허용 거리는 시스템 설정으로 덮는다. 앱이 위 값을 직접 정하려면 끈다.
        bool use_system_touch_settings { true };
        // 앱이 고르는 입력 설정이다 (Windows `window_config::interaction`과 같은 값). 시작할 때 정하고 실행 중에는 바꾸지 않는다.
        interaction_preferences interaction {};
    };

    // 앱이 꽂는 세 조각이다. 셋 다 `run_application`이 돌아올 때까지 살아 있어야 한다.
    struct application_environment
    {
        logic_driver* driver { nullptr };
        interaction_policy* policy { nullptr };
        app_delegate* delegate { nullptr };
    };

    // 시스템 속성으로 렌더러 설정을 덮는다. 앱이 명령줄 없이 렌더러 경로를 재현하는 길이다.
    //  - `debug.luil.renderer` — `auto`, `cpu`, `gpu` (`parse_renderer_mode`의 값)
    //  - `debug.luil.simulate_gpu_failure` — `1`이면 Vulkan 생성을 실패시킨다
    //  - `debug.luil.simulate_gpu_loss_after_frames` — 이만큼 그린 뒤 Vulkan 손실을 주입한다
    // `adb shell setprop`으로 정하고 앱을 다시 띄우면 읽힌다. 정하지 않았거나 읽지 못한
    // 값은 그대로 둔다. `debug.` 속성은 셸만 쓸 수 있으므로 배포본에 남겨도 사용자가 바꾸지 못한다.
    void apply_debug_properties(application_config& config);

    // GameActivity 앱을 돌린다. 앱의 `android_main`에서 부르고, Activity가 끝날 때 돌아온다.
    //
    // **이 Activity의 매니페스트에는 `android:launchMode="singleTask"`가 있어야 한다.** 메인 thread 다리와 입력·키
    // 상태가 프로세스에 하나라 Activity 둘을 함께 둘 수 없다. 같은 앱을 여러 창으로 띄우는 것은 지원하지 않는다.
    //  - 앞의 Activity가 살아 있는데 둘째가 서면 둘째의 `run_application`은 아무것도 세우지 않고 Activity를
    //    끝낸 뒤 1을 돌려준다.
    //  - 끝낸 직후 다시 띄워 앞 Activity가 아직 지지 않은 것은 둘째가 아니다.
    //
    // 부른 thread(native_app_glue의 `android_main` thread)가 luil의 UI thread다. input과
    // logic thread는 `app_host`가 세운다 (docs/concepts/threading-model.md).
    //  - 표면은 하나다. 크기와 배율은 시스템 막대·컷아웃을 뺀 안전 영역의 것을
    //    `app_delegate::make_metrics_message`(폭 등급 포함)로 알리고, 그 자리에서 그린다.
    //    배율은 `density / 160`이라 논리 픽셀 1이 1dp다. 화면 분할·접는 기기의 크기 변경도 Activity를
    //    다시 만들지 않고 같은 길로 온다 (매니페스트의 `configChanges`). 이 함수가 던지면 다음 창·구성 알림이나 다시 재개할
    //    때 값이 같아도 다시 묻는다. 빈 메시지를 돌려준 값은 다시 묻지 않는다.
    //  - 보이고 사라질 때 `app_delegate::make_lifecycle_message`를 게시한다. 사라질 때가
    //    저장할 마지막 기회일 수 있다.
    //  - 터치·펜·마우스·키보드 입력을 옮긴다 (touch-pen-input-design.md). 텍스트 칸에 초점이
    //    서면 IME(GameTextInput)를 붙이고 소프트 키보드를 띄운다. 키보드가 올라오면 안전 영역이
    //    그만큼 줄고, policy의 `on_focus_moved`로 초점 칸을 다시 드러낸다
    //    (docs/concepts/text-input.md). 클립보드는 JNI로 다룬다.
    //  - 시작하자마자 프로세스의 JavaVM을 적어 `net::http_client`가 JNI를 쓸 수 있게 한다. 앱의
    //    매니페스트에 INTERNET 권한이 있어야 한다 (http-client-design.md).
    //  - frame의 popup은 주 표면 위에 겹쳐 그린다 (popup-overlay-design.md). popup이 떠 있는
    //    동안 뒤로 가기는 Esc처럼 popup을 닫는다. 보조 창(`ui_frame::windows`)은 무시한다.
    //  - 웹뷰(`ui_frame::webviews`)는 없다. 실은 웹뷰마다 `creation_failed`(`not_built`)를 한 번 알린다. `ui_frame::fullscreen`과
    //    `ui_frame::topmost`, `ui_command::window_toggle_fullscreen`은 logcat에 한 번 남기고 무시한다. 무엇이 없는지는 `ui_platform::capabilities`가 말한다.
    //  - 뒤로 가기는 열린 popup을 먼저 닫고, frame이 `ui_frame::back`을 실었으면 그 동작을 낸다.
    //    둘 다 없으면 Activity가 처리해 앱을 끝낸다. 끝날 때 `app_host::shutdown()`이 종료 신호와
    //    종료 저장을 돌린다. Android 16의 targetSdk 36 이상에서 뒤로 가기 키를 받으려면 매니페스트에
    //    `android:enableOnBackInvokedCallback="false"`가 있어야 한다.
    //  - 시스템의 밝은 모드, 동적 색(Android 12, `system_accent()`), 대비 설정(Android 14)을 따른다.
    //    상태 표시줄·내비게이션 막대의 아이콘은 그린 바탕에 맞춘다. 창 장식은 Java 메인 thread에서만
    //    바꿀 수 있어 luil이 링크의 `--wrap`으로 `GameActivity_onCreate`를 먼저 받는다.
    //  - frame의 기기 요청(`ui_frame::device`)을 바뀐 것만 Activity에 옮긴다 — 화면 방향, 시스템 막대
    //    숨김(몰입 모드)과 컷아웃, 볼륨 키 (device-request-design.md). 몰입 중에는 막대를 안전 영역에 세지
    //    않는다. 볼륨 키는 앱이 받겠다고 했고 보이는 동안만 앱에 간다.
    //  - 햅틱(`haptic_request`, `app_host::perform_haptic`)은 메인 thread에서 `performHapticFeedback`으로 낸다.
    //    사용자의 터치 피드백 설정을 따른다.
    //  - 실행 중 실패는 `app_delegate::on_runtime_failure`로 알린다. worker가 멈췄거나 그리지 못하면 훅이 돌아온 뒤
    //    Activity를 끝낸다. 앱이 그 실패를 받지 않았으면 실패의 글을 시스템 Toast로 보인 뒤 끝낸다.
    //  - 화면 남기기와 녹화(`capture_request`, `record_request`)는 지원하지 않는다. 요청마다 `capture_failed`로 답한다.
    // 반환값은 0이면 정상 종료, 1이면 시작에 실패했거나 치명적인 실행 중 실패로 끝난 것이다.
    int run_application(android_app* app, const application_config& config, const application_environment& environment);
}

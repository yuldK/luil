#pragma once

#include "luil/app/app_host.h"
#include "luil/app/notification.h"
#include "luil/ui/app_message.h"
#include "luil/ui/layout_metrics.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_events.h"

#include <string>

namespace luil {
    // 앱이 보이는 상태다. 플랫폼의 수명 주기를 앱이 알아야 하는 둘로 줄인 것이다. 앞에 선 앱인가(활성)가 아니다.
    //  - Android는 Activity의 `onStart`·`onStop`, iOS는 장면의 `sceneWillEnterForeground:`·`sceneDidEnterBackground:`다.
    //  - macOS는 창이 보이는가다. 앱을 숨기거나 창이 모두 최소화·가림·내림이면 background이고, 하나라도 다시 보이면 foreground다.
    //    다른 앱으로 넘어가도 창이 보이면 바뀌지 않는다. 활성·비활성이 필요한 앱은 `NSApplicationDidBecomeActiveNotification`·
    //    `NSApplicationDidResignActiveNotification`을 직접 받는다.
    //  - Windows는 알리지 않는다.
    enum class app_lifecycle
    {
        // 사용자에게 보인다 (Android `onStart`).
        foreground,
        // 사용자에게서 사라졌다 (Android `onStop`).
        // **저장할 마지막 기회일 수 있다.** 모바일 OS는 이 뒤에 종료 알림 없이 프로세스를
        // 거둘 수 있어, 종료 신호(`logic_driver::make_close_message`)만 믿을 수 없다.
        background,
    };

    // 실행 중에 난 실패의 종류다 (`app_delegate::on_runtime_failure`).
    enum class runtime_failure_kind
    {
        // logic이나 input thread가 예외로 멈췄다 (`app_host::faulted`). 새 frame도 입력 처리도 더는 없다.
        worker_stopped,
        // 표면을 그리지 못했다. 보조 창·popup·도킹 표면의 렌더러를 세우지 못했거나 새 크기로 맞추지 못한 것도 이것이다.
        render_failed,
        // 화면 남기기나 녹화(`capture_request`·`record_request`)를 하지 못했다. 녹화는 저장됐지만 frame을 흘린 때도 온다.
        capture_failed,
    };

    // 실행 중에 난 실패 하나다.
    struct runtime_failure
    {
        runtime_failure_kind kind { runtime_failure_kind::worker_stopped };
        // 개발자가 읽을 영어 진단이다. 비어 있지 않다. 사용자에게 보일 안내는 앱이 종류를 보고 짓는다.
        std::u8string message {};
        // 실패한 표면의 id다. 주 창과 `worker_stopped`는 빈 글이다.
        std::u8string surface {};
        // `capture_failed`면 요청한 파일 경로다. 어느 요청의 실패인지 이것으로 짝짓는다.
        //  - 녹화를 멈추다 난 실패에는 시작할 때의 경로가 실린다. 시작한 적 없는 녹화를 멈췄으면 빈 글이다.
        std::u8string path {};
        // 앱을 계속 돌릴 수 없다. 훅이 돌아오면 라이브러리가 창(Android는 Activity)을 닫는다.
        //  - `worker_stopped`와 주 창의 `render_failed`가 그렇다.
        //  - iOS 앱은 스스로 끝나지 않는다. 창을 닫지 않고 마지막 화면을 남긴 채 더 그리지 않는다.
        //  - iOS에서 앱이 받지 않은(`on_runtime_failure`가 거짓) 치명 실패 뒤에는 터치·키·글 입력·보조 기술의 실행도
        //    버리고 웹뷰의 페이지도 눌리지 않는다. 앱이 받았으면 입력은 앱의 몫이다 (docs/concepts/threading-model.md
        //    "실행 중 실패").
        bool fatal { false };

        [[nodiscard]] bool operator==(const runtime_failure&) const noexcept = default;
    };

    // 창(표면) 하나의 크기·배율과 폭 등급이다.
    struct window_metrics
    {
        // 앱이 배치할 자리의 크기다 (물리 픽셀). Android는 시스템 막대·컷아웃을 뺀 안전 영역이다.
        float width { 0.0f };
        float height { 0.0f };
        // 물리 픽셀 / 논리 픽셀이다.
        float scale { 1.0f };
        // 논리 폭(`width / scale`)의 등급이다 (기본 경계 600·840).
        window_width_class width_class { window_width_class::compact };
        // 앱의 자리에서 표면 끝까지의 거리다 (물리 픽셀). Android는 안전 영역 밖(상태 표시줄·제스처 막대·컷아웃)이고
        // Windows는 0이다. scrim·시트 바탕을 화면 끝까지 칠할 때 쓴다 (`window_surface`).
        edge_insets outside {};
        // 시스템이 키운 12sp 글자의 dp / 12다. Android 비선형 변환의 대표값이다.
        // 실제 크기는 scaled_font_size로 조회한다. 글자 설정만 바뀌어도 metrics를 다시 보낸다.
        float text_scale { 1.0f };
        // 시스템의 움직임 줄이기 설정이다 (`draw_context::reduce_motion`과 같은 값).
        // 참이면 앱이 든 전환·스프링은 길이 없이 끝값으로 선다 (`motion_duration`).
        bool reduce_motion { false };

        [[nodiscard]] bool operator==(const window_metrics&) const noexcept = default;
    };

    // 크기와 배율로 metrics를 짓는다. 폭 등급은 기본 경계로 매긴다. 배율이 0 이하면 1로 본다.
    [[nodiscard]] window_metrics make_window_metrics(float width, float height, float scale) noexcept;

    // root를 (0, 0)에서 `width × height`로 배치할 때, 그릴 수 있는 표면 전체를 tree 좌표로 본 사각형이다. 배치 문맥의
    // `surface`로 넘기면 scrim과 시트 바탕이 안전 영역 밖까지 칠해진다. `outside`가 0이면 root 자리와 같다.
    [[nodiscard]] rect_f window_surface(const window_metrics& metrics) noexcept;

    // 앱이 UI thread에 꽂는 훅이다. 플랫폼을 가리지 않는 부분이다.
    // 모든 메서드는 UI thread에서 불리고 기본 구현은 "아무 일도 하지 않음"이다.
    // 데스크톱 창만 갖는 일은 이것을 넓힌 `window_delegate`가 더한다 (luil/app/window_delegate.h).
    class app_delegate
    {
    public:
        app_delegate() = default;
        app_delegate(const app_delegate&) = delete;
        app_delegate(app_delegate&&) = delete;
        app_delegate& operator=(const app_delegate&) = delete;
        app_delegate& operator=(app_delegate&&) = delete;
        virtual ~app_delegate() = default;

        // 창(표면)과 host가 준비된 직후다 (이벤트 루프 전).
        // 시작 메시지(글꼴 목록, 시작 문서 열기 등)를 여기서 게시한다.
        //  - 던지면 예외가 `run_application…`을 부른 쪽으로 나간다. iOS는 거두고 진단만 남긴다.
        virtual void on_started(app_host& host)
        {
            static_cast<void>(host);
        }

        // 실행 중에 실패가 났다. **UI thread에서, 이벤트 하나를 처리하는 차례에** 실패 하나마다 한 번 부른다. 그리기나 입력
        // 처리 도중에는 부르지 않으므로 여기서 대화상자를 띄워도 된다.
        //  - 참이면 앱이 받았다는 뜻이고 라이브러리는 사용자에게 아무것도 보이지 않는다. 거짓(기본)이면 `failure.fatal`인
        //    실패를 라이브러리가 사용자에게 알린다. Windows는 메시지 상자, macOS는 NSAlert, iOS는 UIAlertController,
        //    Android는 시스템 Toast다. 진단은 답과 관계없이 남긴다.
        //  - `failure.fatal`이면 답과 관계없이 훅이 돌아온 뒤 끝낸다 (iOS는 `runtime_failure::fatal`의 설명). 저장하지 않은
        //    일을 지킬 마지막 자리다. 그 뒤에 난 실패는 앱에 알리지 않고 진단만 남긴다.
        //  - `worker_stopped`면 logic이나 input thread가 이미 멈췄다. logic이 멈췄으면 `host`에 게시한 메시지는 처리되지
        //    않으므로 저장은 여기서 직접 한다. 멈춘 thread가 던지기 전까지 만지던 상태는 반쯤 바뀌었을 수 있다.
        //  - 이 훅이 돌아올 때까지 다른 실패는 기다리고 사용자의 닫기도 미뤄진다. 훅이 던지면 받지 않은 것으로 본다.
        //  - 종료 중에(`logic_driver::make_close_message`를 처리하다) 난 예외는 알리지 않고 진단만 남긴다.
        [[nodiscard]] virtual bool on_runtime_failure(app_host& host, const runtime_failure& failure)
        {
            static_cast<void>(host);
            static_cast<void>(failure);
            return false;
        }

        // 파일·폴더 대화상자의 결과다. 취소·실패·미지원도 구별해 알린다.
        [[nodiscard]] virtual app_message make_file_dialog_message(const file_dialog_result& result)
        {
            static_cast<void>(result);
            return {};
        }

        // input thread가 요청한 앱 UI 명령이다 (파일 dialog, shell 실행 등).
        //  - 안에서 모달을 돌려도 된다. 그 사이 창이 닫히거나 세션이 끝나도 `host`는 이 함수가 돌아올 때까지 유효하고,
        //    멈춘 뒤에 게시한 것은 버려진다.
        //  - 던지면 진단을 남기고 그 명령만 버린다.
        virtual void execute_app_ui_command(app_host& host, const app_ui_command& command)
        {
            static_cast<void>(host);
            static_cast<void>(command);
        }

        // 창 크기·배율이 바뀌었다.
        // 반환 메시지는 app inbox로 간다.
        // 빈 메시지는 게시하지 않는다.
        [[nodiscard]] virtual app_message make_window_metrics_message(float width, float height, float scale)
        {
            static_cast<void>(width);
            static_cast<void>(height);
            static_cast<void>(scale);
            return {};
        }

        // 창 크기·배율이 바뀌었다 — 폭 등급을 함께 받는 짝이다. host는 이것을 부른다.
        // 기본은 위의 세 값짜리를 부르므로, 폭 등급이 필요한 앱만 이것을 넓힌다. 이름이 다른 것은 기존 앱이 세
        // 값짜리만 넓혔을 때 이것을 가리지 않게 하려는 것이다 (같은 이름의 가상 함수 하나만 넓히면 나머지가 가려진다).
        [[nodiscard]] virtual app_message make_metrics_message(const window_metrics& metrics)
        {
            return make_window_metrics_message(metrics.width, metrics.height, metrics.scale);
        }

        [[nodiscard]] virtual app_message make_system_appearance_message(const system_appearance& appearance)
        {
            static_cast<void>(appearance);
            return {};
        }

        // 앱이 보이거나 사라졌다.
        // 반환 메시지는 app inbox로 간다. 빈 메시지는 게시하지 않는다.
        //  - 데스크톱 창(Win32)은 지금 이것을 부르지 않는다. 창이 닫히기 전까지 프로세스가
        //    살아 있고 종료 신호가 저장을 맡기 때문이다.
        [[nodiscard]] virtual app_message make_lifecycle_message(app_lifecycle lifecycle)
        {
            static_cast<void>(lifecycle);
            return {};
        }

        // OS가 배경 작업 시간이 다 됐다고 알렸다 (iOS의 만료 처리기, `background_work`). host는 쥐고 있던 시간을 이미 모두
        // 돌려주었고 앱은 곧 멈춘다. 뒤에 머문 한 번에 한 번만 불린다.
        // 반환 메시지는 app inbox로 간다. 빈 메시지는 게시하지 않는다. 배경 작업 시간이 없는 플랫폼은 부르지 않는다.
        //  - logic thread가 아직 저장하는 중이면 이 메시지는 저장이 끝난 뒤에야 처리된다. 저장 도중에 멈출 때를 알려면 저장하는
        //    쪽이 `app_host::hold_background_work`로 쥔 값의 `expired`를 본다.
        [[nodiscard]] virtual app_message make_background_expired_message()
        {
            return {};
        }

        // 클립보드의 파일 목록을 읽었다 (`clipboard_files_paste_request`의 답). 반환 메시지는 app inbox로 간다.
        // 빈 메시지는 게시하지 않는다. 파일이 없거나 플랫폼이 다루지 않아도(`supported` 거짓) 답은 온다.
        //  - 이 메시지는 app inbox가 가득 차도 잃지 않는 길로 간다 (`app_host::post_app_message_holding`). 훅이 던지거나 빈 메시지를
        //    돌려주면 답은 없다 (던진 것은 진단만 남는다).
        [[nodiscard]] virtual app_message make_file_clipboard_message(const file_clipboard_content& content)
        {
            static_cast<void>(content);
            return {};
        }

        // 클립보드의 내용이 바뀌었다 (이 앱이 넣은 것도 포함). 반환 메시지는 app inbox로 간다.
        // 빈 메시지는 게시하지 않는다. Win32(`WM_CLIPBOARDUPDATE`), macOS(`changeCount`를 견줌), iOS
        // (`UIPasteboardChangedNotification`)가 알린다. Android는 아직 알리지 않는다.
        [[nodiscard]] virtual app_message make_clipboard_changed_message(const clipboard_change& change)
        {
            static_cast<void>(change);
            return {};
        }

        // 물은 권한에 사용자가 답했다 (`app_host::request_permission`). 반환 메시지는 app inbox로 간다.
        // 빈 메시지는 게시하지 않는다. 거절도 답이다 — `denied`로 온다.
        [[nodiscard]] virtual app_message make_permission_message(app_permission permission, permission_state state)
        {
            static_cast<void>(permission);
            static_cast<void>(state);
            return {};
        }

        // OS 알림에 사건이 있었다 (`show_notification`, os-notification-design.md). 반환 메시지는 app inbox로 간다.
        // 빈 메시지는 게시하지 않는다.
        //  - inbox가 차서 게시하지 못하면 라이브러리가 사건을 되돌려 두었다가 다음 frame 게시 때 다시 부른다. 그래서 같은 사건으로
        //    두 번 이상 불릴 수 있다. 메시지만 짓고 다른 일을 하지 않는다.
        //  - 눌림 사건 뒤 라이브러리가 보이는 주 창을 앞으로 세운다 (숨은 주 창은 그대로다).
        [[nodiscard]] virtual app_message make_notification_message(const notification_event& event)
        {
            static_cast<void>(event);
            return {};
        }

        // 텍스트 칸에 붙여넣으려던 글이 상한을 넘어 아무것도 넣지 않았다. 반환 메시지는 app inbox로 간다. 빈 메시지는
        // 게시하지 않는다.
        //  - 이 훅을 다루지 않으면 사용자에게는 붙여넣기가 아무 일도 하지 않은 것으로 보인다. 앱이 까닭을 알린다.
        //  - 그래도 받으려면 logic thread에서 `app_host::post_clipboard_request`에 `max_units`를 올린
        //    `clipboard_paste_request`를 넣거나, `clipboard_data_paste_request`로 글을 직접 읽어 앱이 다룬다.
        //  - UI thread에서 불린다. 메시지만 짓는다.
        //  - 이 메시지는 app inbox가 가득 차도 잃지 않는 길로 간다 (`app_host::post_app_message_holding`). 훅이 던지거나 빈 메시지를
        //    돌려주면 답은 없다 (던진 것은 진단만 남는다).
        [[nodiscard]] virtual app_message make_paste_rejected_message(const clipboard_paste_rejection& rejection)
        {
            static_cast<void>(rejection);
            return {};
        }

        // 클립보드의 글과 그림을 읽었다 (`clipboard_data_paste_request`의 답, image-clipboard-design.md). 반환 메시지는 app inbox로 간다.
        // 빈 메시지는 게시하지 않는다. 그림이 없거나 읽지 못해도 답은 온다. 그림은 풀지 않은 바이트라 앱이 logic thread에서
        // `decode_clipboard_image`로 푼다 — 이 훅은 UI thread에서 불리므로 여기서 풀지 않는다.
        //  - 이 메시지는 app inbox가 가득 차도 잃지 않는 길로 간다 (`app_host::post_app_message_holding`). 훅이 던지거나 빈 메시지를
        //    돌려주면 답은 없다 (던진 것은 진단만 남는다).
        [[nodiscard]] virtual app_message make_clipboard_data_message(const clipboard_data& data)
        {
            static_cast<void>(data);
            return {};
        }

        // 초점 칸의 글이 플랫폼 입력기 연동의 크기 상한을 넘어 화면 키보드의 편집을 받지 못한다. 반환 메시지는 app inbox로
        // 간다. 빈 메시지는 게시하지 않는다. Android만 부른다 (docs/concepts/text-input.md의 Android IME).
        //  - 상한을 넘는 칸에 초점이 섰거나 칸의 글이 상한을 넘게 됐을 때, 그리고 상한을 넘기는 입력기 입력을 버렸을 때
        //    불린다. 읽기 전용 칸은 알리지 않는다.
        [[nodiscard]] virtual app_message make_text_input_limit_message(text_input_target target)
        {
            static_cast<void>(target);
            return {};
        }
    };
}

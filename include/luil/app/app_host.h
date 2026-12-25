#pragma once

#include "luil/app/webview.h"
#include "luil/app/file_dialog.h"
#include "luil/app/taskbar.h"
#include "luil/app/tray_icon.h"
#include "luil/app/global_hotkey.h"
#include "luil/app/window_values.h"
#include "luil/app/ui_popup.h"
#include "luil/app/ui_window.h"
#include "luil/app/docked_surface.h"
#include "luil/app/device_request.h"
#include "luil/app/background_work.h"
#include "luil/app/ui_frame.h"
#include "luil/messaging/channel.h"
#include "luil/messaging/latest_slot.h"
#include "luil/theme/appearance.h"
#include "luil/theme/ui_style.h"
#include "luil/ui/app_message.h"
#include "luil/ui/caption_element.h"
#include "luil/ui/ui_events.h"
#include "luil/ui/ui_inspect.h"
#include "luil/ui/ui_interaction.h"
#include "luil/ui/ui_platform.h"
#include "luil/ui/ui_tree.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace luil {
    // 앱이 logic thread에 꽂는 구동기다.
    // `start`·`handle`·`make_frame`·`tick`처럼 상태를 다루는 메서드는 app_host의 logic thread에서 불린다.
    //  - `cancel`·`make_close_message`·`shutdown_completed`·`stop_workers`는 `shutdown()`을 부른 thread(플랫폼 host의 UI thread)에서
    //    logic thread가 도는 동안 불리므로 thread-safe해야 한다.
    //
    // 예외는 오류 전달 수단이 아니다. 콜백이 던지면 logic thread가 그 예외를
    // 삼키고 `app_host::faulted()`에 기록한 뒤 멈춘다 — frame 게시와 메시지
    // 처리가 함께 멎으므로, 오류는 값(메시지·frame 상태)으로 나른다.
    //  - 멈춘 뒤에는 플랫폼 host가 `app_delegate::on_runtime_failure`로 앱에 알린다. 그 훅은 UI thread에서 불리고 driver는
    //    이미 멈춰 있다.
    class logic_driver
    {
    public:
        logic_driver() = default;
        logic_driver(const logic_driver&) = delete;
        logic_driver(logic_driver&&) = delete;
        logic_driver& operator=(const logic_driver&) = delete;
        logic_driver& operator=(logic_driver&&) = delete;
        virtual ~logic_driver() = default;

        // logic thread 시작 직후 한 번이다.
        // 초기 상태 로드를 여기서 제출한다.
        virtual void start()
        {
        }

        // app inbox 메시지 1건을 처리한다.
        virtual void handle(app_message message) = 0;

        // 처리 후 게시할 frame이다.
        // tree를 포함해 불변 값으로 만든다.
        [[nodiscard]] virtual std::shared_ptr<const ui_frame> make_frame() = 0;

        // 종료가 시작됐다는 알림이다.
        // shutdown()이 종료 신호를 게시하기 직전에 UI thread에서 부른다.
        // 오래 걸리는 handle·tick·make_frame이 이를 보고 일찍 돌아와야
        // 종료 예산 안에 logic thread가 빠져나온다. 짧은 콜백만 쓰면 비워 둔다.
        virtual void cancel() noexcept
        {
        }

        // 종료 신호 메시지다.
        // shutdown()이 app inbox에 넣고, 앱 logic은 이를 처리하며 종료 저장을 제출한다.
        [[nodiscard]] virtual app_message make_close_message() = 0;

        // 종료 신호를 처리해 종료 저장까지 내보냈는지다 (UI thread가 조회).
        [[nodiscard]] virtual bool shutdown_completed() const = 0;

        // 종료 순서 중 worker pool을 멈출 시점이다.
        // worker가 없으면 비워 둔다.
        //  - logic thread가 아니라 `shutdown()`을 부른 thread에서, logic thread를 합류하기 전에 불린다. 그동안 `handle`·`tick`·
        //    `make_frame`이 함께 돌 수 있다. 둘이 같이 쓰는 객체는 동기화하고, logic thread에 묶인 객체는 여기서 없애지 않는다.
        //  - 돌아온 뒤에도 logic은 inbox에 남은 메시지를 처리한다. 멈춘 worker에 그때 내는 일은 거절하거나 버려야 한다.
        virtual void stop_workers()
        {
        }

        // 시간이 흘러야 바뀌는 logic 상태(토스트 만료·진행률·시간 제한)의 예고다.
        // frame 게시 뒤마다 물어, 답한 시각이 되면 메시지가 없어도 `tick`이
        // 불리고 frame이 다시 게시된다. 답이 없으면 시간 경로는 완전히 잠잔다.
        //  - `ui_element::next_update`와 같은 규칙이되, 그쪽은 그림만 다시
        //    그리고 이쪽은 logic 상태가 실제로 바뀐다.
        // 앱이 스레드를 만들지 않고도 "3초 뒤 지운다"를 표현하는 경로다.
        [[nodiscard]] virtual std::optional<std::chrono::steady_clock::time_point> next_tick()
        {
            return std::nullopt;
        }

        // `next_tick`이 예고한 시각이 지나면 logic thread에서 불린다.
        // 만료 처리를 하고 나면 새 frame이 게시된다.
        virtual void tick(std::chrono::steady_clock::time_point now)
        {
            static_cast<void>(now);
        }
    };

    // 스레드 3종(UI는 호출자)·채널·slot의 조립체다.
    // UI thread(창)는 이 객체를 통해서만 나머지 스레드와 통신한다.
    //
    // wake 신호가 비어 있으면 게시를 생략한다.
    // 창 없는 조립 test가 이 경로를 쓴다.
    class app_host
    {
    public:
        // --- 앱이 부르는 것 (플랫폼 host도 함께 부른다) ---
        // delegate의 훅이 `app_host&`로 넘기는 객체에서 앱이 쓰는 면이다. 모두 아무 thread에서 불러도 된다.

        // logic 또는 input thread가 예외로 멈췄는지다 (임의 스레드에서 조회 가능).
        // 참이면 새 frame과 입력 처리가 더는 없다 — 창을 닫고 종료하는 것이 맞다.
        //  - 멈춘 thread가 `wake_signals::snapshot`으로 UI thread를 깨운다. 플랫폼 host는 그 신호를 처리할 때마다 이것을 보고
        //    앱에 알린 뒤(`app_delegate::on_runtime_failure`) 자기 방식으로 끝낸다.
        [[nodiscard]] bool faulted() const noexcept;
        // 멈춘 까닭이다: 어느 thread인지와 예외의 `what()`이다 (임의 스레드에서 조회 가능). 멈추지 않았으면 빈 글이다.
        //  - 둘 다 멈췄으면 먼저 멈춘 쪽의 것이다. 개발자가 읽을 영어 진단이고 올바른 UTF-8이다.
        [[nodiscard]] std::u8string fault_message() const;
        // **어느 thread에서 불러도 된다.** app inbox는 MPSC라 넣기가 thread-safe하고
        // 막히지 않는다 — 라이브러리의 input thread가 이미 UI thread가 아닌 곳에서
        // 같은 inbox에 넣고 있다.
        //  - 포화하면 조용히 버려진다 (reject_newest). 유실 여부는
        //    `app_inbox_statistics`가 답한다. 잃으면 안 되는 것(`http_client_config::deliver` 같은
        //    worker의 완료 답)은 `post_app_message_holding`으로 보낸다 (http-client-design.md).
        void post_app_message(app_message message) noexcept;
        // `post_app_message`와 같고, 받았으면 이 메시지의 표(0보다 큰 수)를, 버려졌으면 0을 돌려준다.
        // 표는 게시 순서대로 커진다. `acquired_tree_ticket`이 이 값 이상이면 그 tree는 이 메시지를 처리한 뒤에
        // 지어졌다 — 플랫폼이 "새 크기로 배치한 tree가 왔는가"를 앱의 협조 없이 아는 길이다
        // (layered-presentation-design.md).
        [[nodiscard]] std::uint64_t post_app_message_ticketed(app_message message) noexcept;
        // `post_app_message`와 같고, logic이 이 메시지를 처리(`logic_driver::handle`이 돌아옴)할 때까지 `work`를 쥐고 있다가
        // 놓는다. 가득 찬 큐는 순서를 보존해 재시도하고, 빈 메시지와 종료 뒤 요청은 즉시 놓는다. **어느 thread에서 불러도 된다.**
        //  - iOS host가 뒤로 갈 때의 lifecycle 메시지를 이것으로 게시한다. 앱이 그 메시지를 받아 logic thread에서 저장하는
        //    동안 OS가 앱을 멈추지 않는다.
        //  - worker의 완료 답을 잃지 않고 넘기는 길이기도 하다 (`work`는 비워 `{}`로 부른다). 순서를 지키는 것은 이
        //    함수로 보낸 것끼리라, 큐가 찬 동안 `post_app_message`로 보낸 것이 들고 있는 것을 앞지를 수 있다. 들고
        //    있는 메시지에는 상한이 없다.
        void post_app_message_holding(app_message message, background_work work) noexcept;
        // 배경 작업 시간을 하나 쥔다 (`background_work`). **어느 thread에서 불러도 된다.** 시간을 주지 않는 플랫폼은 빈 값이다.
        //  - lifecycle 메시지를 처리한 뒤에도 이어지는 저장(worker에 맡긴 쓰기, 망 업로드)이 있으면 앱이 이것을 쥐었다가 끝날 때
        //    놓는다. logic thread 안에서 오래 저장하면서 만료를 지켜보려는 앱도 처리 첫머리에 쥐고 `expired`를 본다.
        [[nodiscard]] background_work hold_background_work() const noexcept;
        // 실행 중 터치 몸짓 설정을 바꾼다. **어느 thread에서 불러도 된다.**
        // 잘못된 값이면 거짓이고 직전 설정이 남는다.
        //  - 참은 **게시**의 성공이지 적용 완료가 아니다. input thread가 다음 이벤트를
        //    처리하기 전(또는 받기 대기의 시간 만료)에 최신 값을 읽은 시점부터 쓴다.
        //    이미 접수된 입력 큐와의 순서를 묶어 주지 않는다.
        //  - 진행 중 접촉은 누를 때의 거리·시간을 그대로 쓴다. 끈 몸짓이 진행 중이면
        //    그 접촉을 취소한다 (`interaction_controller::set_touch_config`).
        //  - 시스템의 터치 설정을 따르는 플랫폼(Android의 `application_config::use_system_touch_settings`)에서는 그 값이 이
        //    설정 위에 덮인다. 시스템 값은 시간과 거리만 덮는다. 앱이 끈 몸짓은 화면을 돌리거나 앱을 떠났다 와도 꺼져 있다.
        //  - 주 표면에 겹쳐 그린 popup의 흘리기도 이 설정을 따른다.
        bool set_touch_gesture_config(const touch_gesture_config& config) noexcept;
        // 햅틱을 한 번 낸다. **어느 thread에서 불러도 된다.** logic thread가 앱 상태에서 정한 순간(쪽이
        // 넘어감, 끌어 놓기 완료 등)에 쓴다. element 액션은 `haptic_request`를 돌려주면 같은 출력으로 간다.
        //  - 플랫폼에 출력이 없으면(`config::haptic`이 비었다) 아무 일도 없다. 사용자가 시스템에서 진동을
        //    껐으면 플랫폼이 조용히 둔다.
        void perform_haptic(haptic_feedback feedback) const noexcept;
        // 아래 `post_*` 넷(클립보드·창 명령·앱 UI 명령·화면 남기기)은 요청을 종류마다의 줄에 세우고, UI thread가 꺼내 실행한다.
        //  - 돌려주는 값은 줄이 받았는지다. 참이어도 아직 실행한 것은 아니다. 거짓이면 이 요청은 실행되지 않는다. 플랫폼이 그
        //    길을 꽂지 않았거나, 줄이 상한에 닿았거나, 넣다가 예외(메모리 부족)가 났다.
        //  - **상한은 줄마다 1024개다.** UI thread가 묶여(오래 걸리는 콜백, 모달) 꺼내지 못한 요청이 그만큼 쌓이면 새 요청을 받지
        //    않는다. element 액션이 낸 같은 요청도 이 규칙을 따른다. 유실은 `ui_request_queue_statistics`가 답한다.
        //  - 상한 밖이라 가득 찬 줄에도 서는 것이 있다. 잃으면 다시 낼 쪽이 없는 `ui_command::application_exit`와
        //    `post_ui_command`로 낸 `window_close`, 앱이 결과를 기다리는 `clipboard_files_paste_request`·
        //    `clipboard_data_paste_request`와 화면 남기기·녹화 전부다. 줄에는 섞여도 낸 차례대로 선다.

        // 클립보드 요청을 UI thread에 넘긴다. **어느 thread에서 불러도 된다.** logic thread가 앱 상태에서 정한
        // 순간(골라 둔 파일의 잘라내기·복사)에 쓴다. input thread가 배분하는 element 액션이 같은 요청을 돌려주면 같은 길로 간다.
        //  - 플랫폼이 클립보드 길을 꽂지 않았으면(`wake_signals::clipboard`가 비었다) 아무 일도 없고 거짓이다.
        bool post_clipboard_request(clipboard_request request) noexcept;
        // 창 명령(`ui_command`)을 UI thread에 넘긴다. **어느 thread에서 불러도 된다.** logic thread가 앱 상태에서 정한
        // 순간(기다리던 비동기 작업이 끝났다)에 앱을 끝내거나 주 창을 닫는 길이다. input thread가 배분하는 element 액션이 같은
        // 명령을 돌려주면 같은 큐로 간다.
        //  - `ui_command::application_exit`는 주 창의 닫힘 훅(`ui_frame::close`)을 거치지 않고 끝낸다. 훅이 종료를 미뤄
        //    두었다가 작업이 끝난 뒤 정말로 끝내는 길이 이것이다.
        //  - `ui_command::window_close`는 사용자가 닫기를 누른 것과 같다 — 훅이 있으면 훅을 다시 거친다.
        //  - 이 둘은 상한 밖이다. 줄이 상한에 닿은 동안 거듭 내면 이미 선 같은 명령이 대신하고 참을 돌려준다.
        //  - 플랫폼이 창 명령의 길을 꽂지 않았으면(`wake_signals::ui_command`가 비었다) 아무 일도 없고 거짓이다.
        bool post_ui_command(ui_command command) noexcept;
        // 앱 정의 UI 명령(`app_ui_command` — 셸 실행·파일 대화상자 같은 것)을 UI thread에 넘긴다. **어느 thread에서 불러도
        // 된다.** 오래 걸리는 작업이 끝난 순간 logic thread가 앱 상태에서 정한 명령을 내는 길이다. input thread가 배분하는
        // element 액션이 같은 명령을 돌려주면 같은 큐로 가서, 둘이 섞여도 낸 차례대로 `app_delegate::execute_app_ui_command`에 간다.
        //  - Windows에서 표면이 바로 배분하는 액션(보조 기술의 실행, 놓기, caption 단추, popup 닫힘 등)의 명령은 이 큐를 지나지
        //    않고, 그 메시지가 끝난 뒤 이 큐에 든 명령보다 먼저 실행된다 (docs/multi-window-design.md의 「앱 UI 명령의 차례」).
        //  - 플랫폼이 길을 꽂지 않았으면(`wake_signals::app_ui_command`가 비었다) 아무 일도 없고 거짓이다.
        bool post_app_ui_command(app_ui_command command) noexcept;
        // 화면 남기기·녹화 요청(`capture_command`)을 UI thread에 넘긴다. **어느 thread에서 불러도 된다.** input thread가
        // 배분하는 element 액션이 돌려준 요청과 같은 큐·같은 처리다 (`post_app_ui_command`와 같은 규약).
        //  - 플랫폼이 길을 꽂지 않았으면(`wake_signals::capture`가 비었다) 아무 일도 없고 거짓이다.
        bool post_capture_command(capture_command command) noexcept;
        // 권한의 지금 상태다. **어느 thread에서 불러도 된다.**
        [[nodiscard]] permission_state permission(app_permission permission) const noexcept;
        // 사용자에게 권한을 묻는다. **어느 thread에서 불러도 된다.**
        //  - 참이면 물었고, 사용자의 답은 앱 메시지로 온다 (`app_delegate::make_permission_message`).
        //  - 거짓이면 묻지 않았다. 필요 없거나(`not_required`) 이미 받았거나 묻는 길이 없다 — 메시지도 오지 않는다.
        //  - Android: 다른 권한을 묻는 중이면 줄에 세워 두었다가 앞의 답 뒤에 묻고, 이때도 참이다. 묻는 중이거나 줄에 선
        //    권한을 다시 물어도 참이며 답은 한 번만 온다.
        bool request_permission(app_permission permission) const noexcept;
        // app inbox의 게시·유실 통계다 (임의 스레드에서 조회 가능).
        // reject_newest 정책이라 포화 중의 게시는 조용히 버려진다
        // (의도된 한계 — docs/concepts/input-pump.md). 유실 여부는 rejected로 관찰한다.
        [[nodiscard]] messaging::channel_statistics app_inbox_statistics() const;
        // UI thread로 가는 네 줄의 통계다.
        //  - `posted`는 받은 수다. 가득 찬 줄에서 이미 선 같은 종료·닫기가 대신한 것도 든다. `rejected`는 상한이나 넣다가 난
        //    예외로 받지 못한 수다. `dropped_oldest`는 늘 0이다.
        //  - 플랫폼이 길을 꽂지 않은 줄은 세지 않는다. `peak_depth`는 상한 밖의 요청 때문에 1024를 넘을 수 있다.
        struct ui_request_statistics
        {
            messaging::channel_statistics ui_commands {};
            messaging::channel_statistics app_ui_commands {};
            messaging::channel_statistics clipboard_requests {};
            messaging::channel_statistics capture_requests {};
        };
        // 네 줄의 게시·유실 통계다 (임의 스레드에서 조회 가능). 줄마다 따로 읽으므로 네 값이 한 순간의 것은 아니다.
        [[nodiscard]] ui_request_statistics ui_request_queue_statistics() const;

        // --- 플랫폼 host만 부르는 것 ---
        // 부르는 쪽은 창 runner와, 창 없이 host를 조립하는 시험이다. 앱은 부르지 않는다 — 앱도 같은 객체를 받으므로 컴파일러가
        // 막지는 않는다. `take_*`를 부르면 플랫폼이 실행할 요청이 사라지고, `shutdown`은 logic·input thread를 끝내며,
        // `post_raw_input`은 OS가 내지 않은 입력을 넣는다.

        // 같은 명령이어도 앱이 작업을 마치고 낸 닫기는 사용자 입력의 중복 방지를 비켜 간다.
        // 출처는 명령마다 함께 나른다 — 별도 표식은 다음 사용자 닫기에 남거나 여러 요청을 하나로 뭉친다.
        struct ui_command_request
        {
            luil::ui_command command {};
            bool from_app { false };

            [[nodiscard]] bool operator==(const ui_command_request&) const noexcept = default;
        };

        // UI thread를 깨우는 신호들이다.
        // platform 창이 자기 메시지 루프에 맞는 구현을 꽂는다
        // (Win32 창은 PostMessage — 공개 API는 그 타입을 드러내지 않는다).
        // logic·input thread에서 불리므로 구현은 thread-safe해야 하고,
        // 신호만 나른다 — 내용(명령·요청)은 내부 큐가 나른다.
        struct wake_signals
        {
            // frame·상호작용 상태가 게시됐다 (다시 그릴 때다).
            // 전달에 성공했는지를 돌려준다 (창 메시지 큐 포화 같은 실패).
            // 실패를 알리면 slot이 다음 게시에서 다시 신호한다 — 한 번의
            // 실패가 영구적인 미갱신으로 굳지 않는 길이다.
            std::function<bool()> snapshot {};
            // input thread가 요청한 창 명령(`ui_command`)이 큐에 들어갔다.
            // 내용은 `take_ui_commands()`가 나른다 — 신호가 유실돼도 명령은
            // 큐에 남아 다음 신호에서 실행된다.
            std::function<void()> ui_command {};
            // 앱 UI 명령이 큐에 들어갔다.
            std::function<void()> app_ui_command {};
            // 클립보드 요청이 큐에 들어갔다.
            std::function<void()> clipboard {};
            // 표를 단 키(`key_pressed_event::report_ticket`)를 input thread가 처리했다 — 받았는가와 함께다. 표를 단
            // 글자(`character_typed_event::report_ticket`)도 같은 길로 알리고, 받았는가는 늘 참이다.
            // 내용이 표와 참거짓 하나라 큐 없이 신호가 나른다. 유실되면 그 키의 답은 오지 않는다 (플랫폼이 견딘다).
            std::function<void(std::uint64_t ticket, bool handled)> key_report {};
            // 화면 남기기·녹화 요청이 큐에 들어갔다.
            std::function<void()> capture {};
        };

        struct config
        {
            wake_signals wake {};
            // input thread의 controller 설정이다.
            //  - 플랫폼의 창 runner는 `double_click_time`·`touch`와, 플랫폼에 따라 `measure_text`·`text_edit_menu`를 스스로 채운다.
            //  - 나머지(`region_cycle_keys`·`focus_on_removal`·`double_click_with_modifiers`·`auto_scroll` 등)는 앱이 고른다.
            //    Windows와 Android의 runner는 설정의 `interaction`(`interaction_preferences`)으로 받아 옮긴다. macOS와 iOS의 runner
            //    설정에는 아직 받는 칸이 없어 기본값이다.
            interaction_config interaction {};
            // 플랫폼의 햅틱 출력이다 (device-request-design.md). 비어 있으면 햅틱이 없는 플랫폼이다.
            // input thread(길게 누르기, element 액션)와 `perform_haptic`을 부른 아무 thread에서 불리므로
            // 구현은 thread-safe해야 하고 오래 붙잡지 않는다 (Android는 메인 thread로 넘기기만 한다).
            std::function<void(haptic_feedback)> haptic {};
            // 플랫폼의 권한 조회와 묻기다. 비어 있으면 묻는 권한이 없는 플랫폼이라 늘 `not_required`다.
            // 아무 thread에서 불리므로 thread-safe해야 한다. 묻기는 사용자의 답을 기다리지 않고 돌아오며, 답은 플랫폼이
            // `app_delegate::make_permission_message`로 앱에 알린다.
            std::function<permission_state(app_permission)> permission {};
            std::function<bool(app_permission)> request_permission {};
            // 플랫폼의 배경 작업 시간이다 (`background_work`). 비어 있으면 시간을 주지 않는 플랫폼이라 늘 빈 값이다.
            // 아무 thread에서 불리므로 thread-safe해야 하고 막히지 않아야 한다.
            std::function<background_work()> hold_background {};
            // driver.start() 뒤, 최초 make_frame() 전에 순서대로 처리한다.
            // 플랫폼이 창을 확정한 크기·배율을 첫 레이아웃부터 쓰게 하는 시작 메시지다.
            std::vector<app_message> initial_messages {};
        };

        app_host(config configuration, logic_driver& driver, interaction_policy* policy);
        app_host(const app_host&) = delete;
        app_host(app_host&&) = delete;
        app_host& operator=(const app_host&) = delete;
        app_host& operator=(app_host&&) = delete;
        ~app_host();

        // 정해진 순서로 스레드를 정리한다: 취소 알림 → 종료 신호 → logic의
        // 처리 확인 → worker 정지 → logic join → input join.
        // 게시와 처리 대기는 3초 예산을 나눠 쓰고, inbox를 닫은 뒤에는 logic이
        // 실제로 빠져나오는지 별도 상한 안에서 확인한 뒤에만 join한다.
        // cancel·close에도 나오지 않는 logic은 회복 불능이다 — 보이지 않는
        // 무기한 hang 대신 fail-fast한다 (세션 종료 유예도 이 상한들이 지킨다).
        // 멱등이며 UI thread에서 호출한다.
        void shutdown() noexcept;

        // UI thread 전용 진입점이다 (창 프로시저가 받은 입력을 그대로 넣는다).
        // 입력 inbox는 drop_oldest라 밀리면 오래된 것부터 버려진다.
        void post_raw_input(raw_input_event event) noexcept;
        // UI thread에서 만든 대화상자 결과를 보낸다. 포화 중에는 logic이 빈자리에 다시 게시한다.
        void post_file_dialog_message(app_message message) noexcept;
        // 아래 셋도 UI thread 전용이다 — 마지막으로 본 판을 멤버에 들고 있어서다.
        // 마지막으로 게시된 frame이다.
        // 새 것이 없으면 이전 값이다.
        [[nodiscard]] std::shared_ptr<const ui_frame> acquire_frame();
        // 마지막으로 게시된 ui tree다.
        // 그리기와 caption 버튼의 동기 실행이 쓴다.
        [[nodiscard]] std::shared_ptr<const ui_tree> acquire_ui_tree();
        // 마지막 `acquire_ui_tree`가 집은 tree를 짓기 전에 logic이 처리를 마친 app 메시지의 표다.
        // 이 값 이하의 표(`post_app_message_ticketed`)는 모두 그 tree에 반영됐다. 아직 아무 메시지도
        // 처리하지 않았으면 0이다.
        [[nodiscard]] std::uint64_t acquired_tree_ticket() const noexcept
        {
            return current_tree_ticket_;
        }
        // 마지막 `acquire_frame`이 집은 frame을 짓기 전에 logic이 처리를 마친 app 메시지의 표다. 보조 창, popup, 도킹 표면의
        // tree는 frame의 목록에서 오므로 그 tree의 표는 이것이다.
        [[nodiscard]] std::uint64_t acquired_frame_ticket() const noexcept
        {
            return current_frame_ticket_;
        }
        // app inbox가 지금까지 받은 마지막 메시지의 표다. 아직 없으면 0이다. 어느 thread에서 불러도 된다.
        //  - 이 값까지 처리한 tree에는 지금까지 접수된 메시지가 모두 반영됐다.
        [[nodiscard]] std::uint64_t posted_app_message_ticket() const;
        // input thread가 게시한 최신 상호작용 상태다.
        // hover·tooltip 그리기가 쓴다.
        [[nodiscard]] interaction_snapshot acquire_interaction();
        // input thread가 큐에 넣은 창 명령을 모두 꺼낸다 (UI thread 전용).
        //  - 아래 `take_*`가 꺼내는 큐(창 명령·앱 UI 명령·클립보드·화면 남기기)에는 낸 차례대로 서 있다. 줄이 상한(1024)에
        //    닿으면 상한을 지키는 새 요청은 서지 않고, 상한 밖의 요청(`post_*`의 주석)은 그 뒤에도 선다.
        [[nodiscard]] std::vector<ui_command> take_ui_commands();
        // 명령과 그 출처를 함께 꺼낸다. 닫힘 훅의 중복 방지를 구분하는 플랫폼은 이 짝을 쓴다.
        [[nodiscard]] std::vector<ui_command_request> take_ui_command_requests();
        // input thread가 큐에 넣은 앱 UI 명령을 모두 꺼낸다 (UI thread 전용).
        [[nodiscard]] std::vector<app_ui_command> take_app_ui_commands();
        // input thread가 큐에 넣은 클립보드 요청을 모두 꺼낸다 (UI thread 전용).
        [[nodiscard]] std::vector<clipboard_request> take_clipboard_requests();
        // input thread가 큐에 넣은 화면 남기기·녹화 요청을 모두 꺼낸다 (UI thread 전용).
        [[nodiscard]] std::vector<capture_command> take_capture_requests();
        // 앱이 준 터치 설정에 시스템 값을 덮는 함수를 맡긴다. 어느 thread에서 불러도 된다.
        //  - 앱이 준 설정(시작 설정이나 `set_touch_gesture_config`의 값)은 그대로 두고, 덮은 결과를 입력에 건다. 앱이 설정을
        //    바꾸면 새 설정에 다시 덮는다. 시스템 값이 바뀌면 플랫폼이 새 함수를 맡긴다. 늘 앱의 설정에서 다시 셈하므로, 줄었던
        //    시간은 시스템 값이 늘면 앱의 값까지 돌아온다.
        //  - 덮은 결과가 잘못된 값이거나 함수가 던지면 앱이 준 설정을 그대로 건다. 빈 함수는 덮지 않는다.
        //  - 함수는 `set_touch_gesture_config`를 부른 thread에서도 이 host의 자물쇠 안에서 불린다. 쓸 값을 복사해 쥐고, 이 host를
        //    부르지 않아야 한다.
        void set_touch_config_overlay(std::function<touch_gesture_config(const touch_gesture_config&)> overlay) noexcept;
        // 지금 입력에 건 터치 설정(덮은 결과)과 그 판 번호다. 어느 thread에서 불러도 된다.
        //  - 판 번호는 1부터고 건 설정이 달라질 때만 커진다. popup의 입력을 스스로 보내는 플랫폼이 이것을 router에 넣는다
        //    (`overlay_input_router::follow_touch_config`).
        [[nodiscard]] messaging::versioned<touch_gesture_config> touch_config_in_effect() const;

    private:
        void logic_thread_main();
        void logic_loop();
        void publish_frame();
        // logic이 처리를 마친 메시지가 쥐고 있던 배경 작업 시간을 놓는다 (logic thread).
        void release_handled_work();
        // logic이 종료 신호를 처리할 때까지 기다린다.
        // 한계를 넘으면 포기한다.
        void wait_for_logic_shutdown() noexcept;
        // 닫힌 inbox를 소진한 logic thread가 진입 함수를 벗어날 때까지 기다린다.
        // 한계를 넘으면 포기한다 — 판단은 shutdown()이 한다.
        void wait_for_logic_exit() noexcept;

        struct assembly;
        std::unique_ptr<assembly> assembly_ {};

        logic_driver& driver_;
        std::shared_ptr<const ui_frame> current_frame_ {};
        std::uint64_t seen_frame_version_ { 0 };
        std::shared_ptr<const ui_tree> current_tree_ {};
        std::uint64_t seen_tree_version_ { 0 };
        std::uint64_t current_tree_ticket_ { 0 };
        std::uint64_t current_frame_ticket_ { 0 };
        interaction_snapshot current_interaction_ {};
        std::uint64_t seen_interaction_version_ { 0 };
        bool shut_down_ { false };
    };
}

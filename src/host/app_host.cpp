#include "luil/app/app_host.h"

#include "host/fail_fast.h"
#include "host/font_registry.h"
#include "host/frame_state.h"
#include "host/popup_reconcile.h"
#include "host/system_popup.h"
#include "host/tick_wait.h"
#include "host/ui_request_queue.h"
#include "luil/text/utf8_text.h"
#include "luil/ui/draw_primitives.h"

#include "include/core/SkFont.h"
#include "include/core/SkTypeface.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <deque>
#include <exception>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>

namespace luil {
    namespace {
        // 던져진 글은 앱과 표준 라이브러리의 것이라 인코딩을 믿을 수 없다. 앱에 건네기 전에 올바른 UTF-8로 만든다.
        [[nodiscard]] std::u8string exception_text(const std::exception& error)
        {
            const char* const what { error.what() };
            const std::string_view bytes { what != nullptr ? what : "" };
            const std::u8string raw { bytes.begin(), bytes.end() };
            return text::utf8_is_valid(raw) ? raw : text::utf8_replace_invalid(raw);
        }

        // worker thread(logic·input) 하나라도 예외로 멈췄는가와 그 내용이다.
        struct fault_state
        {
            std::atomic<bool> raised { false };
            // 내용만 지킨다. **다른 자물쇠를 쥔 채 잡지도, 이것을 쥔 채 다른 것을 잡지도 않는다.**
            std::mutex text_mutex {};
            std::u8string text {};
            // UI thread를 깨우는 길이다. 만든 뒤로 바뀌지 않아 두 thread가 그대로 부른다. 비어 있으면 깨우지 않는다.
            std::function<bool()> wake {};

            // 지금 처리 중인 예외를 적는다. **catch 안에서만** 부른다.
            //  - 처음 멈춘 thread의 것을 남긴다. 뒤의 것은 앞의 실패가 낳은 것이기 쉽다.
            //  - 내용을 적다 메모리가 모자라도 멈췄다는 사실은 남는다.
            void record(const std::u8string_view thread) noexcept
            {
                try
                {
                    std::u8string description { thread };
                    try
                    {
                        throw;
                    }
                    catch (const std::exception& error)
                    {
                        description += u8" stopped on an exception: ";
                        description += exception_text(error);
                    }
                    catch (...)
                    {
                        description += u8" stopped on an exception of an unknown type.";
                    }
                    const std::lock_guard<std::mutex> lock { text_mutex };
                    if (text.empty())
                        text = std::move(description);
                }
                catch (...)
                {
                }
                raised.store(true);
            }

            // UI thread를 깨운다. 멈춘 thread는 더 게시하지 않으므로 놓친 신호를 다음 게시가 메우지 못한다 — 메시지 큐가
            // 가득 찼으면 잠깐 물러났다 다시 보낸다.
            //  - 상한이 있다. 창이 이미 사라졌으면 끝내 실패하고, 그때는 알릴 상대도 없다.
            void signal() const noexcept
            {
                if (wake == nullptr)
                    return;
                try
                {
                    for (int attempt = 0; attempt < 20; ++attempt)
                    {
                        if (wake())
                            return;
                        std::this_thread::sleep_for(std::chrono::milliseconds { 10 });
                    }
                }
                catch (...)
                {
                }
            }
        };

        void input_thread_main(messaging::channel<raw_input_event>& input_inbox, messaging::latest_slot<std::shared_ptr<const ui_tree>>& tree_slot,
            messaging::latest_slot<surface_tree_list>& surface_tree_slot, messaging::channel<app_message>& app_inbox, messaging::latest_slot<interaction_snapshot>& interaction_slot,
            const std::function<void(ui_command)> wake_ui_command, interaction_policy* const policy, interaction_config config, const std::function<void(app_ui_command)> execute_app_ui_command,
            const std::function<void(clipboard_request)> execute_clipboard, messaging::latest_slot<touch_gesture_config>& touch_slot, const std::function<void(haptic_feedback)> haptic,
            const std::function<void(std::uint64_t, bool)> key_report, const std::function<void(capture_command)> execute_capture, fault_state& fault)
        {
            // policy·wake callback의 예외는 계약 밖 입력이다.
            // 스레드 진입 함수를 벗어난 예외는 곧 terminate라, 여기서 삼키고
            // faulted로 알린 뒤 정상 반환한다 — join은 평소처럼 즉시 돌아온다.
            try
            {
                // 측정 함수가 비어 있으면 설정된 UI 글꼴로 기본값을 채운다.
                // 그리기와 같은 글꼴이라야 caret 자리와 글자 그림이 어긋나지 않는다.
                if (config.measure_text == nullptr)
                    config.measure_text = [](const std::u8string_view text, const float pixel_size) {
                        const SkFont font { configured_ui_typeface(), pixel_size };
                        return measure_text(text, font);
                    };
                run_ui_input_pump(
                    input_inbox, tree_slot, surface_tree_slot, app_inbox, interaction_slot,
                    [wake_ui_command](const ui_command command) {
                        if (wake_ui_command != nullptr)
                            wake_ui_command(command);
                    },
                    policy, std::move(config), execute_app_ui_command, execute_clipboard, &touch_slot, haptic, key_report, execute_capture);
            }
            catch (...)
            {
                fault.record(u8"The input thread");
                input_inbox.close();
                fault.signal();
            }
        }

        // 종료 신호를 마감시각까지 게시한다.
        // app inbox는 reject_newest라 포화한 순간의 게시는 payload째로 버려지는데,
        // 버려진 것이 종료 신호면 종료 저장이 함께 사라진다 — 이 한 건만은 물러났다 다시 넣는다.
        // 닫힌 inbox는 이미 끝난 종료다 (멱등 shutdown 방어) — 곧바로 포기한다.
        [[nodiscard]] bool post_close_message(messaging::channel<app_message>& inbox, const app_message& message, const std::chrono::steady_clock::time_point deadline)
        {
            while (true)
            {
                app_message attempt { message };
                const messaging::post_result result { inbox.post(std::move(attempt)) };
                if (result == messaging::post_result::channel_closed)
                    return false;
                if (result != messaging::post_result::channel_full)
                    return true;
                // 마감을 넘기면서까지 버티지 않는다.
                // 여기서 예산을 다 쓰면 뒤따르는 대기 단계가 쓸 몫이 남지 않는다.
                if (std::chrono::steady_clock::now() >= deadline)
                    return false;
                std::this_thread::sleep_for(std::chrono::milliseconds { 1 });
            }
        }

        // 종료와 앱이 낸 닫기는 잃으면 다시 낼 쪽이 없다. 나머지 창 명령은 사용자가 다시 누른다.
        // 거듭 내도 줄이 끝없이 자라지 않도록 가득 찬 줄에서는 이미 선 같은 명령이 대신한다. 사용자의 닫기는 훅의 중복
        // 방지에 걸릴 수 있어 앱이 낸 닫기를 대신하지 못한다.
        constexpr ui_request_rules<app_host::ui_command_request> ui_command_rules {
            [](const app_host::ui_command_request& request) {
                return request.command == ui_command::application_exit || (request.command == ui_command::window_close && request.from_app);
            },
            [](const app_host::ui_command_request& queued, const app_host::ui_command_request& added) {
                return queued.command == added.command && (added.command == ui_command::application_exit || queued.from_app);
            },
        };

        // 앱이 답을 기다리는 읽기는 거절하지 않는다. 거절의 답을 지을 수 있는 것은 UI thread뿐이고, 표식 하나라 거절해도
        // 아끼는 메모리가 없다.
        constexpr ui_request_rules<clipboard_request> clipboard_rules {
            [](const clipboard_request& request) {
                return std::holds_alternative<clipboard_files_paste_request>(request) || std::holds_alternative<clipboard_data_paste_request>(request);
            },
        };

        // 남기기와 녹화는 실패만 알리므로 소리 없이 거절하면 앱이 성공으로 안다. 멈춤을 잃으면 녹화가 계속된다.
        constexpr ui_request_rules<capture_command> capture_rules {
            [](const capture_command&) { return true; },
        };
    }

    // 구성 요소의 선언 순서가 곧 파괴의 역순이다.
    // 스레드는 shutdown()이 먼저 멈추므로 여기서는 소유만 담당한다.
    struct app_host::assembly
    {
        messaging::channel<raw_input_event> input_inbox { messaging::channel_options { 4096, messaging::overflow_policy::drop_oldest, {} } };
        messaging::channel<app_message> app_inbox { messaging::channel_options { 1024, messaging::overflow_policy::reject_newest, {} } };
        // UI가 이미 만든 완료 메시지는 app inbox에 들어갈 때까지 보관한다.
        std::mutex file_dialog_mutex {};
        std::deque<app_message> file_dialog_messages {};
        std::vector<app_message> initial_messages {};
        // frame과, 그것을 짓기 전에 처리한 app 메시지의 표다 (`acquired_frame_ticket`).
        struct published_frame
        {
            std::shared_ptr<const ui_frame> frame {};
            std::uint64_t ticket { 0 };
        };
        messaging::latest_slot<published_frame> frame_slot {};
        messaging::latest_slot<std::shared_ptr<const ui_tree>> tree_slot {};
        // 주 tree를 짓기 전에 처리한 app 메시지의 표다 (`acquired_tree_ticket`).
        // tree 게시와 표 갱신을 한 자물쇠로 묶는다. 따로 두면 UI thread가 tree를 집은 뒤 표를 읽기 전에 다음 판이
        // 끼어들어, 옛 tree에 새 표가 붙는다 — 그러면 아직 반영되지 않은 크기를 반영됐다고 본다.
        std::mutex tree_ticket_mutex {};
        std::uint64_t published_tree_ticket { 0 };
        // logic thread만 쓴다. 지금까지 처리한 메시지의 표다.
        std::uint64_t handled_ticket { 0 };
        // 주 창 밖 표면(popup·보조 창)의 tree들이다.
        // 주 tree처럼 신호 없이 게시하고 input thread가 처리 직전에 받는다.
        messaging::latest_slot<surface_tree_list> surface_tree_slot {};
        messaging::latest_slot<interaction_snapshot> interaction_slot {};
        // 실행 중 바꾼 터치 설정이다. 최신 값 하나만 의미가 있다.
        messaging::latest_slot<touch_gesture_config> touch_slot {};
        // 앱이 준 터치 설정과, 플랫폼이 그 위에 덮는 함수와, 덮어서 입력에 건 결과다. 덮은 결과를 다음 덮기의 바탕으로 쓰면
        // 시스템 값이 줄인 시간이 돌아오지 않아 따로 쥔다. 셈과 게시를 한 자물쇠로 묶어 앱의 변경과 시스템 값이 서로를 지우지 않는다.
        std::mutex touch_mutex {};
        touch_gesture_config app_touch {};
        std::function<touch_gesture_config(const touch_gesture_config&)> touch_overlay {};
        messaging::versioned<touch_gesture_config> touch_in_effect { 1, {} };

        // 앱의 설정에 덮기를 다시 셈한다. touch_mutex를 쥔 채 부른다.
        [[nodiscard]] touch_gesture_config resolve_touch() const noexcept
        {
            if (touch_overlay != nullptr)
            {
                try
                {
                    if (const touch_gesture_config covered { touch_overlay(app_touch) }; valid_touch_gesture_config(covered))
                        return covered;
                }
                catch (...)
                {
                }
            }
            // 잘못된 시작 설정은 controller도 기본값으로 물러선다.
            return valid_touch_gesture_config(app_touch) ? app_touch : touch_gesture_config {};
        }

        // 결과가 달라졌으면 input thread에 게시한다. touch_mutex를 쥔 채 부른다.
        void publish_touch()
        {
            const touch_gesture_config next { resolve_touch() };
            if (next == touch_in_effect.value)
                return;
            static_cast<void>(touch_slot.publish(next));
            touch_in_effect = { touch_in_effect.version + 1, next };
        }
        // 플랫폼의 햅틱 출력이다. 만든 뒤로 바뀌지 않아 여러 thread가 그대로 부른다.
        std::function<void(haptic_feedback)> haptic {};
        // 플랫폼의 권한 조회와 묻기다. 햅틱과 같이 만든 뒤로 바뀌지 않는다.
        std::function<permission_state(app_permission)> permission {};
        std::function<bool(app_permission)> request_permission {};
        // 플랫폼의 배경 작업 시간이다. 햅틱과 같이 만든 뒤로 바뀌지 않는다.
        std::function<background_work()> hold_background {};
        // logic이 처리하면 놓을 배경 작업 시간과 그 메시지의 표다 (`post_app_message_holding`). 게시와 쌓기를 한 자물쇠로 묶어
        // 표 순서대로 쌓인다.
        std::mutex held_work_mutex {};
        std::vector<std::pair<std::uint64_t, background_work>> held_work {};
        std::deque<std::pair<app_message, background_work>> pending_work {};
        bool closing { false };

        // held_work_mutex를 쥔 채 호출한다. 앞선 전환이 막혀 있는 동안 복귀 신호도 앞지르지 못한다.
        void flush_lifecycle()
        {
            while (pending_work.empty() == false)
            {
                auto& [message, work] { pending_work.front() };
                std::uint64_t sequence {};
                app_message copy { message };
                const auto result { app_inbox.post(std::move(copy), sequence) };
                if (result == messaging::post_result::channel_full)
                    break;
                if (result == messaging::post_result::channel_closed)
                {
                    pending_work.clear();
                    break;
                }
                held_work.emplace_back(sequence + 1, std::move(work));
                pending_work.pop_front();
            }
            holding_work.store(held_work.empty() == false || pending_work.empty() == false);
        }
        // 쌓인 시간이 있을 수 있는가다. logic thread가 메시지마다 자물쇠를 잡지 않게 한다. 게시하는 쪽은 inbox에 넣기 **전에**
        // 세운다 — 넣은 뒤에 세우면 logic이 먼저 처리하고 비었다고 보아, 다음 메시지가 올 때까지 시간을 놓지 않는다.
        std::atomic<bool> holding_work { false };

        // UI thread의 일을 나르는 큐들이다. input thread와 `post_*`가 넣고 UI thread가 꺼낸다.
        ui_request_queue<ui_command_request> ui_commands { ui_command_rules };
        ui_request_queue<app_ui_command> app_ui_commands {};
        ui_request_queue<clipboard_request> clipboard_requests { clipboard_rules };
        ui_request_queue<capture_command> capture_requests { capture_rules };

        // shutdown()이 정한 종료 예산의 마감시각이다.
        // 종료 신호 게시와 logic 처리 대기가 이 하나를 나눠 본다.
        // shutdown() 안에서만 쓰지만 두 함수가 함께 읽으므로 조립체가 들고 있다.
        std::chrono::steady_clock::time_point shutdown_deadline {};

        // 스레드 최상단 예외 가드가 적는다 (`app_host::faulted()`와 `fault_message()`가 읽는다).
        fault_state fault {};
        // logic thread가 진입 함수를 벗어나기 직전에 세운다.
        // shutdown()이 무기한 join에 들어가기 전에 이 값을 유한 시간만 기다린다.
        std::atomic<bool> logic_thread_exited { false };

        std::thread logic_thread {};
        std::thread input_thread {};
    };

    background_work::background_work(std::unique_ptr<grant> granted) noexcept
        : grant_ { std::move(granted) }
    {
    }

    background_work& background_work::operator=(background_work&& other) noexcept
    {
        if (this != &other)
        {
            release();
            grant_ = std::move(other.grant_);
        }
        return *this;
    }

    background_work::~background_work()
    {
        release();
    }

    void background_work::release() noexcept
    {
        if (const std::unique_ptr<grant> granted { std::move(grant_) }; granted != nullptr)
            granted->release();
    }

    bool background_work::held() const noexcept
    {
        return grant_ != nullptr && grant_->expired() == false;
    }

    bool background_work::expired() const noexcept
    {
        return grant_ != nullptr && grant_->expired();
    }

    app_host::app_host(config configuration, logic_driver& driver, interaction_policy* const policy)
        : assembly_ { std::make_unique<assembly>() }
        , driver_ { driver }
    {
        // 조립 순서는 "채널 생성 → callback 설정 → 스레드 시작"으로 고정한다.
        // wake 신호는 platform이 준 불투명 함수라 여기에는 창 개념이 없다.
        // 던질 수 있는 준비(callback 구성)는 전부 스레드 시작 앞에 있어야 한다 —
        // 시작 뒤의 준비 실패는 joinable thread 파괴, 곧 terminate가 된다.
        if (configuration.wake.snapshot != nullptr)
        {
            assembly_->frame_slot.set_signal_callback(configuration.wake.snapshot);
            // hover·tooltip·drag 표시가 바뀌면 다시 그린다.
            // wake 신호는 frame과 같다.
            assembly_->interaction_slot.set_signal_callback(configuration.wake.snapshot);
            // worker가 예외로 멈춘 것도 같은 신호로 알린다. UI thread는 깨어나 `faulted()`를 본다.
            assembly_->fault.wake = configuration.wake.snapshot;
        }

        assembly& parts { *assembly_ };
        // 플랫폼 출력의 예외는 진동 하나를 잃는 것으로 끝낸다. 부른 thread(input·logic)를 멈출 일이 아니다.
        if (configuration.haptic != nullptr)
            parts.haptic = [output = std::move(configuration.haptic)](const haptic_feedback feedback) noexcept {
                try
                {
                    output(feedback);
                }
                catch (...)
                {
                }
            };
        parts.permission = std::move(configuration.permission);
        parts.request_permission = std::move(configuration.request_permission);
        parts.hold_background = std::move(configuration.hold_background);
        // 요청 내용은 큐로 나르고 wake는 신호만 전한다.
        // 종료 시 input join이 input thread에 건넨 넣기보다 늦게 오므로 assembly 수명은 안전하다.
        parts.ui_commands.connect(std::move(configuration.wake.ui_command));
        parts.app_ui_commands.connect(std::move(configuration.wake.app_ui_command));
        parts.clipboard_requests.connect(std::move(configuration.wake.clipboard));
        parts.capture_requests.connect(std::move(configuration.wake.capture));
        // input thread의 창 명령은 앱이 낸 것이 아니다 (`ui_command_request::from_app`).
        std::function<void(ui_command)> forward_ui_command { [&parts](const ui_command command) { parts.ui_commands.push(ui_command_request { command, false }); } };
        std::function<void(app_ui_command)> execute_app_ui_command { parts.app_ui_commands.pusher() };
        std::function<void(clipboard_request)> execute_clipboard { parts.clipboard_requests.pusher() };
        std::function<void(capture_command)> execute_capture { parts.capture_requests.pusher() };

        parts.initial_messages = std::move(configuration.initial_messages);
        parts.app_touch = configuration.interaction.touch;
        parts.touch_in_effect.value = parts.resolve_touch();
        assembly_->logic_thread = std::thread { &app_host::logic_thread_main, this };

        try
        {
            assembly_->input_thread = std::thread {
                &input_thread_main,
                std::ref(parts.input_inbox),
                std::ref(parts.tree_slot),
                std::ref(parts.surface_tree_slot),
                std::ref(parts.app_inbox),
                std::ref(parts.interaction_slot),
                std::move(forward_ui_command),
                policy,
                std::move(configuration.interaction),
                std::move(execute_app_ui_command),
                std::move(execute_clipboard),
                std::ref(parts.touch_slot),
                parts.haptic,
                configuration.wake.key_report,
                std::move(execute_capture),
                std::ref(parts.fault),
            };
        }
        catch (...)
        {
            // input thread를 만들지 못했다 (자원 고갈).
            // shutdown() 4단계와 같은 되감기다: inbox를 닫으면 logic이 곧 나온다.
            // 실패는 호출자의 것이고 프로세스는 산다.
            assembly_->app_inbox.close();
            assembly_->logic_thread.join();
            throw;
        }
    }

    app_host::~app_host()
    {
        shutdown();
    }

    void app_host::shutdown() noexcept
    {
        if (shut_down_)
            return;
        shut_down_ = true;

        // 게시(1)와 처리 대기(2)가 쓰는 예산이다.
        // 둘이 이 하나를 나눠 써야 그 구간의 최악이 3초로 유지된다 —
        // 따로 재면 3초 게시 + 3초 대기가 되어 붙잡는 시간이 두 배가 된다.
        // UI thread를 이만큼 붙잡는 것 자체는 새 위험이 아니다: 대기 단계가 전부터
        // 정확히 그만큼 잡고 있었고, 이 시점의 창은 이미 파괴 중이라 그릴 것이 없다.
        // join 앞의 탈출 확인은 wait_for_logic_exit의 별도 상한이 맡는다 —
        // 두 상한을 합쳐도 세션 종료 유예(기본 5초) 안이다.
        constexpr std::chrono::milliseconds shutdown_limit { 3000 };
        assembly_->shutdown_deadline = std::chrono::steady_clock::now() + shutdown_limit;

        // 0. 취소를 먼저 알린다.
        //    오래 걸리는 handle·tick·make_frame이 이를 보고 일찍 돌아와야
        //    아래 단계들이 예산 안에 끝난다.
        driver_.cancel();

        // 1. logic이 종료 상태를 게시하게 한다.
        //    포화된 inbox는 게시를 버리므로 마감시각까지 다시 넣어 본다.
        //    메시지가 몰린 순간의 세션 종료에서 종료 저장이 통째로 날아가던 자리다.
        //    make_close_message는 앱 코드라 던질 수 있다 — 만들지 못한 종료
        //    신호는 게시 실패와 같은 취급이고, 남은 정리는 그대로 진행한다.
        bool close_posted { false };
        try
        {
            // 종료 저장이 큐에 못 들어간 배경 저장을 앞지르지 않게 한다. 기존 종료 예산을 함께 쓴다.
            {
                std::unique_lock lock { assembly_->held_work_mutex };
                assembly_->closing = true;
                while (assembly_->pending_work.empty() == false && std::chrono::steady_clock::now() < assembly_->shutdown_deadline)
                {
                    lock.unlock();
                    std::this_thread::sleep_for(std::chrono::milliseconds { 1 });
                    lock.lock();
                }
            }
            close_posted = post_close_message(assembly_->app_inbox, driver_.make_close_message(), assembly_->shutdown_deadline);
        }
        catch (...)
        {
        }

        // 2. logic이 종료 신호를 처리할 때까지 기다린다.
        //    이 시점 이후에는 종료 저장 요청이 이미 worker에 들어가 있다.
        //    게시하지 못했으면 기다릴 이유가 없다 — 남은 예산을 태우지 않고 정리로 간다.
        if (close_posted)
            wait_for_logic_shutdown();

        // 3. worker를 먼저 끝낸다.
        //    취소된 작업의 event가 아직 열린 app inbox로
        //    들어가거나, 이후 닫힌 inbox에서 조용히 버려진다.
        //    이것도 앱 코드다 — 던져도 채널 close와 join은 반드시 실행한다.
        try
        {
            driver_.stop_workers();
        }
        catch (...)
        {
        }

        // 4. app inbox를 닫아 남은 메시지를 소진시키고 join한다.
        //    join 자체는 무기한이라, 스레드가 실제로 나오는지 먼저 유한하게
        //    확인한다. cancel과 close에도 나오지 않는 logic은 회복 불능이다 —
        //    보이지 않는 무기한 hang(창 닫힘·세션 종료가 영원히 멎는다) 대신
        //    즉시 실패를 택한다. detach는 assembly 수명을 깨므로 금지다.
        {
            const std::scoped_lock lock { assembly_->file_dialog_mutex };
            assembly_->app_inbox.close();
            assembly_->file_dialog_messages.clear();
        }
        if (assembly_->logic_thread.joinable())
        {
            wait_for_logic_exit();
            if (assembly_->logic_thread_exited.load() == false)
                platform_fail_fast();
            assembly_->logic_thread.join();
        }
        {
            const std::lock_guard lock { assembly_->held_work_mutex };
            assembly_->pending_work.clear();
            assembly_->held_work.clear();
        }

        // 5. input을 닫고 join한 뒤 slot을 닫는다.
        //    input pump는 닫힌 inbox에서 즉시 돌아오므로 이 join은 짧다.
        assembly_->input_inbox.close();
        if (assembly_->input_thread.joinable())
            assembly_->input_thread.join();
        assembly_->frame_slot.close();
        assembly_->tree_slot.close();
        assembly_->surface_tree_slot.close();
        assembly_->interaction_slot.close();
    }

    void app_host::wait_for_logic_shutdown() noexcept
    {
        // logic이 멈춘 비정상 상황에서 종료가 매달리지 않도록 상한을 둔다.
        // 마감시각은 shutdown()이 정하며 신호 게시가 이미 쓴 만큼이 빠져 있다.
        // 상한을 넘으면 종료 저장을 포기하고 기존 순서대로 정리한다.
        while (driver_.shutdown_completed() == false)
        {
            if (std::chrono::steady_clock::now() >= assembly_->shutdown_deadline)
                return;
            std::this_thread::sleep_for(std::chrono::milliseconds { 1 });
        }
    }

    void app_host::wait_for_logic_exit() noexcept
    {
        // 닫힌 inbox를 본 logic thread에 빠져나올 시간을 주는 별도 유예다.
        // 건강한 logic은 남은 메시지(최대 1024건)를 소진하고 마지막 frame을
        // 게시한 뒤 곧바로 나온다 — 1초를 다 쓰는 것은 이미 비정상이다.
        constexpr std::chrono::milliseconds exit_limit { 1000 };
        const std::chrono::steady_clock::time_point deadline { std::chrono::steady_clock::now() + exit_limit };
        while (assembly_->logic_thread_exited.load() == false)
        {
            if (std::chrono::steady_clock::now() >= deadline)
                return;
            std::this_thread::sleep_for(std::chrono::milliseconds { 1 });
        }
    }

    bool app_host::faulted() const noexcept
    {
        return assembly_->fault.raised.load();
    }

    std::u8string app_host::fault_message() const
    {
        if (faulted() == false)
            return {};
        const std::lock_guard<std::mutex> lock { assembly_->fault.text_mutex };
        // 내용을 적지 못했어도(메모리 부족) 빈 글로 답하지 않는다. 멈추지 않은 것과 가려야 한다.
        if (assembly_->fault.text.empty())
            return u8"A worker thread stopped on an exception.";
        return assembly_->fault.text;
    }

    messaging::channel_statistics app_host::app_inbox_statistics() const
    {
        return assembly_->app_inbox.statistics();
    }

    app_host::ui_request_statistics app_host::ui_request_queue_statistics() const
    {
        return ui_request_statistics {
            assembly_->ui_commands.statistics(),
            assembly_->app_ui_commands.statistics(),
            assembly_->clipboard_requests.statistics(),
            assembly_->capture_requests.statistics(),
        };
    }

    void app_host::post_raw_input(raw_input_event event) noexcept
    {
        try
        {
            // drop_oldest 채널이라 반환값 확인이 통계로 충분하다.
            static_cast<void>(assembly_->input_inbox.post(std::move(event)));
        }
        catch (...)
        {
        }
    }

    void app_host::perform_haptic(const haptic_feedback feedback) const noexcept
    {
        if (assembly_->haptic != nullptr)
            assembly_->haptic(feedback);
    }

    background_work app_host::hold_background_work() const noexcept
    {
        if (assembly_->hold_background == nullptr)
            return {};
        // 플랫폼의 예외는 "시간을 받지 못했다"로 본다.
        try
        {
            return assembly_->hold_background();
        }
        catch (...)
        {
            return {};
        }
    }

    void app_host::post_app_message_holding(app_message message, background_work work) noexcept
    {
        if (message.empty())
            return;
        try
        {
            const std::lock_guard<std::mutex> lock { assembly_->held_work_mutex };
            if (assembly_->closing)
                return;
            assembly_->pending_work.emplace_back(std::move(message), std::move(work));
            assembly_->holding_work.store(true);
            if (assembly_->pending_work.size() == 1)
                assembly_->flush_lifecycle();
        }
        catch (...)
        {
        }
    }

    void app_host::release_handled_work()
    {
        if (assembly_->holding_work.load() == false)
            return;
        // 지우면 그 자리에서 플랫폼에 돌려준다. 플랫폼의 놓기는 짧고 이 host로 돌아오지 않아 자물쇠 안에서 해도 된다.
        const std::lock_guard<std::mutex> lock { assembly_->held_work_mutex };
        auto& held { assembly_->held_work };
        const auto end { std::find_if(held.begin(), held.end(), [handled = assembly_->handled_ticket](const auto& entry) { return entry.first > handled; }) };
        held.erase(held.begin(), end);
        assembly_->flush_lifecycle();
    }

    bool app_host::post_clipboard_request(clipboard_request request) noexcept
    {
        return assembly_->clipboard_requests.try_push(std::move(request));
    }

    bool app_host::post_ui_command(const ui_command command) noexcept
    {
        return assembly_->ui_commands.try_push(ui_command_request { command, true });
    }

    bool app_host::post_app_ui_command(app_ui_command command) noexcept
    {
        return assembly_->app_ui_commands.try_push(std::move(command));
    }

    bool app_host::post_capture_command(capture_command command) noexcept
    {
        return assembly_->capture_requests.try_push(std::move(command));
    }

    permission_state app_host::permission(const app_permission permission) const noexcept
    {
        if (assembly_->permission == nullptr)
            return permission_state::not_required;
        // 플랫폼 조회의 예외는 "아직 받지 못했다"로 본다. 받았다고 잘못 답하면 앱이 막힌 연결을 연다.
        try
        {
            return assembly_->permission(permission);
        }
        catch (...)
        {
            return permission_state::denied;
        }
    }

    bool app_host::request_permission(const app_permission permission) const noexcept
    {
        if (assembly_->request_permission == nullptr)
            return false;
        try
        {
            return assembly_->request_permission(permission);
        }
        catch (...)
        {
            return false;
        }
    }

    bool app_host::set_touch_gesture_config(const touch_gesture_config& config) noexcept
    {
        if (valid_touch_gesture_config(config) == false)
            return false;
        try
        {
            const std::lock_guard<std::mutex> lock { assembly_->touch_mutex };
            assembly_->app_touch = config;
            assembly_->publish_touch();
            return true;
        }
        catch (...)
        {
            return false;
        }
    }

    void app_host::set_touch_config_overlay(std::function<touch_gesture_config(const touch_gesture_config&)> overlay) noexcept
    {
        try
        {
            const std::lock_guard<std::mutex> lock { assembly_->touch_mutex };
            assembly_->touch_overlay = std::move(overlay);
            assembly_->publish_touch();
        }
        catch (...)
        {
        }
    }

    messaging::versioned<touch_gesture_config> app_host::touch_config_in_effect() const
    {
        const std::lock_guard<std::mutex> lock { assembly_->touch_mutex };
        return assembly_->touch_in_effect;
    }

    void app_host::post_app_message(app_message message) noexcept
    {
        try
        {
            static_cast<void>(assembly_->app_inbox.post(std::move(message)));
        }
        catch (...)
        {
        }
    }

    void app_host::post_file_dialog_message(app_message message) noexcept
    {
        if (message.empty() || shut_down_)
            return;
        try
        {
            const std::scoped_lock lock { assembly_->file_dialog_mutex };
            if (assembly_->file_dialog_messages.empty()
                && assembly_->app_inbox.post(message) != messaging::post_result::channel_full)
                return;
            assembly_->file_dialog_messages.push_back(std::move(message));
        }
        catch (...)
        {
        }
    }

    std::uint64_t app_host::post_app_message_ticketed(app_message message) noexcept
    {
        try
        {
            std::uint64_t sequence { 0 };
            const messaging::post_result result { assembly_->app_inbox.post(std::move(message), sequence) };
            // 표는 접수 번호에 1을 더한 값이다. 0을 "표 없음"으로 남겨 두려는 것이다.
            if (result == messaging::post_result::posted || result == messaging::post_result::posted_after_drop)
                return sequence + 1;
        }
        catch (...)
        {
        }
        return 0;
    }

    std::uint64_t app_host::posted_app_message_ticket() const
    {
        // 표는 접수 번호에 1을 더한 값이고 접수 번호는 0부터 빈틈없이 커진다. 그래서 접수한 수가 곧 마지막 표다.
        return assembly_->app_inbox.statistics().posted;
    }

    std::shared_ptr<const ui_frame> app_host::acquire_frame()
    {
        if (const auto newer { assembly_->frame_slot.take_newer(seen_frame_version_) }; newer.has_value())
        {
            seen_frame_version_ = newer->version;
            current_frame_ = newer->value.frame;
            current_frame_ticket_ = newer->value.ticket;
        }
        return current_frame_;
    }

    std::shared_ptr<const ui_tree> app_host::acquire_ui_tree()
    {
        const std::lock_guard<std::mutex> lock { assembly_->tree_ticket_mutex };
        if (const auto newer { assembly_->tree_slot.take_newer(seen_tree_version_) }; newer.has_value())
        {
            seen_tree_version_ = newer->version;
            current_tree_ = newer->value;
            current_tree_ticket_ = assembly_->published_tree_ticket;
        }
        return current_tree_;
    }

    std::vector<ui_command> app_host::take_ui_commands()
    {
        std::vector<ui_command> commands {};
        for (const ui_command_request& request : take_ui_command_requests())
            commands.push_back(request.command);
        return commands;
    }

    std::vector<app_host::ui_command_request> app_host::take_ui_command_requests()
    {
        return assembly_->ui_commands.take();
    }

    std::vector<app_ui_command> app_host::take_app_ui_commands()
    {
        return assembly_->app_ui_commands.take();
    }

    std::vector<clipboard_request> app_host::take_clipboard_requests()
    {
        return assembly_->clipboard_requests.take();
    }

    std::vector<capture_command> app_host::take_capture_requests()
    {
        return assembly_->capture_requests.take();
    }

    interaction_snapshot app_host::acquire_interaction()
    {
        if (const auto newer { assembly_->interaction_slot.take_newer(seen_interaction_version_) }; newer.has_value())
        {
            seen_interaction_version_ = newer->version;
            current_interaction_ = newer->value;
        }
        return current_interaction_;
    }

    void app_host::publish_frame()
    {
        // 이 플랫폼이 붙이지 못하는 시스템 항목 popup은 어느 소비자(UI thread·입력 표면 목록)에도 닿기 전에 뺀다.
        // 주 tree가 든 스타일은 frame에도 실려야 frame에서 스타일을 읽는 자리(창 테두리·popup 모서리 등)가 따른다.
        const ui_platform platform { current_ui_platform() };
        const std::shared_ptr<const ui_frame> frame { with_tree_style(drop_unsupported_system_popups(driver_.make_frame(), platform.capabilities)) };
        if (frame == nullptr)
            return;
        // 키 입력은 창을 거치지 않고 이 목록에서 메뉴를 찾는다. 배치될 수 있는 popup만 앱이 실은 차례대로 보낸다.
        const std::vector<bool> eligible { input_popup_mask(*frame, platform) };
        surface_tree_list surfaces {};
        surfaces.reserve(frame->popups.size() + frame->windows.size() + frame->docked_surfaces.size());
        for (std::size_t index { 0 }; index < frame->popups.size(); ++index)
        {
            if (eligible[index])
                surfaces.emplace_back(frame->popups[index].id, frame->popups[index].tree);
        }
        for (const ui_window& window : frame->windows)
            surfaces.emplace_back(window.id, window.tree);
        for (const ui_docked_surface& docked : frame->docked_surfaces)
            surfaces.emplace_back(docked.id, docked.tree);
        // wake 신호는 frame 게시에 붙어 있고 tree slot에는 신호가 없다.
        // tree를 먼저 게시해야 깨어난 UI 스레드가 새 tree를 읽는다.
        {
            const std::lock_guard<std::mutex> lock { assembly_->tree_ticket_mutex };
            static_cast<void>(assembly_->tree_slot.publish(frame->tree));
            assembly_->published_tree_ticket = assembly_->handled_ticket;
        }
        static_cast<void>(assembly_->surface_tree_slot.publish(std::move(surfaces)));
        static_cast<void>(assembly_->frame_slot.publish({ frame, assembly_->handled_ticket }));
    }

    void app_host::logic_thread_main()
    {
        // driver 예외는 계약 밖 입력이다 (헤더의 예외 계약).
        // 스레드 진입 함수를 벗어난 예외는 곧 terminate라, 여기서 삼키고
        // faulted로 알린 뒤 inbox를 닫는다 — shutdown()의 게시도 곧바로
        // 포기하게 되고, 탈출 표시 덕에 join은 즉시 돌아온다.
        try
        {
            logic_loop();
        }
        catch (...)
        {
            assembly_->fault.record(u8"The logic thread");
            {
                const std::scoped_lock lock { assembly_->file_dialog_mutex };
                assembly_->app_inbox.close();
                assembly_->file_dialog_messages.clear();
            }
            // 멈춘 logic은 쌓인 메시지를 처리하지 않는다. 그 메시지들이 쥔 배경 작업 시간도 돌려준다.
            const std::lock_guard<std::mutex> lock { assembly_->held_work_mutex };
            assembly_->closing = true;
            assembly_->pending_work.clear();
            assembly_->held_work.clear();
            assembly_->holding_work.store(false);
        }
        assembly_->logic_thread_exited.store(true);
        // 자물쇠를 모두 놓고 정리를 마친 뒤에 깨운다. 깨어난 UI thread가 곧바로 `shutdown()`을 불러도 기다릴 것이 없다.
        if (assembly_->fault.raised.load())
            assembly_->fault.signal();
    }

    void app_host::logic_loop()
    {
        driver_.start();
        for (app_message& message : assembly_->initial_messages)
            if (message.empty() == false)
                driver_.handle(std::move(message));
        assembly_->initial_messages.clear();
        publish_frame();
        std::optional<std::chrono::steady_clock::time_point> next_tick { driver_.next_tick() };
        std::vector<messaging::envelope<app_message>> batch {};
        messaging::envelope<app_message> received {};
        while (true)
        {
            // 예고된 tick이 있으면 그때까지만 기다린다.
            const messaging::receive_status status { assembly_->app_inbox.receive_wait(received, tick_receive_wait(next_tick, std::chrono::steady_clock::now())) };
            if (status == messaging::receive_status::closed)
            {
                publish_frame();
                return;
            }

            bool changed { false };
            if (status == messaging::receive_status::received)
            {
                driver_.handle(std::move(received.payload));
                assembly_->handled_ticket = received.sequence + 1;
                release_handled_work();

                // 몰려온 메시지는 한 번에 처리하고 frame은 batch당 한 번만 게시한다.
                // 상한이 렌더링 기회를 보존한다.
                batch.clear();
                static_cast<void>(assembly_->app_inbox.drain(batch, 63));
                {
                    // 포화 거절과 같은 자물쇠로 묶어, 직전 drain과 엇갈린 결과도 이 자리에서 집는다.
                    const std::scoped_lock lock { assembly_->file_dialog_mutex };
                    auto& messages { assembly_->file_dialog_messages };
                    while (messages.empty() == false)
                    {
                        const auto result { assembly_->app_inbox.post(messages.front()) };
                        if (result == messaging::post_result::channel_full)
                            break;
                        if (result == messaging::post_result::channel_closed)
                        {
                            messages.clear();
                            break;
                        }
                        messages.pop_front();
                    }
                }
                for (messaging::envelope<app_message>& entry : batch)
                {
                    driver_.handle(std::move(entry.payload));
                    assembly_->handled_ticket = entry.sequence + 1;
                    release_handled_work();
                }
                changed = true;
            }

            // 예고 시각이 지났으면 메시지가 없어도 시간이 logic을 움직인다.
            if (next_tick.has_value() && std::chrono::steady_clock::now() >= *next_tick)
            {
                driver_.tick(std::chrono::steady_clock::now());
                changed = true;
            }

            if (changed == false)
                continue;
            publish_frame();
            // 예고는 frame 게시 뒤마다 다시 묻는다 (다음 만료가 바뀌었을 수 있다).
            next_tick = driver_.next_tick();
        }
    }
}

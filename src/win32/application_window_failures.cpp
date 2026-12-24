#include "win32/application_window.h"

#include "luil/app/app_delegate.h"
#include "win32/error_box.h"
#include "win32/utf8.h"
#include "win32/window_messages.h"

#include <string>
#include <utility>

namespace luil::win32 {
    namespace {
        // 이 thread가 OS의 끌기·크기 조절이나 메뉴 루프 안에 있는가다. 그 루프는 주 창을 막지 않는다.
        [[nodiscard]] bool in_system_modal_loop() noexcept
        {
            GUITHREADINFO information {};
            information.cbSize = sizeof(information);
            constexpr DWORD loops { GUI_INMOVESIZE | GUI_INMENUMODE | GUI_POPUPMENUMODE | GUI_SYSTEMMENUMODE };
            return GetGUIThreadInfo(GetCurrentThreadId(), &information) != FALSE && (information.flags & loops) != 0;
        }
    }

    // 실패는 그리기, 크기 변경, 앱의 factory 한가운데서 난다. 그 자리에서 앱의 훅이나 메시지 상자를 부르면 모달 루프가
    // 돌며 같은 자리로 다시 들어온다. 그래서 난 자리에서는 쌓기만 하고, 창이 자기 메시지를 처리하는 차례에 낸다.

    // 실패 하나를 쌓는다. 진단은 앱이 받든 말든 남긴다.
    void application_window::queue_failure(runtime_failure failure) noexcept
    {
        report_runtime_error(failure.message);
        const bool fatal { failure.fatal };
        try
        {
            // host가 없으면(smoke, 세션 종료 뒤) 알릴 앱도 없다.
            if (host_ != nullptr)
            {
                pending_failures_.push_back(std::move(failure));
                signal_failures();
                return;
            }
        }
        catch (...)
        {
            // 쌓을 메모리도 없다. 알리지 못해도 멈춘 창은 남기지 않는다.
        }
        if (fatal)
        {
            exit_code_ = 1;
            exiting_ = true;
            closing_after_failure_ = true;
            if (host_ == nullptr || PostMessageW(window_, WM_CLOSE, 0, 0) == FALSE)
                PostQuitMessage(exit_code_);
        }
    }

    // logic이나 input thread가 멈췄으면 한 번만 쌓는다.
    void application_window::queue_worker_failure() noexcept
    {
        if (worker_failure_queued_ || host_ == nullptr || host_->faulted() == false)
            return;
        worker_failure_queued_ = true;
        try
        {
            runtime_failure failure { .kind = runtime_failure_kind::worker_stopped, .fatal = true };
            failure.message = host_->fault_message();
            queue_failure(std::move(failure));
        }
        catch (...)
        {
            // 글을 베낄 메모리도 없다. 빈 글은 옮길 것이 없어 던지지 않는다.
            queue_failure({ .kind = runtime_failure_kind::worker_stopped, .fatal = true });
        }
    }

    void application_window::queue_capture_failure(const std::u8string& surface, const std::u8string& path, const std::u8string& error)
    {
        runtime_failure failure { .kind = runtime_failure_kind::capture_failed };
        failure.message = error;
        failure.surface = surface;
        failure.path = path;
        queue_failure(std::move(failure));
    }

    void application_window::surface_render_failed(const std::u8string& surface, const std::u8string& error) noexcept
    {
        // 주 창을 그리지 못하면 앱을 계속 돌릴 수 없다. 다른 표면은 알리기만 하고 계속 산다.
        const bool main_window { surface.empty() };
        if (main_window)
            main_render_failed_ = true;
        try
        {
            runtime_failure failure { .kind = runtime_failure_kind::render_failed, .fatal = main_window };
            failure.message = error;
            failure.surface = surface;
            queue_failure(std::move(failure));
        }
        catch (...)
        {
            // 글을 베낄 메모리도 없다. 빈 글은 옮길 것이 없어 던지지 않는다.
            queue_failure({ .kind = runtime_failure_kind::render_failed, .fatal = main_window });
        }
    }

    // 쌓인 실패가 있으면 창의 다음 차례를 청한다.
    void application_window::signal_failures() noexcept
    {
        if (window_ == nullptr || notifying_failure_ || pending_failures_.empty())
            return;
        if (PostMessageW(window_, runtime_failure_message, 0, 0) == FALSE)
            SetTimer(window_, runtime_failure_timer_id, runtime_failure_retry_milliseconds, nullptr);
    }

    // 앱에 알리고, 받지 않은 치명 실패면 사용자에게 상자로 알린다. 도는 동안 닫기와 다른 통지는 기다린다.
    void application_window::notify_failure(const runtime_failure& failure) noexcept
    {
        notifying_failure_ = true;
        try
        {
            bool accepted { false };
            try
            {
                accepted = environment_.delegate != nullptr && environment_.delegate->on_runtime_failure(*host_, failure);
            }
            catch (...)
            {
                report_runtime_error(u8"The runtime failure handler threw an exception.");
            }
            // 훅의 모달 루프에서 창이 사라졌거나 세션이 끝났으면 상자를 띄울 자리가 없다.
            if (failure.fatal && accepted == false && window_ != nullptr && host_ != nullptr)
            {
                std::wstring title { L"luil error" };
                if (auto caption { utf8_to_utf16(config_.caption.title) }; config_.caption.title.empty() == false && caption.value.has_value())
                    title = std::move(*caption.value);
                show_error_box(window_, diagnostic_text(failure.message), title);
            }
        }
        catch (...)
        {
            // 상자를 띄울 메모리도 없다. 진단은 이미 남겼고 닫기는 부르는 쪽이 잇는다.
        }
        notifying_failure_ = false;
    }

    // 쌓인 실패 하나를 낸다. 메시지 하나에 하나씩이라 사이사이 다른 메시지가 돈다.
    void application_window::deliver_failure()
    {
        if (notifying_failure_ || pending_failures_.empty())
            return;
        if (host_ == nullptr)
        {
            pending_failures_.clear();
            return;
        }
        // 앱이나 OS의 모달 대화상자가 주 창을 막고 있다. 그 루프 안에서 닫으면 대화상자를 부른 쪽이 사라진 창으로
        // 돌아온다. 대화상자가 닫힐 때(`WM_ENABLE`) 다시 온다.
        //  - 앱이 훅 안에서 띄운 것과 파일 대화상자는 주 창을 막지 않을 수 있어 호출의 깊이로 본다. 다시 청하는 것은
        //    그 호출이다 (`app_call_scope`).
        if (IsWindowEnabled(window_) == FALSE || app_calls_ > 0)
            return;
        // 창을 끌거나 메뉴를 연 채다. 까닭은 같지만 끝났다는 알림이 한 가지가 아니라 잠시 뒤 다시 본다.
        if (in_system_modal_loop())
        {
            SetTimer(window_, runtime_failure_timer_id, runtime_failure_retry_milliseconds, nullptr);
            return;
        }
        const runtime_failure failure { std::move(pending_failures_.front()) };
        pending_failures_.pop_front();
        // 훅 안에서 창이 사라져도 종료 코드는 실패를 말한다.
        if (failure.fatal)
            exit_code_ = 1;
        notify_failure(failure);

        const UINT close { std::exchange(deferred_close_, 0u) };
        if (window_ == nullptr)
            return;
        if (failure.fatal)
        {
            // 앱의 닫힘 훅(`ui_frame::close`)을 거치지 않는다. 배치 보고와 종료 저장은 닫기의 정리 길이 한다.
            //  - 남은 통지는 버린다. 진단은 쌓을 때 남겼다.
            pending_failures_.clear();
            exiting_ = true;
            closing_after_failure_ = true;
            SendMessageW(window_, WM_CLOSE, 0, 0);
            return;
        }
        signal_failures();
        if (close != 0)
            PostMessageW(window_, close, 0, 0);
    }

    void application_window::report_runtime_error(const std::u8string& error) const noexcept
    {
        try
        {
            OutputDebugStringW(diagnostic_text(error).c_str());
        }
        catch (...)
        {
            OutputDebugStringW(L"An error occurred, but there was no memory to describe it.");
        }
        OutputDebugStringW(L"\n");
    }
}

#include "win32/application_window.h"

#include "luil/app/app_delegate.h"
#include "win32/instance_message.h"
#include "win32/notification_win32.h"
#include "win32/win32_error.h"
#include "win32/window_messages.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <utility>

namespace luil::win32 {
    namespace {
        // 창을 앞으로 세운다. 최소화는 되살린다.
        //  - 앞 창을 빼앗지 않는 OS 규칙을 넘지 않는다: 이 프로세스가 앞 창이 아니면 OS가 막고 작업 표시줄 단추만 깜빡인다.
        //    초점 요청(`advance_focus_request`)과 둘째 인스턴스의 인자(`receive_instance_message`)가 같은 규칙을 쓴다.
        void bring_window_forward(const HWND window) noexcept
        {
            if (IsIconic(window) != FALSE)
                ShowWindow(window, SW_RESTORE);
            SetForegroundWindow(window);
        }
    }

    // 게시된 초점 요청을 받고, 들고 있는 요청의 대상이 섰으면 한 번 이행한다 (deferred-focus-design.md).
    //  - 초점은 입력 상태라 직접 세우지 않는다. 보조 기술의 초점 요청과 같은 길(`access_focus_event`)로 보낸다.
    //  - 활성화는 창을 앞으로 세우는 것이다. 앱이 앞 창이 아니면 OS가 막고 작업 표시줄만 깜빡인다 —
    //    앞 창을 빼앗지 않는 OS 규칙을 넘지 않는다. 가짜 누름으로 초점을 세우지도 않는다.
    void application_window::advance_focus_request()
    {
        if (host_ == nullptr)
            return;
        const std::shared_ptr<const ui_frame> frame { host_->acquire_frame() };
        const std::chrono::steady_clock::time_point now { std::chrono::steady_clock::now() };
        const std::optional<focus_request> published { frame != nullptr ? frame->focus : std::nullopt };
        const auto ready = [this](const focus_request& request) {
            const window_surface* const surface { anchor_surface(request.surface) };
            if (surface == nullptr || surface->attached() == false || surface->tree() == nullptr)
                return false;
            return request.target == ui_element_id {} || focus_target_ready(*surface->tree(), request.target);
        };
        const focus_request_tracker::step step { focus_tracker_.advance(published, now, ready) };

        if (step.fulfil.has_value())
        {
            const focus_request& request { *step.fulfil };
            window_surface* const surface { anchor_surface(request.surface) };
            // popup은 활성화를 받지 않는 표면이다 (`WS_EX_NOACTIVATE`).
            if (request.activate && surface != nullptr && find_popup(request.surface) == nullptr)
                bring_window_forward(surface->window());
            if (request.target != ui_element_id {})
                host_->post_raw_input(access_focus_event { request.target, request.surface, now });
        }

        if (frame != nullptr && frame->focus_report != nullptr)
            for (const focus_request_tracker::report& report : step.reports)
            {
                try
                {
                    if (app_message message { frame->focus_report(report.id, report.outcome) }; message.empty() == false)
                        host_->post_app_message(std::move(message));
                }
                catch (...)
                {
                    report_runtime_error(u8"The focus report factory threw an exception.");
                }
            }

        KillTimer(window_, focus_request_timer_id);
        if (const std::optional<std::chrono::steady_clock::time_point> deadline { focus_tracker_.deadline() }; deadline.has_value())
        {
            const auto remaining { std::chrono::ceil<std::chrono::milliseconds>(*deadline - now).count() };
            SetTimer(window_, focus_request_timer_id, static_cast<UINT>(std::max<long long>(remaining, USER_TIMER_MINIMUM)), nullptr);
        }
    }

    // 첫째이면 주 창에 이름 표식을 건다. 둘째 인스턴스가 이 표식으로 첫째의 주 창을 찾는다 (single-instance-args-design.md).
    //  - 표식이 서면 받을 준비가 된 것이다: 단일 인스턴스가 첫째이고 host와 delegate가 있다. 아니면 걸지 않아 보내는 쪽이 `not_found`를 본다.
    //  - 낮은 권한 프로세스가 보낸 인자는 앱이 허락한 경우에만 받는다 (UIPI).
    void application_window::publish_instance_mark()
    {
        if (environment_.instance == nullptr || environment_.instance->primary() == false || host_ == nullptr || environment_.delegate == nullptr)
            return;
        std::optional<std::wstring> property { instance_property_name(environment_.instance->name()) };
        if (property.has_value() == false)
        {
            report_runtime_error(u8"The instance name is empty or longer than 241 UTF-16 code units, so the main window cannot be marked.");
            return;
        }
        if (SetPropW(window_, property->c_str(), reinterpret_cast<HANDLE>(1)) == FALSE)
        {
            report_runtime_error(make_last_error(u8"Failed to mark the main window for the second instance"));
            return;
        }
        instance_property_ = std::move(*property);
        if (environment_.instance_from_lower_integrity)
            allow_instance_message(window_);
    }

    // 표식을 지운다. host를 거두기 직전에 부른다 (WM_CLOSE·WM_ENDSESSION·WM_DESTROY).
    //  - 닫기를 앱이 막아 창이 남으면 지우지 않아 표식도 남는다.
    void application_window::clear_instance_mark() noexcept
    {
        if (instance_property_.empty())
            return;
        static_cast<void>(RemovePropW(window_, instance_property_.c_str()));
        instance_property_.clear();
    }

    // 둘째가 보낸 WM_COPYDATA를 읽어 앱에 건넨다. 앱이 받았으면 TRUE다. 모양이 맞지 않거나 앱이 받지 않았으면 FALSE다.
    //  - `lpData`는 이 호출 안에서만 유효해 그 안에서 `instance_arguments`로 옮긴다.
    //  - 앞으로 세우기는 콜백이 true를 답하든 false를 답하든 같다. 숨은 주 창(`ui_frame::main_hidden`)은 보이게 하지 않는다.
    LRESULT application_window::receive_instance_message(const COPYDATASTRUCT& data)
    {
        if (host_ == nullptr || environment_.delegate == nullptr)
            return FALSE;
        const std::span<const std::byte> bytes { static_cast<const std::byte*>(data.lpData), data.lpData != nullptr ? data.cbData : 0 };
        instance_decode_result message { decode_instance_message(data.dwData, bytes) };
        if (message.ok() == false)
            return FALSE;
        bool accepted { false };
        try
        {
            const app_call_scope call { *this };
            accepted = environment_.delegate->on_instance_arguments(*host_, message.value);
        }
        catch (...)
        {
            report_runtime_error(u8"The instance arguments delegate threw an exception.");
        }
        if (message.activate && IsWindowVisible(window_) != FALSE)
            bring_window_forward(window_);
        return accepted ? TRUE : FALSE;
    }

    // 대기열의 OS 알림 사건을 앱에 낸다 (os-notification-design.md의 "thread"). UI thread에서만 부른다.
    //  - 게시하지 못한 사건은 되돌려 다음 frame 게시(`snapshot_wake_message`) 때 다시 낸다.
    //  - 눌림을 냈으면 보이는 주 창을 앞으로 세운다. 숨은 주 창(`ui_frame::main_hidden`)은 보이게 하지 않는다.
    void application_window::deliver_notification_events()
    {
        if (host_ == nullptr)
            return;
        const auto make = [this](const notification_event& event) { return environment_.delegate != nullptr ? environment_.delegate->make_notification_message(event) : app_message {}; };
        const auto post = [this](app_message message) { return host_->post_app_message_ticketed(std::move(message)); };
        const notification_delivery delivery { luil::deliver_notification_events(notification_events(), make, post) };
        if (delivery.failed_calls > 0)
            report_runtime_error(u8"The notification delegate threw an exception.");
        if (delivery.activated && IsWindowVisible(window_) != FALSE)
            bring_window_forward(window_);
    }
}

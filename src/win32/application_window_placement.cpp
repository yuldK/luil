#include "win32/application_window.h"

#include "host/screen_position.h"
#include "host/window_display_mode.h"
#include "luil/ui/font_scale.h"
#include "win32/window_mode.h"

#include <algorithm>
#include <chrono>
#include <limits>
#include <utility>

namespace luil::win32 {
    // 주 창의 배율이다.
    // 표면과 popup 자리 계산이 같은 값을 봐야 하므로 한 곳에서 바꾼다.
    void application_window::set_dpi(const std::uint32_t dpi) noexcept
    {
        // 표면이 배율 재정의를 적용한다. 주 창의 값은 그 결과를 따른다.
        main_.set_dpi(dpi);
        dpi_ = main_.dpi();
    }

    int application_window::scale_for_dpi(const int value) const noexcept
    {
        return MulDiv(value, static_cast<int>(dpi_), 96);
    }

    // 저장 배치 없이 여는 주 창의 크기와 자리를 정한다. 크기는 창이 뜬 모니터의 배율을 곱한 값이고, 그 모니터의
    // 작업 영역을 넘으면 작업 영역으로 줄인다. 자리가 작업 영역 밖으로 삐져나오면 안으로 민다.
    //  - 작업 영역은 최대화한 창이 서는 사각형이다 (`maximized_window_bounds`). 작업 영역을 꽉 채운 창이 자동
    //    숨김 appbar를 덮지 않는다.
    //  - 그러지 않으면 배율이 높은 화면에서 첫 화면의 오른쪽·아래가 화면 밖과 작업 표시줄 뒤로 나간다.
    //  - 최소 크기가 작업 영역보다 크면 최소 크기를 지키고 왼쪽 위가 작업 영역에 맞는다 (`first_window_area`).
    void application_window::fit_initial_bounds() noexcept
    {
        RECT current {};
        if (GetWindowRect(window_, &current) == FALSE)
            return;
        screen_area bounds { current.left, current.top, current.left + scale_for_dpi(config_.initial_width), current.top + scale_for_dpi(config_.initial_height) };
        MONITORINFO information {};
        information.cbSize = sizeof(information);
        if (GetMonitorInfoW(MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST), &information) != FALSE)
        {
            const RECT available { maximized_window_bounds(information) };
            bounds = first_window_area(bounds, scale_for_dpi(config_.minimum_client_width), scale_for_dpi(config_.minimum_client_height)
                , { available.left, available.top, available.right, available.bottom }
            );
        }
        // 크기와 자리를 한 번에 옮긴다. 나누면 중간 사각형이 옆 모니터에 걸려 배율이 바뀔 수 있다.
        const RECT fitted { bounds.left, bounds.top, bounds.right, bounds.bottom };
        if (EqualRect(&fitted, &current) == FALSE)
            SetWindowPos(window_, nullptr, fitted.left, fitted.top, fitted.right - fitted.left, fitted.bottom - fitted.top, SWP_NOZORDER | SWP_NOACTIVATE);
    }

    // 최소화된 창은 건드리지 않는다. 들어가면 "최소화"가 돌아갈 배치로 갈무리되어 나올 때 창이 최소화되고,
    // 나오면 `SetWindowPlacement`가 사용자가 내려 둔 창을 되살린다.
    //  - frame이 바라는 상태는 되살아난 뒤에 다시 대조한다 (`apply_requested_window_placement`).
    //    한 번뿐인 명령(`window_toggle_fullscreen`)은 그대로 버린다.
    void application_window::change_fullscreen(const bool enter)
    {
        if (main_.fullscreen() == enter || IsIconic(window_) != FALSE)
            return;
        bool changed { false };
        {
            const caption_surface::placement_transition transition { main_ };
            changed = main_.set_fullscreen(enter);
        }
        if (changed)
            post_window_placement();
    }

    // 앱이 주 창을 숨기자고 했는가를 창에 옮긴다 (`ui_frame::main_hidden`). 바뀐 때만 손댄다.
    void application_window::apply_main_visibility()
    {
        const std::shared_ptr<const ui_frame> frame { host_ != nullptr ? host_->acquire_frame() : nullptr };
        const bool hidden { frame != nullptr && frame->main_hidden };
        if (hidden == main_hidden_)
            return;
        main_hidden_ = hidden;
        ShowWindow(window_, hidden ? SW_HIDE : SW_SHOW);
    }

    // 종료 직전·크기 조절 뒤·전체 화면 전환의 창 배치를 앱에 알린다.
    // 최대화·최소화 상태 에서도 `rcNormalPosition`이 복원 크기를 담으므로 그대로 보낸다.
    //  - **전체 화면인 동안은 관측값을 쓸 수 없다.** 들어갈 때의
    //    `SetWindowPos`가 `rcNormalPosition`을 모니터 사각형으로 덮어썼기
    //    때문이다. 그때 알릴 것은 표면이 갈무리해 둔 "돌아갈 자리"이고,
    //    무엇을 고를지는 `placement_to_report`가 정한다 (host/window_display_mode.h).
    void application_window::post_window_placement() noexcept
    {
        if (host_ == nullptr || environment_.delegate == nullptr)
            return;
        // 레이어드 창이 크기 변경을 미뤄 둔 동안 OS의 배치는 아직 옛 값이다. 낸 뒤에 알린다
        // (`layered_placement_presented`).
        if (layered_ && deferred_placements_.empty() == false)
        {
            layered_placement_report_ = true;
            return;
        }
        WINDOWPLACEMENT placement {};
        placement.length = sizeof(placement);
        if (GetWindowPlacement(window_, &placement) == FALSE)
            return;

        window_placement observed {};
        observed.x = placement.rcNormalPosition.left;
        observed.y = placement.rcNormalPosition.top;
        observed.width = placement.rcNormalPosition.right - placement.rcNormalPosition.left;
        observed.height = placement.rcNormalPosition.bottom - placement.rcNormalPosition.top;
        observed.maximized = IsZoomed(window_) != FALSE;
        const window_placement value { placement_to_report(observed, main_.placement_before_fullscreen()) };
        if (value.valid() == false)
            return;
        // delegate는 noexcept가 아니다.
        // 여기서 삼키지 않으면 noexcept 경계가 예외를 즉사로 만든다.
        try
        {
            if (app_message message { environment_.delegate->make_window_placement_message(value) }; message.empty() == false)
                host_->post_app_message(std::move(message));
        }
        catch (...)
        {
            report_runtime_error(u8"The window placement delegate threw an exception.");
        }
    }

    // 끌기 한 걸음이다. 앱이 고친 왼쪽 위만 받는다 (크기는 끌기가 바꾸지 않는다).
    void application_window::constrain_moving_window(RECT& bounds) noexcept
    {
        if (host_ == nullptr || environment_.delegate == nullptr)
            return;
        screen_rect adjusted { bounds.left, bounds.top, bounds.right, bounds.bottom };
        // delegate는 noexcept가 아니다. 던지면 이번 걸음은 OS가 낸 자리를 쓴다.
        try
        {
            const app_call_scope call { *this };
            environment_.delegate->on_window_moving(*host_, adjusted);
        }
        catch (...)
        {
            report_runtime_error(u8"The window moving delegate threw an exception.");
            return;
        }
        const long long width { static_cast<long long>(bounds.right) - bounds.left };
        const long long height { static_cast<long long>(bounds.bottom) - bounds.top };
        // 끝 좌표가 `LONG`을 넘지 않게 자른다.
        const LONG left { static_cast<LONG>(std::min<long long>(adjusted.left, std::numeric_limits<LONG>::max() - width)) };
        const LONG top { static_cast<LONG>(std::min<long long>(adjusted.top, std::numeric_limits<LONG>::max() - height)) };
        bounds = { left, top, static_cast<LONG>(left + width), static_cast<LONG>(top + height) };
    }

    // 앱이 요청한 배치를 한 번만 적용한다.
    // frame마다 창을 옮기지 않도록 게시 번호가 바뀐 경우에만 움직인다.
    void application_window::apply_requested_window_placement()
    {
        if (host_ == nullptr)
            return;
        // **창이 보인 뒤에만 적용한다.** 전체 화면 요청은 스타일과 자리를 함께
        // 바꾸는데, 아직 `ShowWindow`를 지나지 않은 창에 그것을 하면 뒤따르는
        // `ShowWindow(SW_SHOWDEFAULT)`가 그 자리를 다시 잡는다. 게시 번호를
        // 아직 소비하지 않았으므로 다음 게시가 그대로 다시 시도한다.
        if (IsWindowVisible(window_) == FALSE)
            return;
        const std::shared_ptr<const ui_frame> frame { host_->acquire_frame() };
        if (frame == nullptr || frame->main_hidden)
            return;
        placement_waits_for_restore_ = false;
        if (frame->window_placement_revision != applied_window_placement_revision_)
        {
            std::optional<window_placement> requested { frame->window_placement_request };
            if (requested)
                requested->fullscreen = frame->fullscreen.value_or(requested->fullscreen);
            // **최소화된 창을 전체 화면으로 넣는 요청은 미룬다** (`change_fullscreen`의 이유). 게시 번호를
            // 소비하지 않았으므로 창이 되살아난 뒤의 wake가 그대로 다시 시도한다 (`WM_SIZE`).
            //  - 전체 화면이 아닌 요청은 예전처럼 창을 되살리며 적용한다.
            if (requested && requested->fullscreen && IsIconic(window_) != FALSE)
            {
                placement_waits_for_restore_ = true;
                return;
            }
            applied_window_placement_revision_ = frame->window_placement_revision;
            if (requested)
                apply_window_placement(*requested);
        }
        if (frame->fullscreen.has_value() == false || *frame->fullscreen == main_.fullscreen())
            return;
        if (IsIconic(window_) != FALSE)
        {
            placement_waits_for_restore_ = true;
            return;
        }
        change_fullscreen(*frame->fullscreen);
    }

    // 앱이 frame에 실은 주 창의 층을 옮긴다 (`ui_frame::topmost`). 빈 값이면 손대지 않는다.
    //  - **앱이 바꾼 값만 옮긴다.** 같은 값을 매 frame 실어도 창을 다시 옮기지 않아, 밖에서 바꾼 층과 다투지 않는다.
    //  - 소유된 창(소유된 보조 창, 주 창에 앵커한 popup)은 OS가 함께 옮긴다. 독립 창은 따라가지 않는다.
    //  - 숨기거나 최소화한 창에도 건다. 다시 보일 때 그 층에 선다.
    void application_window::apply_requested_topmost()
    {
        if (host_ == nullptr)
            return;
        const std::shared_ptr<const ui_frame> frame { host_->acquire_frame() };
        if (frame == nullptr || frame->topmost.has_value() == false || *frame->topmost == applied_topmost_)
            return;
        if (SetWindowPos(window_, *frame->topmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE) == FALSE)
        {
            report_error(u8"Failed to change whether the main window stays on top.");
            return;
        }
        applied_topmost_ = *frame->topmost;
    }

    void application_window::apply_window_placement(const window_placement& requested)
    {
        // 너무 작은 값은 창을 사실상 못 쓰게 만든다.
        // 저장이 깨진 경우의 방어다.
        if (requested.valid() == false || requested.width < scale_for_dpi(config_.minimum_client_width) || requested.height < scale_for_dpi(config_.minimum_client_height))
            return;
        // 좌표에 크기를 더한 끝이 화면 좌표 범위를 넘는 값도 깨진 저장이다.
        // 아래 int 덧셈이 넘치면 화면 밖 검사에 닿기 전에 미정의 동작이라
        // 그 전에 거른다 (작은 값과 같은 방식으로 요청을 무시한다).
        if (placement_in_screen_range(requested) == false)
            return;

        RECT bounds {
            requested.x,
            requested.y,
            requested.x + requested.width,
            requested.y + requested.height,
        };
        WINDOWPLACEMENT placement {};
        placement.length = sizeof(placement);
        if (GetWindowPlacement(window_, &placement) == FALSE)
            return;
        // 모니터 구성이 바뀌어 저장된 위치가 화면 밖이면 크기만 적용한다.
        if (MonitorFromRect(&bounds, MONITOR_DEFAULTTONULL) == nullptr)
        {
            // 자리는 지금의 복원 자리다. `rcNormalPosition`은 작업 영역 좌표라 `GetWindowRect`의 화면 좌표를 넣으면
            // 작업 영역의 원점만큼 밀리고, 확대한 창에서는 복원 자리를 확대 사각형의 것으로 덮는다. 전체 화면에서는
            // 지금 배치가 모니터 사각형이라 갈무리해 둔 돌아갈 자리를 본다.
            POINT origin { placement.rcNormalPosition.left, placement.rcNormalPosition.top };
            if (const std::optional<window_placement> restore { main_.placement_before_fullscreen() }; restore.has_value())
                origin = { restore->x, restore->y };
            // 물러선 자리에도 같은 덧셈이 있다 — 그 자리 기준으로 다시 거른다.
            if (placement_in_screen_range(window_placement { origin.x, origin.y, requested.width, requested.height }) == false)
                return;
            bounds = { origin.x, origin.y, origin.x + requested.width, origin.y + requested.height };
        }

        const bool was_fullscreen { main_.fullscreen() };
        placement.rcNormalPosition = bounds;
        placement.showCmd = requested.maximized ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
        {
            // 전환 중의 중간 배치는 내지 않고, 범위가 끝난 뒤 최종 배치를 한 번 알린다.
            const caption_surface::placement_transition transition { main_ };
            if (requested.fullscreen)
            {
                static_cast<void>(main_.set_fullscreen(true));
                main_.set_fullscreen_restore(placement);
            }
            else if (was_fullscreen)
            {
                main_.set_fullscreen_restore(placement);
                static_cast<void>(main_.set_fullscreen(false));
            }
            else
                static_cast<void>(SetWindowPlacement(window_, &placement));
        }
        post_window_placement();
    }

    app_message application_window::make_window_metrics_message() noexcept
    {
        if (environment_.delegate == nullptr)
            return {};
        // 레이어드 창이 크기 변경을 미뤄 둔 동안 배치할 크기는 지금 창이 아니라 가장 새 미룬 배치다.
        //  - 배율 변경이 그 예다. 새 배율과 새 크기를 함께 알려야 그 크기의 tree가 온다.
        float width { 0.0f };
        float height { 0.0f };
        if (const std::optional<screen_bounds> latest { layered_ ? deferred_placements_.latest() : std::nullopt }; latest.has_value())
        {
            width = static_cast<float>(latest->width);
            height = static_cast<float>(latest->height);
        }
        else
        {
            RECT client_rectangle {};
            if (GetClientRect(window_, &client_rectangle) == FALSE)
                return {};
            width = static_cast<float>(client_rectangle.right - client_rectangle.left);
            height = static_cast<float>(client_rectangle.bottom - client_rectangle.top);
        }
        const float scale { static_cast<float>(dpi_) / 96.0f };
        // delegate는 noexcept가 아니다 (`post_window_placement`와 같은 이유).
        try
        {
            window_metrics metrics { make_window_metrics(width, height, scale) };
            metrics.reduce_motion = system_.reduce_motion;
            // 시스템이 키운 글자의 배율이다 (Android와 같은 대표값 — `scaled_font_size`가 실제 크기를 답한다).
            metrics.text_scale = scaled_font_size(12.0f) / 12.0f;
            return environment_.delegate->make_metrics_message(metrics);
        }
        catch (...)
        {
            report_runtime_error(u8"The window metrics delegate threw an exception.");
        }
        return {};
    }

    void application_window::post_window_metrics() noexcept
    {
        if (host_ == nullptr)
            return;
        if (app_message message { make_window_metrics_message() }; message.empty() == false)
            host_->post_app_message(std::move(message));
    }

    // 크기가 바뀌는 배치를 미룬다 (레이어드 창, layered-presentation-design.md).
    //
    // 일반 창은 OS가 크기를 바로 바꾸고, 다음 합성은 새 창 영역에 이전 frame을 왼쪽 위에 붙여 보인다 — 위·왼쪽
    // 끝이 움직이면 아래·오른쪽에 붙은 내용이 한 합성 동안 제자리를 벗어난다. 그래서 여기서 위치·크기 변경을
    // 걷어 내고(`SWP_NOSIZE | SWP_NOMOVE`) 그 크기를 앱에 알린 뒤, 그 크기로 배치한 tree가 오면 그 frame과 함께
    // `UpdateLayeredWindow` 한 번으로 낸다 (`main_surface::begin_frame`).
    //  - 사용자의 테두리 끌기, 최대화·복원, 배율 변경, 전체 화면 전환, 앱의 배치 요청이 모두 이 메시지를 지난다.
    //    시스템 크기 조절 루프는 창의 실제 크기가 아니라 처음 사각형과 마우스 변위로 다음 사각형을 셈하므로,
    //    걷어 내도 끌기가 어긋나지 않는다.
    //  - 크기가 화면의 frame과 같으면(자리만 옮기기, 최소화에서 되살리기) 그대로 둔다. 화면의 그림이 이미 맞다.
    //    다만 앞서 미룬 배치가 있으면 그 뒤에 줄을 세운다. 먼저 나가면 순서가 뒤집힌다.
    void application_window::defer_layered_placement(WINDOWPOS& position)
    {
        if (host_ == nullptr || IsWindowVisible(window_) == FALSE || IsIconic(window_) != FALSE)
            return;
        if ((position.flags & SWP_NOSIZE) != 0 && (position.flags & SWP_NOMOVE) != 0)
            return;

        RECT current {};
        if (GetWindowRect(window_, &current) == FALSE)
            return;
        const screen_bounds base {
            deferred_placements_.latest().value_or(screen_bounds { current.left, current.top, current.right - current.left, current.bottom - current.top }),
        };
        const screen_bounds target {
            (position.flags & SWP_NOMOVE) != 0 ? base.x : position.x,
            (position.flags & SWP_NOMOVE) != 0 ? base.y : position.y,
            (position.flags & SWP_NOSIZE) != 0 ? base.width : position.cx,
            (position.flags & SWP_NOSIZE) != 0 ? base.height : position.cy,
        };
        const SIZE shown { layered_frame_size_.value_or(SIZE { base.width, base.height }) };
        const bool resized { deferred_placements_.empty() ? target.width != shown.cx || target.height != shown.cy : target.width != base.width || target.height != base.height };
        if (deferred_placements_.empty() && resized == false)
            return;

        main_.queue_placement_report();
        position.flags |= SWP_NOSIZE | SWP_NOMOVE;
        const auto now { std::chrono::steady_clock::now() };
        if (resized)
        {
            // 크기가 바뀌면 popup의 닫힘 계기다 (`WM_SIZE`와 같다). 창 크기는 아직 옛 값이라 여기서 부른다.
            static_cast<void>(dismiss_popups(popup_dismiss_reason::surface_resized));
            // 쌓은 뒤에 알린다 — metrics는 가장 새 미룬 배치의 크기를 싣는다. 표는 그다음에 붙인다.
            deferred_placements_.push(target, 0, now);
            const std::uint64_t ticket { post_layered_window_metrics() };
            deferred_placements_.set_latest_ticket(ticket);
        }
        else
            deferred_placements_.push_move(target, now);
        arm_layered_placement_timer();
        // 기다릴 tree가 없으면(앱이 크기를 받지 않는다) 다음 그리기가 바로 낸다.
        InvalidateRect(window_, nullptr, FALSE);
    }

    // 미룬 배치의 크기로 metrics를 알리고 그 메시지의 표를 돌려준다. 알리지 못했으면 0이다.
    std::uint64_t application_window::post_layered_window_metrics() noexcept
    {
        if (app_message message { make_window_metrics_message() }; message.empty() == false)
            return host_->post_app_message_ticketed(std::move(message));
        return 0;
    }

    void application_window::arm_layered_placement_timer() noexcept
    {
        const std::optional<std::chrono::steady_clock::time_point> deadline { deferred_placements_.deadline(layered_placement_timeout) };
        if (deadline.has_value() == false)
            return;
        const long long remaining { std::chrono::duration_cast<std::chrono::milliseconds>(*deadline - std::chrono::steady_clock::now()).count() };
        SetTimer(window_, layered_placement_timer_id, static_cast<UINT>(std::max<long long>(remaining + 1, USER_TIMER_MINIMUM)), nullptr);
    }

    std::optional<screen_bounds> application_window::take_layered_placement(const std::uint64_t tree_ticket)
    {
        return deferred_placements_.take_ready(tree_ticket, std::chrono::steady_clock::now(), layered_placement_timeout);
    }

    // `UpdateLayeredWindow`는 위치·크기를 바꿔도 `WM_WINDOWPOSCHANGED`·`WM_SIZE`·`WM_MOVE`를 보내지 않는다
    // (실측). 그 메시지들이 하던 뒤처리를 여기서 한다. 렌더러 크기와 metrics는 이미 새 값이다.
    void application_window::layered_placement_presented(const screen_bounds& previous, const screen_bounds& bounds)
    {
        layered_frame_size_ = SIZE { bounds.width, bounds.height };
        if (previous.x != bounds.x || previous.y != bounds.y)
            surface_moved(main_.id());
        if (deferred_placements_.empty() == false)
            return;
        KillTimer(window_, layered_placement_timer_id);
        if (std::exchange(layered_placement_report_, false))
            post_window_placement();
    }
}

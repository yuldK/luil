#include "win32/application_window.h"

#include <chrono>
#include <cmath>
#include <utility>

namespace luil::win32 {
    namespace {
        // 현재 이하의 시각을 예고한 표면의 지연이다. 회전 표시의 16ms 미래 예고는 여유 15ms를 더한 31ms다.
        constexpr std::chrono::milliseconds continuous_repaint_interval { 33 };
    }

    // 무엇을 다시 그릴지 고르는 규칙은 `surface_invalidate.h`의 순수 함수
    // 둘이 정하고, 여기 남는 것은 그 답을 창에 옮기는 일이다 (rendering.md).

    // 표면 id 목록을 다시 그릴 대상으로 표시한다.
    // 빈 id는 주 창이고, 이미 사라진 표면의 id는 조용히 지나간다 —
    // timer가 기억해 둔 목록은 그 사이의 대조보다 낡을 수 있다.
    void application_window::invalidate_surfaces(const std::vector<std::u8string>& surfaces) noexcept
    {
        for (const std::u8string& id : surfaces)
        {
            if (id.empty())
            {
                InvalidateRect(window_, nullptr, FALSE);
                continue;
            }
            if (const popup_surface* const popup { find_popup(id) }; popup != nullptr)
            {
                InvalidateRect(popup->window(), nullptr, FALSE);
                continue;
            }
            if (const secondary_surface* const secondary { find_secondary(id) }; secondary != nullptr)
            {
                InvalidateRect(secondary->window(), nullptr, FALSE);
                continue;
            }
            if (const docked_surface* const docked { find_docked(id) }; docked != nullptr)
                InvalidateRect(docked->window(), nullptr, FALSE);
        }
    }

    // 살아 있는 표면을 모두 다시 그린다.
    // OS가 팔레트·글꼴 해석을 통째로 바꿨을 때의 길이다.
    void application_window::invalidate_all_surfaces() const noexcept
    {
        InvalidateRect(window_, nullptr, FALSE);
        invalidate_popups();
        invalidate_windows();
        for (const std::unique_ptr<docked_surface>& docked : docks_)
            InvalidateRect(docked->window(), nullptr, FALSE);
    }

    void application_window::invalidate_popups() const noexcept
    {
        for (const std::unique_ptr<popup_surface>& popup : popups_)
            InvalidateRect(popup->window(), nullptr, FALSE);
    }

    void application_window::invalidate_windows() const noexcept
    {
        for (const std::unique_ptr<secondary_surface>& secondary : windows_)
            InvalidateRect(secondary->window(), nullptr, FALSE);
    }

    // 주 창이 지금 그리는 tree와 이 게시가 실은 tree다.
    // 주 tree는 표면이 그릴 때 집으므로(`main_surface::prepare_frame`)
    // 목록 대조가 없다 — 다른 표면과 **같은 규칙**으로 견주기만 한다.
    surface_content application_window::main_surface_content()
    {
        const std::shared_ptr<const ui_tree> posted { host_ != nullptr ? host_->acquire_ui_tree() : nullptr };
        return surface_content { main_.id(), main_.tree(), posted.get() };
    }

    // 이 게시가 모든 표면의 그림을 바꾸는지 판정한다.
    // frame과 interaction slot은 같은 wake 신호를 사용하므로 마지막 게시본과 비교한다.
    // interaction 또는 appearance가 바뀌면 모든 표면을 무효화한다.
    // 두 비교는 마지막 값을 각각 갱신하므로 단축 평가 없이 모두 실행해야 한다.
    // 발행본이 같으면 같은 element 안의 포인터 이동만으로는 다시 그리지 않는다.
    bool application_window::posting_changes_every_surface()
    {
        if (host_ == nullptr)
            return false;
        bool changed { false };
        if (interaction_snapshot interaction { host_->acquire_interaction() }; interaction != last_interaction_)
        {
            last_interaction_ = std::move(interaction);
            changed = true;
        }
        const std::shared_ptr<const ui_frame> frame { host_->acquire_frame() };
        if (frame != nullptr && (frame->appearance != last_appearance_ || frame->fonts != last_fonts_))
        {
            last_appearance_ = frame->appearance;
            last_fonts_ = frame->fonts;
            changed = true;
        }
        return changed;
    }

    // 보이는 표면이 하나라도 있는가 (시간 예고의 사슬을 이을지).
    //  - 주 창이 최소화되면 소유된 보조 창도 숨는다. 독립 창은 따로 보인다.
    bool application_window::any_surface_showing() const noexcept
    {
        if (IsWindowVisible(window_) != FALSE && IsIconic(window_) == FALSE)
            return true;
        for (const std::unique_ptr<secondary_surface>& secondary : windows_)
            if (const HWND handle { secondary->window() }; handle != nullptr && IsWindowVisible(handle) != FALSE && IsIconic(handle) == FALSE)
                return true;
        // 주 창을 숨기고 도킹 표면만으로 도는 위젯 앱이 있다.
        for (const std::unique_ptr<docked_surface>& docked : docks_)
            if (const HWND handle { docked->window() }; handle != nullptr && IsWindowVisible(handle) != FALSE)
                return true;
        return false;
    }

    // 주 tree와 popup·보조 창 tree들이 next_update로 예고한 시각 중 가장 이른 것에 timer 하나를 건다.
    // caret 깜빡임·tooltip 지연·토스트 흐려짐·회전 표시가 전부 이 경로 하나로 모인다.
    //  - 위상이 각 element의 기준 시각(초점·hover·표시 시각)에서 나오므로
    //    render가 몇 번 겹쳐도 뒤집힘·넘어감 시점은 같다.
    // 예고가 없으면 timer를 꺼 평소 재그리기 비용을 0으로 되돌린다.
    void application_window::schedule_update_repaint(const std::u8string& surface, const interaction_snapshot& interaction) noexcept
    {
        arm_update_timer(&surface, &interaction);
    }

    // 예고를 모아 timer 하나를 걸고 **그때 깨울 표면을 기억한다**.
    // 그 기억이 이 묶음의 핵심이다 — 없으면 보조 창 하나의 회전 표시가
    // 모든 창을 같은 주기로 끌고 간다 (rendering.md).
    //  - `caller`가 nullptr이면 부르는 표면이 없다 (WM_TIMER의 되걸기).
    //    그때는 모든 표면이 발행본을 자기 것으로 거른 값으로 답한다.
    void application_window::arm_update_timer(const std::u8string* const caller, const interaction_snapshot* const interaction) noexcept
    {
        const update_context context { .now = std::chrono::steady_clock::now(), .reduce_motion = system_.reduce_motion };
        std::vector<surface_update_deadline> deadlines {};
        deadlines.reserve(1 + popups_.size() + windows_.size());
        // 부르는 표면의 것은 이미 손에 있다 (거기에만 caption hover가 얹혀
        // 있어 caption tooltip의 지연 시각이 여기서 나온다). 나머지 표면에는
        // 거르기 전 발행본을 그 표면의 것으로 걸러 준다 — 부르는 표면의
        // 것을 그대로 주면 그 표면에서 난 초점·hover가 이미 지워져 있어
        // popup 안 caret이 깜빡일 시각을 아무도 예고하지 않는다
        // (multi-window-design.md).
        //  - 발행본은 **남의 표면이 실제로 있을 때만** 집는다. 이 함수는
        //    표면을 그릴 때마다 돌고 스냅샷 하나는 문자열 넷과 끌기 payload
        //    (파일 목록)를 실은 값이라, 창이 하나뿐인 앱에서 매 frame 한 벌을
        //    더 복사하게 둘 이유가 없다. `noexcept` 안의 할당도 그만큼 준다.
        //    되걸기(`caller`가 nullptr)에는 부르는 표면이 없어 첫 표면부터
        //    발행본을 집는다 — 그 길은 render마다가 아니라 tick마다다.
        std::optional<interaction_snapshot> published {};
        const auto ask = [&](const ui_tree* const tree, const std::u8string& id) {
            if (tree == nullptr)
                return;
            if (caller != nullptr && id == *caller)
            {
                deadlines.push_back(surface_update_deadline { id, tree->next_update(context, *interaction) });
                return;
            }
            if (published.has_value() == false)
                published = host_ != nullptr ? host_->acquire_interaction() : (interaction != nullptr ? *interaction : interaction_snapshot {});
            std::optional<std::chrono::steady_clock::time_point> next { tree->next_update(context, interaction_for_surface(*published, id)) };
            // 부르는 표면이 아닌 것에는 **그 표면만 아는 상태가 빠져 있다.**
            // caption hover는 비클라이언트 메시지로만 와 발행본에 실리지
            // 않으므로 여기서는 되살릴 수 없다. 그 표면이 스스로 답했던 시각을
            // 잊으면, 다른 표면이 애니메이션 중인 동안 그 표면은 다시 그려지지
            // 않아 예고를 다시 낼 기회조차 없다 — **caption tooltip이 영영 뜨지
            // 않는 길**이 그것이다. 아직 지나지 않은 이전 예고를 잇는다.
            //  - 틀려도 방향은 더 그리는 쪽이고, 그 표면이 그려지는 순간
            //    자기 상호작용으로 답한 값이 이것을 덮는다.
            for (const surface_update_deadline& remembered : remembered_deadlines_)
            {
                if (remembered.surface != id || remembered.next.has_value() == false || *remembered.next <= context.now)
                    continue;
                if (next.has_value() == false || *remembered.next < *next)
                    next = remembered.next;
            }
            deadlines.push_back(surface_update_deadline { id, next });
        };
        ask(main_.tree(), main_.id());
        for (const std::unique_ptr<popup_surface>& popup : popups_)
            ask(popup->tree(), popup->id());
        for (const std::unique_ptr<secondary_surface>& secondary : windows_)
            ask(secondary->tree(), secondary->id());
        for (const std::unique_ptr<docked_surface>& docked : docks_)
            ask(docked->tree(), docked->id());

        update_timer_plan plan { plan_update_timer(deadlines, context.now, continuous_repaint_interval) };
        timer_wake_ = std::move(plan.wake);
        // 다음 되걸기가 이을 수 있게 이번 답을 남긴다.
        // 사라진 표면의 것은 목록이 살아 있는 표면으로 다시 세워지며 빠진다.
        remembered_deadlines_ = std::move(deadlines);
        if (plan.armed == false)
        {
            update_timer_armed_ = false;
            KillTimer(window_, update_timer_id);
            return;
        }
        // armed는 SetTimer가 실제로 선 뒤에만 참이다.
        // 실패하면 거짓으로 남아 snapshot wake의 가드가 다음 게시에서
        // 다시 시도한다 — 실패를 참으로 적으면 그 가드가 재장전을 건너뛴다.
        update_timer_armed_ = SetTimer(window_, update_timer_id, plan.delay_milliseconds, nullptr) != 0;
    }

    // 마우스를 잡은 표면(있으면 하나)의 커서를 지금 상호작용으로 맞춘다.
    void application_window::refresh_captured_cursors()
    {
        main_.refresh_captured_cursor();
        for (const std::unique_ptr<secondary_surface>& window : windows_)
            window->refresh_captured_cursor();
        for (const std::unique_ptr<docked_surface>& docked : docks_)
            docked->refresh_captured_cursor();
        for (const std::unique_ptr<popup_surface>& popup : popups_)
            popup->refresh_captured_cursor();
    }

    // Ctrl만 누르고 떼어 편집 칸 링크 위의 모양이 바뀌었으면 포인터 밑 표면의 커서를 맞춘다.
    //  - 바뀐 발행본에서만 맞춘다. 포인터가 움직일 때는 `WM_SETCURSOR`가 이미 맞춘다.
    void application_window::refresh_control_cursors()
    {
        if (last_interaction_.pointer_control == cursor_control_)
            return;
        cursor_control_ = last_interaction_.pointer_control;
        main_.refresh_hover_cursor();
        for (const std::unique_ptr<secondary_surface>& window : windows_)
            window->refresh_hover_cursor();
        for (const std::unique_ptr<docked_surface>& docked : docks_)
            docked->refresh_hover_cursor();
        for (const std::unique_ptr<popup_surface>& popup : popups_)
            popup->refresh_hover_cursor();
    }

    // 창 밖으로 끌고 나간 내부 끌기면 화면 위에 그 그림을 세우고, 아니면 거둔다.
    //  - 그림은 출발 쪽이 자기 그림을 그리지 않는 끌기(`custom_visual`이 아닌 것)에만 선다.
    //  - 자리는 발행본의 끄는 자리다. 창 밖이면 그 좌표가 출발 창 client 기준이라 그 창으로 화면에 옮긴다 —
    //    마우스 커서를 읽으면 펜·손가락으로 끄는 동안 그림이 엉뚱한 자리에 선다.
    void application_window::update_drag_ghost()
    {
        if (host_ == nullptr)
        {
            drag_ghost_.hide();
            return;
        }
        const interaction_snapshot published { host_->acquire_interaction() };
        const bool detached { published.drag.has_value() && published.drag->outside && published.drag->payload.external() == false && published.drag->payload.custom_visual == false };
        const window_surface* const origin { detached ? surface_by_id(published.drag->surface) : nullptr };
        POINT cursor { detached ? static_cast<LONG>(std::lround(published.drag->x)) : 0, detached ? static_cast<LONG>(std::lround(published.drag->y)) : 0 };
        if (origin == nullptr || origin->window() == nullptr || ClientToScreen(origin->window(), &cursor) == FALSE)
        {
            drag_ghost_.hide();
            return;
        }
        frame_state appearance {};
        const std::shared_ptr<const ui_frame> frame { host_->acquire_frame() };
        const sk_sp<SkTypeface> code { apply_frame_appearance(appearance, frame.get()) };
        drag_ghost_.show(instance_, published.drag->payload, appearance, cursor);
    }
}

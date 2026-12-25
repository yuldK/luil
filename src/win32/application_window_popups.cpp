#include "win32/application_window.h"

#include "win32/dpi_scale.h"

#include <algorithm>
#include <utility>

namespace luil::win32 {
    // frame의 popup 목록이 곧 상태다: 실리면 창이 생기고 빠지면 사라진다.
    // 표면 자체(입력·커서·그리기)는 `popup_surface`가 맡고,
    // 여기 남는 것은 목록 대조와 창 수명이다 (win32-surface-design.md).

    // popup 창 클래스는 모양마다 하나다. 그림자(`CS_DROPSHADOW`)가 창 클래스의 스타일이라 popup마다 고를 수
    // 없으므로 클래스를 나눈다 (popup-overlay-design.md).
    //  - 직각 창: 그림자는 OS의 것이다 (메뉴·tooltip이 쓰는 그 그림자). popup은 자기 창이라 우리가 그린 것은 창
    //    밖으로 드리울 수 없고, 창 클래스의 drop shadow가 창 둘레에 그것을 얹는다.
    //  - 둥근 창: drop shadow를 쓰지 않는다. 둥글게 잘린 창 밑에 사각 그림자가 깔린다. DWM이 같은 모양의
    //    그림자를 얹는다.
    const std::wstring* application_window::ensure_popup_class(const bool rounded)
    {
        if (rounded)
            return rounded_popup_class_.ensure(instance_, surface_class_name(config_.class_name, surface_class_kind::rounded_popup), CS_HREDRAW | CS_VREDRAW, &popup_surface::static_procedure);
        return popup_class_.ensure(instance_, surface_class_name(config_.class_name, surface_class_kind::popup), CS_HREDRAW | CS_VREDRAW | CS_DROPSHADOW, &popup_surface::static_procedure);
    }

    // frame의 스타일과 OS 지원으로 popup 하나의 모양을 푼다 (host의 `resolve_popup_shape_for`).
    popup_shape application_window::popup_shape_for(const ui_frame& frame, const ui_popup& popup) const noexcept
    {
        return resolve_popup_shape_for(frame, popup, rounded_popups());
    }

    // frame의 popup 목록과 살아 있는 창을 대조해 만들고·옮기고·없앤다.
    // 대조를 마친 표면들이 지금 무엇을 그리고 있고 이 frame이 무엇을 실었는지
    // 함께 돌려준다 — 다시 그릴 대상을 고르는 것은 부른 쪽이다 (rendering.md).
    // 사라지는 popup에 붙은 것들의 닫힘 동작은 `dismissals`에 담는다. 부른 쪽이 자기 일을 마친 뒤에 배분한다
    // (`dispatch_popup_dismissals`).
    std::vector<surface_content> application_window::synchronize_popups(std::vector<input_action>& dismissals)
    {
        // 주 창과 함께 파괴된 표면을 먼저 걷어낸다.
        // 표면은 자기 procedure 안에서 자기를 지울 수 없어 창만 놓고 남아 있다.
        std::erase_if(popups_, [](const std::unique_ptr<popup_surface>& popup) { return popup->attached() == false; });

        std::shared_ptr<const ui_frame> frame {};
        if (host_ != nullptr)
            frame = host_->acquire_frame();
        const std::uint64_t frame_ticket { host_ != nullptr ? host_->acquired_frame_ticket() : 0 };
        // 원격 연결이 붙고 떨어지면 둥근 모서리를 쓸 수 있는지가 바뀐다. popup을 대조할 때마다 다시 본다.
        publish_platform();

        std::vector<popup_placement> alive {};
        alive.reserve(popups_.size());
        for (const std::unique_ptr<popup_surface>& popup : popups_)
            alive.push_back(popup->placement());

        // 원하는 목록은 frame의 popup을 물리 픽셀로 옮긴 것이다.
        // 배율은 앵커 표면의 것이고, 앵커가 아직 없는 popup은 뺀다.
        std::vector<popup_placement> wanted {};
        std::vector<const ui_popup*> sources {};
        // 그 popup을 그릴 배율이다 (사슬 뿌리 표면의 DPI). 앵커가 다른 배율의 모니터로 옮기면 살아 있는 popup도 따른다.
        std::vector<std::uint32_t> wanted_dpi {};
        if (frame != nullptr)
        {
            std::vector<popup_placement> logical {};
            for (const auto& popup : frame->popups)
                logical.push_back({ popup.id, 0, 0, popup.width > 0.0f ? 1 : 0, popup.height > 0.0f ? 1 : 0, popup.anchor });
            std::vector<std::u8string> roots { u8"" };
            for (const auto& secondary : windows_)
                roots.push_back(secondary->id());
            for (const auto& docked : docks_)
                roots.push_back(docked->id());
            for (const auto index : order_popup_placements(logical, roots))
            {
                const ui_popup& popup { frame->popups[index] };
                std::u8string root { popup.anchor };
                for (std::size_t depth { 0 }; depth < logical.size(); ++depth)
                {
                    const auto parent { std::find_if(logical.begin(), logical.end(), [&root](const auto& item) { return item.id == root; }) };
                    if (parent == logical.end())
                        break;
                    root = parent->anchor;
                }
                const window_surface* const anchor { anchor_surface(root) };
                if (anchor == nullptr)
                    continue;
                const float scale { dpi_scale(anchor->dpi()) };
                wanted.push_back({ popup.id, scaled_pixels(popup.x, scale), scaled_pixels(popup.y, scale),
                    scaled_pixels(popup.width, scale), scaled_pixels(popup.height, scale), popup.anchor, popup_shape_for(*frame, popup).rounded(), popup.transparent
                });
                sources.push_back(&popup);
                wanted_dpi.push_back(anchor->dpi());
            }
        }

        // frame이 더 싣지 않는 실패 기록은 잊는다.
        std::erase_if(failed_popups_, [&wanted](const std::u8string& id) {
            for (const popup_placement& placement : wanted)
                if (placement.id == id)
                    return false;
            return true;
        });

        const popup_reconcile_result plan { reconcile_popups(alive, wanted) };
        for (const auto& removed : plan.destroy)
            for (const auto& child : popups_)
                if (child->id() != removed && anchored_popup(removed, child->id()) != nullptr)
                    collect_popup_dismiss(*child, popup_dismiss_reason::anchor_closed, dismissals);
        for (auto position { plan.destroy.rbegin() }; position != plan.destroy.rend(); ++position)
            destroy_popup(*position, dismissals);
        for (const std::size_t index : plan.move)
            move_popup(wanted[index]);
        // 이번 대조에서 만들어진 popup이다.
        // 그릴 것이 통째로 새것이라 아래에서 `current`를 비워 반드시 목록에
        // 들게 한다 — `ShowWindow`의 첫 그리기에 기대지 않는다.
        std::vector<std::u8string> created {};
        for (const std::size_t index : plan.create)
        {
            // 만들다 실패한 popup은 다시 시도하지 않는다.
            if (std::find(failed_popups_.begin(), failed_popups_.end(), wanted[index].id) != failed_popups_.end())
                continue;
            if (anchor_surface(wanted[index].anchor) == nullptr)
                continue;
            create_popup(wanted[index], *sources[index], popup_shape_for(*frame, *sources[index]));
            if (find_popup(wanted[index].id) != nullptr)
                created.push_back(wanted[index].id);
        }

        std::vector<surface_content> contents {};
        if (frame == nullptr)
            return contents;
        contents.reserve(frame->popups.size());
        for (const ui_popup& popup : frame->popups)
        {
            popup_surface* const alive_popup { find_popup(popup.id) };
            if (alive_popup == nullptr)
                continue;
            const bool fresh { std::find(created.begin(), created.end(), popup.id) != created.end() };
            // **adopt보다 먼저 견준다.** adopt가 새 tree를 표면에 옮겨 담고
            // 나면 무엇이 달라졌는지 견줄 것이 남지 않는다.
            contents.push_back(surface_content { popup.id, fresh ? nullptr : alive_popup->tree(), popup.tree.get() });
            // 새 frame이 popup을 계속 실었다는 것은 앱이 상태를 유지하기로 했다는 뜻이다.
            // adopt는 tree 말고도 닫힘 factory와 빗장을 갱신하므로 판정과 무관하게 부른다.
            static_cast<void>(alive_popup->adopt(popup, popup_shape_for(*frame, popup)));
            alive_popup->set_tree_ticket(frame_ticket);
            // 앵커가 다른 배율의 모니터로 옮겼으면 popup도 그 배율로 그린다. 물리 자리·크기는 위의 대조가 새 배율로 옮겼다.
            if (const auto found { std::find_if(wanted.begin(), wanted.end(), [&popup](const popup_placement& item) { return item.id == popup.id; }) };
                found != wanted.end())
                if (const std::uint32_t dpi { wanted_dpi[static_cast<std::size_t>(found - wanted.begin())] }; alive_popup->dpi() != dpi)
                {
                    alive_popup->set_dpi(dpi);
                    InvalidateRect(alive_popup->window(), nullptr, FALSE);
                }
            report_popup_metrics(*alive_popup);
            report_popup_placement(*alive_popup);
        }
        return contents;
    }

    popup_surface* application_window::find_popup(const std::u8string& id)
    {
        for (const std::unique_ptr<popup_surface>& popup : popups_)
            if (popup->id() == id)
                return popup.get();
        return nullptr;
    }

    const window_surface* application_window::anchored_popup(const std::u8string& anchor, const std::u8string& id) const noexcept
    {
        if (id.empty())
            return nullptr;
        for (const auto& popup : popups_)
        {
            if (popup->id() != id)
                continue;
            const std::u8string* current { &popup->anchor() };
            for (std::size_t depth { 0 }; depth < popups_.size(); ++depth)
            {
                if (*current == anchor)
                    return popup.get();
                const auto parent { std::find_if(popups_.begin(), popups_.end(), [current](const auto& item) { return item->id() == *current; }) };
                if (parent == popups_.end())
                    break;
                current = &(*parent)->anchor();
            }
        }
        return nullptr;
    }

    // 앵커 표면의 client 자리를 화면 자리로 옮기고 모니터 작업 영역 안으로 다듬는다.
    // 앵커가 사라진 뒤 한 frame 동안은 주 창을 기준으로 물러선다.
    //  - 작업 영역보다 긴 popup은 작업 영역 높이로 줄인다. 내용은 popup이 흘려 보인다
    //    (`popup_surface::set_viewport_height`). 줄이지 않으면 위에 붙고 아래가 화면 밖으로 잘린다.
    //  - 앵커가 흘려 보이는 popup이면 그 안의 자리는 흘린 만큼 올라가 있다 (하위 메뉴가 연 항목 곁에 선다).
    application_window::popup_screen_area application_window::popup_screen_bounds(const popup_placement& placement)
    {
        const window_surface* const anchor { anchor_surface(placement.anchor) };
        POINT origin { 0, 0 };
        ClientToScreen(anchor != nullptr ? anchor->window() : window_, &origin);
        const popup_surface* const anchor_popup { find_popup(placement.anchor) };
        if (anchor_popup != nullptr)
            origin.y -= anchor_popup->scroll_offset();
        int x { origin.x + placement.x };
        int y { origin.y + placement.y };
        int height { placement.height };

        RECT desired { x, y, x + placement.width, y + placement.height };
        const HMONITOR monitor { MonitorFromRect(&desired, MONITOR_DEFAULTTONEAREST) };
        MONITORINFO information {};
        information.cbSize = sizeof(information);
        if (GetMonitorInfoW(monitor, &information) != FALSE)
        {
            const screen_area work { information.rcWork.left, information.rcWork.top, information.rcWork.right, information.rcWork.bottom };
            height = std::min(height, std::max(1, static_cast<int>(work.bottom - work.top)));
            if (anchor_popup != nullptr && x + placement.width > work.right)
                x = origin.x - placement.width;
            const auto [clamped_x, clamped_y] { clamp_popup_position(x, y, placement.width, height, work) };
            x = clamped_x;
            y = clamped_y;
        }
        return { x, y, height };
    }

    // popup의 실제 크기·배율을 알린다 (`ui_popup::metrics`). 같은 값이면 알리지 않는다.
    void application_window::report_popup_metrics(popup_surface& popup)
    {
        if (host_ == nullptr)
            return;
        // 앱의 factory는 noexcept가 아니다. 한 popup의 것이 던져도 뒤의 popup을 마저 맞춘다. 알린 값은 부르기 전에 적히므로
        // 같은 값으로 다시 부르지 않는다.
        try
        {
            if (app_message changed { popup.report_metrics() }; changed.empty() == false)
                host_->post_app_message(std::move(changed));
        }
        catch (...)
        {
            report_runtime_error(u8"The popup metrics factory threw an exception.");
        }
    }

    void application_window::report_popup_placement(popup_surface& popup)
    {
        if (host_ == nullptr || popup.reports_placement() == false)
            return;
        const window_surface* const anchor { anchor_surface(popup.anchor()) };
        RECT bounds {};
        if (anchor == nullptr || GetWindowRect(popup.window(), &bounds) == FALSE)
            return;
        POINT origin { bounds.left, bounds.top };
        if (ScreenToClient(anchor->window(), &origin) == FALSE)
            return;
        if (const auto* parent { find_popup(popup.anchor()) }; parent != nullptr)
            origin.y += parent->scroll_offset();
        const float scale { dpi_scale(anchor->dpi()) };
        const rect_f actual { origin.x / scale, origin.y / scale, (bounds.right - bounds.left) / scale, (bounds.bottom - bounds.top) / scale };
        // `report_popup_metrics`와 같은 까닭으로 여기서 거둔다.
        try
        {
            if (app_message changed { popup.report_placement(actual) }; changed.empty() == false)
                host_->post_app_message(std::move(changed));
        }
        catch (...)
        {
            report_runtime_error(u8"The popup placement factory threw an exception.");
        }
    }

    void application_window::create_popup(const popup_placement& placement, const ui_popup& source, const popup_shape& shape)
    {
        const std::wstring* const class_name { ensure_popup_class(shape.drop_shadow == false) };
        if (class_name == nullptr)
        {
            failed_popups_.push_back(placement.id);
            return;
        }

        // 표면을 먼저 만들어 생성 인자로 넘긴다.
        // WM_NCCREATE가 창을 이 표면에 묶는다.
        auto popup { std::make_unique<popup_surface>(*this, placement.id, placement.anchor) };
        popup->set_placement(placement);
        const window_surface* const anchor { anchor_surface(placement.anchor) };
        // popup은 앵커 표면의 배율을 그대로 쓴다 (popup-overlay-design.md).
        popup->set_dpi(anchor != nullptr ? anchor->dpi() : dpi_);
        const popup_screen_area screen { popup_screen_bounds(placement) };
        popup->set_viewport_height(screen.height);
        // 앵커 창이 소유해 언제나 그 위에 있고, 초점·작업 표시줄에는 나타나지 않는다.
        // 그 창이 사라지면 popup도 함께 사라진다.
        const HWND owner { anchor != nullptr ? anchor->window() : window_ };
        const HWND handle {
            CreateWindowExW(
                WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | (placement.transparent ? WS_EX_LAYERED : 0), class_name->c_str(), L"", WS_POPUP, screen.x, screen.y, placement.width, screen.height, owner, nullptr, instance_, popup.get()),
        };
        if (handle == nullptr)
        {
            failed_popups_.push_back(placement.id);
            return;
        }

        // popup 표면은 CPU 렌더러로 고정한다 (popup-overlay-design.md).
        std::u8string error {};
        if (placement.transparent)
            popup->set_cpu_presentation({ .layered = true, .click_through = true });
        if (popup->create_renderer(renderer_mode::cpu, {}, placement.width, screen.height, error) == false)
        {
            popup->report_render_failure(error);
            DestroyWindow(handle);
            failed_popups_.push_back(placement.id);
            return;
        }
        // 모양은 보이기 전에 건다 — 첫 그림부터 둥근 창이다. 모서리가 직각이어도 건다 (`apply_corner`).
        static_cast<void>(popup->adopt(source, shape));
        popup->apply_corner();
        // 배경 효과도 보이기 전에 건다. 첫 그림이 불투명한 판으로 한 번 서지 않는다.
        refresh_popup_backdrop(*popup);
        popups_.push_back(std::move(popup));
        ShowWindow(handle, SW_SHOWNOACTIVATE);
    }

    void application_window::move_popup(const popup_placement& placement)
    {
        popup_surface* const popup { find_popup(placement.id) };
        if (popup == nullptr)
            return;
        const popup_placement previous { popup->placement() };
        const int previous_height { popup->viewport_height() };
        popup->set_placement(placement);
        const popup_screen_area screen { popup_screen_bounds(placement) };
        popup->set_viewport_height(screen.height);
        // 창의 크기는 보이는 높이다. 내용 높이만 바뀌었으면 창은 그대로이고 흘릴 범위만 바뀐다.
        const bool resized { previous.width != placement.width || previous_height != screen.height };
        SetWindowPos(popup->window(), nullptr, screen.x, screen.y, placement.width, screen.height, SWP_NOACTIVATE | SWP_NOZORDER);
        surface_scrolled(placement.id);
        if (previous.height != placement.height)
            InvalidateRect(popup->window(), nullptr, FALSE);
        if (resized)
        {
            std::u8string error {};
            if (popup->resize_renderer(placement.width, screen.height, error) == false)
                popup->report_render_failure(error);
            InvalidateRect(popup->window(), nullptr, FALSE);
        }
    }

    // 창 하나가 움직였다.
    // 어느 창을 움직이든 popup 밖 상호작용이라 닫힘 계기는 전부에게 가고,
    // 닫히지 않는 popup 중 **그 표면에 붙은 것**만 따라 옮긴다.
    //  - 받은 id는 표면의 멤버다. 닫힘을 받는 앱의 함수가 도는 동안 표면이 어떻게 되든 읽을 수 있게 베껴 둔다.
    void application_window::surface_moved(const std::u8string& anchor)
    {
        if (popups_.empty())
            return;
        const std::u8string moved { anchor };
        static_cast<void>(dismiss_popups(popup_dismiss_reason::surface_moved));
        surface_scrolled(moved);
    }

    void application_window::surface_scrolled(const std::u8string& anchor)
    {
        for (const std::unique_ptr<popup_surface>& popup : popups_)
        {
            if (anchored_popup(anchor, popup->id()) == nullptr)
                continue;
            // 다른 모니터로 옮겨 작업 영역이 달라졌으면 보이는 높이도 다시 정한다.
            const popup_screen_area screen { popup_screen_bounds(popup->placement()) };
            if (screen.height != popup->viewport_height())
                move_popup(popup->placement());
            else
                SetWindowPos(popup->window(), nullptr, screen.x, screen.y, 0, 0, SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOSIZE);
            report_popup_metrics(*popup);
            report_popup_placement(*popup);
        }
    }

    void application_window::destroy_popup(const std::u8string& id, std::vector<input_action>& dismissals)
    {
        for (const auto& child : popups_)
            if (child->id() != id && anchored_popup(id, child->id()) != nullptr)
                collect_popup_dismiss(*child, popup_dismiss_reason::anchor_closed, dismissals);
        for (auto position = popups_.begin(); position != popups_.end(); ++position)
        {
            if ((*position)->id() != id)
                continue;
            // 항목을 먼저 꺼내야 WM_DESTROY 중에도 목록이 일관된다.
            const std::unique_ptr<popup_surface> taken { std::move(*position) };
            popups_.erase(position);
            webview_focus_.forget(id);
            DestroyWindow(taken->window());
            return;
        }
    }

    void application_window::destroy_all_popups()
    {
        std::vector<input_action> dismissals {};
        while (popups_.empty() == false)
            destroy_popup(popups_.back()->id(), dismissals);
        static_cast<void>(dispatch_popup_dismissals(std::move(dismissals)));
    }

    // popup 하나의 닫힘 동작을 받아 `dismissals`에 담는다.
    //  - 앱 factory의 예외는 그 popup에서 거둔다. 새면 나머지 popup이 닫히지 않고 이 계기를 낳은 메시지(크기 변경,
    //    활성 전환)의 남은 처리도 건너뛴다.
    void application_window::collect_popup_dismiss(popup_surface& popup, const popup_dismiss_reason reason, std::vector<input_action>& dismissals) noexcept
    {
        try
        {
            if (std::optional<input_action> action { popup.take_dismiss_action(reason) }; action.has_value())
                dismissals.push_back(std::move(*action));
        }
        catch (...)
        {
            report_runtime_error(u8"The popup dismiss factory threw an exception.");
        }
    }

    // 모아 둔 닫힘 동작을 차례로 배분한다. 하나라도 받았으면 참이다 — 그 자리에서 처리했든 미뤄 두었든 같다.
    //  - **`popups_`를 도는 중에는 부르지 않는다.** 동작은 창의 상태를 바꾼다.
    //  - 동작이 앱 UI 명령이면 여기서 실행하지 않는다 (`dispatch_action`). 닫힘은 표면이 자기 메시지를 처리하거나 새 창이
    //    서는 도중에 나므로, 그 안에서 앱이 모달을 돌리면 도는 중인 표면이 사라지거나 같은 창이 둘 선다.
    bool application_window::dispatch_popup_dismissals(std::vector<input_action> dismissals)
    {
        bool dispatched { false };
        for (input_action& action : dismissals)
        {
            try
            {
                dispatch_action(std::move(action));
                dispatched = true;
            }
            catch (...)
            {
                report_runtime_error(u8"A popup dismiss action threw an exception.");
            }
        }
        return dispatched;
    }

    // 닫힘 계기 하나를 모든 popup에 알린다.
    // 닫자는 메시지만 내고 창을 없애는 것은 다음 frame의 대조다.
    // 무엇 하나라도 냈으면 참이다.
    bool application_window::dismiss_popups(const popup_dismiss_reason reason)
    {
        std::vector<input_action> dismissals {};
        popup_surface* deepest { nullptr };
        if (reason == popup_dismiss_reason::escape_key)
        {
            std::size_t maximum { 0 };
            for (const auto& popup : popups_)
            {
                std::size_t depth { 0 };
                for (const auto& ancestor : popups_)
                    if (ancestor->id() != popup->id() && anchored_popup(ancestor->id(), popup->id()) != nullptr)
                        ++depth;
                if (depth > maximum)
                {
                    maximum = depth;
                    deepest = popup.get();
                }
            }
        }
        if (deepest != nullptr)
            collect_popup_dismiss(*deepest, reason, dismissals);
        else
        {
            for (const std::unique_ptr<popup_surface>& popup : popups_)
                collect_popup_dismiss(*popup, reason, dismissals);
        }
        return dispatch_popup_dismissals(std::move(dismissals));
    }
}

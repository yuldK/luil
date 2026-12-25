#include "win32/application_window.h"

#include "luil/ui/webview_element.h"
#include "win32/dpi_scale.h"

#include <chrono>
#include <utility>

namespace luil::win32 {
    // frame의 웹뷰 목록과 살아 있는 것을 대조한다.
    //
    // **창 대조 뒤다.** 앵커 표면이 이미 있어야 그 창을 컨트롤러의
    // parentWindow로 줄 수 있다 (popup과 같은 순서다).
    void application_window::synchronize_webviews()
    {
        if (host_ == nullptr)
            return;
        last_frame_ = host_->acquire_frame();
        if (last_frame_ == nullptr)
            return;
        if (native_delegate_started_ && environment_.delegate != nullptr)
        {
            // 앱의 훅은 noexcept가 아니다. 여기서 거두지 않으면 이 깨우기의 남은 일(웹뷰와 popup의 대조, 다시 그리기)이
            // 함께 사라진다.
            try
            {
                environment_.delegate->on_native_frame(*host_, *last_frame_);
            }
            catch (...)
            {
                report_runtime_error(u8"The native frame delegate threw an exception.");
            }
            if (host_ == nullptr)
                return;
        }
        // 배출구는 한 번만 꽂는다. 사건은 입력이 아니라 앱 메시지이고
        // 받는 곳은 logic thread다 (http_client_config::deliver와 같은 자리).
        if (webview_deliver_bound_ == false)
        {
            // 세션이 끝나면 host는 멈추지만 창과 웹뷰는 남아 사건이 더 온다.
            webviews_.set_deliver([this](app_message message) {
                if (host_ != nullptr)
                    host_->post_app_message(std::move(message));
            });
            // COM 콜백 안에서 부르므로 던지면 안 된다. 글을 미리 지어 두어 그때 담을 것이 없다.
            webviews_.set_event_failure_reporter([this, error = std::u8string { u8"The webview event handler threw an exception." }] { report_runtime_error(error); });
            // 초점 신호는 **입력**이다. 앱 메시지가 아니라 raw input으로 가야
            // input thread의 초점 상태 기계가 그것을 본다.
            webviews_.set_structure_reporter([this](const std::u8string& anchor, const std::u8string& id) {
                if (auto* const surface { anchor_surface(anchor) }; surface != nullptr)
                    surface->announce_webview_structure(id);
            });
            webviews_.set_focus_reporter([this](const std::u8string& id, const std::u8string& anchor, const webview_focus_signal signal) { report_webview_focus(id, anchor, signal); });
            // 페이지의 커서는 포인터를 넘긴 뒤 늦게 바뀐다. 가만히 있는 포인터에는 `WM_SETCURSOR`가 오지 않는다.
            webviews_.set_cursor_reporter([this](const std::u8string& anchor) {
                if (auto* const surface { anchor_surface(anchor) }; surface != nullptr)
                {
                    // 잡지 않은 창과 잡은 창 가운데 맞는 쪽만 일한다.
                    surface->refresh_hover_cursor();
                    surface->refresh_captured_cursor();
                }
            });
            webview_deliver_bound_ = true;
        }

        std::vector<webview_target> targets {};
        targets.reserve(last_frame_->webviews.size());
        for (const ui_webview& want : last_frame_->webviews)
        {
            const window_surface* const anchor { anchor_surface(want.anchor) };
            targets.push_back(webview_target { &want, anchor != nullptr ? anchor->window() : nullptr, anchor != nullptr && anchor->has_webview_layer(want.layer) });
        }
        std::u8string composition_error {};
        webviews_.synchronize(targets, composition_.acquire(composition_error));
    }

    std::span<const pixel_rect> application_window::apply_webviews(
        const std::u8string& surface, const ui_tree* const tree, composition_renderer* const composition, const int client_width, const int client_height)
    {
        webview_holes_.clear();
        if (last_frame_ == nullptr)
            return webview_holes_;

        // 이 표면의 배율이다. 다른 배율로 배치된 tree는 아래에서 자리를 주지
        // 않는다 (표면의 배율과 tree의 배율은 같은 식 `dpi / 96`으로 난다).
        const window_surface* const anchor { anchor_surface(surface) };
        const float surface_scale { anchor != nullptr ? dpi_scale(anchor->dpi()) : 1.0f };

        // 지금 논리 초점이 어디인가. 자리표에 **닿는 순간**에만 페이지로
        // 넘기려면 직전 값과 견줘야 한다.
        //  - 견줄 값은 **이 표면의** 직전 초점이다. 표면마다 이 함수가 불리므로 기록이 하나뿐이면 toast·popup·보조 창을
        //    그릴 때 (그 표면에는 초점이 없어) 기록이 비고, 다음 주 창 frame이 초점이 막 닿은 것으로 보고 페이지 안에서
        //    옮긴 초점을 첫 자리로 되돌린다.
        ui_element_id state_focus {};
        if (app_host* const focus_host { host_ }; focus_host != nullptr)
            state_focus = interaction_for_surface(focus_host->acquire_interaction(), surface).focused;
        std::u8string focused_webview {};
        bool focused_webview_shown { false };
        bool focused_webview_reachable { false };

        for (const ui_webview& want : last_frame_->webviews)
        {
            if (want.anchor != surface || want.id.empty())
                continue;
            const ui_element_id placeholder_id { ui_element_kind::webview, want.id };
            // **자리표가 아니면 자리도 없다.** id만 같은 다른 element는 자리를
            // 말하지 못한다 — 자리·가림·배율을 전부 자리표에서만 읽는다.
            const auto* const placeholder { tree != nullptr ? dynamic_cast<const webview_element*>(tree->find(placeholder_id)) : nullptr };
            const std::optional<rect_f> visible { placeholder != nullptr ? tree->visible_bounds(*placeholder) : std::nullopt };
            // 배율은 **자리표가 배치된 값**이다. 표면의 `dpi()`가 아니다 —
            // 자리와 배율은 같은 tree에서 나온 한 쌍이라야 한다 (webview_layout.h).
            const webview_layout layout {
                plan_webview_layout(visible, client_width, client_height, tree != nullptr && webview_placeholder_occluded(*tree, placeholder, visible), placeholder != nullptr ? placeholder->scale() : 1.0f, want.layer),
            };
            // **이 표면의 배율로 배치된 tree만 자리를 준다.** `WM_DPICHANGED`
            // 직후 아직 옛 배율의 tree를 **새 크기의 client**에 그리는 frame이
            // 하나 있다. 그 tree의 자리는 client에 잘려 크기가 바뀌므로 그대로
            // 주면 옛 배율의 좁아진 자리로 한 번, 새 tree가 오면 다시 한 번
            // 리플로한다. 그 frame에는 자리를 건드리지 않는다 — 웹뷰는 옛 자리·
            // 옛 배율 그대로이고, 아래의 구멍은 그 자리를 client에 자른 것이라
            // 웹뷰 밖으로 나가지 않는다. 자리표가 없는 frame(감추기)은 배율과
            // 무관하게 그대로 준다.
            const float tree_scale { placeholder != nullptr ? placeholder->scale() : surface_scale };
            const bool arranged_for_this_surface { tree_scale - surface_scale < 0.001f && surface_scale - tree_scale < 0.001f };
            if (arranged_for_this_surface || composition == nullptr || (want.layer == webview_layer::overlay && layout.visible() == false))
                webviews_.apply_layout(want.id, layout, composition != nullptr ? composition->webview_parent(want.layer) : nullptr);
            // **초점이 자리표에 닿으면 페이지로 넘긴다.**
            //
            // Tab이 자리표를 하나의 자리로 보고 거기 서면, 그 자리는 그릴
            // 것이 없는 빈 상자다 — 사용자가 보기에 초점이 사라진다. 그때
            // 페이지 안으로 들여보내야 그 다음 Tab이 페이지 안을 돈다.
            //  - 웹뷰가 이미 쥐고 있으면 다시 넘기지 않는다. 매 frame 부르면
            //    페이지 안에서 옮긴 초점이 첫 자리로 되돌아간다.
            //  - 가려진 동안에는 넘기지 않되 이미 넘긴 기록은 둔다. 감춰지면 기록을 지워 돌아올 때 다시 넘긴다
            //    (`webview_focus_history::deliver`).
            if (placeholder_id == state_focus)
            {
                focused_webview = want.id;
                focused_webview_shown = layout.visible();
                focused_webview_reachable = focused_webview_shown && layout.uncovered;
            }
            // **웹뷰가 실제로 서 있을 때만 비운다.** 서지 않은 자리를 비우면
            // 그 아래에 아무것도 없어 바탕 화면이 비친다 — 자리표의
            // placeholder가 보여야 하는 자리다 (webview_element.h).
            if (layout.punch_hole() && webviews_.opens_hole(want.id))
                webview_holes_.push_back(pixel_rect { layout.x, layout.y, layout.width, layout.height });
        }
        webview_focus_.deliver(surface, focused_webview, focused_webview_shown, focused_webview_reachable, [this](const std::u8string& id) {
            return webviews_.move_focus_in(id, false);
        });
        return webview_holes_;
    }

    // 웹뷰가 알려 온 초점 신호를 우리 초점 기계로 옮긴다.
    //
    // **가둠에서 나가는 것은 그냥 Tab이다.** `Ctrl+Tab`을 우리 세계의 Tab으로
    // 옮기면 초점 순서·묶음·가둠이 이미 아는 길을 그대로 탄다 — 여기에
    // "다음 자리 찾기"를 새로 쓰지 않는다 (keyboard-focus-design.md).
    void application_window::report_webview_focus(const std::u8string& id, const std::u8string& anchor, const webview_focus_signal signal)
    {
        app_host* const host { host_ };
        if (host == nullptr)
            return;
        const auto now { std::chrono::steady_clock::now() };
        switch (signal)
        {
        case webview_focus_signal::entered:
            webview_focus_.entered(anchor, id);
            // 논리 초점을 자리표로 옮긴다. 클릭 진입은 raw input이 우리에게
            // 오지 않아, 이것이 없으면 초점 테가 이전 자리에 남는다.
            host->post_raw_input(access_focus_event { ui_element_id { ui_element_kind::webview, id }, anchor, now });
            return;
        case webview_focus_signal::left:
            // 거두지 않는다. 초점이 어디로 갔는지는 우리 쪽 사건이 말한다 —
            // 여기서 지우면 우리 창을 눌러 옮긴 초점을 도로 지운다.
            return;
        case webview_focus_signal::leave_forward:
        case webview_focus_signal::leave_backward:
            // 창의 초점을 먼저 되찾는다. 그러지 않으면 자식 창이 초점을 쥔
            // 채라 우리가 옮긴 논리 초점에 키가 오지 않는다.
            focus_anchor_window(anchor);
            host->post_raw_input(key_pressed_event {
                .key = key_code::tab,
                .shift = signal == webview_focus_signal::leave_backward,
                .time = now,
                .surface = anchor,
            });
            return;
        case webview_focus_signal::dismiss:
            focus_anchor_window(anchor);
            host->post_raw_input(key_pressed_event { .key = key_code::escape, .time = now, .surface = anchor });
            return;
        }
    }

    // 웹뷰가 선 표면의 창으로 키보드 초점을 되찾는다. 뒤이어 보내는 키가 그 표면의 것이라, 주 창으로 가져가면
    // 보조 창에서 나온 사용자가 주 창으로 튄다.
    void application_window::focus_anchor_window(const std::u8string& anchor)
    {
        // popup은 초점을 받지 않는 창이라 (`WS_EX_NOACTIVATE`) 걸지 않는다. CPU 렌더러로 고정되어 거기에는 웹뷰가
        // 서지도 않는다 (popup-overlay-design.md).
        if (find_popup(anchor) != nullptr)
            return;
        if (const window_surface* const surface { anchor_surface(anchor) }; surface != nullptr && surface->window() != nullptr)
            static_cast<void>(SetFocus(surface->window()));
    }

    bool application_window::relay_webview_pointer(const std::u8string& surface, const UINT message, const WPARAM word_parameter, const int client_x, const int client_y)
    {
        return webviews_.relay_pointer(surface, message, word_parameter, client_x, client_y);
    }

    std::optional<HCURSOR> application_window::webview_cursor(const std::u8string& surface, const int client_x, const int client_y, const bool surface_captured)
    {
        return webviews_.cursor_at(surface, client_x, client_y, surface_captured);
    }

    void application_window::webview_pointer_left(const std::u8string& surface)
    {
        webviews_.relay_pointer_left(surface);
    }

    void application_window::cancel_webview_pointer(const std::u8string& surface)
    {
        webviews_.cancel_pointer(surface);
    }

    bool application_window::relay_webview_pointer_input(const std::u8string& surface, const webview_pointer_input& input)
    {
        return webviews_.relay_pointer_input(surface, input);
    }

    void application_window::cancel_webview_pointer_input(const std::u8string& surface, const std::uint32_t pointer_id)
    {
        webviews_.cancel_pointer_input(surface, pointer_id);
    }

    HWND application_window::webview_automation_window(const std::u8string& surface, const std::u8string& id)
    {
        return webviews_.automation_window(surface, id);
    }

    std::u8string application_window::webview_of_automation_window(const std::u8string& surface, const HWND window)
    {
        return webviews_.webview_of_automation_window(surface, window);
    }

    std::u8string application_window::webview_drop_page(const std::u8string& surface, const int client_x, const int client_y)
    {
        return webviews_.drop_page_at(surface, client_x, client_y);
    }

    page_drop_receiver* application_window::webview_drop_receiver() noexcept
    {
        return &webviews_;
    }
}

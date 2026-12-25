#include "win32/main_surface.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

namespace luil::win32 {
    void main_surface::begin_frame(frame_state& state, const bool presenting)
    {
        app_host* const host { context_.host() };
        if (host == nullptr)
            return;
        // 주 tree는 그릴 때마다 게시본을 집는다.
        // 다른 표면은 frame의 목록이 실어 준다.
        //  - **크기를 정하기 전에 집는다.** 미룬 배치는 이 tree가 어느 크기 메시지까지 반영했는지로 고른다.
        static_cast<void>(set_tree(host->acquire_ui_tree()));
        set_tree_ticket(host->acquired_tree_ticket());
        if (presenting == false || placement_host_ == nullptr)
            return;
        const std::optional<screen_bounds> placement { placement_host_->take_layered_placement(host->acquired_tree_ticket()) };
        if (placement.has_value() == false)
            return;
        RECT current {};
        static_cast<void>(GetWindowRect(window_, &current));
        presented_from_ = { current.left, current.top, current.right - current.left, current.bottom - current.top };
        state.width = std::max(1, placement->width);
        state.height = std::max(1, placement->height);
        next_placement_ = placement;
    }

    void main_surface::placement_presented(const screen_bounds& bounds)
    {
        if (placement_host_ != nullptr)
            placement_host_->layered_placement_presented(presented_from_, bounds);
    }

    void main_surface::prepare_frame(frame_state& state)
    {
        if (context_.host() == nullptr)
        {
            // host가 없으면(smoke) caption만 있는 화면을 그린다.
            // 렌더러와 글꼴·글리프 경로가 실제와 같은 코드로 검증된다.
            static_cast<void>(set_tree(std::make_shared<const ui_tree>(make_caption_tree(static_cast<float>(state.width), state.dpi_scale, context_.config().caption))));
        }
        state.tree = tree_.get();
        caption_surface::prepare_frame(state);
        context_.schedule_update_repaint(id_, state.interaction);
    }

    // 비클라이언트 클릭을 tree 안 caption 버튼에 등록된 액션으로 실행한다.
    // tree가 아직 없으면(host 없음, 첫 frame 이전) 같은 의미의 창 명령을 직접 낸다.
    bool main_surface::execute_caption_button(const WPARAM hit)
    {
        const ui_element_id id { caption_button_element_id(caption_hover_from_hit(hit)) };
        if (id == ui_element_id {})
            return false;

        const std::shared_ptr<const ui_tree> tree { context_.host() != nullptr ? context_.host()->acquire_ui_tree() : nullptr };
        if (tree != nullptr)
        {
            const ui_element* const button { tree->find(id) };
            const ui_action* const action { button != nullptr ? button->action(ui_trigger::left_click) : nullptr };
            if (action != nullptr)
            {
                const rect_f bounds { button->bounds() };
                // 앱의 동작은 noexcept가 아니다. 던져도 누름은 앱이 맡은 단추의 것이라 기본 창 명령으로 물러서지 않는다.
                std::vector<input_action> results {};
                try
                {
                    results = (*action)(ui_action_context { id, bounds.x, bounds.y, false });
                }
                catch (...)
                {
                    context_.report_error(u8"A caption app button action threw an exception.");
                }
                for (input_action& result : results)
                    context_.dispatch_action(std::move(result));
                return true;
            }
        }

        switch (hit)
        {
        case HTMINBUTTON:
            context_.dispatch_action(input_action { ui_command::window_minimize });
            return true;
        case HTMAXBUTTON:
            context_.dispatch_action(input_action { ui_command::window_toggle_maximize });
            return true;
        case HTCLOSE:
            context_.dispatch_action(input_action { ui_command::window_close });
            return true;
        default:
            return false;
        }
    }
}

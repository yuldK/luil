#include "luil/ui/split_handle_element.h"

#include "luil/ui/draw_primitives.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRect.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace luil {
    namespace {
        // 드러났을 때 긋는 선의 두께다 (논리 픽셀).
        // 잡는 두께는 담는 쪽이 slot으로 정하므로 여기 있는 것은 보이는 두께뿐이다.
        constexpr float handle_line_width { 2.0f };
        // 쉬는 동안의 구분선 두께다 (판을 가르는 다른 1 px 선과 같다).
        constexpr float resting_divider_width { 1.0f };

        // 앱이 준 키 거리, 없으면 기본 상수다.
        [[nodiscard]] float step_or(const float value, const float fallback) noexcept
        {
            return value > 0.0f && std::isfinite(value) ? value : fallback;
        }
    }

    split_handle_element::split_handle_element(const ui_element_id id, split_handle_config config)
        : ui_element { id }
        , config_ { std::move(config) }
    {
        // 끌 수 없는 손잡이는 커서도 걸지 않는다 — 없는 것은 두지 않는다.
        if (config_.resize == nullptr)
            return;

        set_cursor(config_.axis == split_axis::horizontal ? ui_cursor::resize_horizontal : ui_cursor::resize_vertical);
        // 좌표 변화량만 메시지로 바꾸므로 tree가 다시 빌드되어도 끌기가 이어진다.
        pointer_drag_target target {};
        // 손잡이는 판의 경계에 서므로 길이가 바뀌면 포인터를 따라 옮겨 간다. 누른 자리는 곧 판이 덮는다 —
        // 그 자리로 살아 있음을 보면 손잡이가 잡는 두께의 절반을 넘게 움직인 순간 끌기가 끊긴다.
        target.follows_pointer = true;
        target.on_move = [this](const ui_action_context& previous, const ui_action_context& current) -> std::vector<input_action> {
            const float moved { config_.axis == split_axis::horizontal ? current.x - previous.x : current.y - previous.y };
            const float delta { (config_.grows == split_grows::toward_end ? moved : -moved) / scale_ };
            if (delta == 0.0f)
                return {};
            return { config_.resize(delta) };
        };
        // 손잡이는 길이를 담지 않으므로 "끝난 길이"는 앱이 안다. 여기서는 끝났다는 사실만 나른다.
        if (config_.finish != nullptr)
            target.on_release = [this](const ui_action_context&, drag_velocity) -> std::vector<input_action> { return { config_.finish() }; };
        set_pointer_drag_target(std::move(target));

        // 움직이지 않은 두 번 누르기와 Enter·Space가 기본 길이로 되돌린다. 컨트롤러가 손잡이의 뗌 둘을 두 번 누르기로 잇는다.
        if (config_.reset != nullptr)
        {
            const auto reset = [this](const ui_action_context&) -> std::vector<input_action> { return { config_.reset() }; };
            set_action(ui_trigger::double_click, reset);
            set_action(ui_trigger::left_click, reset);
        }

        set_tab_stop(true);
        key_step_target steps {};
        // 커서를 고르는 그 값이 화살표의 축도 고른다.
        steps.axis = config_.axis == split_axis::horizontal ? focus_axis::horizontal : focus_axis::vertical;
        steps.on_step = [this](const value_step step) -> std::optional<std::vector<input_action>> {
            float moved { 0.0f };
            const float one { step_or(config_.key_step, split_handle_key_step) };
            const float page { step_or(config_.key_page_step, split_handle_key_page_step) };
            switch (step)
            {
            case value_step::decrease:
                moved = -one;
                break;
            case value_step::increase:
                moved = one;
                break;
            case value_step::decrease_page:
                moved = -page;
                break;
            case value_step::increase_page:
                moved = page;
                break;
            case value_step::minimum:
            case value_step::maximum:
                // 키는 변화량만 말한다. "끝"으로 가라는 메시지가 없으므로 그 키는 내 것이 아니다 — 그대로 흐른다.
                // 앱이 범위를 주어도(`range`) 키의 계약은 같다.
                return std::nullopt;
            }
            // 끌기와 같은 부호 규약이다 — 앱은 언제나 "+ = 그 판이 넓어진다"만 안다.
            std::vector<input_action> actions { config_.resize(config_.grows == split_grows::toward_end ? moved : -moved) };
            // 키 한 번이 곧 한 번의 바꾸기다.
            if (config_.finish != nullptr)
                actions.push_back(config_.finish());
            return actions;
        };
        set_key_step_target(std::move(steps));
    }

    void split_handle_element::set_range(std::optional<split_handle_range> range)
    {
        config_.range = std::move(range);
    }

    void split_handle_element::arrange(const arrange_context& context)
    {
        set_bounds(context.slot);
        scale_ = context.scale > 0.0f ? context.scale : 1.0f;
    }

    void split_handle_element::draw(draw_context& context, const interaction_snapshot& interaction) const
    {
        const rect_f box { bounds() };
        if (interaction.hovered != id() && interaction.pressed != id())
        {
            // 쉬는 동안의 구분선이다. 강조와 같은 가운데에 서서 hover로 바뀔 때 선이 옆으로 튀지 않는다.
            if (config_.resting_divider == false)
                return;
            const float divider { resting_divider_width * scale_ };
            if (config_.axis == split_axis::horizontal)
                context.canvas.drawRect(SkRect::MakeXYWH(box.x + (box.width - divider) / 2.0f, box.y, divider, box.height), solid_paint(context.palette.divider));
            else
                context.canvas.drawRect(SkRect::MakeXYWH(box.x, box.y + (box.height - divider) / 2.0f, box.width, divider), solid_paint(context.palette.divider));
            return;
        }

        const float line { handle_line_width * scale_ };
        if (config_.axis == split_axis::horizontal)
            context.canvas.drawRect(SkRect::MakeXYWH(box.x + (box.width - line) / 2.0f, box.y, line, box.height), solid_paint(context.palette.accent));
        else
            context.canvas.drawRect(SkRect::MakeXYWH(box.x, box.y + (box.height - line) / 2.0f, box.width, line), solid_paint(context.palette.accent));
    }

    std::optional<access_range> split_handle_element::reported_range() const noexcept
    {
        if (config_.range.has_value() == false)
            return std::nullopt;
        const split_handle_range& range { *config_.range };
        if (std::isfinite(range.value) == false || std::isfinite(range.minimum) == false
            || std::isfinite(range.maximum) == false || range.maximum < range.minimum)
            return std::nullopt;
        return access_range { .minimum = std::min(range.minimum, range.value)
            , .maximum = std::max(range.maximum, range.value)
            , .value = range.value
            , .step = step_or(config_.key_step, split_handle_key_step)
            , .page = step_or(config_.key_page_step, split_handle_key_page_step)
        };
    }

    access_info split_handle_element::accessibility() const
    {
        // 손잡이는 길이를 스스로 재지 않는다. 범위는 앱이나 컨테이너가 준 때에만 알린다 (value-step-design.md).
        return { .role = access_role::handle, .name = access_name(), .range = reported_range() };
    }

    std::optional<std::vector<input_action>> split_handle_element::access_actions(const access_request& request) const
    {
        if (request.command != access_command::set_value)
            return ui_element::access_actions(request);
        const std::optional<access_range> range { reported_range() };
        if (range.has_value() == false || config_.resize == nullptr || config_.range->change_to == nullptr
            || std::isfinite(request.value) == false)
            return std::nullopt;
        const float target { std::clamp(request.value, range->minimum, range->maximum) };
        if (target == range->value)
            return std::vector<input_action> {};
        std::vector<input_action> actions { config_.range->change_to(target) };
        // 키 한 번처럼 값 정하기 한 번이 곧 한 번의 바꾸기다.
        if (config_.finish != nullptr)
            actions.push_back(config_.finish());
        return actions;
    }
}

#include "luil/ui/choice_group_element.h"

#include "luil/theme/ui_style.h"
#include "luil/ui/draw_primitives.h"
#include "luil/ui/font_scale.h"
#include "luil/ui/text_block.h"
#include "ui/control_fit.h"
#include "ui/hover_ink.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRRect.h"
#include "include/core/SkRect.h"
#include "include/core/SkTypeface.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <optional>
#include <utility>

namespace luil {
    namespace {
        // 라디오 선택지 한 행이다.
        // 동그라미와 라벨을 그리고 행 전체가 눌린다.
        class radio_choice_element final : public ui_element
        {
        public:
            radio_choice_element(choice_item item, const bool selected, const choice_message_factory& select)
                : ui_element { ui_element_id { ui_element_kind::choice, item.value } }
                , item_ { std::move(item) }
                , selected_ { selected }
            {
                // 묶음 안에서 글자로 찾을 때 보는 글이다 (보이는 라벨과 같은 것).
                set_search_label(item_.label);
                // 꺼진 칸은 눌리지 않고 초점·글자 찾기가 건너뛴다 (`focusable`이 활성을 본다).
                set_enabled(item_.enabled);
                if (select == nullptr)
                    return;
                const std::u8string value { item_.value };
                set_cursor(ui_cursor::hand);
                set_action(ui_trigger::left_click, [value, &select](const ui_action_context&) -> std::vector<input_action> { return { select(value) }; });
            }

            void arrange(const arrange_context& context) override
            {
                set_bounds(context.slot);
                const float scale { context.scale > 0.0f ? context.scale : 1.0f };
                ring_size_ = fitted_extent(context.measure().style_metrics().controls.check_size, choice_radio_ring_size, context.slot.height / scale);
            }

            void draw(draw_context& context, const interaction_snapshot& interaction) const override
            {
                const float scale { context.scale > 0.0f ? context.scale : 1.0f };
                const rect_f box { bounds() };
                draw_hover_fill(context, box, id(), interaction, enabled(), context.metrics.control_corner_radius);

                // 바깥 고리와, 선택되었을 때만 채우는 안쪽 점이다.
                // 꺼진 칸은 고리·점·글자가 모두 비활성 색이다 (선택 묶음의 칸과 같은 팔레트 역할 하나).
                const bool active { enabled() };
                const bool filled { hover_fill_shown(interaction, id(), active) };
                const float inset { choice_radio_inset * scale };
                const float ring_size { ring_size_ * scale };
                const float ring_top { box.y + (box.height - ring_size) / 2.0f };
                SkPaint ring { solid_paint(ink_over_hover_fill(context, filled, active == false ? context.palette.disabled_foreground : selected_ ? context.palette.accent
                    : context.palette.control_border))
                };
                ring.setStyle(SkPaint::kStroke_Style);
                ring.setStrokeWidth(1.5f * scale);
                ring.setAntiAlias(true);
                context.canvas.drawOval(SkRect::MakeXYWH(box.x + inset, ring_top, ring_size, ring_size), ring);
                if (selected_)
                {
                    const float dot_size { 6.0f * scale };
                    const float dot_inset { (ring_size - dot_size) / 2.0f };
                    SkPaint dot { solid_paint(ink_over_hover_fill(context, filled, active ? context.palette.accent : context.palette.disabled_foreground)) };
                    dot.setAntiAlias(true);
                    context.canvas.drawOval(SkRect::MakeXYWH(box.x + inset + dot_inset, ring_top + dot_inset, dot_size, dot_size), dot);
                }

                const float text_left { box.x + inset + ring_size + choice_radio_label_gap * scale };
                const float text_width { box.x + box.width - inset - text_left };
                if (text_width > 0.0f)
                {
                    const SkFont font { make_text_font(context, { .size = context.metrics.body_font_size, .weight = context.metrics.font_weights.body_text }) };
                    const SkPaint foreground { solid_paint(ink_over_hover_fill(context, filled, active ? context.palette.primary_foreground : context.palette.disabled_foreground)) };
                    static_cast<void>(draw_text_within(context.canvas, item_.label, text_left, box.y + centered_text_baseline(font, box.height), text_width, font, foreground));
                }
            }

            [[nodiscard]] access_info accessibility() const override
            {
                // 고르는 값이라 Toggle이 아니라 SelectionItem이다
                // (accessibility-action-design.md).
                return { .role = access_role::radio_button, .name = item_.label, .selected = selected_ };
            }

        private:
            choice_item item_ {};
            bool selected_ { false };
            // 배치가 정한 고리의 지름이다 (논리 픽셀).
            float ring_size_ { choice_radio_ring_size };
        };

        // 고른 판의 가장자리 색이다. 꺼진 칸은 고른 값과 상관없이 옅은 구분선이다. 또렷한 테나 강조색이 누를 수 있는 칸처럼
        // 보이게 하지 않는다.
        [[nodiscard]] ui_color selected_edge_color(const ui_color_palette& palette, const segment_edge edge, const bool enabled) noexcept
        {
            if (enabled == false)
                return palette.divider;
            switch (edge)
            {
            case segment_edge::control_border:
                return palette.control_border;
            case segment_edge::accent:
                return palette.accent;
            case segment_edge::divider:
                break;
            }
            return palette.divider;
        }

        // 선택 묶음의 칸 하나다.
        // 고른 칸은 트랙 위에 밝은 판(`thumb_background`)이 뜨고 글이 진해진다. 나머지는 흐린 글만 둔다.
        //  - 밝기와 굵기로 말하고 기본값은 강조색을 쓰지 않는다 — 강조 채움은 「누르면 실행」하는 기본 단추의 그림이다.
        //  - `style`은 묶음이 배치에서 정한 모양이다. 묶음이 들고 칸은 자리만 가리킨다.
        class toggle_segment_element final : public ui_element
        {
        public:
            toggle_segment_element(choice_item item, const bool selected, const choice_message_factory& select, const float padding, const choice_group_style& style)
                : ui_element { ui_element_id { ui_element_kind::choice, item.value } }
                , item_ { std::move(item) }
                , selected_ { selected }
                , padding_ { padding }
                , style_ { style }
            {
                set_search_label(item_.label);
                set_enabled(item_.enabled);
                if (select == nullptr)
                    return;
                const std::u8string value { item_.value };
                set_cursor(ui_cursor::hand);
                set_action(ui_trigger::left_click, [value, &select](const ui_action_context&) -> std::vector<input_action> { return { select(value) }; });
            }

            void arrange(const arrange_context& context) override
            {
                set_bounds(context.slot);
            }

            void draw(draw_context& context, const interaction_snapshot& interaction) const override
            {
                const float scale { context.scale > 0.0f ? context.scale : 1.0f };
                const rect_f box { bounds() };
                if (box.width <= 0.0f || box.height <= 0.0f)
                    return;

                const float radius { context.metrics.row_corner_radius * scale };
                const SkRect shape { SkRect::MakeXYWH(box.x, box.y, box.width, box.height) };
                if (selected_)
                {
                    // 비활성 묶음은 판을 트랙과 같은 옅은 채움으로 낮춰, 고른 자리만 남기고 뜬 느낌을 지운다.
                    SkPaint thumb { solid_paint(enabled() ? context.palette.thumb_background : context.palette.input_background) };
                    thumb.setAntiAlias(true);
                    context.canvas.drawRRect(SkRRect::MakeRectXY(shape, radius, radius), thumb);
                    // 판의 가장자리다. 라이트의 흰 판이 밝은 트랙에서 번지지 않게 1px 선을 몸 안쪽에 긋는다. 색은 앱 스타일이 고른다.
                    SkPaint edge { solid_paint(selected_edge_color(context.palette, style_.selected_edge, enabled())) };
                    edge.setStyle(SkPaint::kStroke_Style);
                    edge.setStrokeWidth(scale);
                    edge.setAntiAlias(true);
                    const SkRect inner { shape.makeInset(scale / 2.0f, scale / 2.0f) };
                    context.canvas.drawRRect(SkRRect::MakeRectXY(inner, radius - scale / 2.0f, radius - scale / 2.0f), edge);
                }
                else
                    draw_hover_fill(context, box, id(), interaction, enabled(), context.metrics.row_corner_radius);

                ui_color text_color { context.palette.secondary_foreground };
                if (enabled() == false)
                    text_color = context.palette.disabled_foreground;
                else if (selected_)
                    text_color = context.palette.selection_foreground;
                // 고른 글은 `selected_choice` 굵기다. 칸 폭은 두 굵기 중 넓은 쪽으로 재 두어(`fitted_segment_width`) 고른 칸이
                // 바뀌어도 들썩이지 않는다.
                const ui_font_weights& weights { context.metrics.font_weights };
                const SkFont font { make_text_font(context, { .size = context.metrics.body_font_size, .weight = selected_ ? weights.selected_choice : weights.body_text }) };
                const bool filled { selected_ == false && hover_fill_shown(interaction, id(), enabled()) };
                const SkPaint foreground { solid_paint(ink_over_hover_fill(context, filled, text_color)) };
                const float inset { std::min(padding_ * scale, box.width / 2.0f) };
                const float text_room { box.width - inset * 2.0f };
                const float text_width { std::min(measure_text(item_.label, font), text_room) };
                static_cast<void>(draw_text_within(
                    context.canvas, item_.label, box.x + (box.width - text_width) / 2.0f, box.y + centered_text_baseline(font, box.height), text_room, font, foreground));
            }

            [[nodiscard]] access_info accessibility() const override
            {
                return { .role = access_role::radio_button, .name = item_.label, .selected = selected_ };
            }

        private:
            choice_item item_ {};
            bool selected_ { false };
            // 칸 안의 좌우 여백이다 (논리 픽셀).
            float padding_ { choice_segment_padding };
            const choice_group_style& style_;
        };

        // 칸 안의 좌우 여백이다 (논리 픽셀). 정하지 않았거나 잘못된 값이면 기본 14다.
        [[nodiscard]] float segment_padding_of(const choice_group_config& config) noexcept
        {
            return std::isfinite(config.segment_padding) && config.segment_padding >= 0.0f ? config.segment_padding : choice_segment_padding;
        }

        // 선택 묶음 칸 하나의 맞춤 폭이다 (논리 픽셀). 가장 긴 글에 좌우 여백을 더한다.
        [[nodiscard]] float fitted_segment_width(const choice_group_config& config, const measure_context& context)
        {
            const ui_metrics& metrics { context.style_metrics() };
            float widest { 0.0f };
            for (const choice_item& item : config.items)
            {
                widest = std::max(widest, context.text_width(item.label, metrics.body_font_size, { metrics.font_weights.body_text }));
                widest = std::max(widest, context.text_width(item.label, metrics.body_font_size, { metrics.font_weights.selected_choice }));
            }
            return std::ceil(widest) + segment_padding_of(config) * 2.0f;
        }

        // 칸 수에 맞춘 트랙 전체의 폭이다 (논리 픽셀).
        [[nodiscard]] float track_width_for(const float segment_width, const std::size_t count) noexcept
        {
            if (count == 0u)
                return 0.0f;
            const float segments { static_cast<float>(count) };
            return segment_width * segments + choice_segment_gap * (segments - 1.0f) + choice_track_padding * 2.0f;
        }
    }

    choice_group_element::choice_group_element(choice_group_config config)
        : ui_element { ui_element_id { ui_element_kind::choice_group, config.owner } }
        , config_ { std::move(config) }
    {
        // 선택지 묶음은 Tab에서 한 자리다. 방향은 이미 style이 알고 있다 —
        // 라디오는 세로로 쌓이고 토글은 가로로 늘어선다.
        set_focus_group(config_.style == choice_style::radio ? focus_axis::vertical : focus_axis::horizontal);
        // 들어오면 선택된 값에 선다 (앱 상태를 그대로 옮긴다).
        set_focus_entry(ui_element_id { ui_element_kind::choice, config_.selected });
        for (const choice_item& item : config_.items)
        {
            const bool selected { item.value == config_.selected };
            if (config_.style == choice_style::radio)
                add_child(std::make_unique<radio_choice_element>(item, selected, config_.select));
            else
                add_child(std::make_unique<toggle_segment_element>(item, selected, config_.select, segment_padding_of(config_), style_));
        }
    }

    float choice_group_element::height_for(const choice_group_config& config) noexcept
    {
        return height_for(config, default_ui_style().metrics);
    }

    float choice_group_element::height_for(const choice_group_config& config, const ui_metrics& metrics) noexcept
    {
        if (config.style == choice_style::toggle)
            return scaled_control_height(metrics.controls.choice_height);
        return static_cast<float>(config.items.size()) * scaled_control_height(metrics.controls.row_height);
    }

    void choice_group_element::arrange(const arrange_context& context)
    {
        const float scale { context.scale > 0.0f ? context.scale : 1.0f };
        const measure_context measure { context.measure() };
        const ui_metrics& metrics { measure.style_metrics() };
        // 묶음을 끄면 모든 칸이 꺼진다. 칸 고유의 잠금(`choice_item::enabled`)은 묶음이 다시 켜져도 남는다.
        for (const std::unique_ptr<ui_element>& item : children())
            item->set_parent_enabled(enabled());
        if (config_.style == choice_style::radio)
        {
            // 받은 높이를 줄 수로 나눈 것보다 줄이 높으면 줄을 줄인다. 묶음이 아래 이웃을 덮지 않는다.
            const float rows { static_cast<float>(children().size()) };
            const float available { rows > 0.0f ? context.slot.height / scale / rows : 0.0f };
            const float row_height { fitted_extent(scaled_control_height(metrics.controls.row_height), choice_radio_row_height, available) * scale };
            set_bounds({ context.slot.x, context.slot.y, context.slot.width, rows * row_height });
            float y { context.slot.y };
            for (const std::unique_ptr<ui_element>& row : children())
            {
                row->arrange(context.for_child({ context.slot.x, y, context.slot.width, row_height }));
                y += row_height;
            }
            return;
        }

        style_ = context.app_style().choice_group;
        style_.outline = config_.outline.value_or(style_.outline);
        style_.selected_edge = config_.selected_edge.value_or(style_.selected_edge);

        // 선택 묶음의 자리는 트랙이다. 맞춤이면 칸 폭에서 잰 트랙만큼, 채움이면 받은 폭 전부다.
        float track { context.slot.width };
        if (config_.width == choice_width::fit)
            track = std::min(context.slot.width, track_width_for(fitted_segment_width(config_, measure), children().size()) * scale);
        const float track_height { fitted_extent(scaled_control_height(metrics.controls.choice_height), choice_toggle_height, context.slot.height / scale) * scale };
        set_bounds({ context.slot.x, context.slot.y, track, track_height });
        if (children().empty())
            return;

        // 칸들은 트랙 안쪽을 같은 폭으로 나눠 갖는다 — 맞춤은 그 폭이 곧 맞춤 폭이고, 모자란 자리에서는 같이 준다.
        const float padding { choice_track_padding * scale };
        const float gap { choice_segment_gap * scale };
        const float count { static_cast<float>(children().size()) };
        const float width { std::max(0.0f, (track - padding * 2.0f - gap * (count - 1.0f)) / count) };
        const float height { std::max(0.0f, track_height - padding * 2.0f) };
        float x { context.slot.x + padding };
        for (const std::unique_ptr<ui_element>& segment : children())
        {
            segment->arrange(context.for_child({ x, context.slot.y + padding, width, height }));
            x += width + gap;
        }
    }

    void choice_group_element::draw(draw_context& context, const interaction_snapshot& interaction) const
    {
        if (config_.style == choice_style::toggle)
        {
            // 칸들이 앉는 한 판(트랙)이다. 칸 사이 틈도 이 판이라 묶음이 한 덩어리로 읽힌다.
            const float scale { context.scale > 0.0f ? context.scale : 1.0f };
            const rect_f box { bounds() };
            const float radius { (context.metrics.row_corner_radius + choice_track_padding) * scale };
            SkPaint track { solid_paint(context.palette.input_background) };
            track.setAntiAlias(true);
            context.canvas.drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(box.x, box.y, box.width, box.height), radius, radius), track);
            // 트랙 채움은 바탕과 거의 같다. 기본은 테를 둘러 묶음의 자리를 보인다. 고른 판은 안쪽 여백 안에 선다.
            //  - 고대비의 채움은 창 바탕색이라 테 없는 모양에서도 두른다. 두르지 않으면 트랙이 사라진다.
            if (style_.outline == track_outline::control_border || context.theme == color_theme::high_contrast)
                draw_inset_border(context.canvas, box, radius, scale, enabled() ? context.palette.control_border : context.palette.disabled_foreground);
        }
        draw_children(context, interaction);
    }

    std::optional<size_f> choice_group_element::preferred_size(const measure_context& context, const float available_width) const
    {
        if (config_.style == choice_style::radio)
        {
            // 그리기와 같은 자리 셈이다: 여백 · 고리 · 간격 · 가장 긴 라벨 · 여백.
            const ui_metrics& metrics { context.style_metrics() };
            float widest { 0.0f };
            for (const choice_item& item : config_.items)
                widest = std::max(widest, context.text_width(item.label, metrics.body_font_size, { metrics.font_weights.body_text }));
            return size_f { choice_radio_inset * 2.0f + metrics.controls.check_size + choice_radio_label_gap + std::ceil(widest), height_for(config_, metrics) };
        }
        if (config_.width == choice_width::fill)
            return size_f { available_width, height_for(config_, context.style_metrics()) };
        return size_f { track_width_for(fitted_segment_width(config_, context), config_.items.size()), height_for(config_, context.style_metrics()) };
    }

    access_info choice_group_element::accessibility() const
    {
        // **스타일이 갈라도 하는 일은 하나다** — 여럿 가운데 하나를 고른다.
        // 그래서 두 스타일 다 항목들의 선택 container로 서고, 이름은 앱이
        // 준 말이다 (「무엇을 고르는 중인가」는 묶음만이 답할 수 있다).
        return { .role = access_role::radio_group, .name = config_.name };
    }
}

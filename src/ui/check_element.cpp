#include "luil/ui/check_element.h"

#include "luil/generated/codicons.h"
#include "luil/theme/ui_style.h"
#include "luil/ui/dialog_elements.h"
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
#include <optional>
#include <utility>

namespace luil {
    namespace {
        // 표시 부분과 라벨 사이의 간격, 줄 양쪽의 여백이다 (논리 픽셀).
        constexpr float check_gap { 8.0f };
        constexpr float check_inset { 4.0f };
        // 칩의 왼쪽 여백·체크 표시·표시와 글 사이·오른쪽 여백이다 (논리 픽셀).
        constexpr float chip_leading { 10.0f };
        constexpr float chip_mark { 12.0f };
        constexpr float chip_mark_gap { 6.0f };
        constexpr float chip_trailing { 12.0f };
        // 칩의 글 앞 글리프·색 견본의 크기와 그 뒤 간격이다 (논리 픽셀).
        constexpr float chip_glyph_size { 14.0f };
        constexpr float chip_swatch_size { 8.0f };
        constexpr float chip_lead_gap { 6.0f };

        // 칩 글 앞의 글리프·색 견본이 차지하는 폭이다 (논리 픽셀, 뒤 간격 포함). 없으면 0이다.
        [[nodiscard]] float chip_lead_width(const check_config& config) noexcept
        {
            float width { 0.0f };
            if (config.chip_swatch != nullptr)
                width += chip_swatch_size + chip_lead_gap;
            if (config.chip_glyph != 0)
                width += chip_glyph_size + chip_lead_gap;
            return width;
        }

        // 체크박스·라디오 표시의 한 변이다 (논리 픽셀).
        [[nodiscard]] float box_size_of(const check_config& config, const ui_metrics& metrics) noexcept
        {
            return std::isfinite(config.box_size) && config.box_size > 0.0f ? config.box_size : metrics.controls.check_size;
        }

        // 칩 글 앞의 색 견본·글리프를 `left`부터 그리고 글이 설 자리를 답한다 (물리 픽셀).
        [[nodiscard]] float draw_chip_lead(draw_context& context, const check_config& config, const rect_f& box, float left, const SkPaint& foreground)
        {
            const float scale { context.scale > 0.0f ? context.scale : 1.0f };
            if (config.chip_swatch != nullptr)
            {
                const float radius { chip_swatch_size * scale / 2.0f };
                const float center_x { left + radius };
                const float center_y { box.y + box.height / 2.0f };
                SkPaint fill { solid_paint(config.chip_swatch(context.palette)) };
                fill.setAntiAlias(true);
                context.canvas.drawCircle(center_x, center_y, radius, fill);
                SkPaint edge { solid_paint(context.palette.group_border) };
                edge.setStyle(SkPaint::kStroke_Style);
                edge.setStrokeWidth(scale);
                edge.setAntiAlias(true);
                context.canvas.drawCircle(center_x, center_y, std::max(0.0f, radius - scale / 2.0f), edge);
                left += (chip_swatch_size + chip_lead_gap) * scale;
            }
            if (config.chip_glyph != 0)
            {
                if (context.codicon_typeface != nullptr)
                {
                    const SkFont glyph_font { sk_ref_sp(context.codicon_typeface), chip_glyph_size * scale };
                    draw_centered_glyph(context.canvas, config.chip_glyph, { left, box.y, chip_glyph_size * scale, box.height }, glyph_font, foreground);
                }
                left += (chip_glyph_size + chip_lead_gap) * scale;
            }
            return left;
        }

        [[nodiscard]] bool button_like(const check_style style) noexcept
        {
            return style == check_style::toggle_button || style == check_style::toggle_chip;
        }

        // 칩 한 개를 그린다. 꺼지면 테만, 켜지면 옅은 강조 바탕·강조 테·체크 표시다.
        void draw_chip(draw_context& context, const rect_f& box, const check_config& config, const ui_element_id& id, const interaction_snapshot& interaction, const bool enabled)
        {
            const float scale { context.scale > 0.0f ? context.scale : 1.0f };
            const float radius { box.height / 2.0f };
            const SkRect body { SkRect::MakeXYWH(box.x, box.y, box.width, box.height) };
            if (config.checked && enabled)
            {
                SkPaint fill { solid_paint(context.palette.active_toggle_background) };
                fill.setAntiAlias(true);
                context.canvas.drawRRect(SkRRect::MakeRectXY(body, radius, radius), fill);
            }
            draw_hover_fill(context, box, id, interaction, enabled, radius / scale);
            const bool filled { hover_fill_shown(interaction, id, enabled) };

            // 테가 몸 안쪽에 온전히 들어오도록 반 픽셀 오므린다.
            ui_color line { context.palette.group_border };
            if (enabled == false)
                line = context.palette.divider;
            else if (config.checked)
                line = context.palette.accent;
            SkPaint border { solid_paint(line) };
            border.setStyle(SkPaint::kStroke_Style);
            border.setStrokeWidth(scale);
            border.setAntiAlias(true);
            const SkRect edge { body.makeInset(scale / 2.0f, scale / 2.0f) };
            context.canvas.drawRRect(SkRRect::MakeRectXY(edge, radius - scale / 2.0f, radius - scale / 2.0f), border);

            ui_color text_color { context.palette.primary_foreground };
            if (enabled == false)
                text_color = context.palette.disabled_foreground;
            else if (config.checked)
                text_color = context.palette.accent_emphasis_foreground;
            const SkPaint foreground { solid_paint(ink_over_hover_fill(context, filled, text_color)) };
            const SkFont font { make_text_font(context, { .size = context.metrics.body_font_size, .weight = context.metrics.font_weights.body_text }) };
            const float baseline { box.y + centered_text_baseline(font, box.height) };
            const float content_left { box.x + (chip_leading + chip_mark + chip_mark_gap) * scale };
            const float right { box.x + box.width - chip_trailing * scale };
            if (config.checked)
            {
                const SkFont glyph_font { sk_ref_sp(context.codicon_typeface), chip_mark * scale };
                draw_centered_glyph(context.canvas, codicons::icon_check, { box.x + chip_leading * scale, box.y, chip_mark * scale, box.height }, glyph_font, foreground);
                const float text_left { draw_chip_lead(context, config, box, content_left, foreground) };
                static_cast<void>(draw_text_within(context.canvas, config.label, text_left, baseline, std::max(0.0f, right - text_left), font, foreground));
                return;
            }
            // 꺼진 칩은 체크 자리까지 합친 안쪽 폭의 가운데에 앞 요소와 글을 함께 둔다.
            const float inner_left { box.x + chip_leading * scale };
            const float inner_width { std::max(0.0f, box.width - (chip_leading + chip_trailing) * scale) };
            const float lead { chip_lead_width(config) * scale };
            const float group { std::min(lead + measure_text(config.label, font), inner_width) };
            const float text_left { draw_chip_lead(context, config, box, inner_left + (inner_width - group) / 2.0f, foreground) };
            static_cast<void>(draw_text_within(context.canvas, config.label, text_left, baseline, std::max(0.0f, right - text_left), font, foreground));
        }
    }

    check_state aggregate_check(const std::span<const check_state> children) noexcept
    {
        std::optional<check_state> first {};
        for (const check_state state : children)
        {
            if (state == check_state::none)
                continue;
            if (state == check_state::mixed || (first.has_value() && state != *first))
                return check_state::mixed;
            first = state;
        }
        return first.value_or(check_state::unchecked);
    }

    check_element::check_element(check_config config)
        : ui_element { ui_element_id { ui_element_kind::check, config.owner } }
        , config_ { std::move(config) }
    {
        // 액션이 없으면 눌리지 않는다 — 커서도 툴팁도 그때만 뜻이 생긴다.
        if (config_.toggle == nullptr)
            return;
        set_cursor(ui_cursor::hand);
        set_tooltip(config_.tooltip);
        set_action(ui_trigger::left_click, config_.toggle);
    }

    float check_element::height_for(const check_config& config) noexcept
    {
        return height_for(config, default_ui_style().metrics);
    }

    float check_element::height_for(const check_config& config, const ui_metrics& metrics) noexcept
    {
        return scaled_control_height(button_like(config.style) ? metrics.controls.control_height : metrics.controls.row_height);
    }

    float check_element::indicator_width_for(const check_config& config) noexcept
    {
        return indicator_width_for(config, default_ui_style().metrics);
    }

    float check_element::indicator_width_for(const check_config& config, const ui_metrics& metrics) noexcept
    {
        if (button_like(config.style))
            return 0.0f;
        return config.style == check_style::toggle_switch ? metrics.controls.switch_width : box_size_of(config, metrics);
    }

    void check_element::arrange(const arrange_context& context)
    {
        const float scale { context.scale > 0.0f ? context.scale : 1.0f };
        const measure_context measure { context.measure() };
        const ui_metrics& metrics { measure.style_metrics() };
        const float base { button_like(config_.style) ? text_button_height : check_row_height };
        const float height { fitted_extent(height_for(config_, metrics), base, context.slot.height / scale) };
        // 가운데 자리는 내린 정수 픽셀이다. 홀수 픽셀이 남아도 표시의 선이 두 줄에 걸치지 않는다.
        const float offset { std::max(0.0f, std::floor((context.slot.height - height * scale) / 2.0f)) };
        set_bounds({ context.slot.x, context.slot.y + offset, context.slot.width, height * scale });

        indicator_ = {};
        if (button_like(config_.style))
            return;
        // 줄이 줄었으면 표시도 줄 안에 든다. 앱이 정한 상자 크기(`box_size`)는 그대로다.
        const float width { indicator_width_for(config_, metrics) };
        if (config_.style == check_style::toggle_switch)
        {
            const float own { metrics.controls.switch_height };
            const float fitted { fitted_extent(own, check_switch_height, height) };
            indicator_ = { own > 0.0f ? width * (fitted / own) : width, fitted };
        }
        else
        {
            const float side { config_.box_size > 0.0f ? width : fitted_extent(width, check_box_size, height) };
            indicator_ = { side, side };
        }
    }

    rect_f check_element::indicator_bounds(const float scale) const noexcept
    {
        const rect_f box { bounds() };
        const float height { indicator_.height * scale };
        return { box.x + check_inset * scale, box.y + (box.height - height) / 2.0f, indicator_.width * scale, height };
    }

    void check_element::draw(draw_context& context, const interaction_snapshot& interaction) const
    {
        const float scale { context.scale > 0.0f ? context.scale : 1.0f };
        const rect_f box { bounds() };
        if (config_.style == check_style::toggle_chip)
        {
            draw_chip(context, box, config_, id(), interaction, enabled());
            return;
        }
        if (config_.style == check_style::toggle_button)
        {
            text_button_config button {};
            button.text = config_.label;
            button.visual = config_.checked ? text_button_visual::accent : text_button_visual::normal;
            text_button_element visual { id(), std::move(button) };
            visual.set_enabled(enabled());
            visual.arrange({ box, scale });
            visual.draw(context, interaction);
            if (config_.checked)
            {
                SkPaint border { solid_paint(enabled() ? context.palette.accent : context.palette.disabled_foreground) };
                border.setStyle(SkPaint::kStroke_Style);
                border.setStrokeWidth(scale);
                const float radius { context.metrics.control_corner_radius * scale };
                context.canvas.drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(box.x, box.y, box.width, box.height), radius, radius), border);
            }
            return;
        }
        draw_hover_fill(context, box, id(), interaction, enabled(), context.metrics.control_corner_radius);

        // 꺼진 표시의 선과 켜진 표시의 채움은 팔레트의 역할로만 고른다.
        //  - 고대비의 hover 채움 위에서는 선·채움이 짝 색이 되므로, 채운 표시 위의 체크·손잡이는 채움 바탕색으로 판다.
        const bool filled { hover_fill_shown(interaction, id(), enabled()) };
        const ui_color line { ink_over_hover_fill(context, filled, enabled() ? context.palette.control_border : context.palette.disabled_foreground) };
        const ui_color fill { ink_over_hover_fill(context, filled, enabled() ? context.palette.accent : context.palette.disabled_foreground) };
        ui_color on_mark { enabled() ? context.palette.accent_foreground : context.palette.window_background };
        if (filled && context.theme == color_theme::high_contrast)
            on_mark = context.palette.button_hover_background;
        const rect_f mark { indicator_bounds(scale) };
        // 일부 상태는 체크박스에만 있다 (`check_config::mixed`).
        const bool mixed { config_.mixed && config_.style == check_style::checkbox };
        SkPaint stroke { solid_paint(config_.checked || mixed ? fill : line) };
        stroke.setStyle(SkPaint::kStroke_Style);
        stroke.setStrokeWidth(1.5f * scale);
        stroke.setAntiAlias(true);
        SkPaint solid { solid_paint(fill) };
        solid.setAntiAlias(true);

        switch (config_.style)
        {
        case check_style::toggle_button:
        case check_style::toggle_chip:
            break;
        case check_style::checkbox: {
            const SkRect shape { SkRect::MakeXYWH(mark.x, mark.y, mark.width, mark.height) };
            // 상자별 모서리가 테마 값보다 앞선다. 한 변의 절반을 넘지 않는다.
            const float chosen { std::isfinite(config_.corner_radius) && config_.corner_radius >= 0.0f ? config_.corner_radius : context.metrics.control_corner_radius };
            const float radius { std::min(chosen * scale, mark.width / 2.0f) };
            if (mixed)
            {
                // 채운 네모 위의 가운데 줄이다. 켜짐과 같은 채움이라 "무언가 켜져 있다"가 보이고, 표시가 달라
                // 전부 켜진 것과 갈린다. 고대비에서도 채움과 줄이 팔레트의 짝(accent·accent_foreground)이라 대비가 산다.
                context.canvas.drawRRect(SkRRect::MakeRectXY(shape, radius, radius), solid);
                SkPaint dash { solid_paint(on_mark) };
                dash.setStyle(SkPaint::kStroke_Style);
                dash.setStrokeWidth(1.8f * scale);
                dash.setAntiAlias(true);
                dash.setStrokeCap(SkPaint::kRound_Cap);
                const float middle_y { mark.y + mark.height / 2.0f };
                context.canvas.drawLine(mark.x + mark.width * 0.26f, middle_y, mark.x + mark.width * 0.74f, middle_y, dash);
            }
            else if (config_.checked)
            {
                context.canvas.drawRRect(SkRRect::MakeRectXY(shape, radius, radius), solid);
                // 채운 네모 위의 체크 표시다.
                // 꺼진 칸은 회색 채움 위에 바탕색으로 판 표시다.
                SkPaint tick { solid_paint(on_mark) };
                tick.setStyle(SkPaint::kStroke_Style);
                tick.setStrokeWidth(1.8f * scale);
                tick.setAntiAlias(true);
                tick.setStrokeCap(SkPaint::kRound_Cap);
                // 체크 표시는 꺾인 두 선이다.
                const float left_x { mark.x + mark.width * 0.24f };
                const float left_y { mark.y + mark.height * 0.52f };
                const float knee_x { mark.x + mark.width * 0.43f };
                const float knee_y { mark.y + mark.height * 0.72f };
                const float right_x { mark.x + mark.width * 0.78f };
                const float right_y { mark.y + mark.height * 0.30f };
                context.canvas.drawLine(left_x, left_y, knee_x, knee_y, tick);
                context.canvas.drawLine(knee_x, knee_y, right_x, right_y, tick);
            }
            else
                context.canvas.drawRRect(SkRRect::MakeRectXY(shape, radius, radius), stroke);
            break;
        }
        case check_style::radio: {
            context.canvas.drawOval(SkRect::MakeXYWH(mark.x, mark.y, mark.width, mark.height), stroke);
            if (config_.checked)
            {
                const float dot { mark.width * 0.42f };
                const float inset { (mark.width - dot) / 2.0f };
                context.canvas.drawOval(SkRect::MakeXYWH(mark.x + inset, mark.y + inset, dot, dot), solid);
            }
            break;
        }
        case check_style::toggle_switch: {
            const float radius { mark.height / 2.0f };
            const SkRect track { SkRect::MakeXYWH(mark.x, mark.y, mark.width, mark.height) };
            if (config_.checked)
                context.canvas.drawRRect(SkRRect::MakeRectXY(track, radius, radius), solid);
            else
                context.canvas.drawRRect(SkRRect::MakeRectXY(track, radius, radius), stroke);

            // 손잡이는 꺼짐이면 왼쪽, 켜짐이면 오른쪽 끝에 붙는다.
            const float knob { mark.height - 5.0f * scale };
            const float slack { (mark.height - knob) / 2.0f };
            const float knob_x { config_.checked ? mark.x + mark.width - knob - slack : mark.x + slack };
            SkPaint handle { solid_paint(config_.checked ? on_mark : line) };
            handle.setAntiAlias(true);
            context.canvas.drawOval(SkRect::MakeXYWH(knob_x, mark.y + slack, knob, knob), handle);
            break;
        }
        }

        if (config_.label.empty())
            return;
        const float text_left { mark.x + mark.width + check_gap * scale };
        const float text_width { box.x + box.width - check_inset * scale - text_left };
        if (text_width <= 0.0f)
            return;
        const SkFont font { make_text_font(context, { .size = context.metrics.body_font_size, .weight = context.metrics.font_weights.body_text }) };
        const SkPaint foreground { solid_paint(ink_over_hover_fill(context, filled, enabled() ? context.palette.primary_foreground : context.palette.disabled_foreground)) };
        static_cast<void>(draw_text_within(context.canvas, config_.label, text_left, box.y + centered_text_baseline(font, box.height), text_width, font, foreground));
    }
    access_info check_element::accessibility() const
    {
        access_info info {};
        switch (config_.style)
        {
        case check_style::toggle_button:
        case check_style::toggle_chip:
            info.role = access_role::button;
            break;
        case check_style::checkbox:
            info.role = access_role::check_box;
            break;
        case check_style::radio:
            info.role = access_role::radio_button;
            break;
        case check_style::toggle_switch:
            info.role = access_role::toggle_switch;
            break;
        }
        // 라벨이 밖에 있는 칸(표 안)은 접근 이름 술어가 답한다. 표는 tooltip에 행 이름을 적어 그 끝자리로 읽힌다.
        //  - 앱이 `set_access_name`을 달았으면 그것이 라벨보다 앞선다 ("체크" → "파일 3 선택").
        info.name = explicit_access_name().empty() == false ? explicit_access_name() : config_.label.empty() ? access_name()
                                                                                                             : config_.label;
        // 라디오는 켬/끔이 아니라 **묶음 안의 하나를 고르는** 값이다.
        // UIA도 그래서 Toggle이 아니라 SelectionItem으로 읽는다
        // (accessibility-action-design.md).
        if (config_.style == check_style::radio)
            info.selected = config_.checked;
        else
            info.checked = config_.checked;
        info.mixed = config_.mixed && config_.style == check_style::checkbox;
        return info;
    }

    std::optional<size_f> check_element::preferred_size(const measure_context& context, const float available_width) const
    {
        static_cast<void>(available_width);
        if (config_.style == check_style::toggle_button)
        {
            text_button_config button {};
            button.text = config_.label;
            const text_button_element visual { id(), std::move(button) };
            return visual.preferred_size(context, available_width);
        }
        if (config_.style == check_style::toggle_chip)
        {
            // 켬/끔과 무관하게 체크 자리를 넣어 잰다 — 그리기의 자리와 같다.
            const float text { std::ceil(context.text_width(config_.label, context.style_metrics().body_font_size, { context.style_metrics().font_weights.body_text })) };
            return size_f { chip_leading + chip_mark + chip_mark_gap + chip_lead_width(config_) + text + chip_trailing, height_for(config_, context.style_metrics()) };
        }
        // 그리기의 자리와 같다 — 안쪽 여백, 표시 부분, 간격과 글, 오른쪽 안쪽 여백이다.
        float width { check_inset + indicator_width_for(config_, context.style_metrics()) + check_inset };
        if (config_.label.empty() == false)
            width += check_gap + std::ceil(context.text_width(config_.label, context.style_metrics().body_font_size, { context.style_metrics().font_weights.body_text }));
        return size_f { width, height_for(config_, context.style_metrics()) };
    }
}

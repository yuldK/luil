#include "luil/ui/toast_element.h"

#include "luil/generated/codicons.h"
#include "luil/ui/button_element.h"
#include "luil/ui/dialog_elements.h"
#include "luil/ui/draw_primitives.h"
#include "luil/ui/font_scale.h"
#include "luil/ui/text_block.h"
#include "ui/default_text.h"
#include "ui/severity_paint.h"
#include "ui/text_button_paint.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRRect.h"
#include "include/core/SkRect.h"
#include "include/core/SkTypeface.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <utility>

namespace luil {
    namespace {
        // 몸통 안쪽 여백, 글리프 칸, 글리프와 글 사이, 글과 단추 사이다 (논리 픽셀).
        constexpr float toast_inset { 10.0f };
        constexpr float toast_glyph_size { 16.0f };
        constexpr float toast_glyph_gap { 8.0f };
        constexpr float toast_action_reserve { 16.0f };
        // 동작 단추와 닫기 단추 사이, 단추와 토스트 오른쪽 가장자리 사이다.
        constexpr float toast_button_gap { 4.0f };
        constexpr float toast_button_inset { 8.0f };
        // 여러 줄 토스트의 위아래 여백이다.
        constexpr float toast_vertical_padding { 10.0f };

        [[nodiscard]] bool has_action(const toast_config& config) noexcept
        {
            return config.action_label.empty() == false && config.action != nullptr;
        }

        [[nodiscard]] float action_width_of(const toast_config& config) noexcept
        {
            return std::isfinite(config.action_width) && config.action_width > 0.0f ? config.action_width : toast_action_width;
        }

        [[nodiscard]] std::size_t max_lines_of(const toast_config& config) noexcept
        {
            return config.max_lines > 0 ? config.max_lines : 1;
        }

        // 두 단추의 높이다. 스타일의 컨트롤 줄 높이와 시스템 글자 배율을 따르고, 내장 데스크톱 크기보다 작아지지 않는다.
        [[nodiscard]] float button_height_of(const ui_metrics& metrics) noexcept
        {
            return std::max(toast_close_size, scaled_control_height(metrics.controls.row_height));
        }

        // 닫기 단추의 폭이다. 글리프는 시스템 글자 배율을 따르지 않으므로 폭도 따르지 않는다. 폭까지 키우면 글자가 커질수록
        // 글 자리가 줄어든다.
        [[nodiscard]] float close_width_of(const ui_metrics& metrics) noexcept
        {
            return std::max(toast_close_size, metrics.controls.row_height);
        }

        // 글을 뺀 나머지 폭이다. 맞춤 폭을 잴 때 더하고 높이를 재거나 그릴 때 뺀다.
        [[nodiscard]] float reserved_width(const toast_config& config, const float close_width) noexcept
        {
            const float action { has_action(config) ? action_width_of(config) : 0.0f };
            const float close { config.dismiss != nullptr ? close_width : 0.0f };
            const float between { action > 0.0f && close > 0.0f ? toast_button_gap : 0.0f };
            const float buttons { action + between + close };
            const float trailing { buttons > 0.0f ? buttons + toast_action_reserve : toast_inset };
            return toast_inset + toast_glyph_size + toast_glyph_gap + trailing;
        }

        [[nodiscard]] text_block_style wrapped_style(const ui_metrics& metrics, const std::size_t max_lines) noexcept
        {
            return text_block_style {
                .font = { .size = metrics.body_font_size, .weight = metrics.font_weights.body_text },
                .wrap = true,
                .max_lines = max_lines,
            };
        }
    }

    toast_element::toast_element(toast_config config)
        : ui_element { ui_element_id { ui_element_kind::toast, config.id } }
        , config_ { std::move(config) }
    {
        // 토스트는 내용 위에 뜨는 표면이다.
        // 액션 버튼이 없어도 몸통 클릭이 아래 element로 새지 않는다.
        set_hit_opaque(true);
        // 포인터가 위에 있는지는 hover 영역으로 센다. 초점·누름과 합쳐 `attention`을 내는 것은 controller다.
        if (config_.attention != nullptr)
            set_hover_region(hover_region_target {});

        // 만료가 있는 알림의 단추는 Tab 자리가 아니다. 초점이 얹힌 채 사라지면 다음 Tab이 갈 곳을 잃는다.
        // 그 단추에는 `ui_command::focus_toasts`로 들어간다.
        const bool expiring { config_.duration.count() > 0 };
        if (has_action(config_))
        {
            auto action { std::make_unique<text_button_element>(ui_element_id { ui_element_kind::toast_action, config_.id }, text_button_config { .text = config_.action_label }) };
            if (expiring)
                action->set_tab_stop(false);
            action->set_cursor(ui_cursor::hand);
            if (config_.action_tooltip.empty() == false)
                action->set_tooltip(config_.action_tooltip);
            // 다 흐려진 토스트는 앱이 목록에서 지울 때까지 tree에 남는다. 그동안 보이지 않는 단추가 눌려 동작을 내면 유령이므로,
            // 만료 시각이 지난 누름은 아무것도 내지 않는다. 시계를 멈춘 토스트는 보이므로 받는다.
            //  - 누름에는 시각이 실리지 않아(`ui_action_context`) 누름을 처리하는 순간의 시계로 견준다.
            //  - 몸통은 그 자리의 누름을 여전히 흡수한다 (`hit_opaque`). 그 틈은 앱이 만료 시각에 지우는 것으로 닫힌다.
            ui_action pressed { config_.action };
            if (expiring && config_.paused == false)
                pressed = [action = std::move(pressed), expires = config_.shown_at + config_.duration](const ui_action_context& context) -> std::vector<input_action> {
                    if (std::chrono::steady_clock::now() >= expires)
                        return {};
                    return action(context);
                };
            action->set_action(ui_trigger::left_click, std::move(pressed));
            // 잠깐 뜨는 알림을 누르는 것이 쓰던 입력 칸의 초점을 거두지 않는다.
            action->set_preserve_pointer_focus(expiring);
            action_ = action.get();
            add_child(std::move(action));
        }
        if (config_.dismiss != nullptr)
        {
            auto close { std::make_unique<button_element>(ui_element_id { ui_element_kind::toast_close, config_.id }, button_config { .glyph = codicons::icon_close, .role = button_visual_role::toolbar }) };
            const std::u8string name { default_text::text_or_default(config_.close_tooltip, default_text::info_bar_close()) };
            close->set_tooltip(name);
            close->set_access_name(name);
            if (expiring)
                close->set_tab_stop(false);
            close->set_cursor(ui_cursor::hand);
            close->set_action(ui_trigger::left_click, config_.dismiss);
            close->set_preserve_pointer_focus(expiring);
            close_ = close.get();
            add_child(std::move(close));
        }
    }

    float toast_element::action_width_for(const measure_context& context, const std::u8string_view label)
    {
        return std::max(toast_action_width, text_button_preferred_width(text_button_config { .text = std::u8string { label } }, context));
    }

    float toast_element::height_for(const toast_config& config, const measure_context& context, const float width)
    {
        // 단추가 커지면 위아래에 단추 사이의 틈만큼을 남기도록 토스트도 높인다.
        const bool buttons { has_action(config) || config.dismiss != nullptr };
        const float lowest { buttons ? std::max(toast_height, button_height_of(context.style_metrics()) + 2.0f * toast_button_gap) : toast_height };
        const std::size_t max_lines { max_lines_of(config) };
        if (max_lines <= 1)
            return lowest;
        const float text_width { width - reserved_width(config, close_width_of(context.style_metrics())) };
        if (text_width <= 0.0f || config.text.empty())
            return lowest;
        const text_block_layout layout { measure_text_block(context, config.text, wrapped_style(context.style_metrics(), max_lines), text_width) };
        return std::max(lowest, std::ceil(layout.height) + 2.0f * toast_vertical_padding);
    }

    std::optional<size_f> toast_element::preferred_size(const measure_context& context, const float available_width) const
    {
        float width { std::max(0.0f, available_width) };
        if (std::isfinite(available_width) == false)
        {
            // 가로 맞춤 항목은 폭 제한 없이 묻는다. 글 한 줄과 양옆 부품이 들어갈 자리를 먼저 알린다.
            const ui_metrics& metrics { context.style_metrics() };
            const float text { context.text_width(config_.text, metrics.body_font_size, { metrics.font_weights.body_text }) };
            width = std::ceil(text) + reserved_width(config_, close_width_of(metrics));
            if (std::isfinite(width) == false)
                return std::nullopt;
        }
        return size_f { width, height_for(config_, context, width) };
    }

    float toast_element::opacity_at(const std::chrono::steady_clock::time_point now) const noexcept
    {
        if (config_.duration.count() <= 0 || config_.paused)
            return 1.0f;
        const auto remaining { config_.shown_at + config_.duration - now };
        if (remaining <= std::chrono::steady_clock::duration::zero())
            return 0.0f;
        if (remaining >= toast_fade)
            return 1.0f;
        return std::chrono::duration<float, std::milli>(remaining).count() / std::chrono::duration<float, std::milli>(toast_fade).count();
    }

    const std::function<input_action(bool attended)>& toast_element::attention() const noexcept
    {
        return config_.attention;
    }

    void toast_element::arrange(const arrange_context& context)
    {
        set_bounds(context.slot);
        const float scale { context.scale > 0.0f ? context.scale : 1.0f };
        const ui_metrics& metrics { context.measure().style_metrics() };
        close_width_ = close_width_of(metrics);
        const float button_height { button_height_of(metrics) * scale };
        const float close_width { close_width_ * scale };
        const float top { context.slot.y + (context.slot.height - button_height) / 2.0f };
        float right { context.slot.x + context.slot.width - toast_button_inset * scale };
        // 단추는 토스트의 부품이라 토스트가 꺼지면 함께 꺼진다. 닫기가 오른쪽 끝이고 동작 단추가 그 왼쪽이다.
        if (close_ != nullptr)
        {
            close_->set_parent_enabled(enabled());
            close_->arrange(context.for_child({ right - close_width, top, close_width, button_height }));
            right -= close_width + toast_button_gap * scale;
        }
        if (action_ != nullptr)
        {
            const float width { action_width_of(config_) * scale };
            action_->set_parent_enabled(enabled());
            action_->arrange(context.for_child({ right - width, top, width, button_height }));
        }
    }

    void toast_element::draw(draw_context& context, const interaction_snapshot& interaction) const
    {
        const float opacity { opacity_at(context.now) };
        if (opacity <= 0.0f)
            return;

        const float scale { context.scale > 0.0f ? context.scale : 1.0f };
        const rect_f box { bounds() };
        const SkRect body { SkRect::MakeXYWH(box.x, box.y, box.width, box.height) };
        // 흐려짐은 토스트 전체(액션 버튼 포함)에 함께 적용한다.
        const bool faded { opacity < 1.0f };
        if (faded)
            context.canvas.saveLayerAlphaf(&body, opacity);

        const float radius { 6.0f * scale };
        // 몸은 심각도와 무관한 중립 바탕이다. 심각도는 글리프와 그 색이 말한다.
        context.canvas.drawRRect(SkRRect::MakeRectXY(body, radius, radius), solid_paint(context.palette.raised_background));
        draw_inset_border(context.canvas, box, radius, scale, context.palette.tooltip_border);

        const float inset { toast_inset * scale };
        const float glyph_size { toast_glyph_size * scale };
        const SkFont glyph_font { sk_ref_sp(context.codicon_typeface), 14.0f * scale };
        const SkPaint severity { solid_paint(severity_color(context.palette, config_.severity)) };
        draw_centered_glyph(context.canvas, severity_glyph(config_.severity), { box.x + inset, box.y, glyph_size, box.height }, glyph_font, severity);

        const float text_left { box.x + inset + glyph_size + toast_glyph_gap * scale };
        const float text_width { box.width - reserved_width(config_, close_width_) * scale };
        const std::size_t max_lines { max_lines_of(config_) };
        if (text_width > 0.0f && max_lines > 1)
        {
            // 여러 줄 글은 위아래 여백 안에서 세로 가운데에 선다. 한 줄로 들어가는 글도 같은 자리다.
            const float padding { toast_vertical_padding * scale };
            const SkPaint foreground { solid_paint(context.palette.primary_foreground) };
            static_cast<void>(draw_text_block(context, config_.text, { text_left, box.y + padding, text_width, std::max(0.0f, box.height - 2.0f * padding) }, wrapped_style(context.metrics, max_lines), foreground));
        }
        else if (text_width > 0.0f)
        {
            const SkFont font { make_text_font(context, { .size = context.metrics.body_font_size, .weight = context.metrics.font_weights.body_text }) };
            const SkPaint foreground { solid_paint(context.palette.primary_foreground) };
            static_cast<void>(draw_text_within(context.canvas, config_.text, text_left, box.y + centered_text_baseline(font, box.height), text_width, font, foreground));
        }

        draw_children(context, interaction);
        if (faded)
            context.canvas.restore();
    }

    std::optional<std::chrono::steady_clock::time_point> toast_element::next_update(const update_context& context, const interaction_snapshot& interaction) const
    {
        static_cast<void>(interaction);
        if (config_.duration.count() <= 0 || config_.paused)
            return std::nullopt;

        // 흐려지기 전에는 그 시작 시각까지 그대로다.
        const auto fade_begin { config_.shown_at + config_.duration - toast_fade };
        if (context.now < fade_begin)
            return fade_begin;
        // 흐려지는 동안은 계속 움직인다.
        if (context.now < config_.shown_at + config_.duration)
            return context.now;
        // 다 사라졌다.
        // 목록에서 지우는 것은 앱 몫이라 다시 그릴 것이 없다.
        return std::nullopt;
    }

    toast_stack_element::toast_stack_element(toast_stack_config config, std::vector<toast_config> toasts)
        : ui_element { ui_element_id { ui_element_kind::toast_stack, config.owner } }
        , config_ { std::move(config) }
    {
        // 최대 개수를 넘는 설정은 element로 만들지 않는다.
        const std::size_t count { toasts.size() < config_.maximum_count ? toasts.size() : config_.maximum_count };
        for (std::size_t index = 0; index < count; ++index)
        {
            auto toast { std::make_unique<toast_element>(std::move(toasts[index])) };
            toasts_.push_back(toast.get());
            add_child(std::move(toast));
        }
    }

    void toast_stack_element::arrange(const arrange_context& context)
    {
        set_bounds(context.slot);
        const float scale { context.scale > 0.0f ? context.scale : 1.0f };
        const float width { config_.width * scale };
        const float margin { config_.margin * scale };
        const float spacing { config_.spacing * scale };
        const toast_corner corner { config_.corner };
        const bool at_left { corner == toast_corner::top_left || corner == toast_corner::bottom_left };
        const bool at_center { corner == toast_corner::top_center || corner == toast_corner::bottom_center };
        const bool at_top { corner == toast_corner::top_left || corner == toast_corner::top_right || corner == toast_corner::top_center };
        const float x { at_center ? context.slot.x + (context.slot.width - width) / 2.0f : at_left ? context.slot.x + margin
            : context.slot.x + context.slot.width - margin - width
        };

        // 높이는 장마다 다를 수 있다 (`max_lines`). 모서리에서부터 높이와 간격을 더해 간다.
        const measure_context measure { context.measure() };
        float offset { margin };
        for (toast_element* toast : toasts_)
        {
            const std::optional<size_f> size { toast->preferred_size(measure, config_.width) };
            const float height { (size.has_value() ? size->height : toast_height) * scale };
            const float y { at_top ? context.slot.y + offset : context.slot.y + context.slot.height - offset - height };
            toast->set_parent_enabled(enabled());
            toast->arrange(context.for_child({ x, y, width, height }));
            offset += height + spacing;
        }
    }

    void toast_stack_element::draw(draw_context& context, const interaction_snapshot& interaction) const
    {
        draw_children(context, interaction);
    }
    access_info toast_element::accessibility() const
    {
        return { .role = access_role::alert, .name = config_.text };
    }
}

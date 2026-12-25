#include "luil/ui/theme_picker_element.h"

#include "luil/theme/ui_style.h"
#include "luil/theme/ui_theme.h"
#include "luil/ui/draw_primitives.h"
#include "luil/ui/text_block.h"
#include "ui/default_text.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPathBuilder.h"
#include "include/core/SkRRect.h"
#include "include/core/SkTypeface.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>
#include <vector>

namespace luil {
    namespace {
        constexpr float label_height { 26.0f };
        // 비활성 견본을 옅게 그리는 alpha다 (color picker의 비활성과 같은 값).
        constexpr float disabled_swatch_alpha { 0.4f };
        constexpr std::array preferences { theme_preference::light, theme_preference::system, theme_preference::dark };

        [[nodiscard]] ui_element_id card_id(const theme_picker_config& config, const theme_preference value)
        {
            return { ui_element_kind::choice, config.owner + u8"/" + std::u8string { theme_preference_name(value) } };
        }

        [[nodiscard]] float preview_height(const theme_picker_config& config) noexcept
        {
            return std::max(32.0f, config.preview_height);
        }

        // 카드 한 장의 폭이다 (논리 픽셀). 받은 폭보다 넓으면 받은 폭으로 줄인다.
        [[nodiscard]] float card_width(const theme_picker_config& config, const float width) noexcept
        {
            return std::max(0.0f, std::min(std::max(48.0f, config.card_width), width));
        }

        // 한 줄에 놓이는 카드 수다 (1~3).
        [[nodiscard]] std::size_t card_columns(const theme_picker_config& config, const float width) noexcept
        {
            const float gap { std::max(0.0f, config.gap) };
            const float pitch { card_width(config, width) + gap };
            if (pitch <= 0.0f)
                return 1u;
            const auto fit { static_cast<std::size_t>(std::max(1.0f, std::floor((width + gap) / pitch))) };
            return std::min(fit, preferences.size());
        }

        // 견본의 한 변과 사이다 (논리 픽셀, `ui_control_sizes`).
        struct swatch_layout
        {
            float size { ui_control_sizes {}.accent_swatch_size };
            float gap { ui_control_sizes {}.accent_swatch_gap };

            [[nodiscard]] float pitch() const noexcept
            {
                return size + gap;
            }
        };

        // 앱이 적은 칸, config의 스타일, 받은 치수 차례다. 높이 함수와 배치가 함께 쓴다.
        [[nodiscard]] swatch_layout swatch_layout_of(const accent_picker_config& config, const ui_metrics& metrics) noexcept
        {
            const ui_control_sizes& sizes { config.style != nullptr ? config.style->metrics.controls : metrics.controls };
            return {
                std::max(1.0f, config.swatch_size.value_or(sizes.accent_swatch_size)),
                std::max(0.0f, config.swatch_gap.value_or(sizes.accent_swatch_gap)),
            };
        }

        [[nodiscard]] const ui_style& style_of(const accent_picker_config& config) noexcept
        {
            return config.style != nullptr ? *config.style : default_ui_style();
        }

        [[nodiscard]] bool shows_system(const accent_picker_config& config) noexcept
        {
            return config.include_system && system_accent().has_value();
        }

        // 한 줄에 놓이는 견본 수다. 드는 만큼으로 줄 수를 정한 뒤 그 줄 수에 고르게 나눈다.
        [[nodiscard]] std::size_t swatch_columns(const swatch_layout& layout, const float width, const std::size_t count) noexcept
        {
            const auto fit { static_cast<std::size_t>(std::max(1.0f, std::floor((width + layout.gap) / layout.pitch()))) };
            if (count == 0u)
                return fit;
            const std::size_t rows { (count + fit - 1u) / fit };
            return (count + rows - 1u) / rows;
        }

        [[nodiscard]] float swatches_height(const swatch_layout& layout, const float width, const std::size_t count) noexcept
        {
            const std::size_t columns { swatch_columns(layout, width, count) };
            const std::size_t rows { (count + columns - 1u) / columns };
            return rows == 0 ? 0.0f : static_cast<float>(rows) * layout.pitch() - layout.gap;
        }

        class accent_swatch final : public ui_element
        {
        public:
            accent_swatch(const accent_picker_config& config, const accent_definition& accent, const bool selected)
                : ui_element { ui_element_id { ui_element_kind::choice, config.owner + u8"/" + std::u8string { accent.id } } }
                , accent_ { accent }
                , selected_ { selected }
                , name_ { accent_label(accent) }
            {
                set_tooltip(name_);
                set_search_label(name_);
                if (config.select)
                {
                    set_cursor(ui_cursor::hand);
                    set_action(ui_trigger::left_click, [select = config.select, key = std::u8string { accent.id }](const ui_action_context&) { return std::vector<input_action> { select(key) }; });
                }
            }

            void arrange(const arrange_context& context) override
            {
                set_bounds(context.slot);
            }

            void draw(draw_context& context, const interaction_snapshot& interaction) const override
            {
                const float scale { context.scale > 0.0f ? context.scale : 1.0f };
                const rect_f box { bounds() };
                const float cx { box.x + box.width / 2.0f };
                const float cy { box.y + box.height / 2.0f };
                const float radius { std::min(box.width, box.height) / 2.0f - 5.0f * scale };
                if (radius <= 0.0f)
                    return;
                // 견본의 색은 내용이라 비활성은 색을 바꾸지 않고 옅게 그린다. 테, 고리, 체크는 팔레트의 역할색이라 옅게 하지
                // 않고 비활성 글자색으로 그린다 (color picker와 같다).
                const bool dim { enabled() == false };
                // 고대비에는 강조색이 적용되지 않는다. 색은 고르는 이름표로만 쓰고, 바탕과 갈리는 일은 테가 맡는다.
                const bool contrast { context.theme == color_theme::high_contrast };
                const color_theme side { contrast ? (is_dark_background(context.palette.window_background) ? color_theme::dark : color_theme::light) : context.theme };
                const ui_color color { accent_.for_theme(side).accent };
                SkPaint fill { solid_paint(color) };
                if (dim)
                    fill.setAlphaf(fill.getAlphaf() * disabled_swatch_alpha);
                context.canvas.drawCircle(cx, cy, radius, fill);
                if (contrast)
                {
                    SkPaint edge { solid_paint(dim ? context.palette.disabled_foreground : context.palette.control_border) };
                    edge.setStyle(SkPaint::kStroke_Style);
                    edge.setStrokeWidth(scale);
                    context.canvas.drawCircle(cx, cy, radius - 0.5f * scale, edge);
                }
                if (selected_ || interaction.hovered == id())
                {
                    SkPaint ring { solid_paint(dim ? context.palette.disabled_foreground : context.palette.primary_foreground) };
                    ring.setStyle(SkPaint::kStroke_Style);
                    ring.setStrokeWidth((selected_ ? 2.0f : 1.0f) * scale);
                    context.canvas.drawCircle(cx, cy, radius + 3.0f * scale, ring);
                }
                if (selected_)
                {
                    // 옅어진 색은 바탕에 가까워 온전한 색에 맞춘 체크 색이 읽히지 않는다.
                    SkPaint tick { solid_paint(dim ? context.palette.disabled_foreground : foreground_on(color)) };
                    tick.setStrokeWidth(1.8f * scale);
                    tick.setStrokeCap(SkPaint::kRound_Cap);
                    context.canvas.drawLine(cx - 4.0f * scale, cy, cx - 1.0f * scale, cy + 3.0f * scale, tick);
                    context.canvas.drawLine(cx - 1.0f * scale, cy + 3.0f * scale, cx + 5.0f * scale, cy - 4.0f * scale, tick);
                }
            }

            [[nodiscard]] access_info accessibility() const override
            {
                return { .role = access_role::radio_button, .name = name_, .selected = selected_ };
            }

        private:
            accent_definition accent_ {};
            bool selected_ { false };
            std::u8string name_ {};
        };

        class theme_card final : public ui_element
        {
        public:
            theme_card(const theme_picker_config& config, const theme_preference value, std::u8string label)
                : ui_element { card_id(config, value) }
                , value_ { value }
                , label_ { std::move(label) }
                , selected_ { value == config.selected }
                , accent_id_ { config.accent_id }
                , style_ { config.style }
            {
                set_search_label(label_);
                if (config.select)
                {
                    set_cursor(ui_cursor::hand);
                    set_action(ui_trigger::left_click, [select = config.select, value](const ui_action_context&) { return std::vector<input_action> { select(value) }; });
                }
            }

            void arrange(const arrange_context& context) override
            {
                set_bounds(context.slot);
                // 문맥의 스타일은 배치 동안만 산다. 팔레트로 접어 둔다.
                const ui_style& style { style_ != nullptr ? *style_ : context.app_style() };
                const accent_definition accent { accent_for(style, accent_id_) };
                dark_ = color_palette_for(style, color_theme::dark, accent);
                light_ = color_palette_for(style, color_theme::light, accent);
            }

            [[nodiscard]] access_info accessibility() const override
            {
                return { .role = access_role::radio_button, .name = label_, .selected = selected_ };
            }

            void draw(draw_context& context, const interaction_snapshot& interaction) const override
            {
                const float scale { context.scale > 0.0f ? context.scale : 1.0f };
                const rect_f box { bounds() };
                const SkRect preview { SkRect::MakeXYWH(box.x + scale, box.y + scale, std::max(0.0f, box.width - 2.0f * scale), std::max(0.0f, box.height - (label_height + 2.0f) * scale)) };
                const SkRRect shape { SkRRect::MakeRectXY(preview, 6.0f * scale, 6.0f * scale) };
                context.canvas.save();
                context.canvas.clipRRect(shape, true);
                const auto paint_preview = [&](const ui_color_palette& palette) {
                    context.canvas.drawRect(preview, solid_paint(palette.window_background));
                    const auto block = [&](const float x, const float y, const float width, const float height, const ui_color color) {
                        context.canvas.drawRoundRect(SkRect::MakeXYWH(preview.x() + x * preview.width(), preview.y() + y * preview.height(), width * preview.width(), height * preview.height()),
                            1.5f * scale, 1.5f * scale, solid_paint(color));
                    };
                    block(0.06f, 0.08f, 0.22f, 0.035f, palette.primary_foreground);
                    block(0.06f, 0.21f, 0.13f, 0.035f, palette.accent);
                    block(0.24f, 0.21f, 0.11f, 0.035f, palette.secondary_foreground);
                    block(0.40f, 0.21f, 0.13f, 0.035f, palette.secondary_foreground);
                    block(0.06f, 0.34f, 0.58f, 0.56f, palette.surface_background);
                    block(0.69f, 0.34f, 0.25f, 0.56f, palette.surface_background);
                    for (int line = 0; line < 4; ++line)
                        block(0.11f, 0.42f + static_cast<float>(line) * 0.10f, line % 2 == 0 ? 0.43f : 0.34f, 0.026f, palette.secondary_foreground);
                    block(0.73f, 0.40f, 0.17f, 0.20f, palette.accent);
                    block(0.73f, 0.68f, 0.16f, 0.026f, palette.secondary_foreground);
                    block(0.73f, 0.78f, 0.12f, 0.026f, palette.secondary_foreground);
                };
                paint_preview(value_ == theme_preference::dark ? dark_ : light_);
                if (value_ == theme_preference::system)
                {
                    context.canvas.save();
                    SkPathBuilder diagonal {};
                    diagonal.moveTo(preview.x() + preview.width() * 0.62f, preview.top());
                    diagonal.lineTo(preview.right(), preview.top());
                    diagonal.lineTo(preview.right(), preview.bottom());
                    diagonal.lineTo(preview.x() + preview.width() * 0.38f, preview.bottom());
                    diagonal.close();
                    context.canvas.clipPath(diagonal.detach(), true);
                    paint_preview(dark_);
                    context.canvas.restore();
                }
                context.canvas.restore();
                const bool hovered { interaction.hovered == id() };
                SkPaint border { solid_paint(selected_ ? context.palette.accent : (hovered ? context.palette.primary_foreground : context.palette.control_border)) };
                border.setStyle(SkPaint::kStroke_Style);
                border.setStrokeWidth((selected_ ? 2.0f : 1.0f) * scale);
                context.canvas.drawRRect(shape, border);
                if (selected_)
                {
                    const float cx { preview.right() - 12.0f * scale };
                    const float cy { preview.top() + 12.0f * scale };
                    SkPaint badge { solid_paint(context.palette.accent) };
                    badge.setAntiAlias(true);
                    context.canvas.drawCircle(cx, cy, 8.0f * scale, badge);
                    SkPaint tick { solid_paint(context.palette.accent_foreground) };
                    tick.setStyle(SkPaint::kStroke_Style);
                    tick.setStrokeWidth(1.6f * scale);
                    tick.setStrokeCap(SkPaint::kRound_Cap);
                    tick.setAntiAlias(true);
                    context.canvas.drawLine(cx - 3.5f * scale, cy, cx - 1.0f * scale, cy + 2.5f * scale, tick);
                    context.canvas.drawLine(cx - 1.0f * scale, cy + 2.5f * scale, cx + 4.0f * scale, cy - 3.0f * scale, tick);
                }
                const SkFont font { make_text_font(context, { .size = context.metrics.body_font_size, .weight = context.metrics.font_weights.body_text }) };
                const float label_width { measure_text(label_, font) };
                const SkPaint foreground { solid_paint(enabled() ? context.palette.primary_foreground : context.palette.disabled_foreground) };
                static_cast<void>(draw_text_within(context.canvas, label_, box.x + std::max(0.0f, (box.width - label_width) / 2.0f),
                    preview.bottom() + centered_text_baseline(font, label_height * scale), box.width, font, foreground));
            }

        private:
            theme_preference value_ {};
            std::u8string label_ {};
            bool selected_ { false };
            std::u8string accent_id_ {};
            std::shared_ptr<const ui_style> style_ {};
            ui_color_palette dark_ {};
            ui_color_palette light_ {};
        };
    }

    theme_picker_element::theme_picker_element(theme_picker_config config)
        : ui_element { ui_element_id { ui_element_kind::choice_group, config.owner } }
        , config_ { std::move(config) }
    {
        // 공개 헤더는 기본 문구를 두지 않는다. 앱이 비워 둔 칸은 여기서 채운다.
        if (config_.name.empty())
            config_.name = default_text::theme_picker_name();
        for (std::size_t index = 0; index < preferences.size(); ++index)
        {
            if (config_.labels[index].empty())
                config_.labels[index] = default_text::theme_picker_label(preferences[index]);
        }

        set_focus_group(focus_axis::horizontal);
        set_focus_entry(card_id(config_, config_.selected));
        for (std::size_t index = 0; index < preferences.size(); ++index)
            add_child(std::make_unique<theme_card>(config_, preferences[index], config_.labels[index]));
    }

    float theme_picker_element::height_for(const theme_picker_config& config, const float width) noexcept
    {
        const std::size_t columns { card_columns(config, width) };
        const std::size_t rows { (preferences.size() + columns - 1u) / columns };
        const float height { preview_height(config) + label_height };
        return height * static_cast<float>(rows) + std::max(0.0f, config.gap) * static_cast<float>(rows - 1u);
    }

    void theme_picker_element::arrange(const arrange_context& context)
    {
        const float scale { context.scale > 0.0f ? context.scale : 1.0f };
        const float logical_width { context.slot.width / scale };
        const std::size_t columns { card_columns(config_, logical_width) };
        set_focus_group(columns == 1u ? focus_axis::vertical : focus_axis::horizontal);
        set_bounds({ context.slot.x, context.slot.y, context.slot.width, height_for(config_, logical_width) * scale });
        const float gap { std::max(0.0f, config_.gap) * scale };
        const float width { card_width(config_, logical_width) * scale };
        const float height { (preview_height(config_) + label_height) * scale };
        for (std::size_t index = 0; index < children().size(); ++index)
        {
            const auto column { static_cast<float>(index % columns) };
            const auto row { static_cast<float>(index / columns) };
            children()[index]->set_parent_enabled(enabled());
            children()[index]->arrange(context.for_child({ context.slot.x + column * (width + gap), context.slot.y + row * (height + gap), width, height }));
        }
    }

    void theme_picker_element::draw(draw_context& context, const interaction_snapshot& interaction) const
    {
        draw_children(context, interaction);
    }

    access_info theme_picker_element::accessibility() const
    {
        return { .role = access_role::radio_group, .name = config_.name };
    }
    accent_picker_element::accent_picker_element(accent_picker_config config)
        : ui_element { ui_element_id { ui_element_kind::choice_group, config.owner } }
        , config_ { std::move(config) }
    {
        if (config_.name.empty())
            config_.name = default_text::accent_picker_name();
        set_focus_group(focus_axis::horizontal);

        const ui_style& style { style_of(config_) };
        std::vector<accent_definition> accents {};
        if (shows_system(config_))
            accents.push_back(accent_for(style, system_accent_id));
        const auto listed { accents_of(style) };
        accents.insert(accents.end(), listed.begin(), listed.end());
        // 저장된 id가 이 스타일에 없으면 화면에 적용되는 기본색을 고른 것으로 세운다.
        const accent_definition applied { accent_for(style, config_.selected) };
        set_focus_entry({ ui_element_kind::choice, config_.owner + u8"/" + std::u8string { applied.id } });
        for (const accent_definition& accent : accents)
            add_child(std::make_unique<accent_swatch>(config_, accent, accent.id == applied.id));
    }

    float accent_picker_element::height_for(const accent_picker_config& config, const float width) noexcept
    {
        return height_for(config, width, default_ui_style().metrics);
    }

    float accent_picker_element::height_for(const accent_picker_config& config, const float width, const ui_metrics& metrics) noexcept
    {
        const std::size_t count { accents_of(style_of(config)).size() + (shows_system(config) ? 1u : 0u) };
        return swatches_height(swatch_layout_of(config, metrics), width, count);
    }

    void accent_picker_element::arrange(const arrange_context& context)
    {
        const float scale { context.scale > 0.0f ? context.scale : 1.0f };
        const float width { context.slot.width / scale };
        swatch_layout layout { swatch_layout_of(config_, context.measure().style_metrics()) };
        // 스타일이 키운 견본이 받은 높이에 들지 않으면 기본 크기로 줄인다. 아래 이웃을 덮지 않는다. 앱이 적은 칸은 그대로 둔다.
        if (context.slot.height > 0.0f && swatches_height(layout, width, children().size()) * scale > context.slot.height + 0.5f)
        {
            const swatch_layout base {};
            layout = {
                config_.swatch_size.has_value() ? layout.size : std::min(layout.size, base.size),
                config_.swatch_gap.has_value() ? layout.gap : std::min(layout.gap, base.gap),
            };
        }
        const std::size_t columns { swatch_columns(layout, width, children().size()) };
        set_bounds({ context.slot.x, context.slot.y, context.slot.width, swatches_height(layout, width, children().size()) * scale });
        const float pitch { layout.pitch() * scale };
        const float side { std::min(layout.size * scale, context.slot.width) };
        for (std::size_t index = 0; index < children().size(); ++index)
        {
            const float x { context.slot.x + static_cast<float>(index % columns) * pitch };
            const float y { context.slot.y + static_cast<float>(index / columns) * pitch };
            children()[index]->set_parent_enabled(enabled());
            children()[index]->arrange(context.for_child({ x, y, side, layout.size * scale }));
        }
    }

    void accent_picker_element::draw(draw_context& context, const interaction_snapshot& interaction) const
    {
        draw_children(context, interaction);
    }

    access_info accent_picker_element::accessibility() const
    {
        return { .role = access_role::radio_group, .name = config_.name };
    }
}

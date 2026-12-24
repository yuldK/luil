#include "luil/ui/menu_element.h"

#include "luil/generated/codicons.h"
#include "luil/theme/ui_style.h"
#include "luil/theme/ui_theme.h"
#include "luil/ui/draw_primitives.h"
#include "luil/ui/font_scale.h"
#include "luil/ui/layout_metrics.h"
#include "luil/ui/scrollbar_element.h"
#include "luil/ui/text_block.h"
#include "ui/access_key.h"
#include "ui/hover_ink.h"

#include <algorithm>
#include <cmath>

#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRRect.h"
#include "include/core/SkRect.h"
#include "include/core/SkTypeface.h"

#include <memory>
#include <utility>

namespace luil {
    namespace {
        // 메뉴 항목 한 줄이다.
        // 마우스 hover·눌림과 키보드 강조를 같은 모양으로 그린다.
        class menu_item_element final : public ui_element
        {
        public:
            menu_item_element(menu_item_config item, const menu_config& config)
                : ui_element { ui_element_id { item.kind == menu_item_kind::header ? ui_element_kind::menu_header : ui_element_kind::menu_item, item.key } }
                , item_ { std::move(item) }
                , opened_ { item_.kind != menu_item_kind::header && item_.children.empty() == false && config.opened_key == item_.key }
                , open_submenu_ { &config.open_submenu }
                , menu_ { &config }
            {
                // 메뉴가 열려 있으면 키보드는 메뉴의 것이다 (↑/↓/Enter/Esc).
                // Tab이 항목에 서면 메뉴는 열린 채로 초점만 밖으로 달아난다.
                set_tab_stop(false);
                // 묶음 제목은 누르지 않는 글이다. 꺼진 것이 아니라 흐리지 않고, 메뉴 항목 kind가 아니라 ↑↓·강조가 세지 않는다.
                if (item_.kind == menu_item_kind::header)
                    return;
                set_enabled(item_.enabled);
                const auto& select { item_.children.empty() ? config.select : config.open_submenu };
                if (select == nullptr)
                    return;
                const std::u8string key { item_.key };
                set_cursor(ui_cursor::hand);
                // 끝 항목은 고른 뒤의 메시지(`after_select`)를 함께 낸다. 하위 메뉴를 여는 항목은 고른 것이 아니다.
                const ui_action* const after { item_.children.empty() ? &config.after_select : nullptr };
                set_action(ui_trigger::left_click, [key, &select, after](const ui_action_context& context) -> std::vector<input_action> {
                    std::vector<input_action> actions { select(key) };
                    if (after != nullptr && *after != nullptr)
                        for (input_action& action : (*after)(context))
                            actions.push_back(std::move(action));
                    return actions;
                });
            }

            void arrange(const arrange_context& context) override
            {
                set_bounds(context.slot);
                row_height_ = menu_row_height(context.measure().style_metrics());
            }

            void draw(draw_context& context, const interaction_snapshot& interaction) const override
            {
                const float scale { context.scale > 0.0f ? context.scale : 1.0f };
                const rect_f box { bounds() };
                // 키보드 강조는 hover와 같은 자리 표시다.
                // 하위 메뉴를 연 항목도 강조로 남는다 — 포인터와 키 강조가 자식으로 옮겨 가도 어느 항목의 자식인지 보인다.
                const bool highlighted { interaction.hovered == id() || interaction.menu_highlight == id() || opened_ || shown_as_default(interaction) };
                const bool filled { enabled() && (highlighted || interaction.pressed == id()) };
                // 채움 위의 글·글리프·선은 모두 이 색을 거친다. 고대비의 채움은 highlight라 창 글자색은 묻힌다.
                const auto ink = [&context, filled](const ui_color rest) {
                    return ink_over_hover_fill(context, filled, rest);
                };
                if (filled)
                {
                    const ui_color background { interaction.pressed == id() ? context.palette.button_pressed_background : context.palette.button_hover_background };
                    const float radius { context.metrics.control_corner_radius * scale };
                    context.canvas.drawRRect(SkRRect::MakeRectXY(SkRect::MakeXYWH(box.x, box.y, box.width, box.height), radius, radius), solid_paint(background));
                }

                const float inset { 8.0f * scale };
                // 글·표식·단축키는 위 줄(`menu_row_height`)에 서고, 설명 줄은 그 아래에 선다.
                const rect_f line { box.x, box.y, box.width, item_.description.empty() || item_.kind == menu_item_kind::header ? box.height : row_height_ * scale };
                float text_left { box.x + inset };
                const SkFont glyph_font { sk_ref_sp(context.codicon_typeface), 13.0f * scale };
                const SkPaint glyph { solid_paint(ink(enabled() ? context.palette.secondary_foreground : context.palette.disabled_foreground)) };
                const bool marked { item_.kind == menu_item_kind::check || item_.kind == menu_item_kind::radio };
                // 표식 칸이다. 따로 두는 메뉴(`separate_mark_column`)면 아이콘은 다음 칸에 선다.
                if (item_.kind == menu_item_kind::radio && item_.checked)
                {
                    context.canvas.drawCircle(text_left + 8.0f * scale, line.y + line.height * 0.5f, 3.0f * scale,
                        solid_paint(ink(enabled() ? context.palette.primary_foreground : context.palette.disabled_foreground)));
                }
                // 일부 켜짐은 켬보다 앞서 가운데 줄이다.
                const char32_t mark { item_.kind == menu_item_kind::check ? (item_.mixed ? codicons::icon_dash : (item_.checked ? codicons::icon_check : 0)) : 0 };
                if (mark != 0)
                    draw_centered_glyph(context.canvas, mark, { text_left, line.y, 16.0f * scale, line.height }, glyph_font, glyph);
                const bool separate { menu_->separate_mark_column };
                const float icon_left { separate ? text_left + menu_mark_column * scale : text_left };
                // 아이콘이다. 한 칸 메뉴에서는 표식이 아이콘 자리를 쓴다 (지금과 같다).
                if (item_.kind != menu_item_kind::header && item_.icon != 0 && (separate || marked == false))
                    draw_centered_glyph(context.canvas, item_.icon, { icon_left, line.y, 16.0f * scale, line.height }, glyph_font, glyph);
                // 아이콘 유무와 무관하게 글자 시작을 맞춰 목록이 줄지어 보이게 한다.
                text_left = icon_left + menu_mark_column * scale;

                if (item_.kind == menu_item_kind::header)
                {
                    // 묶음 제목은 흐린 글 한 줄이다. 누르지 않으니 강조·단축키·화살표가 없다.
                    const SkFont font { make_text_font(context, { .size = context.metrics.body_font_size, .weight = context.metrics.font_weights.body_text }) };
                    const float width { box.x + box.width - inset - text_left };
                    if (width > 0.0f)
                        static_cast<void>(draw_text_within(context.canvas, item_.label, text_left, line.y + centered_text_baseline(font, line.height), width, font,
                            solid_paint(ink(context.palette.secondary_foreground))));
                    return;
                }
                if (item_.description.empty() == false)
                {
                    // 설명 줄은 글과 같은 자리에서 시작해 메뉴 끝까지 쓴다. 꺼진 항목의 까닭이라 흐린 글이지만 꺼진 색이 아니다.
                    const SkFont font { make_text_font(context, { .size = context.metrics.small_font_size, .weight = context.metrics.font_weights.small_text }) };
                    const float top { line.y + line.height };
                    const float width { box.x + box.width - inset - text_left };
                    if (width > 0.0f)
                        static_cast<void>(draw_text_within(context.canvas, item_.description, text_left, top + centered_text_baseline(font, box.y + box.height - top), width, font,
                            solid_paint(ink(context.palette.secondary_foreground))));
                }

                const SkFont shortcut_font { make_text_font(context, { .size = context.metrics.body_font_size, .weight = context.metrics.font_weights.body_text }) };
                const float arrow_width { item_.children.empty() ? 0.0f : 18.0f * scale };
                if (arrow_width > 0.0f)
                    draw_centered_glyph(context.canvas, codicons::icon_chevron_right,
                        { box.x + box.width - inset - arrow_width, line.y, arrow_width, line.height },
                        SkFont { sk_ref_sp(context.codicon_typeface), 13.0f * scale }, solid_paint(ink(context.palette.primary_foreground)));
                const float shortcut_width { measure_text(item_.shortcut_text, shortcut_font) };
                const float shortcut_gap { item_.shortcut_text.empty() ? 0.0f : 16.0f * scale };
                if (shortcut_width > 0.0f)
                    draw_text(context.canvas, item_.shortcut_text, box.x + box.width - inset - arrow_width - shortcut_width,
                        line.y + centered_text_baseline(shortcut_font, line.height), shortcut_font,
                        solid_paint(ink(enabled() ? context.palette.secondary_foreground : context.palette.disabled_foreground)));
                const float text_width { box.x + box.width - inset - text_left - shortcut_width - shortcut_gap - arrow_width };
                if (text_width > 0.0f)
                {
                    const SkFont font { make_text_font(context, { .size = context.metrics.body_font_size, .weight = context.metrics.font_weights.body_text }) };
                    const SkPaint foreground { solid_paint(ink(enabled() ? context.palette.primary_foreground : context.palette.disabled_foreground)) };
                    // 접근 키 글자가 라벨에 없으면 "(N)"을 붙여 그린다. 폭(`width_for`)도 같은 글로 잰다.
                    const std::u8string text { access_key_display(item_.label, item_.access_key) };
                    const float baseline { line.y + centered_text_baseline(font, line.height) };
                    const float drawn { draw_text_within(context.canvas, text, text_left, baseline, text_width, font, foreground) };
                    // 밑줄은 메뉴 막대가 선 동안만 긋는다 (`menu_keys`). 그때만 수식 키 없는 글자가 항목을 고른다.
                    const std::optional<std::size_t> offset { access_key_underline(item_.label, item_.access_key) };
                    //  - 메뉴가 정했으면 그 값이다 (`show_access_underline`, 막대를 연 방법).
                    if (menu_->show_access_underline.value_or(interaction.menu_keys) && offset.has_value() && *offset < text.size())
                    {
                        const std::u8string_view view { text };
                        const float left { text_left + measure_text(view.substr(0, *offset), font) };
                        const float glyph_width { measure_text(view.substr(*offset, 1), font) };
                        if (left + glyph_width <= text_left + drawn)
                            context.canvas.drawRect(SkRect::MakeXYWH(left, baseline + 2.0f * scale, glyph_width, 1.0f * scale), foreground);
                    }
                }
            }

            [[nodiscard]] access_info accessibility() const override
            {
                // 묶음 제목은 이름만 있는 글이다. 메뉴 항목이 아니라 항목 수·위치에 들지 않는다.
                if (item_.kind == menu_item_kind::header)
                    return { .role = access_role::static_text, .name = item_.label };
                access_info info { .role = access_role::menu_item, .name = item_.label };
                if (item_.kind == menu_item_kind::check)
                {
                    info.checked = item_.checked;
                    info.mixed = item_.mixed;
                }
                if (item_.kind == menu_item_kind::radio)
                    info.selected = item_.checked;
                // 자식이 있는 항목은 펼침 상태를 알린다 (UIA ExpandCollapse). 보조 기술이 하위 메뉴가 열렸는지 읽는다.
                if (item_.children.empty() == false)
                    info.expanded = opened_;
                // 메뉴 안 접근 키는 수식 키 없는 글자다 (막대 항목은 "Alt+F").
                if (const char32_t glyph { access_key_glyph(item_.access_key) }; glyph != 0)
                    info.access_key = std::u8string(1, static_cast<char8_t>(glyph));
                // 오른쪽 글은 단축키면 단축키로, 부가 정보면 도움말로 알린다. 설명 줄도 도움말이다 (둘이면 설명이 먼저다).
                if (item_.trailing_kind == menu_trailing_kind::shortcut)
                    info.accelerator_key = item_.shortcut_text;
                std::u8string help { item_.description };
                if (item_.trailing_kind == menu_trailing_kind::detail && item_.shortcut_text.empty() == false)
                    help += (help.empty() ? u8"" : u8" ") + item_.shortcut_text;
                info.help = std::move(help);
                return info;
            }

            // 펼치기는 이 항목의 키로 여는 절대 메시지다 — 클릭으로 흘려도 같은 메시지지만, 펼침 명령은 기본 실행으로
            // 물러서지 않는다 (`ui_element::access_actions`). 접기는 열린 하위 메뉴의 `close_submenu`가 쥐어 여기서 낼 수 없다.
            [[nodiscard]] std::optional<std::vector<input_action>> access_actions(const access_request& request) const override
            {
                if (request.command != access_command::expand)
                    return ui_element::access_actions(request);
                if (item_.children.empty() || menu_item_selectable(item_) == false || *open_submenu_ == nullptr)
                    return std::nullopt;
                return std::vector<input_action> { (*open_submenu_)(item_.key) };
            }

        private:
            // 강조가 이 메뉴의 어느 항목에도 없을 때 기본 항목(`default_key`)이면 강조처럼 그린다 — Enter가 고를 것이 보인다.
            //  - 질의가 바뀌어 강조한 항목이 사라진 자리도 "없다"다. 그때 Enter가 기본 항목을 고르는 것과 같은 판정이다.
            [[nodiscard]] bool shown_as_default(const interaction_snapshot& interaction) const noexcept
            {
                if (menu_item_selectable(item_) == false || menu_->default_key.empty() || menu_->default_key != item_.key)
                    return false;
                if (interaction.menu_highlight.kind != ui_element_kind::menu_item)
                    return true;
                for (const menu_item_config& sibling : menu_->items)
                    if (sibling.key == interaction.menu_highlight.owner)
                        return false;
                return true;
            }

            menu_item_config item_ {};
            bool opened_ { false };
            // 담은 메뉴의 설정 안 factory다. 메뉴가 항목을 소유하므로 항목보다 오래 산다 (클릭 액션이 같은 것을 쥔다).
            const menu_message_factory* open_submenu_ { nullptr };
            const menu_config* menu_ { nullptr };
            // 배치가 정한 글 줄의 높이다 (논리 픽셀). 설명 줄이 있는 항목에서 글과 설명을 가른다.
            float row_height_ { menu_item_height };
        };
    }

    menu_element::menu_element(menu_config config)
        : ui_element { ui_element_id { ui_element_kind::menu, config.owner } }
        , config_ { std::move(config) }
    {
        // 메뉴는 위에 뜨는 표면이다.
        // 항목 사이 여백·구분선을 눌러도 아래 element로 새지 않는다.
        set_hit_opaque(true);
        for (const menu_item_config& item : config_.items)
            add_child(std::make_unique<menu_item_element>(item, config_));
    }

    const menu_config& menu_element::config() const noexcept
    {
        return config_;
    }

    bool menu_element::has_submenu(const std::u8string_view key) const noexcept
    {
        for (const auto& item : config_.items)
            if (item.key == key)
                return menu_item_selectable(item) && item.children.empty() == false && config_.open_submenu != nullptr;
        return false;
    }

    std::optional<std::vector<input_action>> menu_element::open_submenu(const std::u8string_view key) const
    {
        if (has_submenu(key) == false)
            return std::nullopt;
        // 이미 연 항목이어도 여는 메시지를 다시 낸다. 키가 이 메뉴에 왔다는 것은 자식 tree가 아직(또는 더는) 없다는
        // 뜻이라, 빈 답으로 삼키면 →가 자식으로 들어가지 못한다. 열림 경로를 그 키로 두는 메시지라 거듭 내도 같다.
        //  - hover 열림은 `submenu_deadline`이 이미 연 항목을 따로 거른다.
        return std::vector<input_action> { config_.open_submenu(std::u8string { key }) };
    }

    float menu_row_height() noexcept
    {
        return menu_row_height(default_ui_style().metrics);
    }

    float menu_row_height(const ui_metrics& metrics) noexcept
    {
        return scaled_control_height(metrics.controls.menu_item_height);
    }

    float menu_item_height_for(const menu_item_config& item) noexcept
    {
        return menu_item_height_for(item, default_ui_style().metrics);
    }

    float menu_item_height_for(const menu_item_config& item, const ui_metrics& metrics) noexcept
    {
        const float row { menu_row_height(metrics) };
        if (item.description.empty() || item.kind == menu_item_kind::header)
            return row;
        return row + scaled_control_height(menu_description_height);
    }

    float menu_element::height_for(const menu_config& config) noexcept
    {
        return height_for(config, default_ui_style().metrics);
    }

    float menu_element::height_for(const menu_config& config, const ui_metrics& metrics) noexcept
    {
        const float content { content_height_for(config, metrics) };
        // 상한이 있으면 그 안에 선다. 넘치는 몫은 메뉴 안쪽이 흐른다.
        if (std::isfinite(config.maximum_height) && config.maximum_height > 0.0f)
            return std::min(content, config.maximum_height);
        return content;
    }

    float menu_element::maximum_scroll_for(const menu_config& config) noexcept
    {
        return maximum_scroll_for(config, default_ui_style().metrics);
    }

    float menu_element::maximum_scroll_for(const menu_config& config, const ui_metrics& metrics) noexcept
    {
        return std::max(0.0f, content_height_for(config, metrics) - height_for(config, metrics));
    }

    std::optional<float> menu_element::item_top(const menu_config& config, const std::u8string_view key) noexcept
    {
        return item_top(config, key, default_ui_style().metrics);
    }

    std::optional<float> menu_element::item_top(const menu_config& config, const std::u8string_view key, const ui_metrics& metrics) noexcept
    {
        // `arrange`와 같은 차례로 센다. 흘린 양은 `arrange`처럼 다듬는다.
        const float offset { std::isfinite(config.scroll_offset) ? std::clamp(config.scroll_offset, 0.0f, maximum_scroll_for(config, metrics)) : 0.0f };
        float y { menu_padding };
        for (const menu_item_config& item : config.items)
        {
            if (item.separator_above)
                y += menu_separator_height;
            if (item.key == key)
                return y - offset;
            y += menu_item_height_for(item, metrics);
        }
        return std::nullopt;
    }

    float menu_element::content_height_for(const menu_config& config) noexcept
    {
        return content_height_for(config, default_ui_style().metrics);
    }

    float menu_element::content_height_for(const menu_config& config, const ui_metrics& metrics) noexcept
    {
        float height { 2.0f * menu_padding };
        for (const menu_item_config& item : config.items)
        {
            if (item.separator_above)
                height += menu_separator_height;
            height += menu_item_height_for(item, metrics);
        }
        return height;
    }

    float menu_element::width_for(const menu_config& config, const text_measurer& measurer, const float font_size, const float scale)
    {
        // 항목의 글은 `make_text_font`가 물리 크기 `scaled_font_size(font_size, 그리는 배율)`로 그린다. 같은 크기로 재야 한다.
        //  - 논리 크기로 재서 배율을 곱하면 글자 advance를 정수로 맞추는 글꼴에서 그린 글이 더 넓어져, 항목 자리에 글이
        //    꼭 맞는 가장 긴 항목이 배율 1.1부터 말줄임된다.
        const float ratio { std::isfinite(scale) && scale > 0.0f ? scale : 1.0f };
        const float size { scaled_font_size(font_size, ratio) };
        const auto logical_width = [&](const std::u8string& text) {
            return std::ceil(measurer(text, size) / ratio);
        };

        float width { 0.0f };
        for (const auto& item : config.items)
        {
            if (item.kind == menu_item_kind::header)
            {
                width = std::max(width, logical_width(item.label));
                continue;
            }
            const float shortcut { item.shortcut_text.empty() ? 0.0f : 16.0f + logical_width(item.shortcut_text) };
            width = std::max(width, logical_width(access_key_display(item.label, item.access_key)) + shortcut + (item.children.empty() ? 0.0f : 18.0f));
            // 설명 줄은 글 자리에서 메뉴 끝까지 쓴다. 본문 크기로 재므로 작은 글자로 그리는 줄에는 조금 넉넉하다.
            if (item.description.empty() == false)
                width = std::max(width, logical_width(item.description));
        }
        // 둘레 여백, 글 앞뒤 여백(8씩), 글 앞 칸(표식·아이콘 한 칸, 따로 두면 두 칸)이다.
        return width + 2.0f * menu_padding + 16.0f + menu_mark_column * (config.separate_mark_column ? 2.0f : 1.0f);
    }

    void menu_element::arrange(const arrange_context& context)
    {
        set_bounds(context.slot);
        const float scale { context.scale > 0.0f ? context.scale : 1.0f };
        const float padding { menu_padding * scale };
        const measure_context measure { context.measure() };
        const ui_metrics& metrics { measure.style_metrics() };
        // 넘치는 몫만 흘린다. 창은 실제로 받은 높이라 popup 크기와 상한이 어긋나도 항목이 그 안에서 흐른다.
        //  - 둘레 여백도 항목과 함께 흐른다. 맨 위·맨 아래에 서면 여백이 그대로 보인다.
        scale_ = scale;
        content_height_ = content_height_for(config_, metrics);
        //  - 물리 픽셀로 견주고 한 픽셀이 안 되는 차이는 넘침으로 보지 않는다. 받은 높이를 배율로 나눠 논리로 되돌리면
        //    float 오차로 내용 높이보다 한 끗 작아져(배율 1.2의 높이 60 등), 꼭 맞는 메뉴에 막대가 서고 자르기가 켜진다.
        const float overflow { content_height_ * scale - context.slot.height };
        maximum_scroll_ = overflow >= 1.0f ? overflow / scale : 0.0f;
        scroll_offset_ = std::isfinite(config_.scroll_offset) ? std::clamp(config_.scroll_offset, 0.0f, maximum_scroll_) : 0.0f;
        // 넘치면 창 밖의 항목을 자르고 누름도 받지 않는다 (hit test가 자르는 컨테이너를 지킨다).
        set_clip_children(maximum_scroll_ > 0.0f);
        if (maximum_scroll_ > 0.0f && config_.scroll != nullptr)
            set_scroll_source(scroll_source {
                .scroll = config_.scroll,
                .scale = scale,
                .at_start = scroll_offset_ <= 0.0f,
                .at_end = scroll_offset_ >= maximum_scroll_,
            });
        else
            set_scroll_source(std::nullopt);
        float y { context.slot.y + padding - scroll_offset_ * scale };
        for (std::size_t index = 0; index < children().size(); ++index)
        {
            if (config_.items[index].separator_above)
                y += menu_separator_height * scale;
            const float row { menu_item_height_for(config_.items[index], metrics) * scale };
            children()[index]->set_parent_enabled(enabled());
            children()[index]->arrange(context.for_child({ context.slot.x + padding, y, context.slot.width - 2.0f * padding, row }));
            y += row;
        }
    }

    void menu_element::draw(draw_context& context, const interaction_snapshot& interaction) const
    {
        const float scale { context.scale > 0.0f ? context.scale : 1.0f };
        const rect_f box { bounds() };
        const SkRect body { SkRect::MakeXYWH(box.x, box.y, box.width, box.height) };
        // 메뉴는 popup의 창 바탕을 대신하는 판이다. 효과가 선 표면이면 표면 바탕(`backdrop_background`)을 그대로 둔다.
        if (context.backdrop == false)
            context.canvas.drawRect(body, solid_paint(context.palette.surface_background));
        if (config_.border)
        {
            SkPaint border { solid_paint(context.palette.tooltip_border) };
            border.setStyle(SkPaint::kStroke_Style);
            border.setStrokeWidth(1.0f * scale);
            context.canvas.drawRect(body, border);
        }

        // 구분선은 항목 사이 여백의 한가운데를 지난다.
        //  - 물리 픽셀 줄에 맞춰 안티앨리어싱 없이 긋는다 (`draw_scroll_edges`의 구분선과 같다). 여백(9)의 반은
        //    배율 1에서 반 픽셀이라, 그대로 그으면 선이 두 줄에 반씩 번진다. 두께는 `round(scale)` 줄(적어도 하나)이다.
        SkPaint divider { solid_paint(context.palette.divider) };
        divider.setAntiAlias(false);
        const float thickness { std::max(1.0f, std::round(scale)) };
        // 흐르는 메뉴의 구분선은 항목과 같이 창 안에서만 보인다.
        const bool overflowing { maximum_scroll_ > 0.0f };
        if (overflowing)
        {
            context.canvas.save();
            context.canvas.clipRect(body);
        }
        for (std::size_t index = 0; index < children().size(); ++index)
        {
            if (config_.items[index].separator_above == false)
                continue;
            const rect_f item_box { children()[index]->bounds() };
            const float line_y { std::round(item_box.y - (menu_separator_height * scale + thickness) / 2.0f) };
            context.canvas.drawRect(SkRect::MakeXYWH(item_box.x, line_y, item_box.width, thickness), divider);
        }
        if (overflowing)
            context.canvas.restore();
        draw_children(context, interaction);
        if (overflowing == false)
            return;
        // 흐르는 메뉴는 오른쪽 둘레 여백 안에 얇은 막대로 지금 자리를 보인다. 누르지 않는 표시다 — 흘리기는 휠·터치·키의 것이다.
        const float padding { menu_padding * scale };
        const float track_top { box.y + padding };
        const float track { box.height - 2.0f * padding };
        if (track <= 0.0f || content_height_ <= 0.0f)
            return;
        const float width { 3.0f * scale };
        const float length { std::min(track, std::max(scrollbar_minimum_thumb * scale, track * (box.height / scale) / content_height_)) };
        const float top { track_top + (track - length) * (scroll_offset_ / maximum_scroll_) };
        const SkRect thumb { SkRect::MakeXYWH(box.x + box.width - 1.0f * scale - width, top, width, length) };
        // 고대비는 알파를 섞지 않는다. 옅은 막대는 사용자가 맞춘 대비를 무너뜨려 보이지 않는다.
        const ui_color thumb_color { context.theme == color_theme::high_contrast ? context.palette.primary_foreground : with_alpha(context.palette.primary_foreground, 0.35f) };
        context.canvas.drawRRect(SkRRect::MakeRectXY(thumb, width * 0.5f, width * 0.5f), solid_paint(thumb_color));
    }

    float menu_element::scroll_delta_to_reveal(const rect_f& target) const
    {
        if (maximum_scroll_ <= 0.0f)
            return 0.0f;
        // 창은 둘레 여백 안이다. 맨 위·맨 아래 항목을 들이면 흘린 양이 꼭 0과 끝이 된다.
        const rect_f box { bounds() };
        const float padding { menu_padding * scale_ };
        return luil::scroll_delta_to_reveal(target.y, target.height, box.y + padding, box.height - 2.0f * padding) / scale_;
    }

    float menu_element::scroll_offset() const noexcept
    {
        return scroll_offset_;
    }

    float menu_element::maximum_scroll() const noexcept
    {
        return maximum_scroll_;
    }

    std::optional<std::vector<input_action>> menu_element::access_actions(const access_request& request) const
    {
        if (request.command != access_command::set_scroll_percent || config_.scroll_to_percent == nullptr)
            return ui_element::access_actions(request);
        // 가로 축은 없다. 세로를 그대로 두라면 할 일이 없다.
        if (request.vertical_percent < 0.0f)
            return std::vector<input_action> {};
        return std::vector<input_action> { config_.scroll_to_percent(std::clamp(request.vertical_percent, 0.0f, 100.0f)) };
    }
    access_info menu_element::accessibility() const
    {
        const bool radio { std::any_of(config_.items.begin(), config_.items.end(), [](const auto& item) { return item.kind == menu_item_kind::radio; }) };
        access_info info { .role = access_role::menu, .name = access_name(), .selection_container = radio };
        // 자리를 정할 길(`scroll_to_percent`)이 있으면 흘리는 메뉴다. 넘치지 않으면 세로로 흘리지 않는 창이다 (`scroll_area_element`와 같다).
        if (config_.scroll_to_percent != nullptr)
        {
            access_scroll_state state {};
            if (maximum_scroll_ > 0.0f)
            {
                state.vertical_percent = std::clamp(scroll_offset_ / maximum_scroll_ * 100.0f, 0.0f, 100.0f);
                state.vertical_view_size = std::clamp((bounds().height / scale_) / content_height_ * 100.0f, 0.0f, 100.0f);
            }
            info.scroll = state;
        }
        return info;
    }
}

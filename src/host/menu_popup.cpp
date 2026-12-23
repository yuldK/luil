#include "luil/app/menu_popup.h"

#include "luil/ui/ui_tree.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace luil {
    ui_popup make_menu_popup(menu_config menu, menu_popup_config config)
    {
        const float scale { std::isfinite(config.scale) && config.scale > 0.0f ? config.scale : 1.0f };
        ui_popup popup {};
        popup.id = std::move(config.id);
        popup.anchor = std::move(config.anchor);
        popup.x = config.x;
        popup.y = config.y;
        // 재는 값과 그리는 값의 근원이 같아야 하므로 둘 다 tree에 실을 스타일에서 읽는다.
        const ui_style& style { config.style != nullptr ? *config.style : default_ui_style() };
        const float font_size { config.font_size.value_or(style.metrics.body_font_size) };
        const font_weight weight { config.weight.value_or(style.metrics.font_weights.body_text) };
        // 폭은 아래에서 tree를 배치하는 `scale`과 같은 배율로 잰다. 항목은 그 배율의 물리 글자 크기로 그려지기 때문이다.
        popup.width = std::isfinite(config.width) && config.width > 0.0f
            ? config.width
            : menu_element::width_for(menu, config.measurer ? config.measurer : styled_text_measurer({ weight }), font_size, scale);
        // 아래에도 위에도 다 들지 않는 메뉴는 넓은 쪽 높이에 상한을 둔다. 자리 계산(`place_field_popup`)이 그쪽을 고른다.
        if (config.fit_to_limit && config.below.has_value() && (std::isfinite(menu.maximum_height) == false || menu.maximum_height <= 0.0f))
        {
            const field_popup_anchor& anchor { *config.below };
            const float gap { std::isfinite(anchor.gap) ? std::max(0.0f, anchor.gap) * scale : 0.0f };
            const float below { anchor.limit.y + anchor.limit.height - (anchor.field.y + anchor.field.height + gap) };
            const float above { anchor.field.y - gap - anchor.limit.y };
            const float content { menu_element::content_height_for(menu, style.metrics) * scale };
            if (content > below && content > above)
                // 내림이라 배율을 곱해도 그 쪽 자리를 넘지 않는다. 적어도 항목 한 줄은 보인다.
                menu.maximum_height = std::max(menu_row_height(style.metrics) + 2.0f * menu_padding, std::floor(std::max(below, above) / scale));
        }
        popup.height = menu_element::height_for(menu, style.metrics);
        // 크기를 안 뒤에 필드 아래의 자리를 정한다. 아래가 모자라면 위로 뒤집힌다.
        if (config.below.has_value())
        {
            const field_popup_position position { place_field_popup(*config.below, { popup.width, popup.height }, scale) };
            popup.x = position.x;
            popup.y = position.y;
        }
        popup.dismiss = std::move(config.dismiss);
        const popup_corner corner { config.corner.value_or(style.popup.corner) };
        popup.corner = corner;
        popup.border = config.border;
        popup.backdrop = config.backdrop;
        // 둥근 창이면 메뉴의 사각 선이 모서리에서 튀어나온다. 경계는 OS 테두리가 긋는다.
        menu.border = config.border && popup_corner_radius(corner) <= 0.0f;
        auto root { std::make_unique<menu_element>(std::move(menu)) };
        popup.tree = std::make_shared<const ui_tree>(make_arranged_tree(std::move(root), { 0.0f, 0.0f, popup.width * scale, popup.height * scale }, scale, {}, std::move(config.style)));
        return popup;
    }

    ui_popup make_menu_bar_popup(const menu_bar_element& bar, menu_config menu, menu_popup_config popup, const rect_f limit)
    {
        const menu_bar_state state { bar.config().state };
        const std::function<input_action(const menu_bar_state&)>& set_state { bar.config().set_state };
        // 열린 메뉴의 이름이 곧 항목 키다. controller가 막대 메뉴가 바뀐 것(←/→)을 이 owner로 안다.
        menu.owner = state.current;
        if (set_state != nullptr)
        {
            if (menu.after_select == nullptr)
                menu.after_select = [set_state](const ui_action_context&) { return std::vector<input_action> { set_state(menu_bar_state {}) }; };
            // Esc는 메뉴만 닫고 막대는 선 채 남긴다. 그 밖의 닫힘(바깥 누름·창 비활성·이동)은 막대도 쉬게 한다.
            popup.dismiss = [set_state, state](const popup_dismiss_reason reason) {
                return set_state(reason == popup_dismiss_reason::escape_key ? menu_bar_state { state.current, false, state.keyboard } : menu_bar_state {});
            };
        }
        if (const std::optional<rect_f> item { bar.item_bounds(state.current) }; item.has_value())
            popup.below = field_popup_anchor { .field = *item, .limit = limit, .gap = 0.0f };
        // 접근 키 밑줄은 막대를 연 방법을 따른다 — 포인터로 연 메뉴에는 긋지 않는다 (결정 8).
        if (menu.show_access_underline.has_value() == false)
            menu.show_access_underline = state.keyboard;
        return make_menu_popup(std::move(menu), std::move(popup));
    }

    ui_popup make_submenu_popup(const ui_popup& parent, const std::u8string_view key, menu_config child, menu_popup_config popup, const rect_f limit)
    {
        const float scale { std::isfinite(popup.scale) && popup.scale > 0.0f ? popup.scale : 1.0f };
        const menu_element* const parent_menu { parent.tree != nullptr ? dynamic_cast<const menu_element*>(parent.tree->root()) : nullptr };
        const ui_element* const item { parent.tree != nullptr ? parent.tree->find({ ui_element_kind::menu_item, std::u8string { key } }) : nullptr };

        // 부모를 따라 채우는 칸이다. 앱이 이미 준 값은 그대로 둔다.
        child.anchor_key = std::u8string { key };
        child.parent_surface = parent.id;
        if (child.owner.empty())
            child.owner = popup.id;
        if (parent_menu != nullptr)
        {
            const menu_config& config { parent_menu->config() };
            child.depth = config.depth + 1u;
            if (child.show_access_underline.has_value() == false)
                child.show_access_underline = config.show_access_underline;
            if (child.items.empty())
                for (const menu_item_config& candidate : config.items)
                    if (candidate.key == key)
                    {
                        child.items = candidate.children;
                        break;
                    }
        }

        // 하위 메뉴는 부모의 스타일을 잇는다. 아래의 높이 셈도 그 스타일의 줄 높이를 쓴다.
        if (popup.style == nullptr && parent.tree != nullptr)
            popup.style = parent.tree->style();
        const ui_metrics& metrics { (popup.style != nullptr ? *popup.style : default_ui_style()).metrics };

        // 하위 메뉴는 부모 popup에 앵커한다. `limit`을 부모 popup 좌표로 옮긴다.
        const rect_f area { limit.x - parent.x * scale, limit.y - parent.y * scale, limit.width, limit.height };
        if (popup.fit_to_limit && (std::isfinite(child.maximum_height) == false || child.maximum_height <= 0.0f)
            && menu_element::content_height_for(child, metrics) * scale > area.height)
            child.maximum_height = std::max(menu_row_height(metrics) + 2.0f * menu_padding, std::floor(area.height / scale));
        popup.anchor = parent.id;
        popup.below.reset();
        popup.fit_to_limit = false;
        ui_popup placed { make_menu_popup(std::move(child), std::move(popup)) };

        // 첫 항목의 위 끝(둘레 여백 아래)이 부모 항목의 위 끝에 선다.
        const float width { placed.width * scale };
        const float height { placed.height * scale };
        const float top { (item != nullptr ? item->bounds().y : 0.0f) - menu_padding * scale };
        const float right { parent.width * scale };
        const float left { -width };
        float x { right };
        if (right + width > area.x + area.width && left >= area.x)
            x = left;
        else if (right + width > area.x + area.width)
            x = std::max(std::min(right, area.x + area.width - width), area.x);
        const float y { std::max(std::min(top, area.y + area.height - height), area.y) };
        placed.x = x / scale;
        placed.y = y / scale;
        return placed;
    }
}

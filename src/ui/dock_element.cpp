#include "luil/ui/dock_element.h"

#include "luil/ui/draw_primitives.h"
#include "luil/ui/font_scale.h"
#include "ui/default_text.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRect.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace luil {
    struct dock_element::geometry
    {
        rect_f bounds {};
        float scale { 1.0f };
        // 떠 있는 묶음의 머리 높이(논리 픽셀)다. 머리를 짓지 않는 dock은 0이다.
        float header { 0.0f };
    };

    namespace {
        // 떠 있는 묶음의 머리 높이(논리 픽셀)다.
        float floating_header_height_of(const float configured, const arrange_context& context)
        {
            return configured > 0.0f ? configured : scaled_control_height(context.measure().style_metrics().controls.header_height);
        }

        // 배치와 메시지만 조립한다. 탭 끌기와 손잡이 입력은 기존 요소가 맡는다.
        class dock_branch final : public ui_element
        {
        public:
            dock_branch(const dock_node& node, const dock_config& config, std::unique_ptr<ui_element> first, std::unique_ptr<ui_element> second)
                : ui_element { { ui_element_kind::dock_split, config.owner + u8"/" + node.key } }
                , axis_ { node.axis }
                , ratio_ { std::clamp(node.ratio, 0.05f, 0.95f) }
                , width_ { config.handle_width }
                , minimum_ { config.minimum_pane }
            {
                add_child(std::move(first));
                split_handle_config handle {};
                handle.axis = node.axis;
                handle.resting_divider = true;
                if (config.change != nullptr)
                    handle.resize = [this, emit = config.change, key = node.key](const float delta) {
                        return emit({ .operation = dock_operation::resize, .target = key, .delta = extent_ > 0.0f ? delta / extent_ : 0.0f });
                    };
                // 길이와 범위는 배치가 정한다 (`arrange`). 정하기는 절대 비율이라 다시 짓기 전에 거듭 와도 어긋나지 않는다.
                if (config.change != nullptr)
                    change_to_ = [this, emit = config.change, key = node.key](const float value) {
                        return emit({ .operation = dock_operation::resize_to, .target = key, .ratio = extent_ > 0.0f ? value / extent_ : ratio_ });
                    };
                auto divider { std::make_unique<split_handle_element>(ui_element_id { ui_element_kind::dock_drop, config.owner + u8"/" + node.key }, std::move(handle)) };
                divider_ = divider.get();
                divider->set_access_name(config.divider_name.empty() ? std::u8string { default_text::dock_divider() } : config.divider_name);
                add_child(std::move(divider));
                add_child(std::move(second));
            }

            void arrange(const arrange_context& context) override
            {
                set_bounds(context.slot);
                const float scale { context.scale > 0.0f ? context.scale : 1.0f };
                const bool horizontal { axis_ == split_axis::horizontal };
                const float length { std::max(0.0f, horizontal ? context.slot.width : context.slot.height) };
                const float handle { std::clamp(width_ * scale, 0.0f, length) };
                const float available { length - handle };
                const float minimum { std::clamp(minimum_ * scale, 0.0f, available / 2.0f) };
                const float first { std::clamp(available * ratio_, minimum, available - minimum) };
                extent_ = available / scale;
                divider_->set_range(range_of(first / scale, minimum / scale));
                float start { horizontal ? context.slot.x : context.slot.y };
                const float lengths[] { first, handle, available - first };
                for (std::size_t index { 0 }; index < 3; ++index)
                {
                    auto slot { context.slot };
                    if (horizontal)
                    {
                        slot.x = start;
                        slot.width = lengths[index];
                    }
                    else
                    {
                        slot.y = start;
                        slot.height = lengths[index];
                    }
                    children()[index]->set_parent_enabled(enabled());
                    children()[index]->arrange(context.for_child(slot));
                    start += lengths[index];
                }
            }

            void draw(draw_context& context, const interaction_snapshot& interaction) const override
            {
                draw_children(context, interaction);
            }

        private:
            // 앞 칸의 길이와 손잡이가 닿을 수 있는 범위다 (논리 픽셀). 두 칸에 나눌 길이가 없으면 비어 있다.
            //  - 비율이 0.05~0.95로 묶이고 배치가 칸마다 하한을 지키므로, 둘 가운데 좁은 쪽이 끝이다. 끝으로 정한 값이 그대로
            //    되읽힌다.
            //  - `minimum`은 배치가 쓴 하한이라 나눌 길이의 절반을 넘지 않는다. 좁은 분할에서도 끝이 뒤집히지 않는다.
            [[nodiscard]] std::optional<split_handle_range> range_of(const float first, const float minimum) const
            {
                if (extent_ <= 0.0f)
                    return std::nullopt;
                const float lowest { std::max(minimum, extent_ * 0.05f) };
                const float highest { std::max(lowest, std::min(extent_ - minimum, extent_ * 0.95f)) };
                return split_handle_range { .value = std::clamp(first, lowest, highest), .minimum = lowest, .maximum = highest, .change_to = change_to_ };
            }

            split_axis axis_ {};
            float ratio_ { 0.5f };
            float width_ { 6.0f };
            float minimum_ { 80.0f };
            float extent_ { 0.0f };
            split_handle_element* divider_ { nullptr };
            std::function<input_action(float value)> change_to_ {};
        };

        dock_placement placement_at(const rect_f& box, const float x, const float y)
        {
            const float dx { box.width > 0.0f ? (x - box.x) / box.width : 0.5f };
            const float dy { box.height > 0.0f ? (y - box.y) / box.height : 0.5f };
            if (std::min(dx, 1.0f - dx) < std::min(dy, 1.0f - dy))
                return dx < 0.25f ? dock_placement::left : dx > 0.75f ? dock_placement::right : dock_placement::center;
            return dy < 0.25f ? dock_placement::top : dy > 0.75f ? dock_placement::bottom : dock_placement::center;
        }

        class dock_group_element final : public ui_element
        {
        public:
            dock_group_element(ui_element_id id, std::unique_ptr<ui_element> tabs, std::unique_ptr<ui_element> content, const float tab_height)
                : ui_element { std::move(id) }, tab_height_ { tab_height }
            {
                set_clip_children(true);
                set_hit_opaque(true);
                add_child(std::move(tabs));
                if (content != nullptr)
                    add_child(std::move(content));
            }

            void arrange(const arrange_context& context) override
            {
                set_bounds(context.slot);
                const float height { std::clamp(tab_height_ * context.scale, 0.0f, std::max(0.0f, context.slot.height)) };
                // 탭 막대는 dock의 부품이라 함께 꺼진다. 내용은 앱의 것이라 번지지 않는다.
                children()[0]->set_parent_enabled(enabled());
                children()[0]->arrange(context.for_child({ context.slot.x, context.slot.y, context.slot.width, height }));
                if (children().size() > 1)
                    children()[1]->arrange(context.for_child({ context.slot.x, context.slot.y + height, context.slot.width, context.slot.height - height }));
            }

            void draw(draw_context& context, const interaction_snapshot& interaction) const override
            {
                const auto box { bounds() };
                context.canvas.drawRect(SkRect::MakeXYWH(box.x, box.y, box.width, box.height), solid_paint(context.palette.surface_background));
                draw_children(context, interaction);
                if (interaction.drag.has_value() && interaction.drag->hovered_drop_target == id())
                {
                    auto preview { box };
                    switch (placement_at(box, interaction.drag->x, interaction.drag->y))
                    {
                    case dock_placement::left: preview.width *= 0.5f; break;
                    case dock_placement::right: preview.x += preview.width * 0.5f; preview.width *= 0.5f; break;
                    case dock_placement::top: preview.height *= 0.5f; break;
                    case dock_placement::bottom: preview.y += preview.height * 0.5f; preview.height *= 0.5f; break;
                    case dock_placement::center: break;
                    }
                    const float scale { context.scale > 0.0f ? context.scale : 1.0f };
                    const float inset { 2.0f * scale };
                    SkPaint paint { solid_paint(context.palette.accent) };
                    paint.setStyle(SkPaint::kStroke_Style);
                    paint.setStrokeWidth(3.0f * scale);
                    context.canvas.drawRect(SkRect::MakeXYWH(preview.x + inset, preview.y + inset
                        , std::max(0.0f, preview.width - inset * 2.0f), std::max(0.0f, preview.height - inset * 2.0f))
                        , paint
                    );
                }
            }

        private:
            float tab_height_ { 32.0f };
        };

        // 떠 있는 묶음 위에 앱의 머리 요소를 얹는다. 머리의 모양과 입력은 앱의 것이고 여기는 자리만 나눈다.
        class dock_floating_element final : public ui_element
        {
        public:
            dock_floating_element(ui_element_id id, std::unique_ptr<ui_element> header, std::unique_ptr<ui_element> body, const float header_height)
                : ui_element { std::move(id) }, header_height_ { header_height }
            {
                set_clip_children(true);
                // 머리의 빈 자리를 누르거나 거기에 놓은 것이 아래 묶음으로 새지 않는다.
                set_hit_opaque(true);
                add_child(std::move(header));
                add_child(std::move(body));
            }

            void arrange(const arrange_context& context) override
            {
                set_bounds(context.slot);
                const float height { std::clamp(floating_header_height_of(header_height_, context) * context.scale, 0.0f, std::max(0.0f, context.slot.height)) };
                children()[0]->arrange(context.for_child({ context.slot.x, context.slot.y, context.slot.width, height }));
                // 묶음은 dock의 부품이라 함께 꺼진다. 머리 요소는 앱의 것이라 번지지 않는다.
                children()[1]->set_parent_enabled(enabled());
                children()[1]->arrange(context.for_child({ context.slot.x, context.slot.y + height, context.slot.width, context.slot.height - height }));
            }

            void draw(draw_context& context, const interaction_snapshot& interaction) const override
            {
                const auto box { bounds() };
                context.canvas.drawRect(SkRect::MakeXYWH(box.x, box.y, box.width, box.height), solid_paint(context.palette.surface_background));
                draw_children(context, interaction);
            }

        private:
            float header_height_ { 0.0f };
        };
    }

    dock_element::dock_element(dock_config config)
        : ui_element { { ui_element_kind::dock, config.owner } }
        , config_ { std::move(config) }
        , geometry_ { std::make_shared<geometry>() }
    {
        set_clip_children(true);
        if (valid_dock_layout(config_.layout) == false)
            return;
        auto root { make_node(config_.layout.root) };
        root_ = root.get();
        add_child(std::move(root));
        for (const auto& item : config_.layout.floating)
        {
            auto floating { make_floating(item.group) };
            floating_.push_back(floating.get());
            add_child(std::move(floating));
        }
    }

    std::unique_ptr<ui_element> dock_element::make_floating(const dock_node& node)
    {
        auto body { make_node(node) };
        if (config_.floating_header == nullptr)
            return body;
        dock_floating_context context { node };
        if (config_.change != nullptr)
        {
            // dock의 크기와 배율은 배치한 뒤에야 안다. 머리 요소는 그보다 먼저 지으므로 메시지를 만들 때 읽는다.
            const auto command = [geometry = geometry_, key = node.key, minimum = config_.minimum_pane](const dock_operation operation, const rect_f& delta) {
                const float scale { geometry->scale };
                return dock_command { .operation = operation, .target = key
                    , .bounds = { delta.x / scale, delta.y / scale, delta.width / scale, delta.height / scale }
                    , .area = { geometry->bounds.width / scale, geometry->bounds.height / scale }
                    , .minimum = minimum
                };
            };
            context.move = [emit = config_.change, command](const float dx, const float dy) {
                return emit(command(dock_operation::reposition, { dx, dy }));
            };
            context.resize = [emit = config_.change, command](const rect_f& delta) {
                return emit(command(dock_operation::resize_floating, delta));
            };
        }
        auto header { config_.floating_header(context) };
        if (header == nullptr)
            return body;
        return std::make_unique<dock_floating_element>(ui_element_id { ui_element_kind::dock, config_.owner + u8"/" + node.key + u8"/floating" }
            , std::move(header), std::move(body), config_.floating_header_height
        );
    }

    std::unique_ptr<ui_element> dock_element::make_node(const dock_node& node)
    {
        if (node.children.size() == 2)
            return std::make_unique<dock_branch>(node, config_, make_node(node.children[0]), make_node(node.children[1]));
        tab_bar_config tabs {};
        tabs.owner = config_.owner + u8"/" + node.key;
        tabs.selected = node.selected.empty() && node.panels.empty() == false ? node.panels.front() : node.selected;
        tabs.tab_width = 144.0f;
        tabs.min_tab_width = 72.0f;
        for (const auto& key : node.panels)
        {
            const auto panel { std::ranges::find_if(config_.panels, [&](const auto& item) { return item.key == key; }) };
            tabs.items.push_back({ .key = key, .label = panel != config_.panels.end() ? panel->label : key, .icon = panel != config_.panels.end() ? panel->icon : 0 });
        }
        std::vector<ui_element_id> containers {};
        const auto collect = [&](const auto& self, const dock_node& item) -> void {
            if (item.children.empty())
                containers.push_back({ ui_element_kind::tab_bar, config_.owner + u8"/" + item.key });
            for (const auto& child : item.children)
                self(self, child);
        };
        collect(collect, config_.layout.root);
        for (const auto& floating : config_.layout.floating)
            collect(collect, floating.group);
        const auto owns = [containers = std::move(containers)](const drag_payload& payload) {
            return payload.source.kind == ui_element_kind::tab && std::ranges::find(containers, payload.container) != containers.end();
        };
        if (config_.change != nullptr)
        {
            const auto emit { config_.change };
            tabs.receive_accepts = owns;
            tabs.select = [emit, key = node.key](const std::u8string& panel) { return emit({ .operation = dock_operation::select, .panel = panel, .target = key }); };
            tabs.move = [emit, key = node.key](const std::u8string& panel, const std::u8string& target, const drop_side side) {
                return emit({ .panel = panel, .target = key, .relative_to = target, .side = side });
            };
            tabs.receive = [emit, owns, key = node.key](const drag_payload& payload, const std::u8string& target, const drop_side side) {
                // helper가 없는 panel은 원본을 지키고 거절한다. 다른 dock의 탭은 여기서도 받지 않는다.
                return emit({ .panel = owns(payload) ? payload.dragged_owner : std::u8string {}, .target = key, .relative_to = target, .side = side });
            };
            tabs.unclaimed_drop = [emit, geometry = geometry_](const drag_payload& payload, const drag_release& release) {
                const float scale { geometry->scale };
                // 배치는 보이는 크기만 dock 안으로 들인다. 더 크게 실으면 저장한 크기가 보이는 크기와 갈라지므로 여기서 다듬는다.
                //  - 폭이나 높이가 0이면 `apply_dock_command`가 놓은 자리까지 버리므로, 크기를 모르는 축은 그대로 둔다.
                const float width { geometry->bounds.width > 0.0f ? std::min(360.0f, geometry->bounds.width / scale) : 360.0f };
                const float height { geometry->bounds.height > 0.0f ? std::min(240.0f, geometry->bounds.height / scale) : 240.0f };
                // 머리가 서는 dock에서는 그 높이만큼 위에서 시작해야 탭이 놓은 자리에 선다.
                return emit({ .operation = dock_operation::detach, .panel = payload.dragged_owner,
                    .bounds = { (release.x - geometry->bounds.x - payload.grab_offset_x) / scale, (release.y - geometry->bounds.y - payload.grab_offset_y) / scale - geometry->header, width, height }, .release = release
                });
            };
        }
        auto content { config_.content != nullptr && tabs.selected.empty() == false ? config_.content(tabs.selected) : nullptr };
        auto bar { std::make_unique<tab_bar_element>(std::move(tabs)) };
        bar->set_access_name(config_.group_name.empty() ? std::u8string { default_text::dock_group() } : config_.group_name);
        auto group { std::make_unique<dock_group_element>(ui_element_id { ui_element_kind::dock_group, config_.owner + u8"/" + node.key }, std::move(bar), std::move(content), config_.tab_height) };
        if (config_.change != nullptr)
        {
            drop_target target {};
            target.accepts = owns;
            target.custom_highlight = true;
            target.on_drop = [element = group.get(), emit = config_.change, key = node.key](const drag_payload& payload, const ui_action_context& context) {
                return std::vector<input_action> { emit({ .panel = payload.dragged_owner, .target = key, .placement = placement_at(element->bounds(), context.x, context.y) }) };
            };
            group->set_drop_target(std::move(target));
        }
        return group;
    }

    void dock_element::arrange(const arrange_context& context)
    {
        set_bounds(context.slot);
        geometry_->bounds = context.slot;
        geometry_->scale = context.scale > 0.0f ? context.scale : 1.0f;
        geometry_->header = config_.floating_header != nullptr ? floating_header_height_of(config_.floating_header_height, context) : 0.0f;
        // 분할·탭 묶음은 모두 dock이 조립한 부품이라 dock이 꺼지면 함께 꺼진다.
        for (const std::unique_ptr<ui_element>& part : children())
            part->set_parent_enabled(enabled());
        if (root_ != nullptr)
            root_->arrange(context);
        for (std::size_t index { 0 }; index < floating_.size(); ++index)
        {
            const auto& box { config_.layout.floating[index].bounds };
            const float scale { geometry_->scale };
            const float width { std::min(box.width * scale, context.slot.width) };
            const float height { std::min(box.height * scale, context.slot.height) };
            const float x { std::clamp(box.x * scale, 0.0f, std::max(0.0f, context.slot.width - width)) };
            const float y { std::clamp(box.y * scale, 0.0f, std::max(0.0f, context.slot.height - height)) };
            floating_[index]->arrange(context.for_child({ context.slot.x + x, context.slot.y + y, width, height }));
        }
    }

    void dock_element::draw(draw_context& context, const interaction_snapshot& interaction) const
    {
        draw_children(context, interaction);
    }
}

#include "luil/ui/root_element.h"

#include "luil/theme/ui_style.h"

#include <utility>

namespace luil {
    root_element::root_element(std::u8string owner)
        : ui_element { ui_element_id { ui_element_kind::root, std::move(owner) } }
        , min_hit_size_ { min_hit_size_of(default_ui_style().metrics.controls) }
    {
    }

    void root_element::add(std::unique_ptr<ui_element> child)
    {
        // stack·wrap·grid·layer와 같이 빈 자식은 담지 않는다. 그리기와 hit test가 자식을 역참조한다.
        if (child == nullptr)
            return;
        add_child(std::move(child));
    }

    void root_element::arrange(const arrange_context& context)
    {
        set_bounds(context.slot);
        scale_ = context.scale > 0.0f ? context.scale : 1.0f;
        min_hit_size_ = min_hit_size_of(context.measure().style_metrics().controls);
    }

    float root_element::arranged_scale() const noexcept
    {
        return scale_;
    }

    float root_element::arranged_min_hit_size() const noexcept
    {
        return min_hit_size_;
    }

    void root_element::draw(draw_context& context, const interaction_snapshot& interaction) const
    {
        draw_children(context, interaction);
    }
}

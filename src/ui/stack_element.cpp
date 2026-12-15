#include "luil/ui/stack_element.h"

#include "ui/flexible_lengths.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <utility>
#include <vector>

namespace luil {
    namespace {
        // 제한 없는 폭을 그대로 답하는 자식이 있어도 뒤 항목의 위치나 축소 비율에 무한대가 섞이지 않게 한다.
        //  - 축마다 따로 본다. 폭만 무한인 답(가로 stack에 든 줄 채움 선택 묶음, 여러 줄 글)의 높이는 교차 길이로 그대로 쓰인다.
        //  - 무한인 축은 0으로 답한다. 두 축이 다 무한이면 답이 없는 것과 같다.
        [[nodiscard]] std::optional<size_f> measured_size(const ui_element& child, const measure_context& context, const float available_width)
        {
            const auto size { child.preferred_size(context, available_width) };
            if (size.has_value() == false)
                return std::nullopt;
            const bool finite_width { std::isfinite(size->width) };
            const bool finite_height { std::isfinite(size->height) };
            if (finite_width == false && finite_height == false)
                return std::nullopt;
            return size_f { finite_width ? size->width : 0.0f, finite_height ? size->height : 0.0f };
        }
    }

    stack_element::stack_element(const ui_element_id id, stack_config config)
        : ui_element { id }
        , config_ { std::move(config) }
    {
    }

    void stack_element::add(std::unique_ptr<ui_element> child, const stack_item item)
    {
        // grid·layer와 같이 빈 자식은 담지 않는다. 자리만 비우는 것은 `add_gap`의 일이다.
        if (child == nullptr)
            return;
        entries_.push_back(entry { child.get(), item });
        add_child(std::move(child));
    }

    void stack_element::add(std::unique_ptr<ui_element> child, const float length)
    {
        add(std::move(child), stack_item { .length = length });
    }

    void stack_element::add_flexible(std::unique_ptr<ui_element> child, const float weight)
    {
        add(std::move(child), stack_item { .weight = weight > 0.0f ? weight : 1.0f });
    }

    void stack_element::add_fit(std::unique_ptr<ui_element> child)
    {
        add(std::move(child), stack_item { .fit = true });
    }

    void stack_element::add_gap(const float length)
    {
        entries_.push_back(entry { nullptr, stack_item { .length = length } });
    }

    void stack_element::add_flexible_gap(const float weight)
    {
        entries_.push_back(entry { nullptr, stack_item { .weight = weight > 0.0f ? weight : 1.0f } });
    }

    std::vector<size_f> stack_element::fitted_sizes(const measure_context& context, const float width, const float height) const
    {
        const bool row { config_.direction == stack_direction::row };
        const float fit_width { row ? std::numeric_limits<float>::infinity() : std::max(0.0f, width) };
        std::vector<size_f> fitted(entries_.size());
        float wanted { entries_.empty() ? 0.0f : config_.spacing * static_cast<float>(entries_.size() - 1) };
        float slack { 0.0f };
        for (std::size_t index = 0; index < entries_.size(); ++index)
        {
            const entry& current { entries_[index] };
            const float minimum { std::max(0.0f, current.item.minimum) };
            if (current.item.fit == false)
            {
                wanted += current.item.weight > 0.0f ? minimum : current.item.length;
                continue;
            }
            if (current.child == nullptr)
                continue;
            fitted[index] = measured_size(*current.child, context, fit_width).value_or(size_f {});
            const float length { row ? fitted[index].width : fitted[index].height };
            wanted += length;
            if (current.item.shrink)
                slack += std::max(0.0f, length - minimum);
        }

        // 고정 길이와 유연 항목의 하한까지 넣고, 모자란 만큼을 줄일 수 있는 길이에 비례해 나눈다.
        const float deficit { wanted - (row ? width : height) };
        if (deficit <= 0.0f || slack <= 0.0f)
            return fitted;
        const float ratio { std::min(1.0f, deficit / slack) };
        for (std::size_t index = 0; index < entries_.size(); ++index)
        {
            const entry& current { entries_[index] };
            if (current.item.fit == false || current.item.shrink == false || current.child == nullptr)
                continue;
            const float minimum { std::max(0.0f, current.item.minimum) };
            float& length { row ? fitted[index].width : fitted[index].height };
            if (length <= minimum)
                continue;
            length -= (length - minimum) * ratio;
            if (row == false)
                continue;
            // 접는 막대는 폭을 더 돌려줄 수 있고, 줄을 바꾼 글은 그 폭에서 높이가 늘어난다.
            if (const auto again { measured_size(*current.child, context, length) }; again.has_value())
            {
                if (again->width > 0.0f && again->width < length)
                    length = std::max(again->width, minimum);
                fitted[index].height = again->height;
            }
        }
        return fitted;
    }

    void stack_element::arrange(const arrange_context& context)
    {
        set_bounds(context.slot);
        if (entries_.empty())
            return;

        const float scale { context.scale > 0.0f ? context.scale : 1.0f };
        const bool row { config_.direction == stack_direction::row };
        const float left { context.slot.x + config_.padding.left * scale };
        const float top { context.slot.y + config_.padding.top * scale };
        const float inner_width { context.slot.width - (config_.padding.left + config_.padding.right) * scale };
        const float inner_height { context.slot.height - (config_.padding.top + config_.padding.bottom) * scale };
        const float main_total { row ? inner_width : inner_height };
        const float cross_total { row ? inner_height : inner_width };

        const std::vector<size_f> fitted { fitted_sizes(context.measure(), inner_width / scale, inner_height / scale) };
        const auto flexible = [this](const std::size_t index) {
            return entries_[index].item.fit == false && entries_[index].item.weight > 0.0f;
        };
        const auto fit_length = [&](const std::size_t index) {
            return (row ? fitted[index].width : fitted[index].height) * scale;
        };

        // 고정 길이와 간격을 뺀 나머지를 비율대로 나눈다.
        const float spacing { config_.spacing * scale };
        float fixed { spacing * static_cast<float>(entries_.size() - 1) };
        float weights { 0.0f };
        for (std::size_t index = 0; index < entries_.size(); ++index)
        {
            if (flexible(index))
                weights += entries_[index].item.weight;
            else
                fixed += entries_[index].item.fit ? fit_length(index) : entries_[index].item.length * scale;
        }
        float remaining { main_total - fixed };
        if (remaining < 0.0f)
            remaining = 0.0f;

        // 유연 항목은 하한·상한을 지키며 남은 자리를 비율대로 나눈다 (`distribute_flexible`).
        //  - 하한에 걸린 항목의 부족분은 다른 유연 항목의 몫에서 나온다. 하한들의 합이 남은 자리를 넘을 때만 넘친다.
        //  - 상한에 걸린 항목이 남긴 자리는 걸리지 않은 항목이 나눈다.
        //  - 제한이 없으면 몫은 지금까지의 식(`remaining × weight / weights`) 그대로다.
        std::vector<float> lengths(entries_.size(), 0.0f);
        std::vector<flexible_share> shares {};
        std::vector<std::size_t> owners {};
        for (std::size_t index = 0; index < entries_.size(); ++index)
        {
            if (flexible(index) == false)
                continue;
            const stack_item& item { entries_[index].item };
            shares.push_back({ .weight = item.weight, .minimum = item.minimum * scale, .maximum = item.maximum * scale });
            owners.push_back(index);
        }
        const std::vector<float> resolved { distribute_flexible(shares, remaining) };
        float flexible_total { 0.0f };
        for (std::size_t share = 0; share < owners.size(); ++share)
        {
            lengths[owners[share]] = resolved[share];
            flexible_total += resolved[share];
        }

        // 남는 자리는 유연 항목이 다 가져가므로, 유연 항목이 하나도 없거나 모두 상한에 걸렸을 때만
        // 정렬이 뜻을 갖는다.
        //  - 음수로 내려가지 않는다. 하한들이 넘칠 때 가운데·끝 정렬이 여백 밖으로 새는 경계가 아예 없다.
        float free { weights > 0.0f ? std::max(0.0f, remaining - flexible_total) : remaining };
        float offset { 0.0f };
        if (config_.main_alignment == stack_main_alignment::center)
            offset = free / 2.0f;
        else if (config_.main_alignment == stack_main_alignment::end)
            offset = free;

        for (std::size_t index = 0; index < entries_.size(); ++index)
        {
            const entry& current { entries_[index] };
            float length { lengths[index] };
            if (current.item.fit)
                length = fit_length(index);
            else if (flexible(index) == false)
                length = current.item.length * scale;
            if (current.child != nullptr)
            {
                // 교차축 길이를 정하지 않았으면 남는 폭을 다 채운다.
                //  - 맞춤 항목은 정렬이 `stretch`가 아니면 원하는 교차 길이에 선다.
                float cross_length { current.item.cross_length > 0.0f ? current.item.cross_length * scale : cross_total };
                if (current.item.fit && current.item.cross_length <= 0.0f && config_.cross_alignment != stack_alignment::stretch)
                    cross_length = (row ? fitted[index].height : fitted[index].width) * scale;
                float cross_offset { 0.0f };
                if (config_.cross_alignment == stack_alignment::center)
                    cross_offset = (cross_total - cross_length) / 2.0f;
                else if (config_.cross_alignment == stack_alignment::end)
                    cross_offset = cross_total - cross_length;

                const rect_f slot {
                    row ? left + offset : left + cross_offset,
                    row ? top + cross_offset : top + offset,
                    row ? length : cross_length,
                    row ? cross_length : length,
                };
                current.child->arrange(context.for_child(slot));
            }
            offset += length + spacing;
        }
    }

    void stack_element::draw(draw_context& context, const interaction_snapshot& interaction) const
    {
        draw_children(context, interaction);
    }

    std::optional<size_f> stack_element::preferred_size(const measure_context& context, const float available_width) const
    {
        const bool row { config_.direction == stack_direction::row };
        const float padding_width { config_.padding.left + config_.padding.right };
        const float padding_height { config_.padding.top + config_.padding.bottom };
        const float width { std::max(0.0f, available_width - padding_width) };
        const float unlimited { std::numeric_limits<float>::infinity() };
        const std::vector<size_f> fitted { fitted_sizes(context, width, unlimited) };
        float main { entries_.empty() ? 0.0f : config_.spacing * static_cast<float>(entries_.size() - 1) };
        float cross { 0.0f };
        bool answered { false };
        for (std::size_t index = 0; index < entries_.size(); ++index)
        {
            const entry& current { entries_[index] };
            std::optional<size_f> size {};
            if (current.item.fit)
                size = fitted[index];
            else if (current.child != nullptr)
                size = measured_size(*current.child, context, row ? unlimited : width);
            if (current.item.fit)
                main += row ? size->width : size->height;
            else if (current.item.weight > 0.0f)
                main += current.item.minimum;
            else
                main += current.item.length;
            if (size.has_value())
                answered = true;
            const float wanted_cross { current.item.cross_length > 0.0f ? current.item.cross_length : (size.has_value() ? (row ? size->height : size->width) : 0.0f) };
            cross = std::max(cross, wanted_cross);
        }
        if (answered == false)
            return std::nullopt;
        return row ? size_f { main + padding_width, cross + padding_height } : size_f { cross + padding_width, main + padding_height };
    }
}

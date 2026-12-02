#include "host/system_popup.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace luil {
    namespace {
        [[nodiscard]] int to_pixels(const float logical, const float scale) noexcept
        {
            return static_cast<int>(std::lround(logical * scale));
        }

        [[nodiscard]] std::int64_t overlap(const screen_rect& left, const screen_rect& right) noexcept
        {
            const std::int64_t width { std::min(left.right, right.right) - std::max(left.left, right.left) };
            const std::int64_t height { std::min(left.bottom, right.bottom) - std::max(left.top, right.top) };
            return width > 0 && height > 0 ? width * height : 0;
        }

        // 점에서 사각형까지 거리의 제곱이다. 안이면 0이다.
        [[nodiscard]] std::int64_t distance(const screen_rect& rect, const std::int64_t x, const std::int64_t y) noexcept
        {
            const std::int64_t dx { x < rect.left ? rect.left - x : (x >= rect.right ? x - rect.right + 1 : 0) };
            const std::int64_t dy { y < rect.top ? rect.top - y : (y >= rect.bottom ? y - rect.bottom + 1 : 0) };
            return dx * dx + dy * dy;
        }

        [[nodiscard]] popup_edge opposite(const popup_edge edge) noexcept
        {
            switch (edge)
            {
            case popup_edge::bottom:
                return popup_edge::top;
            case popup_edge::top:
                return popup_edge::bottom;
            case popup_edge::left:
                return popup_edge::right;
            case popup_edge::right:
                break;
            }
            return popup_edge::left;
        }

        // 그 변 바깥에서 popup이 쓸 수 있는 길이다 (간격을 뺀 앵커 변에서 작업 영역 끝까지).
        [[nodiscard]] int room(const popup_edge edge, const screen_rect& anchor, const screen_rect& work, const int gap) noexcept
        {
            switch (edge)
            {
            case popup_edge::bottom:
                return work.bottom - (anchor.bottom + gap);
            case popup_edge::top:
                return anchor.top - gap - work.top;
            case popup_edge::left:
                return anchor.left - gap - work.left;
            case popup_edge::right:
                break;
            }
            return work.right - (anchor.right + gap);
        }

        // 맞춤 축의 시작 자리다. `low`·`high`는 앵커의 그 축 끝이고 `size`는 popup의 그 축 길이다.
        [[nodiscard]] int align(const popup_alignment alignment, const int low, const int high, const int size) noexcept
        {
            switch (alignment)
            {
            case popup_alignment::center:
                return low + (high - low - size) / 2;
            case popup_alignment::end:
                return high - size;
            case popup_alignment::start:
                break;
            }
            return low;
        }
    }

    std::optional<std::size_t> display_for_anchor(const screen_rect& anchor, const std::span<const display_info> displays) noexcept
    {
        if (displays.empty())
            return std::nullopt;
        std::size_t best { 0 };
        std::int64_t best_overlap { 0 };
        for (std::size_t index { 0 }; index < displays.size(); ++index)
            if (const std::int64_t value { overlap(anchor, displays[index].bounds) }; value > best_overlap)
            {
                best_overlap = value;
                best = index;
            }
        if (best_overlap > 0)
            return best;
        const std::int64_t x { (static_cast<std::int64_t>(anchor.left) + anchor.right) / 2 };
        const std::int64_t y { (static_cast<std::int64_t>(anchor.top) + anchor.bottom) / 2 };
        std::int64_t nearest { std::numeric_limits<std::int64_t>::max() };
        for (std::size_t index { 0 }; index < displays.size(); ++index)
            if (const std::int64_t value { distance(displays[index].bounds, x, y) }; value < nearest)
            {
                nearest = value;
                best = index;
            }
        return best;
    }

    system_popup_frame place_system_popup(
        const screen_rect& anchor, const screen_rect& work, const float scale, const float width, const float height, const popup_system_anchor& rule) noexcept
    {
        const float factor { scale > 0.0f ? scale : 1.0f };
        const int popup_width { std::max(1, to_pixels(width, factor)) };
        const int popup_height { std::max(1, to_pixels(height, factor)) };
        const int gap { std::max(0, to_pixels(rule.gap, factor)) };
        const int visible { std::min(popup_height, std::max(1, work.bottom - work.top)) };

        popup_edge edge { rule.edge };
        const bool vertical { edge == popup_edge::bottom || edge == popup_edge::top };
        const int needed { vertical ? visible : popup_width };
        if (rule.flip)
        {
            const int here { room(edge, anchor, work, gap) };
            if (here < needed && room(opposite(edge), anchor, work, gap) > here)
                edge = opposite(edge);
        }

        int x { 0 };
        int y { 0 };
        switch (edge)
        {
        case popup_edge::bottom:
            y = anchor.bottom + gap;
            break;
        case popup_edge::top:
            y = anchor.top - gap - visible;
            break;
        case popup_edge::left:
            x = anchor.left - gap - popup_width;
            break;
        case popup_edge::right:
            x = anchor.right + gap;
            break;
        }
        if (vertical)
            x = align(rule.alignment, anchor.left, anchor.right, popup_width);
        else
            y = align(rule.alignment, anchor.top, anchor.bottom, visible);

        const screen_area area { work.left, work.top, work.right, work.bottom };
        const auto [clamped_x, clamped_y] { clamp_popup_position(x, y, popup_width, visible, area) };
        return { clamped_x, clamped_y, popup_width, visible, edge };
    }

    std::shared_ptr<const ui_frame> drop_unsupported_system_popups(std::shared_ptr<const ui_frame> frame, const ui_platform_capabilities& capabilities)
    {
        if (frame == nullptr || capabilities.system_item_popups)
            return frame;
        const auto system { [](const ui_popup& popup) { return popup.system_anchor.has_value(); } };
        if (std::ranges::none_of(frame->popups, system))
            return frame;
        auto copy { std::make_shared<ui_frame>(*frame) };
        std::erase_if(copy->popups, system);
        return copy;
    }
}

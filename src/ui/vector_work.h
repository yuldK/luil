#pragma once

#include "include/core/SkPoint.h"
#include "include/core/SkRect.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

// 윤곽을 합치는 일의 셈이다. SVG의 `clipPath`와 Lottie의 merge·마스크가 함께 쓴다 (docs/vector-image-design.md).
namespace luil {
    // 합치는 일은 모인 점의 제곱이고, 선들이 서로 가로지르면 그 자리의 수의 제곱이 더 크다. 요소 몇 개만큼의
    // 일인가로 바꾸는 수다.
    inline constexpr double outline_points_per_element { 1024.0 };
    inline constexpr double outline_crossings_per_element { 65536.0 };
    // 가로지르는 자리를 세며 견주는 선의 짝의 상한이다. 넘으면 모든 짝이 가로지르는 것으로 본다.
    inline constexpr std::uint64_t maximum_outline_checks { std::uint64_t { 1 } << 28 };

    // 윤곽의 선 하나다. 곡선이면 양 끝과, 조절점을 감싼 사각형만 본다.
    struct outline_segment
    {
        SkRect bounds { SkRect::MakeEmpty() };
        SkPoint from {};
        SkPoint to {};
        bool straight { false };
        // 몇째 윤곽의 몇째 선인가. 윤곽을 하나만 재는 쪽은 비워 둔다.
        std::uint32_t outline { 0 };
        std::uint32_t order { 0 };
    };

    // `from`에서 `to`로 그은 선의 어느 쪽에 점이 있는가다. 0이면 그 선 위다.
    [[nodiscard]] inline double side_of_line(const SkPoint from, const SkPoint to, const SkPoint point) noexcept
    {
        return (double { to.x() } - from.x()) * (double { point.y() } - from.y()) - (double { to.y() } - from.y()) * (double { point.x() } - from.x());
    }

    // 두 선이 만나는가. 끝이 닿거나 한 직선에 놓인 것도 만난다고 보고, 곡선은 사각형이 겹친 것으로 충분하다.
    [[nodiscard]] inline bool segments_touch(const outline_segment& one, const outline_segment& other) noexcept
    {
        if (one.straight == false || other.straight == false)
            return true;
        const auto apart = [](const double first, const double second) { return (first > 0.0 && second > 0.0) || (first < 0.0 && second < 0.0); };
        return apart(side_of_line(one.from, one.to, other.from), side_of_line(one.from, one.to, other.to)) == false
            && apart(side_of_line(other.from, other.to, one.from), side_of_line(other.from, other.to, one.to)) == false;
    }

    // 사각형이 겹치는 선의 짝마다 `visit`를 부른다. 선은 왼쪽부터 다시 늘어선다. `checks`를 다 쓰면 멈추고 거짓이다.
    template <typename Visit>
    [[nodiscard]] bool visit_near_segments(std::vector<outline_segment>& segments, std::uint64_t& checks, const Visit& visit)
    {
        std::ranges::sort(segments, std::ranges::less {}, [](const outline_segment& part) { return part.bounds.left(); });
        for (std::size_t first { 0 }; first < segments.size(); ++first)
        {
            const outline_segment& own { segments[first] };
            for (std::size_t second { first + 1 }; second < segments.size() && segments[second].bounds.left() <= own.bounds.right(); ++second)
            {
                if (checks == 0)
                    return false;
                --checks;
                const outline_segment& other { segments[second] };
                if (other.bounds.top() <= own.bounds.bottom() && own.bounds.top() <= other.bounds.bottom())
                    visit(own, other);
            }
        }
        return true;
    }
}

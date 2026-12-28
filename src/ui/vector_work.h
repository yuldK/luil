#pragma once

#include "include/core/SkPath.h"
#include "include/core/SkPathIter.h"
#include "include/core/SkPathTypes.h"
#include "include/core/SkPoint.h"
#include "include/core/SkRect.h"
#include "include/core/SkSpan.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

// 윤곽을 합치는 일의 셈이다. SVG의 `clipPath`와 Lottie의 merge·마스크가 함께 쓴다 (docs/vector-image-design.md).
namespace luil {
    // 합치는 일은 모인 점의 제곱이고, 선들이 서로 가로지르면 그 자리의 수의 제곱이 더 크다. 요소 몇 개만큼의
    // 일인가로 바꾸는 수다.
    inline constexpr double outline_points_per_element { 1024.0 };
    inline constexpr double outline_crossings_per_element { 65536.0 };
    // 한 번에 합치는 선들 가운데 같은 직선에 겹쳐 놓인 것이다. 합치는 쪽은 겹친 짝끼리 다시 견주고 그때마다 포개진 선을 모두
    // 거쳐, 일이 (짝의 수)² × (포개진 깊이)다.
    inline constexpr double outline_overlaps_per_element { 512.0 };
    // 가로지르는 자리를 세며 견주는 선의 짝의 상한이다. 넘으면 모든 짝이 가로지르고 모든 선이 포개진 것으로 본다.
    inline constexpr std::uint64_t maximum_outline_checks { std::uint64_t { 1 } << 28 };
    // 견주는 동안 멈출지를 묻는 간격이다.
    inline constexpr std::uint64_t outline_stop_checks { std::uint64_t { 1 } << 20 };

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

    // 좌표에 견준 거리다. 이 비율 안에서 다른 선은 같은 자리로 본다.
    inline constexpr float outline_same_share { 1.0f / 1048576.0f };
    // 합치는 쪽이 겹친 것으로 다룰지를 거듭 다시 재는 비율이다. 이만큼 어긋난 것은 꼭 같은 자리보다 오히려 오래 걸린다.
    inline constexpr float outline_near_share { 1.0f / 131072.0f };

    [[nodiscard]] inline float outline_tolerance(const SkRect& bounds, const float share = outline_same_share) noexcept
    {
        return share * std::max({ std::abs(bounds.left()), std::abs(bounds.top()), std::abs(bounds.right()), std::abs(bounds.bottom()) });
    }

    // 선 하나를 감싼 사각형을 짓는다. 거의 겹친 선도 `visit_near_segments`가 짝으로 만나게 조금 넓힌다.
    [[nodiscard]] inline SkRect outline_bounds(const SkSpan<const SkPoint> points) noexcept
    {
        SkRect bounds { SkRect::BoundsOrEmpty(points) };
        const float reach { outline_tolerance(bounds, outline_near_share) };
        bounds.outset(reach, reach);
        return bounds;
    }

    // 두 선이 서로를 꿰뚫고 지나가는가. 닿기만 한 것과 겹친 것은 아니고, 곡선은 양 끝을 이은 선으로 본다. 합친 결과에
    // 새 점이 남는 자리를 가리는 것이라, 만나는지 모를 때 많은 쪽으로 보는 `segments_touch`와 다르다.
    [[nodiscard]] inline bool segments_cross(const outline_segment& one, const outline_segment& other) noexcept
    {
        const double tolerance { 2.0 * std::max(outline_tolerance(one.bounds), outline_tolerance(other.bounds)) };
        const auto divides = [tolerance](const outline_segment& line, const outline_segment& part) {
            const double margin { tolerance * SkPoint::Distance(line.from, line.to) };
            const double first { side_of_line(line.from, line.to, part.from) };
            const double second { side_of_line(line.from, line.to, part.to) };
            return (first > margin && second < -margin) || (first < -margin && second > margin);
        };
        return divides(one, other) && divides(other, one);
    }

    // 두 선이 같은 자리에 겹쳐 놓였는가. 곡선은 사각형이 같은 것으로 본다.
    [[nodiscard]] inline bool segments_overlap(const outline_segment& one, const outline_segment& other, const float share = outline_same_share) noexcept
    {
        const double tolerance { 2.0 * std::max(outline_tolerance(one.bounds, share), outline_tolerance(other.bounds, share)) };
        if (one.straight != other.straight)
            return false;
        if (one.straight == false)
        {
            const auto close = [tolerance](const float first, const float second) { return std::abs(double { first } - second) <= tolerance; };
            return close(one.bounds.left(), other.bounds.left()) && close(one.bounds.top(), other.bounds.top()) && close(one.bounds.right(), other.bounds.right()) && close(one.bounds.bottom(), other.bounds.bottom());
        }
        const double one_length { SkPoint::Distance(one.from, one.to) };
        const double other_length { SkPoint::Distance(other.from, other.to) };
        const outline_segment& base { one_length >= other_length ? one : other };
        const outline_segment& shorter { one_length >= other_length ? other : one };
        const double length { std::max(one_length, other_length) };
        if (length <= tolerance || std::abs(side_of_line(base.from, base.to, shorter.from)) > tolerance * length || std::abs(side_of_line(base.from, base.to, shorter.to)) > tolerance * length)
            return false;
        // 한 직선에서 끝만 닿은 것은 겹친 것이 아니다.
        const auto along = [&base, length](const SkPoint point) {
            return ((double { base.to.x() } - base.from.x()) * (double { point.x() } - base.from.x()) + (double { base.to.y() } - base.from.y()) * (double { point.y() } - base.from.y())) / length;
        };
        const auto [start, end] { std::minmax({ along(shorter.from), along(shorter.to) }) };
        return std::min(end, length) - std::max(start, 0.0) > tolerance;
    }

    // `segments`에서 겹쳐 놓인 짝을 모은다. 모으는 동안 `segments`를 다시 늘어놓지 않는다.
    class outline_overlaps
    {
    public:
        explicit outline_overlaps(const std::vector<outline_segment>& segments)
            : segments_ { &segments }
            , overlapped_(segments.size())
        {
        }

        // 겹쳤으면 더한다. 꼭 겹치지 않고 거의 겹친 짝은 둘로 센다.
        void add(const outline_segment& one, const outline_segment& other)
        {
            if (segments_overlap(one, other, outline_near_share) == false)
                return;
            pairs_ += segments_overlap(one, other) ? 1.0 : 2.0;
            found_ += 1.0;
            for (const outline_segment* const segment : { &one, &other })
            {
                const std::size_t index { static_cast<std::size_t>(segment - segments_->data()) };
                lines_ += overlapped_[index] ? 0.0 : 1.0;
                overlapped_[index] = true;
            }
        }

        [[nodiscard]] double pairs() const noexcept
        {
            return pairs_;
        }

        // 겹친 선 하나와 같은 자리에 놓인 선의 수다. 자기도 센다.
        [[nodiscard]] double depth() const noexcept
        {
            return lines_ > 0.0 ? 1.0 + 2.0 * found_ / lines_ : 0.0;
        }

    private:
        const std::vector<outline_segment>* segments_ { nullptr };
        std::vector<bool> overlapped_ {};
        double pairs_ { 0.0 };
        double found_ { 0.0 };
        double lines_ { 0.0 };
    };

    [[nodiscard]] inline double overlap_work(const double pairs, const double depth) noexcept
    {
        return pairs * pairs * depth / outline_overlaps_per_element;
    }

    // 견주는 상한을 다 써 세지 못한 선 `lines`개의 일이다. 모두 한 직선에 포개진 것으로 본다. 센 데까지만 쓰면 상한을 다
    // 쓰게 하는 선을 곁들인 문서가 포개진 선의 일 없이 지나간다.
    [[nodiscard]] inline double unchecked_overlap_work(const double lines) noexcept
    {
        return lines > 1.0 ? overlap_work(lines * (lines - 1.0) / 2.0, lines) : 0.0;
    }

    // 경로의 선을 `outline`째 윤곽의 것으로 더한다. 이미 닫힌 자리를 다시 닫는 것은 선이 아니다.
    inline void append_segments(const SkPath& path, const std::uint32_t outline, std::vector<outline_segment>& segments)
    {
        SkPathIter iterator { path.iter() };
        std::uint32_t order { 0 };
        while (const std::optional<SkPathIter::Rec> part { iterator.next() })
        {
            const bool straight { part->fVerb == SkPathVerb::kLine || part->fVerb == SkPathVerb::kClose };
            if (part->fVerb == SkPathVerb::kMove || (part->fVerb == SkPathVerb::kClose && part->fPoints.front() == part->fPoints.back()))
                continue;
            segments.push_back({ outline_bounds(part->fPoints), part->fPoints.front(), part->fPoints.back(), straight, outline, order++ });
        }
    }

    // 사각형이 겹치는 선의 짝마다 `visit`를 부른다. 선은 왼쪽부터 다시 늘어선다. `checks`를 다 쓰거나 `stop`이 참이면 멈추고
    // 거짓이다.
    //  - 남은 `checks`로 간격을 재므로, 작은 것을 여러 번 견주어도 `outline_stop_checks`마다 한 번 묻는다.
    template <typename Stop, typename Visit>
    [[nodiscard]] bool visit_near_segments(std::vector<outline_segment>& segments, std::uint64_t& checks, const Stop& stop, const Visit& visit)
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
                if (checks % outline_stop_checks == 0 && stop())
                    return false;
                const outline_segment& other { segments[second] };
                if (other.bounds.top() <= own.bounds.bottom() && own.bounds.top() <= other.bounds.bottom())
                    visit(own, other);
            }
        }
        return true;
    }
}

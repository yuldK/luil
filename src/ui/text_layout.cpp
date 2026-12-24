#include "luil/ui/text_layout.h"

#include "luil/text/grapheme.h"
#include "luil/text/line_break.h"
#include "ui/line_fold.h"
#include "ui/text_layout_internal.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <iterator>
#include <utility>

namespace luil {
    namespace {
        std::atomic<std::uint64_t> layout_revision { 1 };

        std::vector<std::size_t> boundaries_of(const std::u8string_view text)
        {
            return text::grapheme_boundaries(text);
        }

        std::vector<text_layout_stop> stops_of(const std::u8string_view text, const text_layout_segment& shaped, bool& approximate)
        {
            std::vector<text_layout_stop> stops {};
            const auto boundaries { boundaries_of(text) };
            // cluster는 원문 순서다. Glyph의 시각 순서와 별개다.
            std::size_t cluster { 0 };
            for (const auto at : boundaries)
            {
                while (cluster + 1 < shaped.clusters.size() && shaped.clusters[cluster].end < at)
                    ++cluster;
                // 방향이 바뀌는 두 경계는 RTL 묶음의 양 끝으로 정한다. 같은 논리 위치가
                // 시각상 두 자리에 걸릴 때 한쪽 끝이 겹쳐 화살표로 건너뛰지 않게 한다.
                if (cluster + 1u < shaped.clusters.size() && shaped.clusters[cluster].rtl == false
                    && shaped.clusters[cluster + 1u].rtl && shaped.clusters[cluster + 1u].begin == at)
                    ++cluster;
                float x { at == 0 ? 0.0f : shaped.width };
                if (cluster < shaped.clusters.size())
                {
                    const auto& item { shaped.clusters[cluster] };
                    const auto first { std::lower_bound(boundaries.begin(), boundaries.end(), item.begin) };
                    const auto last { std::lower_bound(first, boundaries.end(), item.end) };
                    const auto count { last - first };
                    const auto position { std::lower_bound(first, last, at) - first };
                    const float fraction { count > 0 ? static_cast<float>(position) / static_cast<float>(count) : (at >= item.end ? 1.0f : 0.0f) };
                    x = item.rtl ? item.right - fraction * (item.right - item.left) : item.left + fraction * (item.right - item.left);
                    if (count > 1)
                    {
                        const auto precise { std::lower_bound(shaped.ligature_stops.begin(), shaped.ligature_stops.end(), at, [](const auto& stop, const auto offset) { return stop.offset < offset; }) };
                        if (precise != shaped.ligature_stops.end() && precise->offset == at)
                            x = precise->x;
                        else if (at > item.begin && at < item.end)
                            approximate = true;
                    }
                }
                stops.push_back({ at, x });
            }
            return stops;
        }

        float x_at(const std::span<const text_layout_stop> stops, const std::size_t offset) noexcept
        {
            if (stops.empty())
                return 0.0f;
            const auto found { std::upper_bound(stops.begin(), stops.end(), offset,
                [](const auto at, const auto& stop) { return at < stop.offset; })
            };
            return found == stops.begin() ? found->x : std::prev(found)->x;
        }

        // 글자소 경계마다 문단 처음부터 그 앞까지의 advance 합이다. 두 값의 차가 그 사이 글의 폭이다.
        //  - RTL이 있으면 caret x가 원문 순서로 줄어들어 그 차가 폭이 아니다. cluster의 폭을 원문 순서로 더한다.
        //  - RTL이 없으면 caret x가 곧 그 합이다.
        std::vector<float> advances_of(const std::span<const text_layout_stop> stops, const text_layout_segment& shaped)
        {
            std::vector<float> advances {};
            advances.reserve(stops.size());
            if (std::ranges::none_of(shaped.clusters, &text_layout_cluster::rtl))
            {
                std::ranges::transform(stops, std::back_inserter(advances), &text_layout_stop::x);
                return advances;
            }

            std::size_t cluster { 0 };
            float before { 0.0f };
            for (const auto& stop : stops)
            {
                for (; cluster < shaped.clusters.size() && shaped.clusters[cluster].end <= stop.offset; ++cluster)
                    before += shaped.clusters[cluster].right - shaped.clusters[cluster].left;
                float inside { 0.0f };
                if (cluster < shaped.clusters.size() && shaped.clusters[cluster].begin < stop.offset)
                    inside = std::abs(stop.x - (shaped.clusters[cluster].rtl ? shaped.clusters[cluster].right : shaped.clusters[cluster].left));
                advances.push_back(before + inside);
            }
            return advances;
        }

        // 줄 처음 `first`에서 폭에 드는 가장 먼 글자소 경계의 번호다. 한 글자소도 들지 않으면 한 글자소는 둔다.
        //  - `step`은 줄 길이의 어림(앞 줄의 글자소 수)이다. 거기서 시작해 걸음을 두 배로 늘려 넘치는 자리를 잡고 그 사이를
        //    이분 탐색한다. 줄마다 그 줄 길이의 몇 배만 재므로 잰 양이 문단 길이에 비례한다.
        template<typename fits_function>
        std::size_t farthest_fit(const std::size_t count, const std::size_t first, std::size_t step, fits_function&& fits)
        {
            const std::size_t last { count - 1 };
            std::size_t good { first };
            std::size_t bad { count };
            while (good < last)
            {
                const std::size_t probe { std::min(first + step, last) };
                if (fits(probe) == false)
                {
                    bad = probe;
                    break;
                }
                good = probe;
                step *= 2;
            }
            while (bad - good > 1 && good < last)
            {
                const std::size_t middle { good + (bad - good) / 2 };
                if (fits(middle))
                    good = middle;
                else
                    bad = middle;
            }
            return std::max(good, first + 1);
        }

        // 측정기 길의 배치다. `carets`가 거짓이면 줄의 폭과 매단 공백을 뺀 폭만 잰다.
        text_layout measured_layout(text_layout_request request, const text_measurer& measurer, const bool carets)
        {
            normalize_text_layout_request(request);
            const float size { request.font_size };
            const float height { request.line_height > 0.0f ? request.line_height : std::max(1.0f, size * 1.5f) };
            const auto measure = [&measurer, size](const std::u8string_view text) { return measurer ? measurer(text, size) : 0.0f; };
            const auto shape = [&](const std::u8string_view text, std::size_t) {
                text_layout_segment segment {};
                segment.height = height;
                segment.baseline = (height - size) * 0.5f + size * 0.8f;
                segment.ascent = size * 0.8f;
                segment.descent = size * 0.2f;
                std::vector<std::size_t> boundaries { 0 };
                if (carets)
                    boundaries = boundaries_of(text);
                else
                {
                    if (const auto visible { trim_hanging_end(text) }; visible > 0 && visible < text.size())
                        boundaries.push_back(visible);
                    if (text.empty() == false)
                        boundaries.push_back(text.size());
                }

                float previous { 0.0f };
                for (std::size_t index { 0 }; index + 1 < boundaries.size(); ++index)
                {
                    const auto next { boundaries[index + 1] };
                    const float width { measure(text.substr(0, next)) };
                    segment.clusters.push_back({ boundaries[index], next, 0, previous, width, false });
                    previous = width;
                }
                segment.width = previous;
                return segment;
            };
            return build_text_layout(std::move(request), text_layout_backend::measured, shape, measure);
        }
    }

    std::uint64_t text_layout_revision() noexcept { return layout_revision.load(std::memory_order_relaxed); }
    void invalidate_text_layouts() noexcept { layout_revision.fetch_add(1, std::memory_order_relaxed); }
    bool text_layout::valid() const noexcept { return data_ != nullptr; }
    std::u8string_view text_layout::text() const noexcept { return data_ != nullptr ? data_->text : std::u8string_view {}; }
    text_layout_backend text_layout::backend() const noexcept { return data_ != nullptr ? data_->backend : text_layout_backend::unavailable; }
    text_layout_size text_layout::size() const noexcept { return data_ != nullptr ? data_->size : text_layout_size {}; }
    std::span<const text_layout_line> text_layout::lines() const noexcept { return data_ != nullptr ? std::span<const text_layout_line> { data_->lines } : std::span<const text_layout_line> {}; }
    std::span<const text_layout_cluster> text_layout::clusters() const noexcept { return data_ != nullptr ? std::span<const text_layout_cluster> { data_->clusters } : std::span<const text_layout_cluster> {}; }
    std::span<const text_layout_run> text_layout::runs() const noexcept { return data_ != nullptr ? std::span<const text_layout_run> { data_->runs } : std::span<const text_layout_run> {}; }
    std::span<const text_layout_stop> text_layout::caret_stops() const noexcept { return data_ != nullptr ? std::span<const text_layout_stop> { data_->stops } : std::span<const text_layout_stop> {}; }
    bool text_layout::approximate_ligature_carets() const noexcept { return data_ != nullptr && data_->approximate; }

    std::size_t text_layout::storage_bytes() const noexcept
    {
        if (data_ == nullptr)
            return 0;
        std::size_t size { sizeof(text_layout_data) + data_->text.capacity() };
        size += data_->lines.capacity() * sizeof(text_layout_line) + data_->clusters.capacity() * sizeof(text_layout_cluster);
        size += data_->runs.capacity() * sizeof(text_layout_run) + data_->stops.capacity() * sizeof(text_layout_stop);
        size += data_->drawings.capacity() * sizeof(std::shared_ptr<const text_layout_draw_data>);
        for (const auto& drawing : data_->drawings)
            if (drawing != nullptr)
                size += drawing->storage_bytes();
        return size;
    }

    std::size_t text_layout::line_at(const std::size_t offset, const bool upstream) const noexcept
    {
        if (data_ == nullptr || data_->lines.empty())
            return 0;
        const auto& lines { data_->lines };
        const auto found { std::lower_bound(lines.begin(), lines.end(), std::min(offset, data_->text.size()),
            [](const auto& line, const auto at) { return line.end < at || (line.end == at && line.wrapped); })
        };
        std::size_t index { found == lines.end() ? lines.size() - 1 : static_cast<std::size_t>(found - lines.begin()) };
        if (index > 0 && offset < lines[index].begin)
            --index;
        if (upstream && index > 0 && lines[index - 1].wrapped && lines[index - 1].end == offset)
            --index;
        return index;
    }

    rect_f text_layout::caret_rect(const std::size_t offset, const bool upstream) const noexcept
    {
        if (data_ == nullptr || data_->lines.empty())
            return {};
        const auto& row { data_->lines[line_at(offset, upstream)] };
        const auto stops { std::span<const text_layout_stop> { data_->stops }.subspan(row.stop_begin, row.stop_count) };
        return { x_at(stops, std::clamp(offset, row.begin, row.end)), row.top, 0.0f, row.height };
    }

    text_caret_position text_layout::hit_test(const zoom_point point) const noexcept
    {
        if (data_ == nullptr || data_->lines.empty() || point.y < 0.0f)
            return {};
        if (point.y >= data_->size.height)
            return { data_->text.size(), false };
        const auto found { std::upper_bound(data_->lines.begin(), data_->lines.end(), point.y,
            [](const float y, const auto& row) { return y < row.top; })
        };
        const auto& row { found == data_->lines.begin() ? *found : *std::prev(found) };
        const auto stops { std::span<const text_layout_stop> { data_->stops }.subspan(row.stop_begin, row.stop_count) };
        std::size_t offset { row.begin };
        if (row.increasing && stops.empty() == false)
        {
            const auto after { std::upper_bound(stops.begin(), stops.end(), point.x, [](const float x, const auto& stop) { return x < stop.x; }) };
            auto nearest { after == stops.end() ? std::prev(after) : after };
            if (after != stops.begin() && (after == stops.end() || point.x - std::prev(after)->x < after->x - point.x))
                nearest = std::prev(after);
            const auto last_equal { std::upper_bound(nearest, stops.end(), nearest->x, [](const float x, const auto& stop) { return x < stop.x; }) };
            offset = std::prev(last_equal)->offset;
        }
        else
        {
            float distance { std::numeric_limits<float>::max() };
            for (const auto& stop : stops)
                if (const float candidate { std::abs(stop.x - point.x) }; candidate <= distance)
                {
                    distance = candidate;
                    offset = stop.offset;
                }
        }
        return { offset, row.wrapped && offset == row.end };
    }

    std::optional<std::size_t> text_layout::visual_step(const std::size_t caret, const std::size_t anchor, const bool right, const bool extend) const noexcept
    {
        if (data_ == nullptr || data_->lines.empty())
            return std::nullopt;
        const auto index { line_at(caret) };
        const auto& row { data_->lines[index] };
        if (row.increasing || (extend == false && (anchor < row.begin || anchor > row.end)))
            return std::nullopt;
        const auto stops { caret_stops().subspan(row.stop_begin, row.stop_count) };
        const auto point = [&](const std::size_t offset) { return std::pair { x_at(stops, offset), offset }; };
        const auto here { point(caret) };
        if (extend == false && anchor != caret)
            return right ? std::max(here, point(anchor)).second : std::min(here, point(anchor)).second;

        // 같은 x를 갖는 글자소도 건너뛰지 않도록 논리 위치로 동점을 푼다.
        auto best { here };
        for (const auto& stop : stops)
        {
            const auto next { std::pair { stop.x, stop.offset } };
            if (right ? next > here && (best == here || next < best) : next < here && (best == here || next > best))
                best = next;
        }
        return best.second;
    }

    std::vector<rect_f> text_layout::selection_rects(std::size_t begin, std::size_t end) const
    {
        std::vector<rect_f> rects {};
        if (data_ == nullptr)
            return rects;
        if (begin > end)
            std::swap(begin, end);
        begin = std::min(begin, data_->text.size());
        end = std::min(end, data_->text.size());
        if (begin == end)
        {
            rects.push_back(caret_rect(begin));
            return rects;
        }
        for (std::size_t index { line_at(begin) }; index < data_->lines.size(); ++index)
        {
            const auto& row { data_->lines[index] };
            if (row.begin >= end)
                break;
            const auto stops { std::span<const text_layout_stop> { data_->stops }.subspan(row.stop_begin, row.stop_count) };
            const auto from { std::max(begin, row.begin) };
            const auto to { std::min(end, row.end) };
            if (row.increasing == false)
            {
                // 선택 구간은 논리 순서이고 칠할 조각은 시각 순서다. 경계의 caret 한 쌍만
                // 쓰면 RTL에 인접한 무관한 글까지 칠해진다. 합자 안쪽만 caret 위치를 쓴다.
                //  - cluster는 원문 순서라 구간의 처음을 이분 탐색한다. 긴 줄에 구간이 많아도 구간마다 줄 전체를 훑지 않는다.
                std::vector<std::pair<float, float>> parts {};
                auto next { std::partition_point(data_->clusters.begin(), data_->clusters.end(), [from](const auto& cluster) { return cluster.end <= from; }) };
                for (; next != data_->clusters.end() && next->begin < to; ++next)
                {
                    const auto& cluster { *next };
                    const float first { from > cluster.begin ? x_at(stops, from) : (cluster.rtl ? cluster.right : cluster.left) };
                    const float last { to < cluster.end ? x_at(stops, to) : (cluster.rtl ? cluster.left : cluster.right) };
                    parts.emplace_back(std::min(first, last), std::max(first, last));
                }
                if (end > row.end && row.wrapped == false)
                    parts.emplace_back(row.width, row.width + data_->font_size / 3.0f);
                std::sort(parts.begin(), parts.end());
                // 닿은 변은 조각의 값 그대로 견준다. 폭에서 되돌려 셈하면 반올림 때문에 맞닿은 조각이 갈라져 사이에 옅은 선이 선다.
                float edge { 0.0f };
                for (auto part { parts.begin() }; part != parts.end(); ++part)
                {
                    const auto [left, right] { *part };
                    if (part == parts.begin() || edge < left)
                    {
                        rects.push_back({ left, row.top, right - left, row.height });
                        edge = right;
                    }
                    else
                    {
                        edge = std::max(edge, right);
                        rects.back().width = edge - rects.back().x;
                    }
                }
                continue;
            }
            float left { x_at(stops, from) };
            float right { x_at(stops, to) };
            if (left > right)
                std::swap(left, right);
            // 고른 줄 바꿈의 표시다. 요청이 물리 픽셀이라 글자 크기를 따른다 — 12px에서 예전의 4px이다.
            if (end > row.end && row.wrapped == false)
                right += data_->font_size / 3.0f;
            rects.push_back({ left, row.top, right - left, row.height });
        }
        return rects;
    }

    void normalize_text_layout_request(text_layout_request& request) noexcept
    {
        request.font_size = std::isfinite(request.font_size) ? std::max(0.0f, request.font_size) : 12.0f;
        // 접지 않으면 폭은 기하에 쓰이지 않는다. 남겨 두면 폭만 다른 같은 배치가 cache를 따로 채운다.
        if (request.wrap == false || std::isfinite(request.width) == false || request.width < 0.0f)
            request.width = 0.0f;
        // 정책도 접을 때만 기하를 바꾼다. 한 줄 배치는 정책이 달라도 한 항목이다.
        if (request.wrap == false)
            request.line_break = text::line_break_policy::hangul_words;
        if (std::isfinite(request.line_height) == false || request.line_height < 0.0f)
            request.line_height = 0.0f;
    }

    text_layout build_text_layout(text_layout_request request, const text_layout_backend backend, const text_layout_shaper& shape, const text_layout_ruler& ruler)
    {
        normalize_text_layout_request(request);
        auto data { std::make_shared<text_layout_data>() };
        data->text = std::move(request.text);
        data->backend = backend;
        data->font_size = request.font_size;
        const std::u8string_view text { data->text };
        std::size_t logical { 0 };
        const auto append = [&](const std::size_t begin, const std::size_t end, const bool wrapped, text_layout_segment segment, const std::size_t visible) {
            const auto index { data->lines.size() };
            const float height { std::max(1.0f, segment.height) };
            auto stops { stops_of(text.substr(begin, end - begin), segment, data->approximate) };
            const bool increasing { std::is_sorted(stops.begin(), stops.end(), [](const auto& a, const auto& b) { return a.x < b.x; }) };
            // 접은 줄 끝에 매단 공백은 caret 자리로 남기되 폭에는 넣지 않는다. 넣으면 줄이 접은 폭을 넘은 것처럼 보인다.
            float width { segment.width };
            if (visible < end && increasing && stops.empty() == false)
                width = std::min(width, x_at(stops, visible - begin));
            else if (visible < end && increasing == false)
            {
                // 방향이 섞인 줄은 보이는 끝의 caret이 줄의 오른쪽 끝이 아니다. 보이는 글이 닿는 가장 오른쪽까지다.
                float reach { 0.0f };
                for (const auto& cluster : segment.clusters)
                    if (cluster.begin < visible - begin)
                        reach = std::max(reach, cluster.right);
                width = std::min(width, reach);
            }
            data->lines.push_back({ begin, end, logical, wrapped, width, data->size.height, height, segment.baseline, data->stops.size(), stops.size(), increasing });
            data->lines.back().ascent = segment.ascent;
            data->lines.back().descent = segment.descent;
            data->lines.back().ink_bounds = { segment.ink_bounds.x, data->size.height + segment.baseline + segment.ink_bounds.y,
                segment.ink_bounds.width, segment.ink_bounds.height
            };
            for (auto stop : stops)
            {
                stop.offset += begin;
                data->stops.push_back(stop);
            }
            for (auto cluster : segment.clusters)
            {
                cluster.begin += begin;
                cluster.end += begin;
                cluster.line = index;
                data->clusters.push_back(cluster);
            }
            for (auto run : segment.runs)
            {
                run.begin += begin;
                run.end += begin;
                run.line = index;
                data->runs.push_back(run);
            }
            data->drawings.push_back(std::move(segment.drawing));
            data->size.width = std::max(data->size.width, width);
            data->size.height += height;
        };
        for (std::size_t paragraph { 0 };; ++logical)
        {
            const auto newline { text.find_first_of(u8"\r\n", paragraph) };
            const auto end { newline == std::u8string_view::npos ? text.size() : newline };
            const auto content { text.substr(paragraph, end - paragraph) };
            const bool folds { request.wrap && request.width > 0.0f && content.empty() == false };
            text_layout_segment full {};
            if (folds == false || ruler == nullptr)
                full = shape(content, paragraph);
            if (folds == false || (ruler == nullptr && full.width <= request.width))
                append(paragraph, end, false, std::move(full), end);
            else
            {
                const auto boundaries { boundaries_of(content) };
                std::vector<float> advances {};
                if (ruler == nullptr)
                {
                    bool approximate { false };
                    advances = advances_of(stops_of(content, full, approximate), full);
                }
                // 접어야 하는 문단에서만 후보를 구한다. 자리 고르기는 여러 줄 칸의 측정기 길과 같은 함수다.
                std::vector<text::line_break_opportunity> opportunities {};
                std::size_t first { 0 };
                std::size_t span { 1 };
                while (first + 1 < boundaries.size())
                {
                    const std::size_t start { boundaries[first] };
                    std::size_t fit { first + 1 };
                    if (ruler != nullptr)
                        fit = farthest_fit(boundaries.size(), first, span, [&](const std::size_t index) { return ruler(content.substr(start, boundaries[index] - start)) <= request.width; });
                    else
                        while (fit + 1 < boundaries.size() && advances[fit + 1] - advances[first] <= request.width)
                            ++fit;
                    span = fit - first;
                    // 후보는 늘 글의 끝을 담으므로 한 번 구하면 비지 않는다.
                    if (opportunities.empty() && (ruler == nullptr || boundaries[fit] < content.size()))
                        opportunities = text::line_break_opportunities(content, request.line_break);
                    line_fold fold { choose_line_fold(content, boundaries, opportunities, start, boundaries[fit]) };
                    auto row { shape(content.substr(start, fold.cut - start), paragraph + start) };
                    // 줄 경계 문맥으로 폭이 늘면 앞 후보로 물러서 다시 줄인다. 후보가 없으면 글자소로 물러선다.
                    // 글자소 하나는 넘쳐도 보존하고, 매단 공백 때문에 넓어진 줄은 줄이지 않는다.
                    while (row.width > request.width && fold.cut > boundaries[first + 1] && fold.hanging == false)
                    {
                        fold = previous_line_fold(content, boundaries, opportunities, start, fold.cut);
                        row = shape(content.substr(start, fold.cut - start), paragraph + start);
                    }
                    append(paragraph + start, paragraph + fold.cut, fold.cut < content.size(), std::move(row), paragraph + fold.visible);
                    first = static_cast<std::size_t>(std::lower_bound(boundaries.begin(), boundaries.end(), fold.cut) - boundaries.begin());
                }
            }
            if (newline == std::u8string_view::npos)
                break;
            paragraph = after_line_break(text, newline);
        }
        return text_layout_access::make(std::move(data));
    }

    text_layout remake_text_layout(const text_layout& reference, text_layout_request request)
    {
        const auto* const data { text_layout_access::get(reference) };
        if (data == nullptr || data->drawings.empty() || data->drawings.front() == nullptr)
            return {};
        return data->drawings.front()->relayout(std::move(request));
    }

    text_layout make_text_layout(text_layout_request request, const text_measurer& measurer)
    {
        return measured_layout(std::move(request), measurer, true);
    }

    std::vector<text_layout_line> measure_text_lines(text_layout_request request, const text_measurer& measurer)
    {
        const auto layout { measured_layout(std::move(request), measurer, false) };
        return { layout.lines().begin(), layout.lines().end() };
    }
}

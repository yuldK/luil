#include "luil/ui/text_area_element.h"
#include "luil/text/grapheme.h"
#include "luil/text/line_break.h"
#include "luil/text/text_edit.h"
#include "ui/font_synthesis.h"
#include "ui/line_fold.h"
#include "ui/text_layout_internal.h"
#include "ui/text_link_element.h"
#include "ui/text_span_color.h"

#include "luil/ui/draw_primitives.h"
#include "luil/ui/font_scale.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRRect.h"
#include "include/core/SkRect.h"
#include "include/core/SkTypeface.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace luil {
    namespace {
        using text_line = text_area_element::line;
        using width_of = std::function<float(std::u8string_view)>;

        ui_color span_background(const text_background_role role, const ui_color_palette& palette) noexcept
        {
            switch (role)
            {
            case text_background_role::added: return palette.document_added_background;
            case text_background_role::removed: return palette.document_removed_background;
            case text_background_role::changed: return palette.document_changed_background;
            default: return 0;
            }
        }

        // 조합 중의 표시 문서와 확정 글 사이의 offset 대응이다. 앱의 구간(`spans`·`highlights`)은 확정 글 기준인데
        // 칸은 조합 글이 섞인 표시 문서를 그린다.
        //  - 조합 글은 `at`(`composing_begin`)에 끼어들고, 그 뒤의 글은 표시 문서에서 두 글의 길이 차만큼 밀린다.
        //  - 구간의 처음은 끼어든 자리에서도 밀리고, 끝은 그 자리를 넘을 때만 밀린다. 조합 자리에서 끝나는 구간이
        //    조합 글을 덮지 않고, 조합 자리를 품은 구간은 조합 글까지 늘어난다.
        //  - 조합하지 않으면 그대로이고 글 끝으로만 자른다.
        struct composition_shift
        {
            std::size_t at { 0 };
            std::size_t committed_size { 0 };
            std::size_t displayed_size { 0 };

            [[nodiscard]] std::size_t to_displayed(const std::size_t offset, const bool range_end) const noexcept
            {
                if (offset < at || (range_end && offset == at))
                    return std::min(offset, displayed_size);
                const std::size_t tail { offset - at };
                const std::size_t moved { displayed_size >= committed_size ? tail + (displayed_size - committed_size) : tail - std::min(tail, committed_size - displayed_size) };
                return std::min(at + moved, displayed_size);
            }

            [[nodiscard]] std::size_t to_committed(const std::size_t offset) const noexcept
            {
                if (offset <= at)
                    return std::min(offset, committed_size);
                const std::size_t tail { offset - at };
                const std::size_t moved { displayed_size >= committed_size ? tail - std::min(tail, displayed_size - committed_size) : tail + (committed_size - displayed_size) };
                return std::min(at + moved, committed_size);
            }
        };

        [[nodiscard]] composition_shift shift_of(const text_input_view& value) noexcept
        {
            const std::size_t displayed { value.displayed_text().size() };
            if (value.composing == false)
                return { 0, value.text.size(), displayed };
            return { std::min({ value.composing_begin, value.text.size(), displayed }), value.text.size(), displayed };
        }

        [[nodiscard]] std::size_t codepoint_floor(const std::u8string_view text, std::size_t offset) noexcept
        {
            offset = std::min(offset, text.size());
            while (offset > 0 && offset < text.size() && (static_cast<unsigned int>(text[offset]) & 0xC0u) == 0x80u)
                --offset;
            return offset;
        }

        // 앱의 구간을 표시 문서 기준으로 옮겨, 표시 문서의 [begin, end)에 걸친 것만 모은다.
        //  - 확정 글에서는 한 바이트 넓게 묻는다. 조합 글 안에 든 줄은 확정 글에서 빈 범위가 되어 조합 자리를 품은
        //    구간을 놓친다. 넓힌 끝에서 시작한 구간은 옮긴 뒤 아래 판정에서 걸러진다.
        //  - 옮긴 끝을 코드포인트 처음으로 당긴다. 구간이 UTF-8 한가운데를 가리키면 글자 조각을 자르는 그리기가
        //    깨진 UTF-8을 Skia에 넘긴다.
        template<typename range, typename query_function>
        [[nodiscard]] std::vector<range> displayed_ranges(const std::u8string_view text, const composition_shift& shift, const std::size_t begin, const std::size_t end, query_function&& query)
        {
            std::vector<range> result {};
            for (range item : query(shift.to_committed(begin), shift.to_committed(end) + 1))
            {
                item.begin = codepoint_floor(text, shift.to_displayed(item.begin, false));
                item.end = codepoint_floor(text, shift.to_displayed(item.end, true));
                if (item.begin < item.end && item.end > begin && item.begin < end)
                    result.push_back(item);
            }
            return result;
        }

        std::u8string line_number_text(std::size_t number)
        {
            std::u8string result {};
            do
            {
                result.push_back(static_cast<char8_t>(u8'0' + number % 10));
                number /= 10;
            } while (number != 0);
            std::reverse(result.begin(), result.end());
            return result;
        }

        // 줄 넘김과 hit test가 같은 글자소 경계를 쓴다. 경계마다 글을 다시 훑지 않도록 한 번에 모은다.
        [[nodiscard]] std::vector<std::size_t> boundaries_of(const std::u8string_view line)
        {
            return text::grapheme_boundaries(line);
        }

        // 문단 하나(줄 바꿈이 없는 글)를 폭으로 접은 자리다. 문단 처음 기준 offset이고, 문단의 끝은 넣지 않는다.
        //  - 줄마다 폭에 드는 가장 먼 문자 경계를 찾는다. 앞 줄의 글자 수에서 시작해 걸음을 두 배로 늘려 넘치는 자리를
        //    잡고 그 사이를 이분 탐색한다 — 남은 문단 전체를 재지 않으므로 줄 바꿈 없는 긴 문단에서도 한 줄에 그 줄
        //    길이의 몇 배만 잰다. 줄 길이는 대개 비슷해 첫 걸음이 거의 맞는다.
        //  - 자를 자리는 native 배치와 같은 `choose_line_fold`가 고른다. 넘치는 자리가 매달리는 공백이면 이어진 공백을
        //    모두 윗줄에 매달고, 아니면 그 안의 마지막 줄 나눔 후보(UAX #14)에서 접는다. 공백만 남은 꼬리는 접지
        //    않는다 — 빈 화면 줄이 생기지 않는다.
        //  - 후보가 없으면(칸보다 긴 낱말) 글자소 사이에서 접는다. 한 글자소도 안 들면 한 글자소는 둔다.
        //  - 후보는 문단이 칸 폭을 넘을 때만 한 번 구한다.
        [[nodiscard]] std::vector<std::size_t> wrap_paragraph(const std::u8string_view paragraph, const float width, const width_of& measure, const text::line_break_policy policy)
        {
            std::vector<std::size_t> cuts {};
            if (width <= 0.0f || paragraph.empty())
                return cuts;
            const std::vector<std::size_t> boundaries { boundaries_of(paragraph) };
            std::vector<text::line_break_opportunity> opportunities {};
            const std::size_t last { boundaries.size() - 1 };
            std::size_t first { 0 };
            std::size_t span { 1 };
            while (first < last)
            {
                const std::size_t start { boundaries[first] };
                const auto fits = [&](const std::size_t index) { return measure(paragraph.substr(start, boundaries[index] - start)) <= width; };
                std::size_t good { first };
                std::size_t bad { last };
                for (std::size_t step = span;; step *= 2)
                {
                    const std::size_t probe { std::min(first + step, last) };
                    if (fits(probe) == false)
                    {
                        bad = probe;
                        break;
                    }
                    good = probe;
                    if (probe == last)
                        return cuts;
                }
                while (bad - good > 1)
                {
                    const std::size_t middle { good + (bad - good) / 2 };
                    if (fits(middle))
                        good = middle;
                    else
                        bad = middle;
                }
                span = std::max<std::size_t>(good - first, 1);
                const std::size_t fit { boundaries[std::max(good, first + 1)] };
                if (opportunities.empty())
                    opportunities = text::line_break_opportunities(paragraph, policy);
                const std::size_t cut { choose_line_fold(paragraph, boundaries, opportunities, start, fit).cut };
                if (cut >= paragraph.size())
                    return cuts;
                cuts.push_back(cut);
                first = static_cast<std::size_t>(std::lower_bound(boundaries.begin(), boundaries.end(), cut) - boundaries.begin());
            }
            return cuts;
        }

        // 문단마다 측정기가 답한 자리에서 화면 줄을 접는다.
        template<typename cuts_function>
        [[nodiscard]] std::vector<text_line> split_screen_lines(const std::u8string_view text, cuts_function&& cuts_of)
        {
            std::vector<text_line> lines {};
            std::size_t begin { 0 };
            while (true)
            {
                const std::size_t newline { text.find_first_of(u8"\r\n", begin) };
                const std::size_t end { newline != std::u8string_view::npos ? newline : text.size() };
                std::size_t start { begin };
                for (const std::size_t cut : cuts_of(text.substr(begin, end - begin)))
                {
                    lines.push_back({ start, begin + cut, true });
                    start = begin + cut;
                }
                lines.push_back({ start, end, false });
                if (newline == std::u8string_view::npos)
                    return lines;
                begin = after_line_break(text, newline);
            }
        }

        [[nodiscard]] std::vector<text_line> wrap_lines(const std::u8string_view text, const float width, const width_of& measure, const text::line_break_policy policy)
        {
            return split_screen_lines(text, [width, &measure, policy](const std::u8string_view paragraph) { return wrap_paragraph(paragraph, width, measure, policy); });
        }

        // offset이 선 화면 줄이다. 줄 바꿈 바로 뒤와 넘겨 접은 자리는 다음 줄의 처음이다.
        // CRLF 두 바이트 사이는 윗줄 끝이다. 시작 위치를 찾으면 원문을 고치지 않고 그 자리를 보존한다.
        [[nodiscard]] std::size_t line_of(const std::vector<text_line>& lines, const std::size_t offset) noexcept
        {
            const auto before = [](const std::size_t at, const text_line& row) { return at < row.begin; };
            const auto next { std::upper_bound(lines.begin(), lines.end(), offset, before) };
            return next == lines.begin() ? 0u : static_cast<std::size_t>(std::prev(next) - lines.begin());
        }
        // caret이 서는 화면 줄이다. 앞 글자 쪽에 붙은 caret(affinity)이 넘겨 접은 자리에 있으면 윗줄이다.
        [[nodiscard]] std::size_t caret_line_of(const std::vector<text_line>& lines, const std::size_t offset, const bool upstream) noexcept
        {
            const std::size_t index { line_of(lines, offset) };
            if (upstream && index > 0 && lines[index - 1].wrapped && lines[index - 1].end == offset)
                return index - 1;
            return index;
        }

        // 줄 안에서 `target`(그 줄의 왼쪽 끝 기준 픽셀)에 가장 가까운 문자 경계다 (줄 안의 offset).
        //  - 한 줄 칸(`text_input_element::offset_at`)과 같은 규칙이다: 경계를 모아 폭으로 이분 탐색하고,
        //    가운데에서 가까운 쪽을 고른다.
        [[nodiscard]] std::size_t nearest_boundary(const std::u8string_view line, const float target, const width_of& measure)
        {
            if (target <= 0.0f || line.empty())
                return 0;
            const std::vector<std::size_t> boundaries { boundaries_of(line) };
            const auto wider = [&line, &measure](const float position, const std::size_t offset) { return position < measure(line.substr(0, offset)); };
            const auto after { std::upper_bound(boundaries.begin(), boundaries.end(), target, wider) };
            if (after == boundaries.end())
                return line.size();
            if (after == boundaries.begin())
                return *after;
            const std::size_t before { *(after - 1) };
            const float after_width { measure(line.substr(0, *after)) };
            return target - measure(line.substr(0, before)) < after_width - target ? before : *after;
        }

        // 한 화면 줄에서 구간이 차지하는 가로 조각이다 (그 줄의 왼쪽 끝 기준 픽셀).
        //  - 오른쪽에서 왼쪽으로만 쓰는 줄은 원문 순서의 두 caret이라 `left`가 `right`보다 오른쪽이다. Skia는 뒤집힌 사각형을 바로 세워 그린다.
        struct row_piece
        {
            float left { 0.0f };
            float right { 0.0f };
        };

        // 두 방향이 섞인 줄이다. 원문 순서의 caret이 화면에서 한쪽으로 나아가지 않아, 구간의 두 caret 사이가 구간의 자리가 아니다.
        [[nodiscard]] bool mixes_directions(const text_layout& layout) noexcept
        {
            if (layout.valid() == false || layout.lines().front().increasing)
                return false;
            const auto stops { layout.caret_stops() };
            return std::is_sorted(stops.begin(), stops.end(), [](const auto& a, const auto& b) { return a.x > b.x; }) == false;
        }

        // 화면 줄의 구간 [from, to)이 선 조각이다 (줄 안의 offset). 바탕, 글자색의 자름, 밑줄, 링크의 누름 자리가 함께 쓴다.
        //  - `mixed`는 그 줄의 `mixes_directions`다. 줄 전체를 훑는 판정이라 구간마다 묻지 않고 줄마다 한 번 구해 넘긴다.
        //  - 방향이 섞인 줄에서 원문의 한 구간은 화면에서 여러 조각으로 갈라진다. 선택 바탕과 같은 `selection_rects`가 나눈다.
        //  - 그 밖의 줄은 두 caret 사이의 조각 하나다. 빈 구간도 폭이 0인 조각을 내어 줄 바꿈 칸이 붙을 자리를 준다.
        template<typename position_function>
        [[nodiscard]] std::vector<row_piece> row_pieces(const text_layout& layout, const bool mixed, const std::size_t from, const std::size_t to, const position_function& position)
        {
            if (mixed == false)
                return { { position(from), position(to) } };
            std::vector<row_piece> pieces {};
            if (from < to)
            {
                for (const auto& part : layout.selection_rects(from, to))
                    pieces.push_back({ part.x, part.x + part.width });
            }
            return pieces;
        }

        // 줄을 그리는 몸통이다. 그리는 것은 칸이 하고, 이것은 흘린 만큼 밀린 자리만 갖는다 —
        // 흘리는 창(`scroll_area_element`)이 내용을 그 자리에 배치하고 자른다.
        class text_area_body final : public ui_element
        {
        public:
            using ui_element::ui_element;

            void arrange(const arrange_context& context) override
            {
                set_bounds(context.slot);
            }

            void draw(draw_context&, const interaction_snapshot&) const override
            {
            }
        };

        // 이번 배치에서 쓰지 않은 갈래를 버리고, 갈래가 모두 빠진 글도 버린다.
        template<typename entry_map>
        void prune_unused(entry_map& entries, const std::uint64_t generation)
        {
            for (auto item { entries.begin() }; item != entries.end();)
            {
                std::erase_if(item->second, [generation](const auto& variant) { return variant.used != generation; });
                item = item->second.empty() ? entries.erase(item) : std::next(item);
            }
        }
    }

    text_area_element::text_area_element(const ui_element_id id, text_input_view value, text_area_config config)
        : ui_element { id }
        , value_ { std::move(value) }
        , config_ { std::move(config) }
        , resolved_line_break_ { config_.line_break.value_or(default_ui_style().text.wrap_policy) }
    {
        // 누름·끌기·더블 클릭은 interaction controller가 직접 다룬다 (`text_input_element`와 같다).
        // 여기서는 클릭을 흡수해 hit test의 대상이 되게만 한다.
        set_action(ui_trigger::left_click, [](const ui_action_context&) -> std::vector<input_action> { return {}; });

        // 내용 높이는 접은 줄 수의 함수라 `arrange`가 정한다.
        scroll_area_config area {};
        area.owner = u8"text-area:" + id.owner;
        area.scroll_offset = config_.scroll_offset;
        area.scroll = config_.scroll;
        area.scroll_to = config_.scroll_to;
        // 칸이 세로 키를 가진다 — 막대가 Tab의 자리를 하나 더 갖지 않는다 (목록과 같은 판정).
        area.bar_tab_stop = false;
        auto scroll_area { std::make_unique<scroll_area_element>(std::move(area)) };
        auto body { std::make_unique<text_area_body>(ui_element_id { ui_element_kind::none }) };
        body_ = body.get();
        scroll_area->set_content(std::move(body));
        area_ = scroll_area.get();
        add_child(std::move(scroll_area));
        if (config_.wrap == false && config_.scroll_horizontal != nullptr)
        {
            scrollbar_config bar {};
            bar.axis = scrollbar_axis::horizontal;
            bar.scroll = config_.scroll_horizontal;
            bar.scroll_to = config_.scroll_horizontal_to;
            auto element { std::make_unique<scrollbar_element>(ui_element_id { ui_element_kind::scroll_area_bar, u8"text-area-x:" + id.owner }, std::move(bar)) };
            element->set_tab_stop(false);
            horizontal_bar_ = element.get();
            add_child(std::move(element));
        }
        // 링크는 막대 뒤에 더해 hit가 먼저 닿는다. 조각은 창 안으로 잘리므로 막대를 가리지 않는다.
        if (config_.links != nullptr)
            make_text_link_elements(
                id, value_.text, *config_.links, config_.read_only == false, config_.activate_link, config_.link_hint, [this](const std::size_t index, std::unique_ptr<text_link_element> element) {
                    link_elements_.emplace_back(index, element.get());
                    add_child(std::move(element));
                });
    }

    float text_area_element::scale() const noexcept
    {
        return scale_;
    }

    float text_area_element::font_size() const noexcept
    {
        return scaled_font_size(config_.font_size > 0.0f ? config_.font_size : text_area_font_size, scale_);
    }

    float text_area_element::line_height_logical() const noexcept
    {
        return text_area_line_height * (config_.font_size > 0.0f ? config_.font_size / text_area_font_size : 1.0f);
    }

    const text_measurer& text_area_element::measure_with(const text_measurer& fallback) const
    {
        return config_.face == text_face::code ? code_measurer_ : fallback;
    }

    float text_area_element::content_width() const noexcept
    {
        return content_width_;
    }

    float text_area_element::scroll_delta_to_reveal(const rect_f& target) const
    {
        // 글은 여백 안쪽에서 시작한다 (`text_left`). 여백을 빼지 않으면 Home이 여백만큼 흘린 자리에 멈춘다.
        //  - caret은 폭이 있다. 폭 0으로 들이면 End의 caret이 자르는 끝 바로 밖에 그려진다.
        //  - 오른쪽은 여백 안에 caret 폭만큼 더 들인다. 끝까지 흘린 자리(내용 폭은 좌우 여백을 품는다)에서 글 끝의
        //    caret이 정확히 맞아, 더 흘릴 수 없는 delta를 내지 않는다.
        const rect_f viewport { area_->viewport() };
        const float inset { (gutter_width_ + text_area_padding_x) * scale_ };
        const float caret { 1.0f * scale_ };
        const float extent { std::max(0.0f, viewport.width - inset - text_area_padding_x * scale_ + caret) };
        return luil::scroll_delta_to_reveal(target.x, std::max(target.width, caret), viewport.x + inset, extent) / scale_;
    }

    std::optional<rect_f> text_area_element::line_rect(const std::size_t logical_line) const
    {
        const auto first { std::lower_bound(logical_lines_.begin(), logical_lines_.end(), logical_line) };
        if (first == logical_lines_.end() || *first != logical_line)
            return std::nullopt;
        const auto last { std::upper_bound(first, logical_lines_.end(), logical_line) };
        const float height { line_height_logical() * scale_ };
        return rect_f { text_left(), text_top() + static_cast<float>(first - logical_lines_.begin()) * height,
            std::max(0.0f, area_->viewport().width - gutter_width_ * scale_), static_cast<float>(last - first) * height
        };
    }

    std::optional<std::size_t> text_area_element::offset_at(const zoom_point point) const
    {
        return layout_measurer_ ? offset_at_point(point.x, point.y, layout_measurer_) : std::nullopt;
    }

    std::vector<input_action> text_area_element::scroll_to_offset(const std::size_t offset) const
    {
        std::vector<input_action> actions {};
        if (layout_measurer_ == nullptr)
            return actions;
        const auto caret { text::text_edit_clamp_offset(value_.text, offset) };
        const auto bounds { text_span_bounds({ value_.text, caret, caret, caret }, layout_measurer_) };
        if (bounds.has_value() == false)
            return actions;
        if (config_.scroll != nullptr)
        {
            const float delta { area_->scroll_delta_to_reveal(*bounds) };
            if (delta != 0.0f)
                actions.push_back(config_.scroll(delta));
        }
        if (config_.wrap == false && config_.scroll_horizontal != nullptr)
        {
            const float delta { scroll_delta_to_reveal(*bounds) };
            if (delta != 0.0f)
                actions.push_back(config_.scroll_horizontal(delta));
        }
        return actions;
    }

    std::u8string_view text_area_element::displayed_text() const noexcept
    {
        return value_.displayed_text();
    }

    std::size_t text_area_element::displayed_caret() const noexcept
    {
        const std::u8string_view text { displayed_text() };
        const std::size_t caret { value_.composing ? value_.composition_caret : value_.caret };
        return caret < text.size() ? caret : text.size();
    }

    std::size_t text_area_wrap_cache::size() const
    {
        const std::scoped_lock lock { mutex_ };
        std::size_t count { 0 };
        for (const auto& item : entries_)
            count += item.second.size();
        return count;
    }

    std::size_t text_area_wrap_cache::key_hash::operator()(const std::u8string_view key) const noexcept
    {
        return std::hash<std::u8string_view> {}(key);
    }

    const std::vector<text_area_element::line>& text_area_element::lines_for(const std::u8string_view text, const width_of& measure, std::vector<line>& storage) const
    {
        if (text == displayed_text())
            return lines_;
        if (native_layout_)
        {
            // 표시 문서가 아닌 글(조합 중의 확정 글)이라 구간을 옮기지 않는다.
            const auto layout { remake_text_layout(font_layout_, layout_request(text, 0, config_.wrap, false)) };
            for (const auto& row : layout.lines())
                storage.push_back({ row.begin, row.end, row.wrapped });
            return storage;
        }
        storage = wrap_lines(text, wrap_width_, measure, resolved_line_break_);
        return storage;
    }

    std::vector<text_layout_style> text_area_element::metric_styles(const std::size_t begin, const std::size_t end, const bool displayed) const
    {
        std::vector<text_layout_style> styles {};
        if (config_.spans == nullptr)
            return styles;
        // 표시 문서의 offset이면 확정 글 기준의 구간을 조합 글만큼 옮겨 읽는다 (`displayed_ranges`).
        const auto query = [this](const std::size_t from, const std::size_t to) { return text_spans_in_range(*config_.spans, from, to); };
        std::vector<text_span> shown {};
        if (displayed)
            shown = displayed_ranges<text_span>(displayed_text(), shift_of(value_), begin, end, query);
        // 밑줄은 폭을 바꾸지 않아 싣지 않는다. 코드는 code face라 advance가 달라 싣는다.
        for (const auto& span : displayed ? std::span<const text_span> { shown } : query(begin, end))
            if (span.bold || span.italic || span.code)
            {
                const auto from { std::max(span.begin, begin) - begin };
                const auto to { std::min(span.end, end) - begin };
                if (from >= to)
                    continue;
                // 이웃 항목은 굵기·기울임·코드가 모두 같을 때만 합친다. 하나라도 다르면 face가 달라 따로 배치한다.
                if (styles.empty() == false
                    && styles.back().end == from
                    && styles.back().bold == span.bold
                    && styles.back().italic == span.italic
                    && styles.back().code == span.code)
                    styles.back().end = to;
                else
                    styles.push_back({ from, to, span.bold, span.italic, span.code });
            }
        return styles;
    }

    text_layout_request text_area_element::layout_request(const std::u8string_view text, const std::size_t begin, const bool wrap, const bool displayed) const
    {
        text_layout_request request {};
        request.text = text;
        request.font_size = font_size();
        request.face = config_.face == text_face::code ? text_layout_face::code : text_layout_face::ui;
        request.width = wrap ? wrap_width_ : 0.0f;
        request.wrap = wrap;
        request.line_height = line_height_logical() * scale_;
        request.styles = metric_styles(begin, begin + text.size(), displayed);
        request.line_break = resolved_line_break_;
        return request;
    }

    text_layout text_area_element::row_layout(const std::u8string_view text, const line& row) const
    {
        if (native_layout_ == false)
            return {};
        const auto displayed { displayed_text() };
        const bool shown { (text.data() == displayed.data() && text.size() == displayed.size()) || text == displayed };
        if (shown)
        {
            const auto found { std::lower_bound(row_layouts_.begin(), row_layouts_.end(), row.begin,
                [](const auto& item, const auto at) { return item.first < at; })
            };
            if (found != row_layouts_.end() && found->first == row.begin)
                return found->second;
        }
        return remake_text_layout(font_layout_, layout_request(text.substr(row.begin, row.end - row.begin), row.begin, false, shown));
    }

    std::vector<text_area_element::line> text_area_element::wrap_displayed(const width_of& measure)
    {
        const std::u8string_view text { displayed_text() };
        const auto entry_for = [&](const std::u8string_view paragraph) {
            text_area_wrap_cache::entry entry {};
            if (native_layout_)
            {
                const auto begin { static_cast<std::size_t>(paragraph.data() - text.data()) };
                auto request { layout_request(paragraph, begin, config_.wrap, true) };
                entry.styles = request.styles;
                const auto layout { remake_text_layout(font_layout_, std::move(request)) };
                for (const auto& row : layout.lines())
                    if (row.wrapped)
                        entry.cuts.push_back(row.end);
                entry.width = layout.size().width / scale_;
            }
            else
            {
                entry.cuts = wrap_paragraph(paragraph, wrap_width_, measure, resolved_line_break_);
                entry.width = config_.wrap ? 0.0f : measure(paragraph) / scale_;
            }
            return entry;
        };
        if (config_.wrap_cache == nullptr)
        {
            return split_screen_lines(text, [&](const std::u8string_view paragraph) {
                auto entry { entry_for(paragraph) };
                content_width_ = std::max(content_width_, entry.width);
                return entry.cuts;
            });
        }
        text_area_wrap_cache& cache { *config_.wrap_cache };
        const std::scoped_lock lock { cache.mutex_ };
        const float sample { measure(u8"Wg 0가") };
        const auto face { config_.face == text_face::code ? text_layout_face::code : text_layout_face::ui };
        const auto revision { native_layout_ ? text_layout_revision() : 0 };
        if (cache.width_ != wrap_width_ || cache.font_size_ != font_size() || cache.scale_ != scale_ || cache.sample_width_ != sample
            || cache.wrap_ != config_.wrap || cache.line_break_ != resolved_line_break_ || cache.native_ != native_layout_ || cache.face_ != face
            || cache.font_revision_ != revision)
        {
            cache.entries_.clear();
            cache.rows_.clear();
            cache.width_ = wrap_width_;
            cache.wrap_ = config_.wrap;
            cache.line_break_ = resolved_line_break_;
            cache.font_size_ = font_size();
            cache.scale_ = scale_;
            cache.sample_width_ = sample;
            cache.native_ = native_layout_;
            cache.face_ = face;
            cache.font_revision_ = revision;
        }
        const std::uint64_t generation { ++cache.generation_ };
        // 돌려준 접은 자리는 `split_screen_lines`가 그 문단을 다 나눌 때까지만 쓴다. 다음 문단이 같은 글의 다른 굵기를
        // 더해 vector가 옮겨 가도 그때는 이미 다 썼다.
        const auto cached_cuts = [&](const std::u8string_view paragraph) -> const std::vector<std::size_t>& {
            // 측정기 길은 굵기를 재지 않으므로 구간을 비워 같은 글을 하나로 쥔다.
            const auto begin { static_cast<std::size_t>(paragraph.data() - text.data()) };
            const auto styles { native_layout_ ? metric_styles(begin, begin + paragraph.size(), true) : std::vector<text_layout_style> {} };
            auto found { cache.entries_.find(paragraph) };
            if (found == cache.entries_.end())
                found = cache.entries_.emplace(std::u8string { paragraph }, std::vector<text_area_wrap_cache::entry> {}).first;
            auto& variants { found->second };
            auto variant { std::find_if(variants.begin(), variants.end(), [&styles](const auto& item) { return item.styles == styles; }) };
            if (variant == variants.end())
            {
                variants.push_back(entry_for(paragraph));
                variant = std::prev(variants.end());
            }
            content_width_ = std::max(content_width_, variant->width);
            variant->used = generation;
            return variant->cuts;
        };
        std::vector<line> lines { split_screen_lines(text, cached_cuts) };
        prune_unused(cache.entries_, generation);
        return lines;
    }

    float text_area_element::text_left() const noexcept
    {
        return area_->viewport().x + (text_area_padding_x + gutter_width_ - horizontal_offset_) * scale_;
    }

    float text_area_element::text_top() const noexcept
    {
        return body_->bounds().y + text_area_padding_y * scale_;
    }

    void text_area_element::arrange(const arrange_context& context)
    {
        set_bounds(context.slot);
        scale_ = context.scale > 0.0f ? context.scale : 1.0f;
        // 정책은 배치에서 한 번 푼다. 아래의 글꼴 배치(`layout_request`)부터 이 값을 읽는다.
        resolved_line_break_ = context.measure().line_break_for(config_.line_break);

        // 줄은 여기서 접는다 — 접은 줄 수가 내용 높이고, 내용 높이가 흘리는 범위와 막대다.
        //  - 흘리는 칸은 막대 자리를 늘 뺀 폭으로 접는다. 막대는 넘칠 때만 서는데, 그 자리를 그때만 빼면 줄 하나가
        //    넘치는 순간 글 전체가 좁은 폭으로 다시 접히고, 지우면 다시 넓게 펴진다.
        row_layouts_.clear();
        native_layout_ = false;
        font_layout_ = {};
        if (ui_text_shaping_enabled() && context.measurer == nullptr)
        {
            font_layout_ = make_text_layout(layout_request({}, 0, false, true));
            native_layout_ = font_layout_.backend() != text_layout_backend::unavailable;
        }
        code_measurer_ = context.measurer != nullptr ? *context.measurer : default_code_text_measurer();
        const text_measurer& measurer { measure_with(context.measure_text()) };
        const float size { font_size() };
        const auto measure { [this, &measurer, size](const std::u8string_view value) { return measure_with(measurer)(value, size); } };
        layout_measurer_ = measurer;
        gutter_widths_.clear();
        gutter_width_ = 0.0f;
        std::size_t logical_count { 0 };
        if (config_.gutters.empty() == false)
        {
            logical_count = 1;
            const auto text { displayed_text() };
            for (auto newline { text.find_first_of(u8"\r\n") }; newline != std::u8string_view::npos;
                newline = text.find_first_of(u8"\r\n", after_line_break(text, newline)))
                ++logical_count;
        }
        for (const auto& column : config_.gutters)
        {
            const float width { column.width > 0.0f ? column.width : (measure(line_number_text(logical_count)) / scale_ + 12.0f) };
            gutter_widths_.push_back(width);
            gutter_width_ += width;
        }
        const float bar { config_.scroll != nullptr ? std::min(scroll_area_bar_width * scale_, context.slot.width) : 0.0f };
        wrap_width_ = config_.wrap ? context.slot.width - bar - (2.0f * text_area_padding_x + gutter_width_) * scale_ : 0.0f;
        content_width_ = 0.0f;
        lines_ = wrap_displayed(measure);
        logical_lines_.clear();
        std::size_t logical { 0 };
        for (const auto& row : lines_)
        {
            logical_lines_.push_back(logical);
            if (row.wrapped == false)
                ++logical;
        }
        content_width_ += 2.0f * text_area_padding_x;
        area_->set_content_height(static_cast<float>(lines_.size()) * line_height_logical() + 2.0f * text_area_padding_y);
        const float horizontal_height { horizontal_bar_ != nullptr ? std::min(scrollbar_visual_width * scale_ + 8.0f * scale_, context.slot.height) : 0.0f };
        rect_f area_slot { context.slot };
        area_slot.height -= horizontal_height;
        // 막대는 칸 안의 부품이라 앱이 손댈 수 없다. 칸이 읽히는 이름을 물려준다 (`list_element`와 같은 줄).
        area_->set_access_name(field_name());
        // 흘리는 창과 막대는 칸의 부품이라 칸이 꺼지면 함께 꺼진다.
        area_->set_parent_enabled(enabled());
        area_->arrange(context.for_child(area_slot));
        const float viewport_width { std::max(0.0f, area_->viewport().width / scale_ - gutter_width_) };
        horizontal_offset_ = config_.wrap ? 0.0f : clamp_scroll(content_width_, viewport_width, config_.scroll_x);
        if (horizontal_bar_ != nullptr)
        {
            horizontal_bar_->set_access_name(field_name());
            horizontal_bar_->set_parent_enabled(enabled());
            horizontal_bar_->set_metrics(content_width_, viewport_width, horizontal_offset_);
            horizontal_bar_->arrange(context.for_child({ area_slot.x, area_slot.y + area_slot.height, area_->viewport().width, horizontal_height }));
        }
        if (config_.wrap == false && config_.scroll_horizontal != nullptr && content_width_ > viewport_width)
            set_scroll_source(scroll_source { config_.scroll_horizontal, scale_, scroll_axis::horizontal, horizontal_offset_ <= 0.0f, horizontal_offset_ >= content_width_ - viewport_width });
        else
            set_scroll_source(std::nullopt);
        if (native_layout_)
        {
            const float height { line_height_logical() * scale_ };
            const float first { std::floor((area_->viewport().y - text_top()) / height) };
            const float last { std::ceil((area_->viewport().y + area_->viewport().height - text_top()) / height) };
            const auto from { std::min(lines_.size(), first > 0.0f ? static_cast<std::size_t>(first) : 0u) };
            const auto to { std::min(lines_.size(), last > 0.0f ? static_cast<std::size_t>(last) + 1 : 0u) };
            const auto text { displayed_text() };
            if (config_.wrap_cache == nullptr)
            {
                for (std::size_t index { from }; index < to; ++index)
                {
                    const auto row { lines_[index] };
                    row_layouts_.emplace_back(row.begin, remake_text_layout(font_layout_, layout_request(text.substr(row.begin, row.end - row.begin), row.begin, false, true)));
                }
                place_links();
                return;
            }
            // 보이는 줄의 배치를 frame 사이에 쥔다. 흘리거나 caret만 옮긴 frame에서 다시 shape하지 않는다.
            //  - 전역 배치 cache는 한 항목의 크기에 상한이 있어, 접지 않은 칸의 긴 줄(줄 바꿈 없는 minified 파일)은
            //    거기 남지 못한다.
            //  - 줄 높이·글꼴·배율은 `wrap_displayed`가 맞춰 두었다. 다르면 거기서 통째로 비웠다.
            text_area_wrap_cache& cache { *config_.wrap_cache };
            const std::scoped_lock lock { cache.mutex_ };
            const std::uint64_t generation { cache.generation_ };
            for (std::size_t index { from }; index < to; ++index)
            {
                const auto row { lines_[index] };
                const auto content { text.substr(row.begin, row.end - row.begin) };
                const auto styles { metric_styles(row.begin, row.end, true) };
                auto found { cache.rows_.find(content) };
                if (found == cache.rows_.end())
                    found = cache.rows_.emplace(std::u8string { content }, std::vector<text_area_wrap_cache::row_entry> {}).first;
                auto& variants { found->second };
                auto variant { std::find_if(variants.begin(), variants.end(), [&styles](const auto& item) { return item.styles == styles; }) };
                if (variant == variants.end())
                {
                    variants.push_back({ styles, remake_text_layout(font_layout_, layout_request(content, row.begin, false, true)) });
                    variant = std::prev(variants.end());
                }
                variant->used = generation;
                row_layouts_.emplace_back(row.begin, variant->layout);
            }
            prune_unused(cache.rows_, generation);
        }
        place_links();
    }

    const text_link_element* text_area_element::link_element(const std::size_t index) const noexcept
    {
        const auto found { std::lower_bound(link_elements_.begin(), link_elements_.end(), index, [](const auto& item, const std::size_t at) { return item.first < at; }) };
        return found != link_elements_.end() && found->first == index ? found->second : nullptr;
    }

    void text_area_element::place_links()
    {
        if (link_elements_.empty())
            return;
        // 그리기와 같은 창·같은 줄 자리로 놓는다. 조각이 글자와 어긋나면 누른 링크와 밑줄 친 링크가 다르다.
        const rect_f viewport { area_->viewport() };
        const rect_f clip { viewport.x + gutter_width_ * scale_, viewport.y, std::max(0.0f, viewport.width - gutter_width_ * scale_), viewport.height };
        const float line_height { line_height_logical() * scale_ };
        const float top { text_top() };
        const float left { text_left() };
        const float first_row { std::floor((viewport.y - top) / line_height) };
        const std::size_t first { first_row > 0.0f ? static_cast<std::size_t>(first_row) : 0u };
        const float last_row { std::ceil((viewport.y + viewport.height - top) / line_height) };
        const std::size_t last { std::min(lines_.size(), last_row > 0.0f ? static_cast<std::size_t>(last_row) + 1u : 0u) };
        const std::u8string_view text { displayed_text() };
        const composition_shift shift { shift_of(value_) };
        const float size { font_size() };
        const auto measure = [this, size](const std::u8string_view value) { return measure_with(layout_measurer_)(value, size); };
        std::vector<std::vector<rect_f>> fragments(config_.links->size());
        for (std::size_t index { first }; index < last; ++index)
        {
            const line row { lines_[index] };
            if (row.begin == row.end)
                continue;
            const std::u8string_view content { text.substr(row.begin, row.end - row.begin) };
            const auto layout { row_layout(text, row) };
            const auto position = [&](const std::size_t at) { return layout.valid() ? layout.caret_rect(at).x : measure(content.substr(0, at)); };
            const bool mixed { mixes_directions(layout) };
            const float row_top { top + static_cast<float>(index) * line_height };
            for (const text_link& link : text_links_in_range(*config_.links, shift.to_committed(row.begin), shift.to_committed(row.end) + 1))
            {
                const std::size_t from { std::max(codepoint_floor(text, shift.to_displayed(link.begin, false)), row.begin) };
                const std::size_t to { std::min(codepoint_floor(text, shift.to_displayed(link.end, true)), row.end) };
                if (from >= to)
                    continue;
                for (const auto& piece : row_pieces(layout, mixed, from - row.begin, to - row.begin, position))
                {
                    // 폭이 음수인 조각은 눌리지 않는다. 그리기와 달리 여기서 바로 세운다.
                    const auto [near_x, far_x] { std::minmax({ left + piece.left, left + piece.right }) };
                    fragments[static_cast<std::size_t>(&link - config_.links->data())].push_back({ near_x, row_top, far_x - near_x, line_height });
                }
            }
        }
        for (const auto& [index, element] : link_elements_)
        {
            element->set_enabled(enabled());
            element->place(std::move(fragments[index]), clip);
        }
    }

    std::optional<text_input_snapshot> text_area_element::text_input() const
    {
        text_input_snapshot snapshot {
            value_.text,
            value_.caret,
            value_.anchor,
            value_.composing,
            value_.composition_text,
            value_.composition_caret,
            value_.applied_sequence,
        };
        snapshot.multiline = true;
        snapshot.edit_revision = value_.edit_revision;
        snapshot.read_only = config_.read_only;
        snapshot.caret_upstream = value_.caret_upstream;
        snapshot.spans = config_.spans.get();
        snapshot.clipboard_keys_to_parent = config_.clipboard_keys_to_parent;
        // caret이 링크 안이거나 바로 뒤면 그 링크다 — 링크 끝 글자를 누르면 caret이 링크 뒤에 선다.
        if (config_.links != nullptr && value_.composing == false)
        {
            const std::size_t begin { std::min(value_.caret, value_.anchor) };
            const std::size_t end { std::max(value_.caret, value_.anchor) };
            const text_link* link { text_link_at(*config_.links, begin) };
            if (link == nullptr && begin == end && begin > 0)
                link = text_link_at(*config_.links, begin - 1);
            if (link != nullptr && end <= link->end)
            {
                snapshot.link = link->destination;
                snapshot.activate_link = config_.activate_link != nullptr ? &config_.activate_link : nullptr;
            }
        }
        return snapshot;
    }

    std::optional<text_caret_position> text_area_element::visual_caret_step(const bool right, const bool extend) const
    {
        if (value_.composing || native_layout_ == false || lines_.empty())
            return std::nullopt;
        const auto index { caret_line_of(lines_, value_.caret, value_.caret_upstream) };
        const auto& row { lines_[index] };
        if (extend == false && (value_.anchor < row.begin || value_.anchor > row.end))
            return std::nullopt;
        const auto layout { row_layout(value_.text, row) };
        const auto anchor { extend ? value_.caret : value_.anchor };
        const auto at { layout.visual_step(value_.caret - row.begin, anchor - row.begin, right, extend) };
        if (at.has_value() == false)
            return std::nullopt;
        const auto offset { row.begin + *at };
        if (offset == value_.caret && (extend || value_.anchor == value_.caret))
        {
            // RTL 줄은 왼쪽 끝에서 다음 줄로 넘어간다. 이웃 줄도 그 줄의 시각적 시작·끝에 놓는다.
            const auto reversed = [](const auto stops) { return !stops.empty() && stops.front().x > stops.back().x; };
            const bool forward { right != reversed(layout.caret_stops()) };
            if (forward ? index + 1u < lines_.size() : index > 0u)
            {
                const auto& adjacent { lines_[forward ? index + 1u : index - 1u] };
                const auto other { row_layout(value_.text, adjacent) };
                const auto stops { other.caret_stops() };
                if (stops.empty())
                    return text_caret_position { adjacent.begin };
                const auto before = [](const auto& a, const auto& b) {
                    return std::pair { a.x, a.offset } < std::pair { b.x, b.offset };
                };
                const auto edges { std::minmax_element(stops.begin(), stops.end(), before) };
                const auto edge { forward != reversed(stops) ? edges.first : edges.second };
                const auto next { adjacent.begin + edge->offset };
                return text_caret_position { next, adjacent.wrapped && next == adjacent.end };
            }
        }
        return text_caret_position { offset, row.wrapped && offset == row.end };
    }

    std::optional<rect_f> text_area_element::text_span_bounds(const text_span_query& query, const text_measurer& measurer) const
    {
        if (measurer == nullptr)
            return std::nullopt;
        // 질의한 문서(조합 글 포함)를 그대로 잰다 — 확정 글로 재면 조합이 시작되는 순간 offset이 문서를 넘는다.
        const float size { font_size() };
        const auto measure { [this, &measurer, size](const std::u8string_view value) { return measure_with(measurer)(value, size); } };
        const std::u8string_view text { query.text };
        const std::size_t begin { std::min(query.begin, text.size()) };
        const std::size_t end { std::max(std::min(query.end, text.size()), begin) };
        std::vector<line> storage {};
        const std::vector<line>& lines { lines_for(text, measure, storage) };
        // 발행된 caret 자리를 묻는 질의(빈 구간, 같은 글·같은 caret)에만 affinity를 쓴다 — IME 후보 창과 보조 기술이
        // 그려진 caret과 같은 줄을 가리킨다. 조합 중의 문서는 확정 글과 달라 여기에 걸리지 않는다.
        const bool published_caret { begin == end && begin == query.caret && query.caret == value_.caret && text == std::u8string_view { value_.text } && value_.composing == false };
        const std::size_t index { caret_line_of(lines, begin, published_caret && value_.caret_upstream) };
        const line row { lines[index] };
        const float line_height { line_height_logical() * scale_ };
        const float top { text_top() + static_cast<float>(index) * line_height };
        const std::u8string_view content { text.substr(row.begin, row.end - row.begin) };
        const auto layout { row_layout(text, row) };
        const auto position { [&](const std::size_t at) { return layout.valid() ? layout.caret_rect(at).x : measure(content.substr(0, at)); } };
        const float from { text_left() + position(std::min(begin, row.end) - row.begin) };
        const float to { text_left() + position(std::min(end, row.end) - row.begin) };
        return rect_f { std::min(from, to), top, std::abs(to - from), line_height };
    }

    std::vector<std::size_t> text_area_element::text_line_starts() const
    {
        std::vector<std::size_t> starts {};
        starts.reserve(lines_.size());
        for (const line& row : lines_)
            starts.push_back(row.begin);
        return starts;
    }

    std::optional<std::size_t> text_area_element::offset_at_point(const float x, const float y, const text_measurer& measurer) const
    {
        const std::optional<text_caret_position> position { caret_at_point(x, y, measurer) };
        return position.has_value() ? std::optional<std::size_t> { position->offset } : std::nullopt;
    }

    std::optional<text_caret_position> text_area_element::caret_at_point(const float x, const float y, const text_measurer& measurer) const
    {
        // 조합 중에도 그려진 글(조합 글 포함)에서 찾는다.
        //  - 누름은 host가 조합을 먼저 확정한 뒤에 오고, 확정된 글이 곧 이 글이다.
        //    확정 글로 재면 조합 뒤쪽을 누른 자리가 조합 폭만큼 어긋난다.
        const std::u8string_view text { displayed_text() };
        if (measurer == nullptr)
            return text_caret_position { text.size(), false };
        const float size { font_size() };
        const auto measure { [this, &measurer, size](const std::u8string_view value) { return measure_with(measurer)(value, size); } };
        std::vector<line> storage {};
        const std::vector<line>& lines { lines_for(text, measure, storage) };
        const float line_height { line_height_logical() * scale_ };
        const float top { text_top() };
        // 첫 줄 위는 글의 처음, 마지막 줄 아래는 글의 끝이다 — 첫 줄에서 ↑, 마지막 줄에서 ↓가 그 끝으로 간다.
        if (y < top)
            return text_caret_position { 0, false };
        const float index { std::floor((y - top) / line_height) };
        if (index >= static_cast<float>(lines.size()))
            return text_caret_position { text.size(), false };
        const line row { lines[static_cast<std::size_t>(index)] };
        const std::u8string_view content { text.substr(row.begin, row.end - row.begin) };
        const auto layout { row_layout(text, row) };
        const std::size_t offset { row.begin + (layout.valid() ? layout.hit_test({ x - text_left(), 0.0f }).offset : nearest_boundary(content, x - text_left(), measure)) };
        // 접은 줄의 끝은 아랫줄의 처음과 offset이 같다. 누른 줄이 윗줄이므로 caret을 그 줄에 붙인다.
        return text_caret_position { offset, row.wrapped && offset == row.end };
    }

    std::optional<std::size_t> text_area_element::offset_at(const float x, const text_measurer& measurer) const
    {
        // y가 없으면 caret이 선 줄에서 판정한다.
        // 판정이 `caret_at_point`와 같은 글(그려진 글)에서 해야 줄이 맞는다.
        if (measurer == nullptr)
            return displayed_text().size();
        const float size { font_size() };
        const auto measure { [this, &measurer, size](const std::u8string_view value) { return measure_with(measurer)(value, size); } };
        std::vector<line> storage {};
        const std::size_t index { caret_line_of(lines_for(displayed_text(), measure, storage), displayed_caret(), value_.composing == false && value_.caret_upstream) };
        const float line_height { line_height_logical() * scale_ };
        return offset_at_point(x, text_top() + (static_cast<float>(index) + 0.5f) * line_height, measurer);
    }

    void text_area_element::draw(draw_context& context, const interaction_snapshot& interaction) const
    {
        const float scale { context.scale > 0.0f ? context.scale : 1.0f };
        const bool focused { interaction.focused_input == id() };
        const rect_f box { bounds() };
        const SkRect body { SkRect::MakeXYWH(box.x, box.y, box.width, box.height) };
        const float radius { context.metrics.control_corner_radius * scale };
        context.canvas.drawRRect(SkRRect::MakeRectXY(body, radius, radius), solid_paint(context.palette.input_background));
        // 초점을 받은 칸은 테두리를 강조한다 (한 줄 칸과 같은 표시).
        draw_inset_border(context.canvas, box, radius, scale, focused ? context.palette.accent : context.palette.input_border);

        // 줄은 배치가 접은 그대로다. 접을 때 잰 글꼴과 여기서 그리는 글꼴은 같은 UI 글꼴이다.
        const SkFont font { sk_ref_sp(config_.face == text_face::code ? context.code_typeface : context.ui_typeface), font_size() };
        const auto measure { [&font](const std::u8string_view value) { return measure_text(value, font); } };
        const std::u8string_view text { displayed_text() };
        const std::vector<line>& lines { lines_ };
        const rect_f viewport { area_->viewport() };
        const float line_height { line_height_logical() * scale };
        const float top { text_top() };
        const float left { text_left() };
        const auto baseline_of = [this, &font, &text, &lines, top, line_height](const std::size_t index) {
            const auto layout { row_layout(text, lines[index]) };
            return top + static_cast<float>(index) * line_height + (layout.valid() ? layout.lines().front().baseline : centered_text_baseline(font, line_height));
        };

        context.canvas.save();
        context.canvas.clipRect(SkRect::MakeXYWH(viewport.x + gutter_width_ * scale, viewport.y, std::max(0.0f, viewport.width - gutter_width_ * scale), viewport.height));

        if (text.empty() && focused == false && config_.placeholder.empty() == false)
        {
            const SkPaint placeholder { solid_paint(enabled() ? context.palette.placeholder_foreground : context.palette.disabled_foreground) };
            static_cast<void>(draw_text_within(context.canvas, config_.placeholder, left, baseline_of(0), viewport.width - 2.0f * text_area_padding_x * scale, font, placeholder));
        }

        // 창에 걸치는 줄만 그린다. 긴 글에서도 그리기가 창 크기에 머문다.
        const float first_row { std::floor((viewport.y - top) / line_height) };
        const std::size_t first { first_row > 0.0f ? static_cast<std::size_t>(first_row) : 0u };
        const float last_row { std::ceil((viewport.y + viewport.height - top) / line_height) };
        const std::size_t last { std::min(lines.size(), last_row > 0.0f ? static_cast<std::size_t>(last_row) + 1u : 0u) };

        // 조합 중에는 선택 대신 조합 구간에 밑줄을 긋는다 — 그동안 선택은 IME의 것이다.
        const std::size_t selection_begin { value_.composing ? 0u : std::min(value_.caret, value_.anchor) };
        const std::size_t selection_end { value_.composing ? 0u : std::max(value_.caret, value_.anchor) };
        const SkPaint foreground { solid_paint(enabled() ? context.palette.primary_foreground : context.palette.disabled_foreground) };
        // 고른 줄 바꿈을 보이는 폭이다. 빈 줄을 골라도 고른 줄이 보인다.
        const float newline_width { 4.0f * scale };
        // 앱의 구간은 확정 글 기준이다. 조합 글이 섞인 표시 문서에 옮겨 그린다.
        const composition_shift shift { shift_of(value_) };
        // 구간이 그 화면 줄에 걸치는가. 접은 자리에서 시작하는 구간은 아랫줄의 것이다.
        const auto touches = [](const line& row, const std::size_t from, const std::size_t to) { return to > row.begin && (from < row.end || (from == row.end && row.wrapped == false)); };
        for (std::size_t index = first; index < last; ++index)
        {
            const line row { lines[index] };
            const std::u8string_view content { text.substr(row.begin, row.end - row.begin) };
            const auto layout { row_layout(text, row) };
            const auto position { [&](const std::size_t at) { return layout.valid() ? layout.caret_rect(at).x : measure(content.substr(0, at)); } };
            const bool mixed { mixes_directions(layout) };
            const float row_top { top + static_cast<float>(index) * line_height };
            const auto logical { logical_lines_[index] };
            if (config_.lines != nullptr)
            {
                const auto found { std::lower_bound(config_.lines->begin(), config_.lines->end(), logical,
                    [](const auto& item, const auto value) { return item.line < value; })
                };
                if (found != config_.lines->end() && found->line == logical)
                    context.canvas.drawRect(SkRect::MakeXYWH(viewport.x + gutter_width_ * scale, row_top, viewport.width - gutter_width_ * scale, line_height),
                        solid_paint(span_background(static_cast<text_background_role>(found->background), context.palette)));
            }
            // 줄 바꿈으로 끝나는 줄은 그 줄 바꿈 칸까지 묻는다. 빈 줄을 지나는 구간과 줄 바꿈 하나뿐인 검색 결과가
            // 어느 줄에도 걸리지 않으면 아무것도 칠하지 않는다.
            const std::size_t reach { row.wrapped || row.end >= text.size() ? row.end : row.end + 1 };
            std::vector<text_span> styled {};
            if (config_.spans != nullptr)
                styled = displayed_ranges<text_span>(text, shift, row.begin, reach, [this](const std::size_t from, const std::size_t to) { return text_spans_in_range(*config_.spans, from, to); });
            const auto range_boxes = [&](const std::size_t begin, const std::size_t end) {
                const auto from { std::max(begin, row.begin) - row.begin };
                const auto to { std::min(end, row.end) - row.begin };
                std::vector<SkRect> boxes {};
                // 줄 바꿈을 덮는 구간은 고른 줄 바꿈처럼 그 칸을 더 칠한다. 방향이 섞인 줄에서는 줄의 오른쪽 끝이고, 거기 닿은
                // 조각이 있으면 이어서 칠한다. 맞닿은 두 사각형으로 나누면 그 사이에 옅은 선이 선다.
                float newline { end > row.end && row.wrapped == false ? newline_width : 0.0f };
                for (const auto& piece : row_pieces(layout, mixed, from, to, position))
                {
                    const bool at_line_end { mixed == false || piece.right > layout.size().width - 0.01f };
                    const float tail { at_line_end ? std::exchange(newline, 0.0f) : 0.0f };
                    boxes.push_back(SkRect::MakeXYWH(left + piece.left, row_top, piece.right - piece.left + tail, line_height));
                }
                if (newline > 0.0f)
                    boxes.push_back(SkRect::MakeXYWH(left + layout.size().width, row_top, newline, line_height));
                return boxes;
            };
            const auto fill_range = [&](const std::size_t begin, const std::size_t end, const ui_color color) {
                for (const SkRect& box : range_boxes(begin, end))
                    context.canvas.drawRect(box, solid_paint(color));
            };
            for (const auto& span : styled)
            {
                if (span.background != text_background_role::none)
                    fill_range(span.begin, span.end, span_background(span.background, context.palette));
                // 코드 바탕은 문서 바탕 역할(`text_background_role`)이 아니라 팔레트의 떠 있는 바탕이다. 고대비에서는 창 바탕과
                // 같아 사라지고 code face가 남는 단서다. 바탕 역할이 함께 있으면 그쪽이 뜻이 커서 앞선다.
                else if (span.code)
                    fill_range(span.begin, span.end, context.palette.raised_background);
            }
            const std::vector<text_highlight> highlights { displayed_ranges<text_highlight>(text, shift, row.begin, reach,
                [this](const std::size_t from, const std::size_t to) { return text_highlights_in_range(config_.highlights, from, to); })
            };
            for (const auto& match : highlights)
            {
                for (const SkRect& match_box : range_boxes(match.begin, match.end))
                {
                    context.canvas.drawRect(match_box, solid_paint(context.palette.document_search_background));
                    if (match.current)
                    {
                        SkPaint match_border { solid_paint(context.palette.accent) };
                        match_border.setStyle(SkPaint::kStroke_Style);
                        context.canvas.drawRect(match_box, match_border);
                    }
                }
            }
            // 이 줄에 걸친 링크의 표시 문서 구간과 그 자식이다.
            std::vector<std::pair<std::pair<std::size_t, std::size_t>, const text_link_element*>> row_links {};
            if (config_.links != nullptr && row.begin != row.end)
                for (const text_link& link : text_links_in_range(*config_.links, shift.to_committed(row.begin), shift.to_committed(row.end) + 1))
                {
                    const std::size_t from { std::max(codepoint_floor(text, shift.to_displayed(link.begin, false)), row.begin) };
                    const std::size_t to { std::min(codepoint_floor(text, shift.to_displayed(link.end, true)), row.end) };
                    if (from < to)
                        row_links.push_back({ { from, to }, link_element(static_cast<std::size_t>(&link - config_.links->data())) });
                }
            std::vector<SkRect> selection {};
            if (selection_begin != selection_end && touches(row, selection_begin, selection_end))
            {
                const std::size_t from_offset { std::max(selection_begin, row.begin) - row.begin };
                const std::size_t to_offset { std::min(selection_end, row.end) - row.begin };
                if (layout.valid() && from_offset != to_offset)
                {
                    for (const auto& piece : layout.selection_rects(from_offset, to_offset))
                        selection.push_back(SkRect::MakeXYWH(left + piece.x, row_top, piece.width, line_height));
                }
                else if (from_offset != to_offset)
                {
                    const float from { position(from_offset) };
                    selection.push_back(SkRect::MakeXYWH(left + from, row_top, position(to_offset) - from, line_height));
                }
                if (selection_end > row.end && row.wrapped == false)
                    selection.push_back(SkRect::MakeXYWH(left + (layout.valid() ? layout.size().width : position(to_offset)), row_top, newline_width, line_height));
                for (const auto& piece : selection)
                    context.canvas.drawRect(piece, solid_paint(context.palette.selection_background));
            }
            if (content.empty() == false)
            {
                const auto draw_content = [&](const std::optional<ui_color> override_color) {
                    const auto draw_piece = [&](const std::size_t from, const std::size_t to, const SkFont& piece_font, const ui_color color) {
                        if (from >= to)
                            return;
                        if (layout.valid())
                            draw_text_layout(context.canvas, layout, { left, row_top }, solid_paint(override_color.value_or(color)), from - row.begin, to - row.begin);
                        else
                            draw_text(context.canvas, text.substr(from, to - from), left + measure(text.substr(row.begin, from - row.begin)),
                                baseline_of(index), piece_font, solid_paint(override_color.value_or(color)));
                    };
                    std::size_t cursor { row.begin };
                    for (const auto& span : styled)
                    {
                        const auto from { std::max(span.begin, row.begin) };
                        const auto to { std::min(span.end, row.end) };
                        draw_piece(cursor, from, font, foreground.getColor());
                        // 배치가 없는 이 길은 caret·조각 자리를 보통 글꼴로 잰다. 진짜 Bold face는 폭이 달라 다음 조각과
                        // 겹치므로, 폭을 바꾸지 않는 덧칠과 눕힘을 남긴다. 배치가 있는 길은 진짜 face다 (`fonts_for`).
                        SkFont styled_font { font };
                        styled_font.setEmbolden(span.bold);
                        if (span.italic)
                            styled_font.setSkewX(synthetic_skew);
                        draw_piece(from, to, styled_font, enabled() ? span_foreground(span.color, context.palette) : context.palette.disabled_foreground);
                        cursor = to;
                    }
                    draw_piece(cursor, row.end, font, foreground.getColor());
                };
                // 고른 구간의 글자는 맨 끝에서 고른 글자색으로 한 번만 그린다. 그 구간에 구문색·링크색·검색색 글자를 먼저
                // 그려 두면 같은 글자가 한 번 더 그려져 글자 가장자리의 반투명 픽셀에 먼저 그린 색이 비치고 글자가 굵어 보인다.
                // 그래서 앞의 글자 그리기는 고른 구간을 뺀 자리에만 그린다. 이 줄에 링크가 있어도 같다. 링크가 있는 줄은 고른 글자의
                // 색이 본문색과 같아도 링크색이 고른 구간에 비치지 않게 덧그림이 선다.
                const bool selected_text { !selection.empty() && enabled() && (styled.empty() == false || highlights.empty() == false || row_links.empty() == false || context.palette.selection_foreground != context.palette.primary_foreground) };
                const auto draw_outside_selection = [&](const std::optional<ui_color> override_color) {
                    context.canvas.save();
                    if (selected_text)
                    {
                        for (const auto& piece : selection)
                            context.canvas.clipRect(piece, SkClipOp::kDifference);
                    }
                    draw_content(override_color);
                    context.canvas.restore();
                };
                draw_outside_selection(std::nullopt);
                // 밑줄 구간은 글자 아래 1 논리 픽셀 선을 그 구간의 글자색으로 긋는다. 링크 밑줄과 같은 자리이고, 줄 바꿈 칸은
                // 긋지 않는다 (글자 아래의 선이다).
                for (const auto& span : styled)
                {
                    if (span.underline == false)
                        continue;
                    const auto from { std::max(span.begin, row.begin) };
                    const auto to { std::min(span.end, row.end) };
                    if (from >= to)
                        continue;
                    for (const auto& piece : row_pieces(layout, mixed, from - row.begin, to - row.begin, position))
                    {
                        const float x { left + piece.left };
                        context.canvas.drawRect(SkRect::MakeXYWH(x, baseline_of(index) + 1.0f * scale, left + piece.right - x, 1.0f * scale),
                            solid_paint(enabled() ? span_foreground(span.color, context.palette) : context.palette.disabled_foreground));
                    }
                }
                // 링크는 강조색 글자와 밑줄이다. 검색 결과와 선택이 그 위에 덮는다.
                for (const auto& [link, element] : row_links)
                {
                    const bool emphasized { element != nullptr && element->emphasized(interaction) };
                    for (const SkRect& link_box : range_boxes(link.first, link.second))
                    {
                        if (enabled())
                        {
                            context.canvas.save();
                            context.canvas.clipRect(link_box);
                            draw_outside_selection(context.palette.link_foreground);
                            context.canvas.restore();
                        }
                        context.canvas.drawRect(SkRect::MakeXYWH(link_box.x(), baseline_of(index) + 1.0f * scale, link_box.width(), (emphasized ? 2.0f : 1.0f) * scale),
                            solid_paint(enabled() ? context.palette.link_foreground : context.palette.disabled_foreground));
                    }
                }
                for (const auto& match : highlights)
                {
                    for (const SkRect& match_box : range_boxes(match.begin, match.end))
                    {
                        context.canvas.save();
                        context.canvas.clipRect(match_box);
                        draw_outside_selection(context.palette.document_search_foreground);
                        context.canvas.restore();
                    }
                }
                // 고른 구간의 글자는 그 바탕의 짝이다 (한 줄 칸과 같은 규칙으로 고대비에서만 본문색과 다르다). 밑줄과 링크 밑줄은
                // 고른 구간 안에서도 남고, 링크색·검색색 글자는 이 글자색이 대신한다.
                for (const auto& piece : selection)
                {
                    if (selected_text == false)
                        break;
                    context.canvas.save();
                    context.canvas.clipRect(piece);
                    draw_content(context.palette.selection_foreground);
                    context.canvas.restore();
                }
            }
        }

        // 조합 구간은 밑줄이다. 여러 줄에 걸친 조합은 줄마다 긋는다.
        if (value_.composing && value_.composing_end > value_.composing_begin)
        {
            const std::size_t underline_begin { std::min(value_.composing_begin, text.size()) };
            const std::size_t underline_end { std::min(value_.composing_end, text.size()) };
            for (std::size_t index = first; index < last; ++index)
            {
                const line row { lines[index] };
                if (touches(row, underline_begin, underline_end) == false)
                    continue;
                const std::u8string_view content { text.substr(row.begin, row.end - row.begin) };
                const auto layout { row_layout(text, row) };
                const auto position { [&](const std::size_t at) { return layout.valid() ? layout.caret_rect(at).x : measure(content.substr(0, at)); } };
                for (const auto& piece : row_pieces(layout, mixes_directions(layout), std::max(underline_begin, row.begin) - row.begin, std::min(underline_end, row.end) - row.begin, position))
                {
                    const float from { left + piece.left };
                    const float to { left + piece.right };
                    context.canvas.drawRect(SkRect::MakeXYWH(from, baseline_of(index) + 2.0f * scale, to - from, 1.0f * scale), solid_paint(context.palette.accent));
                }
            }
        }

        // caret은 초점을 받은 동안 깜빡인다. 위상은 초점을 받은 시각이다 (한 줄 칸과 같다).
        const bool caret_on { focused && interaction.focus_started_at.has_value() && ((context.now - *interaction.focus_started_at) / caret_blink_interval) % 2 == 0 };
        if (caret_on)
        {
            const std::size_t caret { displayed_caret() };
            const std::size_t index { caret_line_of(lines, caret, value_.composing == false && value_.caret_upstream) };
            const line row { lines[index] };
            const auto layout { row_layout(text, row) };
            const auto in_row { std::min(caret, row.end) - row.begin };
            const float caret_x { left + (layout.valid() ? layout.caret_rect(in_row).x : measure(text.substr(row.begin, in_row))) };
            const float row_top { top + static_cast<float>(index) * line_height };
            context.canvas.drawRect(SkRect::MakeXYWH(caret_x, row_top + 2.0f * scale, 1.0f * scale, line_height - 4.0f * scale), solid_paint(context.palette.primary_foreground));
        }
        context.canvas.restore();

        if (gutter_width_ > 0.0f)
        {
            context.canvas.save();
            context.canvas.clipRect(SkRect::MakeXYWH(viewport.x, viewport.y, std::min(viewport.width, gutter_width_ * scale), viewport.height));
            context.canvas.drawRect(SkRect::MakeXYWH(viewport.x, viewport.y, gutter_width_ * scale, viewport.height), solid_paint(context.palette.input_background));
            for (std::size_t index { first }; index < last; ++index)
            {
                const auto logical { logical_lines_[index] };
                if (index > 0 && logical_lines_[index - 1] == logical)
                    continue;
                float x { viewport.x };
                for (std::size_t column { 0 }; column < config_.gutters.size(); ++column)
                {
                    const auto& item { config_.gutters[column] };
                    const std::u8string label { item.kind == gutter_kind::line_number ? line_number_text(logical + 1) : (item.text ? item.text(logical) : std::u8string {}) };
                    const float width { gutter_widths_[column] * scale };
                    draw_text(context.canvas, label, x + width - 6.0f * scale - measure(label), baseline_of(index), font, solid_paint(context.palette.secondary_foreground));
                    x += width;
                }
                if (config_.lines != nullptr)
                {
                    const auto found { std::lower_bound(config_.lines->begin(), config_.lines->end(), logical, [](const auto& item, const auto value) { return item.line < value; }) };
                    if (found != config_.lines->end() && found->line == logical && found->marker != 0)
                        draw_centered_glyph(context.canvas, found->marker, { viewport.x, top + static_cast<float>(index) * line_height, 12.0f * scale, line_height },
                            SkFont { sk_ref_sp(context.codicon_typeface), font_size() }, solid_paint(context.palette.accent));
                }
            }
            context.canvas.restore();
        }
        // 막대는 글 위에 선다.
        draw_children(context, interaction);
    }

    std::optional<std::chrono::steady_clock::time_point> text_area_element::next_update(const update_context& context, const interaction_snapshot& interaction) const
    {
        if (interaction.focused_input != id() || interaction.focus_started_at.has_value() == false)
            return std::nullopt;
        const auto phase { (context.now - *interaction.focus_started_at) % caret_blink_interval };
        return context.now + (caret_blink_interval - phase);
    }

    const std::u8string& text_area_element::field_name() const noexcept
    {
        // 안내 글은 글을 쓰면 사라지는 것이라 이름이 없을 때의 대신이다.
        return access_name().empty() ? config_.placeholder : access_name();
    }

    access_info text_area_element::accessibility() const
    {
        // 값은 확정 글이다 — 조합 글은 아직 사용자의 글이 아니다 (`text_input_element`와 같은 판단).
        return { .role = access_role::edit, .name = field_name(), .value = value_.text };
    }
}

#include "luil/ui/text_layout.h"

#include "ios/character_at_point.h"
#include "luil/text/grapheme.h"
#include "ui/line_fold.h"
#include "ui/text_layout_internal.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <algorithm>
#include <atomic>
#include <limits>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {
    const luil::text_measurer cells { [](const std::u8string_view text, float) {
        return static_cast<float>(luil::text::grapheme_boundaries(text).size() - 1) * 10.0f;
    }
    };
}

TEST_CASE("A text layout owns its source and keeps every grapheme caret round trip", "[ui][text-layout]")
{
    luil::text_layout_request request { .text = u8"e\u0301각🇰🇷👩🏽‍💻x", .line_height = 20.0f };
    const auto layout { luil::make_text_layout(request, cells) };
    request.text.clear();
    REQUIRE(layout.backend() == luil::text_layout_backend::measured);
    REQUIRE(layout.text() == u8"e\u0301각🇰🇷👩🏽‍💻x");
    REQUIRE(layout.size().width == 50.0f);
    REQUIRE(layout.lines().size() == 1);
    const auto boundaries { luil::text::grapheme_boundaries(layout.text()) };
    REQUIRE(layout.caret_stops().size() == boundaries.size());
    for (const auto at : boundaries)
    {
        const auto caret { layout.caret_rect(at) };
        REQUIRE(layout.hit_test({ caret.x, caret.y + 1.0f }).offset == at);
    }
    REQUIRE(layout.caret_rect(1).x == 0.0f);
    REQUIRE(layout.hit_test({ -100.0f, 1.0f }).offset == 0);
    REQUIRE(layout.hit_test({ 10000.0f, 1.0f }).offset == layout.text().size());
}

TEST_CASE("Soft wraps distinguish upstream carets and split selections across the same rows", "[ui][text-layout]")
{
    const auto layout { luil::make_text_layout({ .text = u8"abcde", .width = 20.0f, .wrap = true, .line_height = 10.0f }, cells) };
    REQUIRE(layout.lines().size() == 3);
    REQUIRE(layout.lines()[0].end == 2);
    REQUIRE(layout.lines()[1].begin == 2);
    REQUIRE(layout.caret_rect(2, true).x == 20.0f);
    REQUIRE(layout.caret_rect(2, true).y == 0.0f);
    REQUIRE(layout.caret_rect(2).x == 0.0f);
    REQUIRE(layout.caret_rect(2).y == 10.0f);
    REQUIRE(layout.hit_test({ 20.0f, 1.0f }) == luil::text_caret_position { 2, true });
    REQUIRE(layout.hit_test({ 0.0f, 11.0f }) == luil::text_caret_position { 2, false });
    const auto selection { layout.selection_rects(1, 4) };
    REQUIRE(selection.size() == 2);
    REQUIRE(selection[0].x == 10.0f);
    REQUIRE(selection[0].width == 10.0f);
    REQUIRE(selection[1].x == 0.0f);
    REQUIRE(selection[1].width == 20.0f);
}

TEST_CASE("CRLF and a trailing newline preserve empty logical rows and byte offsets", "[ui][text-layout]")
{
    const auto layout { luil::make_text_layout({ .text = u8"a\r\n\r\nb\n", .line_height = 12.0f }, cells) };
    REQUIRE(layout.lines().size() == 4);
    REQUIRE(layout.lines()[0].begin == 0);
    REQUIRE(layout.lines()[0].end == 1);
    REQUIRE(layout.lines()[1].begin == 3);
    REQUIRE(layout.lines()[1].end == 3);
    REQUIRE(layout.lines()[2].begin == 5);
    REQUIRE(layout.lines()[3].begin == 7);
    REQUIRE(layout.lines()[3].logical_line == 3);
    REQUIRE(layout.line_at(2) == 0);
    REQUIRE(layout.hit_test({ 2.0f, 1000.0f }).offset == 7);
    REQUIRE(layout.selection_rects(1, 3).front().width > 0.0f);
    const auto empty { luil::make_text_layout({}, cells) };
    REQUIRE(empty.valid());
    REQUIRE(empty.lines().size() == 1);
    REQUIRE(empty.hit_test({ 100.0f, 1.0f }).offset == 0);
    REQUIRE_FALSE(luil::text_layout {}.valid());
}

TEST_CASE("Wrapped rows hang trailing spaces outside their width", "[ui][text-layout]")
{
    const auto layout { luil::make_text_layout({ .text = u8"abc    def", .width = 30.0f, .wrap = true, .line_height = 10.0f }, cells) };
    REQUIRE(layout.lines().size() == 2);
    // 공백은 접은 줄에 남아 caret을 둘 수 있지만 폭은 보이는 글자까지다.
    REQUIRE(layout.lines()[0].end == 7);
    REQUIRE(layout.lines()[0].width == 30.0f);
    REQUIRE(layout.lines()[1].begin == 7);
    REQUIRE(layout.size().width == 30.0f);
    // 접지 않은 마지막 줄의 공백은 입력 칸의 caret 자리라 폭에 남는다.
    REQUIRE(luil::make_text_layout({ .text = u8"ab  ", .width = 100.0f, .wrap = true }, cells).size().width == 40.0f);
}

TEST_CASE("Wrap cuts stay on grapheme boundaries after a space with a combining mark", "[ui][text-layout]")
{
    const std::u8string text { u8"ab ́cdef" };
    const auto layout { luil::make_text_layout({ .text = text, .width = 20.0f, .wrap = true, .line_height = 10.0f }, cells) };
    const auto lines { layout.lines() };
    REQUIRE(lines.size() > 1);
    REQUIRE(lines.front().begin == 0);
    for (std::size_t index { 1 }; index < lines.size(); ++index)
        REQUIRE(lines[index].begin == lines[index - 1].end);
    REQUIRE(lines.back().end == text.size());
}

TEST_CASE("Wrapped rows break after hyphens and keep closing brackets off the line head", "[ui][text-layout][line-break]")
{
    const auto texts_of = [](const luil::text_layout& layout) {
        std::vector<std::u8string> result {};
        for (const auto& row : layout.lines())
            result.emplace_back(layout.text().substr(row.begin, row.end - row.begin));
        return result;
    };
    // 하이픈 뒤에서 바꾼다. 폭이 다한 글자(`b`)에서 가르지 않는다.
    const auto hyphens { luil::make_text_layout({ .text = u8"alpha-beta-gamma", .width = 70.0f, .wrap = true, .line_height = 10.0f }, cells) };
    REQUIRE(texts_of(hyphens) == std::vector<std::u8string> { u8"alpha-", u8"beta-", u8"gamma" });
    // 공백이 없는 일본어는 글자 사이에서 바꾸되 `」`·`。`를 줄 머리에 두지 않는다.
    const auto japanese { luil::make_text_layout({ .text = u8"これは「テスト」です。", .width = 70.0f, .wrap = true, .line_height = 10.0f }, cells) };
    REQUIRE(texts_of(japanese) == std::vector<std::u8string> { u8"これは「テス", u8"ト」です。" });
    for (const auto& row : texts_of(japanese))
        REQUIRE((row.starts_with(u8"」") || row.starts_with(u8"。") || row.ends_with(u8"「")) == false);
}

TEST_CASE("Korean words stay whole unless the unicode policy is chosen", "[ui][text-layout][line-break]")
{
    const auto texts_of = [](const luil::text_layout& layout) {
        std::vector<std::u8string> result {};
        for (const auto& row : layout.lines())
            result.emplace_back(layout.text().substr(row.begin, row.end - row.begin));
        return result;
    };
    const luil::text_layout_request words { .text = u8"설정을 저장했습니다", .width = 60.0f, .wrap = true, .line_height = 10.0f };
    REQUIRE(texts_of(luil::make_text_layout(words, cells)) == std::vector<std::u8string> { u8"설정을 ", u8"저장했습니다" });
    luil::text_layout_request syllables { words };
    syllables.line_break = luil::text::line_break_policy::unicode;
    REQUIRE(texts_of(luil::make_text_layout(syllables, cells)) == std::vector<std::u8string> { u8"설정을 저장", u8"했습니다" });
    // 칸보다 긴 어절은 글자소에서 비상 분할한다.
    const auto long_word { luil::make_text_layout({ .text = u8"가나다라마바사아자차", .width = 40.0f, .wrap = true, .line_height = 10.0f }, cells) };
    REQUIRE(texts_of(long_word) == std::vector<std::u8string> { u8"가나다라", u8"마바사아", u8"자차" });
}

TEST_CASE("Ideographic spaces hang outside the wrapped row width", "[ui][text-layout][line-break]")
{
    const std::u8string text { u8"ab　　cd" };
    const auto layout { luil::make_text_layout({ .text = text, .width = 20.0f, .wrap = true, .line_height = 10.0f }, cells) };
    REQUIRE(layout.lines().size() == 2);
    REQUIRE(layout.lines()[0].end == 8);
    REQUIRE(layout.lines()[0].width == 20.0f);
    REQUIRE(layout.size().width == 20.0f);
    // 접은 자리는 모두 글자소 경계다.
    const std::u8string mixed { u8"한국어 文章と「かな」, éclair-x https://a.b/c 👩🏽‍💻👩🏽‍💻 끝" };
    const auto boundaries { luil::text::grapheme_boundaries(mixed) };
    for (const float width : { 20.0f, 30.0f, 50.0f, 80.0f })
    {
        const auto wrapped { luil::make_text_layout({ .text = mixed, .width = width, .wrap = true, .line_height = 10.0f }, cells) };
        for (const auto& row : wrapped.lines())
            REQUIRE(std::binary_search(boundaries.begin(), boundaries.end(), row.end));
    }
}

TEST_CASE("The selected newline marker follows the physical font size", "[ui][text-layout]")
{
    const auto layout { luil::make_text_layout({ .text = u8"a\nb", .font_size = 24.0f, .line_height = 10.0f }, cells) };
    const auto selection { layout.selection_rects(0, 3) };
    REQUIRE(selection.size() == 2);
    REQUIRE(selection[0].width == Catch::Approx(18.0f));
}

TEST_CASE("Korean Latin and Arabic text use visual arrows and logical selection ends", "[ui][text-layout][bidi]")
{
    const auto shape = [](std::u8string_view, std::size_t) {
        luil::text_layout_segment segment {};
        segment.height = 18.0f;
        segment.baseline = 12.0f;
        segment.width = 60.0f;
        segment.clusters = {
            { 0, 3, 0, 0.0f, 10.0f },
            { 3, 4, 0, 10.0f, 20.0f },
            { 4, 6, 0, 40.0f, 50.0f, true },
            { 6, 8, 0, 30.0f, 40.0f, true },
            { 8, 10, 0, 20.0f, 30.0f, true },
            { 10, 11, 0, 50.0f, 60.0f },
        };
        return segment;
    };
    const auto layout { luil::build_text_layout({ .text = u8"한AابجB" }, luil::text_layout_backend::harfbuzz, shape) };
    REQUIRE(layout.visual_step(8, 8, true, false) == 6u);
    REQUIRE(layout.visual_step(6, 6, false, false) == 8u);
    REQUIRE(layout.visual_step(6, 10, false, true) == 8u);
    REQUIRE(layout.visual_step(6, 10, false, false) == 10u);
    REQUIRE(layout.visual_step(10, 6, true, false) == 6u);
    REQUIRE(layout.hit_test({ layout.caret_rect(6).x, 1.0f }).offset == 6u);
    const auto rects { layout.selection_rects(6, 3) };
    REQUIRE(rects.size() == 2u);
    REQUIRE(rects[0].x == 10.0f);
    REQUIRE(rects[0].width == 10.0f);
    REQUIRE(rects[1].x == 40.0f);
    REQUIRE(rects[1].width == 10.0f);
}

TEST_CASE("The character under a point is found where the writing direction changes", "[ui][text-layout][bidi]")
{
    using range = std::pair<std::size_t, std::size_t>;
    // 화면의 차례는 한 A ج ب ا B다. 글자마다 폭이 10이다.
    const auto shape = [](std::u8string_view, std::size_t) {
        luil::text_layout_segment segment {};
        segment.height = 18.0f;
        segment.baseline = 12.0f;
        segment.width = 60.0f;
        segment.clusters = {
            { 0, 3, 0, 0.0f, 10.0f },
            { 3, 4, 0, 10.0f, 20.0f },
            { 4, 6, 0, 40.0f, 50.0f, true },
            { 6, 8, 0, 30.0f, 40.0f, true },
            { 8, 10, 0, 20.0f, 30.0f, true },
            { 10, 11, 0, 50.0f, 60.0f },
        };
        return segment;
    };
    const auto layout { luil::build_text_layout({ .text = u8"한AابجB" }, luil::text_layout_backend::harfbuzz, shape) };
    const std::vector<std::size_t> boundaries { luil::text::grapheme_boundaries(u8"한AابجB") };
    const auto rect_of = [&layout](const std::size_t begin, const std::size_t end) -> std::optional<luil::rect_f> {
        const auto extent { luil::text_row_extent(layout, begin, end, [&layout](const std::size_t at) { return layout.caret_rect(at).x; }) };
        return luil::rect_f { extent.left, 0.0f, extent.right - extent.left, 18.0f };
    };
    const auto at = [&](const float x) {
        return luil::ios::character_at_point(boundaries, layout.hit_test({ x, 1.0f }).offset, x, 1.0f, rect_of);
    };
    // 방향이 바뀌는 자리의 가장 가까운 caret은 맞은편 글자의 것이다.
    REQUIRE(layout.hit_test({ 17.0f, 1.0f }).offset == 10u);
    REQUIRE(layout.hit_test({ 53.0f, 1.0f }).offset == 4u);
    for (const auto& [left, expected] : { std::pair { 0.0f, range { 0, 3 } }, { 10.0f, { 3, 4 } }, { 20.0f, { 8, 10 } }, { 30.0f, { 6, 8 } }, { 40.0f, { 4, 6 } }, { 50.0f, { 10, 11 } } })
        for (const float inside : { 3.0f, 7.0f })
        {
            CAPTURE(left, inside);
            CHECK(at(left + inside) == expected);
        }
    CHECK(at(-1.0f) == std::nullopt);
    CHECK(at(60.0f) == std::nullopt);
    CHECK(luil::ios::character_at_point(boundaries, 3, 15.0f, 18.0f, rect_of) == std::nullopt);
}

TEST_CASE("The character under a point stays on the row the point is in", "[ui][text-layout]")
{
    using range = std::pair<std::size_t, std::size_t>;
    // 글자마다 폭이 10이고 넷마다 줄이 바뀐다. 줄 높이는 20이다.
    constexpr std::size_t count { 12 };
    std::vector<std::size_t> boundaries {};
    for (std::size_t index { 0 }; index <= count; ++index)
        boundaries.push_back(index);
    std::size_t measured { 0 };
    const auto rect_of = [&measured](const std::size_t begin, const std::size_t end) -> std::optional<luil::rect_f> {
        ++measured;
        const std::size_t row { begin / 4 };
        return luil::rect_f { static_cast<float>(begin % 4) * 10.0f, static_cast<float>(row) * 20.0f, static_cast<float>(std::min(end, row * 4 + 4) - begin) * 10.0f, 20.0f };
    };
    // 글자의 앞쪽 절반과 뒤쪽 절반이다. 접은 줄의 끝은 다음 줄의 처음과 offset이 같다.
    CHECK(luil::ios::character_at_point(boundaries, 5, 13.0f, 30.0f, rect_of) == range { 5, 6 });
    CHECK(luil::ios::character_at_point(boundaries, 6, 17.0f, 30.0f, rect_of) == range { 5, 6 });
    CHECK(luil::ios::character_at_point(boundaries, 8, 38.0f, 30.0f, rect_of) == range { 7, 8 });
    CHECK(luil::ios::character_at_point(boundaries, 12, 38.0f, 50.0f, rect_of) == range { 11, 12 });
    // 가장 가까운 자리가 다른 줄이어도 점이 든 줄에서 찾는다.
    CHECK(luil::ios::character_at_point(boundaries, 0, 25.0f, 30.0f, rect_of) == range { 6, 7 });
    CHECK(luil::ios::character_at_point(boundaries, 8, 45.0f, 30.0f, rect_of) == std::nullopt);
    CHECK(luil::ios::character_at_point(boundaries, 0, 5.0f, -1.0f, rect_of) == std::nullopt);
    CHECK(luil::ios::character_at_point(boundaries, 12, 5.0f, 60.0f, rect_of) == std::nullopt);

    // 글 밖의 점은 글자마다 재지 않는다.
    std::vector<std::size_t> many {};
    for (std::size_t index { 0 }; index <= 4096; ++index)
        many.push_back(index);
    measured = 0;
    CHECK(luil::ios::character_at_point(many, 8, 45.0f, 30.0f, rect_of) == std::nullopt);
    CHECK(measured < 64);
    CHECK(luil::ios::character_at_point(std::vector<std::size_t> { 0 }, 0, 0.0f, 0.0f, rect_of) == std::nullopt);
}

TEST_CASE("Touching right to left clusters select as one rectangle whatever their widths", "[ui][text-layout][bidi]")
{
    // 이웃한 cluster는 같은 변을 나눠 쓴다. 폭에서 되돌려 셈한 변은 반올림만큼 어긋나므로, 조각이 갈라지면 바탕에 옅은 선이 선다.
    for (const float width : { 7.3f, 10.1f, 11.7f, 13.33f })
    {
        constexpr std::size_t count { 40 };
        const auto shape = [width](std::u8string_view, std::size_t) {
            luil::text_layout_segment segment {};
            segment.height = 18.0f;
            std::vector<float> edges { 0.0f };
            for (std::size_t index { 0 }; index < count; ++index)
                edges.push_back(edges.back() + width);
            for (std::size_t index { 0 }; index < count; ++index)
                segment.clusters.push_back({ index, index + 1, 0, edges[count - 1 - index], edges[count - index], true });
            segment.width = edges.back();
            return segment;
        };
        const auto layout { luil::build_text_layout({ .text = std::u8string(count, u8'a') }, luil::text_layout_backend::harfbuzz, shape) };
        for (std::size_t begin { 0 }; begin < count; ++begin)
            for (std::size_t end { begin + 1 }; end <= count; ++end)
            {
                CAPTURE(width, begin, end);
                CHECK(layout.selection_rects(begin, end).size() == 1u);
            }
    }
}

TEST_CASE("Right to left paragraphs fold by logical advance and hang their trailing spaces", "[ui][text-layout][bidi][line-break]")
{
    // 글자소마다 10px이고 히브리 글자의 이어진 구간은 화면 순서가 뒤집힌다. 문단 방향은 왼쪽에서 오른쪽이라 줄 끝 공백은
    // 오른쪽 끝에 선다.
    std::size_t calls { 0 };
    const auto shape = [&calls](const std::u8string_view text, std::size_t) {
        ++calls;
        luil::text_layout_segment segment {};
        segment.height = 10.0f;
        const auto boundaries { luil::text::grapheme_boundaries(text) };
        const std::size_t count { boundaries.size() - 1 };
        const auto hebrew = [&](const std::size_t index) { return static_cast<unsigned char>(text[boundaries[index]]) >= 0xD6; };
        for (std::size_t index { 0 }; index < count;)
        {
            std::size_t end { index + 1 };
            if (hebrew(index))
            {
                // 히브리 글자 사이의 공백은 그 구간에 든다.
                for (std::size_t next { end }; next < count && (hebrew(next) || text[boundaries[next]] == u8' '); ++next)
                    if (hebrew(next))
                        end = next + 1;
            }
            for (std::size_t at { index }; at < end; ++at)
            {
                const bool rtl { hebrew(index) };
                const auto cell { static_cast<float>(rtl ? index + end - 1 - at : at) };
                segment.clusters.push_back({ boundaries[at], boundaries[at + 1], 0, cell * 10.0f, (cell + 1.0f) * 10.0f, rtl });
            }
            index = end;
        }
        segment.width = static_cast<float>(count) * 10.0f;
        return segment;
    };
    const auto rows_of = [&](const std::u8string_view text, const float width) {
        calls = 0;
        const auto layout { luil::build_text_layout({ .text = std::u8string { text }, .width = width, .wrap = true }, luil::text_layout_backend::harfbuzz, shape) };
        std::vector<std::u8string> rows {};
        for (const auto& row : layout.lines())
        {
            CAPTURE(row.begin, row.end);
            CHECK(row.width <= width);
            rows.emplace_back(layout.text().substr(row.begin, row.end - row.begin));
        }
        CHECK(layout.size().width <= width);
        // 문단 한 번과 줄마다 한 번이다. 글자소마다 다시 shape하며 물러서지 않는다.
        CHECK(calls == rows.size() + 1);
        return rows;
    };
    CHECK(rows_of(u8"אבג דהו זחט יכל", 70.0f) == std::vector<std::u8string> { u8"אבג דהו ", u8"זחט יכל" });
    CHECK(rows_of(u8"אבג דהו זחט", 30.0f) == std::vector<std::u8string> { u8"אבג ", u8"דהו ", u8"זחט" });
    CHECK(rows_of(u8"אבגדהוזחט", 40.0f) == std::vector<std::u8string> { u8"אבגד", u8"הוזח", u8"ט" });
    CHECK(rows_of(u8"ab אבג דהו cd זחט", 60.0f) == std::vector<std::u8string> { u8"ab אבג ", u8"דהו cd ", u8"זחט" });
}

TEST_CASE("Measured wrapping keeps the prefix scan result while its work grows with the length", "[ui][text-layout][line-break]")
{
    // 줄마다 처음부터 글자소를 하나씩 더해 가며 재는 가장 단순한 접기다.
    struct row
    {
        std::size_t begin { 0 };
        std::size_t end { 0 };
        float width { 0.0f };
        [[nodiscard]] bool operator==(const row&) const = default;
    };
    // 글자마다 폭이 다르고 앞부분의 폭이 더해진다.
    const auto varied = [](const std::u8string_view text, float) {
        float width { 0.0f };
        for (const char8_t unit : text)
            width += (unit & 0xC0u) == 0x80u ? 0.0f : static_cast<float>(3 + unit % 7);
        return width;
    };
    const auto scan = [&](const std::u8string_view text, const float width, const luil::text::line_break_policy policy) {
        std::vector<row> rows {};
        const auto boundaries { luil::text::grapheme_boundaries(text) };
        const auto opportunities { luil::text::line_break_opportunities(text, policy) };
        for (std::size_t first { 0 }; first + 1 < boundaries.size();)
        {
            const auto start { boundaries[first] };
            const auto measured = [&](const std::size_t end) { return varied(text.substr(start, end - start), 0.0f); };
            std::size_t fit { first + 1 };
            while (fit + 1 < boundaries.size() && measured(boundaries[fit + 1]) <= width)
                ++fit;
            const auto fold { luil::choose_line_fold(text, boundaries, opportunities, start, boundaries[fit]) };
            rows.push_back({ start, fold.cut, measured(fold.visible) });
            first = static_cast<std::size_t>(std::lower_bound(boundaries.begin(), boundaries.end(), fold.cut) - boundaries.begin());
        }
        return rows;
    };
    for (const auto policy : { luil::text::line_break_policy::hangul_words, luil::text::line_break_policy::unicode })
        for (const std::u8string& text : {
                 std::u8string { u8"alpha-beta gamma/delta 東京「大阪」です。そして名古屋。 epsilon   zeta" },
                 std::u8string { u8"설정을 저장했습니다 그리고 다시 열었습니다 가나다라마바사아자차카타파하" },
                 std::u8string { u8"ab \u0301cdef ghij  \u0301k aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa   " },
                 std::u8string { u8"w" },
             })
            for (const float width : { 4.0f, 20.0f, 45.0f, 90.0f, 1000.0f })
            {
                CAPTURE(static_cast<int>(policy), width);
                const luil::text_layout_request request { .text = text, .width = width, .wrap = true, .line_height = 10.0f, .line_break = policy };
                const auto expected { scan(text, width, policy) };
                const auto rows_of = [](const auto& lines) {
                    std::vector<row> rows {};
                    for (const auto& line : lines)
                        rows.push_back({ line.begin, line.end, line.width });
                    return rows;
                };
                const auto layout { luil::make_text_layout(request, varied) };
                CHECK(rows_of(layout.lines()) == expected);
                // caret은 그 줄 처음부터의 폭이다.
                for (const auto& line : layout.lines())
                    for (const auto& stop : layout.caret_stops().subspan(line.stop_begin, line.stop_count))
                        CHECK(stop.x == varied(layout.text().substr(line.begin, stop.offset - line.begin), 0.0f));
                CHECK(rows_of(luil::measure_text_lines(request, varied)) == expected);
            }

    // 잰 byte 수로 일의 양을 센다. 글이 네 배면 일도 네 배 남짓이다.
    std::size_t measured { 0 };
    const luil::text_measurer counting { [&](const std::u8string_view text, const float size) {
        measured += text.size();
        return varied(text, size);
    }
    };
    const auto text_of = [](const std::size_t words) {
        std::u8string text {};
        for (std::size_t index { 0 }; index < words; ++index)
            text += u8"alpha beta ";
        return text;
    };
    const auto work = [&](const std::size_t words, const bool carets, const float width) {
        const luil::text_layout_request request { .text = text_of(words), .width = width, .wrap = true, .line_height = 10.0f };
        measured = 0;
        if (carets)
            static_cast<void>(luil::make_text_layout(request, counting));
        else
            static_cast<void>(luil::measure_text_lines(request, counting));
        return measured;
    };
    for (const bool carets : { true, false })
    {
        const auto small { work(100, carets, 200.0f) };
        CHECK(small > 0);
        CHECK(work(400, carets, 200.0f) < small * 5);
    }
    // 폭 제한 없이 물으면 줄의 폭만 잰다.
    CHECK(work(400, false, std::numeric_limits<float>::infinity()) <= text_of(400).size() * 2);
}

TEST_CASE("Synthetic ligature clusters divide carets without measuring prefixes", "[ui][text-layout][ligature]")
{
    int calls { 0 };
    luil::text_layout_request request { .text = u8"ffi" };
    const auto shape = [&calls](const std::u8string_view text, std::size_t) {
        ++calls;
        luil::text_layout_segment segment {};
        segment.height = 18.0f;
        segment.baseline = 12.0f;
        segment.width = text == u8"ffi" ? 12.0f : static_cast<float>(text.size()) * 6.0f;
        segment.clusters.push_back({ 0, text.size(), 0, 0.0f, segment.width });
        segment.runs.push_back({ 0, text.size(), 0, 1 });
        return segment;
    };
    const auto layout { luil::build_text_layout(request, luil::text_layout_backend::harfbuzz, shape) };
    REQUIRE(calls == 1);
    REQUIRE(layout.runs().front().glyph_count == 1);
    REQUIRE(layout.approximate_ligature_carets());
    REQUIRE(layout.caret_rect(1).x == Catch::Approx(4.0f));
    REQUIRE(layout.caret_rect(2).x == Catch::Approx(8.0f));
    REQUIRE(layout.hit_test({ 8.0f, 1.0f }).offset == 2);
    REQUIRE(layout.selection_rects(1, 2).front().width == Catch::Approx(4.0f));
    REQUIRE(calls == 1);
    request.wrap = true;
    request.width = 8.0f;
    const auto wrapped { luil::build_text_layout(request, luil::text_layout_backend::harfbuzz, shape) };
    // 줄을 실제 문맥으로 다시 shape하면 ff가 12px라 한 글자씩 접는다.
    REQUIRE(wrapped.lines().size() == 3);
    REQUIRE(wrapped.lines()[0].width == 6.0f);
}

TEST_CASE("Zero width stops choose the last equal boundary and ties choose the following caret", "[ui][text-layout]")
{
    const auto layout { luil::make_text_layout({ .text = u8"abc" }, [](const std::u8string_view text, float) {
        return text.size() == 1 ? 10.0f : text.size() == 2 ? 10.0f : 20.0f;
    })
    };
    REQUIRE(layout.hit_test({ 10.0f, 1.0f }).offset == 2);
    REQUIRE(layout.hit_test({ 15.0f, 1.0f }).offset == 3);
    REQUIRE(layout.hit_test({ 5.0f, 1.0f }).offset == 2);
}

TEST_CASE("Published layout copies can be queried concurrently without rebuilding", "[ui][text-layout]")
{
    const auto layout { luil::make_text_layout({ .text = u8"immutable layout", .line_height = 20.0f }, cells) };
    const auto copy { layout };
    REQUIRE(copy.caret_stops().data() == layout.caret_stops().data());
    std::atomic<bool> correct { true };
    std::vector<std::thread> readers {};
    for (int reader { 0 }; reader < 4; ++reader)
        readers.emplace_back([layout, &correct] {
            for (int pass { 0 }; pass < 500; ++pass)
                if (layout.hit_test({ layout.caret_rect(6).x, 1.0f }).offset != 6 || layout.selection_rects(2, 8).empty())
                    correct = false;
        });
    for (auto& reader : readers)
        reader.join();
    REQUIRE(correct);
}

TEST_CASE("Bulk grapheme boundaries agree with directional queries including long RI runs", "[domain][grapheme]")
{
    const std::u8string text { u8"e\u0301각🇰🇷🇺🇸🇯🇵👩🏽‍💻\r\n" };
    const auto boundaries { luil::text::grapheme_boundaries(text) };
    REQUIRE(boundaries.front() == 0);
    REQUIRE(boundaries.back() == text.size());
    REQUIRE(std::adjacent_find(boundaries.begin(), boundaries.end()) == boundaries.end());
    for (std::size_t index { 1 }; index < boundaries.size(); ++index)
    {
        REQUIRE(luil::text::grapheme_next(text, boundaries[index - 1]) == boundaries[index]);
        REQUIRE(luil::text::grapheme_previous(text, boundaries[index]) == boundaries[index - 1]);
    }
}

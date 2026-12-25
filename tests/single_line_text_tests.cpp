#include "ui/single_line_text.h"
#include "ui/text_layout_skia.h"

#include "raster_probe.h"

#include "luil/theme/ui_style.h"
#include "luil/ui/draw_primitives.h"
#include "luil/ui/text_area_element.h"
#include "luil/ui/ui_tree.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkFont.h"
#include "include/core/SkFontMetrics.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"
#include "include/core/SkRect.h"
#include "include/core/SkTypeface.h"
#include "include/utils/SkCustomTypeface.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
    // 줄바꿈 처리는 프로세스에 하나라 한 실행 파일의 다른 test로 새지 않게 기본값으로 되돌린다.
    class line_break_scope
    {
    public:
        explicit line_break_scope(const luil::single_line_break mode) noexcept { luil::set_single_line_break(mode); }
        line_break_scope(const line_break_scope&) = delete;
        line_break_scope& operator=(const line_break_scope&) = delete;
        ~line_break_scope() { luil::set_single_line_break(luil::single_line_break::space); }
    };

    [[nodiscard]] std::u8string transformed(const std::u8string_view text, const luil::single_line_break mode)
    {
        std::u8string storage {};
        return std::u8string { luil::single_line_text(text, mode, storage) };
    }

    // 줄바꿈 글자·공백·`↵`의 폭이 서로 다른 메모리 글꼴이다. 원문을 그대로 잰 것과 바꾼 글을 잰 것이 갈린다.
    //  - core test에는 OS 글꼴이 없어 폭을 재려면 글꼴을 직접 짓는다. 글자 값이 곧 글리프 번호다.
    //  - 그림의 자리를 보는 시험은 `ink`를 준다. 공백이 아닌 글리프가 모두 그 모양이다. 기본은 아무것도 그리지 않는다.
    [[nodiscard]] SkFont distinct_advance_font(const SkPath& ink = SkPath {})
    {
        SkCustomTypefaceBuilder builder {};
        SkFontMetrics metrics {};
        metrics.fAscent = -0.8f;
        metrics.fDescent = 0.2f;
        builder.setMetrics(metrics);
        constexpr SkGlyphID return_mark { 0x21B5 };
        for (SkGlyphID glyph { 0 }; glyph <= return_mark; ++glyph)
        {
            float advance { 0.5f };
            if (glyph == '\r' || glyph == '\n')
                advance = 4.0f;
            else if (glyph == ' ')
                advance = 1.0f;
            else if (glyph == return_mark)
                advance = 2.0f;
            builder.setGlyph(glyph, advance, glyph == ' ' ? SkPath {} : ink);
        }
        return SkFont { builder.detach(), 10.0f };
    }

    // 글자 칸의 폭을 다 덮는 상자다. 잉크의 가로 범위가 곧 그 글자의 자리다.
    [[nodiscard]] SkPath full_advance_box()
    {
        return SkPath::Rect(SkRect::MakeLTRB(0.0f, -0.8f, 0.5f, 0.0f));
    }

    // 배치의 `[begin, end)`만 그려 잉크가 닿은 가로 범위(첫 열, 마지막 열의 다음)를 낸다. 잉크가 없으면 `{ 0, 0 }`이다.
    [[nodiscard]] std::pair<int, int> inked_columns(const luil::text_layout& layout, const std::size_t begin, const std::size_t end)
    {
        SkBitmap pixels {};
        pixels.allocN32Pixels(120, 20);
        pixels.eraseColor(SK_ColorWHITE);
        SkCanvas canvas { pixels };
        SkPaint paint {};
        paint.setColor(SK_ColorBLACK);
        luil::draw_text_layout(canvas, layout, { 0.0f, 0.0f }, paint, begin, end);
        int first { pixels.width() };
        int last { 0 };
        for (int y { 0 }; y < pixels.height(); ++y)
            for (int x { 0 }; x < pixels.width(); ++x)
                if (pixels.getColor(x, y) != SK_ColorWHITE)
                {
                    first = std::min(first, x);
                    last = std::max(last, x + 1);
                }
        return last > 0 ? std::pair<int, int> { first, last } : std::pair<int, int> {};
    }
}

TEST_CASE("Single-line text draws each line break as one space by default", "[ui][text]")
{
    REQUIRE(luil::single_line_break_mode() == luil::single_line_break::space);
    REQUIRE(transformed(u8"a\nb", luil::single_line_break::space) == u8"a b");
    REQUIRE(transformed(u8"a\rb", luil::single_line_break::space) == u8"a b");
    // CRLF 짝은 줄바꿈 하나다 — Windows에서 온 글만 공백이 두 칸이 되지 않는다.
    REQUIRE(transformed(u8"a\r\nb", luil::single_line_break::space) == u8"a b");
    // 빈 줄은 줄바꿈 둘이다.
    REQUIRE(transformed(u8"a\n\nb", luil::single_line_break::space) == u8"a  b");
    REQUIRE(transformed(u8"a\n\r\nb\r", luil::single_line_break::space) == u8"a  b ");
}

TEST_CASE("Single-line text leaves text without breaks untouched", "[ui][text]")
{
    const std::u8string_view text { u8"한 줄 글" };
    for (const luil::single_line_break mode : { luil::single_line_break::space, luil::single_line_break::symbol, luil::single_line_break::paragraphs })
    {
        std::u8string storage { u8"그대로" };
        const std::u8string_view result { luil::single_line_text(text, mode, storage) };
        // 할당도 복사도 없이 원문을 가리킨다.
        REQUIRE(result.data() == text.data());
        REQUIRE(result.size() == text.size());
        REQUIRE(storage == u8"그대로");
    }
}

TEST_CASE("Single-line text shows a return mark under symbol", "[ui][text]")
{
    REQUIRE(transformed(u8"a\nb", luil::single_line_break::symbol) == u8"a↵b");
    REQUIRE(transformed(u8"a\r\nb", luil::single_line_break::symbol) == u8"a↵b");
    REQUIRE(transformed(u8"\r\n", luil::single_line_break::symbol) == u8"↵");
}

TEST_CASE("Single-line text keeps invalid UTF-8 bytes around a break", "[ui][text]")
{
    // CR·LF는 이어지는 byte가 될 수 없어 byte로 훑는다. 잘못된 byte는 그리기의 관문이 고치도록 남는다.
    const std::u8string broken { char8_t { 0xE3 }, u8'\n', u8'b' };
    const std::u8string expected { char8_t { 0xE3 }, u8' ', u8'b' };
    REQUIRE(transformed(broken, luil::single_line_break::space) == expected);
}

TEST_CASE("Single-line paragraphs split at each break and count CRLF once", "[ui][text]")
{
    // paragraphs는 글을 바꾸지 않는다. 줄을 나누는 것은 따로다.
    REQUIRE(transformed(u8"a\nb", luil::single_line_break::paragraphs) == u8"a\nb");
    REQUIRE(luil::single_line_paragraphs(u8"abc") == std::vector<std::u8string_view> { u8"abc" });
    REQUIRE(luil::single_line_paragraphs(u8"a\r\nb\nc\rd") == std::vector<std::u8string_view> { u8"a", u8"b", u8"c", u8"d" });
    REQUIRE(luil::single_line_paragraphs(u8"a\n\nb") == std::vector<std::u8string_view> { u8"a", u8"", u8"b" });
    // 끝의 줄바꿈 뒤에는 빈 줄 하나가 선다.
    REQUIRE(luil::single_line_paragraphs(u8"a\r\n") == std::vector<std::u8string_view> { u8"a", u8"" });
}

TEST_CASE("measure_text follows the installed line break the same way drawing does", "[ui][text]")
{
    // 아래 글꼴의 크기 10에서 글자는 5, 공백은 10, `↵`는 20, CR·LF는 40이다.
    const SkFont font { distinct_advance_font() };
    // 폭이 0이면 아래의 등식이 모두 저절로 성립한다.
    REQUIRE(luil::measure_text(u8"a b", font) == 20.0f);

    SECTION("space")
    {
        const line_break_scope scope { luil::single_line_break::space };
        REQUIRE(luil::measure_text(u8"a\nb", font) == 20.0f);
        REQUIRE(luil::measure_text(u8"a\r\nb", font) == 20.0f);
    }

    SECTION("symbol")
    {
        const line_break_scope scope { luil::single_line_break::symbol };
        REQUIRE(luil::single_line_break_mode() == luil::single_line_break::symbol);
        REQUIRE(luil::measure_text(u8"a\nb", font) == 30.0f);
        REQUIRE(luil::measure_text(u8"a\r\nb", font) == 30.0f);
        REQUIRE(luil::measure_text(u8"a↵b", font) == 30.0f);
    }

    SECTION("paragraphs")
    {
        const line_break_scope scope { luil::single_line_break::paragraphs };
        // 여러 줄의 폭은 가장 넓은 줄이다.
        REQUIRE(luil::measure_text(u8"ab\r\ncdef", font) == 20.0f);
        REQUIRE(luil::measure_text(u8"cdef\nab", font) == 20.0f);
        REQUIRE(luil::measure_text(u8"a\nb", font) == 5.0f);
    }

    REQUIRE(luil::single_line_break_mode() == luil::single_line_break::space);
}

TEST_CASE("A tab advances a single line to the next stop of four spaces", "[ui][text][tab]")
{
    // 크기 10에서 글자는 5, 공백은 10이라 멈춤 간격은 40이다. 탭 글리프의 폭 5는 쓰지 않는다.
    const SkFont font { distinct_advance_font() };
    REQUIRE(luil::measure_text(u8"\t", font) == 40.0f);
    REQUIRE(luil::measure_text(u8"a\tb", font) == 45.0f);
    REQUIRE(luil::measure_text(u8"abcdefg\t", font) == 40.0f);
    // 멈춤에 정확히 선 자리의 탭은 다음 멈춤까지 간다.
    REQUIRE(luil::measure_text(u8"abcdefgh\t", font) == 80.0f);
    REQUIRE(luil::measure_text(u8"\t\t", font) == 80.0f);
}

TEST_CASE("A laid out tab is one blank cluster that ends at the tab stop", "[ui][text][tab]")
{
    const SkFont font { distinct_advance_font() };
    const auto layout { luil::make_font_text_layout({ .text = u8"a\tb", .font_size = 10.0f }, font) };
    REQUIRE(layout.size().width == 45.0f);
    REQUIRE(layout.caret_rect(1).x == 5.0f);
    REQUIRE(layout.caret_rect(2).x == 40.0f);
    REQUIRE(layout.caret_rect(3).x == 45.0f);
    // 탭의 왼쪽 절반은 앞 자리, 오른쪽 절반은 뒤 자리를 고른다.
    REQUIRE(layout.hit_test({ 12.0f, 1.0f }).offset == 1u);
    REQUIRE(layout.hit_test({ 30.0f, 1.0f }).offset == 2u);
    const auto selected { layout.selection_rects(1u, 2u) };
    REQUIRE(selected.size() == 1u);
    REQUIRE(selected.front().x == 5.0f);
    REQUIRE(selected.front().width == 35.0f);

    // 접은 뒷줄의 탭은 그 줄의 처음에서 멈춤을 센다.
    const auto wrapped { luil::make_font_text_layout({ .text = u8"aaaa\tb c\td", .font_size = 10.0f, .width = 50.0f, .wrap = true }, font) };
    REQUIRE(wrapped.lines().size() == 2u);
    REQUIRE(wrapped.lines()[0].width == 45.0f);
    REQUIRE(wrapped.lines()[1].width == 45.0f);
}

TEST_CASE("A tab next to right-to-left text keeps the caret, hit test and glyphs together", "[ui][text][tab][bidi]")
{
    // 크기 10에서 글자는 5, 공백은 10이라 멈춤 간격은 40이다. 탭이 나눈 조각은 원문 차례로 왼쪽부터 서고, 조각 안의
    // 히브리 글자만 뒤집힌다. 탭 뒤 조각은 40과 80에서 시작한다.
    //  - 재배열은 shaping을 켠 구성에만 있다. 끈 구성은 원문 차례로 긋고 caret·hit test도 그 차례다.
    const SkFont font { distinct_advance_font(full_advance_box()) };
    const auto layout { luil::make_font_text_layout({ .text = u8"ab\t\u05D0\u05D1\tc", .font_size = 10.0f }, font) };
    if (luil::ui_text_shaping_enabled())
        REQUIRE(layout.backend() == luil::text_layout_backend::harfbuzz);
    const bool reordered { layout.backend() == luil::text_layout_backend::harfbuzz };
    REQUIRE(layout.size().width == 85.0f);

    // 원문의 글자 하나와 화면의 왼쪽 끝, 그 글자의 왼쪽·오른쪽 절반이 고르는 자리다.
    struct letter
    {
        std::size_t begin;
        std::size_t end;
        float left;
        std::size_t left_half;
        std::size_t right_half;
    };
    const std::vector<letter> letters {
        { 0u, 1u, 0.0f, 0u, 1u },
        { 1u, 2u, 5.0f, 1u, 2u },
        reordered ? letter { 3u, 5u, 45.0f, 5u, 3u } : letter { 3u, 5u, 40.0f, 3u, 5u },
        reordered ? letter { 5u, 7u, 40.0f, 7u, 5u } : letter { 5u, 7u, 45.0f, 5u, 7u },
        { 8u, 9u, 80.0f, 8u, 9u },
    };
    for (const letter& each : letters)
    {
        CAPTURE(each.begin);
        const auto selected { layout.selection_rects(each.begin, each.end) };
        REQUIRE(selected.size() == 1u);
        REQUIRE(selected.front().x == each.left);
        REQUIRE(selected.front().width == 5.0f);
        const int left { static_cast<int>(each.left) };
        REQUIRE(inked_columns(layout, each.begin, each.end) == std::pair<int, int> { left, left + 5 });
        REQUIRE(layout.hit_test({ each.left + 1.0f, 1.0f }).offset == each.left_half);
        REQUIRE(layout.hit_test({ each.left + 4.0f, 1.0f }).offset == each.right_half);
    }

    // 탭은 앞 조각의 끝에서 멈춤까지다.
    const auto first_tab { layout.selection_rects(2u, 3u) };
    REQUIRE(first_tab.size() == 1u);
    REQUIRE(first_tab.front().x == 10.0f);
    REQUIRE(first_tab.front().width == 30.0f);
    const auto second_tab { layout.selection_rects(7u, 8u) };
    REQUIRE(second_tab.size() == 1u);
    REQUIRE(second_tab.front().x == 50.0f);
    REQUIRE(second_tab.front().width == 30.0f);

    // 방향이 바뀌는 경계의 caret은 오른쪽에서 왼쪽 묶음 쪽에 선다.
    REQUIRE(layout.caret_rect(2u).x == 10.0f);
    REQUIRE(layout.caret_rect(3u).x == (reordered ? 50.0f : 40.0f));
    REQUIRE(layout.caret_rect(5u).x == 45.0f);
    REQUIRE(layout.caret_rect(7u).x == (reordered ? 40.0f : 50.0f));
    REQUIRE(layout.caret_rect(8u).x == 80.0f);

    // 탭의 양쪽 끝을 누르면 누른 쪽에 선 caret 자리를 고른다. 재배열하면 히브리 글자 쪽 끝의 자리가 원문 차례와 바뀐다.
    REQUIRE(layout.hit_test({ 12.0f, 1.0f }).offset == 2u);
    REQUIRE(layout.hit_test({ 38.0f, 1.0f }).offset == (reordered ? 7u : 3u));
    REQUIRE(layout.hit_test({ 52.0f, 1.0f }).offset == (reordered ? 3u : 7u));
    REQUIRE(layout.hit_test({ 78.0f, 1.0f }).offset == 8u);
}

TEST_CASE("A measured text area draws the text after a tab at the stop counted from the line start", "[ui][text-area][tab][raster]")
{
    // 측정기를 주입한 여러 줄 칸은 배치 없이 조각마다 긋는다. 둘째 줄의 "b\tc"는 구간이 갈라 줄 중간에서 시작한 조각이라,
    // 조각을 통째로 그으면 탭 멈춤이 조각의 처음에서 재여 "c"가 "a"의 폭만큼 밀린다.
    const SkFont font { distinct_advance_font(full_advance_box()) };
    luil::text_input_view view {};
    view.text = u8"c\nab\tc";
    luil::text_area_config config {};
    config.font_size = 10.0f;
    config.spans = std::make_shared<const std::vector<luil::text_span>>(std::vector<luil::text_span> { { 3u, 6u, luil::text_color_role::keyword } });
    auto memo { std::make_unique<luil::text_area_element>(luil::ui_element_id { luil::application_element_kind(0), u8"memo" }, std::move(view), std::move(config)) };
    const luil::text_measurer measurer { [&font](const std::u8string_view value, const float) { return luil::measure_text(value, font); } };
    memo->arrange({ .slot = { 0.0f, 0.0f, 200.0f, 100.0f }, .scale = 1.0f, .measurer = &measurer });
    const luil::ui_tree tree { std::move(memo) };
    luil::testing::raster_frame frame { 200, 100, luil::color_palette_for(luil::color_theme::dark), 1.0f };
    frame.set_typeface(font.refTypeface());
    frame.draw(tree, luil::interaction_snapshot {});

    // 줄 높이 15, 위 여백 5라 두 줄의 가운데는 y = 12와 27이다. 칸의 테두리를 빼고 잉크의 오른쪽 끝을 찾는다.
    const luil::ui_color blank { frame.pixel_at(150, 27) };
    const auto ink_end = [&frame, blank](const int y) {
        int end { 0 };
        for (int x { 3 }; x < 197; ++x)
            if (frame.pixel_at(x, y) != blank)
                end = x + 1;
        return end;
    };
    REQUIRE(ink_end(12) > 0);
    // 두 줄의 끝 글자는 모두 "c"다. 둘째 줄의 것은 줄의 처음에서 첫 멈춤(40)에 선다.
    REQUIRE(ink_end(27) - ink_end(12) == 40);
}

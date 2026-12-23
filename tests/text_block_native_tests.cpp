#include "luil/ui/text_block.h"

#include "host/font_registry.h"
#include "luil/ui/draw_primitives.h"
#include "luil/ui/text_layout.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkPaint.h"
#include "include/core/SkTypeface.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace {
    // 실제 UI 글꼴로 그리는 바탕이다. 배율 1이라 상자·돌려받은 자리가 그대로 픽셀이다.
    struct text_canvas
    {
        static constexpr SkColor background { SK_ColorWHITE };

        // canvas는 만들 때의 픽셀에 붙으므로 bitmap을 먼저 채운다.
        [[nodiscard]] static SkBitmap allocated()
        {
            SkBitmap bitmap {};
            bitmap.allocN32Pixels(400, 160);
            bitmap.eraseColor(background);
            return bitmap;
        }

        [[nodiscard]] luil::draw_context context()
        {
            return luil::draw_context { .canvas = canvas, .ui_typeface = typeface.get(), .code_typeface = typeface.get(), .palette = palette };
        }

        // `area` 안에서 바탕과 다른 픽셀이 선 가장 왼쪽·오른쪽 열이다.
        [[nodiscard]] std::optional<std::pair<int, int>> ink_columns(const luil::rect_f& area) const
        {
            std::optional<std::pair<int, int>> columns {};
            for (int y { static_cast<int>(area.y) }; y < static_cast<int>(area.y + area.height); ++y)
                for (int x { static_cast<int>(area.x) }; x < static_cast<int>(area.x + area.width); ++x)
                {
                    if (bitmap.getColor(x, y) == background)
                        continue;
                    if (columns.has_value() == false)
                        columns = std::pair { x, x };
                    columns->first = std::min(columns->first, x);
                    columns->second = std::max(columns->second, x);
                }
            return columns;
        }

        [[nodiscard]] int count(const SkColor color) const
        {
            int found { 0 };
            for (int y { 0 }; y < bitmap.height(); ++y)
                for (int x { 0 }; x < bitmap.width(); ++x)
                    found += bitmap.getColor(x, y) == color ? 1 : 0;
            return found;
        }

        sk_sp<SkTypeface> typeface { luil::configured_ui_typeface() };
        luil::ui_color_palette palette { luil::color_palette_for(luil::color_theme::light) };
        SkBitmap bitmap { allocated() };
        SkCanvas canvas { bitmap };
    };
}

TEST_CASE("A text block aligns its drawn width inside the box", "[ui][text-block][native]")
{
    const luil::rect_f box { 20.0f, 20.0f, 300.0f, 40.0f };
    const SkPaint ink { luil::solid_paint(SK_ColorBLACK) };
    for (const luil::text_align align : { luil::text_align::start, luil::text_align::center, luil::text_align::end })
    {
        text_canvas surface {};
        auto context { surface.context() };
        luil::text_block_style style { .font = { .size = 16.0f }, .align = align };
        const luil::rect_f drawn { luil::draw_text_block(context, u8"Hello 글자", box, style, ink) };
        const float width { luil::measure_text(u8"Hello 글자", luil::make_text_font(context, style.font)) };
        REQUIRE(width > 0.0f);
        REQUIRE(drawn.width == Catch::Approx(width));
        if (align == luil::text_align::start)
            REQUIRE(drawn.x == box.x);
        else if (align == luil::text_align::end)
            REQUIRE(drawn.x + drawn.width == Catch::Approx(box.x + box.width));
        else
            REQUIRE(drawn.x + drawn.width * 0.5f == Catch::Approx(box.x + box.width * 0.5f));

        // 글자는 돌려준 자리 안에 선다 (안티에일리어싱 한 픽셀을 둔다).
        const auto columns { surface.ink_columns({ 0.0f, 0.0f, 400.0f, 160.0f }) };
        REQUIRE(columns.has_value());
        REQUIRE(static_cast<float>(columns->first) >= drawn.x - 2.0f);
        REQUIRE(static_cast<float>(columns->second) <= drawn.x + drawn.width + 2.0f);
    }
}

TEST_CASE("A text block shortens a line that does not fit and stacks wrapped lines from the chosen edge", "[ui][text-block][native]")
{
    text_canvas surface {};
    auto context { surface.context() };
    const SkPaint ink { luil::solid_paint(SK_ColorBLACK) };
    const luil::text_block_style one_line { .font = { .size = 16.0f } };
    const luil::rect_f narrow { luil::draw_text_block(context, u8"a long sentence that cannot fit", { 10.0f, 10.0f, 80.0f, 30.0f }, one_line, ink) };
    REQUIRE(narrow.width <= 80.0f);
    REQUIRE(narrow.width > 0.0f);

    const luil::text_block_style wrapped { .font = { .size = 14.0f }, .vertical = luil::text_vertical_align::bottom, .wrap = true, .max_lines = 2 };
    const luil::rect_f box { 10.0f, 40.0f, 120.0f, 110.0f };
    const luil::rect_f drawn { luil::draw_text_block(context, u8"alpha beta gamma delta epsilon zeta eta theta", box, wrapped, ink) };
    REQUIRE(drawn.height == Catch::Approx(2.0f * luil::text_block_line_height(wrapped)));
    REQUIRE(drawn.y + drawn.height == Catch::Approx(box.y + box.height));
    REQUIRE(drawn.width <= box.width + 0.5f);
}

TEST_CASE("Measuring a text block agrees with drawing it, weights included", "[ui][text-block][native]")
{
    text_canvas surface {};
    auto context { surface.context() };
    for (const luil::font_weight weight : { luil::font_weight::light, luil::font_weight::regular, luil::font_weight::semibold, luil::font_weight::bold })
    {
        const luil::text_block_style style { .font = { .size = 15.0f, .weight = weight, .slant = weight == luil::font_weight::bold ? luil::font_slant::italic : luil::font_slant::upright } };
        // 배치는 문맥에 측정기가 없어 설정된 UI 글꼴로 잰다 — 그리기가 쓰는 글꼴과 같다.
        const luil::text_block_layout measured { luil::measure_text_block(luil::measure_context {}, u8"Measure 측정 Wide", style, 1000.0f) };
        const luil::rect_f drawn { luil::draw_text_block(context, u8"Measure 측정 Wide", { 0.0f, 0.0f, 1000.0f, 40.0f }, style, luil::solid_paint(SK_ColorBLACK)) };
        REQUIRE(measured.truncated == false);
        REQUIRE(measured.width == Catch::Approx(drawn.width));
    }
}

TEST_CASE("Drawing a text block without laid out lines wraps with the draw context policy", "[ui][text-block][native][wrap-policy]")
{
    // 배치한 줄 없이 그리는 길은 칸이 비면 그리기 문맥의 정책으로 접는다 (docs/wrap-policy-key-design.md). 글꼴이 있어야 폭이
    // 서므로 core가 아니라 여기서 견준다. 그린 자리의 높이가 줄 수 곱하기 줄 높이다.
    text_canvas surface {};
    const std::u8string_view text { u8"가나다라 마바사아 자차카타 파하가나 다라마바" };
    luil::text_block_style style { .font = { .size = 12.0f }, .vertical = luil::text_vertical_align::top, .wrap = true };
    // 일곱 음절 남짓이다. 어절 정책은 어절마다 한 줄이고 음절 정책은 어절 가운데서도 접는다.
    const float width { luil::measure_text(u8"가나다라 마바사", luil::make_text_font(surface.context(), style.font)) + 1.0f };
    luil::ui_style unicode_style { luil::default_ui_style() };
    unicode_style.text.wrap_policy = luil::text::line_break_policy::unicode;
    luil::ui_style words_style { luil::default_ui_style() };
    words_style.text.wrap_policy = luil::text::line_break_policy::hangul_words;
    const std::size_t unicode_lines { luil::measure_text_block(luil::measure_context { .style = &unicode_style }, text, style, width).lines.size() };
    const std::size_t words_lines { luil::measure_text_block(luil::measure_context { .style = &words_style }, text, style, width).lines.size() };
    REQUIRE(unicode_lines < words_lines);

    const auto drawn_lines = [&](const luil::text::line_break_policy policy, const luil::text_block_style& block) {
        auto context { surface.context() };
        context.wrap_policy = policy;
        const luil::rect_f drawn { luil::draw_text_block(context, text, { 0.0f, 0.0f, width, 150.0f }, block, luil::solid_paint(SK_ColorBLACK)) };
        return static_cast<std::size_t>(std::lround(drawn.height / luil::text_block_line_height(block)));
    };
    REQUIRE(drawn_lines(luil::text::line_break_policy::unicode, style) == unicode_lines);
    REQUIRE(drawn_lines(luil::text::line_break_policy::hangul_words, style) == words_lines);
    // 채우지 않은 그리기 문맥은 어절 정책이다.
    REQUIRE(surface.context().wrap_policy == luil::text::line_break_policy::hangul_words);
    // 적은 칸은 그리기 문맥보다 앞선다.
    style.line_break = luil::text::line_break_policy::hangul_words;
    REQUIRE(drawn_lines(luil::text::line_break_policy::unicode, style) == words_lines);
}

TEST_CASE("A text block halo rings the letters for text over a picture", "[ui][text-block][native]")
{
    const luil::rect_f box { 10.0f, 10.0f, 380.0f, 60.0f };
    const SkPaint ink { luil::solid_paint(SK_ColorWHITE) };
    luil::text_block_style style { .font = { .size = 28.0f, .weight = luil::font_weight::bold } };

    text_canvas plain {};
    plain.bitmap.eraseColor(SK_ColorGRAY);
    auto plain_context { plain.context() };
    static_cast<void>(luil::draw_text_block(plain_context, u8"Over a picture", box, style, ink));
    REQUIRE(plain.count(SK_ColorBLACK) == 0);

    text_canvas haloed {};
    haloed.bitmap.eraseColor(SK_ColorGRAY);
    auto haloed_context { haloed.context() };
    style.halo_color = luil::make_ui_color(0, 0, 0);
    style.halo_width = 2.0f;
    static_cast<void>(luil::draw_text_block(haloed_context, u8"Over a picture", box, style, ink));
    REQUIRE(haloed.count(SK_ColorBLACK) > 0);
    // 글자는 테두리 위에 얹힌다.
    REQUIRE(haloed.count(SK_ColorWHITE) > 0);
}

TEST_CASE("A wrapped line aligns without the space that hangs at its end", "[ui][text-block][native]")
{
    // 공백에서 접은 줄은 그 공백이 줄 끝에 매달리고 줄 폭에서 빠진다 (docs/line-break-design.md). 끝·가운데 정렬도 그 폭으로
    // 자리를 잡아야 글이 공백만큼 안쪽에 서지 않는다.
    const SkPaint ink { luil::solid_paint(SK_ColorBLACK) };
    const std::u8string_view text { u8"alpha beta" };
    for (const luil::text_align align : { luil::text_align::center, luil::text_align::end })
    {
        text_canvas surface {};
        auto context { surface.context() };
        const luil::text_block_style style { .font = { .size = 16.0f }, .align = align, .vertical = luil::text_vertical_align::top, .wrap = true };
        const SkFont font { luil::make_text_font(context, style.font) };
        const float word { luil::measure_text(u8"alpha", font) };
        // "alpha"는 들고 매단 공백까지는 들지 않는 폭이다. 옛 그리기는 공백까지 재서 첫 줄을 상자 왼쪽 밖에 세웠다.
        const float space { luil::measure_text(u8"alpha ", font) - word };
        REQUIRE(space > 1.0f);
        const luil::rect_f box { 40.0f, 10.0f, word + space * 0.5f, 120.0f };
        const luil::rect_f drawn { luil::draw_text_block(context, text, box, style, ink) };
        REQUIRE(drawn.height == Catch::Approx(2.0f * luil::text_block_line_height(style)));
        REQUIRE(drawn.x >= box.x - 0.01f);
        REQUIRE(drawn.x + drawn.width <= box.x + box.width + 0.01f);

        // 첫 줄의 글자가 상자의 끝(또는 가운데)에 맞춰 선다 — 공백 몫만큼 안쪽에 서지 않는다.
        const float line_height { luil::text_block_line_height(style) };
        const auto first { surface.ink_columns({ 0.0f, box.y, 400.0f, line_height }) };
        REQUIRE(first.has_value());
        REQUIRE(static_cast<float>(first->first) >= box.x - 2.0f);
        const float left { align == luil::text_align::end ? box.x + box.width - word : box.x + (box.width - word) * 0.5f };
        REQUIRE(static_cast<float>(first->first) >= left - 2.0f);
        REQUIRE(static_cast<float>(first->second) <= left + word + 2.0f);
        if (align == luil::text_align::end)
            REQUIRE(static_cast<float>(first->second) >= box.x + box.width - space * 0.5f - 2.0f);
    }
}

TEST_CASE("A long wrapped text block shapes its paragraph once and leaves the layout cache to others", "[ui][text-block][native][cache]")
{
    if (luil::ui_text_shaping_enabled() == false)
        SKIP("Text shaping is disabled");

    std::u8string text {};
    for (int index { 0 }; index < 60; ++index)
        text += u8"alpha beta 설정을 저장했습니다 ";
    const luil::text_block_style style { .font = { .size = 14.0f }, .vertical = luil::text_vertical_align::top, .wrap = true, .max_lines = 2 };
    luil::clear_text_layout_cache();
    const auto measured { luil::measure_text_block(luil::measure_context {}, text, style, 200.0f) };
    REQUIRE(measured.lines.size() == 2u);
    REQUIRE(measured.truncated);
    // 앞부분마다 배치를 지으면 항목 상한을 넘겨 다른 글의 배치를 밀어낸다.
    REQUIRE(luil::text_layout_cache_usage().entries == 1u);
    REQUIRE(luil::text_layout_cache_usage().misses == 1u);
    static_cast<void>(luil::measure_text_block(luil::measure_context {}, text, style, 200.0f));
    REQUIRE(luil::text_layout_cache_usage().misses == 1u);

    // 배치한 줄 없이 되풀이해 그려도 다시 접지 않는다.
    text_canvas surface {};
    auto context { surface.context() };
    const luil::rect_f box { 10.0f, 10.0f, 200.0f, 100.0f };
    static_cast<void>(luil::draw_text_block(context, text, box, style, luil::solid_paint(SK_ColorBLACK)));
    const auto drawn { luil::text_layout_cache_usage().misses };
    static_cast<void>(luil::draw_text_block(context, text, box, style, luil::solid_paint(SK_ColorBLACK)));
    REQUIRE(luil::text_layout_cache_usage().misses == drawn);
}

TEST_CASE("A shaped text block wraps like the measured one", "[ui][text-block][native][line-break]")
{
    const luil::measure_context shaped {};
    const luil::measure_context measured { .measurer = &luil::default_text_measurer() };
    for (const std::u8string_view text : {
             std::u8string_view { u8"alpha-beta gamma/delta 東京「大阪」です。 office   AVAVAV To We" },
             std::u8string_view { u8"설정을 저장했습니다\n그리고 다시 열었습니다\r\n\r\n가나다라마바사아자차카타파하" },
             std::u8string_view { u8"https://example.com/luil/docs/line-break-design.md?query=1,234.5&x=100" },
         })
        for (const std::size_t max_lines : { std::size_t { 0 }, std::size_t { 2 } })
            for (const float width : { 40.0f, 90.0f, 170.0f, 5000.0f, std::numeric_limits<float>::infinity() })
            {
                CAPTURE(max_lines, width);
                const luil::text_block_style style { .font = { .size = 14.0f }, .wrap = true, .max_lines = max_lines };
                const auto left { luil::measure_text_block(shaped, text, style, width) };
                const auto right { luil::measure_text_block(measured, text, style, width) };
                REQUIRE(left.lines.size() == right.lines.size());
                for (std::size_t index { 0 }; index < left.lines.size(); ++index)
                {
                    CHECK(left.lines[index].begin == right.lines[index].begin);
                    CHECK(left.lines[index].end == right.lines[index].end);
                }
                CHECK(left.truncated == right.truncated);
                CHECK(left.height == right.height);
                CHECK(left.width == Catch::Approx(right.width));
            }
}

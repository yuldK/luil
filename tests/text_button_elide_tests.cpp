#include "luil/theme/ui_theme.h"
#include "luil/ui/accessibility.h"
#include "luil/ui/dialog_elements.h"
#include "luil/ui/draw_primitives.h"
#include "luil/ui/text_block.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkFont.h"
#include "include/core/SkFontMetrics.h"
#include "include/core/SkPath.h"
#include "include/core/SkRect.h"
#include "include/core/SkRefCnt.h"
#include "include/core/SkTypeface.h"
#include "include/utils/SkCustomTypeface.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdlib>
#include <string>
#include <string_view>
#include <utility>

// 글자 버튼이 넘치는 글을 줄이는 쪽(`text_button_config::elide`)과 그 공통 경로(`elide_text_as`)다.
namespace {
    // 글자마다 0.5em 폭인 메모리 글꼴이다 (U+2026 `…`까지 담는다). 크기 10이면 한 글자 5px이다.
    //  - core test에는 OS 글꼴이 없어 폭을 재려면 글꼴을 직접 짓는다. 글자 값이 곧 글리프 번호다.
    [[nodiscard]] SkFont fixed_font()
    {
        SkCustomTypefaceBuilder builder {};
        SkFontMetrics metrics {};
        metrics.fAscent = -0.8f;
        metrics.fDescent = 0.2f;
        builder.setMetrics(metrics);
        for (SkGlyphID glyph { 0 }; glyph <= 0x2026; ++glyph)
            builder.setGlyph(glyph, 0.5f, SkPath {});
        return SkFont { builder.detach(), 10.0f };
    }

    [[nodiscard]] bool starts_with(const std::u8string_view text, const std::u8string_view head)
    {
        return text.substr(0, head.size()) == head;
    }

    [[nodiscard]] bool ends_with(const std::u8string_view text, const std::u8string_view tail)
    {
        return text.size() >= tail.size() && text.substr(text.size() - tail.size()) == tail;
    }

    // 글자마다 같은 높은 직사각형이고 `…`(U+2026)만 낮은 직사각형인 메모리 글꼴이다. 한 글자 0.5em이다.
    //  - 그린 그림에서 줄임표가 선 칸을 높이로 가려낸다. 글자가 모두 같은 모양이면 앞을 줄인 그림과 끝을 줄인 그림이 같다.
    //  - 크기 20이면 한 칸 10px이고, 칸의 양옆 2px은 비어 있다. 높은 글자는 14px, `…`는 4px이다.
    [[nodiscard]] sk_sp<SkTypeface> block_typeface()
    {
        SkFontMetrics metrics {};
        metrics.fAscent = -0.8f;
        metrics.fDescent = 0.2f;
        const SkPath tall { SkPath::Rect(SkRect::MakeLTRB(0.1f, -0.7f, 0.4f, 0.0f)) };
        const SkPath low { SkPath::Rect(SkRect::MakeLTRB(0.1f, -0.2f, 0.4f, 0.0f)) };
        SkCustomTypefaceBuilder builder {};
        builder.setMetrics(metrics);
        for (SkGlyphID glyph { 0 }; glyph < 0x2026; ++glyph)
            builder.setGlyph(glyph, 0.5f, tall);
        builder.setGlyph(0x2026, 0.5f, low);
        return builder.detach();
    }

    constexpr luil::ui_color marker { luil::make_ui_color(255, 0, 0) };
    constexpr int picture_width { 260 };
    constexpr int picture_height { 28 };

    [[nodiscard]] bool marked(const SkColor color) noexcept
    {
        return SkColorGetR(color) > 200 && SkColorGetG(color) < 90 && SkColorGetB(color) < 90;
    }

    // 글자 크기 20의 단추를 `slot`에 놓고 흰 그림에 그린다. 글자는 표시 색(빨강), 바탕은 흰색이다.
    //  - 그림은 단추보다 넓다. 줄이지 않은 글은 단추 오른쪽 밖에 표시 색을 남긴다.
    [[nodiscard]] SkBitmap render_button(luil::text_button_config config, const luil::rect_f& slot, SkTypeface* const typeface)
    {
        config.fill = [](const luil::ui_color_palette&) { return luil::make_ui_color(255, 255, 255); };
        config.label_color = [](const luil::ui_color_palette&) { return marker; };
        config.font_size = 20.0f;
        luil::text_button_element button { luil::ui_element_id { luil::application_element_kind(0), u8"open" }, std::move(config) };
        button.arrange({ .slot = slot, .scale = 1.0f });
        SkBitmap bitmap {};
        bitmap.allocN32Pixels(picture_width, picture_height);
        SkCanvas canvas { bitmap };
        canvas.clear(SK_ColorWHITE);
        const luil::ui_color_palette palette { luil::color_palette_for(luil::color_theme::light) };
        luil::draw_context draw { .canvas = canvas, .ui_typeface = typeface, .palette = palette, .scale = 1.0f };
        button.draw(draw, {});
        return bitmap;
    }

    // 표시 색이 선 가장 왼쪽·오른쪽 열이다. 없으면 `right`가 -1이다.
    struct ink_span
    {
        int left { picture_width };
        int right { -1 };
    };

    [[nodiscard]] ink_span ink_of(const SkBitmap& bitmap)
    {
        ink_span span {};
        for (int y { 0 }; y < bitmap.height(); ++y)
            for (int x { 0 }; x < bitmap.width(); ++x)
                if (marked(bitmap.getColor(x, y)))
                {
                    span.left = std::min(span.left, x);
                    span.right = std::max(span.right, x);
                }
        return span;
    }

    // 열 [left, right)에서 표시 색이 선 가장 윗줄이다. 없으면 -1이다.
    [[nodiscard]] int ink_top(const SkBitmap& bitmap, const int left, const int right)
    {
        for (int y { 0 }; y < bitmap.height(); ++y)
            for (int x { left }; x < right; ++x)
                if (marked(bitmap.getColor(x, y)))
                    return y;
        return -1;
    }
}

TEST_CASE("Elide text chooses the side to shorten", "[ui][text][text-button-elide]")
{
    const SkFont font { fixed_font() };
    const std::u8string_view path { u8"C:/work/reports/2026/summary.txt" };
    REQUIRE(luil::measure_text(path, font) == 160.0f);

    const std::u8string end { luil::elide_text_as(path, 60.0f, font, luil::text_elide::end) };
    const std::u8string middle { luil::elide_text_as(path, 60.0f, font, luil::text_elide::middle) };
    const std::u8string start { luil::elide_text_as(path, 60.0f, font, luil::text_elide::start) };
    for (const std::u8string& elided : { end, middle, start })
    {
        REQUIRE(luil::measure_text(elided, font) <= 60.0f);
        REQUIRE(elided.find(u8"…") != std::u8string::npos);
    }
    // 끝을 줄이면 앞이, 앞을 줄이면 파일 이름이, 가운데를 줄이면 양 끝이 남는다.
    REQUIRE(starts_with(end, u8"C:/work"));
    REQUIRE(ends_with(end, u8"…"));
    REQUIRE(starts_with(start, u8"…"));
    REQUIRE(ends_with(start, u8"summary.txt"));
    REQUIRE(starts_with(middle, u8"C:/"));
    REQUIRE(ends_with(middle, u8".txt"));
    // 들어가면 그대로다.
    REQUIRE(luil::elide_text_as(u8"short", 60.0f, font, luil::text_elide::start) == u8"short");
    // 끝 줄이기는 지금까지의 `elide_text`와 같다.
    REQUIRE(end == luil::elide_text(path, 60.0f, font));
}

TEST_CASE("A text button elides at the end by default and keeps its full access name", "[ui][text-button][text-button-elide]")
{
    REQUIRE(luil::text_button_config {}.elide == luil::text_elide::end);
    const luil::text_button_element button { luil::ui_element_id { luil::application_element_kind(0), u8"open" },
        luil::text_button_config { .text = u8"C:/work/reports/2026/summary.txt", .elide = luil::text_elide::start }
    };
    // 화면은 줄여도 보조 기술에는 온전한 글이다.
    REQUIRE(luil::access_info_of(button).name == u8"C:/work/reports/2026/summary.txt");

    // 그림으로 본다. 스무 글자(200px)를 (20, 0)에서 폭 64인 단추에 그리면 여섯 칸(60px)만 들어간다.
    const sk_sp<SkTypeface> face { block_typeface() };
    const std::u8string text { u8"abcdefghijklmnopqrst" };
    const luil::rect_f narrow { 20.0f, 0.0f, 64.0f, 28.0f };
    const auto cell_top = [](const SkBitmap& bitmap, const int cell) { return ink_top(bitmap, 20 + cell * 10, 30 + cell * 10); };

    // 넓은 자리에서는 줄이지 않는다. 스무 칸이 모두 그려지고 글자의 윗줄이 `tall`이다.
    const SkBitmap whole { render_button({ .text = text }, { 0.0f, 0.0f, 240.0f, 28.0f }, face.get()) };
    const ink_span whole_ink { ink_of(whole) };
    REQUIRE(whole_ink.right - whole_ink.left > 190);
    const int tall { ink_top(whole, 0, picture_width) };
    REQUIRE(tall >= 0);

    // 줄임표가 선 칸은 `…`의 낮은 글리프라 윗줄이 글자보다 한참 아래다.
    const auto ellipsis_at = [&](const SkBitmap& bitmap, const int cell) { return cell_top(bitmap, cell) > tall + 5; };
    const auto letter_at = [&](const SkBitmap& bitmap, const int cell) { return std::abs(cell_top(bitmap, cell) - tall) <= 1; };
    // 좁은 자리의 그림은 여섯 칸을 채우고 단추(20~84) 밖으로 넘치지 않는다.
    const auto fits = [](const SkBitmap& bitmap) {
        const ink_span ink { ink_of(bitmap) };
        return ink.left >= 20 && ink.left < 30 && ink.right >= 70 && ink.right < 84;
    };

    // 기본은 끝을 줄인다: 앞 다섯 글자와 `…`다.
    const SkBitmap end { render_button({ .text = text }, narrow, face.get()) };
    REQUIRE(fits(end));
    for (int cell { 0 }; cell < 5; ++cell)
        REQUIRE(letter_at(end, cell));
    REQUIRE(ellipsis_at(end, 5));

    // 앞을 줄이면 `…`가 맨 앞 칸에 서고 뒤 다섯 글자가 남는다.
    const SkBitmap start { render_button({ .text = text, .elide = luil::text_elide::start }, narrow, face.get()) };
    REQUIRE(fits(start));
    REQUIRE(ellipsis_at(start, 0));
    for (int cell { 1 }; cell < 6; ++cell)
        REQUIRE(letter_at(start, cell));

    // 가운데를 줄이면 앞 세 글자, `…`, 뒤 두 글자다.
    const SkBitmap middle { render_button({ .text = text, .elide = luil::text_elide::middle }, narrow, face.get()) };
    REQUIRE(fits(middle));
    REQUIRE(ellipsis_at(middle, 3));
    for (const int cell : { 0, 1, 2, 4, 5 })
        REQUIRE(letter_at(middle, cell));
}

TEST_CASE("A text button places its content at the start, the center or the end", "[ui][text-button][text-button-elide]")
{
    const sk_sp<SkTypeface> face { block_typeface() };
    // 네 글자(40px)를 (20, 0)에서 폭 200인 단추에 안쪽 여백 16으로 그린다.
    const auto ink_for = [&](const luil::text_button_content_align align) {
        luil::text_button_config config { .text = u8"abcd" };
        config.padding = 16.0f;
        config.content_align = align;
        return ink_of(render_button(std::move(config), { 20.0f, 0.0f, 200.0f, 28.0f }, face.get()));
    };
    const ink_span start { ink_for(luil::text_button_content_align::start) };
    const ink_span center { ink_for(luil::text_button_content_align::center) };
    const ink_span end { ink_for(luil::text_button_content_align::end) };

    // 같은 글이 같은 폭으로 그려지고 자리만 왼쪽에서 오른쪽으로 옮겨 간다.
    REQUIRE(start.right > start.left);
    REQUIRE(start.right - start.left > 30);
    REQUIRE(std::abs((center.right - center.left) - (start.right - start.left)) <= 1);
    REQUIRE(std::abs((end.right - end.left) - (start.right - start.left)) <= 1);
    REQUIRE(start.left < center.left);
    REQUIRE(center.left < end.left);

    // 단추는 20에서 219까지다. 글자 칸의 옆 빈 자리 2px까지 쳐서 왼쪽·오른쪽 틈을 잰다.
    const auto left_gap = [](const ink_span& ink) { return ink.left - 20; };
    const auto right_gap = [](const ink_span& ink) { return 219 - ink.right; };
    // `start`는 왼쪽 안쪽 여백에서 시작하고 `end`는 오른쪽 안쪽 여백에서 끝난다.
    REQUIRE(std::abs(left_gap(start) - 18) <= 1);
    REQUIRE(std::abs(right_gap(end) - 18) <= 1);
    // `center`는 양옆 틈이 같다.
    REQUIRE(std::abs(left_gap(center) - right_gap(center)) <= 1);
    REQUIRE(left_gap(center) > 60);
}

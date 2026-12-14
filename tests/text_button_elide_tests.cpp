#include "luil/ui/accessibility.h"
#include "luil/ui/dialog_elements.h"
#include "luil/ui/draw_primitives.h"
#include "luil/ui/text_block.h"

#include "include/core/SkFont.h"
#include "include/core/SkFontMetrics.h"
#include "include/core/SkPath.h"
#include "include/utils/SkCustomTypeface.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>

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
}

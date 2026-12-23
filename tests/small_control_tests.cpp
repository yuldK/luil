#include "desktop_controls.h"

#include "luil/ui/badge_element.h"
#include "luil/ui/check_element.h"
#include "luil/ui/dialog_elements.h"

#include "luil/theme/ui_theme.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkFontMetrics.h"
#include "include/core/SkPath.h"
#include "include/core/SkRect.h"
#include "include/core/SkRefCnt.h"
#include "include/core/SkTypeface.h"
#include "include/utils/SkCustomTypeface.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string_view>

namespace {
    using luil_test::desktop_metrics;
    using luil_test::desktop_slot;

    // 글 한 바이트가 글자 크기의 절반 폭이다 (12px에서 6, 10px에서 5).
    const luil::text_measurer half_width { [](const std::u8string_view text, const float pixel_size) { return static_cast<float>(text.size()) * pixel_size * 0.5f; } };
    const luil::measure_context context { .scale = 1.0f, .measurer = &half_width };

    constexpr luil::ui_color marker { luil::make_ui_color(255, 0, 0) };

    // 빨강(표시 색) 픽셀이 차지한 상자다.
    struct ink_box
    {
        int left { 1000 };
        int top { 1000 };
        int right { -1 };
        int bottom { -1 };
        int count { 0 };
    };

    [[nodiscard]] bool marked(const SkColor color) noexcept
    {
        return SkColorGetR(color) > 200 && SkColorGetG(color) < 90 && SkColorGetB(color) < 90;
    }

    // `typeface`는 글을 그릴 UI 글꼴이다. 비면 글은 그려지지 않는다 — core test에는 OS 글꼴이 없다.
    template<typename Element>
    [[nodiscard]] SkBitmap render(const Element& element, const int width, const int height, luil::ui_color_palette palette, SkTypeface* const typeface = nullptr)
    {
        SkBitmap bitmap {};
        bitmap.allocN32Pixels(width, height);
        SkCanvas canvas { bitmap };
        canvas.clear(SK_ColorWHITE);
        luil::draw_context draw { .canvas = canvas, .ui_typeface = typeface, .palette = palette, .scale = 1.0f };
        element.draw(draw, {});
        return bitmap;
    }

    // 글자마다 같은 직사각형인 메모리 글꼴이다 (ASCII, 한 글자 0.5em). 글자색이 실제로 칠해졌는지 픽셀로 본다.
    //  - 사용자 typeface는 글자 값이 곧 글리프 번호다.
    [[nodiscard]] sk_sp<SkTypeface> block_typeface()
    {
        SkFontMetrics metrics {};
        metrics.fAscent = -0.8f;
        metrics.fDescent = 0.2f;
        const SkPath block { SkPath::Rect(SkRect::MakeLTRB(0.1f, -0.7f, 0.45f, 0.0f)) };
        SkCustomTypefaceBuilder builder {};
        builder.setMetrics(metrics);
        for (SkGlyphID glyph { 0 }; glyph < 128; ++glyph)
            builder.setGlyph(glyph, 0.5f, block);
        return builder.detach();
    }

    // 40×18 자리에 그린 배지에서 표시 색 픽셀의 수다. `text`는 테가 닿지 않는 안쪽 글 자리, `border`는 그 밖이다.
    struct badge_ink
    {
        int border { 0 };
        int text { 0 };
    };

    [[nodiscard]] badge_ink badge_ink_of(const luil::badge_config& config, SkTypeface* const typeface)
    {
        luil::badge_element badge { {}, config };
        badge.arrange({ .slot = { 0.0f, 0.0f, 40.0f, 18.0f }, .scale = 1.0f });
        const SkBitmap bitmap { render(badge, 40, 18, luil::color_palette_for(luil::color_theme::light), typeface) };
        badge_ink ink {};
        for (int y { 0 }; y < bitmap.height(); ++y)
            for (int x { 0 }; x < bitmap.width(); ++x)
            {
                if (marked(bitmap.getColor(x, y)) == false)
                    continue;
                // 테는 맨 위·아래 줄과 둥근 양 끝에만 선다. 안쪽 여백(6)부터의 가운데 줄들에는 글만 선다.
                if (x >= 6 && x < 34 && y >= 3 && y < 15)
                    ++ink.text;
                else
                    ++ink.border;
            }
        return ink;
    }

    [[nodiscard]] ink_box ink_of(const SkBitmap& bitmap)
    {
        ink_box box {};
        for (int y { 0 }; y < bitmap.height(); ++y)
            for (int x { 0 }; x < bitmap.width(); ++x)
                if (marked(bitmap.getColor(x, y)))
                {
                    box.left = std::min(box.left, x);
                    box.right = std::max(box.right, x);
                    box.top = std::min(box.top, y);
                    box.bottom = std::max(box.bottom, y);
                    ++box.count;
                }
        return box;
    }

    [[nodiscard]] luil::ui_color_palette red_accent()
    {
        luil::ui_color_palette palette { luil::color_palette_for(luil::color_theme::light) };
        palette.accent = marker;
        return palette;
    }
}

TEST_CASE("A text button sizes from its font, glyph, padding, minimum and trailing text", "[ui][text-button][small-control]")
{
    // 기본: "Save"(24) + 여백 12·12 = 48이 최소 64 밑이다.
    luil::text_button_config save { .text = u8"Save" };
    REQUIRE(luil::text_button_element { {}, save }.preferred_size(context, 999.0f)->width == 64.0f);

    // 글 10px(20), 여백 4, 최소 0.
    luil::text_button_config dense { save };
    dense.font_size = 10.0f;
    dense.padding = 4.0f;
    dense.minimum_width = 0.0f;
    REQUIRE(luil::text_button_element { {}, dense }.preferred_size(context, 999.0f)->width == 28.0f);
    // 아이콘 12와 간격 6이 더해진다.
    dense.glyph = 0xEA60;
    dense.glyph_size = 12.0f;
    REQUIRE(luil::text_button_element::icon_width_for(dense) == 18.0f);
    REQUIRE(luil::text_button_element { {}, dense }.preferred_size(context, 999.0f)->width == 46.0f);
    // 꼬리 글 "Ctrl+S"(30)와 간격 12.
    dense.trailing_text = u8"Ctrl+S";
    const luil::text_button_element shortcut { { luil::application_element_kind(0), u8"save" }, dense };
    REQUIRE(shortcut.preferred_size(context, 999.0f)->width == 88.0f);
    // 꼬리 글은 접근 이름에 들지 않는다.
    REQUIRE(shortcut.accessibility().name == u8"Save");

    // 음수·NaN은 기본값이다.
    luil::text_button_config fallback { save };
    fallback.padding = -3.0f;
    fallback.minimum_width = -1.0f;
    fallback.font_size = -2.0f;
    REQUIRE(luil::text_button_element { {}, fallback }.preferred_size(context, 999.0f)->width == 64.0f);
}

TEST_CASE("A smaller check box sizes and draws from its box size", "[ui][check][small-control]")
{
    luil::check_config config {};
    config.checked = true;
    config.box_size = 12.0f;
    REQUIRE(luil::check_element::indicator_width_for(config, desktop_metrics()) == 12.0f);
    REQUIRE(luil::check_element { config }.preferred_size(context, 999.0f)->width == 4.0f + 12.0f + 4.0f);

    luil::check_element box { config };
    box.arrange({ .slot = { 0.0f, 0.0f, 40.0f, 24.0f }, .scale = 1.0f, .metrics = &desktop_metrics() });
    const ink_box filled { ink_of(render(box, 40, 24, red_accent())) };
    // 상자는 (4, 6)에서 12×12다. 체크 표시가 상자 밖으로 나가지 않는다.
    REQUIRE(filled.left >= 4);
    REQUIRE(filled.right <= 15);
    REQUIRE(filled.top >= 6);
    REQUIRE(filled.bottom <= 17);
    REQUIRE(filled.right - filled.left >= 10);

    // 기본 크기는 그대로 14다.
    REQUIRE(luil::check_element::indicator_width_for(luil::check_config {}, desktop_metrics()) == luil::check_box_size);
    // 라디오도 같은 크기를 쓴다.
    luil::check_config radio { config };
    radio.style = luil::check_style::radio;
    REQUIRE(luil::check_element::indicator_width_for(radio, desktop_metrics()) == 12.0f);
}

TEST_CASE("A check box corner radius can square or round the box", "[ui][check][small-control]")
{
    const auto corner_marked = [](const float radius) {
        luil::check_config config {};
        config.checked = true;
        config.corner_radius = radius;
        luil::check_element box { config };
        box.arrange({ .slot = { 0.0f, 0.0f, 40.0f, 24.0f }, .scale = 1.0f, .metrics = &desktop_metrics() });
        const SkBitmap bitmap { render(box, 40, 24, red_accent()) };
        // 상자 (4, 5) 14×14의 왼쪽 위 모서리 픽셀이다.
        return marked(bitmap.getColor(4, 5));
    };
    REQUIRE(corner_marked(0.0f));
    REQUIRE_FALSE(corner_marked(-1.0f));
    // 큰 값은 한 변의 절반으로 다듬는다 — 원이 되어도 상자 밖으로 나가지 않는다.
    REQUIRE_FALSE(corner_marked(100.0f));
}

TEST_CASE("A toggle chip counts its lead glyph and swatch and keeps its width across states", "[ui][check][chip][small-control]")
{
    luil::check_config chip {};
    chip.style = luil::check_style::toggle_chip;
    chip.label = u8"Bug";
    // 10 + 체크 12 + 6 + "Bug" 18 + 12.
    REQUIRE(luil::check_element { chip }.preferred_size(context, 999.0f)->width == 58.0f);
    chip.chip_swatch = [](const luil::ui_color_palette&) { return marker; };
    REQUIRE(luil::check_element { chip }.preferred_size(context, 999.0f)->width == 58.0f + 8.0f + 6.0f);
    chip.chip_glyph = 0xEA60;
    REQUIRE(luil::check_element { chip }.preferred_size(context, 999.0f)->width == 58.0f + 14.0f + 20.0f);
    chip.checked = true;
    REQUIRE(luil::check_element { chip }.preferred_size(context, 999.0f)->width == 58.0f + 14.0f + 20.0f);

    // 켠 칩의 색 견본은 체크 자리 뒤(28)에서 8폭이다. 끈 칩에서도 그려진다.
    chip.chip_glyph = 0;
    luil::check_element on { chip };
    on.arrange({ .slot = { 0.0f, 0.0f, 72.0f, 28.0f }, .scale = 1.0f });
    const ink_box swatch { ink_of(render(on, 72, 28, luil::color_palette_for(luil::color_theme::light))) };
    REQUIRE(swatch.count > 0);
    REQUIRE(swatch.left >= 28);
    REQUIRE(swatch.right <= 36);
    chip.checked = false;
    luil::check_element off { chip };
    off.arrange({ .slot = { 0.0f, 0.0f, 72.0f, 28.0f }, .scale = 1.0f });
    REQUIRE(ink_of(render(off, 72, 28, luil::color_palette_for(luil::color_theme::light))).count > 0);
}

TEST_CASE("A neutral badge takes a category color on its border and text", "[ui][badge][small-control]")
{
    // 설정은 literal로 남는다 — 높이가 상수식이다.
    STATIC_REQUIRE(luil::badge_element::height_for(luil::badge_config {}) == 18.0f);

    const sk_sp<SkTypeface> face { block_typeface() };

    // 글이 있는 범주 배지는 테와 글자가 둘 다 범주 색이다.
    luil::badge_config tag { .text = u8"ab" };
    tag.tone_color = [](const luil::ui_color_palette&) { return marker; };
    const badge_ink categorized { badge_ink_of(tag, face.get()) };
    REQUIRE(categorized.border > 0);
    REQUIRE(categorized.text > 0);

    // 글을 비우면 테만 남는다. 글 자리의 범주 색은 테가 아니라 글자의 것이다.
    luil::badge_config empty { tag };
    empty.text.clear();
    const badge_ink outline { badge_ink_of(empty, face.get()) };
    REQUIRE(outline.border > 0);
    REQUIRE(outline.text == 0);

    // 선택자를 비우면 지금의 중립 배지다. 같은 글도 팔레트의 글자색이다.
    const badge_ink plain { badge_ink_of(luil::badge_config { .text = u8"ab" }, face.get()) };
    REQUIRE(plain.border == 0);
    REQUIRE(plain.text == 0);

    // 심각도 tone에는 입히지 않는다. 테도 글자도 tone의 색이다.
    luil::badge_config warning { tag };
    warning.tone = luil::badge_tone::warning;
    const badge_ink severe { badge_ink_of(warning, face.get()) };
    REQUIRE(severe.border == 0);
    REQUIRE(severe.text == 0);
}

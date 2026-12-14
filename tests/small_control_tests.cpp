#include "luil/ui/badge_element.h"
#include "luil/ui/check_element.h"
#include "luil/ui/dialog_elements.h"

#include "luil/theme/ui_theme.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string_view>

namespace {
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

    template<typename Element>
    [[nodiscard]] SkBitmap render(const Element& element, const int width, const int height, luil::ui_color_palette palette)
    {
        SkBitmap bitmap {};
        bitmap.allocN32Pixels(width, height);
        SkCanvas canvas { bitmap };
        canvas.clear(SK_ColorWHITE);
        luil::draw_context draw { .canvas = canvas, .palette = palette, .scale = 1.0f };
        element.draw(draw, {});
        return bitmap;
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
    REQUIRE(luil::check_element::indicator_width_for(config) == 12.0f);
    REQUIRE(luil::check_element { config }.preferred_size(context, 999.0f)->width == 4.0f + 12.0f + 4.0f);

    luil::check_element box { config };
    box.arrange({ .slot = { 0.0f, 0.0f, 40.0f, 24.0f }, .scale = 1.0f });
    const ink_box filled { ink_of(render(box, 40, 24, red_accent())) };
    // 상자는 (4, 6)에서 12×12다. 체크 표시가 상자 밖으로 나가지 않는다.
    REQUIRE(filled.left >= 4);
    REQUIRE(filled.right <= 15);
    REQUIRE(filled.top >= 6);
    REQUIRE(filled.bottom <= 17);
    REQUIRE(filled.right - filled.left >= 10);

    // 기본 크기는 그대로 14다.
    REQUIRE(luil::check_element::indicator_width_for(luil::check_config {}) == luil::check_box_size);
    // 라디오도 같은 크기를 쓴다.
    luil::check_config radio { config };
    radio.style = luil::check_style::radio;
    REQUIRE(luil::check_element::indicator_width_for(radio) == 12.0f);
}

TEST_CASE("A check box corner radius can square or round the box", "[ui][check][small-control]")
{
    const auto corner_marked = [](const float radius) {
        luil::check_config config {};
        config.checked = true;
        config.corner_radius = radius;
        luil::check_element box { config };
        box.arrange({ .slot = { 0.0f, 0.0f, 40.0f, 24.0f }, .scale = 1.0f });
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

    luil::badge_config tag { .text = u8"" };
    tag.tone_color = [](const luil::ui_color_palette&) { return marker; };
    luil::badge_element categorized { {}, tag };
    categorized.arrange({ .slot = { 0.0f, 0.0f, 40.0f, 18.0f }, .scale = 1.0f });
    REQUIRE(ink_of(render(categorized, 40, 18, luil::color_palette_for(luil::color_theme::light))).count > 0);

    // 비우면 지금의 중립 배지다.
    luil::badge_element plain { {}, luil::badge_config {} };
    plain.arrange({ .slot = { 0.0f, 0.0f, 40.0f, 18.0f }, .scale = 1.0f });
    REQUIRE(ink_of(render(plain, 40, 18, luil::color_palette_for(luil::color_theme::light))).count == 0);

    // 심각도 tone에는 입히지 않는다.
    luil::badge_config warning { tag };
    warning.tone = luil::badge_tone::warning;
    luil::badge_element severe { {}, warning };
    severe.arrange({ .slot = { 0.0f, 0.0f, 40.0f, 18.0f }, .scale = 1.0f });
    REQUIRE(ink_of(render(severe, 40, 18, luil::color_palette_for(luil::color_theme::light))).count == 0);
}

// 글꼴을 싣는 raster다. codicon 글꼴을 읽는 길이 platform 자산이라 Windows test 묶음에 둔다 (glyph_element_tests.cpp와 같다).
#include "luil/ui/dialog_elements.h"

#include "luil/generated/codicons.h"
#include "luil/text/fonts.h"
#include "luil/theme/ui_theme.h"

#include "host/font_registry.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkTypeface.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>

namespace {
    // 제목은 파랑, 글리프는 빨강으로 그려 두 잉크를 가른다.
    struct inks
    {
        int title_left { 100000 };
        int title_pixels { 0 };
        int glyph_left { 100000 };
        int glyph_right { -1 };
        int glyph_top { 100000 };
        int glyph_bottom { -1 };
        int glyph_pixels { 0 };
    };

    [[nodiscard]] inks render_caption(const char32_t glyph, const float scale)
    {
        const sk_sp<SkTypeface> ui { luil::configured_ui_typeface() };
        REQUIRE(ui != nullptr);
        const sk_sp<SkTypeface> codicons { luil::load_codicon_typeface() };
        REQUIRE(codicons != nullptr);
        luil::dialog_caption_config config {};
        config.title = u8"Settings";
        config.glyph = glyph;
        config.glyph_color = [](const luil::ui_color_palette& palette) { return palette.accent; };
        luil::dialog_caption_element caption { std::move(config) };
        caption.arrange({ .slot = { 0.0f, 0.0f, 300.0f * scale, 34.0f * scale }, .scale = scale });

        const int width { static_cast<int>(std::ceil(300.0f * scale)) };
        const int height { static_cast<int>(std::ceil(34.0f * scale)) };
        SkBitmap bitmap {};
        bitmap.allocN32Pixels(width, height);
        SkCanvas canvas { bitmap };
        canvas.clear(SK_ColorWHITE);
        luil::ui_color_palette palette { luil::color_palette_for(luil::color_theme::light) };
        palette.primary_foreground = luil::make_ui_color(0, 0, 255);
        palette.accent = luil::make_ui_color(255, 0, 0);
        luil::draw_context context { .canvas = canvas, .codicon_typeface = codicons.get(), .ui_typeface = ui.get(), .palette = palette, .scale = scale };
        caption.draw(context, {});

        inks found {};
        // 아래 구분선은 세지 않는다.
        for (int y { 0 }; y < height - static_cast<int>(std::ceil(scale)); ++y)
        {
            for (int x { 0 }; x < width; ++x)
            {
                const SkColor color { bitmap.getColor(x, y) };
                const int red { static_cast<int>(SkColorGetR(color)) };
                const int green { static_cast<int>(SkColorGetG(color)) };
                const int blue { static_cast<int>(SkColorGetB(color)) };
                if (green > 200)
                    continue;
                if (blue > red + 40)
                {
                    found.title_left = std::min(found.title_left, x);
                    ++found.title_pixels;
                }
                else if (red > blue + 40)
                {
                    found.glyph_left = std::min(found.glyph_left, x);
                    found.glyph_right = std::max(found.glyph_right, x);
                    found.glyph_top = std::min(found.glyph_top, y);
                    found.glyph_bottom = std::max(found.glyph_bottom, y);
                    ++found.glyph_pixels;
                }
            }
        }
        return found;
    }
}

TEST_CASE("A dialog caption glyph sits before the title and pushes the title", "[ui][dialog][caption-glyph][raster]")
{
    for (const float scale : { 1.0f, 1.5f, 2.0f })
    {
        CAPTURE(scale);
        // 글리프가 없으면 제목이 14에서 시작하고 빨간 잉크가 없다.
        const inks plain { render_caption(0, scale) };
        REQUIRE(plain.glyph_pixels == 0);
        REQUIRE(plain.title_pixels > 0);
        REQUIRE(plain.title_left < static_cast<int>(std::ceil(22.0f * scale)));

        const inks with_glyph { render_caption(luil::codicons::icon_settings_gear, scale) };
        REQUIRE(with_glyph.glyph_pixels > 0);
        // 글리프는 14..30 칸 안이고 캡션의 세로 가운데에 선다.
        REQUIRE(with_glyph.glyph_left >= static_cast<int>(std::floor(14.0f * scale)) - 1);
        REQUIRE(with_glyph.glyph_right <= static_cast<int>(std::ceil(30.0f * scale)));
        const float middle { (static_cast<float>(with_glyph.glyph_top) + static_cast<float>(with_glyph.glyph_bottom) + 1.0f) / 2.0f };
        REQUIRE(middle == Catch::Approx(17.0f * scale).margin(1.0f * scale));
        // 제목은 칸(16)과 간격(8)만큼 밀려 글리프와 겹치지 않는다.
        REQUIRE(with_glyph.title_left >= static_cast<int>(std::floor(38.0f * scale)) - 1);
        REQUIRE(with_glyph.title_left > with_glyph.glyph_right);
        REQUIRE(with_glyph.title_left - plain.title_left == Catch::Approx(24.0f * scale).margin(1.0f));
    }
}

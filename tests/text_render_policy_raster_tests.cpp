// 글꼴을 싣는 raster다. codicon 글꼴을 읽는 길이 platform 자산이라 Windows test 묶음에 둔다 (glyph_element_tests.cpp와 같다).
#include "luil/ui/draw_primitives.h"

#include "luil/generated/codicons.h"
#include "luil/text/fonts.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkFont.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSurface.h"
#include "include/core/SkSurfaceProps.h"
#include "include/core/SkTypeface.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace {
    // 정책과 platform 값은 프로세스에 하나다. test가 끝나면 처음 값으로 되돌린다.
    struct restore_quality
    {
        luil::text_render_policy policy { luil::text_render_policy_mode() };
        ~restore_quality()
        {
            luil::set_text_render_policy(policy);
            luil::set_text_render_quality(luil::text_render_quality::grayscale);
        }
    };

    struct ink
    {
        int pixels { 0 };
        int left { 48 };
        int right { -1 };
        int top { 48 };
        int bottom { -1 };
        // 세 채널이 서로 다른(색 번짐) 픽셀의 수다.
        int fringed { 0 };
    };

    // 픽셀 배치를 아는(가로 RGB) 불투명 표면에 글리프 하나를 그려 글자 픽셀을 센다.
    [[nodiscard]] ink render_glyph(const SkColor background, const SkColor foreground, const SkPixelGeometry geometry = kRGB_H_SkPixelGeometry)
    {
        const sk_sp<SkTypeface> typeface { luil::load_codicon_typeface() };
        REQUIRE(typeface != nullptr);
        const SkSurfaceProps properties { 0, geometry };
        const sk_sp<SkSurface> surface { SkSurfaces::Raster(SkImageInfo::MakeN32Premul(48, 48), &properties) };
        REQUIRE(surface != nullptr);
        SkCanvas& canvas { *surface->getCanvas() };
        canvas.clear(background);
        SkPaint paint {};
        paint.setAntiAlias(true);
        paint.setColor(foreground);
        luil::draw_centered_glyph(canvas, luil::codicons::icon_folder, { 4.3f, 4.3f, 40.0f, 40.0f }, SkFont { typeface, 28.0f }, paint);

        SkBitmap bitmap {};
        bitmap.allocN32Pixels(48, 48);
        REQUIRE(surface->readPixels(bitmap, 0, 0));
        ink counted {};
        for (int y { 0 }; y < bitmap.height(); ++y)
        {
            for (int x { 0 }; x < bitmap.width(); ++x)
            {
                const SkColor color { bitmap.getColor(x, y) };
                if (color == background)
                    continue;
                ++counted.pixels;
                counted.left = std::min(counted.left, x);
                counted.right = std::max(counted.right, x);
                counted.top = std::min(counted.top, y);
                counted.bottom = std::max(counted.bottom, y);
                const int red { static_cast<int>(SkColorGetR(color)) };
                const int green { static_cast<int>(SkColorGetG(color)) };
                const int blue { static_cast<int>(SkColorGetB(color)) };
                if (std::abs(red - green) > 2 || std::abs(green - blue) > 2)
                    ++counted.fringed;
            }
        }
        return counted;
    }
}

TEST_CASE("A grayscale policy draws glyphs without color fringes on dark and light backgrounds", "[ui][text-render-policy][raster]")
{
    const restore_quality restore {};
    luil::set_text_render_quality(luil::text_render_quality::subpixel_lcd);
    luil::set_text_render_policy(luil::text_render_policy::grayscale);
    for (const auto& [background, foreground] : { std::pair { SK_ColorWHITE, SK_ColorBLACK }, std::pair { SkColorSetRGB(30, 30, 30), SK_ColorWHITE } })
    {
        const ink drawn { render_glyph(background, foreground) };
        REQUIRE(drawn.pixels > 0);
        REQUIRE(drawn.fringed == 0);
    }
}

TEST_CASE("A follow-system policy keeps LCD on a surface that knows its pixel layout and gray on one that does not", "[ui][text-render-policy][raster]")
{
    const restore_quality restore {};
    luil::set_text_render_policy(luil::text_render_policy::follow_system);
    luil::set_text_render_quality(luil::text_render_quality::subpixel_lcd);
    // 투명 합성·WebView 구멍이 있는 frame처럼 픽셀 배치를 모르는 표면은 회색조로 낮아진다.
    const ink unknown { render_glyph(SK_ColorWHITE, SK_ColorBLACK, kUnknown_SkPixelGeometry) };
    REQUIRE(unknown.pixels > 0);
    REQUIRE(unknown.fringed == 0);
    // LCD에서 회색으로 낮춘 마스크는 경계 픽셀의 농도가 다를 수 있다. 색 번짐과 실제 위치를 견준다.
    luil::set_text_render_policy(luil::text_render_policy::grayscale);
    const ink gray { render_glyph(SK_ColorWHITE, SK_ColorBLACK) };
    REQUIRE(gray.pixels > 0);
    REQUIRE(gray.fringed == 0);
    REQUIRE(std::abs(gray.left - unknown.left) <= 1);
    REQUIRE(std::abs(gray.right - unknown.right) <= 1);
    REQUIRE(std::abs(gray.top - unknown.top) <= 1);
    REQUIRE(std::abs(gray.bottom - unknown.bottom) <= 1);
    // 픽셀 배치를 아는 표면은 LCD로 그려 색이 번진다.
    luil::set_text_render_policy(luil::text_render_policy::follow_system);
    const ink lcd { render_glyph(SK_ColorWHITE, SK_ColorBLACK) };
    REQUIRE(lcd.pixels > 0);
    REQUIRE(lcd.fringed > 0);
}

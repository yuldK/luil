// 글꼴을 싣는 raster다. codicon 글꼴을 읽는 길이 platform 자산이라 Windows test 묶음에 둔다 (glyph_element_tests.cpp와 같다).
#include "luil/ui/caption_element.h"

#include "luil/generated/codicons.h"
#include "luil/text/fonts.h"
#include "luil/theme/ui_theme.h"

#include "host/font_registry.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkTypeface.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace {
    // 제목은 파랑, 보조 글은 빨강, 아이콘은 초록으로 그려 세 잉크를 가른다.
    struct inks
    {
        int title { 0 };
        int title_right { -1 };
        int subtitle { 0 };
        int subtitle_left { 100000 };
        int icon { 0 };
        // 아이콘 칸(왼쪽 40) 안의 파랑이다.
        int icon_slot_title { 0 };
    };

    [[nodiscard]] luil::ui_color_palette marked_palette(const luil::color_theme theme)
    {
        luil::ui_color_palette palette { luil::color_palette_for(theme) };
        palette.caption.background = luil::make_ui_color(255, 255, 255);
        palette.caption.foreground = luil::make_ui_color(0, 0, 255);
        palette.secondary_foreground = luil::make_ui_color(255, 0, 0);
        palette.accent = luil::make_ui_color(0, 170, 0);
        return palette;
    }

    [[nodiscard]] inks render(luil::caption_config config, const float width, const luil::ui_color_palette& palette)
    {
        const sk_sp<SkTypeface> ui { luil::configured_ui_typeface() };
        REQUIRE(ui != nullptr);
        const sk_sp<SkTypeface> codicons { luil::load_codicon_typeface() };
        REQUIRE(codicons != nullptr);
        luil::caption_element caption { std::move(config) };
        caption.arrange({ .slot = { 0.0f, 0.0f, width, 0.0f }, .scale = 1.0f });
        // 창 버튼의 글리프도 caption 글자색이다. 버튼 왼쪽까지만 센다.
        const int limit { static_cast<int>(width) - 3 * 42 };

        SkBitmap bitmap {};
        bitmap.allocN32Pixels(static_cast<int>(width), 36);
        SkCanvas canvas { bitmap };
        canvas.clear(SK_ColorWHITE);
        luil::draw_context context { .canvas = canvas, .codicon_typeface = codicons.get(), .ui_typeface = ui.get(), .palette = palette, .scale = 1.0f };
        caption.draw(context, {});

        inks found {};
        for (int y { 0 }; y < 36; ++y)
        {
            for (int x { 0 }; x < limit; ++x)
            {
                const SkColor color { bitmap.getColor(x, y) };
                const int red { static_cast<int>(SkColorGetR(color)) };
                const int green { static_cast<int>(SkColorGetG(color)) };
                const int blue { static_cast<int>(SkColorGetB(color)) };
                if (blue > red + 40 && blue > green + 40)
                {
                    if (x < 40)
                        ++found.icon_slot_title;
                    else
                    {
                        ++found.title;
                        found.title_right = std::max(found.title_right, x);
                    }
                }
                else if (red > blue + 40 && red > green + 40)
                {
                    ++found.subtitle;
                    found.subtitle_left = std::min(found.subtitle_left, x);
                }
                else if (green > red + 40 && green > blue + 40)
                    ++found.icon;
            }
        }
        return found;
    }

    [[nodiscard]] luil::caption_config titled(std::u8string subtitle)
    {
        luil::caption_config config {};
        config.title = u8"luil demo";
        config.application_icon = luil::codicons::icon_rocket;
        config.subtitle = std::move(subtitle);
        return config;
    }
}

TEST_CASE("A caption application icon takes the color its selector picks", "[caption][caption-subtitle][raster]")
{
    for (const luil::color_theme theme : { luil::color_theme::light, luil::color_theme::dark })
    {
        const luil::ui_color_palette palette { marked_palette(theme) };
        // 비우면 지금처럼 caption 글자색이다.
        const inks plain { render(titled(u8""), 800.0f, palette) };
        REQUIRE(plain.icon_slot_title > 0);
        REQUIRE(plain.icon == 0);

        luil::caption_config branded { titled(u8"") };
        branded.application_icon_color = [](const luil::ui_color_palette& colors) { return colors.accent; };
        const inks colored { render(std::move(branded), 800.0f, palette) };
        REQUIRE(colored.icon > 0);
        REQUIRE(colored.icon_slot_title == 0);
        // 제목은 그대로다.
        REQUIRE(colored.title == plain.title);
    }
}

TEST_CASE("A caption subtitle follows the title and gives way first", "[caption][caption-subtitle][raster]")
{
    const luil::ui_color_palette palette { marked_palette(luil::color_theme::light) };
    const inks alone { render(titled(u8""), 1000.0f, palette) };
    const inks wide { render(titled(u8" — notes about the build output.txt"), 1000.0f, palette) };
    REQUIRE(alone.title > 0);
    REQUIRE(wide.title == alone.title);
    REQUIRE(wide.subtitle > 0);
    REQUIRE(wide.subtitle_left > wide.title_right);

    // 글 자리 = 폭 - 창 버튼 126 - 간격 6 - 제목 시작 46. 제목 뒤에 30만 남긴다 — 보조 글이 줄고 제목은 그대로다.
    const float title_width { static_cast<float>(alone.title_right - 46 + 1) };
    const inks squeezed { render(titled(u8" — notes about the build output.txt"), 178.0f + title_width + 30.0f, palette) };
    REQUIRE(squeezed.title == alone.title);
    REQUIRE(squeezed.subtitle > 0);
    REQUIRE(squeezed.subtitle < wide.subtitle);

    // 제목도 들어가지 않으면 보조 글은 없고 제목이 준다.
    const inks narrow { render(titled(u8" — notes about the build output.txt"), 178.0f + title_width - 12.0f, palette) };
    REQUIRE(narrow.subtitle == 0);
    REQUIRE(narrow.title > 0);
    REQUIRE(narrow.title < alone.title);
}

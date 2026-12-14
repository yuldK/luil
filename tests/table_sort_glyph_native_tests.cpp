// 글꼴을 싣는 raster다. codicon 글꼴을 읽는 길이 platform 자산이라 Windows test 묶음에 둔다 (dialog_caption_glyph_tests.cpp와 같다).
#include "luil/ui/table_element.h"

#include "luil/generated/codicons.h"
#include "luil/text/fonts.h"
#include "luil/theme/ui_theme.h"
#include "luil/ui/ui_tree.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkTypeface.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {
    // 머리글 칸 하나(폭 120, 정렬 오름)만 그린 그림이다. 글은 파랑, 글리프는 빨강(primary_foreground)으로 그린다.
    [[nodiscard]] SkBitmap render_header(const std::optional<luil::table_sort_glyphs> glyphs, const float scale)
    {
        const sk_sp<SkTypeface> codicons { luil::load_codicon_typeface() };
        REQUIRE(codicons != nullptr);
        luil::table_config config {};
        config.owner = u8"files";
        luil::table_column name {};
        name.key = u8"name";
        name.header = u8"Name";
        name.width = 120.0f;
        name.sort = luil::sort_direction::ascending;
        config.columns = { name };
        config.sort_request = [](const std::u8string&) { return luil::input_action {}; };
        if (glyphs.has_value())
            config.sort_glyphs = *glyphs;
        const luil::ui_tree tree { luil::make_arranged_tree(std::make_unique<luil::table_element>(std::move(config)), { 0.0f, 0.0f, 120.0f * scale, 100.0f * scale }, scale) };
        const luil::ui_element* const header { tree.find({ luil::ui_element_kind::table_header_cell, u8"files" + std::u8string { u8"\u001f" } + u8"name" }) };
        REQUIRE(header != nullptr);

        SkBitmap bitmap {};
        bitmap.allocN32Pixels(static_cast<int>(std::ceil(120.0f * scale)), static_cast<int>(std::ceil(luil::table_header_height * scale)));
        SkCanvas canvas { bitmap };
        canvas.clear(SK_ColorWHITE);
        luil::ui_color_palette palette { luil::color_palette_for(luil::color_theme::light) };
        palette.primary_foreground = luil::make_ui_color(255, 0, 0);
        luil::draw_context context { .canvas = canvas, .codicon_typeface = codicons.get(), .palette = palette, .scale = scale };
        header->draw(context, {});
        return bitmap;
    }

    [[nodiscard]] bool same_pixels(const SkBitmap& left, const SkBitmap& right)
    {
        if (left.width() != right.width() || left.height() != right.height())
            return false;
        for (int y { 0 }; y < left.height(); ++y)
            for (int x { 0 }; x < left.width(); ++x)
                if (left.getColor(x, y) != right.getColor(x, y))
                    return false;
        return true;
    }

    // 칸 뒤쪽 절반(머리글 글 "Name"은 앞에 있다)에서 빨간 잉크가 있는 열의 범위다. 없으면 { -1, -1 }이다.
    //  - 정렬된 열은 글도 primary_foreground라 앞 절반은 세지 않는다.
    [[nodiscard]] std::pair<int, int> red_columns(const SkBitmap& bitmap)
    {
        int left { -1 };
        int right { -1 };
        for (int y { 0 }; y < bitmap.height(); ++y)
            for (int x { bitmap.width() / 2 }; x < bitmap.width(); ++x)
            {
                const SkColor color { bitmap.getColor(x, y) };
                if (SkColorGetR(color) > 200 && SkColorGetG(color) < 120 && SkColorGetB(color) < 120)
                {
                    left = left < 0 ? x : std::min(left, x);
                    right = std::max(right, x);
                }
            }
        return { left, right };
    }
}

TEST_CASE("Chosen table sort glyphs draw in the arrow's place and color", "[ui][table][sort-glyphs][native]")
{
    for (const float scale : { 1.0f, 1.5f, 2.0f })
    {
        const SkBitmap fallback { render_header(std::nullopt, scale) };
        // 비운 값과 기본 화살표를 직접 고른 값은 같은 그림이다.
        REQUIRE(same_pixels(fallback, render_header(luil::table_sort_glyphs { .ascending = luil::codicons::icon_arrow_up }, scale)));

        const SkBitmap chevron { render_header(luil::table_sort_glyphs { .ascending = luil::codicons::icon_chevron_up }, scale) };
        REQUIRE(same_pixels(fallback, chevron) == false);
        // 글리프는 같은 자리(칸 끝에서 여백 8 안쪽의 14 칸)에 같은 색으로 선다.
        const auto [left, right] { red_columns(chevron) };
        REQUIRE(left >= 0);
        REQUIRE(left >= static_cast<int>(std::floor((120.0f - 8.0f - 14.0f) * scale)));
        REQUIRE(right <= static_cast<int>(std::ceil((120.0f - 8.0f) * scale)));
        const auto [arrow_left, arrow_right] { red_columns(fallback) };
        REQUIRE(arrow_left >= 0);
        REQUIRE(arrow_left >= static_cast<int>(std::floor((120.0f - 8.0f - 14.0f) * scale)));
        REQUIRE(arrow_right <= static_cast<int>(std::ceil((120.0f - 8.0f) * scale)));
    }
}

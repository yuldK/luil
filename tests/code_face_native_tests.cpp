// 실제 코드 글꼴로 잰 폭과 그린 폭을 맞춘다. 글꼴을 싣는 Windows test 묶음에 둔다 (font_style_native_tests.cpp와 같다).
#include "luil/ui/dialog_elements.h"
#include "luil/ui/label_element.h"
#include "luil/ui/text_layout_face.h"
#include "luil/ui/ui_element.h"

#include "host/font_registry.h"
#include "luil/theme/ui_theme.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkTypeface.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstring>
#include <string>

namespace {
    // 한글·영문·기호가 섞인 경로다.
    constexpr std::u8string_view mixed_path { u8"src/파일_#42.txt" };

    // label을 폭 `width`(논리 픽셀) 자리에 그린 그림이다. 그림 크기는 넓은 자리와 같아 픽셀로 견준다.
    [[nodiscard]] SkBitmap render_label(const luil::label_config& config, const float width, const float scale)
    {
        const sk_sp<SkTypeface> ui { luil::configured_ui_typeface() };
        const sk_sp<SkTypeface> code { luil::configured_code_typeface() };
        luil::label_element label { { luil::application_element_kind(0), u8"path" }, config };
        const float height { luil::label_element::height_for(config) };
        label.arrange({ .slot = { 0.0f, 0.0f, width * scale, height * scale }, .scale = scale });
        SkBitmap bitmap {};
        bitmap.allocN32Pixels(static_cast<int>(std::ceil(400.0f * scale)), static_cast<int>(std::ceil(height * scale)));
        SkCanvas canvas { bitmap };
        canvas.clear(SK_ColorWHITE);
        const luil::ui_color_palette palette { luil::color_palette_for(luil::color_theme::light) };
        luil::draw_context context { .canvas = canvas, .ui_typeface = ui.get(), .code_typeface = code.get(), .palette = palette, .scale = scale };
        label.draw(context, {});
        return bitmap;
    }

    [[nodiscard]] bool same(const SkBitmap& first, const SkBitmap& second)
    {
        return first.computeByteSize() == second.computeByteSize() && std::memcmp(first.getPixels(), second.getPixels(), first.computeByteSize()) == 0;
    }
}

TEST_CASE("A code face label measures the width it draws", "[ui][label][code-face][native]")
{
    luil::label_config config {};
    config.text = std::u8string { mixed_path };
    config.face = luil::text_layout_face::code;
    for (const float scale : { 1.0f, 1.5f, 2.0f })
    {
        CAPTURE(scale);
        const luil::label_element label { { luil::application_element_kind(0), u8"path" }, config };
        const auto size { label.preferred_size({ .scale = scale }, 999.0f) };
        REQUIRE(size.has_value());
        REQUIRE(size->width > 0.0f);
        REQUIRE(size->width < 300.0f);
        // 잰 폭이면 줄이지 않고(넓은 자리와 같은 그림), 그보다 좁으면 줄인다.
        const SkBitmap wide { render_label(config, 380.0f, scale) };
        REQUIRE(same(render_label(config, size->width, scale), wide));
        REQUIRE_FALSE(same(render_label(config, size->width - 3.0f, scale), wide));
    }
}

TEST_CASE("The code face width is fixed pitch where the UI face is not", "[ui][code-face][native]")
{
    struct restore_fonts
    {
        std::u8string ui { luil::configured_ui_family() };
        std::u8string code { luil::configured_code_family() };

        ~restore_fonts()
        {
            luil::set_configured_fonts(ui, code);
        }
    };
    const restore_fonts restore {};
    luil::set_configured_fonts(u8"Segoe UI", u8"Consolas");
    const luil::measure_context context { .scale = 1.0f };
    const float narrow_code { context.text_width(u8"iiii", 12.0f, {}, luil::text_layout_face::code) };
    const float wide_code { context.text_width(u8"MMMM", 12.0f, {}, luil::text_layout_face::code) };
    REQUIRE(narrow_code > 0.0f);
    REQUIRE(narrow_code == Catch::Approx(wide_code).margin(0.5f));
    REQUIRE(context.text_width(u8"iiii", 12.0f, {}, luil::text_layout_face::ui) < context.text_width(u8"MMMM", 12.0f, {}, luil::text_layout_face::ui));
}

TEST_CASE("A code face text input hits the caret with the code font", "[ui][dialog][code-face][native]")
{
    luil::text_input_view value {};
    value.text = u8"iiiMMM";
    luil::text_input_config config {};
    config.face = luil::text_layout_face::code;
    luil::text_input_element input { { luil::application_element_kind(0), u8"hash" }, value, config };
    input.arrange({ .slot = { 100.0f, 10.0f, 300.0f, 24.0f }, .scale = 1.0f });
    // host는 UI 측정기를 넘긴다. 코드 칸은 코드 글꼴의 "iii" 폭 끝에서 셋째 경계를 고른다.
    const float three { luil::default_code_text_measurer()(u8"iii", luil::scaled_font_size(11.0f, 1.0f)) };
    REQUIRE(input.offset_at(100.0f + 7.0f + three, luil::default_text_measurer()) == 3u);
    const auto span { input.text_span_bounds({ .text = u8"iiiMMM", .caret = 0, .begin = 0, .end = 3 }, luil::default_text_measurer()) };
    REQUIRE(span.has_value());
    REQUIRE(span->width == Catch::Approx(three).margin(0.5f));
}

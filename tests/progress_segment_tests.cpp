#include "luil/ui/progress_element.h"

#include "luil/theme/ui_theme.h"
#include "luil/ui/ui_element.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace {
    constexpr luil::ui_element_kind kind_progress { luil::application_element_kind(0) };
    constexpr luil::ui_color red { luil::make_ui_color(255, 0, 0) };
    constexpr luil::ui_color blue { luil::make_ui_color(0, 0, 255) };

    [[nodiscard]] luil::ui_color pick_red(const luil::ui_color_palette&) noexcept
    {
        return red;
    }

    [[nodiscard]] luil::ui_color pick_blue(const luil::ui_color_palette&) noexcept
    {
        return blue;
    }

    [[nodiscard]] SkBitmap render(const luil::progress_config& config, const luil::ui_color_palette& palette)
    {
        luil::progress_element bar { luil::ui_element_id { kind_progress }, config };
        bar.arrange({ .slot = { 0.0f, 0.0f, 100.0f, 8.0f }, .scale = 1.0f });
        SkBitmap bitmap {};
        bitmap.allocN32Pixels(100, 8);
        SkCanvas canvas { bitmap };
        canvas.clear(SK_ColorWHITE);
        luil::draw_context draw { .canvas = canvas, .palette = palette, .scale = 1.0f };
        bar.draw(draw, {});
        return bitmap;
    }

    [[nodiscard]] bool is(const SkColor color, const luil::ui_color expected) noexcept
    {
        // `ui_color`와 `SkColor`는 같은 ARGB 배치다. 알파는 보지 않는다.
        return (static_cast<std::uint32_t>(color) & 0x00ffffffU) == (expected & 0x00ffffffU);
    }
}

TEST_CASE("Progress segments are cut where their sum passes one", "[ui][progress][progress-segment]")
{
    // 설정은 literal로 남는다.
    STATIC_REQUIRE(luil::progress_element::height_for(luil::progress_config { .thickness = 6.0f }) == 6.0f);

    luil::progress_config config {};
    config.value = 0.9f;
    REQUIRE(luil::progress_element::segment_extents(config).empty());
    REQUIRE(luil::progress_element::total_value(config) == 0.9f);

    config.segments = { { .value = 0.5f }, { .value = 0.25f }, { .value = 0.5f }, { .value = 0.1f } };
    REQUIRE(luil::progress_element::segment_extents(config) == std::vector<float> { 0.5f, 0.25f, 0.25f, 0.0f });
    REQUIRE(luil::progress_element::total_value(config) == 1.0f);

    config.segments = { { .value = -1.0f }, { .value = std::numeric_limits<float>::quiet_NaN() }, { .value = 0.25f } };
    REQUIRE(luil::progress_element::segment_extents(config) == std::vector<float> { 0.0f, 0.0f, 0.25f });
    // 구간이 있으면 `value`는 읽지 않는다.
    REQUIRE(luil::progress_element::total_value(config) == 0.25f);
}

TEST_CASE("Progress segments report their total and describe themselves as help", "[ui][progress][progress-segment]")
{
    luil::progress_config config {};
    config.segments = { { .value = 0.4f, .label = u8"Used" }, { .value = 0.2f }, { .value = 0.3f, .label = u8"Free" } };
    const luil::progress_element bar { luil::ui_element_id { kind_progress }, config };
    const luil::access_info info { bar.accessibility() };
    REQUIRE(info.range.has_value());
    REQUIRE(std::abs(info.range->value - 0.9f) < 1e-6f);
    REQUIRE(info.help == u8"Used 40%, Free 30%");

    const luil::progress_element plain { luil::ui_element_id { kind_progress }, luil::progress_config { .value = 0.5f } };
    REQUIRE(plain.accessibility().help.empty());
}

TEST_CASE("Progress segments draw one after another with a track gap between them", "[ui][progress][progress-segment][raster]")
{
    const luil::ui_color_palette palette { luil::color_palette_for(luil::color_theme::light) };
    luil::progress_config config {};
    config.segments = { { .value = 0.4f, .color = &pick_red }, { .value = 0.2f, .color = &pick_blue }, { .value = 0.2f } };
    const SkBitmap bitmap { render(config, palette) };
    // 막대는 높이 8 가운데의 4다 (y 2..6).
    REQUIRE(is(bitmap.getColor(20, 4), red));
    REQUIRE(is(bitmap.getColor(39, 4), red));
    // 둘째 구간 앞 1px은 트랙 색 틈이다.
    // 트랙 색은 반투명이라 흰 바탕과 섞인 빈 트랙 픽셀(x 90)과 견준다.
    const SkColor track { bitmap.getColor(90, 4) };
    REQUIRE(bitmap.getColor(40, 4) == track);
    REQUIRE(is(bitmap.getColor(41, 4), blue));
    REQUIRE(is(bitmap.getColor(59, 4), blue));
    // 색이 없는 구간은 막대의 채움 색이다.
    REQUIRE(is(bitmap.getColor(61, 4), palette.accent));
    REQUIRE(is(bitmap.getColor(79, 4), palette.accent));
    REQUIRE_FALSE(is(track, palette.accent));
    // 막대 밖은 그리지 않는다.
    REQUIRE(is(bitmap.getColor(20, 0), luil::make_ui_color(255, 255, 255)));
}

TEST_CASE("A progress tone colors the fill with its severity", "[ui][progress][progress-segment][raster]")
{
    luil::ui_color_palette palette { luil::color_palette_for(luil::color_theme::light) };
    palette.warning_accent = red;
    palette.error_accent = blue;

    REQUIRE(is(render({ .value = 0.5f }, palette).getColor(20, 4), palette.accent));
    REQUIRE(is(render({ .value = 0.5f, .tone = luil::ui_severity::info }, palette).getColor(20, 4), palette.accent));
    REQUIRE(is(render({ .value = 0.5f, .tone = luil::ui_severity::warning }, palette).getColor(20, 4), red));
    REQUIRE(is(render({ .value = 0.5f, .tone = luil::ui_severity::error }, palette).getColor(20, 4), blue));
    // 색 없는 구간도 tone을 따른다.
    luil::progress_config segmented { .tone = luil::ui_severity::warning };
    segmented.segments = { { .value = 0.5f } };
    REQUIRE(is(render(segmented, palette).getColor(20, 4), red));
}

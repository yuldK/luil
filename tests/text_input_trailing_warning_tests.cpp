#include "desktop_controls.h"

#include "luil/ui/dialog_elements.h"

#include "luil/theme/ui_theme.h"
#include "luil/ui/ui_element.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
    using luil_test::desktop_metrics;
    using luil_test::desktop_slot;

    // byte마다 10이다.
    const luil::text_measurer ten { [](const std::u8string_view text, float) { return static_cast<float>(text.size()) * 10.0f; } };

    [[nodiscard]] luil::text_input_element field(luil::text_input_config config, std::u8string text = std::u8string(30, u8'a'))
    {
        luil::text_input_view value {};
        value.text = std::move(text);
        value.caret = value.text.size();
        value.anchor = value.caret;
        return luil::text_input_element { { luil::application_element_kind(0), u8"size" }, std::move(value), std::move(config) };
    }

    // 테두리는 반 픽셀에 걸쳐 흰 바탕과 섞인다. 한 채널이 다른 둘보다 뚜렷이 큰지만 본다.
    [[nodiscard]] bool reddish(const SkColor color) noexcept
    {
        return static_cast<int>(SkColorGetR(color)) > static_cast<int>(SkColorGetG(color)) + 60 && static_cast<int>(SkColorGetR(color)) > static_cast<int>(SkColorGetB(color)) + 60;
    }

    [[nodiscard]] bool bluish(const SkColor color) noexcept
    {
        return static_cast<int>(SkColorGetB(color)) > static_cast<int>(SkColorGetG(color)) + 60 && static_cast<int>(SkColorGetB(color)) > static_cast<int>(SkColorGetR(color)) + 60;
    }

    [[nodiscard]] SkColor border_pixel(const luil::text_input_element& input, const luil::ui_color_palette& palette)
    {
        SkBitmap bitmap {};
        bitmap.allocN32Pixels(220, 44);
        SkCanvas canvas { bitmap };
        canvas.clear(SK_ColorWHITE);
        luil::draw_context draw { .canvas = canvas, .palette = palette, .scale = 1.0f };
        input.draw(draw, {});
        // 상자 위 테두리의 가운데다.
        return bitmap.getColor(110, 0);
    }
}

TEST_CASE("A text input trailing text takes width from the visible text", "[ui][dialog][text-input][trailing-text]")
{
    const luil::measure_context context { .scale = 1.0f, .measurer = &ten, .metrics = &desktop_metrics() };
    luil::text_input_config config {};
    config.trailing_text = u8"MB";
    // "MB"(20) + 간격 5. 한 인자 판은 단추 몫만이다.
    REQUIRE(luil::text_input_element::trailing_width_for(config, context) == 25.0f);
    REQUIRE(luil::text_input_element::trailing_width_for(config, desktop_metrics()) == 0.0f);
    config.clear = [](const luil::ui_action_context&) -> std::vector<luil::input_action> { return {}; };
    REQUIRE(luil::text_input_element::trailing_width_for(config, context) == luil::text_input_clear_size + luil::text_input_icon_gap + 25.0f);

    // 30글자(300)가 안쪽 폭 200(꼬리 글 없음)·175(있음)에 caret을 끝에 두고 선다.
    luil::text_input_element plain { field({}) };
    plain.arrange({ .slot = { 100.0f, 10.0f, 214.0f, 20.0f }, .scale = 1.0f, .measurer = &ten });
    luil::text_input_config unit_config {};
    unit_config.trailing_text = u8"MB";
    luil::text_input_element unit { field(unit_config) };
    unit.arrange({ .slot = { 100.0f, 10.0f, 214.0f, 20.0f }, .scale = 1.0f, .measurer = &ten });

    // 마지막 글자가 보이는 자리의 오른쪽 끝이다 — 안쪽 폭이 줄어든 만큼 왼쪽이다.
    const auto plain_last { plain.text_span_bounds({ .text = std::u8string(30, u8'a'), .caret = 30, .begin = 29, .end = 30 }, ten) };
    const auto unit_last { unit.text_span_bounds({ .text = std::u8string(30, u8'a'), .caret = 30, .begin = 29, .end = 30 }, ten) };
    REQUIRE(plain_last.has_value());
    REQUIRE(unit_last.has_value());
    REQUIRE(plain_last->x + plain_last->width == 100.0f + 7.0f + 200.0f);
    REQUIRE(unit_last->x + unit_last->width == 100.0f + 7.0f + 175.0f);
    // 누른 자리도 같은 스크롤로 푼다 (100과 125만큼 민 글).
    REQUIRE(plain.offset_at(100.0f + 7.0f + 40.0f, ten) == 14u);
    REQUIRE(unit.offset_at(100.0f + 7.0f + 35.0f, ten) == 16u);

    // 꼬리 글은 값이 아니다.
    REQUIRE(unit.accessibility().value == std::u8string(30, u8'a'));
}

TEST_CASE("A text input warning shows a line and a help text unless an error wins", "[ui][dialog][text-input][warning]")
{
    luil::text_input_config warning {};
    warning.warning_text = u8"Large values slow down the scan";
    REQUIRE(luil::text_input_element::error_height_for(warning) == luil::text_input_error_height);
    // 글 없는 경고는 테두리뿐이라 줄을 잡지 않는다.
    luil::text_input_config bare {};
    bare.warning = true;
    REQUIRE(luil::text_input_element::error_height_for(bare) == 0.0f);
    REQUIRE(field(bare).warned());
    REQUIRE(field(bare).accessibility().help.empty());

    const luil::text_input_element warned { field(warning) };
    REQUIRE(warned.warned());
    REQUIRE_FALSE(warned.invalid());
    REQUIRE(warned.accessibility().help == warning.warning_text);
    REQUIRE_FALSE(warned.accessibility().invalid);

    // 오류가 이긴다 — 경고 상태도 경고 줄도 도움말도 없다.
    luil::text_input_config both { warning };
    both.invalid = true;
    REQUIRE(luil::text_input_element::error_height_for(both) == 0.0f);
    REQUIRE_FALSE(field(both).warned());
    REQUIRE(field(both).accessibility().help.empty());
    both.error = u8"Must be a number";
    REQUIRE(luil::text_input_element::error_height_for(both) == luil::text_input_error_height);
    REQUIRE(field(both).accessibility().error == u8"Must be a number");
}

TEST_CASE("A text input warning draws its border in the warning color and an error wins", "[ui][dialog][text-input][warning][raster]")
{
    luil::ui_color_palette palette { luil::color_palette_for(luil::color_theme::light) };
    palette.warning_accent = luil::make_ui_color(255, 0, 0);
    palette.error_accent = luil::make_ui_color(0, 0, 255);

    luil::text_input_config warning {};
    warning.warning = true;
    luil::text_input_element warned { field(warning, u8"") };
    warned.arrange({ .slot = { 0.0f, 0.0f, 220.0f, 24.0f }, .scale = 1.0f, .measurer = &ten });
    REQUIRE(reddish(border_pixel(warned, palette)));

    luil::text_input_config both { warning };
    both.invalid = true;
    luil::text_input_element invalid { field(both, u8"") };
    invalid.arrange({ .slot = { 0.0f, 0.0f, 220.0f, 24.0f }, .scale = 1.0f, .measurer = &ten });
    REQUIRE(bluish(border_pixel(invalid, palette)));

    // 비우면 지금의 입력 테두리다.
    luil::text_input_element plain { field({}, u8"") };
    plain.arrange({ .slot = { 0.0f, 0.0f, 220.0f, 24.0f }, .scale = 1.0f, .measurer = &ten });
    const SkColor plain_border { border_pixel(plain, palette) };
    REQUIRE_FALSE(reddish(plain_border));
    REQUIRE_FALSE(bluish(plain_border));
}

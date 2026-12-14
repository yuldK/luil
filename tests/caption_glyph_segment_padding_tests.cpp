#include "luil/ui/choice_group_element.h"
#include "luil/ui/dialog_elements.h"

#include "luil/generated/codicons.h"

#include <catch2/catch_test_macros.hpp>

#include <limits>
#include <string>
#include <string_view>

namespace {
    // 글 한 바이트를 글자 크기의 절반 폭으로 잰다 (12px에서 6).
    const luil::text_measurer half_width { [](const std::u8string_view text, const float pixel_size) { return static_cast<float>(text.size()) * pixel_size * 0.5f; } };

    [[nodiscard]] luil::choice_group_config coffee()
    {
        luil::choice_group_config config {};
        config.owner = u8"coffee";
        config.style = luil::choice_style::toggle;
        config.items = { { u8"latte", u8"Latte" }, { u8"mocha", u8"Mocha" }, { u8"drip", u8"Drip" } };
        config.selected = u8"latte";
        return config;
    }
}

TEST_CASE("A dialog caption glyph is decoration and stays out of the name", "[ui][dialog][caption-glyph]")
{
    luil::dialog_caption_config config {};
    config.title = u8"Settings";
    config.glyph = luil::codicons::icon_settings_gear;
    const luil::dialog_caption_element caption { config };
    REQUIRE(caption.accessibility().role == luil::access_role::title_bar);
    REQUIRE(caption.accessibility().name == u8"Settings");
    REQUIRE(luil::dialog_caption_element::height_for(config) == 34.0f);
}

TEST_CASE("A choice group segment padding drives the fitted segment width", "[ui][choice][segment-padding]")
{
    const luil::measure_context context { .scale = 1.0f, .measurer = &half_width };
    // 가장 긴 글 "Latte"·"Mocha"는 30이다. 기본 여백 14면 칸이 58, 세 칸과 사이 2·2, 안쪽 2·2면 트랙이 182다.
    const auto standard { luil::choice_group_element { coffee() }.preferred_size(context, 999.0f) };
    REQUIRE(standard.has_value());
    REQUIRE(standard->width == 58.0f * 3.0f + 2.0f * 2.0f + 2.0f * 2.0f);

    // 여백 4면 칸이 38이다.
    luil::choice_group_config narrow { coffee() };
    narrow.segment_padding = 4.0f;
    luil::choice_group_element group { narrow };
    const auto fitted { group.preferred_size(context, 999.0f) };
    REQUIRE(fitted.has_value());
    REQUIRE(fitted->width == 38.0f * 3.0f + 2.0f * 2.0f + 2.0f * 2.0f);
    group.arrange({ .slot = { 0.0f, 0.0f, 500.0f, 26.0f }, .scale = 1.0f, .measurer = &half_width });
    for (const auto& child : group.children())
        REQUIRE(child->bounds().width == 38.0f);
    // 0도 값이다 (글만큼의 칸).
    narrow.segment_padding = 0.0f;
    REQUIRE(luil::choice_group_element { narrow }.preferred_size(context, 999.0f)->width == 30.0f * 3.0f + 2.0f * 2.0f + 2.0f * 2.0f);

    // 음수·NaN은 정하지 않은 것이다.
    for (const float unset : { -1.0f, std::numeric_limits<float>::quiet_NaN() })
    {
        luil::choice_group_config fallback { coffee() };
        fallback.segment_padding = unset;
        REQUIRE(luil::choice_group_element { fallback }.preferred_size(context, 999.0f)->width == standard->width);
    }
}

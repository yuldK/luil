#include "luil/ui/badge_element.h"

#include "luil/ui/font_scale.h"
#include "luil/ui/label_element.h"
#include "luil/ui/ui_element.h"

#include <catch2/catch_test_macros.hpp>

#include <limits>
#include <string_view>

namespace {
    constexpr luil::ui_element_kind kind_badge { luil::application_element_kind(0) };

    // 시스템 글자 크기 표는 전역이다. test가 중간에 그만두어도 비운다.
    struct font_scale_reset
    {
        ~font_scale_reset()
        {
            static_cast<void>(luil::set_system_font_sizes({}));
        }
    };
}

TEST_CASE("A badge is as tall as a label of the same size", "[ui][badge]")
{
    // 같은 줄에 나란히 서는 것이 흔하므로 두 사이저가 같은 식이어야 한다.
    STATIC_REQUIRE(luil::badge_element::height_for(luil::badge_config {}) == 18.0f);
    STATIC_REQUIRE(luil::badge_element::height_for(luil::badge_config { .font_size = 13.0f }) == 20.0f);
    REQUIRE(luil::badge_element::height_for(luil::badge_config { .font_size = 11.0f }) == luil::label_element::height_for(luil::label_config { .font_size = 11.0f }));
}

TEST_CASE("A badge grows in proportion to a large text size and keeps its usual size below one", "[ui][badge][font-scale]")
{
    const font_scale_reset reset {};
    // 글자마다 글자 크기의 절반 폭이다.
    const luil::text_measurer half_width { [](const std::u8string_view text, const float size) { return static_cast<float>(text.size()) * size * 0.5f; } };
    const luil::measure_context context { .scale = 1.0f, .measurer = &half_width };
    const luil::badge_element badge { luil::ui_element_id { kind_badge }, luil::badge_config { .text = u8"1234", .font_size = 12.0f } };
    const auto wanted = [&] { return badge.preferred_size(context, std::numeric_limits<float>::infinity()).value_or(luil::size_f {}); };

    REQUIRE(wanted() == luil::size_f { 24.0f + 12.0f, 19.0f });
    REQUIRE(luil::set_system_font_sizes({ 0.0f, 1.0f }));
    REQUIRE(wanted() == luil::size_f { 24.0f + 12.0f, 19.0f });

    // 글, 위아래 여백, 좌우 여백이 모두 두 배다.
    REQUIRE(luil::set_system_font_sizes({ 0.0f, 2.0f }));
    REQUIRE(wanted() == luil::size_f { 48.0f + 24.0f, 38.0f });

    REQUIRE(luil::set_system_font_sizes({ 0.0f, 0.5f }));
    REQUIRE(wanted() == luil::size_f { 12.0f + 12.0f, 19.0f });
}

TEST_CASE("A badge says severity with a glyph, not with colour alone", "[ui][badge]")
{
    // 고대비는 경고색과 오류색을 같은 전경색으로 접는다.
    // 글리프가 tone에 딸려 오므로 "글리프 없는 경고 배지"를 만들 수 없다.
    STATIC_REQUIRE(luil::badge_element::shows_glyph(luil::badge_tone::warning));
    STATIC_REQUIRE(luil::badge_element::shows_glyph(luil::badge_tone::error));
    // 심각도가 아닌 tone은 글리프를 두지 않는다 — 뜻이 색에 있지 않아서다.
    STATIC_REQUIRE(luil::badge_element::shows_glyph(luil::badge_tone::neutral) == false);
    STATIC_REQUIRE(luil::badge_element::shows_glyph(luil::badge_tone::accent) == false);
}

TEST_CASE("A badge is not interactive", "[ui][badge]")
{
    // 표시뿐이다. 누를 수 있는 chip이 필요해지면 닫기 버튼을 가진 별 element가 선다.
    const luil::badge_element badge { luil::ui_element_id { kind_badge }, luil::badge_config { .text = u8"새것", .tone = luil::badge_tone::accent } };
    REQUIRE(badge.interactive() == false);
    REQUIRE(badge.tab_stop() == false);
    REQUIRE(badge.cursor() == luil::ui_cursor::inherit);
}

TEST_CASE("A badge takes the width it is given", "[ui][badge]")
{
    // 배치는 받은 자리를 그대로 쓴다. 글에 맞춘 폭은 `preferred_size`가 따로 답한다 (담는 쪽이 `add_fit`으로 쓴다).
    luil::badge_element badge { luil::ui_element_id { kind_badge }, luil::badge_config { .text = u8"아주 긴 배지 글" } };
    badge.arrange({ { 40.0f, 10.0f, 60.0f, 18.0f }, 1.0f });
    REQUIRE(badge.bounds().x == 40.0f);
    REQUIRE(badge.bounds().width == 60.0f);
    REQUIRE(badge.bounds().height == 18.0f);
}

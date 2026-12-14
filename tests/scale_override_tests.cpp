#include "host/scale_override.h"

#include <catch2/catch_test_macros.hpp>

#include <limits>

TEST_CASE("A scale override is read from text as a factor or a percent", "[host][scale-override]")
{
    REQUIRE(luil::scale_override_from_text("1.5") == 1.5f);
    REQUIRE(luil::scale_override_from_text(" 2 ") == 2.0f);
    REQUIRE(luil::scale_override_from_text("150%") == 1.5f);
    REQUIRE(luil::scale_override_from_text("125.0%") == 1.25f);
    REQUIRE(luil::scale_override_from_text(".75") == 0.75f);
    // 읽을 수 없거나 범위 밖이면 재정의가 없다.
    REQUIRE(luil::scale_override_from_text("") == 0.0f);
    REQUIRE(luil::scale_override_from_text("%") == 0.0f);
    REQUIRE(luil::scale_override_from_text(".") == 0.0f);
    REQUIRE(luil::scale_override_from_text("1.5x") == 0.0f);
    REQUIRE(luil::scale_override_from_text("1..5") == 0.0f);
    REQUIRE(luil::scale_override_from_text("-1.5") == 0.0f);
    REQUIRE(luil::scale_override_from_text("0") == 0.0f);
    REQUIRE(luil::scale_override_from_text("0.25") == 0.0f);
    REQUIRE(luil::scale_override_from_text("8") == 0.0f);
    REQUIRE(luil::scale_override_from_text("99999999999999999999") == 0.0f);
}

TEST_CASE("A configured scale override wins over the environment", "[host][scale-override]")
{
    REQUIRE(luil::effective_scale_override(1.5f, "2") == 1.5f);
    REQUIRE(luil::effective_scale_override(0.0f, "2") == 2.0f);
    REQUIRE(luil::effective_scale_override(0.0f, "") == 0.0f);
    // 범위 밖 설정은 없는 것이라 환경 변수로 물러선다.
    REQUIRE(luil::effective_scale_override(9.0f, "1.25") == 1.25f);
    REQUIRE(luil::effective_scale_override(std::numeric_limits<float>::quiet_NaN(), "") == 0.0f);
}

TEST_CASE("A scale override replaces the system DPI", "[host][scale-override]")
{
    // 재정의가 없으면 시스템 값 그대로다.
    REQUIRE(luil::dpi_with_override(96, 0.0f) == 96u);
    REQUIRE(luil::dpi_with_override(144, 0.0f) == 144u);
    // 있으면 모니터가 알린 값과 무관하다.
    REQUIRE(luil::dpi_with_override(96, 1.5f) == 144u);
    REQUIRE(luil::dpi_with_override(192, 1.5f) == 144u);
    REQUIRE(luil::dpi_with_override(96, 2.0f) == 192u);
    REQUIRE(luil::dpi_with_override(96, 1.25f) == 120u);
    REQUIRE(luil::dpi_with_override(120, -1.0f) == 120u);
    // 배율은 DPI / 96이라 metrics의 scale이 재정의 값이다.
    REQUIRE(static_cast<float>(luil::dpi_with_override(96, 1.5f)) / 96.0f == 1.5f);
}

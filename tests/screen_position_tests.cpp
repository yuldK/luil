#include "host/screen_position.h"

#include "luil/app/app_host.h"

#include <catch2/catch_test_macros.hpp>

#include <limits>
#include <utility>

// 몸은 Win32·macOS·iOS의 `parse_window_position`·`placement_in_screen_range`가 함께 쓴다. 경계 사례는
// window_position_tests.cpp(Windows·macOS)가 공개 이름으로 자세히 보고, 여기서는 core만 링크하는 플랫폼에서도 같은 답인지 본다.
TEST_CASE("A screen position reads two signed decimal integers and nothing else", "[host][window]")
{
    REQUIRE(luil::parse_screen_position(u8"120,40") == std::pair { 120, 40 });
    REQUIRE(luil::parse_screen_position(u8"-2500,+690") == std::pair { -2500, 690 });
    REQUIRE(luil::parse_screen_position(u8"120").has_value() == false);
    REQUIRE(luil::parse_screen_position(u8"12a,40").has_value() == false);
    REQUIRE(luil::parse_screen_position(u8"-,40").has_value() == false);
    // 화면 좌표를 넘는 값은 오타로 본다.
    REQUIRE(luil::parse_screen_position(u8"99999999,0").has_value() == false);
}

TEST_CASE("A placement end must stay inside the 32-bit screen range", "[host][window]")
{
    constexpr int maximum { std::numeric_limits<int>::max() };
    constexpr int minimum { std::numeric_limits<int>::min() };

    REQUIRE(luil::placement_end_in_range({ 120, 40, 800, 600 }));
    REQUIRE(luil::placement_end_in_range({ maximum - 800, maximum - 600, 800, 600 }));
    REQUIRE(luil::placement_end_in_range({ minimum, minimum, 800, 600 }));
    REQUIRE(luil::placement_end_in_range({ maximum - 799, 0, 800, 600 }) == false);
    REQUIRE(luil::placement_end_in_range({ 100, 100, 800, maximum }) == false);
}

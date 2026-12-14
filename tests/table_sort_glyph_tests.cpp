#include "luil/ui/table_element.h"

#include "luil/generated/codicons.h"

#include <catch2/catch_test_macros.hpp>

TEST_CASE("Table sort glyphs default to arrows and can be chosen per direction", "[ui][table][sort-glyphs]")
{
    const luil::table_sort_glyphs empty {};
    REQUIRE(luil::table_sort_glyph(empty, luil::sort_direction::ascending) == luil::codicons::icon_arrow_up);
    REQUIRE(luil::table_sort_glyph(empty, luil::sort_direction::descending) == luil::codicons::icon_arrow_down);
    REQUIRE(luil::table_sort_glyph(empty, luil::sort_direction::none) == 0);

    const luil::table_sort_glyphs chevrons { .ascending = luil::codicons::icon_chevron_up, .descending = luil::codicons::icon_chevron_down };
    REQUIRE(luil::table_sort_glyph(chevrons, luil::sort_direction::ascending) == luil::codicons::icon_chevron_up);
    REQUIRE(luil::table_sort_glyph(chevrons, luil::sort_direction::descending) == luil::codicons::icon_chevron_down);
    // 고른 값이 있어도 정렬하지 않는 열은 그리지 않는다.
    REQUIRE(luil::table_sort_glyph(chevrons, luil::sort_direction::none) == 0);

    // 한쪽만 고르면 다른 쪽은 기본 화살표다.
    const luil::table_sort_glyphs only_up { .ascending = luil::codicons::icon_triangle_up };
    REQUIRE(luil::table_sort_glyph(only_up, luil::sort_direction::ascending) == luil::codicons::icon_triangle_up);
    REQUIRE(luil::table_sort_glyph(only_up, luil::sort_direction::descending) == luil::codicons::icon_arrow_down);

    // 기본 설정은 비어 있다 — 지금의 화살표다.
    REQUIRE(luil::table_config {}.sort_glyphs == empty);
}

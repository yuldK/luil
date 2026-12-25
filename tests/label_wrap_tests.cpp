#include "luil/ui/label_element.h"
#include "luil/ui/grid_element.h"
#include "luil/ui/stack_element.h"

#include "luil/text/grapheme.h"
#include "luil/text/utf8_text.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {
    // 코드포인트마다 글자 크기의 절반 폭이다 (12px 글이면 6px). 배율이 2면 폭도 두 배가 되어 바뀌는 자리가 같다.
    [[nodiscard]] float half_size_width(const std::u8string_view text, const float pixel_size)
    {
        std::size_t count { 0 };
        for (std::size_t offset { 0 }; offset < text.size(); offset += luil::text::utf8_decode(text, offset).length)
            ++count;
        return static_cast<float>(count) * pixel_size / 2.0f;
    }

    const luil::text_measurer half_size_measurer { half_size_width };

    [[nodiscard]] luil::measure_context context_at(const float scale)
    {
        return luil::measure_context { .scale = scale, .measurer = &half_size_measurer };
    }

    [[nodiscard]] luil::label_config wrapping(std::u8string text, const std::size_t max_lines = 0)
    {
        return luil::label_config { .text = std::move(text), .font_size = 12.0f, .wrap = true, .max_lines = max_lines };
    }

    [[nodiscard]] std::vector<std::u8string> line_texts(const luil::label_wrap& wrap, const std::u8string_view text)
    {
        std::vector<std::u8string> result {};
        for (const luil::label_wrap::line& line : wrap.lines)
            result.emplace_back(text.substr(line.begin, line.end - line.begin));
        return result;
    }

    // 모든 줄의 경계가 글자소 경계다.
    [[nodiscard]] bool lines_on_grapheme_boundaries(const luil::label_wrap& wrap, const std::u8string_view text)
    {
        const std::vector<std::size_t> boundaries { luil::text::grapheme_boundaries(text) };
        const auto on_boundary = [&boundaries](const std::size_t offset) { return std::find(boundaries.begin(), boundaries.end(), offset) != boundaries.end(); };
        return std::all_of(wrap.lines.begin(), wrap.lines.end(), [&](const luil::label_wrap::line& line) { return on_boundary(line.begin) && on_boundary(line.end); });
    }
}

TEST_CASE("A label with a heading level reads as a heading and keeps its size", "[ui][label][accessibility]")
{
    luil::label_config config { .text = u8"설정", .font_size = 12.0f };
    const luil::label_element plain { { luil::application_element_kind(0) }, config };
    CHECK(plain.accessibility().role == luil::access_role::static_text);
    CHECK(luil::access_heading_level(plain.accessibility()) == 0);

    config.heading_level = 2;
    const luil::label_element title { { luil::application_element_kind(0) }, config };
    const luil::access_info info { title.accessibility() };
    CHECK(info.role == luil::access_role::heading);
    CHECK(info.name == u8"설정");
    CHECK(luil::access_heading_level(info) == 2);
    const std::optional<luil::size_f> before { plain.preferred_size(context_at(1.0f), 200.0f) };
    const std::optional<luil::size_f> after { title.preferred_size(context_at(1.0f), 200.0f) };
    REQUIRE(before.has_value());
    REQUIRE(after.has_value());
    CHECK(after->width == before->width);
    CHECK(after->height == before->height);
}

TEST_CASE("A wrapping label breaks at spaces first", "[ui][label][wrap]")
{
    const luil::label_config config { wrapping(u8"alpha beta gamma delta") };
    // 70px면 한 줄에 11글자다.
    const luil::label_wrap wrap { luil::label_element::measure_wrap(config, context_at(1.0f), 70.0f) };
    REQUIRE(wrap.lines.size() == 2u);
    REQUIRE(line_texts(wrap, config.text)[1] == u8"gamma delta");
    REQUIRE(wrap.truncated == false);
    REQUIRE(wrap.height == 2.0f * luil::label_element::height_for(config));

    // preferred_size가 접힌 높이를 답한다. 폭은 받은 폭이다.
    const luil::label_element label { luil::ui_element_id { luil::application_element_kind(1), u8"label" }, config };
    const std::optional<luil::size_f> size { label.preferred_size(context_at(1.0f), 70.0f) };
    REQUIRE(size.has_value());
    REQUIRE(size->height == wrap.height);
    REQUIRE(size->width == 70.0f);
    // 넉넉하면 한 줄이고 글의 폭이다.
    const std::optional<luil::size_f> wide { label.preferred_size(context_at(1.0f), 400.0f) };
    REQUIRE(wide->height == luil::label_element::height_for(config));
    REQUIRE(wide->width == 22.0f * 6.0f);
}

TEST_CASE("An unbounded wrapping label returns a finite natural size for auto tracks", "[ui][label][wrap]")
{
    for (const float scale : { 1.0f, 2.0f })
    {
        for (const auto limit : { 0u, 1u })
        {
            auto config { wrapping(u8"verylongword\nsecond", limit) };
            config.padding = 3.0f;
            const luil::label_element label { { luil::application_element_kind(1), u8"label" }, config };
            const auto size { label.preferred_size(context_at(scale), std::numeric_limits<float>::infinity()) };
            REQUIRE(size.has_value());
            REQUIRE(std::isfinite(size->width));
            REQUIRE(size->width == 78.0f);
            const auto child = [](const std::u8string& name, const luil::label_config& style) {
                return std::make_unique<luil::label_element>(luil::ui_element_id { luil::application_element_kind(1), name }, style);
            };
            const luil::arrange_context context { .slot = { 0.0f, 0.0f, 400.0f * scale, 90.0f * scale }, .scale = scale, .measurer = &half_size_measurer };
            luil::stack_element stack { { luil::application_element_kind(2) }, { .direction = luil::stack_direction::row } };
            stack.add_fit(child(u8"title", config));
            stack.add(child(u8"save", wrapping(u8"Save")), 50.0f);
            stack.arrange(context);
            REQUIRE(stack.children()[1]->bounds().x == 78.0f * scale);
            luil::grid_element grid { { luil::application_element_kind(3) }, {} };
            grid.add(child(u8"title", config), { .column = 0 });
            grid.add(child(u8"save", wrapping(u8"Save")), { .column = 1 });
            grid.arrange(context);
            REQUIRE(grid.children()[1]->bounds().x == 78.0f * scale);
        }
    }
}

TEST_CASE("A line break and max lines are honoured", "[ui][label][wrap]")
{
    const luil::label_config broken { wrapping(u8"first\nsecond") };
    REQUIRE(luil::label_element::measure_wrap(broken, context_at(1.0f), 400.0f).lines.size() == 2u);

    // 넘치는 줄은 마지막 보이는 줄이 남은 글 전체를 맡고 말줄임 표식이 선다.
    const luil::label_config limited { wrapping(u8"alpha beta gamma delta epsilon zeta", 2) };
    const luil::label_wrap wrap { luil::label_element::measure_wrap(limited, context_at(1.0f), 70.0f) };
    REQUIRE(wrap.lines.size() == 2u);
    REQUIRE(wrap.truncated);
    REQUIRE(wrap.lines.back().end == limited.text.size());
    REQUIRE(wrap.height == 2.0f * luil::label_element::height_for(limited));
    // 0은 무제한이다.
    REQUIRE(luil::label_element::measure_wrap(wrapping(limited.text), context_at(1.0f), 70.0f).lines.size() > 2u);
}

TEST_CASE("Long words break on grapheme boundaries, never inside composed Hangul or emoji", "[ui][label][wrap]")
{
    // 조합형(NFD) 한글 "한"은 코드포인트 셋이 글자소 하나다.
    std::u8string hangul {};
    for (int index { 0 }; index < 8; ++index)
        hangul += u8"한";
    const luil::label_wrap hangul_wrap { luil::label_element::measure_wrap(wrapping(hangul), context_at(1.0f), 40.0f) };
    REQUIRE(hangul_wrap.lines.size() > 1u);
    REQUIRE(lines_on_grapheme_boundaries(hangul_wrap, hangul));

    // ZWJ로 이은 가족 이모지와 피부색 수식이다.
    std::u8string emoji {};
    for (int index { 0 }; index < 6; ++index)
        emoji += u8"\U0001F468‍\U0001F469‍\U0001F467\U0001F44D\U0001F3FD";
    const luil::label_wrap emoji_wrap { luil::label_element::measure_wrap(wrapping(emoji), context_at(1.0f), 60.0f) };
    REQUIRE(emoji_wrap.lines.size() > 1u);
    REQUIRE(lines_on_grapheme_boundaries(emoji_wrap, emoji));
}

TEST_CASE("A wrapping label breaks at the same places at any scale", "[ui][label][wrap]")
{
    const luil::label_config config { wrapping(u8"alpha beta gamma delta") };
    const luil::label_wrap single { luil::label_element::measure_wrap(config, context_at(1.0f), 70.0f) };
    const luil::label_wrap doubled { luil::label_element::measure_wrap(config, context_at(2.0f), 70.0f) };
    REQUIRE(line_texts(single, config.text) == line_texts(doubled, config.text));
    // 높이는 논리 픽셀이라 배율과 상관없다.
    REQUIRE(single.height == doubled.height);
}

TEST_CASE("A wrapping label breaks after hyphens and slashes and keeps Korean words", "[ui][label][wrap][line-break]")
{
    // 42px면 한 줄에 일곱 글자다.
    const luil::label_config hyphens { wrapping(u8"alpha-beta-gamma") };
    const luil::label_wrap hyphen_wrap { luil::label_element::measure_wrap(hyphens, context_at(1.0f), 42.0f) };
    REQUIRE(line_texts(hyphen_wrap, hyphens.text) == std::vector<std::u8string> { u8"alpha-", u8"beta-", u8"gamma" });
    const luil::label_config address { wrapping(u8"see https://example.com/a/b") };
    const luil::label_wrap address_wrap { luil::label_element::measure_wrap(address, context_at(1.0f), 84.0f) };
    REQUIRE(line_texts(address_wrap, address.text) == std::vector<std::u8string> { u8"see https://", u8"example.com/a/", u8"b" });

    // 한국어는 어절에서 바꾸고, 정책을 `unicode`로 열면 음절 사이에서도 바꾼다.
    luil::label_config korean { wrapping(u8"설정을 저장했습니다") };
    REQUIRE(line_texts(luil::label_element::measure_wrap(korean, context_at(1.0f), 36.0f), korean.text) == std::vector<std::u8string> { u8"설정을 ", u8"저장했습니다" });
    korean.line_break = luil::text::line_break_policy::unicode;
    REQUIRE(line_texts(luil::label_element::measure_wrap(korean, context_at(1.0f), 36.0f), korean.text) == std::vector<std::u8string> { u8"설정을 저장", u8"했습니다" });
}

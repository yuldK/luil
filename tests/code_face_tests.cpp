#include "luil/ui/dialog_elements.h"
#include "luil/ui/label_element.h"
#include "luil/ui/text_layout_face.h"
#include "luil/ui/ui_element.h"

#include <catch2/catch_test_macros.hpp>

#include <string_view>

namespace {
    // 배치 문맥에 넣는 측정기는 byte마다 10, host가 넘기는 UI 측정기는 byte마다 20이다.
    const luil::text_measurer ten { [](const std::u8string_view text, float) { return static_cast<float>(text.size()) * 10.0f; } };
    const luil::text_measurer twenty { [](const std::u8string_view text, float) { return static_cast<float>(text.size()) * 20.0f; } };

    [[nodiscard]] luil::text_input_element field(const luil::text_layout_face face)
    {
        luil::text_input_view value {};
        value.text = u8"abcdef";
        luil::text_input_config config {};
        config.face = face;
        return luil::text_input_element { { luil::application_element_kind(0), u8"hash" }, std::move(value), std::move(config) };
    }
}

TEST_CASE("A code face text input measures with its own measurer, not the host UI measurer", "[ui][dialog][code-face]")
{
    // 코드 글꼴 칸은 배치에서 고른 측정기(여기서는 문맥에 넣은 것)로 누른 자리와 IME 구간을 잰다.
    luil::text_input_element code { field(luil::text_layout_face::code) };
    code.arrange({ .slot = { 100.0f, 10.0f, 214.0f, 20.0f }, .scale = 1.0f, .measurer = &ten });
    REQUIRE(code.offset_at(100.0f + 7.0f + 25.0f, twenty) == 3u);
    const auto code_span { code.text_span_bounds({ .text = u8"abcdef", .caret = 0, .begin = 0, .end = 2 }, twenty) };
    REQUIRE(code_span.has_value());
    REQUIRE(code_span->width == 20.0f);

    // UI 글꼴 칸은 지금처럼 host가 넘긴 측정기로 잰다.
    luil::text_input_element plain { field(luil::text_layout_face::ui) };
    plain.arrange({ .slot = { 100.0f, 10.0f, 214.0f, 20.0f }, .scale = 1.0f, .measurer = &ten });
    REQUIRE(plain.offset_at(100.0f + 7.0f + 25.0f, twenty) == 1u);
    const auto plain_span { plain.text_span_bounds({ .text = u8"abcdef", .caret = 0, .begin = 0, .end = 2 }, twenty) };
    REQUIRE(plain_span.has_value());
    REQUIRE(plain_span->width == 40.0f);
}

TEST_CASE("A code face label keeps the injected measurer ahead of the face", "[ui][label][code-face]")
{
    // 넣은 측정기는 글꼴보다 앞선다 — 고정 폭 측정기 test가 그대로 잰다.
    const luil::measure_context context { .scale = 1.0f, .measurer = &ten };
    REQUIRE(context.text_width(u8"a1b2", 12.0f, {}, luil::text_layout_face::code) == 40.0f);
    REQUIRE(context.text_width(u8"a1b2", 12.0f, {}, luil::text_layout_face::ui) == 40.0f);
    REQUIRE(context.text_width(u8"", 12.0f, {}, luil::text_layout_face::code) == 0.0f);

    luil::label_config config {};
    config.text = u8"3f2a9c";
    config.face = luil::text_layout_face::code;
    const luil::label_element label { { luil::application_element_kind(0), u8"hash" }, config };
    const auto size { label.preferred_size(context, 999.0f) };
    REQUIRE(size.has_value());
    REQUIRE(size->width == 60.0f);
    REQUIRE(size->height == luil::label_element::height_for(config));
}

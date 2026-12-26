#include "macos/focused_text.h"

#include <catch2/catch_test_macros.hpp>

#include <optional>
#include <stdexcept>
#include <string>

// 글을 묻다 던지는 칸을 다루는 규칙이다 (src/macos/focused_text.h). macOS와 iOS host가 함께 쓴다.
namespace {
    const luil::macos::text_field name_field { u8"", { luil::application_element_kind(0), u8"name" } };
    const luil::macos::text_field note_field { u8"", { luil::application_element_kind(0), u8"note" } };

    using answer = std::optional<luil::text_input_snapshot>;

    [[nodiscard]] answer throwing_answer()
    {
        throw std::runtime_error { "text" };
    }
}

TEST_CASE("the focused text is read from its element", "[macos][ios][ime]")
{
    luil::macos::focused_text text {};
    int reports { 0 };
    const auto report = [&reports] { ++reports; };
    const auto main = []() -> answer { return luil::text_input_snapshot { .text = u8"main", .caret = 4, .anchor = 2, .applied_sequence = 7, .multiline = true }; };
    const luil::text_input_document document { text.read(name_field, main, report) };
    CHECK(document == luil::text_input_document { u8"main", 4, 2 });
    CHECK(document.applied_sequence == 7);
    CHECK(document.multiline);
    CHECK_FALSE(document.secret);
    // 텍스트 칸이 아니면 빈 글이다.
    CHECK(text.read(name_field, [] { return answer {}; }, report) == luil::text_input_document {});
    CHECK_FALSE(text.interrupted());
    CHECK(reports == 0);
}

TEST_CASE("a field that throws for its text is neither writable nor exposed", "[macos][ios][ime]")
{
    luil::macos::focused_text text {};
    int reports { 0 };
    const auto report = [&reports] { ++reports; };
    const auto plain = []() -> answer { return luil::text_input_snapshot { .text = u8"main" }; };
    const auto secret = []() -> answer { return luil::text_input_snapshot { .text = u8"main", .secret = true }; };

    SECTION("a field that never answered is treated as secret")
    {
        const luil::text_input_document unknown { text.read(name_field, throwing_answer, report) };
        CHECK(unknown.text.empty());
        CHECK(unknown.read_only);
        CHECK(unknown.secret);
        CHECK_FALSE(text.interrupted());
    }

    SECTION("a plain field stays plain")
    {
        REQUIRE(text.read(name_field, plain, report).text == u8"main");
        const luil::text_input_document unknown { text.read(name_field, throwing_answer, report) };
        CHECK(unknown.text.empty());
        CHECK(unknown.read_only);
        CHECK_FALSE(unknown.secret);
        CHECK(text.interrupted());
        // 다시 답하면 앞의 예외는 남지 않는다.
        CHECK_FALSE(text.read(name_field, plain, report).read_only);
        CHECK_FALSE(text.interrupted());
    }

    SECTION("a secret field stays secret")
    {
        REQUIRE(text.read(name_field, plain, report).secret == false);
        REQUIRE(text.read(name_field, secret, report).secret);
        CHECK(text.read(name_field, throwing_answer, report).secret);
    }

    SECTION("the answer of another field does not count")
    {
        REQUIRE(text.read(note_field, plain, report).secret == false);
        CHECK(text.read(name_field, throwing_answer, report).secret);
        CHECK_FALSE(text.interrupted());
    }

    SECTION("leaving the field ends the interruption")
    {
        REQUIRE(text.read(name_field, plain, report).secret == false);
        REQUIRE(text.read(name_field, throwing_answer, report).read_only);
        CHECK(text.none() == luil::text_input_document {});
        CHECK_FALSE(text.interrupted());
    }

}

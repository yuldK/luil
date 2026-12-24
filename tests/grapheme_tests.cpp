#include "luil/text/grapheme.h"
#include "luil/text/text_edit.h"
#include "luil/text/utf8_text.h"
#include "text/grapheme_internal.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {
    // UCD `GraphemeBreakTest.txt`의 표기(`÷ 0061 × 0308 ÷`)로 적은 한 사례다. `÷`는 경계이고 `×`는 붙는 자리다.
    struct break_case
    {
        std::u8string text {};
        std::vector<std::size_t> boundaries {};
    };

    [[nodiscard]] break_case parse_break_case(const std::string& body)
    {
        break_case value {};
        std::istringstream tokens { body };
        std::string token {};
        while (tokens >> token)
        {
            // `÷`·`×`는 UTF-8 두 byte다.
            if (token == "\xC3\xB7")
                value.boundaries.push_back(value.text.size());
            else if (token != "\xC3\x97")
                value.text += luil::text::utf8_encode(static_cast<char32_t>(std::stoul(token, nullptr, 16)));
        }
        return value;
    }

    // 빈 값과 없는 변수를 같게 본다. MSVC는 `std::getenv`를 경고로 막아 `_dupenv_s`로 읽는다.
    [[nodiscard]] std::string environment_value(const char* const name)
    {
#if defined(_MSC_VER)
        char* buffer { nullptr };
        std::size_t size { 0 };
        if (_dupenv_s(&buffer, &size, name) != 0 || buffer == nullptr)
            return {};
        std::string value { buffer };
        std::free(buffer);
        return value;
#else
        const char* const value { std::getenv(name) };
        return value != nullptr ? std::string { value } : std::string {};
#endif
    }
}

TEST_CASE("Grapheme movement keeps combining Hangul flags and emoji sequences together", "[domain][grapheme]")
{
    constexpr std::array<std::u8string_view, 9> samples {
        u8"e\u0301", u8"\U0001F468\u200D\U0001F469\u200D\U0001F467\u200D\U0001F466",
        u8"\u1100\u1161\u11A8", u8"\U0001F1F0\U0001F1F7", u8"\u2764\uFE0F",
        u8"\U0001F44D\U0001F3FD", u8"1\uFE0F\u20E3", u8"\r\n", u8"a\u093E"
    };
    for (const auto sample : samples)
    {
        CAPTURE(sample.size());
        REQUIRE(luil::text::grapheme_previous(sample, sample.size()) == 0u);
        REQUIRE(luil::text::grapheme_next(sample, 0) == sample.size());
        luil::text::text_edit_state state {};
        luil::text::text_edit_set_text(state, sample, true);
        luil::text::text_edit_move(state, luil::text::text_edit_motion::left, false);
        REQUIRE(state.caret == 0u);
        luil::text::text_edit_delete_forward(state);
        REQUIRE(state.text.empty());
    }
}

TEST_CASE("Backspace removes a combining mark but preserves emoji and Hangul units", "[domain][grapheme]")
{
    luil::text::text_edit_state state {};
    luil::text::text_edit_set_text(state, u8"e\u0301", true);
    luil::text::text_edit_backspace(state);
    REQUIRE(state.text == u8"e");
    REQUIRE(luil::text::text_edit_undo(state));
    REQUIRE(state.text == u8"e\u0301");
    for (const auto sample : { u8"\u1100\u1161\u11A8", u8"\U0001F1F0\U0001F1F7",
        u8"\U0001F468\u200D\U0001F469\u200D\U0001F467\u200D\U0001F466", u8"1\uFE0F\u20E3"
    })
    {
        luil::text::text_edit_set_text(state, sample, true);
        luil::text::text_edit_backspace(state);
        REQUIRE(state.text.empty());
    }
}

TEST_CASE("Caret placement and selections never split an extended grapheme", "[domain][grapheme]")
{
    const std::u8string sample { u8"x\U0001F468\u200D\U0001F469y" };
    luil::text::text_edit_state state {};
    luil::text::text_edit_set_text(state, sample, true);
    luil::text::text_edit_place_caret(state, 6, false);
    REQUIRE(state.caret == 1u);
    luil::text::text_edit_move(state, luil::text::text_edit_motion::right, true);
    REQUIRE(luil::text::text_edit_selected_text(state) == u8"\U0001F468\u200D\U0001F469");
    REQUIRE(luil::text::grapheme_next({}, 100) == 0u);
    REQUIRE(luil::text::grapheme_previous({}, 100) == 0u);
    REQUIRE(luil::text::grapheme_next(u8"abc", 100) == 3u);
}

TEST_CASE("Grapheme queries answer around line breaks without crossing them", "[domain][grapheme]")
{
    // Shaping 구성은 질의마다 offset을 감싼 줄 하나만 ICU에 건다. 줄 바꿈 둘레와 줄 처음·끝의 답이 글 전체로 물은
    // 답과 같아야 한다.
    const std::u8string_view crlf { u8"a\r\nb" };
    REQUIRE(luil::text::grapheme_next(crlf, 1) == 3u);
    REQUIRE(luil::text::grapheme_next(crlf, 2) == 3u);
    REQUIRE(luil::text::grapheme_previous(crlf, 3) == 1u);
    REQUIRE(luil::text::grapheme_previous(crlf, 2) == 1u);
    REQUIRE(luil::text::grapheme_previous(crlf, 1) == 0u);
    const std::u8string_view lone { u8"a\rb\n" };
    REQUIRE(luil::text::grapheme_next(lone, 1) == 2u);
    REQUIRE(luil::text::grapheme_previous(lone, 2) == 1u);
    REQUIRE(luil::text::grapheme_next(lone, 3) == 4u);
    REQUIRE(luil::text::grapheme_previous(lone, 4) == 3u);
    const std::u8string_view family { u8"x\n\U0001F468‍\U0001F469" };
    REQUIRE(luil::text::grapheme_next(family, 2) == family.size());
    REQUIRE(luil::text::grapheme_previous(family, family.size()) == 2u);

    // 한 걸음씩 묻는 답과 한 번에 모은 경계가 같다 (낱말 이동과 줄 넘김이 서로 다른 길을 쓴다).
    const std::u8string_view mixed { u8"ab\r\n\U0001F1F0\U0001F1F7\U0001F1F0\r\ré\n\n각x\U0001F468‍\U0001F469\r\n" };
    const std::vector<std::size_t> boundaries { luil::text::grapheme_boundaries(mixed) };
    std::vector<std::size_t> forward { 0 };
    for (std::size_t offset { 0 }; offset < mixed.size();)
        forward.push_back(offset = luil::text::grapheme_next(mixed, offset));
    REQUIRE(forward == boundaries);
    std::vector<std::size_t> backward { mixed.size() };
    for (std::size_t offset { mixed.size() }; offset > 0;)
        backward.insert(backward.begin(), offset = luil::text::grapheme_previous(mixed, offset));
    REQUIRE(backward == boundaries);
}

TEST_CASE("The built-in table joins Indic conjuncts across a virama (GB9c)", "[domain][grapheme]")
{
    // 기본 구성(모양 잡기 끔)은 내장 표만 쓴다. 플랫폼 경계가 있는 구성에서도 내장 표를 직접 시험한다.
    using luil::text::builtin_grapheme_boundaries;
    // क्ष: 자음 + virama(Linker) + 자음은 한 글자소다. caret이 virama 뒤에 서지 않는다.
    REQUIRE(builtin_grapheme_boundaries(u8"क्ष") == std::vector<std::size_t> { 0, 9 });
    // ZWJ(InCB Extend)가 끼어도 Linker가 있으면 붙는다.
    REQUIRE(builtin_grapheme_boundaries(u8"क्‍ष") == std::vector<std::size_t> { 0, 12 });
    // Linker가 없으면 자음끼리 붙지 않는다.
    REQUIRE(builtin_grapheme_boundaries(u8"कष") == std::vector<std::size_t> { 0, 3, 6 });
    // Linker 뒤가 자음이 아니면 거기서 나뉜다.
    REQUIRE(builtin_grapheme_boundaries(u8"क्a") == std::vector<std::size_t> { 0, 6, 7 });
    // 앞의 내용과 무관하게 같은 결과다 (거꾸로 걷는 자리가 결합 안에서 멈춘다).
    REQUIRE(builtin_grapheme_boundaries(u8"xक्ष") == std::vector<std::size_t> { 0, 1, 10 });
}

TEST_CASE("Every grapheme rule of UAX #29 splits its representative cases", "[domain][grapheme]")
{
    // 규칙마다 붙는 자리와 나뉘는 자리를 함께 고른 사례다. GB1·GB2(글의 처음과 끝)는 사례마다 첫·끝 `÷`다.
    constexpr std::array<std::u8string_view, 42> cases {
        // GB3: CR × LF
        u8"÷ 000D × 000A ÷",
        u8"÷ 000A ÷ 000D ÷",
        // GB4·GB5: 제어 문자와 줄 바꿈은 뒤의 결합 부호와 앞의 글자에서 떨어진다.
        u8"÷ 000A ÷ 0308 ÷",
        u8"÷ 000D ÷ 0061 ÷",
        u8"÷ 0061 ÷ 000D ÷",
        u8"÷ 0061 ÷ 0001 ÷ 0062 ÷",
        // GB6: L × (L | V | LV | LVT)
        u8"÷ 1100 × 1100 ÷",
        u8"÷ 1100 × 1161 ÷",
        u8"÷ 1100 × AC00 ÷",
        u8"÷ 1100 × AC01 ÷",
        u8"÷ 1100 ÷ 11A8 ÷",
        // GB7: (LV | V) × (V | T)
        u8"÷ AC00 × 1161 ÷",
        u8"÷ AC00 × 11A8 ÷",
        u8"÷ 1161 × 1161 ÷",
        u8"÷ 1161 × 11A8 ÷",
        u8"÷ 1161 ÷ 1100 ÷",
        // GB8: (LVT | T) × T
        u8"÷ AC01 × 11A8 ÷",
        u8"÷ 11A8 × 11A8 ÷",
        u8"÷ AC01 ÷ 1161 ÷",
        // GB9: × (Extend | ZWJ)
        u8"÷ 0061 × 0308 ÷ 0062 ÷",
        u8"÷ 0061 × 200D ÷",
        // GB9a: × SpacingMark
        u8"÷ 0061 × 0903 ÷",
        u8"÷ 0915 × 093E ÷",
        // GB9b: Prepend ×. 제어 문자 앞에서는 GB5가 먼저다.
        u8"÷ 0600 × 0031 ÷",
        u8"÷ 0600 ÷ 000A ÷",
        // GB9c: 자음 + virama + 자음
        u8"÷ 0915 × 094D × 0937 ÷",
        u8"÷ 0915 × 093C × 094D × 200D × 0937 ÷",
        u8"÷ 0915 × 093C ÷ 0937 ÷",
        // GB11: Extended_Pictographic Extend* ZWJ × Extended_Pictographic
        u8"÷ 1F468 × 200D × 1F469 ÷",
        u8"÷ 1F468 × 1F3FD × 200D × 1F4BB ÷",
        u8"÷ 2764 × FE0F × 200D × 1F525 ÷",
        u8"÷ 1F468 × 200D × 1F469 × 200D × 1F467 ÷",
        u8"÷ 0061 × 200D ÷ 1F469 ÷",
        u8"÷ 1F468 × 200D ÷ 0061 ÷",
        u8"÷ 1F468 ÷ 1F469 ÷",
        // GB12·GB13: 지역 표시 글자는 둘씩 묶는다.
        u8"÷ 1F1F0 × 1F1F7 ÷ 1F1FA × 1F1F8 ÷",
        u8"÷ 1F1F0 × 1F1F7 ÷ 1F1FA ÷",
        u8"÷ 0061 ÷ 1F1F0 × 1F1F7 ÷ 0062 ÷",
        u8"÷ 1F1F0 × 200D ÷ 1F1F7 × 1F1FA ÷",
        u8"÷ 1F1F0 × 0308 ÷ 1F1F7 × 1F1FA ÷",
        // GB999
        u8"÷ 0061 ÷ 0062 ÷",
        u8"÷ 4E00 ÷ 4E8C ÷",
    };
    for (const std::u8string_view body : cases)
    {
        const std::string line { body.begin(), body.end() };
        CAPTURE(line);
        const break_case expected { parse_break_case(line) };
        CHECK(luil::text::builtin_grapheme_boundaries(expected.text) == expected.boundaries);
    }
}

TEST_CASE("The built-in table passes GraphemeBreakTest.txt from LUIL_UCD_DIRECTORY", "[domain][grapheme][ucd]")
{
    // 원본은 저장소에 넣지 않는다. 변수가 가리키는 UCD 압축 배치에서 읽는다.
    const std::string directory { environment_value("LUIL_UCD_DIRECTORY") };
    if (directory.empty())
        SKIP("LUIL_UCD_DIRECTORY is not set.");
    const std::filesystem::path path { std::filesystem::path { directory } / "auxiliary" / "GraphemeBreakTest.txt" };
    std::ifstream file { path, std::ios::binary };
    REQUIRE(file.good());
    std::string line {};
    REQUIRE(std::getline(file, line));
    if (line.empty() == false && line.back() == '\r')
        line.pop_back();
    REQUIRE(line == "# GraphemeBreakTest-16.0.0.txt");
    std::size_t number { 1 };
    std::size_t checked { 0 };
    std::size_t failures { 0 };
    std::string report {};
    while (std::getline(file, line))
    {
        ++number;
        const std::string body { line.substr(0, line.find('#')) };
        const break_case expected { parse_break_case(body) };
        if (expected.text.empty())
            continue;
        ++checked;
        if (luil::text::builtin_grapheme_boundaries(expected.text) != expected.boundaries)
        {
            ++failures;
            if (failures <= 30)
                report += std::to_string(number) + ": " + body + "\n";
        }
    }
    INFO(report);
    CAPTURE(checked);
    REQUIRE(checked > 500);
    REQUIRE(failures == 0);
}

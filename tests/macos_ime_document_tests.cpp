#include "macos/ime_document.h"

#include "luil/ui/ui_interaction.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>

// macOS 입력기가 보는 글의 계산이다 (src/macos/ime_document.h). AppKit을 모르는 순수 층이라 core test에서 돈다.
namespace {
    using clock = std::chrono::steady_clock;

    const clock::time_point start { std::chrono::seconds { 100 } };
    // 같은 종류의 두 칸이다.
    const luil::macos::text_field name_field { u8"", { luil::application_element_kind(0), u8"name" } };
    const luil::macos::text_field note_field { u8"", { luil::application_element_kind(0), u8"note" } };

    // tree에 실린 앱의 초안이다.
    [[nodiscard]] luil::text_input_document committed_of(const luil::text::text_edit_state& state)
    {
        luil::text_input_document document { state.text, state.caret, state.anchor };
        document.applied_sequence = state.applied_sequence;
        return document;
    }

    [[nodiscard]] luil::text_edit_request insert_request(const std::u8string& text, const std::uint64_t sequence)
    {
        luil::text_edit_request request {};
        request.command = luil::text::text_edit_command::insert;
        request.text = text;
        request.sequence = sequence;
        return request;
    }
}

TEST_CASE("macOS IME replaces a byte range and puts the caret after it", "[macos][ime]")
{
    const luil::text_input_document document { u8"가나다", 9, 9 };
    const luil::text_input_document replaced { luil::macos::replace_text(document, 3, 6, u8"ab") };
    CHECK(replaced.text == u8"가ab다");
    CHECK(replaced.caret == 5);
    CHECK(replaced.anchor == 5);
    CHECK(luil::macos::replace_text(document, 9, 9, u8"!").text == u8"가나다!");
    // 글을 넘거나 뒤집힌 구간은 잘라 낸다.
    CHECK(luil::macos::replace_text(document, 50, 60, u8"!").text == u8"가나다!");
    CHECK(luil::macos::replace_text(document, 6, 3, u8"!").text == u8"가나!다");
}

TEST_CASE("macOS IME ranges count UTF-16 units and stay inside the text", "[macos][ime]")
{
    using luil::macos::text_span;
    using luil::macos::utf8_span;

    // '가' 3바이트 한 단위, U+1F600 4바이트 두 단위, 'e' 1바이트 한 단위다.
    const std::u8string text { u8"가\U0001F600e" };
    CHECK(utf8_span(text, 0, 1) == text_span { 0, 3 });
    CHECK(utf8_span(text, 1, 2) == text_span { 3, 7 });
    CHECK(utf8_span(text, 3, 1) == text_span { 7, 8 });
    CHECK(utf8_span(text, 4, 0) == text_span { 8, 8 });
    // 서로게이트 짝 가운데는 그 글자 앞이다.
    CHECK(utf8_span(text, 2, 2) == text_span { 3, 8 });
    CHECK(utf8_span(text, 4, 1).has_value() == false);
    CHECK(utf8_span(text, 5, 0).has_value() == false);
    // `NSNotFound`는 가장 큰 부호 있는 정수다. 길이가 넘쳐도 자리가 감기지 않는다.
    CHECK(utf8_span(text, static_cast<std::size_t>(std::numeric_limits<std::ptrdiff_t>::max()), 0).has_value() == false);
    CHECK(utf8_span(text, 1, std::numeric_limits<std::size_t>::max()).has_value() == false);
}

TEST_CASE("macOS IME replaces the character before the caret in one undo step", "[macos][ime]")
{
    luil::text::text_edit_state draft {};
    luil::apply_text_edit(draft, insert_request(u8"cafe", 0), {});
    luil::macos::committed_shadow shadow {};

    // 길게 누른 e의 악센트를 고르면 입력기가 caret 앞의 한 글자를 바꾸라고 한다.
    const luil::text_input_document seen { shadow.resolve(name_field, committed_of(draft), start) };
    const std::optional<luil::macos::text_span> span { luil::macos::utf8_span(seen.text, 3, 1) };
    REQUIRE(span.has_value());
    const luil::text_input_document replaced { luil::macos::replace_text(seen, span->begin, span->end, u8"é") };
    luil::text_edit_request request {};
    request.command = luil::text::text_edit_command::replace_all;
    request.text = replaced.text;
    request.offset = replaced.caret;
    request.anchor = replaced.anchor;
    request.sequence = shadow.record(name_field, replaced, start);
    luil::apply_text_edit(draft, request, {});
    CHECK(draft.text == u8"café");
    CHECK(draft.caret == 5);
    CHECK(shadow.resolve(name_field, committed_of(draft), start) == replaced);
    CHECK(luil::text::text_edit_undo(draft));
    CHECK(draft.text == u8"cafe");
}

TEST_CASE("macOS IME keeps the syllable it just committed while the next one is composed", "[macos][ime]")
{
    luil::text::text_edit_state draft {};
    luil::macos::committed_shadow shadow {};

    // 한 키에 '가'의 확정과 다음 음절의 조합이 이어서 온다. tree는 아직 빈 글이다.
    luil::text_input_document seen { shadow.resolve(name_field, committed_of(draft), start) };
    CHECK(seen.text.empty());
    const std::uint64_t first { shadow.record(name_field, luil::macos::replace_text(seen, 0, 0, u8"가"), start) };
    seen = shadow.resolve(name_field, committed_of(draft), start);
    CHECK(seen.text == u8"가");
    CHECK(seen.caret == 3);

    // 둘째 확정까지 나갔는데 tree에는 첫 확정만 실려 왔다. 중간 글로 되돌아가지 않는다.
    const std::uint64_t second { shadow.record(name_field, luil::macos::replace_text(seen, seen.caret, seen.caret, u8"나"), start) };
    CHECK(second > first);
    luil::apply_text_edit(draft, insert_request(u8"가", first), {});
    CHECK(shadow.resolve(name_field, committed_of(draft), start).text == u8"가나");

    // 마지막 확정이 돌아오면 앱의 글이 진실이다. 앱이 그 뒤에 고친 글도 그대로 보인다.
    luil::apply_text_edit(draft, insert_request(u8"나", second), {});
    CHECK(shadow.resolve(name_field, committed_of(draft), start).text == u8"가나");
    luil::text::text_edit_backspace(draft);
    CHECK(shadow.resolve(name_field, committed_of(draft), start).text == u8"가");
}

TEST_CASE("macOS IME takes the app's text when the app filters the committed syllable", "[macos][ime]")
{
    luil::text::text_edit_state draft {};
    luil::macos::committed_shadow shadow {};
    const std::uint64_t sequence { shadow.record(name_field, { u8"가", 3, 3 }, start) };
    CHECK(shadow.resolve(name_field, committed_of(draft), start).text == u8"가");
    luil::apply_text_edit(draft, insert_request(u8"가", sequence), [](std::u8string_view) { return std::u8string {}; });
    CHECK(shadow.resolve(name_field, committed_of(draft), start).text.empty());
}

TEST_CASE("macOS IME shadow does not leak into another field or outlive its wait", "[macos][ime]")
{
    const luil::text_input_document committed { u8"원문", 6, 6 };
    luil::macos::committed_shadow shadow {};
    static_cast<void>(shadow.record(name_field, { u8"원문가", 9, 9 }, start));
    CHECK(shadow.resolve(name_field, committed, start).text == u8"원문가");
    CHECK(shadow.resolve(note_field, committed, start).text == u8"원문");
    // 편집 번호를 옮기지 않는 앱이다.
    CHECK(shadow.resolve(name_field, committed, start + luil::macos::committed_shadow::acknowledge_wait).text == u8"원문");

    luil::text_input_document locked { committed };
    locked.read_only = true;
    CHECK(shadow.resolve(name_field, locked, start).text == u8"원문");
}

#include "macos/ime_document.h"

#include "luil/ui/ui_interaction.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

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

    // host의 조합 하나다. 바탕(`base`)은 조합을 시작한 때 입력기가 보던 글이고, host는 새 tree마다 그 글이 그대로인지 묻는다.
    //  - 확정과 글자는 host와 같은 차례로 그림자에 넣고 답을 앱의 inbox처럼 쌓아 둔다.
    struct typing_field
    {
        luil::text::text_edit_state draft {};
        luil::macos::committed_shadow shadow {};
        std::vector<luil::text_edit_request> inbox {};
        std::u8string base {};

        void begin(const clock::time_point now)
        {
            base = shadow.resolve(name_field, committed_of(draft), now).text;
        }

        // 조합을 끝내고 확정한다.
        void commit(const std::u8string& text, const clock::time_point now)
        {
            const luil::text_input_document committed { committed_of(draft) };
            const luil::text_input_document document { luil::macos::replace_text({ base }, base.size(), base.size(), text) };
            inbox.push_back(insert_request(text, shadow.record(name_field, document, now, committed, base)));
        }

        void type(const char32_t character, const clock::time_point now)
        {
            shadow.note_typed(name_field, character, committed_of(draft), now);
            luil::text_edit_request request { insert_request(luil::text::text_edit_encode_utf8(character), 0) };
            if (character == U'\b')
                request.command = luil::text::text_edit_command::backspace;
            inbox.push_back(std::move(request));
        }

        // 앱이 앞에서부터 `count`개를 처리한다.
        void answer(const std::size_t count)
        {
            for (std::size_t index { 0 }; index < count; ++index)
                luil::apply_text_edit(draft, inbox[index], {});
            inbox.erase(inbox.begin(), inbox.begin() + static_cast<std::ptrdiff_t>(count));
        }

        [[nodiscard]] bool keeps_composing(const clock::time_point now) const
        {
            return shadow.resolve(name_field, committed_of(draft), now, base).text == base;
        }
    };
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

TEST_CASE("macOS IME composition ends only when the app replaces the text", "[macos][ime]")
{
    typing_field field {};
    luil::apply_text_edit(field.draft, insert_request(u8"메모", 0), {});
    field.begin(start);
    CHECK(field.base == u8"메모");
    CHECK(field.keeps_composing(start));

    SECTION("moving the caret keeps it")
    {
        luil::text::text_edit_place_caret(field.draft, 0, false);
        CHECK(field.keeps_composing(start));
    }
    SECTION("new text ends it")
    {
        luil::text::text_edit_set_text(field.draft, u8"자동 완성", true);
        CHECK(field.keeps_composing(start) == false);
    }
    SECTION("text the app changed after the last answer ends it")
    {
        field.commit(u8"가", start);
        field.begin(start);
        field.answer(1);
        CHECK(field.keeps_composing(start));
        luil::text::text_edit_set_text(field.draft, u8"", true);
        CHECK(field.keeps_composing(start) == false);
    }
}

TEST_CASE("macOS IME composition survives an app that stalls past the wait", "[macos][ime]")
{
    const clock::time_point late { start + luil::macos::committed_shadow::acknowledge_wait * 2 };
    typing_field field {};
    field.begin(start);
    field.commit(u8"하", start);
    field.answer(1);
    REQUIRE(field.draft.applied_sequence != 0);

    // '가'와 '나'를 확정하고 '다'를 조합하는 동안 앱이 멈췄다.
    field.begin(start);
    field.commit(u8"가", start);
    field.begin(start);
    field.commit(u8"나", start);
    field.begin(late);
    CHECK(field.base == u8"하가나");
    CHECK(field.keeps_composing(late));

    SECTION("the backlog is answered one edit at a time")
    {
        field.answer(1);
        CHECK(field.draft.text == u8"하가");
        CHECK(field.keeps_composing(late));
        field.answer(1);
        CHECK(field.keeps_composing(late));
    }
    SECTION("the app shows other text instead")
    {
        luil::text::text_edit_set_text(field.draft, u8"비움", true);
        CHECK(field.keeps_composing(late) == false);
    }
}

TEST_CASE("macOS IME composition started after a typed character waits for that character", "[macos][ime]")
{
    using luil::macos::committed_shadow;

    typing_field field {};
    field.begin(start);
    field.commit(u8"가", start);

    SECTION("a space between syllables")
    {
        field.type(U' ', start);
        field.begin(start);
        CHECK(field.base == u8"가 ");
        CHECK(field.keeps_composing(start));
        field.answer(1);
        CHECK(field.draft.text == u8"가");
        CHECK(field.keeps_composing(start));
        // 조합 중에는 글자의 한도가 지나도 글이 그대로인 동안 기다린다.
        CHECK(field.keeps_composing(start + committed_shadow::acknowledge_wait * 2));

        // 답이 오기 전에 확정하고 다음 음절을 시작해도 빈칸이 빠지지 않는다.
        field.commit(u8"나", start);
        field.begin(start);
        CHECK(field.base == u8"가 나");
        field.answer(1);
        CHECK(field.draft.text == u8"가 ");
        CHECK(field.keeps_composing(start));
        field.answer(1);
        CHECK(field.draft.text == u8"가 나");
        CHECK(field.keeps_composing(start + committed_shadow::acknowledge_wait * 2));
    }
    SECTION("a syllable started after the wait stands on the app's text")
    {
        field.answer(1);
        field.type(U' ', start);
        const clock::time_point late { start + committed_shadow::typed_wait };
        field.begin(late);
        CHECK(field.base == u8"가");
        // 사이에 아무것도 바뀌지 않았다. 기한이 지난 글자가 되살아나 조합을 버리게 하지 않는다.
        CHECK(field.keeps_composing(late));
        CHECK(field.keeps_composing(late + committed_shadow::acknowledge_wait));

        SECTION("the character arrives late")
        {
            field.answer(1);
            CHECK(field.keeps_composing(late) == false);
            field.begin(late);
            CHECK(field.base == u8"가 ");
            CHECK(field.keeps_composing(late));
        }
        SECTION("the app dropped the character")
        {
            field.inbox.clear();
            field.commit(u8"나", late);
            field.begin(late);
            CHECK(field.base == u8"가나");
            field.answer(1);
            CHECK(field.keeps_composing(late));
        }
        SECTION("another character is typed instead")
        {
            field.type(U'a', late);
            field.begin(late);
            CHECK(field.base == u8"가a");
            CHECK(field.keeps_composing(late));
        }
    }
    SECTION("a syllable started while an edit is still unanswered keeps the character")
    {
        field.type(U' ', start);
        const clock::time_point late { start + committed_shadow::typed_wait * 2 };
        field.begin(late);
        CHECK(field.base == u8"가 ");
        CHECK(field.keeps_composing(late));
        field.answer(1);
        CHECK(field.keeps_composing(late));
        field.answer(1);
        CHECK(field.keeps_composing(late));
    }
    SECTION("several characters answered one by one")
    {
        field.answer(1);
        field.type(U'a', start);
        field.type(U'b', start);
        field.type(U'\b', start);
        field.begin(start);
        CHECK(field.base == u8"가a");
        for (int count { 0 }; count < 3; ++count)
        {
            field.answer(1);
            CHECK(field.keeps_composing(start));
        }
        CHECK(field.draft.text == u8"가a");
    }
    SECTION("a character the app drops")
    {
        field.answer(1);
        field.type(U' ', start);
        const auto seen = [&field](const clock::time_point now) {
            return field.shadow.resolve(name_field, committed_of(field.draft), now).text;
        };
        CHECK(seen(start) == u8"가 ");
        CHECK(seen(start + committed_shadow::typed_wait) == u8"가");
    }
}

TEST_CASE("macOS IME takes a rebuilt draft at once unless its number cannot tell", "[macos][ime]")
{
    const auto seen = [](const typing_field& field, const clock::time_point now) {
        return field.shadow.resolve(name_field, committed_of(field.draft), now).text;
    };
    typing_field field {};
    field.begin(start);
    field.commit(u8"가", start);

    SECTION("the number went back")
    {
        field.answer(1);
        field.begin(start);
        field.commit(u8"나", start);
        CHECK(seen(field, start) == u8"가나");
        // 앱이 처리한 묶음에서 보내고 초안을 새로 지었다.
        field.draft = {};
        CHECK(seen(field, start).empty());
    }
    SECTION("the number was zero before too")
    {
        field.draft = {};
        CHECK(seen(field, start) == u8"가");
        CHECK(seen(field, start + luil::macos::committed_shadow::acknowledge_wait).empty());
    }
}

TEST_CASE("macOS IME typed characters stay out of secret and read-only fields", "[macos][ime]")
{
    luil::macos::committed_shadow shadow {};
    luil::text_input_document secret { u8"ab", 2, 2 };
    secret.secret = true;
    shadow.note_typed(name_field, U'c', secret, start);
    luil::text_input_document locked { u8"ab", 2, 2 };
    locked.read_only = true;
    shadow.note_typed(name_field, U'c', locked, start);
    const luil::text_input_document plain { u8"ab", 2, 2 };
    CHECK(shadow.resolve(name_field, plain, start).text == u8"ab");
    // 제어 문자는 글을 바꾸지 않는다.
    shadow.note_typed(name_field, U'\n', plain, start);
    CHECK(shadow.resolve(name_field, plain, start).text == u8"ab");
}

TEST_CASE("macOS IME range replacement leaves text the app changed meanwhile", "[macos][ime]")
{
    luil::text::text_edit_state draft {};
    luil::apply_text_edit(draft, insert_request(u8"cafe", 0), {});
    const luil::text_input_document seen { committed_of(draft) };
    const luil::text_input_document replaced { luil::macos::replace_text(seen, 3, 4, u8"é") };
    const luil::text_input_target target { static_cast<luil::text_input_target>(1) };
    const luil::text_edit_request request { luil::macos::replacement_request(target, seen, replaced, 7) };
    REQUIRE(request.base != nullptr);
    CHECK(*request.base == u8"cafe");
    CHECK(request.target == target);

    SECTION("the draft is still the base")
    {
        luil::apply_text_edit(draft, request, {});
        CHECK(draft.text == u8"café");
        CHECK(draft.caret == 5);
        CHECK(draft.anchor == 5);
    }
    SECTION("the app replaced the draft")
    {
        luil::text::text_edit_set_text(draft, u8"tea", true);
        luil::apply_text_edit(draft, request, {});
        CHECK(draft.text == u8"tea");
    }
    // 거절해도 번호는 옮긴다. 입력기는 그 번호로 앱의 글을 다시 싣는다.
    CHECK(draft.applied_sequence == 7);
}

TEST_CASE("macOS IME starts a new composition when the focus moves to another field", "[macos][ime]")
{
    const luil::text_input_target target { static_cast<luil::text_input_target>(1) };
    const luil::text_input_target other { static_cast<luil::text_input_target>(2) };
    CHECK(luil::macos::continues_composition(target, name_field, target, name_field));
    // 같은 대상을 쓰는 다른 칸이다.
    CHECK_FALSE(luil::macos::continues_composition(target, name_field, target, note_field));
    CHECK_FALSE(luil::macos::continues_composition(target, name_field, other, name_field));
    // 같은 요소라도 다른 표면의 것이면 다른 칸이다.
    CHECK_FALSE(luil::macos::continues_composition(target, name_field, target, { u8"popup", name_field.element }));
}

TEST_CASE("macOS IME keeps line breaks out of a single-line field", "[macos][ime]")
{
    luil::text_input_document document { u8"원문", 6, 6 };
    CHECK(luil::macos::fitting_text(document, u8"둘\n셋") == u8"둘");
    CHECK(luil::macos::fitting_text(document, u8"둘\t셋") == u8"둘");
    CHECK(luil::macos::fitting_text(document, u8"\n셋").empty());
    CHECK(luil::macos::fitting_text(document, u8"둘") == u8"둘");
    document.multiline = true;
    CHECK(luil::macos::fitting_text(document, u8"둘\n셋\t") == u8"둘\n셋\t");
}

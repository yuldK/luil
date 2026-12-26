#include "macos/ime_document.h"

#include "luil/ui/ui_interaction.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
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

namespace {
    // host의 입력기 쪽 배선을 그대로 옮긴 것이다 (src/macos/macos_app.mm). `.mm`은 여기서 돌지 않으므로 판단의 식을 옮겨 적었다.
    //  - 조합과 확정 편집은 UI thread가 앱 inbox에 바로 넣는다. 키는 input thread를 지나 같은 inbox에 들어간다.
    //  - 앱은 시험이 시킬 때만 처리하고, 처리한 만큼 실은 tree를 낸다. 메시지마다 표가 커지고 tree는 처리한 표를 든다.
    struct typing_host
    {
        using change = std::function<void(luil::text::text_edit_state&)>;

        // `composition_state`다.
        struct composition
        {
            luil::text_input_document base {};
            std::size_t begin { 0 };
            std::size_t end { 0 };
            std::u8string marked {};
        };

        struct app_message
        {
            // 비어 있으면 조합 표시라 초안을 바꾸지 않는다.
            change effect {};
            std::uint64_t ticket { 0 };
        };

        struct key_event
        {
            change effect {};
            // 글자 이벤트에는 표가 없다.
            std::uint64_t ticket { 0 };
        };

        luil::text::text_edit_state draft {};
        luil::text_input_document tree {};
        luil::macos::committed_shadow shadow {};
        std::vector<app_message> inbox {};
        // input thread가 아직 처리하지 않은 키다.
        std::vector<key_event> keys {};
        std::uint64_t posted { 0 };
        std::uint64_t handled { 0 };
        std::uint64_t tree_ticket { 0 };
        std::uint64_t last_key { 0 };
        bool input_thread_stalled { false };
        // 편집의 번호를 초안으로 옮기지 않는 앱이다.
        bool numberless { false };
        bool multiline { false };
        // 앱의 처리 함수가 받고도 넣지 않는 글자다. 초안은 버린 것을 모른다 (필터와 다르다).
        std::u8string refused {};
        // 앱이 확정 편집을 처리하는 차례에 이어서 하는 일이다.
        change taken {};
        // 앱이 확정을 처리하고도 받아 두기만 하고 나중에 적용한다 (`apply_held`).
        bool holding { false };
        std::vector<change> held {};
        std::optional<composition> composing {};
        clock::time_point now { start };
        int discarded { 0 };

        // --- 입력기와 키 ---

        // `key_down`이 키마다 입력기보다 먼저 `synchronize_text_input`을 부른다.
        void compose(const std::u8string& marked)
        {
            synchronize();
            mark(marked);
        }

        // 한글 입력기가 음절을 넘길 때의 차례다. 한 키에 `insertText:`와 `setMarkedText:`가 이어서 온다.
        void commit_then_compose(const std::u8string& committed, const std::u8string& marked)
        {
            synchronize();
            finish(committed);
            mark(marked);
        }

        void commit(const std::u8string& committed)
        {
            synchronize();
            finish(committed);
        }

        // 키도 조합도 없이 온 글이다 (받아쓰기, 문자 보기). 칸에 맞춘 글을 확정과 같은 길로 보낸다.
        void insert(const std::u8string& text)
        {
            stand(input_document());
            finish(std::u8string { luil::macos::fitting_text(composing->base, text) });
        }

        // tree로 가는 키다 (Enter, 화살표, Command 조합). 조합은 그 앞에서 끝나 있다.
        void key(change effect)
        {
            synchronize();
            shadow.note_key(name_field, ++last_key, now);
            keys.push_back({ std::move(effect), last_key });
            run_input_thread();
        }

        // 조합 없이 글자 경로로 가는 글자다.
        void type(const char32_t character, const luil::text_insert_filter& filter = {})
        {
            synchronize();
            shadow.note_typed(name_field, character, tree, now);
            luil::text_edit_request request { insert_request(luil::text::text_edit_encode_utf8(character), 0) };
            if (character == U'\b')
                request.command = luil::text::text_edit_command::backspace;
            if (refused.empty() == false && request.text == refused)
                keys.push_back({ [](luil::text::text_edit_state&) {}, 0 });
            else
                keys.push_back({ [request, filter](luil::text::text_edit_state& state) { luil::apply_text_edit(state, request, filter); }, 0 });
            run_input_thread();
        }

        // UI thread의 `execute_clipboard`다. 번호 없는 insert를 보낸다.
        void paste(const std::u8string& text)
        {
            shadow.note_unnumbered(name_field, post([text](luil::text::text_edit_state& state) { luil::apply_text_edit(state, insert_request(text, 0), {}); }));
        }

        void run_input_thread()
        {
            if (input_thread_stalled)
                return;
            for (key_event& event : keys)
            {
                static_cast<void>(post(std::move(event.effect)));
                // `on_key_report`다.
                if (event.ticket != 0 && shadow.note_key_report(event.ticket) && composing.has_value())
                    shadow.note_message(post({}));
            }
            keys.clear();
        }

        // --- 앱 ---

        // 앱이 앞에서부터 초안을 바꾸는 메시지 `count`개를 처리하고 tree를 낸다.
        void handle(std::size_t count = std::numeric_limits<std::size_t>::max())
        {
            while (inbox.empty() == false && count != 0)
                if (take_message())
                    --count;
            publish();
        }

        // 조합 표시까지 메시지 하나만 처리하고 tree를 낸다.
        void handle_message()
        {
            static_cast<void>(take_message());
            publish();
        }

        // 맨 앞의 메시지를 처리한다. 초안을 바꾸는 메시지였으면 참이다.
        bool take_message()
        {
            const app_message message { std::move(inbox.front()) };
            inbox.erase(inbox.begin());
            handled = message.ticket;
            if (message.effect == nullptr)
                return false;
            message.effect(draft);
            if (numberless)
                draft.applied_sequence = 0;
            return true;
        }

        // 받아 둔 확정을 앞에서부터 `count`개 적용하고 tree를 낸다.
        void apply_held(const std::size_t count = 1)
        {
            for (std::size_t index { 0 }; index < count; ++index)
                held[index](draft);
            held.erase(held.begin(), held.begin() + static_cast<std::ptrdiff_t>(count));
            if (numberless)
                draft.applied_sequence = 0;
            publish();
        }

        void publish()
        {
            tree = committed_of(draft);
            tree.multiline = multiline;
            tree_ticket = handled;
            synchronize();
        }

        void wait(const clock::duration time)
        {
            now += time;
            synchronize();
        }

        // --- host의 함수 ---

        [[nodiscard]] luil::text_input_document input_document() const
        {
            std::optional<std::u8string_view> base {};
            if (composing.has_value())
                base = composing->base.text;
            return shadow.resolve(name_field, tree, now, base);
        }

        [[nodiscard]] std::u8string shown() const
        {
            const luil::text_input_document document { input_document() };
            return composing.has_value() ? luil::macos::replace_text(composing->base, composing->begin, composing->end, composing->marked).text : document.text;
        }

        // `synchronize_text_input`이다.
        void synchronize()
        {
            const luil::macos::composition_change change { shadow.settle(name_field, composing.has_value() ? &composing->base : nullptr, tree, tree_ticket, now) };
            if (change.step == luil::macos::composition_step::discard)
            {
                composing.reset();
                ++discarded;
                shadow.note_message(post({}));
            }
            else if (change.step == luil::macos::composition_step::follow)
            {
                const std::u8string marked { composing->marked };
                composing.reset();
                stand(change.document);
                mark(marked);
            }
        }

        // `set_marked_text`다.
        void mark(const std::u8string& marked)
        {
            if (composing.has_value() == false)
                stand(input_document());
            composing->marked = marked;
            shadow.note_message(post({}));
        }

        // `composition_state`를 세우는 식이다.
        void stand(const luil::text_input_document& document)
        {
            composing = composition { document, std::min(document.caret, document.anchor), std::max(document.caret, document.anchor), {} };
        }

        // `finish_composition`이다. 버려진 조합의 확정은 host에 조합이 없어 글자 경로로 간다. 여기서는 부르지 않는다.
        void finish(const std::u8string& committed)
        {
            if (composing.has_value() == false)
                return;
            const composition state { std::move(*composing) };
            composing.reset();
            shadow.note_message(post({}));
            const luil::text_input_document document { luil::macos::replace_text(state.base, state.begin, state.end, committed) };
            const std::uint64_t sequence { shadow.record(name_field, document, now, tree, state.base.text) };
            shadow.note_sent(sequence, post([this, committed, sequence](luil::text::text_edit_state& edited) {
                const change apply { [committed, sequence](luil::text::text_edit_state& state) { luil::apply_text_edit(state, insert_request(committed, sequence), {}); } };
                if (holding)
                {
                    held.push_back(apply);
                    return;
                }
                apply(edited);
                if (taken != nullptr)
                    taken(edited);
            }));
        }

        // 앱 메시지의 표를 돌려준다 (`app_host::post_app_message_ticketed`).
        std::uint64_t post(change effect)
        {
            inbox.push_back({ std::move(effect), ++posted });
            return posted;
        }
    };

    void insert_line_break(luil::text::text_edit_state& state)
    {
        luil::apply_text_edit(state, insert_request(u8"\n", 0), {});
    }

    void move_left(luil::text::text_edit_state& state)
    {
        luil::text::text_edit_move(state, luil::text::text_edit_motion::left, false);
    }

    void send_and_clear(luil::text::text_edit_state& state)
    {
        luil::text::text_edit_set_text(state, {}, false);
    }

    // 앱이 앞의 확정까지 답한 칸이다.
    void settle(typing_host& host, const std::u8string& text)
    {
        host.compose(text);
        host.commit(text);
        host.handle();
    }

    constexpr clock::duration stalled { luil::macos::committed_shadow::acknowledge_wait + std::chrono::milliseconds { 100 } };
}

// 키의 답이 돌아오기 전에 시작한 음절이다. 앱의 글이 바뀐 것은 사용자가 그 앞에 누른 키의 답이라 조합을 버릴 까닭이 없다.
TEST_CASE("macOS IME keeps a syllable started before a line break comes back", "[macos][ime][keys]")
{
    typing_host host {};
    settle(host, u8"가");
    host.key(insert_line_break);
    host.compose(u8"ㄴ");

    SECTION("the app answers in the next frame")
    {
        host.handle();
        CHECK(host.shown() == u8"가\nㄴ");
        host.compose(u8"나");
        host.commit_then_compose(u8"나", u8"ㄷ");
        host.handle();
        host.commit(u8"다");
    }
    SECTION("the app answers the line break alone")
    {
        host.handle(1);
        host.commit_then_compose(u8"나", u8"ㄷ");
        host.handle();
        host.commit(u8"다");
    }
    SECTION("the app stalls while more syllables are typed")
    {
        host.commit_then_compose(u8"나", u8"ㄷ");
        host.wait(stalled);
        host.handle();
        host.commit(u8"다");
    }
    SECTION("the backlog comes back one edit at a time with stalls in between")
    {
        host.commit_then_compose(u8"나", u8"ㄷ");
        host.wait(stalled);
        host.handle(1);
        host.wait(stalled);
        host.handle(1);
        host.commit(u8"다");
    }
    host.handle();
    CHECK(host.draft.text == u8"가\n나다");
    CHECK(host.discarded == 0);
}

TEST_CASE("macOS IME keeps a syllable started before a sent message is cleared", "[macos][ime][keys]")
{
    typing_host host {};

    SECTION("the draft is emptied")
    {
        settle(host, u8"가");
        host.key(send_and_clear);
        host.compose(u8"ㄴ");
        host.handle();
        CHECK(host.shown() == u8"ㄴ");
        host.commit(u8"나");
    }
    SECTION("the draft is assigned anew before its number was ever seen")
    {
        host.compose(u8"가");
        host.commit(u8"가");
        host.key([](luil::text::text_edit_state& state) { state = {}; });
        host.compose(u8"ㄴ");
        host.handle();
        CHECK(host.shown() == u8"ㄴ");
        host.wait(stalled);
        host.commit(u8"나");
    }
    host.handle();
    CHECK(host.draft.text == u8"나");
    CHECK(host.discarded == 0);
}

TEST_CASE("macOS IME keeps a syllable started before a paste comes back", "[macos][ime][keys]")
{
    typing_host host {};
    settle(host, u8"가");

    // Command+V는 input thread를 지나 UI thread의 클립보드 요청으로 돌아온다. 키 자체는 초안을 바꾸지 않는다.
    host.key([](luil::text::text_edit_state&) {});

    SECTION("the clipboard is read before the syllable starts")
    {
        host.paste(u8"붙임");
        host.compose(u8"ㄴ");
    }
    SECTION("the clipboard is read after the syllable starts")
    {
        host.compose(u8"ㄴ");
        host.handle();
        host.paste(u8"붙임");
    }
    host.handle();
    CHECK(host.shown() == u8"가붙임ㄴ");
    host.commit(u8"나");
    host.handle();
    CHECK(host.draft.text == u8"가붙임나");
    CHECK(host.discarded == 0);
}

// 화살표는 글을 바꾸지 않지만, 조합이 옛 caret에 서면 확정한 글을 그림자가 틀린 자리에 넣는다. 그 위에 선 다음 음절이 버려진다.
TEST_CASE("macOS IME keeps the syllables started before an arrow key comes back", "[macos][ime][keys]")
{
    typing_host host {};
    settle(host, u8"가");
    host.key(move_left);
    host.compose(u8"ㄴ");

    SECTION("the app answers before the syllable is committed")
    {
        host.handle();
        CHECK(host.shown() == u8"ㄴ가");
        host.commit_then_compose(u8"나", u8"ㄷ");
        CHECK(host.shown() == u8"나ㄷ가");
    }
    SECTION("the app answers after the syllable is committed")
    {
        host.commit_then_compose(u8"나", u8"ㄷ");
        host.handle(1);
    }
    host.handle();
    CHECK(host.shown() == u8"나ㄷ가");
    host.commit(u8"다");
    host.handle();
    CHECK(host.draft.text == u8"나다가");
    CHECK(host.discarded == 0);
}

// 처리 번호가 0인 초안에서는 앱이 멈춘 것과 새로 지은 초안이 번호로 갈리지 않는다.
TEST_CASE("macOS IME keeps the first syllables of a draft while the app stalls", "[macos][ime][keys]")
{
    typing_host host {};
    host.compose(u8"가");
    host.commit_then_compose(u8"가", u8"ㄴ");
    host.wait(stalled);
    CHECK(host.shown() == u8"가ㄴ");
    host.commit_then_compose(u8"나", u8"ㄷ");
    host.wait(stalled);

    SECTION("the backlog is handled at once")
    {
        host.handle();
    }
    SECTION("the backlog is handled one edit at a time")
    {
        host.handle(1);
        host.wait(stalled);
        host.handle(1);
    }
    host.commit(u8"다");
    host.handle();
    CHECK(host.draft.text == u8"가나다");
    CHECK(host.discarded == 0);
}

// 키의 답을 기다린다고 앱의 변경까지 봐주지 않는다. 답이 온 뒤에 바뀐 글은 앱이 바꾼 것이다.
TEST_CASE("macOS IME still gives way to the app once the key has come back", "[macos][ime][keys]")
{
    typing_host host {};
    settle(host, u8"가");
    host.key(insert_line_break);
    host.compose(u8"ㄴ");
    host.handle();
    REQUIRE(host.discarded == 0);
    REQUIRE(host.shown() == u8"가\nㄴ");

    luil::text::text_edit_set_text(host.draft, u8"비움", true);
    host.publish();
    CHECK(host.discarded == 1);
    CHECK(host.shown() == u8"비움");
}

// 앱이 받지 않은 키, 칸이 버린 키, 입력 inbox가 버린 키에는 글의 답이 없다.
TEST_CASE("macOS IME stops waiting for a key that changes nothing", "[macos][ime][keys]")
{
    typing_host host {};
    settle(host, u8"가");

    SECTION("the app handled the key before the composition")
    {
        host.key([](luil::text::text_edit_state&) {});
        host.handle();
        host.compose(u8"ㄴ");
        host.handle();
    }
    SECTION("the key was answered without a change while composing")
    {
        host.key([](luil::text::text_edit_state&) {});
        host.compose(u8"ㄴ");
        host.handle();
    }
    SECTION("the input thread never handled the key")
    {
        host.input_thread_stalled = true;
        host.key(insert_line_break);
        host.keys.clear();
        host.wait(stalled);
        host.compose(u8"ㄴ");
        host.handle();
    }
    SECTION("the input thread never handled the key and the composition was already there")
    {
        host.input_thread_stalled = true;
        host.key(insert_line_break);
        host.compose(u8"ㄴ");
        host.keys.clear();
        host.handle();
        host.wait(stalled);
    }
    SECTION("the key was handled after the composition started")
    {
        host.input_thread_stalled = true;
        host.key([](luil::text::text_edit_state&) {});
        host.compose(u8"ㄴ");
        host.input_thread_stalled = false;
        host.run_input_thread();
        host.handle();
    }
    CHECK(host.shown() == u8"가ㄴ");
    CHECK(host.discarded == 0);
    luil::text::text_edit_set_text(host.draft, u8"비움", true);
    host.publish();
    CHECK(host.discarded == 1);
}

// input thread는 클립보드 요청을 낸 뒤에 키를 처리했다고 알린다. 붙여넣기가 그 알림보다 먼저 나갈 수 있다.
TEST_CASE("macOS IME keeps a syllable around a paste sent before its key is reported", "[macos][ime][keys]")
{
    typing_host host {};
    settle(host, u8"가");
    host.input_thread_stalled = true;
    host.key([](luil::text::text_edit_state&) {});

    SECTION("the syllable starts after the paste")
    {
        host.paste(u8"붙임");
        host.compose(u8"ㄴ");
    }
    SECTION("the syllable starts before the paste")
    {
        host.compose(u8"ㄴ");
        host.paste(u8"붙임");
    }
    host.input_thread_stalled = false;
    host.run_input_thread();
    host.handle();
    CHECK(host.shown() == u8"가붙임ㄴ");
    CHECK(host.discarded == 0);
    luil::text::text_edit_set_text(host.draft, u8"비움", true);
    host.publish();
    CHECK(host.discarded == 1);
}

// 조합 표시는 input thread를 거치지 않아 먼저 누른 키를 앞지를 수 있다.
TEST_CASE("macOS IME waits for a key the input thread has not handled yet", "[macos][ime][keys]")
{
    typing_host host {};
    settle(host, u8"가");
    host.input_thread_stalled = true;
    host.key(insert_line_break);
    host.compose(u8"ㄴ");
    host.handle();
    CHECK(host.shown() == u8"가ㄴ");

    host.input_thread_stalled = false;
    host.run_input_thread();
    host.handle();
    CHECK(host.shown() == u8"가\nㄴ");
    host.commit(u8"나");
    host.handle();
    CHECK(host.draft.text == u8"가\n나");
    CHECK(host.discarded == 0);
}

TEST_CASE("macOS IME keeps a character typed between a key and a syllable", "[macos][ime][keys]")
{
    typing_host host {};
    settle(host, u8"가");
    host.key(insert_line_break);
    host.type(U' ');
    host.compose(u8"ㄴ");

    SECTION("answered at once")
    {
        host.handle();
    }
    SECTION("answered one by one")
    {
        host.handle(1);
        CHECK(host.shown() == u8"가\nㄴ");
        host.handle(1);
    }
    CHECK(host.shown() == u8"가\n ㄴ");
    host.commit(u8"나");
    host.handle();
    CHECK(host.draft.text == u8"가\n 나");
    CHECK(host.discarded == 0);
}

// 앱이 처리한 편집인데 번호가 0 그대로면 초안을 새로 지은 것이다. 표가 있다고 끝없이 기다리지 않는다.
TEST_CASE("macOS IME lets go of an edit the app handled without a number", "[macos][ime][keys]")
{
    typing_host host {};
    host.compose(u8"가");
    host.commit_then_compose(u8"가", u8"ㄴ");
    host.handle();
    CHECK(host.discarded == 0);
    host.draft = {};
    host.publish();
    host.wait(stalled);
    CHECK(host.discarded == 1);
    CHECK(host.shown().empty());
}

TEST_CASE("macOS IME composition follows a caret the app moved", "[macos][ime][keys]")
{
    typing_host host {};
    settle(host, u8"가");
    host.compose(u8"ㄴ");
    luil::text::text_edit_place_caret(host.draft, 0, false);
    host.publish();
    CHECK(host.shown() == u8"ㄴ가");
    host.commit_then_compose(u8"나", u8"ㄷ");
    host.handle();
    host.commit(u8"다");
    host.handle();
    CHECK(host.draft.text == u8"나다가");
    CHECK(host.discarded == 0);
}

// 조합 중에 누른 Enter다. 입력기는 한 키에 확정(`insertText:`)과 명령(`insertNewline:`)을 이어서 보낸다.
TEST_CASE("macOS IME keeps the next syllable after a line break that ended a composition", "[macos][ime][keys]")
{
    typing_host host {};
    host.compose(u8"가");
    host.commit(u8"가");

    SECTION("the key is handled before the next syllable")
    {
        host.key(insert_line_break);
        host.compose(u8"ㄴ");
    }
    SECTION("the key is handled after the next syllable starts")
    {
        host.input_thread_stalled = true;
        host.key(insert_line_break);
        host.compose(u8"ㄴ");
        host.input_thread_stalled = false;
        host.run_input_thread();
    }
    host.handle();
    CHECK(host.shown() == u8"가\nㄴ");
    host.commit_then_compose(u8"나", u8"ㄷ");
    host.handle();
    host.commit(u8"다");
    host.handle();
    CHECK(host.draft.text == u8"가\n나다");
    CHECK(host.discarded == 0);
}

// 키 뒤에 친 글자가 글을 처음과 같게 되돌린다. 글만 보면 앱이 아직 아무것도 처리하지 않은 것과 같다.
TEST_CASE("macOS IME sees an answer that restores the text it started from", "[macos][ime][keys]")
{
    typing_host host {};
    settle(host, u8"ab");
    host.key(insert_line_break);
    host.type(U'\b');
    host.compose(u8"ㄴ");

    SECTION("answered at once")
    {
        host.handle();
    }
    SECTION("answered one by one")
    {
        host.handle(1);
        host.handle(1);
    }
    host.handle();
    CHECK(host.shown() == u8"abㄴ");
    host.commit_then_compose(u8"나", u8"ㄷ");
    host.handle();
    host.commit(u8"다");
    host.handle();
    CHECK(host.draft.text == u8"ab나다");
    CHECK(host.discarded == 0);
}

// 글자에는 처리했다는 알림이 없다. 조합 표시가 글자보다 먼저 앱에 닿을 수 있다.
TEST_CASE("macOS IME waits for a character the composition overtook", "[macos][ime][keys]")
{
    typing_host host {};
    settle(host, u8"가");
    std::u8string expected { u8"가 " };

    SECTION("after a key that changes the text")
    {
        host.key(insert_line_break);
        expected = u8"가\n ";
    }
    SECTION("after a key that changes nothing")
    {
        host.key([](luil::text::text_edit_state&) {});
    }
    SECTION("without a key")
    {
    }
    host.input_thread_stalled = true;
    host.type(U' ');
    host.compose(u8"ㄴ");
    host.handle();
    host.input_thread_stalled = false;
    host.run_input_thread();
    host.handle();
    CHECK(host.shown() == expected + u8"ㄴ");
    CHECK(host.discarded == 0);

    // 글자의 답까지 온 뒤에 바뀐 글은 앱이 바꾼 것이다.
    host.handle();
    luil::text::text_edit_set_text(host.draft, u8"비움", true);
    host.publish();
    CHECK(host.discarded == 1);
    CHECK(host.shown() == u8"비움");
}

TEST_CASE("macOS IME keeps a syllable started before a typed character comes back", "[macos][ime][keys]")
{
    typing_host host {};
    settle(host, u8"가");

    SECTION("the app answers after the character's own wait")
    {
        host.type(U' ');
        host.wait(luil::macos::committed_shadow::typed_wait);
        host.compose(u8"ㄴ");
        CHECK(host.shown() == u8"가ㄴ");
        host.handle();
        CHECK(host.shown() == u8"가 ㄴ");
        host.commit(u8"나");
        host.handle();
        CHECK(host.draft.text == u8"가 나");
    }
    SECTION("the app's filter drops the character")
    {
        host.type(U' ', [](std::u8string_view) { return std::u8string {}; });
        host.compose(u8"ㄴ");
        host.handle();
        host.handle();
        CHECK(host.shown() == u8"가ㄴ");
        host.commit_then_compose(u8"나", u8"ㄷ");
        host.handle();
        host.commit(u8"다");
        host.handle();
        CHECK(host.draft.text == u8"가나다");
    }
    CHECK(host.discarded == 0);
}

// 알림이 오지 않은 키는 `acknowledge_wait`까지만 기다린다.
TEST_CASE("macOS IME gives up on an unreported key exactly at its deadline", "[macos][ime][keys]")
{
    using luil::macos::committed_shadow;

    typing_host host {};
    settle(host, u8"가");
    host.input_thread_stalled = true;
    host.key(insert_line_break);
    host.compose(u8"ㄴ");

    SECTION("reported just before the deadline")
    {
        host.wait(committed_shadow::acknowledge_wait - std::chrono::milliseconds { 1 });
        host.input_thread_stalled = false;
        host.run_input_thread();
        host.wait(stalled);
        host.handle();
        CHECK(host.discarded == 0);
        CHECK(host.shown() == u8"가\nㄴ");
    }
    SECTION("reported at the deadline")
    {
        host.wait(committed_shadow::acknowledge_wait);
        host.input_thread_stalled = false;
        host.run_input_thread();
        host.handle();
        CHECK(host.discarded == 1);
        CHECK(host.shown() == u8"가\n");
    }
}

// 번호를 옮기지 않는 앱이다. 처리한 편집의 글이 그대로 왔으면 그 편집의 답이다.
TEST_CASE("macOS IME follows a backlog answered without numbers", "[macos][ime][keys]")
{
    typing_host host {};
    host.numberless = true;
    host.compose(u8"가");
    host.commit_then_compose(u8"가", u8"ㄴ");
    host.commit_then_compose(u8"나", u8"ㄷ");
    for (int count { 0 }; count < 2; ++count)
    {
        host.wait(stalled);
        host.handle(1);
        CHECK(host.shown() == u8"가나ㄷ");
    }
    CHECK(host.discarded == 0);

    luil::text::text_edit_set_text(host.draft, u8"비움", true);
    host.publish();
    host.wait(stalled);
    CHECK(host.discarded == 1);
    CHECK(host.shown() == u8"비움");
}

// 조합 중에 읽기 전용이 되면 host는 조합을 끝내고 그 편집을 보내지 않는다. 답이 없을 그림자가 남지 않는다.
TEST_CASE("macOS IME forgets what it could not send to a read-only field", "[macos][ime][keys]")
{
    typing_host host {};
    settle(host, u8"가");
    host.compose(u8"ㄴ");
    const luil::text_input_document base { host.composing->base };
    host.composing.reset();
    host.tree.read_only = true;
    static_cast<void>(host.shadow.record(name_field, luil::macos::replace_text(base, base.caret, base.caret, u8"ㄴ"), host.now, host.tree, base.text));
    host.synchronize();
    CHECK(host.shown() == u8"가");

    host.publish();
    CHECK(host.shown() == u8"가");
}

// 한 칸에서 누른 키가 다른 칸의 변경을 봐주지 않는다.
TEST_CASE("macOS IME key wait stays with its field", "[macos][ime][keys]")
{
    using luil::macos::composition_step;

    typing_host host {};
    settle(host, u8"가");
    host.key(insert_line_break);
    host.compose(u8"나");
    host.commit(u8"나");

    const luil::text_input_document note { u8"메모", 6, 6 };
    CHECK(host.shadow.settle(note_field, nullptr, note, host.tree_ticket, host.now).step == composition_step::keep);
    CHECK(host.shadow.settle(note_field, &note, { u8"앱", 3, 3 }, host.tree_ticket, host.now).step == composition_step::discard);
    host.handle();
    CHECK(host.shown() == u8"가\n나");
}

// 번호가 0인 초안을 새로 지으면 번호가 그대로다. 앱이 편집을 처리한 것은 표로 안다. 앱에 없는 글 위에 다음 음절을 세우지 않는다.
TEST_CASE("macOS IME keeps syllables typed after a zero draft was assigned anew", "[macos][ime][zero-draft]")
{
    using luil::text::text_edit_state;
    constexpr std::chrono::milliseconds frame_time { 30 };
    constexpr std::chrono::milliseconds typing_time { 200 };

    typing_host host {};
    host.compose(u8"네");
    // 받아 두고 나중에 적용하는 앱이 떼어 둔 초안이다.
    text_edit_state applied {};
    const auto clear = [](text_edit_state& state) { state = {}; };
    const auto put_aside = [&applied](text_edit_state& state) { applied = std::exchange(state, {}); };

    SECTION("the app clears the draft as it takes the text")
    {
        host.commit(u8"네");
        host.post(clear);
        host.handle();
        CHECK(host.shown().empty());
        host.wait(frame_time);
        host.compose(u8"가");
        CHECK(host.shown() == u8"가");
        host.wait(typing_time);
        host.commit_then_compose(u8"가", u8"나");
        host.handle();
        CHECK(host.composing.has_value());
        CHECK(host.shown() == u8"가나");
        host.wait(stalled);
        CHECK(host.composing.has_value());
        host.commit(u8"나");
        host.handle();
        CHECK(host.draft.text == u8"가나");
        CHECK(host.discarded == 0);
    }
    SECTION("the next syllable had started")
    {
        host.commit_then_compose(u8"네", u8"가");
        host.post(clear);
        host.handle();
        CHECK(host.composing.has_value());
        CHECK(host.shown() == u8"가");
        CHECK(host.discarded == 0);
        host.wait(typing_time);
        host.commit_then_compose(u8"가", u8"나");
        host.handle();
        CHECK(host.composing.has_value());
        CHECK(host.shown() == u8"가나");
        host.commit(u8"나");
        host.handle();
        CHECK(host.draft.text == u8"가나");
        CHECK(host.discarded == 0);
    }
    SECTION("the app applies the text later")
    {
        // 처음에는 받으며 비운 것과 똑같이 보인다. 뒤늦게 온 글은 그 편집의 답이다.
        host.numberless = GENERATE(false, true);
        CAPTURE(host.numberless);
        host.commit(u8"네");
        host.post(put_aside);
        host.handle();
        CHECK(host.shown().empty());
        host.wait(frame_time);
        host.compose(u8"가");
        CHECK(host.shown() == u8"가");
        host.wait(typing_time);
        host.draft = applied;
        host.publish();
        CHECK(host.composing.has_value());
        CHECK(host.shown() == u8"네가");
        host.commit(u8"가");
        host.handle();
        CHECK(host.draft.text == u8"네가");
        CHECK(host.discarded == 0);
    }
    SECTION("the app applies the text after the next syllable was sent")
    {
        const bool together { GENERATE(false, true) };
        CAPTURE(together);
        host.commit(u8"네");
        host.post(put_aside);
        host.handle();
        host.wait(frame_time);
        host.compose(u8"가");
        host.wait(typing_time);
        host.commit_then_compose(u8"가", u8"나");
        host.draft = applied;
        if (together == false)
        {
            host.publish();
            CHECK(host.composing.has_value());
            // 앱이 아직 '가'를 처리하지 않았다. 그동안에는 한도가 없다.
            host.wait(stalled);
            CHECK(host.composing.has_value());
        }
        host.handle();
        CHECK(host.composing.has_value());
        CHECK(host.shown() == u8"네가나");
        host.commit(u8"나");
        host.handle();
        CHECK(host.draft.text == u8"네가나");
        CHECK(host.discarded == 0);
    }
    SECTION("the app changes its text after the clear")
    {
        // 편집의 답이 아니라 앱이 바꾼 글이다.
        host.commit(u8"네");
        host.post(clear);
        host.handle();
        host.wait(frame_time);
        host.compose(u8"가");
        luil::text::text_edit_set_text(host.draft, u8"앱의 글", true);
        host.publish();
        CHECK(host.composing.has_value() == false);
        CHECK(host.discarded == 1);
        CHECK(host.draft.text == u8"앱의 글");
    }
    SECTION("the app applies the text past the wait")
    {
        host.commit(u8"네");
        host.post(put_aside);
        host.handle();
        host.wait(frame_time);
        host.compose(u8"가");
        host.wait(stalled);
        host.draft = applied;
        host.publish();
        CHECK(host.composing.has_value() == false);
        CHECK(host.discarded == 1);
    }

    host.handle();
    host.wait(2 * stalled);
    host.compose(u8"끝");
    CHECK(host.shown() == host.draft.text + u8"끝");
}

// 필터 없이 앱의 처리 함수가 글자를 버리면 초안에 그 흔적이 없다.
TEST_CASE("macOS IME keeps syllables typed after a character the app handler drops", "[macos][ime][dropped-character]")
{
    typing_host host {};
    host.refused = u8" ";
    host.compose(u8"가");
    host.commit(u8"가");
    // 번호를 돌려준 적이 있는 초안과 처음 치는 초안이다.
    const bool numbered { GENERATE(false, true) };
    CAPTURE(numbered);
    if (numbered)
        host.handle();
    host.type(U' ');

    SECTION("the app is quicker than the next syllable")
    {
        host.handle();
        host.compose(u8"나");
        host.handle();
        host.commit_then_compose(u8"나", u8"다");
        host.handle();
        host.commit_then_compose(u8"다", u8"라");
        host.handle();
    }
    SECTION("the next syllable starts before the app handles the character")
    {
        host.compose(u8"나");
        host.wait(stalled);
        host.handle();
        host.commit_then_compose(u8"나", u8"다");
        host.handle();
        host.commit_then_compose(u8"다", u8"라");
        host.handle();
    }
    SECTION("the app is a syllable behind")
    {
        host.compose(u8"나");
        host.commit_then_compose(u8"나", u8"다");
        host.handle();
        host.commit_then_compose(u8"다", u8"라");
        host.wait(stalled);
        host.handle();
    }
    SECTION("the app handles everything at the end")
    {
        host.compose(u8"나");
        host.wait(stalled);
        host.commit_then_compose(u8"나", u8"다");
        host.wait(stalled);
        host.commit_then_compose(u8"다", u8"라");
        // 조합을 옮길 때마다 조합 표시를 다시 보낸다. 그 메시지까지 끝이 있어야 한다.
        int messages { 0 };
        for (; host.inbox.empty() == false && messages < 100; ++messages)
        {
            host.handle_message();
            CHECK(host.composing.has_value());
        }
        CHECK(messages < 100);
    }
    CHECK(host.composing.has_value());
    CHECK(host.shown() == u8"가나다라");
    host.commit(u8"라");
    host.handle();
    CHECK(host.draft.text == u8"가나다라");
    CHECK(host.discarded == 0);
}

// 앱이 뒤처지면 비운 확정만 처리하고 그 뒤의 확정은 아직이다. 남은 것의 답은 비운 글 위에 온다.
TEST_CASE("macOS IME lets go of only the commits the app has handled", "[macos][ime][zero-draft]")
{
    typing_host host {};
    host.numberless = GENERATE(false, true);
    CAPTURE(host.numberless);
    bool cleared { false };
    host.taken = [&cleared](luil::text::text_edit_state& state) {
        if (std::exchange(cleared, true) == false)
            state = {};
    };
    host.compose(u8"네");
    host.commit_then_compose(u8"네", u8"가");
    host.commit_then_compose(u8"가", u8"나");
    host.commit_then_compose(u8"나", u8"다");
    for (int count { 0 }; count < 3; ++count)
    {
        host.handle(1);
        CHECK(host.composing.has_value());
        host.wait(stalled);
        CHECK(host.composing.has_value());
    }
    CHECK(host.shown() == u8"가나다");
    host.commit(u8"다");
    host.handle();
    CHECK(host.draft.text == u8"가나다");
    CHECK(host.discarded == 0);
}

// 받아 두었던 편집이 뒤늦게 적용된 뒤 앱이 다시 멈춘다. 그 글 위에 들어갈 확정을 계속 기다린다.
TEST_CASE("macOS IME keeps waiting for the commits sent before a late answer", "[macos][ime][zero-draft]")
{
    typing_host host {};
    host.numberless = GENERATE(false, true);
    CAPTURE(host.numberless);
    luil::text::text_edit_state applied {};
    host.compose(u8"네");
    host.commit(u8"네");
    host.post([&applied](luil::text::text_edit_state& state) { applied = std::exchange(state, {}); });
    host.handle();
    host.compose(u8"가");
    host.commit_then_compose(u8"가", u8"나");
    host.commit_then_compose(u8"나", u8"다");
    host.draft = applied;
    // 뒤늦은 적용과 다음 확정이 tree 하나에 실려 오기도 한다.
    if (GENERATE(false, true))
        host.publish();
    for (int count { 0 }; count < 2; ++count)
    {
        host.handle(1);
        CHECK(host.composing.has_value());
        host.wait(stalled);
        CHECK(host.composing.has_value());
    }
    CHECK(host.shown() == u8"네가나다");
    host.commit(u8"다");
    host.handle();
    CHECK(host.draft.text == u8"네가나다");
    CHECK(host.discarded == 0);
}

// 앱이 글을 스스로 바꿔도 번호는 그대로다. 이미 온 답의 번호를 단 글을 뒤늦은 답으로 또 읽지 않는다.
TEST_CASE("macOS IME takes a late answer only once", "[macos][ime][zero-draft]")
{
    typing_host host {};
    host.numberless = GENERATE(false, true);
    CAPTURE(host.numberless);
    luil::text::text_edit_state applied {};
    host.compose(u8"네");
    host.commit_then_compose(u8"네", u8"가");
    host.post([&applied](luil::text::text_edit_state& state) { applied = std::exchange(state, {}); });
    host.handle();
    host.draft = applied;
    host.publish();
    // host는 키마다, 깨어날 때마다 같은 tree를 다시 맞춘다.
    const std::uint64_t posted { host.posted };
    host.synchronize();
    CHECK(host.posted == posted);
    CHECK(host.shown() == u8"네가");
    CHECK(host.discarded == 0);

    luil::text::text_edit_set_text(host.draft, u8"앱의 글", true);
    host.publish();
    CHECK(host.composing.has_value() == false);
    CHECK(host.discarded == 1);
}

// 확정을 받아 두고 나중에 적용하는 앱이다. 놓은 확정과 아직 처리하지 않은 확정을 늘 앱의 글 위에서 센다.
TEST_CASE("macOS IME follows commits that the app applies later", "[macos][ime][late-commit]")
{
    using luil::text::text_edit_state;
    const std::vector<std::u8string> syllables { u8"네", u8"가", u8"나", u8"다" };
    const auto type_put_aside = [&syllables](typing_host& host, const std::u8string& before, const std::u8string& after, const std::size_t count) {
        const text_edit_state untouched { host.draft };
        host.taken = [untouched](text_edit_state& state) { state = untouched; };
        host.compose(syllables.front());
        for (std::size_t index { 0 }; index < count; ++index)
        {
            host.commit_then_compose(syllables[index], syllables[index + 1]);
            host.handle();
            CHECK(host.composing.has_value());
            CHECK(host.shown() == before + syllables[index + 1] + after);
            host.wait(std::chrono::milliseconds { 200 });
        }
        host.taken = {};
        return untouched.applied_sequence;
    };
    const auto apply_later = [&syllables](typing_host& host, const std::uint64_t sequence, const std::size_t index) {
        luil::apply_text_edit(host.draft, insert_request(syllables[index], host.numberless ? 0 : sequence + index + 1), {});
    };

    SECTION("several commits come one by one or together")
    {
        typing_host host {};
        // 확정이 들어갈 자리다. `[begin, end)`를 골라 두었으면 확정이 그 글을 대신한다.
        struct opening
        {
            std::u8string text {};
            std::size_t begin { 0 };
            std::size_t end { 0 };
        };
        const opening given { GENERATE(opening {}, opening { u8"앞뒤", 3, 3 }, opening { u8"앞옛뒤", 3, 6 }) };
        // 번호를 돌려준 적이 없는 초안, 있는 초안, 번호를 돌려주지 않는 앱이다.
        const int numbers { GENERATE(0, 1, 2) };
        host.numberless = numbers == 2;
        if (numbers == 1)
            settle(host, u8"하");
        luil::text::text_edit_set_text(host.draft, given.text, true);
        luil::text::text_edit_place_caret(host.draft, given.end, false);
        luil::text::text_edit_place_caret(host.draft, given.begin, true);
        host.publish();
        const std::u8string before { given.text.substr(0, given.begin) };
        const std::u8string after { given.text.substr(given.end) };
        const std::size_t count { GENERATE(std::size_t { 2 }, std::size_t { 3 }) };
        const bool together { GENERATE(false, true) };
        CAPTURE(given.text.size(), numbers, count, together);

        const std::uint64_t sequence { type_put_aside(host, before, after, count) };
        std::u8string applied { before };
        for (std::size_t index { 0 }; index < count; ++index)
        {
            apply_later(host, sequence, index);
            applied += syllables[index];
            if (together && index + 1 != count)
                continue;
            host.publish();
            CHECK(host.composing.has_value());
            CHECK(host.shown() == applied + syllables[count] + after);
        }
        host.commit(syllables[count]);
        host.handle();
        CHECK(host.draft.text == applied + syllables[count] + after);
        CHECK(host.discarded == 0);
    }
    SECTION("a later commit is still on its way")
    {
        typing_host host {};
        host.numberless = GENERATE(false, true);
        CAPTURE(host.numberless);
        const std::uint64_t sequence { type_put_aside(host, {}, {}, 1) };
        host.commit_then_compose(u8"가", u8"나");
        apply_later(host, sequence, 0);
        host.publish();
        CHECK(host.composing.has_value());
        CHECK(host.shown() == u8"네가나");
        // 앱이 그 확정을 처리하기 전에 멈췄다.
        host.wait(20 * stalled);
        CHECK(host.composing.has_value());
        CHECK(host.shown() == u8"네가나");
        SECTION("the app takes it")
        {
            host.handle();
            CHECK(host.shown() == u8"네가나");
            host.commit(u8"나");
            host.handle();
            CHECK(host.draft.text == u8"네가나");
        }
        SECTION("the app drops it")
        {
            const text_edit_state untouched { host.draft };
            host.taken = [&untouched](text_edit_state& state) { state = untouched; };
            host.handle();
            CHECK(host.composing.has_value());
            CHECK(host.shown() == u8"네나");
            host.taken = {};
            host.commit(u8"나");
            host.handle();
            CHECK(host.draft.text == u8"네나");
        }
        CHECK(host.discarded == 0);
    }
    SECTION("the app applies only the last one")
    {
        typing_host host {};
        host.numberless = GENERATE(false, true);
        CAPTURE(host.numberless);
        const std::uint64_t sequence { type_put_aside(host, {}, {}, 2) };
        apply_later(host, sequence, 1);
        host.publish();
        CHECK(host.composing.has_value());
        CHECK(host.shown() == u8"가나");
        host.commit(u8"나");
        host.handle();
        CHECK(host.draft.text == u8"가나");
        CHECK(host.discarded == 0);
    }
    SECTION("characters are on their way too")
    {
        typing_host host {};
        host.numberless = GENERATE(false, true);
        CAPTURE(host.numberless);
        const std::uint64_t sequence { type_put_aside(host, {}, {}, 1) };
        host.commit(u8"가");
        host.type(U' ');
        host.type(U'.');
        host.type(U'\b');
        host.compose(u8"나");
        host.commit_then_compose(u8"나", u8"다");
        CHECK(host.shown() == u8"가 나다");
        apply_later(host, sequence, 0);
        host.publish();
        CHECK(host.composing.has_value());
        CHECK(host.shown() == u8"네가 나다");
        host.handle();
        host.commit(u8"다");
        host.handle();
        CHECK(host.draft.text == u8"네가 나다");
        CHECK(host.discarded == 0);
    }
    SECTION("the answer to a numbered draft is past the wait")
    {
        // 놓은 지 오래면 앱이 바꾼 글과 가리지 않는다.
        typing_host host {};
        settle(host, u8"하");
        const std::uint64_t sequence { type_put_aside(host, u8"하", {}, 1) };
        host.wait(stalled);
        apply_later(host, sequence, 0);
        host.publish();
        CHECK(host.composing.has_value() == false);
        CHECK(host.discarded == 1);
    }
}

// 번호가 돌아온 적이 있는 초안에서 앱이 편집을 처리하고도 글과 번호를 그대로 둔다. 처리한 tree부터 앱의 글을 보인다.
TEST_CASE("macOS IME shows the app's text once a commit is handled without an answer", "[macos][ime][late-commit]")
{
    using luil::text::text_edit_state;
    typing_host host {};
    settle(host, u8"하");
    int dropped { 0 };
    const text_edit_state untouched { host.draft };
    host.taken = [&dropped, &untouched](text_edit_state& state) {
        if (dropped-- > 0)
            state = untouched;
    };
    host.compose(u8"가");

    SECTION("nothing is being composed")
    {
        dropped = 1;
        host.commit(u8"가");
        CHECK(host.shown() == u8"하가");
        host.handle();
        CHECK(host.shown() == u8"하");
    }
    SECTION("the next syllable had started")
    {
        dropped = 1;
        host.commit_then_compose(u8"가", u8"나");
        CHECK(host.shown() == u8"하가나");
        host.handle();
        CHECK(host.composing.has_value());
        CHECK(host.shown() == u8"하나");
        host.commit(u8"나");
        host.handle();
        CHECK(host.draft.text == u8"하나");
    }
    SECTION("the syllables keep coming")
    {
        // 음절마다 기다리는 한도가 새로 잡힌다. 한도로는 놓을 때가 오지 않는다.
        dropped = GENERATE(1, 2);
        CAPTURE(dropped);
        const std::vector<std::u8string> syllables { u8"가", u8"나", u8"다", u8"라" };
        std::u8string kept { u8"하" };
        for (std::size_t index { 0 }; index + 1 < syllables.size(); ++index)
        {
            if (dropped <= 0)
                kept += syllables[index];
            host.commit_then_compose(syllables[index], syllables[index + 1]);
            host.handle();
            CHECK(host.composing.has_value());
            CHECK(host.shown() == kept + syllables[index + 1]);
            host.wait(std::chrono::milliseconds { 200 });
        }
        host.commit(syllables.back());
        host.handle();
        CHECK(host.draft.text == kept + syllables.back());
    }
    CHECK(host.discarded == 0);
}

// 결과를 모르는 입력과 함께 처리한 확정을 앱이 나중에 적용한다. 그 입력의 답이 와도 확정의 답은 아직이다.
TEST_CASE("macOS IME follows a commit applied after the key handled with it", "[macos][ime][late-commit]")
{
    constexpr std::chrono::milliseconds put_off { 130 };
    typing_host host {};
    host.numberless = GENERATE(false, true);
    const char32_t typed { GENERATE(U'\n', U' ') };
    CAPTURE(host.numberless, typed);
    settle(host, u8"말");
    host.holding = true;
    std::u8string before { u8"말" };
    if (typed == U'\n')
        host.key(insert_line_break);
    else
        host.type(typed);
    before += static_cast<char8_t>(typed);
    host.compose(u8"가");

    SECTION("the next syllable had started")
    {
        host.commit_then_compose(u8"가", u8"나");
        host.handle();
        CHECK(host.shown() == before + u8"나");
        // 조합 표시까지 처리한 frame이 하나 더 끼기도 한다.
        if (GENERATE(false, true))
            host.handle();
        host.wait(put_off);
        host.apply_held();
        CHECK(host.shown() == before + u8"가나");
    }
    SECTION("two commits are applied one by one")
    {
        host.commit_then_compose(u8"가", u8"하");
        host.commit_then_compose(u8"하", u8"나");
        host.handle();
        CHECK(host.shown() == before + u8"나");
        host.wait(put_off);
        host.apply_held();
        CHECK(host.shown() == before + u8"가나");
        host.wait(put_off);
        host.apply_held();
        CHECK(host.shown() == before + u8"가하나");
        before += u8"가";
    }
    SECTION("the next syllable starts after a pause")
    {
        host.commit(u8"가");
        host.handle();
        host.wait(put_off);
        host.compose(u8"나");
        CHECK(host.shown() == before + u8"나");
        host.handle();
        host.wait(put_off);
        host.apply_held();
        CHECK(host.shown() == before + u8"가나");
    }
    SECTION("the app is behind by a commit when the next one is sent")
    {
        host.commit_then_compose(u8"가", u8"하");
        host.commit_then_compose(u8"하", u8"다");
        host.handle(2);
        host.commit_then_compose(u8"다", u8"나");
        host.handle();
        CHECK(host.shown() == before + u8"나");
        for (const std::u8string_view syllable : { u8"가", u8"하", u8"다" })
        {
            host.wait(put_off);
            host.apply_held();
            before += syllable;
            CHECK(host.shown() == before + u8"나");
        }
    }
    CHECK(host.composing.has_value());
    CHECK(host.discarded == 0);
}

// 키와 함께 처리된 확정의 늦은 답을 받는다고 앱이 스스로 바꾼 글까지 봐주지 않는다.
TEST_CASE("macOS IME gives way to the app after the key and the commit handled with it", "[macos][ime][late-commit]")
{
    typing_host host {};
    host.numberless = GENERATE(false, true);
    CAPTURE(host.numberless);
    settle(host, u8"말");
    host.key(insert_line_break);
    host.compose(u8"가");

    SECTION("the commit came back with the key")
    {
        host.commit_then_compose(u8"가", u8"나");
        host.handle();
        REQUIRE(host.shown() == u8"말\n가나");
        SECTION("the app changes its text")
        {
            // 이미 든 확정을 한 번 더 얹은 글도 그 확정의 답이 아니다.
            const std::u8string changed { GENERATE(as<std::u8string> {}, u8"앱", u8"말\n가가") };
            luil::text::text_edit_set_text(host.draft, changed, true);
            host.publish();
            CHECK(host.discarded == 1);
            CHECK(host.shown() == changed);
        }
        SECTION("the next commits come late together")
        {
            host.holding = true;
            host.commit_then_compose(u8"나", u8"다");
            host.handle();
            host.commit_then_compose(u8"다", u8"라");
            host.handle();
            host.apply_held(2);
            CHECK(host.discarded == 0);
            CHECK(host.shown() == u8"말\n가나다라");
        }
    }
    SECTION("the commit is put aside")
    {
        host.holding = true;
        host.commit_then_compose(u8"가", u8"나");
        host.handle();
        REQUIRE(host.shown() == u8"말\n나");
        SECTION("the app changes its text")
        {
            luil::text::text_edit_set_text(host.draft, u8"앱", true);
            host.publish();
            CHECK(host.discarded == 1);
            CHECK(host.shown() == u8"앱");
        }
        SECTION("the commit repeats the text before it")
        {
            // 번호가 없으면 이미 적용된 확정과 갈리지 않는다.
            typing_host other {};
            other.numberless = host.numberless;
            settle(other, u8"말");
            other.key([](luil::text::text_edit_state&) {});
            other.compose(u8"말");
            other.holding = true;
            other.commit_then_compose(u8"말", u8"나");
            other.handle();
            other.apply_held();
            CHECK(other.discarded == (host.numberless ? 1 : 0));
            CHECK(other.shown() == (host.numberless ? u8"말말" : u8"말말나"));
        }
        SECTION("the app applies it past the wait")
        {
            host.wait(luil::macos::committed_shadow::acknowledge_wait);
            host.apply_held();
            CHECK(host.discarded == 1);
            CHECK(host.shown() == u8"말\n가");
        }
        SECTION("the app writes the same text on its own")
        {
            // 확정의 답과 갈리지 않는다. 앱의 글은 남고 조합은 그 위에서 이어진다.
            luil::text::text_edit_set_text(host.draft, u8"말\n가", true);
            host.publish();
            CHECK(host.discarded == (host.numberless ? 0 : 1));
            CHECK(host.shown() == (host.numberless ? u8"말\n가나" : u8"말\n가"));
        }
    }
}

// 앞선 키가 없으면 온 글이 확정의 답이다. 늦은 답을 더 받지 않는다.
TEST_CASE("macOS IME takes no late answer of a commit that already came back", "[macos][ime][late-commit]")
{
    typing_host host {};
    host.numberless = true;
    host.taken = [](luil::text::text_edit_state& state) { luil::text::text_edit_place_caret(state, 0, false); };
    host.compose(u8"가");
    host.commit_then_compose(u8"가", u8"나");
    host.handle();
    REQUIRE(host.shown() == u8"나가");
    REQUIRE(host.discarded == 0);
    luil::text::text_edit_set_text(host.draft, u8"가가", true);
    host.publish();
    CHECK(host.discarded == 1);
    CHECK(host.shown() == u8"가가");
}

// 번호를 돌려주지 않는 앱이 앞의 확정과 뒤의 확정을 한 tree에 싣는다. 이미 온 확정이 놓은 것으로 남으면 다음 답을 읽지 못한다.
TEST_CASE("macOS IME leaves no late answer behind when commits land together", "[macos][ime][late-commit]")
{
    // 번호를 돌려준 적이 없는 초안, 있는 초안, 번호를 돌려주지 않는 앱이다.
    const int numbers { GENERATE(0, 1, 2) };
    CAPTURE(numbers);
    typing_host host {};
    host.numberless = numbers == 2;
    settle(host, u8"말");
    if (numbers == 0)
    {
        host.draft = {};
        luil::text::text_edit_insert(host.draft, u8"말");
        host.publish();
    }
    host.holding = true;
    host.compose(u8"가");
    host.commit_then_compose(u8"가", u8"나");
    host.handle();
    REQUIRE(host.held.size() == 1);
    host.commit_then_compose(u8"나", u8"다");
    // '나'를 처리하는 차례에 둘을 함께 적용한다.
    const auto apply_both = [&host] {
        while (host.held.size() < 2)
            host.take_message();
        host.apply_held(2);
    };

    SECTION("the next two come late together")
    {
        apply_both();
        CHECK(host.shown() == u8"말가나다");
        host.commit_then_compose(u8"다", u8"라");
        host.handle();
        host.commit_then_compose(u8"라", u8"마");
        host.handle();
        REQUIRE(host.held.size() == 2);
        CHECK(host.shown() == u8"말가나마");
        host.apply_held(2);
        CHECK(host.discarded == 0);
        CHECK(host.shown() == u8"말가나다라마");
    }
    SECTION("one more is still on its way")
    {
        host.commit_then_compose(u8"다", u8"라");
        apply_both();
        CHECK(host.shown() == u8"말가나다라");
        // 앱이 그 확정을 처리하기 전에 멈췄다.
        host.wait(stalled);
        CHECK(host.shown() == u8"말가나다라");
        host.holding = false;
        host.handle();
        CHECK(host.discarded == 0);
        CHECK(host.shown() == u8"말가나다라");
    }
    SECTION("the app changes its text afterwards")
    {
        apply_both();
        // 이미 든 확정을 한 번 더 얹은 글이다.
        const std::u8string changed { GENERATE(as<std::u8string> {}, u8"말가나가", u8"말가나나", u8"말가나가나", u8"앱") };
        luil::text::text_edit_set_text(host.draft, changed, true);
        host.publish();
        CHECK(host.discarded == 1);
        CHECK(host.shown() == changed);
    }
    SECTION("the app changes its text instead")
    {
        const std::u8string changed { GENERATE(as<std::u8string> {}, u8"말가나앱", u8"말앱가나", u8"말나가") };
        host.handle();
        luil::text::text_edit_set_text(host.draft, changed, true);
        host.publish();
        CHECK(host.discarded == 1);
        CHECK(host.shown() == changed);
    }
    SECTION("the app writes the same text on its own")
    {
        // 뒤의 확정을 처리한 tree에 실려 오기도 하고, 그 다음 tree에 오기도 한다.
        while (host.held.size() < 2)
            host.take_message();
        const bool apart { GENERATE(false, true) };
        CAPTURE(apart);
        if (apart)
            host.publish();
        luil::text::text_edit_set_text(host.draft, u8"말가나", true);
        host.publish();
        // 확정의 답과 갈리지 않는다. 앱의 글은 남고 조합은 그 위에서 이어진다.
        const bool told { numbers == 1 && apart };
        CHECK(host.discarded == (told ? 1 : 0));
        CHECK(host.shown() == (told ? u8"말가나" : u8"말가나다"));
        // 번호가 돌아오는 초안에서는 두 확정의 답이 아직 온 것이 아니다.
        if (numbers == 1 && apart == false)
        {
            host.apply_held(2);
            CHECK(host.discarded == 0);
            CHECK(host.shown() == u8"말가나가나다");
        }
    }
    SECTION("the app writes the same text before it handles the second one")
    {
        // 아직 처리하지 않은 확정은 그 글에 들 수 없다. 뒤에 온다.
        host.holding = false;
        luil::text::text_edit_set_text(host.draft, u8"말가나", true);
        host.publish();
        host.handle();
        // 번호가 돌아오면 그 번호까지 답한 글이 다른 것이라 앱이 바꾼 것이다.
        CHECK(host.discarded == (host.numberless ? 0 : 1));
        CHECK(host.shown() == (host.numberless ? u8"말가나나다" : u8"말가나나"));
    }
}

// 놓은 확정 뒤에 친 글자를 지우면 놓은 확정까지 얹은 글이 처음 글과 같다. 아직 아무것도 적용되지 않은 글이다.
TEST_CASE("macOS IME does not take an unchanged text for commits that landed together", "[macos][ime][late-commit]")
{
    typing_host host {};
    host.numberless = true;
    luil::text::text_edit_set_text(host.draft, u8"말", true);
    host.publish();
    host.holding = true;
    host.compose(u8"가");
    host.commit(u8"가");
    host.handle();
    REQUIRE(host.shown() == u8"말");
    host.input_thread_stalled = true;
    host.type(U'\b');
    host.compose(u8"나");
    host.publish();
    CHECK(host.shown() == u8"나");
    host.apply_held();
    CHECK(host.discarded == 0);
    CHECK(host.composing.has_value());
}

// 앞의 확정을 버린 앱이 뒤의 것만 적용한 글도 답이다.
TEST_CASE("macOS IME takes a commit the app applies after dropping the one before it", "[macos][ime][late-commit]")
{
    typing_host host {};
    host.numberless = GENERATE(false, true);
    CAPTURE(host.numberless);
    if (GENERATE(false, true))
        settle(host, u8"말");
    const std::u8string before { host.draft.text };
    host.holding = true;
    host.compose(u8"가");
    SECTION("the next syllable had started")
    {
        host.commit_then_compose(u8"가", u8"나");
        host.handle();
        host.held.clear();
        host.wait(std::chrono::milliseconds { 200 });
        host.holding = false;
        host.commit_then_compose(u8"나", u8"다");
        host.handle();
    }
    SECTION("nothing was being composed and the next commit comes late")
    {
        host.commit(u8"가");
        host.handle();
        host.held.clear();
        host.wait(std::chrono::milliseconds { 200 });
        host.compose(u8"나");
        host.commit_then_compose(u8"나", u8"다");
        host.handle();
        CHECK(host.shown() == before + u8"다");
        host.wait(std::chrono::milliseconds { 200 });
        host.apply_held();
    }
    CHECK(host.composing.has_value());
    CHECK(host.shown() == before + u8"나다");
    CHECK(host.discarded == 0);
}

// 멈춘 앱에 글자를 오래 친다. 한도를 넘은 글자도 그림자에 있어야 이어 시작한 조합이 그 뒤에 선다.
TEST_CASE("macOS IME keeps every character typed while the app stalls", "[macos][ime][many-characters]")
{
    constexpr std::size_t count { 40 };
    typing_host host {};
    std::u8string begin {};
    std::u8string end(count, u8'a');
    char32_t character { U'a' };
    const std::size_t landed { GENERATE_COPY(std::size_t { 5 }, std::size_t { 35 }, count) };
    SECTION("characters")
    {
    }
    SECTION("backspaces")
    {
        begin = std::u8string(count, u8'a');
        end = {};
        character = U'\b';
    }
    CAPTURE(landed, begin.size());
    luil::text::text_edit_set_text(host.draft, begin, true);
    host.publish();
    for (std::size_t index { 0 }; index < count; ++index)
        host.type(character);
    CHECK(host.shown() == end);
    host.compose(u8"가");
    host.wait(stalled);
    CHECK(host.shown() == end + u8"가");

    host.handle(landed);
    CHECK(host.composing.has_value());
    host.commit_then_compose(u8"가", u8"나");
    host.handle();
    host.handle();
    CHECK(host.shown() == end + u8"가나");
    CHECK(host.discarded == 0);

    // 모두 답이 온 뒤에 바뀐 글은 앱이 바꾼 것이다.
    luil::text::text_edit_set_text(host.draft, u8"앱", true);
    host.publish();
    CHECK(host.discarded == 1);
    CHECK(host.shown() == u8"앱");
}

// 앱이 받아 둔 확정을 적용하면 아직 오지 않은 글자를 그 글 위에 다시 얹는다. 합친 글자도 저마다의 수만큼 얹는다.
TEST_CASE("macOS IME puts merged characters back on a late answer", "[macos][ime][many-characters]")
{
    typing_host host {};
    host.numberless = GENERATE(false, true);
    CAPTURE(host.numberless);
    luil::text::text_edit_set_text(host.draft, std::u8string(50, u8'b'), true);
    host.publish();
    host.holding = true;
    host.compose(u8"네");
    host.commit(u8"네");
    host.handle();
    host.holding = false;
    std::u8string end(50, u8'b');
    SECTION("characters")
    {
        for (int index { 0 }; index < 40; ++index)
            host.type(U'a');
        end += u8"네" + std::u8string(40, u8'a');
    }
    SECTION("backspaces")
    {
        for (int index { 0 }; index < 40; ++index)
            host.type(U'\b');
        // 늦게 온 음절부터 지운다.
        end = std::u8string(11, u8'b');
    }
    SECTION("characters and then backspaces")
    {
        for (int index { 0 }; index < 36; ++index)
            host.type(U'a');
        for (int index { 0 }; index < 4; ++index)
            host.type(U'\b');
        end += u8"네" + std::u8string(32, u8'a');
    }
    host.compose(u8"가");
    host.commit_then_compose(u8"가", u8"나");
    host.apply_held();
    CHECK(host.shown() == end + u8"가나");
    host.handle();
    host.commit(u8"나");
    host.handle();
    CHECK(host.draft.text == end + u8"가나");
    CHECK(host.discarded == 0);
}

// 표를 모르는 host에서는 글로만 가린다. 합친 글자가 모두 든 글이 답이다.
TEST_CASE("macOS IME reads merged characters without tickets by their whole text", "[macos][ime][many-characters]")
{
    luil::macos::committed_shadow shadow {};
    const luil::text_input_document empty {};
    for (int index { 0 }; index < 40; ++index)
        shadow.note_typed(name_field, U'a', empty, start);
    const std::u8string whole(40, u8'a');
    CHECK(shadow.resolve(name_field, empty, start).text == whole);
    const std::u8string part(35, u8'a');
    CHECK(shadow.resolve(name_field, { part, part.size(), part.size() }, start).text == part);
    CHECK(shadow.resolve(name_field, { whole, whole.size(), whole.size() }, start).text == whole);
    CHECK(shadow.resolve(name_field, { u8"앱", 3, 3 }, start).text == u8"앱");

    // 글자가 모두 온 글에서 그 뒤의 확정을 계속 기다린다.
    luil::macos::committed_shadow waiting {};
    const std::uint64_t sequence { waiting.record(name_field, empty, start) };
    const luil::text_input_document numbered { u8"", 0, 0, sequence };
    for (int index { 0 }; index < 40; ++index)
        waiting.note_typed(name_field, U'a', numbered, start);
    const std::u8string committed { whole + u8"가" };
    static_cast<void>(waiting.record(name_field, { committed, committed.size(), committed.size() }, start, numbered, whole));
    CHECK(waiting.resolve(name_field, { whole, whole.size(), whole.size(), sequence }, start + stalled).text == committed);
}

// 붙여넣기의 답을 기다리는 동안 글자를 친다. 조합 표시의 표를 모르면 글자를 친 때부터 `acknowledge_wait`까지 답을 기다린다.
TEST_CASE("macOS IME waits for a character typed after an unanswered paste", "[macos][ime][keys]")
{
    using luil::macos::composition_step;
    using luil::macos::committed_shadow;

    committed_shadow shadow {};
    const luil::text_input_document before { u8"말", 3, 3 };
    const luil::text_input_document pasted { u8"말붙임 ", 10, 10 };
    shadow.note_unnumbered(name_field, 1);
    shadow.note_typed(name_field, U' ', before, start);
    const luil::text_input_document base { shadow.resolve(name_field, before, start) };
    REQUIRE(base.text == u8"말 ");
    REQUIRE(shadow.settle(name_field, &base, before, 0, start).step == composition_step::keep);

    SECTION("the answer comes within the wait")
    {
        const luil::macos::composition_change change { shadow.settle(name_field, &base, pasted, 1, start + committed_shadow::acknowledge_wait - std::chrono::milliseconds { 1 }) };
        CHECK(change.step == composition_step::follow);
        CHECK(change.document.text == pasted.text);
    }
    SECTION("the answer comes past the wait")
    {
        CHECK(shadow.settle(name_field, &base, pasted, 1, start + committed_shadow::acknowledge_wait).step == composition_step::discard);
    }
}

// 글자는 input thread를 거치고 확정은 곧바로 간다. 앱이 글자를 처리하기 전에 그 뒤의 확정에 먼저 답한다.
TEST_CASE("macOS IME keeps a syllable when a commit is answered before the character it follows", "[macos][ime][keys]")
{
    typing_host host {};
    host.numberless = GENERATE(false, true);
    // 앱이 앞선 확정을 받아 두었으면 뒤늦은 답을 받는 한도도 함께 돈다.
    host.holding = GENERATE(false, true);
    CAPTURE(host.numberless, host.holding);
    settle(host, u8"말");
    host.wait(std::chrono::milliseconds { 50 });
    host.holding = false;
    if (host.held.empty() == false)
        host.apply_held();
    host.input_thread_stalled = true;
    host.type(U' ');
    host.compose(u8"가");
    host.commit_then_compose(u8"가", u8"나");
    host.commit_then_compose(u8"나", u8"다");
    host.handle();
    CHECK(host.shown() == u8"말가나다");
    host.input_thread_stalled = false;
    host.run_input_thread();
    host.handle();
    CHECK(host.shown() == u8"말가나 다");
    CHECK(host.discarded == 0);

    host.handle();
    luil::text::text_edit_set_text(host.draft, u8"앱", true);
    host.publish();
    CHECK(host.discarded == 1);
}

// 앱이 확정을 이어서 버린다. 처리한 tree마다 놓으므로 기다림이 확정마다 늘어나지 않는다.
TEST_CASE("macOS IME does not add up the waits of commits the app drops", "[macos][ime][late-commit]")
{
    constexpr std::chrono::milliseconds typing_time { 200 };
    using luil::macos::committed_shadow;

    typing_host host {};
    host.numberless = GENERATE(false, true);
    CAPTURE(host.numberless);
    settle(host, u8"말");
    host.holding = true;
    host.compose(u8"가");
    host.commit_then_compose(u8"가", u8"나");
    host.handle();
    CHECK(host.shown() == u8"말나");
    host.wait(typing_time);
    host.commit_then_compose(u8"나", u8"다");
    host.handle();
    CHECK(host.shown() == u8"말다");
    host.wait(typing_time);
    host.commit(u8"다");
    host.handle();
    CHECK(host.shown() == u8"말");
    host.compose(u8"라");
    CHECK(host.shown() == u8"말라");

    SECTION("the app changes its text at once")
    {
        luil::text::text_edit_set_text(host.draft, u8"앱", true);
        host.publish();
        CHECK(host.discarded == 1);
    }
    SECTION("the late answers end with the wait of the last one")
    {
        host.wait(committed_shadow::acknowledge_wait);
        host.apply_held(GENERATE(1, 3));
        CHECK(host.discarded == 1);
    }
    SECTION("an earlier commit is taken until the wait of the last one")
    {
        // 앞의 확정을 처리한 때부터는 한도가 지났다. 뒤의 확정까지 이어서 놓였으면 앞의 것도 함께 받는다.
        host.wait(committed_shadow::acknowledge_wait - std::chrono::milliseconds { 1 });
        host.apply_held();
        CHECK(host.discarded == 0);
        CHECK(host.shown() == u8"말가라");
    }
}

// 같은 칸에 다른 초안이 섰는데 그 번호가 마지막으로 본 번호와 막 보낸 번호 사이다. 번호만으로는 앞선 편집에 답한 것과 갈리지 않는다.
TEST_CASE("macOS IME waits on another draft whose number is between the seen and the sent one", "[macos][ime]")
{
    using luil::macos::committed_shadow;

    committed_shadow shadow {};
    const std::uint64_t seen { shadow.record(name_field, { u8"말", 3, 3 }, start) };
    const luil::text_input_document before { u8"말", 3, 3, seen };
    // 다른 칸에 보낸 편집이 번호를 쓴다.
    static_cast<void>(shadow.record(note_field, { u8"메", 3, 3 }, start));
    const std::uint64_t between { shadow.record(note_field, { u8"메모", 6, 6 }, start) };
    const std::uint64_t sent { shadow.record(name_field, { u8"말가", 6, 6 }, start, before, before.text) };
    REQUIRE(seen < between);
    REQUIRE(between < sent);
    const luil::text_input_document other { u8"다른 글", 10, 10, between };
    const clock::time_point last { start + committed_shadow::acknowledge_wait - std::chrono::milliseconds { 1 } };

    SECTION("the app has not handled the edit")
    {
        shadow.note_sent(sent, 7);
        static_cast<void>(shadow.settle(name_field, nullptr, other, 6, start));
        // 같은 tree를 여러 번 물어도 답이 같다.
        CHECK(shadow.resolve(name_field, other, last).text == u8"말가");
        CHECK(shadow.resolve(name_field, other, last).text == u8"말가");
        CHECK(shadow.resolve(name_field, other, start + committed_shadow::acknowledge_wait).text == other.text);
    }
    SECTION("the app has handled the edit")
    {
        shadow.note_sent(sent, 7);
        static_cast<void>(shadow.settle(name_field, nullptr, other, 7, start));
        CHECK(shadow.resolve(name_field, other, start).text == other.text);
    }
    SECTION("the ticket is unknown")
    {
        static_cast<void>(shadow.settle(name_field, nullptr, other, 0, start));
        CHECK(shadow.resolve(name_field, other, last).text == u8"말가");
        CHECK(shadow.resolve(name_field, other, start + committed_shadow::acknowledge_wait).text == other.text);
    }
    SECTION("the number is smaller than the seen one")
    {
        const luil::text_input_document anew { u8"다른 글", 10, 10, 0 };
        CHECK(shadow.resolve(name_field, anew, start).text == anew.text);
    }
}

// 확정 둘을 tree 하나에서 처리하며 앞의 것만 버린다. 뒤의 확정은 바탕 없는 `insert`라 앱의 글에 남는다.
TEST_CASE("macOS IME keeps the later commit when the app drops the earlier one in the same tree", "[macos][ime][late-commit]")
{
    typing_host host {};
    host.numberless = GENERATE(false, true);
    CAPTURE(host.numberless);
    settle(host, u8"말");
    host.holding = true;
    host.compose(u8"가");
    host.commit_then_compose(u8"가", u8"나");
    while (host.held.empty())
        host.take_message();
    host.holding = false;
    host.commit_then_compose(u8"나", u8"다");
    host.handle();
    CHECK(host.draft.text == u8"말나");
    // 번호가 돌아왔는데 글이 다르면 앱이 바꾼 것과 갈리지 않는다. 그 위에 선 조합은 버린다.
    CHECK(host.discarded == (host.numberless ? 0 : 1));
    CHECK(host.shown() == (host.numberless ? u8"말나다" : u8"말나"));
}

// 받아쓰기처럼 키도 조합도 없이 여러 줄이 한 번에 온다. 한 줄 칸은 첫 줄만, 여러 줄 칸은 줄 바꿈까지 받는다.
TEST_CASE("macOS IME puts text that came without a key into the field at once", "[macos][ime][keyless]")
{
    typing_host host {};
    host.multiline = GENERATE(false, true);
    CAPTURE(host.multiline);
    settle(host, u8"앞");
    host.insert(u8"둘\n셋");
    const std::u8string expected { host.multiline ? u8"앞둘\n셋" : u8"앞둘" };
    CHECK(host.inbox.size() == 2);
    // 답이 오기 전에 시작한 음절이 넣은 글 뒤에 선다.
    host.compose(u8"가");
    CHECK(host.shown() == expected + u8"가");
    host.commit(u8"가");
    host.handle();
    CHECK(host.draft.text == expected + u8"가");
    CHECK(host.discarded == 0);
}

// 앱이 확정을 받아 두고 그 뒤에 친 글자부터 넣는다. 낱말을 끝낸 Space가 확정보다 먼저 돌아온다.
TEST_CASE("macOS IME follows a commit applied after the character typed behind it", "[macos][ime][late-commit]")
{
    typing_host host {};
    host.numberless = GENERATE(false, true);
    CAPTURE(host.numberless);
    settle(host, u8"말");
    host.holding = true;
    host.compose(u8"가");
    host.commit(u8"가");
    host.type(U' ');

    SECTION("the next syllable had started")
    {
        host.compose(u8"나");
        host.handle();
        CHECK(host.shown() == u8"말 나");
        // 글자의 답을 다시 확인하는 조합 표시까지 처리한다.
        host.handle();
        host.apply_held();
        CHECK(host.shown() == u8"말 가나");
    }
    SECTION("the next syllable is committed before the held one lands")
    {
        host.handle();
        CHECK(host.shown() == u8"말 ");
        host.compose(u8"나");
        host.commit_then_compose(u8"나", u8"다");
        host.apply_held();
        CHECK(host.shown() == u8"말 가나다");
        host.handle();
        host.apply_held();
        CHECK(host.shown() == u8"말 가나다");
    }
    CHECK(host.discarded == 0);
}

// 놓은 확정이 있는데 키를 누르고 확정을 이어서 보냈다. 앱이 그 가운데까지만 처리한 tree를 낸다.
TEST_CASE("macOS IME follows held commits when the app is partway through the ones behind a key", "[macos][ime][late-commit]")
{
    typing_host host {};
    host.numberless = GENERATE(false, true);
    CAPTURE(host.numberless);
    settle(host, u8"말");
    host.holding = true;
    host.compose(u8"네");
    host.commit(u8"네");
    host.handle();
    REQUIRE(host.shown() == u8"말");
    host.key(insert_line_break);
    host.compose(u8"가");
    host.commit_then_compose(u8"가", u8"나");
    host.commit_then_compose(u8"나", u8"다");
    while (host.held.size() < 2)
        host.take_message();
    host.publish();
    host.handle();
    CHECK(host.shown() == u8"말\n다");
    std::u8string applied { u8"말\n" };
    for (const std::u8string_view syllable : { u8"네", u8"가", u8"나" })
    {
        host.apply_held();
        applied += syllable;
        CHECK(host.shown() == applied + u8"다");
    }
    CHECK(host.discarded == 0);
}

// 확정과 조합 표시가 앱의 inbox에 들지 못했다. 앞서 보낸 붙여넣기의 표는 그대로 안다.
TEST_CASE("macOS IME keeps waiting for a paste when the messages behind it are refused", "[macos][ime][keys]")
{
    using luil::macos::composition_step;
    using luil::macos::committed_shadow;

    committed_shadow shadow {};
    const luil::text_input_document before { u8"말", 3, 3 };
    shadow.note_unnumbered(name_field, 1);
    const std::uint64_t sent { shadow.record(name_field, { u8"말가", 6, 6 }, start, before, before.text) };
    shadow.note_sent(sent, 0);
    const luil::text_input_document base { shadow.resolve(name_field, before, start) };
    REQUIRE(base.text == u8"말가");
    shadow.note_message(0);
    REQUIRE(shadow.settle(name_field, &base, before, 0, start).step == composition_step::keep);

    const luil::text_input_document pasted { u8"말붙임", 9, 9 };
    const luil::macos::composition_change change { shadow.settle(name_field, &base, pasted, 1, start) };
    CHECK(change.step == composition_step::follow);
    CHECK(change.document.text == pasted.text);
}

// 답을 기다리다 초점을 옮겼다. 떠난 칸의 확정을 옮겨 간 칸의 글과 견주지 않는다.
TEST_CASE("macOS IME does not measure the commits of a field it left against another field", "[macos][ime][keys]")
{
    using luil::macos::composition_step;
    using luil::macos::committed_shadow;

    committed_shadow shadow {};
    const luil::text_input_document before { u8"말", 3, 3 };
    shadow.note_unnumbered(name_field, 1);
    const std::uint64_t sent { shadow.record(name_field, { u8"말가", 6, 6 }, start, before, before.text) };
    shadow.note_sent(sent, 2);
    // 앱이 둘을 처리한 tree에서 초점은 이미 다른 칸에 있다. 그 칸의 글에 확정을 얹은 글이 떠난 칸의 답일 수 없다.
    const luil::text_input_document other { u8"메모", 6, 6 };
    static_cast<void>(shadow.settle(note_field, nullptr, other, 2, start));
    const luil::text_input_document back { shadow.resolve(name_field, { u8"말가", 6, 6 }, start) };
    const luil::text_input_document changed { u8"메모가", 9, 9 };
    CHECK(shadow.settle(name_field, &back, changed, 2, start).step == composition_step::discard);
}

// 놓은 확정의 한도가 지났으면, 앱의 글이 놓은 확정과 새 확정을 얹은 글과 같아도 새 확정까지 온 것으로 세지 않는다. 앱이 그 글을
// 스스로 썼고 새 확정은 나중에 적용한다.
TEST_CASE("macOS IME does not count commits as landed together past the wait", "[macos][ime][late-commit]")
{
    using luil::macos::committed_shadow;

    typing_host host {};
    host.numberless = true;
    settle(host, u8"말");
    host.holding = true;
    host.compose(u8"가");
    host.commit(u8"가");
    host.handle();
    REQUIRE(host.shown() == u8"말");
    host.wait(committed_shadow::acknowledge_wait - std::chrono::milliseconds { 1 });
    host.compose(u8"나");
    host.commit_then_compose(u8"나", u8"다");
    host.wait(std::chrono::milliseconds { 1 });

    host.held.clear();
    while (host.held.empty())
        host.take_message();
    luil::text::text_edit_set_text(host.draft, u8"말가나", true);
    host.publish();
    CHECK(host.shown() == u8"말가나다");
    host.apply_held();
    CHECK(host.shown() == u8"말가나나다");
    CHECK(host.discarded == 0);
}

// 앞선 확정은 번호로 답이 왔고 그 뒤의 글자만 앱이 거절했다. 답이 온 확정까지 놓은 것으로 적으면 다음에 지운 글자를 앱의 글에서 한 번
// 더 지워 보인다.
TEST_CASE("macOS IME does not put aside a commit whose number came back", "[macos][ime][late-commit]")
{
    typing_host host {};
    settle(host, u8"말");
    host.refused = u8" ";
    host.compose(u8"가");
    host.commit(u8"가");
    host.type(U' ');
    host.handle();
    REQUIRE(host.draft.text == u8"말가");
    host.wait(luil::macos::committed_shadow::typed_wait);
    host.compose(u8"나");
    host.commit(u8"나");
    host.synchronize();
    luil::text::text_edit_set_text(host.draft, u8"말가앱", true);
    host.publish();
    host.type(U'\b');
    host.handle();
    REQUIRE(host.draft.text == u8"말가앱");
    CHECK(host.shown() == u8"말가앱");
}

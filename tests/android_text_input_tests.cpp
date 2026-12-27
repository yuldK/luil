#include "android/android_text_input.h"
#include "luil/ui/dialog_elements.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
    constexpr luil::text_input_target note { 7 };

    // 앱의 초점과 확정 글을 손으로 정하고, 앱으로 간 것을 모은다.
    class fake_host final : public luil::text_input_host
    {
    public:
        [[nodiscard]] std::optional<luil::text_input_target> focused_text_target() const override
        {
            return target;
        }

        [[nodiscard]] luil::text_input_document committed_document() const override
        {
            ++document_reads;
            luil::text_input_document answer { committed };
            if (writable_answers.has_value())
            {
                if (*writable_answers == 0)
                    answer.read_only = true;
                else
                    --*writable_answers;
            }
            return answer;
        }

        [[nodiscard]] luil::text_input_options input_options() const override
        {
            return options;
        }

        [[nodiscard]] std::optional<luil::rect_f> text_rect(const luil::text_input_document&, std::size_t, std::size_t) const override
        {
            return std::nullopt;
        }

        void post_composition(luil::text_composition_event event) override
        {
            compositions.push_back(std::move(event));
        }

        void post_edit(luil::text_edit_request request) override
        {
            edits.push_back(std::move(request));
        }

        std::optional<luil::text_input_target> target {};
        luil::text_input_document committed {};
        mutable std::size_t document_reads { 0 };
        // 값이 있으면 그 수만큼만 쓸 수 있는 칸으로 답하고 그 뒤로는 읽기 전용으로 답한다.
        mutable std::optional<std::size_t> writable_answers {};
        luil::text_input_options options {};
        std::vector<luil::text_composition_event> compositions {};
        std::vector<luil::text_edit_request> edits {};
        std::uint64_t ticket {};
        bool attached { true };
        bool locked { false };

        [[nodiscard]] bool retained_input_editable() const override
        {
            return attached && locked == false;
        }

        [[nodiscard]] bool retained_input_read_only() const override
        {
            return attached && locked;
        }

        [[nodiscard]] std::optional<std::uint64_t> post_focus_commit(luil::text_edit_request request) override
        {
            post_edit(std::move(request));
            return ticket;
        }

        [[nodiscard]] bool awaiting_focus_commit(const std::uint64_t) const override
        {
            return ticket != 0 && attached;
        }
    };

    struct fake_platform
    {
        [[nodiscard]] luil::android::ime_session::platform hooks()
        {
            return {
                .set_state = [this](const luil::android::ime_state& state) { sent.push_back(state); },
                .show_keyboard =
                    [this](const bool show, const bool secret) {
                        keyboard.push_back(show);
                        secret_keyboard.push_back(secret);
                    },
                .configure = [this](const luil::text_input_options& options) { configured.push_back(options); },
                .over_limit = [this](const luil::text_input_target target) { over_limit.push_back(target); },
                .restart = [this] { restarted_after.push_back(sent.size()); },
            };
        }

        // 연결을 다시 시작할 때마다 그때까지 넘긴 상태의 수다. 앱의 글을 넘긴 뒤에 불렸는지 본다.
        std::vector<std::size_t> restarted_after {};

        std::vector<luil::text_input_target> over_limit {};

        std::vector<luil::android::ime_state> sent {};
        std::vector<bool> keyboard {};
        // 키보드를 부를 때마다 암호 칸이었는가다 (`keyboard`와 같은 차례).
        std::vector<bool> secret_keyboard {};
        std::vector<luil::text_input_options> configured {};
    };

    // logic 노릇을 한다. 편집은 `host.edits`에 온 차례로 쌓이고 시험이 시킬 때만 처리한다.
    class slow_app
    {
    public:
        slow_app(fake_host& host, luil::android::ime_session& session) noexcept
            : host_ { &host }
            , session_ { &session }
        {
        }

        // 밀린 편집을 앞에서부터 처리한다.
        void handle(const std::size_t count = std::numeric_limits<std::size_t>::max())
        {
            for (std::size_t done { 0 }; done < count && handled_ < host_->edits.size(); ++done)
                luil::apply_text_edit(draft, host_->edits[handled_++], filter);
        }

        // 지금 초안을 실은 tree를 낸다. `later`는 앞 tree에서 지난 시간이다.
        void frame(const std::chrono::steady_clock::duration later = {})
        {
            elapsed_ += later;
            const auto view { luil::make_text_input_view(draft, std::nullopt, note) };
            host_->committed = { view.text, view.caret, view.anchor, numbered ? view.applied_sequence : std::uint64_t { 0 } };
            session_->synchronize(std::chrono::steady_clock::now() + elapsed_);
        }

        luil::text::text_edit_state draft {};
        luil::text_insert_filter filter {};
        // 거짓이면 처리 번호를 돌려주지 않는 앱이다.
        bool numbered { true };

    private:
        fake_host* host_ { nullptr };
        luil::android::ime_session* session_ { nullptr };
        std::size_t handled_ { 0 };
        std::chrono::steady_clock::duration elapsed_ {};
    };

    // 편집의 답을 기다리는 한도를 넘긴 간격이다.
    constexpr std::chrono::milliseconds past_the_wait { 530 };
}

TEST_CASE("Keyboard options change without replacing the focused document or its composition", "[android][ime]")
{
    fake_host host {};
    fake_platform platform {};
    luil::android::ime_session session { host, platform.hooks() };
    host.target = note;
    session.synchronize();
    REQUIRE(platform.configured.size() == 1u);
    const std::size_t documents { platform.sent.size() };
    host.options = { .kind = luil::text_input_kind::decimal, .action = luil::text_input_action::next, .signed_number = true };
    session.synchronize();
    REQUIRE(platform.configured.back() == host.options);
    REQUIRE(platform.sent.size() == documents);
    session.synchronize();
    REQUIRE(platform.configured.size() == 2u);
    session.accept({ .text = u8"12", .selection = { 2, 2 }, .composing = { 0, 2 } });
    host.options.action = luil::text_input_action::done;
    session.synchronize();
    REQUIRE(session.composing());
    REQUIRE(platform.configured.back().action == luil::text_input_action::next);
    REQUIRE(platform.sent.size() == documents);
    session.commit_composition();
    REQUIRE(session.composing() == false);
    REQUIRE(platform.sent.back().text == u8"12");
    REQUIRE(platform.sent.back().composing.defined() == false);
    session.synchronize();
    REQUIRE(platform.configured.back().action == luil::text_input_action::done);
}

TEST_CASE("A stable IME synchronization reads the focused document once", "[android][ime]")
{
    fake_host host {};
    fake_platform platform {};
    luil::android::ime_session session { host, platform.hooks() };
    host.target = note;
    host.committed.text.assign(60 * 1024, u8'x');
    host.committed.multiline = true;
    session.synchronize();

    const auto check_stable = [&] {
        const std::size_t sent { platform.sent.size() };
        host.document_reads = 0;
        session.synchronize();
        session.synchronize();
        CHECK(host.document_reads == 2u);
        CHECK(platform.sent.size() == sent);
    };

    check_stable();
    session.accept({ u8"한" + host.committed.text, { 1, 1 }, { 0, 1 } });
    REQUIRE(session.composing());
    check_stable();
    host.committed.read_only = true;
    session.synchronize();
    REQUIRE_FALSE(session.composing());
    check_stable();
}

TEST_CASE("The IME rereads the field after a keyboard callback changes it", "[android][ime]")
{
    fake_host host {};
    fake_platform platform {};
    auto hooks { platform.hooks() };
    bool move_focus { false };
    hooks.configure = [&](const luil::text_input_options& options) {
        if (options.action == luil::text_input_action::next)
        {
            host.committed = { u8"new", 3, 3 };
            if (move_focus)
                host.target = luil::text_input_target { 8 };
        }
    };
    hooks.show_keyboard = [&](const bool show, const bool secret) {
        if (show && secret)
            host.committed.text = u8"new";
    };
    luil::android::ime_session session { host, std::move(hooks) };
    host.target = note;
    host.committed = { u8"old", 3, 3 };
    session.synchronize();

    SECTION("the return key changes")
    {
        host.options.action = luil::text_input_action::next;
    }
    SECTION("the keyboard becomes a password keyboard")
    {
        host.committed.secret = true;
    }

    SECTION("the callback moved focus to another field")
    {
        move_focus = true;
        host.options.action = luil::text_input_action::next;
        session.synchronize();
        CHECK(session.target() == note);
        CHECK(platform.sent.size() == 1u);
    }

    session.synchronize();
    CHECK(session.target() == host.target);
    REQUIRE(platform.sent.size() == 2u);
    CHECK(platform.sent.back().text == u8"new");
    CHECK(platform.sent.back().selection == luil::android::ime_span { 3, 3 });
}

TEST_CASE("UTF-16 indexes and UTF-8 offsets meet at character boundaries", "[android][ime]")
{
    // 한글은 UTF-16에서 하나, UTF-8에서 셋이다. 이모지는 둘과 넷이다.
    const std::u8string text { u8"a한😀b" };
    REQUIRE(luil::android::utf8_offset_from_utf16(text, 0) == 0u);
    REQUIRE(luil::android::utf8_offset_from_utf16(text, 1) == 1u);
    REQUIRE(luil::android::utf8_offset_from_utf16(text, 2) == 4u);
    // surrogate 쌍 가운데는 글자 시작으로 돌린다.
    REQUIRE(luil::android::utf8_offset_from_utf16(text, 3) == 4u);
    REQUIRE(luil::android::utf8_offset_from_utf16(text, 4) == 8u);
    REQUIRE(luil::android::utf8_offset_from_utf16(text, 5) == 9u);
    REQUIRE(luil::android::utf8_offset_from_utf16(text, 99) == 9u);
    REQUIRE(luil::android::utf16_offset_from_utf8(text, 4) == 2);
    REQUIRE(luil::android::utf16_offset_from_utf8(text, 8) == 4);
    REQUIRE(luil::android::utf16_offset_from_utf8(text, 9) == 5);
}

TEST_CASE("Modified UTF-8 round trips emoji and nul", "[android][ime]")
{
    const std::u8string text { u8"가😀" };
    const std::string modified { luil::android::modified_utf8_from_utf8(text) };
    // 이모지는 surrogate 쌍이 3바이트씩 둘이다.
    REQUIRE(modified.size() == 3u + 6u);
    REQUIRE(luil::android::utf8_from_modified_utf8(modified) == text);

    // U+0000은 `C0 80`이다. 16진 이스케이프가 뒤 글자를 먹지 않게 글자 b를 따로 붙인다.
    const std::u8string with_nul { u8"a\0b", 3 };
    const std::string encoded { std::string { "a\xC0\x80" } + 'b' };
    REQUIRE(luil::android::modified_utf8_from_utf8(with_nul) == encoded);
    REQUIRE(luil::android::utf8_from_modified_utf8(encoded) == with_nul);
}

TEST_CASE("Focusing a text box hands its text to the IME and shows the keyboard", "[android][ime]")
{
    fake_host host {};
    fake_platform platform {};
    luil::android::ime_session session { host, platform.hooks() };

    host.target = note;
    host.committed = { u8"한글", 6, 3 };
    session.synchronize();
    REQUIRE(platform.keyboard == std::vector<bool> { true });
    REQUIRE(platform.sent.size() == 1u);
    REQUIRE(platform.sent[0].text == u8"한글");
    // 선택은 UTF-16 단위다 (anchor 1, caret 2).
    REQUIRE(platform.sent[0].selection == luil::android::ime_span { 1, 2 });
    REQUIRE(platform.sent[0].composing.defined() == false);

    // 같으면 다시 넘기지 않는다.
    session.synchronize();
    REQUIRE(platform.sent.size() == 1u);

    // 초점이 떠나면 키보드를 내린다.
    host.target.reset();
    session.synchronize();
    REQUIRE(platform.keyboard == std::vector<bool> { true, false });
}

TEST_CASE("Composition shows on screen and commits as one replacement", "[android][ime]")
{
    fake_host host {};
    fake_platform platform {};
    luil::android::ime_session session { host, platform.hooks() };
    host.target = note;
    session.synchronize();

    // 조합 중인 글은 화면에만 간다.
    session.accept({ u8"ㅎ", { 1, 1 }, { 0, 1 } });
    session.accept({ u8"하", { 1, 1 }, { 0, 1 } });
    REQUIRE(session.composing());
    REQUIRE(host.edits.empty());
    REQUIRE(host.compositions.size() == 2u);
    REQUIRE(host.compositions[1].text == u8"하");
    REQUIRE(host.compositions[1].composing);
    REQUIRE(host.compositions[1].caret == 3u);
    REQUIRE(host.compositions[1].composing_end == 3u);

    // 앱의 글이 그대로인 동안에는 조합을 건드리지 않는다.
    session.synchronize();
    REQUIRE(session.composing());
    REQUIRE(platform.sent.size() == 1u);

    // 조합이 끝나면 replace_all 하나로 확정하고 조합 표시를 거둔다.
    session.accept({ u8"한", { 1, 1 }, {} });
    REQUIRE(session.composing() == false);
    REQUIRE(host.edits.size() == 1u);
    REQUIRE(host.edits[0].command == luil::text::text_edit_command::replace_all);
    REQUIRE(host.edits[0].text == u8"한");
    REQUIRE(host.edits[0].offset == 3u);
    REQUIRE(host.compositions.back().composing == false);
}

TEST_CASE("App text that changes mid composition wins and restarts the IME", "[android][ime]")
{
    fake_host host {};
    fake_platform platform {};
    luil::android::ime_session session { host, platform.hooks() };
    host.target = note;
    host.committed = { u8"ab", 2, 2 };
    session.synchronize();
    session.accept({ u8"ab하", { 3, 3 }, { 2, 3 } });
    REQUIRE(session.composing());

    // caret만 움직인 것은 글을 바꾼 것이 아니다.
    host.committed = { u8"ab", 0, 0 };
    session.synchronize();
    REQUIRE(session.composing());
    REQUIRE(platform.sent.size() == 1u);

    // 앱이 글을 바꿨다. 조합 글은 확정하지 않고 버리고 앱의 글을 넘긴 뒤 연결을 다시 시작한다.
    host.committed = { u8"앱", 3, 3 };
    session.synchronize();
    REQUIRE(session.composing() == false);
    REQUIRE(host.edits.empty());
    REQUIRE(host.compositions.back().target == note);
    REQUIRE(host.compositions.back().composing == false);
    REQUIRE(platform.sent.size() == 2u);
    REQUIRE(platform.sent.back() == luil::android::ime_state { u8"앱", { 1, 1 }, {} });
    REQUIRE(platform.restarted_after == std::vector<std::size_t> { 2u });

    // 버린 조합을 뒤늦게 확정하지 않고, 같은 글을 다시 넘기지도 않는다.
    session.commit_composition();
    session.synchronize();
    REQUIRE(host.edits.empty());
    REQUIRE(platform.sent.size() == 2u);

    // 이어서 친 글은 앱의 글 위에 선다.
    session.accept({ u8"앱글", { 2, 2 }, {} });
    REQUIRE(host.edits.size() == 1u);
    REQUIRE(host.edits.back().base != nullptr);
    REQUIRE(*host.edits.back().base == u8"앱");
}

TEST_CASE("The echo of the last syllable does not discard the next composition", "[android][ime]")
{
    fake_host host {};
    fake_platform platform {};
    luil::android::ime_session session { host, platform.hooks() };
    host.target = note;
    session.synchronize();
    luil::text::text_edit_state draft {};
    const auto publish = [&] {
        const auto view { luil::make_text_input_view(draft, std::nullopt, note) };
        host.committed = { view.text, view.caret, view.anchor, view.applied_sequence };
        session.synchronize();
    };

    // 앞 음절을 확정하고 다음 음절을 조합한다. 앱은 아직 옛 글이다.
    session.accept({ u8"가", { 1, 1 }, {} });
    session.accept({ u8"가나", { 2, 2 }, { 1, 2 } });
    publish();
    REQUIRE(session.composing());
    luil::apply_text_edit(draft, host.edits[0]);
    publish();
    REQUIRE(session.composing());

    SECTION("The next commit stands on the last one")
    {
        session.accept({ u8"가나", { 2, 2 }, {} });
        REQUIRE(*host.edits[1].base == u8"가");
        luil::apply_text_edit(draft, host.edits[1]);
        REQUIRE(draft.text == u8"가나");
    }

    SECTION("A change the IME has not seen yet survives the commit")
    {
        luil::text::text_edit_set_text(draft, u8"", true);
        session.accept({ u8"가나", { 2, 2 }, {} });
        luil::apply_text_edit(draft, host.edits[1]);
        REQUIRE(draft.text.empty());
        // 거절된 편집의 번호도 돌아오므로 IME가 앱의 글을 다시 받는다.
        publish();
        REQUIRE(platform.sent.back().text.empty());
    }
    REQUIRE(platform.restarted_after.empty());
}

TEST_CASE("A press mid composition commits it and the tapped caret reaches the IME", "[android][ime]")
{
    fake_host host {};
    fake_platform platform {};
    luil::android::ime_session session { host, platform.hooks() };
    host.target = note;
    host.committed = { u8"ab", 2, 2 };
    session.synchronize();
    session.accept({ u8"ab하", { 3, 3 }, { 2, 3 } });
    REQUIRE(session.composing());

    // host가 누름을 넘기기 전에 확정한다. 확정 글이 앱으로, 조합 없는 상태가 IME로 간다.
    session.commit_composition();
    REQUIRE(session.composing() == false);
    REQUIRE(host.edits.size() == 1u);
    REQUIRE(host.edits[0].command == luil::text::text_edit_command::replace_all);
    REQUIRE(host.edits[0].text == u8"ab하");
    REQUIRE(host.edits[0].offset == 5u);
    REQUIRE(host.compositions.back().composing == false);
    REQUIRE(platform.sent.back().text == u8"ab하");
    REQUIRE(platform.sent.back().composing.defined() == false);
    const std::size_t sent { platform.sent.size() };

    // 앱이 확정을 적용하기 전의 snapshot으로는 IME를 되돌리지 않는다.
    session.synchronize();
    REQUIRE(platform.sent.size() == sent);

    // 앱이 확정 뒤에 탭이 놓은 caret(1)을 적용했다. 그 caret이 IME에 간다 — 조합 끝으로 되돌아가지 않는다.
    host.committed = { u8"ab하", 1, 1 };
    host.committed.applied_sequence = host.edits.back().sequence;
    session.synchronize();
    REQUIRE(platform.sent.size() == sent + 1u);
    REQUIRE(platform.sent.back().text == u8"ab하");
    REQUIRE(platform.sent.back().selection == luil::android::ime_span { 1, 1 });
    REQUIRE(host.edits.size() == 1u);
}

TEST_CASE("The IME is not rewound while its edit travels through logic", "[android][ime]")
{
    fake_host host {};
    fake_platform platform {};
    luil::android::ime_session session { host, platform.hooks() };
    host.target = note;
    host.committed = { u8"ab", 2, 2 };
    session.synchronize();
    REQUIRE(platform.sent.size() == 1u);

    // IME가 글자를 더했다. 앱은 아직 옛 글이다 — 그 사이에 옛 글을 넘기면 IME가 되돌아간다.
    session.accept({ u8"abc", { 3, 3 }, {} });
    REQUIRE(host.edits.size() == 1u);
    session.synchronize();
    REQUIRE(platform.sent.size() == 1u);

    // 앱이 받아들인 글이 돌아오면 넘길 것이 없다.
    host.committed = { u8"abc", 3, 3 };
    host.committed.applied_sequence = host.edits.back().sequence;
    session.synchronize();
    REQUIRE(platform.sent.size() == 1u);

    // 앱이 따로 바꾼 글(하드웨어 키, 붙여넣기)은 IME에 넘긴다.
    host.committed = { u8"abcd", 4, 4 };
    session.synchronize();
    REQUIRE(platform.sent.size() == 2u);
    REQUIRE(platform.sent[1].text == u8"abcd");
    REQUIRE(platform.sent[1].selection == luil::android::ime_span { 4, 4 });
}

TEST_CASE("Intermediate IME acknowledgements do not overwrite newer edits", "[android][ime]")
{
    fake_host host {};
    fake_platform platform {};
    luil::android::ime_session session { host, platform.hooks() };
    host.target = note;
    host.committed = { u8"ab", 2, 2 };
    session.synchronize();
    session.accept({ u8"abc", { 3, 3 }, {} });
    session.accept({ u8"abcd", { 4, 4 }, {} });
    REQUIRE(host.edits.size() == 2u);
    REQUIRE(host.edits[0].sequence < host.edits[1].sequence);

    // 첫 편집을 필터가 고친 경우도 중간 결과다.
    host.committed = { u8"ABC", 3, 3, host.edits[0].sequence };
    session.synchronize();
    REQUIRE(platform.sent.size() == 1u);
    host.committed = { u8"ABCD", 4, 4, host.edits[1].sequence };
    session.synchronize();
    REQUIRE(platform.sent.size() == 2u);
    REQUIRE(platform.sent.back().text == u8"ABCD");
    session.synchronize();
    REQUIRE(platform.sent.size() == 2u);
}

TEST_CASE("IME selections preserve their anchor across logic and snapshots", "[android][ime]")
{
    fake_host host {};
    fake_platform platform {};
    luil::android::ime_session session { host, platform.hooks() };
    host.target = note;
    host.committed = { u8"a한b", 5, 5 };
    session.synchronize();
    session.accept({ u8"a한b", { 2, 1 }, {} });
    REQUIRE(host.edits.size() == 1u);
    REQUIRE(host.edits.back().anchor == 4u);
    REQUIRE(host.edits.back().offset == 1u);

    // 앱의 초안은 IME가 받은 그 글이다.
    luil::text::text_edit_state state { u8"a한b", 5u, 5u };
    luil::apply_text_edit(state, host.edits.back());
    const auto view { luil::make_text_input_view(state, std::nullopt, note) };
    REQUIRE(view.anchor == 4u);
    REQUIRE(view.caret == 1u);
    REQUIRE(view.applied_sequence == host.edits.back().sequence);
    luil::text_input_element element { { luil::application_element_kind(0), u8"note" }, view, luil::text_input_config {} };
    REQUIRE(element.text_input()->applied_sequence == view.applied_sequence);
    host.committed = { state.text, state.caret, state.anchor, view.applied_sequence };
    session.synchronize();
    REQUIRE(platform.sent.size() == 1u);
    // 앱에서 선택을 바꾸면 그 방향도 IME로 돌아온다.
    host.committed.anchor = 0;
    session.synchronize();
    REQUIRE(platform.sent.back().selection == luil::android::ime_span { 0, 1 });
}

TEST_CASE("An acknowledged rejected edit restores the unchanged app document", "[android][ime]")
{
    fake_host host {};
    fake_platform platform {};
    luil::android::ime_session session { host, platform.hooks() };
    host.target = note;
    host.committed = { u8"ab", 2, 2 };
    session.synchronize();
    session.accept({ u8"abc", { 3, 3 }, {} });
    host.committed.applied_sequence = host.edits.back().sequence;
    session.synchronize();
    REQUIRE(platform.sent.size() == 2u);
    REQUIRE(platform.sent.back().text == u8"ab");
}

// 보내고 비우는 칸은 초안을 새로 짓기도 한다. 그러면 처리 번호도 0부터라 보낸 편집의 번호가 돌아오지 않는다.
TEST_CASE("A draft the app assigns anew replaces the text the IME sent", "[android][ime]")
{
    fake_host host {};
    fake_platform platform {};
    luil::android::ime_session session { host, platform.hooks() };
    host.target = note;
    session.synchronize();
    slow_app app { host, session };

    SECTION("A smaller number is a new draft and is loaded at once")
    {
        session.accept({ u8"안", { 1, 1 }, {} });
        app.handle();
        app.frame();
        session.accept({ u8"안녕", { 2, 2 }, {} });
        app.handle();
        app.draft = {};
        app.frame();
    }

    SECTION("A smaller number ends a composition that stands on the sent text")
    {
        session.accept({ u8"안", { 1, 1 }, {} });
        app.handle();
        app.frame();
        session.accept({ u8"안녕", { 2, 2 }, {} });
        session.accept({ u8"안녕하", { 3, 3 }, { 2, 3 } });
        app.handle();
        app.draft = {};
        app.frame();
        REQUIRE(session.composing() == false);
        REQUIRE(platform.restarted_after == std::vector<std::size_t> { platform.sent.size() });
    }

    // 답을 받은 뒤에 비운 것이다. 기다리는 편집이 없다.
    SECTION("A draft assigned after the answer is loaded at once")
    {
        session.accept({ u8"안", { 1, 1 }, {} });
        session.accept({ u8"안녕", { 2, 2 }, { 1, 2 } });
        app.handle();
        app.frame();
        REQUIRE(session.composing());
        app.draft = {};
        app.frame();
        REQUIRE(session.composing() == false);
    }

    // 새 초안이 뒤이은 편집을 물리치며 번호를 옮겼다.
    SECTION("A larger number is the answer of the new draft")
    {
        session.accept({ u8"안", { 1, 1 }, {} });
        app.handle();
        app.draft = {};
        session.accept({ u8"안녕", { 2, 2 }, {} });
        app.handle();
        REQUIRE(app.draft.text.empty());
        app.frame();
    }

    // 다른 초안이 같은 칸에 섰다. 그 번호는 이 연결이 보낸 편집의 것이 아니다.
    SECTION("A larger number that was never sent is another draft")
    {
        session.accept({ u8"안녕", { 2, 2 }, {} });
        app.handle();
        app.draft = {};
        app.draft.applied_sequence = std::numeric_limits<std::uint64_t>::max();
        app.frame();
    }

    // 처음 친 글을 한 묶음에서 처리하고 비웠다. 처리하지 않은 초안과 똑같이 보이므로 한도까지만 기다린다.
    SECTION("The same number is believed after the wait")
    {
        session.accept({ u8"네", { 1, 1 }, { 0, 1 } });
        session.accept({ u8"네\n", { 2, 2 }, {} });
        const std::size_t sent { platform.sent.size() };
        app.handle();
        app.draft = {};
        app.frame();
        REQUIRE(platform.sent.size() == sent);
        // 그 뒤에 새 tree가 오지 않아도 host가 깨어 다시 묻는다.
        REQUIRE(session.focus_wait_deadline().has_value());
        app.frame(past_the_wait);
        REQUIRE(session.focus_wait_deadline().has_value() == false);
    }

    // 비운 것을 알기 전에 다음 글을 조합하기 시작했다. 그 조합은 보낸 글 위에 서 있어 살릴 수 없지만, 한도에서 끊어야
    // 뒤이어 친 글이 빈 글 위에 선다.
    SECTION("The same number ends a composition that starts within the wait")
    {
        session.accept({ u8"네", { 1, 1 }, { 0, 1 } });
        session.accept({ u8"네\n", { 2, 2 }, {} });
        app.handle();
        app.draft = {};
        app.frame();
        session.accept({ u8"네가", { 2, 2 }, { 1, 2 } });
        app.frame();
        REQUIRE(session.composing());
        REQUIRE(session.focus_wait_deadline().has_value());
        app.frame(past_the_wait);
        REQUIRE(session.composing() == false);
        REQUIRE(platform.restarted_after == std::vector<std::size_t> { platform.sent.size() });
    }

    REQUIRE(platform.sent.back().text.empty());
    const std::size_t sent { platform.sent.size() };
    app.frame();
    REQUIRE(platform.sent.size() == sent);

    // 이어서 친 글은 빈 글 위에 선다.
    app.draft.applied_sequence = 0;
    app.frame();
    session.accept({ u8"다", { 1, 1 }, {} });
    REQUIRE(*host.edits.back().base == u8"");
    app.handle();
    REQUIRE(app.draft.text == u8"다");
}

// 새 초안도 그 전에 보낸 편집을 뒤늦게 처리해 번호를 돌려준다. 그 번호는 또 다른 초안의 것이 아니다.
TEST_CASE("A late answer from before a new draft does not end the syllables typed on it", "[android][ime]")
{
    fake_host host {};
    fake_platform platform {};
    luil::android::ime_session session { host, platform.hooks() };
    host.target = note;
    session.synchronize();
    slow_app app { host, session };
    session.accept({ u8"가", { 1, 1 }, {} });
    app.handle();
    app.frame();
    session.accept({ u8"가나", { 2, 2 }, {} });
    // 새 초안이 올 때 다음 음절을 조합하고 있었어도 같다. 그 조합은 비운 글 위에 서 있던 것이라 버린다.
    if (GENERATE(false, true))
        session.accept({ u8"가나버", { 3, 3 }, { 2, 3 } });
    app.draft = {};
    app.frame();
    REQUIRE(session.composing() == false);
    REQUIRE(platform.sent.back().text.empty());
    session.accept({ u8"다", { 1, 1 }, {} });
    session.accept({ u8"다라", { 2, 2 }, { 1, 2 } });
    app.handle(1);
    app.frame();
    REQUIRE(session.composing());
    session.accept({ u8"다라", { 2, 2 }, {} });
    app.handle();
    app.frame();
    REQUIRE(app.draft.text == u8"다라");
}

// logic이 오래 멈춰도 앱의 글은 옛것 그대로일 뿐이다. 그것을 앱이 바꾼 글로 읽으면 이어 친 음절이 모두 사라진다.
TEST_CASE("Syllables typed while the app stalls past the wait all land", "[android][ime]")
{
    fake_host host {};
    fake_platform platform {};
    luil::android::ime_session session { host, platform.hooks() };
    host.target = note;
    session.synchronize();
    slow_app app { host, session };
    session.accept({ u8"하", { 1, 1 }, {} });
    app.handle();
    app.frame();

    session.accept({ u8"하가", { 2, 2 }, {} });
    session.accept({ u8"하가나", { 3, 3 }, { 2, 3 } });
    app.frame(past_the_wait);
    app.frame(past_the_wait);
    REQUIRE(session.composing());
    // 시간으로 끝나지 않는 기다림은 host를 깨우지 않는다.
    REQUIRE(session.focus_wait_deadline().has_value() == false);
    session.accept({ u8"하가나", { 3, 3 }, {} });
    session.accept({ u8"하가나다", { 4, 4 }, { 3, 4 } });
    app.frame(past_the_wait);
    REQUIRE(session.composing());

    // 밀린 편집을 하나씩 처리하고 그 사이마다 다시 멈춘다.
    app.handle(1);
    app.frame(past_the_wait);
    app.frame(past_the_wait);
    REQUIRE(session.composing());
    app.handle(1);
    app.frame(past_the_wait);
    REQUIRE(session.composing());
    session.accept({ u8"하가나다", { 4, 4 }, {} });
    app.frame(past_the_wait);
    app.handle();
    app.frame();
    REQUIRE(app.draft.text == u8"하가나다");
    REQUIRE(platform.sent.size() == 1u);
    REQUIRE(platform.restarted_after.empty());
}

// 번호가 0인 초안에서는 멈춘 앱과 처리하고 새로 지은 초안이 똑같이 보인다. 한도 안의 답은 조합을 건드리지 않는다.
TEST_CASE("The first syllables of a draft land when the app answers within the wait", "[android][ime]")
{
    fake_host host {};
    fake_platform platform {};
    luil::android::ime_session session { host, platform.hooks() };
    host.target = note;
    session.synchronize();
    slow_app app { host, session };
    session.accept({ u8"가", { 1, 1 }, {} });
    session.accept({ u8"가나", { 2, 2 }, { 1, 2 } });
    app.frame(std::chrono::milliseconds { 300 });
    REQUIRE(session.composing());
    app.handle();
    app.frame(past_the_wait);
    REQUIRE(session.composing());
    session.accept({ u8"가나", { 2, 2 }, {} });
    app.handle();
    app.frame();
    REQUIRE(app.draft.text == u8"가나");
    REQUIRE(platform.sent.size() == 1u);
}

TEST_CASE("An edit the app drops without a number holds the IME only while the draft looks untouched", "[android][ime]")
{
    fake_host host {};
    fake_platform platform {};
    luil::android::ime_session session { host, platform.hooks() };
    host.target = note;
    session.synchronize();
    slow_app app { host, session };
    session.accept({ u8"가", { 1, 1 }, {} });
    app.handle();
    app.frame();
    const std::uint64_t answered { app.draft.applied_sequence };
    REQUIRE(answered != 0u);

    // 앱이 이 편집을 버렸다. 글과 번호가 그대로라 아직 처리하지 않은 것과 같다.
    session.accept({ u8"가x", { 2, 2 }, {} });
    app.frame(past_the_wait);
    REQUIRE(platform.sent.size() == 1u);
    REQUIRE(session.focus_wait_deadline().has_value() == false);

    SECTION("The answer of the next edit brings the app text back")
    {
        session.accept({ u8"가xy", { 3, 3 }, {} });
        luil::apply_text_edit(app.draft, host.edits.back());
        app.frame();
        REQUIRE(platform.sent.back().text == u8"가");
    }

    SECTION("Another text without an answer is believed after the wait")
    {
        session.accept({ u8"가xy", { 3, 3 }, { 2, 3 } });
        luil::text::text_edit_set_text(app.draft, u8"앱", true);
        REQUIRE(app.draft.applied_sequence == answered);
        // 번호가 그대로인 다른 글이다. 편집의 답이 뒤따라올 수 있어 한도까지 기다린다.
        host.committed = { app.draft.text, app.draft.caret, app.draft.anchor, answered };
        session.synchronize();
        REQUIRE(session.composing());
        REQUIRE(session.focus_wait_deadline().has_value());
        app.frame(past_the_wait);
        REQUIRE(session.composing() == false);
        REQUIRE(platform.sent.back().text == u8"앱");
        REQUIRE(session.focus_wait_deadline().has_value() == false);
    }

    SECTION("Detaching drops the wait")
    {
        luil::text::text_edit_set_text(app.draft, u8"앱", true);
        host.committed = { app.draft.text, app.draft.caret, app.draft.anchor, answered };
        session.synchronize();
        session.detach();
        REQUIRE(session.focus_wait_deadline().has_value() == false);
        app.frame();
        REQUIRE(platform.sent.back().text == u8"앱");
    }
}

TEST_CASE("A view without edit numbers is matched by its text", "[android][ime]")
{
    fake_host host {};
    fake_platform platform {};
    luil::android::ime_session session { host, platform.hooks() };
    host.target = note;
    session.synchronize();
    slow_app app { host, session };
    app.numbered = false;
    session.accept({ u8"가", { 1, 1 }, {} });
    // 앱이 아직 옛 글이다. 되돌리지 않는다.
    app.frame();
    REQUIRE(platform.sent.size() == 1u);

    SECTION("The echo is the answer")
    {
        app.handle();
        app.frame();
        REQUIRE(platform.sent.size() == 1u);
        // 그 뒤의 변경은 기다리지 않고 곧바로 본다.
        luil::text::text_edit_set_text(app.draft, u8"", true);
        app.frame();
        REQUIRE(platform.sent.back().text.empty());
        REQUIRE(platform.sent.size() == 2u);
    }

    SECTION("An edit the app changed is loaded after the wait")
    {
        app.filter = [](std::u8string_view) { return std::u8string { u8"나" }; };
        app.handle();
        app.frame();
        REQUIRE(platform.sent.size() == 1u);
        app.frame(past_the_wait);
        REQUIRE(platform.sent.back().text == u8"나");
    }
}

// 읽기 전용이라 보내지 않은 글이 IME의 문서에 남으면 다음 확정이 앱에 없는 바탕을 싣고 가 거절된다.
TEST_CASE("Text dropped because the box became read-only does not stay in the IME document", "[android][ime]")
{
    fake_host host {};
    fake_platform platform {};
    luil::android::ime_session session { host, platform.hooks() };
    host.target = note;
    host.committed = { u8"가", 3, 3 };
    session.synchronize();
    const std::size_t handed { platform.sent.size() };

    bool restarts { true };
    SECTION("the composition is committed by a press")
    {
        session.accept({ u8"가나", { 2, 2 }, { 1, 2 } });
        host.writable_answers = 0;
        session.commit_composition();
    }
    SECTION("the box answers once and is read-only the next time it is asked")
    {
        session.accept({ u8"가나", { 2, 2 }, { 1, 2 } });
        host.writable_answers = 1;
        session.accept({ u8"가나", { 2, 2 }, {} });
    }
    SECTION("text written without a composition")
    {
        host.writable_answers = 1;
        session.accept({ u8"가나", { 2, 2 }, {} });
    }
    SECTION("text deleted without a composition")
    {
        host.writable_answers = 1;
        session.accept({ u8"", { 0, 0 }, {} });
    }
    SECTION("the composition ends because the IME state went over the limit")
    {
        session.accept({ u8"가나", { 2, 2 }, { 1, 2 } });
        host.writable_answers = 1;
        session.reject_oversized();
    }
    SECTION("the session sees the box read-only while composing")
    {
        session.accept({ u8"가나", { 2, 2 }, { 1, 2 } });
        host.writable_answers = 0;
        session.synchronize();
        restarts = false;
    }
    REQUIRE(host.edits.empty());
    REQUIRE(session.composing() == false);
    // 화면의 조합 표시도 거뒀다.
    REQUIRE((host.compositions.empty() || host.compositions.back().composing == false));
    // IME는 앱의 글로 돌아갔다.
    REQUIRE(platform.sent.size() == handed + 1);
    REQUIRE(platform.sent.back().text == u8"가");
    REQUIRE(platform.sent.back().composing.defined() == false);
    // 앱의 글을 넘긴 뒤에 연결을 다시 시작했다. 동기화가 본 읽기 전용은 키보드를 내리고, 다시 띄울 때 연결을 세운다.
    REQUIRE(platform.restarted_after == (restarts ? std::vector<std::size_t> { handed + 1 } : std::vector<std::size_t> {}));

    // 다시 쓸 수 있게 되면 다음 확정은 앱의 글을 바탕으로 간다.
    host.writable_answers.reset();
    session.synchronize();
    session.accept({ u8"가다", { 2, 2 }, { 1, 2 } });
    session.accept({ u8"가다", { 2, 2 }, {} });
    REQUIRE(host.edits.size() == 1u);
    REQUIRE(host.edits[0].text == u8"가다");
    REQUIRE(host.edits[0].base != nullptr);
    REQUIRE(*host.edits[0].base == u8"가");
}

TEST_CASE("A commit dropped by a read-only answer keeps the syllable the app has not answered yet", "[android][ime]")
{
    fake_host host {};
    fake_platform platform {};
    luil::android::ime_session session { host, platform.hooks() };
    slow_app app { host, session };
    host.target = note;
    app.frame();
    session.accept({ u8"가", { 1, 1 }, { 0, 1 } });
    session.accept({ u8"가", { 1, 1 }, {} });
    REQUIRE(host.edits.size() == 1u);

    session.accept({ u8"가나", { 2, 2 }, { 1, 2 } });
    host.writable_answers = 1;
    session.accept({ u8"가나", { 2, 2 }, {} });
    host.writable_answers.reset();
    REQUIRE(host.edits.size() == 1u);
    REQUIRE(platform.sent.back().text == u8"가");

    // 앞 음절의 답은 여전히 그 편집의 답이고, 이어 친 음절이 그 위에 들어간다.
    session.accept({ u8"가다", { 2, 2 }, { 1, 2 } });
    app.handle();
    app.frame();
    REQUIRE(session.composing());
    session.accept({ u8"가다", { 2, 2 }, {} });
    app.handle();
    app.frame();
    REQUIRE(app.draft.text == u8"가다");
}

TEST_CASE("Moving the focus mid composition commits it to the old box", "[android][ime]")
{
    fake_host host {};
    fake_platform platform {};
    luil::android::ime_session session { host, platform.hooks() };
    host.target = note;
    session.synchronize();
    session.accept({ u8"가", { 1, 1 }, { 0, 1 } });

    host.target = luil::text_input_target { 8 };
    host.committed = { u8"other", 5, 5 };
    session.synchronize();
    REQUIRE(host.edits.size() == 1u);
    REQUIRE(host.edits[0].target == note);
    REQUIRE(host.edits[0].text == u8"가");
    REQUIRE(host.compositions.back().target == note);
    REQUIRE(host.compositions.back().composing == false);
    // 새 칸의 글을 IME에 넘긴다. 키보드는 이미 떠 있다.
    REQUIRE(platform.sent.back().text == u8"other");
    REQUIRE(platform.keyboard == std::vector<bool> { true });
}

TEST_CASE("An IME focus transfer waits for one commit to the old editable box", "[android][ime]")
{
    fake_host host {};
    fake_platform platform {};
    luil::android::ime_session session { host, platform.hooks() };
    host.target = note;
    session.synchronize();
    session.accept({ u8"가", { 1, 1 }, { 0, 1 } });
    host.ticket = 17;
    SECTION("Programmatic focus remains on the composing target until the edit is handled")
    {
        REQUIRE_FALSE(session.prepare_focus_change());
        REQUIRE_FALSE(session.prepare_focus_change());
        REQUIRE(host.target == note);
        REQUIRE(host.edits.size() == 1);
        host.ticket = 0;
        REQUIRE(session.prepare_focus_change());
        REQUIRE(host.edits.size() == 1);
        return;
    }
    host.target = luil::text_input_target { 8 };
    host.committed.read_only = true;
    session.synchronize();
    session.synchronize();
    REQUIRE(session.target() == note);
    REQUIRE(host.edits.size() == 1u);
    REQUIRE(host.edits.front().target == note);
    REQUIRE(host.edits.front().text == u8"가");
    SECTION("Another focus request wins after acknowledgement")
    {
        host.target = luil::text_input_target { 9 };
        host.ticket = 0;
    }
    SECTION("Removing the old screen cancels the wait")
    {
        host.attached = false;
        host.target.reset();
    }
    session.synchronize();
    REQUIRE(session.target() == host.target);
    REQUIRE(host.edits.size() == 1u);
}

TEST_CASE("An IME focus transfer commits once to a removed box and stops waiting at the limit", "[android][ime]")
{
    fake_host host {};
    fake_platform platform {};
    luil::android::ime_session session { host, platform.hooks() };
    host.target = note;
    session.synchronize();
    session.accept({ u8"가", { 1, 1 }, { 0, 1 } });
    host.ticket = 17;
    SECTION("A box that left the screen still receives the composed text")
    {
        host.attached = false;
        REQUIRE(session.prepare_focus_change());
        REQUIRE(host.edits.size() == 1u);
        REQUIRE(host.edits.front().target == note);
        REQUIRE(host.edits.front().text == u8"가");
        REQUIRE(host.compositions.back().target == note);
        REQUIRE(host.compositions.back().composing == false);
        // 한 번만 보낸다.
        REQUIRE(session.prepare_focus_change());
        REQUIRE(host.edits.size() == 1u);
    }
    SECTION("A box that became read-only drops the composition")
    {
        host.locked = true;
        REQUIRE(session.prepare_focus_change());
        REQUIRE(host.edits.empty());
        REQUIRE(host.compositions.back().composing == false);
    }
    SECTION("The wait for the app ends at the limit")
    {
        const auto start { std::chrono::steady_clock::now() };
        const auto limit { luil::android::ime_session::focus_commit_wait };
        REQUIRE_FALSE(session.prepare_focus_change(start));
        REQUIRE_FALSE(session.prepare_focus_change(start + limit - std::chrono::milliseconds { 1 }));
        // 앱이 처리한 tree를 내지 않아도 한도에서 넘어간다. 확정은 다시 보내지 않는다.
        REQUIRE(session.prepare_focus_change(start + limit));
        REQUIRE(host.edits.size() == 1u);
        // 새 칸으로 옮겨 가고 그 칸의 입력을 받는다.
        host.target = luil::text_input_target { 8 };
        host.committed = { u8"other", 5, 5 };
        session.synchronize(start + limit);
        REQUIRE(session.target() == host.target);
        session.accept({ u8"others", { 6, 6 }, {} });
        REQUIRE(host.edits.size() == 2u);
        REQUIRE(host.edits.back().target == luil::text_input_target { 8 });
    }
}

TEST_CASE("A newline from the IME becomes Enter in a single line box", "[android][ime]")
{
    fake_host host {};
    fake_platform platform {};
    int submitted { 0 };
    luil::android::ime_session::platform hooks { platform.hooks() };
    hooks.submit = [&submitted] { ++submitted; };
    luil::android::ime_session session { host, std::move(hooks) };
    host.target = note;
    host.committed = { u8"한글", 6, 6 };
    session.synchronize();

    // 키보드의 Enter가 줄바꿈을 글로 넣었다. 칸에는 들이지 않고 Enter로 보낸다.
    session.accept({ u8"한글\n", { 3, 3 }, {} });
    REQUIRE(submitted == 1);
    REQUIRE(host.edits.empty());
    // IME의 글에서도 걷어 낸다.
    REQUIRE(platform.sent.back().text == u8"한글");
    REQUIRE(platform.sent.back().selection == luil::android::ime_span { 2, 2 });
}

TEST_CASE("Enter from the IME over a selection keeps the selected text", "[android][ime]")
{
    fake_host host {};
    fake_platform platform {};
    std::size_t edits_at_submit { 0 };
    int submitted { 0 };
    luil::android::ime_session::platform hooks { platform.hooks() };
    hooks.submit = [&] {
        ++submitted;
        edits_at_submit = host.edits.size();
    };
    luil::android::ime_session session { host, std::move(hooks) };
    host.target = note;

    // IME는 고른 글을 줄 바꿈으로 바꾼 글 전체를 보낸다. Enter는 글을 바꾸지 않으므로 고른 글과 선택을 되살린다.
    SECTION("the whole text")
    {
        host.committed = { u8"가나", 6, 0 };
        session.synchronize();
        session.accept({ u8"\n", { 1, 1 }, {} });
        REQUIRE(host.edits.empty());
        REQUIRE(platform.sent.back().text == u8"가나");
        REQUIRE(platform.sent.back().selection == luil::android::ime_span { 0, 2 });
    }
    SECTION("a part selected backwards")
    {
        host.committed = { u8"가나다", 3, 6 };
        session.synchronize();
        session.accept({ u8"가\n다", { 2, 2 }, {} });
        REQUIRE(host.edits.empty());
        REQUIRE(platform.sent.back().text == u8"가나다");
        REQUIRE(platform.sent.back().selection == luil::android::ime_span { 2, 1 });
    }
    SECTION("the text being composed")
    {
        host.committed = { u8"가", 3, 3 };
        session.synchronize();
        session.accept({ u8"가나", { 2, 2 }, { 1, 2 } });
        session.accept({ u8"가\n", { 2, 2 }, {} });
        REQUIRE(session.composing() == false);
        REQUIRE(edits_at_submit == 1u);
        REQUIRE(host.edits.back().text == u8"가나");
        REQUIRE(host.edits.back().offset == 6u);
        REQUIRE(platform.sent.back().text == u8"가나");
    }

    REQUIRE(submitted == 1);
}

TEST_CASE("Text with line breaks from the IME keeps its first line in a single line box and does not submit", "[android][ime]")
{
    fake_host host {};
    fake_platform platform {};
    int submitted { 0 };
    luil::android::ime_session::platform hooks { platform.hooks() };
    hooks.submit = [&submitted] { ++submitted; };
    luil::android::ime_session session { host, std::move(hooks) };
    host.target = note;

    SECTION("in the middle of the text, keeping what follows")
    {
        host.committed = { u8"앞뒤", 3, 3 };
        session.synchronize();
        session.accept({ u8"앞one\r\ntwo뒤", { 9, 9 }, {} });
        REQUIRE(host.edits.size() == 1u);
        REQUIRE(host.edits.back().text == u8"앞one뒤");
        REQUIRE(host.edits.back().offset == 6u);
        REQUIRE(host.edits.back().anchor == 6u);
        REQUIRE(platform.sent.back().text == u8"앞one뒤");
        REQUIRE(platform.sent.back().selection == luil::android::ime_span { 4, 4 });
    }
    SECTION("a trailing break after a password or an address")
    {
        session.synchronize();
        // GameTextInput의 한 줄 거르개는 LF만 지우므로 CRLF는 CR로 온다.
        session.accept({ u8"secret\r", { 7, 7 }, {} });
        REQUIRE(host.edits.size() == 1u);
        REQUIRE(host.edits.back().text == u8"secret");
        REQUIRE(platform.sent.back().selection == luil::android::ime_span { 6, 6 });
    }
    SECTION("a trailing line feed")
    {
        session.synchronize();
        session.accept({ u8"secret\n", { 7, 7 }, {} });
        REQUIRE(host.edits.back().text == u8"secret");
    }
    SECTION("a tab ends the line too")
    {
        session.synchronize();
        session.accept({ u8"name\tvalue", { 10, 10 }, {} });
        REQUIRE(host.edits.back().text == u8"name");
    }
    SECTION("pasted text that begins like the text after it")
    {
        host.committed = { u8"line", 0, 0 };
        session.synchronize();
        session.accept({ u8"line\rfooline", { 8, 8 }, {} });
        REQUIRE(host.edits.back().text == u8"lineline");
        REQUIRE(host.edits.back().offset == 4u);
    }
    SECTION("a first line that shares its leading bytes with the replaced character")
    {
        // 두 글자는 UTF-8의 앞 두 바이트가 같다. 바이트로 찾은 구간이 글자를 가르지 않는다.
        host.committed = { u8"가", 0, 3 };
        session.synchronize();
        session.accept({ u8"각\rx", { 3, 3 }, {} });
        REQUIRE(host.edits.size() == 1u);
        REQUIRE(host.edits.back().text == u8"각");
        REQUIRE(host.edits.back().offset == 3u);
        REQUIRE(platform.sent.back().text == u8"각");
        REQUIRE(platform.sent.back().selection == luil::android::ime_span { 1, 1 });
    }
    SECTION("a leading break puts nothing in")
    {
        host.committed = { u8"ab", 2, 2 };
        session.synchronize();
        session.accept({ u8"ab\r\nfoo", { 7, 7 }, {} });
        REQUIRE(host.edits.empty());
        REQUIRE(platform.sent.back().text == u8"ab");
        REQUIRE(platform.sent.back().selection == luil::android::ime_span { 2, 2 });
    }

    REQUIRE(submitted == 0);
}

TEST_CASE("Single line IME filtering respects the text being replaced", "[android][ime]")
{
    fake_host host {};
    fake_platform platform {};
    int submitted { 0 };
    auto hooks { platform.hooks() };
    hooks.submit = [&submitted] { ++submitted; };
    luil::android::ime_session session { host, std::move(hooks) };
    host.target = note;
    host.committed = { u8"abc", 3, 0 };

    SECTION("a rejected paste leaves the text and selection in place")
    {
        session.synchronize();
        session.accept({ u8"\tX", { 2, 2 }, {} });
        session.accept({ u8"\rX", { 2, 2 }, {} });
        CHECK(host.edits.empty());
        CHECK(platform.sent.back().text == u8"abc");
        CHECK(platform.sent.back().selection == luil::android::ime_span { 0, 3 });
    }
    SECTION("the first line repeats the prefix of the selected text")
    {
        session.synchronize();
        session.accept({ u8"ab\n", { 3, 3 }, {} });
        REQUIRE(host.edits.size() == 1u);
        CHECK(host.edits.back().text == u8"ab");
        CHECK(host.edits.back().offset == 2u);
        CHECK(platform.sent.back().selection == luil::android::ime_span { 2, 2 });
    }
    SECTION("the first line repeats the entire selection")
    {
        session.synchronize();
        session.accept({ u8"abc\n", { 4, 4 }, {} });
        CHECK(platform.sent.back().text == u8"abc");
        CHECK(platform.sent.back().selection == luil::android::ime_span { 3, 3 });
    }
    SECTION("a reversed selection keeps both ends of the document")
    {
        host.committed = { u8"앞가나뒤", 3, 9 };
        session.synchronize();
        session.accept({ u8"앞\rX뒤", { 3, 3 }, {} });
        REQUIRE(host.edits.empty());
        CHECK(platform.sent.back().selection == luil::android::ime_span { 3, 1 });
        session.accept({ u8"앞가\n뒤", { 3, 3 }, {} });
        REQUIRE(host.edits.size() == 1u);
        CHECK(host.edits.back().text == u8"앞가뒤");
        CHECK(host.edits.back().offset == 6u);
    }
    SECTION("an explicit deletion still clears the selection")
    {
        session.synchronize();
        session.accept({ u8"", { 0, 0 }, {} });
        REQUIRE(host.edits.size() == 1u);
        CHECK(host.edits.back().text.empty());
    }

    CHECK(submitted == 0);
}

TEST_CASE("A single line IME distinguishes replacing marked text from pressing Enter", "[android][ios][ime]")
{
    fake_host host {};
    fake_platform platform {};
    int submitted { 0 };
    auto hooks { platform.hooks() };
    hooks.submit = [&submitted] { ++submitted; };
    luil::android::ime_session session { host, std::move(hooks) };
    host.target = note;
    host.committed = { u8"abc", 3, 3 };
    session.synchronize();

    SECTION("the input method supplies a range outside its selection")
    {
        session.accept({ u8"ab\n", { 3, 3 }, {} }, { 0, 3 });
    }
    SECTION("the preceding marked range covers the unchanged prefix")
    {
        session.accept({ u8"abc", { 3, 3 }, { 0, 3 } });
        session.accept({ u8"ab\n", { 3, 3 }, {} });
    }
    SECTION("the pasted first line is still marked")
    {
        session.accept({ u8"abc", { 3, 3 }, { 0, 3 } });
        session.accept({ u8"ab\n", { 3, 3 }, { 0, 3 } });
    }
    SECTION("Enter within the composition preserves the following text")
    {
        session.accept({ u8"abc", { 1, 1 }, { 0, 3 } });
        session.accept({ u8"a\nbc", { 2, 2 }, {} });
        CHECK(submitted == 1);
        CHECK_FALSE(session.composing());
        CHECK(platform.sent.back().text == u8"abc");
        return;
    }
    SECTION("the marked text was typed into an empty field")
    {
        host.committed = {};
        session.synchronize();
        session.accept({ u8"abc", { 3, 3 }, { 0, 3 } });
        session.accept({ u8"ab\n", { 3, 3 }, {} });
        REQUIRE(host.edits.size() == 1u);
        CHECK(host.edits.back().text == u8"ab");
        CHECK(host.edits.back().replacement == luil::text::text_change { 0, 0, 2 });
        CHECK(submitted == 0);
        return;
    }
    SECTION("the marked text is followed by an explicit Enter")
    {
        session.accept({ u8"abc", { 3, 3 }, { 0, 3 } });
        session.accept({ u8"abc\n", { 4, 4 }, {} }, { 3, 3 });
        CHECK(submitted == 1);
        CHECK_FALSE(session.composing());
        CHECK(platform.sent.back().text == u8"abc");
        return;
    }
    SECTION("the paste repeats the entire marked text")
    {
        session.accept({ u8"abc", { 3, 3 }, { 0, 3 } });
        session.accept({ u8"abc\n", { 4, 4 }, {} }, { 0, 3 });
        CHECK(submitted == 0);
        CHECK_FALSE(session.composing());
        CHECK(platform.sent.back().text == u8"abc");
        return;
    }
    SECTION("a UTF-16 replacement leaves both neighbours in place")
    {
        host.committed = { u8"😀abc끝", 10, 10 };
        session.synchronize();
        session.accept({ u8"😀ab\n끝", { 5, 5 }, {} }, { 2, 5 });
        REQUIRE(host.edits.size() == 1u);
        CHECK(host.edits.back().text == u8"😀ab끝");
        CHECK(host.edits.back().offset == 6u);
        CHECK(host.edits.back().replacement == luil::text::text_change { 4, 3, 2 });
        CHECK(submitted == 0);
        return;
    }

    REQUIRE(host.edits.size() == 1u);
    CHECK(host.edits.back().text == u8"ab");
    CHECK(host.edits.back().replacement == luil::text::text_change { 0, 3, 2 });
    CHECK_FALSE(session.composing());
    CHECK(submitted == 0);
}

TEST_CASE("A mobile reconversion keeps the replacement relative to the original document", "[android][ios][ime]")
{
    fake_host host {};
    fake_platform platform {};
    luil::android::ime_session session { host, platform.hooks() };
    host.target = note;
    host.committed = { u8"1207", 4, 4 };
    session.synchronize();

    SECTION("the input method replaces a marked range without a selection")
    {
        session.accept({ u8"1207", { 4, 4 }, { 2, 4 } });
        session.accept({ u8"12.7", { 4, 4 }, {} });
    }
    SECTION("the selection does not explain a new composition")
    {
        session.accept({ u8"12.7", { 4, 4 }, { 2, 4 } });
        session.accept({ u8"12.7", { 4, 4 }, {} });
    }
    SECTION("the input method specifies the range")
    {
        session.accept({ u8"12.7", { 4, 4 }, {} }, { 2, 4 });
    }
    SECTION("the input method rewrites part of a composition and changes focus")
    {
        session.accept({ u8"12한글7", { 5, 5 }, { 2, 5 } }, { 2, 4 });
        session.accept({ u8"12.7", { 4, 4 }, { 2, 4 } }, { 2, 4 });
        REQUIRE(session.prepare_focus_change());
    }
    SECTION("the input method explicitly commits after editing")
    {
        session.accept({ u8"12.7", { 4, 4 }, { 2, 4 } }, { 2, 4 });
        session.commit_composition();
    }

    REQUIRE(host.edits.size() == 1u);
    REQUIRE(host.edits.front().base != nullptr);
    CHECK(*host.edits.front().base == u8"1207");
    CHECK(host.edits.front().text == u8"12.7");
    CHECK(host.edits.front().replacement == luil::text::text_change { 2, 2, 2 });
}

TEST_CASE("A break already in a single line draft does not submit when the text changes", "[android][ime]")
{
    fake_host host {};
    fake_platform platform {};
    int submitted { 0 };
    luil::android::ime_session::platform hooks { platform.hooks() };
    hooks.submit = [&submitted] { ++submitted; };
    luil::android::ime_session session { host, std::move(hooks) };
    host.target = note;
    host.committed = { u8"a\nb", 3, 3 };
    session.synchronize();

    // 앱이 담아 둔 줄 바꿈은 새로 들어온 것이 아니다.
    session.accept({ u8"a\nbc", { 4, 4 }, {} });
    REQUIRE(host.edits.back().text == u8"a\nbc");
    // caret만 옮긴 상태도 같다.
    session.accept({ u8"a\nbc", { 0, 0 }, {} });
    REQUIRE(host.edits.back().text == u8"a\nbc");
    REQUIRE(host.edits.back().offset == 0u);
    REQUIRE(submitted == 0);
}

TEST_CASE("Enter from the IME while composing commits the composed text before submitting", "[android][ime]")
{
    fake_host host {};
    fake_platform platform {};
    std::size_t edits_at_submit { 0 };
    int submitted { 0 };
    luil::android::ime_session::platform hooks { platform.hooks() };
    hooks.submit = [&] {
        ++submitted;
        edits_at_submit = host.edits.size();
    };
    luil::android::ime_session session { host, std::move(hooks) };
    host.target = note;
    session.synchronize();

    session.accept({ u8"한", { 1, 1 }, { 0, 1 } });
    REQUIRE(session.composing());
    session.accept({ u8"한\n", { 2, 2 }, { 0, 1 } });
    REQUIRE(session.composing() == false);
    REQUIRE(submitted == 1);
    REQUIRE(edits_at_submit == 1u);
    REQUIRE(host.edits.back().text == u8"한");
}

TEST_CASE("A dismissed keyboard comes back when the box is pressed again", "[android][ime]")
{
    fake_host host {};
    fake_platform platform {};
    luil::android::ime_session session { host, platform.hooks() };
    host.target = note;
    session.synchronize();

    session.set_keyboard_visible(false);
    session.request_keyboard();
    REQUIRE(platform.keyboard == std::vector<bool> { true, true });
    // 이미 떠 있으면 다시 부르지 않는다.
    session.request_keyboard();
    REQUIRE(platform.keyboard.size() == 2u);

    // 창이 사라지면 키보드를 내리고, 다시 생기면 다시 붙인다.
    session.detach();
    REQUIRE(platform.keyboard.back() == false);
    session.synchronize();
    REQUIRE(platform.keyboard.back());
}

TEST_CASE("Moving into a password box with the keyboard up rebuilds it as a password keyboard", "[android][ime][secret]")
{
    fake_host host {};
    fake_platform platform {};
    luil::android::ime_session session { host, platform.hooks() };
    host.target = note;
    host.committed = { u8"user", 4, 4 };
    session.synchronize();
    REQUIRE(platform.keyboard == std::vector<bool> { true });
    REQUIRE(platform.secret_keyboard == std::vector<bool> { false });

    // 일반 칸에서 일반 칸으로는 다시 세우지 않는다 (지금처럼).
    host.target = luil::text_input_target { 8 };
    host.committed = { u8"host", 4, 4 };
    session.synchronize();
    REQUIRE(platform.keyboard.size() == 1u);

    // 키보드가 떠 있는 채로 암호 칸에 서면 암호 키보드로 다시 세운다.
    host.target = luil::text_input_target { 9 };
    host.committed = { u8"", 0, 0 };
    host.committed.secret = true;
    session.synchronize();
    REQUIRE(platform.keyboard == std::vector<bool> { true, true });
    REQUIRE(platform.secret_keyboard == std::vector<bool> { false, true });
    // IME는 진짜 글을 받는다 — 가리는 것은 그리기의 일이다.
    REQUIRE(platform.sent.back().text.empty());

    // 같은 칸에서 다시 맞춰도 더 부르지 않는다.
    session.synchronize();
    REQUIRE(platform.keyboard.size() == 2u);

    // 일반 칸으로 돌아오면 일반 키보드로 다시 세운다.
    host.target = note;
    host.committed = { u8"user", 4, 4 };
    session.synchronize();
    REQUIRE(platform.secret_keyboard == std::vector<bool> { false, true, false });
}

TEST_CASE("A dismissed keyboard on a password box comes back as a password keyboard", "[android][ime][secret]")
{
    fake_host host {};
    fake_platform platform {};
    luil::android::ime_session session { host, platform.hooks() };
    host.target = note;
    host.committed.secret = true;
    session.synchronize();
    REQUIRE(platform.secret_keyboard == std::vector<bool> { true });

    // 사용자가 내린 동안 칸이 풀려도 부르지 않고, 다시 띄울 때 지금 종류로 띄운다.
    session.set_keyboard_visible(false);
    host.committed.secret = false;
    session.synchronize();
    REQUIRE(platform.keyboard.size() == 1u);
    session.request_keyboard();
    REQUIRE(platform.secret_keyboard == std::vector<bool> { true, false });

    // 떠 있는 채로 같은 칸이 암호 칸이 되면 다시 세운다.
    host.committed.secret = true;
    session.synchronize();
    REQUIRE(platform.secret_keyboard == std::vector<bool> { true, false, true });
    REQUIRE(platform.keyboard.back());
}

TEST_CASE("A newline from the IME stays text in a multiline box", "[android][ime][multiline]")
{
    fake_host host {};
    fake_platform platform {};
    int submitted { 0 };
    luil::android::ime_session::platform hooks { platform.hooks() };
    hooks.submit = [&submitted] { ++submitted; };
    luil::android::ime_session session { host, std::move(hooks) };
    host.target = note;
    host.committed = { u8"한글", 6, 6 };
    host.committed.multiline = true;
    session.synchronize();

    // 여러 줄 칸의 Enter는 줄 바꿈이다. 걷어 내지도 Enter로 보내지도 않는다.
    session.accept({ u8"한글\n", { 3, 3 }, {} });
    REQUIRE(submitted == 0);
    REQUIRE(host.edits.size() == 1u);
    REQUIRE(host.edits.back().command == luil::text::text_edit_command::replace_all);
    REQUIRE(host.edits.back().text == u8"한글\n");
    REQUIRE(host.edits.back().offset == 7u);
}

TEST_CASE("Moving between a single line and a multiline box rebuilds the keyboard", "[android][ime][multiline]")
{
    // 설정이 같아도 Enter 단추의 뜻이 바뀌므로 다시 세운다.
    fake_host host {};
    fake_platform platform {};
    luil::android::ime_session session { host, platform.hooks() };
    host.target = note;
    session.synchronize();
    const std::size_t configured { platform.configured.size() };

    host.target = luil::text_input_target { 8 };
    host.committed.multiline = true;
    session.synchronize();
    REQUIRE(platform.configured.size() == configured + 1u);
    // 그대로면 다시 세우지 않는다.
    session.synchronize();
    REQUIRE(platform.configured.size() == configured + 1u);

    host.target = note;
    host.committed.multiline = false;
    session.synchronize();
    REQUIRE(platform.configured.size() == configured + 2u);
}

TEST_CASE("The modified UTF-8 size matches the converted text", "[android][ime][limit]")
{
    const std::u8string text { u8"a\0b한😀", 10 };
    REQUIRE(luil::android::modified_utf8_size(text) == luil::android::modified_utf8_from_utf8(text).size());
    REQUIRE(luil::android::modified_utf8_size(u8"") == 0u);
}

TEST_CASE("A text at the IME limit is handed over and one byte more blocks the box", "[android][ime][limit]")
{
    fake_host host {};
    fake_platform platform {};
    luil::android::ime_session session { host, platform.hooks() };
    host.target = note;
    host.committed = { std::u8string(luil::android::ime_text_limit, u8'a'), 0, 0 };
    host.committed.multiline = true;
    session.synchronize();
    REQUIRE(platform.sent.size() == 1u);
    REQUIRE(platform.sent.back().text.size() == luil::android::ime_text_limit);
    REQUIRE(platform.keyboard == std::vector<bool> { true });
    REQUIRE(platform.over_limit.empty());

    // 앱이 한 byte를 더했다 (붙여넣기). 글을 넘기지 않고 IME를 비우고 키보드를 내리고 알린다.
    host.committed.text.push_back(u8'b');
    session.synchronize();
    REQUIRE(platform.sent.size() == 2u);
    REQUIRE(platform.sent.back().text.empty());
    REQUIRE(platform.keyboard == std::vector<bool> { true, false });
    REQUIRE(platform.over_limit == std::vector<luil::text_input_target> { note });

    // 비운 IME에서 온 상태로 칸을 덮지 않는다. 다시 눌러도 키보드는 뜨지 않는다.
    session.accept({ u8"x", { 1, 1 }, {} });
    session.accept({ u8"ㅎ", { 1, 1 }, { 0, 1 } });
    session.request_keyboard();
    REQUIRE(host.edits.empty());
    REQUIRE(host.compositions.empty());
    REQUIRE(platform.keyboard == std::vector<bool> { true, false });

    // 긴 채로 바뀌는 동안은 다시 알리지 않는다.
    host.committed.caret = 1;
    host.committed.anchor = 1;
    session.synchronize();
    REQUIRE(platform.sent.size() == 2u);
    REQUIRE(platform.over_limit.size() == 1u);

    // 상한 안으로 돌아오면 다시 넘기고, 다시 누르면 키보드가 뜬다.
    host.committed = { u8"short", 5, 5 };
    host.committed.multiline = true;
    session.synchronize();
    REQUIRE(platform.sent.back().text == u8"short");
    session.request_keyboard();
    REQUIRE(platform.keyboard == std::vector<bool> { true, false, true });
    session.accept({ u8"shorts", { 6, 6 }, {} });
    REQUIRE(host.edits.size() == 1u);
}

TEST_CASE("Focusing a box over the IME limit never hands over the text of another box", "[android][ime][limit]")
{
    fake_host host {};
    fake_platform platform {};
    luil::android::ime_session session { host, platform.hooks() };
    host.target = note;
    host.committed = { u8"secret", 6, 6 };
    session.synchronize();

    // 상한은 modified UTF-8의 byte로 잰다. 이모지는 4 byte가 6 byte가 된다.
    std::u8string emoji {};
    while (luil::android::modified_utf8_size(emoji) <= luil::android::ime_text_limit)
        emoji += u8"😀";
    REQUIRE(emoji.size() < luil::android::ime_text_limit);

    const luil::text_input_target big { 8 };
    host.target = big;
    host.committed = { emoji, 0, 0 };
    session.synchronize();
    REQUIRE(platform.sent.back().text.empty());
    REQUIRE(platform.keyboard == std::vector<bool> { true, false });
    REQUIRE(platform.over_limit == std::vector<luil::text_input_target> { big });
    session.accept({ u8"secret!", { 7, 7 }, {} });
    REQUIRE(host.edits.empty());

    // 상한 안의 칸으로 옮기면 그 칸은 평소와 같다.
    host.target = note;
    host.committed = { u8"ok", 2, 2 };
    session.synchronize();
    REQUIRE(platform.sent.back().text == u8"ok");
    REQUIRE(platform.keyboard == std::vector<bool> { true, false, true });
}

TEST_CASE("A read-only box over the IME limit reports nothing until it can be edited", "[android][ime][limit]")
{
    fake_host host {};
    fake_platform platform {};
    luil::android::ime_session session { host, platform.hooks() };
    host.target = note;
    host.committed = { std::u8string(luil::android::ime_text_limit + 1, u8'a'), 0, 0 };
    host.committed.read_only = true;
    session.synchronize();
    REQUIRE(platform.over_limit.empty());
    REQUIRE(platform.keyboard.empty());

    host.committed.read_only = false;
    session.synchronize();
    REQUIRE(platform.over_limit == std::vector<luil::text_input_target> { note });
    REQUIRE(platform.keyboard.empty());
}

TEST_CASE("A platform without a text buffer edits a box over the default IME limit", "[android][ime][limit]")
{
    fake_host host {};
    fake_platform platform {};
    luil::android::ime_session::platform hooks { platform.hooks() };
    hooks.text_limit = std::numeric_limits<std::size_t>::max();
    luil::android::ime_session session { host, std::move(hooks) };
    const std::u8string text(luil::android::ime_text_limit + 1, u8'a');
    const auto end { static_cast<std::int32_t>(text.size()) };
    host.target = note;
    host.committed = { text, text.size(), text.size() };
    session.synchronize();
    REQUIRE(platform.sent.size() == 1u);
    REQUIRE(platform.sent.back().text == text);
    REQUIRE(platform.keyboard == std::vector<bool> { true });

    // 상한을 넘은 채로 친 글도 버리지 않는다.
    session.accept({ text + u8"b", { end + 1, end + 1 }, {} });
    REQUIRE(host.edits.size() == 1u);
    REQUIRE(host.edits.back().text == text + u8"b");
    REQUIRE(platform.sent.size() == 1u);
    REQUIRE(platform.over_limit.empty());
}

TEST_CASE("IME input that would cross the limit is dropped and the IME is restored", "[android][ime][limit]")
{
    fake_host host {};
    fake_platform platform {};
    luil::android::ime_session session { host, platform.hooks() };
    const std::u8string full(luil::android::ime_text_limit, u8'a');
    const auto end { static_cast<std::int32_t>(full.size()) };
    host.target = note;
    host.committed = { full, full.size(), full.size() };
    host.committed.multiline = true;
    session.synchronize();

    SECTION("A committed character over the limit is not applied")
    {
        session.accept({ full + u8"b", { end + 1, end + 1 }, {} });
        REQUIRE(host.edits.empty());
        REQUIRE(platform.sent.size() == 2u);
        REQUIRE(platform.sent.back().text == full);
        REQUIRE(platform.over_limit == std::vector<luil::text_input_target> { note });
        // 칸 자체는 상한 안이라 키보드는 그대로다.
        REQUIRE(platform.keyboard == std::vector<bool> { true });
    }
    SECTION("A state the platform refused to read commits the last composition it did receive")
    {
        const std::u8string shorter(full.size() - 3, u8'a');
        session.accept({ shorter + u8"한", { end - 2, end - 2 }, { end - 3, end - 2 } });
        REQUIRE(session.composing());
        session.reject_oversized();
        REQUIRE(session.composing() == false);
        REQUIRE(host.edits.size() == 1u);
        REQUIRE(host.edits.back().text == shorter + u8"한");
        REQUIRE(host.compositions.back().composing == false);
        REQUIRE(platform.sent.back().text == shorter + u8"한");
        REQUIRE(platform.sent.back().composing.defined() == false);
        REQUIRE(platform.over_limit.size() == 1u);
    }
    SECTION("A refused state is ignored when no box has the focus")
    {
        host.target.reset();
        session.synchronize();
        session.reject_oversized();
        REQUIRE(platform.over_limit.empty());
        REQUIRE(platform.sent.size() == 1u);
    }
}

namespace {
    // 마지막 조합 표시다. 없을 때 글을 읽으면 던진다. 제품이 틀려 조합이 없으면 시험이 멈추지 않고 그 자리에서 실패한다.
    class shown_composition : public std::optional<luil::text_composition_event>
    {
    public:
        using optional::optional;
        using optional::operator=;

        [[nodiscard]] const luil::text_composition_event* operator->() const
        {
            return &value();
        }
    };

    // 입력의 표까지 흉내 낸 host와 앱이다. 키는 input thread를 거쳐 앱의 inbox에 들어가고, 조합 표시와 확정, 붙여넣기는 곧바로
    // 들어간다. tree에는 그것을 짓기 전에 처리한 표가 실린다. 모두 시험이 시킬 때만 움직인다.
    class ticketed_app final : public luil::text_input_host
    {
    public:
        using work = std::function<void(luil::text::text_edit_state&)>;

        [[nodiscard]] std::optional<luil::text_input_target> focused_text_target() const override
        {
            return target;
        }

        [[nodiscard]] luil::text_input_document committed_document() const override
        {
            return tree_;
        }

        [[nodiscard]] std::optional<luil::rect_f> text_rect(const luil::text_input_document&, std::size_t, std::size_t) const override
        {
            return std::nullopt;
        }

        void post_composition(luil::text_composition_event event) override
        {
            shown = event.composing ? std::optional { std::move(event) } : std::nullopt;
            post({});
        }

        void post_edit(luil::text_edit_request request) override
        {
            ++edits;
            if (drops_edits)
            {
                post({});
                return;
            }
            post([this, request = std::move(request)](luil::text::text_edit_state& state) {
                if (holds_edits)
                    held_edits_.push_back(request);
                else
                    apply(state, request);
            });
        }

        [[nodiscard]] std::uint64_t posted_ticket() const override
        {
            return posted_;
        }

        [[nodiscard]] std::uint64_t handled_ticket() const override
        {
            return tree_ticket_;
        }

        [[nodiscard]] static work edit(const luil::text::text_edit_command command, const std::u8string& text = {})
        {
            luil::text_edit_request request {};
            request.target = note;
            request.command = command;
            request.text = text;
            return [request](luil::text::text_edit_state& state) { luil::apply_text_edit(state, request); };
        }

        [[nodiscard]] static work clear()
        {
            return [](luil::text::text_edit_state& state) { state = {}; };
        }

        [[nodiscard]] std::optional<std::uint64_t> post_focus_commit(luil::text_edit_request request) override
        {
            post_edit(std::move(request));
            return posted_;
        }

        [[nodiscard]] bool awaiting_focus_commit(const std::uint64_t ticket) const override
        {
            return holds_focus && tree_ticket_ < ticket;
        }

        // 앱의 inbox에 넣는다.
        void post(work message)
        {
            inbox_.emplace_back(++posted_, std::move(message));
        }

        // 하드웨어 키나 키보드의 확정 동작이다.
        void press(work message)
        {
            keys_.emplace_back(++last_key_, std::move(message));
            session->note_key(last_key_);
        }

        // 편집 메뉴의 붙여넣기다. UI thread가 앱에 곧바로 보낸다.
        void paste(work message)
        {
            post(std::move(message));
            session->note_posted_edit();
        }

        // input thread가 밀린 키를 처리하고 UI thread에 알린다.
        void input(const std::size_t count = std::numeric_limits<std::size_t>::max())
        {
            for (std::size_t done { 0 }; done < count && keys_.empty() == false; ++done)
            {
                if (keys_.front().second)
                    post(std::move(keys_.front().second));
                const std::uint64_t ticket { keys_.front().first };
                keys_.erase(keys_.begin());
                session->note_input_report(ticket);
            }
        }

        // 앱이 밀린 메시지를 앞에서부터 처리한다.
        void handle(const std::size_t count = std::numeric_limits<std::size_t>::max())
        {
            for (std::size_t done { 0 }; done < count && inbox_.empty() == false; ++done)
            {
                if (inbox_.front().second)
                    inbox_.front().second(draft);
                handled_ = inbox_.front().first;
                inbox_.erase(inbox_.begin());
            }
        }

        // 받아 둔 편집을 앞에서부터 적용한다.
        void apply_held(const std::size_t count = std::numeric_limits<std::size_t>::max())
        {
            for (std::size_t done { 0 }; done < count && held_edits_.empty() == false; ++done)
            {
                apply(draft, held_edits_.front());
                held_edits_.erase(held_edits_.begin());
            }
        }

        // 지금 초안을 실은 tree를 낸다. `later`만큼 뒤에 그린 것으로 친다.
        void frame(const std::chrono::steady_clock::duration later = {})
        {
            const auto view { luil::make_text_input_view(draft, std::nullopt, note) };
            tree_ = { view.text, view.caret, view.anchor, view.applied_sequence };
            tree_.multiline = true;
            tree_.read_only = read_only;
            tree_ticket_ = handled_;
            session->synchronize(std::chrono::steady_clock::now() + later);
        }

        // 새 tree 없이 칸의 답만 바뀐 것으로 친다.
        void read_only_now(const bool value) noexcept
        {
            tree_.read_only = value;
        }

        void settle(const std::chrono::steady_clock::duration later = {})
        {
            input();
            handle();
            frame(later);
        }

        luil::android::ime_session* session { nullptr };
        std::optional<luil::text_input_target> target { note };
        luil::text::text_edit_state draft {};
        shown_composition shown {};
        std::size_t edits { 0 };
        // 거짓이면 처리 번호를 돌려주지 않는 앱이다.
        bool numbered { true };
        bool read_only { false };
        // 참이면 편집을 받아 두는 앱이다. 글은 `apply_held`에서 바뀐다.
        bool holds_edits { false };
        // 편집을 버리고 번호도 옮기지 않는 앱이다.
        bool drops_edits { false };
        // 앞 칸의 확정이 처리될 때까지 새 칸을 붙들어 두는 host다.
        bool holds_focus { false };

    private:
        void apply(luil::text::text_edit_state& state, const luil::text_edit_request& request) const
        {
            const std::uint64_t before { state.applied_sequence };
            luil::apply_text_edit(state, request);
            if (numbered == false)
                state.applied_sequence = before;
        }

        luil::text_input_document tree_ {};
        std::vector<std::pair<std::uint64_t, work>> inbox_ {};
        std::vector<luil::text_edit_request> held_edits_ {};
        std::vector<std::pair<std::uint64_t, work>> keys_ {};
        std::uint64_t posted_ { 0 };
        std::uint64_t handled_ { 0 };
        std::uint64_t tree_ticket_ { 0 };
        std::uint64_t last_key_ { 0 };
    };

    // 자기 글을 들고 있는 IME다. 앱이 넘긴 상태를 받고, 고친 상태를 `ime_session`에 보낸다.
    class soft_ime
    {
    public:
        explicit soft_ime(ticketed_app& app)
            : session { app, { .set_state = [this](const luil::android::ime_state& state) { state_ = state; }, .restart = [this] { ++restarted; } } }
        {
            app.session = &session;
        }

        void compose(const std::u8string& text)
        {
            const luil::android::ime_span range { state_.composing.defined() ? state_.composing : state_.selection };
            const std::int32_t begin { std::min(range.start, range.end) };
            const std::size_t first { luil::android::utf8_offset_from_utf16(state_.text, begin) };
            const std::size_t last { luil::android::utf8_offset_from_utf16(state_.text, std::max(range.start, range.end)) };
            state_.text.replace(first, last - first, text);
            const std::int32_t end { luil::android::utf16_offset_from_utf8(state_.text, first + text.size()) };
            state_.composing = { begin, end };
            state_.selection = { end, end };
            session.accept(luil::android::ime_state { state_ });
        }

        void select(const std::int32_t begin, const std::int32_t end)
        {
            state_.selection = { begin, end };
            session.accept(luil::android::ime_state { state_ });
        }

        // 있던 글에 조합 구간만 씌운다. 글과 선택은 그대로다.
        void mark(const std::int32_t begin, const std::int32_t end)
        {
            state_.composing = { begin, end };
            session.accept(luil::android::ime_state { state_ });
        }

        void commit()
        {
            state_.composing = {};
            session.accept(luil::android::ime_state { state_ });
        }

        [[nodiscard]] const std::u8string& text() const noexcept
        {
            return state_.text;
        }

        luil::android::ime_session session;
        int restarted { 0 };

    private:
        luil::android::ime_state state_ {};
    };

    // IME 밖에서 온 입력 하나와, 그 뒤에 친 음절이 들어갈 자리다.
    struct outside_input
    {
        const char* name;
        std::u8string_view before;
        std::size_t caret;
        std::function<void(ticketed_app&)> send;
        std::u8string_view head;
        std::u8string_view tail;
    };

    [[nodiscard]] std::vector<outside_input> outside_inputs()
    {
        using luil::text::text_edit_command;
        return {
            { "hardware Enter", u8"가", 3, [](ticketed_app& app) { app.press(app.edit(text_edit_command::insert, u8"\n")); }, u8"가\n", u8"" },
            { "Enter that sends and clears", u8"가", 3, [](ticketed_app& app) { app.press(app.clear()); }, u8"", u8"" },
            { "an edit menu paste", u8"가", 3, [](ticketed_app& app) { app.paste(app.edit(text_edit_command::insert, u8"붙임")); }, u8"가붙임", u8"" },
            { "arrow", u8"가", 3, [](ticketed_app& app) { app.press(app.edit(text_edit_command::move_left)); }, u8"", u8"가" },
            { "forward delete", u8"마바", 0, [](ticketed_app& app) { app.press(app.edit(text_edit_command::delete_forward)); }, u8"", u8"바" },
            { "a key without an effect", u8"가", 3, [](ticketed_app& app) { app.press({}); }, u8"가", u8"" },
        };
    }
}

// 하드웨어 키와 편집 메뉴의 결과는 앱을 거쳐 늦게 온다. 그 전에 시작한 음절은 앱이 글을 바꾼 것으로 읽히지 않는다.
TEST_CASE("Mobile syllables composed before an outside edit comes back land after it", "[android][ime][unanswered-key]")
{
    for (const outside_input& outside : outside_inputs())
    {
        CAPTURE(outside.name);
        ticketed_app app {};
        soft_ime ime { app };
        app.draft.text = outside.before;
        app.draft.caret = outside.caret;
        app.draft.anchor = outside.caret;
        app.frame();
        const auto around = [&outside](const std::u8string_view inserted) { return std::u8string { outside.head } + std::u8string { inserted } + std::u8string { outside.tail }; };
        outside.send(app);

        SECTION("answered while composing")
        {
            ime.compose(u8"나");
            app.settle();
            REQUIRE(ime.session.composing());
            REQUIRE(app.shown.has_value());
            REQUIRE(app.shown->text == around(u8"나"));
            REQUIRE(app.shown->composing_begin == outside.head.size());
            REQUIRE(app.shown->composing_end == outside.head.size() + 3);
            ime.commit();
            ime.compose(u8"다");
            app.settle();
            REQUIRE(ime.session.composing());
            ime.commit();
            app.settle();
            REQUIRE(app.draft.text == around(u8"나다"));
        }
        SECTION("answered after the commit")
        {
            app.input();
            ime.compose(u8"나");
            ime.commit();
            app.settle();
            REQUIRE(app.draft.text == around(u8"나"));
        }
        SECTION("answered after the next syllable started")
        {
            app.input();
            ime.compose(u8"나");
            ime.commit();
            ime.compose(u8"다");
            app.settle();
            REQUIRE(ime.session.composing());
            ime.commit();
            app.settle();
            REQUIRE(app.draft.text == around(u8"나다"));
        }
        // 조합하는 동안 IME의 글을 바꾸지 않았으므로 연결도 다시 시작하지 않는다. 조합이 끝나면 IME의 글이 앱의 글로 돌아온다.
        REQUIRE(ime.restarted == 0);
        app.settle();
        REQUIRE(ime.text() == app.draft.text);
    }
}

TEST_CASE("Mobile app text still ends a composition outside the answer", "[android][ime][unanswered-key]")
{
    ticketed_app app {};
    soft_ime ime { app };
    app.draft.text = u8"가";
    app.draft.caret = 3;
    app.draft.anchor = 3;
    app.frame();
    const auto replace = [&app] { app.post([](luil::text::text_edit_state& state) { luil::text::text_edit_set_text(state, u8"앱의 글", true); }); };

    SECTION("after the answer")
    {
        app.press(app.edit(luil::text::text_edit_command::insert, u8"\n"));
        ime.compose(u8"나");
        app.settle();
        REQUIRE(ime.session.composing());
        replace();
        app.settle();
    }
    SECTION("after an answer that never came")
    {
        app.press({});
        ime.compose(u8"나");
        // host는 이때 깨어 다시 맞춘다.
        REQUIRE(ime.session.focus_wait_deadline().has_value());
        app.handle();
        app.frame(past_the_wait);
        app.frame();
        REQUIRE(ime.session.composing());
        REQUIRE(ime.session.focus_wait_deadline().has_value() == false);
        replace();
        app.handle();
        app.frame();
    }
    REQUIRE(ime.session.composing() == false);
    REQUIRE(ime.restarted == 1);
    REQUIRE(ime.text() == u8"앱의 글");
    REQUIRE(app.draft.text == u8"앱의 글");
    REQUIRE(app.shown.has_value() == false);
    REQUIRE(app.edits == 0);
}

TEST_CASE("A mobile composition over an unanswered key follows focus and read-only changes", "[android][ime][unanswered-key]")
{
    ticketed_app app {};
    soft_ime ime { app };
    app.draft.text = u8"가";
    app.draft.caret = 3;
    app.draft.anchor = 3;
    app.frame();
    app.press(app.edit(luil::text::text_edit_command::insert, u8"\n"));
    app.input();
    ime.compose(u8"나");

    SECTION("focus leaves the box")
    {
        app.target.reset();
        app.frame();
        app.handle();
        REQUIRE(app.draft.text == u8"가\n나");
        REQUIRE(ime.session.composing() == false);
    }
    SECTION("the window goes away")
    {
        ime.session.detach();
        app.handle();
        REQUIRE(app.draft.text == u8"가\n나");
    }
    SECTION("the box becomes read-only and comes back")
    {
        app.read_only = true;
        app.settle();
        REQUIRE(ime.session.composing() == false);
        app.read_only = false;
        app.settle();
        app.settle();
        REQUIRE(app.draft.text == u8"가\n");
        REQUIRE(app.edits == 0);
    }
}

TEST_CASE("A mobile commit over an unanswered key is dropped whole when the box is read-only", "[android][ime][unanswered-key]")
{
    ticketed_app app {};
    soft_ime ime { app };
    app.draft.text = u8"가";
    app.draft.caret = 3;
    app.draft.anchor = 3;
    app.frame();
    app.press(app.edit(luil::text::text_edit_command::insert, u8"\n"));
    ime.compose(u8"나");

    app.read_only_now(true);
    ime.session.commit_composition();
    REQUIRE(app.edits == 0);
    REQUIRE(ime.text() == u8"가");
    REQUIRE(ime.restarted == 1);

    // 그 키의 답은 그대로 오고, 이어 친 음절은 그 뒤에 들어간다.
    app.read_only_now(false);
    ime.compose(u8"다");
    app.settle();
    ime.commit();
    app.settle();
    app.settle();
    REQUIRE(app.draft.text == u8"가\n다");
    REQUIRE(ime.text() == u8"가\n다");
}

TEST_CASE("A mobile edit over an unanswered key is sent once", "[android][ime][unanswered-key]")
{
    ticketed_app app {};
    soft_ime ime { app };
    app.draft.text = u8"가";
    app.draft.caret = 3;

    SECTION("the IME only moved the selection")
    {
        app.draft.anchor = 0;
        app.frame();
        app.press(app.edit(luil::text::text_edit_command::move_right));
        app.input();
        ime.select(1, 1);
        app.settle();
        app.settle();
        REQUIRE(app.draft.text == u8"가");
    }
    SECTION("the IME only marked the selected text")
    {
        app.draft.anchor = 0;
        app.frame();
        app.press(app.edit(luil::text::text_edit_command::move_right));
        app.input();
        ime.mark(0, 1);
        app.settle();
        REQUIRE(ime.session.composing());
        REQUIRE(app.shown.has_value());
        REQUIRE(app.shown->text == u8"가");
        SECTION("the IME ends it")
        {
            ime.commit();
        }
        SECTION("the host ends it")
        {
            ime.session.commit_composition();
        }
        app.settle();
        app.settle();
        REQUIRE(app.draft.text == u8"가");
    }
    // 고른 글을 다시 조합해 바꾼 것은 그 위에 새로 친 것과 갈리지 않는다. 앱의 글은 덮지 않는다.
    SECTION("the IME replaced the selected text it had marked")
    {
        app.draft.anchor = 0;
        app.frame();
        app.press(app.edit(luil::text::text_edit_command::move_right));
        app.input();
        ime.mark(0, 1);
        ime.compose(u8"나");
        app.settle();
        ime.commit();
        app.settle();
        REQUIRE(app.draft.text == u8"가나");
    }
    SECTION("the IME typed the selected text again")
    {
        app.draft.anchor = 0;
        app.frame();
        app.press(app.edit(luil::text::text_edit_command::delete_forward));
        app.input();
        ime.compose(u8"가");
        app.settle();
        REQUIRE(app.shown->text == u8"가");
        ime.commit();
        app.settle();
        REQUIRE(app.draft.text == u8"가");
    }
    SECTION("focus left the box and came back")
    {
        app.draft.anchor = 3;
        app.holds_focus = true;
        app.frame();
        app.press(app.edit(luil::text::text_edit_command::insert, u8"\n"));
        app.input();
        ime.compose(u8"나");
        app.target.reset();
        ime.session.synchronize();
        app.target = note;
        ime.session.synchronize(std::chrono::steady_clock::now() + past_the_wait);
        ime.commit();
        ime.compose(u8"다");
        ime.commit();
        app.settle();
        app.settle();
        REQUIRE(app.draft.text == u8"가\n나다");
    }
}

// 앱이 메시지를 처리하고도 번호를 옮기지 않았으면 답은 오지 않는다. IME가 앱에 없는 글을 계속 들고 있지 않는다.
TEST_CASE("The wait for a mobile edit the app dropped ends", "[android][ime][unanswered-key]")
{
    ticketed_app app {};
    soft_ime ime { app };
    app.frame();
    ime.compose(u8"가");
    ime.commit();
    app.settle();
    REQUIRE(app.draft.applied_sequence != 0);
    app.drops_edits = true;
    ime.compose(u8"나");
    ime.commit();
    // 처리하지 않은 동안에는 한도가 없다.
    app.frame(4 * past_the_wait);
    REQUIRE(ime.text() == u8"가나");
    app.settle(4 * past_the_wait);
    REQUIRE(ime.text() == u8"가나");
    REQUIRE(ime.session.focus_wait_deadline().has_value());
    app.frame(8 * past_the_wait);
    REQUIRE(ime.text() == u8"가");
}

// 앱이 확정을 이어서 버려도 기다림은 마지막 것을 처리한 때부터 한도까지다. 확정마다 더해지지 않는다.
TEST_CASE("The wait for several mobile edits the app dropped ends with the last one", "[android][ime][unanswered-key]")
{
    ticketed_app app {};
    soft_ime ime { app };
    app.numbered = GENERATE(false, true);
    const bool composing { GENERATE(false, true) };
    CAPTURE(app.numbered, composing);
    app.frame();
    ime.compose(u8"말");
    ime.commit();
    app.settle();
    app.drops_edits = true;
    std::chrono::milliseconds handled { 0 };
    for (const std::u8string_view syllable : { u8"가", u8"나", u8"다" })
    {
        handled += std::chrono::milliseconds { 100 };
        ime.compose(std::u8string { syllable });
        ime.commit();
        if (composing)
            ime.compose(u8"끝");
        app.settle(handled);
    }
    REQUIRE(ime.session.focus_wait_deadline().has_value());
    // 앞의 것부터 하나씩 놓는다. 한도 사이에 host가 깨어 다시 묻는 것과 같다.
    for (const std::chrono::milliseconds before : { std::chrono::milliseconds { 200 }, std::chrono::milliseconds { 100 }, std::chrono::milliseconds { 0 } })
        app.settle(handled - before + past_the_wait);
    REQUIRE(ime.session.focus_wait_deadline().has_value() == false);
    REQUIRE(app.draft.text == u8"말");
    REQUIRE(ime.text() == u8"말");
}

// 버린 확정이 여럿이어도, 그 뒤에 앱이 받은 확정은 답이다. 그 글을 앱이 바꾼 것으로 읽으면 이어 친 음절이 사라진다.
TEST_CASE("Mobile syllables typed after the app dropped commits all land", "[android][ime][unanswered-key]")
{
    ticketed_app app {};
    soft_ime ime { app };
    const int dropped { GENERATE(1, 2) };
    app.numbered = GENERATE(true, false);
    CAPTURE(app.numbered, dropped);
    app.frame();
    ime.compose(u8"말");
    ime.commit();
    app.settle();
    app.drops_edits = true;
    std::chrono::milliseconds handled { 0 };
    ime.compose(u8"가");
    for (int index { 0 }; index < dropped; ++index)
    {
        ime.commit();
        ime.compose(index + 1 == dropped ? u8"다" : u8"나");
        app.settle(handled += std::chrono::milliseconds { 60 });
        REQUIRE(ime.session.composing());
    }
    app.drops_edits = false;
    ime.commit();
    ime.compose(u8"라");

    SECTION("the app takes the next one")
    {
        app.settle(handled += std::chrono::milliseconds { 60 });
        REQUIRE(ime.session.composing());
        REQUIRE(app.shown->text == u8"말다라");
        ime.commit();
        app.settle(handled);
        REQUIRE(app.draft.text == u8"말다라");
        REQUIRE(ime.restarted == 0);
        REQUIRE(ime.session.focus_wait_deadline().has_value() == false);
    }
    SECTION("the app changes its text")
    {
        app.post([](luil::text::text_edit_state& state) { luil::text::text_edit_set_text(state, u8"앱의 글", true); });
        app.settle(handled += std::chrono::milliseconds { 60 });
        REQUIRE(ime.session.composing() == false);
        REQUIRE(app.draft.text == u8"앱의 글");
    }
}

// 번호를 돌려주지 않는 앱이 밀린 확정 둘을 함께 적용하고, 그다음 것은 다시 미룬다. 앞의 것이 늦은 답을 기다리는 채로 남으면 그다음
// 것의 늦은 답을 알아보지 못한다.
TEST_CASE("Mobile syllables all land when an app without numbers applies held commits in batches", "[android][ime][unanswered-key]")
{
    ticketed_app app {};
    soft_ime ime { app };
    app.numbered = false;
    app.frame();
    ime.compose(u8"말");
    ime.commit();
    app.settle();
    app.holds_edits = true;
    std::u8string all { u8"말가나다라" };

    SECTION("the third commit is held behind a key and the first two")
    {
        app.press({});
        ime.compose(u8"가");
        ime.commit();
        ime.compose(u8"나");
        ime.commit();
        ime.compose(u8"다");
        app.input();
        app.frame();
        ime.commit();
        ime.compose(u8"라");
        app.handle();
        app.apply_held(2);
        app.frame(std::chrono::milliseconds { 30 });
        REQUIRE(ime.session.composing());
        app.apply_held();
        app.frame(std::chrono::milliseconds { 60 });
        REQUIRE(ime.session.composing());
    }
    SECTION("the first ones land while nothing is composed")
    {
        all = u8"말가나다라마";
        ime.compose(u8"가");
        ime.commit();
        ime.compose(u8"나");
        app.settle(std::chrono::milliseconds { 30 });
        ime.commit();
        ime.compose(u8"다");
        ime.commit();
        app.handle();
        app.apply_held();
        app.frame(std::chrono::milliseconds { 60 });
        ime.compose(u8"라");
        ime.commit();
        app.settle(std::chrono::milliseconds { 90 });
        ime.compose(u8"마");
        app.apply_held();
        app.frame(std::chrono::milliseconds { 120 });
        REQUIRE(ime.session.composing());
    }
    REQUIRE(app.shown->text == all);
    app.holds_edits = false;
    ime.commit();
    app.settle(std::chrono::milliseconds { 150 });
    REQUIRE(app.draft.text == all);
    REQUIRE(ime.restarted == 0);
}

// 앱이 처리했는지를 표로 안다. 번호가 0인 첫 초안에서 앱이 오래 멈춰도 이어 친 음절이 남는다.
TEST_CASE("Mobile syllables land in an unnumbered draft while the app stalls", "[android][ime][unanswered-key]")
{
    ticketed_app app {};
    soft_ime ime { app };
    app.numbered = GENERATE(true, false);
    app.frame();
    ime.compose(u8"가");
    ime.commit();
    ime.compose(u8"나");
    app.frame(past_the_wait);
    app.frame(4 * past_the_wait);
    REQUIRE(ime.session.composing());
    ime.commit();
    ime.compose(u8"다");
    // 밀린 메시지를 하나씩 처리하는 중간의 글도 앱이 바꾼 글이 아니다.
    for (int turn { 0 }; turn < 8; ++turn)
    {
        app.handle(1);
        app.frame();
        REQUIRE(ime.session.composing());
    }
    ime.commit();
    app.settle();
    REQUIRE(app.draft.text == u8"가나다");
}

// 앱의 처리 함수가 키의 글자를 버렸다. 그 답이 오기 전에 이어 친 음절도, 온 뒤에 친 음절도 남는다.
TEST_CASE("Mobile syllables typed after a key the app drops all land", "[android][ime][unanswered-key]")
{
    ticketed_app app {};
    soft_ime ime { app };
    app.frame();
    ime.compose(u8"가");
    ime.commit();
    // 번호를 돌려준 적이 있는 초안과 처음 치는 초안이다.
    if (GENERATE(false, true))
        app.settle();
    app.press([](luil::text::text_edit_state&) {});
    // 버린 키는 IME의 글을 바꾸지 않아, 키의 답을 기다리지 않아도 음절은 남는다. 기다리기 시작한 것은 따로 본다.
    REQUIRE(ime.session.focus_wait_deadline().has_value());
    const bool quick { GENERATE(false, true) };
    const bool drained { GENERATE(false, true) };
    if (quick)
        app.settle();
    for (const std::u8string_view syllable : { u8"나", u8"다", u8"라" })
    {
        if (ime.session.composing())
            ime.commit();
        ime.compose(std::u8string { syllable });
        if (drained)
            app.settle();
        else
            app.frame(past_the_wait);
        REQUIRE(ime.session.composing());
    }
    app.input();
    for (int step { 0 }; app.handled_ticket() < app.posted_ticket(); ++step)
    {
        REQUIRE(step < 1000);
        app.handle(1);
        app.frame();
        REQUIRE(ime.session.composing());
    }
    REQUIRE(app.shown->text == u8"가나다라");
    ime.commit();
    app.settle();
    REQUIRE(app.draft.text == u8"가나다라");
    REQUIRE(ime.restarted == 0);
}

// 번호가 0인 초안을 새로 지으면 번호가 그대로다. 앱이 편집을 처리한 것을 표로 알므로 한도를 기다리지 않고 앱의 글로 돌아간다.
TEST_CASE("Mobile syllables typed after a zero draft was assigned anew all land", "[android][ime][unanswered-key]")
{
    ticketed_app app {};
    soft_ime ime { app };
    app.frame();
    ime.compose(u8"네");
    ime.commit();

    SECTION("the app clears the draft as it takes the text")
    {
        app.handle();
        app.draft = {};
        app.frame(std::chrono::milliseconds { 30 });
        REQUIRE(ime.text().empty());
        ime.compose(u8"가");
        app.frame(std::chrono::milliseconds { 200 });
        ime.commit();
        ime.compose(u8"나");
        app.settle(std::chrono::milliseconds { 400 });
        REQUIRE(ime.session.composing());
        ime.commit();
        app.settle(std::chrono::milliseconds { 600 });
        REQUIRE(app.draft.text == u8"가나");
        REQUIRE(ime.restarted == 0);
    }
    SECTION("the next syllable had started")
    {
        // 그 조합은 보낸 글 위에 서 있다. 이어 치는 동안에는 남고, 확정은 비운 글에 들어간다.
        ime.compose(u8"가");
        app.handle();
        app.draft = {};
        app.frame(std::chrono::milliseconds { 30 });
        REQUIRE(ime.session.composing());
        ime.commit();
        ime.compose(u8"나");
        app.settle(std::chrono::milliseconds { 200 });
        REQUIRE(ime.session.composing());
        REQUIRE(app.shown->text == u8"가나");
        ime.commit();
        app.settle(std::chrono::milliseconds { 400 });
        REQUIRE(app.draft.text == u8"가나");
        REQUIRE(ime.restarted == 0);
    }
    SECTION("the app applies the text later")
    {
        // 받아 두고 나중에 적용하는 앱도 처음에는 똑같이 보인다. 뒤늦은 번호는 그 편집의 답이다.
        app.handle();
        const luil::text::text_edit_state applied { std::exchange(app.draft, {}) };
        app.frame(std::chrono::milliseconds { 30 });
        ime.compose(u8"가");
        app.settle(std::chrono::milliseconds { 200 });
        app.draft = applied;
        app.frame(std::chrono::milliseconds { 300 });
        REQUIRE(ime.session.composing());
        REQUIRE(app.shown->text == u8"네가");
        ime.commit();
        app.settle(std::chrono::milliseconds { 400 });
        REQUIRE(app.draft.text == u8"네가");
    }
    SECTION("the app changes its text after the clear")
    {
        app.handle();
        app.draft = {};
        app.frame(std::chrono::milliseconds { 30 });
        ime.compose(u8"가");
        luil::text::text_edit_set_text(app.draft, u8"앱의 글", true);
        app.settle(std::chrono::milliseconds { 100 });
        REQUIRE(ime.session.composing() == false);
        REQUIRE(app.draft.text == u8"앱의 글");
    }
    app.settle(2 * past_the_wait);
    REQUIRE(ime.session.focus_wait_deadline().has_value() == false);
    REQUIRE(ime.text() == app.draft.text);
}

// 번호를 돌려주지 않는 앱이 확정을 받아 두었다가 적용한다. 처음에는 버린 것과 똑같이 보여 앱의 글을 싣지만, 뒤늦은 글은 그 답이다.
TEST_CASE("A mobile syllable typed before an app without numbers applies the last commit lands", "[android][ime][unanswered-key]")
{
    ticketed_app app {};
    soft_ime ime { app };
    app.numbered = false;
    app.frame();
    if (GENERATE(false, true))
    {
        ime.compose(u8"말");
        ime.commit();
        app.settle();
    }
    const luil::text::text_edit_state before { app.draft };
    ime.compose(u8"가");
    ime.commit();
    app.handle();
    const luil::text::text_edit_state applied { std::exchange(app.draft, before) };
    app.frame(std::chrono::milliseconds { 30 });
    ime.compose(u8"나");
    app.settle(std::chrono::milliseconds { 100 });
    REQUIRE(ime.session.composing());

    SECTION("the app applies it")
    {
        app.draft = applied;
        app.frame(std::chrono::milliseconds { 200 });
        REQUIRE(ime.session.composing());
        REQUIRE(app.shown->text == applied.text + u8"나");
        ime.commit();
        app.settle(std::chrono::milliseconds { 300 });
        REQUIRE(app.draft.text == applied.text + u8"나");
        REQUIRE(ime.restarted == 0);
    }
    SECTION("the app changes its text")
    {
        luil::text::text_edit_set_text(app.draft, u8"앱의 글", true);
        app.frame(std::chrono::milliseconds { 200 });
        REQUIRE(ime.session.composing() == false);
        REQUIRE(app.draft.text == u8"앱의 글");
    }
    app.settle(2 * past_the_wait);
    REQUIRE(ime.session.focus_wait_deadline().has_value() == false);
    REQUIRE(ime.text() == app.draft.text);
}

// 글을 바꾸지 않은 키 뒤에 확정한 글을 앱이 받아 두었다가 적용한다. 키의 답과 함께 처리된 것으로 보여도 뒤늦은 글은 그 확정의 답이다.
TEST_CASE("Mobile syllables typed after a key all land when the app applies the commits later", "[android][ime][unanswered-key]")
{
    ticketed_app app {};
    soft_ime ime { app };
    app.numbered = GENERATE(false, true);
    enum class order
    {
        together,
        together_after_a_frame,
        one_by_one,
        started_after_a_pause,
    };
    const order applied { GENERATE(order::together, order::together_after_a_frame, order::one_by_one, order::started_after_a_pause) };
    CAPTURE(app.numbered, static_cast<int>(applied));
    app.frame();
    ime.compose(u8"말");
    ime.commit();
    app.settle();

    app.press({});
    app.holds_edits = true;
    ime.compose(u8"가");
    std::u8string all { u8"말가나다" };
    if (applied == order::started_after_a_pause)
    {
        all = u8"말가나";
        ime.commit();
        app.settle(std::chrono::milliseconds { 30 });
        ime.compose(u8"나");
        app.settle(std::chrono::milliseconds { 100 });
    }
    else
    {
        ime.commit();
        ime.compose(u8"나");
        if (applied != order::together)
            app.settle(std::chrono::milliseconds { 30 });
        ime.commit();
        ime.compose(u8"다");
        app.settle(std::chrono::milliseconds { 60 });
    }
    REQUIRE(ime.session.composing());

    SECTION("the app applies them")
    {
        if (applied == order::one_by_one)
        {
            app.apply_held(1);
            app.frame(std::chrono::milliseconds { 200 });
            REQUIRE(ime.session.composing());
            REQUIRE(app.shown->text == all);
        }
        app.apply_held();
        app.frame(std::chrono::milliseconds { 230 });
        REQUIRE(ime.session.composing());
        REQUIRE(app.shown->text == all);
        app.holds_edits = false;
        ime.commit();
        app.settle(std::chrono::milliseconds { 300 });
        REQUIRE(app.draft.text == all);
        REQUIRE(ime.restarted == 0);
    }
    SECTION("the app changes its text")
    {
        // 확정을 얹은 글이 아니다. 답을 모르는 키가 앞에 있었어도 그 답은 이미 왔다.
        luil::text::text_edit_set_text(app.draft, u8"앱의 글", true);
        app.frame(std::chrono::milliseconds { 200 });
        REQUIRE(ime.session.composing() == false);
        REQUIRE(app.draft.text == u8"앱의 글");
    }
    app.settle(2 * past_the_wait);
    REQUIRE(ime.session.focus_wait_deadline().has_value() == false);
    REQUIRE(ime.text() == app.draft.text);
}

// 번호를 돌려주던 초안에서 앱이 확정을 처리하고도 글과 번호를 옮기지 않았다. 버렸는지 미뤘는지 모르므로 이어 친 음절은 앱의 글 위에
// 서야 한다. 보낸 글을 바탕으로 실으면 앱이 거절한다.
TEST_CASE("Mobile syllables typed after a numbered draft dropped a commit all land", "[android][ime][unanswered-key]")
{
    ticketed_app app {};
    soft_ime ime { app };
    app.frame();
    ime.compose(u8"말");
    ime.commit();
    app.settle();
    REQUIRE(app.draft.applied_sequence != 0);
    const luil::text::text_edit_state before { app.draft };
    ime.compose(u8"가");
    ime.commit();
    const bool started { GENERATE(false, true) };
    CAPTURE(started);
    if (started)
        ime.compose(u8"나");
    app.handle();
    const luil::text::text_edit_state applied { std::exchange(app.draft, before) };
    app.frame(std::chrono::milliseconds { 30 });
    if (started == false)
        ime.compose(u8"나");
    app.frame(std::chrono::milliseconds { 100 });
    REQUIRE(ime.session.composing());

    SECTION("the app dropped it")
    {
        ime.commit();
        ime.compose(u8"다");
        app.settle(std::chrono::milliseconds { 200 });
        REQUIRE(ime.session.composing());
        REQUIRE(app.shown->text == u8"말나다");
        ime.commit();
        app.settle(std::chrono::milliseconds { 300 });
        REQUIRE(app.draft.text == u8"말나다");
        REQUIRE(ime.restarted == 0);
    }
    SECTION("the app applies it later")
    {
        app.draft = applied;
        app.frame(std::chrono::milliseconds { 300 });
        REQUIRE(ime.session.composing());
        REQUIRE(app.shown->text == u8"말가나");
        ime.commit();
        app.settle(std::chrono::milliseconds { 400 });
        REQUIRE(app.draft.text == u8"말가나");
        REQUIRE(ime.restarted == 0);
    }
    SECTION("the app changes its text")
    {
        luil::text::text_edit_set_text(app.draft, u8"앱의 글", true);
        app.settle(std::chrono::milliseconds { 200 });
        REQUIRE(ime.session.composing() == false);
        REQUIRE(app.draft.text == u8"앱의 글");
    }
    SECTION("the wait ends")
    {
        REQUIRE(ime.session.focus_wait_deadline().has_value());
        app.settle(past_the_wait);
        REQUIRE(ime.session.composing() == false);
        REQUIRE(app.draft.text == u8"말");
    }
    app.settle(2 * past_the_wait);
    REQUIRE(ime.session.focus_wait_deadline().has_value() == false);
    REQUIRE(ime.text() == app.draft.text);
}

// 키, 붙여넣기, 조합, 앱의 처리를 뒤섞는다. 앱의 글은 앱에 닿은 차례대로 넣은 글과 같아야 한다. 씨를 고정한다.
TEST_CASE("Mixed mobile keys and compositions never lose a syllable", "[android][ime][unanswered-key]")
{
    using luil::text::text_edit_command;
    constexpr unsigned rounds { 300 };
    for (unsigned seed { 1 }; seed <= rounds; ++seed)
    {
        CAPTURE(seed);
        ticketed_app app {};
        soft_ime ime { app };
        std::mt19937 random { seed };
        const auto roll = [&random](const unsigned sides) { return static_cast<unsigned>(random() % sides); };
        app.numbered = seed % 3 != 0;
        app.frame();
        luil::text::text_edit_state expected {};
        const auto both = [&expected](ticketed_app::work edit) {
            return [&expected, edit = std::move(edit)](luil::text::text_edit_state& state) {
                edit(state);
                edit(expected);
            };
        };
        char32_t next { U'가' };
        std::u8string syllable {};
        const auto commit = [&] {
            if (ime.session.composing() == false)
                return;
            const std::size_t before { app.edits };
            ime.commit();
            REQUIRE(app.edits == before + 1);
            app.post([&expected, syllable](luil::text::text_edit_state&) { luil::text::text_edit_insert(expected, syllable); });
        };
        for (int step { 0 }; step < 60; ++step)
        {
            switch (roll(9))
            {
            case 0:
            case 1:
                commit();
                syllable = luil::text::text_edit_encode_utf8(next++);
                ime.compose(syllable);
                break;
            case 2:
                commit();
                break;
            case 3:
            {
                const unsigned key { roll(7) };
                if (key != 0)
                    commit();
                if (key == 0)
                    app.press({});
                else if (key == 1)
                    app.press(both(app.edit(text_edit_command::insert, u8"\n")));
                else if (key == 2)
                    app.paste(both(app.edit(text_edit_command::insert, u8"[P]")));
                else if (key == 3)
                    app.press(both(app.edit(text_edit_command::move_left)));
                else if (key == 4)
                    app.press(both(app.edit(text_edit_command::delete_forward)));
                else if (key == 5)
                    app.press(both(app.edit(text_edit_command::backspace)));
                else
                    app.press(both(app.clear()));
                break;
            }
            case 4:
                app.input(1 + roll(3));
                break;
            case 5:
            case 6:
                app.handle(1 + roll(4));
                break;
            default:
                app.frame();
                break;
            }
        }
        commit();
        for (int turn { 0 }; turn < 4; ++turn)
            app.settle();
        REQUIRE(ime.restarted == 0);
        REQUIRE(app.draft.text == expected.text);
        REQUIRE(ime.text() == expected.text);

        // 모두 가라앉았으면 앱이 바꾼 글은 다시 조합을 버린다.
        ime.compose(u8"끝");
        app.settle();
        REQUIRE(ime.session.composing());
        app.post([](luil::text::text_edit_state& state) { luil::text::text_edit_set_text(state, u8"앱의 글", true); });
        app.settle();
        REQUIRE(ime.session.composing() == false);
        REQUIRE(app.draft.text == u8"앱의 글");
    }
}

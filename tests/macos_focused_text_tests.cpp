#include "android/android_text_input.h"
#include "macos/focused_text.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

// 글을 묻다 던지는 칸을 다루는 규칙이다 (src/macos/focused_text.h). macOS와 iOS host가 함께 쓴다.
namespace {
    const luil::macos::text_field name_field { u8"", { luil::application_element_kind(0), u8"name" } };
    const luil::macos::text_field note_field { u8"", { luil::application_element_kind(0), u8"note" } };

    using answer = std::optional<luil::text_input_snapshot>;

    [[nodiscard]] answer throwing_answer()
    {
        throw std::runtime_error { "text" };
    }

    // 글을 묻는 칸이 때로 던지는 host다. iOS host처럼 `focused_text`로 묻는다.
    class throwing_field_host final : public luil::text_input_host
    {
    public:
        std::optional<luil::text_input_target> focused_text_target() const override
        {
            return target;
        }

        luil::text_input_document committed_document() const override
        {
            const auto ask = [this]() -> answer { return throwing ? throwing_answer() : answer { luil::text_input_snapshot { .text = text, .caret = text.size(), .anchor = text.size(), .applied_sequence = applied } }; };
            return field.read(name_field, ask, [] {});
        }

        std::optional<luil::rect_f> text_rect(const luil::text_input_document&, std::size_t, std::size_t) const override
        {
            return std::nullopt;
        }

        void post_composition(luil::text_composition_event event) override
        {
            composing = event.composing;
        }

        void post_edit(luil::text_edit_request request) override
        {
            edits.push_back(std::move(request));
        }

        luil::text_input_target target { 1 };
        mutable luil::macos::focused_text field {};
        std::u8string text { u8"가" };
        std::uint64_t applied { 0 };
        bool throwing { false };
        bool composing { false };
        std::vector<luil::text_edit_request> edits {};
    };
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

TEST_CASE("Reading focused field properties keeps the selection and exception rules without copying text", "[macos][ios][ime]")
{
    luil::macos::focused_text text {};
    const auto report = [] {};
    const auto ask = []() -> answer {
        return luil::text_input_snapshot { .text = u8"선택", .caret = 3, .anchor = 6, .multiline = true, .read_only = true };
    };
    const auto properties { text.read(name_field, ask, report, luil::macos::text_read::properties) };
    CHECK(properties.text.empty());
    CHECK_FALSE(properties.read_failed);
    CHECK(properties.caret == 3u);
    CHECK(properties.anchor == 6u);
    CHECK(properties.multiline);
    CHECK(properties.read_only);
    CHECK_FALSE(properties.secret);

    const auto unknown { text.read(name_field, throwing_answer, report, luil::macos::text_read::properties) };
    CHECK(unknown.read_only);
    CHECK(unknown.read_failed);
    CHECK_FALSE(unknown.secret);
    CHECK(text.interrupted());
    CHECK(text.read(name_field, ask, report).text == u8"선택");
    CHECK_FALSE(text.interrupted());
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

TEST_CASE("a field missing from the tree keeps whether it takes several lines", "[macos][ios][ime]")
{
    luil::macos::focused_text text {};
    const auto report = [] {};
    const auto lines = []() -> answer { return luil::text_input_snapshot { .text = u8"main", .caret = 4, .anchor = 4, .multiline = true }; };
    const auto line = []() -> answer { return luil::text_input_snapshot { .text = u8"main" }; };
    CHECK_FALSE(text.missing(note_field).multiline);
    REQUIRE(text.read(note_field, lines, report).multiline);
    const luil::text_input_document missing { text.missing(note_field) };
    CHECK(missing == luil::text_input_document {});
    CHECK(missing.multiline);
    CHECK_FALSE(text.interrupted());
    // 다른 칸은 그 답을 물려받지 않고, 같은 칸이 한 줄로 바뀌면 그것을 따른다.
    CHECK_FALSE(text.missing(name_field).multiline);
    REQUIRE_FALSE(text.read(note_field, line, report).multiline);
    CHECK_FALSE(text.missing(note_field).multiline);

    // 확정을 기다리는 그림자 위에서 키 없이 온 글을 넣는 길이다. 줄 바꿈까지 들어간다.
    REQUIRE(text.read(note_field, lines, report).multiline);
    luil::macos::committed_shadow shadow {};
    const auto time { std::chrono::steady_clock::now() };
    const luil::text_input_document base { text.read(note_field, lines, report) };
    static_cast<void>(shadow.record(note_field, luil::macos::replace_text(base, 4, 4, u8"가"), time, base, base.text));
    const luil::text_input_document document { shadow.resolve(note_field, text.missing(note_field), time, std::nullopt) };
    CHECK(document.text == u8"main가");
    CHECK(luil::macos::fitting_text(document, u8"나\n다") == u8"나\n다");
}

TEST_CASE("a field missing from the tree keeps whether it is secret", "[macos][ios][ime]")
{
    luil::macos::focused_text text {};
    const auto report = [] {};
    const auto secret = []() -> answer { return luil::text_input_snapshot { .text = u8"main", .secret = true }; };
    const auto plain = []() -> answer { return luil::text_input_snapshot { .text = u8"main" }; };
    CHECK_FALSE(text.missing(name_field).secret);
    REQUIRE(text.read(name_field, secret, report).secret);
    const luil::text_input_document missing { text.missing(name_field) };
    CHECK(missing == luil::text_input_document {});
    CHECK(missing.secret);
    CHECK_FALSE(text.interrupted());
    // 다른 칸과 초점이 없는 때는 그 답을 물려받지 않고, 같은 칸이 보통 칸이 되면 그것을 따른다.
    CHECK_FALSE(text.missing(note_field).secret);
    CHECK_FALSE(text.none().secret);
    REQUIRE_FALSE(text.read(name_field, plain, report).secret);
    CHECK_FALSE(text.missing(name_field).secret);
}

TEST_CASE("A failed document read after a successful field query leaves the IME connected", "[macos][ios][ime]")
{
    throwing_field_host host {};
    std::vector<std::u8string> sent {};
    std::vector<bool> keyboard {};
    luil::android::ime_session::platform hooks {
        .set_state = [&](const luil::android::ime_state& state) { sent.push_back(state.text); },
        .show_keyboard = [&](const bool show, const bool) { keyboard.push_back(show); },
    };
    luil::android::ime_session session { host, std::move(hooks) };

    SECTION("a first failure does not bind an unknown field")
    {
        host.throwing = true;
        session.synchronize();
        CHECK_FALSE(session.target().has_value());
        CHECK(sent.empty());
        CHECK(keyboard.empty());
        host.throwing = false;
    }
    session.synchronize();
    REQUIRE(keyboard == std::vector<bool> { true });
    REQUIRE(sent == std::vector<std::u8string> { u8"가" });

    SECTION("a different field cannot inherit this text")
    {
        host.target = luil::text_input_target { 2 };
        host.throwing = true;
        session.synchronize();
        CHECK_FALSE(session.target().has_value());
        CHECK(sent.back().empty());
        CHECK(keyboard == std::vector<bool> { true, false });
        host.throwing = false;
        host.text = u8"다";
        session.synchronize();
        CHECK(session.target() == host.target);
        CHECK(sent.back() == u8"다");
        CHECK(keyboard == std::vector<bool> { true, false, true });
        return;
    }
    SECTION("an edit is awaiting its answer")
    {
        session.accept({ u8"가나", { 2, 2 }, {} });
        REQUIRE(host.edits.size() == 1u);
    }
    SECTION("a composition is in progress")
    {
        session.accept({ u8"가나", { 2, 2 }, { 1, 2 } });
        REQUIRE(session.composing());
    }

    const bool composing { session.composing() };
    const auto posted { host.edits.size() };
    REQUIRE_FALSE(host.committed_document().read_failed);
    host.throwing = true;
    session.synchronize();
    CHECK(host.field.interrupted());
    CHECK(session.composing() == composing);
    CHECK(host.composing == composing);
    CHECK(host.edits.size() == posted);
    host.throwing = false;
    session.synchronize();
    CHECK(session.composing() == composing);
    CHECK(keyboard == std::vector<bool> { true });
    CHECK(sent == std::vector<std::u8string> { u8"가" });
    if (posted != 0)
    {
        session.accept({ u8"가나다", { 3, 3 }, {} });
        REQUIRE(host.edits.size() == 2u);
        REQUIRE(host.edits.back().base != nullptr);
        CHECK(*host.edits.back().base == u8"가나");
    }
}

TEST_CASE("a composition is committed only while its field answers", "[macos][ios][ime]")
{
    throwing_field_host host {};
    std::u8string shown {};
    luil::android::ime_session session { host, { .set_state = [&shown](const luil::android::ime_state& state) { shown = state.text; } } };
    session.synchronize();
    session.accept({ u8"가나", { 6, 6 }, { 3, 6 } });
    REQUIRE(session.composing());

    // 칸이 던지는 동안의 누름이다. 확정을 버리지 않고 조합을 둔다.
    host.throwing = true;
    luil::macos::commit_answered_composition(session, host, host.field);
    CHECK(session.composing());
    CHECK(host.composing);
    CHECK(host.edits.empty());

    // 다시 답하면 조합이 이어지고, 다음 확정은 앱에 닿는다.
    host.throwing = false;
    session.synchronize();
    CHECK(session.composing());
    luil::macos::commit_answered_composition(session, host, host.field);
    CHECK_FALSE(session.composing());
    CHECK_FALSE(host.composing);
    REQUIRE(host.edits.size() == 1);
    CHECK(host.edits.front().text == u8"가나");
    host.text = u8"가나";
    host.applied = host.edits.front().sequence;
    session.synchronize();
    CHECK(shown == u8"가나");
}

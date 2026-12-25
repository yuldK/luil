#include "host/composition_overlay.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {
    using luil::composition_overlay;
    using step = composition_overlay::step;

    constexpr composition_overlay::clock::time_point start { std::chrono::hours { 1 } };

    [[nodiscard]] luil::text_input_document document(std::u8string text, const std::size_t caret, const std::uint64_t sequence = 0)
    {
        return { std::move(text), caret, caret, sequence };
    }
}

TEST_CASE("A composition moves onto the answer of a key and ends on a later app change", "[host][ime][unanswered-key]")
{
    composition_overlay overlay {};
    const luil::text_input_document rest { document(u8"가", 3, 4) };
    const luil::text_input_document shown { document(u8"가나", 6) };
    overlay.begin(rest, rest, {});
    overlay.note_input(1, start);
    REQUIRE(overlay.awaiting_input());

    // 조합 표시(표 5)까지 처리한 tree다. 키는 아직 input thread에 있다.
    REQUIRE(overlay.follow(rest, 5, 5, start, &shown) == step::keep);
    REQUIRE(overlay.awaiting_input());
    overlay.note_report(1, 6);
    REQUIRE(overlay.follow(rest, 5, 6, start, &shown) == step::keep);
    REQUIRE(overlay.awaiting_input());

    REQUIRE(overlay.follow(document(u8"x가y", 1, 4), 6, 6, start, &shown) == step::redraw);
    REQUIRE(overlay.awaiting_input() == false);
    const auto placed { overlay.place(shown) };
    REQUIRE(placed.has_value());
    REQUIRE(placed->document.text == u8"x나가y");
    REQUIRE(placed->document.caret == 4);
    REQUIRE(placed->map(3) == 1);
    REQUIRE(placed->map(6) == 4);
    // caret만 옮긴 것은 글을 바꾼 것이 아니다. 조합이 그 자리로 간다.
    REQUIRE(overlay.follow(document(u8"x가y", 4, 4), 7, 7, start, &shown) == step::redraw);
    REQUIRE(overlay.place(shown)->document.text == u8"x가나y");

    REQUIRE(overlay.follow(document(u8"앱", 3, 4), 8, 8, start, &shown) == step::discard);
    REQUIRE(overlay.ground().text == u8"앱");
}

TEST_CASE("A commit over an unanswered key never replaces the app text", "[host][ime][unanswered-key]")
{
    composition_overlay overlay {};
    const luil::text_input_document rest { document(u8"가", 3) };
    overlay.begin(rest, rest, {});
    overlay.note_input(1, start);

    SECTION("a syllable is an insertion without a base")
    {
        const auto edit { overlay.commit(document(u8"가나", 6), 9) };
        REQUIRE(edit.has_value());
        REQUIRE(edit->command == luil::text::text_edit_command::insert);
        REQUIRE(edit->text == u8"나");
        REQUIRE(edit->base == nullptr);
        REQUIRE(edit->sequence == 9);
        overlay.note_sent(3);
        overlay.note_report(1, 4);
        // 키가 먼저 처리됐다. 확정은 아직이라 그 위에 얹어 둔다.
        REQUIRE(overlay.follow(document(u8"가\n", 4), 2, 4, start, nullptr) == step::keep);
        REQUIRE(overlay.ground().text == u8"가\n나");
        REQUIRE(overlay.follow(document(u8"가\n나", 7, 9), 4, 4, start, nullptr) == step::load);
        REQUIRE(overlay.active() == false);
        REQUIRE(overlay.ground().text == u8"가\n나");
    }
    SECTION("a change outside the selection carries the base")
    {
        const luil::text_input_document reconverted { document(u8"可", 3) };
        REQUIRE(overlay.place(reconverted).has_value() == false);
        const auto edit { overlay.commit(reconverted, 9) };
        REQUIRE(edit.has_value());
        REQUIRE(edit->command == luil::text::text_edit_command::replace_all);
        REQUIRE(edit->base != nullptr);
        REQUIRE(*edit->base == u8"가");
    }
    SECTION("only the selection moved")
    {
        // 고른 글을 새로 넣은 글로 읽으면 앱의 caret에 한 번 더 들어간다.
        composition_overlay selected {};
        luil::text_input_document picked { document(u8"가", 3) };
        picked.anchor = 0;
        selected.begin(picked, picked, {});
        selected.note_input(1, start);
        const auto edit { selected.commit(rest, 9, false) };
        REQUIRE(edit.has_value());
        REQUIRE(edit->command == luil::text::text_edit_command::replace_all);
        REQUIRE(edit->base != nullptr);
        REQUIRE(edit->text == u8"가");
    }
    SECTION("the IME left its caret inside the text it committed")
    {
        // 고른 글의 앞부분만 바꿔 확정했다. 다음 조합은 입력기의 caret에서 시작하고 앱의 caret에 보인다.
        composition_overlay selected {};
        luil::text_input_document picked { document(u8"한자", 6) };
        picked.anchor = 0;
        selected.begin(picked, picked, {});
        selected.note_input(1, start);
        REQUIRE(selected.commit(document(u8"漢자", 3), 9).has_value());
        selected.note_sent(2);
        const luil::text_input_document next { document(u8"漢나자", 6) };
        const auto placed { selected.place(next) };
        REQUIRE(placed.has_value());
        REQUIRE(placed->document.text == u8"漢자나");
        selected.note_report(1, 3);
        REQUIRE(selected.follow(document(u8"漢자\n", 7, 9), 3, 3, start, &next) == step::redraw);
        REQUIRE(selected.place(next)->document.text == u8"漢자\n나");
    }
    SECTION("nothing changed")
    {
        REQUIRE(overlay.commit(rest, 9).has_value() == false);
    }
    SECTION("a reconversion of the selected text ends when the app lets go of the selection")
    {
        // 고른 글을 바꾼 것은 새로 넣은 글이 아니다. 앱의 caret으로 옮기면 원래 글 옆에 한 번 더 들어간다.
        composition_overlay selected {};
        luil::text_input_document picked { document(u8"한자", 6) };
        picked.anchor = 0;
        const luil::text_input_document reconverted { document(u8"漢字", 6) };
        selected.begin(picked, picked, {});
        selected.note_input(1, start);
        REQUIRE(selected.follow(picked, 0, 0, start, &reconverted, false) == step::keep);
        REQUIRE(selected.place(reconverted, false).has_value() == false);
        SECTION("the key is answered first")
        {
            selected.note_report(1, 1);
            REQUIRE(selected.follow(document(u8"한자", 6), 1, 1, start, &reconverted, false) == step::discard);
        }
        SECTION("the commit goes first")
        {
            const auto edit { selected.commit(reconverted, 9, false) };
            REQUIRE(edit.has_value());
            REQUIRE(edit->command == luil::text::text_edit_command::replace_all);
            REQUIRE(edit->text == u8"漢字");
            REQUIRE(edit->base != nullptr);
            REQUIRE(*edit->base == u8"한자");
        }
    }
    SECTION("a reconversion ends when its text changes under it")
    {
        const luil::text_input_document reconverted { document(u8"可", 3) };
        overlay.note_report(1, 2);
        REQUIRE(overlay.follow(document(u8"가\n", 4), 2, 2, start, &reconverted) == step::discard);
    }
}

TEST_CASE("A composition that wrote nothing does not show the selected text again", "[host][ime][unanswered-key]")
{
    composition_overlay overlay {};
    luil::text_input_document selected { document(u8"가나", 6) };
    selected.anchor = 0;
    overlay.begin(selected, selected, {});
    overlay.note_input(1, start);

    // 앱의 선택도 그대로다. 조합은 고른 글 자리에 선다.
    const auto before { overlay.place(selected, false) };
    REQUIRE(before.has_value());
    REQUIRE(before->document.text == u8"가나");
    REQUIRE(before->map(0) == 0);
    REQUIRE(before->map(6) == 6);

    overlay.note_report(1, 2);
    REQUIRE(overlay.follow(document(u8"가나", 6), 2, 2, start, &selected) == step::redraw);
    const auto after { overlay.place(selected, false) };
    REQUIRE(after.has_value());
    REQUIRE(after->document.text == u8"가나");
    REQUIRE(after->document.caret == 6);
    REQUIRE(after->map(0) == 6);
    REQUIRE(after->map(6) == 6);
    // 같은 글을 다시 쳤으면 앱의 caret에 한 번 더 들어간다.
    REQUIRE(overlay.place(selected)->document.text == u8"가나가나");
}

// 후보 창은 조합 밖의 글이 있는 자리도 묻는다. 그 글이 앱의 어디로 옮겨 갔는지를 답한다.
TEST_CASE("Text around a composition is found where the app shows it", "[host][ime][unanswered-key]")
{
    using range = std::pair<std::size_t, std::size_t>;
    const auto locate = [](const composition_overlay& overlay, const luil::text_input_document& shown, const std::size_t begin, const std::size_t end) {
        const auto placed { overlay.place(shown) };
        REQUIRE(placed.has_value());
        return overlay.locate(*placed, shown, begin, end);
    };
    composition_overlay overlay {};
    const luil::text_input_document rest { document(u8"하늘", 3) };
    const luil::text_input_document shown { document(u8"하가늘", 6) };
    overlay.begin(rest, rest, {});
    overlay.note_input(1, start);
    REQUIRE(locate(overlay, shown, 0, 3) == range { 0, 3 });
    REQUIRE(locate(overlay, shown, 6, 9) == range { 6, 9 });
    overlay.note_report(1, 1);

    SECTION("a line break before the composition")
    {
        REQUIRE(overlay.follow(document(u8"하\n늘", 4), 1, 1, start, &shown) == step::redraw);
        // 하\n가늘
        REQUIRE(locate(overlay, shown, 0, 3) == range { 0, 3 });
        REQUIRE(locate(overlay, shown, 6, 9) == range { 7, 10 });
        REQUIRE(locate(overlay, shown, 3, 6) == range { 4, 7 });
        REQUIRE(locate(overlay, shown, 0, 9) == range { 0, 10 });
        REQUIRE(locate(overlay, shown, 0, 0) == range { 0, 0 });
        REQUIRE(locate(overlay, shown, 9, 9) == range { 10, 10 });
    }
    SECTION("the caret moved over the text before it")
    {
        REQUIRE(overlay.follow(document(u8"하늘", 0), 1, 1, start, &shown) == step::redraw);
        // 가하늘
        REQUIRE(locate(overlay, shown, 0, 3) == range { 3, 6 });
        REQUIRE(locate(overlay, shown, 6, 9) == range { 6, 9 });
        REQUIRE(locate(overlay, shown, 3, 6) == range { 0, 3 });
        // 앞 글과 조합을 함께 물으면 앱에서는 차례가 뒤집혔다. 조합의 자리로 답한다.
        REQUIRE(locate(overlay, shown, 0, 6) == range { 0, 3 });
    }
    SECTION("text the app no longer has")
    {
        // 첫 바이트가 같은 다른 글자다. 글자의 가운데를 가리키지 않는다.
        REQUIRE(overlay.follow(document(u8"핳늘", 3), 1, 1, start, &shown) == step::redraw);
        REQUIRE(locate(overlay, shown, 0, 3) == range { 3, 3 });
        REQUIRE(locate(overlay, shown, 6, 9) == range { 6, 9 });
    }
    SECTION("the app selected everything")
    {
        luil::text_input_document all { document(u8"하늘", 6) };
        all.anchor = 0;
        REQUIRE(overlay.follow(all, 1, 1, start, &shown) == step::redraw);
        REQUIRE(locate(overlay, shown, 0, 3) == range { 0, 0 });
        REQUIRE(locate(overlay, shown, 6, 9) == range { 3, 3 });
    }
}

TEST_CASE("Every wait for an unanswered input ends", "[host][ime][unanswered-key]")
{
    composition_overlay overlay {};
    const luil::text_input_document rest { document(u8"가", 3) };
    const luil::text_input_document shown { document(u8"가나", 6) };
    const auto late { start + composition_overlay::answer_wait };
    overlay.begin(rest, rest, {});

    SECTION("the report is lost")
    {
        overlay.note_input(1, start);
        REQUIRE(overlay.deadline() == late);
        REQUIRE(overlay.follow(rest, 9, 9, late - std::chrono::milliseconds { 1 }, &shown) == step::keep);
        REQUIRE(overlay.awaiting_input());
        REQUIRE(overlay.follow(rest, 9, 9, late, &shown) == step::keep);
        REQUIRE(overlay.awaiting_input() == false);
        REQUIRE(overlay.deadline().has_value() == false);
        REQUIRE(overlay.follow(document(u8"앱", 3), 9, 9, late, &shown) == step::discard);
    }
    SECTION("the app changes its text while the report is lost")
    {
        // 알림이 없으면 키의 답과 앱이 스스로 바꾼 글이 갈리지 않는다. 한도 뒤의 첫 글까지는 답으로 읽는다.
        const auto after { late + composition_overlay::answer_wait };
        overlay.note_input(1, start);
        REQUIRE(overlay.follow(document(u8"앱", 3), 9, 9, after, &shown) == step::redraw);
        REQUIRE(overlay.place(shown)->document.text == u8"앱나");
        REQUIRE(overlay.follow(document(u8"글", 3), 10, 10, after, &shown) == step::discard);
    }
    SECTION("a paste sent before the report is covered by the report")
    {
        overlay.note_input(1, start);
        overlay.note_posted(4);
        overlay.note_report(1, 5);
        REQUIRE(overlay.follow(rest, 4, 5, start, &shown) == step::keep);
        REQUIRE(overlay.awaiting_input());
        REQUIRE(overlay.follow(document(u8"가붙임", 9), 5, 5, start, &shown) == step::redraw);
    }
    SECTION("the app handles a commit without returning its number")
    {
        // 처리한 표가 왔는데 번호도 글도 그대로다. 편집을 미뤄 두고 나중에 적용하는 앱일 수 있어 한도까지 기다린다.
        const luil::text_input_document answered { document(u8"가", 3, 5) };
        overlay.note_posted(1);
        REQUIRE(overlay.follow(answered, 1, 1, start, nullptr) == step::load);
        overlay.begin(answered, answered, {});
        REQUIRE(overlay.commit(shown, 9).has_value());
        overlay.note_sent(2);
        // 처리하지 않은 동안에는 한도가 없다.
        REQUIRE(overlay.follow(answered, 1, 2, start, nullptr) == step::keep);
        REQUIRE(overlay.deadline().has_value() == false);
        REQUIRE(overlay.follow(answered, 2, 2, start, nullptr) == step::keep);
        REQUIRE(overlay.deadline() == late);
        REQUIRE(overlay.follow(answered, 2, 2, late, nullptr) == step::load);
        REQUIRE(overlay.active() == false);
        REQUIRE(overlay.ground().text == u8"가");
    }
    SECTION("the app handles a commit into a draft without a number")
    {
        // 새로 지은 초안도 번호가 0이다. 앱의 글을 곧바로 싣고, 한도까지는 뒤늦은 번호나 글을 그 편집의 답으로 받는다.
        REQUIRE(overlay.commit(shown, 9).has_value());
        overlay.note_sent(2);
        REQUIRE(overlay.follow(rest, 1, 2, start, nullptr) == step::keep);
        REQUIRE(overlay.follow(rest, 2, 2, start, nullptr) == step::load);
        REQUIRE(overlay.active());
        REQUIRE(overlay.ground().text == u8"가");
        overlay.loaded();
        REQUIRE(overlay.deadline() == late);
        REQUIRE(overlay.follow(rest, 2, 2, start, nullptr) == step::keep);
        const luil::text_input_document next { document(u8"가다", 6) };

        SECTION("the number comes late")
        {
            REQUIRE(overlay.follow(document(u8"가나", 6, 9), 3, 3, start, &next) == step::redraw);
            REQUIRE(overlay.place(next)->document.text == u8"가나다");
        }
        SECTION("the text comes late without a number")
        {
            REQUIRE(overlay.follow(document(u8"가나", 6), 3, 3, start, &next) == step::redraw);
            REQUIRE(overlay.place(next)->document.text == u8"가나다");
            // 답은 한 번뿐이다. 그 뒤의 변경은 앱이 바꾼 것이다.
            REQUIRE(overlay.deadline().has_value() == false);
            REQUIRE(overlay.follow(document(u8"가나나", 9), 3, 3, start, &next) == step::discard);
        }
        SECTION("the text comes after the limit")
        {
            REQUIRE(overlay.follow(rest, 3, 3, late, &next) == step::keep);
            REQUIRE(overlay.deadline().has_value() == false);
            REQUIRE(overlay.follow(document(u8"가나", 6), 3, 3, late, &next) == step::discard);
        }
        SECTION("the text comes late together with the commit after it")
        {
            // 뒤에 친 지우기는 아직이다. 온 글에 이미 든 편집을 다시 얹지 않는다.
            REQUIRE(overlay.commit(next, 10).has_value());
            overlay.note_sent(4);
            overlay.note_character(U'\b', 1, rest);
            REQUIRE(overlay.ground().text == u8"가");
            static_cast<void>(overlay.follow(document(u8"가나다", 9), 4, 4, start, nullptr));
            REQUIRE(overlay.ground().text == u8"가나");
        }
        SECTION("the app takes the same syllable typed again")
        {
            // 앞의 것은 버렸다. 뒤의 것의 답을 앞의 것의 늦은 답으로 읽으면 뒤의 것을 더 기다리다 조합을 버린다.
            const luil::text_input_document second { document(u8"가나다", 9) };
            REQUIRE(overlay.commit(shown, 10).has_value());
            overlay.note_sent(4);
            REQUIRE(overlay.follow(document(u8"가나", 6), 4, 4, start, &second) == step::keep);
            REQUIRE(overlay.follow(document(u8"가나", 6), 4, 4, late, &second) == step::keep);
            REQUIRE(overlay.deadline().has_value() == false);
            REQUIRE(overlay.place(second)->document.text == u8"가나다");
        }
        SECTION("commits after it do not extend its limit")
        {
            // 앱이 확정을 모두 버린다. 편집마다 제 한도까지만 든다. 함께 늘어나면 이어 치는 동안 끝없이 쌓인다.
            const auto later { start + composition_overlay::answer_wait / 2 };
            REQUIRE(overlay.commit(next, 10).has_value());
            overlay.note_sent(4);
            REQUIRE(overlay.follow(rest, 4, 4, later, nullptr) == step::load);
            overlay.loaded();
            REQUIRE(overlay.deadline() == later + composition_overlay::answer_wait);
            const luil::text_input_document third { document(u8"가라", 6) };

            SECTION("the first one is given up")
            {
                REQUIRE(overlay.follow(document(u8"가나", 6), 5, 5, late, &third) == step::discard);
            }
            SECTION("the second one is still answered")
            {
                REQUIRE(overlay.follow(document(u8"가다", 6), 5, 5, late, &third) == step::redraw);
                REQUIRE(overlay.place(third)->document.text == u8"가다라");
            }
        }
        SECTION("the app changes its text")
        {
            REQUIRE(overlay.follow(document(u8"앱", 3), 3, 3, start, &next) == step::discard);
        }
        SECTION("nothing comes")
        {
            REQUIRE(overlay.follow(rest, 2, 2, late, nullptr) == step::load);
            REQUIRE(overlay.active() == false);
        }
    }
    SECTION("the app handles a commit after a key without returning its number")
    {
        // 키가 글을 바꾼 것일 수 있어 온 글 위로 곧바로 옮긴다. 앱이 확정을 미룬 것일 수도 있어 한도까지는 뒤늦은 답을 받는다.
        const bool numbered { GENERATE(false, true) };
        CAPTURE(numbered);
        const luil::text_input_document committed { document(u8"가", 3, numbered ? 5 : 0) };
        const luil::text_input_document second { document(u8"가나다", 9) };
        overlay.end();
        overlay.begin(committed, committed, {});
        overlay.note_input(1, start);
        REQUIRE(overlay.commit(shown, 9).has_value());
        overlay.note_sent(2);
        overlay.note_report(1, 2);
        REQUIRE(overlay.follow(committed, 2, 2, start, &second) == step::redraw);
        REQUIRE(overlay.place(second)->document.text == u8"가다");
        REQUIRE(overlay.awaiting_input() == false);
        REQUIRE(overlay.deadline() == late);

        SECTION("the app applies it late")
        {
            REQUIRE(overlay.follow(document(u8"가나", 6, numbered ? 9 : 0), 3, 3, start, &second) == step::redraw);
            REQUIRE(overlay.place(second)->document.text == u8"가나다");
            REQUIRE(overlay.deadline().has_value() == false);
        }
        if (numbered)
        {
            SECTION("the app trims it as it applies it late")
            {
                // 필터가 다듬어 글은 다르지만 번호가 왔다. 답은 끝났다. 그 뒤에 확정을 얹은 것과 같은 글이 와도 앱이 바꾼 것이다.
                REQUIRE(overlay.follow(document(u8"가a", 4, 9), 3, 3, start, &second) == step::redraw);
                REQUIRE(overlay.deadline().has_value() == false);
                REQUIRE(overlay.follow(document(u8"가a나", 7, 9), 3, 3, start, &second) == step::discard);
            }
        }
        SECTION("the app applies it as it holds the next commit")
        {
            // 늦은 번호는 다른 초안의 것이 아니다. 뒤의 확정도 버리지 않고 기다린다.
            const luil::text_input_document third { document(u8"가나다라", 12) };
            REQUIRE(overlay.commit(second, 10).has_value());
            overlay.note_sent(3);
            REQUIRE(overlay.follow(document(u8"가나", 6, numbered ? 9 : 0), 3, 3, start, &third) == step::redraw);
            REQUIRE(overlay.place(third)->document.text == u8"가나다라");
            REQUIRE(overlay.follow(document(u8"가나다", 9, numbered ? 10 : 0), 4, 4, start, &third) == step::keep);
            REQUIRE(overlay.deadline().has_value() == false);
        }
        SECTION("the app changes its text")
        {
            REQUIRE(overlay.follow(document(u8"앱", 3, numbered ? 5 : 0), 3, 3, start, &second) == step::discard);
        }
        SECTION("nothing comes")
        {
            REQUIRE(overlay.follow(committed, 2, 2, late, &second) == step::keep);
            REQUIRE(overlay.deadline().has_value() == false);
            REQUIRE(overlay.place(second)->document.text == u8"가다");
        }
    }
    SECTION("the app applies late a chain of commits sent before the divergence")
    {
        // 갈리기 전의 확정은 앞 확정이 든 글을 바탕으로 싣는다. 앱이 하나씩 처리하고 미뤄도 뒤의 것까지 늦은 답으로 읽어야 한다.
        const bool key { GENERATE(false, true) };
        const bool numbered { GENERATE(false, true) };
        CAPTURE(key, numbered);
        const luil::text_input_document sent { document(u8"가나다", 9) };
        std::vector<composition_overlay::change> chain(2);
        chain[0].text = u8"가나";
        chain[0].base = std::make_shared<const std::u8string>(rest.text);
        chain[1].text = sent.text;
        chain[1].base = std::make_shared<const std::u8string>(chain[0].text);
        for (std::size_t index { 0 }; index < chain.size(); ++index)
        {
            chain[index].kind = composition_overlay::change::action::replace;
            chain[index].caret = chain[index].text.size();
            chain[index].anchor = chain[index].caret;
            chain[index].sequence = 9 + index;
            chain[index].ticket = 2 + index;
        }
        overlay.end();
        overlay.begin(rest, sent, chain);
        if (key)
        {
            overlay.note_input(1, start);
            overlay.note_report(1, 3);
        }
        static_cast<void>(overlay.follow(rest, 2, 3, start, nullptr));
        overlay.loaded();
        static_cast<void>(overlay.follow(rest, 3, 3, start, nullptr));
        overlay.loaded();
        REQUIRE(overlay.active());
        const luil::text_input_document next { document(u8"가라", 6) };
        if (GENERATE(false, true))
        {
            REQUIRE(overlay.follow(document(u8"가나", 6, numbered ? 9 : 0), 4, 4, start, &next) == step::redraw);
            REQUIRE(overlay.place(next)->document.text == u8"가나라");
        }
        REQUIRE(overlay.follow(document(u8"가나다", 9, numbered ? 10 : 0), 5, 5, start, &next) == step::redraw);
        REQUIRE(overlay.place(next)->document.text == u8"가나다라");
        REQUIRE(overlay.deadline().has_value() == false);
    }
    SECTION("a key clears the draft before the commit lands")
    {
        const luil::text_input_document second { document(u8"가나다", 9) };
        overlay.note_input(1, start);
        REQUIRE(overlay.commit(shown, 9).has_value());
        overlay.note_sent(2);
        overlay.note_report(1, 2);
        const luil::text_input_document cleared { document(u8"나", 3) };
        REQUIRE(overlay.follow(cleared, 2, 2, start, &second) == step::redraw);
        REQUIRE(overlay.place(second)->document.text == u8"나다");

        SECTION("the app changes its text")
        {
            REQUIRE(overlay.follow(document(u8"앱", 3), 3, 3, start, &second) == step::discard);
        }
        SECTION("nothing else comes")
        {
            REQUIRE(overlay.follow(cleared, 3, 3, start, nullptr) == step::load);
            overlay.loaded();
            REQUIRE(overlay.follow(cleared, 3, 3, late, nullptr) == step::load);
            REQUIRE(overlay.active() == false);
            REQUIRE(overlay.ground().text == u8"나");
        }
    }
    SECTION("a composition stands on a commit the app does not answer")
    {
        // 미뤄 적용하는 앱일 수 있어 한도까지 둔다. 그때까지 확정하지 않으면 앱에 없는 글 위의 조합이라 버린다.
        const luil::text_input_document second { document(u8"가나다", 9) };
        REQUIRE(overlay.commit(shown, 9).has_value());
        overlay.note_sent(2);
        REQUIRE(overlay.follow(rest, 2, 2, start, &second) == step::keep);
        REQUIRE(overlay.deadline() == late);
        REQUIRE(overlay.follow(rest, 2, 2, late - std::chrono::milliseconds { 1 }, &second) == step::keep);
        REQUIRE(overlay.follow(rest, 2, 2, late, &second) == step::discard);
        REQUIRE(overlay.ground().text == u8"가");
    }
    SECTION("the app drops a commit and answers the next one")
    {
        // 조합이 있으면 그 밑의 편집을 한도까지 둔다. 뒤의 편집만 든 글이 그 번호와 함께 오면 앱이 바꾼 글이 아니라 답이다.
        const bool changed { GENERATE(false, true) };
        const luil::text_input_document second { document(u8"가나다", 9) };
        const luil::text_input_document third { document(u8"가나다라", 12) };
        REQUIRE(overlay.commit(shown, 9).has_value());
        overlay.note_sent(2);
        REQUIRE(overlay.follow(rest, 2, 2, start, &second) == step::keep);
        REQUIRE(overlay.commit(second, 10).has_value());
        overlay.note_sent(3);
        if (changed)
            REQUIRE(overlay.follow(document(u8"앱다", 6, 10), 3, 3, start, &third) == step::discard);
        else
        {
            REQUIRE(overlay.follow(document(u8"가다", 6, 10), 3, 3, start, &third) == step::redraw);
            REQUIRE(overlay.place(third)->document.text == u8"가다라");
        }
    }
}

// 앞의 확정에 가려 답을 따지지 못한 확정도 처리한 때부터 센다. 확정마다 더해지면 이어 친 만큼 버린 글이 오래 남는다.
TEST_CASE("Every commit the app drops is given up on its own limit", "[host][ime][unanswered-key]")
{
    constexpr std::chrono::milliseconds between { 100 };
    const bool numbered { GENERATE(false, true) };
    const bool composing { GENERATE(false, true) };
    CAPTURE(numbered, composing);
    composition_overlay overlay {};
    const luil::text_input_document app { document(u8"말", 3, numbered ? 5 : 0) };
    luil::text_input_document shown { app };
    overlay.begin(app, app, {});
    std::uint64_t ticket { 0 };
    for (const std::u8string_view syllable : { u8"가", u8"나", u8"다" })
    {
        shown.text += syllable;
        shown.caret = shown.text.size();
        shown.anchor = shown.caret;
        REQUIRE(overlay.commit(shown, 9 + ticket).has_value());
        overlay.note_sent(++ticket);
        luil::text_input_document next { shown };
        next.text += u8"끝";
        next.caret = next.text.size();
        next.anchor = next.caret;
        if (overlay.follow(app, ticket, ticket, start + (ticket - 1) * between, composing ? &next : nullptr) == step::load)
        {
            overlay.loaded();
            shown = overlay.ground();
        }
        REQUIRE(overlay.active());
    }
    for (std::uint64_t index { 0 }; index < ticket; ++index)
    {
        REQUIRE(overlay.deadline().has_value());
        luil::text_input_document next { shown };
        next.text += u8"끝";
        next.caret = next.text.size();
        next.anchor = next.caret;
        // 조합은 처음 놓을 때 버려진다. 그 뒤에는 조합이 없다.
        const bool first { composing && index == 0 };
        const step result { overlay.follow(app, ticket, ticket, start + index * between + composition_overlay::answer_wait, first ? &next : nullptr) };
        REQUIRE((result == step::discard) == first);
        overlay.loaded();
    }
    REQUIRE(overlay.deadline().has_value() == false);
    REQUIRE(overlay.ground().text == u8"말");
    static_cast<void>(overlay.follow(app, ticket, ticket, start + (ticket - 1) * between + composition_overlay::answer_wait, nullptr));
    REQUIRE(overlay.active() == false);
}

// 버린 확정의 답은 오지 않는다. 뒤의 확정만 든 글이 오면 앱이 바꾼 글이 아니라 답이다. 번호를 돌려주지 않는 앱에서는 글로만 안다.
TEST_CASE("A commit the app takes after dropping the ones before it is its answer", "[host][ime][unanswered-key]")
{
    const std::size_t dropped { GENERATE(std::size_t { 1 }, std::size_t { 2 }) };
    const bool numbered { GENERATE(true, false) };
    CAPTURE(dropped, numbered);
    composition_overlay overlay {};
    const luil::text_input_document app { document(u8"말", 3, numbered ? 5 : 0) };
    overlay.begin(app, app, {});
    std::u8string text { app.text };
    std::uint64_t ticket { 0 };
    const auto commit = [&](const std::u8string_view syllable) {
        text += syllable;
        REQUIRE(overlay.commit(document(text, text.size()), 9 + ticket).has_value());
        overlay.note_sent(++ticket);
    };
    const auto composing = [&] {
        return document(text + u8"끝", text.size() + 3);
    };
    for (std::size_t index { 0 }; index < dropped; ++index)
    {
        commit(index == 0 ? u8"가" : u8"나");
        const luil::text_input_document next { composing() };
        REQUIRE(overlay.follow(app, ticket, ticket, start + index * std::chrono::milliseconds { 100 }, &next) == step::keep);
    }
    commit(u8"다");
    const luil::text_input_document next { composing() };
    const std::uint64_t sequence { numbered ? 8 + ticket : 0 };
    const auto later { start + std::chrono::milliseconds { 300 } };

    SECTION("the app takes it at once")
    {
        REQUIRE(overlay.follow(document(u8"말다", 6, sequence), ticket, ticket, later, &next) == step::redraw);
        REQUIRE(overlay.place(next)->document.text == u8"말다끝");
        REQUIRE(overlay.deadline().has_value() == false);
        // 답은 끝났다. 버린 확정을 얹은 글이 와도 앱이 바꾼 것이다.
        REQUIRE(overlay.follow(document(u8"말다가", 9, sequence), ticket, ticket, later, &next) == step::discard);
    }
    SECTION("the app takes it later")
    {
        REQUIRE(overlay.follow(app, ticket, ticket, later, &next) == step::keep);
        REQUIRE(overlay.follow(document(u8"말다", 6, sequence), ticket, ticket, later, &next) == step::redraw);
        REQUIRE(overlay.place(next)->document.text == u8"말다끝");
        REQUIRE(overlay.deadline().has_value() == false);
    }
    SECTION("the app changes its text")
    {
        const std::u8string_view changed { GENERATE(as<std::u8string_view> {}, u8"앱", u8"앱다", u8"다", u8"말다앱", u8"말끝") };
        REQUIRE(overlay.follow(document(std::u8string { changed }, changed.size(), sequence), ticket, ticket, later, &next) == step::discard);
        // 번호가 오지 않았으면 확정의 답은 아직이다. 한도까지 앱의 글에 얹어 둔다.
        if (numbered)
            REQUIRE(overlay.ground().text == changed);
    }
}

// 앞의 확정을 뺀 글은 그 확정을 처리하고도 답하지 않은 것을 이미 보았을 때만, 앱이 처리한 확정으로만 짓는다. 그 밖에는 앱이 바꾼
// 글이다.
TEST_CASE("A text without the first commit is the answer only after that commit went unanswered", "[host][ime][unanswered-key]")
{
    const bool numbered { GENERATE(false, true) };
    CAPTURE(numbered);
    composition_overlay overlay {};
    const luil::text_input_document app { document(u8"말", 3, numbered ? 5 : 0) };
    overlay.begin(app, app, {});
    REQUIRE(overlay.commit(document(u8"말가", 6), 9).has_value());
    overlay.note_sent(1);
    const luil::text_input_document second { document(u8"말가나", 9) };
    const luil::text_input_document third { document(u8"말가나다", 12) };

    SECTION("both commits are handled in one tree")
    {
        REQUIRE(overlay.commit(second, 10).has_value());
        overlay.note_sent(2);
        REQUIRE(overlay.follow(document(u8"말나", 6, numbered ? 10 : 0), 2, 2, start, &third) == step::discard);
    }
    SECTION("the second commit is not handled yet")
    {
        REQUIRE(overlay.follow(app, 1, 1, start, &second) == step::keep);
        REQUIRE(overlay.commit(second, 10).has_value());
        overlay.note_sent(2);
        REQUIRE(overlay.follow(document(u8"말나", 6, numbered ? 5 : 0), 1, 2, start, &third) == step::discard);
    }
    SECTION("the number did not move")
    {
        // 번호를 돌려주는 앱이면 답에는 번호가 온다.
        REQUIRE(overlay.follow(app, 1, 1, start, &second) == step::keep);
        REQUIRE(overlay.commit(second, 10).has_value());
        overlay.note_sent(2);
        const step result { overlay.follow(document(u8"말나", 6, numbered ? 5 : 0), 2, 2, start, &third) };
        REQUIRE(result == (numbered ? step::discard : step::redraw));
    }
}

// 번호를 돌려주지 않는 앱이 밀린 확정을 한꺼번에 적용했다. 앞의 것도 그 글에 들었으므로 더 기다릴 답이 없다.
TEST_CASE("Commits that land together leave no late answer behind", "[host][ime][unanswered-key]")
{
    // 답을 모르는 키가 앞에 있으면 조합 중에도 확정을 놓고 뒤늦은 답만 받는다.
    const bool key { GENERATE(false, true) };
    CAPTURE(key);
    composition_overlay overlay {};
    const luil::text_input_document app { document(u8"말", 3) };
    overlay.begin(app, app, {});
    if (key)
        overlay.note_input(1, start);
    REQUIRE(overlay.commit(document(u8"말가", 6), 1).has_value());
    overlay.note_sent(1);
    const luil::text_input_document second { document(u8"말가나", 9) };
    REQUIRE(overlay.follow(app, key ? 0 : 1, 1, start, &second) == step::keep);
    REQUIRE(overlay.commit(second, 2).has_value());
    overlay.note_sent(2);
    if (key)
        overlay.note_report(1, 2);
    const luil::text_input_document third { document(u8"말가나다", 12) };

    SECTION("the app applies them together")
    {
        static_cast<void>(overlay.follow(second, 2, 2, start, key ? &third : nullptr));
        REQUIRE(overlay.ground().text == u8"말가나");
        REQUIRE(overlay.deadline().has_value() == false);
        if (overlay.active() == false)
            overlay.begin(second, second, {});

        SECTION("the next commit comes late")
        {
            REQUIRE(overlay.commit(third, 3).has_value());
            overlay.note_sent(3);
            static_cast<void>(overlay.follow(second, 3, 3, start, nullptr));
            overlay.loaded();
            const luil::text_input_document fourth { document(u8"말가나라", 12) };
            REQUIRE(overlay.follow(document(u8"말가나다", 12), 3, 3, start, &fourth) == step::redraw);
            REQUIRE(overlay.place(fourth)->document.text == u8"말가나다라");
        }
        SECTION("the app changes its text")
        {
            // 이미 든 확정을 한 번 더 얹은 글이다. 그 확정의 늦은 답이 아니다.
            const std::u8string_view changed { GENERATE(as<std::u8string_view> {}, u8"말가나가", u8"말가나나", u8"앱") };
            REQUIRE(overlay.follow(document(std::u8string { changed }, changed.size()), 3, 3, start, &third) == step::discard);
        }
    }
    SECTION("the app changes its text instead")
    {
        // 확정 둘을 얹은 글이 아니다.
        const std::u8string_view changed { GENERATE(as<std::u8string_view> {}, u8"말가나앱", u8"앱가나", u8"가나", u8"말나가") };
        if (key)
        {
            // 키의 답이 온 글까지는 앱이 바꾼 것과 갈리지 않는다.
            REQUIRE(overlay.follow(app, 2, 2, start, &third) == step::redraw);
        }
        REQUIRE(overlay.follow(document(std::u8string { changed }, changed.size()), 3, 3, start, &third) == step::discard);
    }
}

// 글자는 input thread를 거치고 확정은 곧바로 간다. 앱이 글자를 처리하기 전에 그 뒤의 확정에 답해도 다음 확정의 기다림이 선다.
TEST_CASE("A commit answered before the character it follows leaves the next one waiting", "[host][ime][unanswered-key]")
{
    composition_overlay overlay {};
    const luil::text_input_document app { document(u8"말", 3, 5) };
    overlay.begin(app, app, {});
    overlay.note_input(1, start);
    overlay.note_character(U' ', 1, document(u8"말 ", 4));
    REQUIRE(overlay.commit(document(u8"말 가", 7), 9).has_value());
    overlay.note_sent(1);
    REQUIRE(overlay.commit(document(u8"말 가나", 10), 10).has_value());
    overlay.note_sent(2);

    const luil::text_input_document next { document(u8"말 가나다", 13) };
    REQUIRE(overlay.follow(document(u8"말가", 6, 9), 2, 2, start, &next) == step::redraw);
    // 글자의 알림을 기다리는 한도와 확정의 한도가 같은 때다.
    REQUIRE(overlay.deadline() == start + composition_overlay::answer_wait);
}

// 멈춘 앱에 글자를 한도보다 많이 쳤다. 넘친 글자도 앱의 글에 얹혀 있어야 조합이 제자리에 선다.
TEST_CASE("Characters beyond the kept count still stand on the app text", "[host][ime][unanswered-key]")
{
    constexpr std::uint64_t typed { 40 };
    composition_overlay overlay {};
    luil::text_input_document rest {};
    overlay.begin(rest, rest, {});
    const auto type = [&overlay, &rest](const char32_t character, const std::uint64_t ticket) {
        if (character == U'\b')
            rest.text.resize(rest.text.size() - 3);
        else
            rest.text += u8"가";
        rest.caret = rest.text.size();
        rest.anchor = rest.caret;
        overlay.note_input(ticket, start);
        overlay.note_character(character, ticket, rest);
    };
    const auto full = [](const std::size_t count) {
        std::u8string text {};
        for (std::size_t index { 0 }; index < count; ++index)
            text += u8"가";
        return text;
    };
    for (std::uint64_t ticket { 1 }; ticket <= typed; ++ticket)
        type(U'가', ticket);
    REQUIRE(overlay.ground().text == full(typed));

    SECTION("the app answers them one by one")
    {
        luil::text_input_document shown { rest };
        shown.text += u8"나";
        shown.caret = shown.text.size();
        shown.anchor = shown.caret;
        for (std::uint64_t ticket { 1 }; ticket <= typed; ++ticket)
        {
            overlay.note_report(ticket, ticket);
            const std::u8string answered { full(ticket) };
            REQUIRE(overlay.follow(document(answered, answered.size()), ticket, ticket, start, &shown) == step::keep);
            REQUIRE(overlay.place(shown)->document.text == shown.text);
        }
    }
    SECTION("backspaces after them take back as many")
    {
        for (std::uint64_t ticket { typed + 1 }; ticket <= typed * 2; ++ticket)
            type(U'\b', ticket);
        REQUIRE(overlay.ground().text.empty());
        overlay.note_report(typed * 2, typed * 2);
        REQUIRE(overlay.follow({}, typed * 2, typed * 2, start, nullptr) == step::load);
        REQUIRE(overlay.active() == false);
    }
}

TEST_CASE("Characters stand on the app text until the app answers them", "[host][ime][unanswered-key]")
{
    composition_overlay overlay {};
    const luil::text_input_document rest { document(u8"가", 3) };
    const luil::text_input_document spaced { document(u8"가 ", 4) };
    const luil::text_input_document shown { document(u8"가 나", 7) };
    overlay.begin(rest, rest, {});
    overlay.note_input(1, start);
    overlay.note_character(U' ', 1, spaced);
    REQUIRE(overlay.place(shown)->document.text == u8"가 나");
    overlay.note_report(1, 3);

    SECTION("the app took it")
    {
        REQUIRE(overlay.follow(spaced, 3, 3, start, &shown) == step::keep);
        REQUIRE(overlay.place(shown)->document.text == u8"가 나");
    }
    SECTION("the app dropped it")
    {
        REQUIRE(overlay.follow(rest, 2, 3, start, &shown) == step::keep);
        REQUIRE(overlay.follow(rest, 3, 3, start, &shown) == step::redraw);
        REQUIRE(overlay.place(shown)->document.text == u8"가나");
    }
}

#include "desktop_controls.h"

#include "luil/ui/number_input.h"

#include "luil/text/utf8_text.h"
#include "luil/ui/app_message.h"
#include "luil/ui/dialog_elements.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_interaction.h"
#include "luil/ui/ui_tree.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

// 숫자 칸은 글을 읽고 재는 순수 함수와, 그것으로 증감·오류를 보이는 칸으로 나뉜다 (number-input-design.md).

namespace {
    using luil_test::desktop_metrics;
    using luil_test::desktop_slot;

    using luil::number_input_problem;
    using luil::value_step;

    constexpr luil::ui_element_kind kind_number { luil::application_element_kind(0) };
    constexpr luil::text_input_target number_target { 7 };

    struct number_text_intent
    {
        std::u8string text {};
    };

    struct edit_intent
    {
    };

    [[nodiscard]] luil::number_input_range seconds_range()
    {
        return { .minimum = 0.0, .maximum = 3600.0, .step = 5.0 };
    }

    [[nodiscard]] std::optional<std::u8string> stepped(const std::u8string_view text, const luil::number_input_range& range, const value_step step)
    {
        return luil::stepped_number_input(text, range, step);
    }

    // 조각의 글자마다 숫자 거르기를 거는 선택 필터다. 글 전체에서 글자를 버리므로 끝점이 옮겨지는지 잴 수 있다.
    [[nodiscard]] luil::text_selection_filter digit_by_digit()
    {
        const auto digits { luil::number_selection_filter(seconds_range()) };
        const auto by_character = [digits](const std::u8string_view text, const std::size_t caret, const std::size_t anchor) {
            luil::filtered_text kept {};
            for (std::size_t at { 0 }; at < text.size();)
            {
                const std::size_t length { luil::text::utf8_decode(text, at).length };
                kept.text += digits(text.substr(at, length));
                at += length;
                if (at <= caret)
                    kept.caret = kept.text.size();
                if (at <= anchor)
                    kept.anchor = kept.text.size();
            }
            return kept;
        };
        return { by_character };
    }

    class number_policy final : public luil::interaction_policy
    {
    public:
        [[nodiscard]] std::optional<luil::text_input_target> text_target_of(const luil::ui_element_kind kind) const override
        {
            return kind == kind_number ? std::optional<luil::text_input_target> { number_target } : std::nullopt;
        }

        [[nodiscard]] luil::input_action make_text_edit_action(const luil::text_edit_request&) const override
        {
            return luil::input_action { luil::app_message { edit_intent {} } };
        }

        [[nodiscard]] std::vector<luil::input_action> on_key(const luil::ui_tree*, const luil::key_pressed_event&, const luil::interaction_snapshot&) override
        {
            ++keys;
            return {};
        }

        int keys { 0 };
    };

    [[nodiscard]] luil::text_input_config number_config(const bool spin)
    {
        luil::text_input_config config {};
        config.number = luil::text_input_number {
            .range = seconds_range(),
            .change_to = [](std::u8string text) { return luil::input_action { luil::app_message { number_text_intent { std::move(text) } } }; },
            .spin_buttons = spin,
            .increase_tooltip = u8"늘리기",
            .decrease_tooltip = u8"줄이기",
        };
        return config;
    }

    [[nodiscard]] std::unique_ptr<luil::text_input_element> make_number_input(std::u8string text, luil::text_input_config config)
    {
        luil::text_input_view view {};
        view.caret = text.size();
        view.anchor = text.size();
        view.text = std::move(text);
        auto input { std::make_unique<luil::text_input_element>(luil::ui_element_id { kind_number, u8"seconds" }, std::move(view), std::move(config)) };
        input->arrange(desktop_slot({ 0.0f, 0.0f, 160.0f, 28.0f + luil::text_input_element::error_height_for(input->config()) }, 1.0f));
        return input;
    }

    [[nodiscard]] std::optional<std::u8string> stepped_text(const std::vector<luil::input_action>& actions)
    {
        if (actions.size() != 1)
            return std::nullopt;
        const auto* const message { std::get_if<luil::app_message>(&actions[0]) };
        const auto* const intent { message != nullptr ? message->get<number_text_intent>() : nullptr };
        return intent != nullptr ? std::optional<std::u8string> { intent->text } : std::nullopt;
    }

    [[nodiscard]] bool is_edit(const std::vector<luil::input_action>& actions)
    {
        if (actions.size() != 1)
            return false;
        const auto* const message { std::get_if<luil::app_message>(&actions[0]) };
        return message != nullptr && message->get<edit_intent>() != nullptr;
    }

    // 칸을 눌러 초점을 준 controller다.
    struct focused_number
    {
        number_policy policy {};
        luil::interaction_controller controller { &policy };

        explicit focused_number(std::unique_ptr<luil::text_input_element> input)
        {
            controller.set_tree(std::make_shared<const luil::ui_tree>(std::move(input)));
            static_cast<void>(controller.process(luil::pointer_pressed_event { 10.0f, 14.0f, luil::pointer_button::left }));
            static_cast<void>(controller.process(luil::pointer_released_event { 10.0f, 14.0f, luil::pointer_button::left }));
        }

        [[nodiscard]] std::vector<luil::input_action> press(const luil::key_code key, const bool control = false, const bool shift = false)
        {
            return controller.process(luil::key_pressed_event { key, control, shift });
        }
    };
}

TEST_CASE("A number field reads ASCII, full-width and minus-sign digits", "[number][input]")
{
    const luil::number_input_range range { .minimum = -100.0, .maximum = 100.0, .step = 1.0 };
    REQUIRE(luil::check_number_input(u8"42", range) == luil::number_input_check { number_input_problem::none, 42.0 });
    // 붙여넣은 글의 앞뒤 공백·줄바꿈은 무시한다.
    REQUIRE(luil::check_number_input(u8"  42\r\n", range).value == 42.0);
    // IME가 전각 모드로 확정한 숫자와 문서에서 복사한 수학 빼기다.
    REQUIRE(luil::check_number_input(u8"４２", range).value == 42.0);
    REQUIRE(luil::check_number_input(u8"−12", range).value == -12.0);
    REQUIRE(luil::check_number_input(u8"－7", range).value == -7.0);
    REQUIRE(luil::check_number_input(u8"+3", range).value == 3.0);
    REQUIRE(luil::check_number_input(u8"", range).problem == number_input_problem::empty);
    REQUIRE(luil::check_number_input(u8"   ", range).problem == number_input_problem::empty);
}

TEST_CASE("A number field rejects grouping, stray characters and too many decimals", "[number][input]")
{
    const luil::number_input_range integers { .minimum = 0.0, .maximum = 10000.0 };
    // 천 단위 쉼표는 소수점 쉼표와 섞이면 값이 천 배가 되므로 받지 않는다.
    REQUIRE(luil::check_number_input(u8"1,200", integers).problem == number_input_problem::not_a_number);
    REQUIRE(luil::check_number_input(u8"12a", integers).problem == number_input_problem::not_a_number);
    REQUIRE(luil::check_number_input(u8"1 2", integers).problem == number_input_problem::not_a_number);
    REQUIRE(luil::check_number_input(u8"-", integers).problem == number_input_problem::not_a_number);
    REQUIRE(luil::check_number_input(u8"1..2", integers).problem == number_input_problem::not_a_number);
    // 정수 칸의 소수는 자릿수 초과다. 끝의 0은 자릿수로 세지 않는다.
    REQUIRE(luil::check_number_input(u8"1.5", integers).problem == number_input_problem::too_precise);
    REQUIRE(luil::check_number_input(u8"7.00", integers) == luil::number_input_check { number_input_problem::none, 7.0 });

    const luil::number_input_range tenths { .minimum = 0.0, .maximum = 10.0, .step = 0.1, .decimals = 1 };
    REQUIRE(luil::check_number_input(u8"1.50", tenths).value == 1.5);
    REQUIRE(luil::check_number_input(u8".5", tenths).value == 0.5);
    REQUIRE(luil::check_number_input(u8"2.", tenths).value == 2.0);
    REQUIRE(luil::check_number_input(u8"1.25", tenths).problem == number_input_problem::too_precise);
}

TEST_CASE("A number field reports out-of-range values with the value it read", "[number][input]")
{
    const luil::number_input_range range { seconds_range() };
    REQUIRE(luil::check_number_input(u8"3600", range).valid());
    REQUIRE(luil::check_number_input(u8"0", range).valid());
    REQUIRE(luil::check_number_input(u8"3601", range) == luil::number_input_check { number_input_problem::above_maximum, 3601.0 });
    REQUIRE(luil::check_number_input(u8"-1", range) == luil::number_input_check { number_input_problem::below_minimum, -1.0 });
    // 정수로 담을 수 없는 크기는 부호에 따라 범위 밖이다.
    REQUIRE(luil::check_number_input(u8"99999999999999999999", range).problem == number_input_problem::above_maximum);
    REQUIRE(luil::check_number_input(u8"-99999999999999999999", luil::number_input_range {}).problem == number_input_problem::below_minimum);
    // 범위가 없으면 담을 수 있는 크기 안에서는 모두 받는다.
    REQUIRE(luil::check_number_input(u8"-123456", luil::number_input_range {}).valid());
}

TEST_CASE("A number field steps on the grid counted from the minimum", "[number][input]")
{
    const luil::number_input_range range { seconds_range() };
    REQUIRE(stepped(u8"10", range, value_step::increase) == u8"15");
    REQUIRE(stepped(u8"10", range, value_step::decrease) == u8"5");
    // 눈금 사이에서는 가까운 위·아래 눈금으로 간다.
    REQUIRE(stepped(u8"12", range, value_step::increase) == u8"15");
    REQUIRE(stepped(u8"12", range, value_step::decrease) == u8"10");
    // 쪽 걸음은 정하지 않으면 걸음의 10배다.
    REQUIRE(stepped(u8"10", range, value_step::increase_page) == u8"60");
    REQUIRE(stepped(u8"100", range, value_step::decrease_page) == u8"50");
    // 범위로 접고, 끝에 닿은 걸음은 없다.
    REQUIRE(stepped(u8"3598", range, value_step::increase) == u8"3600");
    REQUIRE(stepped(u8"3600", range, value_step::increase).has_value() == false);
    REQUIRE(stepped(u8"0", range, value_step::decrease).has_value() == false);
    REQUIRE(stepped(u8"9000", range, value_step::increase) == u8"3600");
    REQUIRE(stepped(u8"-40", range, value_step::decrease) == u8"0");
    REQUIRE(stepped(u8"10", range, value_step::minimum) == u8"0");
    REQUIRE(stepped(u8"10", range, value_step::maximum) == u8"3600");
    // 비었거나 읽을 수 없는 글은 0을 범위로 접은 값이 된다.
    REQUIRE(stepped(u8"", range, value_step::increase) == u8"0");
    REQUIRE(stepped(u8"abc", luil::number_input_range { .minimum = 10.0, .maximum = 20.0 }, value_step::decrease) == u8"10");
    // 끝이 정해지지 않은 범위에는 Home·End의 자리가 없다.
    REQUIRE(stepped(u8"10", luil::number_input_range {}, value_step::maximum).has_value() == false);
    // 전각으로 적힌 글도 읽고 ASCII로 다시 쓴다.
    REQUIRE(stepped(u8"１０", range, value_step::increase) == u8"15");
}

TEST_CASE("A number field steps decimals exactly and writes the configured places", "[number][input]")
{
    const luil::number_input_range range { .minimum = -1.0, .maximum = 1.0, .step = 0.1, .decimals = 2 };
    // 0.1을 세 번 더해도 0.30000000000000004가 되지 않는다.
    std::u8string text { u8"0" };
    for (int index { 0 }; index < 3; ++index)
        text = *stepped(text, range, value_step::increase);
    REQUIRE(text == u8"0.30");
    REQUIRE(stepped(u8"0.05", range, value_step::increase) == u8"0.10");
    REQUIRE(stepped(u8"-0.05", range, value_step::decrease) == u8"-0.10");
    REQUIRE(stepped(u8"-0.9", range, value_step::decrease_page) == u8"-1.00");
    REQUIRE(luil::format_number_input(0.5, range) == u8"0.50");
    REQUIRE(luil::format_number_input(-3.0, luil::number_input_range {}) == u8"-3");
    REQUIRE(luil::format_number_input(0.004, range) == u8"0.00");
}

TEST_CASE("A number filter drops a typed character a number of the range cannot contain", "[number][input]")
{
    const luil::text_insert_filter positive_integers { luil::number_input_filter(seconds_range()) };
    REQUIRE(positive_integers(u8"7") == u8"7");
    REQUIRE(positive_integers(u8"３") == u8"3");
    for (const std::u8string_view dropped : { u8"원", u8" ", u8",", u8".", u8"-", u8"+" })
        REQUIRE(positive_integers(dropped).empty());
    REQUIRE(positive_integers(u8"").empty());

    const luil::text_insert_filter signed_decimals { luil::number_input_filter({ .minimum = -10.0, .maximum = 10.0, .decimals = 1 }) };
    REQUIRE(signed_decimals(u8"−") == u8"-");
    REQUIRE(signed_decimals(u8"．") == u8".");
    REQUIRE(signed_decimals(u8",").empty());
}

TEST_CASE("A number filter inserts a pasted or committed piece as it is and the check reports it", "[number][input]")
{
    const luil::number_input_range integers { seconds_range() };
    const luil::number_input_range tenths { .minimum = -10.0, .maximum = 10.0, .decimals = 1 };
    const auto pasted = [](const std::u8string_view text, const luil::number_input_range& range) {
        luil::text::text_edit_state state {};
        luil::apply_text_edit(state, luil::text_edit_request { .target = number_target, .command = luil::text::text_edit_command::insert, .text = std::u8string { text } }, luil::number_input_filter(range));
        return state.text;
    };

    // 글자를 버리면 127·35가 되어 값이 조용히 바뀐다.
    REQUIRE(pasted(u8"12.7", integers) == u8"12.7");
    REQUIRE(luil::check_number_input(pasted(u8"12.7", integers), integers).problem == number_input_problem::too_precise);
    REQUIRE(pasted(u8"3,5", tenths) == u8"3,5");
    REQUIRE(luil::check_number_input(pasted(u8"3,5", tenths), tenths).problem == number_input_problem::not_a_number);
    REQUIRE(pasted(u8"-1", integers) == u8"-1");
    REQUIRE(luil::check_number_input(pasted(u8"-1", integers), integers).problem == number_input_problem::below_minimum);
    REQUIRE(pasted(u8"1 200 원", integers) == u8"1 200 원");
    // 전각 숫자도 그대로 두고 검사가 읽는다.
    REQUIRE(pasted(u8"３０", integers) == u8"３０");
    REQUIRE(luil::check_number_input(pasted(u8"３０", integers), integers) == luil::number_input_check { number_input_problem::none, 30.0 });
}

TEST_CASE("A number replacement keeps the whole inserted piece even when the old value overlaps it", "[number][input]")
{
    const auto range { seconds_range() };
    const auto filter { luil::number_input_filter(range) };
    luil::text::text_edit_state state {};
    luil::text::text_edit_set_text(state, u8"1207", true);
    luil::text_edit_request edit { .target = number_target, .command = luil::text::text_edit_command::replace_all, .offset = 4, .text = u8"12.7" };

    SECTION("setting a value without a selection")
    {
        edit.whole_value = true;
        luil::apply_text_edit(state, edit, filter);
        REQUIRE(state.text == u8"12.7");
        CHECK(state.caret == 4u);
        CHECK(luil::check_number_input(state.text, range).problem == number_input_problem::too_precise);

        edit.text = u8"３";
        edit.offset = edit.text.size();
        luil::apply_text_edit(state, edit, filter);
        CHECK(state.text == u8"3");
        CHECK(state.caret == 1u);
    }
    SECTION("replacing a selection from the keyboard")
    {
        luil::text::text_edit_select_all(state);
        edit.base = std::make_shared<const std::u8string>(state.text);
        luil::apply_text_edit(state, edit, filter);
        REQUIRE(state.text == u8"12.7");
        CHECK(luil::check_number_input(state.text, range).problem == number_input_problem::too_precise);
        REQUIRE(luil::text::text_edit_undo(state));
        CHECK(state.text == u8"1207");
    }
    SECTION("replacing a backwards selection inside the value")
    {
        luil::text::text_edit_set_text(state, u8"13057", true);
        state.caret = 1;
        state.anchor = 4;
        edit.text = u8"13,57";
        edit.base = std::make_shared<const std::u8string>(state.text);
        luil::apply_text_edit(state, edit, filter);
        REQUIRE(state.text == u8"13,57");
        CHECK(state.caret == 4u);
        CHECK(luil::check_number_input(state.text, range).problem == number_input_problem::not_a_number);
    }
    SECTION("a rejected character leaves the selected digit in place")
    {
        state.caret = 3;
        state.anchor = 2;
        edit.offset = 3;
        luil::apply_text_edit(state, edit, filter);
        CHECK(state.text == u8"1207");
        CHECK(state.caret == 3u);
        CHECK(state.anchor == 2u);
        CHECK(state.undo.empty());
    }
    SECTION("collapsing a selection does not refilter the text")
    {
        luil::text::text_edit_set_text(state, u8"12.7", true);
        state.caret = 3;
        state.anchor = 2;
        edit.offset = 3;
        luil::apply_text_edit(state, edit, filter);
        CHECK(state.text == u8"12.7");
        CHECK(state.anchor == 3u);
        CHECK(state.caret == 3u);
    }
}

TEST_CASE("The explicit IME range identifies the piece inserted into a number", "[number][input][ime]")
{
    const auto filter { luil::number_input_filter(seconds_range()) };
    luil::text::text_edit_state state {};
    luil::text::text_edit_set_text(state, u8"1207", true);
    luil::text_edit_request edit { .target = number_target, .command = luil::text::text_edit_command::replace_all, .offset = 4, .text = u8"12.7", .sequence = 1 };
    edit.base = std::make_shared<const std::u8string>(state.text);

    SECTION("the last digit was part of the replacement")
    {
        // 선택이 없고 끝의 7이 같아도 .7을 한꺼번에 썼다.
        edit.replacement = luil::text::text_change { 2, 2, 2 };
        luil::apply_text_edit(state, edit, filter);
        REQUIRE(state.text == u8"12.7");
        CHECK(luil::check_number_input(state.text, seconds_range()).problem == number_input_problem::too_precise);
    }
    SECTION("a rejected single character does not erase the digit it replaced")
    {
        edit.offset = 3;
        edit.replacement = luil::text::text_change { 2, 1, 1 };
        luil::apply_text_edit(state, edit, filter);
        CHECK(state.text == u8"1207");
        CHECK(state.caret == 4u);
        CHECK(state.anchor == 4u);
        CHECK(state.applied_sequence == 1u);
        CHECK(state.undo.empty());
    }
    SECTION("a pending full-width digit shifts both ends of the next selection")
    {
        edit.text = u8"1２07";
        edit.replacement = luil::text::text_change { 1, 1, 3 };
        luil::apply_text_edit(state, edit, filter);
        REQUIRE(state.text == u8"1207");
        REQUIRE(state.caret == 2u);

        // 앱의 답이 오기 전이라 입력기가 보낸 구간과 선택은 여전히 전각 숫자를 포함한 글의 자리다.
        edit.base = std::make_shared<const std::u8string>(edit.text);
        edit.text = u8"1２.7";
        edit.anchor = 6;
        edit.sequence = 2;
        edit.replacement = luil::text::text_change { 4, 2, 2 };
        luil::apply_text_edit(state, edit, filter);
        REQUIRE(state.text == u8"12.7");
        CHECK(state.caret == 2u);
        CHECK(state.anchor == 4u);
        CHECK(state.applied_sequence == 2u);
    }
}

TEST_CASE("Invalid IME replacement ranges fall back to the selection or text difference", "[number][input][ime]")
{
    using luil::text::text_change;
    const auto filter { luil::number_input_filter(seconds_range()) };
    luil::text_edit_request edit { .command = luil::text::text_edit_command::replace_all, .offset = 4, .text = u8"12.7" };
    constexpr std::size_t largest { std::numeric_limits<std::size_t>::max() };

    // 새 길이가 다르거나 구간 밖의 글이 달라졌거나 끝을 더하면 넘치는 범위다. 전체 선택을 따른다.
    for (const auto change : { text_change { 2, 1, 2 }, text_change { 0, 1, 1 }, text_change { 2, largest, 1 }, text_change { largest, 2, 2 } })
    {
        CAPTURE(change.offset, change.removed, change.inserted);
        luil::text::text_edit_state state {};
        luil::text::text_edit_set_text(state, u8"1207", true);
        luil::text::text_edit_select_all(state);
        edit.replacement = change;
        luil::apply_text_edit(state, edit, filter);
        CHECK(state.text == u8"12.7");
    }

    // 앞뒤 바이트가 일치해도 구간의 시작이나 끝이 전각 숫자 안에 있다. 실제로 달라진 점 하나만 거른다.
    edit.text = u8"１.２";
    for (const auto change : { text_change { 2, 1, 2 }, text_change { 3, 1, 2 } })
    {
        CAPTURE(change.offset);
        luil::text::text_edit_state state {};
        luil::text::text_edit_set_text(state, u8"１２", true);
        edit.replacement = change;
        luil::apply_text_edit(state, edit, filter);
        CHECK(state.text == u8"１２");
        CHECK(state.caret == 3u);
        CHECK(state.anchor == 3u);
    }
}

TEST_CASE("A full replacement filters only the piece that is new to the draft", "[number][input]")
{
    // IME와 소프트 키보드는 친 글자 하나도 글 전체로 보낸다.
    const auto filter { luil::number_input_filter(seconds_range()) };
    luil::text::text_edit_state state {};
    const auto replace = [&state, &filter](std::u8string text, const std::size_t caret) {
        luil::apply_text_edit(state, luil::text_edit_request { .target = number_target, .command = luil::text::text_edit_command::replace_all, .offset = caret, .text = std::move(text) }, filter);
    };

    replace(u8"1", 1);
    replace(u8"15", 2);
    REQUIRE(state.text == u8"15");
    replace(u8"15.", 3);
    REQUIRE(state.text == u8"15");
    REQUIRE(state.caret == 2u);
    REQUIRE(state.anchor == 2u);
    // 가운데에 친 글자를 버리면 caret은 친 자리에 남는다.
    replace(u8"1원5", 4);
    REQUIRE(state.text == u8"15");
    REQUIRE(state.caret == 1u);
    REQUIRE(state.anchor == 1u);
    // 친 전각 숫자는 ASCII로 옮기고 뒤의 caret은 줄어든 길이만큼 당긴다.
    replace(u8"1３5", 5);
    REQUIRE(state.text == u8"135");
    REQUIRE(state.caret == 3u);

    // 여러 글자가 한 번에 들어온 확정은 그대로 둔다. 그 뒤 caret을 옮기거나 더 쳐도 담긴 글은 다시 거르지 않는다.
    luil::text::text_edit_set_text(state, u8"", true);
    replace(u8"3,5", 3);
    REQUIRE(state.text == u8"3,5");
    replace(u8"3,5", 1);
    REQUIRE(state.text == u8"3,5");
    REQUIRE(state.caret == 1u);
    replace(u8"3,51", 4);
    REQUIRE(state.text == u8"3,51");
    replace(u8"3,51원", 7);
    REQUIRE(state.text == u8"3,51");
    REQUIRE(state.caret == 4u);
    // 지우기는 거를 것이 없다.
    replace(u8"3,1", 2);
    REQUIRE(state.text == u8"3,1");
}

TEST_CASE("Characters typed before the app answers follow the ones the number filter dropped", "[number][input][ime]")
{
    // 입력기는 앱의 답을 받기 전까지 거르기 전의 글을 바탕으로 이어 친다.
    const auto filter { luil::number_input_filter(seconds_range()) };
    luil::text::text_edit_state state {};
    std::u8string held {};
    std::uint64_t sequence { 0 };
    const auto start = [&state, &held](const std::u8string_view text) {
        luil::text::text_edit_set_text(state, text, true);
        held = text;
    };
    const auto send = [&](const std::u8string_view text, const std::size_t caret, const std::optional<std::size_t> anchor = {}) {
        luil::text_edit_request edit { .target = number_target, .command = luil::text::text_edit_command::replace_all, .offset = caret, .text = std::u8string { text } };
        edit.anchor = anchor;
        edit.sequence = ++sequence;
        edit.base = std::make_shared<const std::u8string>(std::exchange(held, std::u8string { text }));
        luil::apply_text_edit(state, edit, filter);
        REQUIRE(state.applied_sequence == sequence);
    };
    const auto require_draft = [&state](const std::u8string_view text, const std::size_t caret) {
        REQUIRE(state.text == text);
        REQUIRE(state.caret == caret);
        REQUIRE(state.anchor == caret);
    };

    SECTION("after one dropped character")
    {
        start(u8"1");
        send(u8"1.", 2);
        require_draft(u8"1", 1);
        send(u8"1.5", 3);
        require_draft(u8"15", 2);

        start(u8"12");
        send(u8"12a", 3);
        require_draft(u8"12", 2);
        send(u8"12a3", 4);
        require_draft(u8"123", 3);
    }

    SECTION("after several dropped characters")
    {
        start(u8"1");
        send(u8"1.", 2);
        send(u8"1.a", 3);
        require_draft(u8"1", 1);
        send(u8"1.a5", 4);
        require_draft(u8"15", 2);
        send(u8"1.a5원", 7);
        send(u8"1.a5원6", 8);
        require_draft(u8"156", 3);
    }

    SECTION("in the middle of the text")
    {
        start(u8"19");
        send(u8"1.9", 2);
        require_draft(u8"19", 1);
        send(u8"1.59", 3);
        require_draft(u8"159", 2);
        // 버린 글자의 앞과 뒤를 가린다.
        send(u8"12.59", 2);
        require_draft(u8"1259", 2);
        // 고른 구간의 두 끝점도 초안의 자리로 옮긴다.
        send(u8"12.59", 5, 2);
        REQUIRE(state.text == u8"1259");
        REQUIRE(state.anchor == 2u);
        REQUIRE(state.caret == 4u);
        send(u8"127", 3);
        require_draft(u8"127", 3);
    }

    SECTION("full-width digits become ASCII one after another")
    {
        start(u8"1");
        send(u8"1２", 4);
        require_draft(u8"12", 2);
        send(u8"1２３", 7);
        require_draft(u8"123", 3);
        // 지우기도 초안의 그 글자를 지운다.
        send(u8"1２", 4);
        require_draft(u8"12", 2);
        send(u8"1", 1);
        require_draft(u8"1", 1);
    }

    SECTION("deleting a dropped character leaves the draft")
    {
        start(u8"1");
        send(u8"1.", 2);
        send(u8"1.a", 3);
        send(u8"1.", 2);
        require_draft(u8"1", 1);
        send(u8"1.2", 3);
        require_draft(u8"12", 2);
        send(u8"1.", 2);
        require_draft(u8"1", 1);
    }

    SECTION("a committed piece keeps its characters")
    {
        start(u8"1");
        send(u8"1.", 2);
        send(u8"1.3,5", 5);
        require_draft(u8"13,5", 4);
        send(u8"1.3,5a", 6);
        send(u8"1.3,5a7", 7);
        require_draft(u8"13,57", 5);
    }

    SECTION("the next digit replaces the selection that a rejected character left intact")
    {
        start(u8"1207");
        send(u8"1207", 2, 3);
        send(u8"12.7", 3);
        REQUIRE(state.text == u8"1207");
        REQUIRE(state.caret == 2u);
        REQUIRE(state.anchor == 3u);
        send(u8"12.a7", 4);
        REQUIRE(state.text == u8"1207");
        send(u8"12.a77", 5);
        require_draft(u8"1277", 3);
        send(u8"12.a757", 6);
        require_draft(u8"12757", 4);
    }

    SECTION("a selection made before a dropped character is acknowledged")
    {
        start(u8"127");
        send(u8"12a7", 3);
        require_draft(u8"127", 2);
        // 입력기의 선택은 4바이트, 초안의 선택은 3바이트다.
        send(u8"12a7", 4, 0);
        REQUIRE(state.caret == 3u);
        REQUIRE(state.anchor == 0u);
        send(u8"12.7", 4);
        require_draft(u8"12.7", 4);
    }

    SECTION("the app's answer becomes the next base")
    {
        start(u8"12");
        send(u8"12a", 3);
        held = state.text;
        send(u8"123", 3);
        require_draft(u8"123", 3);
    }

    SECTION("a draft the app changed keeps its text")
    {
        start(u8"12");
        send(u8"12a", 3);
        luil::text::text_edit_set_text(state, u8"7", true);
        send(u8"12a3", 4);
        require_draft(u8"7", 1);
        // 거절한 뒤에는 그 글 위에 이어 친 것도 앱의 글에 넣지 않는다.
        luil::text::text_edit_set_text(state, u8"12", true);
        send(u8"12a34", 5);
        require_draft(u8"12", 2);
    }

    SECTION("a base the app never saw is not taken for a trimmed one")
    {
        start(u8"12");
        held = u8"12a";
        send(u8"12a3", 4);
        require_draft(u8"12", 2);
        start(u8"");
        held = u8"a";
        send(u8"a3", 2);
        require_draft(u8"", 0);
    }
}

TEST_CASE("A filter that rewrites whole pieces refilters the piece an unanswered edit cuts into", "[number][input][ime]")
{
    const auto upper = [](const std::u8string_view text, const std::size_t caret, const std::size_t anchor) {
        luil::filtered_text kept {};
        for (std::size_t at { 0 }; at < text.size(); ++at)
        {
            if (text[at] != u8'-')
                kept.text.push_back(text[at] >= u8'a' && text[at] <= u8'z' ? static_cast<char8_t>(text[at] - u8'a' + u8'A') : text[at]);
            if (at < caret)
                kept.caret = kept.text.size();
            if (at < anchor)
                kept.anchor = kept.text.size();
        }
        return kept;
    };
    const luil::text_selection_filter filter { .transform = upper, .inserted_only = true };
    luil::text::text_edit_state state {};
    std::u8string held {};
    const auto send = [&](const std::u8string_view text, const std::size_t caret) {
        luil::text_edit_request edit { .command = luil::text::text_edit_command::replace_all, .offset = caret, .text = std::u8string { text } };
        edit.base = std::make_shared<const std::u8string>(std::exchange(held, std::u8string { text }));
        luil::apply_text_edit(state, edit, filter);
    };

    send(u8"a-bc", 4);
    REQUIRE(state.text == u8"ABC");
    send(u8"a-xbc", 3);
    REQUIRE(state.text == u8"AXBC");
    REQUIRE(state.caret == 2u);
    send(u8"a-xb", 4);
    REQUIRE(state.text == u8"AXB");
    REQUIRE(state.caret == 3u);
}

TEST_CASE("A replacement stands on text whose typed character the filter dropped", "[number][input][ime]")
{
    // 입력기는 먹지 않은 글자를 앱의 답보다 먼저 자기 글에 넣는다. 그 글자는 `insert`로 앱에 가고 필터가 버린다.
    const luil::text_insert_filter filter { luil::number_input_filter({ .minimum = 0.0, .maximum = 3600.0 }) };
    luil::text::text_edit_state state {};
    const auto type = [&](const std::u8string_view text) { luil::apply_text_edit(state, { .text = std::u8string { text } }, filter); };
    const auto send = [&](const std::u8string_view base, const std::u8string_view text) {
        luil::text_edit_request edit { .command = luil::text::text_edit_command::replace_all, .offset = text.size(), .text = std::u8string { text } };
        edit.base = std::make_shared<const std::u8string>(base);
        luil::apply_text_edit(state, edit, filter);
    };
    type(u8"1");
    type(u8".");
    REQUIRE(state.text == u8"1");

    SECTION("The next text lands without the dropped character")
    {
        send(u8"1.", u8"1.5");
        CHECK(state.text == u8"15");
        CHECK(state.caret == 2u);
        send(u8"1.5", u8"1.56");
        CHECK(state.text == u8"156");
    }

    SECTION("Text the app changed is still kept")
    {
        luil::text::text_edit_set_text(state, u8"7", true);
        send(u8"1.", u8"1.5");
        CHECK(state.text == u8"7");
        luil::text::text_edit_set_text(state, {}, true);
        send(u8"1.", u8"1.5");
        CHECK(state.text.empty());
        luil::text::text_edit_set_text(state, u8"12", true);
        send(u8"1", u8"15");
        CHECK(state.text == u8"12");
        // 바탕에만 있는 글자를 필터가 버리지 않으면 앱이 지운 것이다.
        send(u8"123", u8"1234");
        CHECK(state.text == u8"12");
    }
}

TEST_CASE("Full replacements map both UTF-8 selection ends through a selection filter", "[number][input]")
{
    luil::text::text_edit_state state {};
    const luil::text_selection_filter filter { digit_by_digit() };
    luil::text_edit_request edit { .command = luil::text::text_edit_command::replace_all, .offset = 3, .text = u8"１234" };
    luil::apply_text_edit(state, edit, filter);
    REQUIRE(state.caret == 1u);
    REQUIRE(state.anchor == 1u);
    luil::apply_text_edit(state, { .text = u8"９" }, filter);
    REQUIRE(state.text == u8"19234");

    edit.text = u8"가１초２3";
    edit.offset = 9;
    edit.anchor = 12;
    luil::apply_text_edit(state, edit, filter);
    REQUIRE(state.text == u8"123");
    REQUIRE(state.caret == 1u);
    REQUIRE(state.anchor == 2u);
}

TEST_CASE("A composed selection filter maps both selection ends through the typed overload", "[number][input]")
{
    // 숫자 거르기 뒤에 네 글자로 자르는 필터를 앱이 합친다.
    const auto digits { digit_by_digit() };
    const auto cap = [digits](const std::u8string_view text, const std::size_t caret, const std::size_t anchor) {
        auto kept { digits.transform(text, caret, anchor) };
        kept.text.resize(std::min<std::size_t>(kept.text.size(), 4u));
        kept.caret = std::min(kept.caret, kept.text.size());
        kept.anchor = std::min(kept.anchor, kept.text.size());
        return kept;
    };
    const luil::text_selection_filter capped { cap };
    luil::text_edit_request edit { .command = luil::text::text_edit_command::replace_all, .offset = 9, .text = u8"가１초２3456" };
    edit.anchor = 12;
    luil::text::text_edit_state state {};
    luil::apply_text_edit(state, edit, capped);
    REQUIRE(state.text == u8"1234");
    REQUIRE(state.caret == 1u);
    REQUIRE(state.anchor == 2u);
    // 단순 삽입은 같은 규칙으로 글만 받는다.
    luil::apply_text_edit(state, { .text = u8"９" }, capped);
    REQUIRE(state.text == u8"1934");

    // 같은 필터를 글만 거르는 람다로 감싸면 끝점은 원문 offset 그대로라 글 끝으로 접힌다.
    luil::text::text_edit_state wrapped {};
    luil::apply_text_edit(wrapped, edit, [&capped](const std::u8string_view text) { return capped(text); });
    REQUIRE(wrapped.text == u8"1234");
    REQUIRE(wrapped.caret == 4u);
    REQUIRE(wrapped.anchor == 4u);

    // 빈 필터는 거르지 않는다. 셋째 인자를 `{}`로 적은 호출도 그대로 풀린다.
    luil::text::text_edit_state plain {};
    luil::apply_text_edit(plain, { .text = u8"가" }, luil::text_selection_filter {});
    luil::apply_text_edit(plain, { .text = u8"나" }, {});
    REQUIRE(plain.text == u8"가나");
}

TEST_CASE("Number field accepts both signed unit boundaries", "[number][input]")
{
    for (const auto& sign : { std::u8string {}, std::u8string { u8"-" } })
    {
        const bool negative { !sign.empty() };
        const auto step { negative ? value_step::decrease : value_step::increase };
        for (const int decimals : { 0, 9 })
        {
            const luil::number_input_range range { .step = decimals ? 0.000000001 : 1.0, .decimals = decimals };
            const auto inside { sign + (decimals ? u8"999999.999999999" : u8"999999999999999") };
            const auto boundary { sign + (decimals ? u8"1000000.000000000" : u8"1000000000000000") };
            const auto outside { sign + (decimals ? u8"1000000.000000001" : u8"1000000000000001") };
            REQUIRE(stepped(inside, range, step) == boundary);
            REQUIRE(luil::check_number_input(boundary, range).valid());
            REQUIRE(luil::check_number_input(sign + std::u8string(128u, u8'0') + boundary.substr(sign.size()), range).valid());
            REQUIRE_FALSE(luil::check_number_input(outside, range).valid());
        }
    }
}

TEST_CASE("A number field steps with up and down arrows and keeps left and right for the caret", "[number][input]")
{
    focused_number field { make_number_input(u8"10", number_config(false)) };
    REQUIRE(field.controller.snapshot().focused_input == luil::ui_element_id { kind_number, u8"seconds" });

    // ↑가 늘린다 — 막대·목록과 반대 방향이다.
    REQUIRE(stepped_text(field.press(luil::key_code::arrow_up)) == u8"15");
    REQUIRE(stepped_text(field.press(luil::key_code::arrow_down)) == u8"5");
    REQUIRE(stepped_text(field.press(luil::key_code::page_up)) == u8"60");
    REQUIRE(stepped_text(field.press(luil::key_code::page_down)) == u8"0");
    // ←→·Home/End는 caret 편집이다.
    REQUIRE(is_edit(field.press(luil::key_code::arrow_left)));
    REQUIRE(is_edit(field.press(luil::key_code::arrow_right)));
    REQUIRE(is_edit(field.press(luil::key_code::home)));
    REQUIRE(is_edit(field.press(luil::key_code::end)));
    // 수정자와 함께인 화살표는 앱 단축키다.
    static_cast<void>(field.press(luil::key_code::arrow_up, true));
    REQUIRE(field.policy.keys == 1);
}

TEST_CASE("A number field swallows steps at its end and while composing", "[number][input]")
{
    focused_number at_end { make_number_input(u8"3600", number_config(false)) };
    // 끝에 닿은 걸음은 삼킨다 — 바깥 스크롤로 새지 않는다.
    REQUIRE(at_end.press(luil::key_code::arrow_up).empty());
    REQUIRE(at_end.press(luil::key_code::page_up).empty());
    REQUIRE(at_end.policy.keys == 0);

    luil::text_input_view composing {};
    composing.text = u8"10";
    composing.composing = true;
    composing.composition_text = u8"10５";
    const luil::text_input_element input { { kind_number, u8"seconds" }, std::move(composing), number_config(false) };
    REQUIRE(input.key_step() != nullptr);
    REQUIRE(input.key_step()->up_increases);
    REQUIRE(input.key_step()->on_step(value_step::increase)->empty());
}

TEST_CASE("A plain text field keeps up and down away from number steps", "[number][input]")
{
    // 증감 메시지가 없으면 숫자 범위만으로는 걸음을 받지 않는다.
    luil::text_input_config config {};
    config.number = luil::text_input_number { .range = seconds_range() };
    const auto input { make_number_input(u8"10", std::move(config)) };
    REQUIRE(input->key_step() == nullptr);
    REQUIRE(input->children().empty());
}

TEST_CASE("Disabled inputs keep their clear and spin actions inactive", "[number][input]")
{
    auto config { number_config(true) };
    config.clear = [](const luil::ui_action_context&) { return std::vector<luil::input_action> { luil::app_message { edit_intent {} } }; };
    const auto input { make_number_input(u8"10", std::move(config)) };
    const auto& children { input->children() };
    REQUIRE(children.size() == 3u);
    children[2]->set_enabled(false);
    input->set_enabled(false);
    input->arrange({ { 0.0f, 0.0f, 160.0f, 28.0f }, 1.0f });
    REQUIRE(input->key_step()->on_step(value_step::increase)->empty());
    for (const auto& child : children)
    {
        REQUIRE_FALSE(child->enabled());
        const auto* const click { child->action(luil::ui_trigger::left_click) };
        REQUIRE(click != nullptr);
        REQUIRE((*click)(luil::ui_action_context { child->id() }).empty());
    }
    input->set_enabled(true);
    input->arrange({ { 0.0f, 0.0f, 160.0f, 28.0f }, 1.0f });
    REQUIRE(children[0]->enabled());
    REQUIRE(children[1]->enabled());
    REQUIRE_FALSE(children[2]->enabled());
    REQUIRE(stepped_text(*input->key_step()->on_step(value_step::increase)) == u8"15");
}

TEST_CASE("Spin buttons step the number and stay out of the tab order", "[number][input]")
{
    const auto input { make_number_input(u8"10", number_config(true)) };
    REQUIRE(input->children().size() == 2u);
    const luil::ui_element& increase { *input->children()[0] };
    const luil::ui_element& decrease { *input->children()[1] };
    REQUIRE(increase.id() == luil::ui_element_id { luil::ui_element_kind::text_input_increase, u8"seconds" });
    REQUIRE(decrease.id() == luil::ui_element_id { luil::ui_element_kind::text_input_decrease, u8"seconds" });
    REQUIRE(increase.tab_stop() == false);
    REQUIRE(increase.tooltip() == u8"늘리기");
    // 위 단추가 위 반, 아래 단추가 아래 반이고 둘 다 오른쪽 안쪽이다.
    REQUIRE(increase.bounds().y < decrease.bounds().y);
    REQUIRE(increase.bounds().x + increase.bounds().width <= 160.0f);
    REQUIRE(input->hit_test(increase.bounds().x + 2.0f, increase.bounds().y + 2.0f) == &increase);

    const luil::ui_action* const up { increase.action(luil::ui_trigger::left_click) };
    const luil::ui_action* const down { decrease.action(luil::ui_trigger::left_click) };
    REQUIRE(stepped_text((*up)(luil::ui_action_context { increase.id() })) == u8"15");
    REQUIRE(stepped_text((*down)(luil::ui_action_context { decrease.id() })) == u8"5");
    // 글이 차지하는 폭에서 스핀 기둥을 뺀다.
    REQUIRE(luil::text_input_element::trailing_width_for(input->config(), desktop_metrics()) == luil::text_input_spin_width + luil::text_input_icon_gap);
}

TEST_CASE("An error line sits under the box and the field reads as invalid", "[number][input][accessibility]")
{
    REQUIRE(luil::text_input_element::error_height_for(luil::text_input_config {}) == 0.0f);
    luil::text_input_config config { number_config(true) };
    config.error = u8"0에서 3600 사이로 적어 주세요";
    REQUIRE(luil::text_input_element::error_height_for(config) == luil::text_input_error_height);
    auto input { make_number_input(u8"9000", std::move(config)) };
    input->set_access_name(u8"제한 시간(초)");
    input->arrange({ { 0.0f, 0.0f, 160.0f, 28.0f + luil::text_input_error_height }, 1.0f });

    // 스핀 단추는 상자 안이다 — 오류 줄까지 내려가지 않는다.
    REQUIRE(input->children()[1]->bounds().y + input->children()[1]->bounds().height <= 28.0f);
    // 키보드 초점 테도 상자만 두른다.
    const std::optional<luil::rect_f> ring { input->focus_ring_bounds() };
    REQUIRE(ring.has_value());
    REQUIRE(ring->height == 28.0f);
    REQUIRE(ring->width == 160.0f);
    // IME 후보 창이 붙는 글 구간도 상자 높이다.
    const auto span { input->text_span_bounds({ u8"9000", 4u, 0u, 4u }, [](const std::u8string_view text, float) { return static_cast<float>(text.size()) * 7.0f; }) };
    REQUIRE(span.has_value());
    REQUIRE(span->height == 28.0f);

    const luil::access_info info { input->accessibility() };
    REQUIRE(info.role == luil::access_role::edit);
    REQUIRE(info.name == u8"제한 시간(초)");
    REQUIRE(info.value == u8"9000");
    REQUIRE(info.invalid);
    REQUIRE(info.error == u8"0에서 3600 사이로 적어 주세요");
    REQUIRE(input->invalid());
}

TEST_CASE("A field without an access name falls back to its placeholder", "[number][input][accessibility]")
{
    luil::text_input_config config {};
    config.placeholder = u8"초";
    config.invalid = true;
    const luil::text_input_element input { { kind_number, u8"seconds" }, luil::text_input_view {}, std::move(config) };
    const luil::access_info info { input.accessibility() };
    REQUIRE(info.name == u8"초");
    // 오류 글 없이 상태만 알릴 수도 있다.
    REQUIRE(info.invalid);
    REQUIRE(info.error.empty());
    REQUIRE(luil::text_input_element::error_height_for(input.config()) == 0.0f);
}

TEST_CASE("A number field asks for a number keyboard unless the app chose one", "[number][input]")
{
    const auto integers { make_number_input(u8"1", number_config(false)) };
    REQUIRE(integers->text_input()->options.kind == luil::text_input_kind::number);

    luil::text_input_config decimals { number_config(false) };
    decimals.number->range.decimals = 1;
    REQUIRE(make_number_input(u8"1", std::move(decimals))->text_input()->options.kind == luil::text_input_kind::decimal);

    luil::text_input_config phone { number_config(false) };
    phone.input.kind = luil::text_input_kind::phone;
    REQUIRE(make_number_input(u8"1", std::move(phone))->text_input()->options.kind == luil::text_input_kind::phone);
}

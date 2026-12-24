#include "macos/macos_input.h"

#include "luil/ui/ui_element.h"
#include "luil/ui/ui_interaction.h"
#include "luil/ui/ui_tree.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// macOS 키 변환이다 (src/macos/macos_input.h). AppKit을 모르는 순수 층이라 core test에서 돈다.
namespace {
    // Carbon `kVK_*` 값이다. 변환 표와 같은 값을 손으로 적어 둔다 — 표가 어긋나면 이 test가 잡는다.
    constexpr std::uint16_t vk_a { 0x00 };
    constexpr std::uint16_t vk_c { 0x08 };
    constexpr std::uint16_t vk_z { 0x06 };
    constexpr std::uint16_t vk_5 { 0x17 };
    constexpr std::uint16_t vk_return { 0x24 };
    constexpr std::uint16_t vk_tab { 0x30 };
    constexpr std::uint16_t vk_space { 0x31 };
    constexpr std::uint16_t vk_delete { 0x33 };
    constexpr std::uint16_t vk_escape { 0x35 };
    constexpr std::uint16_t vk_keypad_5 { 0x57 };
    constexpr std::uint16_t vk_f5 { 0x60 };
    constexpr std::uint16_t vk_forward_delete { 0x75 };
    constexpr std::uint16_t vk_left { 0x7B };
    constexpr std::uint16_t vk_right { 0x7C };
    constexpr std::uint16_t vk_down { 0x7D };
    constexpr std::uint16_t vk_up { 0x7E };

    [[nodiscard]] luil::macos::key_input key(const std::uint16_t code, const char32_t base = 0)
    {
        luil::macos::key_input input {};
        input.key_code = code;
        input.base_character = base;
        return input;
    }
}

TEST_CASE("macOS keys that make no character are always keys", "[macos][input]")
{
    CHECK(luil::macos::named_key(key(vk_return)) == luil::key_code::enter);
    CHECK(luil::macos::named_key(key(vk_tab)) == luil::key_code::tab);
    CHECK(luil::macos::named_key(key(vk_escape)) == luil::key_code::escape);
    CHECK(luil::macos::named_key(key(vk_delete)) == luil::key_code::backspace);
    CHECK(luil::macos::named_key(key(vk_forward_delete)) == luil::key_code::delete_forward);
    CHECK(luil::macos::named_key(key(vk_f5)) == luil::key_code::f5);

    const std::optional<luil::key_pressed_event> enter { luil::macos::key_event_for(key(vk_return), false) };
    REQUIRE(enter.has_value());
    CHECK(enter->key == luil::key_code::enter);
    CHECK(enter->shortcut_modifier_down() == false);
}

TEST_CASE("macOS character keys are keys only with Command or Control", "[macos][input]")
{
    CHECK(luil::macos::key_event_for(key(vk_a, U'a'), false).has_value() == false);
    // 키 잡기 칸은 수정자 없는 글자 키도 받는다.
    CHECK(luil::macos::key_event_for(key(vk_a, U'a'), true).has_value());
    // Space는 실행 키라 늘 키다.
    CHECK(luil::macos::key_event_for(key(vk_space, U' '), false).has_value());

    luil::macos::key_input copy { key(vk_c, U'c') };
    copy.command = true;
    const std::optional<luil::key_pressed_event> event { luil::macos::key_event_for(copy, false) };
    REQUIRE(event.has_value());
    CHECK(event->key == luil::key_code::key_c);
    // Command가 주 단축키다. 물리 Control은 눌리지 않았다.
    CHECK(event->primary_shortcut_down());
    CHECK(event->control == false);
    CHECK(event->meta);
}

TEST_CASE("macOS shortcut names follow the layout's letter, not the key position", "[macos][input]")
{
    // 배열이 그 자리에서 다른 영문자를 내면(드보락 등) 단축키 이름은 그 글자다.
    luil::macos::key_input dvorak { key(vk_z, U'v') };
    dvorak.command = true;
    CHECK(luil::macos::key_event_for(dvorak, false)->key == luil::key_code::key_v);
    // 한글 배열처럼 영문자가 아닌 글자를 내면 자리로 고른다 (Command+ㅋ은 Command+Z다).
    luil::macos::key_input hangul { key(vk_z, U'ㅋ') };
    hangul.command = true;
    CHECK(luil::macos::key_event_for(hangul, false)->key == luil::key_code::key_z);
    // 키패드 숫자는 글자 5가 아니라 키패드 키다.
    CHECK(luil::macos::named_key(key(vk_keypad_5, U'5')) == luil::key_code::numpad_5);
    CHECK(luil::macos::named_key(key(vk_5, U'5')) == luil::key_code::key_5);
}

TEST_CASE("macOS Command arrows move to line and document ends", "[macos][input]")
{
    luil::macos::key_input left { key(vk_left) };
    left.command = true;
    const auto line_start { luil::macos::key_event_for(left, false) };
    REQUIRE(line_start.has_value());
    CHECK(line_start->key == luil::key_code::home);
    CHECK(line_start->primary_shortcut_down() == false);
    CHECK(line_start->shortcut_modifier_down() == false);

    luil::macos::key_input right { key(vk_right) };
    right.command = true;
    CHECK(luil::macos::key_event_for(right, false)->key == luil::key_code::end);

    luil::macos::key_input up { key(vk_up) };
    up.command = true;
    const auto document_start { luil::macos::key_event_for(up, false) };
    REQUIRE(document_start.has_value());
    CHECK(document_start->key == luil::key_code::home);
    CHECK(document_start->primary_shortcut_down());

    luil::macos::key_input down { key(vk_down) };
    down.command = true;
    CHECK(luil::macos::key_event_for(down, false)->key == luil::key_code::end);
}

TEST_CASE("macOS Control+Shift arrows stay arrows for moving rows and tabs", "[macos][input][reorder]")
{
    // 순서 바꾸기는 Control+Shift+화살표다. Command+화살표는 처음·끝으로 옮겨 가므로 그 조합일 수 없다.
    luil::macos::key_input down { key(vk_down) };
    down.control = true;
    down.shift = true;
    const auto event { luil::macos::key_event_for(down, false) };
    REQUIRE(event.has_value());
    CHECK(event->key == luil::key_code::arrow_down);
    CHECK(event->control);
    CHECK(event->shift);
    CHECK(event->primary_shortcut_down() == false);
    CHECK(event->non_primary_meta_down() == false);
}

TEST_CASE("macOS Option is word navigation and Option+Backspace deletes a word", "[macos][input]")
{
    luil::macos::key_input left { key(vk_left) };
    left.option = true;
    const auto word { luil::macos::key_event_for(left, false) };
    REQUIRE(word.has_value());
    CHECK(word->key == luil::key_code::arrow_left);
    CHECK(word->word_navigation_down());
    CHECK(word->primary_shortcut_down() == false);

    CHECK(luil::macos::backspace_key(vk_delete));
    CHECK(luil::macos::backspace_character(key(vk_delete)) == U'\b');
    luil::macos::key_input word_delete { key(vk_delete) };
    word_delete.option = true;
    CHECK(luil::macos::backspace_character(word_delete) == char32_t { 0x7F });
}

TEST_CASE("macOS keys split into text and command keys without an input method", "[macos][input]")
{
    CHECK(luil::macos::text_key(key(vk_a, U'a')));
    CHECK(luil::macos::text_key(key(vk_a, U'ㅁ')));
    CHECK(luil::macos::text_key(key(vk_keypad_5, U'5')));
    // Space는 글자이면서 키다. 글자 경로가 둘 다 보낸다.
    CHECK(luil::macos::text_key(key(vk_space, U' ')));
    // 이름이 없는 ISO 자판의 덧키(`kVK_ISO_Section`)도 글자를 낸다.
    CHECK(luil::macos::text_key(key(0x0A, U'§')));
    for (const std::uint16_t code : { vk_return, vk_tab, vk_escape, vk_delete, vk_forward_delete, vk_f5, vk_left, vk_right, vk_up, vk_down })
        CHECK(luil::macos::text_key(key(code)) == false);
}

TEST_CASE("macOS secret fields take printable ASCII as typed and translate the rest", "[macos][input]")
{
    CHECK(luil::macos::printable_ascii(u8"a"));
    CHECK(luil::macos::printable_ascii(u8" ~"));
    // 죽은 키의 첫 누름은 빈 글로 온다. 한글 배열은 자모를 낸다.
    CHECK(luil::macos::printable_ascii(u8"") == false);
    CHECK(luil::macos::printable_ascii(u8"ㅁ") == false);
    CHECK(luil::macos::printable_ascii(u8"aé") == false);
    CHECK(luil::macos::printable_ascii(u8"\x7F") == false);
    CHECK(luil::macos::printable_ascii(u8"\x10") == false);
}

TEST_CASE("AppKit function key characters are not text", "[macos][input]")
{
    CHECK(luil::macos::function_key_character(char32_t { 0xF708 }));
    CHECK(luil::macos::function_key_character(U'a') == false);
    CHECK(luil::macos::function_key_character(U'한') == false);
}

TEST_CASE("macOS hotkeys map key names back to Carbon virtual keys", "[macos][input][hotkey]")
{
    CHECK(luil::macos::carbon_key_of(luil::key_code::key_a) == vk_a);
    CHECK(luil::macos::carbon_key_of(luil::key_code::key_z) == vk_z);
    CHECK(luil::macos::carbon_key_of(luil::key_code::key_5) == vk_5);
    CHECK(luil::macos::carbon_key_of(luil::key_code::numpad_5) == vk_keypad_5);
    CHECK(luil::macos::carbon_key_of(luil::key_code::f5) == vk_f5);
    CHECK(luil::macos::carbon_key_of(luil::key_code::escape) == vk_escape);
    CHECK(luil::macos::carbon_key_of(luil::key_code::backspace) == vk_delete);
    CHECK(luil::macos::carbon_key_of(luil::key_code::delete_forward) == vk_forward_delete);
    CHECK(luil::macos::carbon_key_of(luil::key_code::arrow_up) == vk_up);
    // Enter는 키패드 Enter가 아니라 본 자판의 Return이다.
    CHECK(luil::macos::carbon_key_of(luil::key_code::enter) == vk_return);
    // 플랫폼 대역의 Win32 F13(0x7C)·F20(0x83)은 Carbon 자리가 있고 F21(0x84)은 없다.
    CHECK(luil::macos::carbon_key_of(luil::platform_key_code(0x7C)) == std::uint16_t { 0x69 });
    CHECK(luil::macos::carbon_key_of(luil::platform_key_code(0x83)) == std::uint16_t { 0x5A });
    CHECK(luil::macos::carbon_key_of(luil::platform_key_code(0x84)).has_value() == false);
    // 키가 아니거나 글자에서 짓는 키, 휴대폰 키는 걸 수 없다.
    CHECK(luil::macos::carbon_key_of(luil::key_code::none).has_value() == false);
    CHECK(luil::macos::carbon_key_of(luil::key_code::zoom_in).has_value() == false);
    CHECK(luil::macos::carbon_key_of(luil::key_code::volume_up).has_value() == false);
    CHECK(luil::macos::carbon_key_of(luil::key_code::alt_tap).has_value() == false);
}

TEST_CASE("macOS hotkey key names round trip through the key table", "[macos][input][hotkey]")
{
    // 이름 표가 내는 모든 키가 같은 자리로 돌아온다. 키패드 Enter만 Return으로 모인다.
    for (std::uint16_t code = 0; code < 0x80; ++code)
    {
        const luil::key_code name { luil::macos::named_key(key(code)) };
        if (name == luil::key_code::none)
            continue;
        const std::optional<std::uint16_t> back { luil::macos::carbon_key_of(name) };
        REQUIRE(back.has_value());
        CHECK(luil::macos::named_key(key(*back)) == name);
        if (code != 0x4C)
            CHECK(*back == code);
    }
}

TEST_CASE("macOS hotkeys map Ctrl to Command and Alt to Option", "[macos][input][hotkey]")
{
    constexpr std::uint32_t command { 0x100 };
    constexpr std::uint32_t shift { 0x200 };
    constexpr std::uint32_t option { 0x800 };
    CHECK(luil::macos::carbon_hotkey_modifiers_of(luil::key_chord { .key = luil::key_code::key_k }) == 0);
    CHECK(luil::macos::carbon_hotkey_modifiers_of(luil::key_chord { .key = luil::key_code::key_k, .control = true }) == command);
    CHECK(luil::macos::carbon_hotkey_modifiers_of(luil::key_chord { .key = luil::key_code::key_k, .alt = true }) == option);
    CHECK(luil::macos::carbon_hotkey_modifiers_of(luil::key_chord { .key = luil::key_code::f8, .control = true, .shift = true, .alt = true })
        == (command | shift | option));
}

namespace {
    constexpr luil::ui_element_kind kind_plain { luil::application_element_kind(0) };
    constexpr luil::ui_element_kind kind_field { luil::application_element_kind(1) };

    // 누를 수 있는 element 하나다. `kind_field`면 글을 모두 고른 글 칸이다.
    class focus_target final : public luil::ui_element
    {
    public:
        explicit focus_target(const luil::ui_element_kind kind)
            : ui_element { luil::ui_element_id { kind } }
        {
            set_action(luil::ui_trigger::left_click, [](const luil::ui_action_context&) -> std::vector<luil::input_action> { return {}; });
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }

        [[nodiscard]] std::optional<std::size_t> offset_at(float, const luil::text_measurer&) const override
        {
            return std::size_t { 0 };
        }

        [[nodiscard]] std::optional<luil::text_input_snapshot> text_input() const override
        {
            if (id().kind != kind_field)
                return std::nullopt;
            return luil::text_input_snapshot { u8"abc", 3u, 0u };
        }
    };

    // Command+K만 앱의 단축키다.
    class shortcut_policy final : public luil::interaction_policy
    {
    public:
        [[nodiscard]] std::optional<luil::text_input_target> text_target_of(const luil::ui_element_kind kind) const override
        {
            if (kind == kind_field)
                return luil::text_input_target { 1 };
            return std::nullopt;
        }

        [[nodiscard]] luil::input_action make_text_edit_action(const luil::text_edit_request&) const override
        {
            return luil::input_action { luil::ui_command::window_minimize };
        }

        [[nodiscard]] std::vector<luil::input_action> on_key(const luil::ui_tree*, const luil::key_pressed_event& event, const luil::interaction_snapshot&) override
        {
            if (event.key == luil::key_code::key_k && event.meta)
                return { luil::input_action { luil::ui_command::window_minimize } };
            return {};
        }
    };

    // macOS host가 Command 조합 하나를 만드는 길이다.
    [[nodiscard]] luil::key_pressed_event command_chord(const std::uint16_t code, const char32_t base, const bool control = false)
    {
        luil::macos::key_input input { key(code, base) };
        input.command = true;
        input.control = control;
        const std::optional<luil::key_pressed_event> event { luil::macos::key_event_for(input, false) };
        REQUIRE(event.has_value());
        return *event;
    }
}

// macOS host는 tree와 앱이 갖지 않았다고 답한 조합만 메뉴와 시스템에 되넘긴다 (`key_pressed_event::report_ticket`).
TEST_CASE("Command combinations nobody uses are reported as unused", "[macos][input]")
{
    constexpr std::uint16_t vk_h { 0x04 };
    constexpr std::uint16_t vk_v { 0x09 };
    constexpr std::uint16_t vk_w { 0x0D };
    constexpr std::uint16_t vk_k { 0x28 };
    constexpr std::uint16_t vk_m { 0x2E };
    const std::array<luil::key_pressed_event, 4> system_chords {
        command_chord(vk_w, U'w'),
        command_chord(vk_m, U'm'),
        command_chord(vk_h, U'h'),
        command_chord(vk_space, U' ', true),
    };

    shortcut_policy policy {};
    luil::interaction_controller controller { &policy };
    SECTION("No focus")
    {
    }
    SECTION("A focused control")
    {
        auto button { std::make_unique<focus_target>(kind_plain) };
        button->arrange({ { 0.0f, 0.0f, 40.0f, 20.0f }, 1.0f });
        controller.set_tree(std::make_shared<const luil::ui_tree>(std::move(button)));
        static_cast<void>(controller.process(luil::pointer_pressed_event { 5.0f, 5.0f, luil::pointer_button::left }));
        static_cast<void>(controller.process(luil::pointer_released_event { 5.0f, 5.0f, luil::pointer_button::left }));
        REQUIRE(controller.snapshot().focused.kind == kind_plain);
    }
    SECTION("A focused text field")
    {
        auto field { std::make_unique<focus_target>(kind_field) };
        field->arrange({ { 0.0f, 0.0f, 40.0f, 20.0f }, 1.0f });
        controller.set_tree(std::make_shared<const luil::ui_tree>(std::move(field)));
        static_cast<void>(controller.process(luil::pointer_pressed_event { 5.0f, 5.0f, luil::pointer_button::left }));
        static_cast<void>(controller.process(luil::pointer_released_event { 5.0f, 5.0f, luil::pointer_button::left }));
        REQUIRE(controller.snapshot().focused_input.kind == kind_field);
        // 글 칸이 쓰는 편집 조합은 받은 것이다. 편집 메뉴가 같은 키를 다시 보내지 않는다.
        for (const luil::key_pressed_event& edit : { command_chord(vk_c, U'c'), command_chord(vk_v, U'v'), command_chord(vk_z, U'z') })
        {
            static_cast<void>(controller.process(edit));
            CHECK(controller.last_key_handled());
        }
    }

    for (const luil::key_pressed_event& chord : system_chords)
    {
        static_cast<void>(controller.process(chord));
        CHECK(controller.last_key_handled() == false);
    }
    // 앱이 쓰는 조합은 받은 것이다.
    static_cast<void>(controller.process(command_chord(vk_k, U'k')));
    CHECK(controller.last_key_handled());
}

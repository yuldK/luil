#pragma once

#include "luil/ui/commands.h"
#include "luil/ui/ui_events.h"

#include <chrono>
#include <cstdint>
#include <optional>
#include <string_view>

namespace luil::macos {
    // 키 이벤트 하나에서 복사해 둔 값이다. AppKit을 모르게 둔다 — 변환을 core test로 돌린다.
    struct key_input
    {
        // 하드웨어 가상 키다 (Carbon `kVK_*`, 배열과 상관없는 자리).
        std::uint16_t key_code { 0 };
        // 수정자를 뺀 글자의 첫 글자다 (`charactersIgnoringModifiers`). 단축키 이름을 배열에 맞춘다.
        char32_t base_character { 0 };
        bool command { false };
        bool control { false };
        bool option { false };
        bool shift { false };
        bool repeat { false };
        std::chrono::steady_clock::time_point time {};
    };

    // 가상 키 하나의 이름 키다. 글자를 만드는 키는 수정자가 있을 때만 쓰는 이름이다 (`key_event_for`).
    //  - 영문자·숫자는 `base_character`가 ASCII면 그 글자로, 아니면(한글 배열 등) 자리로 고른다.
    [[nodiscard]] key_code named_key(const key_input& input) noexcept;

    // 키 누름 이벤트다. 보낼 것이 없으면 nullopt다.
    //  - Command가 주 단축키(`primary_shortcut`)이고 Option이 낱말 이동(`word_navigation`)이다. Control은 Control이다.
    //  - Command+←·→는 줄 처음·끝(Home·End), Command+↑·↓는 글 처음·끝(주 단축키를 단 Home·End)이다 (macOS의 글 편집 관례).
    //  - 글자 키는 Command·Control이 함께일 때, 또는 `key_capture`일 때만 키다. Option만 누른 글자 키는 글자(`option` 글자)다.
    [[nodiscard]] std::optional<key_pressed_event> key_event_for(const key_input& input, bool key_capture) noexcept;

    // 글자를 내는 키인가 (Space 포함). 이름표에 없는 키(ISO·JIS 자판의 덧키)도 글자로 본다. Command·Control은 보지 않는다.
    //  - 입력기를 거치지 않는 칸에서 글자 경로와 키 경로를 가른다. 입력기를 거치면 `insertText:`와 `doCommandBySelector:`가 가른다.
    [[nodiscard]] bool text_key(const key_input& input) noexcept;

    // 모든 글자가 눈에 보이는 ASCII(공백 포함)인가. 빈 글은 아니다.
    [[nodiscard]] bool printable_ascii(std::u8string_view text) noexcept;

    // Backspace(⌫)와 그 글자다. Option+⌫는 낱말 지우기(U+007F, Windows의 Ctrl+Backspace)다.
    [[nodiscard]] bool backspace_key(std::uint16_t key_code) noexcept;
    [[nodiscard]] char32_t backspace_character(const key_input& input) noexcept;

    // AppKit 기능 키의 사설 글자(U+F700~U+F8FF)다. `insertText:`로 와도 글자가 아니다.
    [[nodiscard]] constexpr bool function_key_character(const char32_t character) noexcept
    {
        return character >= 0xF700 && character <= 0xF8FF;
    }

    // `key_code`를 Carbon 가상 키로 되돌린다 (전역 단축키, `RegisterEventHotKey`). 걸 수 없는 키는 nullopt다.
    //  - `named_key`의 두 표를 거꾸로 읽는다. Enter는 본 자판의 Return이다 (키패드 Enter도 같은 이름으로 온다).
    //  - 플랫폼 대역은 Win32 가상 키를 싣는다. 그 가운데 Carbon에 자리가 있는 F13~F20만 옮긴다.
    //  - 영문자·숫자는 미국 배열의 자리다. 다른 배열에서 같은 자리가 다른 글자여도 그 자리를 건다.
    [[nodiscard]] std::optional<std::uint16_t> carbon_key_of(key_code key) noexcept;

    // 전역 단축키 조합의 수정자를 Carbon 수정자(`cmdKey`·`shiftKey`·`optionKey`의 합)로 옮긴다.
    //  - 조합은 Windows 식으로 적는다. 주 단축키 수정자인 Ctrl이 Command, Alt가 Option이다 (`key_event_for`의
    //    `primary_shortcut`·`word_navigation`과 같은 짝). 물리 Control은 조합으로 적을 길이 없어 걸지 않는다.
    [[nodiscard]] std::uint32_t carbon_hotkey_modifiers_of(const key_chord& chord) noexcept;
}

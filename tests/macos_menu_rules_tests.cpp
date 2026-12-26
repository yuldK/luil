#include "macos/menu_rules.h"
#include "text/library_text.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <string>
#include <vector>

// macOS 메뉴 막대의 값 규칙이다 (src/macos/menu_rules.h). 단축키를 메뉴에 남길지 앱에 보낼지와 메뉴 글을 잠근다.
namespace {
    using luil::macos::menu_shortcut;

    constexpr std::uint16_t vk_h { 0x04 };
    constexpr std::uint16_t vk_q { 0x0C };
    constexpr std::uint16_t vk_m { 0x2E };
    constexpr std::uint16_t vk_w { 0x0D };
    constexpr std::uint16_t vk_tab { 0x30 };

    // 수정자의 bit다. 조합 열여섯을 모두 돈다.
    enum : unsigned
    {
        command = 1,
        option = 2,
        shift = 4,
        control = 8,
    };

    [[nodiscard]] luil::macos::key_input key(const std::uint16_t code, const char32_t base, const unsigned modifiers)
    {
        luil::macos::key_input input {};
        input.key_code = code;
        input.base_character = base;
        input.command = (modifiers & command) != 0;
        input.option = (modifiers & option) != 0;
        input.shift = (modifiers & shift) != 0;
        input.control = (modifiers & control) != 0;
        return input;
    }

    [[nodiscard]] luil::string_lookup strings_for(const std::u8string& language)
    {
        const std::vector<std::u8string> preferences { language };
        return luil::select_strings(luil::library_text::table, preferences);
    }
}

TEST_CASE("Only the exact standard shortcuts stay with the macOS menu", "[macos][menu]")
{
    struct expectation
    {
        std::uint16_t code;
        char32_t base;
        // 수정자 bit가 이 값일 때의 답이다. 나머지는 모두 앱의 키다.
        menu_shortcut with_command;
        menu_shortcut with_option_command;
    };
    const std::vector<expectation> expectations {
        { vk_q, U'q', menu_shortcut::quit, menu_shortcut::none },
        { vk_h, U'h', menu_shortcut::hide, menu_shortcut::hide_others },
        { vk_m, U'm', menu_shortcut::minimize, menu_shortcut::none },
        { vk_tab, U'\t', menu_shortcut::none, menu_shortcut::none },
        // 닫기는 앱이 갖지 않은 때에만 메뉴에 간다. 먼저 가져가는 단축키가 아니다.
        { vk_w, U'w', menu_shortcut::none, menu_shortcut::none },
    };
    for (const expectation& expected : expectations)
        for (unsigned modifiers { 0 }; modifiers < 16; ++modifiers)
        {
            INFO("key " << expected.code << " modifiers " << modifiers);
            const menu_shortcut wanted { modifiers == command ? expected.with_command
                    : modifiers == (command | option)         ? expected.with_option_command
                                                              : menu_shortcut::none
            };
            CHECK(luil::macos::menu_shortcut_of(key(expected.code, expected.base, modifiers), true) == wanted);
        }
}

TEST_CASE("Without the standard items only Command+Q stays with the macOS menu", "[macos][menu]")
{
    for (unsigned modifiers { 0 }; modifiers < 16; ++modifiers)
    {
        INFO("modifiers " << modifiers);
        CHECK(luil::macos::menu_shortcut_of(key(vk_q, U'q', modifiers), false) == (modifiers == command ? menu_shortcut::quit : menu_shortcut::none));
        CHECK(luil::macos::menu_shortcut_of(key(vk_h, U'h', modifiers), false) == menu_shortcut::none);
        CHECK(luil::macos::menu_shortcut_of(key(vk_m, U'm', modifiers), false) == menu_shortcut::none);
    }
}

TEST_CASE("The macOS menu shortcuts work with Caps Lock and other input sources", "[macos][menu]")
{
    // Caps Lock이 글자를 대문자로 싣는 경우다.
    CHECK(luil::macos::menu_shortcut_of(key(vk_q, U'Q', command), true) == menu_shortcut::quit);
    CHECK(luil::macos::menu_shortcut_of(key(vk_h, U'H', command), true) == menu_shortcut::hide);
    CHECK(luil::macos::menu_shortcut_of(key(vk_h, U'H', command | option), true) == menu_shortcut::hide_others);
    CHECK(luil::macos::menu_shortcut_of(key(vk_m, U'M', command), true) == menu_shortcut::minimize);
    // 두벌식의 같은 자리는 ㅂ·ㅗ·ㅡ다.
    CHECK(luil::macos::menu_shortcut_of(key(vk_q, U'\u3142', command), true) == menu_shortcut::quit);
    CHECK(luil::macos::menu_shortcut_of(key(vk_h, U'\u3157', command), true) == menu_shortcut::hide);
    CHECK(luil::macos::menu_shortcut_of(key(vk_m, U'\u3161', command), true) == menu_shortcut::minimize);
    // 영문자를 내는 배열은 글자가 이름이다 (드보락의 H는 미국 배열의 J 자리다).
    CHECK(luil::macos::menu_shortcut_of(key(0x26, U'h', command), true) == menu_shortcut::hide);
    CHECK(luil::macos::menu_shortcut_of(key(vk_h, U'd', command), true) == menu_shortcut::none);
}

TEST_CASE("Only the exact Command+W asks the app before a macOS web page", "[macos][menu]")
{
    using luil::macos::close_shortcut;
    for (unsigned modifiers { 0 }; modifiers < 16; ++modifiers)
    {
        INFO("modifiers " << modifiers);
        CHECK(close_shortcut(key(vk_w, U'w', modifiers)) == (modifiers == command));
        CHECK(close_shortcut(key(vk_q, U'q', modifiers)) == false);
        CHECK(close_shortcut(key(vk_m, U'm', modifiers)) == false);
    }
    // Caps Lock, 두벌식의 같은 자리(ㅈ), 드보락의 W 자리와 미국 배열의 W 자리에 선 다른 글자다.
    CHECK(close_shortcut(key(vk_w, U'W', command)));
    CHECK(close_shortcut(key(vk_w, U'\u3148', command)));
    CHECK(close_shortcut(key(0x2B, U'w', command)));
    CHECK(close_shortcut(key(vk_w, U',', command)) == false);
}

TEST_CASE("The macOS window items follow the key window", "[macos][menu]")
{
    using luil::macos::menu_can_close;
    using luil::macos::menu_can_minimize;
    using luil::macos::menu_can_zoom;
    // 키 창이 없거나 host의 창이 아니다.
    CHECK(menu_can_close({}) == false);
    CHECK(menu_can_minimize({}) == false);
    CHECK(menu_can_zoom({}) == false);
    // 주 창·독립 보조 창이다.
    CHECK(menu_can_minimize({ true, true, false }));
    CHECK(menu_can_zoom({ true, true, false }));
    // 소유된 보조 창은 최소화만 없다.
    CHECK(menu_can_minimize({ true, false, false }) == false);
    CHECK(menu_can_zoom({ true, false, false }));
    // 전체 화면이다.
    CHECK(menu_can_minimize({ true, true, true }) == false);
    CHECK(menu_can_zoom({ true, true, true }) == false);
    // 닫기는 닫기 단추가 듣는 창이면 최소화를 받지 않거나 전체 화면이어도 켜진다. 앱이 닫기를 받지 않는 보조 창은 꺼진다.
    CHECK(menu_can_close({ .window = true, .closable = true }));
    CHECK(menu_can_close({ .window = true, .fullscreen = true, .closable = true }));
    CHECK(menu_can_close({ .window = true, .miniaturizable = true }) == false);
    CHECK(menu_can_close({ .closable = true }) == false);
}

TEST_CASE("The macOS menu texts come from the library strings", "[macos][menu][i18n]")
{
    const luil::macos::app_menu_labels korean { luil::macos::make_app_menu_labels(strings_for(u8"ko"), u8"견본") };
    CHECK(korean.hide == u8"견본 가리기");
    CHECK(korean.hide_others == u8"기타 가리기");
    CHECK(korean.show_all == u8"모두 보기");
    CHECK(korean.quit == u8"견본 종료");
    CHECK(korean.edit == u8"편집");
    CHECK(korean.undo == u8"실행 취소");
    CHECK(korean.redo == u8"다시 실행");
    CHECK(korean.cut == u8"잘라내기");
    CHECK(korean.copy == u8"복사");
    CHECK(korean.paste == u8"붙여넣기");
    CHECK(korean.select_all == u8"전체 선택");
    CHECK(korean.window == u8"윈도우");
    CHECK(korean.close == u8"닫기");
    CHECK(korean.minimize == u8"최소화");
    CHECK(korean.zoom == u8"확대/축소");

    const luil::macos::app_menu_labels english { luil::macos::make_app_menu_labels(strings_for(u8"en"), u8"Sample") };
    CHECK(english.hide == u8"Hide Sample");
    CHECK(english.hide_others == u8"Hide Others");
    CHECK(english.show_all == u8"Show All");
    CHECK(english.quit == u8"Quit Sample");
    CHECK(english.edit == u8"Edit");
    CHECK(english.undo == u8"Undo");
    CHECK(english.redo == u8"Redo");
    CHECK(english.window == u8"Window");
    CHECK(english.close == u8"Close");
    CHECK(english.minimize == u8"Minimize");
    CHECK(english.zoom == u8"Zoom");
}

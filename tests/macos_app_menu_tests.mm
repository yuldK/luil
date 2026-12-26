#include "macos/app_menu_macos.h"

#include "macos/macos_text.h"
#include "text_languages_guard.h"

#include <catch2/catch_test_macros.hpp>

#import <AppKit/AppKit.h>

#include <string>
#include <vector>

// 실제 NSMenu로 메뉴 막대를 세워 되읽는다 (src/macos/app_menu_macos.mm). 창은 띄우지 않는다.
//  - 가리기와 종료는 실행하지 않는다. test 프로세스의 활성 상태를 건드린다. 키가 항목에 닿는 길은 최소화로 본다.

@interface LuilTestMenuTarget : NSObject <LuilWindowMenuTarget>
@property(nonatomic, assign) BOOL allowed;
@property(nonatomic, assign) int closed;
@property(nonatomic, assign) int minimized;
@property(nonatomic, assign) int zoomed;
@end

@implementation LuilTestMenuTarget

- (void)luilCloseKeyWindow:(id)sender
{
    static_cast<void>(sender);
    ++self.closed;
}

- (void)luilMinimizeKeyWindow:(id)sender
{
    static_cast<void>(sender);
    ++self.minimized;
}

- (void)luilZoomKeyWindow:(id)sender
{
    static_cast<void>(sender);
    ++self.zoomed;
}

- (BOOL)validateMenuItem:(NSMenuItem*)item
{
    static_cast<void>(item);
    return self.allowed;
}

@end

namespace {
    using texts = std::vector<std::u8string>;

    // 메뉴 하나의 항목 글이다. 구분선은 "-"다.
    [[nodiscard]] texts titles_of(NSMenu* const menu)
    {
        texts titles {};
        for (NSMenuItem* const item in menu.itemArray)
            titles.push_back(item.separatorItem ? std::u8string { u8"-" } : luil::macos::from_ns_string(item.title));
        return titles;
    }

    [[nodiscard]] NSMenu* submenu(const luil::macos::app_menu& menu, const NSInteger index)
    {
        return [menu.bar() itemAtIndex:index].submenu;
    }

    [[nodiscard]] NSEvent* key_event(NSString* const characters, NSString* const base, const NSEventModifierFlags flags, const unsigned short code, const BOOL repeat = NO)
    {
        return [NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:flags timestamp:0 windowNumber:0 context:nil
                              characters:characters
             charactersIgnoringModifiers:base
                               isARepeat:repeat
                                 keyCode:code];
    }

    // 이 test가 단 메뉴 막대를 끝에서 되돌린다.
    class main_menu_guard
    {
    public:
        main_menu_guard()
            : menu_ { [NSApplication sharedApplication].mainMenu }
        {
        }

        ~main_menu_guard()
        {
            [NSApp setWindowsMenu:nil];
            [NSApp setMainMenu:menu_];
        }

        main_menu_guard(const main_menu_guard&) = delete;
        main_menu_guard& operator=(const main_menu_guard&) = delete;

    private:
        NSMenu* menu_ { nil };
    };
}

TEST_CASE("The macOS menu bar holds the application, edit and window menus", "[macos][menu]")
{
    const main_menu_guard restore {};
    const luil_test::text_languages_guard languages {};
    languages.use(u8"ko");
    LuilTestMenuTarget* const target { [LuilTestMenuTarget new] };
    luil::macos::app_menu menu { u8"견본", true, target };

    REQUIRE(menu.bar().numberOfItems == 3);
    CHECK(titles_of(submenu(menu, 0)) == texts { u8"견본 가리기", u8"기타 가리기", u8"모두 보기", u8"-", u8"견본 종료" });
    CHECK(titles_of(submenu(menu, 1)) == texts { u8"실행 취소", u8"다시 실행", u8"-", u8"잘라내기", u8"복사", u8"붙여넣기", u8"전체 선택" });
    CHECK(titles_of(submenu(menu, 2)) == texts { u8"닫기", u8"최소화", u8"확대/축소" });
    CHECK([submenu(menu, 1).title isEqualToString:@"편집"]);
    CHECK([submenu(menu, 2).title isEqualToString:@"윈도우"]);

    NSMenuItem* const hide { [submenu(menu, 0) itemAtIndex:0] };
    NSMenuItem* const others { [submenu(menu, 0) itemAtIndex:1] };
    NSMenuItem* const show { [submenu(menu, 0) itemAtIndex:2] };
    NSMenuItem* const quit { [submenu(menu, 0) itemAtIndex:4] };
    NSMenuItem* const close { [submenu(menu, 2) itemAtIndex:0] };
    NSMenuItem* const minimize { [submenu(menu, 2) itemAtIndex:1] };
    CHECK(hide.action == @selector(hide:));
    CHECK([hide.keyEquivalent isEqualToString:@"h"]);
    CHECK(hide.keyEquivalentModifierMask == NSEventModifierFlagCommand);
    CHECK(others.action == @selector(hideOtherApplications:));
    CHECK([others.keyEquivalent isEqualToString:@"h"]);
    CHECK(others.keyEquivalentModifierMask == (NSEventModifierFlagCommand | NSEventModifierFlagOption));
    CHECK(show.action == @selector(unhideAllApplications:));
    CHECK(show.keyEquivalent.length == 0);
    CHECK(quit.action == @selector(terminate:));
    CHECK([quit.keyEquivalent isEqualToString:@"q"]);
    CHECK([close.keyEquivalent isEqualToString:@"w"]);
    CHECK(close.keyEquivalentModifierMask == NSEventModifierFlagCommand);
    CHECK([minimize.keyEquivalent isEqualToString:@"m"]);
    CHECK(minimize.keyEquivalentModifierMask == NSEventModifierFlagCommand);
    CHECK([submenu(menu, 2) itemAtIndex:2].keyEquivalent.length == 0);

    menu.install();
    CHECK(NSApp.mainMenu == menu.bar());
    CHECK(NSApp.windowsMenu == submenu(menu, 2));
}

TEST_CASE("Without the standard items the macOS menu bar keeps quit and edit", "[macos][menu]")
{
    [NSApplication sharedApplication];
    const luil_test::text_languages_guard languages {};
    languages.use(u8"en");
    const luil::macos::app_menu menu { u8"Sample", false, nil };
    REQUIRE(menu.bar().numberOfItems == 2);
    CHECK(titles_of(submenu(menu, 0)) == texts { u8"Quit Sample" });
    CHECK([submenu(menu, 1).title isEqualToString:@"Edit"]);
}

TEST_CASE("The macOS menu texts follow a language change when a menu opens", "[macos][menu][i18n]")
{
    [NSApplication sharedApplication];
    const luil_test::text_languages_guard languages {};
    languages.use(u8"ko");
    LuilTestMenuTarget* const target { [LuilTestMenuTarget new] };
    const luil::macos::app_menu menu { u8"Sample", true, target };
    NSMenu* const window { submenu(menu, 2) };
    CHECK(titles_of(window) == texts { u8"닫기", u8"최소화", u8"확대/축소" });

    languages.use(u8"en");
    // 메뉴가 열리기 직전에 AppKit이 부르는 자리다.
    [window.delegate menuNeedsUpdate:window];
    CHECK(titles_of(window) == texts { u8"Close", u8"Minimize", u8"Zoom" });
    CHECK([window.title isEqualToString:@"Window"]);
    CHECK(titles_of(submenu(menu, 0)) == texts { u8"Hide Sample", u8"Hide Others", u8"Show All", u8"-", u8"Quit Sample" });
    CHECK([submenu(menu, 1).title isEqualToString:@"Edit"]);
}

TEST_CASE("Command+W given back by the app reaches the macOS close item", "[macos][menu]")
{
    const main_menu_guard restore {};
    LuilTestMenuTarget* const target { [LuilTestMenuTarget new] };
    target.allowed = YES;
    luil::macos::app_menu menu { u8"Sample", true, target };
    menu.install();
    constexpr unsigned short vk_w { 0x0D };

    CHECK([NSApp.mainMenu performKeyEquivalent:key_event(@"w", @"w", NSEventModifierFlagCommand, vk_w)]);
    CHECK(target.closed == 1);
    // 꺼진 항목은 실행하지 않는다.
    target.allowed = NO;
    static_cast<void>([NSApp.mainMenu performKeyEquivalent:key_event(@"w", @"w", NSEventModifierFlagCommand, vk_w)]);
    CHECK(target.closed == 1);
    CHECK(target.minimized == 0);
}

TEST_CASE("Command+W the app leaves in a web page runs the macOS close item directly", "[macos][menu]")
{
    const main_menu_guard restore {};
    LuilTestMenuTarget* const target { [LuilTestMenuTarget new] };
    target.allowed = YES;
    constexpr unsigned short vk_w { 0x0D };
    {
        luil::macos::app_menu menu { u8"Sample", true, target };
        menu.install();
        menu.perform_close(key_event(@"w", @"w", NSEventModifierFlagCommand, vk_w));
        CHECK(target.closed == 1);
        // 한글 입력 소스다. Command가 영문자를 내는 꼴과 내지 않는 꼴이다.
        menu.perform_close(key_event(@"w", @"\u3148", NSEventModifierFlagCommand, vk_w));
        CHECK(target.closed == 2);
        menu.perform_close(key_event(@"\u3148", @"\u3148", NSEventModifierFlagCommand, vk_w));
        CHECK(target.closed == 3);
        // 꺼진 항목은 실행하지 않는다.
        target.allowed = NO;
        menu.perform_close(key_event(@"w", @"w", NSEventModifierFlagCommand, vk_w));
        CHECK(target.closed == 3);
    }
    // 표준 항목을 끈 메뉴에는 닫기가 없다.
    target.allowed = YES;
    luil::macos::app_menu menu { u8"Sample", false, target };
    menu.install();
    menu.perform_close(key_event(@"w", @"w", NSEventModifierFlagCommand, vk_w));
    CHECK(target.closed == 3);
    CHECK(target.minimized == 0);
}

TEST_CASE("Command+M reaches the macOS minimize item once from any input source", "[macos][menu]")
{
    const main_menu_guard restore {};
    LuilTestMenuTarget* const target { [LuilTestMenuTarget new] };
    target.allowed = YES;
    luil::macos::app_menu menu { u8"Sample", true, target };
    menu.install();
    using luil::macos::menu_shortcut;
    constexpr unsigned short vk_m { 0x2E };

    menu.perform(menu_shortcut::minimize, key_event(@"m", @"m", NSEventModifierFlagCommand, vk_m));
    CHECK(target.minimized == 1);
    // Caps Lock이 켜져 있다.
    menu.perform(menu_shortcut::minimize, key_event(@"m", @"m", NSEventModifierFlagCommand | NSEventModifierFlagCapsLock, vk_m));
    CHECK(target.minimized == 2);
    menu.perform(menu_shortcut::minimize, key_event(@"M", @"M", NSEventModifierFlagCommand | NSEventModifierFlagCapsLock, vk_m));
    CHECK(target.minimized == 3);
    // 한글 입력 소스다. Command가 영문자를 내는 꼴과 내지 않는 꼴이다.
    menu.perform(menu_shortcut::minimize, key_event(@"m", @"ㅡ", NSEventModifierFlagCommand, vk_m));
    CHECK(target.minimized == 4);
    menu.perform(menu_shortcut::minimize, key_event(@"ㅡ", @"ㅡ", NSEventModifierFlagCommand, vk_m));
    CHECK(target.minimized == 5);
    // 누르고 있어 되풀이된 키는 다음 창을 내리지 않는다.
    menu.perform(menu_shortcut::minimize, key_event(@"m", @"m", NSEventModifierFlagCommand, vk_m, YES));
    CHECK(target.minimized == 5);
    // 꺼진 항목은 실행하지 않는다.
    target.allowed = NO;
    menu.perform(menu_shortcut::minimize, key_event(@"m", @"m", NSEventModifierFlagCommand, vk_m));
    CHECK(target.minimized == 5);
    CHECK(target.zoomed == 0);
}

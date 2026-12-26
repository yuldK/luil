#include "macos/app_menu_macos.h"

#include "host/font_registry.h"
#include "host/text_edit_menu.h"
#include "macos/macos_text.h"

#include <utility>

// 편집 메뉴의 항목은 대상 없이 first responder로 간다. 잘라내기·복사·붙여넣기·모두 선택은 AppKit이 선언한 selector이고,
// 실행 취소와 다시 실행은 선언이 없어 여기에 둔다.
@protocol LuilEditActions
- (void)undo:(id)sender;
- (void)redo:(id)sender;
@end

// 메뉴가 열리기 직전에 글을 지금 언어로 맞추고, 가리기를 받는다.
//  - NSApp은 Dock에 없는 앱(`activation_policy::accessory`)의 `hide:` 항목을 꺼진 것으로 답한다. 가리기 자체는 그 앱에서도
//    된다. 항목의 대상을 여기에 두어 켜 둔다.
@interface LuilAppMenuDelegate : NSObject <NSMenuDelegate, NSMenuItemValidation>
@property(nonatomic, assign) luil::macos::app_menu* owner;
- (void)hide:(id)sender;
@end

@implementation LuilAppMenuDelegate

- (void)menuNeedsUpdate:(NSMenu*)menu
{
    static_cast<void>(menu);
    if (self.owner != nullptr)
        self.owner->refresh_texts();
}

- (void)hide:(id)sender
{
    [NSApp hide:sender];
}

- (BOOL)validateMenuItem:(NSMenuItem*)item
{
    static_cast<void>(item);
    return YES;
}

@end

namespace luil::macos {
    namespace {
        void set_title(NSMenuItem* const item, const std::u8string& text)
        {
            if (item != nil)
                item.title = make_ns_string(text) ?: @"";
        }

        // 메뉴 막대에 보이는 것은 하위 메뉴의 제목이다. 접근 이름과 검색이 읽는 막대 항목의 제목도 같이 둔다.
        void set_title(NSMenu* const bar, NSMenu* const menu, const std::u8string& text)
        {
            if (menu == nil)
                return;
            menu.title = make_ns_string(text) ?: @"";
            const NSInteger index { [bar indexOfItemWithSubmenu:menu] };
            if (index >= 0)
                [bar itemAtIndex:index].title = menu.title;
        }
    }

    app_menu::app_menu(std::u8string title, const bool standard_items, id<LuilWindowMenuTarget> const window_target)
        : title_ { std::move(title) }
        , delegate_ { [LuilAppMenuDelegate new] }
        , bar_ { [[NSMenu alloc] initWithTitle:@""] }
    {
        delegate_.owner = this;
        bar_.delegate = delegate_;

        NSMenu* const application { add_menu() };
        if (standard_items)
        {
            hide_ = add_item(application, @selector(hide:), @"h", delegate_);
            hide_others_ = add_item(application, @selector(hideOtherApplications:), @"h", NSApp);
            hide_others_.keyEquivalentModifierMask = NSEventModifierFlagOption | NSEventModifierFlagCommand;
            show_all_ = add_item(application, @selector(unhideAllApplications:), @"", NSApp);
            [application addItem:[NSMenuItem separatorItem]];
        }
        quit_ = add_item(application, @selector(terminate:), @"q", nil);

        // 편집 메뉴는 AppKit의 표준 selector와 키 등가물이다. 대상을 두지 않아 첫 응답자에게 간다 — 웹뷰의 입력 칸, 저장 패널의 이름 칸,
        // 대화상자의 NSTextField가 이 메뉴로 잘라내고 붙인다. luil view가 첫 응답자면 view가 조합을 메뉴보다 먼저 받고
        // (`performKeyEquivalent:`), 항목을 눌렀을 때만 view의 같은 selector가 불린다.
        edit_menu_ = add_menu();
        undo_ = add_item(edit_menu_, @selector(undo:), @"z", nil);
        // 대문자 등가물은 Shift를 함께 뜻한다.
        redo_ = add_item(edit_menu_, @selector(redo:), @"Z", nil);
        [edit_menu_ addItem:[NSMenuItem separatorItem]];
        cut_ = add_item(edit_menu_, @selector(cut:), @"x", nil);
        copy_ = add_item(edit_menu_, @selector(copy:), @"c", nil);
        paste_ = add_item(edit_menu_, @selector(paste:), @"v", nil);
        select_all_ = add_item(edit_menu_, @selector(selectAll:), @"a", nil);

        // 시스템의 `performClose:`·`performMiniaturize:`·`performZoom:`은 제목 막대의 단추를 누르는 것이라 테두리 없는 창에서는 소리만 낸다.
        // caption의 창 단추와 같은 host의 길을 쓴다.
        if (standard_items)
        {
            window_menu_ = add_menu();
            close_ = add_item(window_menu_, @selector(luilCloseKeyWindow:), @"w", window_target);
            minimize_ = add_item(window_menu_, @selector(luilMinimizeKeyWindow:), @"m", window_target);
            zoom_ = add_item(window_menu_, @selector(luilZoomKeyWindow:), @"", window_target);
        }
        refresh_texts();
    }

    app_menu::~app_menu()
    {
        // 메뉴는 NSApp이 더 오래 쥘 수 있다.
        delegate_.owner = nullptr;
    }

    void app_menu::install()
    {
        [NSApp setMainMenu:bar_];
        if (window_menu_ != nil)
            [NSApp setWindowsMenu:window_menu_];
    }

    void app_menu::refresh_texts()
    {
        const std::string language { user_ui_language() };
        app_menu_labels labels { make_app_menu_labels(text_edit_menu_strings(std::u8string { language.begin(), language.end() }), title_) };
        if (labels == labels_)
            return;
        labels_ = std::move(labels);
        set_title(hide_, labels_.hide);
        set_title(hide_others_, labels_.hide_others);
        set_title(show_all_, labels_.show_all);
        set_title(quit_, labels_.quit);
        set_title(bar_, edit_menu_, labels_.edit);
        set_title(undo_, labels_.undo);
        set_title(redo_, labels_.redo);
        set_title(cut_, labels_.cut);
        set_title(copy_, labels_.copy);
        set_title(paste_, labels_.paste);
        set_title(select_all_, labels_.select_all);
        set_title(bar_, window_menu_, labels_.window);
        set_title(close_, labels_.close);
        set_title(minimize_, labels_.minimize);
        set_title(zoom_, labels_.zoom);
    }

    void app_menu::perform(const menu_shortcut shortcut, NSEvent* const event)
    {
        NSMenuItem* const item { item_for(shortcut) };
        if (item == nil || (shortcut != menu_shortcut::quit && [event isARepeat]))
            return;
        perform_item(item, event);
    }

    void app_menu::perform_close(NSEvent* const event)
    {
        perform_item(close_, event);
    }

    // `item`은 우리 메뉴의 항목이다. nil이면 앱이 바꿔 단 메뉴 막대만 본다.
    void app_menu::perform_item(NSMenuItem* const item, NSEvent* const event)
    {
        // 앱이 메뉴 막대를 바꿔 달았으면 그 막대의 항목이 먼저다.
        if ([[NSApp mainMenu] performKeyEquivalent:event])
            return;
        if (item == nil)
            return;
        // 시스템의 단축키 견주기가 놓친 배열이다. 키 판정은 이미 끝났으므로 항목을 바로 실행한다.
        [item.menu update];
        if (item.enabled)
            [item.menu performActionForItemAtIndex:[item.menu indexOfItem:item]];
    }

    NSMenu* app_menu::add_menu()
    {
        NSMenuItem* const place { [NSMenuItem new] };
        NSMenu* const menu { [[NSMenu alloc] initWithTitle:@""] };
        menu.delegate = delegate_;
        [bar_ addItem:place];
        [place setSubmenu:menu];
        return menu;
    }

    NSMenuItem* app_menu::add_item(NSMenu* const menu, SEL const action, NSString* const key, id const target)
    {
        NSMenuItem* const item { [menu addItemWithTitle:@"" action:action keyEquivalent:key] };
        item.target = target;
        return item;
    }

    NSMenuItem* app_menu::item_for(const menu_shortcut shortcut) const noexcept
    {
        switch (shortcut)
        {
        case menu_shortcut::quit:
            return quit_;
        case menu_shortcut::hide:
            return hide_;
        case menu_shortcut::hide_others:
            return hide_others_;
        case menu_shortcut::minimize:
            return minimize_;
        case menu_shortcut::none:
            break;
        }
        return nil;
    }
}

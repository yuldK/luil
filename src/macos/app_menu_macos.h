#pragma once

#include "macos/menu_rules.h"

#ifdef __OBJC__
#import <AppKit/AppKit.h>

#include <string>

@class LuilAppMenuDelegate;

// 윈도우 메뉴의 항목이 부르는 길이다. 키 창을 닫고 최소화하고 확대한다. 항목을 켤지는 대상의 `validateMenuItem:`이 정한다.
@protocol LuilWindowMenuTarget <NSMenuItemValidation>
- (void)luilCloseKeyWindow:(id)sender;
- (void)luilMinimizeKeyWindow:(id)sender;
- (void)luilZoomKeyWindow:(id)sender;
@end

namespace luil::macos {
    // 메뉴 막대다. 앱(가리기 묶음·종료), 편집, 윈도우의 차례다 (docs/macos-window-design.md의 "메뉴 막대").
    //  - 글은 라이브러리 표에서 고른다. 언어는 텍스트 편집 메뉴와 같은 규칙이다: 앱이 `set_text_languages`로 정한 목록,
    //    정하지 않았으면 OS 언어다. 메뉴를 열 때마다 다시 고르고, 바뀐 글만 옮긴다.
    class app_menu
    {
    public:
        // `standard_items`가 거짓이면 종료와 편집 메뉴만 세운다. `window_target`은 붙들지 않는다 (NSMenuItem의 대상과 같다).
        app_menu(std::u8string title, bool standard_items, id<LuilWindowMenuTarget> window_target);
        ~app_menu();
        app_menu(const app_menu&) = delete;
        app_menu& operator=(const app_menu&) = delete;

        // 앱의 메뉴 막대로 단다. 윈도우 메뉴는 `NSApp.windowsMenu`로 등록해 시스템이 창 목록을 붙인다.
        void install();
        // 지금 언어의 글로 맞춘다. 같은 글이면 아무것도 하지 않는다.
        void refresh_texts();
        // 메뉴의 단축키(`menu_shortcut_of`) 하나를 실행한다. 항목이 꺼져 있으면 아무 일도 하지 않는다.
        //  - 누르고 있어 되풀이된 키는 가리기·최소화를 다시 실행하지 않는다. 창 하나를 내린 뒤 키 창이 된 다음 창까지 내려가지 않는다.
        void perform(menu_shortcut shortcut, NSEvent* event);
        // 앱이 갖지 않은 닫기 단축키(`close_shortcut`)를 창의 내용에 보이지 않고 메뉴에서 실행한다. 항목이 없거나 꺼져 있으면 아무 일도
        // 하지 않는다. 되풀이된 키는 항목의 대상이 가린다.
        void perform_close(NSEvent* event);

        [[nodiscard]] NSMenu* bar() const noexcept
        {
            return bar_;
        }

    private:
        NSMenu* add_menu();
        NSMenuItem* add_item(NSMenu* menu, SEL action, NSString* key, id target);
        [[nodiscard]] NSMenuItem* item_for(menu_shortcut shortcut) const noexcept;
        static void perform_item(NSMenuItem* item, NSEvent* event);

        std::u8string title_ {};
        app_menu_labels labels_ {};
        LuilAppMenuDelegate* delegate_ { nil };
        NSMenu* bar_ { nil };
        NSMenu* edit_menu_ { nil };
        NSMenu* window_menu_ { nil };
        NSMenuItem* hide_ { nil };
        NSMenuItem* hide_others_ { nil };
        NSMenuItem* show_all_ { nil };
        NSMenuItem* quit_ { nil };
        NSMenuItem* undo_ { nil };
        NSMenuItem* redo_ { nil };
        NSMenuItem* cut_ { nil };
        NSMenuItem* copy_ { nil };
        NSMenuItem* paste_ { nil };
        NSMenuItem* select_all_ { nil };
        NSMenuItem* close_ { nil };
        NSMenuItem* minimize_ { nil };
        NSMenuItem* zoom_ { nil };
    };
}
#endif

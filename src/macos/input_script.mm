#include "macos/input_script.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

// 대본의 `drop`이 view에 건네는 끌기다. view가 묻는 두 가지(자리·붙여넣기 판)만 답한다.
@interface LuilScriptDragging : NSObject
@property(nonatomic, strong) NSPasteboard* board;
@property(nonatomic, assign) NSPoint location;
@end

@implementation LuilScriptDragging

- (NSPasteboard*)draggingPasteboard
{
    return self.board;
}

- (NSPoint)draggingLocation
{
    return self.location;
}

@end

namespace {
    struct script_state
    {
        std::vector<std::string> lines {};
        std::size_t next { 0 };
        NSWindow* __weak window { nil };
        NSView* __weak view { nil };
        // 주 창의 view다. 다른 창의 view를 묻는 창구다.
        NSView* __weak main_view { nil };
        // `settle`이 기다리는 기한이다. 그 줄을 처음 돌 때 세우고, 바라는 상태가 되거나 기한이 지나면 지운다.
        std::optional<std::chrono::steady_clock::time_point> settle_until {};
    };

    [[nodiscard]] NSPoint window_point(NSView* const view, const double x, const double y)
    {
        // 대본의 좌표는 view(뒤집힌 좌표계)의 점이다. 이벤트는 창 좌표(왼쪽 아래 원점)로 싣는다.
        return [view convertPoint:NSMakePoint(x, y) toView:nil];
    }

    void post_mouse(NSWindow* const window, NSView* const view, const NSEventType type, const double x, const double y, const NSInteger clicks)
    {
        NSEvent* const event { [NSEvent mouseEventWithType:type
                                                  location:window_point(view, x, y)
                                             modifierFlags:0
                                                 timestamp:[[NSProcessInfo processInfo] systemUptime]
                                              windowNumber:window.windowNumber
                                                   context:nil
                                               eventNumber:0
                                                clickCount:clicks
                                                  pressure:type == NSEventTypeLeftMouseUp || type == NSEventTypeRightMouseUp ? 0.0f : 1.0f]
        };
        [NSApp postEvent:event atStart:NO];
    }

    void post_key(NSWindow* const owner, const unsigned short code, NSString* const characters, NSString* const base, const NSEventModifierFlags flags)
    {
        // 창에 sheet(파일 패널 등)가 붙어 있으면 키는 그 sheet로 간다.
        NSWindow* const window { owner.attachedSheet != nil ? owner.attachedSheet : owner };
        for (const NSEventType type : { NSEventTypeKeyDown, NSEventTypeKeyUp })
        {
            NSEvent* const event { [NSEvent keyEventWithType:type
                                                    location:NSZeroPoint
                                               modifierFlags:flags
                                                   timestamp:[[NSProcessInfo processInfo] systemUptime]
                                                windowNumber:window.windowNumber
                                                     context:nil
                                                  characters:characters
                                 charactersIgnoringModifiers:base
                                                   isARepeat:NO
                                                     keyCode:code]
            };
            [NSApp postEvent:event atStart:NO];
        }
    }

    // 가상 키의 글자다. 대본이 쓰는 키만 둔다.
    [[nodiscard]] NSString* key_characters(const unsigned short code)
    {
        switch (code)
        {
        case 0x24:
            return @"\r";
        case 0x30:
            return @"\t";
        case 0x31:
            return @" ";
        case 0x33:
            return @"\x7f";
        case 0x35:
            return @"\x1b";
        case 0x7B:
            return [NSString stringWithFormat:@"%C", static_cast<unichar>(NSLeftArrowFunctionKey)];
        case 0x7C:
            return [NSString stringWithFormat:@"%C", static_cast<unichar>(NSRightArrowFunctionKey)];
        case 0x7D:
            return [NSString stringWithFormat:@"%C", static_cast<unichar>(NSDownArrowFunctionKey)];
        case 0x7E:
            return [NSString stringWithFormat:@"%C", static_cast<unichar>(NSUpArrowFunctionKey)];
        case 0x08:
            return @"c";
        case 0x09:
            return @"v";
        case 0x00:
            return @"a";
        case 0x06:
            return @"z";
        case 0x07:
            return @"x";
        default:
            return @"";
        }
    }

    // 미국 배열의 글자 키 표다. 차례가 곧 Carbon 가상 키이고, 글자 키가 아닌 자리는 '\0'이다.
    constexpr char us_layout[] { "asdfhgzxcv\0bqweryt123465=97-80]ou[ip\0lj'k;\\,/nm." };
    constexpr unsigned short us_layout_size { 48 };
    static_assert(sizeof(us_layout) == 49);

    // 미국 배열의 글자 하나를 가상 키로 옮긴다. 대문자는 Shift를 단다.
    [[nodiscard]] bool key_for_character(const unichar character, unsigned short& code, bool& shift)
    {
        shift = false;
        unichar value { character };
        if (value >= 'A' && value <= 'Z')
        {
            shift = true;
            value = static_cast<unichar>(value - 'A' + 'a');
        }
        for (unsigned short index { 0 }; index < us_layout_size; ++index)
            if (us_layout[index] != '\0' && static_cast<unichar>(us_layout[index]) == value)
            {
                code = index;
                return true;
            }
        if (value == ' ')
        {
            code = 0x31;
            return true;
        }
        return false;
    }

    // 글자 키의 소문자다. 글자 키가 아니면 비었다.
    [[nodiscard]] NSString* character_of_key(const unsigned short code)
    {
        if (code >= us_layout_size || us_layout[code] == '\0')
            return @"";
        const unichar value { static_cast<unichar>(us_layout[code]) };
        return [NSString stringWithCharacters:&value length:1];
    }

    // 두벌식 배열이 그 자리에서 내는 낱자다. 메뉴 단축키를 보는 세 글자 밖은 모두 ㅇ이다.
    [[nodiscard]] NSString* hangul_of_key(const unsigned short code)
    {
        // 낱자를 코드 값으로 적는다. 화면에 내는 문구가 아니라 흉내 내는 키가 내는 글자여서 문자열 표에 두지 않는다.
        switch (code)
        {
        case 0x04:
            return @"\u3157"; // ㅗ
        case 0x0C:
            return @"\u3142"; // ㅂ
        case 0x2E:
            return @"\u3161"; // ㅡ
        default:
            return @"\u3147"; // ㅇ
        }
    }

    // 메뉴 막대의 항목마다 한 줄이다. 열 때처럼 글과 켜짐을 먼저 맞춘다.
    //  - `action`이 비어 있지 않으면 적지 않고 그 selector의 켜진 항목을 고른다.
    void dump_menu(const std::string& action)
    {
        for (NSMenuItem* const top in NSApp.mainMenu.itemArray)
        {
            NSMenu* const menu { top.submenu };
            if ([menu.delegate respondsToSelector:@selector(menuNeedsUpdate:)])
                [menu.delegate menuNeedsUpdate:menu];
            [menu update];
            for (NSInteger index { 0 }; index < menu.numberOfItems; ++index)
            {
                NSMenuItem* const item { [menu itemAtIndex:index] };
                const std::string selector { item.action != nullptr ? sel_getName(item.action) : "" };
                if (action.empty() == false)
                {
                    if (selector != action)
                        continue;
                    if (item.enabled)
                        [menu performActionForItemAtIndex:index];
                    return;
                }
                if (item.separatorItem || item.hidden)
                    continue;
                const NSEventModifierFlags flags { item.keyEquivalentModifierMask };
                std::string shortcut {};
                if (item.keyEquivalent.length > 0)
                    shortcut = std::string { (flags & NSEventModifierFlagControl) != 0 ? "control+" : "" } + ((flags & NSEventModifierFlagOption) != 0 ? "option+" : "")
                        + ((flags & NSEventModifierFlagShift) != 0 ? "shift+" : "") + ((flags & NSEventModifierFlagCommand) != 0 ? "cmd+" : "") + (item.keyEquivalent.UTF8String ?: "");
                std::fprintf(stderr, "luil script: menu [%s] \"%s\" key=%s enabled=%d action=%s\n", menu.title.UTF8String ?: "", item.title.UTF8String ?: "", shortcut.c_str(),
                    item.enabled ? 1 : 0, selector.c_str());
            }
        }
        std::fprintf(stderr, "luil script: menu end\n");
    }

    // 창 사각형을 host의 화면 좌표 약속(주 화면 왼쪽 위 원점, 점 × 주 화면 배율)으로 적는다.
    [[nodiscard]] std::string screen_rect_text(const NSRect frame)
    {
        NSArray<NSScreen*>* const screens { [NSScreen screens] };
        const CGFloat scale { screens.count > 0 ? screens[0].backingScaleFactor : 1.0 };
        const CGFloat height { screens.count > 0 ? screens[0].frame.size.height : 0.0 };
        char text[128] {};
        std::snprintf(text, sizeof(text), "%ld %ld %ld %ld", std::lround(NSMinX(frame) * scale), std::lround((height - NSMaxY(frame)) * scale), std::lround(frame.size.width * scale),
            std::lround(frame.size.height * scale));
        return text;
    }

    // 이 앱의 메뉴 막대 상태 항목 단추다 (알림 영역 아이콘). 없으면 nil이다.
    [[nodiscard]] NSStatusBarButton* find_status_button(NSView* const view)
    {
        if (view == nil)
            return nil;
        if ([view isKindOfClass:[NSStatusBarButton class]])
            return (NSStatusBarButton*)view;
        for (NSView* const child in view.subviews)
            if (NSStatusBarButton* const found { find_status_button(child) }; found != nil)
                return found;
        return nil;
    }

    [[nodiscard]] NSStatusBarButton* status_button()
    {
        for (NSWindow* const candidate in NSApp.windows)
            if (NSStatusBarButton* const found { find_status_button(candidate.contentView) }; found != nil && found.window != nil)
                return found;
        return nil;
    }

    // 상태 항목 단추의 화면 사각형이다 (AppKit 점).
    [[nodiscard]] NSRect status_frame(NSStatusBarButton* const button)
    {
        return [button.window convertRectToScreen:[button convertRect:button.bounds toView:nil]];
    }

    [[nodiscard]] NSWindow* popup_panel(const std::string& id)
    {
        for (NSWindow* const candidate in NSApp.windows)
            if ([NSStringFromClass([candidate class]) isEqualToString:@"LuilPopupPanel"] && candidate.visible && std::string { candidate.title.UTF8String ?: "" } == id)
                return candidate;
        return nil;
    }

    // 제목 막대 부속 view 안의 단추들이다.
    void collect_buttons(NSView* const view, std::vector<NSButton*>& buttons)
    {
        if ([view isKindOfClass:[NSButton class]])
            buttons.push_back((NSButton*)view);
        for (NSView* const child in view.subviews)
            collect_buttons(child, buttons);
    }

    void run_line(script_state& state, const std::string& line, double& delay)
    {
        // 겨누던 창이 사라졌으면(보조 창을 닫았다) 주 창으로 돌아온다.
        if (state.view == nil || state.window == nil)
        {
            state.view = state.main_view;
            state.window = state.main_view.window;
        }
        NSWindow* const window { state.window };
        NSView* const view { state.view };
        if (window == nil || view == nil)
            return;
        std::istringstream words { line };
        std::string command {};
        words >> command;
        if (command == "wait")
        {
            words >> delay;
            delay /= 1000.0;
        }
        else if (command == "move")
        {
            double x { 0 };
            double y { 0 };
            words >> x >> y;
            post_mouse(window, view, NSEventTypeMouseMoved, x, y, 0);
        }
        else if (command == "click")
        {
            double x { 0 };
            double y { 0 };
            std::string button {};
            words >> x >> y >> button;
            const bool right { button == "right" };
            post_mouse(window, view, NSEventTypeMouseMoved, x, y, 0);
            post_mouse(window, view, right ? NSEventTypeRightMouseDown : NSEventTypeLeftMouseDown, x, y, 1);
            post_mouse(window, view, right ? NSEventTypeRightMouseUp : NSEventTypeLeftMouseUp, x, y, 1);
        }
        else if (command == "drag")
        {
            double x1 { 0 };
            double y1 { 0 };
            double x2 { 0 };
            double y2 { 0 };
            words >> x1 >> y1 >> x2 >> y2;
            post_mouse(window, view, NSEventTypeLeftMouseDown, x1, y1, 1);
            for (int step { 1 }; step <= 8; ++step)
            {
                const double t { step / 8.0 };
                post_mouse(window, view, NSEventTypeLeftMouseDragged, x1 + (x2 - x1) * t, y1 + (y2 - y1) * t, 0);
            }
            post_mouse(window, view, NSEventTypeLeftMouseUp, x2, y2, 1);
        }
        else if (command == "scroll")
        {
            double x { 0 };
            double y { 0 };
            int lines { 0 };
            words >> x >> y >> lines;
            post_mouse(window, view, NSEventTypeMouseMoved, x, y, 0);
            CGEventRef const wheel { CGEventCreateScrollWheelEvent(nullptr, kCGScrollEventUnitLine, 1, lines) };
            if (wheel != nullptr)
            {
                const NSPoint screen { [window convertPointToScreen:window_point(view, x, y)] };
                CGEventSetLocation(wheel, CGPointMake(screen.x, NSMaxY(window.screen.frame) - screen.y));
                if (NSEvent* const event { [NSEvent eventWithCGEvent:wheel] }; event != nil)
                    [view scrollWheel:event];
                CFRelease(wheel);
            }
        }
        else if (command == "key")
        {
            unsigned code { 0 };
            words >> std::hex >> code >> std::dec;
            NSEventModifierFlags flags { 0 };
            bool hangul { false };
            for (std::string modifier {}; words >> modifier;)
            {
                if (modifier == "cmd")
                    flags |= NSEventModifierFlagCommand;
                else if (modifier == "shift")
                    flags |= NSEventModifierFlagShift;
                else if (modifier == "option")
                    flags |= NSEventModifierFlagOption;
                else if (modifier == "control")
                    flags |= NSEventModifierFlagControl;
                else if (modifier == "caps")
                    flags |= NSEventModifierFlagCapsLock;
                else if (modifier == "hangul")
                    hangul = true;
            }
            NSString* characters { key_characters(static_cast<unsigned short>(code)) };
            // 글자 키면 그 글자를 싣는다 (Command+Shift+G 같은 단축키가 글자로 맞춰진다).
            if (characters.length == 0)
                characters = character_of_key(static_cast<unsigned short>(code));
            // 수정자를 뺀 글자에도 Shift는 남는다 (`charactersIgnoringModifiers`). 소문자를 실으면 AppKit이 Shift+Command+H를 Command+H 항목에 맞춘다.
            NSString* const base { (flags & NSEventModifierFlagShift) != 0 ? [characters uppercaseString] : characters };
            post_key(window, static_cast<unsigned short>(code), characters, hangul ? hangul_of_key(static_cast<unsigned short>(code)) : base, flags);
        }
        else if (command == "type")
        {
            std::string rest {};
            std::getline(words, rest);
            NSString* const text { [[NSString stringWithUTF8String:rest.c_str()] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]] };
            for (NSUInteger index { 0 }; index < text.length; ++index)
            {
                const unichar character { [text characterAtIndex:index] };
                unsigned short code { 0 };
                bool shift { false };
                if (key_for_character(character, code, shift) == false)
                    continue;
                NSString* const value { [NSString stringWithCharacters:&character length:1] };
                post_key(window, code, value, [value lowercaseString], shift ? NSEventModifierFlagShift : 0);
            }
        }
        else if (command == "marked" || command == "commit")
        {
            std::string rest {};
            std::getline(words, rest);
            NSString* const text { [[NSString stringWithUTF8String:rest.c_str()] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]] };
            id<NSTextInputClient> const client { (id<NSTextInputClient>)view };
            if (command == "marked")
                [client setMarkedText:text selectedRange:NSMakeRange(text.length, 0) replacementRange:NSMakeRange(NSNotFound, 0)];
            else
                [client insertText:text replacementRange:NSMakeRange(NSNotFound, 0)];
        }
        else if (command == "snapshot")
        {
            std::string file {};
            std::string surface {};
            words >> file >> surface;
            NSString* const path { [NSString stringWithUTF8String:file.c_str()] };
            if (surface.empty() == false && [view respondsToSelector:@selector(luilSnapshot:surface:)])
                [view performSelector:@selector(luilSnapshot:surface:) withObject:path withObject:[NSString stringWithUTF8String:surface.c_str()]];
            else if ([view respondsToSelector:@selector(luilSnapshot:)])
                [view performSelector:@selector(luilSnapshot:) withObject:path];
        }
        else if (command == "ax")
        {
            // 접근성 계층을 적는다 (역할·이름·값, 깊이 4까지). 앱 안에서 NSAccessibility 질문으로 읽으므로 권한이 없어도 된다.
            const auto dump = [](const auto& self, id const element, const int depth) -> void {
                if (depth > 4 || element == nil)
                    return;
                NSString* const role { [element respondsToSelector:@selector(accessibilityRole)] ? [element accessibilityRole] : @"?" };
                NSString* const label { [element respondsToSelector:@selector(accessibilityLabel)] ? [element accessibilityLabel] : nil };
                id const value { [element respondsToSelector:@selector(accessibilityValue)] ? [element accessibilityValue] : nil };
                // 행이면 차례와 골라짐을 덧붙인다.
                const bool row { [role isEqualToString:NSAccessibilityRowRole] };
                NSString* const extra { row ? [NSString stringWithFormat:@" [row %ld%s]", static_cast<long>([element accessibilityIndex]),
                                                   [element isAccessibilitySelected] ? " selected" : ""]
                                            : @""
                };
                std::fprintf(stderr, "luil ax %*s%s \"%s\" %s%s\n", depth * 2, "", role.UTF8String ?: "", label.UTF8String ?: "",
                    value != nil ? [[value description] UTF8String] : "", extra.UTF8String);
                if ([element respondsToSelector:@selector(accessibilityChildren)])
                    for (id const child in [element accessibilityChildren])
                        self(self, child, depth + 1);
            };
            for (id const child in [window accessibilityChildren])
                dump(dump, child, 0);
            id const focused { [window accessibilityFocusedUIElement] };
            std::fprintf(stderr, "luil ax focused: %s \"%s\"\n", [[focused accessibilityRole] UTF8String] ?: "(none)", [[focused accessibilityLabel] UTF8String] ?: "");
        }
        else if (command == "capture" || command == "record")
        {
            // capture <경로> — 지금 창을 WebP로 남긴다. record <경로> — 녹화를 시작한다. record만 쓰면 멈춘다.
            std::string file {};
            words >> file;
            NSString* const path { [NSString stringWithUTF8String:file.c_str()] };
            if (command == "capture" && [view respondsToSelector:@selector(luilCapture:)])
                [view performSelector:@selector(luilCapture:) withObject:path];
            else if (command == "record" && [view respondsToSelector:@selector(luilRecord:)])
                [view performSelector:@selector(luilRecord:) withObject:path];
        }
        else if (command == "window")
        {
            std::string id {};
            words >> id;
            NSView* target { state.main_view };
            if (id != "main" && [state.main_view respondsToSelector:@selector(luilViewForSurface:)])
                target = [state.main_view performSelector:@selector(luilViewForSurface:) withObject:[NSString stringWithUTF8String:id.c_str()]];
            if (target != nil)
            {
                state.view = target;
                state.window = target.window;
            }
        }
        else if (command == "drop")
        {
            // 파일 하나를 그 자리에 끌어 와 놓는다. view의 끌어 놓기 길(`draggingEntered:` → `performDragOperation:`)을 밟는다.
            double x { 0 };
            double y { 0 };
            std::string rest {};
            words >> x >> y;
            std::getline(words, rest);
            NSString* const path { [[NSString stringWithUTF8String:rest.c_str()] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]] };
            NSPasteboard* const board { [NSPasteboard pasteboardWithUniqueName] };
            [board clearContents];
            [board writeObjects:@[ [NSURL fileURLWithPath:path] ]];
            LuilScriptDragging* const info { [LuilScriptDragging new] };
            info.board = board;
            info.location = window_point(view, x, y);
            id<NSDraggingDestination> const target { (id<NSDraggingDestination>)view };
            const NSDragOperation entered { [target draggingEntered:(id<NSDraggingInfo>)info] };
            const NSDragOperation updated { [target draggingUpdated:(id<NSDraggingInfo>)info] };
            const BOOL dropped { updated != NSDragOperationNone && [target performDragOperation:(id<NSDraggingInfo>)info] };
            if (updated == NSDragOperationNone)
                [target draggingExited:(id<NSDraggingInfo>)info];
            std::fprintf(stderr, "luil script: drop entered=%lu dropped=%d\n", static_cast<unsigned long>(entered), dropped ? 1 : 0);
            [board releaseGlobally];
        }
        else if (command == "sheet")
        {
            // 창에 붙은 sheet를 다룬다. 낱말 없이는 그 종류만 적는다.
            //   sheet cancel | name <저장 이름> | folder <경로>
            std::string action {};
            std::string argument {};
            words >> action;
            std::getline(words, argument);
            NSWindow* const sheet { window.attachedSheet };
            NSString* const value { [[NSString stringWithUTF8String:argument.c_str()] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]] };
            std::fprintf(stderr, "luil script: sheet %s\n", sheet != nil ? NSStringFromClass([sheet class]).UTF8String : "(none)");
            if ([sheet isKindOfClass:[NSSavePanel class]])
            {
                NSSavePanel* const panel { (NSSavePanel*)sheet };
                // 패널은 다른 프로세스가 그린다 (`ok:`가 없다). 고르기는 키(Command+Shift+G로 경로)로 하고, 여기서는 그만두기만 한다.
                if (action == "cancel")
                    [panel cancel:nil];
                else if (action == "name")
                    panel.nameFieldStringValue = value;
                else if (action == "folder")
                    panel.directoryURL = [NSURL fileURLWithPath:value isDirectory:YES];
            }
        }
        else if (command == "doubleclick")
        {
            double x { 0 };
            double y { 0 };
            words >> x >> y;
            post_mouse(window, view, NSEventTypeMouseMoved, x, y, 0);
            for (const NSInteger clicks : { NSInteger { 1 }, NSInteger { 2 } })
            {
                post_mouse(window, view, NSEventTypeLeftMouseDown, x, y, clicks);
                post_mouse(window, view, NSEventTypeLeftMouseUp, x, y, clicks);
            }
        }
        else if (command == "frame")
        {
            const char* const policy { NSApp.activationPolicy == NSApplicationActivationPolicyRegular ? "regular"
                    : NSApp.activationPolicy == NSApplicationActivationPolicyAccessory                ? "accessory"
                                                                                                     : "prohibited"
            };
            const NSWindowCollectionBehavior behavior { window.collectionBehavior };
            std::fprintf(stderr, "luil script: frame %s key=%d main=%d level=%ld all_spaces=%d opaque=%d titled=%d visible=%d active=%d policy=%s miniaturized=%d hidden=%d\n",
                screen_rect_text(window.frame).c_str(), window.keyWindow ? 1 : 0, window.mainWindow ? 1 : 0, static_cast<long>(window.level),
                (behavior & NSWindowCollectionBehaviorCanJoinAllSpaces) != 0 ? 1 : 0, window.opaque ? 1 : 0, (window.styleMask & NSWindowStyleMaskTitled) != 0 ? 1 : 0,
                window.visible ? 1 : 0, NSApp.active ? 1 : 0, policy, window.miniaturized ? 1 : 0, NSApp.hidden ? 1 : 0);
        }
        else if (command == "popups")
        {
            int count { 0 };
            for (NSWindow* const candidate in NSApp.windows)
            {
                if ([NSStringFromClass([candidate class]) isEqualToString:@"LuilPopupPanel"] == NO || candidate.visible == NO)
                    continue;
                ++count;
                std::fprintf(stderr, "luil script: popup %s %s parent=%s key=%d level=%ld\n", candidate.title.UTF8String ?: "", screen_rect_text(candidate.frame).c_str(),
                    candidate.parentWindow != nil ? screen_rect_text(candidate.parentWindow.frame).c_str() : "none", candidate.keyWindow ? 1 : 0, static_cast<long>(candidate.level));
            }
            std::fprintf(stderr, "luil script: popups %d key_window=%s active=%d\n", count, NSApp.keyWindow != nil ? screen_rect_text(NSApp.keyWindow.frame).c_str() : "none",
                NSApp.active ? 1 : 0);
        }
        else if (command == "menu")
        {
            std::string action {};
            words >> action;
            dump_menu(action);
        }
        else if (command == "unhide")
            [NSApp unhide:nil];
        else if (command == "deminiaturize")
            [window deminiaturize:nil];
        else if (command == "tray")
        {
            // 상태 항목의 자리를 적는다. `press`는 마우스 사건 없이 단추를 누르고(VoiceOver의 누름과 같은 길), `click`은 단추
            // 가운데에 실제 마우스 누름·뗌을 상태 항목 창에 넣는다.
            std::string action {};
            words >> action;
            NSStatusBarButton* const button { status_button() };
            if (button == nil)
                std::fprintf(stderr, "luil script: tray none\n");
            else if (action == "press")
                [button performClick:nil];
            else if (action == "click")
            {
                const NSRect bounds { button.bounds };
                for (const NSEventType type : { NSEventTypeLeftMouseDown, NSEventTypeLeftMouseUp })
                    [NSApp postEvent:[NSEvent mouseEventWithType:type
                                                        location:[button convertPoint:NSMakePoint(NSMidX(bounds), NSMidY(bounds)) toView:nil]
                                                   modifierFlags:0
                                                       timestamp:[[NSProcessInfo processInfo] systemUptime]
                                                    windowNumber:button.window.windowNumber
                                                         context:nil
                                                     eventNumber:0
                                                      clickCount:1
                                                        pressure:type == NSEventTypeLeftMouseUp ? 0.0f : 1.0f]
                             atStart:NO];
            }
            else
                std::fprintf(stderr, "luil script: tray %s scale=%.1f\n", screen_rect_text(status_frame(button)).c_str(), button.window.backingScaleFactor);
        }
        else if (command == "scale")
        {
            // 지금 창이 그 배율의 화면으로 옮긴 것처럼 한다 (0이면 실제 배율). 주 창·보조 창(`LuilWindow`)만 답한다.
            double factor { 0.0 };
            words >> factor;
            if ([window respondsToSelector:@selector(luilSimulateBackingScale:)])
            {
                using simulate = void (*)(id, SEL, CGFloat);
                reinterpret_cast<simulate>([window methodForSelector:@selector(luilSimulateBackingScale:)])(window, @selector(luilSimulateBackingScale:), static_cast<CGFloat>(factor));
            }
            std::fprintf(stderr, "luil script: scale %.2f\n", window.backingScaleFactor);
        }
        else if (command == "anchored")
        {
            // popup 판이 상태 항목에 어떻게 붙었는가를 적는다 (popup-system-anchor-design.md). 점 단위다.
            //  - edge: 판이 항목의 아래(`bottom`)·위(`top`)에 섰는가, gap: 항목 변과 판 사이, end: 항목 오른쪽 끝 − 판 오른쪽 끝,
            //    inside: 판이 항목 화면의 작업 영역 안인가, scale: 판의 배율.
            std::string id {};
            words >> id;
            NSStatusBarButton* const button { status_button() };
            NSWindow* const panel { popup_panel(id) };
            if (button == nil || panel == nil)
                std::fprintf(stderr, "luil script: anchored %s missing\n", id.c_str());
            else
            {
                const NSRect item { status_frame(button) };
                const NSRect frame { panel.frame };
                const bool below { NSMaxY(frame) <= NSMinY(item) + 0.5 };
                const bool above { NSMinY(frame) >= NSMaxY(item) - 0.5 };
                const CGFloat gap { below ? NSMinY(item) - NSMaxY(frame) : NSMinY(frame) - NSMaxY(item) };
                NSScreen* const screen { button.window.screen != nil ? button.window.screen : [NSScreen mainScreen] };
                std::fprintf(stderr, "luil script: anchored %s edge=%s gap=%ld end=%ld inside=%d scale=%.1f\n", id.c_str(), below ? "bottom" : (above ? "top" : "overlap"),
                    std::lround(gap), std::lround(NSMaxX(item) - NSMaxX(frame)), NSContainsRect(screen.visibleFrame, frame) ? 1 : 0, panel.backingScaleFactor);
            }
        }
        else if (command == "titlebar")
        {
            std::string key {};
            words >> key;
            std::vector<NSButton*> buttons {};
            // 제목 막대가 없는 창은 부속 view 목록을 물으면 예외를 던진다.
            if ((window.styleMask & NSWindowStyleMaskTitled) != 0)
                for (NSTitlebarAccessoryViewController* const controller in window.titlebarAccessoryViewControllers)
                    collect_buttons(controller.view, buttons);
            for (NSButton* const& button : buttons)
            {
                const std::string identifier { button.identifier.UTF8String ?: "" };
                if (key.empty())
                    std::fprintf(stderr, "luil script: titlebar %s tooltip=\"%s\" name=\"%s\" enabled=%d image=%d\n", identifier.c_str(), button.toolTip.UTF8String ?: "",
                        button.accessibilityLabel.UTF8String ?: "", button.enabled ? 1 : 0, button.image != nil ? 1 : 0);
                else if (identifier == key)
                    [button performClick:nil];
            }
            if (key.empty())
                std::fprintf(stderr, "luil script: titlebar buttons %zu\n", buttons.size());
        }
        else if (command == "tracking")
        {
            for (NSTrackingArea* const area in view.trackingAreas)
                std::fprintf(stderr, "luil script: tracking always=%d active_app=%d\n", (area.options & NSTrackingActiveAlways) != 0 ? 1 : 0,
                    (area.options & NSTrackingActiveInActiveApp) != 0 ? 1 : 0);
        }
        else if (command == "deactivate")
        {
            // 앱이 스스로 뒤로 가는 것만으로는 활성이 남는다. Finder에 활성을 넘긴다 (macOS 14부터는 넘겨 주는 쪽이 먼저 양보한다).
            NSRunningApplication* const finder { [NSRunningApplication runningApplicationsWithBundleIdentifier:@"com.apple.finder"].firstObject };
            if (finder != nil)
            {
                if (@available(macOS 14.0, *))
                    [NSApp yieldActivationToApplication:finder];
                [finder activateWithOptions:0];
            }
            else
                [NSApp deactivate];
        }
        else if (command == "activate")
            [NSApp activateIgnoringOtherApps:YES];
        else if (command == "settle")
        {
            // 앱의 활성 전환은 비동기다 (막 뜬 앱의 첫 활성화, `deactivate`가 Finder에 넘긴 활성). 바라는 상태가 될 때까지 이 줄에
            // 머문다. 기한이 지나도 오지 않으면 그렇다고 적고 넘어간다.
            std::string want {};
            double limit { 0.0 };
            words >> want >> limit;
            const bool reached { (want == "active") == (NSApp.active == YES) };
            const std::chrono::steady_clock::time_point now { std::chrono::steady_clock::now() };
            if (state.settle_until.has_value() == false)
                state.settle_until = now + std::chrono::milliseconds { static_cast<long long>(limit) };
            if (reached == false && now < *state.settle_until)
            {
                --state.next;
                delay = 0.05;
            }
            else
            {
                if (reached == false)
                    std::fprintf(stderr, "luil script: settle %s timed out\n", want.c_str());
                state.settle_until.reset();
            }
        }
        else if (command == "quit")
        {
            // 닫기 단추가 없는 창(테두리 없는 창)은 `performClose:`가 소리만 낸다. 닫기 단추가 하는 일(delegate에 묻기)을 직접 밟는다.
            if ((window.styleMask & NSWindowStyleMaskClosable) != 0)
                [window performClose:nil];
            else if ([window.delegate respondsToSelector:@selector(windowShouldClose:)])
                static_cast<void>([window.delegate windowShouldClose:window]);
        }
    }

    void schedule(const std::shared_ptr<script_state>& state, const double delay)
    {
        // 블록은 C++ 참조를 참조로 잡는다. 값으로 잡히게 지역 사본을 둔다.
        const std::shared_ptr<script_state> held { state };
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, static_cast<std::int64_t>(delay * 1e9)), dispatch_get_main_queue(), ^{
          if (held->next >= held->lines.size())
              return;
          double next_delay { 0.05 };
          run_line(*held, held->lines[held->next++], next_delay);
          schedule(held, next_delay);
        });
    }
}

void luil_run_input_script(NSWindow* const window, NSView* const view)
{
    const char* const path { std::getenv("LUIL_MACOS_INPUT_SCRIPT") };
    if (path == nullptr || *path == '\0')
        return;
    std::ifstream file { path };
    if (file.is_open() == false)
        return;
    auto state { std::make_shared<script_state>() };
    for (std::string line {}; std::getline(file, line);)
    {
        // 저장소의 대본은 CRLF다. 줄 끝의 CR은 명령의 일부가 아니다.
        if (line.empty() == false && line.back() == '\r')
            line.pop_back();
        if (line.empty() == false && line.front() != '#')
            state->lines.push_back(line);
    }
    state->window = window;
    state->view = view;
    state->main_view = view;
    schedule(state, 0.5);
}

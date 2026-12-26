#include "macos/content_container.h"

#include <catch2/catch_test_macros.hpp>

#include <array>

#import <AppKit/AppKit.h>

// 창 내용의 그릇이 웹뷰를 화면 읽기에서만 감추는지 실제 view로 본다 (accessibility-design.md). 창은 세우기만 하고 띄우지 않는다.

// Skia view 자리의 view다. 제 요소 하나를 답한다.
@interface LuilContainerTestContent : NSView
@property(nonatomic, strong) NSAccessibilityElement* element;
@end

@implementation LuilContainerTestContent

- (NSArray*)accessibilityChildren
{
    return @[ self.element ];
}

@end

// 웹뷰 자리의 view다. WKWebView처럼 제가 접근 요소다. 진짜 웹뷰는 짓기만 해도 사용자 폴더에 자료를 남겨 쓰지 않는다.
@interface LuilContainerTestPage : NSView
@end

@implementation LuilContainerTestPage

- (BOOL)isAccessibilityElement
{
    return YES;
}

- (NSAccessibilityRole)accessibilityRole
{
    return NSAccessibilityGroupRole;
}

@end

namespace {
    struct container_fixture
    {
        NSWindow* window { [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 200, 100) styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:YES] };
        LuilContainerView* container { [[LuilContainerView alloc] initWithFrame:NSMakeRect(0, 0, 200, 100)] };
        LuilContainerTestContent* content { [[LuilContainerTestContent alloc] initWithFrame:NSMakeRect(0, 0, 200, 100)] };

        container_fixture()
        {
            window.releasedWhenClosed = NO;
            content.element = [NSAccessibilityElement accessibilityElementWithRole:NSAccessibilityButtonRole frame:NSZeroRect label:@"dialog" parent:content];
            [container addSubview:content];
            window.contentView = container;
        }

        // 그릇의 두 목록과 창의 목록 가운데 그 요소가 든 수다. 그릇은 접근 요소가 아니라 자식이 창의 자식으로 선다.
        [[nodiscard]] int lists_with(id const element) const
        {
            int count { 0 };
            for (NSArray* const list in @[ [container accessibilityChildren], [container accessibilityChildrenInNavigationOrder], [window accessibilityChildren] ])
                if ([list containsObject:element])
                    ++count;
            return count;
        }
    };
}

TEST_CASE("a web view behind a modal leaves the accessibility tree of its window and comes back", "[macos][webview][accessibility]")
{
    @autoreleasepool
    {
        static_cast<void>([NSApplication sharedApplication]);
        const container_fixture fixture {};
        LuilContainerTestPage* const page { [[LuilContainerTestPage alloc] initWithFrame:NSMakeRect(0, 0, 100, 100)] };
        LuilContainerTestPage* const other { [[LuilContainerTestPage alloc] initWithFrame:NSMakeRect(100, 0, 100, 100)] };
        [fixture.container addSubview:page positioned:NSWindowBelow relativeTo:fixture.content];
        [fixture.container addSubview:other];
        CHECK(fixture.lists_with(page) == 3);
        CHECK(fixture.lists_with(other) == 3);
        CHECK(fixture.lists_with(fixture.content.element) == 3);

        const std::array<NSView*, 1> hidden { page };
        [fixture.container luilHideFromAccessibility:hidden];
        CHECK(fixture.lists_with(page) == 0);
        CHECK(fixture.lists_with(other) == 3);
        CHECK(fixture.lists_with(fixture.content.element) == 3);
        // 화면에는 그대로 보인다.
        CHECK(page.hidden == NO);
        // 숨은 view는 감추는 동안에도 읽히지 않는다.
        other.hidden = YES;
        CHECK(fixture.lists_with(other) == 0);
        other.hidden = NO;

        [fixture.container luilHideFromAccessibility:{}];
        CHECK(fixture.lists_with(page) == 3);
    }
}

TEST_CASE("the container does not keep a removed web view alive", "[macos][webview][accessibility]")
{
    static_cast<void>([NSApplication sharedApplication]);
    const container_fixture fixture {};
    __weak NSView* released { nil };
    @autoreleasepool
    {
        NSView* const view { [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 100, 100)] };
        released = view;
        [fixture.container addSubview:view];
        const std::array<NSView*, 1> hidden { view };
        [fixture.container luilHideFromAccessibility:hidden];
        [view removeFromSuperview];
    }
    CHECK((released == nil));
}

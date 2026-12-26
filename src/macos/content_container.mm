#include "macos/content_container.h"

#include <algorithm>
#include <vector>

@implementation LuilContainerView
{
    // 거둔 웹뷰를 붙들지 않게 약하게 쥔다.
    std::vector<__weak NSView*> _hiddenViews;
}

- (BOOL)isFlipped
{
    return YES;
}

- (void)luilHideFromAccessibility:(std::span<NSView* const>)views
{
    const auto same = [](NSView* const left, NSView* const right) { return left == right; };
    if (std::ranges::equal(_hiddenViews, views, same))
        return;
    _hiddenViews.assign(views.begin(), views.end());
    // 이 그릇은 접근 요소가 아니라 자식들이 창의 자식으로 선다. 달라진 것은 그 창이다.
    if (id const parent { NSAccessibilityUnignoredAncestor(self) }; parent != nil)
        NSAccessibilityPostNotification(parent, NSAccessibilityLayoutChangedNotification);
}

- (BOOL)luilHidesFromAccessibility:(NSView*)view
{
    return std::ranges::any_of(_hiddenViews, [view](NSView* const hidden) { return hidden == view; }) ? YES : NO;
}

- (NSArray*)accessibilityChildren
{
    if (_hiddenViews.empty())
        return [super accessibilityChildren];
    NSMutableArray* const shown { [NSMutableArray array] };
    for (NSView* const child in self.subviews)
        if (child.hidden == NO && [self luilHidesFromAccessibility:child] == NO)
            [shown addObject:child];
    return NSAccessibilityUnignoredChildren(shown);
}

// SDK 헤더는 이 목록이 `accessibilityChildren`과 같은 요소를 담아야 한다고 적는다.
- (NSArray<id<NSAccessibilityElement>>*)accessibilityChildrenInNavigationOrder
{
    return _hiddenViews.empty() ? [super accessibilityChildrenInNavigationOrder] : [self accessibilityChildren];
}

@end

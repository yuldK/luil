#pragma once

#import <AppKit/AppKit.h>

#include <span>

// 창 내용의 그릇이다. Skia view와 웹뷰가 형제로 선다. 자식의 자리를 왼쪽 위 원점(물리 픽셀을 배율로 나눈 점)으로 적도록 뒤집는다.
@interface LuilContainerView : NSView
// 화면 읽기에서만 감출 자식들이다. 화면과 눌림은 그대로다. 부를 때마다 통째로 갈아 끼운다.
//  - AppKit에는 view의 가지를 화면 읽기에서만 감추는 값이 없다. `accessibilityHidden`은 앱이 숨었는가이고, 접근 요소가 아니라고
//    하면 그 자식이 위로 올라온다. 그래서 그릇이 답하는 자식 목록에서 뺀다.
//  - 자리 묻기(`accessibilityHitTest:`)는 그릇을 지나지 않는다. 창이 `hitTest:`로 찾은 view에 바로 묻는다. 감출 웹뷰는 modal에
//    덮인 것이라 위층이면 이미 숨었고 아래층이면 구멍이 닫혀 Skia view가 답한다 (`webview_host::passes_through`).
//  - 초점 요소는 첫 응답자를 따른다. 감출 view가 키보드 초점을 쥐고 있으면 부른 쪽이 돌린다.
- (void)luilHideFromAccessibility:(std::span<NSView* const>)views;
@end

# Popup 앵커 표면

`ui_popup::anchor`는 popup의 위치, 소유 관계, DPI, 활성 수명을 결정하는 앵커 표면 id다. 빈 문자열은 주 창이고 `ui_window::id` 또는 같은 frame의 다른 `ui_popup::id`를 가리킨다.

공개 형식은 [ui_popup.h](../include/luil/app/ui_popup.h)의 `ui_popup`, [ui_window.h](../include/luil/app/ui_window.h)의 `ui_window`, [ui_frame.h](../include/luil/app/ui_frame.h)의 `ui_frame`에 있다.

## Popup 선언

```cpp
luil::ui_popup popup {
    .id = u8"font-menu",
    .anchor = u8"inspector",
    .x = menu_x,
    .y = menu_y,
    .width = 280.0f,
    .height = 360.0f,
    .tree = std::make_shared<luil::ui_tree>(std::move(tree)),
    .dismiss = make_popup_dismiss(),
};
```

`x`, `y`, `width`, `height`는 앵커 표면 client 좌표의 논리 픽셀이다. Popup tree는 popup client의 `(0, 0)`에서 시작하는 별도 tree다.

Popup id는 비어 있지 않아야 하며 frame의 popup 사이에서 유일해야 한다. 빈 표면 id는 주 창을 뜻하므로 popup id로 사용할 수 없다. Popup과 보조 창 표면 id는 같은 이름 공간에 들어가므로 서로도 충돌하지 않게 정한다.

## 앵커가 결정하는 것

UI thread는 앵커 표면을 찾아 다음 값을 사용한다.

- 앵커 HWND를 popup owner로 설정한다.
- 앵커 client 원점을 화면 좌표로 바꿔 popup 위치를 계산한다.
- 앵커의 DPI scale로 논리 크기를 물리 크기로 변환한다. 앵커가 다른 배율의 모니터로 옮기면 열린 popup도 새 배율을 따른다. 실제 크기와 배율은 `ui_popup::metrics`가 알린다 ([popup의 실제 크기와 배율](popup-metrics-design.md)).
- popup이 어느 최상위 창의 keyboard focus와 TSF session을 공유하는지 결정한다.
- 표면 이동 때 따라 움직일 popup을 고른다.

따라서 보조 창 안에서 연 메뉴는 보조 창 좌표에 놓이고 그 창 위에 유지된다.

## 생성 조건

다음 조건을 만족할 때만 popup surface를 만든다.

- 비어 있지 않고 고유한 `id`의 popup 선언이 frame에 있다.
- `width`와 `height`가 모두 양수다.
- `anchor`가 가리키는 표면이 존재하며 그 사슬이 주 창이나 보조 창에서 끝난다.

앵커 보조 창과 popup이 같은 frame에 처음 나타나도 UI thread는 표면을 먼저 reconcile한 뒤 popup을 만들 수 있다. 앵커를 찾지 못한 frame에서는 popup을 건너뛰고 다음 frame에서 다시 평가한다.

키 입력은 창이 생기기 전에도 메뉴 tree를 찾을 수 있다. 그래서 host는 입력 표면을 게시할 때도 같은 사슬 규칙을 적용한다. 크기가 없는 popup이나 앵커가 빠진 popup과 그 자식은 방향키와 Enter를 받지 않는다. 다음 frame에서 다시 배치할 수 있게 되면 입력 대상에도 돌아온다. 이 판정은 frame의 선언을 기준으로 하며 OS의 창 생성 성공 여부를 기다리지 않는다.

## Reconcile 규칙

UI thread는 현재 popup surface와 frame의 `ui_popup` 목록을 id로 비교한다.

- 새 id는 생성한다.
- 사라진 id나 크기가 0 이하인 popup은 파괴한다.
- 같은 id와 같은 anchor는 위치, 크기, tree, dismiss 설정을 갱신한다.
- 같은 id의 anchor가 바뀌면 기존 창을 파괴하고 새 owner로 다시 만든다.

Win32 owner는 창 생성 후 안전하게 교체하는 상태로 취급하지 않으므로 anchor 변경을 재생성 경계로 삼는다.

각 popup은 Win32 owner 관계로 앵커 창 위에 유지된다. Frame의 배열 순서는 기존 popup HWND 사이의 Z-order를 다시 정하지 않으므로, 서로 겹치는 popup의 앞뒤 관계를 배열 재정렬에 의존해서는 안 된다.

## 위치와 작업 영역

논리 좌표는 앵커의 DPI로 변환하고 `ClientToScreen`으로 화면 좌표에 옮긴다. 최종 창 사각형은 가장 가까운 모니터 작업 영역에 맞게 조정한다.

Popup이 모니터 경계를 넘어도 앱 모델의 `x`와 `y`는 바꾸지 않는다. 화면 배치와 모니터 정보는 UI thread의 책임이다.

## 앵커 이동과 수명

최상위 표면이 움직이면 UI thread는 모든 popup에 `surface_moved` dismiss reason을 알린다. Factory가 빈 action을 반환해 남은 popup 가운데, 움직인 표면에 앵커된 것만 새 화면 위치로 옮긴다. 다른 창에 붙은 popup의 위치는 바꾸지 않는다.

앵커 표면이 파괴되면 해당 popup surface도 제거된다. 앱은 보조 창을 frame에서 제거할 때 그 창의 popup도 함께 제거하는 것이 좋다. 남은 선언은 앵커가 없으므로 다시 생성되지 않는다.

Popup은 앵커의 활성화 상태를 공유하지만 닫힘 여부는 `dismiss` factory가 결정한다. 표면 이동, 크기 변경, 활성 전환 같은 reason에서 빈 action을 반환하면 popup을 유지할 수 있다.

## 반드시 유지할 불변식

- Popup 위치는 앵커 client 기준 논리 픽셀이다.
- Popup id는 비어 있지 않고 surface 이름 공간에서 고유하다.
- Owner, 좌표 변환, DPI, TSF는 같은 anchor 값에서 나온다.
- 존재하지 않는 anchor에는 popup을 만들지 않는다.
- Anchor 변경은 같은 HWND 이동이 아니라 popup 재생성이다.
- 표면 이동 뒤 위치 갱신은 그 표면에 붙은 popup에만 적용한다.
- Popup tree 좌표계는 popup client 원점에서 시작한다.

## 검증 지침

[popup_reconcile_tests.cpp](../tests/popup_reconcile_tests.cpp)는 생성, 이동, 파괴, anchor 변경, 0 크기를 검증한다. [window_position_tests.cpp](../tests/window_position_tests.cpp)와 Win32 surface test는 DPI 변환과 작업 영역 조정을 확인한다.

Reconcile 구현은 [popup_reconcile.cpp](../src/host/popup_reconcile.cpp), 실제 표면은 [popup_surface.cpp](../src/win32/popup_surface.cpp), frame과의 대조와 화면 자리는 [application_window_popups.cpp](../src/win32/application_window_popups.cpp)에 있다.

## 팝업 사슬과 하위 메뉴

`ui_popup::anchor`는 같은 frame의 다른 popup id도 받는다. 자리와 배율은 부모 기준이며,
부모부터 만드는 순서는 라이브러리가 정한다. 없는 앵커·순환·중복 id는 만들지 않는다.
부모를 다시 만들면 자식도 다시 만들고 부모가 사라질 때 자식에 `anchor_closed` 계기를 보낸다.
자식 클릭은 바깥 클릭이 아니며, 오른쪽 공간이 부족하면 부모 왼쪽에 놓고 작업 영역 안으로 다듬는다.
TSF는 최상위 창의 session이 사슬 끝의 문서를 읽는다. Android는 같은 사슬을 overlay로 편다.

메뉴 항목의 `children`은 자식 항목이다. `open_submenu`·`close_submenu`는 앱의 열림 경로를
바꾸는 메시지다. 자식 메뉴의 `depth`, `parent_surface`, `anchor_key`를 함께 넘긴다.
오른쪽·Enter는 자식을 열고 왼쪽·Esc는 한 단계만 닫는다. 기존 메뉴의 깊이는 0이다.
`opened_key`는 부모가 현재 연 항목이다. hover는 기본 300ms를 기다리며, 이미 열린 자식으로
움직이는 동안에는 멎기 전까지 형제 메뉴로 바꾸지 않는다. 형제 항목 위에서 움직이면 시계를 다시
세고, 지연을 넘겨 멎어야 발화한다. 자식이 있는 형제는 제 자식을 열고(`open_submenu`), 잎·비활성
형제는 열린 자식을 닫는다. 닫음은 열린 자식 메뉴의 `close_submenu`다 — 왼쪽·Esc가 부르는 그
메시지라 깊이가 몇이든 한 단계만 닫는다. 그 전에 자식 표면에 닿으면 아무것도 내지 않는다.
기본 입력 초점은 앵커 창에 남고 메뉴 강조가 부모 항목으로 돌아간다. hover가 닫았으면 앵커 항목에
강조를 세우지 않는다 — 포인터가 선 형제가 hover로 강조되어, 둘을 다 세우면 두 줄이 강조된다.

키보드(오른쪽·Enter)로 연 자식은 첫 활성 항목을 강조한 채 서고, hover로 연 자식은 강조 없이
서서 첫 아래 키가 첫 항목에 선다. 사슬이 짧아지면 무엇이 닫았든(왼쪽, 플랫폼이 삼킨 Esc,
앵커 닫힘) controller가 적어 둔 `anchor_key`·`parent_surface`로 강조를 부모 항목에 되돌린다.
자식을 연 부모 항목은 강조로 그리고 보조 기술에 펼침 상태(`expanded`)를 알린다.

`commands.h`의 명령표는 순수 값이다. `match_command`는 앱의 마지막 `on_key` 단계에서 부르고,
실행은 앱이 한다. focused는 window로 물러설 수 있고 modal은 window로 물러서지 않는다.
`checkable`은 꺼진 체크 명령을 표시하는 데 쓴다.

## 시스템 항목 앵커

`ui_popup::system_anchor`가 있으면 popup은 창이 아니라 알림 영역 아이콘 같은 시스템 항목에 붙고 `anchor`·`x`·`y`를 쓰지 않는다.
자리는 항목의 화면 사각형과 변·맞춤·간격으로 정하고, 주 창이 숨어도 선다. 이 문서의 규칙은 그런 popup에 붙은 하위 popup에 그대로다
([popup-system-anchor-design.md](popup-system-anchor-design.md)). `system_anchor`가 없는 popup의 동작은 바뀌지 않는다.

## 메뉴 막대의 메뉴

막대 항목의 메뉴도 이 문서의 popup 하나다. `make_menu_bar_popup`([menu_popup.h](../include/luil/app/menu_popup.h))이
열린 항목(`menu_bar_state::current`)의 자리를 `popup.below`(`field_popup_anchor`)에 넣고 간격을 0으로 둬 메뉴가
항목 바로 아래에 붙는다. `anchor`는 막대가 선 표면이고 `limit`은 그 표면의 client 사각형(물리 픽셀)이라, 아래가
모자라면 필드 popup처럼 위로 뒤집는다. ←/→로 이웃 메뉴로 옮기면 앱이 다음 frame에 다른 항목 아래의 popup을
싣는다. 하위 메뉴는 위의 사슬 규칙 그대로이고, Esc는 메뉴만 닫고 막대는 선 채 남긴다([menu-bar-design.md](menu-bar-design.md)).

# 긴 메뉴의 높이 상한과 흘리기

항목이 많은 메뉴(최근 항목, 하위 폴더 목록, 긴 드롭다운)가 화면보다 길어도 안쪽에서 흐르며 화면 안에 서는 규칙이다. API는 [menu_element.h](../include/luil/ui/menu_element.h)의 `menu_config` 끝 네 칸과 [menu_popup.h](../include/luil/app/menu_popup.h)의 `menu_popup_config::fit_to_limit`이다.

## 설정

```cpp
luil::menu_config menu {};
menu.items = recent_items();
menu.maximum_height = 360.0f;               // 논리 픽셀, 0이면 제한 없음
menu.scroll_offset = state.recent_scroll;   // 앱 상태
menu.scroll = [](float delta) { return luil::make_app_action(scroll_recent { delta }); };
menu.scroll_to_percent = [](float percent) { return luil::make_app_action(scroll_recent_to { percent }); };
```

- `maximum_height`가 0(기본)이면 지금과 같다. 높이는 항목 수로만 정해지고 기존 배치·raster가 그대로다.
- 흘린 양은 다른 흘리는 창처럼 **앱 상태**다. 게시된 tree는 그 값으로 배치되어 hit test와 그림이 같은 자리를 본다. 앱은 `scroll`의 변화량을 더하고 `menu_element::maximum_scroll_for(config)`로 [0, 끝]에 다듬는다. 다듬지 않아도 `arrange`가 다듬지만 상태가 범위 밖으로 쌓이면 되돌아올 때 그만큼 늦다.
- `scroll`이 없으면 넘치는 메뉴도 흐르지 않고 아래가 잘린다. 상한을 둔 앱은 이것을 함께 준다.

## 치수

- `height_for(config)`는 상한을 반영한다 (`min(내용, maximum_height)`). popup 크기는 지금처럼 이 값이다.
- `content_height_for(config)`는 상한 없는 전체 높이다 (둘레 여백 포함).
- `maximum_scroll_for(config)`는 둘의 차다. 넘치지 않으면 0이다.
- `arrange`는 실제로 받은 창 높이로 다시 잰다. 다듬은 값은 `scroll_offset()`·`maximum_scroll()`로 읽는다.

## 흐르는 메뉴의 동작

- 둘레 여백도 항목과 함께 흐른다. 맨 위·맨 아래에 서면 여백이 그대로 보인다.
- 넘치면 메뉴가 자식을 자른다 (`clip_children`). 창 밖 항목은 그려지지도 눌리지도 않는다. 구분선도 같은 창 안에서만 그린다.
- 구분선과 하위 메뉴 자리는 항목의 배치된 자리에서 계산하므로 흐른 만큼 함께 옮겨 간다.
- 메뉴가 `scroll_source`를 스스로 세운다. 휠·터치 끌기가 앱의 휠 표 없이 `scroll`로 간다 (`route_wheel`의 표 없는 짝). 키보드 정책만 구현해도 같다. 앱이 `on_wheel`을 직접 구현해 빈 목록을 반환하면 휠을 소비한 것으로 본다.
- 오른쪽 둘레 여백 안에 얇은 막대(폭 3)로 지금 자리를 보인다. 누르지 않는 표시다.

## 강조 따라가기

↑↓·접근 키가 강조를 이 메뉴 안에서 옮기면 controller가 그 항목을 창 안으로 들이는 `scroll` 메시지를 함께 낸다 (`route_reveal`, [focus-reveal-design.md](focus-reveal-design.md)). 창은 둘레 여백 안이라 첫 항목을 들이면 흘린 양이 꼭 0이고 마지막 항목을 들이면 끝이다. 이미 보이는 항목이면 메시지가 없다. 흐르지 않는 메뉴는 지금처럼 빈 답이다. 포인터 hover는 보이는 항목 위에서만 일어나므로 따라가지 않는다.

휠로 강조를 창 밖까지 흘리거나 키보드로 연 메뉴의 첫 활성 항목이 창 밖에 있으면, 처음 누른 Enter나 하위 메뉴 열기 키는 항목을 보이게 하는 메시지만 낸다. 기본 항목과 접근 키도 같다. 앱이 새 배치를 게시해 항목이 보인 뒤 다시 눌러야 명령을 실행한다. 스크롤을 처리할 수 없어 항목이 계속 가려져 있으면 실행하지 않는다.

## popup을 화면 안에 놓기

`menu_popup_config::fit_to_limit`이 참이고 `below`(닫힌 필드·막대 항목 아래 놓기)가 있으면 `make_menu_popup`이 상한을 스스로 정한다.

- 메뉴가 앵커 아래에도 위에도 다 들지 않을 때만 정한다. 더 넓은 쪽의 높이(논리 픽셀로 내림)가 상한이다. `place_field_popup`이 그쪽을 고르므로 메뉴는 `limit` 안에 서고 앵커를 덮지 않는다.
- 적어도 항목 한 줄과 둘레 여백만큼은 높다.
- 앱이 `maximum_height`를 이미 주었으면 그대로 둔다.
- 이렇게 정한 상한은 popup이 든 메뉴에만 적히고 앱이 쥔 `menu_config`에는 없다. 앱의 config로 부른 `maximum_scroll_for`는 0이라 그것으로 다듬으면 흘린 양이 0에 묶인다. 흘린 양의 끝은 돌려받은 popup의 tree 뿌리(`menu_element`)에서 `maximum_scroll()`로 읽는다.
- 기본은 거짓이다. 그때는 지금처럼 아래에 두어 host가 민다.

## 접근성

`scroll_to_percent`가 있으면 메뉴는 메뉴(`menu`)로 읽히면서 UIA Scroll 패턴도 낸다. 세로 백분율은 다듬은 흘린 양에서 재고 100은 끝이다. 넘치지 않으면 세로로 흘리지 않는 창이다 (`scroll_area_element`와 같은 규칙). `SetScrollPercent`는 `scroll_to_percent`로 간다.

## 시험

`tests/menu_scroll_tests.cpp`(`[menu-scroll]`)가 치수, 배율 1·1.5·2의 배치와 자르기, ↑↓ 따라가기, 휠, `fit_to_limit`의 자리(배율 1·1.5·2), 접근 정보, 막대 raster를 본다. `tests/uia_provider_tests.cpp`가 메뉴의 Scroll 패턴을 본다.

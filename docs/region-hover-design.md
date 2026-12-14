# 요소 안 칸의 hover와 tooltip

트리맵·히트맵·달력 격자·타임라인처럼 칸이 많은 요소가 칸마다 자식 요소를 짓지 않고도 칸 단위로 hover와 tooltip을 낸다.

## API

- `ui_element::set_regions(true)`: 이 요소는 칸으로 나뉜다. 켜면 요소가 hit가 된다 (tooltip이 있는 요소와 같다).
- `virtual std::optional<ui_region> ui_element::region_at(float x, float y) const`: 그 자리(표면 좌표, 물리 픽셀)의 칸이다. 칸이 아닌 자리는 nullopt다. `set_regions(true)`인 요소에만 묻는다 — 모든 요소에 가상 호출을 더하지 않는다.
- `ui_region`: `key`(요소 안에서 칸을 가른다), `bounds`(tooltip이 붙는 자리, 비면 요소의 자리), `tooltip`(비면 요소의 tooltip).
- `interaction_snapshot::hovered_region`: 포인터 아래의 칸이다. 요소는 그리기에서 이 키로 칸의 hover를 그린다.

## 규칙

- 칸 키가 바뀌면 hover가 새로 시작한다. 칸마다 자식 요소가 있을 때 요소가 바뀐 것과 같다 — tooltip 시계가 다시 서고, 뜬 상자는 거두어지며, 상자 자리(`hover_point`)도 새 칸의 것이다. 같은 칸 안의 이동은 같은 요소 안의 이동과 같다.
- 포인터가 머문 채 화면이 다시 지어져 칸이 바뀐 것은 시계를 세우지 않는다 (요소 hover와 같은 규칙).
- 칸의 글이 있으면 요소의 tooltip(문자열·커스텀 내용)보다 앞선다. 더 좁은 자리의 설명이다. 상자는 칸의 자리(요소의 보이는 자리와 겹친 몫)에 붙는다.
- 칸의 글이 비면 요소의 tooltip이고, 그것도 없으면 tooltip이 없다. 칸의 글이 보일 때는 요소의 커스텀 상자가 클릭·휠을 받지 않는다. 설명 없는 칸에서 커스텀 상자를 연 뒤 이웃 칸으로 옮기면 상자를 거두고 새 칸부터 지연을 다시 잰다.
- 누름을 통과시키는 tooltip 칸(`set_tooltip_passthrough`)이 자리의 tooltip을 쥐면 그것이 이긴다. 그때 칸은 묻지 않는다.
- 누름·두 번 누름·우클릭은 요소의 것이다. 어느 칸인지는 액션 문맥의 좌표로 앱이 `region_at`과 같은 계산으로 안다.

## 범위 밖

- **보조 기술의 칸 항목.** 칸은 아직 요소 하나로 읽힌다. UIA·AX가 칸을 항목으로 읽으려면 provider가 요소 없는 가상 fragment를 지어야 한다 — 이름·자리·부모·형제 이동·RuntimeId를 칸 키에서 내고, 포인터·초점 hit도 칸까지 내려가야 한다. `access_item_model`은 지은 행과 같은 id를 전제한 선택 container의 모델이라 그대로 쓸 수 없다. 플랫폼 provider 셋(Windows·macOS·Android)을 함께 바꿔야 하는 일이라 따로 다룬다. 그 전까지 칸 정보가 필요한 앱은 요소의 접근 이름·값으로 요약하거나, 키보드 커서 칸을 `live_region`으로 알린다.
- 키보드로 칸을 옮기는 일은 요소의 키 처리기 몫이다.

## 검증

[region_hover_tests.cpp](../tests/region_hover_tests.cpp)
- 칸 1,000개 격자 요소 하나와 칸마다 자식 요소를 지은 격자를 같은 포인터 이동(같은 칸 안, 옆 칸, 설명 없는 칸, 지연 뒤 머무름, 격자 밖, 다시 안)에 놓고, 배율 1·2에서 칸·tooltip 대상과 글·hover 시각·상자 자리·다음 frame 시각이 같은지 견준다.
- 칸이 바뀌면 hover가 새로 시작하고 칸의 글·자리가 실리는지, 격자를 떠나면 칸이 비는지.
- 칸을 켜지 않은 요소는 `region_at`이 있어도 묻지 않고 hover가 그대로인지.

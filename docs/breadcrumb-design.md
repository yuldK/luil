# 경로 조각 막대와 앞쪽 말줄임

파일 관리자의 주소 막대는 경로를 조각으로 늘어놓고, 조각마다 아래 단계를 여는 꺾쇠를 두며, 폭이 모자라면 앞쪽 조각을 "…" 메뉴로 접는다. 긴 경로 한 줄은 앞을 줄여 파일 이름을 남긴다. 앱이 이 막대와 앞쪽 말줄임 캐시를 직접 만들지 않도록 `breadcrumb_element`와 `text_elide::start`를 둔다.

공개 형식은 [breadcrumb_element.h](../include/luil/ui/breadcrumb_element.h), [label_element.h](../include/luil/ui/label_element.h)의 `text_elide::start`, [draw_primitives.h](../include/luil/ui/draw_primitives.h)의 `elide_text_start`다.

## 막대

```cpp
luil::breadcrumb_config path {};
path.owner = u8"address";
path.segments = { { u8"c", u8"C:", true }, { u8"users", u8"Users", true }, { u8"docs", u8"Documents", false } };
path.navigate = [](const std::u8string& key) { return luil::make_app_action(go_intent { key }); };
path.open_children = [](const std::u8string& key, const luil::ui_action_context& at) { return luil::make_app_action(children_menu_intent { key, at.x, at.y }); };
path.open_collapsed = [](const std::vector<std::u8string>& keys, const luil::ui_action_context& at) { return luil::make_app_action(collapsed_menu_intent { keys }); };
path.name = u8"경로";
path.current_label = u8"현재 위치";
```

- 조각은 맨 위에서 지금 자리까지이고 마지막이 지금 자리다. 지금 자리는 진한 글, 지나온 조각은 흐린 글이며, 지나온 조각은 누르면 그 키로 간다(`navigate` — 왼쪽 누름·Enter·Space). 지금 자리는 누를 것이 없다.
- `has_children`인 조각 뒤에는 꺾쇠 단추가 서고, 누르면 `open_children`이다. 앱이 그 조각의 아래 단계를 메뉴(popup)로 연다. 앵커가 필요하면 `breadcrumb_chevron_id`로 그 단추를 찾는다. 아래 단계가 없는 조각 사이에는 누를 수 없는 흐린 꺾쇠만 긋는다.
- 가운데 버튼(`middle_click` — 새 탭에서 열기)과 오른쪽 버튼(`context_menu`)은 앱이 주면 받는다.

### 접기

**폭이 모자라면 앞에서부터 접는다.** 앞쪽 조각들을 "…" 단추 하나로 바꾸고, 그 단추가 접힌 조각의 키를 앞에서부터 `open_collapsed`로 낸다. 앱은 그 키로 메뉴를 연다.

- `open_collapsed`가 비면 단추를 세우지 않고 같은 자리에 "…" 글리프만 긋는다. 눌러도 아무 일이 없는 단추는 고장으로 보이고, 초점이 설 까닭도 없다. 접는 수와 폭은 단추가 있을 때와 같다.
- 접을 수는 배치가 정한다(`collapsed_count`) — 들어가는 가장 작은 수다. 같은 설정이라도 폭이 바뀌면 다시 접는다.
- 지금 자리는 끝까지 남는다. 그마저 들어가지 않으면 그 글의 끝을 줄인다.
- 조각 하나를 접어도 "…" 단추가 같은 폭을 차지해 줄지 않으면 그다음 수로 간다. 폭이 줄지 않는 접기는 하지 않는다.
- **앞 조각 고정**(`pinned_leading`): 앞에서 그만큼의 조각(작업 공간·드라이브)은 접지 않는다. 접기는 그 다음 조각부터이고 "…" 단추는 고정 조각 바로 뒤에 선다 — "C: › … › docs › report". `collapsed_count`와 `open_collapsed`가 내는 키는 고정 조각을 세지 않는다. 고정 조각과 지금 자리마저 들지 않으면 지금처럼 끝 글을 줄인다.
- **접힌 폭**(`width_for`): 그 폭에서 접은 막대가 실제로 쓰는 폭이다. `preferred_size`도 받은 폭에서 이 값을 답한다(폭 제한이 없으면 접지 않은 폭). 그래서 막대를 맞춤 항목으로 담고 `stack_item::shrink`를 켜면, 옆의 단추·검색 칸과 자리를 나눌 때 막대가 접힌 폭에 서고 남는 자리는 다른 항목이 쓴다. 막대를 유연 항목으로 담아 늘 남는 자리를 다 차지하게 할 필요가 없다.

```cpp
path.pinned_leading = 1;   // 드라이브는 접지 않는다
row->add(std::make_unique<luil::breadcrumb_element>(path), luil::stack_item { .minimum = 120.0f, .fit = true, .shrink = true });
row->add(std::move(search), luil::stack_item { .length = 200.0f });
```

### 글리프와 지금 자리 칩

- 조각은 글 앞에 글리프(`glyph`, codicon 코드포인트)를 둘 수 있다 — 집·드라이브·폴더. 폭·접힘·누르는 자리가 그만큼 넓다. 글리프는 접근 이름에 넣지 않는다.
- 글리프만 있고 라벨이 빈 조각("홈")은 `access_name`으로 읽을 이름을 준다. 비면 `label`이다.
- `current_background`는 지금 자리 뒤에 늘 칠하는 바탕 칩의 색이다. 모양은 지나온 조각의 hover 바탕과 같은 모서리이고, 역할·이름·hover는 그대로다. 팔레트를 받으므로 고대비 팔레트에서는 그 역할 색을 고른다. 비면 바탕이 없다.

### 키보드와 보조 기술

- 막대는 Tab의 한 자리다(`focus_group` 가로). ←/→가 "…"·조각·꺾쇠 사이를 돈다. 지금 자리도 그 차례에 서서 이름을 읽는다.
- 막대는 이름 있는 `access_role::navigation`이다. UIA에서는 Group에 navigation 랜드마크(`UIA_NavigationLandmarkTypeId`)를 단다 — 화면 읽기 프로그램의 랜드마크 이동으로 닿는다.
- 조각은 링크다. 지금 자리는 이름 뒤에 `current_label`을 붙인다("Documents · 현재 위치" — 앱 화면 규칙의 "접근성 이름에는 상태를 함께 쓴다").
- 꺾쇠의 이름·tooltip은 "조각 · `children_label`", "…" 단추는 `collapsed_label`이다. 글은 앱의 언어로 준다.
- `collapsed_label`이 비면 "…" 단추의 접근 이름은 접힌 조각의 이름을 " › "로 이은 글이다. 글리프뿐인 단추가 이름 없이 서지 않고, 라이브러리 문자열을 더하지 않아도 앱의 언어로 읽힌다. tooltip은 세우지 않는다.

## 앞쪽 말줄임

`text_elide::start`(label·표 칸)와 `elide_text_start`는 끝을 남기고 앞을 `…`로 줄인다 — "…ments\report.txt". 경로에서 파일 이름이 가장 중요할 때다. 자르는 자리는 글자소 경계다.

## 검증

- `tests/breadcrumb_tests.cpp`: 폭에 따른 접기 수(줄지 않는 접기를 건너뜀, 지금 자리만 남김), 숨은 조각과 "…" 단추가 내는 접힌 키, 조각·꺾쇠의 메시지, 지금 자리의 이름·누를 것 없음, navigation 역할과 가로 묶음, 앞쪽 말줄임의 끝 보존과 글자소 경계, `open_collapsed`가 빈 막대에 단추가 서지 않는 것, `collapsed_label`이 빈 단추의 접근 이름.
- `tests/breadcrumb_detail_tests.cpp`: 고정 조각이 접히지 않고 "…" 단추가 그 뒤에 서는 것, 접힌 키가 고정 조각을 빼는 것, `width_for`·`preferred_size`의 접힌 폭, 줄어드는 맞춤 항목 안에서 막대가 접힌 폭에 서는 것, 글리프의 폭과 접근 이름, 지금 자리 칩의 칠.
- `tests/palette_role_raster_tests.cpp`: 단추가 없는 접은 자리에도 말줄임 글리프가 칠해지는 것.
- `tests/uia_provider_tests.cpp`: navigation 역할의 Group과 랜드마크.
- 데모 "버튼과 컨트롤" 페이지의 경로 막대(창 폭을 줄이면 앞부터 접힌다).

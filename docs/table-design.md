# 표

`table_config::rows.shared_items`에 불변 행 벡터를 넘기면 표가 그 모델을 공유한다. 행을 바꾸려면 새 벡터를 다음 frame에 싣는다. 기존 tree의 행과 셀은 원래 모델을 계속 본다.

`table_element`는 열 머리글이 있고 행을 고를 수 있는 표다. Qt의 `QTreeView`와 `QHeaderView`, WPF의 `DataGrid`에 해당하는 컴포넌트다.

정의는 [table_element.h](../include/luil/ui/table_element.h)에 있다.

## 왜 가상 목록 위에 짓는가

행을 다루는 일은 이미 [가상 목록](virtual-list-design.md)이 한다. 가상화, 단일·다중 선택과 키보드 범위 선택([키보드 선택 규칙](keyboard-selection-design.md)), 커서, 글자 탐색, 더블 클릭, 컨텍스트 메뉴, 끌어 옮기기, 선택 읽기가 모두 그렇다. 표가 그것을 다시 짜면 같은 규칙이 두 벌이 되고, 한쪽이 반드시 틀린다.

그래서 표의 본문은 가상 목록 그대로이고(`table_config::rows`), 표가 더하는 것은 **열**이다.

| 표가 더하는 것 | 앱이 갖는 것 |
| --- | --- |
| 머리글과 본문의 열 경계를 같은 계산(`table_column_spans`)에서 낸다 | 열 목록·폭·정렬 표시 |
| 가로 스크롤 값 하나로 머리글과 본문을 함께 민다 | `scroll_x` |
| 열 경계 끌기를 폭 변화량으로 바꾸고, 최소 폭 아래 몫을 잘라 낸다 | 폭 적용과 저장(`resize_column_end`에서) |
| 머리글 누름을 정렬 요청으로 바꾼다 | 정렬 실행, 정렬 표시 갱신 |
| 칸 글 한 줄을 그리고 끝 정렬을 지킨다 | 칸 글(`cell_text`) 또는 칸 element(`build_cell`) |
| 본문을 DataGrid, 행을 DataItem, 머리글 칸을 HeaderItem으로 읽힌다 | 열 이름(`header`)과 행 이름(`label`) |

## 열과 가로 자리

열의 가로 자리는 폭의 누적 합이다. 머리글 칸, 경계 손잡이, 행 안의 칸이 모두 `table_column_spans`의 같은 값에 `scroll_x`를 빼고 배율을 곱해 앉는다. 그래서 어느 배율에서나 머리글과 본문의 열 경계가 물리 픽셀까지 같다.

이름·설명처럼 표 폭을 따라 늘고 줄어야 하는 열은 `table_column::weight`를 준다 (0이면 지금의 고정 폭).

- 비율 열은 가로 창(세로 막대를 뺀 본문의 폭)에서 고정 폭 열을 뺀 나머지를 `weight` 비율로 나눠 갖는다. `min_width` 밑으로는 줄지 않는다 — 몫이 모자란 열은 최소 폭에 묶고 남은 열끼리 다시 나눈다 (`table_column_widths`).
- 표가 배치에서 창 폭으로 재므로 표 폭이 바뀐 frame에 같이 따라간다. 앱이 표 폭을 알 필요가 없다.
- 비율 열의 오른쪽 경계는 물리 픽셀에 맞춘다. 머리글과 본문은 같은 자리표(`spans`)를 써서 어느 배율에서나 경계가 같다.
- 최소 폭의 합이 나머지보다 크면 최소 폭으로 서고 가로로 넘친다 (가로 막대·고정 열은 고정 폭과 같다).
- 세로 막대가 서는지를 먼저 정하고 잰다. 가로 막대 때문에 세로 막대가 뒤늦게 서면 줄어든 창으로 다시 잰다.
- 경계를 끌면 `resize_column`이 지금 차지한 폭 기준의 변화량을 알리고, 손잡이의 보조 기술 값도 차지한 폭이다. 그 열을 고정 폭으로 바꿀지는 앱이 정한다.

`scroll_x`는 범위 밖이면 `arrange`가 다듬는다. 내용 폭(열 폭의 합)이 창보다 좁으면 0이다. 가로 창은 세로 막대를 뺀 본문의 폭이라, 끝까지 흘리면 마지막 열의 끝이 세로 막대 앞에 선다.

앞 열 몇 개는 가로 스크롤에서 제자리에 세울 수 있다 (`table_config::frozen_columns`). 나머지 열만 `scroll_x`를 따라 흐르고 머리글과 본문이 같은 경계를 쓴다. 스크롤 값과 범위, 가로 막대는 고정 유무와 상관없이 같다. 규칙과 결정은 [고정 열](frozen-columns-design.md)에 있다.

정렬 방향은 머리글 칸 끝의 글리프로 보인다. 기본은 위·아래 화살표(codicon `arrow-up`·`arrow-down`)이고,
`table_config::sort_glyphs`로 꺾쇠(`chevron-up`·`chevron-down`)나 삼각형처럼 디자인 체계의 모양을 고른다. 0인 쪽은 기본
화살표다(`table_sort_glyph`). 자리(여백 안쪽 끝의 14 칸)·크기·색(`primary_foreground`, 고대비에서도 같은 규약)은 바뀌지 않는다.

머리글 칸 사이의 세로 구분선은 `table_config::header_separators`가 정한다. 기본(`all`)은 모든 칸의 오른쪽이다. `resizable_only`는 끌 수 있는 경계(열이 `resizable`이고 표에 `resize_column`이 있다)에만 그어 선이 "여기를 끌 수 있다"는 뜻만 갖게 하고, `none`은 머리글 아래 가로선 하나로 끝나는 모양이다. 선은 모양일 뿐이라 어느 값에서도 손잡이의 끌기·커서·접근성은 그대로다.

`scroll_horizontal`이 있으면 열이 창보다 넓을 때 표 아래에 가로 막대가 선다 (`horizontal_bar`, 기본 `automatic`).

- 막대가 서면 그 높이만큼 본문의 창이 준다. 마지막 행이 막대 밑에 숨지 않는다.
- 두 막대는 서로의 자리를 줄인다. 가로 막대가 창을 낮춰 행이 넘치면 세로 막대가 서고, 그만큼 가로 창이 다시 준다. 본문은 높이가 있는 첫 배치에서 행을 지으므로 표는 본문을 배치하기 전에 둘을 함께 정한다.
- 세로 막대가 서 있으면 가로 막대는 그 폭만큼 짧게 서서 구석을 비운다.
- 끌기·클릭·키는 `scroll_horizontal`(변화량)이고, 보조 기술의 값 설정은 `scroll_horizontal_to`(절대 자리)다. 없으면 막대의 값이 읽기 전용으로 선다.
- 막대는 Tab의 자리가 아니다. 본문이 이미 ←·→를 가진 자리다.

## 입력

| 입력 | 표가 내는 것 |
| --- | --- |
| 머리글 칸 누름 | `sort_request(열 키)`. 정렬할 수 없는 열(`sortable` 거짓)은 누를 것이 없다 |
| 열 경계 끌기 | `resize_column(열 키, 변화량)`을 끄는 동안 이어서, 놓으면 `resize_column_end(열 키)` 한 번 |
| 머리글 칸을 끌어 다른 칸에 놓기 | `reorder_column(옮긴 열, 대상 열)`. 탭·목록 행과 같은 재배치 규칙이다(같은 표의 머리글 칸만, 자기 자리는 아님). 끌기는 시작 거리를 넘겨야 서므로 정렬 누름과 함께 산다 |
| 머리글 우클릭 | `column_menu(열 키, 문맥)`. 열 숨김·보이기 메뉴는 앱이 연다. 숨긴 열은 앱이 `columns`에서 뺀다 |
| 가로 휠 | `scroll_horizontal(변화량)`. 세로 휠은 본문이 받는다 (`route_wheel`의 이벤트 짝) |
| ←·→ | 본문이 쓰지 않으므로 표까지 올라와 `scroll_horizontal(±48)`이 된다 ([키 조상 전파](key-propagation-design.md)). 끝에서는 키만 삼킨다 |
| 그 밖의 키·행 누름 | 본문 가상 목록의 것 그대로다 |

- 머리글 칸과 경계 손잡이를 눌러도 초점은 본문 목록에 선다(`pointer_focus_target`). 정렬하려고 머리글을 누른 뒤에도 ↓가 산다.
- 머리글 칸과 손잡이는 Tab의 자리가 아니다. 열마다 자리가 서면 표 하나에 자리가 열 수만큼 늘기 때문이다. 키보드로 정렬하거나 폭을 바꾸는 길은 아직 없다([범위](#범위)).
- 칸 안 컨트롤에 초점이 가면(Tab, 보조 기술의 ScrollIntoView) 표가 흐르는 창으로 들인다 (`table_element::scroll_delta_to_reveal`, [고정 열](frozen-columns-design.md)의 결정 8). 고정 열이 없는 표도 오른쪽 밖에 숨은 컨트롤에 초점이 가면 흐른다. 왼쪽 끝이 표의 시작인 본문·행·머리글에는 답하지 않아 본문에 초점이 가도 표가 되돌아가지 않는다.
- 폭은 앱 상태라 끄는 동안의 tree는 옛 폭을 든다. 최소 폭 다듬기(`table_resize_delta`)는 마지막으로 게시된 폭을 기준으로 한다. 포인터가 최소 폭 아래로 내려갔다가 돌아오면 경계는 포인터보다 늦게 따라온다.

## 칸

- `build_cell`이 element를 돌려주면 그것이 칸이다. 자리표는 앱이 정하고 표 안에서 유일해야 한다. 행 키와 열 키를 함께 담는 것이 보통이다.
- 지은 칸은 기본으로 칸 전체(트리 열이면 들여쓰기·삼각형·체크 칸 뒤)를 받는다. 그래서 같은 열에서 표가 그린 글보다 여백만큼 왼쪽에 선다.
  `table_config::inset_built_cells`를 참으로 하면 지은 칸도 그 열의 여백(`table_column_padding`) 안쪽에 앉아 왼쪽이 글의 왼쪽과 같다.
  오른쪽도 같은 여백만큼 준다. 편집기(`build_editor`)는 그대로 칸 전체다 — 편집 칸의 테가 칸을 채우는 모양이 보통이다.
- nullptr이면 표가 `cell_text`의 글을 한 줄로 그린다. 칸마다 label element를 두지 않는다. 그러면 자리표가 행 수 × 열 수만큼 필요하기 때문이다.
- 끝 정렬(`column_align::end`)은 글이 들어갈 때만 오른쪽에 붙는다. 넘치면 시작에서 잘라 그린다. 넘친 숫자를 오른쪽에 붙이면 앞자리가 잘려 다른 숫자로 읽힌다.
- 가운데 정렬(`column_align::center`)은 상태·점수·순위처럼 한두 글자인 좁은 열의 자리다. 글이 들어갈 때만 여백 안쪽 가운데에 서고, 넘치면 끝 정렬과 같은 까닭으로 시작에서 잘라 그린다. 글이 서는 x는 순수 함수 `table_cell_text_left`가 정한다.
- 칸 글의 좌우 여백은 열마다 바꿀 수 있다 (`table_column::cell_padding`, 논리 픽셀). 음수(기본)·무한·NaN은 공통 값 `table_cell_padding`이다. 머리글 글과 정렬 화살표도 같은 여백을 써서 머리글과 본문 글의 끝이 맞는다. 좁은 열에 두 글자를 넣으려고 열을 넓히지 않아도 된다. 앱이 지은 칸은 칸 전체를 받으므로 상관이 없고, 트리 열의 삼각형·체크 칸 자리는 그대로 공통 값이다 — 계층의 들여쓰기가 열마다 달라지면 안 된다.
- 넘친 글은 뒤를 줄인다. 경로처럼 앞뒤가 다 중요한 열은 `table_column::elide`를 `text_elide::middle`로 두어 가운데를 줄인다. label과 같은 도우미(`elide_text_middle`)라 자르는 자리의 규칙도 같다. 줄인 글은 언제나 들어가므로 끝 정렬이면 오른쪽에 붙는다. 머리글은 언제나 뒤를 줄인다.
- `cell_text`가 없으면 첫 열에 행 이름(`label`)을 보인다.

## 트리 열과 체크 열

- `tree_column`의 칸 앞에 깊이만큼 들여쓰고 가지에는 삼각형(`table_expander`)을 세운다. 깊이와 펼침은 행 모델의 값이고 펼치기는 `rows.set_expanded`다. 본문 목록은 `tree_gutter`를 꺼 행 앞에 따로 자리를 두지 않는다.
- ←·→는 본문 목록이 계층으로 먼저 쓰고(접기·부모로·펴기·첫 자식으로), 갈 곳이 없을 때만 표의 가로 스크롤이 된다.
- `check_column`의 칸 앞에 체크박스가 선다. 상태는 `check_state_of`가 답하고(일부 상태는 `aggregate_check`로 계산), 누르면 `toggle_check(행 키)`다. 체크박스를 눌러도 초점은 본문에 남는다(`set_pointer_focus_target`).
- 본문이 Space를 실행 키로 쓰지 않으면(`rows.activate`가 비었으면) Space가 커서 행의 체크다.
  - Space를 미리 보기·열기 같은 다른 명령에 쓰는 표는 `check_space`를 `ignore`로 둔다. 표가 Space를 쓰지 않아 `key_handler`·앱 단축키로 흐르고, 상자 클릭은 그대로 `toggle_check`다.
- `check_state_of`가 `check_state::none`을 돌려준 행(묶음 머리 행·잠긴 행)에는 상자가 서지 않고 칸 자리만 빈다. 글과 지은 칸은 다른 행과 줄을 맞춘다. 상자·접근 항목이 없고, 그 행이 커서일 때의 Space는 키만 삼킨다. 부모 상태를 모으는 `aggregate_check`는 `none`을 세지 않는다.
- 트리 열과 체크 열이 같으면 삼각형, 체크박스, 글 순서다.

## 셀 커서와 편집

`move_column`을 채우면 셀 탐색이 켜진다. 셀 커서는 본문 커서 행과 `cell_column`이 만나는 칸이고, 둘 다 앱 상태다.

| 키 | 표가 내는 것 |
| --- | --- |
| ←·→ | `move_column(옆 열 키)`. 옮긴 칸이 창 밖이면 `scroll_horizontal`로 들인다. 끝 열에서는 키만 삼킨다 |
| ←·→ (셀 커서가 트리 열) | 계층 키가 먼저다(접기·부모로·펴기·첫 자식으로). 갈 곳이 없을 때만 옆 열로 간다 |
| ↑↓·Page·Home·End | 본문의 행 이동 그대로다 |
| F2 | 커서 칸이 편집 가능한 열이면 `begin_edit({행, 열})`. 셀 커서가 없으면 첫 편집 가능 열이다 |
| Enter (편집 중) | `commit_edit` |
| Esc (편집 중) | `cancel_edit` |

셀 탐색이 켜지면 본문 목록의 계층 키(`tree_keys`)를 끄고, 셀 커서가 트리 열에 있을 때만 표가 `step_tree`로 같은 일을 시킨다. 셀 커서의 테는 행의 커서 표시처럼 본문에 키보드 초점이 있을 때만 선다.

편집 중인 칸(`editing`)에는 `build_editor`의 편집기가 선다. 편집기를 담는 자리(`table_editor`)는 초점을 가두는 가둠이다.

- 편집기가 서면 controller가 본문의 초점을 거두고 편집기에 세운다(가둠의 진입). 편집이 끝나 자리가 사라지면 본문으로 돌려보낸다(가둠의 복귀). 같은 길을 dialog가 쓴다 ([초점 진입과 복귀](focus-entry-design.md)). 앱은 초점을 다루지 않는다.
- Enter·Esc는 그 자리의 키 처리기가 받는다. 편집기(텍스트 칸)가 쓰지 않는 Enter가 올라와 확정이 되고, 가둠의 Esc보다 키 처리기가 앞이라 Esc가 두 번 나지 않는다. IME 조합 중의 Enter·Esc는 조합의 것이다.
- 편집하는 행은 커서 행이어야 한다. 커서 행은 창 밖에서도 지어지므로 흘려도 편집기가 남는다.
- 편집 중에 다른 행을 누르면 그 행의 고르기 메시지가 온다. 확정할지 버릴지는 앱이 정한다.
- Tab으로 다음 칸 편집하기는 아직 없다. 가둠 안에 자리가 편집기 하나라 Tab은 제자리에 머문다.

## 접근성

- 표 자신은 구조(`none`)다. 그 자리로 머리글(Header)과 본문(DataGrid)이 올라온다.
- 본문은 가상 목록의 역할 재지정(`virtual_list_config::role`·`row_role`)으로 DataGrid와 DataItem이 된다. `table`은 `list`처럼 선택 container라 고른 행을 읽는다.
- 본문 행의 자리표는 `virtual_list_row_id(표 owner, 행 키)`다. 같은 화면의 다른 목록이 같은 키를 보여도 겹치지 않는다 ([행 자리표](virtual-list-design.md#행-자리표)).
- 머리글 칸은 HeaderItem이고 이름은 열 이름(`table_column_access_name`)이다. `table_column::access_name`이 있으면 그것, 없으면 머리글 글이다. 머리글에 보일 글이 없거나 한두 글자뿐인 열(선택 상자·아이콘·상태 점)이 "선택"·"상태"로 읽히는 자리다. 화면에는 그리지 않는다.
- 눌러서 정렬하는 머리글 칸(열이 `sortable`이고 표에 `sort_request`가 있다)은 지금 정렬(`access_info::sort`)을 싣고 Invoke를 받는다. Invoke는 머리글 누름과 같은 `sort_request`다. 방향은 상태 글(UIA ItemStatus, "오름차순 정렬됨"·"내림차순 정렬됨")과 ARIA 정렬(AriaProperties `sort=ascending`·`descending`·`none`)로 알리고, 방향이 바뀌면 ItemStatus 변화를 알린다. 정렬할 수 없는 열은 방향이 그려져 있어도 둘 다 없다.
- 열 경계 손잡이는 Thumb이고 이름은 머리글 칸과 같은 열 이름이다. 폭의 범위(RangeValue)를 싣는다 — 최솟값은 `min_width`, 값은 지금 폭, 위 끝은 알리는 값(`table_access_max_width`, 지금 폭이 더 넓으면 그 폭)이다. 값 정하기는 절대 폭 메시지 `resize_column_to`다. 변화량(`resize_column`)으로 환산하지 않는 이유는 `scroll_horizontal_to`와 같다. 없으면 값이 읽기 전용이다. 최소 폭 아래는 최소 폭으로 다듬고, 고정 열은 끌기와 같은 한도까지만 넓힌다.
- 화면 밖 행의 찾기·선택 읽기·위치·들이기는 본문 가상 목록이 모델로 답한다 (ItemContainer·VirtualizedItem, [virtual-list-design.md](virtual-list-design.md#모델로-답하는-접근성)). 지어지지 않은 행도 DataItem으로 읽힌다.
- 고정 열이 있어도 접근 트리의 모양은 같다. 흐르는 열을 담는 레인은 구조(`none`)라 접히고, 고정이라는 사실은 알리지 않는다 ([고정 열](frozen-columns-design.md)).
- Windows 본문은 Grid·Table 패턴을 제공한다. `GetItem(row, column)`은 요청한 칸 하나만 만들고 행과 열의 키를 기억한다. 정렬과 열 이동 뒤에는 같은 키를 새 좌표에서 다시 찾는다. 키가 사라지면 `UIA_E_ELEMENTNOTAVAILABLE`이다.
- 칸은 GridItem·TableItem으로 현재 좌표와 해당 열의 HeaderItem을 내준다. 칸의 이름은 `cell_text`, 없으면 행 이름이다. 직접 그리는 칸도 읽을 이름이 필요하면 `cell_text`를 제공한다. 행 머리글은 없다.
- 화면 밖의 칸도 조회할 수 있다. `Realize`는 행을 세로로, 고정되지 않은 열을 가로로 들인다. 선택과 활성 상태는 본문 행의 상태를 따른다.

## 범위

지금 없는 기능이다.

- 키보드로 열 순서·폭 바꾸기와 정렬 (머리글 메뉴를 키보드로 여는 길이 없다)
- 열 가상화와 셀 범위 선택
- 오른쪽 고정과 고정 행. 앞 열 고정은 [고정 열](frozen-columns-design.md)에 있다

## 검증

- [table_element_tests.cpp](../tests/table_element_tests.cpp)
  - 열 자리: 누적 합·최소 폭·비율 열의 나눔, 배율 1·1.5·2에서 머리글 칸과 본문 칸의 경계 일치, 고정 열의 자리·풀림·들이기([고정 열](frozen-columns-design.md))
  - 스크롤: 가로·세로 휠의 임자, 행 가상화, 두 막대의 보임, `table_scrollbars_for`가 배치한 표의 막대와 같은 답을 내는 것
  - 머리글: 정렬 요청과 초점 유지, 경계 끌기와 칸 끌기의 메시지, 우클릭 메뉴, 구분선 세 모양, 지은 내용(`build_header`)의 자리와 누름의 임자
  - 셀 커서와 편집: 열 이동과 칸 들이기, 트리 열에서 계층 키가 먼저인 것, F2의 시작·확정·취소와 초점 복귀
  - 칸: 트리 열의 들여쓰기, 체크 열과 상자가 없는 행, `check_space`, 열 여백과 정렬, 지은 칸의 여백(`inset_built_cells`)
  - 접근성: DataGrid·DataItem·HeaderItem 역할, 열의 접근 이름
  - 이 실행 파일은 글꼴이 없어 가운데 말줄임은 값이 그리기까지 닿는 것만 본다. 줄인 글의 앞뒤는 `elide_text_middle`의 몫이다.
- [table_sort_glyph_tests.cpp](../tests/table_sort_glyph_tests.cpp): 정렬 글리프의 기본값·고른 값·한쪽만 고른 값.
  [table_sort_glyph_native_tests.cpp](../tests/table_sort_glyph_native_tests.cpp)(Windows test 묶음, 글꼴을 싣는다)는 배율 1·1.5·2에서
  기본 화살표를 고른 그림이 비운 그림과 같고 꺾쇠가 같은 자리·색에 서는지 확인한다.

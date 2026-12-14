# 가상 목록

`virtual_list_element`는 **창에 걸치는 행만 tree에 세우는** 목록이다. 모델 전체는 값으로(큰 목록은 공유하는 불변 vector로) 들고 있고 키보드 탐색과 글자 탐색은 그 모델 위에서 돈다. 십만 줄짜리 화면이 element 십만 개가 되지 않게 하는 것이 이 컴포넌트가 하는 일의 전부다.

공개 API는 [virtual_list_element.h](../include/luil/ui/virtual_list_element.h)에 있다. 공통 입력 의미는 [interaction.md](concepts/interaction.md)와 [ui-element.md](concepts/ui-element.md)를 따르고, 스크롤·막대·치수 조립은 [scroll_area_element.h](../include/luil/ui/scroll_area_element.h)가 그대로 맡는다.

## 왜 목록이 둘인가

`list_element`에 `virtualize` 같은 플래그를 두지 않았다. 두 목록은 크기가 다른 것이 아니라 **계약이 다르다.**

| | `list_element` | `virtual_list_element` |
| --- | --- | --- |
| tree에 서는 행 | 전부 | 창에 걸치는 것과 커서 행, 창 밖의 고른 행(상한까지) |
| Tab의 자리 | 행 하나 (focus group) | 목록 자신 |
| 키보드가 읽는 것 | tree | 모델 (`items`) |
| 커서 | 초점 그 자체 | 앱 상태인 `cursor` |
| 접근성 형제 순회 | 모델 전체 | 지금 지어진 행 (항목 찾기·선택 읽기·위치는 모델 전체) |

플래그 하나로 이 다섯 줄이 동시에 뒤집힌다. 그 말은 같은 형식을 채운 앱 코드가 플래그 값에 따라 **다른 의미**를 갖는다는 뜻이다. End가 모델의 끝이 될지 화면의 끝이 될지, `focus_entry`가 가리킨 행이 다음 frame에도 있을지가 그 한 값에 달리면 앱은 두 계약을 머릿속에서 나눠 들고 있어야 한다. 형식을 둘로 가르면 그 나눔이 이름에 적힌다.

고르는 기준도 크기가 아니라 계약이다. 몇백 줄까지는 `list_element`가 낫다 — 보조 기술의 형제 순회가 온전하고, 행이 곧 Tab의 자리라 커서라는 개념 자체가 없다. `virtual_list_element`는 그 둘을 내주고 행 수와 무관한 tree를 얻는다. 무엇을 내주는지 알고 고르는 것이 이 문서의 목적이다.

## 상태 소유권

목록의 지속 상태는 전부 앱이 소유한다. Element는 값을 받아 tree를 만들고 action factory로 intent만 돌려준다.

| 상태 | 형식 | 뜻 |
| --- | --- | --- |
| `items` | `std::vector<virtual_list_item>` | **모델 전체.** 창에 걸치지 않는 항목도 담는다 |
| `shared_items` | `std::shared_ptr<const std::vector<virtual_list_item>>` | 공유하는 불변 모델. 있으면 `items` 대신 읽는다 |
| `selected` | `std::u8string` | 고른 항목의 key |
| `cursor` | `std::u8string` | 키보드 커서가 선 항목의 key |
| `scroll_offset` | `float` | 세로 스크롤 위치 (논리 픽셀) |

담기는 것은 값이지 element가 아니다. Tree에 서는 것은 창에 걸치는 몇 줄뿐이다.

### 값으로 담는 모델과 공유하는 모델

처음 결정은 모델을 **값으로만** 담는 것이었다. 그 근거는 "모델이 바뀌지 않는 frame에서는 `items = model_`이 memcpy 한 번"이라는 판단이었는데, 이것은 틀렸다. `virtual_list_item`은 키와 이름 문자열을 들고 있어, vector를 복사하면 항목마다 문자열을 새로 복사한다. 비용이 모델 크기에 비례하고, 이 복사가 frame마다 일어난다. Release에서 10만 항목을 frame마다 넘기는 비용을 재면 값으로는 약 2.1ms이고 공유로는 약 0.1ms다(`[.perf]` test, 0.1ms는 목록을 짓는 나머지 비용이다). 한 frame 예산의 큰 몫이다.

그래서 `shared_items`를 더했다. 앱은 바뀌지 않는 모델을 `std::shared_ptr<const std::vector<...>>`로 한 번 만들어 두고 frame마다 그 포인터를 넘긴다. Frame마다 오르는 것은 참조 수 하나다. 이 길은 tree 불변의 규칙과 맞는다. 게시된 tree는 여러 thread가 읽지만 vector가 `const`이고, 모델을 바꿀 때는 새 vector를 만들어 갈아 끼우므로 앞 frame의 tree는 옛 vector를 쥔 채 끝까지 산다 ([immutable-tree.md](concepts/immutable-tree.md)).

값으로 담는 `items`는 그대로 둔다. 작은 목록이나 frame마다 모델을 새로 짓는 앱에는 그쪽이 쉽다. 둘 다 주면 `shared_items`를 읽는다. 목록 안에서 모델을 읽는 자리는 전부 `model()` 하나를 지난다. 한 자리라도 `items`를 직접 읽으면, 공유 모델을 준 목록에서 그 자리만 빈 모델을 보기 때문이다.

**커서를 선택과 갈라 둔 이유**는 그 둘이 앱마다 다르기 때문이다. 화살표로 훑다가 Enter로 고르는 목록과, 화살표가 곧 선택인 목록이 둘 다 흔하다. 커서를 옮기자는 `move` 메시지를 받은 앱이 커서만 옮길지 선택까지 옮길지 정하면 두 목록이 같은 element로 표현된다. 커서가 비어 있으면 `selected`가 커서이고, 그것도 비어 있으면 첫 활성 항목이다.

## 행 모델

`virtual_list_item`은 **행을 짓지 않고도 알아야 하는 것**만 담는다. 화면에 걸치지 않는 항목은 element가 되지 않으므로, 키보드가 알아야 하는 순서·이름·고를 수 있는가가 전부 여기 있어야 한다.

| 필드 | 의미 |
| --- | --- |
| `key` | 앱 정의 항목 식별자. 선택·커서·행 자리표가 전부 이 값이다 |
| `label` | 글자 탐색이 읽는 이름. 비어 있으면 글자로 찾을 수 없다 |
| `height` | 이 행의 높이. 0이면 `row_height` |
| `enabled` | 거짓이면 흐리게 그리고 키보드도 건너뛴다 |
| `role` | 비면 항목이다. `header`·`group`·`static_text`·`separator`면 항목이 아닌 줄(묶음 제목·구분 줄)이다 |

`height`가 0이 "없음"인 것은 `stack_item`과 같은 규칙이다. 값이 섞여 있어도 되고, 그때 창에 걸치는 범위는 앞에서부터 더한 합으로 찾는다. 항목 수에 비례한 일이 한 번 생기지만 그것은 **더하기뿐**이라 행을 짓는 것과 견줄 비용이 아니다.

### 제목 줄과 구분 줄

"최근"·"고정" 같은 묶음 제목이나 구분 줄은 모델 한가운데 서지만 항목이 아니다. `virtual_list_item::role`이 그 역할을 준다.

- 받는 역할은 `header`·`group`·`static_text`·`separator` 넷이다 (`virtual_list_item_role`). 다른 값은 비운 것과 같다 — 항목의 역할을 바꾸는 자리는 목록의 `row_role`이고, 행마다 섞인 항목 역할은 보조 기술에 한 목록을 두 종류로 보이게 할 뿐이다.
- 키보드·글자 탐색·고르기는 `enabled = false`와 같은 규약으로 건너뛴다 (`virtual_list_item_selectable`). 누름·두 번 누름·가운데 누름·우클릭·끌기·놓기도 없다. 앱이 제목 키를 골랐다고 주어도 골라진 것이 아니다.
- 흐리게 그리지는 않는다. 고를 수 없어서가 아니라 항목이 아니어서다. 기본 행은 제목을 보조 글 색으로, 구분 줄을 좌우 8을 비운 가운데 가로선 한 획으로 그린다. 높이는 `height`로 따로 준다.
- 보조 기술에는 그 역할로 읽힌다 (UIA Header·Group·Text·Separator). 고름 상태를 싣지 않아 SelectionItem이 서지 않고, "n개 중 m번째"의 수와 자리에서 빠진다 (`virtual_list_item_is_entry`). 그 줄 자신은 자리가 없어 PositionInSet·SizeOfSet를 답하지 않는다 — 구분 줄이 이름 없는 목록 항목으로 읽히지 않는다.
- 비활성 일반 항목은 고름 상태가 거짓이고 SelectionItem을 유지한다. 선택 실행은 거절한다. UIA로 고르지 않은 항목을 찾을 때는 비활성 항목도 포함하지만 고름 속성이 없는 제목과 구분 줄은 건너뛴다.
- 표의 본문도 같다. 체크 열은 그 줄에 체크 칸을 세우지 않는다.

### 라이브러리가 쥐는 것과 `build_row`가 쥐는 것

`build_row`가 돌려주는 것은 **행의 내용**이다. 행 자신은 목록이 만들어 그 안에 담는다.

| 목록이 쥔다 | `build_row`가 쥔다 |
| --- | --- |
| 행의 자리표 (`virtual_list_row_id`: 목록 owner + 항목 key) | 글·아이콘·안쪽 컨트롤 |
| 선택 표시와 커서 표시 | 그 위에 얹을 앱만의 표시 |
| 누름 액션 (`select`와 커서 따라가기 `move`), 두 번 누름 (`double_click`), 우클릭 (`context_menu`) | 안쪽 컨트롤 위의 우클릭 |
| 글자 탐색 이름 (`search_label`) | — |
| 접근성 역할과 선택 상태 | — |

이 나눔이 요점이다. 앱이 행을 통째로 만들면 앱마다 선택과 키보드를 다시 짜고 그중 하나를 반드시 틀린다. `build_row`가 비어 있으면 라이브러리가 `label` 한 줄짜리 기본 행을 짓고, `nullptr`을 돌려주면 그 행은 내용 없이 배경과 선택 표시만 선다.

**누른 행은 고르는 것이자 커서가 서는 곳이다.** 그래서 한 번의 누름이 `select`와 `move` 둘을 함께 낸다. 커서를 함께 옮기지 않으면, 누른 다음 누른 화살표가 눌린 행이 아니라 커서가 있던 옛 자리에서 출발한다 — 화면에서는 "방금 누른 곳에서 한 칸"으로 보여야 하는 몸짓이 엉뚱한 데로 뛴다. 그것을 앱의 `select` 처리에 맡기면 반드시 한 앱이 빠뜨린다. 이미 커서가 선 행을 누르면 `move`는 나지 않는다 (제자리로 옮기자는 메시지가 앱을 깨우지 않게 하는, `move_cursor`와 같은 방벽이다).

**같은 행을 두 번 누르면** 두 번째 누름이 `double_click(key)`가 된다. 첫 누름이 이미 골랐으므로 두 번째는 다시 고르지 않는다. 마우스의 더블 클릭과 터치의 두 번 탭이 같은 길이고, 판정(시간·거리)은 `interaction_config`의 것이다. 키보드의 짝은 `activate`라 "열기"가 있는 목록은 둘에 같은 메시지를 준다. `double_click`이 없으면 두 번째 누름도 평소의 누름이다.

**행을 가운데 버튼으로 누르면** `middle_click(key)`가 난다 ("새 탭에서 열기"·"닫기"). 고르기·커서·초점은 바뀌지 않고 비활성 행에서는 나지 않는다.

**행의 설명은 `virtual_list_item::tooltip`이다.** 흐린 행에도 뜨고 보조 기술의 도움말이 된다. 칸마다 다른 설명은
`build_row`가 칸에 `set_tooltip`과 `set_tooltip_passthrough(true)`를 함께 준다 — 칸이 누름을 가로채지 않는다
([툴팁 설계](tooltip-design.md#누름을-통과시키는-칸)).

**Enter와 Space를 다르게 쓰는 목록은** `activate` 대신 `activate_with(key, context)`를 둔다. `context.origin`이 Enter·Space·보조 기술을 가른다 — Enter는 열기, Space는 체크 뒤집기 같은 목록이 그것으로 선다.

**행을 우클릭하면** `context_menu(key, context)`가 난다. 터치의 길게 누르기와 펜의 배럴 버튼도 같은 우클릭이라 이 하나로 함께 선다. `context`의 좌표는 메뉴를 띄울 자리다. 이 우클릭은 고르지도 커서를 옮기지도 않는다. 다중 선택 목록에서 "고르지 않은 행이면 그 행만 고르고, 고른 행이면 선택을 둔 채 메뉴를 연다" 같은 규칙은 앱마다 달라서 메시지를 받은 앱이 정한다. 우클릭은 부모로 올라가지 않으므로 `build_row`가 지은 안쪽 컨트롤 위의 우클릭은 그 컨트롤의 몫이다. 그 위에서도 행의 메뉴를 열려면 앱이 그 컨트롤에 같은 우클릭 동작을 단다.

`build_row`는 **tree를 짓는 동안** 불린다. 게시된 뒤에는 불리지 않으므로 앱 상태를 바꾸지 않는 순수한 함수여야 한다 ([immutable-tree.md](concepts/immutable-tree.md)).

## 실현 규칙

지을 행을 정하는 것은 **배치 시점**이다. 창 높이를 알아야 어디까지 걸치는지 답할 수 있고, 창 높이는 slot이 정해져야 안다. `arrange`가 자식을 만드는 유일한 자리이고, 그때 tree는 아직 게시되지 않았으므로 만드는 것이 허용된다.

1. `clamp_scroll()`로 다듬은 offset과 창 높이로 `virtual_list_visible_range()`를 부른다.
2. 그 반열린 구간 `[begin, end)`의 행을 짓는다.
3. 커서 행이 그 구간 밖이면 **그 행도 따로 짓는다.**
4. 고른 행(`selected`, 다중 선택이면 `selection`이나 `selection_view`)이 그 구간 밖이면 창에 가까운 것부터 `virtual_list_offscreen_selection_limit`(64)개까지 짓는다. 창에서 바깥으로 가까운 쪽부터 훑고, 상한이나 고른 항목 수에 닿으면 멈춘다 (아래 [큰 선택](#큰-선택)).

행은 모두 **모델 차례로** 레인에 선다. 창 앞의 커서 행은 창의 행들보다 앞이다. 보조 기술이 형제를 따라 읽는 차례가 화면의 차례와 같아야 하기 때문이다.

행은 **높이가 있는 첫 배치**에서 한 번만 짓는다. 자식은 tree 하나에 한 벌이라 두 번 지으면 같은 자리표가 둘 서고, 높이가 0인 배치를 계기로 삼으면(담는 쪽이 자리를 잡기 전에 한 번 0으로 재 볼 수 있다) 아무 행도 걸치지 않은 빈 목록이 그대로 굳는다.

구간이 반열린 것이 첫 번째 규칙이다. 경계에 정확히 닿은 행은 다음 행의 것이라, 창 높이가 행 높이의 배수일 때 한 줄을 덤으로 짓지 않는다. `overscan`은 위아래로 더 짓는 행 수이고 모델의 양끝에 붙어 멈춘다. 0이면 걸치는 것만 지으므로 휠을 굴리는 동안 행이 나타나는 것이 눈에 보인다.

**커서 행은 창에 걸치지 않아도 반드시 짓는다.** 그러지 않으면 초점 테를 그릴 자리가 없고, 커스텀 행 안의 컨트롤이 스크롤 한 번에 사라진다. `realized()`는 창의 구간만 답하므로, 커서 행은 그 구간 밖에 한 줄 더 선 것으로 읽는다.

**고른 행도 창 밖에서 짓는다.** 보조 기술의 선택 읽기(UIA `GetSelection`)와 선택 알림은 tree에 선 행만 본다. 짓지 않으면 셋을 고르고 흘린 순간 목록이 하나만 골라진 것으로 읽힌다. 상한은 모두 고르기 때문이다 — 십만 줄을 고르면 행이 모델만큼 지어진다. 상한은 tree에 서는 행의 수일 뿐이다. 선택 읽기(`GetSelection`)는 tree가 아니라 모델이 답하므로 상한 없이 모두를 담는다 (아래 [모델로 답하는 접근성](#모델로-답하는-접근성)). 상한 안의 행은 흘려도 tree에 남아 선택 알림의 대조가 그 행들을 본다. 그보다 많이 바뀐 선택은 한꺼번 변화로 다시 읽으라고 알린다(`access_selection_burst`). 창 밖의 고른 행을 고름에서 빼면 그 행은 tree에서 빠질 뿐 "골라지지 않음"으로 바뀌지 않으므로 그 행의 빠짐 알림은 나지 않는다.

행을 늘어놓는 것은 `stack_element`가 아니라 전용 레인이다. 스택은 자식을 차례로 쌓아 첫 자식이 언제나 맨 위에 서는데, 가상 목록의 첫 자식은 3만 번째 행일 수 있다. 자리를 모델이 정하므로 레인은 받은 slot의 원점에 각 행의 시작점을 더하기만 한다.

### 순수 함수

판정이 element 안에 숨으면 test가 창도 tree도 없이 짚을 수 없다. 다섯 함수가 밖에 나와 있다.

| 함수 | 답 |
| --- | --- |
| `virtual_list_content_height` | 모델 전체의 높이 |
| `virtual_list_row_span` | `index`번 행이 서는 자리 (범위 밖이면 `{0, 0}`) |
| `virtual_list_visible_range` | 창에 걸치는 행의 반열린 구간 |
| `virtual_list_step_target` | 키가 커서를 옮길 자리 |
| `virtual_list_search_target` | 글자 질의로 찾을 항목 |

## 키보드 모델

### 자리가 행이 아니라 목록인 이유

[focus-group-design.md](focus-group-design.md)는 "초점은 group 컨테이너가 아니라 실제 구성원에 선다"를 불변식으로 세운다. 테를 두를 자리가 항목이어야 어디에 있는지 보이기 때문이다. `list_element`가 바로 그 모델이다 — 목록은 세로 묶음이고, Tab은 `selected` 행으로 들어가며, 초점은 행에 선다.

가상 목록은 그 규칙을 따를 수 **없다.** 초점이 설 행이 다음 frame에 tree에서 사라질 수 있기 때문이다. 초점을 가진 element가 자기 표면의 tree에서 사라지면 controller가 초점을 거둔다 (`update_focus`, [keyboard-focus-design.md](keyboard-focus-design.md)). 그 규칙은 옳다 — 닫힌 dialog의 버튼이 초점을 쥔 채 Space를 받으면 안 된다. 하지만 가상 목록에서는 **휠을 한 번 굴리는 것만으로** 초점 행이 tree에서 사라지고, 그러면 초점이 조용히 없어진다. 묶음으로 만들면 Tab이 들어갈 자리(`focus_entry`)도 같은 이유로 흔들린다.

그래서 가상 목록은 묶음이 아니라 **컨트롤 하나**다. slider가 그렇듯 초점은 목록에 서고 값(커서)만 바뀐다.

행을 클릭해도 초점은 목록에 선다. 행의 `pointer_focus_target()`이 목록 ID를 반환하므로 Tab 자리 수를 늘리지 않고 클릭 뒤 키 탐색을 이어 간다. 사용자 정의 행 안의 별도 컨트롤은 기본적으로 자신의 초점을 받는다.

- 자리는 목록 자신 하나다. 행은 `set_tab_stop(false)`라 누를 수 있어도 Tab에 서지 않는다 — 걸치는 것만 자리가 되면 자리의 **수**가 스크롤에 따라 달라진다. 스크롤 막대도 자리가 아니다 (`bar_tab_stop = false`) — 세로 키를 가진 것은 목록 자신이라, 막대까지 자리가 되면 같은 목록에 자리가 둘 선다.
- 화면에 보이는 초점 표시는 둘로 나뉜다. 목록 전체를 두르는 초점 테는 `ui_tree`가 얹고, 그 안의 어느 행에 서 있는지는 행이 그리는 커서 표시가 말한다. 둘 다 테면 한 화면에서 구별되지 않는다 (기본 버튼의 채움과 초점 테를 가른 것과 같은 판단이다).
- `move`도 `activate`도 없으면 목록은 **Tab의 자리조차 아니다.** 커서는 앱 상태라 라이브러리가 고칠 수 없고, 옮길 길도 실행할 길도 없는 초점은 아무 일도 하지 않는 자리가 된다. 둘 중 하나만 있어도 자리다 — `activate`만 든 목록은 훑을 수는 없어도 커서 행을 실행할 수는 있다.

### 키가 오는 길

화살표·Page·Home/End는 `key_step_target`이 받는다 ([value-step-design.md](value-step-design.md)). 그 경로는 controller에서 묶음보다 **앞에** 서므로, 목록을 감싼 묶음이 있어도 목록이 키를 먼저 가진다. 묶음이 갖지 못하는 PageUp/PageDown이 여기서는 저절로 온다.

| 키 | `value_step` | 목록의 답 |
| --- | --- | --- |
| Up / Down | `decrease` / `increase` | 한 칸 (비활성은 건너뛴다) |
| Page Up / Page Down | `decrease_page` / `increase_page` | 이동 방향의 실제 행 높이로 창 하나만큼 |
| Home / End | `minimum` / `maximum` | 모델의 처음·끝 **활성** 항목 |

세 규칙이 `virtual_list_step_target()`에 함께 산다.

목록은 PageUp에서 앞쪽 행 높이를, PageDown에서 뒤쪽으로 이동하는 거리를 합산해 활성 행의 이동 칸 수를 계산한다. 비활성 행도 화면 높이는 차지하므로 거리에 포함한다. 한 화면 안에 활성 항목이 없으면 해당 방향의 다음 활성 항목으로 이동한다.

- **비활성 항목은 건너뛴다.** 건너뛴 항목은 칸으로 세지 않는다 — 지나치는 것이지 멈추는 것이 아니다.
- **화살표는 끝에서 멈춘다.** 묶음의 화살표가 도는 것과 갈리는데, 도는 것은 항목이 한 화면에 다 보일 때의 어휘다. 십만 줄에서 ↓ 한 번에 맨 위로 돌아가면 그것은 이동이 아니라 사고다.
- **서 있던 자리를 모르면 첫 활성 항목이다.** 아직 아무 데도 서지 않은 목록에서 ↓ 한 번이 첫 항목을 집는다.

갈 곳이 없으면(끝에 닿았다, 전부 비활성이다) 목록은 **빈 action 목록**을 돌려준다. 키는 소비되고 메시지는 나지 않는다 — 마지막 행에서 ↓를 누를 때마다 앱의 화면 단축키가 함께 터지지 않게 하는 규약이다 ([value-step-design.md](value-step-design.md)의 세 상태).

### 커서를 옮기는 키가 내는 것은 메시지 둘이다

커서를 옮기는 `move` 메시지와, 옮긴 자리를 화면 안으로 들이는 `scroll` 메시지다.

**되살리기를 앱에 미루지 않는다.** `interaction_policy::on_focus_moved`는 초점이 옮겨 갔을 때 불리는데, 여기서 초점은 목록에 그대로 서 있다 — 옮겨 간 것은 앱 상태인 커서뿐이라 그 계기가 아예 오지 않는다 ([focus-reveal-design.md](focus-reveal-design.md)의 되살리기가 닿지 않는 유일한 자리다). 얼마나 흘릴지를 아는 것은 모델과 창 높이를 함께 쥔 목록뿐이다.

옮긴 자리가 **이미 보이면 스크롤 메시지를 내지 않는다.** 0짜리 스크롤도 앱 logic을 깨워 tree를 통째로 다시 짓는다 — `route_reveal`이 같은 자리에 세운 방벽과 같다.

### Space와 Enter는 커서 행을 실행한다

`activate`는 커서가 선 항목을 **실행**하자는 메시지다. 커서와 선택을 갈라 둔 값이 여기서 나온다 — 화살표로 훑고 Enter로 고르는 모델은 이 factory가 있어야 실제로 표현된다. 없으면 키보드에서 고를 길이 아예 없어, 앱은 `move`를 받을 때 선택까지 함께 옮기는 수밖에 없고 그러면 커서와 선택을 가른 뜻이 사라진다.

통상 `select`와 같은 메시지를 낸다. 다르게 두는 자리도 있다 — Enter가 "열기"이고 클릭이 "고르기"인 목록이 그렇다.

목록은 그 메시지를 `left_click` 액션으로 든다. controller가 초점을 가진 element의 `left_click`을 Space·Enter로 실행하기 때문이고(`process_activation_key`), 그래서 두 키가 따로 배선되지 않는다.

커서가 가리키는 항목이 비활성화되면 Space·Enter는 실행 메시지를 내지 않는다. 앱이 보존한 커서나 선택 키가 비활성 항목을 가리키더라도 동일하다.

**그 액션은 키보드만의 문이다.** 포인터는 행을 직접 누르므로 이 자리를 지나지 않는다. 기본 hit test는 액션을 든 element에게 자기 bounds를 돌려주므로, 그대로 두면 마지막 행 **아래 빈 자리**를 누른 것이 커서 행의 실행이 된다 — 누른 자리와 실행된 자리가 다른, 설명할 수 없는 클릭이다. 그래서 목록은 `hit_test`를 재정의해 자기 자신을 답하지 않는다. 답은 언제나 행이거나 없음이다.

## 글자 탐색

초점을 가진 목록에 글자가 오면 `key_search_target`이 받는다. 묶음의 글자 탐색은 tree에 선 항목만 보므로(`search_label`), 창에 걸치는 것만 짓는 목록에서는 그것이 곧 "보이는 것만 찾는다"가 된다. 같은 글자를 쳤을 때 어디로 갈지가 지금 스크롤 자리에 달리게 되는 것이다.

역할은 둘로 갈라 둔다.

- **controller**가 질의를 잇고 끊는 규칙을 쥔다 (글자 이어 붙이기, `typeahead_reset_time`의 시간 끊김, 초점이 다른 길로 옮겨 갔을 때의 초기화).
- **목록**이 그 질의에 무엇이 맞는지 답한다. 모델을 아는 것은 element뿐이다.

그 나눔이 `on_search(query, first)`의 두 번째 인자로 드러난다. `first`는 **이번이 질의의 첫 글자인가**이고, 참이면 커서의 **다음**부터 찾아 같은 글자를 거듭 칠 때 후보를 돌며, 거짓이면 커서부터 찾는다 (글을 더 적은 것이지 다음으로 가자는 뜻이 아니다).

**그 값은 controller가 준다.** element가 질의의 길이로 되짚으면 안 된다 — UTF-8에서 한글 한 글자는 세 byte라 첫 글자부터 "이어 친 글자"로 세어지고, 같은 글자를 거듭 쳐도 후보가 돌지 않는다. 질의를 잇고 끊는 쪽만 이 값을 옳게 안다. `virtual_list_search_target()`이 같은 이름의 인자를 그대로 받는 것도 그 때문이다 — 판정은 순수 함수에 있고, 무엇이 첫 글자인지는 위에서 내려온다.

controller는 초점을 가진 element에게 **묶음보다 먼저** 묻는다. 뒤에 두면 목록을 감싼 묶음이 글자를 통째로 가져가 창에 걸친 행만 찾는다.

맞는 것이 없어도 글자는 목록이 가진다. 맞지 않는 글자가 앱으로 새지 않는 것이 묶음의 글자 탐색과 같은 규약이다.

## 스크롤

흘리기·막대·치수·휠은 `scroll_area_element`가 그대로 한다. 목록이 더하는 것은 모델 위의 키보드뿐이다.

- `content_height()`는 모델 전체의 높이다 (`items`와 `row_height`에서 나온다).
- `metrics()`는 `arrange` 뒤에 유효한 내용·창·offset·최대치 넷이다. 범위 밖 offset을 주면 다듬은 값이 여기로 돌아온다.
- 휠과 초점 되살리기는 표 없이 안쪽 영역을 찾는다 (`scroll_source`).

앱은 frame을 만들기 전에 `clamp_scroll()`로 스크롤 상태를 **자기 손으로** 다듬는다. 그러면 창·막대·실현 범위가 같은 값을 보고, 키가 내는 스크롤 변화량도 앱이 들고 있는 값과 같은 기준에서 나온다 — 목록이 재는 자리는 다듬은 값이고 앱이 델타를 더하는 자리는 앱이 든 값이라, 그 둘이 어긋나 있으면 되살리기가 한 번에 닿지 못한다.

## 여러 항목 고르기와 끌어 옮기기

파일 목록처럼 여러 항목을 함께 고르고 끌어 옮기는 목록은 아래 값을 채운다. 전부 앱 상태이거나 앱의 factory다 — 무엇을 고르고 어디로 옮길지는 목록이 정하지 않는다.

| 값 | 뜻 |
| --- | --- |
| `multiple_selection`·`selection` | 켜면 `selection`의 키들(과 `selected`)이 고른 행으로 그려지고 보조 기술은 다중 선택 목록으로 읽는다 |
| `pick(key, context)` | 행의 누름이다. `context`의 `control`·`shift`로 Ctrl+클릭(더하기)과 Shift+클릭(범위)을 가른다. 있으면 `select` 대신 쓴다 |
| `add_to_selection`·`remove_from_selection` | 보조 기술의 더하기·빼기(UIA `AddToSelection`·`RemoveFromSelection`)다. 없으면 `pick`을 Ctrl+누름의 문맥으로 부른다 |
| `drag(key, context)` | 행을 끄는 payload다. 고른 항목을 누르고 끌면 그 키들을 `dragged_owners`에 담는다 |
| `accepts_drop(key, payload)`·`drop(key, payload, context)` | 폴더 같은 행에 놓기다. 놓는 순간의 `context.control`로 복사·옮기기를 가른다 |

끌기는 누른 채 `drag_start_distance`를 넘겨야 서므로 행의 클릭과 함께 산다. 함께 끌리는 행은 제자리에 흐리게 남고, 받는 행 위에 머물면 그 행이 놓을 자리 색으로 칠해진다. payload의 `rejected_cursor`를 `not_allowed`로 두면 놓을 수 없는 행 위에서 금지 모양이다. 기본 ghost는 대표 항목의 이름과 나머지 개수(`+N`)를 보인다. 끄는 동안 목록의 위·아래 가장자리에 머물면 목록이 흐른다 ([끄는 동안의 가장자리 자동 스크롤](drag-auto-scroll-design.md)).

### 계층

`set_expanded`를 채우면 가상 목록이 계층이 된다. `list_element`와 같은 평탄화 모델이다 — 앱이 지금 보이는 노드를 깊이 우선으로 펼쳐 `virtual_list_item::depth`·`expansion`과 함께 넘기고, 접힌 가지의 자손은 모델에 담지 않는다.

| 무엇 | 목록이 하는 일 |
| --- | --- |
| 행 | 깊이 × `list_indent_step`만큼 들여쓰고 가지에는 삼각형을 세운다. 잎도 삼각형 자리를 비운다. 앱이 지은 행 내용도 같은 거리만큼 밀린다 |
| 삼각형 누름 | `set_expanded(키, 반대 상태)`. 초점은 목록에 선다 |
| ← | 펼친 가지는 접고, 접혔거나 잎이면 부모로 커서를 옮긴다 |
| → | 접힌 가지는 펴고, 펼친 가지면 첫 자식으로 간다. 자식이 없는 펼친 가지에서는 키만 삼킨다 |
| 갈 곳이 없는 ←·→ | 소비하지 않아 위로 흐른다 ([키 조상 전파](key-propagation-design.md)). 표 안이면 가로 스크롤이 된다 |
| 보조 기술 | 행이 펼침 상태(ExpandCollapse)를 알리고, 펼치기·접기도 `set_expanded`로 간다 |

계층을 다른 자리에 그리는 컴포넌트는 `tree_gutter`를 끈다. 표는 트리 열 안에 들여쓰기와 삼각형을 그린다 ([표](table-design.md)).

### 키보드로 여러 항목 고르기

키보드 범위 선택은 `move` 대신 `move_with`를 채우면 선다 ([키보드 선택 규칙](keyboard-selection-design.md)). `move`는 키만 받아 Shift+↓와 ↓를 가를 수 없다.

| 키 | 목록이 내는 것 |
| --- | --- |
| ↑↓·Page·Home·End | `move_with(key, { step, extend = false, keep_selection = false })` |
| Shift+ 같은 키 | `extend = true` — 기준점부터 커서까지 |
| Ctrl+ 같은 키 | `keep_selection = true` — 선택을 두고 커서만 |
| Ctrl+Shift+ 같은 키 | 둘 다 참 — 구간을 지금 선택에 더한다 |
| Ctrl+Space | `toggle_at_cursor(커서 키)` |
| Ctrl+A | `select_all()` — 초점이 행 안의 부품에 있어도 목록까지 올라온다 |
| 행 누름 | `pick`(또는 `select`) 다음 `move_with(key, { 없음, false, true })` |
| 글자 탐색 | `move_with(key, {})` |

받은 앱은 `ui/selection_model.h`의 `selection_pick`·`selection_move`·`selection_toggle`·`selection_select_all`로 다음 선택을 계산하고, 모델이 바뀌면 `selection_reconcile`로 맞춘다. `move`만 든 목록은 지금과 같다 — Shift는 보이지 않고 Ctrl+화살표·Ctrl+A는 앱 정책으로 흐른다.

다른 목록에 놓으려면 그 목록의 행이나 목록을 감싼 element에 `drop_target`을 단다. payload는 표면 안의 어느 놓을 자리로도 간다 — 받는 쪽이 `dragged_owner`·`dragged_owners`(항목 키)와 `container`(출발 목록)로 무엇이 왔는지 본다. `source`는 눌린 행의 자리표라 그 owner는 키가 아니다 (아래 행 자리표).

## 접근성

목록은 list 역할로 읽히고, 커서가 선 항목의 이름을 목록의 "지금 값"으로 답한다. 행은 list_item이고 선택 상태를 함께 낸다.

**형제 순회는 지금 지어진 행 안이다.** 보조 기술이 목록의 자식을 훑으면 창에 걸치는 범위와 커서 행, 창 밖의 고른 행만 나온다. 그것이 가상화와 맞바꾼 것이다 — 창 밖의 항목은 그 순회로 닿지 않는다. 그래서 "지금 어디에 서 있는가"는 목록 자신이 값으로 말해야 하고, 그 답이 없으면 화면 밖 커서는 보조 기술에 아무 흔적도 남기지 않는다.

### 모델로 답하는 접근성

형제 순회 밖의 질문은 목록이 모델로 답한다 (`access_item_model`, `ui_element::access_items`). 보조 기술이 화면 밖 항목을 찾고, 읽고, 고르고, 화면에 들일 수 있다.

| 질문 | 답하는 것 |
| --- | --- |
| 항목 찾기 (UIA ItemContainer `FindItemByProperty`) | 모델을 훑는다. 다음 항목·이름·골라짐·AutomationId로 찾는다 |
| 고른 항목 읽기 (`GetSelection`) | 모델의 고른 항목 전부, 모델 순서다. 창 밖 상한이 없다 |
| "몇 개 중 몇 번째" (PositionInSet·SizeOfSet·Level) | 모델 전체에서 같은 부모 아래 형제를 센다. 계층이면 깊이도 답한다 |
| 지어지지 않은 항목의 이름·상태·고르기·펼치기 | 그 항목의 행을 tree 밖에 따로 지어 묻는다 (`access_item_probe`) |
| 들이기 (VirtualizedItem `Realize`·`ScrollIntoView`) | 그 행을 창 안으로 흘리는 `scroll` 메시지다. 이미 보이면 할 일이 없다 |

- **항목의 id는 행이 지어지면 서는 자리표와 같다** (`virtual_list_row_id`). 보조 기술이 찾아 쥔 항목이 들인 뒤에 tree의 행으로 이어진다. UIA RuntimeId도 같은 id에서 난다.
- 따로 짓는 행은 지어진 행과 **같은 코드**(`make_row`)다. 이름·고름·실행의 답이 어긋날 수 없다. 다만 앱의 행 내용(`build_row`)과 삼각형은 짓지 않는다. 게시된 뒤에는 앱 함수를 부르지 않는다는 `build_row`의 약속을 지키고, 행 하나의 이름·상태·실행은 내용 없이도 행이 답한다.
- 지어지지 않은 항목은 화면 밖(`IsOffscreen`)이고 사각형이 비었다. 접근 tree의 형제 줄에도 서지 않는다 — 부모(목록)만 있다.
- 실행의 거절은 지어진 행과 같다. 비활성 항목은 할 수 없고, 손이 닿는지는 목록이 답한다 (창 밖 행이 키보드로 닿는 것과 같다).
- 표의 본문은 가상 목록이므로 표도 같다 ([table-design.md](table-design.md)).

몇백 줄짜리 화면이라면 이 맞바꿈을 하지 않는 쪽이 낫다. `list_element`는 모든 행을 tree에 남기므로 순회가 온전하다 ([list-view-design.md](list-view-design.md)).

행 kind가 `list_row`와 갈리는 것도 접근성 때문이다. 가상 목록의 행은 스크롤할 때마다 tree에서 나고 사라지므로, 같은 kind로 두면 보조 기술이 두 목록의 행을 한 이름 공간에서 본다.

### 행 자리표

행의 자리표는 `virtual_list_row_id(목록 owner, 키)`이고, owner는 `목록 owner + U+001F + 키`다. 계층의 삼각형은 `virtual_list_expander_id`로 같은 규약이다. 표의 부품(`table_row`·`table_expander` 등)과 같은 구분자다.

- **키는 목록 안에서만 유일하면 된다.** 버전 관리 도구의 저장소 계층과 변경 표처럼 두 목록이 같은 경로를 보여도 두 행의 자리표가 갈린다. 예전에는 자리표가 (행 kind, 키)라 같은 키가 두 목록에 서면 `ui_tree::duplicate_ids`에 걸렸고, 뒤의 행이 접근 tree에서 빠지고 hover·눌림이 두 목록 사이를 건넜다.
- 행을 자리표로 찾는 앱·test는 이 함수로 짓는다. 자리표를 쪼개 키를 꺼내지 않는다 — 메시지(`select`·`pick`·`drop` 등)는 키를 그대로 싣는다.
- UIA AutomationId(`kind:owner`)에도 목록 owner가 든다. 표 본문의 행은 표 owner가 목록 owner다.
- 모델의 항목 찾기(`access_item_index`)는 제 목록의 자리표만 제 항목으로 안다. 키가 같아도 다른 목록의 행은 아니다.

## 사용 예

```cpp
luil::virtual_list_config config {
    .owner = u8"log",
    .items = model_rows,
    .selected = state.selected,
    .cursor = state.cursor,
    .row_height = 22.0f,
    .scroll_offset = state.scroll,
    .overscan = 2,
    .build_row = [](const luil::virtual_list_item& item, std::size_t, bool selected)
        -> std::unique_ptr<luil::ui_element> {
        luil::label_config text {};
        text.text = item.label;
        text.color = selected ? luil::label_color_role::primary : luil::label_color_role::dim;
        return std::make_unique<luil::label_element>(
            luil::ui_element_id { luil::ui_element_kind::none, item.key }, std::move(text));
    },
    .select = [](const std::u8string& key) { return luil::make_app_action(select_row { key }); },
    .move = [](const std::u8string& key) { return luil::make_app_action(move_cursor { key }); },
    .activate = [](const std::u8string& key) { return luil::make_app_action(open_row { key }); },
    .scroll = [](float delta) { return luil::make_app_action(scroll_log { delta }); },
    .scroll_to = [](float offset) { return luil::make_app_action(scroll_log_to { offset }); },
};
auto list { std::make_unique<luil::virtual_list_element>(std::move(config)) };
```

`move`와 `activate`를 둘 다 뺀 목록은 눈으로만 보는 목록이다 (Tab의 자리도 아니다). `select`를 뺀 목록은 행을 누를 수 없지만 키보드로 훑을 수는 있다 — `list_element`와 갈리는 자리다. 저쪽은 행이 Tab의 자리라 누를 수 없으면 키보드도 서지 않지만, 이쪽은 목록 자신이 자리다.

## 반드시 유지할 불변식

- `items`, `selected`, `cursor`, `scroll_offset`은 앱 상태다.
- `items` 배열은 화면 순서와 keyboard 순서의 정본이다. 창에 걸치는 범위가 아니라 이 배열이 Home/End와 글자 탐색의 범위다.
- 창에 걸치는 행과 커서 행, 창 밖의 고른 행(상한까지)만 tree에 선다.
- 커서 행은 창 밖이어도 반드시 짓는다.
- 행은 모델 차례로 레인에 선다.
- 행은 높이가 있는 첫 배치에서 한 번만 짓는다.
- 앱은 tree를 짓기 전에 `clamp_scroll()`로 스크롤 상태를 다듬는다.
- 창에 걸치는 구간은 반열린 구간이고 `overscan`은 모델의 양끝에 붙어 멈춘다.
- Tab의 자리는 목록 자신 하나이고 행도 스크롤 막대도 자리가 아니다.
- `move`도 `activate`도 없으면 목록은 Tab의 자리가 아니다.
- 화살표는 끝에서 멈춘다 (돌지 않는다). 비활성 항목은 건너뛰고 칸으로 세지 않는다.
- 갈 곳이 없는 키는 빈 action 목록으로 **소비된다.**
- 커서를 옮기는 키는 필요할 때만 스크롤 메시지를 함께 낸다 (이미 보이면 내지 않는다).
- Space·Enter는 커서 행의 `activate`를 낸다. 그 액션은 키보드만의 문이라 목록 자신은 포인터 hit의 답이 되지 않는다.
- 행을 누르면 `select`가 나고, 그 행이 커서가 아니면 `move`가 함께 난다.
- 글자 탐색의 `first`는 controller가 준다. 질의의 길이로 되짚지 않는다.
- 행의 자리표·선택 표시·누름·글자 탐색 이름은 `build_row`가 무엇을 돌려주든 목록의 것이다.
- 항목 key는 목록 안에서 유일하고 frame 간 안정적이다. 행 자리표는 `virtual_list_row_id(목록 owner, 키)`라 다른 목록과 키가 겹쳐도 된다.
- 보조 기술의 항목 찾기·선택 읽기·위치는 모델이 답하고, 그 항목의 id는 행이 지어지면 서는 자리표와 같다.
- 게시된 뒤 모델로 답할 때는 `build_row`를 부르지 않는다.

## 큰 선택

행이 수만~수십만 줄인 목록에서 모두 고르기를 해도 frame 비용이 선택 크기에 비례하지 않아야 한다.

- `selection` vector는 element마다 한 번 키 전체로 찾기 표를 짓는다. 행 짓기·선택 읽기·항목 물음이 그 표를 함께 쓴다. 표를 짓는 일 자체는 선택 크기에 비례한다.
- `virtual_list_config::selection_view`는 앱이 이미 쥔 구조에 묻기만 한다. `contains(key)`는 O(1)이어야 하고, `count`는 고른 항목 수다. 게시된 tree는 여러 thread가 읽으므로 불변 상태(공유 포인터로 쥔 집합)에서만 답한다.
- 만드는 도우미가 둘이다. `virtual_list_selection_of(keys)`는 키 집합 하나로, `virtual_list_selection_all_except(excluded, total)`는 "모두 고름에서 빠진 키"로 답한다. Ctrl+A가 모델 크기와 무관한 상태로 남는다.
- 창 밖의 고른 행은 창에서 바깥으로 가까운 쪽부터 훑는다 (위아래 거리가 같으면 위가 먼저). 상한(64)이나 `count`에서 창 안과 커서의 고른 행을 뺀 수에 닿으면 멈춘다. 모두 고른 목록은 창 곁에서 바로 상한을 채운다.
- `selected`가 다중 선택에도 들어 있으면 한 번만 센다. 커서를 찾으면서 이미 없거나 비활성인 것으로 확인한 단일 키도 다시 찾지 않는다.
- 고른 것이 없으면(`count` 0, `selected` 빔) 묻지 않는다.
- 모델이 답하는 선택 읽기(`access_selected_indices`, UIA `GetSelection`)는 답이 곧 고른 항목 전부라 모델을 한 번 훑는다. 항목마다 O(1)로 묻고, 선택 크기는 곱해지지 않는다. 항목 물음(`access_item_probe`)은 그 키 하나만 묻는다.
- `count`가 실제보다 크면 훑기가 덜 일찍 멈출 뿐이다. 작으면 창 밖의 고른 행을 덜 짓는다.

```cpp
auto excluded { std::make_shared<const std::unordered_set<std::u8string>>(state.deselected) };
config.multiple_selection = true;
config.selection_view = state.all_selected
    ? luil::virtual_list_selection_all_except(excluded, state.selectable_count)
    : luil::virtual_list_selection_of(state.selected_keys);
```

[access_multiple_selection_tests.cpp](../tests/access_multiple_selection_tests.cpp)의 `[large-selection]`이 10만 줄 모두 고르기에서 묻는 횟수가 창과 상한만큼임을 본다.

## 모델 크기 계측

걸치는 구간(`virtual_list_visible_range`)·행 자리(`virtual_list_row_span`)·내용 높이(`virtual_list_content_height`)는 앞에서부터 높이를 더해 답하므로 frame마다 **모델 크기에 비례**한다. 더하기뿐이라 행을 짓는 것보다 훨씬 싸지만, 수십만 줄이 넘는 모델에서 그 비례가 실제로 frame 예산을 먹는지는 재 본 적이 없다. 그래서 캐시를 먼저 넣지 않고 먼저 잰다.

[virtual_list_benchmark_tests.cpp](../tests/virtual_list_benchmark_tests.cpp)가 10만·100만 줄(열 줄마다 두 배 높이)에서 세 함수와 "끝자락에서 frame 하나 짓고 배치하기"를 잰다. 기본 실행에서는 숨는 태그(`[.]`)라 Release 구성에서 따로 돌린다.

```powershell
build\vs2026-tests-release\tests\Release\luil_core_tests.exe "[benchmark][list]" --benchmark-samples 20
```

| 모델 | 내용 높이 | 끝자락 걸치는 구간 | 마지막 행 자리 | frame 하나 | 잰 날·기계 |
| --- | --- | --- | --- | --- | --- |
| 10만 줄 | 측정 전 | 측정 전 | 측정 전 | 측정 전 | |
| 100만 줄 | 측정 전 | 측정 전 | 측정 전 | 측정 전 | |

**판단 기준.** 100만 줄의 "frame 하나"가 Release에서 1ms를 넘으면 누적 높이 캐시를 넣는다. 캐시는 `shared_items`의 동일성(같은 `shared_ptr`)에 묶어 모델이 바뀌지 않는 frame에서 다시 더하지 않게 하고, 구간 찾기는 이진 탐색이 된다. 넘지 않으면 지금 구조를 둔다. 캐시가 frame 사이에 살 자리가 필요하므로 `text_area_wrap_cache`처럼 앱이 넘기는 값이 될 가능성이 크다.

## 검증 지침

[virtual_list_element_tests.cpp](../tests/virtual_list_element_tests.cpp)는 다섯 순수 함수(내용 높이·행 자리·걸치는 구간·걸음·글자 탐색)를 창도 tree도 없이 검증하고, 그 위에서 만 줄 모델의 실현 범위, 창 밖 커서 행, 막대까지 뺀 단일 Tab 자리(`activate`만 든 목록이 자리인 것과 둘 다 없으면 자리가 아닌 것을 함께), 커스텀 행의 소유 경계, 방향키·Page·Home/End의 메시지 짝, Space·Enter가 내는 커서 행의 실행과 행 아래 빈 자리를 누른 것이 아무것도 내지 않는 것, 행 누름이 내는 `select`+`move` 짝, 모델 전체를 도는 글자 탐색과 한글 이름에서 같은 글자가 후보를 도는 것, 범위 밖 스크롤의 다듬기를 확인한다.

[virtual_list_access_tests.cpp](../tests/virtual_list_access_tests.cpp)는 천 줄 모델에서 지어지지 않은 항목의 id·색인·이름, 창 밖 상한보다 많은 선택 읽기, 따로 지은 행의 상태·실행과 `build_row`를 부르지 않는 것, 들이기의 스크롤 양, 평평한 목록과 계층의 형제 자리, 같은 키를 보이는 두 목록의 행 자리표가 갈리고 각 모델이 제 행만 아는 것을 확인한다. UIA 쪽(찾기·읽기·들이기와 들인 뒤 같은 provider가 tree의 행으로 답하는 것)은 [uia_provider_tests.cpp](../tests/uia_provider_tests.cpp)다.

[virtual_list_item_role_tests.cpp](../tests/virtual_list_item_role_tests.cpp)는 받는 역할과 그 밖의 값, 걸음·글자 탐색·실물 ↓가 제목을 건너뛰는 것, 제목·구분 줄의 역할·고름 없음·액션 없음, 항목만 세는 자리와 창 밖 대리 행, 기본 구분선의 raster(배율 1·1.5·2)를 확인한다. UIA의 Header·Separator 형식과 SelectionItem·자리 없음은 [uia_provider_tests.cpp](../tests/uia_provider_tests.cpp)다.

키 처리 순서(값 step이 묶음보다 앞이라는 것)와 글자 탐색의 질의 규칙은 [ui_interaction_tests.cpp](../tests/ui_interaction_tests.cpp)가 함께 확인한다.

사용 예는 [lists_page.cpp](../examples/demo/lists_page.cpp)의 세 번째 판(`make_log_panel`)에서 볼 수 있다 — 만 줄이 넘는 모델이 `list_element`로 만든 두 목록과 한 화면에 나란히 선다.

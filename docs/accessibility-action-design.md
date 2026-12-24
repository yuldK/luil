# 접근성 동작

UI Automation 동작은 pointer와 keyboard 입력이 사용하는 element 동작 및 application dispatch 경로를 함께 사용한다. 접근성 계층은 UIA 요청을 플랫폼 중립적인 `access_request`로 변환하고, 현재 element에 실행 계획을 요청한 뒤 생성된 `input_action`을 소유 window의 정상 처리 순서에서 전달한다.

공개 계획 API는 [`include/luil/ui/accessibility.h`](../include/luil/ui/accessibility.h)에 있으며, UIA pattern 실행은 [`src/win32/uia_provider.cpp`](../src/win32/uia_provider.cpp)에 구현되어 있다.

## 명령

`access_command`는 다음 동작을 정의한다.

- `invoke`: 상태가 없는 명령을 실행한다.
- `toggle`: checked 상태를 반전한다.
- `select`: 단일 선택 항목을 선택한다.
- `expand`, `collapse`: disclosure 상태를 절대값으로 요청한다.
- `set_value`: 숫자 값을 절대값으로 요청한다.
- `move_previous`, `move_next`: 순서를 바꾸는 항목을 한 자리 옮긴다. UIA에는 대응하는 pattern이 없어 Windows provider는 내지 않는다 ([순서 바꾸기의 키보드와 보조 기술](keyboard-reorder-design.md)).

`access_request::value`는 `set_value`에서만 의미가 있다.

`plan_access_request(element, request)`의 결과는 세 가지로 구분된다.

- `nullopt`: element가 동작을 수행할 수 없다.
- 빈 vector: 요청은 유효하지만 이미 요청한 상태다.
- 비어 있지 않은 vector: 이 동작들을 dispatch한다.

이 구분은 UIA의 절대 상태 연산에 필요하다. 이미 선택된 항목을 선택하거나 열린 그룹을 다시 열어도 반대 상태로 바뀌지 않고 성공한다. Invoke에는 이미 실행된 상태가 없으므로 빈 invoke 계획은 유효하지 않다.

## Element 구현

Element는 `access_actions(request)`를 override하고 일반 입력과 같은 callback으로 가능한 동작을 만든다. `plan_access_request`는 공개된 semantic 상태가 요청을 지원하는지 먼저 확인한 뒤 element에 동작을 요청한다.

상태와 기능은 서로 일치해야 한다.

- `checked`가 있으면 Toggle을 제공할 수 있다.
- `selected`가 있으면 SelectionItem을 제공할 수 있다.
- `expanded`가 있으면 ExpandCollapse를 제공할 수 있다.
- `range`가 있으면 RangeValue를 제공할 수 있다.
- invoke 동작이 있는 상태 없는 button, link, menu item은 Invoke를 제공할 수 있다.

상태를 공개하는 것만으로 쓰기가 허용되지는 않는다. Progress bar는 range를 공개하면서 set-value 동작을 반환하지 않아 읽기 전용일 수 있다. Dropdown은 일반 toggle click과 별도로 절대 open/close 동작을 제공해야 신뢰할 수 있는 Expand와 Collapse를 공개할 수 있다.

글 없는 아이콘 토글(`button_config::toggle`)은 `active`를 `checked`로 싣는다. 글자 토글(`check_style::toggle_button`)과 같이 Toggle 패턴으로 읽히고 Invoke는 내걸지 않으며, Toggle은 단추의 클릭 액션이다. `toggle`이 거짓이면 `active`는 모양뿐이다.

컨텍스트 메뉴는 보조 기술(`ShowContextMenu`)·Shift+F10·메뉴 키(`key_code::context_menu`, Win32 `VK_APPS`)가 같은 액션을 연다 — 요소의 `right_click`이다. 접근 명령은 그 요소 자신의 액션을 묻고, 키는 초점부터 바깥으로 올라가 가장 가까운 메뉴 임자를 찾는다 (초점을 쥔 목록은 커서 행을 겨냥한다 — `keyboard_context_menu_target`). 클릭(`left_click`)으로 대신하지 않는다.

Radio button과 list 또는 tab item은 toggle이 아니라 selection 의미를 사용한다. 이를 포함하는 list, tab list, radio group은 Selection을 제공한다. 기본은 단일 선택이다. `CanSelectMultiple`은 false이고, 선택 항목 제거와 현재 선택을 대체하지 않는 항목 추가는 유효하지 않다.

### 다중 선택

container가 `access_info::multiple_selection`을 알리면 여러 항목을 함께 고르는 container다. `CanSelectMultiple`은 true, `IsSelectionRequired`는 false이고 `GetSelection`은 골라진 항목 모두를 낸다. `virtual_list_config::multiple_selection`이 이 값을 켜고 `selection`의 키들을 고른 행으로 그린다.

그런 container의 항목에서 UIA 명령은 각각 접근 명령으로 요소에 온다. Provider가 container에 물어 `access_request::multiple_selection`을 싣는다.

| UIA | 접근 명령 | 이미 그 상태면 | 요소가 답하지 않으면 |
| --- | --- | --- | --- |
| `Select` | `select` ("이것 하나만") | 다중 선택에서는 그래도 요소에 간다 | 기본 실행(클릭) |
| `AddToSelection` | `add_to_selection` | 할 일 없음 (S_OK) | `UIA_E_INVALIDOPERATION` |
| `RemoveFromSelection` | `remove_from_selection` | 할 일 없음 (S_OK) | `UIA_E_INVALIDOPERATION` |

더하기·빼기는 목표 상태를 나르는 절대 명령이라 클릭(뒤집기)으로 대신하지 않는다. 요소는 `ui_element::set_access_handler`로 명령을 앱 메시지로 옮긴다. 가상 목록은 `add_to_selection`·`remove_from_selection` factory가 그 자리다. 그 factory가 없으면 가상 목록은 `pick`을 Ctrl+누름의 문맥으로 부른다 — 포인터 사용자가 하나 더 고르거나 빼는 몸짓이 그것이고, 이미 그 상태인 명령은 계획이 먼저 거르므로 Ctrl+누름의 뒤집기가 목표 상태와 어긋나지 않는다. 그냥 누름(이것 하나만)으로는 대신하지 않는다. 다중 선택을 알리는 목록이 더하기를 받지 못해 보조 기술이 매번 실패하는 일을 막는다. 앱이 어느 쪽도 처리하지 않으면 지금처럼 무효다. 단일 선택 container의 항목도 같은 길을 타지만 받는 앱이 없으므로 결과는 이전과 같다 — 골라진 것을 더하면 할 일이 없고, 그 밖은 무효다.

## UIA pattern 계약

Provider는 element의 현재 semantic 정보가 지원하는 pattern만 공개한다.

| UIA pattern | 조건 | 동작 |
| --- | --- | --- |
| Invoke | invoke 계획이 있는 상태 없는 button, link, menu item | `invoke` |
| Toggle | `checked`가 있음 | `toggle` |
| (`IRawElementProviderSimple2::ShowContextMenu`) | 모든 요소 | `show_context_menu` — 요소의 `right_click`, 없으면 `UIA_E_INVALIDOPERATION` |
| SelectionItem | `selected`가 있음 | `select` |
| Selection | role이 list, tab list, radio group | 선택된 child 조회 |
| ExpandCollapse | `expanded`가 있음 | `expand` / `collapse` |
| RangeValue | `range`가 있음 | range 조회, 계획이 있을 때만 쓰기 |
| Value | edit, combo box 또는 비어 있지 않은 text value | 값 조회, edit는 text 경로로 쓰기 |
| Text | editable element에 text-input document가 있음 | text range 공개 |
| ScrollItem | 흘리는 창 안에 있고 그 창이 세운 막대가 아님 (`access_scroll_item`) | 그 창을 이 자리가 보이도록 흘린다 |

ScrollItem은 초점 되살리기와 **같은 길**을 탄다. 얼마나 흘릴지는 그 창이 답하고(`route_reveal`), 이미 보이면 아무 동작도 dispatch하지 않고 S_OK다 — 다른 절대 명령이 "이미 그 상태"에 답하는 것과 같은 규약이다. 흘리는 창이나 표면이 없으면 패턴을 내걸지 않고, 그래도 호출되면 `UIA_E_INVALIDOPERATION`이다. 작업 영역보다 긴 popup처럼 표면도 흐르면, 내부 스크롤 뒤 대상이 보일 구간(`route_reveal`의 `revealed_bounds`)을 이어서 들인다. 내부 컨테이너 전체를 기준으로 삼으면 컨테이너가 viewport보다 클 때 항목이 반대쪽 끝에 가려진다.

**`scroll_source`를 세우는 element만 대상이다.** `scroll_area_element`, `list_element`, 그리고 안에 scroll area를 두는 `virtual_list_element`가 그 창이다. 셋 다 흘릴 것이 있을 때만 창이 되므로 짧은 목록의 행에는 패턴이 서지 않는다 — 들일 자리가 없는 명령을 내걸지 않는 것이 "상태와 기능은 서로 일치해야 한다"의 같은 자리다. 앱이 `scroll_route` 표로만 흘리는 자기 컨테이너는 여전히 대상이 아니다. 그 경로까지 열려면 focus가 그러듯 요청을 input controller와 policy로 보내야 한다.

**그 창의 막대는 그 창의 내용이 아니다.** 창이 자기 안에 세우는 손잡이라 배치로는 창 안에 있지만, 자기를 자기 안으로 들이라는 명령은 없는 일이다. 거르는 것은 **그 창이 세운** 막대뿐이라 창의 직계 자식만 묻는다 — 내용은 언제나 안쪽 창 아래에 살고, 짧아서 스스로 창이 되지 못한 안쪽 목록의 막대는 바깥 창이 들일 수 있는 자리라 그대로 대상이다. 역할만 보고 막대를 통째로 거르면 그 자리를 함께 잃는다. 내걸 때와 실행할 때가 같은 술어(`access_scroll_item`)를 쓴다.

Pattern 제공 여부와 쓰기 가능 여부는 별도로 판정한다. RangeValue의 `get_IsReadOnly`는 set-value 계획이 있는지 확인한다. Provider는 NaN, infinity, 공개된 최솟값과 최댓값 범위를 벗어난 값을 거부한다. 값·최솟값·최댓값·`SmallChange`·`LargeChange`와 값이 바뀐 이벤트의 옛 값·새 값은 float를 되읽을 수 있는 가장 짧은 십진 표기를 거쳐 double로 내보낸다. float를 그대로 옮기면 평균 별점 4.3이 4.30000019로 읽힌다. 범위 검사의 경계도 읽어 준 그 값으로 견주어, 클라이언트가 읽은 최솟값을 그대로 되돌려 정해도 범위 안이다.

Value에서 combo box와 그 밖의 textual value는 읽기 전용이다. Edit는 element가 text input을 공개하고 application의 `interaction_policy`가 `text_input_target`을 찾을 때만 쓸 수 있다. `SetValue`는 TSF와 같은 application 편집 경로를 거치는 replace-all 요청이 된다.

## 도달 가능성과 오류

실행 직전에 provider는 현재 tree에서 id를 다시 찾고 `enabled()`와 `access_reachable(tree, id)`를 확인한다. Element와 모든 ancestor가 visible이어야 하고, 활성 focus trap이 있으면 그 안이 자리다. 따라서 automation은 modal overlay 뒤의 control을 실행할 수 없다. scrim이 덮은 뒤의 control은 접근 tree에도 없어([접근성](accessibility-design.md#modal-뒤의-내용)) 쥐고 있던 참조가 `UIA_E_ELEMENTNOTAVAILABLE`을 받는다. Viewport 밖으로 clip된 것만으로는 도달 불가능해지지 않는다. Keyboard focus가 해당 항목을 화면에 나타낼 수 있기 때문이다.

**Trap 밖이어도 pointer가 닿으면 도달 가능하다.** Modal host는 자기가 받은 자리만 덮으므로 그 밖에 남는 caption 버튼은 사람이 그대로 누른다. Trap만 보고 거절하면 보조 기술만 창을 닫지 못해 "UIA로 할 수 있는 일은 사람이 할 수 있는 일의 부분집합이다"가 거꾸로 선다. 그래서 trap 밖의 element에는 같은 질문을 pointer에게 다시 묻는다: 이 상자 안을 눌렀을 때 답이 이 element인가. 묻는 술어는 **사람이 쓰는 그것**이다(`ui_tree::hit_test`) — 좌표 질의(`access_element_at`)는 역할이 있는 것에서 멈추므로, 눌러도 그대로 통과하는 이름표가 위에 떠 있기만 해도 사람은 누르는데 보조 기술만 거절당한다. 상자는 아홉 자리로 훑는다. 가운데 한 점만 보면 절반이 덮인 버튼을 거절하는데, 사람은 드러난 쪽을 그대로 누르기 때문이다. 창 전체를 덮는 modal에서는 scrim이 `hit_opaque`로 hit을 흡수해 여전히 거절이다.

UIA 경계는 실패 원인을 다음과 같이 구분한다.

- element, surface 또는 tree가 없음, 접근 tree에 없음(modal이 덮어 막은 것 포함): `UIA_E_ELEMENTNOTAVAILABLE`
- disabled이거나 현재 도달할 수 없음: `UIA_E_ELEMENTNOTENABLED`
- 지원하지 않는 동작: `UIA_E_INVALIDOPERATION`
- 의미상 읽기 전용인 text 또는 숫자 값: `E_ACCESSDENIED`
- 잘못된 pointer, 숫자 또는 range 인자: 대응하는 COM argument 오류

## Dispatch와 재진입

UIA 호출은 window sizing loop, system menu, paint 또는 다른 automation event 처리 중에 들어올 수 있다. 이때 반환된 window command를 즉시 실행하면 활성 COM stack 아래의 surface가 파괴되거나 바뀔 수 있다.

`window_surface`는 계획된 동작을 pending 목록에 추가하고 `access_dispatch_message`를 post한다. Window가 정상 message 순서에서 이를 처리할 때 각 동작을 `surface_context::dispatch_action`으로 보낸다. App message, UI command, clipboard request는 원래 목적지를 유지한다.

Provider는 동작 목록을 dispatch한 뒤 Invoke event를 알린다. Checked, selected, expanded, range, text value 같은 상태 변화는 이후 published frame의 접근성 snapshot 비교로 알린다. Application logic이 동작을 처리하기 전에 상태가 바뀌었다고 보고하지 않기 위한 순서다.

눌러서 하는 명령(Invoke·Toggle·Select)은 동작 목록을 `access_click_event { id, surface, time, actions }`에 실어 input pump에 post한다. Controller는 그 요소가 지금 tree에 있고 활성이면 `interaction_policy::on_click`을 부르고 동작을 낸다. 마우스로 누를 때와 같은 자리, 같은 순서(훅 다음 동작)라 클릭 대상으로 상태를 잇는 앱이 보조 기술로 누른 것도 같은 대상으로 본다. 표면이 동작을 따로 배분하면 훅과 동작의 앞뒤가 스케줄링에 달린다. Tab의 자리가 아닌 요소는 초점이 서지 않아 초점으로 대신 알 수 없다. 정책은 input thread의 것이라 UI thread의 provider가 직접 부르지 않는다. 요소가 그 사이 사라졌으면 훅 없이 동작만 낸다. 지어지지 않은 model 항목은 tree에 없어 훅 없이 surface가 배분한다.

## Focus 요청

UIA `SetFocus`는 input controller의 mutable interaction state를 바꾸므로 action dispatch와 별도 경로를 쓴다. Surface는 `access_focus_event { id, surface }`를 input pump에 post한다. Controller는 현재 tree를 다시 찾고 focusable이며 도달 가능한 target에만 logical focus를 공개한다. 이 경로는 secondary window와 popup에서도 surface identity를 유지한다. 이미 제거된 target에는 focus가 가지 않는다.

## Text 편집

편집 가능한 Value와 Text provider는 TSF와 같은 document source를 사용한다. Provider는 application text target을 찾고 도달 가능성과 enabled 상태를 검사한 뒤 element를 직접 변경하지 않고 `replace_all` 요청을 전달한다. 다음 application frame이 새 text, caret, selection을 제공한다.

Text range provider는 document pointer 대신 element id와 UTF-8 byte offset을 보관한다. 각 query에서 현재 표시된 document를 다시 찾고 offset을 유효한 character 경계로 제한한다. 따라서 immutable tree가 다시 만들어져도 automation client가 range를 안전하게 보유할 수 있다.

## 검증

[`tests/accessibility_tests.cpp`](../tests/accessibility_tests.cpp)는 command 계획, 멱등적인 select와 disclosure 요청, 읽기 전용 range, pattern 공개, disabled 및 modal 거부, 지연된 action 전달, surface별 focus, selection container 규칙, text replacement, range 이동, geometry, change event를 검증한다.

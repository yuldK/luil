# UI Automation 접근성

Luil은 각 Win32 surface를 UI Automation fragment로 공개한다. Element는 `access_info`로 플랫폼 중립적인 의미를 설명하고, Win32 provider가 이를 UIA control type, property, pattern, navigation, hit testing, event로 변환한다.

공개 접근성 모델은 [`include/luil/ui/accessibility.h`](../include/luil/ui/accessibility.h)에 선언되어 있다. Windows provider는 [`src/win32/uia_provider.h`](../src/win32/uia_provider.h)와 [`src/win32/uia_provider.cpp`](../src/win32/uia_provider.cpp)에 구현되어 있다. 실행 가능한 pattern은 [접근성 동작](accessibility-action-design.md)에서 설명한다. macOS(VoiceOver)의 짝은 [macOS 절](#macos-voiceover)에 있다.

## Element 설명

모든 `ui_element`는 `accessibility()`를 구현하고 `access_info`를 반환한다.

- `role`: element의 의미
- `name`: 접근 가능한 label
- `checked`, `selected`, `expanded`: 선택적 상태
- `mixed`: 일부만 켜진 체크다. 참이면 `checked`의 값과 무관하게 UIA ToggleState_Indeterminate로 읽힌다 (삼상 체크박스, `check_config::mixed`)
- `range`: 숫자 최솟값, 최댓값, 현재 값
- `value`: 현재 text value
- `heading_level`: 제목(`heading`)의 수준이다 (1~9). 다른 역할에서는 뜻이 없다

선택적 상태가 없으면 해당 개념과 UIA pattern이 적용되지 않는다. `false`는 상태가 존재하고 현재 값이 false라는 뜻이다. Enabled와 focusable 상태는 `access_info`에 중복 저장하지 않는다. Provider가 `ui_element::enabled()`와 `focusable()`을 직접 읽어 일반 입력과 접근성 응답을 일치시킨다.

Application element는 가장 가까운 semantic role과 실제로 유지할 수 있는 상태만 반환해야 한다. 설명 없는 image와 구조 전용 layout panel은 일반적으로 `access_role::none`을 반환한다.

**누를 수 있는 그림은 단추다.** 왼쪽 클릭 액션을 건 `image_element`·`glyph_element`는 image가 아니라 button으로 선다. image 역할에는 누름이 없어(Invoke·AXPress가 서지 않는다) 그림 단추가 보조 기술에서 눌리지 않고, 설명이 없으면 Tab은 닿는데 읽을 요소가 없다. 이름은 `set_access_name`, `description`, `access_name()`(검색 글, tooltip) 순이다. 하나도 없으면 다른 element의 기본 규칙처럼 접근 tree에 세우지 않는다.

**펼침은 접을 수 있는 것만 알린다.** `expanded`가 있으면 provider가 ExpandCollapse를 내걸므로, 접을 길이 없는 `group_element`(`toggle`도 `set_collapsed`도 없음)에는 싣지 않는다. 키보드 초점은 묶음이 아니라 제목 줄에 서므로 `set_collapsed`가 있으면 제목 줄도 같은 `expanded`를 싣고 펼치기·접기를 절대 메시지로 받는다. 화면 읽기가 초점 자리에서 상태와 그 변화를 듣는다. `toggle`만 있는 묶음의 제목 줄은 `expanded` 없는 단추다. 상태를 든 요소는 누름 대신 펼치기·접기로 실행하는데([접근성 동작](accessibility-action-design.md)의 `invokable`), 절대 메시지가 없는 줄에 실으면 누를 길이 사라진다. 아래 시트의 손잡이는 전체 높이가 펼쳐진 상태인 button이다 ([시트](sheet-design.md#끌기-없이-멈춤점-옮기기)).

**이름의 원천은 한 술어다.** 자기 글을 그리는 element(button, label, list row)는 그 글이 곧 이름이다. 글을 세우지 않는 element(list, grouped list, menu, tab bar, scroll bar, slider, progress, split handle, 라벨 없는 check)는 `ui_element::access_name()`이 답한다. `set_access_name` → `search_label` → tooltip 순서다. Tooltip을 이름으로 쓰려면 화면에 글 상자가 떠야 하므로, 화면에 뜨지 않는 이름의 자리를 따로 둔다. Container가 자기 안에 세우는 부품(list와 scroll area의 막대, table의 머리글·본문·두 막대, text area의 두 막대)은 application이 손댈 수 없으므로 container의 이름을 물려받는다. Text area는 이름이 없으면 안내 글로 읽히므로 막대도 그 글을 읽고, 둘 다 없으면 빈 이름이다. 사이드바의 폭 손잡이는 물려받을 이름이 없어 `sidebar_config::handle_access_name`이 이름이다. 비면 빈 이름이고 기본 문구를 넣지 않는다. 키보드 초점을 받는 부품이므로 `resize`를 주는 앱은 이름도 준다. 분할 손잡이의 지금 길이와 범위는 앱이 줄 때에만 선다(`split_handle_config::range`, 사이드바는 `sidebar_config::handle_range`). 도킹 패널이 만드는 분할 손잡이는 배치가 길이를 알므로 스스로 알린다. 서면 RangeValue와 값 알림이 따라온다 ([값 조절](value-step-design.md)).

**앱이 단 이름은 보이는 글보다 앞선다.** 보이는 글이 줄었거나("a-rea…view ×") 맥락 없이 짧을 때("체크", "열기") 보조 기술에는 완전한 이름("a-area-review 필터 풀기", "파일 3 선택")을 준다. 글자 단추·체크·라디오·토글·드롭다운은 `set_access_name`이 있으면 그것을 이름으로 쓰고(`ui_element::explicit_access_name`), 없으면 보이는 글이다. 물러서는 원천(`search_label`·tooltip)은 보이는 글보다 앞서지 않는다. 드롭다운은 이름을 받으면 안내 글(placeholder)을 도움말로 물린다 — tooltip이 있으면 그것이 도움말이다. 안에 닫기 단추를 짓는 합성 요소(dialog 캡션·info bar·teaching tip)는 `close_access_name`으로 단추의 이름을 툴팁과 따로 받는다. "이름은 동작, 툴팁은 이름 + 단축키"(이름 "설정 닫기", 툴팁 "닫기 (Esc)")를 지키는 자리다.

**구조 요소는 역할을 받아 영역으로 선다.** `ui_element::set_access_role`은 레이아웃 컨테이너(stack·panel·layer·sidebar)를 "탐색 영역"·"필터 도구 모음" 같은 자리로 세운다. 받는 역할은 구조를 말하는 `pane`·`group`·`navigation`·`tool_bar`·`list`·`status_bar`뿐이고, 상태와 동작이 있는 역할(단추·체크 등)은 받지 않고 `none`으로 둔다 — 상태를 싣지 않는 거짓 컨트롤이 된다. 이름은 `set_access_name`이고 자식은 그 아래 접근 tree에 그대로 선다. 기본 `accessibility()`가 읽으므로 자기 역할을 답하는 element에는 뜻이 없다. 누를 수 있고 이름이 있어 단추로 승격되던 컨테이너도 역할을 받으면 그 역할이 앞선다.

Modal dialog(`modal_host_config::name`)와 선택 묶음(`choice_group_config::name`)의 이름도 application이 준다. 화면 읽기는 dialog가 뜨는 순간 그 이름을 말하고, 묶음의 이름이 "무엇을 고르는 중인가"를 답한다 — 항목의 "선택됨"만으로는 반쪽이다. Library가 지어낼 수 있는 말이 아니라 비면 이름 없이 선다.
**자식으로 지은 컨트롤은 잎으로 접는다.** 이름표·아이콘·꼬리 글을 자식 element로 지어 그린 카드나 단추는 기본으로 그 자식들이 접근 tree에 함께 서서, 보조 기술이 "단추 하나"를 여러 조각으로 읽는다. `ui_element::set_access_leaf(true)`는 그 요소를 접근 tree의 잎으로 세운다.

- 접근 자식(`access_children`·`ui_tree::access_children_of`)이 비고, 자식 id는 형제 줄(`access_sibling_of`)에 서지 않는다. 좌표 질의(`access_element_at`)는 잎 안의 어느 점이든 잎에서 멈춘다.
- 화면·hit test·키보드 초점은 그대로다. 안쪽 자식이 초점을 쥐면 보조 기술에는 가장 바깥 잎이 초점으로 보인다 (`access_focus_target` — Windows의 `GetFocus`·`HasKeyboardFocus`·초점 이벤트가 이 답을 쓴다).
- 요소 자신의 역할은 그대로다. 구조(`none`)인 요소를 잎으로 두면 접혀 올라올 자식이 없으므로 가지가 통째로 접근 tree에서 빠진다. 키보드 초점이 이 안이나 잎 밖의 역할 없는 구조 요소처럼 받아 줄 잎이 없는 자리로 가면, 초점을 묻는 질의에는 없다고 답하고(`GetFocus`는 빈 답, `HasKeyboardFocus`는 어디서도 거짓) 초점 이벤트는 보내지 않는다. 접근 tree에 알릴 요소가 없기 때문이다. 클라이언트는 다음 초점 이벤트가 올 때까지 직전 요소를 마지막 초점으로 기억한다.
- 보이는 경로의 색인(`visibly_contains`)에는 자식이 그대로 남는다. 초점 유효성과 hit test가 같은 색인을 읽기 때문이다.
- 접근 tree에 실제로 선 자리(`access_contains`)만 기존 UIA 참조로 다시 읽고 실행할 수 있다. 화면 밖의 가상 항목은 목록이 접근 tree에 남아 있고 잎이 아닐 때만 모델로 답한다.

## Role과 UIA control type

| Luil role | UIA control type |
| --- | --- |
| `button` | Button |
| `link` | Hyperlink |
| `check_box`, `radio_button` | CheckBox, RadioButton |
| `toggle_switch` | Toggle 의미를 가진 Button |
| `slider`, `scroll_bar`, `progress` | Slider, ScrollBar, ProgressBar |
| `handle` | Thumb |
| `image`, `edit`, `combo_box` | Image, Edit, ComboBox |
| `list`, `list_item` | List, ListItem |
| `tab_list`, `tab` | Tab, TabItem |
| `radio_group`, `group` | Group |
| `menu`, `menu_item` | Menu, MenuItem |
| `title_bar`, `dialog` | TitleBar, Window |
| `alert`, `static_text` | Text |
| `heading` | HeadingLevel 속성을 단 Text |
| `tree`, `tree_item` | Tree, TreeItem |
| `table`, `data_item`, `header_item` | DataGrid, DataItem, HeaderItem |
| `tool_bar`, `separator`, `status_bar` | ToolBar, Separator, StatusBar |

선택 묶음(`choice_group_element`)은 그리는 style과 무관하게 `radio_group`이다. Radio 행이든 toggle 칸이든 하는 일은 여럿 가운데 하나를 고르는 것이라, 항목은 `radio_button`으로 서고 묶음이 그 선택 container가 된다. Toggle 칸은 트랙 위에 고른 칸만 판이 뜨는 자기 element라, radio 행처럼 `selected`로 자기 선택을 싣는다. 상태를 든 것은 그 상태의 패턴으로 실행하므로([접근성 동작](accessibility-action-design.md)의 `invokable`) toggle 칸의 자리도 Invoke가 아니라 Select다.

`heading`은 글의 제목이다. 화면 읽기는 제목 단위로 건너뛰므로 역할과 함께 수준(`access_info::heading_level`)을 낸다. Platform은 `access_heading_level`로 수준을 읽는다. 적지 않았거나 범위 밖인 수준은 거기서 1~9로 다듬는다 — 제목이라고 말하고 수준이 없으면 제목 이동에서 빠진다. UIA의 Level 속성은 계층의 깊이라 제목에는 쓰지 않는다. `set_access_role`은 제목을 받지 않는다. 수준을 함께 줄 자리가 없기 때문이다. `label_element`는 `label_config::heading_level`이 0보다 크면 같은 역할과 수준을 낸다.

긴 글은 블록마다 조각으로 낸다. 문서 전체를 이름 하나로 내면 처음부터 끝까지 한 덩어리로 듣는 수밖에 없다. `markdown_element`는 `group`이고 자식은 문서 순서의 조각이다. 제목은 `heading`, 구분선은 `separator`, 문단·목록 항목·인용·코드 블록은 `static_text`다. 링크는 그 블록 조각의 자식이 아니라 바로 뒤의 형제다 — 글 역할은 보조 기술에 잎이라 iOS에서는 그 안의 요소가 읽히지 않는다. `set_access_leaf(true)`면 문서 전체를 이름으로 읽는 글 하나로 접힌다.

문서에 건 live region은 조각마다 걸려, 새 글이 든 블록만 읽힌다. 블록 여럿이 한꺼번에 들어오면 알림도 여럿이다.

- 조각의 id는 `<owner>/block/<차례>`다. 내용에서 얻은 id는 늘어나는 블록을 frame마다 다른 element로 만들어 provider와 화면 읽기의 자리가 끊긴다. 대신 앞에 블록이 끼거나 빠지면 뒤의 차례가 밀려, 화면 읽기의 자리가 같은 차례의 다른 블록에 선다.
- 차례가 밀린 조각을 모두 읽지 않도록 조각은 `access_info::positional_id`를 단다. 발행본 대조는 이전 발행본의 같은 부모 아래에서 밀려난 글과 같은 글이면 옮겨 온 것으로 보아 알리지 않는다. 빠진 블록도 새로 읽을 글이 없어 알리지 않는다. 블록의 순서만 바뀌어도 알림이 없다.
- 링크는 `access_info::mirrors_text`를 단다. 글이 블록의 글에 이미 들어 있어, 링크가 알리면 같은 글이 두 번 읽힌다. macOS·iOS가 live region의 글을 모을 때(`ax_live_text`)도, iOS가 이름 없는 행·단추의 label을 안쪽 글로 지을 때도 안쪽의 이런 요소를 뺀다.

`tree`와 `table`은 `list`처럼 항목의 선택 container다(`access_selection_container`). 표의 본문은 행을 고르는 DataGrid로 선다. Windows의 `table_element` 본문에는 Grid·Table 패턴도 붙는다.

UIA에는 toggle switch, radio group, alert, 제목 전용 control type이 없다. 이 구분은 상태와 속성, pattern 동작으로 표현한다. `AutomationId`는 element id에서 `kind:owner` 형식으로 만든다. Automation client, focus, frame 간 identity가 이 id에 의존하므로 application은 안정적이고 고유한 element id를 사용해야 한다.

## 접근성 tree

접근성 tree는 arranged element tree를 다음 규칙으로 투영한다.

- invisible branch는 제외한다.
- modal이 덮어 막은 element는 제외한다 ([아래](#modal-뒤의-내용)).
- role이 `none`인 element는 접고 accessible child를 상위로 올린다.
- 같은 element id가 한 tree에 둘 이상 있으면 `ui_tree::find`가 답하는 첫 등록만 sibling 줄에 선다. 나머지는 role이 `none`인 것과 같게 접고 그 accessible child를 상위로 올린다.
- accessible element는 publication 순서를 유지한다.
- parent는 가장 가까운 accessible ancestor이며, 없으면 surface fragment root다.

`access_children`, `access_parent`, `access_sibling`이 이 구조를 공개한다. `ui_tree`는 publish 시 index를 만들어 sibling과 parent navigation이 긴 목록을 매번 순회하지 않게 한다.

중복 id를 접는 것은 진단이 아니라 navigation의 종료 조건이다. Sibling 줄에서의 자리를 id로 되묻으므로 같은 id가 둘 서면 뒤의 element가 앞의 element의 자리를 답하고, `NextSibling`이 이미 지난 자리로 돌아와 client의 child 열거가 끝나지 않는다. Runtime id도 element id에서 나오므로 한 fragment root 안에 같은 runtime id가 둘 생긴다. Element provider의 `FirstChild`와 `LastChild`는 element를 들고 자식을 다시 접지 않고 이 index 줄을 읽는다. 네 방향이 한 줄을 읽어야 앞에서 훑은 답과 뒤에서 훑은 답이 같다.

중복 id 자체는 여전히 application의 결함이다. `ui_tree::duplicate_ids`가 그대로 보고하며, 접기는 화면이 멈추는 대신 뒤쪽 element가 접근성 tree에서 자기 자리를 잃는 형태로 저하시킨다.

Selection container는 반드시 element의 직접 parent일 필요가 없다. `access_selection_container_of`는 바깥쪽으로 가장 가까운 accessible list, tab list, radio group을 찾는다. `access_selected_items`는 선택된 accessible child를 publication 순서로 반환한다.

창에 걸치는 행만 짓는 container(가상 목록과 그 위의 표 본문)는 tree 밖의 항목을 model로 답한다 (`access_item_model`, `ui_element::access_items`). `access_selected_ids`는 그런 container면 model의 선택 전체를, 아니면 `access_selected_items`의 id를 반환한다. `access_item_container_of`는 지어진 행에서 그 model container를 찾는다. 자세한 규칙은 [virtual-list-design.md](virtual-list-design.md#모델로-답하는-접근성)에 있다. Main window, secondary window, popup은 각각 자신의 `HWND`와 surface-local tree에 연결된 fragment root를 가진다.

### modal 뒤의 내용

modal dialog, modal 시트, modal teaching tip이 떠 있으면 뒤의 내용은 접근 tree에 없다. 포인터와 키보드가 막힌 자리를 화면 읽기만 계속 읽으면 사용자가 대화 밖으로 나간 줄 모르고, 눌러도 아무 일이 없는 요소 사이를 걷게 된다. 플랫폼의 modal 속성에 기대지 않고 공용 tree에서 빼므로 모든 provider가 같은 줄을 읽는다.

element가 다음을 모두 만족하면 빠진다.

- 보이는 가둠(`ui_element::focus_trap`)이 있다.
- 그 가둠 안의 `hit_opaque` 자리(scrim) 하나가 element의 보이는 자리를 통째로 품는다. 보이는 자리는 자르는 조상과 창(tree root의 자리) 안에 남은 부분이다. scrim은 창만큼만 크므로 창 밖으로 넘친 부분은 견주지 않는다.
  - 자르는 조상이 모두 잘라 낸 element(흘러 나간 행)는 감싼 것의 답을 따른다.
  - 자르는 조상 없이 창 밖으로 완전히 나간 element는 가장 가까운 창 가장자리가 덮였는지를 따른다. 제목 줄만 드러난 창에서도 modal 아래로 나간 것은 빠지고, 뒤를 막지 않는 가둠에서는 남는다.
- element가 그 가둠보다 먼저 그려진다.

초점의 임자인 가둠(`ui_tree::focus_trap`) 하나만 보지 않는다. dialog 안에 표의 칸 편집기가 서면 초점의 임자는 편집기지만 dialog의 scrim은 여전히 뒤를 막는다.

가둠만으로는 빼지 않는다. 표의 칸 편집기처럼 초점만 가두고 뒤를 막지 않는 것이 있다. 덮이지 않은 자리(modal이 받은 자리 밖의 창 제목 줄과 그 단추)와 가둠 위에 그린 toast·메뉴는 남는다. 남은 것을 감싼 조상도 남는다. 일부만 덮인 element는 드러난 쪽을 사람이 누를 수 있어 남는다.

이 판정은 tree를 지을 때 한 번 하고 `ui_tree`의 접근 색인에 담긴다. 그래서 탐색, `access_contains`, `access_reachable`, `access_element_at`, 발행본이 같은 답을 낸다. `visibly_contains`는 달라지지 않는다. 요소만 받는 `access_children`은 tree를 모르므로 거르지 않는다.

대화가 뜨고 닫히면 뒤의 내용이 빠지고 다시 서는 것이 구조 변화로 나간다. 대화가 떠 있는 동안 뒤의 live region은 알리지 않고, 대화가 닫혀 다시 서면 글을 가진 채 새로 선 것처럼 알린다.

웹뷰의 페이지는 접근 tree 밖의 native view라 따로 읽힌다. iOS는 host가 자리표가 접근 tree에 섰는지(`access_contains`)를 웹뷰 host에 넘겨, 뒤에 남은 페이지를 화면 읽기에서 감춘다. macOS도 같은 답을 넘긴다. AppKit에는 view의 가지를 화면 읽기에서만 감추는 값이 없어, 웹뷰를 품은 그릇 view가 제 접근 자식(`accessibilityChildren`과 탐색 순서)에서 그 웹뷰를 뺀다 ([`content_container.h`](../src/macos/content_container.h)). 자리를 묻는 hit test는 덮인 웹뷰에 닿지 않는다. 덮인 위층은 숨고 덮인 아래층은 구멍이 닫혀 Skia view가 답한다. 첫 응답자는 접근 초점이기도 하므로 그 페이지가 쥔 키보드 초점은 Skia view로 돌린다.

대화의 root는 `access_role::dialog`다. Windows는 이것을 ControlType Window로 낸다. 초점을 가둔 대화상자에는 `IsDialog` 속성을 달고 Window 패턴을 내건다(`IsModal`은 참, 창의 조작은 받지 않는다). 화면 읽기가 대화상자의 제목과 내용을 읽는 근거가 `IsDialog`이고, modal인지를 Window 패턴으로 묻는 client가 있어 둘 다 낸다. 비modal 풍선·시트는 pane이라 어느 것도 달지 않는다. iOS의 `accessibilityViewIsModal` 같은 다른 플랫폼의 modal 속성은 내지 않는다.

## Provider identity와 수명

Element provider는 특정 frame의 element pointer 대신 fragment root와 `ui_element_id`를 보관한다. 모든 query는 surface의 현재 tree에서 id를 다시 찾는다. 이 방식은 immutable frame 모델과 맞으며 tree가 교체되어도 provider를 안전하게 유지한다.

Id가 더 이상 없으면 동작 query는 `UIA_E_ELEMENTNOTAVAILABLE`을 반환한다. Surface detach는 root와 client가 보유한 모든 provider를 무효화한다.

Model container의 항목 provider는 그 container의 id를 함께 보관한다. 현재 tree에 항목 id가 없으면 container의 model이 따로 지은 행(`access_item_probe`)으로 Name, ControlType, 선택·펼침 상태, 실행에 답하고, `IsOffscreen`은 참, rectangle은 비어 있으며, navigation은 parent(container)만 있다. 항목이 지어지면 같은 provider가 tree의 행으로 답한다. 항목 id가 행의 element id와 같기 때문이다. 행이 상태나 값을 싣는 app model이면 Toggle·RangeValue·Value pattern의 읽기와 범위 값 쓰기도 그 probe가 답한다. 내건 pattern이 "없는 요소"라고 답하지 않아야 하기 때문이다. 글은 지어진 칸의 편집 파이프라인으로만 쓰므로 probe의 글 칸은 읽기 전용이라 답하고 Text pattern을 내걸지 않는다. 가상 cell은 선택 말고는 행의 상태를 자기 것으로 답하지 않는다.

Runtime id는 element id의 kind와 owner를 그대로 늘어놓은 정수 배열이다. 가상 cell은 id가 table을 담지 않으므로 본문 owner의 길이와 글을 앞세운다. 값이 id에서만 나오므로 tree가 바뀌어도, 지어지지 않은 model item이어도, 사라졌다가 다시 나타나도 같은 id는 같은 runtime id를 답한다. Root가 번호를 나눠 주고 tree에 없는 것을 거두는 방식은 지어지지 않은 item을 가려낼 수 없어 살아 있는 item의 runtime id를 바꾼다.

Provider는 `ProviderOptions_ServerSideProvider | ProviderOptions_UseComThreading`을 선언한다. UI Automation이 호출을 window STA로 marshal하므로 surface 상태는 UI thread가 소유할 수 있다. 따라서 창 thread는 STA여야 하고, `run_application_window`가 창보다 먼저 그것을 세운다. 세울 수 없으면(MTA로 초기화된 thread) 창을 띄우지 않고 시작 실패로 끝낸다. 잠그지 않은 상태로 provider를 내주지 않으려는 것이다.

## Geometry와 hit testing

`BoundingRectangle`은 ancestor clipping이 반영된 `ui_tree::visible_bounds`에서 시작한다. Provider는 physical client-pixel rectangle을 screen coordinate로 변환한다. Arranged bounds가 이미 physical pixel이므로 display scale을 다시 적용하지 않는다.

`IsOffscreen`도 같은 `visible_bounds`로 정한다. 조상이 통째로 잘라 보이는 자리가 없으면(nullopt이거나 넓이가 0) 참이다. 고정 열 아래로 흐른 칸, 왼쪽 밖으로 흘린 머리글이 그렇다. UIA는 빈 rectangle에서 화면 밖을 정하지 않고 기본값(거짓)을 내므로 provider가 답한다. 보이는 element는 값을 비워 UIA 기본값에 맡긴다.

`ElementProviderFromPoint`는 `access_element_at`을 사용한다. 이 검색은 일반 interaction hit testing과 달리 label이나 progress indicator 같은 읽기 전용 element도 반환할 수 있다. Modal scrim 같은 hit-opaque overlay를 만나면 검색을 중단해 그 아래 content를 해당 지점에 공개하지 않는다.

Clip되거나 hidden인 element의 rectangle은 비어 있다. Scroll viewport 밖의 content는 focus가 화면에 나타낼 수 있다면 keyboard와 automation에서 논리적으로 도달 가능할 수 있다.

## Focus

`HasKeyboardFocus`는 Win32 focus만이 아니라 surface가 알릴 초점을 보고한다. No-activate popup과 embedded WebView의 유효한 focus 상태는 일반 child `HWND`만으로 표현되지 않기 때문이다.

알릴 초점은 `access_announced_focus` 하나가 그 surface로 거른 발행본에서 정한다. 순서는 열린 메뉴의 키보드 강조(`menu_highlight`), 키보드로 선 메뉴 막대의 항목, Luil logical focus다. 메뉴 항목은 초점을 받지 않고 방향키는 logical focus를 옮기지 않으므로, 강조를 알리지 않으면 메뉴를 고르는 동안 보조 기술이 아무것도 듣지 못한다. Logical focus는 바꾸지 않아 키와 글은 그대로 초점 자리로 가고, 접근 실행의 문맥도 logical focus를 싣는다. 초점 event, root의 `GetFocus`, `HasKeyboardFocus`가 같은 답을 쓰며, 알릴 초점이 선 메뉴 항목은 `IsKeyboardFocusable`도 참이다.

강조가 다른 surface의 popup에 있는 동안 나머지 surface는 초점 event를 내지 않고 마지막 알림을 잊는다. 강조가 걷히면 같은 자리라도 다시 알린다. 클라이언트가 마지막으로 들은 자리가 그 메뉴의 항목이기 때문이다. 방금 뜬 popup은 클라이언트가 아직 `WM_GETOBJECT`를 묻지 않았을 수 있으므로, 듣는 클라이언트가 있으면 강조를 알리는 자리에서 fragment root를 먼저 만든다.

`SetFocus`는 focusable이고 도달 가능한 element만 허용한다. COM callback 안에서 focus를 직접 바꾸지 않고 `access_focus_event`를 input pump에 post하며, input controller가 keyboard navigation과 같은 규칙을 적용한다. Logical focus가 바뀌면 surface는 새 accessible element에 `UIA_AutomationFocusChangedEventId`를 보낸다. Surface filter는 다른 window의 focus가 잘못된 fragment에 보고되는 것을 막는다.

## Property, text, change event

Provider는 Name, ControlType, AutomationId, IsEnabled, IsKeyboardFocusable, HasKeyboardFocus, IsControlElement, IsContentElement를 제공한다. Model container의 항목은 PositionInSet, SizeOfSet을, 계층 항목은 Level도 제공한다. 제목은 HeadingLevel을 제공한다. 상태별 값은 해당 UIA pattern을 통해 제공한다.

Model container는 ItemContainer pattern을 제공한다. `FindItemByProperty`는 property 없음(다음 항목), Name, SelectionItemIsSelected, AutomationId로 model 전체를 찾고, 그 밖의 property는 `E_INVALIDARG`로 거절한다. 그 항목은 VirtualizedItem pattern을 제공하며 `Realize`는 그 행을 창 안으로 흘리는 scroll 동작을 dispatch한다. Container의 `GetSelection`은 model의 선택 전체를 반환한다. 칸 좌표와 열 머리글은 [표의 접근성](table-design.md#접근성)을 따른다.

Text-input document가 있는 editable text element는 Value와 Text pattern을 제공한다. Text range는 내부에서 UTF-8 byte offset을 쓰고 COM 경계에서 UTF-16으로 변환한다. Document와 selection range, text 읽기, character·line·paragraph·document 단위의 넓히기와 이동, point-to-range 조회, screen rectangle을 지원한다. Line은 요소가 내주는 화면 줄이다(`ui_element::text_line_starts`) — 여러 줄 칸은 넘겨 접은 줄도 한 줄로 내주고, 한 줄 칸은 답하지 않아 문서 하나가 한 줄이다. Paragraph는 줄 바꿈 뒤에서 시작한다. 지원하지 않는 단위는 다음 큰 단위로 물러선다: format·word는 line으로, page는 document로 간다. `Move`는 품은 단위의 처음에서 옮기고 그 단위로 넓힌다. 뒤로 옮길 때 단위 가운데에 있었으면 그 처음까지가 한 걸음이다.

기본 한 줄·여러 줄 편집기의 `GetVisibleRanges`는 현재 화면에 걸친 글자소를 문서 순서로 돌려준다.
가로로 잘린 여러 행은 구간이 나뉠 수 있다. 줄 접기, 편집기와 팝업의 스크롤, 조상 요소의 잘라내기,
IME 조합 중에 보이는 글을 반영하며, 표시할 글이 없으면 빈 구간 하나를 돌려준다.

글의 caret과 선택은 접근 snapshot에 없다. Win32 root는 논리 초점이 선 편집 칸(Text pattern을 내거는 자리)의 문서·caret·anchor를 기억하고 표면을 그릴 때마다 견준다. 같은 칸에서 글이 바뀌면 `Text_TextChanged` 다음에 `Text_TextSelectionChanged`를, caret이나 선택만 옮겨 가면 뒤의 것만 낸다. 초점이 옮겨 간 것은 focus event가 말하므로 처음 본 칸은 기억만 하고, 암호 칸처럼 문서를 내주지 않는 자리에서는 기억을 비운다. 조합 중에는 Text pattern이 답하는 것과 같은 조합 문서로 견준다. 알릴 초점이 아니라 논리 초점을 따르는 까닭은 메뉴 강조를 알리는 동안에도 글은 초점 칸에 들어가기 때문이다.

Surface는 직전 published tree의 접근성 snapshot을 보관한다. `make_access_snapshot`은 accessible element를 preorder로 기록하고 `diff_access_snapshots`은 다음 변경을 만든다.

- semantic value가 바뀌면 property change
- 항목이 새로 선택되면 selected event 하나
- 단일 선택 container에서 새로 고른 항목 없이 풀리기만 하면 풀린 항목의 removed-from-selection event
- 다중 선택 container의 항목은 container마다 모아 added-to-selection·removed-from-selection event. 바뀐 끝에 하나만 골라졌으면 그 항목의 selected event 하나, 한꺼번에 `access_selection_burst`(20)보다 많이 바뀌었으면 container의 selection-invalidated event 하나. 가상 목록은 창 밖의 고른 행도 상한(`virtual_list_offscreen_selection_limit`)까지 지어 두므로 흘려도 이 대조가 그 행들을 본다. 선택 읽기는 상한 없이 model이 답한다 ([virtual-list-design.md](virtual-list-design.md))
- 구조가 바뀌면 가장 가까운 affected accessible parent의 structure change

- live region(`access_info::live`)의 글이 바뀌면 그 live region의 live-region event 하나. 글은 이름·값·도움말·오류이고, 안쪽 요소의 글이 바뀌거나 글을 가진 요소가 들고 나도 가장 안쪽 live region이 한 번 알린다. 글을 가진 채 새로 선 live region도 알린다. 이 변경은 목록의 맨 끝에 선다 — 클라이언트가 바뀐 구조를 다시 읽은 뒤에 그 글을 읽는다. 글이 다른 요소에 이미 든 요소(`mirrors_text`)와 차례만 밀린 요소(`positional_id`)는 [알리지 않는다](#role과-uia-control-type).

발행본은 요소의 `accessibility()`에 공통 값을 채운 `access_info_of`로 짓는다. 활성(`enabled`, `ui_element::enabled()`), 도움말(`help`, 비어 있으면 tooltip 글), live region(`live`, `ui_element::set_live_region` — 정하지 않은 `alert`는 assertive)이 그것이다. 비활성 단추가 이름과 까닭을 지닌 채 tree에 남으면 활성과 까닭이 바뀔 때 property change가 된다. 질의(`GetPropertyValue`)도 같은 함수로 읽어 알린 글과 읽히는 글이 어긋나지 않는다.

Role 변경은 structure event를 통한 교체로 취급한다. Element 추가와 제거도 parent structure event가 된다. 단일 선택의 새 selected item이 이미 상태 전환을 표현하면 별도 deselection event를 중복 발생시키지 않는다. 선택 container에 새로 고른 항목이 없으면 상태 전환을 말해 줄 것이 없어, 풀린 항목이 알린다. container 밖의 항목(홀로 선 radio)은 어느 것끼리 하나를 나눠 갖는지 알 수 없어 따로 알리지 않는다. 두 발행본에 모두 있는 항목만 선택 event로 알린다 — 새로 지어진 가상 목록 행은 structure가 말한다.

Win32 root는 이 변경을 UIA property, element-selected, `ElementAddedToSelection`·`ElementRemovedFromSelection`·`Selection_Invalidated`, structure, `LiveRegionChanged` event로 변환한다. property 짝에서 `IsEnabled`, `HelpText`(오류 글이 있으면 그것이 먼저인 읽히는 글), `LiveSetting`, `HeadingLevel`, `ScrollVerticalScrollPercent`·`ScrollHorizontalScrollPercent`도 편다.

흘리는 창은 `access_info::scroll`(백분율 자리, 100이 끝)을 내주면 Scroll pattern을 내건다. `SetScrollPercent`와 `Scroll`(칸·쪽을 지금 자리에서 백분율로 옮긴다)은 `access_command::set_scroll_percent` 하나로 요소에 간다. 백분율인 까닭은 내용이 계속 늘어나는 목록에서 "끝까지"를 offset으로는 정확히 말할 수 없어서다. `scroll_area_config::scroll_to_percent`를 채운 영역이 pane으로 서서 이 pattern을 내건다. 채우지 않은 영역은 접히고 막대(RangeValue)만 선다. Invoke는 snapshot으로 보이는 상태가 아닌 event이므로 해당 동작을 dispatch할 때 발생한다.

## Foreground와 자동화 실행

Automation client가 상태를 바꾸는 pattern을 호출하면 UIA 계층이 대상 window를 foreground로 세울 수 있다. Provider가 막을 수 있는 지점이 아니다. Automation 코드가 전혀 없는 표준 Win32 app에서도 같은 일이 일어나며 더 자주 일어난다. 읽기 전용 조회는 foreground를 바꾸지 않는다.

Library가 보장하는 것은 시작 시점이다. 주 window는 초기 배치가 없으면 `STARTUPINFO`의 표시 명령(`wShowWindow`)을 그대로 따르고, 표시 명령이 없으면 `SW_SHOWDEFAULT`를 쓴다. 표시 방식은 process를 시작한 쪽이 정하며, 같은 process에서 다시 띄운 주 window도 같다. `window_config::initial_placement`가 있으면 저장 상태를 첫 표시부터 유지하면서 `STARTUPINFO`의 비활성·최소화·숨김 정책도 적용한다. Automation harness는 `SW_SHOWNOACTIVATE`나 `SW_SHOWMINNOACTIVE`로 실행해 사람의 focus를 건드리지 않고 app을 띄울 수 있고, 두 경우 모두 접근성 tree를 완전하게 제공한다. 이 계약에 의존하는 호출자가 있으므로 표시 명령을 고정 값으로 바꾸지 않는다.

접근성 tree는 published frame에서 만들어지고 published frame은 surface가 그릴 때 만들어진다. 따라서 **그린 적이 없는 window에는 tree가 없다.** `SW_HIDE`로 시작한 window는 element를 제공하지 않는다. 최소화로 시작한 window는 첫 표시에서 이미 그렸으므로 tree를 그대로 제공한다.

`CreateDesktop`으로 만든 별도 desktop에서는 그리기가 정상으로 돌고 tree도 완전하다. Direct3D와 CPU renderer 모두 동작한다. UIA client는 desktop 단위이므로 같은 desktop에 있어야 조회와 조작이 된다. 그 desktop은 입력 desktop이 아니라 foreground window가 서지 않으며, 사람이 쓰는 desktop의 foreground와 cursor는 영향을 받지 않는다.

Client가 surface window를 고를 때 `Process.MainWindowHandle`이나 "자식이 있는 window"에 기대면 안 된다. App process에는 시스템이 만든 보이는 top-level window(`UAC Input Indicator` 등)가 함께 있고 그것도 자식을 갖는다. Luil surface는 `AutomationId`가 `kind:owner` 꼴인 element를 가진 window다.

## macOS (VoiceOver)

macOS의 짝은 [`src/macos/accessibility_macos.h`](../src/macos/accessibility_macos.h)의 `accessibility_bridge`다. 창 표면(주 창·보조 창·도킹 판)의 Skia view 하나에 다리 하나가 서고, view의 접근 자식이 tree의 접근 요소(`NSAccessibilityElement`)다. 역할 표·값·실행의 번역·좌표·UTF-16 offset·발행본 대조는 AppKit을 모르는 [`accessibility_mapping.cpp`](../src/macos/accessibility_mapping.cpp)가 맡고 core test([`tests/macos_accessibility_tests.cpp`](../tests/macos_accessibility_tests.cpp))로 돈다. 어휘·접근 tree·도달 가능성·실행 계획은 UIA와 같은 함수를 쓴다.

- **정체**: 요소 객체는 (표면 표식, `ui_element_id`)를 쥐고 물을 때마다 지금 tree에서 다시 찾는다. 같은 id는 frame을 넘어 같은 객체라 VoiceOver의 자리가 재빌드를 넘어 이어진다. 지금 tree에 없는 객체는 `update`가 `NSAccessibilityUIElementDestroyedNotification`을 쏘고 놓는다. `accessibilityIdentifier`는 UIA AutomationId와 같은 `kind:owner`이고 popup의 요소는 `popup id/`가 앞에 붙는다.
- **popup**: popup마다 따로 선 판(`NSPanel`)이라 판의 view에 다리 하나가 선다 ([macOS 창 정책](macos-window-design.md#1-popup-판)). popup tree는 판 하나를 덮는 겹(`accessibility_overlay`)으로 건넨다. 자리는 판에서 흘린 양을 뺀 원점이고 판으로 자른다. 겹 여럿을 한 view에 얹는 길(`update.overlays`)은 그대로 남아 있다.
- **좌표**: tree는 물리 픽셀이고 view는 점이다. 점 = 픽셀 ÷ `backingScaleFactor`이고 view는 뒤집혀 있다(왼쪽 위 원점). 화면 좌표는 view → 창 → 화면으로 AppKit이 옮긴다. `accessibilityHitTest:`의 인자는 화면 좌표다.
- **역할**: 표의 한 곳(`ax_role_of`)이 옮긴다. 스위치는 `AXCheckBox`+`AXSwitch`, 켜고 끄는 단추(토글 글자 단추·칩)는 `AXCheckBox`+`AXToggle`, 탭은 `AXRadioButton`+`AXTabButton`, 글 칸은 `AXTextField`(여러 줄은 `AXTextArea`, 암호는 `AXSecureTextField`), 글을 받지 않는 combo는 `AXPopUpButton`, 목록은 한 열짜리 표 `AXTable`이고 그 항목은 `AXRow`(`AXTableRow`, NSTableView 사이드바와 같다), 계층·표는 `AXOutline`·`AXTable`과 `AXRow`다. 행은 이름이 label이고 그릇의 행 목록에서의 차례(AXIndex)와 골라짐을 답하며, 목록·계층·표의 고름은 고른 행(AXSelectedRows)으로 알린다, view 안의 dialog·경고·상태 줄·길잡이는 하위 역할을 단 `AXGroup`(WebKit의 ARIA 관례)이다. 흘리는 판(`access_info::scroll`)은 `AXScrollArea`다.
- **값**: 체크(토글 단추·체크 메뉴 항목 포함)는 0·1·2(일부), 라디오(메뉴 항목 포함)·탭은 골라짐 0·1, 범위는 지금 값, 글 칸은 글이다. 글(`static_text`)은 이름이 곧 AXValue라 label을 비운다 — VoiceOver가 두 번 읽지 않는다. 제목(`heading`, `AXHeading`)은 WebKit의 제목처럼 수준이 AXValue이고 글이 label이다. 제목의 역할 설명은 시스템의 것을 쓰고, 시스템이 이 역할을 모르면(AppKit의 상수는 macOS 26부터다) 라이브러리 문구로 답한다. AXHelp는 UIA HelpText와 같은 글(오류 글이 먼저)이다.
- **실행**: `AXPress`는 상태를 든 것이면 그 상태의 명령(뒤집기·고르기·펼침의 반대쪽), 아니면 누르는 역할의 누름이다(UIA의 `invokable`과 같은 갈래). `AXIncrement`·`AXDecrement`는 범위의 걸음(알리지 않으면 범위의 20분의 1)만큼 절대 값을 정한다. `AXShowMenu`는 펼침, `AXCancel`은 펼친 것을 접기, 한 줄 칸의 `AXConfirm`은 Enter 키다. 값 쓰기는 글 칸이면 `replace_all`, 범위면 `set_value`, 선택 구간 쓰기는 `place_caret` 두 번이다. 내걸기는 `isAccessibilitySelectorAllowed:`가 정하고 누름은 계획까지 묻는다. 거절(비활성·가둠 뒤·숨은 것·이미 그 상태의 누름)은 UIA와 같다.
- **옮기기**: 한 자리씩 옮길 수 있는 항목(`access_info::move`)은 옮길 수 있는 쪽을 사용자 지정 동작(`accessibilityCustomActions`)으로 낸다 ([키보드로 옮기기](keyboard-reorder-design.md#보조-기술)). iOS도 같다.
- **배분**: 누름·켬끔·고르기는 `access_click_event`, 초점은 `access_focus_event`, 확정 키는 `key_pressed_event`로 host의 `post_raw_input`에 곧바로 간다. 그 밖의 계획된 액션과 편집은 보조 기술의 호출 안에서 앱을 부르지 않도록 메인 run loop의 다음 차례(공통 모드)로 미뤄 host의 dispatch·편집 창구로 낸다 — Win32의 `access_dispatch_message` 자리다.
- **알림**: `update`가 발행본이 바뀐 tree마다 `diff_access_snapshots`를 견줘 옮긴다. 이름은 `TitleChanged`, 값은 `ValueChanged`, 선택은 감싼 container의 `SelectedChildrenChanged`(표·계층은 `SelectedRowsChanged`), 행의 펼침은 `RowExpanded`·`RowCollapsed`, 구조는 그 부모(빈 id면 view의 접근 조상)의 `LayoutChanged`다. 새 오류 글은 높은 우선, live region은 그 안의 글을 모아 assertive면 높은·polite면 중간 우선의 `AnnouncementRequested`다. 알릴 초점이 옮겨 가면 그 요소의 `FocusedUIElementChanged`, 논리 초점 칸의 caret·선택이 옮겨 가면 `SelectedTextChanged`다. 뒤의 것이 논리 초점을 따르는 까닭은 [Focus](#focus)와 같다 — 메뉴의 강조를 알리는 동안에도 글은 초점 칸에 들어간다. 초점 말고는 보조 기술이 받아 가지 않은 요소에 쏘지 않는다.
- **초점**: 알릴 초점은 UIA와 같은 `access_announced_focus`(메뉴의 키보드 강조, 막대 항목, 논리 초점)가 정한다. 메뉴는 따로 선 판이라 강조는 그 판의 다리가 알리고, 메뉴를 연 창의 다리는 그동안 알리지 않고 마지막 알림을 잊는다(`ax_focus_lent`, `ax_take_focus`). 그래서 강조가 걷히면 초점이 그대로여도 다시 알린다. 판은 키 창이 아니라서 창으로 내려오는 초점 질의에는 메뉴가 열린 동안에도 논리 초점의 칸이 답한다.
- **modal**: 대화에 `accessibilityModal`을 싣지 않는다. AppKit은 그 값을 창이 modal인가로 정하는데 대화는 창 안에 그린 묶음이다. 뒤의 내용은 [공용 tree가 뺀다](#modal-뒤의-내용).
- **host의 몫**: view를 만들 때 다리를 짓고, 새 frame이나 상호작용이 게시될 때 `update`(표면 표식·tree·popup 목록·거르지 않은 상호작용·배율)를 부른다. popup 판의 표면 표식은 앵커 표면의 것이고 판의 표식은 겹에만 싣는다. 요소는 표식으로 tree를 찾으므로 두 자리에 같은 표식을 실으면 판의 요소가 비어 보인다. view의 `accessibilityChildren`·`accessibilityHitTest:`·`accessibilityFocusedUIElement`를 `children`·`hit_test`·`focused_element`로 넘긴다(nil이면 super). view는 접근 요소가 아니어도 된다 — AppKit이 무시된 view의 자식을 창 아래로 올리고, 최상위 요소의 부모는 view의 접근 조상이다. 초점 질의는 view가 first responder일 때 창에서 내려온다.
- **아직 없는 것**: 창 밖 model 항목(`access_item_model`)은 지어진 행만 선다. 흘리기 동작(`AXScrollToVisible`은 macOS 26부터의 상수, 쪽 단위 흘리기)과 표의 열·칸 좌표, 서식 속성(attributed string은 맨 글이다), 펼침이 바뀐 팝업 단추의 자체 알림은 없다. 글 칸의 보이는 구간은 문서 전체로 답한다.

## iOS (VoiceOver)

iOS의 짝은 [`src/ios/accessibility_ios.h`](../src/ios/accessibility_ios.h)의 `accessibility_bridge`다. 표면이 하나라 Skia view 하나에 다리 하나가 서고, popup tree는 그 view에 겹쳐 선다. 요소는 `UIAccessibilityElement`이고 값·실행의 번역·좌표·알림 대조는 macOS와 같은 `accessibility_mapping`을 쓴다.

- **초점**: 알릴 초점은 macOS와 같고, 옮겨 가면 그 요소를 든 `LayoutChanged`로 VoiceOver 커서를 옮긴다. 메뉴의 강조가 그 위에 뜬 다른 popup의 초점보다 앞선다(`ax_focus_among`). popup이 모두 한 다리에 있어, 강조가 걷히면 커서가 논리 초점으로 돌아간다.
- **modal**: 대화의 묶음에 `accessibilityViewIsModal`을 세우지 않는다. 그 값은 VoiceOver가 형제 view의 내용을 지나치게 한다. 대화에서 연 메뉴와 대화 위의 toast도 같은 view 아래의 형제라 함께 가려질 수 있다. 뒤의 내용은 [공용 tree가 뺀다](#modal-뒤의-내용).
- **물리기**(두 손가락 Z): 펼친 것이면 접는다. popup이나 대화 상자 안이면 하드웨어 Esc와 같은 차례로 host의 popup 닫힘(`popup.dismiss`)을 먼저 묻고, 닫을 것이 없을 때만 Esc 키를 보낸다. Esc 키만 보내면 controller는 메뉴와 가둠만 닫는다.
- **상태**: 켬·골라짐은 Selected trait이 말하고 꺼짐은 trait이 없는 것이다. trait이 말하지 못하는 것은 값의 글에 잇는다(`ax_spoken_value`): 일부만 켜진 체크("일부 선택")와 펼침("펼쳐짐"·"접힘"). UIKit에는 일부 상태의 trait가 없고 펼침 상태의 속성은 iOS 18부터다. 낱말은 라이브러리 문자열 표의 것이다.
- **계층 줄**: 행의 두 번 탭은 고르기라, 펼침 상태가 있는 행은 "펼치기"·"접기" 사용자 지정 동작을 따로 낸다(`ax_row_disclosure`). 펼침 삼각형은 이름이 없어 접근 요소가 아니다.
- **제목**: `heading`은 Header trait를 단 글이라 VoiceOver의 로터가 제목 단위로 건너뛴다. 수준을 말하는 trait는 없어 `accessibilityAttributedLabel`의 `UIAccessibilityTextAttributeHeadingLevel`로 싣는다. 그 속성은 6까지만 받으므로 7~9는 6이다.
- **글 칸**: 두 번 탭은 논리 초점과 키보드를 함께 청한다. 이미 초점인 칸은 초점이 바뀌지 않아 IME 연결이 스스로 띄우지 않으므로, 청이 없으면 내려 둔 키보드가 다시 뜨지 않는다.

## 검증

[`tests/accessibility_tests.cpp`](../tests/accessibility_tests.cpp)는 role과 property mapping, collapsed-tree navigation, visibility, geometry, hit testing, provider 수명, runtime id, focus, selection container, snapshot과 event, 지원 pattern, action, editable value, text range를 검증한다. Platform test는 fake surface host와 event sink를 사용해 screen reader 없이 COM 변환을 반복 검증한다.

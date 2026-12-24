# 묶음 안 Tab과 열린 popup 다시 누르기

controller 한계 둘을 고친다. X-3은 묶음의 대표가 아닌 구성원에 초점이 있을 때 Tab이 순서의 처음으로 가는 것, X-4는 popup이 열린 동안 그것을 연 요소를 다시 누르면 닫힌 frame이 게시된 뒤 뗌에서 다시 열리는 것이다. 메뉴 막대([menu-bar-design.md](menu-bar-design.md))도 같은 함수(초점 이동, 누름과 뗌의 클릭)를 쓴다. 공개 형식은 [ui_tree.h](../include/luil/ui/ui_tree.h)의 `ui_tree::focus_stop_of`와 [ui_events.h](../include/luil/ui/ui_events.h)의 `pointer_pressed_event::closed_popup`이고 나머지는 controller 동작이다.

## 문제

**X-3. 묶음 안에서 Tab이 처음으로 간다.**

- `ui_tree::focus_order`는 `collect_focus_stops`로 훑으며 묶음(`focus_group() != none`)을 `group_entry` 하나로 접는다([ui_tree.cpp](../src/ui/ui_tree.cpp)). 대표는 `focus_entry`가 가리키는 항목이고, 없거나 받을 수 없으면 첫 항목이다.
- `interaction_controller::move_focus`([ui_interaction.cpp](../src/ui/ui_interaction.cpp))는 그 순서에서 `snapshot_.focused`를 `std::find`로 찾는다. 대표가 아닌 구성원은 순서에 없어 찾지 못하고, `next`가 처음(Tab) 또는 끝(Shift+Tab)에 남는다.
- 분할 버튼의 화살표, `choice_group_element`의 고르지 않은 칸, 탭 막대에서 화살표로 옮긴 탭이 모두 그렇다.

**X-4. 열린 popup의 여는 요소를 다시 누르면 다시 열린다.**

- Win32 표면은 누름마다 `dismiss_popups(popup_dismiss_reason::pointer_press_outside)`를 내고 클릭은 그대로 진행한다([window_surface.cpp](../src/win32/window_surface.cpp)의 `WM_LBUTTONDOWN`). Android도 overlay 밖 누름에서 같은 계기를 낸다([android_app.cpp](../src/android/android_app.cpp)).
- 클릭은 뗄 때의 tree에서 액션을 꺼낸다. 마우스는 `process_release`가 `hit_test`로 찾은 요소의 `run_trigger`이고, 터치는 `finish_touch_tap`이 `live_touch_target`으로 찾은 요소다.
- 누름과 뗌 사이에 `open == false` frame이 게시되면 클릭이 build 때의 `open`(거짓)의 반대인 `set_open(true)`를 낸다. 닫으려던 누름이 도로 연다.
- 드롭다운·분할 버튼·메뉴 막대 항목처럼 절대 메시지로 여닫는 요소에 공통이다.
- 닫힌 frame이 누름보다 **먼저** 오는 순서도 있다. 표면은 닫자는 메시지를 앱 inbox에 먼저 넣고 누름을 입력 inbox에 넣는다. 입력 thread는 받은 사건을 처리하기 전에 최신 tree를 집으므로([ui_interaction.cpp](../src/ui/ui_interaction.cpp)의 입력 루프), 앱이 그 사이 닫힌 frame을 게시했으면 누를 때 요소는 이미 접혀 있다. 그러면 누를 때의 액션도 `set_open(true)`라 도로 연다. 열린 드롭다운과 분할 버튼 화살표를 터치로 다시 탭할 때 이 순서가 될 수 있고, Win32 `WM_LBUTTONDOWN`도 같은 순서다.

## 공개 형식

```cpp
// include/luil/ui/ui_tree.h (focus_group_of 옆)
// 이 자리를 Tab 순서에서 대신하는 자리다 (`focus_order`가 접은 것과 같은 규칙).
//  - 묶음 안이면 그 자리를 접은 가장 바깥 묶음의 대표다. 묶음 밖이면 자리일 때 자신이고, 자리가 아니면 nullopt다.
//  - 가둠이 있으면 가둠 안의 묶음만 센다. 가둠 자신은 접히지 않고, 가둠 밖의 자리는 nullopt다 (`focus_order`와 같다).
//  - 보이지 않거나 tree에 없으면 nullopt다.
[[nodiscard]] std::optional<ui_element_id> focus_stop_of(const ui_element_id& id) const;
```

```cpp
// include/luil/ui/ui_events.h (pointer_pressed_event의 마지막 필드, pen 뒤)
// 이 누름이 popup을 닫았다 (표면이 popup 밖 누름으로 닫자는 메시지를 냈다).
bool closed_popup { false };
```

controller에는 공개 형식이 늘지 않는다. 비공개 상태에 네 칸이 더해진다. 마우스 누름의 `pressed_open_tree_`와 터치 접촉의 `touch_contact::open_tree`(아래 X-4, 결정 3), 직전 tree 한 벌인 `prior_tree_`와 `prior_surface_trees_`다(결정 4).

## 규칙

**X-3. Tab은 지금 자리를 대신하는 자리에서 센다.**

- `move_focus`는 `std::find`가 실패하면 `tree->focus_stop_of(snapshot_.focused)`로 다시 찾는다. 찾으면 그 자리에서 한 칸 옮긴다. 그래도 순서에 없으면(앱 정책 `order_focus`가 걸렀다) 지금처럼 끝에서 시작한다.
- 훑기의 시작점은 `focus_order`와 같다. 가둠이 있으면 가둠에서, 없으면 root에서 내려간다. 가둠 밖의 자리는 순서에 없으므로 nullopt다.
- 가장 바깥 묶음인 까닭은 `collect_focus_stops`가 처음 만난(가장 바깥) 묶음에서 멈추고 안쪽 묶음까지 함께 접기 때문이다.
- 판정은 `ui_tree` 안에 둔다. 접기 규칙이 `collect_focus_stops`·`group_entry`와 한 파일에 서야 둘이 어긋나지 않는다. controller가 `ancestry_of`와 `within`으로 다시 짜면 이름 없는 컨테이너(빈 owner)가 여럿일 때 `find`가 엉뚱한 것을 답한다.
- Tab은 묶음을 떠나 다음 자리로, Shift+Tab은 앞 자리로 간다. 묶음 안의 다른 구성원으로 가지 않는다. 묶음은 Tab에서 한 자리라는 기존 규칙([focus-group-design.md](focus-group-design.md)) 그대로다.

**X-4. 펼친 요소의 클릭은 누를 때의 액션이다.**

- 누를 때 hit 요소가 `left_click` 액션을 갖고 `accessibility().expanded`가 참이면 누른 표면의 tree(`shared_ptr<const ui_tree>`)를 누름 상태에 쥔다. 마우스는 `process_press`의 왼쪽 누름(`pressed_open_tree_`), 터치는 접촉을 만들 때(`touch_contact::open_tree`)다. 액션이 없으면 접근 정보를 읽지 않는다.
- 액션만 떼어 쥐지 않는다. 드롭다운·묶음 상자의 클릭은 요소를 가리키는 람다(`[this, target]`)이고 메뉴 항목은 메뉴 설정을 가리키는 포인터를 쥔다. 누르는 사이 `set_tree`가 옛 tree를 놓으면 그 요소가 사라져 쥔 액션이 죽은 요소를 부른다(결정 3).
- 뗌의 판정은 지금과 같다. 뗌 tree에서 같은 id 위에서 뗐는지, 활성인지, 끌기·길게 누르기가 아닌지를 본다. 클릭이 서면 쥔 tree에서 같은 id의 요소를 찾아 그 `left_click` 액션을 낸다. 문맥(자리·수식 키)은 뗌의 것이다. 더블 클릭 판정은 그대로다.
- 터치에서 숨은 부품(`hover_only`) 대신 조상이 탭을 받으면 누른 대상이 아니므로 뗌 tree의 액션이다.
- 쥔 tree의 액션은 열린 tree가 지은 것이라 `set_open(false)`다. 바깥 누름의 `dismiss`도 `set_open(false)`이고 절대 메시지라 둘이 함께 와도 결과는 닫힘이다. frame이 게시되었든 아니든 같다.
- 마우스 쪽은 `clear_press`가 지운다(`cancel_pointer_gesture`·드롭 유실도 그것을 부른다). 뗌은 판정 앞에서 `clear_press`를 부르므로 그 전에 지역으로 옮긴다. 터치 쪽은 접촉과 함께 버려진다. 탭 확정 앞에서 `clear_press`가 불리므로 접촉에 둔다. 누름 하나에 요소 하나라 쥐는 tree도 하나다.
- 펼침을 알리지 않는 요소의 클릭은 지금처럼 뗌 tree의 액션이다. 누르는 동안 바뀐 상태로 실행하는 지금의 계약을 넓게 바꾸지 않는다.
- 표면은 popup 밖 누름이 실제로 닫았으면(`dismiss_popups`가 참) 그 누름에 `closed_popup`을 싣는다. Win32 마우스 누름(`WM_*BUTTONDOWN`)과 펜·터치 누름(`WM_POINTERDOWN`), Android의 overlay 밖 누름이다. 비클라이언트 누름은 luil 누름을 내지 않아 싣지 않는다.
- controller는 `set_tree`·`set_surface_trees`가 갈아 끼우기 전의 tree를 한 벌 쥔다. 누를 때 hit 요소가 `left_click`을 갖지만 펼쳐 있지 않고 누름에 `closed_popup`이 있으면, 그 표면의 직전 tree에서 같은 id의 요소를 찾는다. 거기서 `left_click`이 있고 펼쳐 있었으면 직전 tree를 누름 상태에 쥔다. 뗌은 위와 같이 그 tree의 액션(`set_open(false)`)을 낸다.
- `closed_popup`이 없는 누름은 직전 tree를 보지 않는다. 항목을 골라 닫힌 칸을 다시 누르면 그대로 연다. 직전 tree에서도 접혀 있던 요소(popup이 열린 동안 누른 다른 칸)도 지금처럼 뗌 tree의 액션이라 연다. popup이 열린 동안 누른 다른 요소의 클릭을 막지 않는다는 계약(결정 2)이 그대로 지켜진다.
- 하위 메뉴가 열린 메뉴 항목도 `expanded`를 알린다(`menu_element.cpp`). 그 항목의 클릭은 `open_submenu(key)`라 누를 때의 것이어도 같은 메시지다. 초점이 서는 묶음 상자 머리(`group_element`의 제목 줄)는 `set_collapsed`가 있을 때만 `expanded`를 알린다. 펼친 머리의 클릭은 누를 때의 액션이고, `toggle`이 없으면 `set_collapsed(true)`, 있으면 `toggle`이다. `toggle`만 있는 묶음의 제목 줄은 펼침 상태가 없는 단추라 뗌 tree의 액션을 쓰며 펼침은 묶음에서만 읽힌다. 접을 길이 없는 묶음은 펼침을 알리지 않는다. 나무 행의 펼침 칸도 절대 메시지면 같다. 토글 메시지를 쓰는 앱 요소는 누를 때의 상태로 뒤집으므로 이것이 맞다.

## 결정

**1. X-3을 어디서 푸는가.** 공개 함수 `ui_tree::focus_stop_of`가 푼다. 순서를 접는 규칙(`collect_focus_stops`·`group_entry`)과 같은 파일이라 둘이 어긋나지 않는다. controller가 `ancestry_of`와 `within`으로 다시 짜면 빈 owner 컨테이너에서 다른 요소를 답할 수 있다.

**2. X-4를 어떻게 막는가.** 누를 때 펼쳐 있던 요소(`expanded`가 참)만 누를 때의 액션을 쓴다. 드롭다운·분할 버튼·메뉴 막대·색 고르개가 한 규칙으로 풀리고, 펼침을 알리지 않는 요소의 클릭은 그대로 뗌 tree의 액션이다. popup을 닫은 누름의 클릭을 통째로 막지 않는 것은 popup이 열린 동안 누른 다른 단추까지 먹지 않게 되기 때문이다. "popup 닫힘은 클릭을 막지 않는다"는 host의 계약을 지킨다.

**3. 누를 때의 액션을 어떻게 쥐는가.** 펼친 요소를 누른 동안만 누른 표면의 tree(`shared_ptr<const ui_tree>`)를 쥐고, 뗌에서 같은 id의 요소를 찾아 그 액션을 낸다. 액션만 복사하면 드롭다운·묶음 상자의 람다가 `this`를, 메뉴 항목이 설정 포인터를 쥐어 옛 tree가 놓일 때 죽은 요소를 부른다. 그동안 옛 tree 한 벌이 메모리에 남는다.

**4. 닫힌 frame이 누름보다 먼저 오면 어떻게 막는가.** 표면이 popup을 닫은 누름에 표식(`closed_popup`)을 싣고, controller가 직전 tree 한 벌을 쥐어 그 tree에서 요소가 펼쳐 있었는지 본다. 표식만 보고 접힌 요소의 클릭을 삼키면 popup이 열린 동안 누른 다른 드롭다운도 열리지 않는다. 직전 tree 한 벌이 늘 메모리에 남는다. 닫힘과 누름 처리 사이에 frame이 둘 넘게 게시되면 직전 tree도 이미 닫힌 tree라 다시 열릴 수 있다.

## 플랫폼

- **Win32**: 고치는 곳은 controller와 `ui_tree`다. `window_surface.cpp`의 누름 닫힘은 그대로이고 닫았으면 누름에 `closed_popup`만 싣는다(결정 4).
- **Android**: 같은 controller라 터치 탭(`finish_touch_tap`)과 마우스 모두 받는다. overlay 밖 누름의 닫힘(`android_app.cpp`)은 그대로이고 닫았으면 누름에 `closed_popup`만 싣는다(결정 4). Java 소스는 없다.

## 다른 기능과의 관계

- **[메뉴 막대](menu-bar-design.md).** 막대 항목이 `expanded`를 알리므로 열린 항목을 다시 누르면 X-4 규칙으로 닫힌다. 막대 항목은 Tab 자리가 아니라 X-3과는 무관하다.
- **필드 popup.** 분할 버튼·색 고르기·날짜 고르기처럼 popup을 여는 필드는 `expanded`를 알리면 따로 할 일이 없다.

## 확인

- [ui_interaction_tests.cpp](../tests/ui_interaction_tests.cpp)(`luil_core_tests`): 묶음의 대표가 아닌 칸에서 Tab·Shift+Tab이 묶음 밖 이웃으로 가는 것(묶음 안의 묶음, 가둠 안, `order_focus`가 대표를 거른 경우 포함)과 `focus_stop_of`의 답.
- [split_button_element_tests.cpp](../tests/split_button_element_tests.cpp)·[dropdown_element_tests.cpp](../tests/dropdown_element_tests.cpp)(`luil_core_tests`): 닫힌 frame이 누름과 뗌 사이에 오든 누름보다 먼저 오든 `set_open(false)`인 것, `closed_popup`이 없거나 직전 tree에서 접혀 있던 칸은 여는 것. 드롭다운은 마우스와 터치 탭을 모두 본다.
- [submenu_tests.cpp](../tests/submenu_tests.cpp)(`luil_core_tests`): 하위 메뉴를 연 항목의 클릭이 그대로 `open_submenu`인 것.

## 범위 밖

- Tab이 묶음 안 구성원을 차례로 도는 동작. 묶음은 한 자리라는 기존 규칙을 바꾸지 않는다.
- 펼침을 알리지 않는 앱 요소의 같은 경쟁. 앱이 `expanded`를 알리면 규칙을 받는다.
- popup 위의 popup을 누를 때의 닫힘 순서. 지금 host 규칙 그대로다.

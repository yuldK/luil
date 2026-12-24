# 순서 바꾸기의 키보드와 보조 기술

끌어서 순서를 바꾸는 목록 행, 탭, 표의 열은 키와 보조 기술로도 옮긴다. 옮기는 길이 끌기 하나면 포인터를 쓰지 못하는 사람은 순서를 바꿀 수 없다. 새 메시지는 없다 — 놓기가 부르는 `reorder`(탭은 `move`가 있으면 `move`)를 이웃 항목의 키로 부른다. 순서는 여전히 앱 상태다.

## 키

| 대상 | 키 | macOS |
| --- | --- | --- |
| [목록 행](list-view-design.md) | Ctrl+Shift+↑·↓ | Control+Shift+↑·↓ |
| 탭 | Ctrl+Shift+←·→ | Control+Shift+←·→ |
| [표의 열](table-design.md#머리글의-키보드-커서) (머리글 커서가 선 열) | Ctrl+Shift+←·→ | Control+Shift+←·→ |

macOS는 Command+화살표를 Home·End로 옮기므로(`src/macos/macos_input.h`) 그 조합은 여기 오지 않는다. Alt(Option)나 Windows 키가 함께면 이 조합이 아니다.

- **앱 단축키가 이긴다.** controller는 이 키를 맨 끝에 본다. 텍스트 칸·element의 키 처리기·`interaction_policy::on_key`가 액션을 내면 옮기지 않는다. 라이브러리가 앱의 조합을 빼앗지 않으려는 것이다.
- **초점이 그 행·탭 자신에 있을 때만이다.** 글 칸이나 행 안의 부품에 초점이 있으면 키는 그것의 것이다. 표의 열은 초점이 표 본문에 있고 머리글 커서가 서 있을 때다.
- **끝에서는 키만 삼킨다.** 옮길 자리가 없어도 초점 항목의 키다.
- 끌고 있는 동안과 메뉴·키 잡기가 받는 동안에는 옮기지 않는다.

`list_config::reorder_keys`와 `tab_bar_config::reorder_keys`가 끄는 설정이다. 기본은 켜짐이다. element 설정이라 플랫폼의 앱 설정을 거치지 않고, 한 화면의 목록마다 따로 정한다.

표의 열에는 끄는 설정이 없다. `move_header_column`과 `reorder_column`을 함께 준 표에 선다.

켜진 행·탭은 `key_hints()`로 그 조합(`u8"move-item"`)을, 표는 `u8"move-column"`을 답한다. 다른 key hint와 달리 앱 단축키와 겹치면 앱이 먼저다.

## 이웃

- **목록**은 같은 부모(같은 `depth`) 아래의 앞뒤 행이다. 평평한 목록에서는 바로 위아래다. 비활성 행은 끌어 놓을 수 없는 자리라 건너뛴다. tree의 자식은 건너뛰고 부모는 넘지 않는다. "자기 자식 자리"나 "다른 부모 아래"는 뜻이 갈려 키 하나로 정하지 않는다 — 그 이동은 끌기와 앱의 메뉴가 맡는다.
- **탭**은 `items`의 앞뒤 탭이다. 넘쳐서 띠 밖에 있는 탭도 이웃이다. `move`가 있으면 앞으로는 `drop_side::before`, 뒤로는 `drop_side::after`를 싣는다.

- **표의 열**은 바로 옆 열이다. 고정 열과 흐르는 열의 경계는 넘지 않는다.

`select`가 없는 목록·탭 막대도 옮길 수 있으면 항목이 초점을 받는다. 초점을 받지 못하면 키가 닿을 자리가 없다. 묶음(focus group)이라 Tab의 자리는 컨테이너에 하나다.

## 옮긴 뒤

초점은 요소 id를 따라가므로 순서가 바뀐 tree에서도 같은 항목에 있다. 그 항목이 창 밖으로 나갔으면 `interaction_controller::follow_moved_item`이 형제 자리가 바뀐 tree에서 `interaction_policy::on_focus_moved`를 부른다. 입력 pump가 tree를 받을 때마다 부른다. controller를 직접 다루는 코드는 tree를 준 뒤에 부른다. 표의 열은 초점 요소(표 본문)가 아니라 그 안의 부품이라, 창 밖으로 나간 열은 표가 옮기는 메시지와 함께 가로로 들인다.

**발행본 하나에 한 번만 보낸다.** 옛 tree에서는 같은 이웃이 셈해지는데, `reorder(moved, target)`를 두 번 적용하면 첫 번째가 되돌아간다. 그래서 옮기기를 낸 항목의 키를 이렇게 거른다.

- **새 tree가 오기 전에는 모두 삼킨다.** 앱이 아무것도 게시하지 않는 동안도 같다.
- **누르고 있는 키의 반복은 옮긴 결과가 실린 tree가 온 뒤에만 다시 보낸다.** 그 항목의 형제 차례(표의 열은 머리글 커서가 선 열의 차례)가 보낼 때의 자리에서 바뀐 tree다. 토스트가 사라지거나 목록을 흘려 게시된 tree에는 아직 옛 순서가 실려 있을 수 있다.
- **새로 누른 키는 새 tree가 오면 보낸다.** 순서가 그대로여도 그렇다. 앱이 받지 않은 옮김을 다시 청할 수 있어야 한다.

## 보조 기술

옮길 수 있는 항목은 `access_info::move`로 지금 옮길 수 있는 쪽을 알리고, `access_command::move_previous`·`move_next`를 받는다. 키와 같은 이웃, 같은 메시지다. 옮길 쪽이 없으면 `plan_access_request`가 nullopt이고, 어느 경우에도 클릭으로 대신하지 않는다. `reorder_keys`를 꺼도 남는다.

이 명령도 키처럼 **발행본 하나에 한 번만** 낸다. 항목의 element가 옮김을 낸 뒤의 요청에는 빈 목록을 답한다. 그 element의 이웃은 옛 순서라 다시 내면 앞의 옮김을 되돌릴 수 있다. 새 tree가 오면 element가 새로 서서 다시 받는다. 순서가 그대로여도 그렇다. 키의 빗장은 게시를 보고 풀리지만 이 빗장은 element에 있어, 앱이 같은 tree 객체를 다시 실으면 그대로다. 빗장이 element에 있어, `plan_access_request`에 이 두 명령을 묻는 것은 실행할 때뿐이다. 할 수 있는지는 `access_info::move`로 읽는다.

표의 열에는 이 명령이 없다. 머리글 칸 아래의 순서 값을 정해 옮긴다 ([표](table-design.md#접근성)).

순서가 바뀐 발행본은 목록·탭 막대의 structure 변화로 알린다 ([접근성](accessibility-design.md)).

macOS·iOS의 bridge는 이 명령을 VoiceOver의 사용자 지정 동작으로 낸다. 옮길 수 있는 쪽만 내고, 이름은 가로로 늘어선 항목(탭)이면 "왼쪽으로 옮기기"·"오른쪽으로 옮기기", 그 밖은 "위로 옮기기"·"아래로 옮기기"다. 명령과 이름은 `ax_move_request`·`ax_move_name`(`src/macos/accessibility_mapping.h`)이 정하고, 동작을 고른 순간의 tree에 다시 묻는다. 다른 플랫폼의 bridge는 내지 않는다. 거기서 화면 읽기 사용자의 길은 위의 키다.

**Windows는 옮기는 키를 항목의 단축키로 알린다.** UIA에는 항목에 이름 붙인 동작을 다는 자리가 없어, 화면 읽기 사용자가 이 키를 알 길은 `AcceleratorKey` 속성뿐이다.

- 지금 옮길 수 있는 쪽의 키만 적는다. 목록 가운데의 행은 `Ctrl+Shift+Up Ctrl+Shift+Down`, 첫 행은 `Ctrl+Shift+Down`, 탭은 `Left`·`Right`다. 둘이면 ARIA의 `aria-keyshortcuts`처럼 빈칸으로 가른다.
- 키가 듣는 항목에만 선다. `reorder_keys`를 끈 목록과 탭 막대, 비활성 항목, 옮길 자리가 없는 항목에는 없다. 앱이 `accelerator_key`를 정한 element에서는 그 값이 이긴다.
- 앱이 같은 조합을 스스로 쓰는 화면에서는 `reorder_keys`를 끈다. 켜 두면 듣지 않는 키를 알린다.

## 앱이 지은 element

직접 지은 element도 `set_key_reorder_target`으로 같은 키를 받는다. 축과 "앞인가 뒤인가"를 받는 함수를 준다. 자신이 아니라 안의 부품을 옮기는 element는 그 부품의 지금 차례(`position`)도 준다. 주지 않으면 형제 사이의 자기 자리로 옮긴 결과를 가리므로, 누르고 있는 키의 반복이 다시 나가지 않는다. 보조 기술의 옮기기는 element가 `accessibility()`의 `move`와 `access_actions`로 함께 답한다.

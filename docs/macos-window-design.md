# macOS 창 정책

macOS host([`macos_app.mm`](../src/macos/macos_app.mm))가 Windows host와 같은 동작을 내는 자리를 모은다. 기준으로 삼은 앱은 테두리 없는 작은 도구 창을 주 창으로 쓰는 데스크톱 앱이다. 그런 앱은 늘 위에 뜨고, 바탕이 비치고, 머릿줄을 직접 그리며, 창 곁에 세부 정보 카드를 띄운다. 그런 앱은 `window_delegate::on_native_window_created`로 받은 `NSWindow`를 직접 고치지 않고 설정(`macos::application_config`), frame(`ui_frame`), 훅(`window_delegate`)으로 같은 일을 한다.

예제 [`examples/tool_window`](../examples/tool_window/main.cpp)(`luil_tool_window`)가 이 앱의 모양이다. 아래 항목은 모두 그 예제를 띄우는 창 test로 확인한다 ([검증](#검증)).

## 설정

이름과 뜻은 Windows의 `window_config`와 맞춘다. Windows에 없는 것은 macOS 이름으로 둔다.

| macOS (`application_config`) | Windows | 뜻 |
| --- | --- | --- |
| `borderless` | 주 창의 기본 모양 (custom caption) | 제목 막대와 창 단추가 없고 앱이 caption을 그린다. 가장자리 크기 조절과 최소화는 남는다 |
| `presentation = layered` | `window_config::presentation` | 창이 불투명하지 않다. 그린 알파대로 뒤가 비친다 |
| `layered_click_through` | 같은 이름 | 알파 0인 자리의 누름을 뒤 창으로 보낸다. 기본은 이 창이 받는다 |
| `corner_radius` | DWM이 정한다 | 창 내용을 그 반지름으로 둥글게 자른다. 창 그림자도 그 모양이다 |
| `topmost`, `ui_frame::topmost` | (topmost) | 다른 앱의 창 위에 늘 뜬다 (`NSFloatingWindowLevel`). frame 값으로 실행 중에 바꾼다 |
| `all_spaces` | 없다 | 모든 공간(Space)과 다른 앱의 전체 화면 위에도 선다 |
| `activation` | 없다 | Dock과 앱 전환기에 서는가다 (`automatic`·`regular`·`accessory`) |
| `inactive_hover` | 기본 동작 | 앱이 뒤에 있어도 보이는 창이 hover를 받는다 |
| `initial_position`, `initial_placement` | 같은 이름 | 처음 자리, 저장해 둔 배치로 열기 |
| `standard_menu_items` | 없다 | 가리기·최소화 같은 표준 메뉴 항목과 그 단축키를 host가 세운다 (기본 참, [메뉴 막대](#9-메뉴-막대)) |

## 1. popup 판

popup마다 테두리 없는 판(`NSPanel`) 하나가 선다. Windows의 popup 창과 같은 규칙이다. 앵커 창의 내용 영역 안에 겹쳐 그리면 작은 창 곁에 붙이는 카드나 창 밖으로 펼쳐지는 목록이 잘린다.

- **자리.** 앵커 표면 내용의 왼쪽 위에서 `ui_popup`의 x·y만큼 떨어진 화면 자리에 그대로 선다. 창 밖으로 나가고, 그 자리가 가장 많이 걸친 화면의 작업 영역(메뉴 막대·Dock을 뺀 곳) 안으로만 민다. 작업 영역보다 긴 판은 그 높이로 줄고 휠로 흘린다. 하위 메뉴는 오른쪽 끝을 넘으면 앵커 popup의 왼쪽에 선다. 이 계산은 AppKit을 모르는 [`place_popup_on_screen`](../src/macos/window_rules.h)이고, Win32 `popup_screen_bounds`와 같은 [`clamp_popup_position`](../src/host/popup_reconcile.h)을 쓴다. 보정한 최종 자리는 `ui_popup::placed`가 앵커 기준 논리 픽셀로 받는다.
- **창 관계.** 판은 앵커 창(주 창·보조 창·도킹 표면·앵커 popup)의 자식 창이다. 그래서 그 창 위에 서고, 함께 움직이고, 함께 숨는다. 전체 화면 공간에도 따라 선다. 층(level)은 앵커 창의 것을 따른다. 늘 위에 뜨는 주 창의 popup도 그 위에 선다. 시스템 항목 판은 예외로 부모 창 없이 메뉴 막대 위 층(`NSPopUpMenuWindowLevel`)에 선다 ([popup-system-anchor](popup-system-anchor-design.md)).
- **활성.** 판은 비활성화 판(`NSWindowStyleMaskNonactivatingPanel`)이다. 키 창·주 창이 되지 않는다. 단, 이 앱에 키 창이 없을 때 처음 보이는 시스템 항목 판은 키 창이 된다 ([popup-system-anchor](popup-system-anchor-design.md)). 띄우거나 눌러도 앱이 활성화되지 않고 주 창의 키 상태를 빼앗지 않는다 (Win32 `WS_EX_NOACTIVATE`·`MA_NOACTIVATE`). 키보드는 앵커 쪽 키 창이 받고, 논리 초점이 popup 안의 칸으로 보낸다. 입력기의 후보 창은 판의 view 좌표로 선다 ([popup-ime](popup-ime-design.md)와 같은 길).
- **배율.** 판의 그림은 앵커 표면의 배율로 그린다. 판의 tree는 앱이 앵커의 배율로 배치했기 때문이다 (Win32와 같다).
- **모양.** `ui_popup::corner`·`border`는 [`resolve_popup_shape`](../src/host/popup_reconcile.h)로 푼다. 둥근 판은 판 그릇 layer의 `cornerRadius`(`popup_corner_logical_radius`)로 자른다. 경계는 그 layer의 1px 테두리를 팔레트의 `tooltip_border`로 긋는다 (Win32의 DWM 테두리 색과 같은 값). 직각 판은 표면이 1px 선을 긋는다. 그림자는 시스템 창 그림자이고, 그린 알파의 모양을 따른다. 크기나 모양이 바뀐 뒤 처음 그린 장으로 다시 잰다.
- **투명.** `ui_popup::transparent`면 바탕을 비우고 그림자·테두리·배경 효과를 두지 않는다. 알파 0인 자리의 누름은 시스템이 뒤 창으로 보낸다.
- **배경 효과.** 판은 활성화되지 않는 표면이라 `acrylic`(HUD 재질)만 선다. mica는 서지 않는다. 판의 상태는 알리지 않는다 (Win32와 같다).
- **입력.** 판의 사건에는 popup id가 붙는다 (흘린 만큼 옮긴 popup 좌표). 누른 판 밖으로 끌어도 이동·뗌은 그 판으로 간다. AppKit의 암묵적 캡처가 Win32의 `SetCapture`와 같다. 포인터가 판을 떠나면 그 판에 hover 이탈이 간다. 판 위의 커서 모양은 판의 tree가 정한다.
- **닫힘 계기.**

  | 계기 | macOS |
  | --- | --- |
  | `pointer_press_outside` | popup이 아닌 표면(주 창·보조 창·도킹 표면)의 누름. caption 띠를 누른 것도 들어간다. 누름 자체는 그 표면으로 간다 |
  | `wheel_scrolled` | popup이 아닌 표면의 휠 |
  | `escape_key` | 키 창에서 누른 Esc. 맨 위의 자식 popup 하나만 묻는다. 아무도 닫지 않으면 Esc는 앱의 키 라우팅으로 간다 |
  | `surface_moved` | 창 하나가 움직임. caption 끌기에서는 걸음마다 온다. 남는 판은 앵커를 따라 다시 선다 |
  | `surface_resized` | 창 하나의 크기가 바뀜 |
  | `activation_changed` | 창이 키 창을 잃음 (다른 앱이나 다른 창으로 넘어감). 비활성 앱에 띄운 판에는 오지 않는다. 이것도 Win32의 비활성 창과 같다 |
  | `anchor_closed` | 앵커가 사라짐 |

  한 번 내기 규칙은 [`take_popup_dismiss_action`](../src/host/popup_dismiss.h)이다. 새 frame이 오면 표식을 푼다.
- **접근성.** 판마다 VoiceOver 다리 하나가 서서 popup tree를 판 하나의 겹으로 건넨다 (흘린 양을 함께 본다).
- **웹뷰.** 판은 웹뷰 위의 따로 선 창이라 웹뷰를 가리지 않는다. popup과 겹쳐도 웹뷰를 숨기지 않는다.

## 2. 주 창의 모양

- **테두리 없는 창.** `NSWindowStyleMaskBorderless | Resizable | Miniaturizable`이다. 제목 막대와 창 단추가 없다. 가장자리를 끌어 크기를 바꾸는 것은 시스템이 한다. `ui_platform::window_caption`이 참이 되어 `caption_element`가 자리를 차지하고 그린다. caption을 그리는가는 플랫폼에 하나뿐이라, 보조 창도 같은 모양이 된다 (Windows처럼 창마다 앱이 caption을 그린다).
- **키 입력.** 주 창과 독립 창은 `canBecomeKeyWindow`·`canBecomeMainWindow`가 늘 참인 `LuilWindow`다. 테두리 없는 소유 보조 창도 키 창이 되는 판이다. 앱이 스스로 `styleMask`를 바꾼 창도 키 입력을 받는다.
- **투명 바탕.** `layered`면 창이 불투명하지 않고 Skia가 바탕을 알파 0으로 비운다 (`frame_state::transparent`). tree가 그린 알파대로 뒤가 비친다. 그래서 앱이 판을 칠한다 (예제는 둥근 `panel_element`). 둥근 모서리(`corner_radius`)만 주면 바탕은 불투명하고 모서리 바깥만 비친다. 배경 효과(`ui_frame::backdrop`)를 함께 주면 그 효과 view도 같은 모서리로 잘린다.
- **층·공간.** `topmost`는 시작 값이다. 실행 중에는 앱이 `ui_frame::topmost`를 싣고 바뀐 frame에서 옮긴다. 소유된 보조 창은 늘 주 창보다 한 층 위다. `all_spaces`는 `CanJoinAllSpaces | FullScreenAuxiliary`다.
- **활성화 정책.** 시작할 때 한 번 정한다. `automatic`은 번들의 `LSUIElement`를 따른다. 늘 `Regular`로 정해 Info.plist를 덮어쓰지 않으므로, 앱이 나중에 바꿀 때 Dock 아이콘이 잠깐 보였다 사라지는 일이 없다.

## 3. 직접 그린 caption의 끌기

테두리 없는 창의 왼쪽 단추 누름은 tree보다 host가 먼저 본다. Win32 비클라이언트 판정(`WM_NCHITTEST`)과 같은 규칙이고, 판정은 AppKit을 모르는 [`custom_caption_hit`](../src/macos/window_rules.h)이다.

1. 게시된 tree에서 `caption_element`가 선 띠와 그 설정(치수·창 단추)으로 [`caption_layout`](../src/host/caption_layout.h)을 짓는다 (`caption_band_in`, `make_caption_layout`, `hit_test_caption`).
2. 창 단추 자리는 그 창의 최소화·확대·닫기다. 누른 단추 위에서 뗄 때만 실행한다 (`caption_click_executes`와 같다).
3. 끌기 자리에 `caption_client` 표시를 단 element(앱 단추·검색 칸)가 서 있으면 그 자리는 tree의 것이다.
4. 나머지 띠는 창 끌기다. 두 번 누르면 시스템 설정 "윈도우 제목 막대를 이중 클릭하여"(`AppleActionOnDoubleClick`)를 따른다 (확대·최소화·없음).
5. tree에 `caption_element`가 없으면 끌 자리가 없다. Windows는 맨 위 띠를 기본으로 두지만, macOS의 테두리 없는 창은 앱이 그린 머릿줄의 단추를 끌기로 빼앗지 않게 caption을 둔 창만 끈다.

포인터 이동은 그대로 tree에 가므로 창 단추의 hover와 tooltip은 tree가 그린다. 띠를 누르는 것도 popup 밖의 누름이다.

**끌기.** 창 끌기는 host가 포인터를 따라 직접 옮긴다 (`performWindowDrag`가 아니다). 걸음마다 주 창이면 `window_delegate::on_window_moving(host, bounds)`가 불린다. 이것이 Win32 `WM_MOVING`의 자리다. `bounds`는 창 바깥 사각형이 갈 자리이고, 앱이 고친 왼쪽 위로 간다 (크기는 그대로다). 화면 작업 영역 안으로 맞추기, 머릿줄 위치를 기준으로 맞추기에 쓴다. 배치는 끌기 끝에 한 번 알린다 (Windows와 같다). 확대된 창은 시스템 끌기 문턱(3점)만큼 움직인 뒤 돌아갈 크기로 돌아와 포인터 밑에 선다. 잡은 자리의 가로 비율을 지킨다. 누르기만 한 것(두 번 누르기의 첫 누름)은 끌기가 아니다.

## 4. 비활성 앱의 hover

Skia view의 포인터 추적(`NSTrackingArea`)은 `inactive_hover`(기본 참)면 `NSTrackingActiveAlways`다. 앱이 앞에 있지 않아도 보이는 창이면 포인터 이동·hover·`hover_dwell`이 온다 (Windows의 `WM_MOUSEMOVE`와 같다). 거짓이면 `NSTrackingActiveInActiveApp`이다. popup 판과 도킹 표면도 같은 값을 따른다. 그래서 늘 위의 도구 창이 뒤에 있는 동안에도 머무름 카드가 선다.

## 5·6. 처음 자리와 자리 보고

- **처음 자리**는 저장 배치(`initial_placement`), 왼쪽 위 자리(`initial_position`), 주 화면 가운데의 차례로 정한다. 저장 배치는 Windows와 같은 규칙으로 거른다 ([`accepted_initial_placement`](../src/macos/window_rules.h)). 크기가 0 이하이거나, 끝이 32-bit 화면 좌표를 넘거나(`placement_in_screen_range`와 같은 식), 최소 크기(점 × 주 화면 배율)보다 작거나, 어느 화면에도 걸치지 않으면 통째로 버리고 다음 차례를 따른다. 받은 배치가 확대였으면 창은 처음부터 확대로 서고, 전체 화면이었으면 창이 보인 뒤 들어간다. 값은 보고로 받은 그대로다 (x·y는 창 내용의 왼쪽 위, 크기는 내용의 픽셀, 확대·전체 화면이면 돌아갈 자리). `initial_position`은 창 바깥 사각형의 왼쪽 위다. 저장 배치 없이 여는 주 창과 보조 창은 그 화면의 보이는 영역 안에 연다. 최소 크기보다 작으면 늘리고, 보이는 영역보다 크면 최소 크기까지만 줄이고, 밖으로 나가면 안으로 민다 ([`first_window_bounds`](../src/macos/window_rules.h)). 저장 배치는 사용자가 둔 자리라 다듬지 않는다. 보조 창의 저장 배치도 주 창과 같은 규칙으로 거른다.
- **보고.** 처음 자리를 정하는 동안의 이동·크기 변경은 알리지 않는다. 가운데 놓기의 `windowDidMove`, 저장 배치의 `setFrame:`, 앱이 `on_native_window_created`에서 고친 창이 여기에 든다. 창이 보인 뒤 실제 자리를 한 번 알린다. 그 전에 나간 가운데 자리를 앱이 저장해 두었던 배치에 덮어쓰지 않게 하려는 것이다. 첫 frame의 배치 요청(`window_placement_request`)도 그동안은 옮기기만 한다.
- **맞추는 도중의 알림.** AppKit은 창을 앞으로 내거나 옮기거나 내리는 호출 안에서 키 창·크기·자리의 알림을 보낸다. 그 알림이 부른 맞추기는 그 자리에서 돌지 않고, 지금 frame을 다 맞춘 뒤 가장 새 frame으로 한 번 더 돈다([`reentry_gate`](../src/macos/reentry_gate.h)). 안에서 곧바로 돌면 바깥이 새 창을 옛 frame으로 되돌린다.

## 7. 확대 보고

제목 막대가 없는 창의 확대는 host가 든다. `NSWindow.isZoomed`는 그런 창에서 참을 돌려준다 (`styleMask`를 Borderless로 바꾼 창, 높이가 작은 창 포함). 그 판정에 기대면 `maximized = true`에 옛 보통 자리를 실어 보고하게 되므로 기대지 않는다.

- 제목 막대가 있는 창은 시스템 확대(`zoom:`)와 `isZoomed`다. AppKit은 돌아갈 자리를 알려 주지 않으므로, host가 마지막 보통 상태의 자리를 주 창·보조 창마다 쥐고 확대된 동안 그 자리를 `maximized = true`와 함께 보고한다. 확대된 사각형을 보고하면 그 값으로 다시 연 창은 확대를 풀어도 큰 크기에 남는다. 확대 애니메이션의 중간 크기는 쥐지 않는다 (보조 창의 규칙은 [`placement_to_return`](../src/macos/window_rules.h)).
- 저장 배치의 `maximized`로 연 보조 창은 그 배치의 사각형이 돌아갈 자리다. 보조 창이 전체 화면인 동안은 배치를 보고하지 않는다. `fullscreen`은 주 창의 값이라 화면을 덮은 크기를 달리 적을 칸이 없다.
- 제목 막대가 없는 창의 확대(`ui_command::window_toggle_maximize`, caption 확대 단추, 두 번 누르기)는 그 화면의 보이는 영역을 채우고 돌아갈 자리를 든다. `maximized`는 앱이 확대한 동안만 참이다. 그동안 x·y·크기는 돌아갈 자리를, 나머지 때는 실제 사각형을 보고한다.
- 저장 배치의 `maximized`로 창을 여는 길도 주 창·보조 창 모두 같은 확대(`set_zoomed`)를 거친다. `zoom:`을 직접 부르면 테두리 없는 창은 host가 든 상태가 서지 않는다.

## 8. 시스템 제목 막대의 caption 앱 단추

제목 막대가 있는 창(`borderless`가 아닌 창)에서 `caption_element`는 자리를 차지하지 않는다. 그대로 두면 `caption_config::app_buttons`가 사라지므로, host가 게시된 tree의 `caption_element` 설정을 읽어, 그 창 제목 막대의 오른쪽 끝 부속 view(`NSTitlebarAccessoryViewController`)에 같은 단추를 세운다.

- 글리프는 codicon을 틀 그림(template)으로 그린다. 시스템이 제목 막대의 색으로 칠한다.
- tooltip과 접근성 이름은 `tooltip`이고, 켬 상태는 `enabled`다. 보조 기술이 읽는 요소는 단추의 셀이라 이름을 셀에도 단다.
- 누르면 지금 tree의 같은 key 단추의 액션을 낸다 (tree에서 누른 것과 같다).
- frame마다 읽는다. 단추를 더하거나, 빼거나, 바꾸거나, 끄면 다음 frame부터 선다.

`borderless`면 앱이 caption 전체(제목·창 단추·앱 단추)를 그린다. 어느 쪽이든 앱은 같은 `caption_element`를 tree에 둔다. 플랫폼마다 갈라 그리지 않는다.

## 9. 메뉴 막대

메뉴 막대는 host가 세운다 ([`app_menu_macos.mm`](../src/macos/app_menu_macos.mm)). 차례는 앱, 편집, 윈도우다. 앱이 자기 항목을 넣는 공개 API는 없다. 앱이 `application_config::notices_menu_title`에 이름을 주고 번들에 `third_party_notices.txt`를 실었으면 `standard_menu_items`와 상관없이 앱 메뉴 맨 위에 그것을 여는 항목이 선다 ([제3자 고지](concepts/consumer-contract.md#제3자-고지)). 이름의 기본값이 빈 까닭은 host가 앱이 청하지 않은 메뉴 항목을 세우지 않고, 그 글의 언어도 앱만 알기 때문이다.

| 메뉴 | 항목 | 단축키 | 동작 |
| --- | --- | --- | --- |
| 앱 | <제목> 가리기 | ⌘H | `hide:` |
| 앱 | 기타 가리기 | ⌥⌘H | `hideOtherApplications:` |
| 앱 | 모두 보기 | 없음 | `unhideAllApplications:` |
| 앱 | <제목> 종료 | ⌘Q | `terminate:`. 닫힘 훅(`ui_frame::close`)을 거친다 |
| 편집 | 실행 취소 … 전체 선택 | ⌘Z·⇧⌘Z·⌘X·⌘C·⌘V·⌘A | 표준 selector로 first responder에 간다. luil view가 첫 응답자면 view가 조합을 먼저 받는다 |
| 윈도우 | 닫기 | ⌘W | 키 창을 닫기 단추와 같은 길로 닫는다. 주 창은 닫힘 훅(`ui_frame::close`)을, 보조 창은 `ui_window::close`를 거친다. ⌘W는 앱이 먼저다 |
| 윈도우 | 최소화 | ⌘M | 키 창을 `miniaturize:`로 내린다 |
| 윈도우 | 확대/축소 | 없음 | 키 창을 확대한다 ([7](#7-확대-보고)과 같은 길) |

- **키 전달.** AppKit은 Command 조합을 메뉴보다 키 창에 먼저 준다. 그래서 창 class(`performKeyEquivalent:`)가 view와 웹뷰보다 앞에서 ⌘Q·⌘H·⌥⌘H·⌘M을 골라 메뉴에 준다. 초점이 글 칸, 키 잡기 칸, 열린 popup, 웹뷰 어디에 있어도 같다. 앱에는 키 이벤트로 가지 않는다.
- **조합 판정**은 AppKit을 모르는 순수 함수 [`menu_shortcut_of`](../src/macos/menu_rules.h)다. 수정자가 정확히 맞아야 한다. ⇧⌘H, ⇧⌘M, ⌃H, ⌥⌘M은 앱에 간다. 키 이름은 앱 단축키와 같은 변환(`named_key`)을 쓴다. 한글 입력 소스와 Caps Lock에서도 듣는다. `charactersIgnoringModifiers`를 `q`와 견주면 한글 입력 소스가 `ㅂ`을 실을 때 놓친다.
- **꺼진 항목의 키도 삼킨다.** 최소화는 키 창이 없거나, 소유된 보조 창(`NSPanel`)이거나, 전체 화면이면 꺼진다. 그때의 ⌘M은 앱 단축키나 글자 입력으로 새지 않는다. 키를 누르고 있어 되풀이되는 ⌘H·⌘M은 한 번만 듣는다.
- **닫기(⌘W)는 앱이 먼저다.** 탭이나 문서를 닫는 데 쓰는 앱이 많아 메뉴가 앞서 가져가지 않는다. 앱과 tree가 갖지 않은 때에만 되넘긴 이벤트로 메뉴에 닿는다. 키보드가 웹뷰에 있어도 같다. 창 class가 ⌘W([`close_shortcut`](../src/macos/menu_rules.h))를 페이지보다 먼저 집어 그 창의 tree와 앱에 묻고, 아무도 갖지 않으면 창에 되넘기지 않고 메뉴에만 준다. 되넘기면 페이지가 메뉴보다 먼저 받아 삼킬 수 있기 때문이다. 그래서 페이지의 script는 ⌘W를 받지 못한다. 앱이 닫기를 주지 않은 보조 창, popup 판, 도킹 표면, 파일 패널이 키 창이면 꺼진다. 누르고 있어 되풀이된 키는 다음 창을 닫지 않는다.
- **`performMiniaturize:`를 쓰지 않는다.** 제목 막대의 단추를 누르는 것이라 `borderless` 창에서는 소리만 난다. `miniaturize:`는 그런 창도 내린다.
- **accessory 앱.** `NSApp`은 Dock에 없는 앱의 `hide:` 항목을 꺼진 것으로 답한다. 가리기 자체는 그 앱에서도 된다. 그래서 항목의 대상을 host의 객체로 두고 `[NSApp hide:]`로 넘긴다.
- **되살아날 때.** 앱이 숨긴 주 창(`ui_frame::main_hidden`)은 가렸다 다시 보여도 나타나지 않고, 가리기 전에 내려간 창은 내려간 채다. 닫히지 않고 남은 popup은 앵커 창과 함께 숨었다가 함께 돌아온다. 가리기와 최소화는 닫힘 훅을 부르지 않는다.
- **글의 언어**는 텍스트 편집 메뉴와 같다 ([결정 1](i18n-adoption-design.md)). 앱이 정한 언어(`set_text_languages`), 없으면 OS 언어다. 실행 중에 바꾸면 다음 frame이나 메뉴를 여는 때에 새 글이 선다. 문자열 키는 `app_menu_*`이고 편집 항목은 `text_edit_menu_*`·`undo_command_*`를 다시 쓴다.
- **창 목록**은 시스템이 윈도우 메뉴(`NSApp.windowsMenu`)에 붙인다. popup 판과 도킹 표면은 넣지 않는다. 시스템은 제목 막대가 없는 창도 넣지 않으므로 `borderless` 주 창은 목록에 없다.
- **끄기.** `standard_menu_items`가 거짓이면 종료와 편집 메뉴만 선다. ⌘H·⌥⌘H·⌘M은 앱의 키로 간다. ⌘W는 앱에 가고, 앱이 갖지 않아도 host가 창을 닫지 않는다. macOS에서 `Ctrl+H`나 `Ctrl+M`(주 단축키가 Command로 옮겨진다)을 명령에 묶은 앱이 쓴다.
- **예약 조합.** 데스크톱의 `system_reserved_chord`는 ⌘Q와 ⌘Tab을 늘, ⌘H·⌥⌘H·⌘M을 `standard_menu_items`가 참일 때만 예약으로 답한다 (`ui_platform::standard_menu_shortcuts`). 전역 단축키도 같은 답을 쓴다.

**그 밖의 조합은 앱이 먼저다.** 위의 메뉴 단축키가 아닌 Command·Control 조합은 luil view가 첫 응답자면 메뉴보다 먼저 받아 tree에 보낸다. 누가 그 조합을 갖는지는 input thread의 tree와 `interaction_policy::on_key`가 정하므로, view는 키에 표(`key_pressed_event::report_ticket`)를 달아 보내고 NSEvent를 쥔다. 아무도 갖지 않았다는 답(`app_host::wake_signals::key_report`)이 오면 그 이벤트를 `[NSApp sendEvent:]`에 다시 태운다. 그래서 앱이 더한 메뉴의 키 등가물과 시스템 단축키가 그대로 듣는다. 되넘긴 이벤트는 view가 다시 받지 않는다.

- 키 잡기 칸(`interaction_snapshot::key_capture`)과 선 메뉴 막대(`menu_keys`)는 모든 키를 갖는다. 그동안은 되넘기지 않는다.
- 답이 오기 전에 키 창이 바뀌었으면 그 이벤트는 버린다.

**편집 메뉴는 표준 selector다** (`undo:`·`redo:`·`cut:`·`copy:`·`paste:`·`selectAll:`). 대상을 두지 않아 첫 응답자에게 간다. 그래서 웹뷰의 입력 칸, 저장 패널의 이름 칸, 대화상자의 입력 칸에서 Command+C·V가 듣는다. luil view는 같은 selector를 구현해, 항목을 눌렀을 때 tree에 그 단축키를 보낸다.

## 10. 실행 중 실패와 종료

worker 예외, 그리기 실패, 화면 남기기 실패는 [실행 중 실패](concepts/threading-model.md#실행-중-실패)의 규칙대로 `app_delegate::on_runtime_failure`에 알린다. 쌓고 내는 차례는 AppKit을 모르는 [`runtime_failure_queue`](../src/macos/runtime_failures.h)이고 iOS host도 같은 것을 쓴다.

- **때.** 통지는 run loop의 기본 모드에서만 울리는 시계가 낸다. 창 크기 끌기, 메뉴, modal 창(`runModal`)은 다른 모드로 돌므로 그것이 끝난 뒤에 알린다. 그 루프 안에서 앱을 끝내면 루프를 부른 쪽이 거둔 앱으로 돌아온다. 파일 패널은 sheet라 도는 루프가 없어 떠 있어도 기다리지 않는다.
- **닫기.** 훅과 알림 창이 도는 동안의 닫기·Command+Q·`application_exit`는 미뤘다가 다시 낸다. worker가 멈춘 뒤의 닫기는 앱에 먼저 알리고 끝낸다. 로그아웃·재시작·시스템 종료는 미루지 않는다.
- **세션 종료.** 로그아웃·재시작·시스템 종료는 닫힘 훅을 거치지 않는다. `app_host::shutdown`이 종료 저장과 thread 정리를 마친 뒤 `applicationShouldTerminate:`에 `NSTerminateNow`로 답하고, AppKit이 프로세스를 끝낸다. 취소로 답하고 스스로 끝나면 loginwindow가 세션 종료 전체를 그만둔다. 그래서 이 길에서는 `run_application`이 돌아오지 않고 `main`의 남은 코드, 도는 중이던 앱 훅의 나머지, 지역 객체의 소멸자도 돌지 않는다. 저장은 종료 메시지(`logic_driver::make_close_message`)에서 한다. 45초 안에 끝나지 않으면 macOS가 세션 종료를 그만둔다. 배경 프로세스는 기다려 주지 않으므로, Dock에 서지 않는 앱(`activation_policy::accessory`)은 바뀔 때마다 저장해 두는 쪽이 안전하다. 보통의 종료(닫기 단추, Command+Q, Dock)는 언제나 취소로 답하고 `[NSApp stop:]`으로 끝나 `run_application`이 돌아온다. 요청이 세션 종료인가는 종료 AppleEvent에 실린 사유로 가른다.
- **끝내기.** 치명적인 실패는 앱이 받지 않았으면 알림 창(`NSAlert`)을 보인 뒤, 받았으면 바로 끝낸다. 끝내는 길은 보통의 종료와 같다. `run_application`은 1을 돌려준다.
- **smoke 구동**은 알리지 않고 진단과 종료 코드만 낸다. 사람이 누를 창이 뜨면 시험이 멈춘다.

## 아직 없는 것

- "<제목>에 관하여", 설정(⌘,), 서비스, 모두 최소화(⌥⌘M), 모두 앞으로 가져오기는 메뉴에 없다.
- popup 판의 위·아래 화살표 칸(Win32 `scroll_up_strip`)은 없다. 작업 영역보다 긴 판은 휠로만 흘린다.
- 판이 실제로 그려졌는가는 대본으로 보지 못한다 (`snapshot`은 다시 그려 찍는다). 화면을 읽으려면 화면 기록 권한이 필요하다.

## 검증

- core test [`macos_window_rules_tests.cpp`](../tests/macos_window_rules_tests.cpp): 저장 배치 거르기, 확대된 창이 돌아갈 자리, caption 판정(창 단추·앱 단추·끌기 띠·caption이 아래에 선 tree·caption 없는 tree), 두 번 누르기 설정, 끌기 걸음과 앱이 고친 자리, popup의 화면 자리(창 밖·화면 끝 밀기·하위 메뉴 뒤집기·긴 판).
- core test [`macos_menu_rules_tests.cpp`](../tests/macos_menu_rules_tests.cpp): 메뉴가 받는 조합과 앱에 가는 조합(`standard_menu_items`가 거짓인 경우 포함), 웹뷰에서 앱에 먼저 묻는 ⌘W의 판정, 닫기·최소화·확대를 켜는 조건, 한국어·영어 메뉴 글. 플랫폼 test [`macos_app_menu_tests.mm`](../tests/macos_app_menu_tests.mm): 창 없이 세운 실제 `NSMenu`의 차례·단축키·언어 전환과 ⌘M·⌘W 실행.
- core test [`macos_runtime_failures_tests.cpp`](../tests/macos_runtime_failures_tests.cpp): 치명적인 실패의 판정, 하나씩 난 차례대로 내기, 도는 동안 난 실패와 닫기의 미룸, 치명적인 실패 뒤와 끝난 앱의 버림.
- 창 test(CTest 표지 `window`, `LUIL_ENABLE_APPLE_DEVELOPMENT_HOOKS`를 켠 구성): 예제 `luil_tool_window`를 띄워 [입력 대본](../tests/macos)을 돌린다. [`run_window_script.cmake`](../tests/macos/run_window_script.cmake)가 앱의 `luil tool:`·`luil script:` 줄을 차례대로 본다. 메뉴·상태 항목 test는 앱이 활성이어야 볼 수 있다. 화면이 잠긴 동안에는 시스템이 잠금 화면 말고는 어느 앱도 앞에 세우지 않으므로 앱을 띄우지 않고 건너뛴다. 잠기지 않은 화면에서 활성을 얻지 못하면 건너뛰지 않고 실패한다.

  | test | 항목 |
  | --- | --- |
  | `luil_macos_window_popups` | 1. 창 밖의 판, 키 창·활성 유지, Esc·바깥 누름 닫힘, 비활성 앱의 머무름 카드 |
  | `luil_macos_window_look`, `luil_macos_window_active_hover` | 2·4. 테두리 없음·비치는 창·늘 위·모든 공간·accessory, 추적 옵션 |
  | `luil_macos_window_caption` | 3·7. 끌기와 끌기 중 자리 고치기, 끝에 한 번 알림, 두 번 누르기·확대 단추와 그 보고, 앱 단추의 `topmost` |
  | `luil_macos_window_placement`, `_zoomed`, `_offscreen` | 5·6. 저장 배치로 열기, 처음 자리 한 번 알림, 화면 밖 배치 거르기 |
  | `luil_macos_window_titlebar` | 8. 제목 막대의 앱 단추(글리프·tooltip·이름·누름) |
  | `luil_macos_window_tray_popup` | 상태 항목에 붙은 판(`--tray`): 항목 아래 끝 맞춤, 마우스·키보드 누름, Esc·바깥 누름·항목 사라짐, 숨은 주 창·비활성 앱, 항목 이동, 화면보다 긴 판의 metrics ([설명](popup-system-anchor-design.md)) |
  | `luil_macos_window_popup_metrics` | popup의 실제 크기·배율 통지: 처음 한 번, 같은 값은 생략, 열린 채 배율 변경(대본 `scale`로 흉내), 다른 배율에서 다시 열기 ([설명](popup-metrics-design.md)) |
  | `luil_macos_window_menu_` 뒤에 `borderless`·`titled`·`accessory` | 9. 메뉴 글(영어·한국어), ⌘H·⌘M·⌘Q와 앱에 가는 이웃 조합, 되살아난 창의 키 입력 |
  | `luil_macos_window_menu_fields`, `_kept_popup` | 9. 글 칸의 한글 조합 중, 키 잡기 칸, 열린 popup에서의 ⌘H·⌘M |
  | `luil_macos_window_menu_windows` | 9. 소유된 보조 창(꺼진 최소화)과 독립 보조 창, 내려간 창이 가리기 뒤에도 내려가 있음 |
  | `luil_macos_window_menu_tray` | 9. 앱이 숨긴 주 창과 상태 항목 판에서의 ⌘H |
  | `luil_macos_window_menu_off` | 9. `standard_menu_items = false`면 키가 앱에 감 |
  | `luil_macos_window_menu_webview` | 9. 키보드가 웹뷰에 있을 때의 ⌘W: 앱이 쓰면 창이 남고, 쓰지 않으면 닫히며, 페이지는 받지 않음 |

- ⌥⌘H는 다른 앱을 실제로 가리므로 창 test가 누르지 않는다. 항목과 판정만 test가 본다. 웹뷰에 초점이 있을 때의 ⌘H·⌘M·⌘Q와 전체 화면 창의 꺼진 최소화도 창 test에는 없다.

- 테두리 없는 창의 가장자리 크기 조절은 시스템이 하고, 배치는 끌기 끝에 한 번 알린다 (`windowDidEndLiveResize`, Win32 `WM_EXITSIZEMOVE`와 같다).
- popup 판은 가려진 상태로 처음 서서 첫 그리기를 건너뛴다. 그래서 판도 창 delegate로 가림 알림을 받아 보이게 된 뒤 다시 그린다 (이동·크기 알림은 판에서 쓰지 않는다).

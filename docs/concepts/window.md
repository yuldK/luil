# Win32 창과 표면

[`run_application_window`](../../include/luil/win32/win32_window.h)는 Win32 메시지와 luil 스레드 모델 사이를 연결한다. UI thread는 메시지를 raw event로 번역하고, 게시된 frame/tree/snapshot을 모아 그리며, 창 조작·clipboard·TSF·파일 dialog처럼 UI thread가 필요한 작업을 실행한다.

부른 thread의 COM STA와 OLE도 이 함수가 세우고 돌아올 때 놓는다. 접근성·TSF·파일 끌기·셸 개체가 모두 이것을 전제하므로 앱이 잊을 수 있는 준비로 두지 않는다. 앱이 이미 STA를 세웠으면(`com_sta_scope`) 겹쳐 잡는다. MTA로 초기화된 thread에서 부르면 창을 만들지 않고 시작 실패를 알린 뒤 1을 돌려준다. 앱이 창이 끝난 뒤까지 COM 개체를 쥐면 앱이 `com_sta_scope`를 더 넓게 잡는다.

## 표면

창 종류별 procedure를 복제하지 않고 공통 `window_surface`에 입력·cursor·focus·drop·render 동작을 둔다. `caption_surface`는 custom caption과 비클라이언트 hit test를 더하고, `main_surface`, `secondary_surface`, `popup_surface`가 각 창의 수명과 배치를 조립한다. 표면마다 HWND, renderer, tree, scale, id가 있다. 주 창 id는 비어 있다.

popup은 `ui_popup::anchor`가 가리키는 표면의 client 좌표·소유자·배율을 따른다. anchor가 비어 있으면 주 창이며, anchor 표면이 사라지면 popup도 만들지 않는다. popup은 `WS_EX_NOACTIVATE`라 keyboard focus를 받지 않으므로 anchor의 TSF session이 연결된 popup tree를 함께 본다.

파일 drop은 각 표면의 `IDropTarget`이 받는다. 수락과 drop 액션은 UI 스레드가 게시된 tree에 동기적으로 질의한다. 수락 element가 없을 때만 window delegate로 전달한다. 표면은 앱 소유 상태를 알지 못하고 `surface_context`로 host, frame, palette, popup 목록, wake와 action callback을 빌린다.

## Popup 닫힘

UI thread는 다음 계기를 `ui_popup::dismiss(reason)`으로 전달한다.

| 계기 | reason |
| --- | --- |
| popup 밖 pointer press | `pointer_press_outside` |
| anchor 내용의 wheel | `wheel_scrolled` |
| Esc | `escape_key` |
| 표면 이동 | `surface_moved` |
| 표면 resize | `surface_resized` |
| activation 변경 | `activation_changed` |

빈 dismiss callback은 해당 계기에 popup을 유지한다. 어떤 popup도 Esc를 닫지 않으면 키를 삼키지 않고 앱 정책으로 보낸다.

Win32 host는 계기에 해당하는 callback을 모두 부른 뒤에 받은 동작을 차례로 배분한다. 동작이 app UI 명령이면 배분은 줄에 넣기까지이고, delegate는 그 메시지가 끝난 뒤 주 창의 차례에 불린다([여러 창](../multi-window-design.md#앱-ui-명령의-차례)). frame 대조로 앵커가 사라져 닫히는 popup의 동작도 대조를 마친 뒤에 배분한다.

## Frame과 repaint

`WM_PAINT`가 `window_surface::render()`를 호출하는 유일한 그림 경로다. frame·interaction 게시나 `WM_SIZE`, `WM_DPICHANGED`, 테마 변경, timer는 표면을 무효화한다. render는 최신 frame/tree/interaction, client rect, maximized 상태, DPI, 고대비를 결합해 `frame_state`를 만들고 글꼴 설정을 반영한다. 실제 팔레트는 `draw_frame()`이 합성한다. surface별 interaction은 표면 경계에서 필터링하고 caption hover를 그 뒤에 합친다.

caption button은 `caption_config::buttons`, `caption_layout`, `window_style_for()`가 같은 목록을 사용해야 그림·hit test·Win32 style이 일치한다. 없는 버튼은 자리와 style을 모두 차지하지 않는다. `WS_THICKFRAME`과 `WS_SYSMENU`는 버튼 목록과 독립이다.

주 창의 표시 방식은 `window_config::presentation`이 고른다. 기본(`standard`)은 렌더러가 창에 그리고 OS가 크기를 바로 바꾼다. `layered`는 레이어드 창에 `UpdateLayeredWindow`로 내며, 크기가 바뀌는 배치를 그 크기의 tree가 올 때까지 미뤘다가 frame과 한 호출로 낸다 — 위·왼쪽 끝이 움직이는 크기 변경에서 아래·오른쪽 내용이 한 합성도 튀지 않는다. CPU 렌더러만 쓰고 주 창에만 적용한다([레이어드 표시](../layered-presentation-design.md)).

창 뒤의 배경 효과(mica·acrylic)는 주 창은 `ui_frame::backdrop`, 보조 창은 `ui_window::backdrop`, popup은 `ui_popup::backdrop`으로 frame마다 고른다. 표면에 맞는 길(활성화되는 표준 창의 시스템 배경 효과, 레이어드 창과 popup의 accent acrylic)은 luil이 고르고, 효과가 실제로 선 표면에서만 바탕과 캡션을 `backdrop_background`로 옅게 칠한다. 서지 않으면 불투명하게 그리고 주 창·보조 창은 까닭을 `make_backdrop_message`로 알린다([창 배경 효과](../backdrop-design.md)).

작업 표시줄 단추의 진행률과 오버레이 아이콘은 주 창은 `ui_frame::taskbar`, 독립 창(`ui_window::independent`)은 `ui_window::taskbar`로 frame마다 지금 바라는 상태를 싣는다. UI thread는 게시 wake에서 창 대조 뒤에 마지막으로 적용한 것과 견줘 바뀐 것만 `ITaskbarList3`로 옮기고, 셸이 단추를 만들었다고 알리는 등록 메시지(`TaskbarButtonCreated`)를 받으면 요청을 처음부터 다시 낸다. 단추가 서기 전과 주 창이 숨은 동안은 요청을 쥐기만 한다. 소유된 창은 단추가 없어 읽지 않는다. 반영 상태는 `make_taskbar_message`로 알리고, 이 프로세스가 셸에 낼 수 있는지는 `ui_platform::capabilities::taskbar`다. Android는 받고 무시한다([작업 표시줄 진행률과 오버레이](../taskbar-design.md)).

같은 이름의 둘째 인스턴스가 보낸 명령 줄 인자와 작업 폴더는 `window_environment::instance`를 단 첫째의 주 창이 받는다. `run()`이 `on_started` 뒤 창을 보이기 전에 주 창에 이름 표식(창 속성)을 걸고, 둘째(`single_instance::send_to_primary`)가 그 표식으로 첫째의 주 창을 찾아 `WM_COPYDATA`로 보낸다. 주 창은 UI thread에서 `window_delegate::on_instance_arguments`로 앱에 건네고 앱의 답(받았는가)을 보낸 쪽에 돌려준다. 보낸 쪽이 `activate`를 켰으면 보이는 주 창을 앞으로 세운다(최소화는 되살리고, 숨은 주 창은 보이게 하지 않는다). 표식은 host를 거두기 직전에 지운다. 관리자 권한 첫째가 낮은 권한 프로세스의 인자를 받으려면 앱이 `instance_from_lower_integrity`를 켠다. Android는 `unsupported`다([둘째 인스턴스의 인자 넘기기](../single-instance-args-design.md)).

주 창과 보조 창은 끌기 중 배치를 모아 `WM_EXITSIZEMOVE`에서 한 번 보고한다. 끌기 밖의 이동·크기 변경(단축키, 맞춰 붙이기, `SetWindowPos`, 최대화·복원)은 게시 메시지 한 번으로 모아 마지막 배치를 알린다. 최소화·전체 화면 동안과 luil의 명시적 전환 중에는 중간 배치를 보내지 않는다. 주 창은 전체 화면 전환 결과와 종료 직전 배치도 delegate에 보고한다. 사용자가 주 창을 끄는 동안(`WM_MOVING`)에는 `window_delegate::on_window_moving`으로 앱이 갈 자리의 왼쪽 위를 고칠 수 있고, 크기는 바꾸지 않는다. 앱이 복원할 배치는 `window_placement_revision`이 새로울 때만 적용한다. 창 또는 renderer 생성이 실패하면 `show_startup_error`가 디버그 출력과 메시지 상자를 내며 smoke 모드에서는 상자를 생략한다. 상자의 제목과 앞글은 `window_config::startup_error`로 앱이 정한다. 만들다 실패해 거두는 창은 `WM_QUIT`을 남기지 않는다. 남기면 상자가 뜨자마자 닫힌다. 창이 선 뒤의 실패는 [실행 중 실패](threading-model.md#실행-중-실패)의 길로 간다.

## 초기 배치

저장한 [`window_placement`](../../include/luil/app/window_values.h)를 `window_config::initial_placement`에 넣으면 창 생성 단계에서 복원한다. `initial_position`과 논리 크기 `initial_width`·`initial_height`보다 우선한다.

```cpp
luil::win32::window_config config {};
config.initial_placement = saved_placement;
```

위치 값은 배치 보고의 `GetWindowPlacement` 작업 영역 좌표이고, 크기는 **물리 픽셀**이다. 대상 모니터의 DPI를 생성 전에 구하고, 저장 크기에 배율을 다시 곱하지 않는다. 최대화도 숨은 창에서 확정하며 renderer와 host는 최종 client 크기를 본다. delegate의 크기·DPI와 초기 배치 메시지는 `driver.start()` 뒤, 첫 `make_frame()` 전에 처리하므로 최초 tree부터 복원된 배치로 레이아웃한다. `fullscreen`도 첫 표시 전에 적용하며 정상 배치를 돌아갈 자리로 보존한다.

양수가 아닌 크기, 대상 모니터의 DPI로 계산한 최소 크기 미만, 좌표 덧셈 오버플로, 연결된 모니터와 겹치지 않는 배치는 **전체를 무시**한다. 이때 `initial_position`·`initial_width`·`initial_height`를 사용한다. 초기 배치를 생략한 경우도 같은 기본 배치다. 실행 중 frame의 복원 요청은 기존 `window_placement_revision` 경로를 사용한다.

저장 배치를 쓰지 않는 창은 만든 뒤 그 모니터의 배율로 `initial_width`·`initial_height`를 곱해 크기를 잡는다. 곱한 크기가 작업 영역을 넘으면 작업 영역으로 줄이고, 창이 작업 영역을 벗어나면 안으로 민다. 최소 크기보다 작게 청하면 최소 크기로 늘린 뒤 자리를 정한다. `initial_position`으로 정한 자리도 같다. 여기서 작업 영역은 최대화한 창이 서는 사각형이라, 자동 숨김 appbar가 있는 가장자리는 비운다. 그러지 않으면 배율이 높은 화면에서 첫 화면의 아래쪽이 작업 표시줄 뒤로 나간다. 저장 배치는 사용자가 둔 자리라 다듬지 않는다.

저장 상태를 첫 표시부터 유지하되 `STARTUPINFO`의 비활성·최소화·숨김 정책을 함께 따른다. `SW_SHOWNOACTIVATE`와 `SW_SHOWMINNOACTIVE` 실행은 초점을 가져오지 않는다. 초기 배치가 없으면 `STARTUPINFO`에 표시 명령이 있을 때 그것을, 없을 때 `SW_SHOWDEFAULT`를 쓴다. 프로세스의 첫 창만이 아니라 다시 띄운 주 창도 같다.

초기 배치가 없거나 무시된 실행도 첫 표시 직후 **실제 배치를 한 번 알린다**(`make_window_placement_message`). 저장한 배치가 없는 첫 실행에서 앱이 사용자가 창을 움직이거나 끝낼 때까지 저장할 값을 모르면, 그 사이에 비정상 종료한 다음 실행도 또 기본 배치다. 초기 배치가 있는 실행은 첫 `make_frame()` 전의 초기 메시지가 이미 그 값을 알렸다.

## 전체 화면

전체 화면은 **테두리 없는 창**이다. 제시가 DirectComposition 합성 swap chain을 지나므로 독점 전체 화면(exclusive fullscreen)은 설 수 없다 — 합성 swap chain은 `SetFullscreenState`를 받지 못한다. 그래서 유일하게 가능한 길인 "`MONITORINFO::rcMonitor`를 그대로 덮는 창"을 구현한다. rcWork를 쓰는 다른 계산(최대화 한계, popup 다듬기, 보조 창 초기 배치)과 달리 여기만 rcMonitor를 목표로 삼는다.

**주 창 전용이다.** 보조 창(소유된 창·독립 창)과 popup은 대상이 아니다. 보조 창도 배치 보고·복원은 받지만([여러 top-level window](../multi-window-design.md)) 화면을 덮는 창이 여럿이면 어느 것이 덮는지가 앱 상태 밖에서 갈리므로 전체 화면은 주 창에만 둔다. 이미 보이는 주 창은 명령과 배치 요청 모두 **들어가기 직전 창이 서 있는 모니터**의 `rcMonitor`를 덮는다.

`ui_frame::fullscreen`에 원하는 상태를 매 frame 싣는다. UI thread는 첫 표시 후와 게시 wake에서 보이는 창을 대조하고, 상태가 다를 때만 전환한다. 값이 비면 전체 화면을 제어하지 않는다. 사각형 없이 들어가면 그 순간의 창 배치를 복원 자리로 삼는다. 같은 frame에 새 배치 요청도 있으면 사각형과 최대화 여부는 배치 요청에서, 전체 화면 여부는 `ui_frame::fullscreen`에서 취한다. `ui_command::window_toggle_fullscreen`은 즉시 뒤집고, 다음 게시 wake는 frame에 실린 상태를 다시 적용한다.

그래서 `ui_frame::fullscreen`에는 **앱이 정한 값만** 싣는다. 이 값을 싣는 앱은 명령 대신 자기 상태를 뒤집고, 배치 보고의 `fullscreen`을 이 값에 되비추지 않는다. 대조는 게시마다 하고 전환마다 보고가 나가므로, 보고를 되비추는 앱에서는 늦게 도착한 보고와 새 frame이 서로를 뒤집어 전체 화면이 끝없이 들락거린다. 배치 보고의 `fullscreen`은 tree를 다시 짓고 저장하는 데만 쓴다.

명령과 `ui_frame::fullscreen`은 최소화된 창을 전체 화면으로 넣지도 빼지도 않는다. 들어가면 "최소화"가 돌아갈 배치로 갈무리되어 나올 때 창이 최소화되고, 나오면 `SetWindowPlacement`가 사용자가 내려 둔 창을 되살리기 때문이다. `ui_frame::fullscreen`과 전체 화면 배치 요청은 창이 되살아난 뒤의 wake에서 적용하고(게시 번호를 그때 소비한다), 한 번뿐인 명령은 버린다. 전체 화면이 아닌 배치 요청은 예전처럼 창을 되살리며 적용한다.

창이 지금 어떤 모습인지는 [`window_display_mode`](../../src/host/window_display_mode.h) 한 값이다. 그 값으로 Win32가 정하는 것은 [`window_mode.h`](../../src/win32/window_mode.h)에 있다. 창 스타일, 비클라이언트 판정, `WM_GETMINMAXINFO`의 최대화 크기, DWM 프레임이 모두 이 값을 본다. 특히 **스타일은 버튼 집합과 모드를 함께 받는 하나의 계산**이다. `caption_surface::set_caption`이 버튼이 바뀔 때마다 `GWL_STYLE`을 통째로 다시 쓰기 때문에, 전체 화면이 스타일을 나중에 덧칠하는 방식이면 caption이 바뀌는 아무 frame에서나 그 덧칠이 지워진다.

전체 화면인 동안의 차이는 다음과 같다.

| 자리 | 통상·최대화 | 전체 화면 |
| --- | --- | --- |
| 창 스타일 | `WS_THICKFRAME`, 버튼에 따른 `WS_MAXIMIZEBOX` | 둘 다 없음 (`WS_SYSMENU`·`WS_MINIMIZEBOX`는 남는다) |
| 비클라이언트 판정 | 테두리·모서리·시스템 메뉴·버튼·끌기 | 전부 `HTCLIENT` |
| `ptMaxSize` | 모니터 작업 영역(rcWork)으로 제한. 자동 숨김 appbar가 있는 가장자리는 모니터 끝에서 2px를 비운다 | 건드리지 않음 |
| `ptMinTrackSize` | 앱의 최소 client 크기 | 건드리지 않음 — 최소 크기보다 작은 모니터에서 창이 모니터 밖으로 삐져나오지 않는다 |
| DWM 프레임 | `MARGINS`의 위쪽 1px | 0 (그 한 줄이 화면 맨 위의 이음매가 된다) |

자동 숨김 appbar(작업 표시줄)는 작업 영역을 줄이지 않는다. 비클라이언트가 0인 창을 작업 영역대로 최대화하면 모니터를 빈틈없이 덮고, 셸은 그 창을 전체 화면으로 보아 appbar를 그 아래에 둔다. 그래서 작업 영역이 모니터와 같으면 가장자리마다 `ABM_GETAUTOHIDEBAREX`로 물어 있는 쪽을 비운다(`maximized_area_for`). 작업 영역이 더 좁으면 창이 모니터를 덮지 않으므로 묻지 않는다. 최대화 크기 한계와 저장 배치가 최대화인 첫 표시가 같은 계산을 쓴다. 최대화해 둔 동안 자동 숨김을 켜고 끈 것은 다음 최대화부터 따른다.

크기 조절을 판정만으로 막지 않는 이유는 Alt+Space의 시스템 메뉴와 Win+↑가 그 판정을 지나지 않기 때문이다. 스타일에서 함께 빼야 화면과 상태가 갈라지지 않는다.

들어갈 때 갈무리하는 것은 `GWL_EXSTYLE`와 `WINDOWPLACEMENT` 전부(`rcNormalPosition`과 `showCmd`)이고, 그 뒤 `SWP_FRAMECHANGED | SWP_NOZORDER | SWP_NOACTIVATE`로 모니터 사각형에 옮긴다. 갈무리에 실패하면 들어가지 않는다 — 돌아갈 자리를 모르는 전체 화면은 창을 되찾을 길이 없는 상태다. 나올 때 그 둘을 그대로 되돌리므로 최대화된 창에서 들어가면 최대화된 창으로 나온다.

화면 가장자리에 맞춰 붙인 통상 창은 `GetWindowPlacement`가 붙이기 전 자리를 보고할 수 있다. 명령이나 `ui_frame::fullscreen`으로 들어갈 때는 `GetWindowRect`의 보이는 사각형을 현재 모니터의 작업 영역 좌표로 바꾸어 복원 자리로 쓴다. 최대화·최소화된 창과 숨은 시작 창은 원래 `WINDOWPLACEMENT`를 보존한다. 해제하면 들어가기 직전 사각형을 복원하며, Windows의 붙임 그룹까지 복원하지는 않는다.

**`GWL_STYLE`은 갈무리하지 않는다.** 들어갈 때가 버튼 집합과 모드로 계산해 세우는 값이므로 나올 때도 같은 계산이다(`custom_window_style_for(buttons, normal)`). 갈무리한 비트를 되돌리면 전체 화면인 동안 앱이 바꾼 버튼 집합이 그 순간 뒤집힌다 — 전체 화면에서 최대화 버튼을 접은 앱이 나올 때 `WS_MAXIMIZEBOX`를 되찾아, 캡션은 그 버튼을 그리지 않는데 Win+↑·캡션 더블클릭·시스템 메뉴의 최대화만 사는 창이 된다. `set_caption`은 버튼 집합이 바뀔 때만 `GWL_STYLE`을 다시 쓰므로 그 어긋남은 저절로 지워지지도 않는다.

다시 계산한 값에 `WS_MAXIMIZE`가 없다는 것이 나올 때의 **자리**도 정한다. 최대화된 창에서 전체 화면에 들어가면 그 표식은 내내 남고(자리를 직접 준 `SetWindowPos`는 지우지 않는다), 남은 채로 `SetWindowPlacement`에 `SW_SHOWMAXIMIZED`를 주면 OS가 이미 최대화된 창으로 보아 사각형을 다시 세우지 않을 수 있다 — 창이 화면을 덮은 크기 그대로 앉는다. 계산한 스타일을 통째로 쓰는 것이 곧 그 표식을 지우는 일이라, 나올 때의 자리는 OS의 그 모서리에 기대지 않는다.

## 전체 화면과 모니터 변화

덮는 사각형은 **들어갈 때 한 번 재고 마는 값이 아니다.** 모니터 사각형이 바뀌면 창도 따라가야 "rcMonitor를 덮는 창"이라는 말이 계속 참이다. 그러지 않은 창은 여전히 테두리가 없고 판정도 어디나 `HTCLIENT`라, 사용자가 크기를 되돌릴 길이 전체 화면 해제밖에 없다.

| 메시지 | 전체 화면 | 통상·최대화 |
| --- | --- | --- |
| `WM_DPICHANGED` | 제안 사각형을 **버리고** 지금 모니터의 rcMonitor를 다시 구해 앉힌다 | 보통은 OS 제안을 적용한다. 물리 픽셀로 명시한 복원 중에는 요청 크기를 유지한다 |
| `WM_DISPLAYCHANGE` | 지금 모니터의 rcMonitor를 다시 구해 앉힌다 | 아무것도 하지 않는다 |

`WM_DPICHANGED`의 제안 사각형은 지금 창 사각형에 배율 비를 곱한 값이다. 1920x1080 모니터를 100%에서 150%로 바꾸면 모니터는 그대로인데 창만 2880x1620이 되므로 전체 화면 창에는 쓸 수 없다. 배율 값 갱신·metrics 게시·popup 다시 맞추기는 두 길이 똑같이 지나고, 달라지는 것은 사각형을 어디서 얻는가뿐이다.

`WM_DISPLAYCHANGE`는 해상도 변경과 모니터 연결·해제다. 전체 화면이 아니면 아무것도 하지 않는다 — 통상 창을 화면이 바뀔 때마다 옮기는 것은 사용자의 몫이고, 화면 밖으로 나간 창을 다듬는 것은 이미 OS가 한다.

## 전체 화면과 저장되는 배치

`window_placement::fullscreen`이 참이면 나머지 값은 지금 창의 사각형이 아니라 **돌아갈 자리**다. `maximized`와는 겹쳐 쓴다: 둘 다 참이면 "지금은 전체 화면, 나오면 최대화된 창"이다. 그래서 한 줄을 저장했다가 그대로 다시 넣으면 전체 화면으로 열리면서 돌아갈 자리도 함께 산다.

전체 화면인 동안 OS의 관측값은 쓸 수 없다. 들어갈 때의 `SetWindowPos`가 `rcNormalPosition`을 모니터 사각형으로 덮어쓰고, 같은 순간의 `WM_SIZE`는 `SIZE_RESTORED`로 와서 최대화 표식까지 지운다. 무엇을 알릴지는 [`placement_to_report`](../../src/host/window_display_mode.h)가 정한다 — 갈무리해 둔 값이 있으면 그것을, 없으면 관측값을 그대로 답한다. 전체 화면 전환의 `WM_SIZE`는 최대화 전환으로 세지 않고 명령이 직접 보고한다.

시작 복원은 저장한 자리의 모니터에서 전체 화면으로 열린다. 실행 중 전체 화면 배치 요청의 사각형과 최대화 여부는 그대로 돌아갈 배치로 저장한다. 요청한 사각형이 다른 모니터에 있어도 덮을 모니터는 현재 창이 정한다. 전체 화면을 해제하면 요청이 지정한 자리로 돌아가므로 앱이 저장한 명시적 복원 좌표가 보존된다.

앱에는 두 길로 알린다. 배치 메시지의 `fullscreen`은 tree를 다시 짓는 데 쓰고(캡션 줄을 접는다), `frame_state`에서 `draw_context::fullscreen`으로 흐르는 값은 그리기가 본다. `maximized`와 `fullscreen`은 함께 참이 되지 않는다 — 표면이 모드 하나에서 둘을 함께 세운다.

## 맨 위 창

`ui_frame::topmost`는 주 창이 다른 앱의 창 위에 늘 뜨는가다. UI thread는 게시 wake에서 값이 바뀐 frame만 `HWND_TOPMOST`·`HWND_NOTOPMOST`로 옮긴다. 값이 비면 손대지 않고, 같은 값을 매 frame 실어도 창을 다시 옮기지 않아 밖에서 바꾼 층과 다투지 않는다. 시작 설정은 두지 않았다 — 첫 frame이 실으면 되고, 빈 값이 "시작 설정 그대로"라는 계약은 맨 위가 아닌 창으로 성립한다.

소유된 창(소유된 보조 창, 주 창에 앵커한 popup)은 OS가 소유자와 함께 옮긴다. 독립 창은 따라가지 않는다. 도킹 표면은 이 값과 상관없이 맨 위다. 전체 화면과는 겹쳐 쓴다: 전체 화면인 동안 바꾼 값은 나온 뒤에도 그대로다.

## 반드시 유지할 불변식

- 창의 모습은 `window_display_mode` 한 값이고, 스타일·hit test·크기 한계·DWM 프레임이 모두 그 값을 본다.
- 창 스타일은 버튼 집합과 모드를 함께 받는 하나의 계산이다. 스타일을 나중에 덧칠하지 않는다.
- 전체 화면에 들어갈 때와 나올 때가 그 계산 하나다. 나올 때 갈무리한 스타일 비트를 되돌리지 않는다.
- 전체 화면 창은 **지금** 모니터의 rcMonitor를 덮는다. 들어선 순간만이 아니라 배율(`WM_DPICHANGED`)과 화면(`WM_DISPLAYCHANGE`)이 바뀐 뒤에도 그렇다.
- 전체 화면인 창은 어느 자리도 비클라이언트가 아니다.
- 전체 화면 동안 보고되는 배치는 모니터 사각형이 아니라 돌아갈 자리다.
- 전체 화면은 주 창만의 것이다.
- caption button은 `caption_config::buttons`, `caption_layout`, `window_style_for()`가 같은 목록을 본다.

## 검증

데모의 ‘창’ 페이지에서 ‘전체 화면을 앱 상태로 정한다’를 켜면 ‘전체 화면 전환’ 단추가 명령 대신 페이지의 상태를 뒤집고 셸이 그 값을 `ui_frame::fullscreen`에 싣는다. 끄면 다시 명령이 정한다. 셸은 배치 보고의 `fullscreen`을 화면을 짓는 데(캡션 접기, 끝 옮기기를 둘지)만 쓰고 이 값에 되비추지 않는다.

`[live-placement]` 실제 창 테스트는 주·보조 창 보고 횟수, frame 상태의 반복 게시, 세 전체 화면 진입 경로와 명시적 타 모니터 복원을 검사한다. 모니터 사이를 옮기는 경우만 모니터가 하나면 건너뛴다.

화면에 창을 띄우는 test는 `[desktop]` 태그를 달고 기본 test preset에서 빠진다 (README의 [테스트](../../README.md#테스트)). 창을 띄우는 test를 더하면 이 태그를 단다. 화면 밖 좌표에만 창을 두는 test는 달지 않는다.

[`tests/window_mode_tests.cpp`](../../tests/window_mode_tests.cpp)는 모드별 스타일과 hit 결과, 모니터 목표 사각형, 보고할 배치의 왕복을 창 없이 검증한다. 전체 화면에서 나올 때의 스타일도 여기서 못 박는다 — 전체 화면인 동안 버튼 집합이 바뀐 경우와, 그 계산이 `WS_MAXIMIZE`를 만들지 않는다는 것까지다. [`tests/win32_window_tests.cpp`](../../tests/win32_window_tests.cpp)는 실제 창에서 전체 화면의 hit이 전부 `HTCLIENT`인지와 창 수명을 검증하고, [`tests/caption_layout_tests.cpp`](../../tests/caption_layout_tests.cpp)는 caption 자리 계산이 두 판정에서 하나임을 검증한다.

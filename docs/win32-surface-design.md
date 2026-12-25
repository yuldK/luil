# Win32 window surface

`window_surface`는 main window, secondary top-level window, popup을 포함한 모든 drawable window의 공통 Win32 경계다. 하나의 `HWND`에 속해야 하는 resource를 소유하고 application 전체 coordination은 `surface_context`에 위임한다.

내부 interface는 [`src/win32/window_surface.h`](../src/win32/window_surface.h)에 선언되어 있다. Application API가 아니라 platform maintainer를 위한 구현 계약이다.

## Surface 책임

`window_surface`는 다음을 소유하거나 추적한다.

- `HWND`, 안정적인 surface id, 현재 DPI
- 현재 surface에 지정된 immutable tree
- renderer 하나와 window 크기의 presentation resource
- mouse-leave tracking과 pointer message 변환
- keyboard focus를 받을 수 있을 때 TSF session 하나
- UI Automation fragment root 하나
- 활성화된 경우 OLE file-drop target 하나

Main surface id는 빈 string이다. Secondary window와 popup은 application-defined id를 쓴다. 같은 id가 raw input에 붙어 downstream hit testing, focus, drag state, repaint timing, WebView routing이 올바른 tree를 선택하게 한다.

`attach_window`는 `HWND`를 결합하고 window별 service를 등록한다. `detach_window`는 UI Automation과 OLE object를 revoke하고, window 파괴 전에 TSF를 reset하며 renderer와 handle을 해제한다. Detach 뒤 platform object가 operational surface를 보유해서는 안 된다.

## `surface_context`

Surface끼리는 서로 알지 않으며 owner를 downcast하지 않는다. 다음 공유 기능은 `surface_context`를 통해 호출한다.

- `app_host`, immutable `window_config`, interaction policy
- process-wide DirectComposition device
- WebView synchronization, layout, pointer relay
- 현재 appearance와 typeface 선택
- popup dismissal과 anchor 이동
- action과 whole-window file-drop dispatch
- surface 간 repaint scheduling과 focus 알림
- pointer-capture ownership과 runtime error 보고

Application-window 구현이 process 또는 window-set concern을 소유하므로 popup과 secondary surface가 main window procedure state를 복사하지 않고 공통 기능을 쓸 수 있다.

## 공통 message 처리

`handle_surface_message`는 모든 surface에서 의미가 같은 message를 변환한다. Pointer movement와 button, wheel, capture loss, cursor, background erase, paint, focus transition, UI Automation object request, OLE drag state가 공통 경로를 쓴다.

반환값은 optional `LRESULT`다. 값이 있으면 공통 계층이 처리했으며 `nullopt`이면 concrete surface가 main-window, caption, popup, sizing 또는 lifecycle 동작을 계속 처리한다.

Application의 함수가 던진 예외는 부르는 길에 따라 다음 자리에서 거둔다.

- **부르는 자리.** Host가 UI thread에서 부르는 application 함수(delegate 훅, policy, frame·popup이 실은 factory, webview의 `on_event`, caption 단추의 action)는 부르는 자리에서 거둔다. 진단 하나를 남기고 같은 message의 남은 일을 잇는다. 여기서 거두지 않으면 그 message의 남은 일이 사라진다. Close factory가 새면 `WM_CLOSE`의 기본 처리가 window를 없애고, popup dismiss factory가 새면 나머지 popup이 닫히지 않는다.
- **COM 경계.** TSF, OLE drag, WebView2 callback, UI Automation은 window procedure를 지나지 않고 불리므로 각자의 COM 경계에서 거둔다. 예외가 이 경계를 넘으면 process가 끝나거나 OS 쪽의 상태가 어긋난다. OS에서 끌어온 것을 묻는 `accepts`·`accepts_at`과 받는 `on_drop`은 OLE drag의 경계에서 거두며, 던지면 그 끌기를 끝낸다([OS 파일 drag & drop](os-dragdrop-design.md)).
- **마지막 그물.** 모든 surface의 window procedure는 `guard_window_procedure`를 지난다. Element의 가상 함수와 할당에서 난 예외가 여기로 온다. 진단으로 보고하고 기본 처리로 물러선다. 예외가 User32 callback 경계를 넘으면 동작이 정해지지 않으며, 같은 element가 main window에 있든 popup에 있든 결과가 같아야 하기 때문이다. `BeginPaint`와 `EndPaint`의 짝은 예외가 나도 맞는다.
- **시작 훅은 거두지 않는다.** `on_native_window_created`와 `on_started`는 message loop가 돌기 전에 불리므로 예외가 `run_application_window`를 부른 쪽으로 나간다. Window와 thread는 거두고, 훅이 window를 부순 뒤 던졌으면 그 파괴가 남긴 종료 신호도 거둔다.

Custom caption을 가진 main·secondary surface는 `caption_surface::handle_caption_message`에서 `WM_NCACTIVATE`를 함께 처리한다. 최소화되지 않은 창은 `DefWindowProcW(hwnd, WM_NCACTIVATE, wParam, -1)`에 맡겨 활성 상태 전환을 유지하면서 기본 비클라이언트 재그리기만 억제한다. 반환값도 그대로 전달한다. 비활성 요청에 무조건 0을 반환하면 전환을 거부하므로 사용하지 않는다. 최소화된 창은 원래 `lParam`으로 기본 처리한다 ([Microsoft 문서](https://learn.microsoft.com/en-us/windows/win32/winmsg/wm-ncactivate)).

`WM_NCPAINT`, `WM_NCMOUSELEAVE`, `WM_SETTEXT`, `WM_SETICON`은 이 억제 대상에 넣지 않는다. DWM 프레임과 제목·아이콘 갱신, hover 정리와 시스템 메뉴의 기존 경로를 유지한다.

Pointer coordinate는 physical client pixel이다. Wheel의 screen coordinate는 수신 surface의 client coordinate로 바꾼다. Double-click message는 일반 두 번째 press가 되며 click count 해석은 interaction controller가 맡는다. Modifier 없는 printable character는 `WM_CHAR`로, named key와 modifier가 있는 character key는 공통 key vocabulary로 전달한다.

Pointer capture는 `surface_context`가 관리하는 process-global state다. `SetCapture`가 실제로 성공했을 때만 cancellation을 준비한다. 자체 `ReleaseCapture` 전에 해제 상태로 바꾸는데, Win32가 `WM_CAPTURECHANGED`를 동기적으로 보내기 때문이다. 다른 window가 capture를 가져가면 capture를 쥐게 하는 왼쪽·오른쪽·가운데 button의 취소된 release를 tree 밖 좌표로 모두 합성해 click 없이 press와 drag state를 정리한다. Controller는 release를 같은 button의 press와만 짝짓고, 누르지 않은 button의 것은 버린다.

## Rendering

각 surface는 자체 `skia_renderer`를 생성하고 resize한다. Draw 전에 frame palette, high-contrast state, font setting, surface별 interaction, caption state, text-input state를 `frame_state`로 합친다.

Direct3D backend는 shared DirectComposition device를 받지만 window별 swap-chain과 visual resource를 만든다. CPU rendering은 window별 bitmap presentation path다. Main window를 그리지 못하면 application에 알린 뒤 window를 닫고, auxiliary surface의 실패는 알리기만 한다. 둘 다 `surface_context::surface_render_failed`를 지나 `app_delegate::on_runtime_failure`로 간다.

WebView hole은 arranged tree만 clipped rectangle을 알기 때문에 draw 직전에 결정한다. CPU surface에는 composition underlay가 없으므로 WebView를 숨기고 transparent hole을 만들지 않는다.

Draw 뒤 owner는 모든 surface의 가장 이른 `next_update`를 schedule한다. 각 tree에는 해당 surface로 filter한 interaction state를 제공한다. 다른 surface의 focus나 hover를 재사용하면 caret과 animation update를 잘못 억제할 수 있다.

## 화면 남기기

`capture_request { path, surface }`는 그 surface의 지금 화면을 무손실 WebP로 남긴다. Clipboard 요청과 같은 갈래다 — UI thread만 할 수 있고 인자를 나르며 application state가 아니다. Element action이 그대로 낼 수 있어 앱은 경로만 말한다.

화면을 긁거나 swap chain을 되읽지 않는다. `window_surface::build_frame`이 세운 같은 `frame_state`를 raster surface에 `draw_frame`으로 한 번 더 태운다. `render`와 `capture`가 그 한 자리를 함께 보므로 화면과 캡처가 갈리지 않는다.

- Backend를 묻지 않는다. Window가 가려져 있거나 최소화되어 있거나 다른 desktop에 있어도 같은 그림이다.
- `draw_frame`의 첫 typeface 인자는 **codicon**이다. 여기에 code(고정폭) typeface를 넘기면 caption button처럼 glyph로 그리는 것만 조용히 사라진다.
- 접근성 발행본의 기준선은 옮기지 않는다. `announce_accessibility_changes`는 직전 발행본과 대조하며 그 자리에서 기준선을 새로 잡으므로, 캡처가 그것을 부르면 다음 draw가 그 사이의 변화를 놓친다.
- WebView는 composition이 우리 **아래**에 얹는 layer라 담기지 않는다. Hole도 내지 않는다 — 내면 그 자리가 검게 남는다.

- 저장하지 못하면 `app_delegate::on_runtime_failure`가 `capture_failed`로 요청한 경로와 surface를 알린다. 성공은 알리지 않는다.

PNG가 아닌 이유는 창 계층이 창이 있는 모든 앱에 링크되기 때문이다. 여기서 PNG 인코더를 부르면 캡처를 쓰지 않는 앱도 그 인코더를 싣는다. WebP 인코더는 `SkWebpEncoder::EncodeAnimated`로 여러 장도 낸다. PNG가 필요하면 캡처 파일을 읽어 `encode_png`로 다시 짓는다 ([이미지 인코딩](image-encode-design.md)).

## 녹화

`record_request { command, path, surface }`는 같은 길의 여러 장짜리다. `start` 뒤로 surface가 그리는 frame마다 한 장씩 raster bitmap으로 모으고, `stop`에서 `SkWebpEncoder::EncodeAnimated`로 한 번에 낸다. 지속 시간은 실제로 그린 frame 간격(ms)이다 — 고정 fps로 가정하지 않는다.

**상한을 두지 않는다.** Encoder가 frame 전부를 한 번에 받으므로 멈출 때까지 메모리에 쌓이고 한 장이 너비×높이×4바이트다. 언제 멈출지는 부르는 쪽이 안다. Library가 임의의 문턱(최대 길이, fps, 메모리)을 정하면 필요한 녹화가 조용히 잘린다.

- 그린 뒤에 모은다. 실패한 frame은 화면에 닿지 않았으므로 녹화에도 없다.
- 첫 frame이 canvas 크기다. Encoder가 모든 frame이 같기를 요구하므로 창 크기가 바뀐 동안의 frame은 담기지 않는다. 흘린 frame이 있으면 파일은 저장하고 `stop`이 `capture_failed`로 알린다 — 조용히 흘리지 않는다. `stop`에는 경로가 없으므로 통지에는 `start`의 경로를 싣는다.
- Frame 하나를 그리는 비용이 그리기 한 번 더다. 녹화 중에는 surface가 매 frame 두 번 그린다.

## Text input

`surface_tsf_host`는 surface의 TSF document를 shared interaction 및 application pipeline에 연결한다. Focusable surface는 session 하나를 가진다. 해당 surface가 active이거나 여기에 anchor된 no-activate popup이 logical text focus를 가질 때만 text target을 보고한다.

Committed document와 text rectangle은 현재 published tree에서 온다. Composition과 edit request는 일반 input 또는 application action이 된다. TSF setup이 실패해도 기본 character path와 system composition UI를 통해 surface를 사용할 수 있다.

WebView가 Win32 focus를 소유하면 surface는 TSF를 WebView2에 양보한다. Logical focus는 계속 `webview_element`를 가리켜 focus visual과 keyboard traversal을 일관되게 유지한다.

## 접근성

Attached surface마다 UI Automation fragment root 하나를 공개할 수 있다. Provider는 surface의 현재 tree에서 element id를 찾아 frame 교체 뒤에도 element pointer 없이 살아남는다. Focus, bounding rectangle, navigation, action, text range, change event는 같은 surface-local tree와 physical-to-screen 변환을 쓴다.

접근성 action은 `access_dispatch_message`로 queue한 뒤 window의 정상 순서에서 dispatch한다. COM은 modal message loop나 drawing 중 재진입할 수 있으므로 deferral이 callback 중 window 파괴를 막는다.

## File drop

Main과 secondary caption surface는 `window_config::accept_file_drop`에 따라 file-drop을 등록하지만 popup은 등록하지 않는다. Drag hover는 input pump에 post하고 완료된 OLE drop은 현재 surface tree를 동기적으로 조회해 선택한 element action을 dispatch한다. 자세한 계약은 [OS 파일 drag & drop](os-dragdrop-design.md)에 있다.

## 창 모드

`caption_surface`는 custom caption과 함께 **창이 서 있는 모습**(`window_display_mode`)도 소유한다. 이미 창 style, 확장 style, `WM_GETMINMAXINFO`, DWM 프레임을 그 자리가 맡고 있어 전체 화면 진입·이탈이 손대야 하는 것이 전부 여기 모여 있기 때문이다.

판단은 창을 모르는 두 헤더에 있고 surface는 그 답을 Win32에 옮긴다. 모드 자신과 모니터 목표 사각형, 앱에 보고할 배치는 플랫폼을 모르는 [`window_display_mode.h`](../src/host/window_display_mode.h)에, Style(버튼 집합 + 모드)과 비클라이언트 hit는 Win32의 [`window_mode.h`](../src/win32/window_mode.h)에 있다. 전부 순수 함수다. `caption_layout`, `popup_reconcile`, `surface_invalidate`와 같은 규칙이며 창 없이 test가 선다.

전체 화면은 main surface만 사용한다. Secondary surface와 popup은 언제나 통상 모드다.

## Concrete surface 역할

Main application window는 `window_surface`에 `app_host`, popup과 secondary surface collection, shared DirectComposition device, WebView, system appearance, timer, process shutdown ownership을 더한다.

`secondary_surface`는 custom-caption command, live metrics 보고, application-controlled close request를 추가한다. `popup_surface`는 no-activate 동작, anchor 배치, popup dismissal rule을 추가한다. Input, rendering, TSF, 접근성, drag/drop은 `window_surface`의 공통 구현을 사용한다.

## 주 창 런타임의 구성

주 창 런타임은 `application_window` class 하나다. 선언은 비공개 헤더 [`application_window.h`](../src/win32/application_window.h)에 있고, 구현은 맡은 일마다 파일을 나눈다.

| 파일 | 맡은 일 |
| --- | --- |
| [`win32_window.cpp`](../src/win32/win32_window.cpp) | 창 만들기, 메시지 배분, 액션과 창 명령 배분, 메시지 루프, 종료, 앱 진입점 |
| [`application_window_failures.cpp`](../src/win32/application_window_failures.cpp) | 실행 중 실패를 쌓고 알리기 |
| [`application_window_placement.cpp`](../src/win32/application_window_placement.cpp) | 배치, 전체 화면, 레이어드 창이 미룬 배치, metrics |
| [`application_window_repaint.cpp`](../src/win32/application_window_repaint.cpp) | 다시 그릴 표면 고르기, 예고 timer, 커서와 끌기 그림 |
| [`application_window_appearance.cpp`](../src/win32/application_window_appearance.cpp) | 테마, 글꼴, 텍스트 크기, 배경 효과, 플랫폼 성질 |
| [`application_window_popups.cpp`](../src/win32/application_window_popups.cpp) | popup 목록 대조와 닫힘 |
| [`application_window_secondary.cpp`](../src/win32/application_window_secondary.cpp) | 보조 창 목록 대조 |
| [`application_window_docks.cpp`](../src/win32/application_window_docks.cpp) | 도킹 표면 목록 대조, 모니터 목록 |
| [`application_window_webviews.cpp`](../src/win32/application_window_webviews.cpp) | 웹뷰를 표면에 잇기 |
| [`application_window_shell.cpp`](../src/win32/application_window_shell.cpp) | 작업 표시줄, 점프 목록, 알림 영역, 전역 단축키 |
| [`application_window_requests.cpp`](../src/win32/application_window_requests.cpp) | 클립보드, 화면 남기기, 파일 대화상자 |
| [`application_window_activation.cpp`](../src/win32/application_window_activation.cpp) | 초점 요청, 둘째 인스턴스, OS 알림 |

창의 상태 없이 답할 수 있는 일은 class 밖에 둔다. OS 외양 읽기(`system_appearance_win32`), 첫 창의 자리(`initial_placement`), 창 클래스 등록(`surface_window_class`), 예고를 모아 timer의 지연을 정하는 일(`update_schedule`)이 그렇다.

주 창의 표면(`main_surface`)도 자기 파일에 둔다. Caption chrome 위에 host가 없을 때의 대체 화면, tree가 등록한 caption 단추의 액션, 예고 걸기를 더하고, 레이어드 표시에서는 미룬 배치를 `layered_placement_host`에 물어 frame과 함께 낸다.

나머지를 class 하나에 두는 까닭은 창 메시지 하나가 여러 묶음의 상태를 정해진 차례로 바꾸기 때문이다. 데이터 멤버의 선언 차례는 파괴 차례의 계약이라 파일 구분에 맞춰 옮기지 않는다.

## 검증

[`tests/surface_input_tests.cpp`](../tests/surface_input_tests.cpp)는 message 변환과 surface tag를 검증하고 [`tests/surface_invalidate_tests.cpp`](../tests/surface_invalidate_tests.cpp)는 repaint 판단을 검증하며 [`tests/window_mode_tests.cpp`](../tests/window_mode_tests.cpp)는 창 모드의 style·hit를, [`tests/window_display_mode_tests.cpp`](../tests/window_display_mode_tests.cpp)는 모드 합치기·목표 사각형·보고 배치를 검증한다. Secondary, popup, accessibility, renderer, text-input, WebView, OLE test는 공통 surface 경계에 붙은 service를 반복 검증한다.

[`tests/secondary_surface_tests.cpp`](../tests/secondary_surface_tests.cpp)는 공통 캡션과 보조 창의 실제 message 경로에서 활성·비활성 전환 허용, 전체 버튼·닫기 전용 구성, 96·144·192 DPI, 최소화 분기와 OS 제목·아이콘·스타일·시스템 메뉴 보존을 검증한다.

덧그리기 검증은 `PrintWindow`가 캡션을 다시 그려 문제를 가릴 수 있으므로, 활성 전환 직후의 실제 창 표면을 화면에서 읽어 판정한다.

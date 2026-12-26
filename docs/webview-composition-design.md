# WebView2 composition hosting

Luil은 WebView2 composition controller를 Skia가 그리는 tree의 한 slot에 배치한다. Application은 `ui_frame::webviews`로 controller의 수명과 policy를 publish하고, 같은 id의 `webview_element`를 anchor surface tree에 배치한다.

공개 계약은 [`include/luil/app/webview.h`](../include/luil/app/webview.h)와 [`include/luil/ui/webview_element.h`](../include/luil/ui/webview_element.h)에 있다. Hosting은 [`src/win32/webview_host.h`](../src/win32/webview_host.h)와 [`src/win32/webview_host.cpp`](../src/win32/webview_host.cpp), layout 판단은 [`src/host/webview_layout.h`](../src/host/webview_layout.h)에 구현되어 있다.

WebView 기능을 사용하려면 WebView2 SDK로 build해야 하며 runtime에는 Evergreen WebView2 Runtime build 2210 이상이 필요하다. Runtime이나 필요한 interface가 없으면 slot은 placeholder를 유지하고 application에 `creation_failed` event를 보낸다.

## Frame 계약과 reconciliation

`ui_webview`는 안정적인 id, anchor surface id, user-data folder, navigation 및 message revision, message를 받을 출처, policy, event callback을 가진다. Main surface는 빈 anchor id를 쓰며 secondary window는 해당 `ui_window::id`를 쓴다.

Platform은 frame마다 다음 규칙으로 live controller를 맞춘다.

- 새 id는 environment와 composition controller 생성을 시작한다.
- 기존 id는 최신 policy와 callback을 적용하고 새 revision의 command를 실행한다.
- 사라진 id는 controller를 닫고 visual을 제거한다.
- 같은 id의 anchor 또는 user-data folder가 바뀌면 controller를 다시 만든다.

Environment는 정규화된 user-data folder별로 공유한다. 서로 다른 folder는 별도 profile과 environment를 사용한다. 빈 folder는 허용하지 않는다. Profile data를 둘 위치와 수명은 application이 명시적으로 정해야 한다.

`webview_element`가 tree에 없거나 id와 anchor가 맞지 않으면 controller는 숨겨진다. Element는 독립적인 native child window가 아니며, immutable tree가 controller를 직접 소유하지 않는다.

## DirectComposition tree

각 Direct3D surface의 composition target은 다음 순서를 가진다.

```text
root
├── underlay
│   └── 아래층 WebView visuals
├── Skia swap-chain visual
└── overlay
    └── 위층 WebView visuals
```

`ui_webview::layer`로 웹뷰마다 `webview_layer::underlay`와 `webview_layer::overlay`를 고른다. 아래층을 기본값으로 두어 기존 앱의 가림·모서리 합성을 보존한다. 위층은 처음 표시할 때 창 뒤가 잠깐 비쳐서는 안 되는 사각 슬롯에 적합하다. 같은 id의 층을 바꾸면 컨트롤러와 페이지를 유지하며 부모 visual을 바꾼다. Composition swap chain은 `DXGI_ALPHA_MODE_PREMULTIPLIED`를 사용하므로 alpha가 0인 Skia pixel에서 아래 WebView가 보이고 opaque pixel은 WebView를 덮는다.

Direct3D renderer는 flip-model swap chain을 `HWND`에 직접 붙이지 않고 `CreateSwapChainForComposition`을 사용한다. 따라서 presentation이 DirectComposition target 안에 머물고 CPU renderer로 돌아가기 전에 target을 안전하게 detach할 수 있다.

DirectComposition device는 application 전체에서 공유한다. 각 `HWND`는 자체 target, root, 두 컨테이너, Skia visual, swap chain을 가진다. 각 WebView는 anchor surface에서 고른 컨테이너의 자식이다. 별도 HWND인 popup과 소유 창은 이 tree 전체 위에 설 수 있다.

Direct3D가 실패해 CPU로 fallback하면 GDI presentation 전에 기존 composition target을 detach한다. CPU·레이어드 표면에는 합성 층이 없으므로 WebView를 숨기고 slot에는 placeholder를 그린다.

## Slot, clipping, transparency

Element는 arranged physical bounds와 arrange에 사용한 scale을 보관한다. Host는 `ui_tree::visible_bounds`를 사용해 ancestor clipping과 scroll viewport가 반영된 rectangle을 얻는다.

`plan_webview_layout`은 visible rectangle을 정수 physical pixel로 반올림하고 surface client rectangle과 교차시킨다. 비었거나 완전히 clip되면 controller를 숨긴다. DirectComposition visual offset이 위치를 정하고 visual-local clip이 page pixel을 slot 밖으로 나가지 못하게 한다. Controller bounds는 `(0, 0)`에서 시작하는 width와 height만 제공한다.

자리표는 두 방식 모두 매번 바탕과 placeholder를 그린다. **위층**에서는 그 픽셀을 그대로 두고 WebView2가 실제로 제출한 페이지 픽셀을 위에 합성한다. 빈 visual은 투명하지만 컨트롤러의 초기 빈 문서가 먼저 단색 면을 제출할 수 있어, 위층을 즉시 보이면 placeholder 다음에 단색 슬롯이 보인다. 위층은 첫 항해가 끝날 때까지 기본 바탕을 투명하게 두고 컨트롤러를 숨긴다. 숨긴 동안에도 자리의 크기와 배율은 먼저 준다. 첫 문서는 보이기 전에 열리므로, 주지 않으면 0×0 뷰포트에서 load되어 그때 크기를 재는 페이지가 0으로 초기화한다. 첫 `NavigationCompleted`에서 페이지용 불투명 바탕을 복구하고 표시를 허용한다. 이 사건 뒤에 합성 픽셀이 늦어져도 아래에는 자리표가 그대로 있다. 이후 항해는 그때마다 숨기지 않는다. 다시 보일 때 브라우저가 보존한 직전 페이지 픽셀이 새 항해보다 먼저 보일 수 있다.

**아래층**은 controller가 보이고 첫 `NavigationCompleted`를 받은 뒤 Skia 슬롯을 알파 0으로 비운다. 이 사건은 첫 합성 그림보다 먼저 올 수 있어 그 사이 슬롯에 창 뒤가 비치는 결함이 남는다. GDI 면을 바탕색으로 칠하는 완화책은 backdrop을 쓰는 창에서 효과까지 가린다. 컨트롤러의 기본 바탕색도 브라우저가 첫 그림을 낸 뒤에 보인다.

가림 판정은 슬롯 중앙과 안쪽 네 모서리의 hit test다. 한 점이라도 다른 요소에 닿으면 아래층은 구멍을 막고, 위층은 `put_IsVisible(FALSE)`로 웹뷰 전체를 숨긴다. 부모 visual은 붙인 채 유지해 페이지 수명과 스크롤을 보존한다. 표본이 다시 모두 자리표에 닿으면 같은 컨트롤러를 보인다. 두 층 모두 가림·숨김 전에 포인터 capture를 취소한다.

표본 사이의 가는 요소와 hit test에 잡히지 않는 초점 테두리·그림자는 이 판정에서 빠질 수 있다. 위층에서는 이런 Skia 픽셀이 페이지 뒤로 간다. visual의 clip은 사각형이므로 Skia가 그린 둥근 모서리도 위층 페이지를 자를 수 없다. 둥근 마스크나 부분 겹침을 Skia 픽셀로 표현하는 슬롯은 아래층을 선택한다.

한 frame에 아래층의 실제 구멍이 하나라도 있으면 LCD subpixel 글꼴을 끄고 grayscale antialiasing을 쓴다. 위층만 있는 frame은 구멍 목록이 비므로 원래의 RGB pixel geometry를 유지한다.

### 떠 있는 판에 붙인 웹뷰

자리표는 tree의 어느 자리에나 설 수 있다. 다른 내용 위에 겹쳐 놓은 판(`layer_element`에 나중에 담은 `panel_element`) 안에 자리표를 두면 웹뷰가 그 판과 함께 내용 위에 떠 있다. 판은 창이 아니라 같은 tree의 element라 창 client 밖으로 나가지 못하고, 웹뷰는 자리표가 배치된 자리를 frame마다 따라간다. 두 층 모두에서 선다.

- 자리표는 판의 테두리 안쪽에 둔다. 자리표가 테두리까지 덮으면 아래층의 구멍이 그 자리의 테두리 픽셀을 지우고, 위층은 페이지가 덮는다.
- 판의 바탕·제목·테두리·그림자는 자리표 밖이라 그대로 보인다. 자리표 **안**에 겹쳐 그린 요소는 어느 층에서도 페이지 위에 보이지 않는다.
- 판 위에 다른 요소가 와서 가림 표본에 닿으면 위의 가림 규칙대로 구멍이 닫히거나 웹뷰가 숨는다.

데모의 ‘웹뷰’ 페이지에서 ‘웹뷰를 본문 위에 떠 있는 판에 붙인다’를 켜면 자리표가 본문에서 판으로 옮겨 가고, 어느 탭에서든 판이 본문 위에 떠 있다. ‘판을 왼쪽에 둔다’·‘판을 위에 둔다’로 네 모서리를 오간다.

## DPI 계약

Tree bounds와 pointer coordinate는 physical pixel이다. Composition controller는 `COREWEBVIEW2_BOUNDS_MODE_USE_RAW_PIXELS`를 사용하므로 bounds와 `SendMouseInput`의 단위가 같다.

Luil은 WebView2의 monitor scale 자동 감지를 끄고 `RasterizationScale`을 직접 설정한다. CSS pixel은 physical pixel을 arranged scale로 나눈 값이다. Scale은 rectangle을 제공한 같은 `webview_element`에서 가져오며 별도 surface DPI sampling을 하지 않는다.

DPI transition 중 이미 published된 tree는 이전 scale을 가질 수 있다. Luil은 tree scale이 target surface와 맞지 않으면 그 rectangle을 적용하지 않는다. Application이 새 DPI로 arrange한 tree를 publish할 때까지 이전 rectangle을 유지한 뒤 scale과 size를 함께 적용한다. Size와 scale이 어긋난 두 번의 page reflow를 방지한다.

## Pointer 입력

Composition controller 위에는 일반 child window가 없으므로 mouse message는 Luil surface로 온다. `window_surface`는 element tree에 event를 post하기 전에 지원하는 message를 `webview_host`에 먼저 제공한다.

Host는 move, left/right/middle press와 release, double-click, vertical 및 horizontal wheel을 `ICoreWebView2CompositionController::SendMouseInput`으로 보낸다. Surface-client coordinate를 WebView-local physical coordinate로 바꾸고 button, modifier flag와 wheel delta를 보존한다.

Visible WebView는 half-open rectangle 안의 pointer input을 소비해 뒤의 list나 button이 같은 event를 받지 않게 한다. Hidden 또는 occluded WebView는 소비하지 않는다. Press가 WebView 안에서 시작되면 기록된 button capture가 rectangle 밖의 movement와 release도 같은 WebView로 보낸다. Capture loss는 page 밖 release를 합성해 WebView state를 정리한다.

누른 button이 없으면 pointer leave를 전달한다. Win32 pointer capture는 계속 Luil surface가 소유하므로 native tree interaction과 composition content에 capture mechanism 하나를 쓴다.

커서도 같은 이유로 Luil이 건다. Composition controller는 원하는 모양을 `get_Cursor`와 `CursorChanged`로 알릴 뿐 걸지 않는다. Surface는 커서를 걸 때 그 자리의 포인터를 갖는 웹뷰가 있으면 페이지의 모양을 쓰고, 없으면 tree의 모양을 쓴다. 자리 판정은 pointer를 보내는 것과 한 함수라 누가 입력을 받는지와 어긋나지 않는다. Tree에서 시작한 끌기가 웹뷰 위를 지날 때는 tree의 모양이 남는다. 페이지의 모양은 pointer를 보낸 뒤에 바뀌므로 `CursorChanged`가 오면 surface가 다시 건다. `CursorChanged`가 한 번도 오지 않은 웹뷰에서는 tree의 모양을 둔다 — 그때의 `get_Cursor`가 비어 있으면 커서가 사라진다.

## OS 끌어 놓기

합성 호스팅에는 OS 끌기를 받을 child window가 없다. 페이지의 끌어 놓기 사건과 놓기의 기본 동작은 host가 넘겨야 선다. 표면의 drop target([OS 파일 drag & drop](os-dragdrop-design.md))은 끌기가 웹뷰의 자리 위에 있으면 `DragEnter`·`DragOver`·`DragLeave`·`Drop`을 `ICoreWebView2CompositionController3`의 같은 이름으로 넘긴다. 자리 판정은 pointer와 같은 규칙(보이고 가려지지 않은 반열림 사각형)이되 누름을 쥔 웹뷰의 capture는 보지 않는다. 좌표는 웹뷰 왼쪽 위 기준의 물리 픽셀이다.

웹뷰 자리의 끌기는 글과 주소까지 페이지의 것이다. Luil의 drop 대상 element와 `on_file_dropped`에는 가지 않는다. OLE의 진입·떠남은 창마다 한 번뿐이므로 창 안에서 tree와 웹뷰 사이, 웹뷰와 웹뷰 사이를 오가면 drop target이 앞 임자의 떠남과 새 임자의 진입을 낸다. `DragOver`에는 데이터 객체가 오지 않아 drop target이 진입 때의 객체를 끌기가 끝날 때까지 쥔다.

효과는 source가 허락한 집합 안에서 페이지가 고른다. 디스크의 파일 목록(`CF_HDROP`)이 실린 끌기에는 `DROPEFFECT_MOVE`를 내주지 않는다. 페이지는 내용만 읽으므로 MOVE를 답하면 source가 옮겨지지 않은 원본을 지운다. 그 밖의 끌기에는 MOVE를 남긴다. 글을 옮기는 끌기처럼 MOVE만 허락하는 source가 있다.

놓기를 다루지 않는 페이지에 파일이나 주소를 놓으면 runtime이 그것을 새 창으로 열려 한다. 기본값(`open_new_windows_here`가 거짓)에서는 막고 `navigation_blocked`로 알린다. 켠 application에서는 다른 새 창 요청과 같은 규칙을 지나 그 웹뷰가 주소를 연다.

끌기가 넘어가지 않는 경우는 다음과 같다.

- `window_config::accept_file_drop`을 끈 application의 표면은 drop target을 등록하지 않는다. 페이지는 아무 끌기도 받지 않는다.
- runtime이 `ICoreWebView2CompositionController3`를 내주지 않으면 그 자리를 웹뷰가 없는 것처럼 다룬다. 파일은 Luil의 drop 대상 element나 `on_file_dropped`가 받고 페이지는 아무것도 받지 않는다.

## Keyboard focus와 text input

`webview_element`는 tab stop이며 hit-opaque지만 Luil focus trap은 아니다. Logical focus가 처음 slot에 오면 host가 `MoveFocus`를 호출해 page focus sequence에 진입한다. "처음"은 표면마다 직전 frame의 logical focus와 견줘 가린다. toast·popup·보조 창을 그린 frame이 주 창의 기록을 비우지 않으므로, page 안에서 옮긴 focus가 다른 표면이 그려진 뒤 첫 자리로 되돌아가지 않는다.

Page 안에서는 WebView2가 keyboard, character, accessibility, IME를 소유한다. Luil은 일반 key를 재전송하지 않는다. `GotFocus`와 `LostFocus`는 pointer로 진입한 경우까지 browser controller와 slot의 logical focus를 동기화한다.

Page의 Tab traversal이 끝에 닿아 `MoveFocusRequested`가 오면 같은 방향으로 다시 이동해 WebView 안에서 focus를 순환한다. `Ctrl+Tab`과 `Ctrl+Shift+Tab`은 다음 또는 이전 Luil focus target으로 나가는 명시적 경로다. Escape는 surface의 일반 dismiss 경로로 전달한다. 세 경로 모두 Win32 focus를 주 창이 아니라 그 WebView의 anchor surface 창으로 되찾는다. 보조 창이나 도킹 표면에서 나온 키가 그 표면에서 이어지게 하려는 것이다. Alt+F4는 처리하지 않아 top-level window가 닫을 수 있게 한다.

WebView child가 Win32 focus를 가지는 동안 anchor surface는 input controller에 focus loss를 보고하지 않고 TSF text document를 일시적으로 양보한다. Luil과 WebView2가 같은 STA에서 IME를 두고 경쟁하지 않게 한다. Focus가 surface로 돌아오면 별도 logical focus transition을 만들지 않고 TSF session을 다시 활성화한다.

## Command와 event

Frame은 반복 publish되므로 navigation과 host-to-page message는 revision counter를 쓴다. Revision이 바뀔 때만 명령을 실행한다.

- 0이 아닌 `navigate_revision`은 `navigate_url`을 연다.
- 0이 아닌 `post_revision`은 주 문서의 출처가 `post_origin`일 때 `post_message`를 `PostWebMessageAsJson`에 전달한다.

비동기 controller 생성 전에 온 command는 준비될 때까지 보관한다. 같은 revision은 반복 실행하지 않는다. `post_message`를 JSON으로 적는 것은 application 책임이고, JSON이 아니면 보내지 않고 알린다.

### 받는 출처

페이지는 링크와 재지정으로 다른 곳에 옮겨 갈 수 있고, scheme 목록은 페이지를 application의 출처에 묶지 않는다. 게시와 전달 사이의 이동은 application이 볼 수 없다. 그래서 브라우저의 `postMessage`처럼 보내는 쪽이 받을 출처를 적고 host가 보내기 직전에 견준다. `post_origin`은 필수다. 비어 있으면 보내지 않으며 `*`는 없다. 선택으로 두면 적지 않은 호출부에 같은 위험이 남는다.

비교 규칙은 [`src/host/webview_origin.h`](../src/host/webview_origin.h) 한 곳이다.

- `http`와 `https`의 scheme·host·port가 모두 같아야 한다. scheme과 host의 대소문자, 기본 port(80, 443)를 적었는지는 가리지 않는다. 끝의 점이 다르면 다른 host다.
- `file://`은 모든 로컬 파일 문서와 맞는다. 로컬 파일은 서로를 가릴 출처가 없으므로 이 값을 쓰는 application은 웹뷰가 열 수 있는 로컬 문서 전부를 믿는 것이다. 공유 폴더에서 연 `file://server/…` 문서도 든다. 믿지 않는 로컬 파일을 열 수 있는 웹뷰에는 쓰지 않는다. scheme의 대소문자와 끝의 `/` 하나는 가리지 않는다. host나 경로를 붙인 값(`file:///C:/app`, `file://server`)은 폴더 단위로 가릴 수 있는 것처럼 보이므로 잘못된 값이다. `file:` 문서는 `allowed_schemes`에 `file`을 넣은 웹뷰만 연다.
- `about:`, `data:`, `blob:`, 사용자 정의 scheme 문서와 `null`은 견줄 출처가 없어 어느 값과도 같지 않다.
- `post_origin`에는 경로·userinfo를 적지 않는다(끝의 `/` 하나는 받는다). ASCII만 받으므로 국제화 도메인은 punycode로, IPv6 주소는 브라우저가 적는 줄인 꼴로 적는다.
- Windows host는 `get_Source`의 주소를 자르지 않고 견준다. event에 싣는 8 KiB 주소를 쓰면 긴 userinfo가 다른 host를 믿는 출처로 읽히게 만들 수 있다. 주소로 견주므로 서버가 CSP `sandbox`로 출처를 지운 문서는 그 주소의 출처로 읽힌다.

주 문서가 새 문서로 옮겨 가는 동안에는 출처가 같아 보여도 보내지 않는다. 지금 주소는 앞 문서의 것인데 글이 닿을 때 어느 문서가 서 있을지 정할 수 없다. Windows host는 `NavigationStarting`부터 `ContentLoading` 또는 `NavigationCompleted`까지를 옮겨 가는 중으로 본다. 끝을 `ContentLoading`으로 두는 까닭은 새 문서의 script가 load 도중에 보낸 message에 application이 바로 답할 수 있게 하려는 것이다. 조각만 바뀌는 이동과 `history.pushState`는 문서를 바꾸지 않아 이 사건들을 내지 않는다.

`navigate_revision`과 `post_revision`을 한 frame에 함께 올려도 글은 버려진다. `Navigate`를 부른 직후에는 `NavigationStarting`이 아직 오지 않아 그 호출 안에서만 따로 센다. 이 표식을 host에 남기지 않는 까닭은 조각만 바뀌는 `Navigate`처럼 거두어 줄 사건이 오지 않는 호출이 있기 때문이다. application은 `navigation_completed`를 받거나 페이지의 message를 받은 뒤에 `post_revision`을 올린다. 견주기와 전달은 한 동작이 아니므로, 페이지가 막 시작해 host에 아직 알려지지 않은 이동은 이 판정이 보지 못한다.

Windows host에서는 항해가 실패하면 주 문서의 주소가 가려던 주소로 남을 수 있다. 그때 그 출처를 적은 글은 브라우저의 오류 페이지로 가고 `post_message_dropped`가 오지 않을 수 있다. 다른 출처로 새지는 않는다. application은 `navigation_failed`를 받으면 `post_revision`을 올리지 않는다.

보내지 않은 글은 `post_message_dropped`로 알린다. `url`이 그때의 주 문서이고 `error`가 까닭(`no target origin`, `invalid target origin`, `navigation in progress`, `origin mismatch`, `invalid JSON`)이다. 출처의 까닭이 `invalid JSON`보다 먼저다. 버려도 그 revision은 쓴 것이다. 남겨 두면 다시 게시되는 frame마다 같은 알림이 난다.

알리는 것은 host가 보내지 않기로 한 때다. 보낸 뒤에 받을 것이 없던 때는 알리지 않는다. Windows에서는 문서에 듣는 쪽이 없는 때이고, macOS와 iOS에서는 문서에 다리가 서지 않았거나(HTML이 아닌 문서) script 평가가 실패한 때도 든다. 다리 함수가 값을 돌려주지 않아, 글이 전해진 때와 이런 때의 답을 가릴 수 없기 때문이다. 브라우저(웹 콘텐츠) 프로세스가 사라져 보내지 못한 글은 그 실패의 알림으로만 안다.

Page-to-host message는 `window.chrome.webview.postMessage`에서 JSON으로 온다. `web_message_received`는 serialize된 JSON과 source document URL을 포함한다. Trusted state를 바꾸기 전에 application이 message shape와 origin을 모두 검사해야 한다.

`on_event`는 `webview_event`를 `app_message`로 바꿔 logic thread에 post한다. Event는 platform decision 뒤의 알림이다. Navigation, permission, new-window 판단은 WebView2 callback 안에서 동기적으로 해야 하므로 application policy를 미리 publish한다.

Event는 navigation 시작·완료·실패·차단, 거부된 permission, 차단된 download, 수신 message, 보내지 않은 message, dropped event, renderer 또는 browser process failure, 생성 실패를 포함한다.

## 생성 실패

WebView를 세우지 못하면 `creation_failed`를 WebView마다 한 번 보낸다. Application이 runtime 설치 여부와 version을 따로 조회하지 않고도 사용자에게 설치나 갱신을 안내할 수 있게 하려는 것이다. `failure`가 갈래를, `hresult`가 원인 HRESULT를, `error`가 사람이 읽는 설명을 담는다.

| `failure` | 판정 | `hresult` |
|---|---|---|
| `runtime_missing` | Environment 생성이 `HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)`를 돌려준다. Static loader가 runtime을 찾지 못한 경우다. | 그 값 |
| `runtime_too_old` | Browser version의 세 번째 수가 2210보다 작거나 composition controller interface가 없다. `error`에 찾은 version과 필요한 build가 있다. | 0 |
| `environment_failed` | 그 밖의 environment 생성 실패다. User data folder에 쓸 수 없거나, 같은 folder를 다른 option의 environment가 쓰고 있는 경우가 흔하다. | 그 값, 없으면 0 |
| `controller_failed` | Environment는 섰지만 composition controller나 core view를 얻지 못했다. | 그 값, 없으면 0 |
| `not_built` | `LUIL_ENABLE_WEBVIEW=OFF` build의 stub host다. | 0 |

`tests/webview_failure_tests.cpp`는 두 id를 같은 실패 프로필로 여러 번 게시해 실제 host와 stub에서 id마다 한 번씩 `creation_failed`를 받는지 확인한다. 두 id를 뺀 뒤 다시 실으면 각 수명의 첫 실패를 다시 받는다. 실패한 웹뷰의 anchor나 user-data folder만 바꿔 실어도 다시 시도하는지 함께 확인한다.

Environment 생성이 동기적으로 실패하면 실패 원인을 environment에 남겨, 같은 frame에서 그 folder를 쓰는 WebView도 같은 원인을 받는다. 알림은 생성 중이던 항목이 실패로 바뀔 때만 나간다. 이미 선 WebView의 browser process가 죽은 경우는 `browser_process_failed`가 알리므로 `creation_failed`를 다시 보내지 않는다. 이 event는 page가 일으킨 것이 아니므로 rate limit을 지나지 않는다. Application이 id를 목록에서 뺐다가 다시 publish하거나 anchor 또는 user-data folder를 바꿔 publish하면 다시 시도하고, 또 실패하면 또 알린다. 쓸 수 없는 folder처럼 실패의 원인이 그 값에 있을 수 있고, 두 값은 바꾸면 controller를 다시 만드는 값이기 때문이다.

## Policy와 trust boundary

`webview_policy` 기본값은 script 활성화, developer tool 비활성화, 기본 context menu 비활성화, script dialog 활성화, browser accelerator key 비활성화, pinch zoom 비활성화, swipe navigation 비활성화다. Policy는 frame마다 갱신한다. Event filter 값은 즉시 적용되며 WebView2 setting은 runtime의 next-navigation 의미에 따라 적용된다.

`allowed_schemes` 기본값은 HTTPS뿐이다. 주소의 스킴은 대소문자를 가리지 않고 견주며 목록은 소문자로 적는다. host-requested navigation, top-level link와 redirect, 허용된 new-window request에 적용한다. `javascript:`는 항상 거부한다. 스킴 허용과 새 창 판정은 [`src/host/webview_rules.h`](../src/host/webview_rules.h) 한 곳이고 Windows·macOS·iOS host가 함께 쓴다. Main-document scheme filter는 현재 iframe navigation을 다루지 않는다.

바깥 프로그램을 띄우는 주소는 예외다. Windows host는 `LaunchingExternalUriScheme`에서 같은 목록을 본다. 목록에 없는 스킴은 대화상자 없이 취소하고 `navigation_blocked`로 알리므로, 끼워 넣은 문서도 application이 허락하지 않은 프로그램을 띄우자고 묻지 못한다. 목록에 있는 스킴은 browser의 확인 대화상자를 그대로 둔다 — application이 그 스킴을 열겠다고 적은 것이지 사용자 대신 승낙한 것은 아니다.

새 browser window는 만들지 않는다. `open_new_windows_here == false`이면 모두 차단한다. True이면 main document에서 user gesture로 시작한 요청만 기존 WebView를 navigate할 수 있고 destination도 scheme filter를 통과해야 한다. Iframe 또는 user gesture 없는 요청은 차단한다.

모든 permission은 거부하고 profile에 저장하지 않는다. 모든 download는 save dialog 전에 취소한다. Host object는 비활성화한다. Certificate failure 무시, host-object proxy 활성화, download나 permission 허용, SmartScreen 비활성화, input 제한 제거를 위한 policy switch는 없다.

## 표면 표시 가능 여부

`ui_webview::report_presentation`을 켜면 준비된 컨트롤러마다 `presentation_changed`가 첫 값과 변경을 알린다. `webview_event::presentation_available`은 표면에서 선택한 층과 웹뷰의 합성 visual로 판정한다. CPU·레이어드 표시와 GPU에서 CPU로 물러난 표면에서는 거짓이다. 자리표가 tree에서 빠지거나 가려져도 이 값은 같다. 페이지 사건의 초당 상한은 적용하지 않는다.

## Event backpressure

Page event는 application의 bounded message 경로를 공유한다. `maximum_message_bytes` 기본값은 256 KiB이며 web message 하나의 UTF-8 JSON 크기를 제한한다. `maximum_events_per_second` 기본값은 120이며 web message, navigation event, permission request, download attempt를 포함한다.

Rate window는 첫 event부터 1초간이다. Limit 0은 모든 gated event를 버린다. Window에서 처음 버린 event만 size 또는 rate 원인을 담은 `events_dropped` 알림 하나를 만들고, 이후 drop은 inbox flood를 막기 위해 조용히 처리한다. Process-failure event와 drop notice는 일반 gate를 우회한다. Host-to-page message는 trusted application이 만들므로 제한하지 않는다. `post_message_dropped`도 gate를 우회한다. application이 올린 revision마다 한 번이라 page가 쏟을 수 없다.

건수와 message 크기를 묶어도 event의 주소가 남는다. 주소는 page가 정하고(`history.replaceState`, `data:`) 수 MiB일 수 있다. Windows·macOS·iOS host는 event의 `url`을 UTF-8 8 KiB까지만 싣고 글자 경계에서 자른다. 자른 자리가 authority 안이면 주소를 비운다 — 잘린 authority는 다른 host로 읽힐 수 있고 application은 이 값으로 origin을 가린다. 자르는 규칙은 `bound_webview_url`([`webview_message_gate.h`](../src/host/webview_message_gate.h)) 한 곳이고, host마다 `report`에서 건다. `events_dropped`가 옮겨 싣는 버린 사건의 주소도 그래서 같은 상한을 지난다.

## Process failure

Main render process 종료는 `render_process_failed`를 보내고 page를 한 번 reload한다. 10초 안에 다시 종료되면 알리기만 하고 reload하지 않아 crash-reload loop를 막는다. Iframe render process 종료는 main document를 reload하지 않는다.

Browser process 종료는 `browser_process_failed`를 보내고 WebView를 failed로 표시해 reconciliation에서 정리한다. 새 controller가 필요하면 application이 id를 제거한 뒤 다시 publish하거나 anchor 또는 user-data folder를 바꿔 publish한다. GPU와 utility process failure는 WebView2 recovery에 맡긴다.

## 수명 규칙

Host와 controller는 모두 UI-thread object다. 비동기 생성 callback은 shared alive flag와 creation serial을 capture한다. Shutdown, 제거, 교체 뒤 도착한 callback은 orphan controller를 닫고 죽은 host에 접근하지 않는다.

Host는 WebView가 붙어 있는 동안 선택한 부모 visual의 COM reference를 보유한다. 그렇지 않으면 renderer 파괴가 WebView teardown보다 먼저 visual을 해제할 수 있다. 숨길 때 root visual을 detach하지 않고 `IsVisible`을 사용해 다음 frame까지 page content를 보존한다.

Shutdown은 future callback을 먼저 무효화하고 event delivery function을 지운 뒤 child visual 제거, controller close, environment release 순서로 진행한다. WebView event가 파괴된 `app_host`를 delivery closure로 붙잡지 못하게 한다.

## 접근성

Slot은 Luil UI Automation tree에서 이름 있는 group으로 나타나고 일반 focus traversal에 참여한다. Luil은 DOM node나 page text를 `access_info`로 복제하지 않는다. Page의 접근성 subtree는 slot의 자식으로 선다.

### Page가 slot 아래에 서는 방식

Composition hosting의 WebView2는 앵커 창 아래에 크기 0의 자식 창(`Chrome_WidgetWin_0`, WebView2 문서의 "input HWND")을 두고, page의 UIA tree를 그 창의 HWND 가지로 내준다. 아무것도 하지 않으면 UIA3 client(Narrator 등)에게 그 가지가 **창의 첫 자식**으로 선다. Page 내용은 읽히지만 slot과 따로 놀고, 화면 차례와 다른 자리에 선다. UIA2 관리 client(`System.Windows.Automation`)는 크기 0의 자식 창을 훑지 않아 page가 아예 보이지 않는다.

Luil은 slot 요소를 그 창의 **대리**로 세운다. WinUI의 WebView2가 컨트롤 자신의 provider로 하는 것과 같은 모양이다.

- 앵커 창의 UIA root가 `IRawElementProviderHwndOverride`를 구현한다. 그 창을 물으면 slot 요소의 provider를 돌려준다.
- Slot provider는 `get_HostRawElementProvider`로 그 창을 host로 답한다. UIA가 slot과 그 창을 한 요소로 합친다. 그래서 slot의 부모·형제는 Luil tree대로이고, 자식은 그 창의 HWND 가지(page)다.
- Slot provider는 `ProviderOptions_OverrideProvider`를 함께 내세운다. 이것을 빼면 UIA3 client가 page 가지에서 바깥으로 나오는 길(다음 형제 찾기)에서 override → host → `Parent` → `FirstChild`를 끝없이 돈다.
- 따로 감싼 자식 provider를 slot 아래에 두는 길은 쓰지 않는다. 그 자식이 Luil fragment tree에 속하는지 그 창에 속하는지가 갈려 같은 순환이 난다.

그 창은 WebView2가 정하므로 host가 찾는다. 앵커 창의 `Chrome_WidgetWin_0` 자식 가운데 `ICoreWebView2Environment4::GetAutomationProviderForWindow`가 이 웹뷰의 `ICoreWebView2CompositionController2::get_AutomationProvider`와 같은 COM 객체를 돌려주는 창이다. 이 판정은 **UIA 질의 밖**, 자리를 앉히는 `apply_layout`에서 하고 handle을 기억해 둔다. UIA가 page 가지를 훑는 도중에 WebView2를 부르면, 브라우저 프로세스가 우리 UI thread에 되묻는 동안 서로를 기다릴 수 있기 때문이다. 그려지지 않는 웹뷰는 대리를 세우지 않는다. 그동안 보이는 것은 placeholder이고 보조 기술도 그것을 읽는다.

slot이 접근 tree에 없는데 그 창이 남는 때가 있다. 아래층 웹뷰는 modal의 덮개 밑에서도 그려지므로 `IsVisible`이 켜진 채다. 이때 창 root가 아무것도 내놓지 않으면 UIA가 그 창을 root의 첫 자식으로 세워, modal 뒤의 page가 읽히고 눌린다. 그래서 root는 그 창에 빈 provider를 내놓는다. 그 provider는 `ProviderOptions_OverrideProvider`를 내세우고 어느 요소의 자식 목록에도 들지 않으므로, 창이 탐색에서 빠진다. 창 handle로 직접 잡은 client에게는 control도 content도 아닌 요소이고 부모는 창 root다. modal이 닫히면 다음 질의부터 다시 slot이 선다. 잎(`access_leaf`)이 접은 slot의 창도 같다. 위층 웹뷰는 가려지면 `IsVisible`을 끄므로 창째 UIA에서 빠진다.

보조 기술에는 다음과 같이 선다.

- UIA3 client: slot이 `Chrome_WidgetWin_0`과 합쳐진 group으로 서고, 그 아래에 page의 Document와 글·링크·단추가 선다. 창의 첫 자식 자리의 중복은 없다. 부모는 창 root이고 앞뒤 형제는 화면 차례 그대로다. 끝까지 훑어도 멈추지 않는다. Slot 안의 점을 `ElementFromPoint`로 물으면 page의 Document가 답한다(page 위쪽 여백의 점은 slot이 답한다).
- `ElementFromHandle`로 그 창을 잡은 요소와 tree를 따라 내려가 잡은 slot은 같은 요소다(`CompareElements`, runtime id `42.<hwnd>`).
- UIA2 관리 client: slot이 group으로 서고 멈추지 않는다. Page 내용은 이 client가 원래 그 창을 훑지 않아 보이지 않는다.
- Chromium은 접근성을 늦게 켠다. 처음 묻는 순간에는 Document가 비어 있을 수 있고, 다음 질의부터 내용이 찬다.

자리표가 계속 선 채 접근성 HWND가 붙거나 떨어지면 그 자리표에서 `ChildrenInvalidated`를 한 번 낸다. 같은 HWND를 가진 frame을 다시 그려도 알리지 않는다. `GetEmbeddedFragmentRoots`로는 page를 내주지 않는다. WebView2의 page provider는 `IRawElementProviderFragmentRoot`를 지원하지만, 이를 거기서 돌려주어도 관리 UIA2의 RawView·ControlView에는 첫 자식과 자손이 서지 않는다.

## macOS (WKWebView)

macOS host는 같은 공개 계약(`ui_webview`, `webview_element`, `webview_policy`, `webview_event`)을 WKWebView로 세운다. 구현은 [`src/macos/webview_host.mm`](../src/macos/webview_host.mm)이고, 자리·가림 판단은 Windows와 같은 [`plan_webview_layout`](../src/host/webview_layout.h)과 [`webview_message_gate`](../src/host/webview_message_gate.h)를 쓴다.

**구조.** 창(주 창·보조 창·도킹 표면)마다 웹뷰 host 하나가 서고, `ui_webview::anchor`가 그 창의 id인 웹뷰만 세운다. 창 내용은 뒤집힌 그릇 view 하나이고, 그 안에 Skia view와 웹뷰들이 형제 NSView로 선다. 위층은 Skia view 위, 아래층은 그 아래다. Skia view의 layer는 불투명하지 않아 `frame_state::holes`로 비운 알파 0 자리로 아래층 웹뷰가 보인다. CPU 렌더러에서도 그대로 서므로 `presentation_changed`는 늘 표시 가능으로 알린다. 같은 id의 층을 바꾸면 view의 순서만 바꾸고 페이지는 그대로다.

**첫 그림.** 위층은 첫 `didFinishNavigation`까지 숨되 자리의 크기는 먼저 준다. 아래층은 그때부터 구멍을 연다. Windows와 같은 규칙이다. 보이는 것은 그려야 달라지므로 macOS와 iOS host는 그때 다시 그려 달라고 청한다. 앱이 웹뷰 사건에 답하지 않아 새 frame이 없어도 페이지가 나타난다. delegate 안에서는 그리지 않고 run loop의 다음 차례로 넘긴다.

**가림.** 자리표의 가운데와 안쪽 네 모서리 hit test다 (Windows와 같다). popup은 웹뷰 위에 따로 선 판이라 가림이 아니다 ([macOS 창 정책](macos-window-design.md#1-popup-판)).

**포인터와 키보드.** 웹뷰는 NSView라 포인터를 스스로 받는다. 아래층의 구멍 자리는 Skia view의 `hitTest:`가 비켜 아래 웹뷰로 보낸다. 웹뷰 위에 포인터가 오면 Skia view는 tree에 떠남을 알리고 커서를 웹뷰에 맡긴다. 페이지를 누르면 WKWebView가 첫 응답자가 되고, host가 논리 초점을 자리표로 옮긴다(`access_focus_event`). Skia view를 누르면 첫 응답자를 되찾는다. Tab으로 논리 초점이 자리표에 **닿는 순간** 키보드 초점을 페이지로 넘긴다. 페이지 끝에서 밖으로 나오는 Tab은 아직 없다. 페이지가 키보드를 쥐어도 메뉴의 단축키와 ⌘W는 페이지에 가지 않는다. ⌘W는 앱이 먼저 받는다 ([macOS 창 정책](macos-window-design.md#9-메뉴-막대)).

**다리.** 문서 시작에 스크립트를 넣어 WebView2와 같은 꼴의 `window.chrome.webview`를 세운다. `postMessage(값)`은 JSON으로 적어 `WKScriptMessageHandler`로 보내고, 앱이 보낸 `post_message`는 `message` 사건의 `data`(풀린 값)로 낸다. 보내는 script는 `post_origin`이 있어야 서고, 도는 문서 안에서 `window.location.origin`을 견준 뒤에 건넨다. `file://`이면 `window.location.protocol`이 `file:`인지 본다. `file:` 문서의 `location.origin`은 엔진에 따라 `file://`이나 `null`이기 때문이다. `WKWebView.URL`은 아직 서지 않은 항해의 주소일 수 있어 그것만으로는 받을 문서를 가릴 수 없다. WebView2용으로 쓴 페이지가 고치지 않고 돈다. 주 문서에만 넣는다. 처리기는 모든 frame에 보이므로 macOS와 iOS host 모두 받는 쪽에서 주 frame의 message만 앱에 전한다. 앱이 보내는 글은 `evaluateJavaScript`로 돌리는데, JSON 한 값(RFC 8259)이 아니면 보내지 않고, 보낼 때는 ASCII 문자열 리터럴로 적어 페이지의 `JSON.parse`에 넘긴다 ([`webview_post.cpp`](../src/macos/webview_post.cpp), iOS도 같다). 글을 식으로 끼워 넣으면 JSON이 아닌 글이 페이지에서 실행되기 때문이다.

**보내기의 판정.** macOS와 iOS host는 보내기 전에 Windows와 같은 `judge_webview_post`에 묻고, 버리면 `post_message_dropped`로 알린다. 옮겨 가는 중은 `didStartProvisionalNavigation`부터 `didCommitNavigation`이나 실패까지다. `loadRequest:`를 부른 것은 그 호출 안에서만 센다. 조각만 바뀌는 항해에는 거두어 줄 delegate 사건이 오지 않기 때문이다. `loadRequest:` 뒤 delegate가 시작을 알리기 전에는 `WKWebView.URL`이 이미 갈 곳의 주소라 이 판정이 앞 문서를 가리지 못한다. 그때는 script가 앞 문서 안에서 버리고 거짓을 돌려주므로 host가 그 답을 보고 `origin mismatch`로 알린다. 그래서 새지 않게 막는 것은 script의 비교이고, host의 판정은 까닭을 알리려는 것이다. 옮겨 가는 동안의 알림에는 마지막으로 커밋한 문서의 주소를 싣는다. 다만 앞 frame에서 `loadRequest:`를 부른 뒤 delegate가 시작을 알리기 전에 host의 판정이 버린 글의 알림은 `url`이 마지막으로 커밋한 문서가 아니라 갈 곳의 주소다. 조각 이동과 `pushState` 뒤에는 커밋 때 적은 주소가 낡으므로, 옮겨 가는 중이 아니면 `WKWebView.URL`을 읽기 때문이다.

**정책.**

| 정책 | macOS |
| --- | --- |
| 스킴·`javascript:` | 주 문서 항해를 `decidePolicyForNavigationAction`에서 Windows와 같은 규칙으로 거른다. 앱이 여는 주소도 같다 |
| 로컬 파일 | `allowed_schemes`에 `file`이 있으면 `file:` 주소도 `loadRequest:`로 연다. 페이지가 함께 읽을 수 있는 다른 파일의 범위는 host가 정하지 않고 WebKit에 맡긴다. `loadFileURL:allowingReadAccessToURL:`에 줄 범위를 application이 적는 칸이 공개 계약에 없기 때문이다. 그 범위는 플랫폼마다 달라 파일이 든 폴더까지만일 수 있으므로, 로컬 페이지의 자원은 그 폴더 안에 둔다. iOS도 같다 |
| 새 창 | 링크 누름은 `targetFrame`이 없는 항해로, `window.open`은 항해 정책을 거치지 않고 `createWebViewWithConfiguration:`으로 온다. 두 곳이 같은 판정을 지난다. 두 번째 창은 만들지 않는다. 정책이 열면 주 문서가 사용자 손짓으로 낸 요청만 이 웹뷰에서 연다. 손짓은 링크 누름(`WKNavigationTypeLinkActivated`)으로 읽는다. 판정과 막은 까닭의 글은 Windows와 같다 |
| 내려받기 | `shouldPerformDownload`(11.3), `Content-Disposition: attachment`, 보일 수 없는 MIME을 취소하고 알린다 |
| 권한 | 카메라·마이크(`requestMediaCapturePermission`, 12.0)는 거절하고 알린다. 위치는 macOS 27부터 delegate(`requestGeolocationPermission`)가 와서 거절하고 알린다. 그 아래에서는 공개 API가 없어 WebKit이 스스로 거절하며(페이지는 거부를 받는다) `permission_denied`로 알리지 못한다 |
| 스크립트 | 항해마다 `WKWebpagePreferences.allowsContentJavaScript`로 싣는다 (다음 항해부터 든다) |
| 개발자 도구 | `inspectable`(13.3) |
| 기본 메뉴 | 정책이 닫으면 `willOpenMenu:`에서 항목을 비운다 |
| 대화상자 | `alert`·`confirm`·`prompt`를 창의 sheet로 낸다. 정책이 닫으면 곧바로 취소로 답한다 |
| 파일 고르기 | `<input type=file>`은 `NSOpenPanel`을 창의 sheet로 연다 (`runOpenPanelWithParameters:`). 여러 개·폴더 고르기는 페이지의 요청을 따른다. 대화상자 정책(`default_script_dialogs_enabled`)과는 상관없다. 웹뷰를 거두면 패널을 취소로 닫는다. iOS는 WebKit이 스스로 연다 |
| 확대·스와이프 | `allowsMagnification`, `allowsBackForwardNavigationGestures` |
| 브라우저 단축키 | WKWebView에는 F12·Ctrl+F 같은 브라우저 단축키가 없어 다룰 것이 없다 |

**프로필.** macOS 14부터는 `user_data_folder`에서 이름 기반 UUID를 지어 `WKWebsiteDataStore dataStoreForIdentifier:`로 자리마다 저장소를 가른다. 13 이하에서는 기본 저장소 하나를 함께 쓴다 (iOS는 17부터 가른다). OS 판에 따라 다르므로 앱은 `ui_platform_capabilities::webview_profile_isolation`으로 격리를 묻는다. 이 칸은 자리마다 저장소를 가르는 판(macOS 14, iOS 17 이상)에서만 참이다. 폴더 경로 자체에 파일을 쓰지는 않는다. 비어 있으면 웹뷰를 만들지 않고 `creation_failed`(`environment_failed`)로 알린다.

**프로세스 실패.** `webViewWebContentProcessDidTerminate`가 `render_process_failed`이고 Windows처럼 10초 안의 두 번째는 다시 읽지 않는다. 브라우저 프로세스의 갈래는 없다.

## iOS (WKWebView)

iOS host는 macOS host를 UIKit으로 옮긴 것이다 ([`src/ios/webview_host_ios.mm`](../src/ios/webview_host_ios.mm)). 층과 첫 그림, 가림, 다리, 정책은 위 macOS 절과 같고 아래가 다르다.

**첫 응답자.** Skia view는 하드웨어 키를 받으려고 늘 첫 응답자로 선다. 앱이 다시 활성화될 때도 되찾지만, 웹뷰의 안쪽 view가 첫 응답자면 그대로 둔다. 제어 센터를 여닫거나 다른 앱에 다녀온 뒤에도 페이지의 입력 칸과 키보드가 이어진다. 글 칸에서 페이지의 입력 칸으로 옮겨 글 칸의 키보드를 내릴 때도 같다. 활성을 잃으면 주 표면의 논리 초점은 거둔다. 그때의 논리 초점이 웹뷰 자리표였고 돌아왔을 때 페이지가 아직 첫 응답자면, host가 `access_focus_event`로 논리 초점을 그 자리표에 되돌린다.

**권한.** 모두 거절하고 `permission_denied`로 알린다. 카메라·마이크와 방향·동작 센서는 delegate가 답한다. 답하지 않으면 WebKit이 사용자에게 묻는다. 위치의 delegate는 iOS 27부터라 그 아래에서는 앱이 위치 권한을 가졌으면 WebKit이 페이지 몫을 사용자에게 묻는다. 그래서 문서 시작 script를 모든 frame에 넣어 `navigator.geolocation`의 `getCurrentPosition`·`watchPosition`을 거절로 바꾼다. 두 함수는 다시 정의할 수 없어 페이지가 되돌리지 못한다. 다만 script로 막는 것이라 WebKit이 script를 넣지 않는 문서가 있으면 27 아래에서는 거기까지 막지 못한다. script가 거절한 것은 message handler로 알리므로, 페이지가 그 handler를 직접 불러 위치를 청하지 않고도 `permission_denied`를 낼 수 있다. 이 사건도 초당 상한을 지난다.

## 검증

데모의 ‘웹뷰’ 페이지는 ‘웹뷰를 앱 화면 위에 얹는다 (위층)’ 확인란으로 같은 웹뷰의 층을 오간다. 기본은 위층이고, 끄면 앱의 기본값인 아래층(구멍 뚫기·가림 시 구멍 닫기)을 같은 화면에서 확인한다.

[`tests/webview_element_tests.cpp`](../tests/webview_element_tests.cpp)는 slot layout, scale 보존, hit opacity, tab 동작, 접근성을 검증한다. [`tests/webview_layout_tests.cpp`](../tests/webview_layout_tests.cpp)는 clipping, occlusion, rounding, half-open pointer bounds, capture, scale을 검증한다. [`tests/webview_message_gate_tests.cpp`](../tests/webview_message_gate_tests.cpp)는 message size와 rate limit, notice 억제, zero limit, clock window를 검증한다. [`tests/webview_origin_tests.cpp`](../tests/webview_origin_tests.cpp)는 받는 출처의 비교 규칙과 버리는 까닭을 검증한다. [`tests/webview_rules_tests.cpp`](../tests/webview_rules_tests.cpp)는 스킴 허용과 새 창의 주 문서·손짓·스킴 조건을 runtime 없이 검증한다. [`tests/webview_post_tests.cpp`](../tests/webview_post_tests.cpp)는 실제 WebView2 runtime에서 글이 적은 출처의 문서에만 닿고 옮겨 가는 동안 버려지는지를 검증한다. runtime이 필요해 숨긴 시험이다(`[.webview-post-origin]`). [`tests/webview_drop_tests.cpp`](../tests/webview_drop_tests.cpp)는 실제 runtime에서 파일 끌기가 웹뷰 기준 좌표로 페이지에 닿고 내용이 읽히는 것, 자리를 벗어날 때의 떠남, 글 끌기가 닿는 것, 놓기를 다루지 않는 페이지에 놓은 파일과 주소가 새 창 정책을 따르는 것을 검증한다. 역시 숨긴 시험이다(`[.webview-drop]`). 끌기의 임자를 고르는 규칙은 [`tests/win32_drop_tests.cpp`](../tests/win32_drop_tests.cpp)가 runtime 없이 검증한다. [`tests/macos_webview_host_tests.mm`](../tests/macos_webview_host_tests.mm)는 실제 WKWebView에서 열지 않은 새 창 요청이 링크 누름이든 `window.open`이든 알림이 되는지 검증한다. 사용자 폴더에 자료를 남겨 숨긴 시험이다(`[.webview-live]`). [`tests/webview_failure_tests.cpp`](../tests/webview_failure_tests.cpp)는 생성 실패의 갈래 판정과 runtime build 번호 읽기를 검증한다. [`tests/uia_provider_tests.cpp`](../tests/uia_provider_tests.cpp)는 자식 창을 대신하는 요소가 그 창을 host로 답하고 override 옵션을 내세우며, 창 root가 그 창 자리에 그 요소를 돌려주는 것을 검증한다.

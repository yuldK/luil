# Caption 버튼 구성

`caption_config::buttons`는 custom caption에 최소화, 최대화, 닫기 버튼을 둘지 정한다. 같은 값이 element 생성, 비클라이언트 hit test, Win32 창 스타일에 사용된다. 화면에 보이는 버튼과 운영체제가 제공하는 창 기능이 항상 일치하는 것이 이 계약의 핵심이다.

공개 형식은 [caption_metrics.h](../include/luil/ui/caption_metrics.h)와 [caption_element.h](../include/luil/ui/caption_element.h)에 있다.

## 설정

```cpp
luil::caption_config caption {
    .title = u8"Inspector",
    .buttons = {
        .minimize = false,
        .maximize = false,
        .close = true,
    },
};
```

`caption_buttons`의 세 값은 기본으로 모두 `true`다. Tooltip 문자열은 버튼의 존재 여부를 결정하지 않고 존재하는 버튼의 설명으로만 사용한다.

## 배치 규칙

버튼은 caption 오른쪽 끝부터 닫기, 최대화, 최소화 순서로 배치된다. 꺼진 버튼은 element를 만들지 않고 공간도 차지하지 않는다. 남은 버튼은 오른쪽으로 붙는다.

`make_caption_layout()`은 같은 규칙으로 각 버튼의 왼쪽 경계를 계산한다. 없는 버튼의 경계는 그 시점의 오른쪽 끝과 같아서 `hit_test_caption()`의 구간 판정에 들어가지 않는다.

제목과 앱 아이콘은 가장 왼쪽에 있는 실제 버튼의 경계까지만 그린다. 버튼이 하나도 없으면 caption 오른쪽 끝까지 사용할 수 있다.

논리 픽셀로 지정한 `caption_ui_metrics`는 DPI에 맞춰 물리 픽셀로 변환된다. 그리기와 hit test는 동일한 높이와 버튼 폭을 사용한다.

## caption의 자리

caption이 창의 어디에 서는지는 **앱의 배치**가 정한다. `caption_element::arrange`에 준 slot이 곧 caption의 자리다. 창 아래에 두어도, 아래에 두었다가 위로 밀어 올리는 동안이어도, 창 일부만 덮어도 된다.

비클라이언트 판정은 그 자리를 **게시된 tree**에서 읽는다(`caption_band_in`). tree에서 그리기 순서로 첫 `caption_element`를 찾아 그 bounds를 띠(`caption_band`)로 삼고, 끌기·창 버튼·시스템 메뉴 칸을 모두 그 띠 안에 둔다. 창 버튼은 띠의 오른쪽 끝부터, 시스템 메뉴 칸은 띠의 왼쪽 끝이다. 띠 밖은 위쪽이라도 client다.

- `caption_config`에 앵커 값을 두지 않는다. 배치가 이미 자리를 말하므로, 따로 둔 앵커는 slot과 어긋날 두 번째 원천이 된다. 주 창의 `caption_config`는 창을 만들 때 한 번 실리므로 frame마다 움직이는 caption을 따라가지도 못한다.
- 앱 단추·caption client 표시와 같은 이유다. 그림과 판정이 같은 tree 하나를 본다. 다음 frame의 tree가 caption을 옮기면 판정도 그 frame부터 옮겨 간다.
- 띠의 가장자리는 각각 반올림한다. 반 픽셀 자리에 선 caption(움직이는 도중)도 그린 자리에 맞는다.
- caption이나 그 조상이 숨어 있으면 띠가 없다. 어느 자리도 끌기가 아니고 창 버튼도 맞지 않는다. 보이지 않는 띠를 잡고 창이 딸려 가면 안 된다.
- tree가 아직 없거나(첫 frame 전) tree에 caption element가 없으면 client 맨 위를 가로지르는 띠다(`default_caption_band`).
- Alt+Space의 시스템 메뉴는 띠의 왼쪽 아래에서 연다. 띠가 창 아래 끝에 있어 메뉴가 화면을 넘치면 OS가 위로 뒤집는다.
- 크기 조절 가장자리는 띠보다 먼저다. caption을 창 아래에 두면 아래 가장자리 몇 픽셀이 크기 조절이다. 위에 둘 때 위 가장자리와 같은 규칙이다.
- DWM 프레임의 위쪽 1px(`dwm_frame_top_margin_for`)은 caption이 아니라 창 테두리라 caption의 자리와 상관없다.

## Hit test와 시스템 동작

Custom caption의 비클라이언트 hit test는 다음 우선순위를 사용한다.

1. 크기 조절 테두리와 모서리
2. 시스템 메뉴 아이콘 영역
3. 존재하는 caption 버튼
4. 앱 단추 (`HTCLIENT`)
5. caption 끌기 영역
6. 일반 client 영역

버튼 hit는 각각 Win32의 최소화, 최대화, 닫기 hit code로 변환된다. 존재하지 않는 버튼의 영역은 caption 끌기 영역으로 취급된다.

창 버튼은 **누른 버튼에서 뗐을 때만** 실행한다(`caption_click_executes`). 끌기 띠나 다른 버튼에서 눌러 닫기 위에서 떼면 닫지 않는다 — OS의 캡션 버튼과 같다. 짝이 맞지 않는 버튼 위의 뗌은 삼킨다. 기본 처리에 맡기면 그 버튼을 실행한다.

전체 화면인 동안 오는 비클라이언트 누름·뗌은 버린다. 전체 화면에서는 판정이 모두 `HTCLIENT`라 새 비클라이언트 메시지가 생기지 않는다. 그런데도 오는 것은 틀(`WS_THICKFRAME`)이 빠지기 전에 시작된 누름의 꼬리이고, 실행하면 전체 화면으로 들어가는 순간 창이 닫히거나 줄어든다. 기본 처리에 맡기면 끌기·크기 조절 루프가 화면을 덮은 창을 잡는다.

## 앱 단추

`caption_config::app_buttons`는 창 버튼 바로 왼쪽에 앱의 단추(설정 같은 창 전체의 명령)를 세운다. 목록 차례대로 왼쪽에서 오른쪽으로 서고 폭은 `caption_ui_metrics::app_button_width`다. 0이면 창 버튼과 같다(`button_width`). 창 버튼보다 좁고 촘촘한 명령 줄을 둘 때 줄인다 — 창 버튼의 폭과 `caption_layout`의 판정은 `button_width` 그대로이고, 앱 단추의 자리는 판정이 게시된 tree에서 읽으므로 따로 맞출 것이 없다. 제목은 가장 왼쪽 앱 단추 앞에서 잘린다. 액션이 없는 항목은 단추를 만들지 않는다.

앱 단추의 자리는 끌기 자리가 아니라 client다. 앱 단추는 아래 "제목 표시줄 안의 client 자리" 표시를 단 element라, 비클라이언트 판정이 그 자리를 `HTCLIENT`로 답한다. 그래서 그 자리의 누름·hover·tooltip은 평소의 단추처럼 tree가 받는다. 비활성 단추 위도 끌기가 아니다. 눌러도 아무 일이 없는 단추를 잡고 창이 딸려 가면 안 되기 때문이다.

판정을 창 버튼처럼 metrics만으로 계산하지 않는 이유가 있다. 주 창의 비클라이언트 판정은 창을 만들 때의 `window_config::caption`을 쓴다. 단추의 개수를 그 값에 묶으면, 앱이 frame마다 다시 짓는 caption에서 단추를 더하거나 빼거나 숨기는 순간 판정과 그림이 갈린다. 단추를 그리고 누르는 tree에 판정도 물으면 두 쪽이 언제나 같은 tree 하나를 본다.

창 버튼과 달리 앱 단추는 Tab의 자리다. 창 버튼은 Alt+Space의 시스템 메뉴가 키보드의 길이지만, 앱 단추에는 다른 길이 없다. 보조 기술에는 title bar 아래의 단추로 보이고 이름은 tooltip이다. 앱 단추가 창 버튼보다 먼저 담기므로 형제를 읽는 차례가 화면의 차례와 같다.

`window_style_for()`는 `minimize`가 꺼지면 `WS_MINIMIZEBOX`를, `maximize`가 꺼지면 `WS_MAXIMIZEBOX`를 제거한다. 크기 조절과 시스템 메뉴에 필요한 스타일은 유지한다.

## 앱 아이콘 색과 제목의 보조 글

- `caption_config::application_icon_color`는 앱 아이콘 색을 팔레트에서 고르는 선택자다(브랜드 색). 비면 지금처럼 caption 글자색이다. 팔레트에서 고르므로 고대비에서는 앱이 고대비 역할 색을 돌려준다.
- `caption_config::subtitle`은 제목 바로 뒤에 이어 그리는 흐린 글(보조 글자색, 본문 굵기)이다. "프로그램 — 문서" 모양의 구분(" — ")은 호출하는 쪽이 글에 넣는다.
  - 폭이 모자라면 보조 글이 먼저 `…`로 준다. 제목이 다 들어가지 않으면 보조 글은 그리지 않고 제목을 줄인다 — 줄인 제목 뒤에 남은 몇 픽셀로 `…`를 잇지 않는다.
  - 보조 기술의 caption 이름은 제목 + 공백 + 보조 글이다. 보조 글이 공백으로 시작하면(" — 문서") 공백을 더하지 않는다. 보조 글이 비면 지금처럼 제목이다.
- 데모의 주 창 caption이 셋을 쓴다(강조색 아이콘, 둘째 인스턴스 표시를 보조 글로, 36 폭 앱 단추).

## 비활성 창의 caption

창이 비활성이면 caption의 글과 글리프만 `caption.inactive_foreground`로 흐려진다. 스타일이 그 색을 적지 않으면 합성이 캡션의 글자색과 바탕을 섞어, 흐리지만 읽히는 색을 고른다. 바탕, 단추의 hover·눌림 색, 비클라이언트 판정은 그대로다. 무엇이 흐려지는지, 얼마나 흐려지는지와 그 까닭은 [비활성 창의 캡션](theme-preset-design.md#비활성-창의-캡션)에 있다. `dialog_caption_element`는 창의 제목 표시줄이 아니라 대화상자의 제목이라 흐려지지 않는다.

Win32는 `WM_NCACTIVATE`의 `wParam`을 그 창의 활성 상태로 삼는다. 기본 비클라이언트 그리기를 막은 창에서 OS가 제목 표시줄의 모양을 알리는 길이 이것이다. 값이 바뀌면 그 창만 다시 그리고, 주 창과 보조 창은 저마다 자기 값을 든다. 새 창은 활성이 아닌 데서 시작한다. 활성화 없이 보인 창에는 `WM_NCACTIVATE`가 오지 않는다. 그래서 뒤에서 띄워 한 번도 활성화하지 않은 창의 caption은 흐린 모양이다. 화면 남기기와 녹화도 그리는 때의 활성 상태를 담으므로, 활성 모양의 그림이 필요하면 창이 활성인 동안 남긴다. popup은 활성화되지 않으므로 메뉴를 열어도 창의 caption은 활성 그대로다.

## macOS

제목 막대가 시스템의 것인 창에서는 `caption_element`가 자리를 차지하지 않는다. 대신 그 설정의 앱 단추를 제목 막대 오른쪽 끝의 부속 view에 같은 글리프·tooltip·켬 상태로 세운다. 테두리 없는 창(`macos::application_config::borderless`)에서는 앱이 caption을 그리고, host가 이 문서의 판정 규칙(창 단추 → 앱 단추의 client 자리 → 끌기 띠)을 같은 `caption_layout`으로 적용한다. tree에 caption이 없으면 끌 자리가 없는 것만 다르다 ([macOS 창 정책](macos-window-design.md#3-직접-그린-caption의-끌기)).

직접 그린 caption은 그 창이 **키 창**(`NSWindow.isKeyWindow`)일 때 활성이고 아니면 흐리다. 입력을 받는 창을 가리키는 표시라, 키를 갖지 않는 main 창은 활성으로 치지 않는다. `windowDidBecomeKey:`·`windowDidResignKey:`에서 그 창을 다시 그린다. 앱이 뒤로 가면 모든 창이 흐리다. 앱의 다른 창이나 시트가 키를 가져가도 그동안 흐리다. 앵커 창 곁의 popup 판은 키를 빼앗지 않으므로 메뉴를 열어도 창의 caption은 활성 그대로다. popup 판과 도킹 표면은 활성 여부를 싣지 않아 언제나 활성 모양이다. 화면 남기기와 녹화는 Win32처럼 그리는 때의 활성 상태를 담는다. 제목 막대가 시스템의 것인 창은 시스템이 흐린다.

## 제목 표시줄 안의 client 자리

앱 단추는 창 버튼 바로 옆에만 선다. 브라우저·편집기형 제목 표시줄은 가운데에 검색 칸·명령 단추·뒤로/앞으로 단추를 둔다. 그 자리를 누르게 하려면 끌기 띠 위에 선 element가 "여기는 client"라고 말할 수 있어야 한다.

`ui_element::set_caption_client(true)`가 그 표시다. 어떤 element든 이 표시를 달면, 비클라이언트 판정이 끌기(`HTCAPTION`)로 계산한 자리 가운데 그 element가 **보이는 자리**를 `HTCLIENT`로 답한다(`ui_tree::caption_client_at`, Win32에서는 `caption_client_at`).

- 판정은 **게시된 tree**를 본다. 앱 단추와 같은 이유다 — frame마다 다시 짓는 tree에서 칸을 더하고 빼고 숨기는 것이 다음 판정에 곧바로 든다. 창을 만들 때의 설정에 묶이지 않는다.
- "보이는 자리"는 숨긴 조상이 없고, 자르는 조상(`clip_children`)이 있으면 그 안으로 자른 사각형이다. 흘려 감춘 칸의 자리가 끌기를 가로채지 않는다.
- 비활성 element도 client다. 눌러도 아무 일이 없는 칸을 잡고 창이 딸려 가면 안 된다. hit test가 비활성을 건너뛰므로 판정은 hit test가 아니라 자리로 직접 본다.
- 표시는 그 element의 사각형 하나다. 자식의 사각형까지 따로 훑지 않는다 — 칸 안의 글자·글리프는 칸의 사각형 안에 있다. 칸 밖으로 넘친 자식이 따로 client여야 하면 그 자식에 표시를 단다.
- 크기 조절 테두리·시스템 메뉴·창 버튼은 이 표시보다 먼저다. 창 위쪽 가장자리의 크기 조절을 앱 칸이 막지 않는다.
- 앱 단추(`caption_app_button`)는 이 표시를 스스로 단다.
- 창 caption이 없는 플랫폼(Android)에서는 아무 뜻이 없다. 표시는 남지만 묻는 판정이 없다.

element를 끌기 띠에 세우는 것은 앱의 배치다. caption 다음에 담아 그 위에 겹치면 된다(뒤에 담은 것이 위에 그려지고 먼저 눌린다). 데모는 caption 가운데에 "명령 찾기" 단추를 세운다.

앱이 `set_caption_client`를 달아 그 자리에 세운 요소는 창이 비활성이어도 라이브러리가 흐리지 않는다(`caption_config::app_buttons`의 단추는 caption이 함께 흐리게 그린다). 앱의 요소도 흐리려면 그 `draw`에서 [`draw_context::window_active`](../include/luil/ui/ui_element.h)를 읽고 `palette.caption.inactive_foreground`를 쓴다. 팔레트를 손으로 채워 이 값이 0이면 저절로 물러서지 않고 투명하게 그려진다. 그때는 앱이 `disabled_foreground`를, 그것도 0이면 `caption.foreground`를 골라 쓴다.

## 전체 화면 중의 caption

**창이 테두리 없는 전체 화면이면 caption은 hit되지 않는다.** 위 우선순위 전체가 건너뛰어지고 모든 자리가 `HTCLIENT`로 답한다 — 크기 조절 테두리도, 시스템 메뉴 영역도, 버튼도, 끌기 영역도 없다. 화면을 덮은 창에 끌기 띠가 남아 있으면 끌기 한 번에 전체 화면이 통째로 딸려 나오고, 가장자리가 남아 있으면 화면 끝을 노려 누르다 창 크기가 바뀐다.

버튼 집합과 모드는 **같은 스타일 계산의 두 인자**다. `window_style_for(buttons, mode)`는 버튼을 보고 `WS_MINIMIZEBOX`·`WS_MAXIMIZEBOX`를 정하고, 전체 화면이면 거기서 `WS_THICKFRAME`과 `WS_MAXIMIZEBOX`를 더 뺀다. caption 갱신이 `GWL_STYLE`을 다시 쓰는 자리와 전체 화면 진입이 스타일을 세우는 자리가 같은 함수를 부르므로, 둘 중 하나가 다른 하나를 지우지 않는다.

전체 화면 중에도 앱이 caption tree를 계속 실을 수는 있지만 그 자리는 이제 일반 client다. 앱은 `window_placement::fullscreen`이나 `draw_context::fullscreen`을 보고 caption 줄을 접는 편이 낫다. 자세한 계약은 [Win32 창과 표면](concepts/window.md)에 있다.

닫기 버튼은 별도의 `WS_CLOSEBOX` 스타일이 없으므로 시각적 구성과 hit test에서 제어한다. 앱은 `ui_window::close` 또는 주 창 종료 흐름으로 실제 닫힘 요청을 처리한다.

## Frame 간 갱신

보조 창의 `caption_config`가 바뀌면 표면은 다음 항목을 함께 갱신한다.

- caption tree가 그리는 버튼과 제목
- 비클라이언트 hit test에 쓰는 metrics와 버튼 집합
- 최소화·최대화 기능을 나타내는 창 스타일
- Alt+Tab과 작업 표시줄에 보이는 OS 창 제목

창 스타일이 바뀌면 비클라이언트 frame을 다시 계산한다. 비클라이언트가 0이라 버튼 집합이 바뀌어도 client 영역은 창 사각형 그대로다. 그래서 창 크기와 최소 크기를 셈할 때 스타일의 프레임 두께를 더하지 않는다.

## 구성 예

```cpp
luil::ui_window inspector {
    .id = u8"inspector",
    .caption = {
        .title = u8"Inspector",
        .buttons = { false, false, true },
    },
    .width = 420.0f,
    .height = 640.0f,
};
```

버튼이 전혀 필요 없는 정보 창은 세 값을 모두 `false`로 둔다. Caption 전체는 끌기 영역이 되며 시스템 메뉴 아이콘 영역은 별도 규칙에 따라 남는다.

## 반드시 유지할 불변식

- 버튼의 존재는 `caption_buttons` 한 값에서 나온다.
- 없는 버튼은 그리지 않고 hit되지 않으며 자리도 차지하지 않는다.
- 최소화와 최대화 opt-out은 대응하는 Win32 style도 제거한다.
- 배치와 hit test는 같은 metrics와 DPI를 사용한다.
- caption 설정 갱신은 OS 제목과 창 스타일에도 반영된다.
- 전체 화면 창의 caption은 그려지더라도 hit되지 않는다.
- 버튼 집합과 창 모드는 같은 스타일 계산의 인자이며 서로를 덮어쓰지 않는다.
- 앱 단추의 자리는 끌기가 아니라 client이고, 그 판정은 단추를 그린 tree에서 나온다.
- 끌기 띠·창 버튼·시스템 메뉴 칸은 tree의 caption element가 선 자리에 있다. 숨긴 caption에는 띠가 없다.

## 검증 지침

[caption_layout_tests.cpp](../tests/caption_layout_tests.cpp)는 전체 버튼, 일부 버튼, 버튼 없음의 경계와 hit 결과를 검증한다. 또한 `caption_element` bounds와 `make_caption_layout()`의 일치, 버튼 opt-out과 창 style의 일치, caption 자리 계산이 비클라이언트 판정과 하나임을 확인한다. 앱 단추가 창 버튼 왼쪽에 목록 차례로 서는 것과, 그 자리가 비활성이어도 끌기가 아니라 client로 답해지는 것, 앱 단추 폭을 줄여도 창 버튼의 그림과 판정이 맞물리고 넓은 단추였을 자리가 끌기로 돌아오는 것도 확인한다. [caption_subtitle_tests.cpp](../tests/caption_subtitle_tests.cpp)는 배율 1·1.5의 앱 단추 폭과 caption 이름을, [caption_subtitle_native_tests.cpp](../tests/caption_subtitle_native_tests.cpp)(Windows test 묶음, 글꼴을 싣는다)는 밝은·어두운 팔레트의 아이콘 색과 보조 글이 먼저 줄고 제목이 뒤에 주는 것을 확인한다. caption을 창 아래·창 일부·반 픽셀 자리·높은 배율에 세운 tree에서 띠와 버튼이 그린 자리를 따르는 것, 숨긴 caption에 띠가 없는 것, tree나 caption이 없으면 맨 위 띠인 것도 확인한다. [win32_window_tests.cpp](../tests/win32_window_tests.cpp)는 실제 창의 판정 경로가 tree의 띠를 읽는지 확인한다. 모드별 스타일과 hit 결과는 [window_mode_tests.cpp](../tests/window_mode_tests.cpp)가 창 없이 검증한다.

버튼 자리와 띠 판정은 플랫폼을 모르는 [caption_layout.cpp](../src/host/caption_layout.cpp)에 있다. Win32 구현 경계는 [caption_surface.cpp](../src/win32/caption_surface.cpp), [caption_surface.h](../src/win32/caption_surface.h), [window_mode.h](../src/win32/window_mode.h)에 있다.

# 도킹·페이지·시·분·미디어·WebSocket

앱이 상태를 쥐고 라이브러리가 화면과 전송을 맡는 부품 여섯의 연결 방법이다. 함께 조립한 예제는 `examples/selected_nodes`(target `luil_selected_nodes`)다.

| 부품 | 공개 진입점 | 하는 일 |
| --- | --- | --- |
| 도킹 패널 | `ui/dock_element.h` | 분할 tree, 탭 선택·순서·그룹 이동, 가장자리 drop, 같은 표면 안의 떠 있는 패널과 그 머리 요소 자리, 빈 그룹·분할 정리 |
| 넘기는 페이지 | `ui/pager_element.h` | 가로 페이지 배치·clip, 터치 이동, 속도 투영과 정착, 취소 정착, 휠·키보드 이동 |
| 시·분 선택 | `ui/time_picker_element.h` | 숫자 칸 두 개, 스핀 버튼, 24/12시간제, 오전·오후, 범위 판정, 번역 기본 문구 |
| 합자 caret | 기존 `ui/text_layout.h` | GDEF 좌표를 공통 layout의 caret·hit test·선택·IME 경로에 반영 |
| 동영상·소리 | `win32/media_player.h`, `ui/video_element.h` | Windows MFPlay, 네이티브 영상 표면, 비동기 열기·상태, 재생·일시정지·탐색·볼륨·음소거, 오디오 전용 |
| WebSocket | `net/websocket_client.h` | Windows WinHTTP, Android 기본 Socket/SSLSocket, macOS·iOS NSURLSession, ws/wss, 요청 헤더·subprotocol, 텍스트·바이너리, 조각 재조립, ping/pong, 닫기·종료 |

## 도킹과 페이지의 상태

`dock_layout`과 페이지 offset은 앱의 logic thread가 소유한다. 액션에서 상태를 직접 바꾸지 않는다.

```cpp
config.change = [](luil::dock_command command) {
    return luil::make_app_action(std::move(command));
};
// logic_driver::handle에서:
(void)luil::apply_dock_command(layout, command);
```

도킹 node의 key와 panel key는 각각 layout 안에서 유일해야 한다. 분할은 자식 둘,
탭 그룹은 자식 없이 panel 목록을 가진다. `valid_dock_layout`은 중복·잘못된 구조를 거절한다.
`apply_dock_command`는 사본에서 이동한 뒤 검증해 반영하므로 잘못된 목적지 때문에 panel이 사라지지 않는다.
`content` factory는 선택된 panel만 짓는다. 편집 초안은 factory 밖 앱 상태로 보존한다.

떠 있는 패널은 같은 표면 안에서 clip된다. 탭을 다른 그룹에 놓으면 붙고, 받는 대상이 없는 자리(dock 바깥, 분할 손잡이 띠)에
놓으면 그 자리에 새로 뜬다. 그룹들이 dock의 자리를 모두 덮으므로 dock이 창을 채우면 그런 자리는 좁다. 떠 있는 패널을
옮기는 길은 탭 끌기가 아니라 아래의 머리 요소다.
떼어 낸 묶음의 크기는 360×240(논리 픽셀)이고 dock의 자리보다 크지 않다. 배치는 보이는 크기만 dock 안으로 들이므로,
더 크게 실으면 앱이 저장한 크기가 화면과 갈라진다.
별도의 OS 창을 만들려는 앱은 `dock_command::release`의 화면 좌표를 읽고 기존 다중 창 경로로 처리한다.
기본 helper는 OS 창을 만들지 않는다. `reposition`·`raise`·`resize_floating`은 앱이 자체 명령에 연결할 수도 있다.

### 떠 있는 패널의 머리 요소

라이브러리는 떠 있는 패널에 제목줄·크기 손잡이·닫기를 그리지 않는다. 모양은 앱의 것이라서다. 대신
`dock_config::floating_header`가 떠 있는 묶음마다 그 위에 앱의 요소를 세울 자리를 낸다. 높이는
`floating_header_height`이고, 비면 스타일의 `controls.header_height`다.

```cpp
config.floating_header = [](const luil::dock_floating_context& context) -> std::unique_ptr<luil::ui_element> {
    // title_bar는 앱의 요소다. 끌기 손잡이에서 context.move를 부른다.
    return std::make_unique<title_bar>(context.group.key, context.move, context.resize);
};
```

- 옮기기와 크기 바꾸기는 `context.move`·`context.resize`에 끈 만큼(tree의 물리 픽셀)을 넘겨 메시지를 만든다.
  배율은 앱이 알 필요가 없고, dock의 크기가 `dock_command::area`에 실린다. `apply_dock_command`는 지금 보이는 자리에서
  셈해 그 안으로 다듬으므로, 가장자리 너머로 끌어도 저장한 자리가 화면과 갈라지지 않는다. 변화량을 지금 배치에 더하는
  것이라 새 frame 앞에 이동이 여러 번 와도 누락되지 않는다.
- `area` 없이 앱이 직접 지은 `reposition`은 더하기만 한다. 배치는 보이는 자리만 dock 안으로 들인다.
- `resize_floating`의 `bounds`는 네 값이 모두 변화량이라 어느 가장자리든 끌 수 있다. 폭과 높이는 `minimum_pane`
  (0 이하면 `dock_floating_minimum`)보다 작아지지 않는다. 분할의 비율을 바꾸는 `resize`와는 다른 명령이다.
- 닫기는 도킹 명령이 아니다. 앱이 `dock_layout::floating`에서 그 항목을 지운다. 저장하지 않은 내용을 물을지는 앱이 안다.
- 손잡이는 `pointer_drag_target::follows_pointer`를 켜고, id는 `context.group.key`로 짓는다. 손잡이가 끄는 대로 옮겨 가고
  앞으로 올라오며 차례가 바뀌어도 끌기가 이어지는 근거다.
- 끌기만 두면 키보드로는 옮길 수도 키울 수도 없다. 손잡이에 Tab 자리(`set_tab_stop`)와 접근 이름을 주고, 초점이 있을 때의
  화살표 키(`set_focused_key_handler`)에서 정해 둔 걸음으로 `context.move`·`context.resize`를 부른다. 예제의 제목줄이 그 본보기다.
- 머리 위의 누름과 놓기는 아래 묶음으로 새지 않는다. 그 위에 놓은 탭은 붙지도 새로 뜨지도 않는다.
- `floating_header`를 준 dock에서 탭을 떼어 내면 `detach` 명령의 `bounds.y`는 머리 높이(`floating_header_height`, 0
  이하면 스타일의 `controls.header_height`)만큼 위에서 시작한다. 머리 아래의 탭이 놓은 자리에 서게 하려는 것이다. 새
  묶음은 떼어 내기 전에는 없어 factory에 미리 물을 수 없으므로, factory가 그 묶음에 `nullptr`를 돌려주어도 올림은 같다.


페이지 offset의 단위는 페이지다. `1.25`는 두 번째 장에서 다음 장으로 1/4만큼 간 자리다.

```cpp
pager_config.change = [](luil::pager_command command) {
    return luil::make_app_action(command);
};
// logic_driver::handle에서 현재 상태에 적용한다:
offset = luil::apply_pager_command(offset, page_count, command);
```

이동 메시지는 변화량이라 새 frame 앞에 이동이 여러 번 와도 누락되지 않는다.
pager는 창에 조금도 걸치지 않는 쪽을 배치하되 숨긴다. 자르기만 하면 그 쪽의 단추·입력 칸이 Tab 순서와 접근 tree에
남아, 초점이 보이지 않는 자리에 서고 거기서 Enter가 실행된다. 넘기는 중에 걸쳐 보이는 두 쪽은 모두 남는다.
손을 떼면 일반 스크롤 관성 대신 `scroll_source::settle`을 한 번 부른다.
속도의 0.18초 투영을 최대 한 페이지로 제한한 뒤 가장 가까운 페이지로 정착한다.
정착은 즉시 반영한다. 부드럽게 이어 붙이는 애니메이션은 앱이 기존 transition을 연결할 수 있다.
기존 스크롤은 settle을 비워 지금의 관성을 유지한다.

## 시·분과 합자

시·분 칸은 `time_picker_hour`, `time_picker_minute` kind와 config의 owner에 `/hour`·`/minute`을 붙인 owner를 쓴다.
칸 안의 스핀 단추가 칸의 owner로 id를 지으므로, 두 칸이 같은 owner면 단추 id가 겹쳐 보조 기술 tree에서 분의 단추가 사라진다.
`interaction_policy::text_target_of`에 두 kind를 등록하고 타자·붙여넣기·IME를 기존
`apply_text_edit`와 `make_text_input_view`로 잇는다. 스핀 변경도 초안 전체를 바꾸는 메시지다.
`read_time_picker`가 범위를 판정하며, 12 AM은 0시, 12 PM은 12시로 읽는다.
잠글 때는 배치 전에 선택기에 `set_enabled(false)`를 건다. 선택기가 배치하며 시·분 칸과 스핀·오전·오후 단추에 전해
초점·누름·타자를 함께 막는다. 비활성은 저절로 번지지 않아 조립하는 element가 전한다.

GDEF는 모양 잡기가 켜진 경로에서 최종 glyph의 face로 읽는다.
합자 하나가 glyph 하나와 대응하고 글자소 내부 경계 수와 caret 수가 맞을 때만 쓴다.
Format 1과 device offset이 없는 Format 3의 design-unit 좌표를 실제 글꼴 크기·가로 배율로 옮긴다.
RTL은 시각 좌표와 문서 경계를 역순으로 대응한다. 잘못된 offset·표 크기는 읽지 않는다.
Format 2의 윤곽 점, device/variation 보정, 누락·손상된 표, 맞지 않는 개수는 기존 균등 분할로 돌아가며
내부 경계가 근사라는 표시를 유지한다. 이 형식들은 해석하지 않는다.

## Windows 미디어 연결

운영체제 코덱을 쓰므로 별도 미디어 의존성을 받지 않는다. CMake는 Windows에 `mfplay`, `mfuuid`, `propsys`를 잇는다.
Android 재생 백엔드는 없다. `parent_window == nullptr`면 오디오 전용이다.
macOS는 같은 헤더와 훅을 AVFoundation으로 세운다. `parent_window`는 `NSWindow*`이고 UI thread는 메인 thread다 ([동영상 재생의 macOS](video-playback-design.md#macos)).

미디어 객체와 HWND는 UI thread에 둔다. 영상 장을 tree에 싣는 `video_frame_player`는 논리 스레드의 것이며 thread·생성·오류 방식이 다르다 ([두 재생기의 계약](video-playback-design.md#두-재생기의-계약)).
`window_delegate`의 다음 훅으로 `run_application_window`에도 연결할 수 있다.

- `on_native_window_created(host, window)`: `on_started` 앞에 주 창 HWND를 받는다.
- `on_native_frame(host, frame)`: 읽기 전용 tree에서 video slot을 찾아 네이티브 표면의 자리를 맞춘다.
- `on_native_window_destroying(host)`: 모든 종료 경로에서 host shutdown 앞에 callback과 표면을 끝낸다.

```cpp
// on_native_window_created:
luil::win32::media_player_config config {};
config.parent_window = window;
config.deliver = [&host](luil::win32::media_event event) {
    host.post_app_message_holding(luil::app_message { std::move(event) }, {});
};
player = luil::win32::media_player::create(std::move(config), error);
if (player != nullptr)
    (void)player->open(source, error);

// on_native_frame: video_id는 앱이 video_element에 준 안정적인 id다.
const auto* slot = frame.tree != nullptr ? frame.tree->find(video_id) : nullptr;
if (player != nullptr)
    player->set_video_bounds(slot != nullptr ? slot->bounds() : luil::rect_f {}, slot != nullptr);

// on_native_window_destroying:
player.reset();
```

버튼의 액션은 `app_ui_command`를 반환하고 delegate의 `execute_app_ui_command`에서
`play`, `pause`, `rewind`, `seek`, `volume`을 호출한다. `snapshot`으로 진행 위치를 읽을 수 있다.
`deliver`는 MF worker에서 오므로 UI/logic 상태를 직접 고치거나 여기서 player를 없애지 않는다.
같은 UI thread에서 stop한 뒤에는 배달하지 않는다. 원본을 연달아 열면 이전 원본의 열기 완료와
늦게 온 재생·일시정지·정지·끝 사건은 버린다. 매체 항목이 자기를 연 번호를 들고 있어 사건마다 마지막 `open`의 번호와 견준다.

영상은 Skia 합성 텍스처가 아닌 네이티브 자식 창이다. 회전·둥근 clip·부분 scroll clip을 지원하지 않는다.
팝업·인앱 modal에 가려져야 할 때 앱이 `set_video_bounds(..., false)`로 감춘다.
자막·DRM·녹화는 지원하지 않는다. 열 수 있는 형식은 설치된 코덱이 정한다.

## WebSocket 연결

HTTP처럼 배출구 하나에서 불변 값을 앱 메시지로 옮긴다. 연결 하나에 client 하나이고 자동 재접속은 하지 않는다.

```cpp
luil::net::websocket_client_config config {};
config.deliver = [&host](luil::net::websocket_event event) {
    host.post_app_message_holding(luil::app_message { std::move(event) }, {});
};
auto client = luil::net::websocket_client::create(
    { .url = u8"wss://example.com/socket" }, std::move(config), error);
```

`opened` 뒤부터 `send_text`·`send_binary`를 받는다. `false`면 큐 상한·연결 상태 때문에 받아들이지 않은 것이다.
기본 메시지와 대기 바이트 상한은 각각 8 MiB, 대기 개수는 64다. 메시지 상한의 허용 최댓값은 64 MiB다.
상한을 넘는 메시지를 받으면 배달하지 않고 연결을 끊는다. 네 플랫폼 모두 `closed`의 `error.kind`가 `body_too_large`다.
UTF-8, close code/길이, Android frame 길이·mask·continuation·control 규칙을 확인한다.
상대가 규칙을 어긴 frame이나 UTF-8이 아닌 텍스트를 보내면 배달하지 않고 끊으며 `closed`의 `error.kind`가 `system_error`다. macOS·iOS의
`NSURLSessionWebSocketTask`는 둘을 가르지 않고 상대에게 1002를 보낸다. `close_code`는 1006이고 `error.message`가 둘 가운데 하나라고 적는다.
Windows는 WinHTTP가 framing과 ping/pong을 맡고 Android는 Java 전송부가 맡는다. macOS·iOS는 `NSURLSessionWebSocketTask`가 조각 재조립과 ping/pong을 맡는다.
Windows의 TLS 하한, proxy 대체, cookie·통합 인증 규칙은 HTTP client와 같다 ([HTTP client](http-client-design.md#tls와-trust-boundary)).
macOS·iOS도 HTTP client처럼 NTLM·Negotiate 요구를 기본으로 거절한다. 그런 요구만 하는 서버와는 열리지 않는다.
기본은 시스템 proxy를 따른다. `websocket_request::use_system_proxy`를 거짓으로 두면 곧바로 잇는다. 되돌이 주소나 proxy가 없는 망에서는 거짓으로 둔다.

- Windows는 session과 요청 handle에 직접 연결을 지정한다. 기본값에서는 연결 직후의 `stop`이나 소멸이 WinHTTP의 proxy 찾기와
  겹치면 드물게 프로세스가 끝날 수 있다 ([까닭](http-client-design.md#정지와-파괴)).
- macOS·iOS는 세션 설정의 proxy 사전을 비운다.
- Android는 이 값을 읽지 않는다. 시스템의 HTTP proxy를 보지 않고 늘 곧바로 잇는다.

Android는 앱의 평문 통신 정책을 지키고 TLS의 신뢰 사슬·호스트 이름을 검사한다. TLS는 1.2와 1.3만 켠다. 그보다 낮은 판만 말하는 서버와는 열리지 않는다.
URL은 ASCII escape한 ws/wss 주소이며 URL 자격 증명·재지정·압축 확장은 지원하지 않는다.
upgrade의 3xx는 거절된 답이다. 앱이 적은 헤더(토큰 같은 것)가 앱이 지정하지 않은 서버로 나가지 않는다.

인증 헤더나 subprotocol을 요구하는 서버에는 요청에 둘을 적는다.

```cpp
luil::net::websocket_request request {};
request.url = u8"wss://example.com/socket";
request.headers = { { u8"Authorization", u8"Bearer " + token } };
request.subprotocols = { u8"chat.v2", u8"chat.v1" };
```

- 검사는 플랫폼 밖의 한 자리(`net/http_request_rules.h`)가 `create`에서 한다. 어긴 요청은 선을 건드리기 전에 실패하고,
  세 전송은 검사를 지난 헤더를 그대로 싣는다. 다만 macOS·iOS의 NSURLRequest는 `Authorization`을 예약 헤더로 두어, 앱이 적은
  값이 그대로 나가는 것을 보장하지 않는다. 헤더를 적는 다른 공식 길이 없어 전송은 그래도 요청에 적는다.
- 헤더 이름은 RFC 9110의 token, 값은 보이는 ASCII와 공백·탭만이다. ASCII 밖의 글자는 전송마다 옮기는 법이 달라 받지
  않는다. 그런 값은 앱이 서버와 약속한 방식(percent·Base64 같은 것)으로 적는다.
- `Host`·`Upgrade`·`Connection`·`Content-Length`·`Transfer-Encoding`·`Sec-WebSocket-*`는 핸드셰이크와 메시지 틀을
  정하는 것이라 넣지 못한다. 조용히 버리지 않고 거절해, 실리지 않은 것을 앱이 모르는 일이 없게 한다.
- 같은 이름의 헤더는 뒤의 것이 앞의 것을 갈아 끼운다. `User-Agent`를 적으면 전송의 기본값을 갈아 끼운다.
- 값은 비어도 된다. 빈 값도 값이라 앞의 것이나 기본값을 갈아 끼우고, 이름만 있는 줄로 나간다. 헤더를 지우라는 뜻이 아니다.
- 서버가 고른 subprotocol은 `opened` 이벤트의 `subprotocol`이다. 아무것도 고르지 않아도 연결은 열리므로, 꼭 필요한 앱은
  그 값을 보고 닫는다. 청하지 않은 것을 고르면 `cannot_connect`로 끝난다.

`close`는 닫기 frame을 예약하고, 전송에 성공한 뒤 기본 3초 동안 상대 응답을 기다린다. 앞선 송신이 막혀 있으면 닫기는 그 뒤에
서고 시한도 아직 재지 않는다. 그런 연결을 반드시 끝내려면 `stop`을 부른다.
상대 Close가 먼저 오면 대기 중인 데이터와 예약된 로컬 Close를 버리고, 진행 중인 송신이 끝난 뒤 상대에게 한 번 응답한다.
로컬 Close를 이미 보냈으면 그 frame으로 교환을 마친다. 상대 Close가 도착할 때 이미 진행 중이던 송신은 같은 마감 시간까지
기다린다. 마감 시간을 넘기거나 닫기 frame 전송이 실패하면 비정상 종료 코드 1006과 오류를 전달한다.
열지 못한 연결의 `closed`가 싣는 `error.kind`는 네 플랫폼이 같다. 서버가 101이 아닌 답을 하거나 청하지 않은 subprotocol을 고르면
`cannot_connect`, 연결 시한을 넘기면 `timed_out`이고, TLS 실패를 비롯한 그 밖의 전송 실패는 `system_error`다.
101이 아닌 답이라도 상태 줄이나 헤더가 플랫폼의 한도를 넘으면 `system_error`로 올 수 있다.
`system_error`의 까닭은 Windows는 `native_error`의 WinHTTP 코드가, macOS·iOS는 `native_error`와 `message`의 NSError 코드가,
Android는 `message`에 실린 Java 예외의 클래스 이름과 글이 말한다.
`stop`은 소켓을 끊고 reader/writer를 join한다. 돌아온 뒤 callback은 없다.
callback 안에서 stop/소멸하면 자기 reader를 join하므로 금지다.
앱은 worker 종료 단계에서 client를 끝내고 host보다 먼저 배출구를 놓는다.

Android 전송부의 `connect_timeout`은 이름 해석, TCP 연결, TLS, upgrade 답까지를 합친 시한이다.
macOS·iOS 전송부도 여는 것 전체를 이 시간 안에서 기다린다. Windows는 WinHTTP의 단계별 시한에 각각 이 값을 걸어 합친 값이
아니다. 어느 플랫폼에서나 넘기면 `timed_out`이다.

- 이름 해석은 시한도 끊는 길도 없는 호출이라 따로 선 thread에 맡긴다. 그래서 해석이 길어져도 시한과 `stop`이 제때 듣는다.
- 해석한 주소는 차례로 시도하고, 남은 시간을 남은 주소 수로 나눠 준다. 답 없는 앞 주소가 뒤 주소의 몫까지 쓰지 않는다.
  다음 주소를 시도하는 것은 TCP 연결 실패뿐이다. TLS나 upgrade가 실패하면 뒤 주소를 보지 않고 끝낸다.
- upgrade 답을 조금씩 보내는 서버는 읽을 때마다 재는 시한을 늘 새로 받으므로, 합친 시한을 따로 재고 넘으면 socket을 닫는다.

경로가 FIN·RST 없이 사라진 연결은 읽기만 해서는 알 수 없어 keepalive를 둔다. Android 전송부는 30초 동안 받는 것이 없으면
ping을 보내고, 다시 30초 안에 아무것도 오지 않으면 `closed`를 1006과 `timed_out`으로 전달한다. 앞선 송신에 막혀 ping을
보내지 못할 때는 그 송신이 30초 동안 나아가지 않으면 끊긴 것으로 보며, 이때는 `timed_out` 대신 실패한 송신의 오류가 올 수
있다. 앱이 받은 것을 처리하느라 전송부가 읽지 않는 시간은 세지 않는다. 주기는 정해진 값이다. Windows는 WinHTTP의 keepalive에
맡긴다.

Windows는 송신에 한도를 두지 않는다. 상대가 살아 있으면서 읽지 않으면 TCP 버퍼가 찬 뒤의 송신은 끝나지 않는다. WinHTTP는 보낸 양을
알려 주지 않아, 느린 선에서 나아가는 큰 메시지와 막힌 송신을 가를 수 없다.

macOS·iOS 전송부도 같은 값으로 ping을 보내고 같은 1006과 `timed_out`으로 끝낸다. 타이머를 따로 두지 않고 받기를 기다리는
thread가 침묵을 재므로 닫힌 뒤에 도는 것이 없다 ([`websocket_keepalive.h`](../src/net/macos/websocket_keepalive.h)). 다른 점은
둘이다.

- 보내는 중인 메시지가 있으면 ping을 미룬다. 그 메시지가 나아가지 않는 연결은 TCP가 스스로 끊을 때까지 기다린다.
  상대가 살아 있으면서 읽지 않기만 하면 TCP도 끊지 않으므로 Windows처럼 한도가 없다.
- 시스템은 메시지가 다 모여야 받기를 끝내고, 그 사이에 task가 세는 받은 바이트도 늘지 않는다. 그래서 큰 메시지가
  들어오는 동안의 침묵은 pong만 깬다. 메시지가 frame 하나로 오거나 서버가 조각 사이에 pong을 끼우지 않으면 pong은 그
  메시지 뒤에 서고, 침묵을 재기 시작한 때(받기를 기다리기 시작했거나 마지막 pong이 온 때)부터 60초 안에 다 오지 않는
  메시지에서는 살아 있는 연결도 `closed`가 1006과 `timed_out`으로 온다. 이 60초에는 메시지 앞의 조용한 시간도 들어, 30초
  넘게 걸려 오는 메시지부터 끊길 수 있다. 조각 사이에 pong을 끼우는 서버와의 연결은 이어진다.

Android 전송부의 ping은 송신 버퍼에 쌓인 데이터 뒤에 선다. 그래서 느린 uplink에서는 서버가 아무것도 보내지 않는 동안
살아 있는 연결도 끊길 수 있다.

Android 소비자는 다음 둘을 APK에 포함해야 한다. 예제 Gradle은 Java source 폴더를 이미 포함한다.

```kotlin
android.sourceSets.getByName("main").java.srcDir("<luil>/src/android/java")
// minify를 켠 앱:
android.defaultConfig.proguardFiles("<luil>/src/android/java/luil-websocket.pro")
```

인터넷 권한과 wss 신뢰 설정은 앱의 기존 네트워크 구성이다. 새 Java 라이브러리 의존성은 없다.

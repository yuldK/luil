# HTTP client

`luil::net::http_client`는 admission 제한, 명시적 취소, heartbeat scheduling, response body 분류와 eager parsing을 제공하는 비동기 HTTP client다. 전송은 플랫폼마다 다르다. Windows는 WinHTTP([`net/winhttp`](../src/net/winhttp)), Android는 `HttpURLConnection`([아래](#android-백엔드)), macOS·iOS는 `NSURLSession`([`macos_http_client.mm`](../src/net/macos/macos_http_client.mm))이다. 전용 processing thread 하나를 소유하므로 network callback은 짧게 끝나며 JSON, text, image 처리가 UI 또는 logic thread에서 실행되지 않는다.

공개 API는 [`include/luil/net/http_client.h`](../include/luil/net/http_client.h), [`include/luil/net/http_message.h`](../include/luil/net/http_message.h), [`include/luil/net/http_body.h`](../include/luil/net/http_body.h), [`include/luil/net/http_media_type.h`](../include/luil/net/http_media_type.h)에 나뉘어 있다.

## Client 생성

```cpp
luil::net::http_client_config config {};
config.deliver = [&host](luil::net::http_response response) {
    host.post_app_message_holding(luil::app_message { fetch_finished { std::move(response) } }, {});
};

std::u8string error;
auto client = luil::net::http_client::create(std::move(config), error);
```

`create`는 플랫폼 전송을 준비하고(Windows는 WinHTTP session을 연다) processing thread를 시작한다. 실패하면 `nullptr`을 반환하고 `error`에 진단을 기록한다. 성공 시 `error`는 변경하지 않는다. 일반적으로 application당 client 하나면 충분하며 connection은 host, port, security mode별로 내부 cache된다.

`http_client_config`는 다음을 설정한다.

- 유일한 response callback인 `deliver`
- 기본값이 `luil`인 `user_agent`
- system proxy 사용 여부
- 기본이 꺼짐인 `use_integrated_authentication` ([아래](#앱이-적지-않은-것은-나가지-않는다))
- 동시에 전송 중인 요청 수를 제한하는 `max_in_flight`(기본 32)
- accepted ticket 중 delivery가 끝나지 않은 수를 제한하는 `max_pending_responses`(기본 128)
- text transcoder override
- 기본 1초인 제한된 `stop_budget`

모든 공개 method는 thread-safe다. `stop()`만 blocking한다. `deliver`는 `stop()`이 join하는 thread에서 실행되므로 callback 안에서 `stop()`을 호출하면 안 된다.

## Request 전송과 backpressure

`http_request`는 client가 복사하는 value다. 절대 `http` 또는 `https` URL, method enum(목록 밖은 확장 메서드 이름), header, 선택적 body와 content type, parsing option, body 제한, redirect policy, decompression 설정, timeout을 포함한다.

```cpp
luil::net::http_request request {};
request.url = u8"https://example.test/api/items";
request.method = luil::net::http_method::post;
request.content_type = u8"application/json";
request.body = luil::net::http_text_body(u8R"({"name":"sample"})");
request.total_timeout = std::chrono::seconds { 20 };

std::u8string error;
luil::net::http_ticket ticket = client->send(std::move(request), error);
```

0이 아닌 ticket은 request가 accepted되었으며 shutdown이 delivery를 이미 비활성화하지 않았다면 정확히 하나의 response가 `deliver`에 제공된다는 뜻이다. 0은 synchronous admission 실패이며 이후 response가 없다. 잘못된 URL, scheme, method 이름, header, 정지된 client, active transport 포화, pending response 포화가 이에 해당한다. Acceptance 이전 실패는 `send`가 반환하고, 이후 완료와 transport 실패는 `http_response::error`로 전달한다.

`max_in_flight`는 숨은 queue를 만들지 않는다. Active handle 제한을 넘는 send는 즉시 거부된다. `max_pending_responses`는 accepted one-shot request 또는 heartbeat 전체마다 최종 delivery가 반환될 때까지 slot을 예약한다. 느린 `deliver`는 완료 값을 무제한 쌓는 대신 새 admission에 backpressure를 건다. Idle heartbeat도 미래의 최종 response를 약속하므로 slot을 유지한다.

`in_flight()`는 accepted되었지만 아직 delivery가 끝나지 않은 request를 보고한다. Heartbeat에서는 현재 active round만 센다. Parsing 중이거나 `deliver` 안에 있는 response도 포함하며 callback 반환 뒤에 감소한다.

## Method, header, upload body

GET, HEAD, POST, PUT, PATCH, DELETE(`http_method::remove`), OPTIONS를 지원한다. `http_method_name`은 wire format 이름을 반환한다.

### 확장 메서드

목록 밖의 메서드(WebDAV의 PROPFIND·MKCOL·MOVE·COPY·LOCK, REPORT 같은 것)는 `http_method::extension`과 `method_name`으로 보낸다. 기존 값과 동작은 그대로다.

```cpp
luil::net::http_request request {};
request.url = u8"https://dav.example.test/files/";
request.method = luil::net::http_method::extension;
request.method_name = u8"PROPFIND";
request.headers.push_back({ u8"Depth", u8"1" });
request.content_type = u8"application/xml; charset=utf-8";
request.body = luil::net::http_text_body(u8R"(<d:propfind xmlns:d="DAV:"><d:allprop/></d:propfind>)");
```

- **이름은 RFC 9110의 token이다** (`is_http_token`, 영문자·숫자와 ``!#$%&'*+-.^_`|~``). 대소문자를 그대로 선에 싣는다 — 메서드 이름은 대소문자를 가린다. 공백·줄바꿈·괄호·쉼표·비ASCII가 있으면 요청 전체를 `invalid_method`로 거절하고 선을 건드리지 않는다. `send`는 0 ticket과 진단을, heartbeat는 같은 거절을 낸다. `invalid_method`는 heartbeat를 멈추는 영구 오류다.
- **한 가지를 두 길로 적지 않는다.** `method_name`은 `extension`일 때만 쓴다. `extension`이 아닌데 이름이 있거나, 표준 동사(GET·HEAD·POST·PUT·PATCH·DELETE·OPTIONS)를 이름으로 적으면 거절한다 — 두 길이 서면 몸·재지정 규칙이 갈린다. CONNECT는 전송(proxy 터널)의 몫이라 받지 않는다.
- **헤더와 몸은 막지 않는다.** `Depth`·`Destination`·`Overwrite`·`If`·`Lock-Token`은 모두 token 이름이라 지금 규칙을 지난다. 몸(PROPFIND의 XML)과 Content-Type도 다른 메서드와 같다. 다른 출처로 옮기는 재지정에서도 `Depth`는 남긴다 — 빠지면 PROPFIND가 무한 깊이로 바뀌는, `Range`처럼 요청의 뜻을 정하는 헤더다.
- **207 Multi-Status는 다른 2xx와 같다.** `ok()`가 참이고, XML 몸은 글로 풀린다.

Header 이름은 유효한 HTTP token character만 포함해야 한다. 이름이나 값에 CR, LF, NUL이 있거나 header text가 올바른 UTF-8이 아니면 network 동작 전에 거부한다. User header는 같은 이름의 기존 값을 대체한다.

Body가 있으면 `content_type`이 `Content-Type` header가 된다. 비어 있으면 명시된 `Content-Type`을 유지하고, 그것도 없으면 `application/octet-stream`을 쓴다. 기본값을 더할지는 그 이름의 줄이 있는지로 가르고 값으로 가르지 않는다. 빈 값으로 적은 `Content-Type`·`Accept-Encoding`도 앱이 적은 줄이라 덮지 않는다. Windows에서 압축을 풀 때의 `Accept-Encoding`은 예외다 (아래 `decompress` 문단). `Host`와 `Content-Length`는 전송이 URL과 body에서 채우는 것이라, User header에 적으면(대소문자를 가리지 않는다) `invalid_header`로 거절하고 network에 닿지 않는다. 앱의 줄을 그대로 실으면 backend마다 어느 값이 나갈지 갈리고 틀린 길이가 요청 경계를 흐리며, 조용히 버리면 앱이 알 길이 없어서다. `Transfer-Encoding`도 같은 방식으로 거절한다. 몸은 `body`의 바이트 그대로 나가는데, 이 줄은 덩어리로 감쌌다고 말하고 길이 줄까지 밀어내 서버가 요청의 끝을 잃는다. WinHTTP의 `DWORD` 길이 범위를 넘는 upload body는 전송 전에 거부한다.

## Timeout과 redirect

Connect, send, receive timeout은 각 단계의 inactivity를 제한한다. `receive_timeout`은 전체 request 제한이 아니라 수신 조각 사이의 간격 제한이다. 시작부터 body 완료까지의 경과 시간은 `total_timeout`이 제한하며, 계속 소량의 byte를 보내는 server를 멈출 수 있는 유일한 설정이다. 0이면 total deadline을 끈다.

구간을 재는 자리는 백엔드마다 다르다.

- **Windows**는 연결과 받기를 WinHTTP의 구간 시한에 맡기고, 몸 보내기는 engine이 잰다. `WinHttpSendRequest`에 몸을 통째로 넘기면 WinHTTP가 답이 오기 시작할 때까지 완료를 알리지 않고 그 시간을 받기 시한으로 재기 때문이다. 그러면 멈춘 upload가 `send_timeout`에 걸리지 않고, 느리지만 나아가는 upload가 `receive_timeout`에 끊긴다. 그래서 64 KiB가 넘는 몸은 헤더만 먼저 보내고 `WinHttpWriteData`로 16 KiB씩 쓴다. 쓰기가 끝날 때마다 시계를 다시 세우고, 상한만큼 진척이 없으면 processing thread가 `timed_out`으로 끊는다. 마지막 조각까지 넘긴 뒤가 받기 구간이다. 64 KiB까지의 몸은 송신 버퍼에 곧바로 들어가므로 통째로 넘기고 받기 시한이 잰다. WinHTTP의 시한은 눈금이 거칠어 설정한 값보다 몇 초 늦게 끊을 수 있다.
  - 통합 인증을 켠 client에서 서버가 협상을 청하면 WinHTTP는 나눠 쓴 몸을 다시 보내 주지 못한다 (`ERROR_WINHTTP_RESEND_REQUEST`). engine이 요청과 몸을 처음부터 다시 보내며, 횟수에 상한이 있다.
  - 답은 몸을 다 쓴 뒤에 읽는다. 그래서 서버가 413 같은 답을 보낸 뒤 연결을 둔 채 읽기만 멈추면 그 답을 놓치고 `send_timeout` 뒤에 `timed_out`이 올 수 있다. 끊긴 쓰기 뒤에는 WinHTTP가 이미 도착한 답도 내주지 않고, 끝나지 않은 쓰기 위에서 답을 읽는 것은 WinHTTP가 약속한 쓰임이 아니어서 되찾는 길을 두지 않는다.
- **Android**는 플랫폼의 연결·읽기 시한을 쓰고 보내기만 engine이 잰다 ([Android 백엔드](#android-백엔드)). 플랫폼의 연결 시한은 주소 하나를 시도하는 상한이라 이름 풀이와 TLS 핸드셰이크에는 걸리지 않으며, 그것까지 묶는 것은 `total_timeout`이다. Engine이 연결 전체를 `connect_timeout` 하나로 재지 않는 것은, 첫 주소가 답하지 않는 host에서 다음 주소를 시도할 시간이 남지 않기 때문이다.
  - 답은 Windows처럼 몸을 다 쓰고 닫은 뒤에 읽고, 쓰기가 실패하면 읽지 않는다. 읽기만 멈추는 서버의 이른 답은 Windows처럼 `timed_out`이 될 수 있다.
- **macOS·iOS**의 `NSURLSession`은 구간 시한이 하나뿐이라 engine이 잰다. 몸의 첫 조각이 나가기까지가 연결, 조각이 나갈 때마다 다시 서는 것이 보내기, 몸을 다 보냈거나 답이 오기 시작한 뒤가 받기다. 몸 없는 요청은 연결이 선 때를 알려 주는 callback이 없어 첫 답까지를 `connect_timeout`과 `receive_timeout`의 합으로 본다. 둘 중 하나만 걸면 따로였다면 허락했을 요청이 끊기기 때문이다. `timeoutInterval`에는 셋의 합을 뒷받침으로 건다.

서버가 몸을 다 읽지 않은 채 413 같은 답을 보내고 연결을 끊으면, 큰 몸에서는 그 답 대신 `connection_lost`가 올 수 있다. 몸을 보내다 끊긴 연결에서 이미 도착한 답이 남는지는 플랫폼의 전송이 정하며 백엔드는 되찾지 않는다. 서버가 몸의 나머지를 읽어 버리면 답이 그대로 온다.

Total deadline은 단일 processing thread가 검사하므로 긴 parsing이나 다른 callback이 관측을 조금 늦출 수 있다. 이는 실시간 interrupt가 아니라 deadline policy다.

Body 없는 request는 기본적으로 `max_redirects`까지 redirect를 따른다. HTTPS에서 HTTP로의 downgrade는 따르지 않는다. 계약은 그 한 걸음을 `none`과 같이 다루는 것이다. 3xx가 답이고 `Location`에 `http` 주소가 남으며 `error`가 아니다. 서버의 답은 온전히 왔고 무엇을 할지는 앱이 정한다. Android와 macOS·iOS backend는 직접 판정하고, Windows backend는 이 판정을 WinHTTP의 `WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP`에 맡긴다. WinHTTP는 그 3xx를 재지정 알림이나 오류 없이 보통의 답으로 넘긴다. `http`·`https`가 아닌 곳으로 가는 재지정도 따라가지 않으며 그 3xx가 답이다. Windows에서는 WinHTTP가 이 걸음을 `ERROR_WINHTTP_REDIRECT_FAILED`로 끝내므로 받은 상태 줄과 헤더를 답으로 잡고, 몸은 읽을 수 없어 비어 있다. 같은 오류라도 따라갈 수 있는 곳에서 난 것은 오류로 남는다 (`refused_redirect_is_answer`). `http_redirect_policy::none`은 `Location` header를 포함한 3xx response를 반환한다.

갈 곳이 없는 3xx, 곧 `Location`이 없거나 빈 301·302·303·307·308도 오류가 아니라 그 3xx가 답이고 `max_redirects`에 세지 않는다. 서버의 답은 온전히 왔고 횟수를 넘긴 것도 아니기 때문이다. Windows에서는 WinHTTP가 이 걸음도 `ERROR_WINHTTP_REDIRECT_FAILED`로 끝내 몸이 비어 있다. 반대로 따라갈 걸음의 `Location`이 갈 곳을 적었지만 호스트가 없거나 포트가 틀려 읽을 수 없으면 `invalid_url`이다. 이때 `status_code`와 header에는 받은 3xx가 남고, 되풀이 요청은 처음부터 읽을 수 없는 URL처럼 그 회차로 끝난다. 모든 backend는 이 판정을 `redirect_location_is_unreadable` 하나로 한다.

Android와 macOS·iOS backend는 authority에 `\`가 든 URL을 `invalid_url`로 거절하고, 플랫폼의 해석기가 `\`를 남긴 `Location`은 따라가지 않는다. 해석기마다 호스트를 다르게 읽을 수 있기 때문이다 ([Android 백엔드](#android-백엔드)의 출처 판정). Windows backend는 WinHTTP의 해석을 따른다.

Upload body가 하나라도 있으면 policy와 관계없이 redirect를 따르지 않는다. WinHTTP가 redirect request에 body를 신뢰성 있게 재전송하지 못하므로 application이 3xx와 `Location`을 확인해 새 request 여부를 결정해야 한다.

따라간 재지정의 동사는 다음과 같다 (`redirected_method`, 모든 백엔드가 같다).

| 상태 | 표준 동사 | 확장 메서드 (몸 없음) |
| --- | --- | --- |
| 301·302 | POST만 GET, 나머지는 그대로 | 그대로 따라간다 |
| 303 | GET (HEAD는 그대로) | **따라가지 않는다.** 303이 답이고 `Location`이 헤더에 있다 |
| 307·308 | 그대로 | 그대로 따라간다 |

303은 다른 자원을 GET으로 다시 물으라는 뜻이라, 따라가면 PROPFIND가 조용히 GET이 되어 207 대신 엉뚱한 200이 온다. 그래서 확장 메서드는 그 걸음을 앱에 돌려준다. 몸 있는 확장 메서드는 위 규칙대로 어떤 3xx도 따라가지 않으므로, 307·308을 받으면 앱이 같은 동사와 몸으로 `Location`에 다시 보낸다 — 라이브러리가 동사를 바꾸거나 몸을 떨어뜨리는 일은 없다. Windows는 WinHTTP의 자동 재지정 알림(`WINHTTP_CALLBACK_STATUS_REDIRECT`)에서 그 303의 상태 줄과 헤더를 답으로 잡고 닫는다.

따라가지 않는 걸음은 `max_redirects`에 세지 않는다. 상한에 닿은 채 확장 메서드가 303을 만나도 `too_many_redirects`가 아니라 그 303이 답이다. 재지정을 직접 따라가는 backend는 이 차례를 [`http_engine_rules.h`](../src/net/http_engine_rules.h)의 `decide_redirect`에 맡긴다.

GET으로 다시 묻는 걸음(HEAD 밖의 303, POST의 301·302)에는 같은 출처라도 앱이 header로 단 `Content-Type`을 싣지 않는다(`redirect_drops_content_type`). Body가 없는 요청에 body의 형을 말하는 header는 뜻이 없고, WinHTTP는 이 걸음에서 그것을 떼며 끌 길이 없다. 그 밖의 header는 같은 출처에서 모두 남는다.

`decompress`는 OS가 지원할 때 WinHTTP gzip과 deflate decoding을 켠다. 자동 decompression 미지원은 request 실패가 아니다. 이것을 켠 WinHTTP는 앱이 적은 `Accept-Encoding` 뒤에도(값이 비어도) `gzip, deflate`를 덧붙인다. 적은 그대로 내보내려면 `decompress`를 끈다.

## Response 계약

`http_response`는 ticket, heartbeat sequence, `last`, status와 reason, final URL, header, parsed content type, body, transport error, network elapsed time을 가진다. `elapsed`는 body 수신 완료 시점까지이며 parsing 시간은 제외한다.

HTTP 4xx와 5xx는 transport error가 아니라 유효한 response다. `error.empty()`는 transport 성공 여부를 나타내고, `ok()`는 추가로 2xx status를 요구한다. Error status의 body도 정상적으로 parse해 server 진단을 표시할 수 있다.

Status 0은 status line을 받지 못했다는 뜻이다. Transport error는 invalid URL, unsupported scheme, invalid header, name resolution, connection, truncated connection, TLS, timeout, cancellation, redirect limit, body limit, stop, 기타 system error로 분류한다. 가능한 경우 `native_error`에 platform code를 보존한다.

Transport 실패 시 partial body는 공개하지 않는다. 일부 byte를 정상적인 짧은 response와 구분할 수 없으므로 폐기한다. 상대가 선언한 `Content-Length`보다 적게 보내고 연결을 곱게 닫아도 `connection_lost`다. WinHTTP는 그때 오류 없이 body의 끝만 알리므로 engine이 받은 byte를 길이와 견준다(`response_body_is_short`). `Transfer-Encoding`이 있거나, 길이를 읽을 수 없거나, WinHTTP가 압축을 푼 response는 견주지 않는다. 덩어리나 압축이 중간에 끊긴 것은 WinHTTP가 스스로 오류로 끝낸다. macOS·iOS의 NSURLSession은 모자란 200 response는 스스로 오류로 끝내지만 따라가지 않은 3xx는 성공으로 끝내므로 engine이 같은 함수로 견준다. 거기서는 `identity`가 아닌 `Content-Encoding`이 남은 response도 견주지 않는다. 시스템이 푼 body일 수 있다.

## Body 제한과 parsing

`max_body_bytes` 기본값은 64 MiB다. 선언된 `Content-Length`가 제한을 넘으면 읽기 전에 거부하며, 길이가 없거나 부정확하면 누적 byte로 검사한다. Decompression 시에는 WinHTTP가 제공하는 expanded byte에 제한을 적용한다. HEAD처럼 의미상 body가 없는 response는 header가 resource 길이를 나타내더라도 실패하지 않는다.

읽을 수 없는 `Content-Length`(숫자가 아님, 넘침, 서로 다른 값의 목록)는 모르는 길이다. luil은 그 까닭으로 response를 거절하지 않는다. Body의 끝은 플랫폼의 전송이 정하고 luil이 읽는 값은 미리 보는 힌트이기 때문이다. `Transfer-Encoding` 없이 길이로 body를 끊는 response에서 못 읽는 값을 어떻게 할지는 플랫폼마다 다르다. WinHTTP는 `connection_lost`로 끝내고, Android는 모르는 길이로 받는다. macOS·iOS의 NSURLSession은 값에 따라 `abc`나 `-1`은 body 없는 성공으로, 아주 큰 수는 `connection_lost`로 끝낸다. 그 둘(`abc`, 아주 큰 수)은 `Transfer-Encoding: chunked`가 있어도 `connection_lost`다.

Transport가 끝나면 delivery 전에 `decode_http_body`를 호출한다. `http_body`는 원래 response byte를 shared 형태로 항상 보존하며, shared JSON, immutable image frame 또는 shared UTF-8 text도 포함할 수 있다. Parsing 오류는 `parse_error`에 남고 `http_response::error`를 바꾸거나 선택된 kind를 bytes로 되돌리지 않는다.

분류 순서는 다음과 같다.

1. 빈 byte는 `empty`다.
2. `parse.assume_kind`가 있으면 우선한다.
3. Content type이 없거나 invalid, empty, `application/octet-stream`이면 image signature sniffing을 허용한다.
4. 그 밖에는 선언된 media type을 따른다.

JSON에는 `application/json`, `text/json`, `+json` suffix가 포함된다. 설정된 decoder가 지원하지 않는 SVG는 image type에서 제외한다. HTML은 `html_as_text`가 설정되지 않으면 charset 정보가 붙은 bytes로 남는다. 그 밖의 text, XML, JavaScript, form-urlencoded는 UTF-8 text가 된다. 알 수 없는 type은 오류 없이 bytes로 남는다.

Sniffing은 PNG, JPEG, GIF, WebP, BMP signature만 인식한다. JSON이나 text를 추측하지 않고 명확한 declared type을 덮어쓰지 않는다. 잘못된 server header를 아는 application은 `assume_kind`를 명시할 수 있다.

JSON은 byte와 nesting depth 제한을 별도로 적용한다. Text는 UTF-8과 ASCII를 직접 받고, 잘못된 UTF-8은 U+FFFD로 대체하면서 parsing warning을 기록한다. 그 밖의 charset은 `http_client_config::transcode`를 사용한다. 기본 code-page transcoder는 EUC-KR, Shift-JIS, Windows-1252, UTF-16 등을 처리한다. 모르는 charset은 byte를 보존하고 이유를 기록한다.

기본 transcoder는 깨진 바이트도 UTF-8과 같이 다룬다. 표에 없거나 잘린 바이트를 대체 문자로 바꾼 글을 주고 `parse_error`에 그 사실을 남긴다. 바이트 하나 때문에 큰 글 전체를 잃으면 화면에서 빈 응답과 구별되지 않고, 플랫폼마다 결과가 갈리면 앱이 같은 서버를 다르게 다뤄야 한다. 원본 byte는 언제나 남으므로 엄격한 판정이 필요한 앱은 `parse_error`를 보거나 자기 transcoder를 넣는다. 홀수 길이와 짝 없는 surrogate의 UTF-16은 옮기지 않는다 — 잘린 것이 온전한 답으로 보인다. 대체 문자 자체는 플랫폼의 표를 따른다 (Windows는 code page의 기본 글자, Android는 U+FFFD).

EUC-KR은 CP949, Shift-JIS는 CP932, ISO-8859-1과 그 별칭은 Windows-1252로 읽는다. Android와 macOS·iOS는 이 별칭을 [`http_engine_rules.h`](../src/net/http_engine_rules.h)의 표 하나로 보고, UTF-16도 [`http_utf16_text.h`](../src/net/http_utf16_text.h)의 변환 하나로 옮긴다. Test가 그 표와 변환을 Windows의 것과 견준다. Windows는 실패에 Win32 code를 적으므로 변환을 따로 둔다.

Image parsing은 [이미지 디코딩](image-decode-design.md)과 같은 제한과 보장을 사용한다. `parse.image.animated = false`는 thumbnail용 still frame 하나만 decode한다.

## Delivery thread

`deliver`는 client-owned processing thread에서 직렬로 실행된다. Callback은 짧게 유지하고 response를 thread-safe application channel로 옮겨야 한다. `app_host::post_app_message_holding(message, {})`가 기본 bridge다.

`post_app_message`를 쓰지 않는 까닭은 app inbox가 `reject_newest`라서다. Inbox가 가득 차면 그 함수는 메시지를 알림 없이 버린다. 받아들인 request에는 response가 정확히 하나 온다는 계약에 기대는 앱은 버려진 response를 영원히 기다린다. `post_app_message_holding`은 자리가 날 때까지 message를 들고 있다가 이 함수로 보낸 순서대로 넣는다. 둘째 인자는 함께 쥘 배경 작업 시간이라 비워 둔다. 그 대신 지켜지지 않는 것이 있다.

- 순서는 이 함수로 보낸 것끼리만 지켜진다. Inbox가 찬 동안 `post_app_message`로 보낸 message는 들고 있는 것을 앞지를 수 있다.
- 들고 있는 message에는 상한이 없다. Logic이 오래 밀리면 response가 그만큼 메모리에 쌓인다. `max_pending_responses`는 `deliver`가 돌아온 ticket을 세지 않는다.
- 종료 중에는 버린다. 받을 쪽이 없기 때문이다.

SMB, WebSocket, 동영상 재생기의 `deliver`도 같은 길을 쓴다.

Callback에서 `send`, `cancel`, `start_heartbeat`를 호출할 수 있다. Exception은 잡히며 해당 response는 폐기되므로 callback은 가능한 한 throw하지 않아야 한다. 빈 callback은 response를 조용히 폐기한다.

## Heartbeat

`start_heartbeat(request, schedule, error)`는 ticket 하나로 반복 flow를 만든다. Sequence는 1부터 시작하고 `last`는 더 이상 response가 오지 않음을 나타낸다.

`interval`은 고정 wall-clock 주기가 아니라 response delivery 뒤의 고정 휴식이다. Round는 겹치지 않으며 실제 간격은 request 시간, delivery 시간, interval의 합이다. 100 ms 미만 interval은 100 ms로 올린다. `immediate`는 첫 round를 즉시 시작할지 interval 뒤에 시작할지 정한다. `max_rounds == 0`은 cancel 또는 stop까지 반복한다.

Transport error와 HTTP error status는 recovery 관측을 위해 heartbeat를 중단하지 않는다. Cancellation, round 소진, stop, invalid URL, unsupported scheme, invalid header 같은 영구 request error가 중단 조건이다. Retry 상한이나 adaptive backoff는 application이 response를 보고 flow를 cancel한 뒤 새 schedule을 시작해 구현한다.

## 취소

`cancel(ticket)`은 모르는 ticket이나 완료된 ticket에 대해 멱등적이다. Accepted one-shot request는 정확히 하나의 `http_error_kind::cancelled` 최종 response를 낸다. Active heartbeat를 취소하면 현재 response가 cancelled이자 final이 된다. Idle heartbeat를 취소해도 새 round가 없었던 상태에서 final cancelled response를 만든다. 한 round도 시작하지 않았다면 sequence는 0이다.

`cancel_all()`은 모든 active request와 idle heartbeat에 같은 규칙을 적용한다. Worker shutdown 전에 `logic_driver::cancel()`에서 호출하면 최종 종료가 빨라진다. Cancellation race에서는 request에 처음 기록된 terminal reason만 이기며, handle을 닫은 뒤 결과 하나를 publish한다.

### WinHTTP handle을 닫는 차례

취소, 정지, 마감은 앱의 thread와 processing thread에서 오고, request handle은 보내는 thread와 WinHTTP의 callback thread가 쓴다. WinHTTP는 어떤 호출이 쓰는 중인 handle을 닫지 말고, 닫은 뒤의 값을 어느 thread에서도 다시 넘기지 말라고 정한다. 닫힌 값은 다음 request의 handle로 다시 쓰일 수 있어, 어기면 남의 request에 작업을 걸게 된다. 그래서 handle은 [`winhttp_handle`](../src/net/winhttp/winhttp_handle.h) 하나가 쥐고 다음 차례를 지킨다.

1. 결말을 먼저 적는다. 닫기가 부르는 `ERROR_WINHTTP_OPERATION_CANCELLED`가 취소, 마감, 몸 상한의 사유를 덮지 않는다.
2. 쓰는 쪽은 handle을 빌린다. 보내는 thread는 request를 꾸미기 시작할 때부터 `WinHttpSendRequest`가 돌아올 때까지, callback은 알림 하나를 다루는 동안 빌린다. 빌린 동안에는 누구도 닫지 않는다.
3. 닫기를 청한 뒤에는 새로 빌리지 못한다. 늦게 온 callback은 WinHTTP를 부르지 않고 돌아간다.
4. 빌린 쪽이 없으면 청한 thread가, 있으면 마지막으로 돌려주는 thread가 닫는다. 비동기 호출은 곧 돌아오므로 닫기는 그만큼만 늦는다.
5. 답은 `WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING`이 낸다. 그 handle의 마지막 알림이라 버퍼와 request 상태는 그때까지 산다.
6. Connection과 session handle은 request handle이 모두 닫힌 뒤 `stop()`이 닫는다.

Windows의 WebSocket 전송([`websocket_transport.cpp`](../src/net/winhttp/websocket_transport.cpp))도 같은 `winhttp_handle`을 쓴다. 전송의 열기, 받기, 보내기, 닫기는 끝날 때까지 막히는 함수지만 session은 비동기로 연다. 동기 handle에서 막힌 받기를 깨우는 길은 다른 thread가 그 handle을 닫는 것뿐인데, WinHTTP는 동기 request를 그렇게 닫지 말라고 정하고, 호출이 끝나기를 기다려 닫으면 `stop()`이 다음 메시지가 올 때까지 돌아오지 않는다.

- 작업을 거는 호출이 돌아올 때까지만 handle을 빌리고, 결말은 완료 알림에서 받는다. 그래서 `stop()`은 받기나 보내기가 막혀 있어도 곧바로 닫을 수 있다.
- 기다림은 그 작업의 완료 알림이나 `HANDLE_CLOSING`에서만 끝난다. 돌아온 뒤에는 WinHTTP가 보내는 글과 받는 버퍼를 보지 않는다.
- 요청 handle과 WebSocket handle의 `HANDLE_CLOSING`을 모두 본 뒤에 connection과 session을 닫는다.

## 정지와 파괴

`stop()`은 멱등적이며 concurrent caller 사이에서 직렬화된다. 먼저 admission을 닫고 heartbeat schedule을 제거하며 delivery를 비활성화한다. 이어 processing thread를 닫고 join하고, active WinHTTP request를 stopped로 취소하고, handle-close callback을 `stop_budget`까지 기다린 뒤 session을 닫는다.

`stop()` 반환 뒤에는 `deliver`가 다시 호출되지 않는다. Shutdown으로 종료된 request의 관측된 response는 `stopped`지만, internal channel에서 기다리던 completion은 process shutdown 중 비싼 parsing을 피하려고 폐기될 수 있다. 따라서 outstanding request마다 최종 callback을 보장하지 않는다.

WinHTTP는 request의 proxy 해석 RPC가 아직 binding 중일 때 handle이 닫히면 그 RPC를 취소하는데, 이 취소가 handle close callback 뒤에도 WinHTTP thread pool에서 이어지다 RPCRT4 안에서 접근 위반이나 `RPC_NT_INTERNAL_ERROR`(0xC0020043)로 process를 끝낼 수 있다. Session을 닫는 시점과는 관계없으며, `send` 직후의 `stop`만으로 들어간다. 같은 방식으로 handle을 닫는 `cancel`도 같은 경로에 들어갈 수 있다. `use_system_proxy`가 거짓인 client는 아래의 request별 proxy 지정으로 그 RPC 자체를 건너뛴다. WebSocket도 같다: 연결을 열자마자 멈추면 같은 경로에 들어갈 수 있고, `websocket_request::use_system_proxy`를 거짓으로 두면 피한다. 둘 다 기본값(참)에서는 그 RPC를 건너뛰지 않으므로 이 한계가 남는다. WebSocket의 닫기를 proxy 해석 뒤로 미루지 않는 것은, 자동 proxy 찾기가 오래 걸리면 `stop()`과 소멸이 그만큼 늦어지기 때문이다.

WinHTTP가 budget 안에 모든 handle을 해제하지 않으면 작은 engine과 session allocation을 의도적으로 남긴다. Callback이 볼 수 있는 상태를 해제하면 use-after-free 위험이 있으므로 이미 종료 중인 process의 shutdown 시간을 제한하는 선택이다.

Destructor는 `stop()`을 호출한다. `deliver`가 참조하는 resource를 소유한 application은 그 resource보다 먼저 `stop()`을 명시적으로 호출해야 한다. 표준 host lifecycle에서는 `logic_driver::cancel()`에서 `cancel_all()`, `logic_driver::stop_workers()`에서 `stop()`을 호출한다.

## TLS와 trust boundary

HTTPS는 지원되는 환경에서 TLS 1.2 또는 1.3을 사용하고 WinHTTP certificate validation을 유지한다. Certificate error 무시와 HTTPS-to-HTTP redirect 허용 API는 없다. Proxy 사용은 configuration에서 명시하며, system proxy 비활성화는 통제된 loopback test에 유용하다. `use_system_proxy = false`는 session뿐 아니라 request handle마다 `WINHTTP_OPTION_PROXY`로 직접 연결을 지정한다. Session만 `NO_PROXY`로 열면 WinHTTP가 요청마다 process 밖 proxy 해석 RPC를 띄우기 때문이다. WebSocket의 같은 설정은 연결마다 `websocket_request`가 들며, Windows 전송은 session과 request handle에 같은 함수로 같은 지정을 한다. 플랫폼마다의 동작은 [WebSocket 연결](selected-nodes.md#websocket-연결)에 적는다.

Windows의 HTTP client와 [WebSocket](selected-nodes.md#websocket-연결) 전송은 session을 여는 함수 하나([`winhttp_session.cpp`](../src/net/winhttp/winhttp_session.cpp))를 함께 쓴다. TLS 하한, 자동 proxy를 모르는 OS에서 시스템 설정으로 여는 것, 아래의 자격 규칙이 둘에서 갈리지 않는다. TLS를 묶지 못하면 session을 열지 않는다.

### 앱이 적지 않은 것은 나가지 않는다

기본에서는 앱이 적은 header가 요청에 실리는 자격의 전부다. 그렇지 않으면 한 계정의 로그인 상태가 다음 요청에 따라붙고, OS에 로그온한 사용자의 신원이 앱도 모르게 서버로 나간다.

- **Cookie.** WinHTTP의 cookie 저장을 request handle마다 끈다. 받은 `Set-Cookie`는 response header에 남고, 다음 요청에도 redirect에도 다시 실리지 않는다. Cookie가 필요한 앱은 header를 읽어 `Cookie`를 직접 적는다. macOS 구현도 cookie 저장소를 두지 않는다.
- **통합 인증.** `use_integrated_authentication`이 거짓(기본)이면 request handle의 자동 로그온 등급을 가장 높게 걸고 자동 인증 기능도 끈다. 서버나 proxy의 NTLM·Negotiate 요구에 답하지 않아 401·407이 그대로 response가 된다. 등급만으로는 모자란다 — 가장 높은 등급은 `localhost`나 IP 주소로 적은 서버에는 듣지 않는다.
- **켠 client**는 WinHTTP의 기본 등급(중간)을 따른다. 로컬 인트라넷으로 판정한 곳에만 답하는 등급이지만 그 판정은 WinHTTP의 것(proxy 우회 대상)이고 redirect를 따라간 서버에도 적용되므로, 믿는 서버만 부르는 client에서 켠다. WebSocket은 `websocket_request::use_integrated_authentication`이 같은 일을 한다.
- **다른 플랫폼.** macOS·iOS도 `use_integrated_authentication`을 읽는다. 저장소를 꺼도 `NSURLSession`은 Kerberos 티켓 같은 로그인 신원으로 Negotiate·NTLM 요구에 답할 수 있어, 거짓이면 delegate가 그 두 요구를 거절하고 참이면 기본 처리에 맡긴다. 다만 `NSURLSession`은 요구를 거절해도 요청을 다시 보내, macOS·iOS에서는 서버의 NTLM·Negotiate 요구(자격 없이 답하는 Basic·Digest 요구도)에 401을 돌려주기까지 같은 요청이 본문까지 두 번 이상 서버에 갈 수 있다. Android의 `HttpURLConnection`은 앱이 `java.net.Authenticator`를 설치하지 않으면 인증 요구에 스스로 답하지 않아 칸을 읽지 않는다. WebSocket의 칸(`websocket_request::use_integrated_authentication`)도 같다.

request handle에 이 설정을 걸지 못하면 요청을 보내지 않고 `system_error`로 답한다.

## Android 백엔드

Android의 `http_client`는 JNI로 `java.net.HttpURLConnection`을 부른다 ([`android_http_client.cpp`](../src/net/android/android_http_client.cpp)). 공개 헤더와 계약은 같다: 받은 표마다 답 하나, processing thread 하나에서 차례로 배달, `max_in_flight` admission, 취소, `stop_budget`. 위 절의 WinHTTP 설명은 Windows 백엔드의 것이다 ([`net/winhttp`](../src/net/winhttp)).

- **Thread.** 받아들인 요청마다 worker thread 하나가 막히는 호출로 끝까지 몬다. 동시 수는 `max_in_flight`가 받기 전에 막으므로 pool을 두지 않는다. Processing thread는 Windows와 같은 일(body parsing, `deliver`, 전체 마감, heartbeat)을 한다. 두 thread 모두 JVM에 붙는다.
- **JavaVM.** 앱 host가 `run_application` 첫머리, 앱의 `on_started`보다 먼저 프로세스의 JavaVM을 적는다 ([`java_vm.h`](../src/android/java_vm.h)). 없으면 `create`가 실패한다.
- **취소와 정지.** 결말을 걸쇠에 먼저 적고 `disconnect()`로 막힌 호출을 푼다. 연결이 서기 직전의 `disconnect()`는 아무 일도 하지 않으므로, 걸쇠만 적히고 끝나지 않은 요청은 processing thread가 50 ms마다 다시 끊고 `stop()`도 기다리는 동안 다시 끊는다.
- **Redirect.** 플랫폼의 자동 재지정을 끄고 직접 따라간다. 규칙(`max_redirects`, body 있는 요청은 따르지 않음, 다른 출처로 갈 때 헤더 지움, https에서 http로 내려가지 않음)은 Windows와 같다.
- **출처 판정.** 선을 타기 전의 검사와 다른 출처 판정은 [`http_engine_rules.h`](../src/net/http_engine_rules.h) 하나가 한다. authority에 `\`가 든 URL은 거절하고(`invalid_url`), 플랫폼 해석기가 `\`를 남긴 `Location`은 따라가지 않는다. 접속을 정하는 해석기가 `\`에서 호스트를 끝내면 `https://other\@host/`를 여기서는 `host`, 선에서는 `other`로 읽어 앱의 비밀 헤더가 `other`로 나가기 때문이다. Android는 `java.net.URL`이 읽은 호스트가 우리가 가른 것과 달라도 다른 출처로 본다(`same_host`).
- **압축.** 압축은 우리가 청하고 우리가 푼다 (WinHTTP가 청하는 것과 같은 두 가지다). `decompress`가 참이면 `Accept-Encoding: gzip, deflate`, 거짓이면 `identity`를 보내며 앱이 `Accept-Encoding`을 직접 적었으면 값이 비어도 그것을 둔다. 적지 않고 맡기면 플랫폼이 gzip을 청하고 몰래 푸는데 빈 gzip 몸에서 EOF로 실패하고 deflate는 풀지 않는다. `decompress`가 참일 때 `Content-Encoding`이 gzip(`x-gzip`)·deflate인 답을 풀고 `Content-Encoding`·`Content-Length` 헤더를 지운다. deflate는 zlib 머리가 있으면 그것으로, 없으면 머리 없는 deflate로 푼다.
- **Timeout.** `connect_timeout`과 `receive_timeout`은 플랫폼의 연결·읽기 시한에 건다. 연결 시한은 주소 하나를 시도하는 시간의 상한이고, 이름 풀이와 TLS 핸드셰이크의 상한은 플랫폼이 정한다. 플랫폼에는 쓰기 시한이 없어 `send_timeout`은 engine이 잰다. 몸을 16 KiB씩 쓰며 플랫폼이 조각을 받을 때마다 시계를 다시 세우고, 그 상한만큼 진척이 없으면 processing thread가 `timed_out`을 걸고 `disconnect()`로 막힌 쓰기를 푼다. 조각이 크면 느린 회선의 정상 upload가 상한에 걸린다.
- **헤더.** 플랫폼이 지어 붙이는 `X-Android-*` 헤더는 답에서 뺀다.
- **Charset.** UTF-8은 기존 판정, UTF-16은 [`http_utf16_text.h`](../src/net/http_utf16_text.h)의 엄격한 C++ 변환을 쓴다. 나머지는 C++ JNI에서 Android `CharsetDecoder`를 호출한다. EUC-KR·CP949는 확장 한글을 포함하는 windows-949, Shift_JIS·CP932는 windows-31j, Latin-1은 기존 Windows 해석과 같은 windows-1252로 읽는다. 그 밖의 이름은 Android가 지원하는 Charset에 맡긴다. 엄격한 변환이 `CharacterCodingException`으로 실패하면 decoder를 `REPLACE`로 바꿔 다시 옮긴다. 지원하지 않는 이름은 글 없이 `parse_error`다. 원본 바이트는 보존한다. 새 Java 소스나 추가 변환 라이브러리가 필요 없다.
- **TLS.** 플랫폼 기본값과 인증서 검증을 그대로 쓴다. TLS 1.2·1.3만으로 묶으려면 직접 만든 `SSLSocketFactory`가 필요해 두지 않았다. 플랫폼의 기본 socket은 1.0·1.1도 켜 두므로 그 판만 말하는 서버와도 이어질 수 있다. 플랫폼이 둘을 막는 것은 Android 15부터, 대상 SDK가 35 이상인 앱에서만이다.
- **오류.** `native_error`는 0이고 `message`가 Java 예외의 클래스 이름과 글이다. 앱의 network security config가 그 host로 평문 http를 막으면 선을 건드리기 전에 `secure_failure`로 답한다 (`NetworkSecurityPolicy`에 묻는다. 플랫폼은 뜻이 드러나지 않는 `IOException`을 던진다).
- **몸과 동사.** 플랫폼은 몸 있는 GET을 POST로 바꾸고 몸 있는 DELETE를 거절한다 (`connection_lost`). WinHTTP는 그대로 보낸다.
- **확장 메서드.** `setRequestMethod`는 표준 동사만 받으므로, 확장 메서드는 SDK의 protected 필드 `HttpURLConnection.method`에 JNI로 직접 적고 `getRequestMethod()`로 되읽어 확인한다 (비공개 API가 아니다). http 연결은 이것으로 선에 그대로 실린다. **https 연결은 다른 연결에 맡기는 껍데기라 그 필드가 닿지 않는다** — 되읽은 값이 다르면 선을 건드리기 전에 `system_error`로 거절한다. 엉뚱한 동사(GET)가 서버에 닿는 것보다 낫다. 그 껍데기 안의 연결은 비공개 클래스라 손대지 않았다. 어떤 확장 메서드에 몸을 실을 수 있는지는 기기의 `HttpURLConnection` 구현이 정한다. 플랫폼이 몸을 받지 않으면 끊긴 것이 아니라 거절이라 `system_error`로 답한다. 몸을 끝까지 읽고 닫은 연결만 연결 풀로 돌아가고, 몸 없는 답(HEAD·204·304)과 실패한 답의 연결은 끊는다.
- **앱 권한.** 앱의 매니페스트에 `android.permission.INTERNET`이 있어야 한다. targetSdk 28 이상에서 평문 http를 쓰려면 network security config도 필요하다.

## 검증

[`tests/http_media_type_tests.cpp`](../tests/http_media_type_tests.cpp)는 media parsing, classification, conservative sniffing을 검증한다. [`tests/http_body_tests.cpp`](../tests/http_body_tests.cpp)는 JSON 제한, utf-16 변환, HTML, image, raw byte 보존, parse 실패를, [`tests/http_text_transcode_tests.cpp`](../tests/http_text_transcode_tests.cpp)는 Windows의 코드 페이지 변환을 검증한다. [`tests/http_client_tests.cpp`](../tests/http_client_tests.cpp)는 [`tests/loopback_http_server.cpp`](../tests/loopback_http_server.cpp)를 사용해 method, header, body, redirect, 제한, timeout, cancellation, heartbeat sequencing, admission backpressure, callback thread, concurrent send, shutdown 보장을 반복 검증한다. [`tests/winhttp_handle_tests.cpp`](../tests/winhttp_handle_tests.cpp)는 빌린 WinHTTP handle이 다른 thread의 닫기에도 열려 있는지를 본다. 확장 메서드는 token 규칙, 이름과 값의 짝, 재지정 표(단위), 선에 실린 이름(대소문자 포함), PROPFIND(`Depth: 1`, XML 몸)와 207 왕복, 301·302·307·308을 같은 동사와 `Depth`로 따라가고 303은 답으로 돌려주는 것, 몸 있는 확장 메서드의 3xx, 거절된 이름이 선에 닿지 않는 것, Android에서 https의 확장 메서드 거절을 본다.

Android에서는 같은 test를 기기에서 돌린다. Loopback 서버가 POSIX 소켓으로 서고 ([`loopback_socket_posix.cpp`](../tests/loopback_socket_posix.cpp)), test는 공유 라이브러리로 세워 adb 셸의 `app_process`가 띄운 JVM 안에서 돈다 ([`adb_run.cmake`](../cmake/android/adb_run.cmake)의 `JVM_DEX`). 셸 권한으로 돌아 매니페스트 권한과 평문 정책이 끼지 않는다.

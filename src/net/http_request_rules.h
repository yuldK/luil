#pragma once

#include "luil/net/http_message.h"

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace luil::net {
    // 백엔드가 함께 쓰는 요청 규칙이다. 선을 건드리기 **전**에 거절할 것을 한 자리에서 정한다.
    //
    // 전송은 OS 백엔드마다 다르지만 무엇을 보내지 않을지는 같아야 한다 — 백엔드마다 따로 두면
    // 한쪽만 헤더 주입을 막는 날이 온다.

    // 우리가 지은 사유다. 시스템 코드는 없다 (`native_error`가 0이다).
    [[nodiscard]] http_error make_http_error(http_error_kind kind, std::u8string_view message);

    // 실제로 실을 요청 헤더다. 앱이 적은 헤더를 차례대로 두고, 몸이 있으면 Content-Type을 더한다.
    //  - 헤더 이름은 토큰 문자만, 값에는 줄바꿈과 NUL이 없어야 한다 (RFC 9110). 어기면
    //    `invalid_header`이고 아무것도 보내지 않는다.
    //  - `Host`·`Content-Length`는 전송이 URL과 몸에서 채운다. 앱이 적으면(대소문자를 가리지 않는다)
    //    `invalid_header`다.
    //  - `Transfer-Encoding`도 `invalid_header`다. 몸을 덩어리로 감싸는 전송이 아니라, 적힌 대로 실으면 요청의 끝이
    //    어긋난다.
    //  - 몸의 형식은 `content_type`이 말하고, 비어 있으면 앱이 `headers`에 직접 적은 Content-Type을
    //    존중한다 (값이 비어도 그 줄 그대로다). 둘 다 없을 때만 `application/octet-stream`이다.
    [[nodiscard]] bool collect_request_headers(const http_request& request, std::vector<http_header>& headers, http_error& failure);

    // 그 이름의 줄이 있는가 (대소문자를 가리지 않는다). 값이 빈 줄도 있는 것이다. `find_header`는 없는 줄과 빈 값에
    // 똑같이 빈 글을 답해, 앱이 그 줄을 적었는지는 그것으로 가리지 못한다.
    [[nodiscard]] bool has_header(std::span<const http_header> headers, std::u8string_view name) noexcept;

    // WebSocket upgrade에 실을 헤더를 짓는다. 앱의 헤더를 차례대로 두고, subprotocol이 있으면
    // `Sec-WebSocket-Protocol` 한 줄을 끝에 더한다. 전송은 받은 그대로 싣는다.
    //  - 이름은 토큰 문자만이다. 값은 보이는 ASCII와 공백·탭만이다 — 전송마다 ASCII 밖의 글자를 선에
    //    옮기는 법이 달라, 같은 요청이 플랫폼마다 다른 바이트로 나가지 않게 한다.
    //  - 핸드셰이크와 메시지 틀을 정하는 `Host`·`Upgrade`·`Connection`·`Content-Length`·`Transfer-Encoding`·
    //    `Sec-WebSocket-*`는 앱이 넣지 못한다.
    //  - 같은 이름이 여럿이면(대소문자를 가리지 않는다) 뒤의 것이 앞의 것을 갈아 끼운다.
    //  - subprotocol은 토큰이고 겹치지 않아야 한다 (RFC 6455).
    // 어기면 `invalid_header`이고 `collected`는 비어 있다.
    [[nodiscard]] bool collect_websocket_headers(std::span<const http_header> headers, std::span<const std::u8string> subprotocols, std::vector<http_header>& collected, http_error& failure);

    // 서버가 고른 subprotocol을 받아들이는가. 고르지 않았거나(빈 글) 청한 것 하나와 글자까지 같아야 한다.
    [[nodiscard]] bool websocket_subprotocol_accepted(std::span<const std::u8string> requested, std::u8string_view selected) noexcept;

    // 동사를 본다. 확장 메서드의 이름이 token이 아니거나, `extension`이 아닌데 이름이 있거나, 표준 동사·CONNECT를
    // 이름으로 적었으면 `invalid_method`이고 아무것도 보내지 않는다.
    [[nodiscard]] bool check_request_method(const http_request& request, http_error& failure);

    // 재지정(301·302·303·307·308)을 따라갈 때 다음 요청의 동사다. 따라가지 않을 걸음이면 nullopt다.
    //  - 303은 GET으로 바꾼다 (HEAD는 그대로). 301·302의 POST도 GET이다 (브라우저·WinHTTP와 같다).
    //  - 확장 메서드는 바꾸지 않는다. 303은 GET으로 다시 물으라는 뜻이라 확장 메서드는 그 걸음을 따라가지 않는다.
    //  - 몸 있는 요청은 이 함수와 무관하게 따라가지 않는다 (전송이 몸을 다시 실어 주지 않는다).
    [[nodiscard]] std::optional<http_method> redirected_method(http_method method, int status) noexcept;

    // 되풀이를 그만두게 하는 오류인가 (영원히 같은 답이 올 것들이다).
    [[nodiscard]] bool failure_is_permanent(http_error_kind kind) noexcept;

    // 진단 글에 넣을 십진수다.
    [[nodiscard]] std::u8string count_text(std::size_t value);
}

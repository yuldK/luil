#pragma once

#include "luil/net/http_message.h"

#include <string>
#include <string_view>

namespace luil::net {
    // 우리가 지은 사유에 시스템 코드를 붙인다 (`make_hresult_error`와 같은 자리이되
    // 꼬리가 `(WinHTTP=0x00002EE7)`이다).
    //  - `code`가 0이면 꼬리를 달지 않는다 — 시스템이 말한 것이 없다는 뜻이고,
    //    그때 `native_error`도 0이다.
    //  - 글은 사람이 아니라 개발자가 읽을 진단 영문이다 (`http_error::message`의 규약).
    [[nodiscard]] http_error make_http_error(http_error_kind kind, std::u8string_view message, unsigned long code);

    // WinHTTP·Win32 코드 하나를 오류 값으로 옮긴다 (http-client-design.md절의 표).
    //  - `secure_flags`는 앞서 `SECURE_FAILURE` 알림에서 받아 둔 깃발이다. TLS 실패는
    //    코드 하나로 왜인지 말하지 못해 그 깃발이 유일한 재료다.
    //  - `ERROR_WINHTTP_OPERATION_CANCELLED`는 여기서 `cancelled`로 온다. 걸쇠에 이미
    //    적힌 사유가 이기는 것은 부르는 쪽의 일이다 (`finish_and_close`가 그 걸쇠다).
    [[nodiscard]] http_error make_winhttp_error(unsigned long code, unsigned long secure_flags);

    // WebSocket 전송이 실패한 때다. 시한을 넘겼을 때의 글이 이것으로 갈린다.
    enum class websocket_phase
    {
        // 연결과 upgrade를 하는 중이다.
        opening,
        // 열린 뒤의 받기·보내기·닫기다.
        opened,
    };

    // WebSocket 전송이 받은 코드 하나를 오류 값으로 옮긴다. HTTP의 표보다 성기다.
    //  - 시한을 넘긴 것만 `timed_out`이다. 앱이 다시 시도할지를 이것으로 가르고, 글도 다른 플랫폼의 전송과 같다.
    //  - 그 밖은 TLS 실패도 `system_error`다. 네 플랫폼의 전송이 그렇게 답한다. 까닭은 `native_error`의 코드가 말한다.
    [[nodiscard]] http_error make_winhttp_websocket_error(unsigned long code, websocket_phase phase);

    // 보안 실패 깃발을 사람이 읽을 목록으로 푼다 (빈 깃발이면 빈 글이다).
    [[nodiscard]] std::u8string describe_secure_failure(unsigned long secure_flags);
}

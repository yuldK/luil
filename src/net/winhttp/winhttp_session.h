#pragma once

#include <windows.h>

#include <winhttp.h>

namespace luil::net {
    // HTTP client와 WebSocket 전송이 함께 쓰는 손잡이 설정이다. 두 https 계열 연결의 자격 규칙이 갈리지 않게 한
    // 자리에 둔다.

    // 앱이 적지 않은 것이 요청에 실리지 않게 한다. `WinHttpSendRequest` 전의 요청 손잡이에 건다.
    //  - cookie를 저장하지도 다시 보내지도 않는다.
    //  - `use_integrated_authentication`이 거짓이면 서버와 proxy의 인증 요구에 OS 자격 증명으로 답하지 않는다.
    //  - 거짓이 돌아오면 그 요청을 보내지 않는다. `GetLastError`에 까닭이 남는다.
    [[nodiscard]] bool restrict_winhttp_request(HINTERNET request, bool use_integrated_authentication) noexcept;
}

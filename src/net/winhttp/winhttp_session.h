#pragma once

#include <windows.h>

#include <winhttp.h>

#include <string_view>

namespace luil::net {
    // HTTP client와 WebSocket 전송이 함께 쓰는 손잡이 설정이다. 두 https 계열 연결의 proxy, TLS, 자격 규칙이 갈리지
    // 않게 한 자리에 둔다.

    // 세션을 열고 TLS를 1.2·1.3으로 묶는다. 인증서 검증을 끄는 손잡이는 어디에도 없다.
    //  - 시스템 proxy를 따르는데 자동 proxy 값이 없는 OS에서는 시스템 설정을 그대로 쓰는 값으로 다시 연다.
    //  - TLS를 묶지 못하면 열지 않는다.
    //  - 실패하면 null이고 `GetLastError`에 까닭이 남는다.
    [[nodiscard]] HINTERNET open_winhttp_session(const wchar_t* user_agent, bool use_system_proxy, DWORD flags) noexcept;

    // 이 요청을 proxy 없이 곧바로 잇게 못박는다. 시스템 proxy를 쓰지 않는 요청의 손잡이에 `WinHttpSendRequest` 전에 건다.
    //  - 세션을 proxy 없이 열어도 WinHTTP는 요청마다 프로세스 밖 proxy 해석 RPC를 띄운다. 그 RPC가 아직 바인딩 중일 때
    //    손잡이를 닫으면 WinHTTP의 취소 경로가 RPCRT4 안에서 접근 위반이나 `RPC_NT_INTERNAL_ERROR`로 프로세스를 끝낸다.
    //    보낸 직후의 취소와 정지는 정상적인 사용이라 피할 수 없고, 요청 손잡이에 적은 직접 연결은 그 해석 자체를
    //    건너뛴다.
    //  - 걸지 못해도 세션의 설정대로 곧바로 이어지므로 실패를 알리지 않는다.
    void connect_winhttp_request_directly(HINTERNET request) noexcept;

    // 앱이 적지 않은 것이 요청에 실리지 않게 한다. `WinHttpSendRequest` 전의 요청 손잡이에 건다.
    //  - cookie를 저장하지도 다시 보내지도 않는다.
    //  - `use_integrated_authentication`이 거짓이면 서버와 proxy의 인증 요구에 OS 자격 증명으로 답하지 않는다.
    //  - 거짓이 돌아오면 그 요청을 보내지 않는다. `GetLastError`에 까닭이 남는다.
    [[nodiscard]] bool restrict_winhttp_request(HINTERNET request, bool use_integrated_authentication) noexcept;

    // 검사를 지난 헤더 줄(`이름: 값\r\n`의 이음)을 적힌 차례대로 요청 손잡이에 싣는다. 같은 이름은 뒤의 것이 갈아 끼운다.
    //  - 빈 값도 값이다. 앞의 줄(WinHTTP가 채우는 `User-Agent`도)을 갈아 끼우고 이름만 있는 줄로 나간다.
    //  - 거짓이 돌아오면 그 요청을 보내지 않는다. `GetLastError`에 까닭이 남는다.
    [[nodiscard]] bool add_winhttp_request_headers(HINTERNET request, std::wstring_view lines) noexcept;
}

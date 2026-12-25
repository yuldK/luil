#pragma once

#include "luil/net/http_message.h"

#include <functional>
#include <memory>
#include <span>

namespace luil::net {
    enum class websocket_event_kind { opened, text, binary, closed };

    struct websocket_event
    {
        websocket_event_kind kind { websocket_event_kind::closed };
        std::uint64_t sequence { 0 };
        // 완성된 메시지다. 빈 메시지도 배달한다. 공유 불변 값이라 app_message로 복사가 싸다.
        std::shared_ptr<const std::vector<std::uint8_t>> data {};
        std::uint16_t close_code { 1006 };
        std::u8string close_reason {};
        http_error error {};
        // `opened`에서 서버가 고른 subprotocol이다. 고르지 않았으면 비어 있다. 다른 이벤트에서는 늘 비어 있다.
        std::u8string subprotocol {};
    };

    struct websocket_request
    {
        // `ws://`·`wss://` 주소다. 사용자 정보는 받지 않는다. 링크 로컬 IPv6는 영역을 `[fe80::1%25eth0]`처럼 `%25`로 적는다 (RFC 6874).
        // upgrade의 재지정은 따라가지 않는다.
        std::u8string url {};
        // 연결을 여는 시한이다. 재는 법이 플랫폼마다 다르다.
        //  - Android: 이름 해석, TCP 연결, TLS, upgrade 답까지를 합친 시한이다.
        //  - Windows: WinHTTP의 단계별 시한(이름 해석·연결·보내기·받기)에 각각 이 값을 건다. 합친 값이 아니라서
        //    여는 데 이보다 오래 걸릴 수 있다.
        //  - macOS·iOS: task를 띄운 뒤 연결이 열리기까지 전체를 이 시간 안에서 기다린다.
        std::chrono::milliseconds connect_timeout { 10000 };
        // upgrade의 NTLM·Negotiate 요구에 OS 자격 증명으로 자동 응답한다. **기본은 거짓이다.**
        // 뜻과 주의는 `http_client_config::use_integrated_authentication`과 같다. Windows와 macOS·iOS 구현이 읽는다.
        bool use_integrated_authentication { false };
        // upgrade 요청에 더 싣는 헤더다 (`Authorization` 같은 것). 같은 이름이 여럿이면(대소문자를 가리지 않는다)
        // 뒤의 것이 이긴다. 어기면 `create`가 실패한다.
        //  - 이름은 RFC 9110의 token(`is_http_token`), 값은 보이는 ASCII와 공백·탭만이다. 값은 비어도 된다.
        //  - macOS·iOS의 NSURLRequest는 `Authorization`을 예약 헤더로 두어 적은 그대로 싣는 것을 보장하지 않는다.
        //  - `Host`·`Upgrade`·`Connection`·`Content-Length`·`Transfer-Encoding`·`Sec-WebSocket-*`는 넣지 못한다.
        //    핸드셰이크는 전송이 짓는다. subprotocol은 아래 칸에 적는다.
        std::vector<http_header> headers {};
        // 청하는 subprotocol이다 (바라는 것부터). 각각 token이고 겹치지 않아야 한다. 아니면 `create`가 실패한다.
        //  - 서버가 고른 것은 `opened` 이벤트의 `subprotocol`이 말한다. 서버가 아무것도 고르지 않아도 연결은 열리고,
        //    그 subprotocol이 꼭 필요한 앱은 그 칸을 보고 닫는다.
        //  - 청하지 않은 것을 고른 서버와는 열지 않는다 (RFC 6455).
        std::vector<std::u8string> subprotocols {};
        // 시스템 proxy 설정을 따른다. 뜻과 기본값은 `http_client_config::use_system_proxy`와 같다. 거짓이면 proxy를 찾지
        // 않고 곧바로 잇는다. 되돌이 주소나 proxy가 없는 망에서는 거짓으로 둔다.
        //  - Windows: 참이면 연결 직후의 `stop()`이나 소멸이 WinHTTP의 proxy 찾기와 겹칠 때 드물게 프로세스가 끝날 수
        //    있다. HTTP client의 같은 설정과 같은 한계다 (docs/http-client-design.md의 「정지와 파괴」).
        //  - Android: 읽지 않는다. 시스템의 HTTP proxy를 보지 않고 늘 곧바로 잇는다.
        bool use_system_proxy { true };
    };

    struct websocket_client_config
    {
        // reader thread에서만 부른다. HTTP처럼 `app_host::post_app_message_holding(message, {})`으로 옮긴다. 여기서
        // stop/소멸은 금지다.
        //  - `post_app_message`는 app inbox가 가득 차면 메시지를 버려 `closed` 같은 사건을 잃는다.
        //    `post_app_message_holding`은 순서대로 다시 넣는 대신, logic이 밀리면 받은 메시지가 상한 없이 쌓인다.
        std::function<void(websocket_event)> deliver {};
        // 메시지 하나의 상한이다. 이보다 긴 메시지를 받으면 배달하지 않고 끊으며 `closed`가 1006과 `body_too_large`로 온다.
        // 보내는 메시지에도 건다. 넘으면 `send_text`·`send_binary`가 거짓이다.
        std::size_t max_message_bytes { 8u * 1024u * 1024u };
        std::size_t max_pending_messages { 64 };
        std::size_t max_pending_bytes { 8u * 1024u * 1024u };
        // 닫기의 시한이다. `close()`를 부른 때가 아니라 Close를 보낸 뒤부터 상대의 Close를 기다리는 시간을 잰다. 상대의
        // Close가 먼저 오면 그때부터 이미 시작한 송신이 끝나기를 이만큼 기다린다. 넘기면 `closed`가 1006과 `timed_out`으로 온다.
        std::chrono::milliseconds close_timeout { 3000 };
    };

    // 연결 하나다. reader와 writer를 소유해 수신 대기가 송신을 막지 않는다. 재접속은 새 client로 명시한다.
    class websocket_client final
    {
    public:
        websocket_client(const websocket_client&) = delete;
        websocket_client& operator=(const websocket_client&) = delete;
        ~websocket_client();
        // URL·헤더·subprotocol·설정 오류는 여기서 실패한다. 연결·TLS·upgrade 오류는 closed 이벤트로 온다.
        [[nodiscard]] static std::unique_ptr<websocket_client> create(websocket_request request, websocket_client_config config, std::u8string& error);
        // 큐가 찼거나 연결이 아직 열리지 않았거나 닫는 중이면 false다. 숨은 무한 큐가 없다.
        //
        // 참은 큐에 넣었다는 뜻이다. 상대가 읽지 않으면 보내기가 끝나지 않을 수 있고, 끊는 때가 플랫폼마다 다르다.
        //  - Windows와 macOS·iOS: 한도가 없다. 상대가 살아 있으면서 읽지 않기만 하면 계속 기다린다.
        //  - Android: 상대가 조용하면 약 60초 뒤에 끊는다. 30초 동안 받는 것이 없으면 ping을 보내고, 그 뒤 30초 동안 쓰기가
        //    나아가지 않으면 끊는다. 상대가 계속 보내거나 앱이 받은 것을 처리하는 중이면 끊지 않는다.
        //  - 까닭과 산 연결을 살피는 법은 docs/selected-nodes.md의 「WebSocket 연결」에 있다.
        [[nodiscard]] bool send_text(std::u8string_view text);
        [[nodiscard]] bool send_binary(std::span<const std::uint8_t> bytes);
        // 닫기를 큐에 넣는다. 거짓인 때는 위와 같고, 코드나 이유가 규칙에 맞지 않아도 거짓이다.
        //  - 앞선 송신이 막혀 있으면 닫기는 그 뒤에 선다. `close_timeout`은 Close를 보낸 뒤부터 재므로, 상대가
        //    닫지 않고 위의 한도도 없으면 `closed`가 오지 않는다. 반드시 끝내려면 `stop()`을 부른다.
        [[nodiscard]] bool close(std::uint16_t code = 1000, std::u8string_view reason = {});
        // 연결을 끊고 join한다. 돌아온 뒤에는 deliver가 없다. 어느 앱 thread에서든 멱등으로 부른다.
        void stop() noexcept;

    private:
        struct engine;
        explicit websocket_client(std::unique_ptr<engine> engine);
        std::unique_ptr<engine> engine_ {};
    };
}

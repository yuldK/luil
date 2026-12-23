#pragma once

#include "luil/net/websocket_client.h"

namespace luil::net {
    struct websocket_packet
    {
        std::vector<std::uint8_t> bytes {};
        bool text { false };
        bool final { true };
        bool closed { false };
        std::uint16_t code { 1006 };
    };

    [[nodiscard]] bool websocket_utf8(std::span<const std::uint8_t> bytes) noexcept;
    [[nodiscard]] bool websocket_close_code(std::uint16_t code) noexcept;

    class websocket_transport
    {
    public:
        virtual ~websocket_transport() = default;
        // `request.headers`는 검사를 마친, 선에 실을 헤더 전부다 (`collect_websocket_headers`). subprotocol은 그 안의
        // `Sec-WebSocket-Protocol` 줄이므로 전송이 `request.subprotocols`를 따로 싣지 않는다.
        virtual bool open(const websocket_request& request, std::size_t limit, http_error& error) = 0;
        // 서버가 upgrade 답에서 고른 subprotocol이다. `open`이 성공한 뒤 같은 thread에서 묻는다. 청한 것인지는
        // client가 본다.
        [[nodiscard]] virtual std::u8string subprotocol() const
        {
            return {};
        }
        virtual bool receive(websocket_packet& packet, std::size_t limit, http_error& error) = 0;
        virtual bool send(std::span<const std::uint8_t> bytes, bool text, http_error& error) = 0;
        virtual bool close(std::uint16_t code, std::u8string_view reason, http_error& error) = 0;
        // open/receive/send 어느 시점이든 깨운다. thread를 join한 뒤에만 객체를 부순다.
        virtual void shutdown() noexcept = 0;
    };
    [[nodiscard]] std::unique_ptr<websocket_transport> make_websocket_transport();
#if defined(LUIL_TESTS_ANDROID_WEBSOCKET)
    [[nodiscard]] std::unique_ptr<websocket_transport> make_android_websocket_transport();
#endif
}

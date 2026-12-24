#pragma once

#include <chrono>

// macOS·iOS WebSocket 전송(websocket_transport.mm)의 keepalive 판단이다. 시각만 셈하고 OS를 부르지 않아 core test로 돈다.
namespace luil::net {
    // 이만큼 받는 것이 없으면 ping을 보내고, 다시 이만큼 기다려도 답이 없으면 끊긴 연결로 본다. Android 전송부
    // (`WebSocketTransport.java`)와 같은 값이다.
    inline constexpr std::chrono::seconds websocket_keepalive_interval { 30 };
    // 보내는 중이라 미룬 ping을 다시 살피는 간격이다.
    inline constexpr std::chrono::seconds websocket_keepalive_retry { 1 };

    // 받기 하나를 기다리는 동안의 침묵을 잰다. 받기마다 새로 세운다 — 앱이 받은 것을 처리하느라 읽지 않는 시간은 침묵이 아니다.
    class websocket_keepalive
    {
    public:
        using time_point = std::chrono::steady_clock::time_point;

        enum class action
        {
            wait,
            ping,
            give_up,
        };

        explicit websocket_keepalive(const time_point started) noexcept
            : since_ { started }
        {
        }

        // 상대에게서 무엇이든 온 시각을 알린다 (pong, 메시지의 조각). 지금 재는 침묵이 시작되기 전의 것이면 아무 일도 하지 않는다.
        void heard(const time_point at) noexcept
        {
            if (at <= since_)
                return;
            since_ = at;
            asked_ = false;
        }

        // 지금 할 일이다. `ping`을 답했으면 보낸 것으로 치고 그때부터 답을 기다린다.
        //  - 보내는 중인 메시지가 있으면(`sending`) ping을 미룬다. ping은 그 뒤에 서므로, 큰 메시지를 느리게 올리는 산 연결이
        //    제때 답을 받지 못해 끊긴다. 길이 끊긴 보내기는 답 없는 데이터를 든 TCP가 스스로 실패시킨다.
        [[nodiscard]] action next(const time_point now, const bool sending) noexcept
        {
            if (now < due())
                return action::wait;
            if (asked_)
                return action::give_up;
            if (sending)
            {
                since_ = now - websocket_keepalive_interval + websocket_keepalive_retry;
                return action::wait;
            }
            asked_ = true;
            since_ = now;
            return action::ping;
        }

        // 다음에 다시 물을 시각이다. `next`가 답한 뒤에는 늘 앞날이라, 이때까지 자는 고리가 헛돌지 않는다.
        [[nodiscard]] time_point due() const noexcept
        {
            return since_ + websocket_keepalive_interval;
        }

    private:
        // 침묵을 세기 시작한 때다. ping을 보낸 뒤에는 그 ping을 보낸 때다.
        time_point since_ {};
        bool asked_ { false };
    };
}

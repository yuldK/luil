#pragma once

#include "loopback_socket.h"
#include "websocket_handshake.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace luil::testing {
    // `key`(요청의 `Sec-WebSocket-Key`)에 답하는 101 응답이다. `extra`는 CRLF로 끝나는 헤더 줄들이다.
    [[nodiscard]] inline std::string websocket_switching_protocols(const std::string_view key, const std::string_view extra = {})
    {
        return "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: "
            + websocket_accept(std::string { key }) + "\r\n" + std::string { extra } + "\r\n";
    }

    // 작은 WebSocket 서버다. 127.0.0.1의 빈 port에서 듣고 연결마다 thread 하나가 돈다.
    // 플랫폼 전송(WinHTTP, NSURLSession)의 동작 시험이 함께 쓴다.
    //
    // 응답 함수를 주고 만들면 경로를 보지 않고 upgrade 요청마다 그 함수의 답을 그대로 쓴 뒤 client가 끊을 때까지 읽어
    // 버린다. 101이 아닌 답은 쓴 뒤에 보내기를 닫는다. 주지 않으면 경로별로 정해진 일을 한다.
    //  - `/echo`: 받은 frame을 되돌린다. `close:N`이면 N과 "asked"로 닫고, `ping-me`면 ping을 보낸다.
    //    Close에는 같은 Close로 답한다. 아래 경로도 열고 나서 할 일을 마친 뒤에는 `/echo`처럼 돈다.
    //  - `/remoteclose`: 열자마자 4001 "bye"로 닫는다.
    //  - `/reject`: upgrade를 403으로 거절한다.
    //  - `/mute`: upgrade 요청을 받고 답하지 않는다.
    //  - `/drop`: 연 뒤 Close 없이 TCP를 끊는다.
    //  - `/big?n=N`: N바이트 바이너리 하나를 보낸다.
    //  - `/fragment`: 조각 사이에 ping을 끼운 메시지 넷을 보낸다. 넷째는 한 글자를 바이트 중간에서 가른다.
    //  - `/badutf8`: UTF-8이 아닌 텍스트를 보낸다.
    //  - `/badframe`: mask를 켠 frame을 보낸다 (서버가 보내는 frame은 mask를 켜지 못한다, RFC 6455 5.1).
    //  - `/silent`: Close에 답하지 않는다.
    //  - `/noread`: 연 뒤 아무것도 읽지 않는다. client의 보내기는 TCP 버퍼가 차면 멈춘다.
    //  - `/patient`: 받은 것을 되돌려 주며, client가 1분 넘게 조용해도 남아 ping에 답한다.
    class websocket_test_server
    {
    public:
        // 요청 글 전체를 받아 응답 글 전체를 돌려준다. 연결의 thread에서 불린다.
        using responder = std::function<std::string(const std::string&)>;

        websocket_test_server()
            : websocket_test_server { responder {} }
        {
        }

        explicit websocket_test_server(responder respond)
            : respond_ { std::move(respond) }
        {
            sockets_ready_ = loopback_socket::startup();
            if (sockets_ready_ == false)
                return;
            listener_ = loopback_socket::bind_loopback(true, port_);
            if (listener_ != loopback_no_socket)
                acceptor_ = std::thread { [this] { accept_loop(); } };
        }

        websocket_test_server(const websocket_test_server&) = delete;
        websocket_test_server& operator=(const websocket_test_server&) = delete;

        ~websocket_test_server()
        {
            stopping_.store(true);
            if (acceptor_.joinable())
                acceptor_.join();
            {
                const std::scoped_lock lock { mutex_ };
                for (const std::uintptr_t socket : sockets_)
                    loopback_socket::shutdown_both(socket);
            }
            for (std::thread& worker : workers_)
                worker.join();
            for (const std::uintptr_t socket : sockets_)
                loopback_socket::close(socket);
            if (listener_ != loopback_no_socket)
                loopback_socket::close(listener_);
            if (sockets_ready_)
                loopback_socket::cleanup();
        }

        // 0이면 서버를 세우지 못했다.
        [[nodiscard]] std::uint16_t port() const noexcept
        {
            return port_;
        }

        [[nodiscard]] std::u8string url(const std::string_view path, const std::string_view scheme = "ws") const
        {
            const std::string text { std::string { scheme } + "://127.0.0.1:" + std::to_string(port_) + std::string { path } };
            return { text.begin(), text.end() };
        }

        // 지금까지 읽은 upgrade 요청의 글이다.
        [[nodiscard]] std::vector<std::string> requests() const
        {
            const std::scoped_lock lock { mutex_ };
            return requests_;
        }

        // 지금까지 읽은 upgrade 요청의 수다.
        [[nodiscard]] int upgrades() const noexcept
        {
            return upgrades_.load();
        }

        // 지금까지 client에게서 받은 pong의 수다.
        [[nodiscard]] int pongs() const noexcept
        {
            return pongs_.load();
        }

    private:
        struct frame
        {
            bool final { true };
            std::uint8_t opcode { 0 };
            std::vector<std::uint8_t> payload {};
        };

        void accept_loop()
        {
            while (stopping_.load() == false)
            {
                bool failed { false };
                if (loopback_socket::wait_readable(listener_, std::chrono::milliseconds { 50 }, failed) == false)
                {
                    if (failed)
                        return;
                    continue;
                }
                bool transient { false };
                const std::uintptr_t client { loopback_socket::accept(listener_, transient) };
                if (client == loopback_no_socket)
                {
                    if (transient)
                        continue;
                    return;
                }
                const std::scoped_lock lock { mutex_ };
                sockets_.push_back(client);
                workers_.emplace_back([this, client] { serve(client); });
            }
        }

        [[nodiscard]] static std::vector<std::uint8_t> bytes_of(const std::string_view text)
        {
            return { text.begin(), text.end() };
        }

        [[nodiscard]] static std::string lowercase(std::string text)
        {
            for (char& character : text)
                if (character >= 'A' && character <= 'Z')
                    character = static_cast<char>(character - 'A' + 'a');
            return text;
        }

        [[nodiscard]] static bool read_exact(const std::uintptr_t socket, std::uint8_t* data, std::size_t size)
        {
            while (size != 0)
            {
                const loopback_socket::receive_result result { loopback_socket::receive(socket, data, size) };
                if (result.status != loopback_socket::receive_status::data)
                    return false;
                data += result.size;
                size -= result.size;
            }
            return true;
        }

        [[nodiscard]] static bool write_all(const std::uintptr_t socket, const std::span<const std::uint8_t> bytes)
        {
            std::size_t sent { 0 };
            while (sent < bytes.size())
            {
                const int written { loopback_socket::send(socket, bytes.data() + sent, bytes.size() - sent) };
                if (written <= 0)
                    return false;
                sent += static_cast<std::size_t>(written);
            }
            return true;
        }

        [[nodiscard]] static bool send_frame(const std::uintptr_t socket, const std::uint8_t opcode, const std::span<const std::uint8_t> payload, const bool final = true)
        {
            std::vector<std::uint8_t> bytes { static_cast<std::uint8_t>((final ? 0x80u : 0u) | opcode) };
            if (payload.size() < 126u)
                bytes.push_back(static_cast<std::uint8_t>(payload.size()));
            else if (payload.size() < 65536u)
            {
                bytes.push_back(126u);
                bytes.push_back(static_cast<std::uint8_t>(payload.size() >> 8u));
                bytes.push_back(static_cast<std::uint8_t>(payload.size()));
            }
            else
            {
                bytes.push_back(127u);
                for (int shift { 56 }; shift >= 0; shift -= 8)
                    bytes.push_back(static_cast<std::uint8_t>(static_cast<std::uint64_t>(payload.size()) >> shift));
            }
            bytes.insert(bytes.end(), payload.begin(), payload.end());
            return write_all(socket, bytes);
        }

        // 125바이트까지의 텍스트 frame을 mask를 켜서 보낸다.
        [[nodiscard]] static bool send_masked_text(const std::uintptr_t socket, const std::string_view text)
        {
            constexpr std::array<std::uint8_t, 4> mask { 0x11, 0x22, 0x33, 0x44 };
            std::vector<std::uint8_t> bytes { std::uint8_t { 0x81 }, static_cast<std::uint8_t>(0x80u | text.size()) };
            bytes.insert(bytes.end(), mask.begin(), mask.end());
            for (std::size_t index { 0 }; index < text.size(); ++index)
                bytes.push_back(static_cast<std::uint8_t>(static_cast<std::uint8_t>(text[index]) ^ mask[index % 4u]));
            return write_all(socket, bytes);
        }

        [[nodiscard]] static bool send_close(const std::uintptr_t socket, const std::uint16_t code, const std::string_view reason)
        {
            std::vector<std::uint8_t> payload { static_cast<std::uint8_t>(code >> 8u), static_cast<std::uint8_t>(code) };
            payload.insert(payload.end(), reason.begin(), reason.end());
            return send_frame(socket, 8u, payload);
        }

        [[nodiscard]] static std::optional<frame> read_frame(const std::uintptr_t socket)
        {
            std::array<std::uint8_t, 2> head {};
            if (read_exact(socket, head.data(), head.size()) == false)
                return std::nullopt;
            frame result {};
            result.final = (head[0] & 0x80u) != 0;
            result.opcode = static_cast<std::uint8_t>(head[0] & 0x0Fu);
            std::uint64_t length { static_cast<std::uint64_t>(head[1] & 0x7Fu) };
            if (length == 126u || length == 127u)
            {
                std::array<std::uint8_t, 8> extended {};
                const std::size_t size { length == 126u ? 2u : 8u };
                if (read_exact(socket, extended.data(), size) == false)
                    return std::nullopt;
                length = 0;
                for (std::size_t index { 0 }; index < size; ++index)
                    length = (length << 8u) | extended[index];
            }
            std::array<std::uint8_t, 4> mask {};
            const bool masked { (head[1] & 0x80u) != 0 };
            if (masked && read_exact(socket, mask.data(), mask.size()) == false)
                return std::nullopt;
            result.payload.resize(static_cast<std::size_t>(length));
            if (read_exact(socket, result.payload.data(), result.payload.size()) == false)
                return std::nullopt;
            if (masked)
                for (std::size_t index { 0 }; index < result.payload.size(); ++index)
                    result.payload[index] ^= mask[index % 4u];
            return result;
        }

        // client가 끊을 때까지(또는 받기 시한까지) 오는 것을 읽어 버린다.
        static void drain(const std::uintptr_t socket)
        {
            std::array<std::uint8_t, 1> ignored {};
            while (read_exact(socket, ignored.data(), ignored.size()))
            {
            }
        }

        // 핸드셰이크를 `request`에 읽고 경로를 돌려준다. upgrade 요청이 아니면 빈 글이다.
        [[nodiscard]] static std::string read_handshake(const std::uintptr_t socket, std::string& request, std::string& key)
        {
            std::array<char, 1024> buffer {};
            while (request.find("\r\n\r\n") == std::string::npos)
            {
                const loopback_socket::receive_result result { loopback_socket::receive(socket, buffer.data(), buffer.size()) };
                if (result.status != loopback_socket::receive_status::data)
                    return {};
                request.append(buffer.data(), result.size);
            }
            const std::size_t target_start { request.find(' ') + 1u };
            const std::string target { request.substr(target_start, request.find(' ', target_start) - target_start) };
            const std::string lower { lowercase(request) };
            const std::size_t at { lower.find("\r\nsec-websocket-key:") };
            if (at == std::string::npos)
                return {};
            std::size_t value { at + std::string_view { "\r\nsec-websocket-key:" }.size() };
            while (request[value] == ' ')
                ++value;
            key = request.substr(value, request.find("\r\n", value) - value);
            return target;
        }

        // 조각난 메시지 넷이다. 첫 메시지는 조각 둘 사이에 ping을 끼운다.
        [[nodiscard]] static bool send_fragments(const std::uintptr_t socket)
        {
            const std::string korean { reinterpret_cast<const char*>(u8"한글 ✓") };
            const bool first { send_frame(socket, 1u, bytes_of("hello "), false) && send_frame(socket, 9u, bytes_of("p")) && send_frame(socket, 0u, bytes_of("world")) };
            const bool empty { first && send_frame(socket, 1u, {}) && send_frame(socket, 2u, {}) };
            return empty && send_frame(socket, 1u, bytes_of(korean.substr(0, 2)), false) && send_frame(socket, 0u, bytes_of(korean.substr(2)));
        }

        void serve(const std::uintptr_t socket)
        {
            loopback_socket::set_receive_timeout(socket, std::chrono::seconds { 20 });
            std::string request {};
            std::string key {};
            const std::string target { read_handshake(socket, request, key) };
            if (target.empty())
                return;
            upgrades_.fetch_add(1);
            {
                const std::scoped_lock lock { mutex_ };
                requests_.push_back(request);
            }
            if (target == "/patient")
                loopback_socket::set_receive_timeout(socket, std::chrono::seconds { 90 });
            if (respond_)
            {
                const std::string response { respond_(request) };
                if (write_all(socket, bytes_of(response)) == false)
                    return;
                // 101이 아니면 답이 끝났음을 알린다. 101이면 client가 끊을 때까지 연다.
                if (response.starts_with("HTTP/1.1 101 ") == false)
                    loopback_socket::shutdown_send(socket);
                drain(socket);
                return;
            }
            if (target == "/reject")
            {
                constexpr std::string_view refusal { "HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n" };
                static_cast<void>(write_all(socket, bytes_of(refusal)));
                loopback_socket::shutdown_send(socket);
                return;
            }
            if (target == "/mute")
            {
                drain(socket);
                return;
            }
            if (write_all(socket, bytes_of(websocket_switching_protocols(key))) == false)
                return;

            if (target == "/noread")
            {
                while (stopping_.load() == false)
                    std::this_thread::sleep_for(std::chrono::milliseconds { 20 });
                return;
            }
            if (target == "/drop")
            {
                loopback_socket::shutdown_send(socket);
                return;
            }
            if (target == "/remoteclose" && send_close(socket, 4001, "bye") == false)
                return;
            if (target.starts_with("/big?n="))
            {
                const std::vector<std::uint8_t> big(static_cast<std::size_t>(std::stoul(target.substr(7))), std::uint8_t { 0x5A });
                if (send_frame(socket, 2u, big) == false)
                    return;
            }
            if (target == "/fragment" && send_fragments(socket) == false)
                return;
            if (target == "/badutf8")
            {
                constexpr std::array<std::uint8_t, 2> broken { 0xC3, 0x28 };
                if (send_frame(socket, 1u, broken) == false)
                    return;
            }
            if (target == "/badframe" && send_masked_text(socket, "masked") == false)
                return;

            while (stopping_.load() == false)
            {
                const std::optional<frame> received { read_frame(socket) };
                if (received.has_value() == false)
                    return;
                if (received->opcode == 8u)
                {
                    if (target != "/silent")
                    {
                        static_cast<void>(send_frame(socket, 8u, received->payload));
                        loopback_socket::shutdown_send(socket);
                    }
                    continue;
                }
                if (received->opcode == 9u)
                {
                    static_cast<void>(send_frame(socket, 10u, received->payload));
                    continue;
                }
                if (received->opcode == 10u)
                {
                    pongs_.fetch_add(1);
                    continue;
                }
                const std::string text { received->payload.begin(), received->payload.end() };
                if (text == "ping-me")
                {
                    static_cast<void>(send_frame(socket, 9u, bytes_of("asked")));
                    continue;
                }
                if (text.starts_with("close:"))
                {
                    static_cast<void>(send_close(socket, static_cast<std::uint16_t>(std::stoul(text.substr(6))), "asked"));
                    continue;
                }
                if (send_frame(socket, received->opcode, received->payload, received->final) == false)
                    return;
            }
        }

        responder respond_ {};
        std::uintptr_t listener_ { loopback_no_socket };
        std::uint16_t port_ { 0 };
        bool sockets_ready_ { false };
        std::atomic<bool> stopping_ { false };
        std::atomic<int> upgrades_ { 0 };
        std::atomic<int> pongs_ { 0 };
        std::thread acceptor_ {};
        mutable std::mutex mutex_ {};
        std::vector<std::string> requests_ {};
        std::vector<std::uintptr_t> sockets_ {};
        std::vector<std::thread> workers_ {};
    };
}

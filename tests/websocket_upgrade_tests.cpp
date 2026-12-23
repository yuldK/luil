#include "luil/net/websocket_client.h"

#include "loopback_socket.h"
#include "websocket_handshake.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

// 진짜 전송이 upgrade 요청에 무엇을 싣고 서버의 답을 어떻게 받는지 되돌이 서버로 본다.
// 공용 규칙과 협상 결과의 판정은 전송 대역을 쓰는 core test에 있다 (websocket_client_tests.cpp).
namespace {
    using namespace std::chrono_literals;
    using luil::net::http_error_kind;
    using luil::net::websocket_client;
    using luil::net::websocket_event;
    using luil::net::websocket_event_kind;
    using luil::net::websocket_request;
    namespace loopback = luil::testing::loopback_socket;

    [[nodiscard]] std::string lowercase(std::string_view text)
    {
        std::string result { text };
        for (char& character : result)
            if (character >= 'A' && character <= 'Z')
                character = static_cast<char>(character - 'A' + 'a');
        return result;
    }

    // 요청에서 그 이름의 헤더 값을 온 차례대로 모은다. 이름은 소문자로 넘긴다.
    [[nodiscard]] std::vector<std::string> header_values(const std::string& request, const std::string_view name)
    {
        std::vector<std::string> values {};
        std::size_t line { request.find("\r\n") };
        while (line != std::string::npos)
        {
            line += 2u;
            const std::size_t end { request.find("\r\n", line) };
            if (end == std::string::npos || end == line)
                break;
            const std::size_t colon { request.find(':', line) };
            if (colon < end && lowercase(std::string_view { request }.substr(line, colon - line)) == name)
            {
                std::size_t value { colon + 1u };
                while (value < end && request[value] == ' ')
                    ++value;
                values.push_back(request.substr(value, end - value));
            }
            line = end;
        }
        return values;
    }

    [[nodiscard]] std::string switching_protocols(const std::string& request, const std::string_view extra = {})
    {
        const std::vector<std::string> key { header_values(request, "sec-websocket-key") };
        return "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: "
            + luil::testing::websocket_accept(key.empty() ? std::string {} : key.front()) + "\r\n" + std::string { extra } + "\r\n";
    }

    // 요청 하나를 받아 적어 둔 답을 쓰고, client가 끊을 때까지 연결을 붙드는 서버다. 한 번에 한 연결이다.
    class upgrade_server
    {
    public:
        explicit upgrade_server(std::function<std::string(const std::string&)> respond)
            : respond_ { std::move(respond) }
        {
            sockets_ready_ = loopback::startup();
            if (sockets_ready_ == false)
                return;
            listener_ = loopback::bind_loopback(true, port_);
            if (listener_ != luil::testing::loopback_no_socket)
                acceptor_ = std::thread { [this] { serve(); } };
        }

        upgrade_server(const upgrade_server&) = delete;
        upgrade_server& operator=(const upgrade_server&) = delete;

        ~upgrade_server()
        {
            stopping_.store(true);
            if (acceptor_.joinable())
                acceptor_.join();
            if (listener_ != luil::testing::loopback_no_socket)
                loopback::close(listener_);
            if (sockets_ready_)
                loopback::cleanup();
        }

        [[nodiscard]] std::uint16_t port() const noexcept
        {
            return port_;
        }

        [[nodiscard]] std::u8string url(const std::string_view scheme = "ws") const
        {
            const std::string text { std::string { scheme } + "://127.0.0.1:" + std::to_string(port_) + "/socket" };
            return { text.begin(), text.end() };
        }

        [[nodiscard]] std::vector<std::string> requests() const
        {
            const std::scoped_lock lock { mutex_ };
            return requests_;
        }

    private:
        void serve()
        {
            while (stopping_.load() == false)
            {
                bool failed { false };
                if (loopback::wait_readable(listener_, 20ms, failed) == false)
                {
                    if (failed)
                        return;
                    continue;
                }
                bool transient { false };
                const std::uintptr_t client { loopback::accept(listener_, transient) };
                if (client == luil::testing::loopback_no_socket)
                {
                    if (transient)
                        continue;
                    return;
                }
                answer(client);
                loopback::close(client);
            }
        }

        void answer(const std::uintptr_t client)
        {
            loopback::set_receive_timeout(client, 20ms);
            std::array<char, 1024> buffer {};
            std::string request {};
            bool answered { false };
            while (stopping_.load() == false)
            {
                const loopback::receive_result result { loopback::receive(client, buffer.data(), buffer.size()) };
                if (result.status == loopback::receive_status::timed_out)
                    continue;
                if (result.status != loopback::receive_status::data)
                    return;
                if (answered)
                    continue;
                request.append(buffer.data(), result.size);
                if (request.find("\r\n\r\n") == std::string::npos)
                    continue;
                {
                    const std::scoped_lock lock { mutex_ };
                    requests_.push_back(request);
                }
                const std::string response { respond_(request) };
                std::size_t sent { 0 };
                while (sent < response.size())
                {
                    const int written { loopback::send(client, response.data() + sent, response.size() - sent) };
                    if (written <= 0)
                        return;
                    sent += static_cast<std::size_t>(written);
                }
                answered = true;
                // 101이 아니면 답이 끝났음을 알린다. 101이면 client가 끊을 때까지 연다.
                if (response.starts_with("HTTP/1.1 101 ") == false)
                    loopback::shutdown_send(client);
            }
        }

        std::function<std::string(const std::string&)> respond_ {};
        std::uintptr_t listener_ { luil::testing::loopback_no_socket };
        std::uint16_t port_ { 0 };
        bool sockets_ready_ { false };
        std::atomic<bool> stopping_ { false };
        std::thread acceptor_ {};
        mutable std::mutex mutex_ {};
        std::vector<std::string> requests_ {};
    };

    // 연결을 시작하고 `opened`나 `closed`가 올 때까지의 이벤트를 모은다.
    struct connection
    {
        std::mutex mutex {};
        std::condition_variable changed {};
        std::vector<websocket_event> events {};
        std::unique_ptr<websocket_client> client {};

        explicit connection(websocket_request request)
        {
            std::u8string error {};
            client = websocket_client::create(std::move(request), {
                .deliver = [this](websocket_event event) {
                    {
                        const std::scoped_lock lock { mutex };
                        events.push_back(std::move(event));
                    }
                    changed.notify_all();
                },
            }, error);
            REQUIRE(client != nullptr);
            std::unique_lock lock { mutex };
            REQUIRE(changed.wait_for(lock, 10s, [this] { return events.empty() == false; }));
        }

        connection(const connection&) = delete;
        connection& operator=(const connection&) = delete;

        ~connection()
        {
            client->stop();
        }

        [[nodiscard]] websocket_event first()
        {
            const std::scoped_lock lock { mutex };
            return events.front();
        }
    };
}

TEST_CASE("WebSocket upgrade sends the app's headers and reports the selected subprotocol", "[net][websocket]")
{
    std::u8string selected {};
    SECTION("the server selects a requested subprotocol")
    {
        selected = u8"chat.v1";
    }
    SECTION("the server selects nothing")
    {
    }
    const std::string line { selected.empty() ? std::string {} : "Sec-WebSocket-Protocol: " + std::string { selected.begin(), selected.end() } + "\r\n" };
    upgrade_server server { [&](const std::string& request) { return switching_protocols(request, line); } };
    REQUIRE(server.port() != 0);

    const websocket_request request {
        .url = server.url(),
        .headers = { { u8"Authorization", u8"Bearer t0k.en" }, { u8"User-Agent", u8"probe/1.0" }, { u8"Cookie", u8"a=1; b=2" } },
        .subprotocols = { u8"chat.v2", u8"chat.v1" },
    };
    connection socket { request };
    const websocket_event event { socket.first() };
    CHECK(event.kind == websocket_event_kind::opened);
    CHECK(event.subprotocol == selected);

    const std::vector<std::string> requests { server.requests() };
    REQUIRE(requests.size() == 1u);
    CHECK(header_values(requests[0], "authorization") == std::vector<std::string> { "Bearer t0k.en" });
    CHECK(header_values(requests[0], "user-agent") == std::vector<std::string> { "probe/1.0" });
    CHECK(header_values(requests[0], "cookie") == std::vector<std::string> { "a=1; b=2" });
    CHECK(header_values(requests[0], "sec-websocket-protocol") == std::vector<std::string> { "chat.v2, chat.v1" });
    CHECK(header_values(requests[0], "host").size() == 1u);
    CHECK(header_values(requests[0], "upgrade").size() == 1u);
}

TEST_CASE("WebSocket upgrade sends a header whose value is empty", "[net][websocket]")
{
    upgrade_server server { [](const std::string& request) { return switching_protocols(request); } };
    REQUIRE(server.port() != 0);

    // 빈 줄이 앞뒤 헤더를 밀어내지 않는다. 빈칸만 있는 값도 선 위에서는 빈 값이다.
    const websocket_request request {
        .url = server.url(),
        .headers = { { u8"X-Before", u8"1" }, { u8"X-Trace", u8"" }, { u8"X-Blank", u8" " }, { u8"X-After", u8"2" } },
    };
    connection socket { request };
    const websocket_event event { socket.first() };
    CHECK(event.kind == websocket_event_kind::opened);

    const std::vector<std::string> requests { server.requests() };
    REQUIRE(requests.size() == 1u);
    CHECK(header_values(requests[0], "x-before") == std::vector<std::string> { "1" });
    const std::vector<std::string> empty { header_values(requests[0], "x-trace") };
    REQUIRE(empty.size() == 1u);
    CHECK(empty[0].empty());
    const std::vector<std::string> blank { header_values(requests[0], "x-blank") };
    REQUIRE(blank.size() == 1u);
    CHECK(blank[0].find_first_not_of(' ') == std::string::npos);
    CHECK(header_values(requests[0], "x-after") == std::vector<std::string> { "2" });
}

#if defined(_WIN32)
// WinHTTP는 `User-Agent`를 스스로 채우고 빈 값을 "지워라"로 읽는다. 기본값이 다시 끼어들지 않는지 본다.
TEST_CASE("WebSocket upgrade replaces the default User-Agent with an empty one", "[net][websocket]")
{
    std::u8string agent {};
    SECTION("nothing")
    {
    }
    SECTION("only a space and a tab")
    {
        agent = u8" \t";
    }
    upgrade_server server { [](const std::string& request) { return switching_protocols(request); } };
    REQUIRE(server.port() != 0);
    connection socket { { .url = server.url(), .headers = { { u8"User-Agent", agent } } } };
    CHECK(socket.first().kind == websocket_event_kind::opened);
    const std::vector<std::string> requests { server.requests() };
    REQUIRE(requests.size() == 1u);
    INFO(requests[0]);
    const std::vector<std::string> sent { header_values(requests[0], "user-agent") };
    REQUIRE(sent.size() == 1u);
    CHECK(sent[0].find_first_not_of(" \t") == std::string::npos);
}
#endif

TEST_CASE("WebSocket upgrade without app headers offers no subprotocol", "[net][websocket]")
{
    upgrade_server server { [](const std::string& request) { return switching_protocols(request); } };
    REQUIRE(server.port() != 0);
    connection socket { { .url = server.url() } };
    CHECK(socket.first().kind == websocket_event_kind::opened);
    const std::vector<std::string> requests { server.requests() };
    REQUIRE(requests.size() == 1u);
    CHECK(header_values(requests[0], "sec-websocket-protocol").empty());
    CHECK(header_values(requests[0], "authorization").empty());
}

TEST_CASE("WebSocket upgrade fails when the server selects a subprotocol that was not requested", "[net][websocket]")
{
    websocket_request request {};
    std::string line { "Sec-WebSocket-Protocol: other\r\n" };
    SECTION("something else was requested")
    {
        request.subprotocols = { u8"chat" };
    }
    SECTION("nothing was requested")
    {
    }
    SECTION("the requested one is followed by another line")
    {
        request.subprotocols = { u8"chat" };
        line = "Sec-WebSocket-Protocol: chat\r\nSec-WebSocket-Protocol: other\r\n";
    }
    upgrade_server server { [&](const std::string& received) { return switching_protocols(received, line); } };
    REQUIRE(server.port() != 0);
    request.url = server.url();

    connection socket { std::move(request) };
    const websocket_event event { socket.first() };
    CHECK(event.kind == websocket_event_kind::closed);
    CHECK(event.close_code == 1006);
    CHECK_FALSE(event.error.empty());
}

TEST_CASE("WebSocket upgrade does not follow a redirect", "[net][websocket]")
{
    upgrade_server other { [](const std::string& request) { return switching_protocols(request); } };
    REQUIRE(other.port() != 0);
    std::string status {};
    SECTION("301 to a ws address")
    {
        status = "301 Moved Permanently";
    }
    SECTION("302 to a ws address")
    {
        status = "302 Found";
    }
    SECTION("307 to a ws address")
    {
        status = "307 Temporary Redirect";
    }
    std::string scheme { "ws" };
    SECTION("302 to an http address")
    {
        status = "302 Found";
        scheme = "http";
    }
    const std::u8string target { other.url(scheme) };
    const std::string redirect {
        "HTTP/1.1 " + status + "\r\nLocation: " + std::string { target.begin(), target.end() }
        + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"
    };
    upgrade_server server { [&](const std::string&) { return redirect; } };
    REQUIRE(server.port() != 0);

    {
        connection socket { { .url = server.url(), .headers = { { u8"Authorization", u8"Bearer t" } } } };
        const websocket_event event { socket.first() };
        CHECK(event.kind == websocket_event_kind::closed);
        CHECK(event.error.kind == http_error_kind::cannot_connect);
    }
    CHECK(server.requests().size() == 1u);
    CHECK(other.requests().empty());
}

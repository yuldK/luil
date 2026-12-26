#include "luil/net/websocket_client.h"

#include "websocket_test_server.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if defined(_WIN32)
#include "net/winhttp/winhttp_error.h"

#include <windows.h>
#include <winhttp.h>
#endif

// 진짜 전송이 upgrade 요청에 무엇을 싣고 서버의 답을 어떻게 받는지 되돌이 서버로 본다.
// 공용 규칙과 협상 결과의 판정은 전송 대역을 쓰는 core test에 있다 (websocket_client_tests.cpp).
namespace {
    using namespace std::chrono_literals;
    using luil::net::http_error_kind;
    using luil::net::websocket_client;
    using luil::net::websocket_event;
    using luil::net::websocket_event_kind;
    using luil::net::websocket_request;
    using luil::testing::websocket_test_server;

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
        return luil::testing::websocket_switching_protocols(key.empty() ? std::string {} : key.front(), extra);
    }

    // 연결을 시작하고 `opened`나 `closed`가 올 때까지의 이벤트를 모은다. 서버가 되돌이 주소라 시스템 proxy를 찾지 않는다.
    struct connection
    {
        std::mutex mutex {};
        std::condition_variable changed {};
        std::vector<websocket_event> events {};
        std::unique_ptr<websocket_client> client {};

        explicit connection(websocket_request request)
        {
            request.use_system_proxy = false;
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
            REQUIRE(changed.wait_for(lock, 20s, [this] { return events.empty() == false; }));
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
    websocket_test_server server { [&](const std::string& request) { return switching_protocols(request, line); } };
    REQUIRE(server.port() != 0);

    const websocket_request request {
        .url = server.url("/socket"),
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
    websocket_test_server server { [](const std::string& request) { return switching_protocols(request); } };
    REQUIRE(server.port() != 0);

    // 빈 줄이 앞뒤 헤더를 밀어내지 않는다. 빈칸만 있는 값도 선 위에서는 빈 값이다.
    const websocket_request request {
        .url = server.url("/socket"),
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

#if defined(_WIN32) || defined(__APPLE__)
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
    websocket_test_server server { [](const std::string& request) { return switching_protocols(request); } };
    REQUIRE(server.port() != 0);
    connection socket { { .url = server.url("/socket"), .headers = { { u8"User-Agent", agent } } } };
    CHECK(socket.first().kind == websocket_event_kind::opened);
    const std::vector<std::string> requests { server.requests() };
    REQUIRE(requests.size() == 1u);
    INFO(requests[0]);
    const std::vector<std::string> sent { header_values(requests[0], "user-agent") };
    REQUIRE(sent.size() == 1u);
    CHECK(sent[0].find_first_not_of(" \t") == std::string::npos);
}
#endif

#if defined(_WIN32)
TEST_CASE("Only a WinHTTP timeout becomes a WebSocket timeout and every code is kept", "[net][websocket]")
{
    using luil::net::http_error;
    using luil::net::make_winhttp_websocket_error;
    using luil::net::websocket_phase;

    const http_error opening { make_winhttp_websocket_error(ERROR_WINHTTP_TIMEOUT, websocket_phase::opening) };
    CHECK(opening.kind == http_error_kind::timed_out);
    CHECK((opening.message == u8"The WebSocket connection timed out."));
    CHECK(opening.native_error == ERROR_WINHTTP_TIMEOUT);

    const http_error opened { make_winhttp_websocket_error(ERROR_WINHTTP_TIMEOUT, websocket_phase::opened) };
    CHECK(opened.kind == http_error_kind::timed_out);
    CHECK((opened.message == u8"The WebSocket peer stopped responding."));
    CHECK(opened.native_error == ERROR_WINHTTP_TIMEOUT);

    constexpr unsigned long others[] {
        NO_ERROR,
        ERROR_WINHTTP_CANNOT_CONNECT,
        ERROR_WINHTTP_NAME_NOT_RESOLVED,
        ERROR_WINHTTP_CONNECTION_ERROR,
        ERROR_WINHTTP_SECURE_FAILURE,
        ERROR_WINHTTP_OPERATION_CANCELLED,
        ERROR_INVALID_OPERATION,
    };

    for (const unsigned long code : others)
    {
        for (const websocket_phase phase : { websocket_phase::opening, websocket_phase::opened })
        {
            CAPTURE(code);
            const http_error failure { make_winhttp_websocket_error(code, phase) };
            CHECK(failure.kind == http_error_kind::system_error);
            CHECK((failure.message == u8"WinHTTP WebSocket operation failed."));
            CHECK(failure.native_error == code);
        }
    }
}
#endif

#if defined(_WIN32) || defined(__APPLE__)
TEST_CASE("WebSocket reports a server that never answers the upgrade as timed out", "[net][websocket]")
{
    websocket_test_server server {};
    REQUIRE(server.port() != 0);
    connection socket { { .url = server.url("/mute"), .connect_timeout = 300ms } };
    const websocket_event event { socket.first() };
    CHECK(event.kind == websocket_event_kind::closed);
    CHECK(event.close_code == 1006);
    CHECK(event.error.kind == http_error_kind::timed_out);
    CHECK((event.error.message == u8"The WebSocket connection timed out."));
#if defined(_WIN32)
    CHECK(event.error.native_error == ERROR_WINHTTP_TIMEOUT);
#endif
    CHECK(server.upgrades() == 1);
}
#endif

TEST_CASE("WebSocket upgrade without app headers offers no subprotocol", "[net][websocket]")
{
    websocket_test_server server { [](const std::string& request) { return switching_protocols(request); } };
    REQUIRE(server.port() != 0);
    connection socket { { .url = server.url("/socket") } };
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
    websocket_test_server server { [&](const std::string& received) { return switching_protocols(received, line); } };
    REQUIRE(server.port() != 0);
    request.url = server.url("/socket");

    connection socket { std::move(request) };
    const websocket_event event { socket.first() };
    CHECK(event.kind == websocket_event_kind::closed);
    CHECK(event.close_code == 1006);
    CHECK_FALSE(event.error.empty());
#if defined(__APPLE__)
    CHECK(event.error.kind == http_error_kind::cannot_connect);
#endif
}

TEST_CASE("WebSocket upgrade does not follow a redirect", "[net][websocket]")
{
    websocket_test_server other { [](const std::string& request) { return switching_protocols(request); } };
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
    const std::u8string target { other.url("/socket", scheme) };
    const std::string redirect {
        "HTTP/1.1 " + status + "\r\nLocation: " + std::string { target.begin(), target.end() }
        + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"
    };
    websocket_test_server server { [&](const std::string&) { return redirect; } };
    REQUIRE(server.port() != 0);

    {
        connection socket { { .url = server.url("/socket"), .headers = { { u8"Authorization", u8"Bearer t" } } } };
        const websocket_event event { socket.first() };
        CHECK(event.kind == websocket_event_kind::closed);
        CHECK(event.error.kind == http_error_kind::cannot_connect);
    }
    CHECK(server.requests().size() == 1u);
    CHECK(other.requests().empty());
}

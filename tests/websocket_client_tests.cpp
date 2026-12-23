#include "net/http_request_rules.h"
#include "net/websocket_transport.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>

namespace {
    using namespace std::chrono_literals;
    using namespace luil::net;

    struct transport_state
    {
        std::mutex mutex {};
        std::condition_variable changed {};
        bool opened { false };
        bool peer_ready { false };
        bool peer_delivered { false };
        bool send_released { false };
        bool close_released { false };
        bool close_fails { false };
        bool shutdown { false };
        int sends { 0 };
        int closes { 0 };
        std::uint16_t sent_code { 0 };
        std::u8string sent_reason {};
        // 서버가 고른 것으로 내놓을 subprotocol이다. 연결을 시작하기 전에 적는다.
        std::u8string selected {};
        // `open`이 받은 헤더와 `opened` 이벤트가 말한 subprotocol이다.
        std::vector<http_header> open_headers {};
        std::u8string opened_subprotocol {};
        std::optional<websocket_event> closed {};

        template<typename predicate_type>
        bool wait(const predicate_type& predicate)
        {
            std::unique_lock lock { mutex };
            return changed.wait_for(lock, 2s, predicate);
        }

        void signal(bool& flag)
        {
            const std::scoped_lock lock { mutex };
            flag = true;
            changed.notify_all();
        }
    };

    thread_local transport_state* next_transport {};
    thread_local int transport_creations { 0 };

    class fake_transport final : public websocket_transport
    {
    public:
        explicit fake_transport(transport_state& state) : state_ { state }
        {
        }

        bool open(const websocket_request& request, std::size_t, http_error&) override
        {
            const std::scoped_lock lock { state_.mutex };
            state_.open_headers = request.headers;
            return true;
        }

        std::u8string subprotocol() const override
        {
            const std::scoped_lock lock { state_.mutex };
            return state_.selected;
        }

        bool receive(websocket_packet& packet, std::size_t, http_error&) override
        {
            std::unique_lock lock { state_.mutex };
            if (state_.changed.wait_for(lock, 5s, [&] { return state_.shutdown || state_.peer_ready; }) == false
                || state_.shutdown)
                return false;
            packet.closed = true;
            packet.code = 1001;
            packet.bytes = { 'p', 'e', 'e', 'r' };
            state_.peer_delivered = true;
            state_.changed.notify_all();
            return true;
        }

        bool send(std::span<const std::uint8_t>, bool, http_error&) override
        {
            std::unique_lock lock { state_.mutex };
            ++state_.sends;
            state_.changed.notify_all();
            return state_.changed.wait_for(lock, 5s, [&] { return state_.shutdown || state_.send_released; })
                && state_.shutdown == false;
        }

        bool close(const std::uint16_t code, const std::u8string_view reason, http_error&) override
        {
            std::unique_lock lock { state_.mutex };
            ++state_.closes;
            state_.sent_code = code;
            state_.sent_reason = reason;
            state_.changed.notify_all();
            return state_.changed.wait_for(lock, 5s, [&] { return state_.shutdown || state_.close_released; })
                && state_.shutdown == false && state_.close_fails == false;
        }

        void shutdown() noexcept override
        {
            state_.signal(state_.shutdown);
        }

    private:
        transport_state& state_;
    };

    struct client_fixture
    {
        transport_state state {};
        std::unique_ptr<websocket_client> client {};

        void start(const std::chrono::milliseconds timeout = 500ms)
        {
            connect({ .url = u8"ws://test.invalid/" }, timeout);
            REQUIRE(state.wait([&] { return state.opened; }));
        }

        // 연결을 시작하기만 한다. 열리지 않는 갈래를 보는 test가 쓴다.
        void connect(websocket_request request, const std::chrono::milliseconds timeout = 500ms)
        {
            next_transport = &state;
            std::u8string error {};
            client = websocket_client::create(std::move(request), {
                .deliver = [&](websocket_event event) {
                    const std::scoped_lock lock { state.mutex };
                    if (event.kind == websocket_event_kind::opened)
                    {
                        state.opened = true;
                        state.opened_subprotocol = event.subprotocol;
                    }
                    if (event.kind == websocket_event_kind::closed)
                        state.closed = std::move(event);
                    state.changed.notify_all();
                },
                .max_pending_messages = 16384,
                .close_timeout = timeout,
            }, error);
            next_transport = nullptr;
            REQUIRE(client != nullptr);
        }

        void finish()
        {
            REQUIRE(state.wait([&] { return state.closed.has_value(); }));
            client->stop();
        }
    };
}

namespace luil::net {
    std::unique_ptr<websocket_transport> make_websocket_transport()
    {
        ++transport_creations;
#if defined(LUIL_TESTS_ANDROID_WEBSOCKET)
        if (next_transport == nullptr)
            return make_android_websocket_transport();
#endif
        return std::make_unique<fake_transport>(*next_transport);
    }
}

TEST_CASE("WebSocket authority validation precedes transport creation", "[websocket][url]")
{
    for (const auto* url : { u8"ws://", u8"ws:///path", u8"wss://?q", u8"ws://:80", u8"ws://host:"
        , u8"ws://host:0", u8"ws://host:65536", u8"ws://host:9x", u8"ws://host:80:2", u8"ws://user@host"
        , u8"ws://::1", u8"ws://[]", u8"ws://[broken]", u8"ws://[::1", u8"ws://[::1]extra", u8"wss://[1::2::3]"
        , u8"ws://[::ffff:192.168.0.256]", u8"ws://[::1]:", u8"ws://[::1]:-1"
        // 영역 표시는 `%25`로 적은 것만 받고, 이름이 비거나 예약 글자가 끼면 받지 않는다.
        , u8"ws://[fe80::1%eth0]", u8"ws://[fe80::1%25]", u8"ws://[%25eth0]", u8"ws://[fe80::1%25eth0%25x]", u8"ws://[fe80::1%25eth:0]"
        , u8"ws://[fe80::zz%25eth0]", u8"ws://host%25eth0:80:1"
    })
    {
        transport_state state {};
        next_transport = &state;
        std::u8string error {};
        const int before { transport_creations };
        const auto client { websocket_client::create({ .url = url }, {}, error) };
        next_transport = nullptr;
        CHECK(client == nullptr);
        CHECK_FALSE(error.empty());
        CHECK(transport_creations == before);
    }
    for (const auto* url : { u8"ws://localhost", u8"wss://example.org:65535/path?email=a@b", u8"ws://[::1]:1/?q"
        , u8"ws://[2001:db8::1]", u8"ws://[::ffff:192.0.2.1]", u8"ws://[0:0:0:0:0:0:0:1]"
        , u8"ws://[fe80::1%25eth0]", u8"wss://[fe80::1%2512]:8443/path", u8"ws://[fe80::1%25wlan-0.1_a~]:1/?q"
    })
    {
        transport_state state {};
        next_transport = &state;
        std::u8string error {};
        const auto client { websocket_client::create({ .url = url }, {}, error) };
        next_transport = nullptr;
        REQUIRE(client != nullptr);
        CHECK(error.empty());
        client->stop();
    }
}

TEST_CASE("WebSocket sends one peer Close response before reporting a clean close", "[websocket]")
{
    client_fixture fixture {};
    fixture.state.close_released = true;
    fixture.start(0ms);
    fixture.state.signal(fixture.state.peer_ready);
    fixture.finish();
    CHECK(fixture.state.closes == 1);
    CHECK(fixture.state.sent_code == 1001);
    CHECK(fixture.state.sent_reason == u8"peer");
    CHECK(fixture.state.closed->close_code == 1001);
    CHECK(fixture.state.closed->close_reason == u8"peer");
    CHECK(fixture.state.closed->error.empty());
}

TEST_CASE("A peer WebSocket Close takes priority over pending data", "[websocket]")
{
    client_fixture fixture {};
    fixture.state.close_released = true;
    fixture.start(1500ms);
    REQUIRE(fixture.client->send_text(u8"in progress"));
    REQUIRE(fixture.state.wait([&] { return fixture.state.sends == 1; }));
    REQUIRE(fixture.client->send_text(u8"queued"));
    fixture.state.signal(fixture.state.peer_ready);

    // 쓰기 스레드가 붙잡혀 있고 큐 상한에 한참 못 미치므로, 거절을 보면 reader가 Close를 받았음을 알 수 있다.
    const auto deadline { std::chrono::steady_clock::now() + 1s };
    bool accepted { true };
    while (accepted && std::chrono::steady_clock::now() < deadline)
    {
        accepted = fixture.client->send_text({});
        if (accepted)
            std::this_thread::sleep_for(1ms);
    }
    REQUIRE_FALSE(accepted);
    {
        const std::scoped_lock lock { fixture.state.mutex };
        CHECK(fixture.state.closes == 0);
    }
    fixture.state.signal(fixture.state.send_released);
    fixture.finish();
    CHECK(fixture.state.sends == 1);
    CHECK(fixture.state.closes == 1);
    CHECK(fixture.state.sent_code == 1001);
    CHECK(fixture.state.closed->error.empty());
}

TEST_CASE("A queued local WebSocket Close cannot complete the exchange while data is blocked", "[websocket]")
{
    client_fixture fixture {};
    fixture.start(100ms);
    REQUIRE(fixture.client->send_text(u8"in progress"));
    REQUIRE(fixture.state.wait([&] { return fixture.state.sends == 1; }));
    REQUIRE(fixture.client->send_text(u8"queued"));
    REQUIRE(fixture.client->close(1000, u8"local"));
    fixture.state.signal(fixture.state.peer_ready);
    fixture.finish();

    CHECK(fixture.state.sends == 1);
    CHECK(fixture.state.closes == 0);
    CHECK(fixture.state.closed->close_code == 1006);
    CHECK(fixture.state.closed->close_reason.empty());
    CHECK(fixture.state.closed->error.kind == http_error_kind::timed_out);
}

TEST_CASE("A peer WebSocket Close waits for an in-flight local Close and uses its result", "[websocket]")
{
    client_fixture fixture {};
    SECTION("transmission succeeds")
    {
        fixture.state.close_fails = false;
    }
    SECTION("transmission fails")
    {
        fixture.state.close_fails = true;
    }
    fixture.start();
    REQUIRE(fixture.client->close(1000, u8"local"));
    REQUIRE(fixture.state.wait([&] { return fixture.state.closes == 1; }));
    fixture.state.signal(fixture.state.peer_ready);
    REQUIRE(fixture.state.wait([&] { return fixture.state.peer_delivered; }));
    fixture.state.signal(fixture.state.close_released);
    fixture.finish();

    CHECK(fixture.state.closes == 1);
    CHECK(fixture.state.sent_code == 1000);
    CHECK(fixture.state.sent_reason == u8"local");
    if (fixture.state.close_fails)
    {
        CHECK(fixture.state.closed->close_code == 1006);
        CHECK(fixture.state.closed->error.kind == http_error_kind::system_error);
    }
    else
    {
        CHECK(fixture.state.closed->close_code == 1001);
        CHECK(fixture.state.closed->close_reason == u8"peer");
        CHECK(fixture.state.closed->error.empty());
    }
}

TEST_CASE("A local WebSocket Close times out without a peer reply", "[websocket]")
{
    client_fixture fixture {};
    fixture.state.close_released = true;
    fixture.start(100ms);
    REQUIRE(fixture.client->close());
    fixture.finish();
    CHECK(fixture.state.closes == 1);
    CHECK(fixture.state.closed->close_code == 1006);
    CHECK(fixture.state.closed->error.kind == http_error_kind::timed_out);
}

TEST_CASE("WebSocket stop interrupts an in-flight send while responding to peer Close", "[websocket]")
{
    client_fixture fixture {};
    fixture.start(30s);
    REQUIRE(fixture.client->send_text(u8"in progress"));
    REQUIRE(fixture.state.wait([&] { return fixture.state.sends == 1; }));
    fixture.state.signal(fixture.state.peer_ready);
    REQUIRE(fixture.state.wait([&] { return fixture.state.peer_delivered; }));

    const auto started { std::chrono::steady_clock::now() };
    fixture.client->stop();
    CHECK(std::chrono::steady_clock::now() - started < 2s);
    CHECK(fixture.state.closes == 0);
    REQUIRE(fixture.state.closed.has_value());
    CHECK(fixture.state.closed->close_code == 1006);
    CHECK(fixture.state.closed->error.kind == http_error_kind::stopped);
}

TEST_CASE("WebSocket upgrade headers are checked, merged by name, and followed by the requested subprotocols", "[websocket][headers]")
{
    std::vector<http_header> collected {};
    http_error failure {};
    const std::vector<http_header> headers {
        { u8"Authorization", u8"Bearer a b\tc~" },
        { u8"X-Trace", u8"" },
        { u8"authorization", u8"Bearer second" },
    };
    const std::vector<std::u8string> subprotocols { u8"chat.v2", u8"chat.v1" };

    REQUIRE(collect_websocket_headers(headers, subprotocols, collected, failure));
    CHECK(failure.empty());
    // 같은 이름은 뒤의 것이 제자리에서 갈아 끼운다.
    CHECK(collected == std::vector<http_header> {
        { u8"authorization", u8"Bearer second" },
        { u8"X-Trace", u8"" },
        { u8"Sec-WebSocket-Protocol", u8"chat.v2, chat.v1" },
    });

    REQUIRE(collect_websocket_headers({}, {}, collected, failure));
    CHECK(collected.empty());
}

TEST_CASE("WebSocket upgrade refuses handshake headers, unsafe text, and bad subprotocols", "[websocket][headers]")
{
    const std::vector<http_header> refused {
        { u8"Host", u8"other.invalid" }, { u8"UPGRADE", u8"h2c" }, { u8"connection", u8"close" }, { u8"Content-Length", u8"3" }
        , { u8"Transfer-Encoding", u8"chunked" }, { u8"Sec-WebSocket-Key", u8"x" }, { u8"sec-websocket-protocol", u8"chat" }
        , { u8"SEC-WEBSOCKET-EXTENSIONS", u8"permessage-deflate" }, { u8"", u8"x" }, { u8"Bad Name", u8"x" }, { u8"X:Y", u8"x" }
        , { u8"X\r\nHost", u8"x" }, { u8"X", u8"a\r\nHost: other.invalid" }, { u8"X", u8"a\nb" }, { u8"X", std::u8string { u8"a\0b", 3 } }
        , { u8"X", u8"\x01" }, { u8"X", u8"\x7f" }, { u8"X", u8"한글" }
    };
    for (const http_header& header : refused)
    {
        std::vector<http_header> collected {};
        http_error failure {};
        const std::vector<http_header> headers { { u8"X-Fine", u8"1" }, header };
        CHECK_FALSE(collect_websocket_headers(headers, {}, collected, failure));
        CHECK(failure.kind == http_error_kind::invalid_header);
        CHECK(collected.empty());
    }
    const std::vector<std::vector<std::u8string>> bad_subprotocols {
        { u8"" }, { u8"two words" }, { u8"a,b" }, { u8"chat\r\nHost: x" }, { u8"한" }, { u8"chat", u8"chat" }
    };
    for (const std::vector<std::u8string>& subprotocols : bad_subprotocols)
    {
        std::vector<http_header> collected {};
        http_error failure {};
        CHECK_FALSE(collect_websocket_headers({}, subprotocols, collected, failure));
        CHECK(failure.kind == http_error_kind::invalid_header);
        CHECK(collected.empty());
    }
    // 토큰은 대소문자를 가린다. 다른 글자면 둘 다 청할 수 있고, 고른 것도 글자까지 같아야 한다.
    const std::vector<std::u8string> requested { u8"chat", u8"Chat" };
    std::vector<http_header> collected {};
    http_error failure {};
    CHECK(collect_websocket_headers({}, requested, collected, failure));
    CHECK(websocket_subprotocol_accepted(requested, u8""));
    CHECK(websocket_subprotocol_accepted(requested, u8"Chat"));
    CHECK_FALSE(websocket_subprotocol_accepted(requested, u8"CHAT"));
    CHECK_FALSE(websocket_subprotocol_accepted(requested, u8"chat, Chat"));
    CHECK_FALSE(websocket_subprotocol_accepted({}, u8"chat"));
}

TEST_CASE("WebSocket create refuses bad headers and subprotocols before making a transport", "[websocket][headers]")
{
    for (const websocket_request& request : {
             websocket_request { .url = u8"ws://test.invalid/", .headers = { { u8"Host", u8"other.invalid" } } },
             websocket_request { .url = u8"ws://test.invalid/", .headers = { { u8"X", u8"a\r\nb: c" } } },
             websocket_request { .url = u8"ws://test.invalid/", .subprotocols = { u8"a b" } },
         })
    {
        transport_state state {};
        next_transport = &state;
        std::u8string error {};
        const int before { transport_creations };
        const auto client { websocket_client::create(request, {}, error) };
        next_transport = nullptr;
        CHECK(client == nullptr);
        CHECK_FALSE(error.empty());
        CHECK(transport_creations == before);
    }
}

TEST_CASE("WebSocket hands checked headers to the transport and reports the selected subprotocol", "[websocket][headers]")
{
    client_fixture fixture {};
    std::u8string expected {};
    SECTION("the server selects a requested subprotocol")
    {
        expected = u8"chat.v1";
    }
    SECTION("the server selects nothing")
    {
    }
    fixture.state.selected = expected;
    fixture.connect({ .url = u8"ws://test.invalid/", .headers = { { u8"Authorization", u8"Bearer t" } }, .subprotocols = { u8"chat.v2", u8"chat.v1" } });
    REQUIRE(fixture.state.wait([&] { return fixture.state.opened; }));
    CHECK(fixture.state.opened_subprotocol == expected);
    {
        const std::scoped_lock lock { fixture.state.mutex };
        CHECK(fixture.state.open_headers == std::vector<http_header> {
            { u8"Authorization", u8"Bearer t" },
            { u8"Sec-WebSocket-Protocol", u8"chat.v2, chat.v1" },
        });
    }
    fixture.client->stop();
    REQUIRE(fixture.state.closed.has_value());
    CHECK(fixture.state.closed->subprotocol.empty());
}

TEST_CASE("WebSocket does not open when the server selects a subprotocol that was not requested", "[websocket][headers]")
{
    client_fixture fixture {};
    websocket_request request { .url = u8"ws://test.invalid/" };
    SECTION("something else was requested")
    {
        request.subprotocols = { u8"chat" };
    }
    SECTION("nothing was requested")
    {
    }
    fixture.state.selected = u8"other";
    fixture.connect(std::move(request));
    fixture.finish();
    CHECK_FALSE(fixture.state.opened);
    CHECK(fixture.state.closed->close_code == 1006);
    CHECK(fixture.state.closed->error.kind == http_error_kind::cannot_connect);
    CHECK(fixture.state.closed->subprotocol.empty());
}

#include "luil/net/websocket_client.h"

#include "loopback_http_server.h"
#include "websocket_test_server.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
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
#include <vector>

#include <sys/errno.h>

#include <objc/message.h>
#include <objc/runtime.h>

// macOS의 WebSocket 전송(NSURLSessionWebSocketTask)을 실제 되돌이 서버와 주고받으며 본다.
// 서버는 Windows의 같은 축(selected_nodes_tests.cpp)과 함께 쓰는 websocket_test_server.h다.
namespace {
    using namespace std::chrono_literals;
    using luil::net::http_error_kind;
    using luil::net::websocket_client;
    using luil::net::websocket_client_config;
    using luil::net::websocket_event;
    using luil::net::websocket_event_kind;
    using luil::testing::websocket_test_server;

    // ---- client 쪽 ----

    struct event_log
    {
        std::mutex mutex {};
        std::condition_variable changed {};
        std::vector<websocket_event> events {};

        void push(websocket_event event)
        {
            {
                const std::scoped_lock lock { mutex };
                events.push_back(std::move(event));
            }
            changed.notify_all();
        }

        [[nodiscard]] bool wait(const std::function<bool(const std::vector<websocket_event>&)>& done, const std::chrono::milliseconds limit = 5000ms)
        {
            std::unique_lock lock { mutex };
            return changed.wait_for(lock, limit, [&] { return done(events); });
        }

        [[nodiscard]] std::vector<websocket_event> snapshot()
        {
            const std::scoped_lock lock { mutex };
            return events;
        }
    };

    [[nodiscard]] std::size_t count_kind(const std::vector<websocket_event>& events, const websocket_event_kind kind)
    {
        return static_cast<std::size_t>(std::ranges::count_if(events, [kind](const websocket_event& event) { return event.kind == kind; }));
    }

    [[nodiscard]] bool has_kind(const std::vector<websocket_event>& events, const websocket_event_kind kind)
    {
        return count_kind(events, kind) != 0;
    }

    [[nodiscard]] std::vector<websocket_event> messages(const std::vector<websocket_event>& events)
    {
        std::vector<websocket_event> data {};
        for (const websocket_event& event : events)
            if (event.kind == websocket_event_kind::text || event.kind == websocket_event_kind::binary)
                data.push_back(event);
        return data;
    }

    [[nodiscard]] std::string text_of(const websocket_event& event)
    {
        return event.data == nullptr ? std::string {} : std::string { event.data->begin(), event.data->end() };
    }

    // 되돌이 서버에 잇는 시험이라 시스템 proxy를 찾지 않는다. 기본값으로 잇는 것은 열고 주고받고 닫는 시험 하나가 본다.
    [[nodiscard]] std::unique_ptr<websocket_client> connect(event_log& log, const std::u8string& url, websocket_client_config config = {}, const std::chrono::milliseconds connect_timeout = 3000ms,
        const bool use_system_proxy = false)
    {
        config.deliver = [&log](websocket_event event) { log.push(std::move(event)); };
        std::u8string error {};
        auto client { websocket_client::create({ .url = url, .connect_timeout = connect_timeout, .use_system_proxy = use_system_proxy }, std::move(config), error) };
        REQUIRE(client != nullptr);
        return client;
    }

    [[nodiscard]] bool opened_or_closed(const std::vector<websocket_event>& events)
    {
        return has_kind(events, websocket_event_kind::opened) || has_kind(events, websocket_event_kind::closed);
    }

    [[nodiscard]] bool closed(const std::vector<websocket_event>& events)
    {
        return has_kind(events, websocket_event_kind::closed);
    }

    // 세션을 여는 자리를 가로채 그때 넘긴 proxy 사전을 본다. 시스템의 proxy 설정을 바꾸지 않고는 선에서 볼 수 없다.
    class session_proxy_watch
    {
    public:
        session_proxy_watch()
            : method_ { class_getClassMethod(objc_getClass("NSURLSession"), sel_registerName("sessionWithConfiguration:delegate:delegateQueue:")) }
        {
            seen() = 0;
            original() = reinterpret_cast<open_session>(method_setImplementation(method_, reinterpret_cast<IMP>(&watched)));
        }

        session_proxy_watch(const session_proxy_watch&) = delete;
        session_proxy_watch& operator=(const session_proxy_watch&) = delete;

        ~session_proxy_watch()
        {
            method_setImplementation(method_, reinterpret_cast<IMP>(original()));
        }

        // 연 세션이 없으면 0, 사전이 없으면(시스템 설정을 따른다) 1, 빈 사전이면(proxy 없음) 2, 그 밖은 3이다.
        [[nodiscard]] static int last()
        {
            return seen();
        }

    private:
        using open_session = id (*)(id, SEL, id, id, id);

        static id watched(const id self, const SEL selector, const id configuration, const id delegate, const id queue)
        {
            const id proxies { reinterpret_cast<id (*)(id, SEL)>(&objc_msgSend)(configuration, sel_registerName("connectionProxyDictionary")) };
            if (proxies == nullptr)
                seen() = 1;
            else
                seen() = reinterpret_cast<unsigned long (*)(id, SEL)>(&objc_msgSend)(proxies, sel_registerName("count")) == 0u ? 2 : 3;
            return original()(self, selector, configuration, delegate, queue);
        }

        [[nodiscard]] static std::atomic<int>& seen()
        {
            static std::atomic<int> value { 0 };
            return value;
        }

        [[nodiscard]] static open_session& original()
        {
            static open_session value { nullptr };
            return value;
        }

        Method method_ {};
    };
}

TEST_CASE("macOS WebSocket echoes text, binary, empty, Korean, and large messages and closes cleanly", "[macos][net][websocket]")
{
    websocket_test_server server {};
    REQUIRE(server.port() != 0);
    event_log log {};
    auto client { connect(log, server.url("/echo"), {}, 3000ms, true) };
    REQUIRE(log.wait(opened_or_closed));
    REQUIRE(has_kind(log.snapshot(), websocket_event_kind::opened));

    const std::vector<std::uint8_t> binary { 0, 1, 2, 0xFF, 0x80 };
    std::vector<std::uint8_t> big(200000);
    for (std::size_t index { 0 }; index < big.size(); ++index)
        big[index] = static_cast<std::uint8_t>(index * 7u);
    REQUIRE(client->send_text(u8"hello"));
    REQUIRE(client->send_text(u8""));
    REQUIRE(client->send_text(u8"한글 메시지 ✓"));
    REQUIRE(client->send_binary(binary));
    REQUIRE(client->send_binary({}));
    REQUIRE(client->send_binary(big));
    REQUIRE(log.wait([](const auto& events) { return messages(events).size() >= 6u; }, 8000ms));

    const std::vector<websocket_event> data { messages(log.snapshot()) };
    REQUIRE(data.size() == 6u);
    CHECK(text_of(data[0]) == "hello");
    CHECK(data[1].kind == websocket_event_kind::text);
    CHECK(text_of(data[1]).empty());
    CHECK(text_of(data[2]) == std::string { reinterpret_cast<const char*>(u8"한글 메시지 ✓") });
    CHECK(data[3].kind == websocket_event_kind::binary);
    CHECK(*data[3].data == binary);
    CHECK(data[4].kind == websocket_event_kind::binary);
    CHECK(data[4].data->empty());
    CHECK(*data[5].data == big);

    REQUIRE(client->close(1000, u8"done"));
    CHECK_FALSE(client->send_text(u8"after close"));
    REQUIRE(log.wait(closed));
    const websocket_event last { log.snapshot().back() };
    CHECK(last.kind == websocket_event_kind::closed);
    CHECK(last.close_code == 1000);
    CHECK(last.close_reason == u8"done");
    CHECK(last.error.empty());
    client->stop();
    client->stop();
}

TEST_CASE("macOS WebSocket connects without the system proxy when asked", "[macos][net][websocket]")
{
    websocket_test_server server {};
    REQUIRE(server.port() != 0);
    const bool use_system_proxy { GENERATE(true, false) };
    CAPTURE(use_system_proxy);
    const session_proxy_watch watch {};
    event_log log {};
    std::u8string error {};
    auto client { websocket_client::create({ .url = server.url("/echo"), .connect_timeout = 3000ms, .use_system_proxy = use_system_proxy }, { .deliver = [&log](websocket_event event) { log.push(std::move(event)); } }, error) };
    REQUIRE(client != nullptr);
    REQUIRE(log.wait(opened_or_closed));
    client->stop();
    CHECK(has_kind(log.snapshot(), websocket_event_kind::opened));
    CHECK(watch.last() == (use_system_proxy ? 1 : 2));
}

TEST_CASE("macOS WebSocket reports the peer's close code and reason", "[macos][net][websocket]")
{
    websocket_test_server server {};
    REQUIRE(server.port() != 0);
    event_log log {};

    SECTION("the server closes first")
    {
        auto client { connect(log, server.url("/remoteclose")) };
        REQUIRE(log.wait(closed));
        client->stop();
        const std::vector<websocket_event> events { log.snapshot() };
        CHECK(count_kind(events, websocket_event_kind::closed) == 1u);
        CHECK(events.back().close_code == 4001);
        CHECK(events.back().close_reason == u8"bye");
        CHECK(events.back().error.empty());
    }
    SECTION("the server closes when asked")
    {
        auto client { connect(log, server.url("/echo")) };
        REQUIRE(log.wait(opened_or_closed));
        REQUIRE(client->send_text(u8"close:3005"));
        REQUIRE(log.wait(closed));
        client->stop();
        CHECK(log.snapshot().back().close_code == 3005);
        CHECK(log.snapshot().back().close_reason == u8"asked");
        CHECK(log.snapshot().back().error.empty());
    }
    SECTION("the server closes with a code NSURLSession does not name")
    {
        for (const std::uint16_t code : { std::uint16_t { 1012 }, std::uint16_t { 1013 }, std::uint16_t { 1014 } })
        {
            CAPTURE(code);
            event_log unnamed {};
            auto client { connect(unnamed, server.url("/echo")) };
            REQUIRE(unnamed.wait(opened_or_closed));
            const std::string ask { "close:" + std::to_string(code) };
            REQUIRE(client->send_text(std::u8string { ask.begin(), ask.end() }));
            REQUIRE(unnamed.wait(closed));
            client->stop();
            CHECK(unnamed.snapshot().back().close_code == code);
            CHECK(unnamed.snapshot().back().close_reason == u8"asked");
            CHECK(unnamed.snapshot().back().error.empty());
        }
    }
    SECTION("the server closes with a code that may not be sent")
    {
        for (const std::uint16_t code : { std::uint16_t { 999 }, std::uint16_t { 1016 }, std::uint16_t { 2816 }, std::uint16_t { 5000 } })
        {
            CAPTURE(code);
            event_log refused {};
            auto client { connect(refused, server.url("/echo")) };
            REQUIRE(refused.wait(opened_or_closed));
            const std::string ask { "close:" + std::to_string(code) };
            REQUIRE(client->send_text(std::u8string { ask.begin(), ask.end() }));
            REQUIRE(refused.wait(closed));
            client->stop();
            CHECK(refused.snapshot().back().close_code == 1006);
            CHECK(refused.snapshot().back().error.empty() == false);
        }
    }
}

TEST_CASE("macOS WebSocket reassembles fragments with an interleaved ping", "[macos][net][websocket]")
{
    websocket_test_server server {};
    REQUIRE(server.port() != 0);
    event_log log {};
    auto client { connect(log, server.url("/fragment")) };
    REQUIRE(log.wait([](const auto& events) { return messages(events).size() >= 4u || closed(events); }));
    client->stop();
    const std::vector<websocket_event> data { messages(log.snapshot()) };
    REQUIRE(data.size() == 4u);
    CHECK(text_of(data[0]) == "hello world");
    CHECK(data[1].kind == websocket_event_kind::text);
    CHECK(data[1].data->empty());
    CHECK(data[2].kind == websocket_event_kind::binary);
    CHECK(data[2].data->empty());
    CHECK(text_of(data[3]) == std::string { reinterpret_cast<const char*>(u8"한글 ✓") });
}

TEST_CASE("macOS WebSocket answers a refused upgrade and a closed port without opening", "[macos][net][websocket]")
{
    websocket_test_server server {};
    REQUIRE(server.port() != 0);
    event_log log {};

    SECTION("the server refuses the upgrade")
    {
        auto client { connect(log, server.url("/reject")) };
        REQUIRE(log.wait(closed));
        client->stop();
        const std::vector<websocket_event> events { log.snapshot() };
        CHECK_FALSE(has_kind(events, websocket_event_kind::opened));
        CHECK(events.back().close_code == 1006);
        CHECK(events.back().error.kind == http_error_kind::cannot_connect);
    }
    SECTION("nothing listens on the port")
    {
        const luil::testing::loopback_dead_port dead {};
        REQUIRE(dead.port() != 0);
        const std::string url { "ws://127.0.0.1:" + std::to_string(dead.port()) + "/" };
        auto client { connect(log, std::u8string { url.begin(), url.end() }) };
        REQUIRE(log.wait(closed));
        client->stop();
        const std::vector<websocket_event> events { log.snapshot() };
        CHECK_FALSE(has_kind(events, websocket_event_kind::opened));
        CHECK(events.back().error.empty() == false);
    }
}

TEST_CASE("macOS WebSocket refuses a message over the limit and takes one at the limit", "[macos][net][websocket]")
{
    websocket_test_server server {};
    REQUIRE(server.port() != 0);
    event_log log {};
    websocket_client_config config {};
    config.max_message_bytes = 50000;

    SECTION("over the limit")
    {
        auto client { connect(log, server.url("/big?n=60000"), config) };
        REQUIRE(log.wait(closed, 8000ms));
        client->stop();
        const std::vector<websocket_event> events { log.snapshot() };
        CHECK(count_kind(events, websocket_event_kind::binary) == 0u);
        CHECK(events.back().error.kind == http_error_kind::body_too_large);
        CHECK(events.back().error.message == u8"WebSocket message exceeds its limit.");
        CHECK(events.back().close_code == 1006);
    }
    SECTION("at the limit")
    {
        auto client { connect(log, server.url("/big?n=50000"), config) };
        REQUIRE(log.wait([](const auto& events) { return has_kind(events, websocket_event_kind::binary) || closed(events); }));
        client->stop();
        const std::vector<websocket_event> data { messages(log.snapshot()) };
        REQUIRE(data.size() == 1u);
        CHECK(data[0].data->size() == 50000u);
    }
}

TEST_CASE("macOS WebSocket tells an invalid frame and invalid UTF-8 as the peer's fault", "[macos][net][websocket]")
{
    websocket_test_server server {};
    REQUIRE(server.port() != 0);
    const std::string target { GENERATE("/badutf8", "/badframe") };
    CAPTURE(target);
    event_log log {};
    auto client { connect(log, server.url(target)) };
    REQUIRE(log.wait(closed));
    client->stop();
    const std::vector<websocket_event> events { log.snapshot() };
    CHECK(has_kind(events, websocket_event_kind::opened));
    CHECK(messages(events).empty());
    CHECK(count_kind(events, websocket_event_kind::closed) == 1u);
    CHECK(events.back().close_code == 1006);
    CHECK(events.back().error.kind == http_error_kind::system_error);
    CHECK(events.back().error.native_error == static_cast<unsigned long>(EPROTO));
    CHECK(events.back().error.message.starts_with(u8"The WebSocket peer sent an invalid frame or invalid UTF-8."));
}

TEST_CASE("macOS WebSocket keeps an idle connection open past connect_timeout", "[macos][net][websocket]")
{
    websocket_test_server server {};
    REQUIRE(server.port() != 0);
    event_log log {};
    auto client { connect(log, server.url("/echo"), {}, 500ms) };
    REQUIRE(log.wait(opened_or_closed));
    REQUIRE(has_kind(log.snapshot(), websocket_event_kind::opened));
    std::this_thread::sleep_for(1500ms);
    CHECK_FALSE(closed(log.snapshot()));
    REQUIRE(client->send_text(u8"after idle"));
    REQUIRE(log.wait([](const auto& events) { return messages(events).empty() == false || closed(events); }));
    CHECK(text_of(messages(log.snapshot()).at(0)) == "after idle");
    client->stop();
}

// 오래 걸려 평소에는 돌지 않는다. `luil_net_tests "[.websocket-keepalive-live]"`로 올린다.
//  - `/noread`는 upgrade에만 답하고 읽지 않으므로 ping에도 답하지 않는다. `/patient`는 답한다.
//  - 언제 묻고 언제 끊는지의 셈은 macos_websocket_keepalive_tests.cpp가 본다.
TEST_CASE("Live: macOS WebSocket gives up on a peer that answers no ping and keeps one that does", "[.websocket-keepalive-live]")
{
    websocket_test_server server {};
    REQUIRE(server.port() != 0);
    event_log quiet_log {};
    event_log dead_log {};
    auto quiet { connect(quiet_log, server.url("/patient")) };
    auto dead { connect(dead_log, server.url("/noread")) };
    REQUIRE(quiet_log.wait(opened_or_closed));
    REQUIRE(dead_log.wait(opened_or_closed));
    REQUIRE(has_kind(dead_log.snapshot(), websocket_event_kind::opened));

    const auto started { std::chrono::steady_clock::now() };
    REQUIRE(dead_log.wait(closed, 75s));
    CHECK(std::chrono::steady_clock::now() - started > 55s);
    const websocket_event last { dead_log.snapshot().back() };
    CHECK(last.close_code == 1006);
    CHECK(last.error.kind == http_error_kind::timed_out);

    std::this_thread::sleep_for(10s);
    CHECK_FALSE(closed(quiet_log.snapshot()));
    REQUIRE(quiet->send_text(u8"still here"));
    REQUIRE(quiet_log.wait([](const auto& events) { return messages(events).empty() == false || closed(events); }));
    CHECK(messages(quiet_log.snapshot()).size() == 1u);
    quiet->stop();
    dead->stop();
}

// NSURLSession은 로컬 Close를 보내고 곧 task를 접는다. 상대가 답하지 않아도 보낸 코드로 깨끗하게 닫힌다
// (Windows는 `close_timeout`까지 답을 기다린다 — net/macos/websocket_transport.mm의 머리 주석).
TEST_CASE("macOS WebSocket finishes a local close without waiting for a silent peer", "[macos][net][websocket]")
{
    websocket_test_server server {};
    REQUIRE(server.port() != 0);
    event_log log {};
    websocket_client_config config {};
    config.close_timeout = 3000ms;
    auto client { connect(log, server.url("/silent"), config) };
    REQUIRE(log.wait(opened_or_closed));
    const auto started { std::chrono::steady_clock::now() };
    REQUIRE(client->close(1000, u8"bye"));
    REQUIRE(log.wait(closed));
    CHECK(std::chrono::steady_clock::now() - started < 2000ms);
    client->stop();
    CHECK(log.snapshot().back().close_code == 1000);
    CHECK(log.snapshot().back().error.empty());
}

TEST_CASE("macOS WebSocket stop interrupts a receive and senders promptly", "[macos][net][websocket]")
{
    websocket_test_server server {};
    REQUIRE(server.port() != 0);
    for (int round { 0 }; round < 10; ++round)
    {
        event_log log {};
        auto client { connect(log, server.url("/echo")) };
        REQUIRE(log.wait(opened_or_closed));
        std::atomic<bool> going { true };
        std::vector<std::thread> senders {};
        for (int sender { 0 }; sender < 3; ++sender)
            senders.emplace_back([&] {
                while (going.load())
                    static_cast<void>(client->send_text(u8"spam spam spam"));
            });
        std::this_thread::sleep_for(std::chrono::milliseconds { 5 + round * 5 });
        const auto started { std::chrono::steady_clock::now() };
        client->stop();
        const auto elapsed { std::chrono::steady_clock::now() - started };
        going.store(false);
        for (std::thread& sender : senders)
            sender.join();
        CHECK(elapsed < 2000ms);
        const std::size_t count { log.snapshot().size() };
        std::this_thread::sleep_for(50ms);
        CHECK(log.snapshot().size() == count);
        CHECK(count_kind(log.snapshot(), websocket_event_kind::closed) <= 1u);
    }
}

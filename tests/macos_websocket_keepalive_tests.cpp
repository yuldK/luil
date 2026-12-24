#include "net/macos/websocket_keepalive.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>

// macOS·iOS WebSocket 전송이 언제 ping을 보내고 언제 끊긴 것으로 보는가다. 실제 소켓으로 보는 축은 macos_websocket_tests.cpp에 있다.
namespace {
    using namespace std::chrono_literals;
    using luil::net::websocket_keepalive;
    using action = luil::net::websocket_keepalive::action;

    constexpr websocket_keepalive::time_point start { 1000s };
}

TEST_CASE("A silent WebSocket is asked once and then given up", "[net][websocket][keepalive]")
{
    websocket_keepalive keepalive { start };
    CHECK(keepalive.due() == start + 30s);
    CHECK(keepalive.next(start, false) == action::wait);
    CHECK(keepalive.next(start + 29s, false) == action::wait);
    REQUIRE(keepalive.next(start + 30s, false) == action::ping);

    // ping을 보낸 때부터 다시 잰다. 그사이에 또 보내지 않는다.
    CHECK(keepalive.due() == start + 60s);
    CHECK(keepalive.next(start + 31s, false) == action::wait);
    CHECK(keepalive.next(start + 59s, false) == action::wait);
    CHECK(keepalive.next(start + 60s, false) == action::give_up);
}

TEST_CASE("A pong starts the WebSocket silence over", "[net][websocket][keepalive]")
{
    websocket_keepalive keepalive { start };

    SECTION("the answer to our ping")
    {
        REQUIRE(keepalive.next(start + 30s, false) == action::ping);
        keepalive.heard(start + 31s);
        CHECK(keepalive.next(start + 60s, false) == action::wait);
        CHECK(keepalive.due() == start + 61s);
        CHECK(keepalive.next(start + 61s, false) == action::ping);
        CHECK(keepalive.next(start + 91s, false) == action::give_up);
    }

    SECTION("a pong from before this wait says nothing about it")
    {
        keepalive.heard({});
        keepalive.heard(start - 5s);
        CHECK(keepalive.due() == start + 30s);
        REQUIRE(keepalive.next(start + 30s, false) == action::ping);
        keepalive.heard(start + 20s);
        CHECK(keepalive.next(start + 60s, false) == action::give_up);
    }
}

TEST_CASE("A WebSocket message on its way out holds the ping back", "[net][websocket][keepalive]")
{
    websocket_keepalive keepalive { start };
    CHECK(keepalive.next(start + 30s, true) == action::wait);
    // 미룬 동안에도 다음에 볼 때는 앞날이다. 지난 시각이면 기다리는 고리가 헛돈다.
    CHECK(keepalive.due() == start + 31s);
    CHECK(keepalive.next(start + 300s, true) == action::wait);
    CHECK(keepalive.due() == start + 301s);
    // 다 나갔으면 묻고, 답은 그때부터 기다린다.
    REQUIRE(keepalive.next(start + 301s, false) == action::ping);
    CHECK(keepalive.due() == start + 331s);
    // ping 뒤에 시작한 보내기는 답을 늦추지 않는다.
    CHECK(keepalive.next(start + 330s, true) == action::wait);
    CHECK(keepalive.next(start + 331s, true) == action::give_up);
}

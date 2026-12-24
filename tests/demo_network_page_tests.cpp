// 데스크톱 데모 네트워크 페이지가 보낸 요청과 온 답을 상태 줄에 세우는 규칙이다. 서버와 client 없이 페이지에 표와 답을 넣는다.

#include "demo/network_page.h"
#include "luil/ui/ui_element.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <string>
#include <utility>

namespace {
    // 상태 줄의 글이다. 보조 기술이 읽는 이름과 같다.
    [[nodiscard]] std::u8string status_of(demo::network_page& page)
    {
        const auto tree { luil::make_arranged_tree(page.build(800.0f, 600.0f, 1.0f), { 0.0f, 0.0f, 800.0f, 600.0f }, 1.0f) };
        const luil::ui_element* const header { tree.find({ demo::kind_text, u8"network-header" }) };
        REQUIRE(header != nullptr);
        return header->accessibility().name;
    }

    void answer(demo::network_page& page, const std::uint64_t ticket, const int status, std::u8string reason)
    {
        luil::net::http_response response {};
        response.ticket = luil::net::http_ticket { ticket };
        response.status_code = status;
        response.reason = std::move(reason);
        response.elapsed = std::chrono::milliseconds { 12 };
        REQUIRE(page.handle(luil::app_message { demo::network_response_intent { std::move(response) } }));
    }
}

TEST_CASE("The demo network page states a sent request and its answer in the status line", "[demo][network_page]")
{
    demo::network_page page {};
    const demo::network_send_intent request { u8"http://127.0.0.1:1/status", false };

    // 손잡이가 서기 전에 거절되면 답이 오지 않아 거절한 이유가 결말이다.
    page.note_sent(request, {}, u8"주소가 틀렸다");
    CHECK(status_of(page) == u8"GET /status · 보내지 못했다 — 주소가 틀렸다");

    page.note_sent(request, luil::net::http_ticket { 1 }, {});
    CHECK(status_of(page) == u8"GET /status · 보내는 중…");

    // 지나간 요청의 늦은 답은 화면을 바꾸지 않는다.
    answer(page, 7, 500, u8"Internal Server Error");
    CHECK(status_of(page) == u8"GET /status · 보내는 중…");

    // 4xx도 오류가 아니라 답이라 상태 줄이 그대로 선다.
    answer(page, 1, 404, u8"Not Found");
    CHECK(status_of(page).starts_with(u8"GET /status · 404 Not Found · 12 ms · "));
}

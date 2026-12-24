// 데스크톱 데모 웹뷰 페이지의 "페이지로 글 보내기" 단추다. 웹뷰를 띄우지 않고, frame에 싣는 값을 host가 쓰는 출처 규칙으로
// 판정한다.

#include "demo/webview_page.h"

#include "host/webview_origin.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace {
    [[nodiscard]] std::shared_ptr<const luil::ui_tree> tree_of(demo::webview_page& page)
    {
        return std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(page.build(900.0f, 640.0f, 1.0f), { 0.0f, 0.0f, 900.0f, 640.0f }, 1.0f));
    }

    // 그 단추를 누른 것처럼 실은 메시지를 페이지에 돌려준다.
    void press(demo::webview_page& page, const std::u8string& owner)
    {
        const auto tree { tree_of(page) };
        const luil::ui_element_id id { demo::kind_webview_post, owner };
        const luil::ui_element* const button { tree->find(id) };
        REQUIRE(button != nullptr);
        const luil::ui_action* const action { button->action(luil::ui_trigger::left_click) };
        REQUIRE(action != nullptr);
        const std::vector<luil::input_action> actions { (*action)(luil::ui_action_context { id, 0.0f, 0.0f }) };
        REQUIRE(actions.size() == 1);
        REQUIRE(page.handle(std::get<luil::app_message>(actions.front())));
    }

    [[nodiscard]] luil::win32::ui_webview view_of(const demo::webview_page& page)
    {
        std::optional<luil::win32::ui_webview> view { page.webview() };
        REQUIRE(view.has_value());
        return std::move(*view);
    }
}

TEST_CASE("The webview page of the desktop demo posts a message to the page with the origin it opens", "[demo][webview]")
{
    demo::webview_page page {};
    page.set_base_url(u8"http://127.0.0.1:8123");
    // 누르기 전에는 보낼 것이 없다.
    CHECK(view_of(page).post_revision == 0);

    press(page, u8"match");
    const luil::win32::ui_webview sent { view_of(page) };
    CHECK(sent.post_revision == 1);
    CHECK(sent.post_message == u8"{\"from\":\"app\",\"number\":1}");
    CHECK(luil::judge_webview_post(sent.post_origin, sent.navigate_url, false) == luil::webview_post_verdict::send);

    press(page, u8"mismatch");
    const luil::win32::ui_webview refused { view_of(page) };
    CHECK(refused.post_revision == 2);
    CHECK(luil::judge_webview_post(refused.post_origin, refused.navigate_url, false) == luil::webview_post_verdict::origin_mismatch);

    // host가 버렸다고 알리면 사건 줄에 선다.
    luil::win32::webview_event dropped {};
    dropped.kind = luil::win32::webview_event_kind::post_message_dropped;
    dropped.error = u8"post message: origin mismatch";
    REQUIRE(page.handle(luil::app_message { demo::webview_report_intent { std::move(dropped) } }));
    const auto tree { tree_of(page) };
    const luil::ui_element* const line { tree->find({ demo::kind_text, u8"webview-event-0" }) };
    REQUIRE(line != nullptr);
    CHECK(line->accessibility().name == u8"보내지 않음 · post message: origin mismatch");
}

TEST_CASE("A webview of the desktop demo that is raised again is not given the earlier message", "[demo][webview]")
{
    demo::webview_page page {};
    page.set_base_url(u8"http://127.0.0.1:8123");
    press(page, u8"match");
    // 따로 띄운 창을 오가면 웹뷰가 다시 선다.
    REQUIRE(page.handle(luil::app_message { demo::webview_window_toggle_intent { true } }));
    CHECK(view_of(page).post_revision == 0);
    press(page, u8"match");
    CHECK(view_of(page).post_revision == 2);

    // 브라우저가 죽어 다른 id로 다시 싣는 웹뷰도 같다.
    luil::win32::webview_event failed {};
    failed.kind = luil::win32::webview_event_kind::browser_process_failed;
    REQUIRE(page.handle(luil::app_message { demo::webview_report_intent { std::move(failed) } }));
    CHECK(view_of(page).post_revision == 0);
}

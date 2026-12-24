#include "host/webview_rules.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>
#include <vector>

// 웹뷰가 어느 주소를 열고 새 창 요청을 어떻게 다룰지의 규칙이다 (src/host/webview_rules.h).
namespace {
    using luil::judge_webview_new_window;
    using luil::webview_new_window_block_reason;
    using luil::webview_new_window_verdict;
    using luil::webview_scheme_allowed;
    using luil::webview_url_allowed;

    [[nodiscard]] std::string printable(const std::u8string_view text)
    {
        return std::string(text.begin(), text.end());
    }
}

TEST_CASE("Without a scheme list a web view opens https only", "[webview][webview-rules]")
{
    const std::vector<std::u8string> none {};
    CHECK(webview_url_allowed(u8"https://example.com/", none));
    CHECK(webview_url_allowed(u8"HTTPS://example.com/", none));
    for (const std::u8string_view url : {
             u8"http://example.com/", u8"file:///C:/a.html", u8"data:text/html,a", u8"about:blank", u8"blob:https://example.com/x", u8"mailto:a@example.com",
             u8"vscode://file/a", u8"httpss://example.com/", u8"", u8":", u8"://example.com", u8"https", u8"example.com/path", u8"//example.com/",
             u8" https://example.com/", u8"https ://example.com/", u8"ht\ttps://example.com/",
         })
    {
        CAPTURE(printable(url));
        CHECK_FALSE(webview_url_allowed(url, none));
    }
}

TEST_CASE("A scheme list opens exactly what it names", "[webview][webview-rules]")
{
    const std::vector<std::u8string> allowed { u8"http", u8"git+ssh" };
    CHECK(webview_url_allowed(u8"http://example.com/", allowed));
    CHECK(webview_url_allowed(u8"Git+SSH://host/repo", allowed));
    CHECK_FALSE(webview_url_allowed(u8"https://example.com/", allowed));
    CHECK_FALSE(webview_url_allowed(u8"file:///C:/a.html", allowed));

    // 목록의 항목은 소문자로 적는 계약이다. 다르게 적은 항목은 열지 않는 쪽이다.
    const std::vector<std::u8string> uppercase { u8"HTTPS" };
    CHECK_FALSE(webview_url_allowed(u8"https://example.com/", uppercase));
    CHECK_FALSE(webview_url_allowed(u8"HTTPS://example.com/", uppercase));
}

TEST_CASE("A web view never opens javascript, even when the list names it", "[webview][webview-rules]")
{
    const std::vector<std::u8string> allowed { u8"javascript", u8"https" };
    for (const std::u8string_view url : { u8"javascript:alert(1)", u8"JavaScript:alert(1)", u8"JAVASCRIPT:void(0)" })
    {
        CAPTURE(printable(url));
        CHECK_FALSE(webview_url_allowed(url, allowed));
        CHECK_FALSE(webview_url_allowed(url, {}));
    }
    CHECK_FALSE(webview_url_allowed(u8"java\tscript:alert(1)", allowed));
    CHECK_FALSE(webview_url_allowed(u8" javascript:alert(1)", allowed));
}

TEST_CASE("A scheme handed over without its colon follows the same list", "[webview][webview-rules]")
{
    const std::vector<std::u8string> allowed { u8"http", u8"javascript" };
    CHECK(webview_scheme_allowed(u8"https", {}));
    CHECK(webview_scheme_allowed(u8"HttpS", {}));
    CHECK_FALSE(webview_scheme_allowed(u8"http", {}));
    CHECK(webview_scheme_allowed(u8"HTTP", allowed));
    CHECK_FALSE(webview_scheme_allowed(u8"JavaScript", allowed));
    CHECK_FALSE(webview_scheme_allowed(u8"", {}));
    CHECK_FALSE(webview_scheme_allowed(u8"", std::vector<std::u8string> { u8"" }));
}

TEST_CASE("A new window request opens here only from the main document's gesture and an allowed scheme", "[webview][webview-rules]")
{
    luil::webview_policy policy {};
    constexpr std::u8string_view url { u8"https://example.com/next" };
    for (const bool from_main : { false, true })
        for (const bool gesture : { false, true })
        {
            CAPTURE(from_main, gesture);
            policy.open_new_windows_here = false;
            CHECK(judge_webview_new_window(policy, url, from_main, gesture) == webview_new_window_verdict::not_opened);

            policy.open_new_windows_here = true;
            const webview_new_window_verdict expected { from_main && gesture ? webview_new_window_verdict::open_here : webview_new_window_verdict::not_main_gesture };
            CHECK(judge_webview_new_window(policy, url, from_main, gesture) == expected);
        }

    policy.open_new_windows_here = true;
    CHECK(judge_webview_new_window(policy, u8"http://example.com/", true, true) == webview_new_window_verdict::scheme_not_allowed);
    CHECK(judge_webview_new_window(policy, u8"about:blank", true, true) == webview_new_window_verdict::scheme_not_allowed);
    CHECK(judge_webview_new_window(policy, u8"", true, true) == webview_new_window_verdict::scheme_not_allowed);

    policy.allowed_schemes = { u8"http", u8"javascript" };
    CHECK(judge_webview_new_window(policy, u8"http://example.com/", true, true) == webview_new_window_verdict::open_here);
    CHECK(judge_webview_new_window(policy, u8"javascript:alert(1)", true, true) == webview_new_window_verdict::scheme_not_allowed);
    CHECK(judge_webview_new_window(policy, url, true, true) == webview_new_window_verdict::scheme_not_allowed);
}

TEST_CASE("A blocked new window names the rule that blocked it", "[webview][webview-rules]")
{
    CHECK(webview_new_window_block_reason(webview_new_window_verdict::open_here).empty());
    CHECK(webview_new_window_block_reason(webview_new_window_verdict::not_opened) == u8"new windows are not opened");
    CHECK(webview_new_window_block_reason(webview_new_window_verdict::not_main_gesture) == u8"new windows are opened only from the main document's user gesture");
    CHECK(webview_new_window_block_reason(webview_new_window_verdict::scheme_not_allowed) == u8"scheme is not allowed");
}

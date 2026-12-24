#include "host/webview_origin.h"

#include <catch2/catch_test_macros.hpp>

#include <optional>
#include <string>
#include <string_view>

// 페이지로 보내는 글을 어느 문서에 건넬지 정하는 규칙이다 (src/host/webview_origin.h). 모든 웹뷰 host가 같은 답을 쓴다.
namespace {
    using luil::judge_webview_post;
    using luil::webview_document_origin;
    using luil::webview_post_verdict;
    using luil::webview_target_origin;

    [[nodiscard]] webview_post_verdict judge(const std::u8string_view origin, const std::u8string_view url)
    {
        return judge_webview_post(origin, url, false);
    }
}

TEST_CASE("an origin is written with a lowercase scheme and host and without the default port", "[webview][webview-origin]")
{
    CHECK(webview_target_origin(u8"https://example.com") == std::u8string { u8"https://example.com" });
    CHECK(webview_target_origin(u8"HTTPS://Example.COM:443") == std::u8string { u8"https://example.com" });
    CHECK(webview_target_origin(u8"http://example.com:80/") == std::u8string { u8"http://example.com" });
    CHECK(webview_target_origin(u8"http://127.0.0.1:8080") == std::u8string { u8"http://127.0.0.1:8080" });
    CHECK(webview_target_origin(u8"https://example.com:80") == std::u8string { u8"https://example.com:80" });
    CHECK(webview_target_origin(u8"https://[FE80::1]:8443") == std::u8string { u8"https://[fe80::1]:8443" });
    CHECK(webview_target_origin(u8"https://[::1]") == std::u8string { u8"https://[::1]" });
    CHECK(webview_target_origin(u8"https://xn--3e0b707e.example") == std::u8string { u8"https://xn--3e0b707e.example" });
    CHECK(webview_target_origin(u8"https://my_host") == std::u8string { u8"https://my_host" });
}

TEST_CASE("text that is not an http origin names no target", "[webview][webview-origin]")
{
    for (const std::u8string_view text : {
             u8"", u8"*", u8"null", u8"example.com", u8"//example.com", u8"https:", u8"https://", u8"https:///", u8"https://example.com//",
             u8"https://example.com/app", u8"https://example.com?q", u8"https://example.com#f", u8"https://user@example.com", u8"https://example.com\\",
             u8" https://example.com", u8"https://example.com ", u8"https://exa mple.com", u8"https://example%2ecom", u8"https://*.example.com", u8"https://한글.example",
             u8"https://example.com:", u8"https://example.com:x", u8"https://example.com:65536", u8"https://example.com:99999999999", u8"https://:443",
             u8"https://[]", u8"https://[::1", u8"https://[::1]x", u8"https://[fe80::1%25en0]",
             u8"file://", u8"file:///C:/a", u8"about:blank", u8"data:text/html,a", u8"blob:https://example.com/x", u8"ws://example.com", u8"app://example",
         })
    {
        CAPTURE(std::string(text.begin(), text.end()));
        CHECK_FALSE(webview_target_origin(text).has_value());
        CHECK(judge_webview_post(text, u8"https://example.com/", false) != webview_post_verdict::send);
    }
}

TEST_CASE("a document is matched by scheme, host and port", "[webview][webview-origin]")
{
    constexpr std::u8string_view origin { u8"https://example.com" };
    for (const std::u8string_view url : {
             u8"https://example.com/", u8"https://example.com/a/b?q=1#f", u8"HTTPS://EXAMPLE.com:443/", u8"https://example.com?q", u8"https://example.com#f",
             u8"https://user:secret@example.com/", u8"https://example.com\\@evil.example/",
         })
    {
        CAPTURE(std::string(url.begin(), url.end()));
        CHECK(judge(origin, url) == webview_post_verdict::send);
    }
    for (const std::u8string_view url : {
             u8"http://example.com/", u8"https://example.com:8443/", u8"https://sub.example.com/", u8"https://example.com.evil.example/",
             u8"https://example.com./", u8"https://example.co/", u8"https://example.com@evil.example/", u8"https://a@example.com@evil.example/",
             u8"https://evil.example/https://example.com/", u8"https://evil.example?@example.com", u8"https://evil.example#@example.com",
             u8"", u8"about:blank", u8"data:text/html,<p>", u8"blob:https://example.com/1", u8"file:///C:/example.com", u8"edge://example.com",
         })
    {
        CAPTURE(std::string(url.begin(), url.end()));
        CHECK(judge(origin, url) == webview_post_verdict::origin_mismatch);
    }
    // 가상 호스트에 매핑한 폴더도 주소대로 https의 출처다.
    CHECK(judge(u8"https://app.invalid", u8"https://app.invalid/index.html") == webview_post_verdict::send);
}

TEST_CASE("the file target matches every local file document and nothing else", "[webview][webview-origin]")
{
    constexpr std::u8string_view document { u8"file:///C:/app/index.html" };
    // scheme의 대소문자와 끝의 `/` 하나는 다른 출처와 같이 가리지 않는다.
    for (const std::u8string_view target : { u8"file://", u8"FILE://", u8"file:///" })
    {
        CAPTURE(std::string(target.begin(), target.end()));
        for (const std::u8string_view url : { document, std::u8string_view { u8"FILE:///C:/other/page.html?q#f" }, std::u8string_view { u8"file://server/share/page.html" }, std::u8string_view { u8"file:///home/app/index.html" } })
        {
            CAPTURE(std::string(url.begin(), url.end()));
            CHECK(judge(target, url) == webview_post_verdict::send);
        }
        for (const std::u8string_view url : {
                 u8"https://example.com/", u8"https://example.com/file:///C:/app/index.html", u8"http://file/", u8"", u8"about:blank", u8"data:text/html,<p>",
                 u8"blob:file:///1", u8"view-source:file:///C:/app/index.html", u8"filesystem:file:///temporary/a", u8"files:///a", u8"app://file/", u8"file",
             })
        {
            CAPTURE(std::string(url.begin(), url.end()));
            CHECK(judge(target, url) == webview_post_verdict::origin_mismatch);
        }
        CHECK(judge_webview_post(target, document, true) == webview_post_verdict::navigation_in_progress);
    }
    // 폴더나 서버를 가릴 수 있는 것처럼 보이는 값은 받지 않는다.
    for (const std::u8string_view target : {
             u8"file:", u8"file:/", u8"file:////", u8"file:///C:/app", u8"file:///C:/app/index.html", u8"file://server", u8"file://server/", u8"file://localhost",
             u8"file://*", u8"file://?", u8"file://#", u8"file://\\", u8" file://", u8"file:// ", u8"file", u8"*", u8"null",
         })
    {
        CAPTURE(std::string(target.begin(), target.end()));
        CHECK(judge(target, document) == webview_post_verdict::invalid_target_origin);
    }
    CHECK(judge(u8"https://example.com", document) == webview_post_verdict::origin_mismatch);
    CHECK(judge(u8"", document) == webview_post_verdict::no_target_origin);
}

TEST_CASE("a long userinfo does not make another host read as the target", "[webview][webview-origin]")
{
    // 주소를 8 KiB에서 자르면 authority가 `example.com:000…`로 끝나 믿는 출처로 읽힌다. 판정은 자르지 않은 주소를 받는다.
    std::u8string url { u8"https://example.com:" };
    url.append(9000, u8'0');
    url += u8"443@evil.example/";
    CHECK(webview_document_origin(url) == std::u8string { u8"https://evil.example" });
    CHECK(judge(u8"https://example.com", url) == webview_post_verdict::origin_mismatch);
}

TEST_CASE("a post is dropped with the reason that stopped it", "[webview][webview-origin]")
{
    constexpr std::u8string_view url { u8"https://example.com/" };
    CHECK(judge_webview_post(u8"", url, false) == webview_post_verdict::no_target_origin);
    CHECK(judge_webview_post(u8"", url, true) == webview_post_verdict::no_target_origin);
    CHECK(judge_webview_post(u8"*", url, true) == webview_post_verdict::invalid_target_origin);
    // 옮겨 가는 중에는 지금 주소가 같아도 보내지 않는다.
    CHECK(judge_webview_post(u8"https://example.com", url, true) == webview_post_verdict::navigation_in_progress);
    CHECK(judge_webview_post(u8"https://other.example", url, false) == webview_post_verdict::origin_mismatch);
    CHECK(judge_webview_post(u8"https://example.com", url, false) == webview_post_verdict::send);

    CHECK(luil::webview_post_drop_reason(webview_post_verdict::send).empty());
    CHECK(luil::webview_post_drop_reason(webview_post_verdict::no_target_origin) == u8"post message: no target origin");
    CHECK(luil::webview_post_drop_reason(webview_post_verdict::invalid_target_origin) == u8"post message: invalid target origin");
    CHECK(luil::webview_post_drop_reason(webview_post_verdict::navigation_in_progress) == u8"post message: navigation in progress");
    CHECK(luil::webview_post_drop_reason(webview_post_verdict::origin_mismatch) == u8"post message: origin mismatch");
    CHECK(luil::webview_post_drop_reason(webview_post_verdict::invalid_message) == u8"post message: invalid JSON");
}

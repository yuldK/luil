#include "macos/webview_post.h"

#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <string_view>

// WKWebView로 보내는 script다 (src/macos/webview_post.h). WebKit을 모르는 순수 층이라 core test에서 돈다.
namespace {
    constexpr std::u8string_view target_origin { u8"https://example.com" };
    constexpr std::u8string_view script_head {
        u8"window.location.origin===\"https://example.com\"&&window.__luilWebViewDeliver&&window.__luilWebViewDeliver(JSON.parse(",
    };
    constexpr std::u8string_view script_tail { u8"))" };

    // script의 문자열 리터럴을 풀어 페이지의 `JSON.parse`가 받을 글을 낸다.
    [[nodiscard]] std::string parsed_argument(const std::u8string& script)
    {
        REQUIRE(script.starts_with(script_head));
        REQUIRE(script.ends_with(script_tail));
        const std::u8string literal { script.substr(script_head.size(), script.size() - script_head.size() - script_tail.size()) };
        return nlohmann::json::parse(std::string { literal.begin(), literal.end() }).get<std::string>();
    }
}

TEST_CASE("a posted JSON value reaches the page as the same text", "[macos][webview]")
{
    const std::array<std::u8string_view, 5> values {
        u8"{\"kind\":\"say\",\"text\":\"\\\"quoted\\\" \\\\ back\"}",
        u8"[1,2.5,true,null]",
        u8"\"한글 \U0001F600 \u2028\"",
        u8"0",
        u8"{\"__proto__\":{}}",
    };
    for (const std::u8string_view json : values)
    {
        const std::optional<std::u8string> script { luil::macos::webview_post_script(json, target_origin) };
        REQUIRE(script.has_value());
        CHECK(parsed_argument(*script) == std::string { json.begin(), json.end() });
        // 리터럴에 줄 끝 글자가 남지 않는다.
        CHECK(std::ranges::all_of(*script, [](const char8_t unit) { return unit >= 0x20 && unit < 0x7f; }));
    }
}

TEST_CASE("text that is not one JSON value is not turned into a script", "[macos][webview]")
{
    for (const std::u8string_view text : { u8"", u8"alert(1)", u8"1);alert(1", u8"{},alert(1)", u8"{\"a\":1} {}", u8"{'a':1}", u8"\"open", u8"window.close()" })
        CHECK_FALSE(luil::macos::webview_post_script(text, target_origin).has_value());
    // UTF-8이 아닌 글이다.
    const std::u8string broken { u8'"', static_cast<char8_t>(0xff), u8'"' };
    CHECK_FALSE(luil::macos::webview_post_script(broken, target_origin).has_value());
}

TEST_CASE("text with a NUL is not one JSON value even when the part before it is", "[macos][webview]")
{
    using namespace std::string_view_literals;
    // JSON 문법 검사는 NUL을 글의 끝으로 읽는다. 셋째는 NUL 뒤가 UTF-8이 아니라 script로 적을 수도 없다.
    const std::u8string broken_tail { u8'9', u8'1', char8_t {}, static_cast<char8_t>(0xff) };
    for (const std::u8string_view text : { u8"91\0{}"sv, u8"[1]\0"sv, std::u8string_view { broken_tail }, u8"\0"sv, u8"\"a\0b\""sv })
    {
        std::optional<std::u8string> script {};
        CHECK_NOTHROW(script = luil::macos::webview_post_script(text, target_origin));
        CHECK_FALSE(script.has_value());
    }
}

TEST_CASE("a script is made only for a named target origin and checks it inside the document", "[macos][webview]")
{
    CHECK_FALSE(luil::macos::webview_post_script(u8"1").has_value());
    for (const std::u8string_view origin : { u8"", u8"*", u8"null", u8"file:///a", u8"https://example.com/path", u8"https://a\"||true||\"" })
        CHECK_FALSE(luil::macos::webview_post_script(u8"1", origin).has_value());

    // 페이지의 `location.origin`과 같은 꼴로 적어 견준다.
    const std::optional<std::u8string> script { luil::macos::webview_post_script(u8"1", u8"HTTPS://Example.COM:443/") };
    REQUIRE(script.has_value());
    CHECK(script->starts_with(script_head));
}

TEST_CASE("a script for local files checks the protocol of the document instead of its origin", "[macos][webview]")
{
    // `file:` 문서의 `location.origin`은 엔진에 따라 `file://`이나 `null`이라 견줄 수 없다.
    for (const std::u8string_view origin : { u8"file://", u8"FILE://", u8"file:///" })
    {
        const std::optional<std::u8string> script { luil::macos::webview_post_script(u8"[1]", origin) };
        REQUIRE(script.has_value());
        CHECK(*script == u8"window.location.protocol===\"file:\"&&window.__luilWebViewDeliver&&window.__luilWebViewDeliver(JSON.parse(\"[1]\"))");
    }
    for (const std::u8string_view origin : { u8"file:", u8"file:///C:/app", u8"file://server", u8"file:////" })
        CHECK_FALSE(luil::macos::webview_post_script(u8"1", origin).has_value());
    CHECK_FALSE(luil::macos::webview_post_script(u8"alert(1)", u8"file://").has_value());
}

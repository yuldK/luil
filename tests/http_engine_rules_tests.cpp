#include "net/http_engine_rules.h"
#include "net/http_utf16_text.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// 전송을 직접 모는 백엔드(Android·macOS·iOS)가 함께 쓰는 순수 규칙이다. 실제 전송은 http_client_tests.cpp가 본다.
namespace {
    using luil::net::http_error;
    using luil::net::http_error_kind;
    using luil::net::parse_origin;
    using luil::net::same_origin;
    using luil::net::url_origin;

    [[nodiscard]] url_origin origin_of(const std::u8string_view url)
    {
        http_error failure {};
        return parse_origin(url, failure);
    }
}

TEST_CASE("An origin is the scheme, host and port of the URL", "[net][message]")
{
    const url_origin plain { origin_of(u8"http://user:secret@Example.test:8080/a@b?c=d#e") };
    REQUIRE(plain.valid);
    CHECK_FALSE(plain.secure);
    CHECK(plain.host == u8"Example.test");
    CHECK(plain.port == 8080u);

    CHECK(origin_of(u8"https://example.test").port == 443u);
    CHECK(origin_of(u8"http://[::1]:81/").host == u8"[::1]");
    CHECK(same_origin(origin_of(u8"https://example.test/a"), origin_of(u8"HTTPS://EXAMPLE.TEST:443/b")));
    CHECK_FALSE(same_origin(origin_of(u8"https://example.test/"), origin_of(u8"http://example.test:443/")));
    CHECK_FALSE(same_origin(origin_of(u8"https://example.test/"), origin_of(u8"https://other.test/")));
}

TEST_CASE("A backslash in the authority is refused instead of being read two ways", "[net][message]")
{
    // 접속하는 해석기가 `\`에서 호스트를 끝내면 첫 줄은 evil.test로 간다. `@` 뒤를 읽어 같은 출처라 하지 않는다.
    for (const std::u8string_view url : {
             std::u8string_view { u8"https://evil.test\\@api.test/" },
             std::u8string_view { u8"https://api.test\\evil" },
             std::u8string_view { u8"https://api.test:443\\@evil.test/" },
             std::u8string_view { u8"http://user\\name@api.test/" },
             std::u8string_view { u8"https://\\\\api.test/" },
         })
    {
        http_error failure {};
        const url_origin origin { parse_origin(url, failure) };
        CHECK_FALSE(origin.valid);
        CHECK(failure.kind == http_error_kind::invalid_url);
        CHECK_FALSE(same_origin(origin, origin_of(u8"https://api.test/")));
    }

    // authority가 끝난 뒤의 역슬래시는 호스트를 바꾸지 못한다.
    CHECK(origin_of(u8"https://api.test/a\\b").host == u8"api.test");
    CHECK(origin_of(u8"https://api.test?q=\\@evil.test").host == u8"api.test");
}

TEST_CASE("A redirect location that names no usable host or port is unreadable", "[net][message]")
{
    using luil::net::redirect_location_is_unreadable;

    for (const std::u8string_view location : {
             std::u8string_view { u8"http://b.test:99999/y" },
             std::u8string_view { u8"HTTPS://b.test:abc/y" },
             std::u8string_view { u8"http://b.test:1x/" },
             std::u8string_view { u8"//b.test:99999/y" },
             std::u8string_view { u8"http://" },
             std::u8string_view { u8"http:///y" },
             std::u8string_view { u8"http:y" },
             std::u8string_view { u8"//" },
             std::u8string_view { u8"http://[::1/y" },
             std::u8string_view { u8"http://b test/y" },
         })
    {
        CAPTURE(std::string { location.begin(), location.end() });
        CHECK(redirect_location_is_unreadable(u8"http://a.test/x", location));
    }
    // 읽히는 곳, 적은 호스트가 없는 상대 주소, 따로 다루는 `\`다.
    for (const std::u8string_view location : {
             std::u8string_view { u8"" },
             std::u8string_view { u8"http://b.test/y" },
             std::u8string_view { u8"http://user:secret@b.test:8080?q=a b" },
             std::u8string_view { u8"https://[::1]:81/" },
             std::u8string_view { u8"//b.test/a b" },
             std::u8string_view { u8"/y:99999" },
             std::u8string_view { u8"path/with:colon" },
             std::u8string_view { u8"?q" },
             std::u8string_view { u8"#part" },
             std::u8string_view { u8"http://user\\name@b.test/" },
         })
    {
        CAPTURE(std::string { location.begin(), location.end() });
        CHECK_FALSE(redirect_location_is_unreadable(u8"http://a.test/x", location));
    }
    // 따라가지 않는 곳은 읽을 까닭이 없다. 그 3xx가 답이다.
    CHECK_FALSE(redirect_location_is_unreadable(u8"http://a.test/x", u8"ftp://b.test:99999/y"));
    CHECK_FALSE(redirect_location_is_unreadable(u8"http://a.test/x", u8"mailto:someone@b.test"));
    CHECK_FALSE(redirect_location_is_unreadable(u8"https://a.test/x", u8"http://b.test:99999/y"));
    CHECK(redirect_location_is_unreadable(u8"https://a.test/x", u8"https://b.test:99999/y"));
}

TEST_CASE("Charset aliases are found whatever their case and padding", "[net][body]")
{
    using luil::net::charset_family;
    using luil::net::find_charset_family;

    CHECK(find_charset_family(u8" EUC-KR\t") == charset_family::korean);
    CHECK(find_charset_family(u8"Shift_JIS") == charset_family::japanese);
    CHECK(find_charset_family(u8"ISO_8859-1") == charset_family::latin1);
    CHECK(find_charset_family(u8"csISOLatin1") == charset_family::latin1);
    CHECK(find_charset_family(u8"iso-8859-15") == charset_family::other);
    CHECK(find_charset_family(u8"utf-8") == charset_family::other);
    CHECK(find_charset_family(u8"") == charset_family::other);
    CHECK(luil::net::lossy_charset_note(u8"euc-kr") == u8"Some bytes are not valid euc-kr; they were replaced.");
    CHECK(luil::net::lossy_charset_note(u8"x\n\u00E9") == u8"Some bytes are not valid x???; they were replaced.");
}

TEST_CASE("UTF-16 names are found whatever their case and padding", "[net][body]")
{
    using luil::net::find_utf16_order;
    using luil::net::utf16_order;

    CHECK(find_utf16_order(u8"utf-16") == utf16_order::little);
    CHECK(find_utf16_order(u8" UTF-16LE\t") == utf16_order::little);
    CHECK(find_utf16_order(u8"UCS-2") == utf16_order::little);
    CHECK(find_utf16_order(u8"unicode") == utf16_order::little);
    CHECK(find_utf16_order(u8"Utf-16BE") == utf16_order::big);
    CHECK(find_utf16_order(u8"unicodeFFFE") == utf16_order::big);
    CHECK(find_utf16_order(u8"utf-8") == utf16_order::none);
    CHECK(find_utf16_order(u8"utf-16x") == utf16_order::none);
    CHECK(find_utf16_order(u8"") == utf16_order::none);
}

TEST_CASE("UTF-16 bytes follow the byte order mark before the name", "[net][body]")
{
    using luil::net::transcode_utf16;
    using luil::net::utf16_order;

    const auto convert = [](const std::vector<std::uint8_t>& bytes, const utf16_order order) {
        std::u8string error {};
        const std::u8string text { transcode_utf16(bytes, order, u8"utf-16", error) };
        CHECK(error.empty());
        return text;
    };

    CHECK(convert({ 0x5Cu, 0xD5u, 0x41u, 0x00u }, utf16_order::little) == u8"한A");
    CHECK(convert({ 0xD5u, 0x5Cu, 0x00u, 0x41u }, utf16_order::big) == u8"한A");
    // BOM은 이름이 말한 차례를 뒤집고 글에 남지 않는다. 뒤에 다시 오는 것은 글자다.
    CHECK(convert({ 0xFFu, 0xFEu, 0x5Cu, 0xD5u }, utf16_order::big) == u8"한");
    CHECK(convert({ 0xFEu, 0xFFu, 0xD5u, 0x5Cu }, utf16_order::little) == u8"한");
    CHECK(convert({ 0xFFu, 0xFEu, 0xFFu, 0xFEu }, utf16_order::little) == u8"\uFEFF");
    CHECK(convert({ 0xFFu, 0xFEu }, utf16_order::little).empty());
    CHECK(convert({}, utf16_order::little).empty());
    CHECK(convert({ 0x3Du, 0xD8u, 0x00u, 0xDEu }, utf16_order::little) == u8"\U0001F600");
    CHECK(convert({ 0xD8u, 0x3Du, 0xDEu, 0x00u }, utf16_order::big) == u8"\U0001F600");
    CHECK(convert({ 0x41u, 0x00u, 0x00u, 0x00u, 0x42u, 0x00u }, utf16_order::little) == std::u8string { u8"A\0B", 3 });
}

TEST_CASE("UTF-16 that converts leaves the error text alone", "[net][body]")
{
    using luil::net::transcode_utf16;
    using luil::net::utf16_order;

    std::u8string error { u8"kept" };
    const std::vector<std::uint8_t> text { 0x5Cu, 0xD5u, 0x41u, 0x00u };
    CHECK(transcode_utf16(text, utf16_order::little, u8"utf-16", error) == u8"한A");
    CHECK(transcode_utf16({}, utf16_order::little, u8"utf-16", error).empty());
    CHECK(error == u8"kept");
}

TEST_CASE("Cut or unpaired UTF-16 is refused with the reason", "[net][body]")
{
    using luil::net::transcode_utf16;
    using luil::net::utf16_order;

    const auto refuse = [](const std::vector<std::uint8_t>& bytes, const std::u8string_view charset) {
        std::u8string error {};
        CHECK(transcode_utf16(bytes, utf16_order::little, charset, error).empty());
        return error;
    };

    CHECK(refuse({ 0x41u, 0x00u, 0x42u }, u8"utf-16le") == u8"The body has an odd byte count for utf-16le.");
    CHECK(refuse({ 0x41u }, u8"utf\n\u00E9") == u8"The body has an odd byte count for utf???.");
    const std::u8string_view unpaired { u8"Failed to convert the body from utf-16: an unpaired surrogate." };
    // 앞 짝만, 앞 짝 뒤의 다른 글자, 뒤 짝만이다.
    CHECK(refuse({ 0x41u, 0x00u, 0x3Du, 0xD8u }, u8"utf-16") == unpaired);
    CHECK(refuse({ 0x3Du, 0xD8u, 0x41u, 0x00u }, u8"utf-16") == unpaired);
    CHECK(refuse({ 0x00u, 0xDEu, 0x41u, 0x00u }, u8"utf-16") == unpaired);
}

TEST_CASE("Broken bytes are replaced one at a time and the rest is kept", "[net][body]")
{
    // 지어낸 두 바이트 부호화다: 0x80 위는 첫 바이트이고 뒤에 0x40..0x7E가 온다. 0xFF는 표에 없다.
    std::size_t calls { 0 };
    const auto decode = [&calls](const std::span<const std::uint8_t> bytes) -> std::optional<std::u8string> {
        ++calls;
        std::u8string text {};
        for (std::size_t at { 0 }; at < bytes.size(); ++at)
        {
            if (bytes[at] < 0x80u)
            {
                text.push_back(static_cast<char8_t>(bytes[at]));
                continue;
            }
            if (bytes[at] == 0xFFu || at + 1u >= bytes.size() || bytes[at + 1u] < 0x40u || bytes[at + 1u] > 0x7Eu)
                return std::nullopt;
            text += u8"한";
            ++at;
        }
        return text;
    };
    const auto convert = [&decode](const std::vector<std::uint8_t>& bytes, bool& replaced) {
        replaced = false;
        return luil::net::decode_replacing_invalid(bytes, decode, replaced);
    };

    bool replaced { false };
    CHECK(convert({ 'A', 0x81u, 0x41u, 'B' }, replaced) == u8"A한B");
    CHECK_FALSE(replaced);
    CHECK(convert({ 'A', 0xFFu, 'B' }, replaced) == u8"A\uFFFDB");
    CHECK(replaced);
    CHECK(convert({ 'A', 0x81u }, replaced) == u8"A\uFFFD");
    CHECK(replaced);
    CHECK(convert({ 0x81u }, replaced) == u8"\uFFFD");
    CHECK(convert({}, replaced).empty());
    CHECK_FALSE(replaced);

    // 조각 경계에 걸친 글자는 온전히 남고, 깨진 바이트가 든 조각만 글자마다 걷는다.
    std::vector<std::uint8_t> large(4095u, 'a');
    large.insert(large.end(), { 0x81u, 0x41u });
    large.insert(large.end(), 40000u, 'b');
    large.push_back(0xFFu);
    large.push_back('c');
    std::u8string expected(4095u, u8'a');
    expected += u8"한";
    expected.append(40000u, u8'b');
    expected += u8"\uFFFDc";
    calls = 0;
    CHECK(convert(large, replaced) == expected);
    CHECK(replaced);
    CHECK(calls < 6000u);
}

TEST_CASE("The status and the method say whether a body follows and a redirect can be taken", "[net][message]")
{
    using luil::net::http_method;
    using luil::net::is_redirect_status;
    using luil::net::response_has_body;

    for (const int status : { 200, 206, 301, 404, 500 })
    {
        CHECK(response_has_body(http_method::get, status));
        CHECK(response_has_body(http_method::extension, status));
        CHECK_FALSE(response_has_body(http_method::head, status));
    }
    for (const int status : { 100, 103, 199, 204, 304 })
        CHECK_FALSE(response_has_body(http_method::get, status));

    for (const int status : { 301, 302, 303, 307, 308 })
        CHECK(is_redirect_status(status));
    for (const int status : { 200, 300, 304, 305, 306, 309, 400 })
        CHECK_FALSE(is_redirect_status(status));
}

TEST_CASE("A redirect step is judged by the method before the count", "[net][message]")
{
    using luil::net::decide_redirect;
    using luil::net::http_method;
    using luil::net::redirect_action;
    using luil::net::redirect_step;

    struct verb_case
    {
        http_method method;
        // 301·302, 303, 307·308에서 다음 요청의 동사다. 303의 확장 메서드는 따라가지 않는다.
        http_method moved;
        http_method see_other;
        http_method kept;
    };
    const std::vector<verb_case> verbs {
        { http_method::get, http_method::get, http_method::get, http_method::get },
        { http_method::head, http_method::head, http_method::head, http_method::head },
        { http_method::post, http_method::get, http_method::get, http_method::post },
        { http_method::put, http_method::put, http_method::get, http_method::put },
        { http_method::patch, http_method::patch, http_method::get, http_method::patch },
        { http_method::remove, http_method::remove, http_method::get, http_method::remove },
        { http_method::options, http_method::options, http_method::get, http_method::options },
        { http_method::extension, http_method::extension, http_method::extension, http_method::extension },
    };
    for (const verb_case& verb : verbs)
        for (const int status : { 301, 302, 303, 307, 308 })
        {
            CAPTURE(static_cast<int>(verb.method), status);
            const redirect_step first { decide_redirect(verb.method, status, 0, 1) };
            const redirect_step beyond { decide_redirect(verb.method, status, 1, 1) };
            if (verb.method == http_method::extension && status == 303)
            {
                // 따라가지 않는 걸음은 횟수와 무관하게 그 답이 답이다.
                CHECK(first.action == redirect_action::answer);
                CHECK(beyond.action == redirect_action::answer);
                CHECK(decide_redirect(verb.method, status, 0, 0).action == redirect_action::answer);
                continue;
            }
            CHECK(first.action == redirect_action::follow);
            CHECK(first.method == (status == 303 ? verb.see_other : status <= 302 ? verb.moved : verb.kept));
            CHECK(beyond.action == redirect_action::too_many);
            CHECK(decide_redirect(verb.method, status, 0, 0).action == redirect_action::too_many);
        }
    CHECK(decide_redirect(http_method::get, 200, 0, 10).action == redirect_action::answer);
    CHECK(decide_redirect(http_method::get, 304, 0, 0).action == redirect_action::answer);
}

TEST_CASE("Only a redirect that asks again with GET drops the Content-Type header", "[net][message]")
{
    using luil::net::http_method;
    using luil::net::redirect_drops_content_type;

    for (const http_method method : { http_method::get, http_method::post, http_method::put, http_method::patch, http_method::remove, http_method::options })
    {
        CAPTURE(static_cast<int>(method));
        CHECK(redirect_drops_content_type(method, 303));
        CHECK(redirect_drops_content_type(method, 301) == (method == http_method::post));
        CHECK(redirect_drops_content_type(method, 302) == (method == http_method::post));
        CHECK_FALSE(redirect_drops_content_type(method, 307));
        CHECK_FALSE(redirect_drops_content_type(method, 308));
    }
    for (const int status : { 301, 302, 303, 307, 308 })
    {
        CHECK_FALSE(redirect_drops_content_type(http_method::head, status));
        CHECK_FALSE(redirect_drops_content_type(http_method::extension, status));
    }
}

TEST_CASE("A header written with an empty value is a header the app wrote", "[net][message]")
{
    using luil::net::has_header;
    using luil::net::http_header;

    const std::vector<http_header> headers { { u8"Content-Type", u8"" } };
    CHECK(has_header(headers, u8"content-type"));
    CHECK(has_header(headers, u8"CONTENT-TYPE"));
    CHECK_FALSE(has_header(headers, u8"accept-encoding"));
    CHECK_FALSE(has_header({}, u8"content-type"));
}

TEST_CASE("The default Content-Type is added only when the app wrote none", "[net][message]")
{
    using luil::net::collect_request_headers;
    using luil::net::http_header;

    luil::net::http_request request {};
    request.method = luil::net::http_method::post;
    request.body = { 1u };
    std::vector<http_header> headers {};
    http_error failure {};

    REQUIRE(collect_request_headers(request, headers, failure));
    CHECK(headers == std::vector<http_header> { { u8"Content-Type", u8"application/octet-stream" } });

    request.headers = { { u8"content-type", u8"" } };
    REQUIRE(collect_request_headers(request, headers, failure));
    CHECK(headers == request.headers);

    // `content_type`은 같은 이름의 줄보다 뒤에 서서 갈아 끼운다.
    request.content_type = u8"text/plain";
    REQUIRE(collect_request_headers(request, headers, failure));
    CHECK(headers == std::vector<http_header> { { u8"content-type", u8"" }, { u8"Content-Type", u8"text/plain" } });
}

TEST_CASE("Accept-Encoding is added only when the app wrote none", "[net][message]")
{
    using luil::net::added_accept_encoding;
    using luil::net::http_header;

    const std::vector<http_header> none {};
    CHECK(added_accept_encoding(none, true, u8"gzip, deflate") == u8"gzip, deflate");
    CHECK(added_accept_encoding(none, false, u8"gzip, deflate") == u8"identity");
    // 압축을 시스템이 청하는 백엔드는 풀 답에 아무것도 적지 않는다.
    CHECK(added_accept_encoding(none, true, {}).empty());
    CHECK(added_accept_encoding(none, false, {}) == u8"identity");

    for (const std::u8string_view value : { std::u8string_view { u8"" }, std::u8string_view { u8"br" } })
    {
        const std::vector<http_header> written { { u8"accept-encoding", std::u8string { value } } };
        CHECK(added_accept_encoding(written, true, u8"gzip, deflate").empty());
        CHECK(added_accept_encoding(written, false, u8"gzip, deflate").empty());
        CHECK(added_accept_encoding(written, false, {}).empty());
    }
}

TEST_CASE("The host the platform reads must match the host of the origin", "[net][message]")
{
    using luil::net::same_host;

    CHECK(same_host(u8"example.test", u8"example.test"));
    CHECK(same_host(u8"Example.TEST", u8"example.test"));
    CHECK(same_host(u8"[::1]", u8"[::1]"));
    CHECK(same_host(u8"[FE80::1]", u8"fe80::1"));
    CHECK(same_host(u8"::1", u8"[::1]"));
    CHECK_FALSE(same_host(u8"example.test", u8"other.test"));
    CHECK_FALSE(same_host(u8"example.test", u8"example.test."));
    CHECK_FALSE(same_host(u8"[::1]", u8"[::2]"));
    // 읽지 못한 호스트는 같다고 하지 않는다. 헤더를 지우는 쪽으로 틀린다.
    CHECK_FALSE(same_host(u8"example.test", u8""));
    CHECK_FALSE(same_host(u8"", u8"example.test"));
    CHECK_FALSE(same_host(u8"", u8""));
    CHECK_FALSE(same_host(u8"[]", u8"[]"));
}

TEST_CASE("A Content-Length that cannot be read is an unknown length", "[net][message]")
{
    using luil::net::content_length_or_zero;

    CHECK(content_length_or_zero(u8"0") == 0u);
    CHECK(content_length_or_zero(u8"4096") == 4096u);
    for (const std::u8string_view text : {
             std::u8string_view { u8"" },
             std::u8string_view { u8"abc" },
             std::u8string_view { u8"5abc" },
             std::u8string_view { u8"-1" },
             std::u8string_view { u8"+1" },
             std::u8string_view { u8" 12" },
             std::u8string_view { u8"12 " },
             std::u8string_view { u8"12, 12" },
             std::u8string_view { u8"5, 9" },
             std::u8string_view { u8"0x10" },
             std::u8string_view { u8"99999999999999999999999" },
         })
        CHECK(content_length_or_zero(text) == 0u);
}

TEST_CASE("A body that ends before its declared length is short", "[net][message]")
{
    using luil::net::http_header;
    using luil::net::http_method;
    using luil::net::response_body_is_short;

    const std::vector<http_header> declared { { u8"Content-Length", u8"4096" } };
    CHECK(response_body_is_short(http_method::get, 200, declared, false, 0u));
    CHECK(response_body_is_short(http_method::get, 200, declared, false, 4095u));
    CHECK(response_body_is_short(http_method::extension, 207, declared, false, 16u));
    CHECK(response_body_is_short(http_method::post, 500, declared, false, 16u));
    CHECK_FALSE(response_body_is_short(http_method::get, 200, declared, false, 4096u));

    // 몸이 없는 답의 길이는 오지 않을 몸의 크기고, 푼 몸의 길이는 압축된 크기다.
    CHECK_FALSE(response_body_is_short(http_method::head, 200, declared, false, 0u));
    CHECK_FALSE(response_body_is_short(http_method::get, 304, declared, false, 0u));
    CHECK_FALSE(response_body_is_short(http_method::get, 200, declared, true, 16u));

    const std::vector<http_header> chunked { { u8"Content-Length", u8"4096" }, { u8"transfer-encoding", u8"chunked" } };
    CHECK_FALSE(response_body_is_short(http_method::get, 200, chunked, false, 16u));
    CHECK_FALSE(response_body_is_short(http_method::get, 200, {}, false, 0u));
    for (const std::u8string_view text : { std::u8string_view { u8"abc" }, std::u8string_view { u8"-1" }, std::u8string_view { u8"99999999999999999999999" }, std::u8string_view { u8"5, 9" } })
    {
        const std::vector<http_header> unreadable { { u8"Content-Length", std::u8string { text } } };
        CHECK_FALSE(response_body_is_short(http_method::get, 200, unreadable, false, 0u));
    }

    // 같은 이름이 여럿이면 첫 줄이다. 전송이 몸을 끊는 줄과 같다.
    const std::vector<http_header> twice { { u8"Content-Length", u8"5" }, { u8"Content-Length", u8"9" } };
    CHECK_FALSE(response_body_is_short(http_method::get, 200, twice, false, 5u));
}

TEST_CASE("A declared length above the limit is refused unless the body is decoded", "[net][client]")
{
    using luil::net::declared_body_exceeds;
    using luil::net::http_header;
    using luil::net::http_method;

    const std::vector<http_header> declared { { u8"Content-Encoding", u8"identity" }, { u8"Content-Length", u8"4096" } };
    CHECK(declared_body_exceeds(http_method::get, 200, declared, false, 4095u));
    CHECK(declared_body_exceeds(http_method::get, 404, declared, false, 0u));
    CHECK_FALSE(declared_body_exceeds(http_method::get, 200, declared, false, 4096u));
    // 푼 몸의 길이는 선언한 길이로 알 수 없다.
    CHECK_FALSE(declared_body_exceeds(http_method::get, 200, declared, true, 16u));
    // 몸이 오지 않는 답과 길이를 모르는 답이다.
    CHECK_FALSE(declared_body_exceeds(http_method::head, 200, declared, false, 16u));
    CHECK_FALSE(declared_body_exceeds(http_method::get, 304, declared, false, 16u));
    CHECK_FALSE(declared_body_exceeds(http_method::get, 200, {}, false, 0u));
}

TEST_CASE("A heartbeat ends at its last round or at a failure that cannot change", "[net][client]")
{
    using luil::net::heartbeat_round_is_last;

    luil::net::http_heartbeat endless {};
    CHECK_FALSE(heartbeat_round_is_last(endless, 1000u, http_error_kind::none));
    CHECK_FALSE(heartbeat_round_is_last(endless, 1u, http_error_kind::timed_out));
    CHECK(heartbeat_round_is_last(endless, 1u, http_error_kind::invalid_url));

    luil::net::http_heartbeat twice {};
    twice.max_rounds = 2;
    CHECK_FALSE(heartbeat_round_is_last(twice, 1u, http_error_kind::none));
    CHECK(heartbeat_round_is_last(twice, 2u, http_error_kind::none));
    CHECK(heartbeat_round_is_last(twice, 2u, http_error_kind::timed_out));
}

TEST_CASE("A stall watch measures the idle time since the last progress", "[net][client]")
{
    using namespace std::chrono_literals;
    const std::chrono::steady_clock::time_point start { std::chrono::steady_clock::now() };

    luil::net::stall_watch watch {};
    CHECK_FALSE(watch.expired(start + 1h));

    watch.start(100ms, u8"late", start);
    CHECK(watch.remaining(start + 40ms) == 60ms);
    CHECK_FALSE(watch.expired(start + 99ms));
    CHECK(watch.expired(start + 100ms));
    watch.progress(start + 90ms);
    CHECK_FALSE(watch.expired(start + 150ms));
    CHECK(watch.expired(start + 190ms));
    watch.stop();
    CHECK_FALSE(watch.expired(start + 1h));

    // 0 이하의 상한은 재지 않는다. 앞서 선 시계도 내린다.
    watch.start(100ms, u8"late", start);
    watch.start(0ms, u8"late", start);
    CHECK_FALSE(watch.expired(start + 1h));

    watch.start(std::chrono::milliseconds::max(), u8"late", start);
    CHECK_FALSE(watch.expired(start + 1h));
}

TEST_CASE("Two stages that cannot be told apart share the sum of their limits", "[net][client]")
{
    using namespace std::chrono_literals;
    using luil::net::combined_timeout;

    CHECK(combined_timeout(2s, 60s) == 62s);
    CHECK(combined_timeout(0ms, 60s) == 0ms);
    CHECK(combined_timeout(2s, -1ms) == 0ms);
    CHECK(combined_timeout(std::chrono::milliseconds::max(), 1ms) == std::chrono::milliseconds::max());
}

TEST_CASE("A URL the backends cannot send is refused before the wire", "[net][message]")
{
    http_error failure {};
    CHECK_FALSE(parse_origin(u8"ftp://example.test/", failure).valid);
    CHECK(failure.kind == http_error_kind::unsupported_scheme);
    for (const std::u8string_view url : {
             std::u8string_view { u8"example.test/path" },
             std::u8string_view { u8"http:/example.test" },
             std::u8string_view { u8"http://exa mple.test/" },
             std::u8string_view { u8"http:///path" },
             std::u8string_view { u8"http://example.test:0/" },
             std::u8string_view { u8"http://example.test:65536/" },
             std::u8string_view { u8"http://[::1/" },
         })
    {
        http_error refused {};
        CHECK_FALSE(parse_origin(url, refused).valid);
        CHECK(refused.kind == http_error_kind::invalid_url);
    }
}

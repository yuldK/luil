#include "net/http_engine_rules.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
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

#if defined(_WIN32)
#include "net/http_engine_rules.h"
#include "net/http_utf16_text.h"
#include "net/winhttp/http_text_transcode.h"
#endif

#include "luil/net/http_body.h"
#include "luil/net/http_media_type.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// Windows의 코드 페이지 변환과 macOS의 CoreFoundation 변환이다. Android의 같은 축은 android_charset_tests.cpp가 JVM 안에서 본다.
namespace {
    using luil::net::http_body;
    using luil::net::http_media_type;

    [[nodiscard]] std::vector<std::uint8_t> bytes_of(const auto& fixture)
    {
        return std::vector<std::uint8_t> { fixture.begin(), fixture.end() };
    }

    [[nodiscard]] http_media_type media_type(const std::u8string_view header)
    {
        return luil::net::parse_media_type(header);
    }
}

TEST_CASE("The default transcoder really reads euc-kr", "[net][body]")
{
    // 손으로 적은 EUC-KR "한글"이다 (C7 D1 B1 DB).
    constexpr std::array<std::uint8_t, 4> korean { 0xC7u, 0xD1u, 0xB1u, 0xDBu };

    const http_body body { luil::net::decode_http_body(bytes_of(korean), media_type(u8"text/plain; charset=euc-kr"), {}, luil::net::codepage_text_transcoder()) };
    REQUIRE(body.parse_error.empty());
    REQUIRE(body.as_text() == u8"한글");
}

TEST_CASE("A broken euc-kr body keeps its text and says bytes were replaced", "[net][body]")
{
    // "한글 A " 뒤에 짝 잃은 첫 바이트 하나다. 바이트 하나 때문에 글 전체를 버리지 않는다.
    constexpr std::array<std::uint8_t, 8> broken { 0xC7u, 0xD1u, 0xB1u, 0xDBu, 0x20u, 0x41u, 0x20u, 0x81u };

    const http_body body { luil::net::decode_http_body(bytes_of(broken), media_type(u8"text/plain; charset=euc-kr"), {}, luil::net::codepage_text_transcoder()) };
    CHECK(body.parse_error.empty() == false);
    CHECK(body.as_text().starts_with(u8"한글 A "));
    CHECK(body.data().size() == broken.size());
}

// 갈고리의 계약이다 (`http_text_transcoder`): 다 옮겼으면 `error`를 건드리지 않는다. 앞 글을 비우는 것은 부르는 쪽이다.
TEST_CASE("The default transcoder leaves the error text alone when it succeeds", "[net][body]")
{
    const luil::net::http_text_transcoder convert { luil::net::codepage_text_transcoder() };
    const std::vector<std::uint8_t> korean { 0xC7u, 0xD1u };
    const std::vector<std::uint8_t> accent { 0xE9u };
    const std::vector<std::uint8_t> wide { 0x5Cu, 0xD5u };

    std::u8string error { u8"kept" };
    CHECK(convert(korean, u8"euc-kr", error) == u8"한");
    CHECK(convert(accent, u8"windows-1252", error) == u8"é");
    CHECK(convert(wide, u8"utf-16le", error) == u8"한");
    CHECK(convert({}, u8"euc-kr", error).empty());
    CHECK(error == u8"kept");

    // 앞 변환이 남긴 까닭은 다음 변환이 성공해도 남는다.
    error.clear();
    const std::vector<std::uint8_t> broken { 0xC7u, 0xD1u, 0x20u, 0x81u };
    CHECK(convert(broken, u8"euc-kr", error).starts_with(u8"한 "));
    const std::u8string reason { error };
    CHECK(reason.empty() == false);
    CHECK(convert(accent, u8"windows-1252", error) == u8"é");
    CHECK(error == reason);
}

#if defined(_WIN32)
// Android·macOS의 별칭표(net/http_engine_rules.h)는 Windows의 표와 같은 문자 집합으로 읽는다.
TEST_CASE("The shared charset aliases agree with the Windows code page table", "[net][body]")
{
    for (const luil::net::charset_alias& alias : luil::net::charset_aliases)
    {
        unsigned int expected { 1252u };
        if (alias.family == luil::net::charset_family::korean)
            expected = 949u;
        else if (alias.family == luil::net::charset_family::japanese)
            expected = 932u;

        INFO(std::string(alias.name.begin(), alias.name.end()));
        CHECK(luil::net::charset_code_page(alias.name) == expected);
    }
}

// Android·macOS·iOS의 UTF-16 변환(net/http_utf16_text.h)은 Windows의 변환기와 같은 이름을 읽고 같은 글을 내며 같은
// 바이트를 거절한다. 거절의 까닭은 글이 다르다 (Windows는 Win32 코드를 싣는다).
TEST_CASE("The shared UTF-16 conversion agrees with the Windows transcoder", "[net][body]")
{
    const std::vector<std::vector<std::uint8_t>> bodies {
        {},
        { 0x5Cu, 0xD5u, 0x41u, 0x00u },
        { 0xD5u, 0x5Cu, 0x00u, 0x41u },
        { 0xFFu, 0xFEu },
        { 0xFFu, 0xFEu, 0x5Cu, 0xD5u },
        { 0xFEu, 0xFFu, 0xD5u, 0x5Cu },
        { 0xFFu, 0xFEu, 0xFFu, 0xFEu, 0x41u, 0x00u },
        { 0x3Du, 0xD8u, 0x00u, 0xDEu },
        { 0xD8u, 0x3Du, 0xDEu, 0x00u },
        { 0x41u, 0x00u, 0x00u, 0x00u, 0x42u, 0x00u },
        { 0x41u, 0x00u, 0x42u },
        { 0x41u, 0x00u, 0x3Du, 0xD8u },
        { 0x3Du, 0xD8u, 0x41u, 0x00u },
        { 0x00u, 0xDEu, 0x41u, 0x00u },
        { 0xD8u, 0x3Du },
    };
    const luil::net::http_text_transcoder windows { luil::net::codepage_text_transcoder() };
    for (const luil::net::utf16_name& name : luil::net::utf16_names)
    {
        INFO(std::string(name.name.begin(), name.name.end()));
        CHECK(luil::net::charset_code_page(name.name) == (name.order == luil::net::utf16_order::big ? luil::net::utf16be_code_page : luil::net::utf16le_code_page));
        for (std::size_t index { 0 }; index < bodies.size(); ++index)
        {
            INFO("body " << index);
            std::u8string expected_error {};
            std::u8string error {};
            const std::u8string expected { windows(bodies[index], name.name, expected_error) };
            CHECK(luil::net::transcode_utf16(bodies[index], name.order, name.name, error) == expected);
            CHECK(error.empty() == expected_error.empty());
        }
    }
}

// 이름을 Windows 코드 페이지 번호로 옮기는 표다. macOS는 CoreFoundation이 IANA 이름을 직접 읽어 이 표가 없다.
TEST_CASE("The charset table answers the names servers actually send", "[net][body]")
{
    REQUIRE(luil::net::charset_code_page(u8"euc-kr") == 949u);
    REQUIRE(luil::net::charset_code_page(u8"KS_C_5601-1987") == 949u);
    REQUIRE(luil::net::charset_code_page(u8"shift_jis") == 932u);
    REQUIRE(luil::net::charset_code_page(u8"big5") == 950u);
    REQUIRE(luil::net::charset_code_page(u8"windows-1251") == 1251u);
    REQUIRE(luil::net::charset_code_page(u8"iso-8859-5") == 28595u);
    // 이름은 ISO지만 실제로 오는 바이트는 windows-1252다 (0x80~0x9F에 따옴표가
    // 든다). 28591로 읽으면 그 자리가 C1 제어 문자가 되어 **올바른 UTF-8인 채로**
    // 못 읽을 글이 나온다.
    REQUIRE(luil::net::charset_code_page(u8"iso-8859-1") == 1252u);
    REQUIRE(luil::net::charset_code_page(u8"latin1") == 1252u);
    REQUIRE(luil::net::charset_code_page(u8"utf-16le") == luil::net::utf16le_code_page);
    REQUIRE(luil::net::charset_code_page(u8"x-made-up") == 0u);
    REQUIRE(luil::net::charset_code_page(u8"") == 0u);
}
#endif

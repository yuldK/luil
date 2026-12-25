#include "luil/net/http_body.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <string>
#include <vector>

TEST_CASE("Android decodes Korean extended characters and Japanese with JVM charsets", "[android][net][charset]")
{
    const auto convert { luil::net::codepage_text_transcoder() };
    std::u8string error {};
    const std::vector<std::uint8_t> korean { 0xC7, 0xD1, 0xB1, 0xDB, 0x81, 0x41 };
    REQUIRE(convert(korean, u8" EUC-KR ", error) == u8"한글갂");
    REQUIRE(error.empty());
    const std::vector<std::uint8_t> japanese { 0x93, 0xFA, 0x96, 0x7B };
    REQUIRE(convert(japanese, u8"shift_jis", error) == u8"日本");
    REQUIRE(error.empty());
}

TEST_CASE("Android Latin-1 has the Windows-1252 interpretation and keeps embedded NUL", "[android][net][charset]")
{
    std::u8string error {};
    const std::vector<std::uint8_t> bytes { 0x80, 0x00, 0xE9 };
    const std::u8string result { luil::net::codepage_text_transcoder()(bytes, u8"iso-8859-1", error) };
    REQUIRE(result == std::u8string { u8"€\0é", 6 });
    REQUIRE(error.empty());
}

TEST_CASE("Android reads every Latin-1 alias as Windows-1252", "[android][net][charset]")
{
    const auto convert { luil::net::codepage_text_transcoder() };
    const std::vector<std::uint8_t> quote { 0x93 };
    for (const std::u8string_view name : { std::u8string_view { u8"iso_8859-1" }, std::u8string_view { u8"l1" }, std::u8string_view { u8"cp819" }, std::u8string_view { u8"csisolatin1" }, std::u8string_view { u8"latin-1" } })
    {
        std::u8string error {};
        CHECK(convert(quote, name, error) == u8"\u201C");
        CHECK(error.empty());
    }
}

TEST_CASE("Android charset decoding replaces broken input, keeps the rest and recovers for the next body", "[android][net][charset]")
{
    const auto convert { luil::net::codepage_text_transcoder() };
    std::u8string error {};
    const std::vector<std::uint8_t> truncated { 0x81 };
    REQUIRE(convert(truncated, u8"cp949", error) == u8"\uFFFD");
    REQUIRE(error.empty() == false);
    const std::vector<std::uint8_t> middle { 0xC7, 0xD1, 0x20, 0x41, 0x20, 0x81 };
    error.clear();
    REQUIRE(convert(middle, u8"euc-kr", error) == u8"한 A \uFFFD");
    REQUIRE(error.find(u8"euc-kr") != std::u8string::npos);
    const std::vector<std::uint8_t> good { 0xE9 };
    error.clear();
    REQUIRE(convert(good, u8"windows-1252", error) == u8"é");
    REQUIRE(error.empty());
}

TEST_CASE("Android charset decoding leaves the error text alone when it succeeds", "[android][net][charset]")
{
    const auto convert { luil::net::codepage_text_transcoder() };
    std::u8string error { u8"kept" };
    const std::vector<std::uint8_t> accent { 0xE9 };
    REQUIRE(convert(accent, u8"windows-1252", error) == u8"é");
    const std::vector<std::uint8_t> wide { 0x5C, 0xD5 };
    REQUIRE(convert(wide, u8"utf-16le", error) == u8"한");
    REQUIRE(convert({}, u8"utf-16le", error).empty());
    REQUIRE(error == u8"kept");
}

TEST_CASE("Android charset decoding refuses a name the platform does not know", "[android][net][charset]")
{
    std::u8string error {};
    const std::vector<std::uint8_t> bytes { 0x41 };
    REQUIRE(luil::net::codepage_text_transcoder()(bytes, u8"x-made-up", error).empty());
    REQUIRE(error.find(u8"x-made-up") != std::u8string::npos);
}

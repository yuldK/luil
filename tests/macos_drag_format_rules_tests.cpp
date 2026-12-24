#include "luil/ui/ui_element.h"
#include "macos/drag_format_rules.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

TEST_CASE("macOS drag formats carry the Win32 names beside the pasteboard types", "[macos][dragdrop]")
{
    luil::drag_payload payload {};
    payload.formats = luil::macos::drag_formats_of({ u8"public.utf8-plain-text", u8"public.url", u8"public.html", u8"public.png", u8"com.example.own" }, false);
    // 원래 이름은 그대로 남고 Win32 이름이 바로 뒤에 선다.
    const std::vector<std::u8string> expected {
        u8"public.utf8-plain-text",
        u8"CF_UNICODETEXT",
        u8"public.url",
        u8"UniformResourceLocatorW",
        u8"public.html",
        u8"HTML Format",
        u8"public.png",
        u8"PNG",
        u8"com.example.own",
    };
    REQUIRE(payload.formats == expected);
    REQUIRE(payload.has_format(u8"CF_UNICODETEXT"));
    REQUIRE(payload.has_format(u8"UniformResourceLocatorW"));
    REQUIRE(payload.has_format(u8"HTML Format"));
    REQUIRE(payload.has_format(u8"PNG"));
    REQUIRE(payload.has_format(u8"public.url"));
    REQUIRE_FALSE(payload.has_format(u8"CF_HDROP"));
}

TEST_CASE("macOS file drags also name CF_HDROP and list each format once", "[macos][dragdrop]")
{
    const std::vector<std::u8string> files { luil::macos::drag_formats_of({ u8"public.file-url", u8"public.file-url" }, true) };
    REQUIRE(files == std::vector<std::u8string> { u8"public.file-url", u8"CF_HDROP" });
    const std::vector<std::u8string> named { luil::macos::drag_formats_of({ u8"PNG", u8"public.png" }, false) };
    REQUIRE(named == std::vector<std::u8string> { u8"PNG", u8"public.png" });
}

TEST_CASE("macOS drag helpers read Win32 format names from the matching pasteboard type", "[macos][dragdrop]")
{
    REQUIRE(luil::macos::pasteboard_type_of(u8"CF_TEXT") == u8"public.utf8-plain-text");
    REQUIRE(luil::macos::pasteboard_type_of(u8"CF_OEMTEXT") == u8"public.utf8-plain-text");
    REQUIRE(luil::macos::pasteboard_type_of(u8"UniformResourceLocator") == u8"public.url");
    REQUIRE(luil::macos::pasteboard_type_of(u8"public.tiff") == u8"public.tiff");
}

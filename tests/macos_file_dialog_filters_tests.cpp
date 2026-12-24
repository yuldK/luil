#include "macos/file_dialog_filters.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <utility>
#include <vector>

namespace {
    [[nodiscard]] luil::macos::panel_filter filter_of(const luil::file_dialog_kind kind, std::vector<luil::file_filter> filters)
    {
        luil::file_dialog_request request {};
        request.kind = kind;
        request.filters = std::move(filters);
        return luil::macos::panel_filter_of(request);
    }
}

TEST_CASE("macOS panel filters join the extensions of every filter", "[macos][file_dialog]")
{
    const auto result { filter_of(luil::file_dialog_kind::save, { { u8"글", { u8"*.txt", u8".md" } }, { u8"그림", { u8"png" } } }) };
    REQUIRE(result.extensions == std::vector<std::u8string> { u8"txt", u8"md", u8"png" });
    REQUIRE(result.other_extensions_allowed == false);
}

TEST_CASE("macOS save panel keeps the first filter's extension beside an all-files filter", "[macos][file_dialog]")
{
    const std::vector<luil::file_filter> filters { { u8"글", { u8"txt" } }, { u8"모든 파일", { u8"*" } } };
    const auto save { filter_of(luil::file_dialog_kind::save, filters) };
    REQUIRE(save.extensions == std::vector<std::u8string> { u8"txt" });
    REQUIRE(save.other_extensions_allowed);
    // 열기 패널은 `*`가 있으면 거르지 않는다.
    REQUIRE(filter_of(luil::file_dialog_kind::open, filters).extensions.empty());
    REQUIRE(filter_of(luil::file_dialog_kind::open_multiple, filters).extensions.empty());
}

TEST_CASE("macOS save panel appends nothing when the first filter names no extension", "[macos][file_dialog]")
{
    // 첫 거르개에 구체 확장자가 없으면 뒤 거르개의 것을 붙이지 않는다 (Windows와 같다).
    REQUIRE(filter_of(luil::file_dialog_kind::save, { { u8"모든 파일", { u8"*.*" } }, { u8"글", { u8"txt" } } }).extensions.empty());
    REQUIRE(filter_of(luil::file_dialog_kind::save, {}).extensions.empty());
}

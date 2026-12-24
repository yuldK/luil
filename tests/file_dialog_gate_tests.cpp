#include "host/file_dialog_gate.h"
#include "ios/file_dialog_name.h"
#include "luil/app/file_dialog.h"

#include <catch2/catch_test_macros.hpp>

#include <stdexcept>

TEST_CASE("A throwing file dialog delegate releases both admission paths before the next wake", "[file_dialog]")
{
    luil::file_dialog_gate gate {};
    SECTION("named request")
    {
        REQUIRE(gate.try_begin(7));
    }
    SECTION("rejection")
    {
        REQUIRE(gate.rejection({}).has_value());
    }
    int wakes { 0 };
    int delivered { 0 };
    const auto complete = [&](const bool fail) {
        const auto wake = [&]() noexcept {
            ++wakes;
        };
        const luil::file_dialog_completion completion { gate, wake };
        REQUIRE_FALSE(gate.try_begin(9));
        if (fail)
            throw std::runtime_error("delegate");
        ++delivered;
    };
    REQUIRE_THROWS_AS(complete(true), std::runtime_error);
    REQUIRE(wakes == 1);
    REQUIRE(gate.try_begin(8));
    complete(false);
    REQUIRE(wakes == 2);
    REQUIRE(delivered == 1);
    REQUIRE_FALSE(gate.try_begin(8));
    REQUIRE(gate.try_begin(9));
}

TEST_CASE("File dialog requests are deduplicated across intervening IDs", "[file_dialog]")
{
    luil::file_dialog_gate gate {};
    REQUIRE(gate.try_begin(7));
    REQUIRE_FALSE(gate.try_begin(7));
    REQUIRE_FALSE(gate.try_begin(8));
    gate.finish();
    REQUIRE(gate.try_begin(8));
    gate.finish();
    REQUIRE_FALSE(gate.try_begin(7));
    REQUIRE_FALSE(gate.try_begin(8));
}

TEST_CASE("File dialog requests without an ID fail instead of opening once", "[file_dialog]")
{
    luil::file_dialog_gate gate {};
    const luil::file_dialog_request unnamed {};
    // 기본값 0은 열지 않고 매번 같은 frame에 실패를 거듭 보내지도 않는다.
    REQUIRE_FALSE(gate.try_begin(0));
    const auto rejected { gate.rejection(unnamed) };
    REQUIRE(rejected.has_value());
    REQUIRE(rejected->id == 0);
    REQUIRE(rejected->status == luil::file_dialog_status::failed);
    REQUIRE(rejected->error.empty() == false);
    REQUIRE_FALSE(gate.rejection(unnamed).has_value());
    REQUIRE_FALSE(gate.try_begin(9));
    gate.finish();
    REQUIRE_FALSE(gate.rejection(unnamed).has_value());
    // 요청이 빠졌다가 다시 오면 다시 알린다.
    gate.idle();
    REQUIRE(gate.rejection(unnamed).has_value());
    gate.finish();
    REQUIRE(gate.try_begin(9));
    REQUIRE_FALSE(gate.rejection(unnamed).has_value());
    gate.finish();
    REQUIRE(gate.rejection(unnamed).has_value());
    REQUIRE_FALSE(gate.try_begin(0));
    const luil::file_dialog_request named { .id = 10 };
    REQUIRE_FALSE(gate.rejection(named).has_value());
}

TEST_CASE("iOS save names stay inside the selected folder and append a missing extension", "[file_dialog][ios]")
{
    luil::file_dialog_request request { .kind = luil::file_dialog_kind::save };
    REQUIRE(luil::ios::save_file_name(request) == u8"Untitled");
    request.filters = { { u8"Text", { u8"*", u8"*.txt" } } };
    REQUIRE(luil::ios::save_file_name(request) == u8"Untitled.txt");
    request.default_name = u8"문서";
    REQUIRE(luil::ios::save_file_name(request) == u8"문서.txt");
    request.default_name = u8"문서.md";
    REQUIRE(luil::ios::save_file_name(request) == u8"문서.md");
    for (const auto* name : { u8".", u8"..", u8"../other", u8"bad\\name", u8"/outside" })
    {
        request.default_name = name;
        REQUIRE_FALSE(luil::ios::save_file_name(request).has_value());
    }
    request.default_name.clear();
    request.filters.front().extensions = { u8"*.txt/other" };
    REQUIRE_FALSE(luil::ios::save_file_name(request).has_value());

    // 확장자는 첫 거르개에서만 찾는다. 첫 거르개에 구체적인 확장자가 없으면 뒤 거르개의 것을 붙이지 않는다.
    request.filters = { { u8"All", { u8"*" } }, { u8"Text", { u8"*.txt" } } };
    REQUIRE(luil::ios::save_file_name(request) == u8"Untitled");
    request.default_name = u8"문서";
    REQUIRE(luil::ios::save_file_name(request) == u8"문서");
}

TEST_CASE("File dialog consumers hold folder access until the last result copy is released", "[file_dialog][ios]")
{
    luil::file_dialog_result result {};
    result.access = std::make_shared<int>(1);
    const std::weak_ptr<const void> access { result.access };
    auto pending { result };
    result = {};
    REQUIRE_FALSE(access.expired());
    pending = {};
    REQUIRE(access.expired());
}

TEST_CASE("File dialog results preserve UTF-8 paths and distinct outcomes", "[file_dialog]")
{
    const luil::file_dialog_result chosen { 9, luil::file_dialog_status::chosen, { u8"C:/자료/그림.png", u8"D:/📷/b.png" } };
    REQUIRE(chosen.paths.size() == 2);
    REQUIRE(chosen.paths[1] == u8"D:/📷/b.png");
    REQUIRE(luil::file_dialog_result {}.status == luil::file_dialog_status::cancelled);
    REQUIRE(luil::file_dialog_status::cancelled != luil::file_dialog_status::failed);
    REQUIRE(luil::file_dialog_status::unsupported != luil::file_dialog_status::failed);
}

// 원본을 주고 교체를 OS가 확인하는 플랫폼은 두 표지를 건드리지 않는다. 앞 칸만 채운 결과는 둘 다 거짓이어야 한다.
TEST_CASE("File dialog results report originals with confirmed replacement by default", "[file_dialog]")
{
    const luil::file_dialog_result chosen { 9, luil::file_dialog_status::chosen, { u8"C:/자료/그림.png" } };
    REQUIRE_FALSE(chosen.copied);
    REQUIRE_FALSE(chosen.replace_unconfirmed);
}

#include "win32/surface_window_class.h"

#include <catch2/catch_test_macros.hpp>

#include <string>

TEST_CASE("A surface window class registers once and keeps its name", "[win32][surface-class]")
{
    const HINSTANCE instance { GetModuleHandleW(nullptr) };
    luil::win32::surface_window_class first {};
    const std::wstring* const name { first.ensure(instance, L"luil.tests.surface_class", CS_HREDRAW | CS_DBLCLKS, &DefWindowProcW) };
    REQUIRE(name != nullptr);
    CHECK(*name == L"luil.tests.surface_class");

    WNDCLASSEXW registered {};
    registered.cbSize = sizeof(registered);
    REQUIRE(GetClassInfoExW(instance, name->c_str(), &registered) != FALSE);
    CHECK(registered.style == (CS_HREDRAW | CS_DBLCLKS));

    // 등록한 뒤에는 다른 이름을 줘도 처음 이름이다.
    CHECK(first.ensure(instance, L"luil.tests.other_class", 0, &DefWindowProcW) == name);
    CHECK(*name == L"luil.tests.surface_class");

    // 앞 창이 남긴 같은 이름의 클래스는 그대로 쓴다.
    luil::win32::surface_window_class second {};
    const std::wstring* const reused { second.ensure(instance, L"luil.tests.surface_class", 0, &DefWindowProcW) };
    REQUIRE(reused != nullptr);
    CHECK(*reused == L"luil.tests.surface_class");

    CHECK(UnregisterClassW(L"luil.tests.surface_class", instance) != FALSE);
}

TEST_CASE("A surface window class that could not be registered is tried again", "[win32][surface-class]")
{
    const HINSTANCE instance { GetModuleHandleW(nullptr) };
    luil::win32::surface_window_class subject {};
    // 창 클래스 이름은 255자를 넘을 수 없다.
    CHECK(subject.ensure(instance, std::wstring(300, L'x'), 0, &DefWindowProcW) == nullptr);

    const std::wstring* const name { subject.ensure(instance, L"luil.tests.retried_class", 0, &DefWindowProcW) };
    REQUIRE(name != nullptr);
    CHECK(*name == L"luil.tests.retried_class");
    CHECK(UnregisterClassW(L"luil.tests.retried_class", instance) != FALSE);
}

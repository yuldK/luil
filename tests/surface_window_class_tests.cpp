#include "win32/surface_window_class.h"

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>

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

TEST_CASE("A surface window class takes names of one to 255 characters", "[win32][surface-class]")
{
    const HINSTANCE instance { GetModuleHandleW(nullptr) };
    luil::win32::surface_window_class subject {};
    CHECK(subject.ensure(instance, {}, 0, &DefWindowProcW) == nullptr);
    CHECK(subject.ensure(instance, std::wstring(256, L'x'), 0, &DefWindowProcW) == nullptr);
    // OS는 0 문자 앞까지만 읽어 다른 이름의 클래스를 등록한다.
    CHECK(subject.ensure(instance, std::wstring { L"luil.tests\0hidden", 17 }, 0, &DefWindowProcW) == nullptr);
    WNDCLASSEXW shortened {};
    shortened.cbSize = sizeof(shortened);
    CHECK(GetClassInfoExW(instance, L"luil.tests", &shortened) == FALSE);

    const std::wstring longest(255, L'x');
    const std::wstring* const name { subject.ensure(instance, longest, 0, &DefWindowProcW) };
    REQUIRE(name != nullptr);
    CHECK(*name == longest);
    CHECK(UnregisterClassW(longest.c_str(), instance) != FALSE);
}

TEST_CASE("An app class name leaves room for the longest surface suffix", "[win32][surface-class]")
{
    using namespace luil::win32;
    CHECK_FALSE(valid_window_class_name({}));
    CHECK(valid_window_class_name(std::wstring(255, L'x')));
    CHECK_FALSE(valid_window_class_name(std::wstring(256, L'x')));
    CHECK_FALSE(valid_window_class_name(std::wstring_view { L"a\0b", 3 }));

    const std::wstring longest(max_app_class_name_length, L'x');
    CHECK_FALSE(valid_app_class_name({}));
    CHECK(valid_app_class_name(longest));
    CHECK_FALSE(valid_app_class_name(longest + L'x'));
    CHECK_FALSE(valid_app_class_name(std::wstring_view { L"a\0b", 3 }));

    // 한도에 꼭 맞는 이름은 모든 표면의 클래스가 서고, 한 글자만 넘어도 서지 않는 표면이 있다.
    bool every_longer_name_fits { true };
    for (const surface_class_kind kind : { surface_class_kind::secondary, surface_class_kind::docked, surface_class_kind::popup, surface_class_kind::rounded_popup })
    {
        CHECK(valid_window_class_name(surface_class_name(longest, kind)));
        every_longer_name_fits = every_longer_name_fits && valid_window_class_name(surface_class_name(longest + L'x', kind));
    }
    CHECK_FALSE(every_longer_name_fits);
    CHECK(surface_class_name(L"App", surface_class_kind::rounded_popup) == L"App.PopupRounded");
}

TEST_CASE("A surface window class that the system refused is tried again", "[win32][surface-class]")
{
    const HINSTANCE instance { GetModuleHandleW(nullptr) };
    luil::win32::surface_window_class subject {};
    // 이름은 맞고 스타일이 틀렸다. 이름을 보는 자리를 지나 OS가 거절한다.
    constexpr UINT invalid_style { 0x80000000u };
    CHECK(subject.ensure(instance, L"luil.tests.refused_class", invalid_style, &DefWindowProcW) == nullptr);

    const std::wstring* const name { subject.ensure(instance, L"luil.tests.refused_class", 0, &DefWindowProcW) };
    REQUIRE(name != nullptr);
    CHECK(*name == L"luil.tests.refused_class");
    CHECK(UnregisterClassW(L"luil.tests.refused_class", instance) != FALSE);
}

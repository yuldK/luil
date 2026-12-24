#include "ios/app_call_guard.h"

#include <catch2/catch_test_macros.hpp>

#include <stdexcept>
#include <string>

// iOS host가 앱의 delegate를 부를 때의 예외 방벽이다 (src/ios/app_call_guard.h). 헤더만 써서 UIKit 없이 돈다.
namespace {
    using luil::ios::guard_app_call;
}

TEST_CASE("a guarded app call passes its answer through", "[ios][app-call]")
{
    int reports { 0 };
    const std::u8string answer { guard_app_call([] { return std::u8string { u8"message" }; }, [&reports] { ++reports; }) };
    REQUIRE(answer == u8"message");
    REQUIRE(reports == 0);
}

TEST_CASE("an app call that throws gives an empty answer and is reported once", "[ios][app-call]")
{
    int reports { 0 };
    const auto make = []() -> std::u8string { throw std::runtime_error { "factory" }; };
    REQUIRE(guard_app_call(make, [&reports] { ++reports; }).empty());
    REQUIRE(reports == 1);
}

TEST_CASE("a guarded app call without an answer is contained too", "[ios][app-call]")
{
    int calls { 0 };
    int reports { 0 };
    guard_app_call([&calls] { ++calls; }, [&reports] { ++reports; });
    REQUIRE(calls == 1);
    REQUIRE(reports == 0);

    // 형식을 가리지 않고 던진 것은 모두 거둔다.
    guard_app_call([] { throw 1; }, [&reports] { ++reports; });
    REQUIRE(reports == 1);
}

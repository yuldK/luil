#include "host/fence_wait.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <numeric>
#include <vector>

TEST_CASE("Fence wait slices stop exactly at the budget", "[win32][renderer]")
{
    // 예산 안에서는 슬라이스 길이 그대로다.
    STATIC_REQUIRE(luil::next_fence_wait_slice(0) == luil::fence_wait_slice_ms);

    // 마지막 슬라이스는 남은 예산으로 줄어든다 — 총 대기가 예산을 넘지 않는다.
    STATIC_REQUIRE(luil::next_fence_wait_slice(900, 1'000, 400) == 100);
    // 슬라이스가 예산보다 크면 예산이 곧 슬라이스다.
    STATIC_REQUIRE(luil::next_fence_wait_slice(0, 300, 500) == 300);

    // 예산이 소진되면 0 — 호출하는 loop의 유일한 종료 조건이다.
    STATIC_REQUIRE(luil::next_fence_wait_slice(luil::fence_wait_budget_ms) == 0);
    STATIC_REQUIRE(luil::next_fence_wait_slice(1'000, 1'000, 400) == 0);
    STATIC_REQUIRE(luil::next_fence_wait_slice(2'000, 1'000, 400) == 0);
}

// 렌더러가 도는 loop 그 자체에 가짜 대기를 넣는다. 어떤 대기 함수를 어떤 시한으로 부르는지는 렌더러의 몫이라
// 여기서 보지 않는다.
TEST_CASE("Fence wait loop spends the budget and terminates", "[win32][renderer]")
{
    // 신호가 영영 오지 않는 최악에서도 예산만큼 기다린 뒤 끝난다.
    std::vector<std::uint32_t> slices {};
    int asked { 0 };
    luil::wait_in_fence_slices(
        [&slices](const std::uint32_t slice_ms) {
            slices.push_back(slice_ms);
            // loop가 끝나지 않게 망가져도 시험은 실패로 끝난다.
            return slices.size() > 1'000u;
        }
        , [&asked] {
            ++asked;
            return false;
        }
    );
    REQUIRE(slices.size() == luil::fence_wait_budget_ms / luil::fence_wait_slice_ms);
    CHECK(std::ranges::all_of(slices, [](const std::uint32_t slice_ms) { return slice_ms == luil::fence_wait_slice_ms; }));
    CHECK(std::accumulate(slices.begin(), slices.end(), std::uint32_t { 0 }) == luil::fence_wait_budget_ms);
    CHECK(asked == static_cast<int>(slices.size()));
}

TEST_CASE("Fence wait loop shortens the last slice to the budget left", "[win32][renderer]")
{
    std::vector<std::uint32_t> slices {};
    luil::wait_in_fence_slices(
        [&slices](const std::uint32_t slice_ms) {
            slices.push_back(slice_ms);
            return slices.size() > 1'000u;
        }
        , [] { return false; }, 1'000, 400
    );
    CHECK(slices == std::vector<std::uint32_t> { 400, 400, 200 });
}

TEST_CASE("Fence wait loop stops at a finished wait or a removed device", "[win32][renderer]")
{
    int waits { 0 };
    int asked { 0 };

    SECTION("the wait finishes on the third slice")
    {
        luil::wait_in_fence_slices(
            [&waits](const std::uint32_t) { return ++waits == 3; }
            , [&asked] {
                ++asked;
                return false;
            }
        );
        CHECK(waits == 3);
        // 끝난 대기 뒤에는 장치를 묻지 않는다.
        CHECK(asked == 2);
    }

    SECTION("the device is removed after the second slice")
    {
        luil::wait_in_fence_slices(
            [&waits](const std::uint32_t) {
                ++waits;
                return waits > 1'000;
            }
            , [&asked] { return ++asked == 2; }
        );
        CHECK(waits == 2);
        CHECK(asked == 2);
    }
}

TEST_CASE("Fence wait budget clears the default TDR window", "[win32][renderer]")
{
    // 기본 Windows에서는 TDR(TdrDelay 2초)이 device removal로 대기를 풀어 준다.
    // 예산이 그보다 짧으면 정상 복구 경로를 가로채는 것이 되므로, 예산은 TDR이
    // 일할 시간을 넉넉히 준 뒤에야 포기하는 값이어야 한다.
    STATIC_REQUIRE(luil::fence_wait_budget_ms > 2'000);
    // 슬라이스는 removal 감지 지연의 상한이다. 0이면 loop가 공회전한다.
    STATIC_REQUIRE(luil::fence_wait_slice_ms > 0);
}

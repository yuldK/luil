#pragma once

#include <algorithm>
#include <chrono>
#include <optional>

namespace luil {
    // logic thread가 app inbox를 한 번에 기다리는 시간이다. 예고한 tick이 없거나 멀면 `idle_receive_wait`다 (종료 신호를
    // 확인하는 주기).
    inline constexpr std::chrono::milliseconds idle_receive_wait { 250 };

    // 남은 시간은 **올린다.** 내리면 1ms에 못 미치는 나머지가 0이 되고, 0은 곧바로 돌아오는 대기라 tick 시각이 될 때까지
    // 쉬지 않고 돈다. 지난 tick은 0이다.
    [[nodiscard]] inline std::chrono::milliseconds tick_receive_wait(const std::optional<std::chrono::steady_clock::time_point> next_tick, const std::chrono::steady_clock::time_point now) noexcept
    {
        if (next_tick.has_value() == false)
            return idle_receive_wait;
        return std::clamp(std::chrono::ceil<std::chrono::milliseconds>(*next_tick - now), std::chrono::milliseconds { 0 }, idle_receive_wait);
    }
}

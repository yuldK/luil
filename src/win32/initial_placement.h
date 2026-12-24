#pragma once

#include "luil/win32/win32_window.h"

#include <windows.h>

#include <cstdint>
#include <optional>

namespace luil::win32 {
    // 저장 배치에서 푼 첫 창의 자리다.
    struct initial_window_placement
    {
        window_placement placement {};
        RECT screen_bounds {};
        std::uint32_t dpi { 96 };
    };

    // 저장 배치를 만들 창의 화면 사각형으로 옮긴다. 주 창과 보조 창이 같은 규칙을 쓴다.
    //  - 최소 크기는 논리 픽셀이고 창에 실제 적용할 DPI로 견준다.
    //  - 배치가 깨졌거나, 그 모니터가 없거나, 최소 크기보다 작으면 빈 값이다. 그때 창은 저장 배치 없이 선다.
    [[nodiscard]] std::optional<initial_window_placement> resolve_initial_placement(const window_placement& placement, int minimum_width, int minimum_height, float scale_override) noexcept;
    // 주 창의 저장 배치(`window_config::initial_placement`)를 푼다.
    [[nodiscard]] std::optional<initial_window_placement> resolve_initial_placement(const window_config& config) noexcept;
}

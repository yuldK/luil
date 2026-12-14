#pragma once

#include <cstdint>
#include <string_view>

namespace luil {
    // 화면 배율 재정의다 (`window_config::scale_override`, 환경 변수 `LUIL_SCALE`).
    // 시스템 배율을 바꾸지 않고 문서 캡처·시각 검증·자동 test에서 큰 배율의 모양을 본다.
    // 플랫폼을 모르는 계산만 여기 두고, 창은 표면의 배율을 정할 때 이것을 거친다.

    // 받아들이는 배율의 범위다. 밖의 값은 재정의가 없는 것(0)으로 본다 — 잘못 친 값으로 창이 쓸 수 없게 커지지 않는다.
    inline constexpr float minimum_scale_override { 0.5f };
    inline constexpr float maximum_scale_override { 4.0f };

    // 재정의 값을 다듬는다. 범위 안의 유한한 값은 그대로, 그 밖(0·음수·NaN·범위 밖)은 0이다.
    [[nodiscard]] float valid_scale_override(float scale) noexcept;
    // 환경 변수의 글을 배율로 읽는다. "1.5"와 "150%"를 받고 앞뒤 공백은 무시한다. 읽을 수 없거나 범위 밖이면 0이다.
    [[nodiscard]] float scale_override_from_text(std::string_view text) noexcept;
    // 창에 쓸 재정의다. 설정 값이 있으면 그것이고, 없으면 환경 변수의 값이다. 둘 다 없으면 0이다.
    [[nodiscard]] float effective_scale_override(float configured, std::string_view environment) noexcept;
    // 표면의 배율(DPI)이다. 재정의가 있으면 `96 × 재정의`이고 시스템이 알린 값(`system_dpi`)은 보지 않는다 —
    // 모니터를 옮겨도 그대로다. 없으면 `system_dpi`다.
    [[nodiscard]] std::uint32_t dpi_with_override(std::uint32_t system_dpi, float scale_override) noexcept;
}

#pragma once

#include "luil/theme/ui_theme.h"

#include <array>

// 강조색을 짓고 색 규칙을 재는 계산이다 (theme 안에서만 쓴다).
//  - 내장 표(assets/accents.json)는 OKLCH에서 밝기를 역할마다 고정하고 색상(hue)을 보존해 만들어졌다. 실행 시점에
//    짓는 색도 같은 계산을 써야 정적 항목들 곁에서 다른 규칙으로 만든 색처럼 보이지 않는다.
//  - 변환 행렬은 Björn Ottosson의 OKLab 공개 계수다.
namespace luil::color_math {
    // 색 하나를 밝기, 채도, 색상 방향으로 나눈 값이다. 무채색이면 채도와 방향이 0이다.
    struct color_key
    {
        double lightness { 0.0 };
        double chroma { 0.0 };
        double hue_a { 0.0 };
        double hue_b { 0.0 };
    };

    // sRGB 채널(0~1)을 선형 값으로 편다.
    [[nodiscard]] double linear_channel(double value) noexcept;

    // 알파는 보지 않는다.
    [[nodiscard]] color_key key_of(ui_color color) noexcept;

    // 키의 색상을 지키고 밝기와 채도를 정한 불투명 색이다.
    //  - 채도가 그 밝기의 sRGB 밖이면 들어올 때까지 줄인다. 내장 표의 값들도 이렇게 잘려 있다.
    [[nodiscard]] ui_color tone_color(const color_key& key, double chroma, double lightness) noexcept;

    // 키 하나를 사다리의 한쪽에 세운 네 역할이다. 키의 채도가 상한보다 낮으면 낮은 대로 남는다.
    [[nodiscard]] accent_color_set ramp_colors(ui_color key, const accent_ramp_tones& ramp) noexcept;

    // `top`을 불투명한 `bottom`에 알파만큼 얹은 불투명 색이다.
    [[nodiscard]] ui_color composite(ui_color top, ui_color bottom) noexcept;

    // 불투명한 두 색의 WCAG 대비다 (1~21).
    [[nodiscard]] float contrast_between(ui_color first, ui_color second) noexcept;

    // 글과 선이 서는 바탕 셋(창, 표면, 올라온 바탕)이다. 알파가 있는 바탕은 창 바탕에 얹는다.
    [[nodiscard]] std::array<ui_color, 3> text_backgrounds(ui_color window, ui_color surface, ui_color raised) noexcept;
}

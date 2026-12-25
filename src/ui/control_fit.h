#pragma once

#include "luil/ui/font_scale.h"

#include <algorithm>

namespace luil {
    // 컨트롤의 크기 `own`(스타일의 크기)을 받은 자리 `available`에 맞춘다. 세 값의 단위는 같다.
    //  - 자리가 모자라면 자리만큼 줄인다. 공개 상수로 자리를 잡은 앱의 화면에서 스타일이 키운 컨트롤이 이웃을 덮지 않는다.
    //  - 상수가 말하는 기본 크기 `base`보다 작게는 줄이지 않는다. 자리를 정하지 않은(0인) 조립에서도 컨트롤이 사라지지
    //    않고, 기본 스타일의 배치는 받은 자리와 무관하게 늘 같은 크기다.
    [[nodiscard]] constexpr float fitted_extent(const float own, const float base, const float available) noexcept
    {
        const float least { std::min(own, base) };
        return available > least ? std::min(own, available) : least;
    }

    // 글자 `font_size`(논리 픽셀)가 시스템 글자 크기로 커진 비율이다. 글자를 줄인 배율에서는 1이다.
    //  - 글자 크기 1배에서 정해 둔 폭과 높이를 글자와 함께 키우는 요소가 쓴다. 글이 작아져도 자리는 줄이지 않는다.
    [[nodiscard]] inline float text_growth(const float font_size) noexcept
    {
        return font_size > 0.0f ? std::max(1.0f, scaled_font_size(font_size) / font_size) : 1.0f;
    }
}

#pragma once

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
}

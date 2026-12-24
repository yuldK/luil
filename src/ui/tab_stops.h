#pragma once

#include "include/core/SkFont.h"
#include "include/core/SkFontTypes.h"

#include <cmath>

namespace luil {
    // 탭 멈춤의 규칙이다. 글 배치(`make_font_text_layout`)와 shape하지 않는 한 줄 그리기·재기가 같은 값을 써야
    // caret과 글자가 맞는다.
    //  - 탭을 글꼴의 glyph에 맡기지 않는다. 빈 상자나 0폭이 될 수 있고, 어느 글꼴도 열을 맞추지 않는다.

    // 멈춤 간격은 주 글꼴의 공백 네 칸이다. 공백 폭이 없는 글꼴은 글자 크기의 절반을 한 칸으로 본다.
    [[nodiscard]] inline float tab_stop_interval(const SkFont& font)
    {
        const float space { font.measureText(" ", 1u, SkTextEncoding::kUTF8) };
        return 4.0f * (space > 0.0f ? space : font.getSize() * 0.5f);
    }

    // `pen`(줄 처음에서 잰 폭) 다음의 탭 멈춤이다. 멈춤에 정확히 선 자리의 탭은 다음 멈춤까지 간다.
    //  - 조각 폭을 더하며 생긴 부동 소수점 오차로 멈춤 바로 앞에 선 자리도 같은 자리로 본다.
    [[nodiscard]] inline float next_tab_stop(const float pen, const float interval) noexcept
    {
        if (interval <= 0.0f)
            return pen;
        return (std::floor(pen / interval + 0.001f) + 1.0f) * interval;
    }
}

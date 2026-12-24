#pragma once

#include "luil/theme/ui_theme.h"

namespace luil {
    // 팔레트를 합성 없이 손으로 채우는 코드는 뒤에 더한 글자·선 역할을 비워 둘 수 있다. 0은 "채우지 않았다"이고, 그리는 색은
    // 그 역할이 생기기 전에 그 자리가 쓰던 색이다. 0을 그대로 그리면 투명이라 초점 테, 링크, 자리 표시 글, 성공 표시가
    // 화면에서 사라진다.
    //  - 테마 합성과 고대비 합성은 네 칸을 모두 채우므로 그 팔레트에서는 달라지는 것이 없다.
    //  - 그리는 자리는 네 칸을 직접 읽지 않고 여기를 지난다.
    [[nodiscard]] inline ui_color link_color_of(const ui_color_palette& palette) noexcept
    {
        return palette.link_foreground != 0 ? palette.link_foreground : palette.accent;
    }

    [[nodiscard]] inline ui_color focus_ring_color_of(const ui_color_palette& palette) noexcept
    {
        return palette.focus_ring != 0 ? palette.focus_ring : palette.accent;
    }

    [[nodiscard]] inline ui_color placeholder_color_of(const ui_color_palette& palette) noexcept
    {
        return palette.placeholder_foreground != 0 ? palette.placeholder_foreground : with_alpha(palette.primary_foreground, 0.5f);
    }

    [[nodiscard]] inline ui_color success_color_of(const ui_color_palette& palette) noexcept
    {
        return palette.success_accent != 0 ? palette.success_accent : palette.accent;
    }
}

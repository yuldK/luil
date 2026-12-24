#pragma once

#include "luil/theme/ui_theme.h"
#include "luil/ui/draw_primitives.h"

namespace luil::win32 {
    // OS의 글꼴 다듬기 설정이다.
    // ClearType이면 LCD 서브픽셀, 아니면(접근성으로 껐거나 표준 다듬기) 회색조다.
    [[nodiscard]] text_render_quality read_text_render_quality() noexcept;

    // OS가 지금 고른 외양이다 (앱 모드, 고대비와 그 색, 강조색, 움직임 줄이기, 투명 효과).
    // 레지스트리와 시스템 호출을 읽으므로 frame마다 부르지 않는다. 부른 쪽이 들고 있다가 OS가 바뀌었다고 알릴 때 다시 읽는다.
    [[nodiscard]] system_appearance read_system_appearance() noexcept;
}

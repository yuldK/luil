#pragma once

#include "luil/theme/ui_style.h"
#include "luil/ui/ui_element.h"

#include <memory>

namespace luil_test {
    [[nodiscard]] inline luil::ui_metrics with_desktop_controls(luil::ui_metrics metrics)
    {
        metrics.controls = luil::desktop_control_sizes();
        metrics.controls.min_hit_size = 0.0f;
        return metrics;
    }

    // 데스크톱 크기를 고정하고 누름 자리를 넓히지 않는 치수다. 내장 스타일의 크기는 빌드가 고른 파일(LUIL_STYLE)이, 최소
    // 누름 자리는 플랫폼이 정하므로, 공개 상수로 자리를 셈하는 시험은 이것을 넘겨 어느 빌드에서나 같은 자리를 본다.
    [[nodiscard]] inline const luil::ui_metrics& desktop_metrics()
    {
        static const luil::ui_metrics metrics { with_desktop_controls(luil::default_ui_style().metrics) };
        return metrics;
    }

    // popup처럼 스타일을 통째로 받는 자리의 것이다.
    [[nodiscard]] inline std::shared_ptr<const luil::ui_style> desktop_style()
    {
        auto style { std::make_shared<luil::ui_style>(luil::default_ui_style()) };
        style->metrics = desktop_metrics();
        return style;
    }

    [[nodiscard]] inline luil::arrange_context desktop_slot(const luil::rect_f& slot, const float scale = 1.0f)
    {
        return { .slot = slot, .scale = scale, .metrics = &desktop_metrics() };
    }
}

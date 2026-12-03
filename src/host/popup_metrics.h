#pragma once

#include "luil/app/app_host.h"

#include <functional>
#include <optional>

// popup의 실제 크기·배율 통지다 (`ui_popup::metrics`, popup-metrics-design.md). OS를 모른다.
//  - 크기는 각 host가 popup을 실제로 세운 물리 픽셀이고, 같은 값이면 다시 알리지 않는다.
namespace luil {
    // 논리 크기와 배율, 보이는 영역의 한계(물리 픽셀)로 popup의 metrics를 짓는다.
    //  - 내용은 논리 크기에 배율을 곱해 반올림한 값이고 1보다 작지 않다. 배율이 0 이하면 1로 본다.
    //  - 보이는 영역은 내용과 한계 중 작은 쪽이다. 한계가 0 이하면 한계가 없다.
    [[nodiscard]] popup_metrics measure_popup(float logical_width, float logical_height, float scale, int visible_width_limit, int visible_height_limit) noexcept;

    // popup 하나의 통지 상태다. 표면(판)이 살아 있는 동안 들고, 판을 다시 만들면 새로 시작한다.
    class popup_metrics_report
    {
    public:
        using factory = std::function<app_message(const popup_metrics&)>;

        // 새 frame이 실은 factory로 바꾼다. 비었으면 알린 기록도 잊는다 — 다시 채우면 다음 배치에서 처음처럼 알린다.
        void adopt(factory next);

        // 지금 값이 지난번 알린 값과 다르면 메시지를 짓고 그 값을 기록한다. 같거나 factory가 없으면 빈 메시지다.
        [[nodiscard]] app_message take(const popup_metrics& metrics);

        [[nodiscard]] const std::optional<popup_metrics>& reported() const noexcept
        {
            return reported_;
        }

    private:
        factory factory_ {};
        std::optional<popup_metrics> reported_ {};
    };
}

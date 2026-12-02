#pragma once

#include "host/popup_reconcile.h"
#include "luil/app/app_host.h"
#include "luil/ui/ui_platform.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <span>

// 시스템 항목(알림 영역 아이콘)에 붙는 popup의 값 규칙이다 (popup-system-anchor-design.md). OS를 모른다.
//  - 좌표는 그 플랫폼 host의 화면 픽셀이다. 앵커·작업 영역·결과가 같은 좌표계면 된다.
namespace luil {
    // 시스템 항목 popup 하나가 화면에 서는 자리다 (화면 픽셀).
    struct system_popup_frame
    {
        int x { 0 };
        int y { 0 };
        int width { 0 };
        // 보이는 높이다. 내용이 작업 영역보다 길면 작업 영역 높이로 줄고 popup이 흘려 보인다.
        int height { 0 };
        // 실제로 놓인 변이다. 자리가 모자라 뒤집었으면 요청의 반대 변이다.
        popup_edge edge { popup_edge::bottom };

        [[nodiscard]] bool operator==(const system_popup_frame&) const noexcept = default;
    };

    // 앵커 사각형이 가장 많이 걸친 화면이다. 어느 화면에도 걸치지 않으면 앵커 가운데에서 가장 가까운 화면이다.
    // 목록이 비면 없다.
    //  - 배율이 다른 화면이 섞이면 이것이 고른 화면의 작업 영역과 배율이 popup의 것이다 (`display_info::scale`).
    [[nodiscard]] std::optional<std::size_t> display_for_anchor(const screen_rect& anchor, std::span<const display_info> displays) noexcept;

    // popup을 앵커 사각형의 변 바깥에 놓는다.
    //  - `scale`은 논리 픽셀 하나가 화면 픽셀 몇 개인가다. `width`·`height`·`rule.gap`(논리 픽셀)에 곱한다.
    //  - 고른 변 쪽 자리(앵커 변에서 간격을 뺀 작업 영역까지)가 popup보다 좁고 반대 변 쪽이 더 넓으면, `rule.flip`일 때
    //    반대 변에 놓는다. 그 뒤 작업 영역 안으로 민다 (`clamp_popup_position`). 작업 영역보다 긴 popup은 그 높이로 준다.
    //  - 맞춤은 변을 따른 축이다. 밀기가 맞춤보다 앞선다 (화면 끝의 항목에 `start`로 맞춘 popup은 안쪽으로 밀린다).
    [[nodiscard]] system_popup_frame place_system_popup(
        const screen_rect& anchor, const screen_rect& work, float scale, float width, float height, const popup_system_anchor& rule) noexcept;

    // 이 플랫폼이 붙이지 못하는 시스템 항목 popup을 뺀 frame이다. 뺄 것이 없으면 받은 것을 그대로 돌려준다 (복사하지 않는다).
    //  - `capabilities.system_item_popups`가 거짓이면 `system_anchor`가 있는 popup을 뺀다. 그것에 붙은 하위 popup은 앵커가
    //    없어 어느 플랫폼에서도 서지 않는다 (popup 사슬 규칙).
    //  - 뺀 popup에는 아무 메시지도 내지 않는다. 앱은 능력으로 그 기능을 감춘다.
    [[nodiscard]] std::shared_ptr<const ui_frame> drop_unsupported_system_popups(std::shared_ptr<const ui_frame> frame, const ui_platform_capabilities& capabilities);
}

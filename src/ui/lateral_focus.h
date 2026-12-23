#pragma once

#include "luil/ui/ui_element.h"

#include <optional>

namespace luil {
    // 세로 초점 묶음의 항목이 ←·→로 초점을 옮길 자리를 정한다 (접는 목록의 부모·첫 자식).
    //
    // 묶음의 화살표와 `key_handler`는 앱 메시지만 낼 수 있고 초점을 옮기지 못한다. 그래서 초점 element에 묻고
    // 옮기는 일은 `interaction_controller`가 한다.
    class lateral_focus_source
    {
    public:
        // `forward`는 →다. 빈 값이면 그 화살표는 이쪽의 것이 아니라 그대로 흐른다.
        [[nodiscard]] virtual std::optional<ui_element_id> lateral_focus_target(bool forward) const = 0;

    protected:
        ~lateral_focus_source() = default;
    };
}

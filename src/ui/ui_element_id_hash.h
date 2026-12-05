#pragma once

#include "luil/ui/ui_element_id.h"

#include <cstddef>
#include <functional>
#include <string>

namespace luil {
    // `ui_element_id`를 열쇠로 쓰는 색인의 해시다. 접근성 발행본 대조, UIA runtime id, VoiceOver 대조가 함께 쓴다.
    //  - `ui_tree`의 색인과 같은 섞음이다 (FNV 소수로 kind를 섞는다). 공개 헤더의 그 사본은 따로 둔다.
    struct ui_element_id_hash
    {
        [[nodiscard]] std::size_t operator()(const ui_element_id& id) const noexcept
        {
            return std::hash<std::u8string> {}(id.owner) ^ (static_cast<std::size_t>(id.kind) * 1099511628211ull);
        }
    };
}

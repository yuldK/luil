#pragma once

#include "luil/text/text_change.h"

#include <algorithm>
#include <optional>

namespace luil::text {
    // 선택을 바꾸거나 caret에 글을 넣고 그 끝에 caret이 선 편집인가다. 두 글이 같으면 선택만 움직였을 수 있다.
    //  - 고른 글의 앞뒤와 같은 글자까지 새로 넣은 조각이므로, 공통 접두·접미를 먼저 빼면 그 조각이 짧아진다.
    [[nodiscard]] inline std::optional<text_change> selection_change(const std::u8string_view before, const std::size_t caret, const std::size_t anchor, const std::u8string_view after, const std::size_t next_caret) noexcept
    {
        const auto [begin, end] { std::minmax(caret, anchor) };
        if (end > before.size() || next_caret < begin || next_caret > after.size()
            || before.size() - end != after.size() - next_caret || before == after)
            return std::nullopt;
        if (before.substr(0, begin) != after.substr(0, begin) || before.substr(end) != after.substr(next_caret))
            return std::nullopt;
        return text_change { begin, end - begin, next_caret - begin };
    }
}

#pragma once

#include "luil/ui/ui_element.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <ranges>
#include <span>
#include <utility>

// 점이 든 글자를 글자의 사각형으로 찾는 규칙이다 (`UITextInput`의 `characterRangeAtPoint:`). UIKit을 몰라 core test로 돈다.
namespace luil::ios {
    // 점 (x, y)를 품는 글자의 구간 [begin, end)다. 어느 글자도 품지 않으면 nullopt다.
    //  - `boundaries`는 글의 처음과 끝을 든 글자 경계다. `rect_of(begin, end)`는 그 구간의 첫 줄 사각형을 답하고 모르면 nullopt다.
    //  - `nearest`는 점에 가장 가까운 caret 자리다. 한 방향 글이면 그 앞뒤 글자 가운데 하나가 점을 품는다.
    //  - 두 방향이 섞인 줄에서 방향이 바뀌는 자리는 화면의 두 곳에 있는데 caret 자리는 그 가운데 하나만 답한다. 그때는 점이 든 줄의
    //    글자를 모두 본다. 줄은 원문의 차례대로 아래로 내려간다.
    template<typename rect_function>
    [[nodiscard]] std::optional<std::pair<std::size_t, std::size_t>> character_at_point(const std::span<const std::size_t> boundaries, const std::size_t nearest
        , const float x, const float y, const rect_function& rect_of
    )
    {
        if (boundaries.size() < 2)
            return std::nullopt;
        const std::size_t count { boundaries.size() - 1 };
        const auto holds = [&](const std::size_t begin, const std::size_t end) {
            const std::optional<rect_f> area { rect_of(begin, end) };
            return area.has_value() && x >= area->x && x < area->x + area->width && y >= area->y && y < area->y + area->height;
        };
        const auto character = [&](const std::size_t index) { return std::pair { boundaries[index], boundaries[index + 1] }; };
        const auto holds_character = [&](const std::size_t index) { return holds(boundaries[index], boundaries[index + 1]); };

        // `nearest`에서 시작하는 글자다. 글의 끝이면 `count`다.
        const std::span<const std::size_t> starts { boundaries.first(count) };
        const std::size_t after { static_cast<std::size_t>(std::ranges::lower_bound(starts, nearest) - starts.begin()) };
        if (after > 0 && holds_character(after - 1))
            return character(after - 1);
        if (after < count && holds_character(after))
            return character(after);

        // 점이 든 줄의 첫 글자와 그다음 줄의 첫 글자다.
        const auto above = [&](const std::size_t index) {
            const std::optional<rect_f> area { rect_of(boundaries[index], boundaries[index + 1]) };
            return area.has_value() && area->y + area->height <= y;
        };
        const auto not_below = [&](const std::size_t index) {
            const std::optional<rect_f> area { rect_of(boundaries[index], boundaries[index + 1]) };
            return area.has_value() && area->y <= y;
        };
        const auto indices { std::views::iota(std::size_t { 0 }, count) };
        const std::size_t first { static_cast<std::size_t>(std::ranges::partition_point(indices, above) - indices.begin()) };
        const std::size_t last { static_cast<std::size_t>(std::ranges::partition_point(indices, not_below) - indices.begin()) };
        // 글 밖의 점이면 글자마다 재지 않는다.
        if (first >= last || holds(boundaries[first], boundaries[last]) == false)
            return std::nullopt;
        for (std::size_t index { first }; index < last; ++index)
            if (holds_character(index))
                return character(index);
        return std::nullopt;
    }
}

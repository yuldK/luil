#pragma once

#include "luil/text/text_change.h"

#include <algorithm>
#include <optional>

namespace luil::text {
    // 입력기가 알려 준 구간 밖이 그대로인지 확인한다. 구간 안에서 앞뒤가 같은 글자도 새로 쓴 글이다.
    [[nodiscard]] inline std::optional<text_change> replacement_at(const std::u8string_view before, const std::u8string_view after, const std::size_t begin, const std::size_t end) noexcept
    {
        if (begin > end || end > before.size() || begin > after.size() || before.size() - end > after.size() - begin)
            return std::nullopt;
        const std::size_t next { after.size() - (before.size() - end) };
        const auto boundary = [](const std::u8string_view text, const std::size_t at) {
            return at == text.size() || (static_cast<unsigned int>(text[at]) & 0xC0u) != 0x80u;
        };
        if (boundary(before, begin) == false || boundary(before, end) == false || boundary(after, begin) == false || boundary(after, next) == false
            || before.substr(0, begin) != after.substr(0, begin) || before.substr(end) != after.substr(next))
            return std::nullopt;
        return text_change { begin, end - begin, next - begin };
    }

    // 한 조합에서 잇달아 고친 구간을 첫 문서와 마지막 문서 사이의 한 구간으로 합친다.
    //  - 첫 편집의 새 구간과 다음 편집의 옛 구간은 같은 문서에 있다. 둘을 덮는 데 필요한 만큼 양쪽을 늘린다.
    inline void extend_replacement(std::optional<text_change>& current, const text_change next) noexcept
    {
        if (current.has_value() == false || current->empty())
            current = next;
        else if (next.empty() == false)
        {
            const std::size_t begin { std::min(current->offset, next.offset) };
            const std::size_t first { current->offset + current->inserted };
            const std::size_t second { next.offset + next.removed };
            const std::size_t end { std::max(first, second) };
            current = text_change { begin, current->offset - begin + current->removed + (end - first), next.offset - begin + next.inserted + (end - second) };
        }
    }

    // 선택을 바꾸거나 caret에 글을 넣고 그 끝에 caret이 선 편집인가다. 두 글이 같으면 선택만 움직였을 수 있다.
    //  - 고른 글의 앞뒤와 같은 글자까지 새로 넣은 조각이므로, 공통 접두·접미를 먼저 빼면 그 조각이 짧아진다.
    [[nodiscard]] inline std::optional<text_change> selection_change(const std::u8string_view before, const std::size_t caret, const std::size_t anchor, const std::u8string_view after, const std::size_t next_caret) noexcept
    {
        const auto [begin, end] { std::minmax(caret, anchor) };
        if (end > before.size() || next_caret < begin || next_caret > after.size()
            || before.size() - end != after.size() - next_caret || before == after)
            return std::nullopt;
        return replacement_at(before, after, begin, end);
    }
}

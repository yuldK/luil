#pragma once

#include "luil/ui/ui_events.h"

#include <algorithm>
#include <array>
#include <cstddef>

// macOS와 iOS의 붙여넣기가 함께 쓰는 길이 계산이다. Foundation을 모르게 둔다 — core test로 돌린다.
namespace luil::macos {
    // 한 줄 칸에 붙여 넣을 첫 줄의 길이다 (UTF-16 코드 단위, `single_line_paste_text`와 같은 규칙). 끊는 글자가 없으면 `total`이다.
    //  - `read(buffer, begin, count)`는 글의 `[begin, begin + count)`를 `buffer`에 옮긴다. `count`는 늘 0보다 크다.
    //  - 글을 UTF-8로 옮기기 전에 묻는다. 긴 글도 첫 줄까지만 나누어 읽으므로 상한을 넘는 글을 통째로 옮기지 않는다.
    template<typename code_unit, typename unit_reader>
    [[nodiscard]] std::size_t single_line_paste_units(const std::size_t total, unit_reader&& read)
    {
        std::array<code_unit, 4096> buffer {};
        for (std::size_t begin { 0 }; begin < total;)
        {
            const std::size_t count { std::min(buffer.size(), total - begin) };
            read(buffer.data(), begin, count);
            for (std::size_t index { 0 }; index < count; ++index)
                if (ends_single_line_paste(static_cast<char32_t>(buffer[index])))
                    return begin + index;
            begin += count;
        }
        return total;
    }
}

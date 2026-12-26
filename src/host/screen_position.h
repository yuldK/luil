#pragma once

#include <optional>
#include <string_view>
#include <utility>

namespace luil {
    struct window_placement;

    // 데스크톱 창 자리의 값 규칙이다. OS를 모르고 값만 보므로 Win32·macOS host와 core test가 같은 몸을 쓴다.
    //  - 공개 이름은 `parse_window_position`·`placement_in_screen_range`(luil/app/window_delegate.h)다. 그 둘의 몸은 플랫폼
    //    층에 있어 core가 부르면 링크되지 않는다. 그래서 식은 core의 이 이름에 두고 플랫폼이 넘긴다.

    // "x,y"를 화면 자리로 읽는다. 각 칸은 부호와 숫자만 받는 십진 정수이고 남는 글자가 있으면 실패다.
    //  - 화면 좌표라 절댓값이 백만을 넘는 값은 오타로 본다.
    [[nodiscard]] std::optional<std::pair<int, int>> parse_screen_position(std::u8string_view text) noexcept;

    // 배치의 오른쪽·아래 끝이 32-bit 화면 좌표 안에 드는가다. Win32 화면 좌표(LONG)와 macOS host의 자리가 같은 범위다.
    [[nodiscard]] bool placement_end_in_range(const window_placement& placement) noexcept;
}

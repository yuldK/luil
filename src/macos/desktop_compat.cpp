#include "luil/win32/win32_window.h"

#include "host/screen_position.h"

#include <optional>
#include <utility>

// 공개 헤더가 모든 플랫폼에 선언하는 데스크톱 도우미의 macOS 몸이다. Windows 앱 코드가 고치지 않고 링크되게 한다.
//  - 창 자리 읽기와 배치 범위 검사는 값만 다루는 함수라 Windows와 같은 몸(host/screen_position.h)에 넘긴다.
//  - OS 끌기의 원시 데이터를 읽는 도우미(drop_data.h)는 끌기의 붙여넣기 판을 읽는다 (macos/drop_data_macos.mm).
namespace luil::win32 {
    std::optional<luil::window_position> parse_window_position(const std::u8string_view text) noexcept
    {
        const std::optional<std::pair<int, int>> position { parse_screen_position(text) };
        if (position.has_value() == false)
            return std::nullopt;
        return luil::window_position { position->first, position->second };
    }

    bool placement_in_screen_range(const luil::window_placement& placement) noexcept
    {
        return placement_end_in_range(placement);
    }
}

#include "win32/initial_placement.h"

#include "host/scale_override.h"
#include "win32/window_mode.h"

#include <shellscalingapi.h>

#include <limits>

namespace luil::win32 {
    std::optional<initial_window_placement> resolve_initial_placement(const window_placement& placement, const int minimum_width, const int minimum_height, const float scale_override) noexcept
    {
        if (placement.valid() == false || placement_in_screen_range(placement) == false)
            return std::nullopt;
        RECT bounds { placement.x, placement.y, placement.x + placement.width, placement.y + placement.height };
        const HMONITOR monitor { MonitorFromRect(&bounds, MONITOR_DEFAULTTONULL) };
        MONITORINFO information {};
        information.cbSize = sizeof(information);
        UINT dpi_x { 96 };
        UINT dpi_y { 96 };
        if (monitor == nullptr || GetMonitorInfoW(monitor, &information) == FALSE || FAILED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpi_x, &dpi_y)))
            return std::nullopt;
        dpi_x = dpi_with_override(dpi_x, scale_override);
        if (placement.width < MulDiv(minimum_width, static_cast<int>(dpi_x), 96) || placement.height < MulDiv(minimum_height, static_cast<int>(dpi_x), 96))
            return std::nullopt;

        // WINDOWPLACEMENT는 작업 영역 좌표지만 CreateWindowEx는 화면 좌표다.
        // 작업 표시줄이 왼쪽·위에 있어도 저장한 자리로 돌아가도록 한 번만 옮긴다.
        const workspace_offset offset {
            workspace_offset_for({ information.rcMonitor.left, information.rcMonitor.top, information.rcMonitor.right, information.rcMonitor.bottom }
                , { information.rcWork.left, information.rcWork.top, information.rcWork.right, information.rcWork.bottom }),
        };
        const long long screen_x { static_cast<long long>(placement.x) + offset.x };
        const long long screen_y { static_cast<long long>(placement.y) + offset.y };
        constexpr long long minimum { std::numeric_limits<int>::min() };
        constexpr long long maximum { std::numeric_limits<int>::max() };
        if (screen_x < minimum || screen_y < minimum || screen_x + placement.width > maximum || screen_y + placement.height > maximum)
            return std::nullopt;
        bounds = { static_cast<LONG>(screen_x), static_cast<LONG>(screen_y), static_cast<LONG>(screen_x + placement.width), static_cast<LONG>(screen_y + placement.height) };
        if (MonitorFromRect(&bounds, MONITOR_DEFAULTTONULL) != monitor)
            return std::nullopt;
        return initial_window_placement { placement, bounds, dpi_x };
    }

    std::optional<initial_window_placement> resolve_initial_placement(const window_config& config) noexcept
    {
        if (config.initial_placement.has_value() == false)
            return std::nullopt;
        return resolve_initial_placement(*config.initial_placement, config.minimum_client_width, config.minimum_client_height, config.scale_override);
    }
}

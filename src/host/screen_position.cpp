#include "host/screen_position.h"

#include "luil/app/app_host.h"

#include <cstddef>
#include <cstdint>
#include <limits>

namespace luil {
    namespace {
        // 십진 정수 하나다. 부호와 숫자만 받고 남는 글자가 있으면 실패다. 백만을 넘는 값은 오타로 본다.
        [[nodiscard]] std::optional<int> parse_screen_coordinate(const std::u8string_view text) noexcept
        {
            if (text.empty())
                return std::nullopt;
            const bool negative { text.front() == u8'-' };
            const std::u8string_view digits { negative || text.front() == u8'+' ? text.substr(1) : text };
            if (digits.empty())
                return std::nullopt;
            long long value { 0 };
            for (const char8_t character : digits)
            {
                if (character < u8'0' || character > u8'9')
                    return std::nullopt;
                value = value * 10 + (character - u8'0');
                if (value > 1'000'000)
                    return std::nullopt;
            }
            return static_cast<int>(negative ? -value : value);
        }
    }

    std::optional<std::pair<int, int>> parse_screen_position(const std::u8string_view text) noexcept
    {
        const std::size_t comma { text.find(u8',') };
        if (comma == std::u8string_view::npos)
            return std::nullopt;
        const std::optional<int> x { parse_screen_coordinate(text.substr(0, comma)) };
        const std::optional<int> y { parse_screen_coordinate(text.substr(comma + 1)) };
        if (x.has_value() == false || y.has_value() == false)
            return std::nullopt;
        return std::pair { *x, *y };
    }

    bool placement_end_in_range(const window_placement& placement) noexcept
    {
        constexpr long long lowest { std::numeric_limits<std::int32_t>::min() };
        constexpr long long highest { std::numeric_limits<std::int32_t>::max() };
        const long long right { static_cast<long long>(placement.x) + placement.width };
        const long long bottom { static_cast<long long>(placement.y) + placement.height };
        return right >= lowest && right <= highest && bottom >= lowest && bottom <= highest;
    }
}

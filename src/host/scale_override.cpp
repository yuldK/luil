#include "host/scale_override.h"

#include <cmath>

namespace luil {
    float valid_scale_override(const float scale) noexcept
    {
        if (std::isfinite(scale) == false || scale < minimum_scale_override || scale > maximum_scale_override)
            return 0.0f;
        return scale;
    }

    float scale_override_from_text(std::string_view text) noexcept
    {
        const auto blank = [](const char character) { return character == ' ' || character == '\t' || character == '\r' || character == '\n'; };
        while (text.empty() == false && blank(text.front()))
            text.remove_prefix(1);
        while (text.empty() == false && blank(text.back()))
            text.remove_suffix(1);
        bool percent { false };
        if (text.empty() == false && text.back() == '%')
        {
            percent = true;
            text.remove_suffix(1);
        }
        if (text.empty())
            return 0.0f;
        // 소수 `from_chars`는 모든 표준 라이브러리(Apple의 libc++)에 있지 않아 숫자와 소수점 하나만 손으로 읽는다.
        double value { 0.0 };
        double fraction { 0.0 };
        bool digits { false };
        bool point { false };
        for (const char character : text)
        {
            if (character == '.' && point == false)
            {
                point = true;
                fraction = 1.0;
                continue;
            }
            if (character < '0' || character > '9')
                return 0.0f;
            digits = true;
            const double digit { static_cast<double>(character - '0') };
            if (point)
            {
                fraction /= 10.0;
                value += digit * fraction;
            }
            else
                value = value * 10.0 + digit;
            // 이만큼 큰 값은 어차피 범위 밖이다. 더 읽어 넘치지 않게 멈춘다.
            if (value > 100000.0)
                return 0.0f;
        }
        if (digits == false)
            return 0.0f;
        return valid_scale_override(static_cast<float>(percent ? value / 100.0 : value));
    }

    float effective_scale_override(const float configured, const std::string_view environment) noexcept
    {
        if (const float scale { valid_scale_override(configured) }; scale > 0.0f)
            return scale;
        return scale_override_from_text(environment);
    }

    std::uint32_t dpi_with_override(const std::uint32_t system_dpi, const float scale_override) noexcept
    {
        const float scale { valid_scale_override(scale_override) };
        if (scale <= 0.0f)
            return system_dpi;
        return static_cast<std::uint32_t>(std::lround(96.0f * scale));
    }
}

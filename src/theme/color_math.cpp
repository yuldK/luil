#include "theme/color_math.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace luil::color_math {
    namespace {
        struct oklab_color
        {
            double lightness { 0.0 };
            double a { 0.0 };
            double b { 0.0 };
        };

        struct linear_rgb
        {
            double red { 0.0 };
            double green { 0.0 };
            double blue { 0.0 };
        };

        [[nodiscard]] double encoded_channel(const double value) noexcept
        {
            return value <= 0.0031308 ? value * 12.92 : 1.055 * std::pow(value, 1.0 / 2.4) - 0.055;
        }

        [[nodiscard]] oklab_color oklab_from(const ui_color color) noexcept
        {
            const double red { linear_channel(static_cast<double>((color >> 16U) & 0xFFU) / 255.0) };
            const double green { linear_channel(static_cast<double>((color >> 8U) & 0xFFU) / 255.0) };
            const double blue { linear_channel(static_cast<double>(color & 0xFFU) / 255.0) };
            const double l { std::cbrt(0.4122214708 * red + 0.5363325363 * green + 0.0514459929 * blue) };
            const double m { std::cbrt(0.2119034982 * red + 0.6806995451 * green + 0.1073969566 * blue) };
            const double s { std::cbrt(0.0883024619 * red + 0.2817188376 * green + 0.6299787005 * blue) };
            return oklab_color {
                .lightness = 0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s,
                .a = 1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s,
                .b = 0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s,
            };
        }

        // 감마트 판정에 쓰도록 인코딩 전의 선형 값을 그대로 돌려준다.
        [[nodiscard]] linear_rgb linear_rgb_from(const oklab_color lab) noexcept
        {
            const double l_root { lab.lightness + 0.3963377774 * lab.a + 0.2158037573 * lab.b };
            const double m_root { lab.lightness - 0.1055613458 * lab.a - 0.0638541728 * lab.b };
            const double s_root { lab.lightness - 0.0894841775 * lab.a - 1.2914855480 * lab.b };
            const double l { l_root * l_root * l_root };
            const double m { m_root * m_root * m_root };
            const double s { s_root * s_root * s_root };
            return linear_rgb {
                .red = 4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s,
                .green = -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s,
                .blue = -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s,
            };
        }

        [[nodiscard]] bool inside_srgb(const linear_rgb value) noexcept
        {
            constexpr double slack { 0.0005 };
            return value.red >= -slack && value.red <= 1.0 + slack && value.green >= -slack && value.green <= 1.0 + slack && value.blue >= -slack && value.blue <= 1.0 + slack;
        }

        [[nodiscard]] std::uint8_t encoded_byte(const double value) noexcept
        {
            return static_cast<std::uint8_t>(encoded_channel(std::clamp(value, 0.0, 1.0)) * 255.0 + 0.5);
        }
    }

    double linear_channel(const double value) noexcept
    {
        return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
    }

    color_key key_of(const ui_color color) noexcept
    {
        const oklab_color lab { oklab_from(color) };
        const double chroma { std::sqrt(lab.a * lab.a + lab.b * lab.b) };
        if (chroma < 1e-6)
            return { .lightness = lab.lightness };
        return { .lightness = lab.lightness, .chroma = chroma, .hue_a = lab.a / chroma, .hue_b = lab.b / chroma };
    }

    ui_color tone_color(const color_key& key, const double chroma, const double lightness) noexcept
    {
        double low { 0.0 };
        double high { chroma };
        linear_rgb best { linear_rgb_from(oklab_color { lightness, 0.0, 0.0 }) };
        for (int step = 0; step < 24; ++step)
        {
            const double middle { (low + high) * 0.5 };
            const linear_rgb candidate { linear_rgb_from(oklab_color { lightness, middle * key.hue_a, middle * key.hue_b }) };
            if (inside_srgb(candidate))
            {
                low = middle;
                best = candidate;
            }
            else
                high = middle;
        }
        return make_ui_color(encoded_byte(best.red), encoded_byte(best.green), encoded_byte(best.blue));
    }

    accent_color_set ramp_colors(const ui_color key, const accent_ramp_tones& ramp) noexcept
    {
        const color_key parts { key_of(key) };
        const auto role = [&parts](const accent_ramp_step& step) {
            return tone_color(parts, std::min(parts.chroma, std::max(0.0, step.max_chroma)), std::clamp(step.lightness, 0.0, 1.0));
        };
        return {
            .accent = role(ramp.accent),
            .hover = role(ramp.hover),
            .soft = role(ramp.soft),
            .emphasis_foreground = role(ramp.emphasis_foreground),
        };
    }

    ui_color composite(const ui_color top, const ui_color bottom) noexcept
    {
        const std::uint32_t alpha { top >> 24U };
        const auto mix = [top, bottom, alpha](const std::uint32_t shift) {
            return static_cast<std::uint8_t>((((top >> shift) & 0xFFU) * alpha + ((bottom >> shift) & 0xFFU) * (255U - alpha) + 127U) / 255U);
        };
        return make_ui_color(mix(16U), mix(8U), mix(0U));
    }

    float contrast_between(const ui_color first, const ui_color second) noexcept
    {
        const float a { relative_luminance(first) };
        const float b { relative_luminance(second) };
        return (std::max(a, b) + 0.05f) / (std::min(a, b) + 0.05f);
    }

    std::array<ui_color, 3> text_backgrounds(const ui_color window, const ui_color surface, const ui_color raised) noexcept
    {
        return { window, composite(surface, window), composite(raised, window) };
    }
}

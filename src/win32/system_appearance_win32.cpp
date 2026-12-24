#include "win32/system_appearance_win32.h"

#include <windows.h>

#include <dwmapi.h>

#include <optional>

namespace luil::win32 {
    namespace {
        // OS의 앱 모드가 밝은지다.
        // 값을 읽지 못하면 어두운 쪽으로 본다.
        [[nodiscard]] bool read_system_prefers_light_theme() noexcept
        {
            DWORD value { 0 };
            DWORD size { sizeof(value) };
            const LSTATUS status {
                RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size),
            };
            return status == ERROR_SUCCESS && value != 0;
        }

        // 설정 앱의 "투명 효과"다. 끄면 DWM이 배경 효과를 단색으로 그리므로 우리도 바탕을 불투명하게 칠한다.
        //  - 값이 없으면 켜져 있는 것이다 (설정을 한 번도 바꾸지 않은 계정).
        [[nodiscard]] bool read_transparency_enabled() noexcept
        {
            DWORD value { 1 };
            DWORD size { sizeof(value) };
            const LSTATUS status {
                RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"EnableTransparency", RRF_RT_REG_DWORD, nullptr, &value, &size),
            };
            return status != ERROR_SUCCESS || value != 0;
        }

        [[nodiscard]] bool read_high_contrast_enabled() noexcept
        {
            HIGHCONTRASTW high_contrast {};
            high_contrast.cbSize = sizeof(high_contrast);
            return FALSE != SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(high_contrast), &high_contrast, 0) && (high_contrast.dwFlags & HCF_HIGHCONTRASTON) != 0;
        }

        // 움직임 줄이기다. 설정 앱의 "애니메이션 효과"를 끄면 클라이언트 영역 애니메이션이 꺼진다.
        //  - 읽지 못하면 움직임을 둔다 (지금까지의 그림).
        [[nodiscard]] bool read_reduce_motion() noexcept
        {
            BOOL animation { TRUE };
            return SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animation, 0) != FALSE && animation == FALSE;
        }

        [[nodiscard]] ui_color read_system_color(const int index) noexcept
        {
            const DWORD value { GetSysColor(index) };
            return make_ui_color(GetRValue(value), GetGValue(value), GetBValue(value));
        }

        // OS가 지금 쓰는 accent다 (DWM 창 색소, 0xAARRGGBB).
        // 읽지 못하면 빈 값이고 시스템 accent 항목이 서지 않는다 —
        // `u8"system"`을 고른 앱은 기본색으로 물러선다.
        [[nodiscard]] std::optional<ui_color> read_system_accent_color() noexcept
        {
            DWORD color { 0 };
            BOOL opaque_blend { FALSE };
            if (FAILED(DwmGetColorizationColor(&color, &opaque_blend)))
                return std::nullopt;
            // 알파는 합성이 무시하므로 그대로 넘긴다.
            return static_cast<ui_color>(color);
        }

        // 고대비 테마가 실제로 고른 색이다.
        // 고대비는 검정 바탕만이 아니라 흰 바탕·사용자 지정 색이 있어
        // 하드코딩하면 "고대비 흰색" 사용자에게 정반대 화면이 나온다.
        [[nodiscard]] high_contrast_colors read_high_contrast_colors() noexcept
        {
            return high_contrast_colors {
                .window_background = read_system_color(COLOR_WINDOW),
                .window_foreground = read_system_color(COLOR_WINDOWTEXT),
                .highlight_background = read_system_color(COLOR_HIGHLIGHT),
                .highlight_foreground = read_system_color(COLOR_HIGHLIGHTTEXT),
                .emphasis = read_system_color(COLOR_HOTLIGHT),
                .button_background = read_system_color(COLOR_BTNFACE),
                .button_foreground = read_system_color(COLOR_BTNTEXT),
                .disabled_foreground = read_system_color(COLOR_GRAYTEXT),
            };
        }
    }

    text_render_quality read_text_render_quality() noexcept
    {
        BOOL smoothing { FALSE };
        if (SystemParametersInfoW(SPI_GETFONTSMOOTHING, 0, &smoothing, 0) == FALSE || smoothing == FALSE)
            return text_render_quality::grayscale;
        UINT type { FE_FONTSMOOTHINGSTANDARD };
        if (SystemParametersInfoW(SPI_GETFONTSMOOTHINGTYPE, 0, &type, 0) == FALSE)
            return text_render_quality::grayscale;
        return type == FE_FONTSMOOTHINGCLEARTYPE ? text_render_quality::subpixel_lcd : text_render_quality::grayscale;
    }

    system_appearance read_system_appearance() noexcept
    {
        const bool contrast { read_high_contrast_enabled() };
        return {
            .prefers_light = read_system_prefers_light_theme(),
            .high_contrast = contrast,
            .contrast_colors = contrast ? read_high_contrast_colors() : high_contrast_colors {},
            .accent = read_system_accent_color(),
            .reduce_motion = read_reduce_motion(),
            .transparency = read_transparency_enabled(),
        };
    }
}

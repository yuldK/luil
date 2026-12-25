#pragma once

#include "host/caption_layout.h"
#include "host/popup_reconcile.h"
#include "host/window_display_mode.h"
#include "luil/app/app_host.h"
#include "luil/ui/caption_metrics.h"

#include <algorithm>
#include <cstdint>

// 창의 모습(`window_display_mode`)으로 Win32가 정하는 것들이다.
// 모드 자신과 전체 화면의 자리·알릴 배치는 플랫폼을 모르는 host/window_display_mode.h에 있다.
//  - 창 스타일·비클라이언트 판정·최대화 크기 한계·DWM 프레임이 **모두 그 한 값을 본다.**
//    `caption_surface::set_caption`도 버튼 집합이 바뀌면 같은 모드 계산을 쓴다.
//    기존 창에 적용할 때는 프레임 비트만 바꾸어 표시·최소화 상태를 보존한다.
namespace luil::win32 {
    // Win32 창 스타일 비트다.
    // `DWORD`와 같은 타입이고 값도 `WS_*`와 같다 — 그 둘이 실제로 같다는 것은
    // windows.h를 든 자리(caption_surface.h)의 `static_assert`가 잇는다.
    //  - 여기서 windows.h를 들이지 않는 것이 **창 없이 test가 서는 조건**이다
    //    (surface_invalidate.h가 `USER_TIMER_MAXIMUM` 값을 직접 적은 것과 같은
    //    규칙이다). 스타일 계산은 이 모듈이 답해야 하는 결정 중 가장 자주 틀리는
    //    것이라, 창을 띄우지 않고 못 박을 수 있어야 한다.
    using window_style_bits = unsigned long;

    inline constexpr window_style_bits style_caption { 0x00C00000UL };
    inline constexpr window_style_bits style_system_menu { 0x00080000UL };
    inline constexpr window_style_bits style_thick_frame { 0x00040000UL };
    inline constexpr window_style_bits style_minimize_box { 0x00020000UL };
    inline constexpr window_style_bits style_maximize_box { 0x00010000UL };
    // 창이 **지금** 최대화되어 있다는 표식이다 (`WS_MAXIMIZE`).
    // 스타일 계산에는 들지 않는다 — 최대화는 우리가 세우는 모습이 아니라
    // `showCmd`가 정하는 상태이고, `IsZoomed`가 읽는 것이 이 비트다. 그런데도
    // 이름을 두는 이유는 계산이 이 비트를 **반드시 빼고 나온다는 것**이 전체
    // 화면에서 나올 때의 자리를 정하기 때문이다 (caption_surface.cpp의
    // `set_fullscreen` — 아래 `static_assert`가 그 성질을 못 박는다).
    inline constexpr window_style_bits style_maximize { 0x01000000UL };
    // `WS_OVERLAPPED`는 0이라 더할 것이 없다.
    inline constexpr window_style_bits style_overlapped_window { style_caption | style_system_menu | style_thick_frame | style_minimize_box | style_maximize_box };
    // 확장 스타일 중 전체 화면이 손대는 유일한 비트다 (`WS_EX_WINDOWEDGE`).
    inline constexpr window_style_bits extended_style_window_edge { 0x00000100UL };

    // 전체 화면이 아닐 때 버튼 집합과 무관하게 남는 스타일이다.
    // 캡션을 직접 그리더라도 크기 조절과 시스템 메뉴는 OS의 것이어야 한다.
    inline constexpr window_style_bits retained_window_styles { style_thick_frame | style_system_menu };

    // 이 버튼 집합과 이 모드로 세울 창 스타일이다 (시스템 캡션 포함).
    // 버튼을 빼면 그 **시스템 기능도 함께** 뺀다 — 캡션 더블클릭·Win+↑·시스템
    // 메뉴까지 한 뜻이 된다 (caption-button-design.md).
    //
    // 전체 화면은 여기에 둘을 더 뺀다.
    //  - `WS_THICKFRAME`: 크기 조절이 **어느 길로도** 닿지 않아야 한다. 비클라이언트
    //    판정은 우리가 client로 답해 막지만, Alt+Space의 시스템 메뉴에 있는 "크기
    //    조정"은 그 판정을 지나지 않는다.
    //  - `WS_MAXIMIZEBOX`: Win+↑ 한 번에 최대화가 끼어들면 창은 작업 영역으로
    //    줄고 우리가 든 전체 화면 상태만 참으로 남는다 — 화면과 상태가 갈라진다.
    // 최소화(`WS_MINIMIZEBOX`)와 시스템 메뉴(`WS_SYSMENU`)는 남긴다. Alt+Tab으로
    // 빠져나가고 Alt+F4로 닫는 길까지 막을 이유가 없다.
    //
    // **전체 화면에 들어갈 때와 나올 때가 이 계산 하나다.** 나올 때만 갈무리해 둔
    // 비트를 되돌리면 전체 화면인 동안 앱이 뺀 버튼이 그 순간 되살아난다 — 캡션은
    // 최대화 버튼을 그리지 않는데 Win+↑·캡션 더블클릭·시스템 메뉴의 최대화는 도로
    // 사는, 이 함수가 막으려던 바로 그 어긋남이다.
    [[nodiscard]] constexpr window_style_bits window_style_for(const caption_buttons& buttons, const window_display_mode mode) noexcept
    {
        window_style_bits style { style_overlapped_window };
        if (buttons.minimize == false)
            style &= ~style_minimize_box;
        if (buttons.maximize == false)
            style &= ~style_maximize_box;
        if (mode == window_display_mode::fullscreen)
            style &= ~(style_thick_frame | style_maximize_box);
        return style;
    }

    // 시스템 캡션을 뗀 뒤의 스타일이다.
    // 만들 때 쓴 `window_style_for`에서 캡션 비트만 뺀 값이라 `remove_system_caption`이 남기는 것과 같다.
    [[nodiscard]] constexpr window_style_bits custom_window_style_for(const caption_buttons& buttons, const window_display_mode mode) noexcept
    {
        return window_style_for(buttons, mode) & ~style_caption;
    }

    // 이미 존재하는 창은 표시·비활성·최소화 등 나머지 상태를 보존한다.
    // 최대화 표식은 모드에 맞춘다. 전체 화면 해제 시 normal을 넘겨 표식을
    // 지운 뒤 SetWindowPlacement가 저장된 최대화 배치를 다시 적용하게 한다.
    [[nodiscard]] constexpr window_style_bits updated_custom_window_style(
        const window_style_bits current, const caption_buttons& buttons, const window_display_mode mode) noexcept
    {
        const window_style_bits retained { current & ~(style_overlapped_window | style_maximize) };
        return retained | custom_window_style_for(buttons, mode) | (mode == window_display_mode::maximized ? style_maximize : 0UL);
    }

    // 이 모드에서 창이 가질 확장 스타일이다.
    // 지금 값에서 시작하는 이유는 확장 스타일의 나머지 비트가 **우리 것이 아니기**
    // 때문이다 — `WS_EX_APPWINDOW`는 앱이 주고 `WS_EX_WINDOWEDGE`는 OS가 스타일을
    // 보고 얹는다. 전체 화면에서는 그 테두리 비트만 뗀다.
    [[nodiscard]] constexpr window_style_bits extended_window_style_for(const window_style_bits current, const window_display_mode mode) noexcept
    {
        if (mode == window_display_mode::fullscreen)
            return current & ~extended_style_window_edge;
        return current;
    }

    static_assert((custom_window_style_for({}, window_display_mode::normal) & style_caption) == 0);
    static_assert((custom_window_style_for({}, window_display_mode::normal) & retained_window_styles) == retained_window_styles);
    static_assert((window_style_for({}, window_display_mode::normal) & (style_minimize_box | style_maximize_box)) == (style_minimize_box | style_maximize_box));
    static_assert((window_style_for({ .minimize = false, .maximize = false, .close = true }, window_display_mode::normal) & (style_minimize_box | style_maximize_box)) == 0);
    static_assert((window_style_for({ .minimize = false, .maximize = false, .close = true }, window_display_mode::normal) & retained_window_styles) == retained_window_styles);
    static_assert((window_style_for({}, window_display_mode::fullscreen) & (style_thick_frame | style_maximize_box)) == 0);
    static_assert((window_style_for({}, window_display_mode::fullscreen) & (style_minimize_box | style_system_menu)) == (style_minimize_box | style_system_menu));
    // 이 계산은 **최대화 표식을 만들지 않는다.**
    // 전체 화면에서 나올 때 그 비트가 남아 있으면 `SetWindowPlacement`가 이미
    // 최대화된 창을 다시 최대화하지 못해 창이 화면을 덮은 크기 그대로 앉는다.
    static_assert((window_style_for({}, window_display_mode::normal) & style_maximize) == 0);
    static_assert((window_style_for({}, window_display_mode::fullscreen) & style_maximize) == 0);

    // 캡션 자리에 남길 DWM 프레임의 위쪽 두께다 (`MARGINS::cyTopHeight`).
    // 통상 1px은 창 위 테두리와 그림자를 살리지만, 모니터를 덮는 창에서는 그 한 줄이
    // 화면 맨 위의 **이음매**로 보인다. 전체 화면에서만 0으로 두고 나올 때 되돌린다.
    [[nodiscard]] constexpr int dwm_frame_top_margin_for(const window_display_mode mode) noexcept
    {
        return mode == window_display_mode::fullscreen ? 0 : 1;
    }

    // 이 모드가 OS에 맡기는 최대화 크기가 작업 영역(rcWork)인가다.
    // 전체 화면만 거짓이다 — 그때의 목표는 rcMonitor라, 작업 표시줄 두께만큼
    // 잘리면 덮으라고 준 자리를 스스로 비운다.
    [[nodiscard]] constexpr bool maximum_size_follows_work_area(const window_display_mode mode) noexcept
    {
        return mode != window_display_mode::fullscreen;
    }

    // 이 모드에서 앱의 최소 창 크기(`ptMinTrackSize`)를 거는가다.
    // 전체 화면만 거짓이다 — 모니터 크기로 세우는 창에 최소 크기가 걸리면, 최소 크기보다 작은 모니터에서
    // 창이 모니터 밖으로 삐져나오고 전체 화면 전환의 자리 계산이 어긋난다. 끌어서 줄이는 테두리도 없다.
    [[nodiscard]] constexpr bool minimum_size_applies(const window_display_mode mode) noexcept
    {
        return mode != window_display_mode::fullscreen;
    }

    // 비클라이언트 판정의 답이다.
    // Win32 `HT*` 값으로 옮기는 것은 창을 든 자리(caption_surface.cpp)가 한다 —
    // 이 열거가 windows.h를 모르는 것이 판정을 창 없이 재는 조건이다.
    enum class window_hit
    {
        client,
        caption_drag,
        system_menu,
        minimize_button,
        maximize_button,
        close_button,
        resize_left,
        resize_right,
        resize_top,
        resize_bottom,
        resize_top_left,
        resize_top_right,
        resize_bottom_left,
        resize_bottom_right,
    };

    // 판정이 보는 창의 치수다 (논리 픽셀).
    // 캡션 쪽은 그 표면이 그리는 값 그대로이고(`caption_config`), 테두리 두께는
    // 앱 설정(`window_config`)의 값이다.
    struct window_frame_metrics
    {
        caption_ui_metrics caption { default_caption_ui_metrics };
        caption_buttons buttons { default_caption_buttons };
        // 창 가장자리에서 크기 조절로 잡히는 두께다.
        // 모서리는 가장자리보다 넓어야 잡기 쉽다.
        int resize_border_thickness { 4 };
        int resize_corner_thickness { 10 };
    };

    // custom caption 창의 비클라이언트 판정이다 (좌표는 창 왼쪽 위 기준 물리 픽셀).
    // 크기 조절 테두리·모서리 → 시스템 메뉴 → 캡션 버튼 → 끌기 → client 순이고,
    // 캡션 쪽 자리는 `make_caption_layout`이 정한 것을 그대로 쓴다 — 그리기와 판정이
    // 같은 계산을 보는 것이 caption 계약의 핵심이라 여기서 다시 재지 않는다.
    //
    // 모드가 답을 두 번 자른다.
    //  - **전체 화면은 어디를 눌러도 client다.** 화면을 덮은 창에 크기 조절
    //    가장자리가 남아 있으면 사용자는 화면 끝을 노려 무언가를 누르다가 창 크기를
    //    바꾼다. 캡션 끌기 띠도 마찬가지다 — 끌면 전체 화면이 통째로 딸려 나간다.
    //    HTSYSMENU도 같은 이유로 없다.
    //  - 최대화 창은 가장자리만 없다. 이미 작업 영역에 맞물려 있어 조절할 것이 없고,
    //    캡션은 그대로 살아 있어야 끌어 내려 복원할 수 있다.
    //
    // 캡션 쪽 판정(시스템 메뉴·버튼·끌기)은 `band` 안에서만 일어난다 (`caption_band_in`).
    // 캡션을 창 아래에 두면 아래 가장자리의 크기 조절이 그 띠보다 먼저다 — 위에 둘 때와 같은 규칙이다.
    [[nodiscard]] window_hit hit_test_window(
        const window_frame_metrics& metrics, window_display_mode mode, int width, int height, std::uint32_t dpi, int x, int y, const caption_band& band) noexcept;
    // 캡션이 client 맨 위를 가로지르는 창이다 (`default_caption_band`).
    [[nodiscard]] window_hit hit_test_window(const window_frame_metrics& metrics, window_display_mode mode, int width, int height, std::uint32_t dpi, int x, int y) noexcept;

    // 작업 영역 좌표(`WINDOWPLACEMENT`)의 원점이 화면 좌표에서 떨어진 거리다.
    // 화면 좌표 = 작업 영역 좌표 + 이 값이다. 작업 표시줄이 위나 왼쪽에 있는 모니터에서만 0이 아니다.
    //  - 저장 배치를 화면 사각형으로 옮기는 자리와 보이는 사각형을 복원 배치로 옮기는 자리가 같은 식을 본다.
    struct workspace_offset
    {
        int x { 0 };
        int y { 0 };
    };

    [[nodiscard]] constexpr workspace_offset workspace_offset_for(const screen_area& monitor, const screen_area& work) noexcept
    {
        return workspace_offset { work.left - monitor.left, work.top - monitor.top };
    }

    // 전체 화면에서 나올 때 돌아갈 사각형이다 (작업 영역 좌표).
    //  - `normal`은 OS가 기억한 복원 사각형(작업 영역 좌표), `visible`은 지금 보이는 창의 사각형(화면 좌표)이다.
    //  - 맞춰 붙인 창은 `normal`이 붙이기 전 자리라, 보이는 사각형을 작업 영역 좌표로 옮겨 쓴다.
    //  - 최대화된 창의 보이는 크기는 복원 크기로 쓸 수 없어 `normal`을 그대로 둔다.
    [[nodiscard]] screen_area fullscreen_restore_area(
        const screen_area& normal, const screen_area& visible, const screen_area& monitor, const screen_area& work, bool maximized) noexcept;

    // 자동 숨김 appbar(작업 표시줄)가 있는 가장자리에서 최대화한 창이 비우는 두께다 (물리 픽셀).
    //  - 자동 숨김 appbar는 작업 영역을 줄이지 않아, 작업 영역대로 최대화한 창은 모니터를 빈틈없이 덮는다. 셸은 모니터를
    //    덮은 창을 전체 화면으로 보고 appbar를 그 아래에 두므로, 화면 끝에 포인터를 대도 올라오지 않는다.
    inline constexpr int autohide_reveal_pixels { 2 };

    // 모니터의 가장자리마다 자동 숨김 appbar가 있는가다.
    struct autohide_edges
    {
        bool left { false };
        bool top { false };
        bool right { false };
        bool bottom { false };
    };

    // 최대화한 창이 설 사각형이다 (화면 좌표). 작업 영역이되, 자동 숨김 appbar가 있는 가장자리는 모니터 끝에서
    // `autohide_reveal_pixels`만큼은 비운다.
    //  - 그 가장자리를 다른 appbar가 이미 그보다 넓게 비웠으면 더 줄이지 않는다.
    [[nodiscard]] constexpr screen_area maximized_area_for(const screen_area& monitor, const screen_area& work, const autohide_edges& edges) noexcept
    {
        screen_area area { work };
        if (edges.left)
            area.left = std::max(area.left, monitor.left + autohide_reveal_pixels);
        if (edges.top)
            area.top = std::max(area.top, monitor.top + autohide_reveal_pixels);
        if (edges.right)
            area.right = std::min(area.right, monitor.right - autohide_reveal_pixels);
        if (edges.bottom)
            area.bottom = std::min(area.bottom, monitor.bottom - autohide_reveal_pixels);
        return area;
    }

    // 저장 배치 없이 처음 여는 창의 사각형이다 (화면 좌표, 물리 픽셀). 주 창과 보조 창이 같은 규칙을 쓴다.
    //  - 청한 크기가 작업 영역을 넘으면 작업 영역으로 줄이고, 작업 영역 밖으로 나가면 안으로 민다.
    //  - 최소 크기 아래로는 줄이지 않는다. 최소 크기가 작업 영역보다 크면 넘치되 왼쪽 위가 작업 영역에 맞아 제목 표시줄이
    //    화면에 남는다.
    //  - 청한 크기가 최소 크기보다 작으면 최소 크기로 늘린 뒤 자리를 정한다. 청한 크기로 자리를 정하면, 주 창은 OS가
    //    나중에 최소 크기까지 늘리면서 작업 영역 밖으로 나가고 보조 창은 최소 크기보다 작게 열린다.
    [[nodiscard]] inline screen_area first_window_area(const screen_area& requested, const int minimum_width, const int minimum_height, const screen_area& work) noexcept
    {
        const int width { std::max(std::min(requested.right - requested.left, work.right - work.left), minimum_width) };
        const int height { std::max(std::min(requested.bottom - requested.top, work.bottom - work.top), minimum_height) };
        const auto [x, y] { clamp_popup_position(requested.left, requested.top, width, height, work) };
        return { x, y, x + width, y + height };
    }
}

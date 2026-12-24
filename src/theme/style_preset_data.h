#pragma once

#include "luil/theme/ui_style.h"

#include <algorithm>
#include <optional>
#include <span>
#include <string_view>

// 생성된 프리셋 표(`luil/generated/style_presets.h`)의 형이다 (cmake/generate_style.cmake).
//  - 표는 상수다. `ui_color_scheme`은 강조색 목록의 공유 저장을 들어 상수가 될 수 없으므로, 목록은 재료만 싣고
//    등록부(style_presets.cpp)가 처음 찾을 때 짓는다.
namespace luil {
    // 한 언어의 글이다. 배열의 첫 칸은 언제나 `ko`다.
    struct preset_text
    {
        std::u8string_view language {};
        std::u8string_view text {};
    };

    // 프리셋이 더하거나 바꾸는 강조색 하나다. `key`가 있으면 색 하나(`accent_key`), 0이면 네 역할(`accent_spec`)이다.
    struct preset_accent
    {
        std::u8string_view id {};
        std::span<const preset_text> label {};
        ui_color key { 0 };
        accent_color_set dark {};
        accent_color_set light {};
        ui_color swatch { 0 };
    };

    // `accent_list_config`의 재료다. 칸이 하나씩 짝을 이룬다.
    struct preset_accents
    {
        std::u8string_view default_id {};
        bool inherit { true };
        std::optional<accent_ramp> ramp {};
        std::span<const std::u8string_view> remove {};
        std::span<const preset_accent> items {};
    };

    struct preset_colors
    {
        neutral_color_palette dark {};
        neutral_color_palette light {};
        accent_tones tones {};
        // 비면 카탈로그를 따른다.
        const preset_accents* accents { nullptr };
    };

    // 프리셋 파일 하나다. `colors`가 있으면 색 테마, `shape`가 있으면 모양 세트다.
    struct style_preset_entry
    {
        std::u8string_view id {};
        std::span<const preset_text> label {};
        std::span<const preset_text> description {};
        const preset_colors* colors { nullptr };
        const ui_shape_style* shape { nullptr };
    };

    // 프리셋이 적은 컨트롤 크기를 이 플랫폼에 맞춘 값이다. 파일의 크기는 데스크톱의 것이고, 손가락으로 쓰는 플랫폼에서는
    // 어느 칸도 내장 기본보다 작아지지 않는다. 색을 보고 고른 프리셋이 누르기 어려운 화면을 만들지 않게 한다.
    [[nodiscard]] constexpr ui_control_sizes preset_control_sizes(ui_control_sizes sizes, const control_platform platform = current_control_platform()) noexcept
    {
        if (platform == control_platform::desktop)
            return sizes;

        const ui_control_sizes floor { default_control_sizes(platform) };
        for (float ui_control_sizes::* const field : {
            &ui_control_sizes::control_height
            , &ui_control_sizes::choice_height
            , &ui_control_sizes::row_height
            , &ui_control_sizes::header_height
            , &ui_control_sizes::menu_item_height
            , &ui_control_sizes::slider_row_height
            , &ui_control_sizes::check_size
            , &ui_control_sizes::switch_width
            , &ui_control_sizes::switch_height
            , &ui_control_sizes::knob_size
            , &ui_control_sizes::input_clear_size
            , &ui_control_sizes::input_spin_width
            , &ui_control_sizes::tab_close_size
            , &ui_control_sizes::expander_width
            , &ui_control_sizes::accent_swatch_size
            , &ui_control_sizes::accent_swatch_gap
        })
            sizes.*field = std::max(sizes.*field, floor.*field);
        return sizes;
    }
}

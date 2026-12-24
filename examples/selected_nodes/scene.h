#pragma once

#include "luil/luil.h"

namespace selected_nodes {
    inline constexpr auto target_hour { static_cast<luil::text_input_target>(500) };
    inline constexpr auto target_minute { static_cast<luil::text_input_target>(501) };
    inline constexpr auto target_sample { static_cast<luil::text_input_target>(502) };
    inline constexpr auto kind_sample { luil::application_element_kind(500) };
    // 떠 있는 패널의 옮기기·크기 손잡이다. owner는 그 묶음의 key다.
    inline constexpr auto kind_floating_move { luil::application_element_kind(504) };
    inline constexpr auto kind_floating_resize { luil::application_element_kind(505) };

    [[nodiscard]] inline luil::dock_layout initial_layout()
    {
        luil::dock_layout layout {};
        layout.root.panels = { u8"editor", u8"inspector", u8"console", u8"notes" };
        layout.root.selected = u8"editor";
        (void)luil::apply_dock_command(layout, { .panel = u8"inspector", .target = u8"root", .placement = luil::dock_placement::right });
        (void)luil::apply_dock_command(layout, { .panel = u8"console", .target = u8"root", .placement = luil::dock_placement::bottom });
        (void)luil::apply_dock_command(layout, { .operation = luil::dock_operation::detach, .panel = u8"notes", .bounds = { 40.0f, 48.0f, 280.0f, 180.0f } });
        return layout;
    }

    // 떠 있는 패널의 닫기 단추가 내는 메시지다. 닫기는 도킹 명령이 아니라 앱이 자기 배치에서 지우는 일이다.
    struct close_floating
    {
        std::u8string key {};
    };

    struct scene_state
    {
        luil::dock_layout dock { initial_layout() };
        float page { 0.0f };
        luil::text::text_edit_state hour { .text = u8"23" };
        luil::text::text_edit_state minute { .text = u8"45" };
        luil::text::text_edit_state sample { .text = u8"office affine ffi — caret" };
        std::optional<luil::text_composition_event> composition {};
    };

    [[nodiscard]] std::unique_ptr<luil::ui_element> make_scene(const scene_state& state);
}

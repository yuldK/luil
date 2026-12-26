#include "macos/menu_rules.h"

#include "text/library_text.h"

#include <array>

namespace luil::macos {
    menu_shortcut menu_shortcut_of(const key_input& input, const bool standard_items) noexcept
    {
        if (input.command == false || input.control || input.shift)
            return menu_shortcut::none;
        const key_code key { named_key(input) };
        if (key == key_code::key_q && input.option == false)
            return menu_shortcut::quit;
        if (standard_items == false)
            return menu_shortcut::none;
        if (key == key_code::key_h)
            return input.option ? menu_shortcut::hide_others : menu_shortcut::hide;
        if (key == key_code::key_m && input.option == false)
            return menu_shortcut::minimize;
        return menu_shortcut::none;
    }

    bool close_shortcut(const key_input& input) noexcept
    {
        if (input.command == false || input.control || input.shift || input.option)
            return false;
        // 드보락에서 미국 배열의 W 자리는 쉼표다. 이름은 자리를 따라 W가 되므로 배열이 낸 기호를 먼저 거른다.
        const char32_t character { input.base_character };
        if (character > U' ' && character < U'\u007F' && character != U'w' && character != U'W')
            return false;
        return named_key(input) == key_code::key_w;
    }

    bool menu_can_close(const menu_window_state& state) noexcept
    {
        return state.window && state.closable;
    }

    bool menu_can_minimize(const menu_window_state& state) noexcept
    {
        return state.window && state.miniaturizable && state.fullscreen == false;
    }

    bool menu_can_zoom(const menu_window_state& state) noexcept
    {
        return state.window && state.fullscreen == false;
    }

    app_menu_labels make_app_menu_labels(const string_lookup& strings, const std::u8string_view title)
    {
        using library_text::key;
        const auto text = [&strings](const key name) { return std::u8string { library_text::text(strings, name) }; };
        const std::array<string_argument, 1> arguments { string_argument { u8"title", title } };
        app_menu_labels labels {};
        labels.hide = library_text::format(strings, key::app_menu_hide, arguments);
        labels.hide_others = text(key::app_menu_hide_others);
        labels.show_all = text(key::app_menu_show_all);
        labels.quit = library_text::format(strings, key::app_menu_quit, arguments);
        labels.edit = text(key::app_menu_edit);
        labels.undo = text(key::undo_command_undo);
        labels.redo = text(key::undo_command_redo);
        labels.cut = text(key::text_edit_menu_cut);
        labels.copy = text(key::text_edit_menu_copy);
        labels.paste = text(key::text_edit_menu_paste);
        labels.select_all = text(key::text_edit_menu_select_all);
        labels.window = text(key::app_menu_window);
        labels.close = text(key::app_menu_close);
        labels.minimize = text(key::app_menu_minimize);
        labels.zoom = text(key::app_menu_zoom);
        return labels;
    }
}

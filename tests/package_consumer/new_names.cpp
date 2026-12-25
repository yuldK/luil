#include "luil/luil.h"

// 새 이름만 쓴 소비자다. 이 target은 경고를 오류로 본다 (CMakeLists.txt).
namespace consumer {
    void take(luil::app_host*);
    void take(luil::logic_driver*);
    void take(luil::popup_dismiss_reason*);
    void take(luil::ui_frame*);
    void take(luil::ui_popup*);
    void take(luil::ui_window*);
    void take(luil::window_placement*);
    void take(luil::ui_webview*);
    void take(luil::webview_creation_failure*);
    void take(luil::webview_event*);
    void take(luil::webview_event_kind*);
    void take(luil::webview_layer*);
    void take(luil::webview_policy*);
    void take(luil::backdrop_report*);
    void take(luil::backdrop_status*);
    void take(luil::hotkey_report*);
    void take(luil::hotkey_status*);
    void take(luil::jump_list_report*);
    void take(luil::jump_list_status*);
    void take(luil::taskbar_report*);
    void take(luil::taskbar_status*);
    void take(luil::tray_report*);
    void take(luil::tray_status*);
    void take(luil::window_delegate*);
    void take(luil::window_position*);
    void take(luil::window_presentation*);

    class window_hooks final : public luil::window_delegate
    {
    };

    luil::win32::window_config make_config()
    {
        luil::win32::window_config config {};
        config.initial_position = luil::window_position { 12, 34 };
        config.initial_placement = luil::window_placement {};
        config.presentation = luil::window_presentation::standard;
        return config;
    }

    luil::win32::window_environment make_environment(window_hooks& hooks)
    {
        return { .delegate = &hooks };
    }
}

#include "win32/application_window.h"

#include "win32/window_messages.h"

#include <utility>

namespace luil::win32 {
    // 셸이 단추를 만들었다고 알렸다. 새 단추에는 아무것도 걸려 있지 않으므로 지금 요청을 처음부터 다시 낸다.
    //  - 탐색기가 다시 뜰 때도 같은 메시지가 와서 같은 길로 복원된다.
    //  - `taskbar_created` 방송은 알림 영역 아이콘의 것이다 (tray-icon-design.md). 새 알림 영역에는 아무것도 없으므로
    //    적용 기록을 지우고 요청을 처음부터 다시 더한다. 방송은 최상위 창마다 오므로 주 창의 것만 본다.
    void application_window::handle_shell_event(const std::u8string& surface, const shell_event event)
    {
        if (event == shell_event::taskbar_created)
        {
            if (surface.empty())
            {
                tray_.shell_restarted();
                synchronize_tray();
            }
            return;
        }
        if (event != shell_event::taskbar_button_created)
            return;
        HWND handle { nullptr };
        if (surface.empty())
            handle = window_;
        else if (const secondary_surface* const secondary { find_secondary(surface) }; secondary != nullptr)
            handle = secondary->window();
        if (handle == nullptr)
            return;
        taskbar_.button_created(surface, handle);
        synchronize_taskbar();
    }

    // frame이 실은 작업 표시줄 요청을 단추에 맞춘다 (taskbar-design.md). 바뀐 것만 셸에 나가고 보고는 상태가
    // 바뀐 단추만 낸다. 게시 wake와 셸의 단추 생성 메시지가 부른다.
    //  - 주 창은 `ui_frame::taskbar`, 독립 창은 `ui_window::taskbar`다. 소유된 창은 단추가 없어 읽지 않는다.
    //  - 주 창이 숨은 동안은 단추가 없다. 요청은 쥐고 호출하지 않으며, 다시 보이면 단추가 새로 서고 메시지가 온다.
    void application_window::synchronize_taskbar()
    {
        if (host_ == nullptr || window_ == nullptr)
            return;
        const std::shared_ptr<const ui_frame> frame { host_->acquire_frame() };
        if (frame == nullptr)
            return;

        if (main_hidden_)
            taskbar_.button_lost(u8"");
        std::vector<std::u8string> live { u8"" };
        post_taskbar_report(taskbar_.apply(u8"", window_, dpi_, frame->taskbar));
        // 점프 목록은 단추가 아니라 앱 식별에 묶여 숨은 동안에도 낸다. 독립 창의 것은 읽지 않는다 (jump-list-design.md).
        post_jump_list_report(jump_list_.apply(frame->taskbar.jump_list));
        for (const ui_window& source : frame->windows)
        {
            if (source.independent == false)
                continue;
            const secondary_surface* const secondary { find_secondary(source.id) };
            if (secondary == nullptr || secondary->window() == nullptr)
                continue;
            live.push_back(source.id);
            post_taskbar_report(taskbar_.apply(source.id, secondary->window(), secondary->dpi(), source.taskbar));
        }
        // 사라진 창의 기록과 아이콘은 여기서 놓는다.
        taskbar_.retain(live);
    }

    void application_window::post_taskbar_report(const std::optional<taskbar_report>& report)
    {
        if (report.has_value() == false || host_ == nullptr || environment_.delegate == nullptr)
            return;
        try
        {
            if (app_message message { environment_.delegate->make_taskbar_message(*report) }; message.empty() == false)
                host_->post_app_message(std::move(message));
        }
        catch (...)
        {
            report_runtime_error(u8"The taskbar delegate threw an exception.");
        }
    }

    void application_window::post_jump_list_report(const std::optional<jump_list_report>& report)
    {
        if (report.has_value() == false || host_ == nullptr || environment_.delegate == nullptr)
            return;
        try
        {
            if (app_message message { environment_.delegate->make_jump_list_message(*report) }; message.empty() == false)
                host_->post_app_message(std::move(message));
        }
        catch (...)
        {
            report_runtime_error(u8"The jump list delegate threw an exception.");
        }
    }

    // frame이 실은 알림 영역 아이콘을 셸에 맞춘다 (tray-icon-design.md). 게시 wake·탐색기 재시작·환경 변화가 부른다.
    //  - 주 창이 숨은 동안에도 선다. 아이콘은 창 표면과 무관하다.
    //  - 메뉴가 떠 있는데 아이콘이 빠졌으면 메뉴를 닫는다. 메뉴의 modal 루프 안에서도 이 메시지는 풀린다.
    void application_window::synchronize_tray()
    {
        if (host_ == nullptr || window_ == nullptr)
            return;
        const std::shared_ptr<const ui_frame> frame { host_->acquire_frame() };
        if (frame == nullptr)
            return;
        if (tray_menu_open_ && frame->tray.has_value() == false)
            static_cast<void>(EndMenu());
        post_tray_report(tray_.apply(frame->tray));
    }

    // 고대비·작업 표시줄 밝기·주 모니터 배율을 다시 읽고, 바뀌었으면 알림 영역 그림을 다시 고른다.
    void application_window::refresh_tray_appearance()
    {
        const tray_appearance appearance { read_tray_appearance() };
        if (appearance == tray_.appearance())
            return;
        tray_.set_appearance(appearance);
        synchronize_tray();
    }

    // 셸의 알림 영역 콜백이다. 사건은 그 순간의 frame이 실은 것으로 낸다 (메뉴와 `activate`는 견주지 않는다).
    //  - 라이브러리는 창을 앞으로 세우지 않는다. 앱이 `main_hidden`을 끄고 활성화를 싣는다.
    void application_window::handle_tray_callback(const WPARAM word_parameter, const LPARAM long_parameter)
    {
        if (host_ == nullptr)
            return;
        const std::optional<tray_icon_event> event { tray_.receive(word_parameter, long_parameter) };
        if (event.has_value() == false)
            return;
        const std::shared_ptr<const ui_frame> frame { host_->acquire_frame() };
        if (frame == nullptr || frame->tray.has_value() == false)
            return;
        if (event->action == tray_icon_action::context && frame->tray->menu.has_value())
        {
            show_tray_menu(*frame->tray->menu, event->point);
            return;
        }
        if (frame->tray->activate == nullptr)
            return;
        try
        {
            distribute_action(frame->tray->activate(*event), app_command_turn::now);
        }
        catch (...)
        {
            report_runtime_error(u8"The tray icon action threw an exception.");
        }
    }

    // 알림 영역 아이콘의 메뉴를 시스템 메뉴로 띄운다 (결정 1). 고른 키는 연 순간의 설정 사본의 `select`로 낸다.
    //  - 앞으로 세우지 않으면 바깥을 눌러도 메뉴가 닫히지 않는다. 닫은 뒤 빈 메시지를 보내야 다음 메뉴가 곧바로
    //    닫히지 않는다. 둘 다 이 API의 알려진 규칙이다.
    //  - 떠 있는 동안 UI thread는 메뉴의 modal 루프에서 이 창의 메시지를 계속 푼다. 그 사이 창이 끝났을 수 있어
    //    돌아온 뒤 다시 본다.
    void application_window::show_tray_menu(const menu_config menu, const screen_point point)
    {
        if (tray_menu_open_ || window_ == nullptr)
            return;
        const tray_menu built { make_tray_menu(menu) };
        if (built.menu.get() == nullptr)
            return;
        SetForegroundWindow(window_);
        tray_menu_open_ = true;
        const UINT command { static_cast<UINT>(TrackPopupMenuEx(built.menu.get(), TPM_RETURNCMD | TPM_RIGHTBUTTON, point.x, point.y, window_, nullptr)) };
        tray_menu_open_ = false;
        if (window_ == nullptr)
            return;
        PostMessageW(window_, WM_NULL, 0, 0);
        const std::optional<std::u8string> key { built.key_of(command) };
        if (host_ == nullptr || key.has_value() == false || menu.select == nullptr)
            return;
        try
        {
            distribute_action(menu.select(*key), app_command_turn::now);
        }
        catch (...)
        {
            report_runtime_error(u8"The tray menu action threw an exception.");
        }
    }

    void application_window::post_tray_report(const std::optional<tray_report>& report)
    {
        if (report.has_value() == false || host_ == nullptr || environment_.delegate == nullptr)
            return;
        try
        {
            if (app_message message { environment_.delegate->make_tray_message(*report) }; message.empty() == false)
                host_->post_app_message(std::move(message));
        }
        catch (...)
        {
            report_runtime_error(u8"The tray delegate threw an exception.");
        }
    }

    // frame이 실은 전역 단축키를 OS에 맞춘다 (global-hotkey-design.md). 게시 wake·활성화가 부른다.
    //  - 주 창이 숨거나 최소화돼도 건다. 받는 창의 `HWND`가 살아 있다.
    //  - 키 잡기 칸이 초점을 가진 동안은 건 것을 모두 푼다. 걸린 조합은 OS가 먼저 가져가 칸에 오지 않기 때문이다.
    //    이 순간의 발행본을 직접 읽는다. `last_interaction_`은 이 호출 뒤에 갱신된다.
    void application_window::synchronize_hotkeys()
    {
        if (host_ == nullptr || window_ == nullptr)
            return;
        const std::shared_ptr<const ui_frame> frame { host_->acquire_frame() };
        if (frame == nullptr)
            return;
        // 건 것이 없는 앱은 발행본을 복사하지 않는다. 목록이 비면 키 잡기와 상관없이 풀 것만 푼다.
        const bool key_capture { frame->hotkeys.empty() == false && host_->acquire_interaction().key_capture };
        post_hotkey_reports(hotkeys_.apply(frame->hotkeys, key_capture));
    }

    // 전역 단축키가 눌렸다. 눌림은 그 순간의 frame이 실은 같은 id의 `pressed`로 낸다.
    //  - 장부에 없는 번호는 무시한다. 풀기 직전에 게시된 눌림이 늦게 오거나 시스템의 `IDHOT_*`가 온 것이다.
    //  - 라이브러리는 창을 앞으로 세우지 않는다. 앱이 `main_hidden`을 끄고 활성화를 싣는다.
    void application_window::handle_hotkey(const WPARAM number)
    {
        if (host_ == nullptr)
            return;
        const std::optional<std::u8string> id { hotkeys_.id_of(number) };
        if (id.has_value() == false)
            return;
        const std::shared_ptr<const ui_frame> frame { host_->acquire_frame() };
        if (frame == nullptr)
            return;
        for (const global_hotkey& hotkey : frame->hotkeys)
        {
            if (hotkey.id != *id)
                continue;
            if (hotkey.pressed == nullptr)
                return;
            try
            {
                distribute_action(hotkey.pressed(), app_command_turn::now);
            }
            catch (...)
            {
                report_runtime_error(u8"The global hotkey action threw an exception.");
            }
            return;
        }
    }

    void application_window::post_hotkey_reports(const std::vector<hotkey_report>& reports)
    {
        if (reports.empty() || host_ == nullptr || environment_.delegate == nullptr)
            return;
        // 보고마다 따로 지킨다. 한 보고에서 delegate가 던져도 같은 대조의 나머지 보고는 간다.
        for (const hotkey_report& report : reports)
        {
            try
            {
                if (app_message message { environment_.delegate->make_hotkey_message(report) }; message.empty() == false)
                    host_->post_app_message(std::move(message));
            }
            catch (...)
            {
                report_runtime_error(u8"The hotkey delegate threw an exception.");
            }
        }
    }
}

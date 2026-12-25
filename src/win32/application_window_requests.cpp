#include "win32/application_window.h"

#include "win32/file_dialog.h"
#include "win32/win32_clipboard.h"
#include "win32/win32_image_clipboard.h"
#include "win32/window_messages.h"

#include <utility>
#include <variant>

namespace luil::win32 {
    void application_window::for_each_text_input(const std::function<void(tsf_input_session&)>& visit)
    {
        if (main_.text_input() != nullptr)
            visit(*main_.text_input());
        for (const std::unique_ptr<secondary_surface>& secondary : windows_)
        {
            if (secondary->text_input() != nullptr)
                visit(*secondary->text_input());
        }
        for (const std::unique_ptr<docked_surface>& docked : docks_)
        {
            if (docked->text_input() != nullptr)
                visit(*docked->text_input());
        }
    }

    // 클립보드 요청을 실행한다.
    // 클립보드는 Win32 자원이라 UI thread 전용이다.
    // 붙여넣기는 읽은 글을 그 텍스트 박스의 insert 편집으로 바꿔 logic에 보낸다.
    //  - `turn`은 정책이 지은 편집 액션이 앱 UI 명령일 때의 차례다. 표면이 낸 요청이면 그 표면이 아직 도는 중이다.
    void application_window::execute_clipboard_request(const clipboard_request& request, const app_command_turn turn) noexcept
    {
        if (const auto* const copy { std::get_if<clipboard_copy_request>(&request) }; copy != nullptr)
        {
            if (copy_text_to_clipboard(window_, copy->text) == false)
            {
                if (copy->cut != nullptr)
                    report_runtime_error(u8"Cut cancelled because the clipboard could not be written.");
                return;
            }
            try
            {
                if (const auto edit { complete_text_copy(*copy, true) }; edit && environment_.policy != nullptr)
                {
                    distribute_action(environment_.policy->make_text_edit_action(*edit), turn);
                    for_each_text_input([](tsf_input_session& session) { session.note_posted_edit(); });
                }
            }
            catch (...)
            {
                report_runtime_error(u8"The cut policy threw an exception.");
            }
            return;
        }
        if (const auto* const files { std::get_if<clipboard_files_copy_request>(&request) }; files != nullptr)
        {
            static_cast<void>(copy_files_to_clipboard(window_, files->paths, files->intent, files->expected_sequence));
            return;
        }
        if (const auto* const read { std::get_if<clipboard_files_paste_request>(&request) }; read != nullptr)
        {
            // 파일이 없어도 답은 간다 — 앱은 빈 목록으로 "붙일 것이 없다"를 안다.
            if (host_ == nullptr || environment_.delegate == nullptr)
                return;
            file_clipboard_content content { read_files_from_clipboard(window_) };
            content.tag = read->tag;
            try
            {
                if (app_message message { environment_.delegate->make_file_clipboard_message(content) }; message.empty() == false)
                    host_->post_app_message_holding(std::move(message), {});
            }
            catch (...)
            {
                report_runtime_error(u8"The file clipboard delegate threw an exception.");
            }
            return;
        }
        // 글과 그림을 한 클립에 넣는다 (image-clipboard-design.md). 결과는 돌려주지 않는다 (글·파일 복사와 같다).
        if (const auto* const data { std::get_if<clipboard_data_copy_request>(&request) }; data != nullptr)
        {
            static_cast<void>(copy_data_to_clipboard(window_, *data));
            return;
        }
        // 그림이 없어도 답은 간다. 그림은 풀지 않은 바이트라 앱이 logic thread에서 푼다.
        if (const auto* const read { std::get_if<clipboard_data_paste_request>(&request) }; read != nullptr)
        {
            if (host_ == nullptr || environment_.delegate == nullptr)
                return;
            clipboard_data data { read_clipboard_data(window_, read->max_units) };
            data.tag = read->tag;
            try
            {
                if (app_message message { environment_.delegate->make_clipboard_data_message(data) }; message.empty() == false)
                    host_->post_app_message_holding(std::move(message), {});
            }
            catch (...)
            {
                report_runtime_error(u8"The clipboard data delegate threw an exception.");
            }
            return;
        }
        const auto* const paste { std::get_if<clipboard_paste_request>(&request) };
        if (paste == nullptr || host_ == nullptr || environment_.policy == nullptr)
            return;
        std::size_t max_units { default_max_paste_units };
        try
        {
            max_units = paste->max_units.has_value() ? *paste->max_units : environment_.policy->paste_limit_of(paste->target);
        }
        catch (...)
        {
            report_runtime_error(u8"The text edit policy threw an exception.");
            return;
        }
        std::size_t rejected_units { 0 };
        std::u8string text { read_text_from_clipboard(window_, paste->multiline, max_units, &rejected_units) };
        if (rejected_units != 0)
        {
            // 일부만 넣지 않는다. 넣지 않은 까닭은 앱이 알린다.
            if (environment_.delegate == nullptr)
                return;
            try
            {
                const clipboard_paste_rejection rejection { paste->target, paste->multiline, rejected_units, max_units };
                if (app_message message { environment_.delegate->make_paste_rejected_message(rejection) }; message.empty() == false)
                    host_->post_app_message_holding(std::move(message), {});
            }
            catch (...)
            {
                report_runtime_error(u8"The clipboard paste delegate threw an exception.");
            }
            return;
        }
        if (text.empty())
            return;

        text_edit_request edit {};
        edit.target = paste->target;
        edit.command = text::text_edit_command::insert;
        edit.text = std::move(text);
        // policy는 noexcept가 아니다 (`post_window_placement`와 같은 이유).
        try
        {
            distribute_action(environment_.policy->make_text_edit_action(edit), turn);
            for_each_text_input([](tsf_input_session& session) { session.note_posted_edit(); });
        }
        catch (...)
        {
            report_runtime_error(u8"The text edit policy threw an exception.");
        }
    }

    // 클립보드가 바뀌었다 (`WM_CLIPBOARDUPDATE`). 지금 임자가 이 창인지와 바뀐 번호를 앱에 알린다.
    void application_window::post_clipboard_change() noexcept
    {
        if (host_ == nullptr || environment_.delegate == nullptr)
            return;
        const clipboard_change change { GetClipboardOwner() == window_, static_cast<std::uint32_t>(GetClipboardSequenceNumber()), IsClipboardFormatAvailable(CF_HDROP) != FALSE, clipboard_has_image() };
        try
        {
            if (app_message message { environment_.delegate->make_clipboard_changed_message(change) }; message.empty() == false)
                host_->post_app_message(std::move(message));
        }
        catch (...)
        {
            report_runtime_error(u8"The clipboard change delegate threw an exception.");
        }
    }

    // 찍기는 실패해도 창을 끝내지 않는다. 화면을 남기려던 것이지
    // 화면을 세우려던 것이 아니라, 못 남겼다고 앱이 죽으면 손해가 크다.
    void application_window::execute_capture(const capture_request& request)
    {
        std::u8string error {};
        try
        {
            window_surface* const target { surface_for_capture(request.surface) };
            if (target == nullptr)
                error = u8"The capture target surface is gone.";
            else if (target->capture(request.path, error))
                return;
        }
        catch (...)
        {
            // 앱의 요소가 그리다 던졌다. 화면에서와 달리 여기서 거두지 않으면 어느 요청이 실패했는지 잃는다.
            error = u8"The capture threw an exception.";
        }
        queue_capture_failure(request.surface, request.path, error);
    }

    // 찍기와 같은 자리다 — 실패해도 창을 끝내지 않고 알리기만 한다.
    void application_window::execute_record(const record_request& request)
    {
        std::u8string path { request.path };
        std::u8string error {};
        bool done { false };
        try
        {
            window_surface* const target { surface_for_capture(request.surface) };
            if (request.command == record_command::start)
            {
                done = target != nullptr && target->start_recording(request.path, error);
                if (done)
                    recording_paths_[request.surface] = request.path;
            }
            else
            {
                // 멈추는 요청에는 경로가 없다. 저장하지 못한 파일을 앱이 알게 시작할 때의 경로를 찾는다. 표면이 녹화
                // 도중에 사라졌어도 찾을 수 있게 표면이 아니라 여기에 둔다.
                if (const auto found { recording_paths_.find(request.surface) }; found != recording_paths_.end())
                {
                    path = std::move(found->second);
                    recording_paths_.erase(found);
                }
                done = target != nullptr && target->stop_recording(error);
            }
            if (target == nullptr)
                error = u8"The recording target surface is gone.";
        }
        catch (...)
        {
            error = u8"The recording threw an exception.";
        }
        if (done == false)
            queue_capture_failure(request.surface, path, error);
    }

    // 빈 표식은 주 창이다. 보조 창과 popup은 자기 id로 찾는다.
    window_surface* application_window::surface_for_capture(const std::u8string& surface)
    {
        if (surface.empty() || surface == main_.id())
            return &main_;
        for (const std::unique_ptr<secondary_surface>& window : windows_)
            if (window->id() == surface)
                return window.get();
        for (const std::unique_ptr<docked_surface>& docked : docks_)
            if (docked->id() == surface)
                return docked.get();
        for (const std::unique_ptr<popup_surface>& popup : popups_)
            if (popup->id() == surface)
                return popup.get();
        return nullptr;
    }

    void application_window::synchronize_file_dialog()
    {
        if (host_ == nullptr)
            return;
        const auto frame { host_->acquire_frame() };
        if (frame == nullptr)
            return;
        if (frame->file_dialog.has_value() == false)
        {
            file_dialog_gate_.idle();
            return;
        }
        // id 없는 요청은 열지 않고 실패로 답한다. 조용히 버리면 앱이 답을 영영 기다린다.
        if (const std::optional<file_dialog_result> rejected { file_dialog_gate_.rejection(*frame->file_dialog) }; rejected.has_value())
        {
            complete_file_dialog(*rejected);
            return;
        }
        if (file_dialog_gate_.try_begin(frame->file_dialog->id) == false)
            return;
        // popup은 소유 창으로 쓰지 않고 그 사슬의 뿌리(주 창·보조 창)를 쓴다 (`file_dialog_owner_root`의 이유).
        const std::u8string owner_id { file_dialog_owner_root(*frame) };
        const auto* const owner { anchor_surface(owner_id) };
        complete_file_dialog(show_file_dialog(owner != nullptr ? owner->window() : nullptr, *frame->file_dialog));
    }

    // 파일 대화상자를 띄우고 닫힐 때까지 기다린다.
    //  - 주인이 보조 창이면 대화상자는 주 창을 막지 않는다. 앱의 호출과 같은 규칙으로 통지를 미룬다.
    file_dialog_result application_window::show_file_dialog(const HWND owner, const file_dialog_request& request)
    {
        const app_call_scope call { *this };
        return run_file_dialog(owner, request);
    }

    void application_window::complete_file_dialog(const file_dialog_result& result)
    {
        const auto wake = [this]() noexcept {
            // modal loop나 delegate가 새 frame의 wake를 이미 읽었을 수 있다.
            if (window_ != nullptr)
                PostMessageW(window_, snapshot_wake_message, 0, 0);
        };
        const file_dialog_completion completion { file_dialog_gate_, wake };
        if (host_ != nullptr && environment_.delegate != nullptr)
        {
            // 앱의 훅은 noexcept가 아니다. 던지면 이 답을 보내지 않고, 대화상자의 차례는 위의 완료가 닫는다.
            try
            {
                auto message { environment_.delegate->make_file_dialog_message(result) };
                if (host_ != nullptr)
                    host_->post_file_dialog_message(std::move(message));
            }
            catch (...)
            {
                report_runtime_error(u8"The file dialog delegate threw an exception.");
            }
        }
    }
}

#include "win32/application_window.h"

#include "host/docked_placement.h"
#include "win32/utf8.h"

#include <algorithm>
#include <utility>

namespace luil::win32 {
    // frame의 docked_surfaces 목록이 곧 상태다. 보조 창과 달리 자리는 frame마다 앱의 것이라, 대조할 때마다 다시 풀어
    // 바뀐 것만 창에 건다. 가장자리 자리는 모니터 목록으로 풀고, 목록이 바뀌면 같은 값으로 다시 푼다.

    bool application_window::ensure_docked_class()
    {
        if (docked_class_registered_)
            return true;
        docked_class_name_ = config_.class_name + L".Docked";
        WNDCLASSEXW docked_class {};
        docked_class.cbSize = sizeof(docked_class);
        docked_class.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
        docked_class.lpfnWndProc = &docked_surface::static_procedure;
        docked_class.hInstance = instance_;
        docked_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        docked_class.lpszClassName = docked_class_name_.c_str();
        docked_class_registered_ = RegisterClassExW(&docked_class) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
        return docked_class_registered_;
    }

    docked_surface* application_window::find_docked(const std::u8string& id)
    {
        for (const std::unique_ptr<docked_surface>& docked : docks_)
            if (docked->id() == id)
                return docked.get();
        return nullptr;
    }

    // frame의 docked_surfaces 목록과 살아 있는 도킹 표면을 id로 대조해 만들고 없애고, 자리를 건다.
    // 돌려주는 것은 보조 창 쪽과 같다 (다시 그릴 표면을 고르는 재료).
    std::vector<surface_content> application_window::synchronize_docks()
    {
        // 창이 먼저 사라진 표면을 걷어낸다 (보조 창과 같은 규칙).
        std::erase_if(docks_, [](const std::unique_ptr<docked_surface>& docked) { return docked->attached() == false; });

        std::shared_ptr<const ui_frame> frame {};
        if (host_ != nullptr)
            frame = host_->acquire_frame();
        if (displays_read_ == false)
        {
            displays_ = enumerate_displays();
            displays_read_ = true;
        }
        report_displays(frame.get());

        std::vector<std::u8string> wanted {};
        if (frame != nullptr)
            for (const ui_docked_surface& source : frame->docked_surfaces)
                if (source.id.empty() == false)
                    wanted.push_back(source.id);
        std::erase_if(failed_docks_, [&wanted](const std::u8string& id) { return std::find(wanted.begin(), wanted.end(), id) == wanted.end(); });

        for (std::size_t index { docks_.size() }; index > 0; --index)
        {
            const std::u8string id { docks_[index - 1]->id() };
            if (std::find(wanted.begin(), wanted.end(), id) == wanted.end())
                destroy_docked(id);
        }

        std::vector<surface_content> contents {};
        if (frame == nullptr)
            return contents;
        for (const ui_docked_surface& source : frame->docked_surfaces)
        {
            if (source.id.empty())
                continue;
            const std::optional<screen_rect> bounds { resolve_docked_bounds(source.placement, displays_, config_.scale_override) };
            docked_surface* alive { find_docked(source.id) };
            bool fresh { false };
            if (alive == nullptr)
            {
                if (std::find(failed_docks_.begin(), failed_docks_.end(), source.id) != failed_docks_.end())
                    continue;
                alive = create_docked(source, bounds);
                if (alive == nullptr)
                    continue;
                fresh = true;
            }
            // 보조 창처럼 **adopt보다 먼저** 견준다.
            contents.push_back(surface_content { source.id, fresh ? nullptr : alive->tree(), source.tree.get() });
            static_cast<void>(alive->adopt(source));
            alive->apply_bounds(bounds);
        }
        return contents;
    }

    docked_surface* application_window::create_docked(const ui_docked_surface& source, const std::optional<screen_rect>& bounds)
    {
        if (ensure_docked_class() == false)
        {
            failed_docks_.push_back(source.id);
            return nullptr;
        }
        // 풀리지 않은 자리(빠진 모니터)여도 표면은 세워 두고 숨긴다. 모니터가 돌아오면 같은 tree로 다시 보인다.
        const screen_rect initial { bounds.value_or(screen_rect { 0, 0, 1, 1 }) };
        std::wstring title {};
        if (const auto converted { utf8_to_utf16(source.title) }; converted.value.has_value())
            title = *converted.value;

        auto docked { std::make_unique<docked_surface>(*this, source.id) };
        // 소유자가 없다. 주 창이 최소화·숨김이어도 도킹 표면은 그대로 보인다 (작업 표시줄 곁의 위젯).
        const HWND handle { CreateWindowExW(docked_extended_style(), docked_class_name_.c_str(), title.c_str(), docked_window_style(), initial.left, initial.top, initial.width(), initial.height(), nullptr, nullptr, instance_, docked.get()) };
        if (handle == nullptr)
        {
            failed_docks_.push_back(source.id);
            return nullptr;
        }
        docked->set_dpi(GetDpiForWindow(handle));
        RECT client {};
        GetClientRect(handle, &client);
        std::u8string error {};
        if (docked->create_renderer(config_.renderer, {}, std::max<LONG>(client.right - client.left, 1), std::max<LONG>(client.bottom - client.top, 1), error) == false)
        {
            docked->report_render_failure(error);
            DestroyWindow(handle);
            failed_docks_.push_back(source.id);
            return nullptr;
        }
        // 잠깐 활성화된 동안 글 칸에 IME로 쓸 수 있게 표면마다 문서를 연다.
        if (host_ != nullptr)
            docked->create_text_input();
        static_cast<void>(docked->adopt(source));
        docked->post_metrics();
        docked_surface* const created { docked.get() };
        docks_.push_back(std::move(docked));
        return created;
    }

    void application_window::destroy_docked(const std::u8string& id)
    {
        for (auto position = docks_.begin(); position != docks_.end(); ++position)
        {
            if ((*position)->id() != id)
                continue;
            // 항목을 먼저 꺼내야 WM_DESTROY 중에도 목록이 일관된다.
            const std::unique_ptr<docked_surface> taken { std::move(*position) };
            docks_.erase(position);
            webview_focus_.forget(id);
            DestroyWindow(taken->window());
            return;
        }
    }

    void application_window::destroy_all_docked_surfaces()
    {
        while (docks_.empty() == false)
            destroy_docked(docks_.back()->id());
    }

    // 모니터 목록을 다시 읽는다. 달라졌으면 도킹 표면의 자리를 다시 풀고 앱에 새 목록을 알린다.
    //  - 화면 변경·설정 변경·배율 변경마다 불려 자주 온다. 목록이 같으면 아무것도 하지 않는다.
    void application_window::refresh_displays()
    {
        std::vector<display_info> current { enumerate_displays() };
        if (displays_read_ && current == displays_)
            return;
        displays_ = std::move(current);
        displays_read_ = true;
        displays_reported_ = false;
        if (host_ == nullptr)
            return;
        const std::shared_ptr<const ui_frame> frame { host_->acquire_frame() };
        if (frame != nullptr)
            for (const ui_docked_surface& source : frame->docked_surfaces)
                if (docked_surface* const docked { find_docked(source.id) }; docked != nullptr)
                    docked->apply_bounds(resolve_docked_bounds(source.placement, displays_, config_.scale_override));
        report_displays(frame.get());
    }

    // 앱의 알림 곳에 지금 목록을 알린다. 알림 곳이 처음 실린 frame과 목록이 바뀐 뒤에 한 번이다.
    void application_window::report_displays(const ui_frame* const frame)
    {
        if (host_ == nullptr || frame == nullptr || frame->displays == nullptr)
        {
            // 알림 곳을 뺐다가 다시 실으면 그때 다시 알린다.
            if (frame != nullptr)
                displays_reported_ = false;
            return;
        }
        if (displays_reported_)
            return;
        displays_reported_ = true;
        try
        {
            if (app_message message { frame->displays(displays_) }; message.empty() == false)
                host_->post_app_message(std::move(message));
        }
        catch (...)
        {
            report_runtime_error(u8"The display report factory threw an exception.");
        }
    }

    void application_window::displays_changed()
    {
        refresh_displays();
    }
}

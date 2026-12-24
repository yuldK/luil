#include "win32/application_window.h"

#include "host/scale_override.h"
#include "win32/dpi_scale.h"
#include "win32/utf8.h"
#include "win32/window_messages.h"
#include "win32/window_mode.h"

#include <shellscalingapi.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace luil::win32 {
    // frame의 windows 목록이 곧 상태다: 실리면 창이 생기고 빠지면 사라진다.
    // 표면 자체(입력·키·IME·caption chrome·그리기)는 `secondary_surface`가
    // 맡고, 여기 남는 것은 목록 대조와 창 수명이다.

    bool application_window::ensure_secondary_class()
    {
        if (secondary_class_registered_)
            return true;
        secondary_class_name_ = config_.class_name + L".Secondary";
        WNDCLASSEXW secondary_class {};
        secondary_class.cbSize = sizeof(secondary_class);
        secondary_class.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
        secondary_class.lpfnWndProc = &secondary_surface::static_procedure;
        secondary_class.hInstance = instance_;
        secondary_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        secondary_class.lpszClassName = secondary_class_name_.c_str();
        secondary_class_registered_ = RegisterClassExW(&secondary_class) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
        return secondary_class_registered_;
    }

    // frame의 windows 목록과 살아 있는 보조 창을 id로 대조해 만들고 없앤다.
    // 배치는 만들 때 한 번이라 popup과 달리 옮기는 일이 없다.
    // 돌려주는 것은 popup 쪽과 같다 (rendering.md).
    std::vector<surface_content> application_window::synchronize_windows()
    {
        // 주 창과 함께 파괴된 표면을 먼저 걷어낸다 (popup과 같은 규칙).
        std::erase_if(windows_, [](const std::unique_ptr<secondary_surface>& secondary) { return secondary->attached() == false; });

        std::shared_ptr<const ui_frame> frame {};
        if (host_ != nullptr)
            frame = host_->acquire_frame();

        std::vector<std::u8string> alive {};
        alive.reserve(windows_.size());
        for (const std::unique_ptr<secondary_surface>& secondary : windows_)
            alive.push_back(secondary->id());

        // 크기 없는 창은 없는 것으로 본다 (popup과 같은 규칙).
        std::vector<std::u8string> wanted {};
        std::vector<const ui_window*> sources {};
        if (frame != nullptr)
            for (const ui_window& source : frame->windows)
                if (source.width > 0.0f && source.height > 0.0f)
                {
                    wanted.push_back(source.id);
                    sources.push_back(&source);
                }

        // frame이 더 싣지 않는 실패 기록은 잊는다.
        std::erase_if(failed_windows_, [&wanted](const std::u8string& id) { return std::find(wanted.begin(), wanted.end(), id) == wanted.end(); });

        const window_reconcile_result plan { reconcile_windows(alive, wanted) };
        for (const std::u8string& id : plan.destroy)
            destroy_secondary(id);
        // popup과 같은 이유로 이번에 만들어진 창을 적어 둔다.
        std::vector<std::u8string> created {};
        for (const std::size_t index : plan.create)
        {
            // 만들다 실패한 창은 다시 시도하지 않는다.
            if (std::find(failed_windows_.begin(), failed_windows_.end(), wanted[index]) != failed_windows_.end())
                continue;
            create_secondary(*sources[index]);
            if (find_secondary(wanted[index]) != nullptr)
                created.push_back(wanted[index]);
        }

        std::vector<surface_content> contents {};
        if (frame == nullptr)
            return contents;
        contents.reserve(frame->windows.size());
        for (const ui_window& source : frame->windows)
        {
            secondary_surface* const alive_window { find_secondary(source.id) };
            if (alive_window == nullptr)
                continue;
            const bool fresh { std::find(created.begin(), created.end(), source.id) != created.end() };
            // popup과 같이 **adopt보다 먼저** 견준다.
            contents.push_back(surface_content { source.id, fresh ? nullptr : alive_window->tree(), source.tree.get() });
            // 새 frame이 창을 계속 실었으면 닫힘 요청을 다시 낼 수 있게 풀린다.
            // adopt는 tree 말고도 metrics·close factory와 빗장을 갱신하므로
            // 판정과 무관하게 부른다.
            static_cast<void>(alive_window->adopt(source));
        }
        return contents;
    }

    secondary_surface* application_window::find_secondary(const std::u8string& id)
    {
        for (const std::unique_ptr<secondary_surface>& secondary : windows_)
            if (secondary->id() == id)
                return secondary.get();
        return nullptr;
    }

    void application_window::create_secondary(const ui_window& source)
    {
        if (ensure_secondary_class() == false)
        {
            failed_windows_.push_back(source.id);
            return;
        }

        // 독립 창은 작업 표시줄에 따로 서고 주 창에 매이지 않는다 (소유자가 없다).
        const DWORD extended { secondary_extended_style(source.independent) };
        const HWND owner { source.independent ? nullptr : window_ };

        // 저장 배치가 있으면 그것이 먼저다. 값은 앱이 `placement`로 받은 그대로라 이미 물리 픽셀의 창 사각형이다.
        const std::optional<initial_window_placement> restored {
            source.initial_placement.has_value()
                ? resolve_initial_placement(*source.initial_placement, static_cast<int>(std::ceil(source.minimum_width)), static_cast<int>(std::ceil(source.minimum_height)), config_.scale_override)
                : std::nullopt,
        };
        int x { 0 };
        int y { 0 };
        int width { 0 };
        int height { 0 };
        if (restored.has_value())
        {
            x = restored->screen_bounds.left;
            y = restored->screen_bounds.top;
            width = restored->screen_bounds.right - restored->screen_bounds.left;
            height = restored->screen_bounds.bottom - restored->screen_bounds.top;
        }
        else
        {
            // 화면 닻이면 그 점이 있는 모니터의 배율로, 아니면 주 창 client 기준 논리 픽셀을 주 창 배율로 계산한다.
            // 생성 뒤에는 자기 모니터의 DPI를 따른다.
            RECT bounds {};
            UINT dpi { dpi_ };
            if (source.screen_anchor.has_value())
            {
                const POINT point { source.screen_anchor->screen.x, source.screen_anchor->screen.y };
                UINT dpi_x { 96 };
                UINT dpi_y { 96 };
                if (SUCCEEDED(GetDpiForMonitor(MonitorFromPoint(point, MONITOR_DEFAULTTONEAREST), MDT_EFFECTIVE_DPI, &dpi_x, &dpi_y)))
                    dpi = dpi_with_override(dpi_x, config_.scale_override);
                bounds = anchored_client_bounds(*source.screen_anchor, source.width, source.height, dpi);
            }
            else
            {
                const float scale { dpi_scale(dpi_) };
                POINT origin { 0, 0 };
                ClientToScreen(window_, &origin);
                bounds.left = origin.x + scaled_pixels(source.x, scale);
                bounds.top = origin.y + scaled_pixels(source.y, scale);
                bounds.right = bounds.left + scaled_pixels(source.width, scale);
                bounds.bottom = bounds.top + scaled_pixels(source.height, scale);
            }
            // 비클라이언트가 0이라(`WM_NCCALCSIZE`) client 사각형이 곧 창 사각형이다. 프레임 두께를 더하면 그만큼
            // client가 커지고 화면 닻의 점이 어긋난다. 그 사각형을 주 창과 같은 규칙으로 작업 영역 안에 다듬는다.
            //  - 작업 영역은 최대화한 창이 서는 사각형이다. 그것을 꽉 채운 창이 자동 숨김 appbar를 덮지 않는다.
            //  - 최소 크기는 창이 설 모니터의 배율로 센다. 생성 중에는 표면이 아직 자기 배율을 몰라 OS의 최소 크기
            //    질의에 맡길 수 없다.
            // 보조 창은 전체 화면이 되지 않는다 — 전체 화면은 주 창의 것이다.
            x = bounds.left;
            y = bounds.top;
            width = bounds.right - bounds.left;
            height = bounds.bottom - bounds.top;
            const HMONITOR monitor { MonitorFromRect(&bounds, MONITOR_DEFAULTTONEAREST) };
            MONITORINFO information {};
            information.cbSize = sizeof(information);
            if (GetMonitorInfoW(monitor, &information) != FALSE)
            {
                UINT monitor_dpi_x { 96 };
                UINT monitor_dpi_y { 96 };
                if (SUCCEEDED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &monitor_dpi_x, &monitor_dpi_y)))
                    dpi = dpi_with_override(monitor_dpi_x, config_.scale_override);
                const RECT available { maximized_window_bounds(information) };
                const screen_area fitted {
                    first_window_area({ x, y, x + width, y + height }
                        , MulDiv(static_cast<int>(source.minimum_width), static_cast<int>(dpi), 96)
                        , MulDiv(static_cast<int>(source.minimum_height), static_cast<int>(dpi), 96)
                        , { available.left, available.top, available.right, available.bottom }
                    ),
                };
                x = fitted.left;
                y = fitted.top;
                width = fitted.right - fitted.left;
                height = fitted.bottom - fitted.top;
            }
        }

        std::wstring title {};
        if (const auto converted { utf8_to_utf16(source.caption.title) }; converted.value.has_value())
            title = *converted.value;

        // 표면을 먼저 만들어 생성 인자로 넘긴다 (popup과 같은 규칙).
        auto secondary { std::make_unique<secondary_surface>(*this, source.id) };
        secondary->set_caption(source.caption);
        secondary->set_minimum_client_size(source.minimum_width, source.minimum_height);
        // 소유된 창은 주 창이 소유해 언제나 그 위에 있다. 독립 창은 소유자가 없다.
        // 스타일은 이 창의 caption 버튼 집합에서 나오고 시스템 캡션만 뗀다.
        const DWORD style { window_style_for(source.caption.buttons, window_display_mode::normal) };
        const HWND handle { CreateWindowExW(extended, secondary_class_name_.c_str(), title.c_str(), style, x, y, width, height, owner, nullptr, instance_, secondary.get()) };
        if (handle == nullptr)
        {
            failed_windows_.push_back(source.id);
            return;
        }
        std::u8string error {};
        if (caption_surface::remove_system_caption(handle, error) == false)
        {
            report_runtime_error(error);
            DestroyWindow(handle);
            failed_windows_.push_back(source.id);
            return;
        }
        // 독립 창은 자기 작업 표시줄 단추가 선다. 단추를 만들었다는 등록 메시지를 관리자 권한에서도 받게 한다.
        allow_shell_events(handle);
        caption_surface::apply_dwm_frame(handle, window_display_mode::normal);
        secondary->set_dpi(GetDpiForWindow(handle));

        // 렌더러는 주 창 정책 그대로다.
        // 실패 물러섬은 renderer_host의 몫이다.
        RECT client {};
        GetClientRect(handle, &client);
        if (secondary->create_renderer(config_.renderer, {}, client.right - client.left, client.bottom - client.top, error) == false)
        {
            secondary->report_render_failure(error);
            DestroyWindow(handle);
            failed_windows_.push_back(source.id);
            return;
        }
        // IME 조합을 이 창에서 하려면 창마다 문서를 열어 줘야 한다.
        if (host_ != nullptr)
            secondary->create_text_input();

        static_cast<void>(secondary->adopt(source));
        // 배경 효과는 보이기 전에 건다 (popup과 같은 이유).
        refresh_secondary_backdrop(*secondary);
        // 앱은 이 메시지의 실제 크기·배율로 tree를 배치해 다음 frame에 싣는다.
        secondary->post_metrics();
        secondary_surface* const created { secondary.get() };
        windows_.push_back(std::move(secondary));
        // 저장 배치가 최대화였으면 복원 사각형 위에서 최대화한다 — 돌아갈 자리가 그 사각형으로 남는다.
        ShowWindow(handle, restored.has_value() && restored->placement.maximized ? SW_SHOWMAXIMIZED : SW_SHOWNOACTIVATE);
        // 앱이 저장할 처음 배치다. 이후는 이동·크기 조절의 끝과 최대화 전환이 알린다.
        created->track_placement(true);
        created->post_placement();
    }

    void application_window::destroy_secondary(const std::u8string& id)
    {
        for (auto position = windows_.begin(); position != windows_.end(); ++position)
        {
            if ((*position)->id() != id)
                continue;
            // 항목을 먼저 꺼내야 WM_DESTROY 중에도 목록이 일관된다.
            const std::unique_ptr<secondary_surface> taken { std::move(*position) };
            windows_.erase(position);
            webview_focus_.forget(id);
            DestroyWindow(taken->window());
            // 창이 사라지면 그 창의 작업 표시줄 기록과 오버레이 아이콘도 함께 사라진다.
            taskbar_.forget(id);
            return;
        }
    }

    void application_window::destroy_all_secondary_windows()
    {
        while (windows_.empty() == false)
            destroy_secondary(windows_.back()->id());
    }
}

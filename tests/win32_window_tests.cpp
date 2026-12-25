#include "luil/ui/root_element.h"
#include "luil/ui/caption_element.h"
#include "luil/ui/dialog_elements.h"
#include "luil/ui/list_element.h"
#include "luil/ui/stack_element.h"
#include "luil/ui/toast_element.h"
#include "luil/ui/ui_platform.h"
#include "luil/ui/ui_tree.h"
#include "luil/win32/win32_window.h"
#include "win32/application_window.h"
#include "win32/caption_surface.h"
#include "win32/error_box.h"
#include "win32/notification_win32.h"
#include "win32/skia_renderer.h"
#include "win32/window_messages.h"

#include <catch2/catch_test_macros.hpp>

#include <crtdbg.h>
#include <shellscalingapi.h>
#include <uiautomation.h>
#include <windows.h>
#include <wrl/client.h>

#include <dwmapi.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cwchar>
#include <filesystem>
#include <functional>
#include <iterator>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {
    // 같은 frame을 유지해 사용자 닫기의 중복 방지가 풀리지 않는 조건을 만든다.
    class close_origin_driver final : public luil::logic_driver
    {
    public:
        explicit close_origin_driver(std::shared_ptr<luil::ui_frame> frame = std::make_shared<luil::ui_frame>())
            : frame_ { std::move(frame) }
        {
            frame_->close = [this] {
                ++close_calls;
                return luil::input_action {};
            };
        }

        void handle(luil::app_message message) override
        {
            if (const auto* next { message.get<std::shared_ptr<luil::ui_frame>>() }; next != nullptr)
                frame_ = *next;
            if (message.get<bool>() != nullptr)
                closed_.store(true);
        }

        [[nodiscard]] std::shared_ptr<const luil::ui_frame> make_frame() override
        {
            return frame_;
        }

        [[nodiscard]] luil::app_message make_close_message() override
        {
            return luil::app_message { true };
        }

        [[nodiscard]] bool shutdown_completed() const override
        {
            return closed_.load();
        }

        int close_calls { 0 };

    private:
        std::shared_ptr<luil::ui_frame> frame_ {};
        std::atomic<bool> closed_ { false };
    };

    class close_origin_delegate final : public luil::win32::window_delegate
    {
    public:
        close_origin_delegate(close_origin_driver& driver, const bool user_first)
            : driver_ { driver }
            , user_first_ { user_first }
        {
        }

        void on_started(luil::app_host& host) override
        {
            const auto deadline { std::chrono::steady_clock::now() + std::chrono::seconds { 3 } };
            while (host.acquire_frame() == nullptr && std::chrono::steady_clock::now() < deadline)
                std::this_thread::sleep_for(std::chrono::milliseconds { 1 });
            const HWND window { FindWindowW(L"Luil.Test.CloseOrigin", nullptr) };
            ready = window != nullptr && host.acquire_frame() != nullptr;
            if (ready)
            {
                if (user_first_)
                    SendMessageW(window, WM_CLOSE, 0, 0);
                host.post_ui_command(luil::ui_command::window_close);
                host.post_ui_command(luil::ui_command::window_close);
                // 기다리는 앱 요청의 출처를 중간에 온 사용자 요청이 가져가지 않아야 한다.
                if (user_first_)
                    SendMessageW(window, WM_CLOSE, 0, 0);
                before_apps = driver_.close_calls;
                SendMessageW(window, luil::win32::ui_command_request_message, 0, 0);
                MSG message {};
                while (PeekMessageW(&message, window, luil::win32::app_close_message, luil::win32::app_close_message, PM_REMOVE))
                    DispatchMessageW(&message);
                after_apps = driver_.close_calls;
                SendMessageW(window, WM_CLOSE, 0, 0);
                after_user = driver_.close_calls;
            }
            host.post_ui_command(luil::ui_command::application_exit);
        }

        bool ready { false };
        int before_apps { 0 };
        int after_apps { 0 };
        int after_user { 0 };

    private:
        close_origin_driver& driver_;
        bool user_first_ { false };
    };

    // 두 test가 함께 쓰는 창 클래스 이름이다.
    // 실패한 시도와 그 뒤의 성공이 같은 이름을 써야 남은 창이 다음 시도를 막는지
    // 함께 볼 수 있다 — 클래스 등록 자체는 남아도 된다.
    constexpr const wchar_t* test_class_name { L"Luil.Test.WindowLifetime" };

    // smoke에서 Direct3D를 얻지 못했을 때의 종료 코드다.
    // CTest의 SKIP_RETURN_CODE와 짝이고 win32_window.h가 그 계약을 적어 둔다.
    constexpr int direct3d_unavailable_exit_code { 77 };

    // Win32 창 클래스 이름의 상한이다.
    constexpr int class_name_capacity { 256 };

    struct class_window_count
    {
        const wchar_t* class_name { nullptr };
        int count { 0 };
    };

    BOOL CALLBACK count_class_window(const HWND window, const LPARAM parameter)
    {
        auto* const state { reinterpret_cast<class_window_count*>(parameter) };
        wchar_t name[class_name_capacity] {};
        if (GetClassNameW(window, name, class_name_capacity) > 0 && std::wcscmp(name, state->class_name) == 0)
            ++state->count;
        return TRUE;
    }

    // 이 스레드에 살아 있는 그 클래스의 창 수다.
    // FindWindowW는 창을 놓칠 수 있어 스레드의 창을 직접 훑는다.
    [[nodiscard]] int windows_of_class(const wchar_t* const class_name)
    {
        class_window_count state { class_name, 0 };
        EnumThreadWindows(GetCurrentThreadId(), &count_class_window, reinterpret_cast<LPARAM>(&state));
        return state.count;
    }

    // 창 파괴가 남긴 WM_QUIT을 걷어낸다.
    // `WM_DESTROY`가 `PostQuitMessage(0)`을 부르므로 이 스레드의 큐에 남는다 —
    // 두면 뒤에 오는 test가 오염된 큐를 본다.
    void drain_quit_message() noexcept
    {
        MSG message {};
        // WM_QUIT은 큐에 하나뿐이라 한 번 걷으면 된다.
        static_cast<void>(PeekMessageW(&message, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE));
    }

    // 비클라이언트 판정만 재는 창의 클래스 이름이다.
    // 메시지는 기본 처리에 맡긴다 — 재는 것은 `caption_hit_test` 하나다.
    constexpr const wchar_t* hit_test_class_name { L"Luil.Test.WindowMode" };

    // 그 클래스로 창 하나를 만든다.
    // 보이지 않는 창이라 화면을 건드리지 않는다 (`WS_VISIBLE`을 주지 않는다).
    [[nodiscard]] HWND create_hit_test_window()
    {
        WNDCLASSEXW window_class {};
        window_class.cbSize = sizeof(window_class);
        window_class.lpfnWndProc = &DefWindowProcW;
        window_class.hInstance = GetModuleHandleW(nullptr);
        window_class.lpszClassName = hit_test_class_name;
        if (RegisterClassExW(&window_class) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            return nullptr;
        const DWORD style { luil::win32::custom_window_style_for({}, luil::window_display_mode::normal) };
        return CreateWindowExW(WS_EX_APPWINDOW, hit_test_class_name, L"hit test", style, 100, 100, 1000, 800, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    }

    // 창 왼쪽 위에서 (x, y)만큼 떨어진 자리를 이 모드로 판정한다.
    // `WM_NCHITTEST`의 lParam은 **화면 좌표**라 창 자리를 더해 넘긴다.
    // `tree`는 캡션 띠의 자리를 정하는 게시된 tree다 (없으면 맨 위 띠).
    [[nodiscard]] LRESULT hit_test_at(const HWND window, const luil::window_display_mode mode, const int x, const int y, const luil::ui_tree* const tree = nullptr)
    {
        RECT bounds {};
        GetWindowRect(window, &bounds);
        const LPARAM position { MAKELPARAM(bounds.left + x, bounds.top + y) };
        return luil::win32::caption_hit_test(window, position, 96, luil::caption_config {}, luil::win32::window_config {}, mode, tree);
    }

    // 두 test가 함께 쓰는 설정이다.
    // 파일 끌기를 켜야 표면이 IDropTarget을 등록하고, 그래야 실패 정리가
    // 등록 해제까지 도는지 실제 OLE 위에서 확인된다.
    [[nodiscard]] luil::win32::window_config make_test_config()
    {
        luil::win32::window_config config {};
        config.class_name = test_class_name;
        // 대체 글꼴을 부르지 않도록 ASCII만 쓴다 (한 frame을 실제로 그린다).
        config.caption.title = u8"window lifetime";
        config.smoke_test = true;
        config.accept_file_drop = true;
        return config;
    }

    constexpr const wchar_t* placement_class_name { L"Luil.Test.InitialPlacement" };

    struct placement_probe
    {
        RECT before_show {};
        RECT first_show {};
        WINDOWPLACEMENT saved {};
        std::optional<luil::window_placement> reported_placement {};
        // 닫힘(`WM_CLOSE`)이 갈무리해 알린 것과 가르려고, 닫힘 전에 알린 첫 배치를 따로 둔다.
        std::optional<luil::window_placement> reported_before_close {};
        bool closing { false };
        luil::window_metrics metrics {};
        // 첫 metrics다. 시작 메시지가 싣는 값을 보려고 따로 둔다.
        std::optional<luil::window_metrics> first_metrics {};
        // delegate가 metrics 메시지를 지은 횟수다.
        int metrics_calls { 0 };
        // `on_started`에서 `WM_SETTINGCHANGE`를 보냈다면 그 사이에 지은 metrics 메시지 수다.
        std::optional<int> metrics_calls_during_setting_change {};
        // `on_started`에서 `WM_DPICHANGED`를 보냈다면 그 뒤의 창 사각형과, 그 뒤에 다시 받은 metrics의 배율이다.
        std::optional<RECT> bounds_after_dpi_change {};
        std::optional<float> scale_after_dpi_change {};
        bool hidden { false };
        bool maximized { false };
        bool shown { false };
        bool activated { false };
        bool activated_before_start { false };
        UINT dpi { 0 };
    };

    placement_probe* active_probe { nullptr };

    LRESULT CALLBACK observe_placement(const int code, const WPARAM word_parameter, const LPARAM long_parameter)
    {
        if (code >= 0 && active_probe != nullptr)
        {
            const auto* message { reinterpret_cast<const CWPSTRUCT*>(long_parameter) };
            wchar_t name[class_name_capacity] {};
            if (GetClassNameW(message->hwnd, name, class_name_capacity) > 0 && std::wcscmp(name, placement_class_name) == 0)
            {
                if (message->message == WM_WINDOWPOSCHANGED && active_probe->shown == false)
                {
                    const auto* position { reinterpret_cast<const WINDOWPOS*>(message->lParam) };
                    if ((position->flags & SWP_SHOWWINDOW) != 0)
                    {
                        GetWindowRect(message->hwnd, &active_probe->first_show);
                        active_probe->shown = true;
                    }
                }
                if (message->message == WM_ACTIVATE && LOWORD(message->wParam) != WA_INACTIVE)
                    active_probe->activated = true;
                if (message->message == WM_CLOSE)
                    active_probe->closing = true;
            }
        }
        return CallNextHookEx(nullptr, code, word_parameter, long_parameter);
    }

    BOOL CALLBACK find_placement_window(const HWND window, const LPARAM parameter)
    {
        wchar_t name[class_name_capacity] {};
        if (GetClassNameW(window, name, class_name_capacity) > 0 && std::wcscmp(name, placement_class_name) == 0)
        {
            *reinterpret_cast<HWND*>(parameter) = window;
            return FALSE;
        }
        return TRUE;
    }

    class placement_driver final : public luil::logic_driver
    {
    public:
        void handle(luil::app_message message) override
        {
            if (const auto* metrics { message.get<luil::window_metrics>() }; metrics != nullptr)
                current_metrics = *metrics;
            if (message.get<bool>() != nullptr)
                closed.store(true);
        }
        [[nodiscard]] std::shared_ptr<const luil::ui_frame> make_frame() override
        {
            if (first_metrics.has_value() == false)
                first_metrics = current_metrics;
            auto frame { std::make_shared<luil::ui_frame>() };
            frame->main_hidden = main_hidden;
            return frame;
        }
        [[nodiscard]] luil::app_message make_close_message() override
        {
            return luil::app_message { true };
        }
        [[nodiscard]] bool shutdown_completed() const override
        {
            return closed.load();
        }
        luil::window_metrics current_metrics {};
        std::optional<luil::window_metrics> first_metrics {};
        std::atomic<bool> closed { false };
        // 주 창을 숨긴 채 도는 앱이다 (`ui_frame::main_hidden`).
        bool main_hidden { false };
    };

    class placement_delegate final : public luil::win32::window_delegate
    {
    public:
        explicit placement_delegate(placement_probe& probe, const bool send_setting_change = false, const std::uint32_t announced_dpi = 0)
            : probe_ { probe }
            , send_setting_change_ { send_setting_change }
            , announced_dpi_ { announced_dpi }
        {
        }
        [[nodiscard]] luil::app_message make_metrics_message(const luil::window_metrics& metrics) override
        {
            probe_.metrics = metrics;
            ++probe_.metrics_calls;
            if (probe_.first_metrics.has_value() == false)
                probe_.first_metrics = metrics;
            return luil::app_message { metrics };
        }
        [[nodiscard]] luil::app_message make_window_placement_message(const luil::window_placement& placement) override
        {
            if (probe_.reported_placement.has_value() == false)
                probe_.reported_placement = placement;
            if (probe_.closing == false && probe_.reported_before_close.has_value() == false)
                probe_.reported_before_close = placement;
            return {};
        }
        void on_started(luil::app_host&) override
        {
            HWND window { nullptr };
            EnumThreadWindows(GetCurrentThreadId(), &find_placement_window, reinterpret_cast<LPARAM>(&window));
            if (window == nullptr)
                return;
            GetWindowRect(window, &probe_.before_show);
            probe_.saved.length = sizeof(probe_.saved);
            GetWindowPlacement(window, &probe_.saved);
            probe_.dpi = GetDpiForWindow(window);
            probe_.hidden = IsWindowVisible(window) == FALSE;
            probe_.maximized = IsZoomed(window) != FALSE;
            probe_.activated_before_start = probe_.activated;
            if (send_setting_change_)
            {
                // OS 설정을 바꾸지 않고 메시지만 보낸다. 움직임 줄이기가 그대로면 앱에 아무것도 알리지 않아야 한다.
                const int before { probe_.metrics_calls };
                SendMessageW(window, WM_SETTINGCHANGE, 0, 0);
                probe_.metrics_calls_during_setting_change = probe_.metrics_calls - before;
            }
            if (announced_dpi_ != 0)
            {
                // OS 배율을 바꾸지 않고 메시지만 보낸다. 제안 사각형은 OS가 주듯 지금 창을 새 배율의 비로 바꾼 것이다 —
                // 시스템 배율을 따르는 창이면 이 크기가 된다. 숨은 창이고 바로 닫으므로 어느 쪽이든 test 밖에 남지 않는다.
                RECT suggested { probe_.before_show };
                suggested.right = suggested.left + MulDiv(suggested.right - suggested.left, static_cast<int>(announced_dpi_), static_cast<int>(probe_.dpi));
                suggested.bottom = suggested.top + MulDiv(suggested.bottom - suggested.top, static_cast<int>(announced_dpi_), static_cast<int>(probe_.dpi));
                SendMessageW(window, WM_DPICHANGED, MAKEWPARAM(announced_dpi_, announced_dpi_), reinterpret_cast<LPARAM>(&suggested));
                RECT bounds {};
                GetWindowRect(window, &bounds);
                probe_.bounds_after_dpi_change = bounds;
                // 배율을 재정의한 창은 이 알림에 metrics를 다시 내지 않는다. 지금 창이 쥔 배율을 보려고 같은 크기의
                // `WM_SIZE`로 metrics를 한 번 더 받는다 — 크기가 같아 창은 그대로다.
                RECT client {};
                GetClientRect(window, &client);
                SendMessageW(window, WM_SIZE, SIZE_RESTORED, MAKELPARAM(client.right, client.bottom));
                probe_.scale_after_dpi_change = probe_.metrics.scale;
            }
            PostMessageW(window, WM_CLOSE, 0, 0);
        }

    private:
        placement_probe& probe_;
        bool send_setting_change_ { false };
        // 0이 아니면 `on_started`에서 이 DPI로 바뀌었다고 알린다 (`WM_DPICHANGED`).
        std::uint32_t announced_dpi_ { 0 };
    };

    [[nodiscard]] MONITORINFO test_monitor()
    {
        luil::win32::enable_per_monitor_dpi_awareness();
        MONITORINFO information {};
        information.cbSize = sizeof(information);
        const POINT origin {};
        GetMonitorInfoW(MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY), &information);
        return information;
    }

    [[nodiscard]] luil::window_placement saved_test_placement(const MONITORINFO& monitor)
    {
        return { monitor.rcMonitor.left + 60, monitor.rcMonitor.top + 70, 960, 640 };
    }

    BOOL CALLBACK collect_monitors(const HMONITOR monitor, HDC, LPRECT, const LPARAM parameter)
    {
        reinterpret_cast<std::vector<HMONITOR>*>(parameter)->push_back(monitor);
        return TRUE;
    }

    void drain_placement_reports(const HWND window)
    {
        MSG message {};
        constexpr UINT signal { luil::win32::placement_changed_message };
        while (PeekMessageW(&message, window, signal, signal, PM_REMOVE))
            DispatchMessageW(&message);
    }

    // 주 창에 걸린 앱 UI 명령의 신호를 처리한다. 창의 다음 차례에 일어나는 일이다.
    void deliver_app_ui_commands(const HWND window)
    {
        MSG message {};
        constexpr UINT signal { luil::win32::app_ui_command_request_message };
        while (PeekMessageW(&message, window, signal, signal, PM_REMOVE))
            DispatchMessageW(&message);
    }

    class live_placement_delegate final : public luil::win32::window_delegate
    {
    public:
        HWND window {};
        std::function<void(luil::app_host&)> exercise {};
        std::vector<luil::window_placement> reports {};
        std::function<void(luil::screen_rect&)> moving {};
        std::function<void(luil::app_host&, const luil::app_ui_command&)> command {};
        // `exercise`를 부른 뒤의 frame마다 부른다.
        std::function<void()> next_frame {};
        std::function<void()> destroying {};
        std::function<luil::app_message(const luil::file_dialog_result&)> file_dialog {};
        std::function<bool(const std::u8string&)> file_drop {};
        std::function<luil::win32::cursor_handle(luil::ui_cursor)> resolve_cursor {};
        // `run`이 도는 동안의 driver다.
        const luil::logic_driver* running {};
        luil::interaction_policy* policy { nullptr };
        bool exercised {};
        std::exception_ptr failure {};

        void on_window_moving(luil::app_host&, luil::screen_rect& bounds) override
        {
            if (moving)
                moving(bounds);
        }

        void on_native_window_created(luil::app_host&, void* handle) override
        {
            window = static_cast<HWND>(handle);
        }

        void execute_app_ui_command(luil::app_host& host, const luil::app_ui_command& received) override
        {
            if (command)
                command(host, received);
        }

        void on_native_window_destroying(luil::app_host&) override
        {
            if (destroying)
                destroying();
        }

        [[nodiscard]] luil::app_message make_file_dialog_message(const luil::file_dialog_result& result) override
        {
            return file_dialog ? file_dialog(result) : luil::app_message {};
        }

        [[nodiscard]] bool on_file_dropped(luil::app_host&, const std::u8string& path) override
        {
            return file_drop && file_drop(path);
        }

        void on_native_frame(luil::app_host& host, const luil::ui_frame&) override
        {
            if (exercised && next_frame)
                next_frame();
            if (exercised || IsWindowVisible(window) == FALSE)
                return;
            exercised = true;
            try
            {
                exercise(host);
            }
            catch (...)
            {
                failure = std::current_exception();
            }
            host.post_ui_command(luil::ui_command::application_exit);
        }

        luil::app_message make_window_placement_message(const luil::window_placement& placement) override
        {
            reports.push_back(placement);
            return {};
        }

        void publish(luil::app_host& host, const std::shared_ptr<luil::ui_frame>& frame) const
        {
            host.post_app_message(luil::app_message { frame });
            const auto deadline { std::chrono::steady_clock::now() + std::chrono::seconds { 3 } };
            while (host.acquire_frame() != frame && std::chrono::steady_clock::now() < deadline)
                std::this_thread::sleep_for(std::chrono::milliseconds { 1 });
            REQUIRE(host.acquire_frame() == frame);
            SendMessageW(window, luil::win32::snapshot_wake_message, 0, 0);
            drain_placement_reports(window);
        }

        void run(const luil::window_placement& initial, const std::shared_ptr<luil::ui_frame>& frame)
        {
            const luil::win32::com_sta_scope com {};
            close_origin_driver driver { frame };
            luil::win32::window_config config {};
            config.class_name = L"Luil.Test.LivePlacement";
            config.renderer = luil::renderer_mode::cpu;
            config.initial_placement = initial;
            config.minimum_client_width = 100;
            config.minimum_client_height = 80;
            config.resolve_cursor = resolve_cursor;
            running = &driver;
            REQUIRE(luil::win32::run_application_window(config, { &driver, policy, this }) == 0);
            drain_quit_message();
            if (failure)
                std::rethrow_exception(failure);
            REQUIRE(exercised);
        }
    };

    [[nodiscard]] RECT actual_bounds(const HWND window)
    {
        RECT bounds {};
        REQUIRE(GetWindowRect(window, &bounds));
        return bounds;
    }

    // 배율 재정의 test가 쓸 재정의다. 주 모니터의 시스템 배율과 **다른** 값을 고른다.
    // 같으면 재정의를 무시하는 창도 같은 크기·같은 배율을 내어 test가 아무것도 가르지 못한다 (150% 모니터의 1.5).
    struct scale_override_choice
    {
        float scale { 0.0f };
        // 재정의가 만드는 DPI다 (`96 × scale`).
        std::uint32_t dpi { 0 };
        // 주 모니터의 시스템 DPI다.
        std::uint32_t system_dpi { 0 };
    };

    [[nodiscard]] scale_override_choice choose_scale_override()
    {
        luil::win32::enable_per_monitor_dpi_awareness();
        const POINT origin {};
        UINT dpi_x { 96 };
        UINT dpi_y { 96 };
        REQUIRE(SUCCEEDED(GetDpiForMonitor(MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY), MDT_EFFECTIVE_DPI, &dpi_x, &dpi_y)));
        if (dpi_x == 144)
            return { 1.25f, 120, dpi_x };
        return { 1.5f, 144, dpi_x };
    }

    // `expected_dpi`가 0이 아니면 metrics의 배율을 그 값으로 견준다 (배율 재정의). 0이면 창의 시스템 DPI다.
    // `announced_dpi`가 0이 아니면 시작 직후 그 DPI로 바뀌었다고 창에 알린다 (`WM_DPICHANGED`).
    [[nodiscard]] placement_probe run_placement_probe(
        luil::win32::window_config config, const bool send_setting_change = false, const std::uint32_t expected_dpi = 0, const std::uint32_t announced_dpi = 0)
    {
        luil::win32::enable_per_monitor_dpi_awareness();
        const luil::win32::com_sta_scope com {};
        placement_probe probe {};
        placement_driver driver {};
        placement_delegate delegate { probe, send_setting_change, announced_dpi };
        config.class_name = placement_class_name;
        config.caption.title = u8"initial placement";
        config.renderer = luil::renderer_mode::cpu;
        active_probe = &probe;
        const HHOOK hook { SetWindowsHookExW(WH_CALLWNDPROC, &observe_placement, nullptr, GetCurrentThreadId()) };
        const int result { luil::win32::run_application_window(config, { &driver, nullptr, &delegate }) };
        UnhookWindowsHookEx(hook);
        active_probe = nullptr;
        drain_quit_message();
        REQUIRE(result == 0);
        REQUIRE(probe.hidden);
        REQUIRE(driver.first_metrics.has_value());
        REQUIRE(driver.first_metrics->width == static_cast<float>(probe.before_show.right - probe.before_show.left));
        REQUIRE(driver.first_metrics->height == static_cast<float>(probe.before_show.bottom - probe.before_show.top));
        REQUIRE(driver.first_metrics->scale == static_cast<float>(expected_dpi != 0 ? expected_dpi : probe.dpi) / 96.0f);
        return probe;
    }
}

TEST_CASE("Frame fullscreen waits for first display and reconciles repeated requests", "[win32][window][live-placement][desktop]")
{
    const MONITORINFO monitor { test_monitor() };
    const auto saved { saved_test_placement(monitor) };
    live_placement_delegate probe {};
    auto frame { std::make_shared<luil::ui_frame>() };
    frame->fullscreen = true;
    probe.exercise = [&](luil::app_host& host) {
        REQUIRE(probe.reports.size() == 2);
        REQUIRE(probe.reports.front() == saved);
        REQUIRE(probe.reports.back().fullscreen);
        const RECT full { actual_bounds(probe.window) };
        REQUIRE(EqualRect(&full, &monitor.rcMonitor));
        probe.publish(host, std::make_shared<luil::ui_frame>(*frame));
        REQUIRE(probe.reports.size() == 2);
        host.post_ui_command(luil::ui_command::window_toggle_fullscreen);
        SendMessageW(probe.window, luil::win32::ui_command_request_message, 0, 0);
        REQUIRE(probe.reports.back() == saved);
        probe.publish(host, std::make_shared<luil::ui_frame>(*frame));
        REQUIRE(probe.reports.size() == 4);
        REQUIRE(probe.reports.back().fullscreen);
        auto next { std::make_shared<luil::ui_frame>() };
        next->fullscreen = false;
        probe.publish(host, next);
        REQUIRE(probe.reports.size() == 5);
        REQUIRE(probe.reports.back() == saved);
    };
    probe.run(saved, frame);
}

TEST_CASE("Frame fullscreen waits while the window is minimized and applies after it is restored", "[win32][window][live-placement][desktop]")
{
    const MONITORINFO monitor { test_monitor() };
    const auto saved { saved_test_placement(monitor) };
    live_placement_delegate probe {};
    probe.exercise = [&](luil::app_host& host) {
        const auto count { probe.reports.size() };
        // 활성 창을 건드리지 않고 내린다.
        ShowWindow(probe.window, SW_SHOWMINNOACTIVE);
        auto frame { std::make_shared<luil::ui_frame>() };
        frame->fullscreen = true;
        probe.publish(host, frame);
        REQUIRE(IsIconic(probe.window));
        REQUIRE(probe.reports.size() == count);
        // 한 번뿐인 명령도 최소화된 창은 건드리지 않는다.
        host.post_ui_command(luil::ui_command::window_toggle_fullscreen);
        SendMessageW(probe.window, luil::win32::ui_command_request_message, 0, 0);
        REQUIRE(probe.reports.size() == count);

        MSG message {};
        constexpr UINT wake { luil::win32::snapshot_wake_message };
        const auto drain_wakes = [&] {
            while (PeekMessageW(&message, probe.window, wake, wake, PM_REMOVE))
                DispatchMessageW(&message);
        };
        // 게시가 큐에 넣어 둔 wake를 최소화된 채로 먼저 비운다. 남겨 두면 되살린 뒤의 적용이 그 wake의 것인지
        // 되살아난 창이 새로 낸 wake의 것인지 가릴 수 없다.
        drain_wakes();
        REQUIRE(IsIconic(probe.window));
        REQUIRE(probe.reports.size() == count);

        ShowWindow(probe.window, SW_SHOWNOACTIVATE);
        REQUIRE_FALSE(IsIconic(probe.window));
        // 되살아난 창이 미룬 대조를 wake로 넘겼다. `ShowWindow` 안의 `WM_SIZE`가 넣은 것이라 돌아온 즉시 큐에 있다.
        REQUIRE(PeekMessageW(&message, probe.window, wake, wake, PM_NOREMOVE));
        drain_wakes();
        drain_placement_reports(probe.window);
        REQUIRE(probe.reports.back().fullscreen);
        const RECT full { actual_bounds(probe.window) };
        REQUIRE(EqualRect(&full, &monitor.rcMonitor));

        auto normal { std::make_shared<luil::ui_frame>() };
        normal->fullscreen = false;
        probe.publish(host, normal);
        REQUIRE(probe.reports.back() == saved);
        REQUIRE_FALSE(IsIconic(probe.window));

        // 전체 화면 배치 요청도 최소화된 동안에는 게시 번호를 소비하지 않고 미룬다.
        const auto before_request { probe.reports.size() };
        ShowWindow(probe.window, SW_SHOWMINNOACTIVE);
        auto request { std::make_shared<luil::ui_frame>() };
        request->window_placement_request = saved;
        request->window_placement_request->fullscreen = true;
        request->window_placement_revision = 1;
        probe.publish(host, request);
        drain_wakes();
        REQUIRE(IsIconic(probe.window));
        REQUIRE(probe.reports.size() == before_request);
        ShowWindow(probe.window, SW_SHOWNOACTIVATE);
        REQUIRE(PeekMessageW(&message, probe.window, wake, wake, PM_NOREMOVE));
        drain_wakes();
        drain_placement_reports(probe.window);
        REQUIRE(probe.reports.back().fullscreen);
        const RECT again { actual_bounds(probe.window) };
        REQUIRE(EqualRect(&again, &monitor.rcMonitor));
    };
    probe.run(saved, std::make_shared<luil::ui_frame>());
}

TEST_CASE("A Windows host says which window and surface features it has", "[win32][window][platform][desktop]")
{
    const MONITORINFO monitor { test_monitor() };
    live_placement_delegate probe {};
    probe.exercise = [&](luil::app_host&) {
        const luil::ui_platform_capabilities capabilities { luil::current_ui_platform().capabilities };
        const bool webviews { LUIL_TESTS_WEBVIEW != 0 && luil::win32::direct3d_renderer_built() };
        CHECK(capabilities.webviews == webviews);
        CHECK(capabilities.webview_profile_isolation == webviews);
        CHECK(capabilities.screen_capture);
        CHECK(capabilities.topmost);
        CHECK(capabilities.fullscreen);
    };
    // 앞 test가 남긴 값을 보지 않게 처음 값에서 연다.
    luil::set_ui_platform({});
    probe.run(saved_test_placement(monitor), std::make_shared<luil::ui_frame>());
    luil::set_ui_platform({});
}

TEST_CASE("Frame topmost moves the main window and the windows it owns", "[win32][window][live-placement][topmost][desktop]")
{
    const MONITORINFO monitor { test_monitor() };
    const auto saved { saved_test_placement(monitor) };
    const auto is_topmost = [](const HWND window) { return (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0; };
    const auto frame_with = [](const std::optional<bool> topmost) {
        auto frame { std::make_shared<luil::ui_frame>() };
        frame->topmost = topmost;
        for (const bool independent : { false, true })
        {
            luil::ui_window child { .id = independent ? u8"other" : u8"tool", .width = 320, .height = 200, .independent = independent };
            child.tree = std::make_shared<const luil::ui_tree>(std::make_unique<luil::root_element>());
            frame->windows.push_back(std::move(child));
        }
        return frame;
    };
    live_placement_delegate probe {};
    probe.exercise = [&](luil::app_host& host) {
        REQUIRE_FALSE(is_topmost(probe.window));

        probe.publish(host, frame_with(true));
        REQUIRE(is_topmost(probe.window));
        std::vector<HWND> owned {};
        std::vector<HWND> independent {};
        for (HWND child { FindWindowExW(nullptr, nullptr, L"Luil.Test.LivePlacement.Secondary", nullptr) }; child != nullptr;
            child = FindWindowExW(nullptr, child, L"Luil.Test.LivePlacement.Secondary", nullptr))
            (GetWindow(child, GW_OWNER) == probe.window ? owned : independent).push_back(child);
        REQUIRE(owned.size() == 1);
        REQUIRE(independent.size() == 1);
        CHECK(is_topmost(owned.front()));
        CHECK_FALSE(is_topmost(independent.front()));

        // 빈 값은 손대지 않는다.
        probe.publish(host, frame_with(std::nullopt));
        CHECK(is_topmost(probe.window));
        // 같은 값을 다시 실어도 밖에서 바꾼 층을 되돌리지 않는다.
        REQUIRE(SetWindowPos(probe.window, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE));
        probe.publish(host, frame_with(true));
        CHECK_FALSE(is_topmost(probe.window));

        probe.publish(host, frame_with(false));
        probe.publish(host, frame_with(true));
        CHECK(is_topmost(probe.window));
        probe.publish(host, frame_with(false));
        CHECK_FALSE(is_topmost(probe.window));
        CHECK_FALSE(is_topmost(owned.front()));
    };
    probe.run(saved, frame_with(std::nullopt));
}

TEST_CASE("Leaving fullscreen keeps the topmost value the frame set while it was fullscreen", "[win32][window][live-placement][topmost][desktop]")
{
    const MONITORINFO monitor { test_monitor() };
    const auto saved { saved_test_placement(monitor) };
    const auto is_topmost = [](const HWND window) { return (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0; };
    const auto frame_with = [](const bool topmost, const bool fullscreen) {
        auto frame { std::make_shared<luil::ui_frame>() };
        frame->topmost = topmost;
        frame->fullscreen = fullscreen;
        return frame;
    };
    live_placement_delegate probe {};
    probe.exercise = [&](luil::app_host& host) {
        probe.publish(host, frame_with(false, true));
        probe.publish(host, frame_with(true, true));
        probe.publish(host, frame_with(true, false));
        CHECK(is_topmost(probe.window));

        probe.publish(host, frame_with(true, true));
        probe.publish(host, frame_with(false, true));
        probe.publish(host, frame_with(false, false));
        CHECK_FALSE(is_topmost(probe.window));
    };
    probe.run(saved, std::make_shared<luil::ui_frame>());
}

TEST_CASE("Secondary placement coalesces moves and waits for the drag loop to end", "[win32][window][live-placement][desktop]")
{
    const MONITORINFO monitor { test_monitor() };
    std::vector<luil::window_placement> reports {};
    auto frame { std::make_shared<luil::ui_frame>() };
    luil::ui_window child { .id = u8"tool", .width = 400, .height = 280 };
    child.tree = std::make_shared<const luil::ui_tree>(std::make_unique<luil::root_element>());
    child.placement = [&](const luil::window_placement& value) {
        reports.push_back(value);
        return luil::app_message {};
    };
    frame->windows.push_back(std::move(child));
    live_placement_delegate probe {};
    probe.exercise = [&](luil::app_host&) {
        const HWND tool { FindWindowW(L"Luil.Test.LivePlacement.Secondary", nullptr) };
        REQUIRE(tool != nullptr);
        REQUIRE(GetWindow(tool, GW_OWNER) == probe.window);
        REQUIRE(reports.size() == 1);
        const int x { monitor.rcWork.left + 80 };
        const int y { monitor.rcWork.top + 100 };
        REQUIRE(SetWindowPos(tool, nullptr, x, y, 500, 360, SWP_NOZORDER | SWP_NOACTIVATE));
        REQUIRE(SetWindowPos(tool, nullptr, x + 10, y + 10, 520, 360, SWP_NOZORDER | SWP_NOACTIVATE));
        drain_placement_reports(tool);
        REQUIRE(reports.size() == 2);
        REQUIRE(reports.back().width == 520);
        SendMessageW(tool, WM_ENTERSIZEMOVE, 0, 0);
        REQUIRE(SetWindowPos(tool, nullptr, x, y, 500, 360, SWP_NOZORDER | SWP_NOACTIVATE));
        drain_placement_reports(tool);
        REQUIRE(reports.size() == 2);
        SendMessageW(tool, WM_EXITSIZEMOVE, 0, 0);
        REQUIRE(reports.size() == 3);
        REQUIRE(reports.back().width == 500);
        ShowWindow(tool, SW_MINIMIZE);
        drain_placement_reports(tool);
        REQUIRE(reports.size() == 3);
    };
    probe.run(saved_test_placement(monitor), frame);
}

TEST_CASE("The window runner hands the app interaction preferences to the controller", "[win32][window][interaction-preferences][desktop]")
{
    // 영역 둘에 초점 자리를 둘씩 둔다. Tab·F6·Tab 뒤의 초점은 F6이 영역을 옮겼으면 둘째 영역의 둘째 자리, 아니면 첫 영역의 둘째 자리다.
    static constexpr auto stop_id = [](const char8_t* const name) { return luil::ui_element_id { luil::application_element_kind(0), name }; };
    const auto focus_after_keys = [](const bool region_cycle_keys) {
        const auto make_region = [](const std::u8string_view name, const char8_t* const first, const char8_t* const second) {
            auto region { std::make_unique<luil::stack_element>(luil::ui_element_id { luil::application_element_kind(1), std::u8string { name } }, luil::stack_config {}) };
            region->set_focus_region(true);
            for (const char8_t* const stop : { first, second })
                region->add(std::make_unique<luil::text_input_element>(stop_id(stop), luil::text_input_view {}, luil::text_input_config {}), 30.0f);
            return region;
        };
        auto root { std::make_unique<luil::stack_element>(luil::ui_element_id { luil::ui_element_kind::root }, luil::stack_config {}) };
        root->add(make_region(u8"first", u8"a1", u8"a2"), 60.0f);
        root->add(make_region(u8"second", u8"b1", u8"b2"), 60.0f);
        auto frame { std::make_shared<luil::ui_frame>() };
        frame->tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(root), { 0, 0, 200, 120 }, 1));

        class key_delegate final : public luil::win32::window_delegate
        {
        public:
            void on_native_window_created(luil::app_host&, void* const handle) override
            {
                window_ = static_cast<HWND>(handle);
            }

            void on_started(luil::app_host& host) override
            {
                const auto deadline { std::chrono::steady_clock::now() + std::chrono::seconds { 3 } };
                while (host.acquire_frame() == nullptr && std::chrono::steady_clock::now() < deadline)
                    std::this_thread::sleep_for(std::chrono::milliseconds { 1 });
                for (const WPARAM key : { WPARAM { VK_TAB }, WPARAM { VK_F6 }, WPARAM { VK_TAB } })
                    SendMessageW(window_, WM_KEYDOWN, key, 1);
                while (std::chrono::steady_clock::now() < deadline)
                {
                    MSG message {};
                    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
                    {
                        TranslateMessage(&message);
                        DispatchMessageW(&message);
                    }
                    focused = host.acquire_interaction().focused;
                    if (focused == stop_id(u8"a2") || focused == stop_id(u8"b2"))
                        break;
                    MsgWaitForMultipleObjects(0, nullptr, FALSE, 5, QS_ALLINPUT);
                }
                host.post_ui_command(luil::ui_command::application_exit);
            }

            luil::ui_element_id focused {};

        private:
            HWND window_ { nullptr };
        };
        close_origin_driver driver { frame };
        key_delegate delegate {};
        luil::win32::window_config config {};
        config.class_name = L"Luil.Test.InteractionPreferences";
        config.renderer = luil::renderer_mode::cpu;
        config.interaction.region_cycle_keys = region_cycle_keys;
        REQUIRE(luil::win32::run_application_window(config, { &driver, nullptr, &delegate }) == 0);
        drain_quit_message();
        return delegate.focused;
    };
    CHECK(focus_after_keys(true) == stop_id(u8"b2"));
    CHECK(focus_after_keys(false) == stop_id(u8"a2"));
}

TEST_CASE("A UI Automation client reads the keys that move a row", "[win32][uia][.uia-client-move-keys]")
{
    // 화면 읽기 프로그램이 쓰는 것과 같은 client로 읽는다. client가 붙으면 그 프로세스의 뒤 test도 UIA 사건을 내므로 숨긴다.
    // `ctest -L desktop`은 이 표지를 따로 넣어 돌린다.
    luil::list_config list {};
    list.owner = u8"list";
    list.row_height = 30.0f;
    for (const char8_t* const key : { u8"first row", u8"middle row", u8"last row" })
        list.items.push_back({ .key = key, .label = key });
    list.reorder = [](const std::u8string&, const std::u8string&) { return luil::input_action {}; };
    auto frame { std::make_shared<luil::ui_frame>() };
    frame->tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::make_unique<luil::list_element>(std::move(list)), { 0, 0, 300, 200 }, 1));

    live_placement_delegate probe {};
    std::vector<std::wstring> keys {};
    HRESULT failure { E_PENDING };
    probe.exercise = [&](luil::app_host&) {
        std::atomic<bool> finished { false };
        // client의 물음에 이 thread가 답하므로 다른 thread에서 묻고 여기서는 메시지를 돌린다.
        const auto read_keys = [&, window = probe.window] {
            failure = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            if (SUCCEEDED(failure))
            {
                {
                    Microsoft::WRL::ComPtr<IUIAutomation> automation {};
                    Microsoft::WRL::ComPtr<IUIAutomationElement> root {};
                    failure = CoCreateInstance(__uuidof(CUIAutomation8), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&automation));
                    if (SUCCEEDED(failure))
                        failure = automation->ElementFromHandle(window, &root);
                    for (const wchar_t* const name : { L"first row", L"middle row", L"last row" })
                    {
                        if (FAILED(failure))
                            break;
                        VARIANT wanted {};
                        wanted.vt = VT_BSTR;
                        wanted.bstrVal = SysAllocString(name);
                        Microsoft::WRL::ComPtr<IUIAutomationCondition> condition {};
                        Microsoft::WRL::ComPtr<IUIAutomationElement> row {};
                        failure = automation->CreatePropertyCondition(UIA_NamePropertyId, wanted, &condition);
                        static_cast<void>(VariantClear(&wanted));
                        if (SUCCEEDED(failure))
                            failure = root->FindFirst(TreeScope_Descendants, condition.Get(), &row);
                        if (SUCCEEDED(failure) && row == nullptr)
                            failure = E_FAIL;
                        BSTR text { nullptr };
                        if (SUCCEEDED(failure))
                            failure = row->get_CurrentAcceleratorKey(&text);
                        keys.emplace_back(text != nullptr ? text : L"");
                        SysFreeString(text);
                    }
                }
                CoUninitialize();
            }
            finished.store(true);
        };
        std::thread client { read_keys };
        while (finished.load() == false)
        {
            MSG message {};
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
                DispatchMessageW(&message);
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 5, QS_ALLINPUT);
        }
        client.join();
    };
    probe.run(saved_test_placement(test_monitor()), frame);
    CAPTURE(failure);
    REQUIRE(SUCCEEDED(failure));
    REQUIRE(keys == std::vector<std::wstring> { L"Ctrl+Shift+Down", L"Ctrl+Shift+Up Ctrl+Shift+Down", L"Ctrl+Shift+Up" });
}

TEST_CASE("Secondary and minimum sizes are client sizes without frame padding", "[win32][window][client-size][desktop]")
{
    const MONITORINFO monitor { test_monitor() };
    auto frame { std::make_shared<luil::ui_frame>() };
    luil::ui_window sized { .id = u8"sized", .width = 400, .height = 280, .minimum_width = 240, .minimum_height = 160 };
    sized.caption.title = u8"sized window";
    sized.tree = std::make_shared<const luil::ui_tree>(std::make_unique<luil::root_element>());
    luil::ui_window anchored { .id = u8"anchored", .width = 320, .height = 200 };
    anchored.caption.title = u8"anchored window";
    anchored.screen_anchor = luil::window_screen_anchor { .screen = { monitor.rcWork.left + 300, monitor.rcWork.top + 200 }, .client_x = 80.0f, .client_y = 18.0f };
    anchored.tree = sized.tree;
    frame->windows.push_back(sized);
    frame->windows.push_back(anchored);

    live_placement_delegate probe {};
    probe.exercise = [&](luil::app_host&) {
        const HWND sized_window { FindWindowW(L"Luil.Test.LivePlacement.Secondary", L"sized window") };
        const HWND anchored_window { FindWindowW(L"Luil.Test.LivePlacement.Secondary", L"anchored window") };
        REQUIRE(sized_window != nullptr);
        REQUIRE(anchored_window != nullptr);
        const auto require_client_size = [](const HWND window, const int width, const int height) {
            RECT client {};
            REQUIRE(GetClientRect(window, &client));
            const RECT bounds { actual_bounds(window) };
            CHECK(client.right == width);
            CHECK(client.bottom == height);
            CHECK(bounds.right - bounds.left == width);
            CHECK(bounds.bottom - bounds.top == height);
        };
        const auto scaled = [](const HWND window, const int logical) {
            return MulDiv(logical, static_cast<int>(GetDpiForWindow(window)), 96);
        };
        require_client_size(sized_window, scaled(probe.window, 400), scaled(probe.window, 280));
        require_client_size(anchored_window, scaled(anchored_window, 320), scaled(anchored_window, 200));

        // 화면 닻이 잡은 client 점이 놓은 화면 점에 온다.
        POINT grabbed { scaled(anchored_window, 80), scaled(anchored_window, 18) };
        REQUIRE(ClientToScreen(anchored_window, &grabbed));
        CHECK(grabbed.x == monitor.rcWork.left + 300);
        CHECK(grabbed.y == monitor.rcWork.top + 200);

        // 최소 크기도 client 크기다. 주 창과 보조 창이 같은 계산을 쓴다.
        MINMAXINFO limits {};
        SendMessageW(probe.window, WM_GETMINMAXINFO, 0, reinterpret_cast<LPARAM>(&limits));
        CHECK(limits.ptMinTrackSize.x == scaled(probe.window, 100));
        CHECK(limits.ptMinTrackSize.y == scaled(probe.window, 80));
        REQUIRE(SetWindowPos(sized_window, nullptr, 0, 0, 1, 1, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
        require_client_size(sized_window, scaled(sized_window, 240), scaled(sized_window, 160));
    };
    probe.run(saved_test_placement(monitor), frame);
}

TEST_CASE("Moved windows cover their current monitor through all fullscreen entry points", "[win32][window][live-placement][desktop]")
{
    luil::win32::enable_per_monitor_dpi_awareness();
    std::vector<HMONITOR> monitors {};
    REQUIRE(EnumDisplayMonitors(nullptr, nullptr, &collect_monitors, reinterpret_cast<LPARAM>(&monitors)));
    if (monitors.size() < 2)
        SKIP("Two connected monitors are required for cross-monitor placement");
    MONITORINFO first {};
    first.cbSize = sizeof(first);
    REQUIRE(GetMonitorInfoW(monitors.front(), &first));
    const auto saved { saved_test_placement(first) };
    for (const auto target : monitors)
    {
        if (target == monitors.front())
            continue;
        MONITORINFO other {};
        other.cbSize = sizeof(other);
        REQUIRE(GetMonitorInfoW(target, &other));
        live_placement_delegate probe {};
        probe.exercise = [&](luil::app_host& host) {
            const HWND window { probe.window };
            auto& reports { probe.reports };
            REQUIRE(SetWindowPos(window, nullptr, other.rcWork.left + 40, other.rcWork.top + 50, 600, 400, SWP_NOZORDER | SWP_NOACTIVATE));
            drain_placement_reports(window);
            REQUIRE(reports.size() == 2);
            REQUIRE(MonitorFromWindow(window, MONITOR_DEFAULTTONULL) == target);
            SendMessageW(window, WM_ENTERSIZEMOVE, 0, 0);
            REQUIRE(SetWindowPos(window, nullptr, other.rcWork.left + 60, other.rcWork.top + 70, 600, 400, SWP_NOZORDER | SWP_NOACTIVATE));
            drain_placement_reports(window);
            REQUIRE(reports.size() == 2);
            SendMessageW(window, WM_EXITSIZEMOVE, 0, 0);
            REQUIRE(reports.size() == 3);
            const auto moved { reports.back() };
            const RECT before { actual_bounds(window) };
            REQUIRE(moved.x == before.left - other.rcWork.left + other.rcMonitor.left);
            REQUIRE(moved.y == before.top - other.rcWork.top + other.rcMonitor.top);
            const auto toggle = [&] {
                host.post_ui_command(luil::ui_command::window_toggle_fullscreen);
                SendMessageW(window, luil::win32::ui_command_request_message, 0, 0);
                drain_placement_reports(window);
            };
            for (int path = 0; path != 4; ++path)
            {
                const auto count { reports.size() };
                auto frame { std::make_shared<luil::ui_frame>() };
                if (path == 0)
                    toggle();
                else
                {
                    if (path == 1 || path == 3)
                    {
                        frame->window_placement_request = path == 3 ? saved : moved;
                        frame->window_placement_request->fullscreen = path == 3;
                        frame->window_placement_revision = path;
                    }
                    if (path != 3)
                        frame->fullscreen = true;
                    probe.publish(host, frame);
                }
                REQUIRE(reports.size() == count + 1);
                REQUIRE(reports.back().fullscreen);
                const RECT full { actual_bounds(window) };
                REQUIRE(MonitorFromWindow(window, MONITOR_DEFAULTTONULL) == target);
                REQUIRE(EqualRect(&full, &other.rcMonitor));
                if (path == 2)
                {
                    auto normal { std::make_shared<luil::ui_frame>() };
                    normal->fullscreen = false;
                    probe.publish(host, normal);
                }
                else
                    toggle();
                REQUIRE(reports.size() == count + 2);
                const auto expected { path == 3 ? saved : moved };
                CAPTURE(path, expected.x, expected.y, expected.width, expected.height, reports.back().x, reports.back().y, reports.back().width, reports.back().height);
                REQUIRE(reports.back() == expected);
                REQUIRE(MonitorFromWindow(window, MONITOR_DEFAULTTONULL) == (path == 3 ? monitors.front() : target));
            }
        };
        probe.run(saved, std::make_shared<luil::ui_frame>());
        luil::win32::window_config config {};
        config.initial_placement = saved_test_placement(other);
        config.initial_placement->fullscreen = true;
        const auto initial { run_placement_probe(config) };
        REQUIRE(EqualRect(&initial.first_show, &other.rcMonitor));
    }
}

TEST_CASE("Opening a popup focuses its input even with the same field on the main surface", "[win32][window][popup-focus][desktop]")
{
    const luil::ui_element_id field { luil::application_element_kind(0), u8"query" };
    auto input { std::make_unique<luil::text_input_element>(field, luil::text_input_view {}, luil::text_input_config {}) };
    auto frame { std::make_shared<luil::ui_frame>() };
    frame->tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(input), { 0, 0, 150, 30 }, 1));
    std::vector<luil::rect_f> placements {};
    luil::ui_popup popup { .id = u8"search", .x = 100000, .y = 100000, .width = 150, .height = 30, .tree = frame->tree };
    popup.transparent = true;
    popup.placed = [&](const luil::rect_f& bounds) {
        placements.push_back(bounds);
        return luil::app_message { bounds };
    };
    frame->popups.push_back(std::move(popup));
    frame->focus = luil::focus_request { .id = 1, .surface = frame->popups.front().id, .target = field };
    close_origin_driver driver { frame };
    class focus_delegate final : public luil::win32::window_delegate
    {
    public:
        void on_started(luil::app_host& host) override
        {
            const auto deadline { std::chrono::steady_clock::now() + std::chrono::seconds { 3 } };
            while (std::chrono::steady_clock::now() < deadline)
            {
                MSG message {};
                while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
                {
                    TranslateMessage(&message);
                    DispatchMessageW(&message);
                }
                observed = host.acquire_interaction();
                if (observed.focused_surface == u8"search")
                    break;
                MsgWaitForMultipleObjects(0, nullptr, FALSE, 5, QS_ALLINPUT);
            }
            host.post_ui_command(luil::ui_command::application_exit);
        }

        luil::interaction_snapshot observed {};
    };
    focus_delegate delegate {};
    luil::win32::window_config config {};
    config.class_name = L"Luil.Test.PopupFocus";
    config.renderer = luil::renderer_mode::cpu;
    REQUIRE(luil::win32::run_application_window(config, { &driver, nullptr, &delegate }) == 0);
    drain_quit_message();
    REQUIRE(delegate.observed.focused_surface == frame->popups.front().id);
    REQUIRE(delegate.observed.focused == field);
    REQUIRE(placements.size() == 1);
    REQUIRE(placements.front().x < frame->popups.front().x);
    REQUIRE(placements.front().y < frame->popups.front().y);
    REQUIRE(std::abs(placements.front().width - 150) <= 1);
    REQUIRE(std::abs(placements.front().height - 30) <= 1);
}

TEST_CASE("A popup whose dismiss factory throws does not keep the other popups open", "[win32][window][live-placement][exception-barrier][desktop]")
{
    const auto saved { saved_test_placement(test_monitor()) };
    int asked { 0 };
    auto frame { std::make_shared<luil::ui_frame>() };
    luil::ui_popup broken { .id = u8"broken", .width = 40, .height = 20 };
    broken.dismiss = [&asked](luil::popup_dismiss_reason) -> luil::input_action {
        ++asked;
        throw std::runtime_error { "dismiss" };
    };
    luil::ui_popup healthy { .id = u8"healthy", .width = 40, .height = 20 };
    healthy.dismiss = [&asked](luil::popup_dismiss_reason) {
        asked += 100;
        return luil::input_action {};
    };
    for (luil::ui_popup* const popup : { &broken, &healthy })
        popup->tree = std::make_shared<const luil::ui_tree>(std::make_unique<luil::root_element>());
    frame->popups.push_back(std::move(broken));
    frame->popups.push_back(std::move(healthy));

    live_placement_delegate probe {};
    probe.exercise = [&](luil::app_host& host) {
        // popup은 이 frame의 대조가 끝나야 선다. 같은 frame을 다시 대조시켜 둘을 세운다.
        probe.publish(host, std::make_shared<luil::ui_frame>(*frame));
        asked = 0;
        REQUIRE(SetWindowPos(probe.window, nullptr, 0, 0, saved.width - 40, saved.height - 40, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
        REQUIRE(asked == 101);
    };
    probe.run(saved, frame);
}

TEST_CASE("A moving window goes where the app puts its corner and keeps its size", "[win32][window][live-placement][desktop]")
{
    const auto saved { saved_test_placement(test_monitor()) };
    live_placement_delegate probe {};
    probe.exercise = [&](luil::app_host&) {
        // `WM_MOVING`은 OS의 끌기 루프가 낸다. 같은 메시지를 직접 주어 창의 처리만 본다.
        const auto move = [&probe](RECT bounds) {
            REQUIRE(SendMessageW(probe.window, WM_MOVING, 0, reinterpret_cast<LPARAM>(&bounds)) == TRUE);
            return bounds;
        };
        const auto same = [](const RECT& left, const RECT& right) { return EqualRect(&left, &right) != FALSE; };

        luil::screen_rect offered {};
        probe.moving = [&offered](luil::screen_rect& bounds) { offered = bounds; };
        REQUIRE(same(move({ -40, 30, 260, 230 }), { -40, 30, 260, 230 }));
        REQUIRE(offered == luil::screen_rect { -40, 30, 260, 230 });

        // 크기를 바꿔도 왼쪽 위만 받는다.
        probe.moving = [](luil::screen_rect& bounds) { bounds = { 0, 10, 5, 15 }; };
        REQUIRE(same(move({ -40, 30, 260, 230 }), { 0, 10, 300, 210 }));

        probe.moving = [](luil::screen_rect& bounds) {
            bounds.left = 0;
            throw std::runtime_error { "moving" };
        };
        REQUIRE(same(move({ -40, 30, 260, 230 }), { -40, 30, 260, 230 }));
        probe.moving = {};
    };
    probe.run(saved, std::make_shared<luil::ui_frame>());
}

TEST_CASE("A placement request off every screen resizes at the restore position", "[win32][window][live-placement][desktop]")
{
    const MONITORINFO monitor { test_monitor() };
    const auto saved { saved_test_placement(monitor) };
    const luil::window_placement away { 100000, 100000, 700, 500 };
    live_placement_delegate probe {};
    probe.exercise = [&](luil::app_host& host) {
        const auto restore_position = [&probe]() {
            WINDOWPLACEMENT placement {};
            placement.length = sizeof(placement);
            REQUIRE(GetWindowPlacement(probe.window, &placement));
            return placement.rcNormalPosition;
        };
        const auto request = [&](const luil::window_placement& placement, const std::uint64_t revision) {
            auto frame { std::make_shared<luil::ui_frame>() };
            frame->window_placement_request = placement;
            frame->window_placement_revision = revision;
            probe.publish(host, frame);
        };
        const RECT before { restore_position() };
        std::uint64_t revision { 0 };
        const auto require_resized_in_place = [&]() {
            request(away, ++revision);
            const RECT after { restore_position() };
            REQUIRE(after.left == before.left);
            REQUIRE(after.top == before.top);
            REQUIRE(after.right - after.left == away.width);
            REQUIRE(after.bottom - after.top == away.height);
        };

        // 확대한 창의 화면 사각형은 복원 자리가 아니다.
        luil::window_placement maximized { saved };
        maximized.maximized = true;
        request(maximized, ++revision);
        REQUIRE(IsZoomed(probe.window));
        require_resized_in_place();
        REQUIRE(IsZoomed(probe.window) == FALSE);

        // 전체 화면의 지금 배치는 모니터 사각형이다. 돌아갈 자리를 지킨다.
        luil::window_placement covering { saved };
        covering.fullscreen = true;
        request(covering, ++revision);
        luil::window_placement still_covering { away };
        still_covering.fullscreen = true;
        request(still_covering, ++revision);
        host.post_ui_command(luil::ui_command::window_toggle_fullscreen);
        SendMessageW(probe.window, luil::win32::ui_command_request_message, 0, 0);
        const RECT left_fullscreen { restore_position() };
        REQUIRE(left_fullscreen.left == before.left);
        REQUIRE(left_fullscreen.top == before.top);
        REQUIRE(left_fullscreen.right - left_fullscreen.left == away.width);
        REQUIRE(left_fullscreen.bottom - left_fullscreen.top == away.height);
    };
    probe.run(saved, std::make_shared<luil::ui_frame>());
}

namespace {
    [[nodiscard]] luil::ui_popup command_popup(const std::u8string& id, const std::uint32_t command, const std::u8string& anchor = {})
    {
        luil::ui_popup popup { .id = id, .anchor = anchor, .width = 40, .height = 20 };
        popup.tree = std::make_shared<const luil::ui_tree>(std::make_unique<luil::root_element>());
        popup.dismiss = [command](luil::popup_dismiss_reason) { return luil::input_action { luil::app_ui_command { command } }; };
        return popup;
    }

    // 놓은 메모리를 다시 내주지 않고 붙들어, 사라진 표면을 만진 것이 드러나게 한다 (Debug CRT에서만 듣는다).
    class freed_memory_watch final
    {
    public:
        freed_memory_watch()
        {
            // 망가진 자리의 보고가 상자를 띄워 시험을 세우지 않게 한다.
            for (std::size_t index = 0; index < std::size(kinds); ++index)
                modes_[index] = _CrtSetReportMode(kinds[index], _CRTDBG_MODE_DEBUG);
            static_cast<void>(_CrtSetDbgFlag(flags_ | _CRTDBG_DELAY_FREE_MEM_DF));
        }
        freed_memory_watch(const freed_memory_watch&) = delete;
        freed_memory_watch& operator=(const freed_memory_watch&) = delete;
        ~freed_memory_watch()
        {
            static_cast<void>(_CrtSetDbgFlag(flags_));
            for (std::size_t index = 0; index < std::size(kinds); ++index)
                static_cast<void>(_CrtSetReportMode(kinds[index], modes_[index]));
        }

        [[nodiscard]] bool untouched() const
        {
            return _CrtCheckMemory() != FALSE;
        }

    private:
        static constexpr int kinds[] { _CRT_WARN, _CRT_ERROR, _CRT_ASSERT };
        int flags_ { _CrtSetDbgFlag(_CRTDBG_REPORT_FLAG) };
        int modes_[3] {};
    };

    // 만든 thread가 진단으로 낸 글을 센다. 디버거가 없으면 `OutputDebugStringW`의 글은 예외로 이 프로세스를 지나간다.
    class diagnostic_counter final
    {
    public:
        explicit diagnostic_counter(std::wstring text)
        {
            text_ = std::move(text);
            thread_ = GetCurrentThreadId();
            count_ = 0;
            escaped_ = 0;
            handler_ = AddVectoredExceptionHandler(1, &observe);
        }
        diagnostic_counter(const diagnostic_counter&) = delete;
        diagnostic_counter& operator=(const diagnostic_counter&) = delete;
        ~diagnostic_counter()
        {
            RemoveVectoredExceptionHandler(handler_);
        }

        [[nodiscard]] int count() const noexcept
        {
            return count_;
        }

        // 창 프로시저의 마지막 방벽까지 간 예외의 수다.
        [[nodiscard]] int escaped() const noexcept
        {
            return escaped_;
        }

    private:
        static LONG CALLBACK observe(EXCEPTION_POINTERS* const pointers)
        {
            const EXCEPTION_RECORD& record { *pointers->ExceptionRecord };
            if (record.ExceptionCode == DBG_PRINTEXCEPTION_WIDE_C && record.NumberParameters >= 2 && GetCurrentThreadId() == thread_)
            {
                const auto* const written { reinterpret_cast<const wchar_t*>(record.ExceptionInformation[1]) };
                if (text_ == written)
                    ++count_;
                if (std::wcscmp(written, L"An exception escaped a window message handler.") == 0)
                    ++escaped_;
            }
            return EXCEPTION_CONTINUE_SEARCH;
        }

        static inline std::wstring text_ {};
        static inline DWORD thread_ { 0 };
        static inline int count_ { 0 };
        static inline int escaped_ { 0 };
        void* handler_ { nullptr };
    };

    // 창이 모르는 메시지로 이 thread의 메시지 큐를 채운다. 가득 찬 동안의 게시는 모두 실패한다.
    constexpr UINT filler_message { WM_APP + 1000 };

    void fill_message_queue(const HWND window)
    {
        int posted { 0 };
        while (posted < 1'000'000 && PostMessageW(window, filler_message, 0, 0) != FALSE)
            ++posted;
        REQUIRE(posted < 1'000'000);
    }

    // 채운 메시지를 처리하지 않고 `left`개만 남긴다.
    void drop_filler_messages(const HWND window, const int left = 0)
    {
        MSG message {};
        while (PeekMessageW(&message, window, filler_message, filler_message, PM_REMOVE))
        {
        }
        for (int index = 0; index < left; ++index)
            REQUIRE(PostMessageW(window, filler_message, 0, 0));
    }

    [[nodiscard]] bool message_waits(const HWND window, const UINT signal)
    {
        MSG message {};
        return PeekMessageW(&message, window, signal, signal, PM_NOREMOVE) != FALSE;
    }

    // 받은 키를 적는 정책이다. 키는 input thread에서 온다.
    class key_recording_policy final : public luil::interaction_policy
    {
    public:
        [[nodiscard]] std::vector<luil::input_action> on_key(const luil::ui_tree*, const luil::key_pressed_event& event, const luil::interaction_snapshot&) override
        {
            const std::lock_guard<std::mutex> lock { mutex_ };
            keys_.push_back(event.key);
            return {};
        }

        [[nodiscard]] std::vector<luil::key_code> keys()
        {
            const std::lock_guard<std::mutex> lock { mutex_ };
            return keys_;
        }

    private:
        std::mutex mutex_ {};
        std::vector<luil::key_code> keys_ {};
    };
}

TEST_CASE("Popups can be replaced while their dismiss commands are running", "[win32][window][live-placement][popup][desktop]")
{
    // 닫힘 동작이 app_ui_command면 delegate는 창의 다음 차례에 불린다. 그 안에서 새 frame을 대조하는 것은 delegate가 모달을
    // 돌리는 동안의 중첩 메시지 루프가 하는 일이다.
    const auto saved { saved_test_placement(test_monitor()) };
    live_placement_delegate probe {};
    std::vector<std::uint32_t> commands {};
    auto first { std::make_shared<luil::ui_frame>() };
    first->popups.push_back(command_popup(u8"first", 1));
    first->popups.push_back(command_popup(u8"second", 2));

    SECTION("a trigger that closes every popup")
    {
        probe.exercise = [&](luil::app_host& host) {
            probe.publish(host, std::make_shared<luil::ui_frame>(*first));
            probe.command = [&](luil::app_host& running, const luil::app_ui_command& received) {
                commands.push_back(received.command);
                if (commands.size() == 1)
                    probe.publish(running, std::make_shared<luil::ui_frame>());
            };
            REQUIRE(SetWindowPos(probe.window, nullptr, 0, 0, saved.width - 40, saved.height - 40, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
            deliver_app_ui_commands(probe.window);
            probe.command = {};
        };
        probe.run(saved, first);
        REQUIRE(commands == std::vector<std::uint32_t> { 1, 2 });
    }
    SECTION("an anchor that is closed by the next frame")
    {
        auto menu { std::make_shared<luil::ui_frame>() };
        menu->popups.push_back(command_popup(u8"menu", 1));
        menu->popups.push_back(command_popup(u8"submenu", 3, u8"menu"));
        // 명령을 낸 popup 뒤에 하나가 더 있어야 순회가 이어진다. 마지막 것이 내면 목록이 바뀌어도 순회는 그대로 끝난다.
        menu->popups.push_back(command_popup(u8"another submenu", 5, u8"menu"));
        probe.exercise = [&](luil::app_host& host) {
            probe.publish(host, std::make_shared<luil::ui_frame>(*menu));
            probe.command = [&](luil::app_host& running, const luil::app_ui_command& received) {
                commands.push_back(received.command);
                if (commands.size() != 1)
                    return;
                auto replaced { std::make_shared<luil::ui_frame>(*first) };
                for (int index { 0 }; index < 8; ++index)
                    replaced->popups.push_back(command_popup(u8"extra" + std::u8string(static_cast<std::size_t>(index) + 1u, u8'.'), 4));
                probe.publish(running, replaced);
            };
            probe.publish(host, std::make_shared<luil::ui_frame>());
            deliver_app_ui_commands(probe.window);
            probe.command = {};
        };
        probe.run(saved, menu);
        REQUIRE(commands == std::vector<std::uint32_t> { 3, 5 });
    }
}

TEST_CASE("A command from a surface runs after the message that caused it and may remove that surface", "[win32][window][live-placement][popup][desktop]")
{
    // 표면이 자기 메시지 안에서 popup을 닫고, 그 닫힘 명령이 그 표면을 뺀 frame을 대조한다. 앱이 명령 안에서 모달을 돌리는
    // 동안의 중첩 메시지 루프가 하는 일이다.
    const auto at_wheel = [](const HWND surface) {
        const RECT bounds { actual_bounds(surface) };
        SendMessageW(surface, WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA), MAKELPARAM(bounds.left + 50, bounds.top + 60));
    };
    const auto at_press = [](const HWND surface) { SendMessageW(surface, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(50, 60)); };
    const auto at_deactivation = [](const HWND surface) { SendMessageW(surface, WM_ACTIVATE, WA_INACTIVE, 0); };
    bool docked { false };
    std::function<void(HWND)> trigger {};
    SECTION("window size")
    {
        trigger = [](const HWND surface) { SetWindowPos(surface, nullptr, 0, 0, 300, 200, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE); };
    }
    SECTION("window move")
    {
        trigger = [](const HWND surface) { SetWindowPos(surface, nullptr, 40, 40, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE); };
    }
    SECTION("window press")
    {
        trigger = at_press;
    }
    SECTION("window side button")
    {
        trigger = [](const HWND surface) { SendMessageW(surface, WM_XBUTTONDOWN, MAKEWPARAM(MK_XBUTTON1, XBUTTON1), MAKELPARAM(50, 60)); };
    }
    SECTION("window wheel")
    {
        trigger = at_wheel;
    }
    SECTION("window caption press")
    {
        trigger = [](const HWND surface) { SendMessageW(surface, WM_NCLBUTTONDOWN, HTCLOSE, 0); };
    }
    SECTION("window deactivation")
    {
        trigger = at_deactivation;
    }
    SECTION("window escape")
    {
        trigger = [](const HWND surface) { SendMessageW(surface, WM_KEYDOWN, VK_ESCAPE, 1); };
    }
    SECTION("window close")
    {
        trigger = [](const HWND surface) { SendMessageW(surface, WM_CLOSE, 0, 0); };
    }
    SECTION("docked press")
    {
        docked = true;
        trigger = at_press;
    }
    SECTION("docked wheel")
    {
        docked = true;
        trigger = at_wheel;
    }
    SECTION("docked deactivation")
    {
        docked = true;
        trigger = at_deactivation;
    }

    const auto saved { saved_test_placement(test_monitor()) };
    const auto tree { std::make_shared<const luil::ui_tree>(std::make_unique<luil::root_element>()) };
    auto frame { std::make_shared<luil::ui_frame>() };
    if (docked)
    {
        luil::ui_docked_surface panel {};
        panel.id = u8"tool";
        panel.placement = luil::screen_rect { 200, 200, 500, 400 };
        panel.tree = tree;
        frame->docked_surfaces.push_back(panel);
    }
    else
    {
        luil::ui_window child { .id = u8"tool", .width = 400, .height = 280 };
        child.tree = tree;
        child.close = [] { return luil::input_action { luil::app_ui_command { 1 } }; };
        frame->windows.push_back(child);
    }
    frame->popups.push_back(command_popup(u8"menu", 1));

    const freed_memory_watch memory {};
    live_placement_delegate probe {};
    int commands { 0 };
    probe.exercise = [&](luil::app_host& host) {
        probe.publish(host, std::make_shared<luil::ui_frame>(*frame));
        const HWND surface { FindWindowW(docked ? L"Luil.Test.LivePlacement.Docked" : L"Luil.Test.LivePlacement.Secondary", nullptr) };
        REQUIRE(surface != nullptr);
        deliver_app_ui_commands(probe.window);
        probe.command = [&](luil::app_host& running, const luil::app_ui_command&) {
            ++commands;
            probe.publish(running, std::make_shared<luil::ui_frame>());
        };
        trigger(surface);
        // 표면은 아직 자기 메시지를 처리하고 있었다. 명령은 그 뒤에 온다.
        CHECK(commands == 0);
        CHECK(IsWindow(surface));
        deliver_app_ui_commands(probe.window);
        CHECK(commands == 1);
        CHECK(IsWindow(surface) == FALSE);
        deliver_app_ui_commands(probe.window);
        CHECK(commands == 1);
        CHECK(memory.untouched());
        probe.command = {};
    };
    probe.run(saved, std::make_shared<luil::ui_frame>());
    REQUIRE(memory.untouched());
}

TEST_CASE("A popup command that a new window causes waits until that window is registered", "[win32][window][live-placement][popup][desktop]")
{
    // 새 보조 창이 서는 동안의 크기 변경도 popup을 닫는다. 그 명령이 만드는 중에 frame을 다시 대조하면 같은 창이 둘 선다.
    bool keeps { true };
    SECTION("the command keeps the window")
    {
    }
    SECTION("the command removes the window")
    {
        keeps = false;
    }
    const auto count_windows = [] {
        int count { 0 };
        for (HWND window { nullptr }; (window = FindWindowExW(nullptr, window, L"Luil.Test.LivePlacement.Secondary", nullptr)) != nullptr;)
            ++count;
        return count;
    };
    const auto saved { saved_test_placement(test_monitor()) };
    auto menu { std::make_shared<luil::ui_frame>() };
    menu->popups.push_back(command_popup(u8"menu", 1));
    auto opened { std::make_shared<luil::ui_frame>(*menu) };
    luil::ui_window child { .id = u8"tool", .width = 400, .height = 280 };
    child.tree = std::make_shared<const luil::ui_tree>(std::make_unique<luil::root_element>());
    opened->windows.push_back(child);

    const freed_memory_watch memory {};
    live_placement_delegate probe {};
    int commands { 0 };
    probe.exercise = [&](luil::app_host& host) {
        probe.publish(host, std::make_shared<luil::ui_frame>(*menu));
        deliver_app_ui_commands(probe.window);
        probe.command = [&](luil::app_host& running, const luil::app_ui_command&) {
            ++commands;
            probe.publish(running, std::make_shared<luil::ui_frame>(keeps ? *opened : luil::ui_frame {}));
        };
        probe.publish(host, std::make_shared<luil::ui_frame>(*opened));
        CHECK(commands == 0);
        CHECK(count_windows() == 1);
        deliver_app_ui_commands(probe.window);
        CHECK(commands == 1);
        CHECK(count_windows() == (keeps ? 1 : 0));
        CHECK(memory.untouched());
        probe.command = {};
    };
    probe.run(saved, std::make_shared<luil::ui_frame>());
}

TEST_CASE("Escape that closes a popup with a command stays out of the app keys", "[win32][window][live-placement][popup][desktop]")
{
    const auto saved { saved_test_placement(test_monitor()) };
    key_recording_policy policy {};
    live_placement_delegate probe {};
    probe.policy = &policy;
    auto frame { std::make_shared<luil::ui_frame>() };
    frame->popups.push_back(command_popup(u8"menu", 1));
    probe.exercise = [&](luil::app_host& host) {
        probe.publish(host, std::make_shared<luil::ui_frame>(*frame));
        // 명령이 아직 돌지 않았어도 닫자는 동작을 받았으니 이 키는 popup의 것이다. 뒤이은 키는 앱으로 간다.
        SendMessageW(probe.window, WM_KEYDOWN, VK_ESCAPE, 1);
        SendMessageW(probe.window, WM_KEYDOWN, VK_F5, 1);
        const auto deadline { std::chrono::steady_clock::now() + std::chrono::seconds { 3 } };
        while (policy.keys().empty() && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds { 1 });
        REQUIRE(policy.keys() == std::vector<luil::key_code> { luil::key_code::f5 });
    };
    probe.run(saved, std::make_shared<luil::ui_frame>());
}

TEST_CASE("The main window close hook runs its command before the close message returns", "[win32][window][live-placement][close][desktop]")
{
    // 주 창 자신의 차례에 난 명령은 미루지 않는다. 다음 차례가 오지 않을 수도 있다.
    const auto saved { saved_test_placement(test_monitor()) };
    live_placement_delegate probe {};
    std::vector<std::uint32_t> commands {};
    probe.command = [&](luil::app_host&, const luil::app_ui_command& received) { commands.push_back(received.command); };
    probe.exercise = [&](luil::app_host& host) {
        auto frame { std::make_shared<luil::ui_frame>() };
        frame->close = [] { return luil::input_action { luil::app_ui_command { 5 } }; };
        probe.publish(host, frame);
        SendMessageW(probe.window, WM_CLOSE, 0, 0);
        REQUIRE(commands == std::vector<std::uint32_t> { 5 });
    };
    probe.run(saved, std::make_shared<luil::ui_frame>());
}

TEST_CASE("A popup command still waiting when the window goes away is dropped", "[win32][window][live-placement][popup][desktop]")
{
    const auto saved { saved_test_placement(test_monitor()) };
    live_placement_delegate probe {};
    int commands { 0 };
    probe.command = [&](luil::app_host&, const luil::app_ui_command&) { ++commands; };
    auto frame { std::make_shared<luil::ui_frame>() };
    frame->popups.push_back(command_popup(u8"menu", 1));
    probe.exercise = [&](luil::app_host& host) {
        probe.publish(host, std::make_shared<luil::ui_frame>(*frame));
        REQUIRE(SetWindowPos(probe.window, nullptr, 0, 0, saved.width - 40, saved.height - 40, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
        DestroyWindow(probe.window);
    };
    probe.run(saved, std::make_shared<luil::ui_frame>());
    REQUIRE(commands == 0);
}

TEST_CASE("An app command that throws does not hold back the commands after it", "[win32][window][live-placement][exception-barrier][desktop]")
{
    bool from_popups { false };
    SECTION("commands posted by the app")
    {
    }
    SECTION("commands from closing popups")
    {
        from_popups = true;
    }
    const auto saved { saved_test_placement(test_monitor()) };
    live_placement_delegate probe {};
    std::vector<std::uint32_t> commands {};
    probe.exercise = [&](luil::app_host& host) {
        auto frame { std::make_shared<luil::ui_frame>() };
        if (from_popups)
            for (const std::uint32_t command : { 1u, 2u, 3u })
                frame->popups.push_back(command_popup(u8"popup" + std::u8string(command, u8'.'), command));
        probe.publish(host, frame);
        deliver_app_ui_commands(probe.window);
        probe.command = [&](luil::app_host&, const luil::app_ui_command& received) {
            commands.push_back(received.command);
            if (received.command == 2)
                throw std::runtime_error { "command" };
        };
        const diagnostic_counter diagnostics { L"The app UI command delegate threw an exception." };
        if (from_popups)
            REQUIRE(SetWindowPos(probe.window, nullptr, 0, 0, saved.width - 40, saved.height - 40, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
        else
            for (const std::uint32_t command : { 1u, 2u, 3u })
                host.post_app_ui_command(luil::app_ui_command { command });
        deliver_app_ui_commands(probe.window);
        CHECK(commands == std::vector<std::uint32_t> { 1, 2, 3 });
        CHECK(diagnostics.count() == 1);
        probe.command = {};
    };
    probe.run(saved, std::make_shared<luil::ui_frame>());
}

TEST_CASE("A frame hook that throws does not stop the rest of the frame", "[win32][window][live-placement][exception-barrier][desktop]")
{
    live_placement_delegate probe {};
    int hooks { 0 };
    int measured { 0 };
    probe.exercise = [&](luil::app_host& host) {
        auto frame { std::make_shared<luil::ui_frame>() };
        luil::ui_popup popup { command_popup(u8"menu", 1) };
        popup.metrics = [&measured](const luil::popup_metrics&) {
            ++measured;
            return luil::app_message {};
        };
        frame->popups.push_back(std::move(popup));
        probe.next_frame = [&hooks] {
            ++hooks;
            throw std::runtime_error { "frame" };
        };
        const diagnostic_counter diagnostics { L"The native frame delegate threw an exception." };
        probe.publish(host, frame);
        probe.next_frame = {};
        CHECK(hooks > 0);
        CHECK(diagnostics.count() == hooks);
        CHECK(diagnostics.escaped() == 0);
        // 훅 뒤에 서는 popup이 섰다.
        CHECK(measured == 1);
    };
    probe.run(saved_test_placement(test_monitor()), std::make_shared<luil::ui_frame>());
}

TEST_CASE("A popup report that throws does not stop the popups after it", "[win32][window][live-placement][exception-barrier][desktop]")
{
    live_placement_delegate probe {};
    luil::ui_popup broken { command_popup(u8"broken", 1) };
    std::wstring expected {};
    int asked { 0 };
    SECTION("metrics")
    {
        expected = L"The popup metrics factory threw an exception.";
        broken.metrics = [&asked](const luil::popup_metrics&) -> luil::app_message {
            ++asked;
            throw std::runtime_error { "metrics" };
        };
    }
    SECTION("placed")
    {
        expected = L"The popup placement factory threw an exception.";
        broken.placed = [&asked](const luil::rect_f&) -> luil::app_message {
            ++asked;
            throw std::runtime_error { "placed" };
        };
    }
    int measured { 0 };
    luil::ui_popup healthy { command_popup(u8"healthy", 2) };
    healthy.metrics = [&measured](const luil::popup_metrics&) {
        ++measured;
        return luil::app_message {};
    };
    probe.exercise = [&](luil::app_host& host) {
        auto frame { std::make_shared<luil::ui_frame>() };
        frame->popups.push_back(broken);
        frame->popups.push_back(healthy);
        const diagnostic_counter diagnostics { expected };
        probe.publish(host, frame);
        CHECK(asked == 1);
        CHECK(diagnostics.count() == 1);
        CHECK(diagnostics.escaped() == 0);
        CHECK(measured == 1);
    };
    probe.run(saved_test_placement(test_monitor()), std::make_shared<luil::ui_frame>());
}

TEST_CASE("A file dialog answer that throws is dropped and the next request is answered", "[win32][window][live-placement][exception-barrier][desktop]")
{
    live_placement_delegate probe {};
    int answers { 0 };
    probe.file_dialog = [&answers](const luil::file_dialog_result&) -> luil::app_message {
        if (++answers == 1)
            throw std::runtime_error { "answer" };
        return {};
    };
    probe.exercise = [&](luil::app_host& host) {
        // id 없는 요청은 대화상자를 띄우지 않고 곧바로 실패로 답한다.
        auto request { std::make_shared<luil::ui_frame>() };
        request->file_dialog = luil::file_dialog_request {};
        const diagnostic_counter diagnostics { L"The file dialog delegate threw an exception." };
        probe.publish(host, request);
        CHECK(answers == 1);
        CHECK(diagnostics.count() == 1);
        CHECK(diagnostics.escaped() == 0);
        probe.publish(host, std::make_shared<luil::ui_frame>());
        probe.publish(host, std::make_shared<luil::ui_frame>(*request));
        CHECK(answers == 2);
        CHECK(diagnostics.count() == 1);
    };
    probe.run(saved_test_placement(test_monitor()), std::make_shared<luil::ui_frame>());
}

TEST_CASE("A cursor resolver that throws leaves the default cursor", "[win32][window][live-placement][exception-barrier][desktop]")
{
    live_placement_delegate probe {};
    bool broken { false };
    probe.resolve_cursor = [&broken](luil::ui_cursor) -> luil::win32::cursor_handle {
        if (broken)
            throw std::runtime_error { "cursor" };
        return {};
    };
    probe.exercise = [&](luil::app_host&) {
        broken = true;
        SetCursor(LoadCursorW(nullptr, IDC_WAIT));
        const diagnostic_counter diagnostics { L"The cursor resolver threw an exception." };
        CHECK(SendMessageW(probe.window, WM_SETCURSOR, reinterpret_cast<WPARAM>(probe.window), MAKELPARAM(HTCLIENT, WM_MOUSEMOVE)) == TRUE);
        CHECK(GetCursor() == LoadCursorW(nullptr, IDC_ARROW));
        CHECK(diagnostics.count() == 1);
        CHECK(diagnostics.escaped() == 0);
        broken = false;
    };
    probe.run(saved_test_placement(test_monitor()), std::make_shared<luil::ui_frame>());
}

TEST_CASE("An app action on a caption button that throws does nothing else", "[win32][window][live-placement][exception-barrier][desktop]")
{
    live_placement_delegate probe {};
    int pressed { 0 };
    probe.exercise = [&](luil::app_host& host) {
        auto button { std::make_unique<luil::text_button_element>(luil::caption_button_element_id(luil::caption_button_hover::close), luil::text_button_config { .text = u8"close" }) };
        button->set_action(luil::ui_trigger::left_click, [&pressed](const luil::ui_action_context&) -> std::vector<luil::input_action> {
            ++pressed;
            throw std::runtime_error { "caption" };
        });
        auto frame { std::make_shared<luil::ui_frame>() };
        frame->tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(button), { 0, 0, 40, 30 }, 1));
        probe.publish(host, frame);
        const diagnostic_counter diagnostics { L"A caption app button action threw an exception." };
        SendMessageW(probe.window, WM_NCLBUTTONDOWN, HTCLOSE, 0);
        SendMessageW(probe.window, WM_NCLBUTTONUP, HTCLOSE, 0);
        CHECK(pressed == 1);
        CHECK(diagnostics.count() == 1);
        CHECK(diagnostics.escaped() == 0);
        // 앱이 맡은 단추다. 실패했다고 기본 동작(닫기)으로 물러서지 않는다.
        MSG message {};
        CHECK(PeekMessageW(&message, probe.window, WM_CLOSE, WM_CLOSE, PM_NOREMOVE) == FALSE);
    };
    probe.run(saved_test_placement(test_monitor()), std::make_shared<luil::ui_frame>());
}

TEST_CASE("A window cleanup hook that throws does not skip the save at the end of the session", "[win32][window][live-placement][exception-barrier][desktop]")
{
    live_placement_delegate probe {};
    int cleaned { 0 };
    probe.destroying = [&cleaned] {
        ++cleaned;
        throw std::runtime_error { "destroying" };
    };
    probe.exercise = [&](luil::app_host&) {
        const diagnostic_counter diagnostics { L"The native window delegate threw an exception." };
        SendMessageW(probe.window, WM_ENDSESSION, TRUE, 0);
        CHECK(cleaned == 1);
        CHECK(diagnostics.count() == 1);
        CHECK(diagnostics.escaped() == 0);
        // 종료 저장은 logic thread가 닫힘 메시지를 받아야 돈다. 이 메시지가 돌아오면 프로세스가 끝날 수 있다.
        CHECK(probe.running->shutdown_completed());
        PostMessageW(probe.window, WM_CLOSE, 0, 0);
    };
    probe.run(saved_test_placement(test_monitor()), std::make_shared<luil::ui_frame>());
}

TEST_CASE("A file drop hook that throws leaves a diagnostic", "[win32][window][exception-barrier][desktop]")
{
    const luil::win32::com_sta_scope com {};
    live_placement_delegate probe {};
    int offered { 0 };
    probe.file_drop = [&offered](const std::u8string&) -> bool {
        ++offered;
        throw std::runtime_error { "drop" };
    };
    close_origin_driver driver {};
    luil::win32::window_config config {};
    config.class_name = L"Luil.Test.FileDropHook";
    config.renderer = luil::renderer_mode::cpu;
    {
        luil::win32::application_window window { GetModuleHandleW(nullptr), config, { &driver, nullptr, &probe } };
        std::u8string error {};
        REQUIRE(window.create(error));
        const diagnostic_counter diagnostics { L"The file drop delegate threw an exception." };
        // OLE 놓기가 파일을 넘기는 자리다. 창 메시지 밖이라 바깥에 방벽이 없다.
        REQUIRE_NOTHROW(static_cast<luil::win32::surface_context&>(window).deliver_file_drop({ u8"a.txt" }));
        CHECK(offered == 1);
        CHECK(diagnostics.count() == 1);
    }
    drain_quit_message();
}

TEST_CASE("Requests whose signal a full message queue refused go out with the next signal", "[win32][window][live-placement][desktop]")
{
    UINT signal { luil::win32::snapshot_wake_message };
    SECTION("a frame")
    {
    }
    SECTION("a window command")
    {
        signal = luil::win32::ui_command_request_message;
    }
    SECTION("an app command")
    {
        signal = luil::win32::app_ui_command_request_message;
    }
    SECTION("a clipboard request")
    {
        signal = luil::win32::clipboard_request_message;
    }
    SECTION("a capture request")
    {
        signal = luil::win32::capture_request_message;
    }
    const auto saved { saved_test_placement(test_monitor()) };
    live_placement_delegate probe {};
    std::vector<std::uint32_t> commands {};
    auto frame { std::make_shared<luil::ui_frame>() };
    frame->popups.push_back(command_popup(u8"menu", 1));
    probe.exercise = [&](luil::app_host& host) {
        probe.publish(host, std::make_shared<luil::ui_frame>(*frame));
        deliver_app_ui_commands(probe.window);
        probe.command = [&](luil::app_host&, const luil::app_ui_command& received) { commands.push_back(received.command); };
        fill_message_queue(probe.window);
        // popup 닫힘이 미룬 명령과 앱이 낸 두 요청의 신호가 모두 거절된다.
        REQUIRE(SetWindowPos(probe.window, nullptr, 0, 0, saved.width - 40, saved.height - 40, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
        host.post_app_ui_command(luil::app_ui_command { 2 });
        host.post_ui_command(luil::ui_command::window_toggle_fullscreen);
        drop_filler_messages(probe.window);
        REQUIRE_FALSE(message_waits(probe.window, luil::win32::app_ui_command_request_message));
        REQUIRE_FALSE(message_waits(probe.window, luil::win32::ui_command_request_message));
        const RECT before { actual_bounds(probe.window) };
        // 새 frame은 닫자는 popup을 뺀 것이다. 같은 popup을 다시 실으면 전체 화면으로 바뀔 때 닫힘을 한 번 더 묻는다.
        if (signal == luil::win32::snapshot_wake_message)
            probe.publish(host, std::make_shared<luil::ui_frame>());
        else
            SendMessageW(probe.window, signal, 0, 0);
        const RECT after { actual_bounds(probe.window) };
        CHECK(commands == std::vector<std::uint32_t> { 1, 2 });
        CHECK(EqualRect(&before, &after) == FALSE);

        deliver_app_ui_commands(probe.window);
        CHECK(commands == std::vector<std::uint32_t> { 1, 2 });

        // 신호를 잃지 않은 요청은 자기 신호를 기다린다.
        commands.clear();
        host.post_app_ui_command(luil::app_ui_command { 3 });
        SendMessageW(probe.window, luil::win32::clipboard_request_message, 0, 0);
        CHECK(commands.empty());
        deliver_app_ui_commands(probe.window);
        CHECK(commands == std::vector<std::uint32_t> { 3 });
        probe.command = {};
    };
    probe.run(saved, std::make_shared<luil::ui_frame>());
}

TEST_CASE("The message loop runs a request whose signal was refused without waiting for another one", "[win32][window][live-placement][desktop]")
{
    const auto saved { saved_test_placement(test_monitor()) };
    live_placement_delegate probe {};
    std::vector<std::uint32_t> commands {};
    bool before_next_message { false };
    probe.command = [&](luil::app_host& host, const luil::app_ui_command& received) {
        commands.push_back(received.command);
        if (received.command == 1)
        {
            fill_message_queue(probe.window);
            host.post_app_ui_command(luil::app_ui_command { 2 });
            drop_filler_messages(probe.window, 1);
        }
        else
            before_next_message = message_waits(probe.window, filler_message);
    };
    probe.exercise = [](luil::app_host& host) { host.post_app_ui_command(luil::app_ui_command { 1 }); };
    probe.run(saved, std::make_shared<luil::ui_frame>());
    REQUIRE(commands == std::vector<std::uint32_t> { 1, 2 });
    REQUIRE(before_next_message);
}

TEST_CASE("Focusing the toasts from an app request does nothing and the next command still runs", "[win32][window][live-placement][desktop]")
{
    // 이 명령은 입력을 처리하는 controller의 것이다. 키가 낸 것은 토스트의 단추로 들어가고, 앱이 창에 보낸 것은 그렇지 않다.
    class toast_key_policy final : public luil::interaction_policy
    {
    public:
        [[nodiscard]] std::vector<luil::input_action> on_key(const luil::ui_tree*, const luil::key_pressed_event& event, const luil::interaction_snapshot& snapshot) override
        {
            {
                const std::scoped_lock lock { mutex_ };
                focused_ = snapshot.focused;
            }
            ++keys;
            if (event.key == luil::key_code::f6)
                return { luil::input_action { luil::ui_command::focus_toasts } };
            return {};
        }

        // 키를 하나 보내고 그때 초점이 선 요소를 돌려준다. 앞서 넣은 입력은 모두 처리된 뒤다.
        [[nodiscard]] luil::ui_element_id focus_at_key(luil::app_host& host, const luil::key_code key)
        {
            const int expected { keys.load() + 1 };
            host.post_raw_input(luil::key_pressed_event { key });
            const auto deadline { std::chrono::steady_clock::now() + std::chrono::seconds { 3 } };
            while (keys.load() < expected && std::chrono::steady_clock::now() < deadline)
                std::this_thread::sleep_for(std::chrono::milliseconds { 1 });
            REQUIRE(keys.load() == expected);
            const std::scoped_lock lock { mutex_ };
            return focused_;
        }

        std::atomic<int> keys { 0 };

    private:
        std::mutex mutex_ {};
        luil::ui_element_id focused_ {};
    };

    luil::toast_config toast {};
    toast.id = u8"saved";
    toast.text = u8"saved";
    toast.dismiss = [](const luil::ui_action_context&) { return std::vector<luil::input_action> {}; };
    toast.shown_at = std::chrono::steady_clock::now();
    toast.duration = std::chrono::minutes { 10 };
    std::vector<luil::toast_config> toasts {};
    toasts.push_back(std::move(toast));
    auto frame { std::make_shared<luil::ui_frame>() };
    frame->tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::make_unique<luil::toast_stack_element>(luil::toast_stack_config { .owner = u8"toasts" }, std::move(toasts)), { 0, 0, 600, 400 }, 1));

    toast_key_policy policy {};
    live_placement_delegate probe {};
    probe.policy = &policy;
    probe.exercise = [&](luil::app_host& host) {
        host.post_ui_command(luil::ui_command::focus_toasts);
        host.post_ui_command(luil::ui_command::window_toggle_fullscreen);
        SendMessageW(probe.window, luil::win32::ui_command_request_message, 0, 0);
        const RECT bounds { actual_bounds(probe.window) };
        const MONITORINFO monitor { test_monitor() };
        CHECK(EqualRect(&bounds, &monitor.rcMonitor) != FALSE);
        CHECK(policy.focus_at_key(host, luil::key_code::f5) == luil::ui_element_id {});

        // 같은 화면에서 키가 낸 명령은 초점을 옮긴다. 위의 초점이 그대로인 것은 토스트가 초점을 받지 못해서가 아니다.
        static_cast<void>(policy.focus_at_key(host, luil::key_code::f6));
        CHECK(policy.focus_at_key(host, luil::key_code::f5).kind == luil::ui_element_kind::toast_close);
    };
    probe.run(saved_test_placement(test_monitor()), frame);
}

TEST_CASE("App close requests bypass the latch without enabling another user close", "[win32][window][close][desktop]")
{
    const luil::win32::com_sta_scope com {};
    for (const bool user_first : { false, true })
    {
        close_origin_driver driver {};
        close_origin_delegate delegate { driver, user_first };
        luil::win32::window_config config {};
        config.class_name = L"Luil.Test.CloseOrigin";
        config.caption.title = u8"close origin test";
        config.renderer = luil::renderer_mode::cpu;
        const int result { luil::win32::run_application_window(config, { &driver, nullptr, &delegate }) };
        drain_quit_message();
        REQUIRE(result == 0);
        REQUIRE(delegate.ready);
        REQUIRE(delegate.before_apps == (user_first ? 1 : 0));
        REQUIRE(delegate.after_apps == delegate.before_apps + 2);
        REQUIRE(delegate.after_user == delegate.after_apps);
    }
}

TEST_CASE("An app close request without a close hook destroys the window and ends the loop", "[win32][window][close][desktop]")
{
    struct close_request_delegate final : luil::win32::window_delegate
    {
        std::atomic<HWND> window { nullptr };

        void on_native_window_created(luil::app_host&, void* const handle) override
        {
            window.store(static_cast<HWND>(handle));
        }

        void on_started(luil::app_host& host) override
        {
            host.post_ui_command(luil::ui_command::window_close);
        }
    };
    const luil::win32::com_sta_scope com {};
    // 닫힘 훅(`ui_frame::close`)을 싣지 않는 앱이다.
    placement_driver driver {};
    close_request_delegate delegate {};
    luil::win32::window_config config {};
    config.class_name = L"Luil.Test.HooklessClose";
    config.caption.title = u8"hookless close test";
    config.renderer = luil::renderer_mode::cpu;

    // 창이 남으면 메시지 루프가 돌아오지 않는다. 한참 뒤에도 돌고 있으면 밖에서 닫아 시험이 멈추지 않게 한다.
    std::atomic<bool> returned { false };
    std::atomic<bool> rescued { false };
    const auto rescue = [&] {
        const auto deadline { std::chrono::steady_clock::now() + std::chrono::seconds { 10 } };
        while (returned.load() == false && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds { 10 });
        if (returned.load())
            return;
        rescued.store(true);
        PostMessageW(delegate.window.load(), WM_CLOSE, 0, 0);
    };
    std::thread rescuer { rescue };
    const int result { luil::win32::run_application_window(config, { &driver, nullptr, &delegate }) };
    returned.store(true);
    rescuer.join();
    drain_quit_message();
    REQUIRE(delegate.window.load() != nullptr);
    REQUIRE_FALSE(rescued.load());
    REQUIRE(result == 0);
    REQUIRE(driver.closed.load());
    REQUIRE(windows_of_class(config.class_name.c_str()) == 0);
}

TEST_CASE("Initial placement is physical and precedes first layout and display", "[win32][window][desktop]")
{
    const MONITORINFO monitor { test_monitor() };
    const luil::window_placement saved { saved_test_placement(monitor) };
    luil::win32::window_config config {};
    config.initial_position = luil::win32::window_position { 10, 20 };
    config.initial_width = 700;
    config.initial_height = 500;
    config.initial_placement = saved;
    const placement_probe probe { run_placement_probe(config) };
    REQUIRE(probe.maximized == false);
    REQUIRE(probe.saved.rcNormalPosition.left == saved.x);
    REQUIRE(probe.saved.rcNormalPosition.top == saved.y);
    REQUIRE(probe.before_show.right - probe.before_show.left == saved.width);
    REQUIRE(probe.before_show.bottom - probe.before_show.top == saved.height);
    REQUIRE(probe.shown);
    REQUIRE(EqualRect(&probe.before_show, &probe.first_show));
}

TEST_CASE("Initial maximization keeps the restore rectangle before layout", "[win32][window][desktop]")
{
    const MONITORINFO monitor { test_monitor() };
    luil::window_placement saved { saved_test_placement(monitor) };
    saved.maximized = true;
    luil::win32::window_config config {};
    config.initial_placement = saved;
    const placement_probe probe { run_placement_probe(config) };
    REQUIRE(probe.maximized);
    INFO("window: " << probe.before_show.left << ',' << probe.before_show.top << ',' << probe.before_show.right << ',' << probe.before_show.bottom);
    INFO("work: " << monitor.rcWork.left << ',' << monitor.rcWork.top << ',' << monitor.rcWork.right << ',' << monitor.rcWork.bottom);
    REQUIRE(EqualRect(&probe.before_show, &monitor.rcWork));
    REQUIRE(probe.saved.rcNormalPosition.left == saved.x);
    REQUIRE(probe.saved.rcNormalPosition.top == saved.y);
    REQUIRE(probe.saved.rcNormalPosition.right - probe.saved.rcNormalPosition.left == saved.width);
    REQUIRE(probe.saved.rcNormalPosition.bottom - probe.saved.rcNormalPosition.top == saved.height);
    REQUIRE(probe.shown);
    REQUIRE(EqualRect(&probe.before_show, &probe.first_show));
}

TEST_CASE("Initial placement uses the target monitor DPI and its minimum size", "[win32][window][desktop]")
{
    luil::win32::enable_per_monitor_dpi_awareness();
    std::vector<HMONITOR> monitors {};
    REQUIRE(EnumDisplayMonitors(nullptr, nullptr, &collect_monitors, reinterpret_cast<LPARAM>(&monitors)) != FALSE);
    for (const HMONITOR monitor : monitors)
    {
        MONITORINFO information {};
        information.cbSize = sizeof(information);
        REQUIRE(GetMonitorInfoW(monitor, &information) != FALSE);
        UINT dpi_x { 96 };
        UINT dpi_y { 96 };
        REQUIRE(SUCCEEDED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpi_x, &dpi_y)));
        luil::win32::window_config config {};
        config.minimum_client_width = 600;
        config.minimum_client_height = 400;
        config.initial_position = luil::win32::window_position { information.rcWork.left + 100, information.rcWork.top + 100 };
        // 물리친 배치는 위의 자리와 이 크기로 선다. 작업 영역을 넘으면 자리를 안으로 밀므로 어느 모니터에나 들어가는 크기를 둔다.
        config.initial_width = 640;
        config.initial_height = 420;
        luil::window_placement saved { saved_test_placement(information) };
        saved.width = MulDiv(config.minimum_client_width, static_cast<int>(dpi_x), 96);
        saved.height = MulDiv(config.minimum_client_height, static_cast<int>(dpi_x), 96);
        config.initial_placement = saved;
        const placement_probe accepted { run_placement_probe(config) };
        REQUIRE(accepted.dpi == dpi_x);
        REQUIRE(accepted.before_show.right - accepted.before_show.left == saved.width);
        REQUIRE(accepted.before_show.bottom - accepted.before_show.top == saved.height);
        REQUIRE(accepted.saved.rcNormalPosition.left == saved.x);
        REQUIRE(accepted.saved.rcNormalPosition.top == saved.y);
        config.initial_placement->maximized = true;
        const placement_probe maximized { run_placement_probe(config) };
        REQUIRE(maximized.maximized);
        REQUIRE(EqualRect(&maximized.before_show, &information.rcWork));
        REQUIRE(maximized.saved.rcNormalPosition.right - maximized.saved.rcNormalPosition.left == saved.width);
        REQUIRE(maximized.saved.rcNormalPosition.bottom - maximized.saved.rcNormalPosition.top == saved.height);
        --config.initial_placement->width;
        config.initial_placement->maximized = true;
        const placement_probe rejected { run_placement_probe(config) };
        REQUIRE(rejected.maximized == false);
        REQUIRE(rejected.before_show.left == config.initial_position->x);
        REQUIRE(rejected.before_show.top == config.initial_position->y);
    }
}

TEST_CASE("Initial fullscreen keeps its normal placement before first display", "[win32][window][desktop]")
{
    const MONITORINFO monitor { test_monitor() };
    for (const bool maximized : { false, true })
    {
        luil::win32::window_config config {};
        config.initial_placement = saved_test_placement(monitor);
        config.initial_placement->maximized = maximized;
        config.initial_placement->fullscreen = true;
        const placement_probe probe { run_placement_probe(config) };
        REQUIRE(EqualRect(&probe.before_show, &monitor.rcMonitor));
        REQUIRE(EqualRect(&probe.first_show, &monitor.rcMonitor));
        REQUIRE(probe.reported_placement == config.initial_placement);
    }
}

TEST_CASE("Invalid initial placements use the complete default placement", "[win32][window][desktop]")
{
    const MONITORINFO monitor { test_monitor() };
    const std::vector<luil::window_placement> invalid {
        { 0, 0, 0, 600, true },
        { 0, 0, -1, 600, true },
        { 0, 0, 10, 10, true },
        { std::numeric_limits<int>::max(), 0, 960, 640, true },
        { 1'000'000, 1'000'000, 960, 640, true },
    };
    for (const luil::window_placement& saved : invalid)
    {
        luil::win32::window_config config {};
        config.initial_position = luil::win32::window_position { monitor.rcWork.left + 100, monitor.rcWork.top + 100 };
        config.initial_width = 700;
        config.initial_height = 500;
        config.initial_placement = saved;
        const placement_probe probe { run_placement_probe(config) };
        REQUIRE(probe.maximized == false);
        REQUIRE(probe.before_show.left == config.initial_position->x);
        REQUIRE(probe.before_show.top == config.initial_position->y);
        REQUIRE(probe.before_show.right - probe.before_show.left == MulDiv(config.initial_width, static_cast<int>(probe.dpi), 96));
        REQUIRE(probe.before_show.bottom - probe.before_show.top == MulDiv(config.initial_height, static_cast<int>(probe.dpi), 96));
    }
}

TEST_CASE("A window with a scale override draws at that scale whatever the monitor says", "[win32][window][scale-override][desktop]")
{
    // 시스템 배율을 바꾸지 않고 재정의한 배율로 본다. 첫 metrics의 scale이 그 값이고 논리 크기 400x300이 그 배율의 물리 픽셀이다
    // (1.5면 600x450).
    const MONITORINFO monitor { test_monitor() };
    const scale_override_choice choice { choose_scale_override() };
    luil::win32::window_config config {};
    config.initial_position = luil::win32::window_position { monitor.rcWork.left + 80, monitor.rcWork.top + 80 };
    // 기본 최소 크기(480×320)가 이 시험의 요청 크기보다 크므로 최소 크기 보정과 배율 검사를 분리한다.
    config.minimum_client_width = 300;
    config.minimum_client_height = 200;
    config.initial_width = 400;
    config.initial_height = 300;
    config.scale_override = choice.scale;
    // 시스템이 다른 배율로 바뀌었다고 알려도 그대로여야 한다. 시스템 배율·재정의 어느 쪽과도 다른 DPI를 알린다.
    const std::uint32_t announced_dpi { choice.system_dpi == 192 ? 168u : 192u };
    const placement_probe probe { run_placement_probe(config, false, choice.dpi, announced_dpi) };
    // 전제: 이 창의 시스템 배율이 재정의와 다르다. 같으면 아래 단언은 재정의가 없어도 참이다.
    REQUIRE(probe.dpi != choice.dpi);
    REQUIRE(probe.before_show.right - probe.before_show.left == MulDiv(config.initial_width, static_cast<int>(choice.dpi), 96));
    REQUIRE(probe.before_show.bottom - probe.before_show.top == MulDiv(config.initial_height, static_cast<int>(choice.dpi), 96));

    // 배율 변경 알림은 크기도 배율도 바꾸지 않는다.
    REQUIRE(probe.bounds_after_dpi_change.has_value());
    REQUIRE(EqualRect(&*probe.bounds_after_dpi_change, &probe.before_show));
    REQUIRE(probe.scale_after_dpi_change.has_value());
    REQUIRE(*probe.scale_after_dpi_change == static_cast<float>(choice.dpi) / 96.0f);
}

TEST_CASE("Restoring physical bounds checks logical minimums at the overridden scale", "[win32][window][scale-override][desktop]")
{
    const MONITORINFO monitor { test_monitor() };
    const scale_override_choice choice { choose_scale_override() };
    luil::win32::window_config config {};
    // 물리친 배치는 이 자리로 물러선다. 배율을 잰 주 모니터에 뜨도록 자리를 정해 둔다.
    config.initial_position = luil::win32::window_position { monitor.rcWork.left + 80, monitor.rcWork.top + 80 };
    config.minimum_client_width = 300;
    config.minimum_client_height = 200;
    config.initial_width = 400;
    config.initial_height = 300;
    config.scale_override = choice.scale;
    // 최소 폭의 물리 픽셀은 재정의한 배율로 센다 (1.5면 450). 경계의 양쪽을 본다 — 시스템 배율로 세는 창은
    // 그 배율이 더 작으면 한 픽셀 모자란 폭을 받아들이고, 더 크면 꼭 맞는 폭을 물리친다.
    const int minimum_width { MulDiv(config.minimum_client_width, static_cast<int>(choice.dpi), 96) };
    luil::window_placement saved { saved_test_placement(monitor) };
    saved.width = minimum_width - 1;
    saved.height = 360;
    config.initial_placement = saved;
    const auto rejected { run_placement_probe(config, false, choice.dpi) };
    // 전제: 이 창의 시스템 배율이 재정의와 다르다. 같으면 두 배율의 최소 크기가 같아 아래 단언이 아무것도 가르지 못한다.
    REQUIRE(rejected.dpi != choice.dpi);
    REQUIRE(rejected.before_show.right - rejected.before_show.left == MulDiv(config.initial_width, static_cast<int>(choice.dpi), 96));
    REQUIRE(rejected.before_show.bottom - rejected.before_show.top == MulDiv(config.initial_height, static_cast<int>(choice.dpi), 96));

    saved.width = minimum_width;
    config.initial_placement = saved;
    const auto restored { run_placement_probe(config, false, choice.dpi) };
    REQUIRE(restored.dpi != choice.dpi);
    REQUIRE(restored.before_show.right - restored.before_show.left == saved.width);
    REQUIRE(restored.before_show.bottom - restored.before_show.top == saved.height);
}

TEST_CASE("A first run without a saved placement reports where the window landed", "[win32][window][desktop]")
{
    // 저장한 배치가 없어도 첫 표시 직후 실제 배치를 한 번 알린다. 닫힘이 알리는 것을 기다리지 않는다.
    const MONITORINFO monitor { test_monitor() };
    luil::win32::window_config config {};
    config.initial_position = luil::win32::window_position { monitor.rcWork.left + 120, monitor.rcWork.top + 90 };
    config.initial_width = 700;
    config.initial_height = 500;
    const placement_probe probe { run_placement_probe(config) };
    REQUIRE(probe.reported_before_close.has_value());
    REQUIRE(probe.reported_before_close->width == MulDiv(config.initial_width, static_cast<int>(probe.dpi), 96));
    REQUIRE(probe.reported_before_close->height == MulDiv(config.initial_height, static_cast<int>(probe.dpi), 96));
    REQUIRE(probe.reported_before_close->maximized == false);
}

TEST_CASE("The first window without a saved placement is fitted into the work area", "[win32][window][first-fit][desktop]")
{
    const MONITORINFO monitor { test_monitor() };
    const RECT& work { monitor.rcWork };

    // 어느 모니터에서도 작업 영역을 넘는 크기다. 자리를 OS에 맡긴 창은 작업 영역에 꼭 맞는다.
    luil::win32::window_config oversized {};
    oversized.initial_width = 20000;
    oversized.initial_height = 20000;
    const placement_probe fitted { run_placement_probe(oversized) };
    CHECK(fitted.before_show.left == work.left);
    CHECK(fitted.before_show.top == work.top);
    CHECK(fitted.before_show.right == work.right);
    CHECK(fitted.before_show.bottom == work.bottom);
    REQUIRE(fitted.reported_before_close.has_value());
    CHECK(fitted.reported_before_close->width == work.right - work.left);
    CHECK(fitted.reported_before_close->height == work.bottom - work.top);

    // 크기는 작업 영역 안이지만 정한 자리에서는 오른쪽·아래가 넘치는 창이다. 크기를 두고 자리만 안으로 민다.
    //  - 창의 대부분이 이 모니터에 놓이는 자리를 고른다. 옆 모니터에 더 많이 걸치면 그 모니터의 작업 영역으로 민다.
    luil::win32::window_config corner {};
    corner.initial_position = luil::win32::window_position { work.right - 400, work.bottom - 300 };
    corner.initial_width = 500;
    corner.initial_height = 340;
    const placement_probe pushed { run_placement_probe(corner) };
    CHECK(pushed.before_show.right == work.right);
    CHECK(pushed.before_show.bottom == work.bottom);
    CHECK(pushed.before_show.right - pushed.before_show.left == MulDiv(corner.initial_width, static_cast<int>(pushed.dpi), 96));
    CHECK(pushed.before_show.bottom - pushed.before_show.top == MulDiv(corner.initial_height, static_cast<int>(pushed.dpi), 96));
}

TEST_CASE("A secondary window without a saved placement is fitted into the work area", "[win32][window][first-fit][desktop]")
{
    const MONITORINFO monitor { test_monitor() };
    const RECT& work { monitor.rcWork };
    const auto tree { std::make_shared<const luil::ui_tree>(std::make_unique<luil::root_element>()) };
    auto frame { std::make_shared<luil::ui_frame>() };
    // 어느 모니터에서도 작업 영역을 넘는 크기다.
    luil::ui_window oversized { .id = u8"oversized", .width = 20000, .height = 20000 };
    oversized.caption.title = u8"oversized window";
    oversized.tree = tree;
    luil::ui_window anchored { .id = u8"anchored", .width = 20000, .height = 200 };
    anchored.caption.title = u8"wide anchored window";
    anchored.screen_anchor = luil::window_screen_anchor { .screen = { work.left + 300, work.top + 200 } };
    anchored.tree = tree;
    // 최소 폭이 작업 영역보다 크면 그 폭을 지킨다.
    //  - OS가 허락하는 창의 가장 큰 폭은 화면보다 조금 넓을 뿐이라 조금만 넘긴다.
    const int system_dpi { static_cast<int>(choose_scale_override().system_dpi) };
    const int rigid_width { MulDiv(static_cast<int>(work.right - work.left) + 8, 96, system_dpi) };
    luil::ui_window rigid { .id = u8"rigid", .width = 20000, .height = 20000, .minimum_width = static_cast<float>(rigid_width), .minimum_height = 120 };
    rigid.caption.title = u8"rigid window";
    rigid.tree = tree;
    // 저장 배치는 다듬지 않는다.
    luil::ui_window saved { .id = u8"saved", .width = 300, .height = 200 };
    saved.caption.title = u8"saved window";
    saved.initial_placement = luil::window_placement { work.left + 200, work.top + 100, work.right - work.left, work.bottom - work.top };
    saved.tree = tree;
    frame->windows = { oversized, anchored, rigid, saved };

    live_placement_delegate probe {};
    probe.exercise = [&](luil::app_host&) {
        const auto bounds_of = [](const wchar_t* const title) {
            const HWND window { FindWindowW(L"Luil.Test.LivePlacement.Secondary", title) };
            REQUIRE(window != nullptr);
            return std::pair { window, actual_bounds(window) };
        };
        const auto [filled, filled_bounds] { bounds_of(L"oversized window") };
        MONITORINFO shown_on {};
        shown_on.cbSize = sizeof(shown_on);
        REQUIRE(GetMonitorInfoW(MonitorFromWindow(filled, MONITOR_DEFAULTTONEAREST), &shown_on));
        const RECT expected { luil::win32::maximized_window_bounds(shown_on) };
        CHECK(EqualRect(&filled_bounds, &expected) != FALSE);

        const auto [wide, wide_bounds] { bounds_of(L"wide anchored window") };
        const RECT available { luil::win32::maximized_window_bounds(monitor) };
        CHECK(wide_bounds.left == available.left);
        CHECK(wide_bounds.right == available.right);
        CHECK(wide_bounds.top == work.top + 200);
        CHECK(wide_bounds.bottom - wide_bounds.top == MulDiv(200, static_cast<int>(GetDpiForWindow(wide)), 96));

        const auto [stiff, stiff_bounds] { bounds_of(L"rigid window") };
        CHECK(stiff_bounds.left == expected.left);
        CHECK(stiff_bounds.top == expected.top);
        CHECK(stiff_bounds.right - stiff_bounds.left == MulDiv(rigid_width, static_cast<int>(GetDpiForWindow(stiff)), 96));
        CHECK(stiff_bounds.right > expected.right);
        CHECK(stiff_bounds.bottom == expected.bottom);

        const RECT kept { bounds_of(L"saved window").second };
        CHECK(kept.right - kept.left == work.right - work.left);
        CHECK(kept.bottom - kept.top == work.bottom - work.top);
        CHECK(kept.left > work.left);
    };
    probe.run(saved_test_placement(monitor), frame);
}

TEST_CASE("A minimum size beyond the work area wins over the first fit", "[win32][window][first-fit][desktop]")
{
    const MONITORINFO monitor { test_monitor() };
    const RECT& work { monitor.rcWork };

    // 논리 픽셀로 작업 영역의 물리 픽셀보다 크게 적어 어느 배율에서도 넘친다. 시작 크기는 최소 크기와 같다.
    luil::win32::window_config cramped {};
    cramped.minimum_client_width = work.right - work.left + 100;
    cramped.minimum_client_height = work.bottom - work.top + 100;
    cramped.initial_width = cramped.minimum_client_width;
    cramped.initial_height = cramped.minimum_client_height;
    const placement_probe probe { run_placement_probe(cramped) };
    // 최소 크기가 남고 넘치는 쪽은 오른쪽·아래다. 캡션이 있는 왼쪽 위는 작업 영역에 맞는다.
    CHECK(probe.before_show.left == work.left);
    CHECK(probe.before_show.top == work.top);
    CHECK(probe.before_show.right - probe.before_show.left == MulDiv(cramped.minimum_client_width, static_cast<int>(probe.dpi), 96));
    CHECK(probe.before_show.bottom - probe.before_show.top == MulDiv(cramped.minimum_client_height, static_cast<int>(probe.dpi), 96));
}

TEST_CASE("A first window asked for less than its minimum size opens at that minimum inside the work area", "[win32][window][first-fit][desktop]")
{
    const MONITORINFO monitor { test_monitor() };
    const RECT& work { monitor.rcWork };

    // 청한 크기로 자리를 정하면, 뒤에 OS가 최소 크기까지 늘리면서 오른쪽·아래가 화면 밖으로 나간다.
    luil::win32::window_config undersized {};
    undersized.initial_position = luil::win32::window_position { work.right - 400, work.bottom - 300 };
    undersized.initial_width = 300;
    undersized.initial_height = 200;
    undersized.minimum_client_width = 500;
    undersized.minimum_client_height = 340;
    const placement_probe grown { run_placement_probe(undersized) };
    CHECK(grown.before_show.right == work.right);
    CHECK(grown.before_show.bottom == work.bottom);
    CHECK(grown.before_show.right - grown.before_show.left == MulDiv(undersized.minimum_client_width, static_cast<int>(grown.dpi), 96));
    CHECK(grown.before_show.bottom - grown.before_show.top == MulDiv(undersized.minimum_client_height, static_cast<int>(grown.dpi), 96));

    // 최소 크기가 작업 영역보다 크면 넘치되 캡션이 있는 왼쪽 위는 작업 영역에 맞는다.
    luil::win32::window_config cramped { undersized };
    cramped.minimum_client_width = work.right - work.left + 100;
    cramped.minimum_client_height = work.bottom - work.top + 100;
    const placement_probe spilled { run_placement_probe(cramped) };
    CHECK(spilled.before_show.left == work.left);
    CHECK(spilled.before_show.top == work.top);
    CHECK(spilled.before_show.right - spilled.before_show.left == MulDiv(cramped.minimum_client_width, static_cast<int>(spilled.dpi), 96));
    CHECK(spilled.before_show.bottom - spilled.before_show.top == MulDiv(cramped.minimum_client_height, static_cast<int>(spilled.dpi), 96));
}

TEST_CASE("A secondary window asked for less than its minimum size opens at that minimum inside the work area", "[win32][window][first-fit][desktop]")
{
    const MONITORINFO monitor { test_monitor() };
    const RECT available { luil::win32::maximized_window_bounds(monitor) };
    // 보조 창을 만드는 동안에는 OS도 최소 크기까지 늘리지 않는다.
    luil::ui_window undersized { .id = u8"small", .width = 300, .height = 200, .minimum_width = 500, .minimum_height = 340 };
    undersized.caption.title = u8"small window";
    undersized.screen_anchor = luil::window_screen_anchor { .screen = { available.right - 400, available.bottom - 300 } };
    undersized.tree = std::make_shared<const luil::ui_tree>(std::make_unique<luil::root_element>());
    auto frame { std::make_shared<luil::ui_frame>() };
    frame->windows = { undersized };

    live_placement_delegate probe {};
    probe.exercise = [&](luil::app_host&) {
        const HWND window { FindWindowW(L"Luil.Test.LivePlacement.Secondary", L"small window") };
        REQUIRE(window != nullptr);
        const RECT bounds { actual_bounds(window) };
        const int dpi { static_cast<int>(GetDpiForWindow(window)) };
        CHECK(bounds.right == available.right);
        CHECK(bounds.bottom == available.bottom);
        CHECK(bounds.right - bounds.left == MulDiv(500, dpi, 96));
        CHECK(bounds.bottom - bounds.top == MulDiv(340, dpi, 96));
    };
    probe.run(saved_test_placement(monitor), frame);
}

namespace {
    // 활성으로 띄우지 않는 표시 명령마다 이 실행 파일을 다시 띄워 그 이름의 숨은 시험을 돌린다. 시작 정보는 프로세스마다 하나다.
    void run_with_inactive_startup(const std::wstring_view probe)
    {
        wchar_t executable[32768] {};
        REQUIRE(GetModuleFileNameW(nullptr, executable, 32768) > 0);
        for (const int show : { SW_SHOWNOACTIVATE, SW_SHOWMINNOACTIVE, SW_HIDE })
        {
            std::wstring command { L"\"" };
            command += executable;
            command += L"\" \"";
            command += probe;
            command += L"\" --reporter compact";
            STARTUPINFOW startup {};
            startup.cb = sizeof(startup);
            startup.dwFlags = STARTF_USESHOWWINDOW;
            startup.wShowWindow = static_cast<WORD>(show);
            PROCESS_INFORMATION process {};
            REQUIRE(CreateProcessW(executable, command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process) != FALSE);
            CloseHandle(process.hThread);
            const DWORD waited { WaitForSingleObject(process.hProcess, 30000) };
            // 멈춘 자식을 남기면 실행 파일을 쥐고 창을 띄운 채 뒤의 시험과 빌드를 흔든다.
            if (waited != WAIT_OBJECT_0)
            {
                TerminateProcess(process.hProcess, 1);
                WaitForSingleObject(process.hProcess, 5000);
            }
            DWORD exit_code { 1 };
            GetExitCodeProcess(process.hProcess, &exit_code);
            CloseHandle(process.hProcess);
            INFO("startup show command: " << show);
            CHECK(waited == WAIT_OBJECT_0);
            CHECK(exit_code == 0);
        }
    }

    // 위의 함수가 띄운 프로세스의 시작 정보다. 그 밖의 실행에서는 시험을 건너뛴다.
    [[nodiscard]] STARTUPINFOW require_inactive_startup()
    {
        STARTUPINFOW startup {};
        startup.cb = sizeof(startup);
        GetStartupInfoW(&startup);
        if ((startup.dwFlags & STARTF_USESHOWWINDOW) == 0 || (startup.wShowWindow != SW_SHOWNOACTIVATE && startup.wShowWindow != SW_SHOWMINNOACTIVE && startup.wShowWindow != SW_HIDE))
            SKIP("This probe runs in the inactive startup policy subprocess.");
        return startup;
    }
}

TEST_CASE("Initial placement respects inactive startup policies", "[win32][window][desktop]")
{
    run_with_inactive_startup(L"Initial placement startup probe");
}

TEST_CASE("Every main window of a process follows the startup show command", "[win32][window][desktop]")
{
    run_with_inactive_startup(L"Repeated main window startup probe");
}

TEST_CASE("Repeated main window startup probe", "[.][win32][window]")
{
    const STARTUPINFOW startup { require_inactive_startup() };
    // 초기 배치가 없는 창이다. OS가 시작 정보를 스스로 적용하는 것은 프로세스의 첫 창뿐이다.
    for (const int opened : { 1, 2 })
    {
        const placement_probe probe { run_placement_probe({}) };
        CAPTURE(opened);
        CHECK(probe.activated == false);
        CHECK(probe.shown == (startup.wShowWindow != SW_HIDE));
    }
}

TEST_CASE("Initial placement startup probe", "[.][win32][window]")
{
    const STARTUPINFOW startup { require_inactive_startup() };
    const MONITORINFO monitor { test_monitor() };
    for (const bool maximized : { false, true })
    {
        luil::win32::window_config config {};
        config.initial_placement = saved_test_placement(monitor);
        config.initial_placement->maximized = maximized;
        const placement_probe probe { run_placement_probe(config) };
        INFO("maximized: " << maximized << ", activated before start: " << probe.activated_before_start);
        REQUIRE(probe.maximized == maximized);
        REQUIRE(probe.activated == false);
        REQUIRE(probe.shown == (startup.wShowWindow != SW_HIDE));
        if (startup.wShowWindow == SW_SHOWNOACTIVATE)
            REQUIRE(EqualRect(&probe.before_show, &probe.first_show));
    }
}

TEST_CASE("A fullscreen window has no non-client area at all", "[win32][window]")
{
    // 순수 판정은 window_mode_tests가 잰다.
    // 여기서 재는 것은 **창을 든 경로**다: 화면 좌표를 창 좌표로 옮기고, 답을 Win32
    // `HT*`로 옮기고, 전체 화면이면 DWM에게 묻지도 않는 그 자리다.
    const HWND window { create_hit_test_window() };
    REQUIRE(window != nullptr);

    // 통상 창의 모서리와 캡션은 살아 있다.
    REQUIRE(hit_test_at(window, luil::window_display_mode::normal, 1, 1) == HTTOPLEFT);
    REQUIRE(hit_test_at(window, luil::window_display_mode::normal, 300, 10) == HTCAPTION);

    // 전체 화면에서는 같은 자리가 전부 client다.
    // 가장자리가 남으면 화면 끝을 노려 누르다 창 크기가 바뀌고, 캡션 띠가 남으면
    // 끌기 한 번에 전체 화면이 통째로 딸려 나온다.
    REQUIRE(hit_test_at(window, luil::window_display_mode::fullscreen, 1, 1) == HTCLIENT);
    REQUIRE(hit_test_at(window, luil::window_display_mode::fullscreen, 10, 10) == HTCLIENT);
    REQUIRE(hit_test_at(window, luil::window_display_mode::fullscreen, 300, 10) == HTCLIENT);
    REQUIRE(hit_test_at(window, luil::window_display_mode::fullscreen, 980, 10) == HTCLIENT);
    REQUIRE(hit_test_at(window, luil::window_display_mode::fullscreen, 500, 400) == HTCLIENT);

    DestroyWindow(window);
}

TEST_CASE("The window hit test reads the caption band from the published tree", "[win32][window]")
{
    // 앱이 캡션을 창 아래에 세운 tree다. 판정은 그 tree가 그린 자리를 본다.
    const HWND window { create_hit_test_window() };
    REQUIRE(window != nullptr);
    RECT bounds {};
    GetWindowRect(window, &bounds);
    const float width { static_cast<float>(bounds.right - bounds.left) };
    const float height { static_cast<float>(bounds.bottom - bounds.top) };

    auto root { std::make_unique<luil::root_element>() };
    root->arrange({ { 0.0f, 0.0f, width, height }, 1.0f });
    auto caption { std::make_unique<luil::caption_element>(luil::caption_config {}) };
    caption->arrange({ { 0.0f, height - 36.0f, width, 0.0f }, 1.0f });
    root->add(std::move(caption));
    const luil::ui_tree tree { std::move(root) };

    const int bottom_row { static_cast<int>(height) - 20 };
    REQUIRE(hit_test_at(window, luil::window_display_mode::normal, 300, bottom_row, &tree) == HTCAPTION);
    REQUIRE(hit_test_at(window, luil::window_display_mode::normal, static_cast<int>(width) - 20, bottom_row, &tree) == HTCLOSE);
    REQUIRE(hit_test_at(window, luil::window_display_mode::normal, 300, 10, &tree) == HTCLIENT);
    // tree가 없으면 예전처럼 맨 위가 캡션이다.
    REQUIRE(hit_test_at(window, luil::window_display_mode::normal, 300, 10) == HTCAPTION);

    DestroyWindow(window);
}

namespace {
    // 부르는 thread의 COM apartment다. 초기화하지 않은 thread는 빈 값이다 (다른 thread가 세운 MTA에 얹혀 있어도 그렇다).
    [[nodiscard]] std::optional<APTTYPE> own_apartment()
    {
        APTTYPE type { APTTYPE_CURRENT };
        APTTYPEQUALIFIER qualifier { APTTYPEQUALIFIER_NONE };
        if (FAILED(CoGetApartmentType(&type, &qualifier)) || qualifier == APTTYPEQUALIFIER_IMPLICIT_MTA)
            return std::nullopt;
        return type;
    }

    class apartment_delegate final : public luil::win32::window_delegate
    {
    public:
        std::optional<APTTYPE> apartment {};

        void on_started(luil::app_host& host) override
        {
            apartment = own_apartment();
            host.post_ui_command(luil::ui_command::application_exit);
        }
    };

    struct apartment_run
    {
        int code { -1 };
        std::optional<APTTYPE> inside {};
        std::optional<APTTYPE> after {};
        std::wstring box {};
    };

    // 새 thread에서 `prepare`를 부르고 창 하나를 띄웠다 닫는다. 시험 thread의 COM 상태에 기대지 않는다.
    [[nodiscard]] apartment_run run_in_new_thread(const std::function<void()>& prepare)
    {
        apartment_run seen {};
        const luil::win32::scoped_error_box box { [&seen](HWND, const std::wstring& text, const std::wstring&) { seen.box = text; } };
        const auto body = [&] {
            prepare();
            close_origin_driver driver {};
            apartment_delegate delegate {};
            luil::win32::window_config config {};
            config.class_name = L"Luil.Test.Apartment";
            config.renderer = luil::renderer_mode::cpu;
            seen.code = luil::win32::run_application_window(config, { &driver, nullptr, &delegate });
            seen.inside = delegate.apartment;
            seen.after = own_apartment();
            // `prepare`가 세운 MTA를 거둔다. 남기면 다른 시험의 thread가 거기에 얹힌다.
            if (seen.after.has_value())
                CoUninitialize();
        };
        std::thread { body }.join();
        return seen;
    }
}

TEST_CASE("The window sets up its own COM apartment and releases it", "[win32][window][com][desktop]")
{
    const apartment_run seen { run_in_new_thread([] {}) };
    REQUIRE(seen.code == 0);
    REQUIRE(seen.inside.has_value());
    REQUIRE((*seen.inside == APTTYPE_STA || *seen.inside == APTTYPE_MAINSTA));
    REQUIRE_FALSE(seen.after.has_value());
    REQUIRE(seen.box.empty());
}

TEST_CASE("The window leaves an apartment that the app set up standing", "[win32][window][com][desktop]")
{
    std::optional<luil::win32::com_sta_scope> held {};
    std::optional<APTTYPE> after_release {};
    const auto body = [&] {
        held.emplace();
        close_origin_driver driver {};
        apartment_delegate delegate {};
        luil::win32::window_config config {};
        config.class_name = L"Luil.Test.Apartment";
        config.renderer = luil::renderer_mode::cpu;
        CHECK(luil::win32::run_application_window(config, { &driver, nullptr, &delegate }) == 0);
        CHECK(own_apartment().has_value());
        held.reset();
        after_release = own_apartment();
    };
    std::thread { body }.join();
    REQUIRE_FALSE(after_release.has_value());
}

TEST_CASE("A multithreaded apartment stops the window from starting and says why", "[win32][window][com]")
{
    const apartment_run seen { run_in_new_thread([] { static_cast<void>(CoInitializeEx(nullptr, COINIT_MULTITHREADED)); }) };
    REQUIRE(seen.code == 1);
    // 창을 세우기 전에 멈춘다.
    REQUIRE_FALSE(seen.inside.has_value());
    REQUIRE(seen.box.find(L"single-threaded apartment") != std::wstring::npos);
    // 앱이 세운 MTA는 건드리지 않는다.
    REQUIRE(seen.after == APTTYPE_MTA);
}

TEST_CASE("A failed renderer leaves no window behind", "[win32][window]")
{
    // RegisterDragDrop이 실제로 서려면 STA와 OLE가 있어야 한다.
    // 그래야 실패 경로가 등록 해제까지 도는지가 껍데기 없이 검증된다.
    const luil::win32::com_sta_scope com {};
    REQUIRE(com.succeeded());

    luil::win32::window_config config { make_test_config() };
    config.renderer = luil::renderer_mode::direct3d;
    config.simulate_direct3d_failure = true;

    // 창은 만들어지고 renderer만 실패한다 — 정리를 빠뜨리면 여기서 창이 샌다.
    REQUIRE(luil::win32::run_application_window(config, {}) == direct3d_unavailable_exit_code);
    drain_quit_message();
    REQUIRE(windows_of_class(test_class_name) == 0);
}

TEST_CASE("A renderer that cannot start tells the user before the process ends", "[win32][window][startup-error]")
{
    const luil::win32::com_sta_scope com {};
    REQUIRE(com.succeeded());

    int boxes { 0 };
    bool quit_pending { false };
    std::wstring shown {};
    std::wstring shown_title {};
    const auto record = [&](HWND, const std::wstring& text, const std::wstring& title) {
        ++boxes;
        shown = text;
        shown_title = title;
        // 창 파괴가 남긴 WM_QUIT이 있으면 실제 상자는 뜨자마자 닫힌다.
        MSG message {};
        quit_pending = PeekMessageW(&message, nullptr, WM_QUIT, WM_QUIT, PM_NOREMOVE) != FALSE;
    };
    const luil::win32::scoped_error_box box { record };

    luil::win32::window_config config { make_test_config() };
    config.smoke_test = false;
    config.renderer = luil::renderer_mode::direct3d;
    config.simulate_direct3d_failure = true;
    config.startup_error = { u8"startup title", u8"startup preface" };
    REQUIRE(luil::win32::run_application_window(config, {}) == 1);
    drain_quit_message();

    REQUIRE(boxes == 1);
    REQUIRE_FALSE(quit_pending);
    REQUIRE(shown_title == L"startup title");
    REQUIRE(shown.starts_with(L"startup preface\n\n"));
    REQUIRE(windows_of_class(test_class_name) == 0);
}

TEST_CASE("A window can be created again after a failed attempt", "[win32][window]")
{
    const luil::win32::com_sta_scope com {};
    REQUIRE(com.succeeded());

    // 먼저 renderer를 실패시킨다.
    luil::win32::window_config failing { make_test_config() };
    failing.renderer = luil::renderer_mode::direct3d;
    failing.simulate_direct3d_failure = true;
    REQUIRE(luil::win32::run_application_window(failing, {}) == direct3d_unavailable_exit_code);
    drain_quit_message();

    // 같은 이름으로 다시 만든다.
    // 클래스 등록은 남아 있어도 되지만(ERROR_CLASS_ALREADY_EXISTS를 받아들인다)
    // 창이 남아 있으면 안 된다.
    luil::win32::window_config working { make_test_config() };
    working.renderer = luil::renderer_mode::cpu;
    REQUIRE(luil::win32::run_application_window(working, {}) == 0);
    // smoke는 한 frame만 그리고 돌아오므로 이 창을 거두는 것은 소멸자의 안전망이다.
    drain_quit_message();
    REQUIRE(windows_of_class(test_class_name) == 0);
}

TEST_CASE("The first metrics carry the system setting for reduced motion", "[win32][window][motion][desktop]")
{
    // 설정 앱의 "애니메이션 효과"를 끄면 클라이언트 영역 애니메이션이 꺼진다. 읽지 못하면 움직임을 둔다.
    BOOL animation { TRUE };
    const bool expected { SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animation, 0) != FALSE && animation == FALSE };
    luil::win32::window_config config {};
    const placement_probe probe { run_placement_probe(config) };
    REQUIRE(probe.first_metrics.has_value());
    REQUIRE(probe.first_metrics->reduce_motion == expected);
}

TEST_CASE("A settings change that leaves reduced motion alone sends no new metrics", "[win32][window][motion][desktop]")
{
    luil::win32::window_config config {};
    const placement_probe probe { run_placement_probe(config, true) };
    REQUIRE(probe.metrics_calls_during_setting_change.has_value());
    REQUIRE(*probe.metrics_calls_during_setting_change == 0);
}

namespace {
    constexpr const wchar_t* instance_class_name { L"Luil.Test.InstanceArguments" };

    BOOL CALLBACK find_instance_window(const HWND window, const LPARAM parameter)
    {
        wchar_t name[class_name_capacity] {};
        if (GetClassNameW(window, name, class_name_capacity) > 0 && std::wcscmp(name, instance_class_name) == 0)
        {
            *reinterpret_cast<HWND*>(parameter) = window;
            return FALSE;
        }
        return TRUE;
    }

    [[nodiscard]] std::u8string instance_test_name(const std::string_view purpose)
    {
        static int counter { 0 };
        const std::string text { "luil-tests-window-" + std::string { purpose } + "-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(++counter) };
        return std::u8string { text.begin(), text.end() };
    }

    // 둘째가 보낼 것이다.
    struct instance_plan
    {
        std::vector<std::u8string> arguments { u8"a.txt", u8"b c" };
        std::chrono::milliseconds timeout { 3000 };
        bool activate { false };
        // 주 창이 숨을 때까지 기다렸다가 보낸다 (`ui_frame::main_hidden`).
        bool wait_until_hidden { false };
    };

    // 한 번의 실행에서 본 것이다. 보낸 thread와 창 thread가 나눠 쓰므로 실행이 끝나고 thread를 거둔 뒤에 읽는다.
    struct instance_probe
    {
        DWORD ui_thread { 0 };
        DWORD sender_thread { 0 };
        std::vector<DWORD> callback_threads {};
        std::vector<luil::instance_arguments> received {};
        luil::platform_result sent {};
        bool sent_returned { false };
        bool hidden_after_send { false };
    };

    class instance_delegate final : public luil::win32::window_delegate
    {
    public:
        enum class reply
        {
            accept,
            reject,
            throw_exception,
        };

        instance_delegate(instance_probe& probe, const luil::single_instance& second, instance_plan plan, const reply answer)
            : probe_ { probe }
            , second_ { second }
            , plan_ { std::move(plan) }
            , answer_ { answer }
        {
        }

        instance_delegate(const instance_delegate&) = delete;
        instance_delegate& operator=(const instance_delegate&) = delete;

        ~instance_delegate()
        {
            join();
        }

        void join()
        {
            if (sender_.joinable())
                sender_.join();
        }

        void on_started(luil::app_host&) override
        {
            probe_.ui_thread = GetCurrentThreadId();
            EnumThreadWindows(GetCurrentThreadId(), &find_instance_window, reinterpret_cast<LPARAM>(&window_));
            if (window_ == nullptr)
                return;
            // 창이 아직 보이지 않고 메시지 루프도 돌기 전이다. 보내는 쪽은 다른 thread에서 표식이 서기를 기다린다.
            sender_ = std::thread { [this] { send(); } };
        }

        [[nodiscard]] bool on_instance_arguments(luil::app_host&, const luil::instance_arguments& arguments) override
        {
            probe_.callback_threads.push_back(GetCurrentThreadId());
            probe_.received.push_back(arguments);
            if (answer_ == reply::throw_exception)
                throw std::runtime_error { "The delegate fails on purpose." };
            return answer_ == reply::accept;
        }

    private:
        void wait_until_visible(const bool visible) const
        {
            const auto deadline { std::chrono::steady_clock::now() + std::chrono::seconds { 3 } };
            while ((IsWindowVisible(window_) != FALSE) != visible && std::chrono::steady_clock::now() < deadline)
                std::this_thread::sleep_for(std::chrono::milliseconds { 5 });
        }

        void send()
        {
            probe_.sender_thread = GetCurrentThreadId();
            if (plan_.wait_until_hidden)
            {
                // 첫 표시 뒤에 첫 frame이 와서 숨긴다. 보이고 나서 숨는 순서를 기다린다.
                wait_until_visible(true);
                wait_until_visible(false);
            }
            luil::instance_send_options options {};
            options.timeout = plan_.timeout;
            options.activate = plan_.activate;
            probe_.sent = second_.send_to_primary(plan_.arguments, options);
            probe_.sent_returned = true;
            probe_.hidden_after_send = IsWindowVisible(window_) == FALSE;
            PostMessageW(window_, WM_CLOSE, 0, 0);
        }

        instance_probe& probe_;
        const luil::single_instance& second_;
        instance_plan plan_;
        reply answer_;
        HWND window_ { nullptr };
        std::thread sender_ {};
    };

    // 창을 띄우고 delegate의 `on_started`가 띄운 thread가 닫을 때까지 돈다. 반환값은 창의 종료 코드다.
    [[nodiscard]] int run_instance_window(placement_driver& driver, instance_delegate& delegate, const luil::single_instance* const instance, const bool lower_integrity = false)
    {
        luil::win32::enable_per_monitor_dpi_awareness();
        const luil::win32::com_sta_scope com {};
        // 이 thread가 메시지를 본 지 5초가 넘었으면 OS가 "응답 없음"으로 본다. 앞선 테스트가 창을 한 번 띄운 뒤 창 없는
        // 테스트가 오래 이어지면 그렇게 되고, 그때 둘째의 `SendMessageTimeout(SMTO_ABORTIFHUNG)`은 기다리지 않고 바로
        // 실패한다. 실제 앱은 메시지 루프 안에 있어 이 상태가 아니다. 한 번 들여다봐 시계를 되돌린다.
        MSG pending {};
        static_cast<void>(PeekMessageW(&pending, nullptr, 0, 0, PM_NOREMOVE));
        luil::win32::window_config config {};
        config.class_name = instance_class_name;
        config.caption.title = u8"instance arguments";
        config.renderer = luil::renderer_mode::cpu;
        const int result { luil::win32::run_application_window(config, { &driver, nullptr, &delegate, instance, lower_integrity }) };
        drain_quit_message();
        delegate.join();
        return result;
    }
}

TEST_CASE("A second instance reaches the delegate on the window thread and the mark goes with the window", "[win32][window][instance][desktop]")
{
    const std::u8string name { instance_test_name("deliver") };
    const luil::single_instance first { name };
    const luil::single_instance second { name };
    REQUIRE(first.primary());
    REQUIRE(second.primary() == false);

    instance_probe probe {};
    placement_driver driver {};
    instance_delegate delegate { probe, second, instance_plan {}, instance_delegate::reply::accept };
    REQUIRE(run_instance_window(driver, delegate, &first) == 0);

    REQUIRE(probe.sent_returned);
    REQUIRE(probe.sent.ok());
    REQUIRE(probe.received.size() == 1);
    REQUIRE(probe.received.front().arguments == std::vector<std::u8string> { u8"a.txt", u8"b c" });
    REQUIRE(probe.received.front().working_directory == std::filesystem::current_path().u8string());
    // 콜백은 창을 만든 thread에서 불리고, 보낸 thread와는 다르다.
    REQUIRE(probe.callback_threads.size() == 1);
    REQUIRE(probe.callback_threads.front() == probe.ui_thread);
    REQUIRE(probe.callback_threads.front() != probe.sender_thread);

    // 창이 닫히면 표식도 없다.
    REQUIRE(second.send_to_primary(std::vector<std::u8string> { u8"late" }, luil::instance_send_options { std::chrono::milliseconds { 50 }, false }).status == luil::platform_status::not_found);
}

TEST_CASE("The delegate's answer decides what the second instance sees", "[win32][window][instance][desktop]")
{
    for (const instance_delegate::reply answer : { instance_delegate::reply::reject, instance_delegate::reply::throw_exception })
    {
        const std::u8string name { instance_test_name("answer") };
        const luil::single_instance first { name };
        const luil::single_instance second { name };

        instance_probe probe {};
        placement_driver driver {};
        instance_delegate delegate { probe, second, instance_plan {}, answer };
        REQUIRE(run_instance_window(driver, delegate, &first) == 0);

        // 받기는 했으나 앱이 받지 않았다. 던진 예외도 같다 (프로시저 밖으로 새지 않는다).
        REQUIRE(probe.sent_returned);
        REQUIRE(probe.sent.status == luil::platform_status::failed);
        REQUIRE(probe.received.size() == 1);
    }
}

TEST_CASE("A window whose environment names no first instance carries no mark", "[win32][window][instance][desktop]")
{
    const std::u8string name { instance_test_name("nomark") };
    const luil::single_instance first { name };
    const luil::single_instance second { name };
    instance_plan plan {};
    plan.timeout = std::chrono::milliseconds { 300 };

    // 환경에 단일 인스턴스를 달지 않았다.
    {
        instance_probe probe {};
        placement_driver driver {};
        instance_delegate delegate { probe, second, plan, instance_delegate::reply::accept };
        REQUIRE(run_instance_window(driver, delegate, nullptr) == 0);
        REQUIRE(probe.sent_returned);
        REQUIRE(probe.sent.status == luil::platform_status::not_found);
        REQUIRE(probe.received.empty());
    }
    // 둘째 객체를 달았다. 첫째가 아니면 표식을 걸지 않는다.
    {
        instance_probe probe {};
        placement_driver driver {};
        instance_delegate delegate { probe, second, plan, instance_delegate::reply::accept };
        REQUIRE(run_instance_window(driver, delegate, &second) == 0);
        REQUIRE(probe.sent_returned);
        REQUIRE(probe.sent.status == luil::platform_status::not_found);
        REQUIRE(probe.received.empty());
    }
}

TEST_CASE("A hidden main window stays hidden after a second instance asks to bring it forward", "[win32][window][instance][desktop]")
{
    const std::u8string name { instance_test_name("hidden") };
    const luil::single_instance first { name };
    const luil::single_instance second { name };

    instance_probe probe {};
    placement_driver driver {};
    driver.main_hidden = true;
    instance_plan plan {};
    // 숨은 창은 앞으로 세우지 않으므로 앞 창을 가져가지 않는다.
    plan.activate = true;
    plan.wait_until_hidden = true;
    instance_delegate delegate { probe, second, plan, instance_delegate::reply::accept };
    REQUIRE(run_instance_window(driver, delegate, &first) == 0);

    REQUIRE(probe.sent.ok());
    REQUIRE(probe.received.size() == 1);
    REQUIRE(probe.hidden_after_send);
}

namespace {
    constexpr const wchar_t* notification_class_name { L"Luil.Test.NotificationEvents" };

    BOOL CALLBACK find_notification_window(const HWND window, const LPARAM parameter)
    {
        wchar_t name[class_name_capacity] {};
        if (GetClassNameW(window, name, class_name_capacity) > 0 && std::wcscmp(name, notification_class_name) == 0)
        {
            *reinterpret_cast<HWND*>(parameter) = window;
            return FALSE;
        }
        return TRUE;
    }

    // 한 번의 실행에서 본 것이다. 넣는 thread와 창 thread가 나눠 쓰므로 실행이 끝나고 thread를 거둔 뒤에 읽는다.
    struct notification_probe
    {
        DWORD ui_thread { 0 };
        DWORD poster_thread { 0 };
        std::vector<DWORD> hook_threads {};
        std::vector<luil::notification_event> received {};
        bool hidden_after_delivery { false };
    };

    // `on_started`에서 다른 thread를 띄워 사건 하나를 넣고, 훅이 불린 뒤 창을 닫는다. 토스트는 올리지 않는다.
    class notification_delegate final : public luil::win32::window_delegate
    {
    public:
        notification_delegate(notification_probe& probe, luil::notification_event event, const bool wait_until_hidden)
            : probe_ { probe }
            , event_ { std::move(event) }
            , wait_until_hidden_ { wait_until_hidden }
        {
        }

        notification_delegate(const notification_delegate&) = delete;
        notification_delegate& operator=(const notification_delegate&) = delete;

        ~notification_delegate()
        {
            join();
        }

        void join()
        {
            if (poster_.joinable())
                poster_.join();
        }

        void on_started(luil::app_host&) override
        {
            probe_.ui_thread = GetCurrentThreadId();
            EnumThreadWindows(GetCurrentThreadId(), &find_notification_window, reinterpret_cast<LPARAM>(&window_));
            if (window_ == nullptr)
                return;
            poster_ = std::thread { [this] { post(); } };
        }

        [[nodiscard]] luil::app_message make_notification_message(const luil::notification_event& event) override
        {
            probe_.hook_threads.push_back(GetCurrentThreadId());
            probe_.received.push_back(event);
            delivered_.store(true);
            return luil::app_message { event };
        }

    private:
        void wait_until_visible(const bool visible) const
        {
            const auto deadline { std::chrono::steady_clock::now() + std::chrono::seconds { 3 } };
            while ((IsWindowVisible(window_) != FALSE) != visible && std::chrono::steady_clock::now() < deadline)
                std::this_thread::sleep_for(std::chrono::milliseconds { 5 });
        }

        void post()
        {
            probe_.poster_thread = GetCurrentThreadId();
            if (wait_until_hidden_)
            {
                wait_until_visible(true);
                wait_until_visible(false);
            }
            luil::win32::post_notification_event(event_);
            const auto deadline { std::chrono::steady_clock::now() + std::chrono::seconds { 3 } };
            while (delivered_.load() == false && std::chrono::steady_clock::now() < deadline)
                std::this_thread::sleep_for(std::chrono::milliseconds { 5 });
            // 창 thread가 사건 메시지를 다 처리할 때까지 기다린다. 보낸 메시지는 지금 처리 중인 메시지 뒤에 처리된다.
            DWORD_PTR ignored { 0 };
            static_cast<void>(SendMessageTimeoutW(window_, WM_NULL, 0, 0, SMTO_BLOCK, 3000, &ignored));
            probe_.hidden_after_delivery = IsWindowVisible(window_) == FALSE;
            PostMessageW(window_, WM_CLOSE, 0, 0);
        }

        notification_probe& probe_;
        luil::notification_event event_ {};
        bool wait_until_hidden_ { false };
        HWND window_ { nullptr };
        std::atomic<bool> delivered_ { false };
        std::thread poster_ {};
    };

    [[nodiscard]] int run_notification_window(placement_driver& driver, notification_delegate& delegate)
    {
        luil::win32::enable_per_monitor_dpi_awareness();
        const luil::win32::com_sta_scope com {};
        luil::win32::window_config config {};
        config.class_name = notification_class_name;
        config.caption.title = u8"notification events";
        config.renderer = luil::renderer_mode::cpu;
        const int result { luil::win32::run_application_window(config, { &driver, nullptr, &delegate }) };
        drain_quit_message();
        delegate.join();
        return result;
    }
}

TEST_CASE("A notification event from another thread reaches the delegate on the window thread", "[win32][window][notification][desktop]")
{
    notification_probe probe {};
    placement_driver driver {};
    // 닫힘 사건이다. 눌림이면 라이브러리가 보이는 창을 앞으로 세워 test가 앞 창을 가져간다.
    notification_delegate delegate { probe, { luil::notification_event_kind::dismissed, u8"from-pool" }, false };
    REQUIRE(run_notification_window(driver, delegate) == 0);

    REQUIRE(probe.received.size() == 1);
    REQUIRE(probe.received.front().kind == luil::notification_event_kind::dismissed);
    REQUIRE(probe.received.front().id == u8"from-pool");
    REQUIRE(probe.hook_threads.size() == 1);
    REQUIRE(probe.hook_threads.front() == probe.ui_thread);
    REQUIRE(probe.hook_threads.front() != probe.poster_thread);
    // 창이 닫히면 대기열에 남은 것이 없다.
    REQUIRE(luil::win32::notification_events().empty());
}

TEST_CASE("A hidden main window stays hidden after a notification is pressed", "[win32][window][notification][desktop]")
{
    notification_probe probe {};
    placement_driver driver {};
    driver.main_hidden = true;
    notification_delegate delegate { probe, { luil::notification_event_kind::activated, u8"pressed" }, true };
    REQUIRE(run_notification_window(driver, delegate) == 0);

    REQUIRE(probe.received.size() == 1);
    REQUIRE(probe.received.front().kind == luil::notification_event_kind::activated);
    REQUIRE(probe.hidden_after_delivery);
}

TEST_CASE("An app identity outside the rules stops the window from starting", "[win32][window][notification]")
{
    for (const std::u8string& id : { std::u8string { u8"two words" }, std::u8string(129, u8'a'), std::u8string { u8"a\b" } })
    {
        luil::win32::window_config config { make_test_config() };
        // smoke는 시작 실패 상자를 띄우지 않는다. 식별은 검사만 하고 레지스트리에 쓰지 않는다.
        config.identity.id = id;
        REQUIRE(luil::win32::run_application_window(config, {}) == 1);
        REQUIRE(windows_of_class(test_class_name) == 0);
    }
    // 규칙 안의 id는 smoke에서 검사만 하고 지나간다.
    luil::win32::window_config config { make_test_config() };
    config.identity.id = u8"luil.test.smoke";
    const int result { luil::win32::run_application_window(config, {}) };
    drain_quit_message();
    REQUIRE((result == 0 || result == direct3d_unavailable_exit_code));
    REQUIRE(luil::notification_status() == luil::notification_availability::unsupported);
}

namespace {
    // 주 창이 든 표면이다. 빈 id는 주 창이다.
    [[nodiscard]] luil::win32::window_surface& live_surface(const HWND main_window, const std::u8string& id)
    {
        auto* const window { reinterpret_cast<luil::win32::application_window*>(GetWindowLongPtrW(main_window, GWLP_USERDATA)) };
        REQUIRE(window != nullptr);
        const luil::win32::window_surface* const surface { static_cast<luil::win32::surface_context&>(*window).surface_by_id(id) };
        REQUIRE(surface != nullptr);
        return const_cast<luil::win32::window_surface&>(*surface);
    }

    // 화면 읽기가 낸 실행이 그 표면에 쌓이는 자리다. 액션은 주 창의 전체 화면 전환이라, 배분된 순간 배치 보고에 남는다.
    void dispatch_fullscreen_through_accessibility(luil::win32::window_surface& surface)
    {
        std::vector<luil::input_action> actions {};
        actions.push_back(luil::input_action { luil::ui_command::window_toggle_fullscreen });
        static_cast<luil::win32::uia_surface_host&>(surface).accessibility_dispatch(std::move(actions));
    }

    // 표면 종류마다 하나씩 든 frame이다.
    [[nodiscard]] std::shared_ptr<luil::ui_frame> frame_with_every_surface()
    {
        const auto tree { std::make_shared<const luil::ui_tree>(std::make_unique<luil::root_element>()) };
        auto frame { std::make_shared<luil::ui_frame>() };
        luil::ui_window tool { .id = u8"tool", .width = 320, .height = 200 };
        tool.tree = tree;
        frame->windows.push_back(std::move(tool));
        luil::ui_popup menu { .id = u8"menu", .width = 40, .height = 20 };
        menu.tree = tree;
        frame->popups.push_back(std::move(menu));
        const MONITORINFO monitor { test_monitor() };
        luil::ui_docked_surface panel { .id = u8"panel" };
        panel.placement = luil::screen_rect { monitor.rcWork.left + 20, monitor.rcWork.top + 20, monitor.rcWork.left + 120, monitor.rcWork.top + 60 };
        panel.tree = tree;
        frame->docked_surfaces.push_back(std::move(panel));
        return frame;
    }

    void deliver_messages(const HWND window, const UINT signal)
    {
        MSG message {};
        while (PeekMessageW(&message, window, signal, signal, PM_REMOVE))
            DispatchMessageW(&message);
    }

    // 창이 서고 조용해진 뒤 알림 사건 하나를 가득 찬 메시지 큐에 게시한다. 사건을 받으면 창을 닫는다.
    class refused_notification_delegate final : public luil::win32::window_delegate
    {
    public:
        std::vector<luil::notification_event> received {};
        std::atomic<bool> finished { false };
        std::atomic<HWND> window { nullptr };
        bool posted { false };
        bool signal_refused { false };

        void on_native_window_created(luil::app_host&, void* const handle) override
        {
            window.store(static_cast<HWND>(handle));
        }

        void on_started(luil::app_host& host) override
        {
            host.post_app_ui_command(luil::app_ui_command { 1 });
        }

        void execute_app_ui_command(luil::app_host&, const luil::app_ui_command&) override
        {
            // 첫 frame들의 신호를 먼저 비운다. 새 frame도 남은 알림 사건을 꺼내므로 뒤에 남으면 이 시험이 아무것도 가르지 못한다.
            auto quiet_since { std::chrono::steady_clock::now() };
            const auto deadline { quiet_since + std::chrono::seconds { 5 } };
            while (std::chrono::steady_clock::now() - quiet_since < std::chrono::milliseconds { 300 } && std::chrono::steady_clock::now() < deadline)
            {
                MSG message {};
                while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
                {
                    DispatchMessageW(&message);
                    quiet_since = std::chrono::steady_clock::now();
                }
                std::this_thread::sleep_for(std::chrono::milliseconds { 5 });
            }
            const HWND target { window.load() };
            fill_message_queue(target);
            std::thread poster { [] { luil::win32::post_notification_event({ luil::notification_event_kind::dismissed, u8"refused" }); } };
            poster.join();
            drop_filler_messages(target, 1);
            signal_refused = message_waits(target, luil::win32::notification_event_message) == false;
            posted = true;
        }

        [[nodiscard]] luil::app_message make_notification_message(const luil::notification_event& event) override
        {
            received.push_back(event);
            finished.store(true);
            PostMessageW(window.load(), WM_CLOSE, 0, 0);
            return {};
        }
    };
}

TEST_CASE("An accessibility action whose signal a full message queue refused waits for a turn of its own", "[win32][window][live-placement][uia][desktop]")
{
    std::u8string id {};
    SECTION("on the main window")
    {
    }
    SECTION("on a secondary window")
    {
        id = u8"tool";
    }
    SECTION("on a popup")
    {
        id = u8"menu";
    }
    SECTION("on a docked surface")
    {
        id = u8"panel";
    }
    // 표면이 받은 보낸 메시지와, 앱의 모달 루프에서도 오는 주 창의 그리기다. 둘 다 신호만 다시 낸다.
    for (const bool painted : { false, true })
    {
        CAPTURE(painted);
        live_placement_delegate probe {};
        probe.exercise = [&](luil::app_host& host) {
            probe.publish(host, frame_with_every_surface());
            luil::win32::window_surface& surface { live_surface(probe.window, id) };
            const HWND target { surface.window() };
            const std::size_t reported { probe.reports.size() };
            fill_message_queue(probe.window);
            dispatch_fullscreen_through_accessibility(surface);
            drop_filler_messages(probe.window);
            REQUIRE_FALSE(message_waits(target, luil::win32::access_dispatch_message));

            if (painted)
                REQUIRE(RedrawWindow(probe.window, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW));
            else
                SendMessageW(target, WM_GETOBJECT, 0, OBJID_CLIENT);
            // 부른 자리의 stack에서는 실행하지 않는다.
            CHECK(probe.reports.size() == reported);
            CHECK(message_waits(target, luil::win32::access_dispatch_message));
            deliver_messages(target, luil::win32::access_dispatch_message);
            REQUIRE(probe.reports.size() == reported + 1);
            CHECK(probe.reports.back().fullscreen);

            // 한 번 되살린 신호는 다시 내지 않는다.
            SendMessageW(probe.window, WM_GETOBJECT, 0, OBJID_CLIENT);
            CHECK_FALSE(message_waits(probe.window, luil::win32::access_dispatch_message));
        };
        probe.run(saved_test_placement(test_monitor()), std::make_shared<luil::ui_frame>());
    }
}

TEST_CASE("The message loop runs an accessibility action whose signal was refused without another one", "[win32][window][live-placement][uia][desktop]")
{
    for (const std::u8string& id : { std::u8string {}, std::u8string { u8"tool" }, std::u8string { u8"menu" }, std::u8string { u8"panel" } })
    {
        CAPTURE(id.size());
        live_placement_delegate probe {};
        bool refused { false };
        probe.command = [&](luil::app_host&, const luil::app_ui_command&) {
            luil::win32::window_surface& surface { live_surface(probe.window, id) };
            fill_message_queue(probe.window);
            dispatch_fullscreen_through_accessibility(surface);
            drop_filler_messages(probe.window, 1);
            refused = message_waits(surface.window(), luil::win32::access_dispatch_message) == false;
        };
        probe.exercise = [&](luil::app_host& host) {
            probe.publish(host, frame_with_every_surface());
            host.post_app_ui_command(luil::app_ui_command { 1 });
        };
        probe.run(saved_test_placement(test_monitor()), std::make_shared<luil::ui_frame>());
        REQUIRE(refused);
        CHECK(probe.reports.back().fullscreen);
    }
}

TEST_CASE("A notification event whose signal a full message queue refused is delivered without another one", "[win32][window][notification][desktop]")
{
    luil::win32::enable_per_monitor_dpi_awareness();
    const luil::win32::com_sta_scope com {};
    placement_driver driver {};
    refused_notification_delegate delegate {};
    luil::win32::window_config config {};
    config.class_name = L"Luil.Test.RefusedNotification";
    config.renderer = luil::renderer_mode::cpu;
    // 사건이 오지 않으면 창이 남는다. 한참 뒤에 밖에서 닫아 시험이 멈추지 않게 한다.
    const auto rescue = [&delegate] {
        const auto deadline { std::chrono::steady_clock::now() + std::chrono::seconds { 10 } };
        while (delegate.finished.load() == false && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds { 10 });
        if (delegate.finished.load() == false)
            PostMessageW(delegate.window.load(), WM_CLOSE, 0, 0);
    };
    std::thread rescuer { rescue };
    const int result { luil::win32::run_application_window(config, { &driver, nullptr, &delegate }) };
    delegate.finished.store(true);
    rescuer.join();
    drain_quit_message();
    const bool left { luil::win32::notification_events().empty() == false };
    luil::win32::notification_events().clear();
    REQUIRE(result == 0);
    REQUIRE(delegate.posted);
    REQUIRE(delegate.signal_refused);
    REQUIRE_FALSE(left);
    REQUIRE(delegate.received.size() == 1);
    CHECK(delegate.received.front().id == u8"refused");
}

TEST_CASE("Leaving the application survives a full message queue", "[win32][window][live-placement][close][desktop]")
{
    luil::ui_command command { luil::ui_command::application_exit };
    UINT close { WM_CLOSE };
    SECTION("an exit")
    {
    }
    SECTION("a close the app asked for")
    {
        command = luil::ui_command::window_close;
        close = luil::win32::app_close_message;
    }
    live_placement_delegate probe {};
    probe.exercise = [&](luil::app_host& host) {
        host.post_ui_command(command);
        fill_message_queue(probe.window);
        SendMessageW(probe.window, luil::win32::ui_command_request_message, 0, 0);
        drop_filler_messages(probe.window);
        REQUIRE_FALSE(message_waits(probe.window, close));
        SendMessageW(probe.window, luil::win32::clipboard_request_message, 0, 0);
        CHECK(message_waits(probe.window, close));
    };
    probe.run(saved_test_placement(test_monitor()), std::make_shared<luil::ui_frame>());
}

TEST_CASE("A frame whose signal a full message queue refused is shown without another frame", "[win32][window][live-placement][desktop]")
{
    bool restored { false };
    SECTION("the last frame of the app")
    {
    }
    SECTION("the fullscreen that waited for the window to be restored")
    {
        restored = true;
    }
    live_placement_delegate probe {};
    probe.exercise = [&](luil::app_host& host) {
        const HWND window { probe.window };
        if (restored == false)
        {
            deliver_messages(window, luil::win32::snapshot_wake_message);
            fill_message_queue(window);
            const auto frame { frame_with_every_surface() };
            host.post_app_message(luil::app_message { frame });
            const auto deadline { std::chrono::steady_clock::now() + std::chrono::seconds { 3 } };
            while (host.acquire_frame() != frame && std::chrono::steady_clock::now() < deadline)
                std::this_thread::sleep_for(std::chrono::milliseconds { 1 });
            REQUIRE(host.acquire_frame() == frame);
            // 값이 선 뒤에 신호가 난다. 그 신호까지 거절되기를 기다린다.
            std::this_thread::sleep_for(std::chrono::milliseconds { 100 });
            drop_filler_messages(window);
        }
        else
        {
            ShowWindow(window, SW_SHOWMINNOACTIVE);
            auto frame { std::make_shared<luil::ui_frame>() };
            frame->fullscreen = true;
            probe.publish(host, frame);
            deliver_messages(window, luil::win32::snapshot_wake_message);
            REQUIRE(IsIconic(window));
            fill_message_queue(window);
            ShowWindow(window, SW_SHOWNOACTIVATE);
            REQUIRE_FALSE(IsIconic(window));
            drop_filler_messages(window);
        }
        REQUIRE_FALSE(message_waits(window, luil::win32::snapshot_wake_message));
        SendMessageW(window, luil::win32::clipboard_request_message, 0, 0);
        CHECK(message_waits(window, luil::win32::snapshot_wake_message));
    };
    probe.run(saved_test_placement(test_monitor()), std::make_shared<luil::ui_frame>());
}

TEST_CASE("A docked surface returns to the top after a full message queue refused its signal", "[win32][window][live-placement][docked][desktop]")
{
    live_placement_delegate probe {};
    probe.exercise = [&](luil::app_host& host) {
        probe.publish(host, frame_with_every_surface());
        const HWND panel { live_surface(probe.window, u8"panel").window() };
        const auto topmost = [panel] { return (GetWindowLongPtrW(panel, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0; };
        deliver_messages(panel, luil::win32::restore_docked_topmost_message);
        REQUIRE(topmost());
        fill_message_queue(probe.window);
        REQUIRE(SetWindowPos(panel, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE));
        drop_filler_messages(probe.window);
        REQUIRE_FALSE(topmost());
        REQUIRE_FALSE(message_waits(panel, luil::win32::restore_docked_topmost_message));
        SendMessageW(probe.window, luil::win32::clipboard_request_message, 0, 0);
        deliver_messages(panel, luil::win32::restore_docked_topmost_message);
        CHECK(topmost());
    };
    probe.run(saved_test_placement(test_monitor()), std::make_shared<luil::ui_frame>());
}

TEST_CASE("A class name too long for its surfaces stops the window from starting", "[win32][window]")
{
    const luil::win32::com_sta_scope com {};
    // 가장 긴 접미사(`.PopupRounded`)까지 255자여야 한다.
    for (const std::wstring& name : { std::wstring {}, std::wstring(243, L'x'), std::wstring(300, L'x'), std::wstring { L"Luil.Test\0Hidden", 16 } })
    {
        CAPTURE(name.size());
        luil::win32::window_config config { make_test_config() };
        config.class_name = name;
        luil::win32::application_window window { GetModuleHandleW(nullptr), config, {} };
        std::u8string error {};
        CHECK_FALSE(window.create(error));
        CHECK(error == u8"The window class name must be 1 to 242 characters long and must not contain a null character.");
        CHECK(windows_of_class(name.c_str()) == 0);
    }
    drain_quit_message();
}

TEST_CASE("The longest class name still registers the classes of its popups", "[win32][window][popup][desktop]")
{
    const luil::win32::com_sta_scope com {};
    const HINSTANCE instance { GetModuleHandleW(nullptr) };
    const std::wstring name(242, L'y');
    const auto registered = [instance](const std::wstring& wanted) {
        WNDCLASSEXW information {};
        information.cbSize = sizeof(information);
        return GetClassInfoExW(instance, wanted.c_str(), &information) != FALSE;
    };
    auto frame { std::make_shared<luil::ui_frame>() };
    for (const luil::popup_corner corner : { luil::popup_corner::square, luil::popup_corner::round })
    {
        luil::ui_popup popup { .id = corner == luil::popup_corner::square ? u8"square" : u8"round", .width = 40, .height = 20 };
        popup.corner = corner;
        popup.tree = std::make_shared<const luil::ui_tree>(std::make_unique<luil::root_element>());
        frame->popups.push_back(std::move(popup));
    }
    bool square { false };
    bool rounded { false };
    bool rounded_supported { false };
    {
        close_origin_driver driver { frame };
        luil::win32::window_config config {};
        config.class_name = name;
        config.renderer = luil::renderer_mode::cpu;
        luil::win32::application_window window { instance, config, { &driver, nullptr, nullptr } };
        std::u8string error {};
        REQUIRE(window.create(error));
        auto& context { static_cast<luil::win32::surface_context&>(window) };
        const HWND handle { context.surface_by_id({})->window() };
        const auto deadline { std::chrono::steady_clock::now() + std::chrono::seconds { 3 } };
        while (context.host()->acquire_frame() == nullptr && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds { 1 });
        SendMessageW(handle, luil::win32::snapshot_wake_message, 0, 0);
        square = registered(name + L".Popup");
        rounded = registered(name + L".PopupRounded");
        const DWM_WINDOW_CORNER_PREFERENCE preference { DWMWCP_DEFAULT };
        rounded_supported = SUCCEEDED(DwmSetWindowAttribute(handle, DWMWA_WINDOW_CORNER_PREFERENCE, &preference, sizeof(preference)))
            && GetSystemMetrics(SM_REMOTESESSION) == 0;
    }
    drain_quit_message();
    for (const std::wstring& used : { name, name + L".Popup", name + L".PopupRounded" })
        if (registered(used))
            CHECK(UnregisterClassW(used.c_str(), instance) != FALSE);
    CHECK(square);
    CHECK(rounded == rounded_supported);
}

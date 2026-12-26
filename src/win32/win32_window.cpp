#include "luil/win32/win32_window.h"

#include "host/font_registry.h"
#include "host/scale_override.h"
#include "host/screen_position.h"
#include "host/surface_invalidate.h"
#include "luil/ui/draw_primitives.h"
#include "text/skia_setup.h"
#include "win32/app_identity.h"
#include "win32/application_window.h"
#include "win32/caption_surface.h"
#include "win32/embedded_assets.h"
#include "win32/error_box.h"
#include "win32/hotkey_win32.h"
#include "win32/instance_message.h"
#include "win32/notification_win32.h"
#include "win32/skia_renderer.h"
#include "win32/surface_input.h"
#include "win32/surface_window_class.h"
#include "win32/system_appearance_win32.h"
#include "win32/text_scale.h"
#include "win32/tray_icon_win32.h"
#include "win32/utf8.h"
#include "win32/win32_error.h"
#include "win32/window_messages.h"
#include "win32/window_mode.h"

#include "include/core/SkFont.h"
#include "include/core/SkTypeface.h"

#include <windows.h>

#include <dwmapi.h>
#include <objbase.h>
#include <shellapi.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>

namespace luil {
    std::optional<window_position> parse_window_position(const std::u8string_view text) noexcept
    {
        const std::optional<std::pair<int, int>> position { parse_screen_position(text) };
        if (position.has_value() == false)
            return std::nullopt;
        return window_position { position->first, position->second };
    }

    bool placement_in_screen_range(const window_placement& placement) noexcept
    {
        // Win32 화면 좌표(LONG)와 int는 같은 32-bit라 host의 32-bit 범위 검사를 그대로 쓴다.
        static_assert(sizeof(LONG) == sizeof(std::int32_t));
        return placement_end_in_range(placement);
    }
}

namespace luil::win32 {
    namespace {
        // 환경 변수 `LUIL_SCALE`의 글이다. 없거나 너무 길면 빈 글이다. 값은 숫자와 `.`·`%`라 ASCII로 옮긴다.
        [[nodiscard]] std::string scale_override_environment()
        {
            wchar_t buffer[32] {};
            const DWORD length { GetEnvironmentVariableW(L"LUIL_SCALE", buffer, static_cast<DWORD>(std::size(buffer))) };
            if (length == 0 || length >= std::size(buffer))
                return {};
            std::string text {};
            for (DWORD index = 0; index < length; ++index)
                text.push_back(buffer[index] < 0x80 ? static_cast<char>(buffer[index]) : '?');
            return text;
        }

        constexpr int direct3d_unavailable_exit_code { 77 };

        // 내용 없는 신호를 게시한다. 메시지 큐가 가득 차 게시하지 못하면 표시를 남기고 거짓이다. 어느 thread에서나 부른다.
        bool post_signal(const HWND window, const UINT signal, std::atomic<bool>& lost) noexcept
        {
            if (PostMessageW(window, signal, 0, 0) != FALSE)
                return true;
            lost.store(true);
            return false;
        }
    }

    application_window::application_window(const HINSTANCE instance, window_config config, const window_environment environment) noexcept
        : instance_ { instance }
        , config_ { std::move(config) }
        , environment_ { environment }
    {
        // 고른 글꼴에 없는 글자를 대신 그릴 해석기를 그리기 계층에 알린다.
        // 한 번 등록하고 이 창이 사라질 때 되돌린다.
        set_font_fallback(&font_resolver_);
        // 글자 그리기 품질은 OS의 글꼴 다듬기 설정을 따른다.
        // 바뀌면 WM_SETTINGCHANGE가 다시 읽는다. 앱이 정책(`set_text_render_policy`)을 정했으면 그것이 앞선다.
        set_text_render_quality(read_text_render_quality());
        // OS accent로 시스템 키 컬러 항목을 세운다.
        // 바뀌면 WM_DWMCOLORIZATIONCOLORCHANGED가 다시 세운다.
        //  - 스레드들이 돌기 전이라 첫 게시부터 목록에 서 있다.
        set_system_accent(system_.accent);
        // 사용자가 키운 텍스트 크기를 글자 크기에 싣는다 (`scaled_font_size`). 첫 metrics부터 그 값이다.
        if (config_.follow_text_scale)
            apply_text_scale(read_text_scale_factor());
    }

    application_window::~application_window()
    {
        // TSF는 창보다 먼저 정리한다.
        // 조합 중이었다면 확정된 글이 logic으로 간다.
        main_.reset_text_input();
        // 메시지 루프를 돌지 않고 끝나는 길의 안전망이다 (smoke의 한 frame,
        // `run`의 실패 반환). 없으면 숨은 창과 그 창이 쥔 OLE drop 등록이
        // 프로세스에 남는다.
        //  - 이중 파괴가 되지 않는 근거는 `WM_NCDESTROY`가 `window_`를
        //    비운다는 것 하나다. 정상 종료는 이미 그 길을 지나왔다.
        //  - 종료 신호는 남기지 않는다. 받을 루프가 없어 이 thread의 큐에 남고, 다시 띄운 창의 루프가 그것을 받아 곧바로
        //    끝난다. 시작 훅이 던져 `run`을 빠져나온 길도 여기로 온다.
        quit_on_destroy_ = false;
        if (window_ != nullptr)
            DestroyWindow(window_);
        set_font_fallback(nullptr);
        // 이 창이 세운 것은 이 창이 거둔다 (글꼴 해석기와 같은 규칙).
        set_system_accent(std::nullopt);
    }

    IDCompositionDevice* application_window::composition_device(std::u8string& error) noexcept
    {
        return composition_.acquire(error);
    }

    void application_window::report_error(const std::u8string& error) noexcept
    {
        report_runtime_error(error);
    }

    bool application_window::create(std::u8string& error)
    {
        // 잘못된 터치 설정은 시작 실패다. 조용히 기본값으로 물러서면 앱이
        // 준 값이 쓰이는 줄 안다.
        if (valid_touch_gesture_config(config_.touch) == false)
        {
            error = u8"The touch gesture configuration is invalid.";
            return false;
        }
        // 클래스 이름도 같다. 너무 긴 이름을 받은 OS는 거절하기 전에 자기 버퍼 밖까지 길이를 센다.
        if (valid_app_class_name(config_.class_name) == false)
        {
            static_assert(max_app_class_name_length == 242, "The error text below and the comment on window_config::class_name name this limit.");
            error = u8"The window class name must be 1 to 242 characters long and must not contain a null character.";
            return false;
        }
        // 배율 재정의는 설정이 먼저이고, 없으면 환경 변수다. 표면이 이 값을 읽으므로 창을 만들기 전에 정한다.
        config_.scale_override = effective_scale_override(config_.scale_override, scale_override_environment());
        WNDCLASSEXW window_class {};
        window_class.cbSize = sizeof(window_class);
        window_class.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
        window_class.lpfnWndProc = &application_window::static_window_procedure;
        window_class.hInstance = instance_;
        if (config_.icon_resource != 0)
            window_class.hIcon = LoadIconW(instance_, MAKEINTRESOURCEW(config_.icon_resource));
        if (window_class.hIcon == nullptr)
            window_class.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
        window_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        window_class.lpszClassName = config_.class_name.c_str();
        window_class.hIconSm = window_class.hIcon;
        if (RegisterClassExW(&window_class) == 0 && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        {
            error = u8"Failed to register the Win32 window class.";
            return false;
        }

        std::wstring title { L"luil" };
        if (const auto converted { utf8_to_utf16(config_.caption.title) }; converted.value.has_value() && converted.value->empty() == false)
            title = *converted.value;

        // 레이어드 창에는 합성 스왑체인이 붙지 않는다. GPU를 요구한 설정은 조용히 CPU로 바꾸지 않고 시작을
        // 멈춘다 — 앱이 GPU라고 믿는 채로 CPU로 돈다.
        layered_ = config_.presentation == window_presentation::layered;
        if (layered_ && renderer_mode_requires_gpu(config_.renderer))
        {
            error = u8"Layered window presentation draws on the CPU renderer only; the requested renderer needs the GPU.";
            return false;
        }
        // 파일 드롭은 표면의 IDropTarget이 받는다 — 확장 스타일의 몫이 아니다.
        main_.set_caption(config_.caption);
        main_.set_minimum_client_size(static_cast<float>(config_.minimum_client_width), static_cast<float>(config_.minimum_client_height));
        // 자리를 정하지 않았으면 OS에 맡긴다.
        // 정했으면 그 값은 이미 물리 픽셀이라 배율을 곱하지 않는다.
        initial_placement_ = resolve_initial_placement(config_);
        const int initial_x { initial_placement_.has_value() ? initial_placement_->screen_bounds.left : config_.initial_position.has_value() ? config_.initial_position->x : CW_USEDEFAULT };
        const int initial_y { initial_placement_.has_value() ? initial_placement_->screen_bounds.top : config_.initial_position.has_value() ? config_.initial_position->y : CW_USEDEFAULT };
        const int initial_width { initial_placement_.has_value() ? initial_placement_->placement.width : config_.initial_width };
        const int initial_height { initial_placement_.has_value() ? initial_placement_->placement.height : config_.initial_height };
        DWORD style { window_style_for(config_.caption.buttons, window_display_mode::normal) };
        if (initial_placement_.has_value())
        {
            set_dpi(initial_placement_->dpi);
            // WS_VISIBLE 없이 최대화해 최초 metrics도 최종 client 크기를 보게 한다.
            if (initial_placement_->placement.maximized)
                style |= WS_MAXIMIZE;
        }
        window_ = CreateWindowExW(WS_EX_APPWINDOW | (layered_ ? WS_EX_LAYERED : 0), config_.class_name.c_str(), title.c_str(), style, initial_x, initial_y, initial_width, initial_height,
            nullptr, nullptr, instance_, this);

        if (window_ == nullptr)
        {
            error = u8"Failed to create the Win32 window.";
            return false;
        }

        if (caption_surface::remove_system_caption(window_, error) == false)
        {
            DestroyWindow(window_);
            window_ = nullptr;
            return false;
        }
        // 셸이 단추를 만들면 보내는 등록 메시지를 관리자 권한에서도 받게 한다.
        allow_shell_events(window_);
        // 알림 영역 아이콘의 콜백도 같다 (tray-icon-design.md). 아이콘은 frame이 실을 때 선다.
        allow_tray_callback(window_);
        tray_.configure(window_, instance_, config_.icon_resource, config_.caption.title, tray_shell_for_new_windows());
        // 전역 단축키의 눌림(`WM_HOTKEY`)도 주 창으로 온다 (global-hotkey-design.md). 조합은 frame이 실을 때 걸린다.
        hotkeys_.configure(window_, hotkey_api_for_new_windows());
        caption_surface::apply_dwm_frame(window_, window_display_mode::normal);
        // DWM이 모서리 선택을 받는 판인지 주 창에 기본값을 걸어 묻는다 — 기본값이라 주 창 모양은 그대로다.
        // 받지 않는 판(Windows 10 이하)은 실패를 돌려주고 popup은 직각으로 물러선다.
        const DWM_WINDOW_CORNER_PREFERENCE probe { DWMWCP_DEFAULT };
        corner_preference_supported_ = SUCCEEDED(DwmSetWindowAttribute(window_, DWMWA_WINDOW_CORNER_PREFERENCE, &probe, sizeof(probe)));
        // 레이어드 창은 기본값이 직각이다. 묻느라 덮은 값을 다시 둥글게 건다 (`apply_dwm_frame`).
        if (layered_)
            caption_surface::apply_dwm_frame(window_, window_display_mode::normal);
        // 시스템 배경 효과도 같은 식으로 묻는다. 기본값(`DWMSBT_AUTO`)이라 모양은 그대로이고, 받지 않는 판
        // (Windows 11 22H2 이전)은 실패를 돌려준다.
        const DWM_SYSTEMBACKDROP_TYPE backdrop_probe { DWMSBT_AUTO };
        system_backdrop_supported_ = SUCCEEDED(DwmSetWindowAttribute(window_, DWMWA_SYSTEMBACKDROP_TYPE, &backdrop_probe, sizeof(backdrop_probe)));
        // 작업 표시줄 개체는 UI thread의 STA에서만 만들어진다. 능력 플래그가 이 결과를 따르므로 게시보다 앞선다.
        taskbar_.open();
        // 점프 목록은 앱 식별의 id로 짓는다. 식별은 `run_application_window`가 창보다 먼저 걸었다.
        jump_list_.configure(config_.identity.id, current_executable_path());
        publish_platform();
        set_dpi(GetDpiForWindow(window_));
        // 요청 크기는 논리 96 DPI 기준이다.
        // 창이 어느 모니터에 뜰지는 만들어 봐야 알므로, 만든 뒤 그 모니터의
        // 배율을 곱해 다시 잡는다 — 안 하면 150% 모니터에서 창이 2/3 크기로 뜬다.
        // client == window rect(WM_NCCALCSIZE가 0을 돌려준다)라 프레임 보정은 없다.
        if (initial_placement_.has_value() == false)
            fit_initial_bounds();
        if (initial_placement_.has_value() && initial_placement_->placement.maximized)
        {
            // 생성 중 WM_GETMINMAXINFO는 WM_NCCREATE보다 먼저 올 수 있어
            // 아직 우리 custom frame 한계를 보지 못한다. 숨은 상태에서 확정한다.
            MONITORINFO information {};
            information.cbSize = sizeof(information);
            if (GetMonitorInfoW(MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST), &information) != FALSE)
            {
                const RECT bounds { maximized_window_bounds(information) };
                SetWindowPos(window_, nullptr, bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top, SWP_NOZORDER | SWP_NOACTIVATE);
            }
        }
        if (initial_placement_.has_value() && initial_placement_->placement.fullscreen)
            static_cast<void>(main_.set_fullscreen(true));
        RECT client {};
        GetClientRect(window_, &client);
        const renderer_fault_injection fault {
            .at_creation = config_.simulate_direct3d_failure,
            .after_frames = config_.simulate_direct3d_loss_after_frames,
        };
        // 텍스트 크기가 바뀌면 이 창에 알린다. 구독하지 못해도 `WM_SETTINGCHANGE`가 다시 읽는다.
        if (config_.follow_text_scale)
            text_scale_watcher_ = std::make_unique<text_scale_watcher>(window_, text_scale_changed_message);
        main_.set_cpu_presentation(cpu_presentation { .layered = layered_, .click_through = config_.layered_click_through });
        if (layered_)
            main_.set_placement_host(this);
        if (main_.create_renderer(layered_ ? renderer_mode::cpu : config_.renderer, fault, client.right - client.left, client.bottom - client.top, error) == false)
        {
            // 캡션 실패와 같은 정리다. 그냥 돌아가면 숨은 창이 살아남고
            // `GWLP_USERDATA`가 곧 사라질 이 객체를 계속 가리킨다.
            //  - `DestroyWindow`가 태우는 `WM_DESTROY`에서 `main_.detach_window()`가
            //    돌아 표면이 등록한 OLE drop 대상까지 함께 풀린다.
            DestroyWindow(window_);
            window_ = nullptr;
            return false;
        }

        // smoke test는 스레드 없이 한 frame만 그린다.
        // driver가 있을 때만 host(스레드와 채널)를 조립한다.
        if (config_.smoke_test == false && environment_.driver != nullptr)
        {
            app_host::config host_config {};
            // wake는 창 메시지 게시로 구현한다 (WM_APP 계열).
            // host는 창을 모르고 이 불투명 함수만 받는다.
            // 내용(명령·요청)은 host의 큐가 나르고 창 메시지는 신호만 싣는다.
            // snapshot은 게시 성공 여부를 돌려준다 — 큐 포화로 실패한
            // 신호는 slot이 되돌려 다음 게시가 다시 신호한다. 마지막 frame 뒤에는 다음 게시가 없으므로 표시도 남긴다.
            const HWND wake_window { window_ };
            snapshot_signal_lost_ = std::make_shared<std::atomic<bool>>(false);
            host_config.wake.snapshot = [wake_window, lost = snapshot_signal_lost_] { return post_signal(wake_window, snapshot_wake_message, *lost); };
            // 요청의 신호는 실패를 돌려줄 곳이 없다. 표시를 남기면 UI thread가 다음 차례에 본다 (`handle_requests`).
            request_signal_lost_ = std::make_shared<std::atomic<bool>>(false);
            const auto request_signal = [wake_window, lost = request_signal_lost_](const UINT signal) {
                return [wake_window, lost, signal] { static_cast<void>(post_signal(wake_window, signal, *lost)); };
            };
            host_config.wake.ui_command = request_signal(ui_command_request_message);
            host_config.wake.app_ui_command = request_signal(app_ui_command_request_message);
            host_config.wake.clipboard = request_signal(clipboard_request_message);
            host_config.wake.capture = request_signal(capture_request_message);
            host_config.wake.key_report = [wake_window](const std::uint64_t ticket, const bool handled) {
                PostMessageW(wake_window, key_report_message, static_cast<WPARAM>(ticket), handled ? 1 : 0);
            };
            apply_interaction_preferences(host_config.interaction, config_.interaction);
            // 더블 클릭 임계는 사용자의 시스템 설정을 따른다.
            host_config.interaction.double_click_time = std::chrono::milliseconds { GetDoubleClickTime() };
            host_config.interaction.touch = config_.touch;
            // 포인터 x를 글 안의 offset으로 옮기려면 글자 폭을 재야 한다.
            // input thread에서 불리지만 글꼴 registry는 그리기와 같은 값을 주므로
            // caret이 꽂히는 자리와 화면의 글자가 어긋나지 않는다.
            host_config.interaction.measure_text = [](const std::u8string_view text, const float pixel_size) {
                const SkFont font { configured_ui_typeface(), pixel_size };
                return measure_text(text, font);
            };
            if (app_message message { observe_appearance() }; message.empty() == false)
                host_config.initial_messages.push_back(std::move(message));
            if (environment_.delegate != nullptr)
            {
                host_config.initial_messages.push_back(make_window_metrics_message());
                if (initial_placement_.has_value())
                {
                    try
                    {
                        host_config.initial_messages.push_back(environment_.delegate->make_window_placement_message(initial_placement_->placement));
                    }
                    catch (...)
                    {
                        report_runtime_error(u8"The window placement delegate threw an exception.");
                    }
                }
            }
            owned_host_ = std::make_unique<app_host>(std::move(host_config), *environment_.driver, environment_.policy);
            host_ = owned_host_.get();

            // IME 조합을 박스 안에서 하려면 문서를 OS에 열어 줘야 한다.
            // 만들지 못하면 조용히 없이 간다.
            //  - 조합은 시스템 창이 그리고 확정 글만 WM_CHAR로 온다.
            main_.create_text_input();
        }
        quit_on_destroy_ = true;
        return true;
    }

    int application_window::run()
    {
        if (host_ == nullptr)
        {
            // 통상은 한 frame이다. 런타임 손실을 주입했으면 그 손실이
            // 실제로 오는 frame까지 그린다 — 손실 **뒤의** frame이 화면에
            // 닿는지가 이 주입점이 묻는 전부이므로, 거기까지 가지 않으면
            // 아무것도 재지 못한다.
            const int frames { config_.simulate_direct3d_loss_after_frames > 0 ? config_.simulate_direct3d_loss_after_frames + 1 : 1 };
            for (int frame = 0; frame < frames; ++frame)
            {
                std::u8string error {};
                if (main_.render(error) == false)
                {
                    report_runtime_error(error);
                    return 1;
                }
            }
            return 0;
        }

        if (environment_.delegate != nullptr)
        {
            const app_call_scope call { *this };
            native_delegate_started_ = true;
            try
            {
                environment_.delegate->on_native_window_created(*host_, window_);
                if (host_ != nullptr)
                    environment_.delegate->on_started(*host_);
            }
            catch (...)
            {
                // 훅이 창을 부순 뒤 던졌다. 파괴가 남긴 종료 신호를 받을 루프가 없으므로 거둔다. 남기면 부른 쪽이 이
                // thread에서 다시 띄운 창을 곧바로 끝낸다.
                //  - 종료 신호는 thread에 표식 하나뿐이라, 앱이 스스로 낸 `PostQuitMessage`와 가를 수 없다.
                MSG quit {};
                if (window_ == nullptr && quit_on_destroy_)
                    static_cast<void>(PeekMessageW(&quit, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE));
                throw;
            }
        }
        // 시작 훅의 모달 중에 창이나 세션이 끝났다. 보일 것이 없고, 창이 낸 종료 신호를 루프가 받는다.
        if (window_ == nullptr || host_ == nullptr)
            return run_message_loop();
        // 앱이 둘째 인스턴스의 인자를 받을 준비가 됐다. 창을 보이기 전에 표식을 건다.
        publish_instance_mark();
        // OS 알림의 사건을 이 창이 받는다. 앱 객체가 서기 전에 온 사건은 대기열에 있다가 곧 나간다.
        attach_notification_window(window_);
        // 꺼진 앱의 알림 클릭도 받도록 활성화기를 건다. 둘째 인스턴스는 걸지 않는다.
        if (config_.identity.activator && (environment_.instance == nullptr || environment_.instance->primary()))
            register_notification_activator();
        // 클립보드가 바뀌면 앱에 알린다 (잘라 둔 항목의 표시를 거둘 때를 안다).
        // 실패해도 알림만 없을 뿐 클립보드 읽기·쓰기는 그대로다.
        static_cast<void>(AddClipboardFormatListener(window_));

        // 초기 배치가 없으면 STARTUPINFO의 표시 명령을 그대로 따른다.
        // 초기 배치가 있으면 저장 상태를 표시하면서 STARTUPINFO의
        // 비활성·최소화·숨김 정책을 함께 지킨다 (accessibility-design.md).
        //  - 시작 정보를 직접 읽는다. `SW_SHOWDEFAULT`에 맡기면 OS는 프로세스의 첫 창에만 적용해, 다시 띄운 주 창이
        //    실행한 쪽의 뜻과 달리 활성으로 뜬다.
        STARTUPINFOW startup {};
        startup.cb = sizeof(startup);
        GetStartupInfoW(&startup);
        const bool requested_show { (startup.dwFlags & STARTF_USESHOWWINDOW) != 0 };
        if (initial_placement_.has_value())
        {
            const int show { requested_show ? startup.wShowWindow : SW_SHOWNORMAL };
            const bool inactive { show == SW_SHOWNOACTIVATE || show == SW_SHOWMINNOACTIVE || show == SW_SHOWNA };
            const LONG_PTR extended_style { GetWindowLongPtrW(window_, GWL_EXSTYLE) };
            // 최대화된 숨은 창을 최소화할 때도 활성화가 끼어들지 않게 한다.
            // 첫 표시 뒤에는 일반 창의 클릭·초점 정책으로 돌아간다.
            if (inactive)
                SetWindowLongPtrW(window_, GWL_EXSTYLE, extended_style | WS_EX_NOACTIVATE);
            if (show == SW_HIDE || show == SW_SHOWMINIMIZED || show == SW_MINIMIZE || show == SW_SHOWMINNOACTIVE)
                ShowWindow(window_, show);
            else
            {
                // ShowWindow의 복원 명령은 숨은 창의 최대화·전체 화면을 풀 수 있다.
                // 최종 상태를 그대로 표시하되 실행한 쪽의 비활성 정책은 보존한다.
                SetWindowPos(window_, nullptr, 0, 0, 0, 0, SWP_SHOWWINDOW | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | (inactive ? SWP_NOACTIVATE : 0));
            }
            if (inactive)
                SetWindowLongPtrW(window_, GWL_EXSTYLE, extended_style);
        }
        else
        {
            ShowWindow(window_, requested_show ? startup.wShowWindow : SW_SHOWDEFAULT);
            // 저장한 배치가 없는 첫 실행(또는 저장 값이 깨져 버린 실행)에도 OS가 고른 실제 배치를 한 번 알린다.
            // 알리지 않으면 앱은 사용자가 창을 움직이거나 끝낼 때까지 저장할 값이 없다 — 그 사이에 끝나면
            // 다음 실행도 또 기본 배치다. 배치가 있는 실행은 위의 초기 메시지가 이미 알렸다.
            post_window_placement();
        }
        main_.track_placement(true);
        apply_requested_window_placement();
        UpdateWindow(window_);
        return run_message_loop();
    }

    int application_window::run_message_loop()
    {
        MSG message {};
        BOOL received {};
        while ((received = GetMessageW(&message, nullptr, 0, 0)) > 0)
        {
            TranslateMessage(&message);
            DispatchMessageW(&message);
            // 신호가 거절된 때는 큐에 메시지가 가득했으므로 이 자리를 반드시 다시 지난다. 창 프로시저로 들여보내 예외의
            // 방벽을 지나게 한다.
            if (window_ != nullptr && request_signal_lost())
                SendMessageW(window_, app_ui_command_request_message, 0, 0);
            repost_refused_signals();
        }
        // -1은 오류다. 이 호출부(hWnd 없음, 유효한 MSG)에서는 문서화된
        // 조건이 성립하지 않는 방어 보강이다 — 그래도 WM_QUIT의 종료
        // 코드와 섞이면 오류가 성공 종료로 위장되므로 갈라 둔다.
        if (received == -1)
        {
            report_runtime_error(make_hresult_error(u8"Failed to retrieve a message from the message loop.", HRESULT_FROM_WIN32(GetLastError())));
            return 1;
        }
        return static_cast<int>(message.wParam);
    }

    LRESULT CALLBACK application_window::static_window_procedure(const HWND window, const UINT message, const WPARAM word_parameter, const LPARAM long_parameter)
    {
        application_window* self {
            reinterpret_cast<application_window*>(GetWindowLongPtrW(window, GWLP_USERDATA)),
        };

        if (message == WM_NCCREATE)
        {
            const auto* creation { reinterpret_cast<const CREATESTRUCTW*>(long_parameter) };
            self = static_cast<application_window*>(creation->lpCreateParams);
            self->window_ = window;
            self->main_.attach_window(window);
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }

        // 예외는 User32 경계를 넘지 못한다 (`guard_window_procedure`).
        if (self != nullptr)
            return guard_window_procedure(*self, window, message, word_parameter, long_parameter, [&] { return self->handle_window_message(message, word_parameter, long_parameter); });
        return DefWindowProcW(window, message, word_parameter, long_parameter);
    }

    // 주 창의 메시지 처리 본체다.
    // 런타임(조립·스레드·프로세스 수명)만 여기서 보고, 나머지는 표면 계층이
    // 이어 본다 — caption chrome → 표면 공통 (win32-surface-design.md).
    LRESULT application_window::handle_window_message(const UINT message, const WPARAM word_parameter, const LPARAM long_parameter)
    {
        if (main_.handle_placement_message(message, word_parameter, long_parameter))
            post_window_placement();
        switch (message)
        {
        case WM_MOVING:
            // 사용자가 창을 끄는 동안 창이 갈 자리를 앱이 고친다 (`window_delegate::on_window_moving`).
            constrain_moving_window(*reinterpret_cast<RECT*>(long_parameter));
            return TRUE;
        case snapshot_wake_message: {
            // 멈춘 worker도 이 신호로 깨운다 (`app_host::faulted`).
            queue_worker_failure();
            apply_main_visibility();
            apply_requested_window_placement();
            apply_requested_topmost();
            // 창을 먼저 맞춘다.
            // popup의 앵커 표면이 있어야 그 위에 배치할 수 있다.
            // 대조 결과는 표면별 현재 콘텐츠와 게시된 콘텐츠의 차이를 반영한다.
            std::vector<surface_content> contents { synchronize_windows() };
            // 도킹 표면도 popup의 앵커가 될 수 있어 popup보다 먼저 맞춘다.
            for (surface_content& docked_content : synchronize_docks())
                contents.push_back(std::move(docked_content));
            // 독립 창의 단추는 창이 선 뒤에 걸 수 있다.
            synchronize_taskbar();
            synchronize_tray();
            synchronize_hotkeys();
            synchronize_webviews();
            // 앱의 frame 훅 안에서 창이 사라졌으면 위에서 모은 표면도 없다.
            if (window_ == nullptr)
                return 0;
            std::vector<input_action> dismissals {};
            for (surface_content& popup_content : synchronize_popups(dismissals))
                contents.push_back(std::move(popup_content));
            contents.push_back(main_surface_content());
            // 무엇을 다시 그릴지 고르는 규칙은 한 곳에 있다.
            // 상호작용·외양 변화는 tree 밖에서 오므로 전부를 깨운다 (5.4).
            //  - **대조를 마친 뒤에 묻는다.** 이 판정도 발행본을 집으므로
            //    인자 자리에 두면 (인자의 평가 순서는 정해져 있지 않다)
            //    대조가 본 frame보다 앞선 것을 보고 마지막 외양을 갱신할 수
            //    있다. 그러면 이번 게시의 테마 변화를 이 wake가 놓친다.
            const bool every_surface { posting_changes_every_surface() };
            invalidate_surfaces(surfaces_to_repaint(contents, every_surface));
            // 대조 결과를 다 쓴 뒤다.
            static_cast<void>(dispatch_popup_dismissals(std::move(dismissals)));
            if (window_ == nullptr)
                return 0;
            // 미룬 배치가 새 tree를 기다리고 있으면 이 게시가 그 tree일 수 있다. `WM_PAINT`는 큐가 빌 때에야
            // 오므로, 끄는 동안 마우스 메시지가 이어지면 창이 그만큼 늦게 따라온다. 바로 그린다.
            if (layered_ && deferred_placements_.empty() == false)
            {
                InvalidateRect(window_, nullptr, FALSE);
                UpdateWindow(window_);
            }
            // 끄는 동안의 커서 모양은 상호작용 발행본이 정한다. 마우스를 잡은 창에는 `WM_SETCURSOR`가 오지
            // 않으므로 발행본이 바뀔 때 잡은 창이 스스로 맞춘다.
            if (every_surface)
            {
                refresh_captured_cursors();
                refresh_control_cursors();
            }
            // 창 밖으로 끌고 나간 항목의 그림이다. 끄는 자리가 바뀔 때마다 발행본이 오므로 여기서 따라간다.
            update_drag_ghost();
            // **예고가 꺼져 있으면 여기서 켠다.** 표면을 골라 깨우는 순간
            // "게시마다 주 창이 그려지며 다시 건다"는 전제가 무너졌다 —
            // popup은 자기 render에서 예고를 걸지 않으므로(5.2), popup의
            // tree만 바뀐 게시는 timer가 꺼져 있으면 아무도 켜지 않아
            // 그 popup의 caret·회전 표시가 첫 그리기 뒤 그대로 멈춘다.
            //  - 이미 걸린 timer는 **건드리지 않는다.** 여기서 다시 걸면
            //    게시가 잦을 때(포인터가 움직이는 동안 발행본이 계속 온다)
            //    tick이 매번 뒤로 밀려 애니메이션이 굶는다. 걸려 있는
            //    동안에는 WM_TIMER의 되걸기가 새 tree의 예고를 집으므로
            //    늦어도 다음 tick에 사슬에 붙는다.
            if (update_timer_armed_ == false)
                arm_update_timer(nullptr, nullptr);
            synchronize_file_dialog();
            if (window_ == nullptr)
                return 0;
            // 앱이 고른 배경 효과다. 테마처럼 frame이 싣는다.
            refresh_backdrop();
            // 창과 popup을 맞춘 뒤에 본다. 새 보조 창의 tree가 있어야 그 안의 칸이 섰는지 안다.
            advance_focus_request();
            // inbox가 차서 되돌려 둔 알림 사건이다. logic이 frame을 냈으니 inbox에 자리가 났을 수 있다 (결정 8).
            if (notification_events().empty() == false)
                deliver_notification_events();
            // 이 신호의 큐는 없다. 신호를 잃은 요청이 있을 때만 비운다.
            handle_requests(message);
            return 0;
        }
        case ui_command_request_message:
        case app_ui_command_request_message:
        case clipboard_request_message:
        case capture_request_message:
            handle_requests(message);
            return 0;
        case key_report_message:
            // 입력기 연결에 먼저 알린다. 아래의 기본 처리는 모달 루프로 들어갈 수 있다.
            for_each_text_input([ticket = static_cast<std::uint64_t>(word_parameter)](tsf_input_session& session) { session.note_input_report(ticket); });
            // 표는 프로세스 안에서 유일하다. 어느 표면의 조합인지는 그 표를 기다리는 표면이 안다.
            //  - 표의 주인을 만나면 곧바로 끝낸다. 기본 처리의 모달 루프가 `windows_`를 바꿔 놓았을 수 있어 더 돌면 안 된다.
            if (main_.alt_chord_reported(static_cast<std::uint64_t>(word_parameter), long_parameter != 0))
                return 0;
            for (const std::unique_ptr<secondary_surface>& secondary : windows_)
                if (secondary->alt_chord_reported(static_cast<std::uint64_t>(word_parameter), long_parameter != 0))
                    return 0;
            for (const std::unique_ptr<docked_surface>& docked : docks_)
                if (docked->alt_chord_reported(static_cast<std::uint64_t>(word_parameter), long_parameter != 0))
                    return 0;
            return 0;
        case text_scale_changed_message:
            refresh_text_scale();
            return 0;
        case WM_PAINT:
            // 앱이 돌리는 모달의 루프에서는 frame이 유일한 차례일 수 있다. 그리는 도중에 요청을 실행하지 않고 신호만 다시 낸다.
            if (request_signal_lost())
                PostMessageW(window_, app_ui_command_request_message, 0, 0);
            repost_refused_signals();
            // 그리지 못하는 주 창은 닫히기를 기다리는 중이다. 앱의 훅이나 상자가 도는 동안 같은 실패를 되풀이하지 않는다.
            if (main_render_failed_)
            {
                ValidateRect(window_, nullptr);
                return 0;
            }
            break;
        case runtime_failure_message:
            deliver_failure();
            return 0;
        case WM_ENABLE:
            // 주 창을 막던 모달 대화상자가 닫혔다. 그동안 미룬 통지를 낸다.
            if (word_parameter != FALSE)
                signal_failures();
            break;
        case WM_TIMER:
            if (word_parameter == runtime_failure_timer_id)
            {
                KillTimer(window_, word_parameter);
                deliver_failure();
                return 0;
            }
            if (word_parameter == focus_request_timer_id)
            {
                KillTimer(window_, word_parameter);
                // frame이 오지 않아도 기한에 버리고 알린다.
                advance_focus_request();
                return 0;
            }
            if (word_parameter == layered_placement_timer_id)
            {
                KillTimer(window_, word_parameter);
                // 기한이 지났으면 다음 그리기가 가진 tree로 낸다 (`deferred_placements::take_ready`).
                // 아직이면 남은 시간만큼 다시 건다.
                if (deferred_placements_.empty() == false)
                {
                    InvalidateRect(window_, nullptr, FALSE);
                    UpdateWindow(window_);
                    arm_layered_placement_timer();
                }
                return 0;
            }
            if (word_parameter == update_timer_id)
            {
                KillTimer(window_, word_parameter);
                update_timer_armed_ = false;
                // 이 시각을 답한 표면만 깨운다.
                // 보조 창 하나의 caret 깜빡임이나 회전 표시가 모든 창을
                // 같은 주기로 끌고 가던 자리다 (rendering.md).
                invalidate_surfaces(update_schedule_.wake());
                // 다음 예고는 **여기서** 다시 건다. 깨운 표면이 실제로
                // 그려지는지에 기대지 않는다 — 최소화된 창은
                // `InvalidateRect`에도 `WM_PAINT`가 오지 않고 popup은 자기
                // render에서 예고를 걸지 않으므로, 그쪽의 render를 기다리면
                // 예고의 사슬이 통째로 끊겨 **다른 창의 caret이 멈춘다.**
                //  - 주 창이 최소화면 소유된 보조 창·popup도 함께 감춰져
                //    보이는 표면이 없다. 그때만 사슬을 놓고, 복원의
                //    `WM_SIZE`가 다시 그리며 그 render가 이어 붙인다.
                //  - 독립 창(`ui_window::independent`)은 주 창과 따로 보이므로
                //    그것이 하나라도 보이면 사슬을 잇는다.
                if (any_surface_showing())
                    arm_update_timer(nullptr, nullptr);
                return 0;
            }
            break;
        case app_close_message:
        case WM_CLOSE:
            // 앱의 통지 훅이나 오류 상자가 돌고 있다. 지금 닫으면 상자가 주인을 잃는다. 훅이 돌아온 뒤에 다시 낸다.
            if (notifying_failure_)
            {
                // 앱이 낸 닫기는 빗장을 비켜 가므로 사용자의 것에 묻히지 않게 한다.
                if (deferred_close_ != app_close_message)
                    deferred_close_ = message;
                return 0;
            }
            // logic이나 input thread가 멈췄다. 누가 어떤 까닭으로 닫든 앱에 먼저 알린다 — 저장하지 않은 일을 지킬 마지막
            // 자리다. 통지가 끝나면 창이 닫힌다 (`deliver_failure`).
            //  - 앱의 닫힘 훅은 거치지 않는다. 낸 메시지를 받을 logic이 없어 창이 영영 닫히지 않는다.
            if (closing_after_failure_ == false && host_ != nullptr && host_->faulted())
            {
                queue_worker_failure();
                signal_failures();
                return 0;
            }
            // 앱이 주 창의 닫힘을 받아 가면(`ui_frame::close`) 그 동작만 내고 아무것도 닫지 않는다. 나머지 창을
            // 어떻게 할지는 앱이 정한다 — 끝내기로 했으면 `ui_command::application_exit`가 이 길을 비켜 온다.
            if (exiting_ == false && request_main_close(message == app_close_message))
                return 0;
            // 스레드를 모두 정리한 뒤에 창을 파괴한다.
            // 창 배치는 종료 신호보다 먼저 게시해야 같은 채널의 순서로 반영된다.
            if (host_ != nullptr)
            {
                // 거두기 전에 표식부터 지운다. 둘째가 이미 정리를 시작한 앱에 인자를 보내지 않는다.
                clear_instance_mark();
                // 알림 영역 아이콘도 지운다. 두면 마우스가 지나갈 때까지 유령 아이콘이 남는다.
                static_cast<void>(tray_.remove());
                // 전역 단축키도 푼다. 창이 사라지면 OS도 거두지만 다른 프로그램이 곧바로 같은 조합을 걸 수 있게 먼저 푼다.
                hotkeys_.release_all();
                // 알림 사건도 더 받지 않는다. 늦게 온 사건은 대기열에 남아 앱에 가지 않는다.
                detach_notification_window(window_);
                // 끝나는 창이 미뤄 둔 배치는 내지 않는다. 화면에 있는 그대로의 배치를 알린다.
                deferred_placements_.clear();
                post_window_placement();
                stop_host();
            }
            // 앱이 낸 닫기도 창을 없앤다. `WM_CLOSE`는 기본 처리가 파괴하지만 앱이 정한 번호에는 그런 처리가 없어,
            // 넘기면 host가 멈춘 창이 남는다.
            if (message == app_close_message)
            {
                // 정리 훅의 모달 중에 창이 먼저 사라졌을 수 있다.
                if (window_ != nullptr)
                    DestroyWindow(window_);
                return 0;
            }
            break;
        case WM_QUERYENDSESSION:
            // 로그오프·재시작·업데이트 재부팅은 WM_CLOSE 없이 창을 거둔다.
            // 저장은 WM_ENDSESSION에서 하고 여기서는 종료에 동의만 한다.
            return TRUE;
        case WM_ENDSESSION:
            // wParam FALSE는 다른 앱이 거부해 종료가 취소된 것이다.
            // TRUE면 WM_CLOSE와 같은 저장·정리 경로를 밟는다 —
            // 안 하면 배치 저장·종료 저장 설계가 가장 흔한 강제 종료에서 통째로 건너뛰어진다.
            // shutdown의 3초 상한은 세션 종료 유예(기본 5초) 안이다.
            if (word_parameter != FALSE && host_ != nullptr)
            {
                clear_instance_mark();
                static_cast<void>(tray_.remove());
                hotkeys_.release_all();
                detach_notification_window(window_);
                deferred_placements_.clear();
                post_window_placement();
                stop_host();
            }
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(word_parameter) == WA_INACTIVE)
            {
                main_.update_caption_hover(caption_button_hover::none);
                // 다른 창으로 넘어간 것도 popup 밖 클릭과 같은 뜻이다.
                static_cast<void>(dismiss_popups(popup_dismiss_reason::activation_changed));
            }
            else
            {
                // 다른 프로그램이 조합을 놓았을 수 있다. 걸지 못한 항목을 한 번씩 다시 건다 (결정 6).
                hotkeys_.reactivated();
                synchronize_hotkeys();
            }
            break;
        case WM_HOTKEY:
            // 건 Alt 조합의 글자 키는 OS가 가져가 창에 오지 않는다. 풀지 않으면 뒤이은 Alt 뗌이 메뉴 막대를 세운다.
            //  - 무장은 키보드 초점 표면에 서고 그 표면은 보조 창일 수 있다. 이 알림은 주 창으로만 와서 모두 푼다.
            main_.cancel_alt_tap();
            for (const std::unique_ptr<secondary_surface>& secondary : windows_)
                secondary->cancel_alt_tap();
            for (const std::unique_ptr<docked_surface>& docked : docks_)
                docked->cancel_alt_tap();
            handle_hotkey(word_parameter);
            return 0;
        case WM_WINDOWPOSCHANGING: {
            if (layered_ == false)
                break;
            // 기본 처리가 먼저 크기 한계(`WM_GETMINMAXINFO`)로 다듬는다. 미룰 크기는 다듬은 값이다.
            const LRESULT result { DefWindowProcW(window_, message, word_parameter, long_parameter) };
            defer_layered_placement(*reinterpret_cast<WINDOWPOS*>(long_parameter));
            return result;
        }
        case WM_SIZE:
            main_.update_caption_hover(caption_button_hover::none);
            // 최소화된 동안 미룬 전체 화면 대조를 창이 되살아난 뒤에 다시 한다. 이 메시지 안에서 바로 하면
            // 되살리는 배치 변경 도중에 창을 또 옮기게 되므로 wake로 넘긴다.
            if (word_parameter != SIZE_MINIMIZED && std::exchange(placement_waits_for_restore_, false))
                signal_snapshot();
            // 레이어드 창의 크기 변경을 미뤄 둔 동안 오는 `WM_SIZE`는 최대화 표식이 바뀐 것을 알릴 뿐 크기는
            // 옛 값이다. 렌더러·metrics는 미룬 배치가 맡는다 (`defer_layered_placement`).
            if (word_parameter != SIZE_MINIMIZED && layered_ && deferred_placements_.empty() == false)
            {
                InvalidateRect(window_, nullptr, FALSE);
                return 0;
            }
            if (word_parameter != SIZE_MINIMIZED)
            {
                if (layered_)
                    layered_frame_size_ = SIZE { LOWORD(long_parameter), HIWORD(long_parameter) };
                // 크기 변경도 popup의 닫힘 계기다.
                static_cast<void>(dismiss_popups(popup_dismiss_reason::surface_resized));
                std::u8string error {};
                if (main_render_failed_ == false && main_.resize_renderer(LOWORD(long_parameter), HIWORD(long_parameter), error) == false)
                    main_.report_render_failure(error);
                post_window_metrics();
                InvalidateRect(window_, nullptr, FALSE);
            }
            return 0;
        case WM_DPICHANGED: {
            set_dpi(HIWORD(word_parameter));
            // 배율을 재정의한 창은 시스템 배율을 따르지 않는다. 배율이 그대로이니 크기도 그대로 둔다.
            if (config_.scale_override > 0.0f)
                return 0;
            // **전체 화면 창에는 제안 사각형을 쓰지 않는다.** OS가 주는 것은
            // 지금 창 사각형에 배율 비를 곱한 값이라, 1920x1080 모니터가
            // 100%에서 150%로 바뀌면 모니터는 그대로인데 창만 2880x1620이
            // 된다. 그 창은 여전히 전체 화면이라 판정이 어디나 `HTCLIENT`고
            // `WS_THICKFRAME`도 없어, 사용자가 넘친 창을 되돌릴 길이 전체
            // 화면 해제밖에 없다. 덮을 자리를 정하는 것은 배율이 아니라
            // 모니터이므로 들어갈 때와 같은 유도로 다시 구한다
            // (`fullscreen_bounds_for`).
            //  - 배율 값 갱신·metrics 게시·popup 다시 맞추기는 두 길이
            //    똑같이 지난다. 달라지는 것은 사각형을 어디서 얻는가뿐이다.
            if (main_.fullscreen())
                static_cast<void>(main_.reapply_fullscreen_bounds());
            // 명시적 배치 전환 중에는 바깥 SetWindowPlacement가 이미 물리 픽셀 크기를 주었다.
            // 첫 표시 전의 배율 변경은 전환이 아니므로 제안 사각형을 그대로 쓴다.
            else if (main_.applying_placement() == false)
            {
                const auto* suggested_rectangle { reinterpret_cast<const RECT*>(long_parameter) };
                SetWindowPos(window_, nullptr, suggested_rectangle->left, suggested_rectangle->top, suggested_rectangle->right - suggested_rectangle->left,
                    suggested_rectangle->bottom - suggested_rectangle->top, SWP_NOACTIVATE | SWP_NOZORDER);
            }
            post_window_metrics();
            // 배율이 바뀌면 popup의 물리 자리·크기도 다시 계산해야 한다.
            //  - 이 대조도 새 tree를 표면에 옮겨 담으므로 **결과를 버리면
            //    안 된다.** 게시의 wake가 아직 큐에 있는 동안 이 메시지가
            //    끼어들면, 여기서 삼킨 tree를 그 wake는 "이미 같다"고 보아
            //    popup이 낡은 채로 남는다.
            std::vector<input_action> dismissals {};
            invalidate_surfaces(surfaces_to_repaint(synchronize_popups(dismissals), false));
            InvalidateRect(window_, nullptr, FALSE);
            refresh_tray_appearance();
            // 이 모니터의 배율이 바뀌었다. 그 모니터 가장자리의 도킹 표면을 새 배율로 다시 푼다.
            refresh_displays();
            static_cast<void>(dispatch_popup_dismissals(std::move(dismissals)));
            return 0;
        }
        case WM_DISPLAYCHANGE:
            // 해상도나 모니터 구성이 바뀌었다.
            //
            // **전체 화면 창만 다시 앉힌다.** 그 사각형은 들어갈 때 한 번
            // 잰 모니터의 것이라, 그 뒤에 화면이 1920x1080에서 1280x720으로
            // 줄거나 덮고 있던 모니터가 빠지면 창만 옛 사각형에 남는다 —
            // 여전히 테두리가 없고 판정은 어디나 `HTCLIENT`라 크기를 되돌릴
            // 길이 전체 화면 해제밖에 없고, "전체 화면은 rcMonitor를 덮는
            // 창"이라는 말도 들어선 순간에만 참이 된다
            // (docs/concepts/window.md).
            //  - 전체 화면이 아니면 **아무것도 하지 않는다.** 통상 창을
            //    화면이 바뀔 때마다 옮기는 것은 사용자의 몫이고, 화면 밖으로
            //    나간 창을 다듬는 것은 이미 OS가 한다.
            if (main_.fullscreen())
                static_cast<void>(main_.reapply_fullscreen_bounds());
            // 주 모니터의 배율이 바뀌었을 수 있다. 알림 영역 그림의 크기가 그것을 따른다.
            refresh_tray_appearance();
            // 모니터가 붙거나 빠졌다. 도킹 표면의 자리를 다시 풀고 앱에 새 목록을 알린다.
            refresh_displays();
            return 0;
        case WM_FONTCHANGE:
            // 글꼴이 설치·삭제되면 캐시의 해석 결과를 비운다.
            // 조회 결과에 소유권이 포함되므로 이미 사용하는 typeface는 살아 있다.
            clear_font_caches();
            invalidate_all_surfaces();
            return 0;
        case WM_SETTINGCHANGE:
        case WM_SYSCOLORCHANGE:
        case WM_DWMCOLORIZATIONCOLORCHANGED:
        case WM_THEMECHANGED: {
            // OS 테마가 바뀌면 `system` 선호가 가리키는 팔레트도 바뀐다.
            // popup·보조 창 표면도 새 팔레트로 다시 칠한다.
            const bool was_reduced { system_.reduce_motion };
            system_ = read_system_appearance();
            if (host_ != nullptr)
            {
                if (app_message changed { observe_appearance() }; changed.empty() == false)
                    host_->post_app_message(std::move(changed));
            }
            publish_platform();
            set_text_render_quality(read_text_render_quality());
            // 텍스트 크기의 변경 알림을 구독하지 못한 환경에서도 설정 변경이 다시 읽게 한다. 같으면 아무 일도 없다.
            refresh_text_scale();
            // 투명 효과·고대비가 바뀌면 배경 효과가 서는지도 바뀐다.
            refresh_backdrop();
            // 작업 표시줄 밝기·고대비가 바뀌면 알림 영역 그림도 다시 고른다.
            refresh_tray_appearance();
            invalidate_all_surfaces();
            // 작업 표시줄을 옮기거나 자동 숨김을 바꾸면 작업 영역이 바뀐다 (`SPI_SETWORKAREA`). 견주어 바뀐 때만 알린다.
            refresh_displays();
            // 움직임 줄이기는 앱의 상태에도 닿는다 (앱이 든 전환·스프링). 그리기에 닿는 갱신을 마친 뒤, 값이 달라졌을
            // 때만 알린다 — 이 메시지는 이 설정이 아닌 일로도 자주 온다.
            if (was_reduced != system_.reduce_motion)
                post_window_metrics();
            return 0;
        }
        case WM_CLIPBOARDUPDATE:
            post_clipboard_change();
            return 0;
        case notification_event_message:
            deliver_notification_events();
            return 0;
        case tray_callback_message:
            handle_tray_callback(word_parameter, long_parameter);
            return 0;
        case WM_COPYDATA: {
            // 같은 이름의 둘째 인스턴스가 보낸 인자다. 표식이 없거나 이 형식의 표식이 아닌 WM_COPYDATA는 기본 처리에 넘긴다.
            const auto* const data { reinterpret_cast<const COPYDATASTRUCT*>(long_parameter) };
            if (instance_property_.empty() || data == nullptr || data->dwData != instance_message_tag)
                break;
            return receive_instance_message(*data);
        }
        case WM_DESTROY:
            static_cast<void>(RemoveClipboardFormatListener(window_));
            text_scale_watcher_.reset();
            // **웹뷰가 가장 먼저다.** 웹뷰는 표면 렌더러가 소유한 visual에
            // 붙어 있어, 그보다 늦게 정리되면 이미 놓인 것을 만진다.
            webviews_.shutdown();
            // WM_CLOSE를 거치지 않은 파괴 경로에서도 스레드를 먼저 정리한다.
            if (host_ != nullptr)
            {
                clear_instance_mark();
                detach_notification_window(window_);
                stop_host();
            }
            // 닫기를 거치지 않은 파괴 경로에서도 알림 영역 아이콘을 지우고 전역 단축키를 푼다. 이미 했으면 할 일이 없다.
            static_cast<void>(tray_.remove());
            hotkeys_.release_all();
            destroy_all_popups();
            destroy_all_secondary_windows();
            // 도킹 표면은 소유자가 없어 주 창과 함께 파괴되지 않는다. 여기서 거둔다.
            destroy_all_docked_surfaces();
            // 창이 사라지면 단추에 걸린 오버레이 아이콘도 더는 쓸 데가 없다.
            taskbar_.forget_all();
            drag_ghost_.destroy();
            main_.detach_window();
            if (quit_on_destroy_)
                PostQuitMessage(exit_code_);
            return 0;
        case WM_NCDESTROY: {
            // 창의 마지막 메시지다.
            // 역참조 고리를 끊어 뒤에 오는 메시지가 곧 사라질 이 객체를
            // 다시 찾지 않게 하고, 소멸자의 안전망이 이미 파괴된 창을
            // 두 번 파괴하지 않도록 `window_`도 함께 비운다.
            //  - 삼키지 않는다. 창의 마지막 정리는 기본 처리의 몫이고,
            //    caption·표면 계층은 이 메시지를 보지 않으므로 곧장 넘긴다.
            const HWND dying { window_ };
            window_ = nullptr;
            SetWindowLongPtrW(dying, GWLP_USERDATA, 0);
            return DefWindowProcW(dying, message, word_parameter, long_parameter);
        }
        default:
            break;
        }

        if (const std::optional<LRESULT> handled { main_.handle_caption_message(message, word_parameter, long_parameter) }; handled.has_value())
            return *handled;
        if (const std::optional<LRESULT> handled { main_.handle_surface_message(message, word_parameter, long_parameter) }; handled.has_value())
            return *handled;
        return DefWindowProcW(window_, message, word_parameter, long_parameter);
    }

    // 수락한 element가 없는 파일 드롭은 경로 순서대로 delegate에 전달한다.
    // delegate가 true를 반환하면 나머지 경로는 전달하지 않는다.
    void application_window::deliver_file_drop(const std::vector<std::u8string>& paths)
    {
        if (host_ == nullptr || environment_.delegate == nullptr)
            return;
        try
        {
            const app_call_scope call { *this };
            for (const std::u8string& path : paths)
                if (host_ == nullptr || environment_.delegate->on_file_dropped(*host_, path))
                    return;
        }
        catch (...)
        {
            // OLE 놓기와 창 프로시저의 경계를 예외가 넘어가지 않게 한다. 남은 경로는 전달하지 않는다.
            report_runtime_error(u8"The file drop delegate threw an exception.");
        }
    }

    // 표면과 popup 닫힘이 낸 액션을 통상 규칙대로 배분한다.
    //  - 부른 표면은 아직 창 프로시저나 COM 호출 안에 있다. 앱 UI 명령은 모달을 돌려도 되고, 그 루프가 새 frame을 대조하면
    //    부른 표면이 사라진다. 그래서 명령만 주 창의 다음 차례로 미룬다. 나머지는 메시지 고리를 돌지 않아 여기서 처리한다.
    void application_window::dispatch_action(input_action action)
    {
        distribute_action(std::move(action), app_command_turn::next);
    }

    // 주 창 자신의 차례에 난 액션(닫기 훅, 알림 영역, 전역 단축키, 클립보드 신호)은 미루지 않고 `now`로 부른다. 끝나는 길에
    // 있으면 다음 차례가 오지 않는다.
    void application_window::distribute_action(input_action action, const app_command_turn turn)
    {
        if (auto* const message { std::get_if<app_message>(&action) }; message != nullptr)
        {
            if (host_ != nullptr && message->empty() == false)
                host_->post_app_message(std::move(*message));
            return;
        }
        if (const auto* const command { std::get_if<ui_command>(&action) }; command != nullptr)
        {
            execute_ui_command(*command);
            return;
        }
        if (auto* const app_command { std::get_if<app_ui_command>(&action) }; app_command != nullptr)
        {
            if (turn == app_command_turn::next)
                defer_app_ui_command(std::move(*app_command));
            else
                run_app_ui_command(*app_command);
            return;
        }
        if (auto* const copy { std::get_if<clipboard_copy_request>(&action) }; copy != nullptr)
        {
            execute_clipboard_request(clipboard_request { std::move(*copy) }, turn);
            return;
        }
        if (const auto* const paste { std::get_if<clipboard_paste_request>(&action) }; paste != nullptr)
        {
            execute_clipboard_request(clipboard_request { *paste }, turn);
            return;
        }
        if (auto* const files { std::get_if<clipboard_files_copy_request>(&action) }; files != nullptr)
        {
            execute_clipboard_request(clipboard_request { std::move(*files) }, turn);
            return;
        }
        if (const auto* const read { std::get_if<clipboard_files_paste_request>(&action) }; read != nullptr)
        {
            execute_clipboard_request(clipboard_request { *read }, turn);
            return;
        }
        if (const auto* const shot { std::get_if<capture_request>(&action) }; shot != nullptr)
        {
            execute_capture(*shot);
            return;
        }
        if (const auto* const record { std::get_if<record_request>(&action) }; record != nullptr)
            execute_record(*record);
    }

    void application_window::execute_ui_command(const ui_command command, const bool from_app)
    {
        switch (command)
        {
        case ui_command::window_minimize:
            PostMessageW(window_, WM_SYSCOMMAND, SC_MINIMIZE, 0);
            return;
        case ui_command::window_toggle_maximize:
            PostMessageW(window_, WM_SYSCOMMAND, IsZoomed(window_) ? SC_RESTORE : SC_MAXIMIZE, 0);
            return;
        case ui_command::window_toggle_fullscreen:
            // 최소화·최대화·닫기와 달리 OS에 맡길 명령이 없다. 스타일·자리·
            // 갈무리를 우리가 함께 바꾸는 상태 전환이라 표면이 그 자리에서 한다.
            //
            // 배치를 알리는 것도 여기다. 들어가고 나오는 것 자체가 **저장할
            // 값의 변화**이고(전체 화면 여부는 배치에 실려 저장된다), 이 전환의
            // `WM_SIZE`는 최대화 전환으로 세지 않아 아무도 알리지 않는다.
            change_fullscreen(main_.fullscreen() == false);
            return;
        case ui_command::window_close:
            post_close(from_app ? app_close_message : WM_CLOSE);
            return;
        case ui_command::text_edit_menu:
            return;
        case ui_command::focus_toasts:
            // controller의 명령이라 UI thread에서는 할 일이 없다.
            break;
        case ui_command::application_exit:
            // 닫힘 훅을 비켜 간다 — 훅을 단 앱이 정말로 끝내는 길이다.
            exiting_ = true;
            post_close(WM_CLOSE);
            return;
        }
    }

    // 주 창의 닫힘 요청을 앱의 훅(`ui_frame::close`)에 넘긴다. 훅이 없으면 거짓이라 지금처럼 끝낸다.
    //  - 게시된 frame당 한 번만 낸다 (보조 창의 `close`와 같은 빗장). 같은 frame에 거듭 온 요청은 삼킨다.
    //    앱이 낸 닫기(`app_host::post_ui_command`)는 빗장을 비켜 간다 — 사용자의 거듭된 입력이 아니고, 삼키면 다시 낼
    //    주체가 없다.
    bool application_window::request_main_close(const bool from_app)
    {
        const std::shared_ptr<const ui_frame> frame { host_ != nullptr ? host_->acquire_frame() : nullptr };
        if (frame == nullptr || frame->close == nullptr)
            return false;
        if (close_requested_frame_ == frame && from_app == false)
            return true;
        close_requested_frame_ = frame;
        try
        {
            distribute_action(frame->close(), app_command_turn::now);
        }
        catch (...)
        {
            report_runtime_error(u8"The main window close action threw an exception.");
        }
        return true;
    }

    void application_window::run_app_ui_command(const app_ui_command& command)
    {
        if (host_ == nullptr || environment_.delegate == nullptr)
            return;
        const app_call_scope call { *this };
        // 명령마다 거둔다. 새면 함께 꺼낸 나머지 명령을 잃는다.
        try
        {
            environment_.delegate->execute_app_ui_command(*host_, command);
        }
        catch (...)
        {
            report_runtime_error(u8"The app UI command delegate threw an exception.");
        }
    }

    // 앱 UI 명령을 주 창의 다음 차례로 미룬다.
    //  - host의 큐에 넣지 않는다. 그 큐는 다른 thread의 요청을 나르는 자리다. popup 닫힘은 한 번 낸 뒤 다시 묻지 않으므로,
    //    버려지면 popup이 닫히지 않는다. 그래서 이 목록에는 상한도 없다.
    void application_window::defer_app_ui_command(app_ui_command command)
    {
        if (host_ == nullptr || environment_.delegate == nullptr)
            return;
        deferred_app_ui_commands_.push_back(std::move(command));
        static_cast<void>(post_signal(window_, app_ui_command_request_message, *request_signal_lost_));
    }

    // 미룬 명령이 host 명령보다 먼저다. 각 줄에서는 모달이 연 다음 차례에도 먼저 낸 명령이 앞선다.
    void application_window::run_waiting_app_ui_commands()
    {
        const auto drain = [this](app_command_batch& batch, std::vector<app_ui_command> incoming) {
            // 보통은 꺼낸 묶음을 그대로 쓴다. 실행 중에 새 신호를 받았으면 남은 명령 뒤에 잇는다.
            if (batch.next == batch.commands.size())
                batch = app_command_batch { std::move(incoming) };
            else
                batch.commands.insert(batch.commands.end(), std::make_move_iterator(incoming.begin()), std::make_move_iterator(incoming.end()));

            while (host_ != nullptr && batch.next < batch.commands.size())
            {
                // 호출 안의 모달이 묶음을 바꾸거나 비울 수 있어 실행할 명령은 먼저 빼 둔다.
                const app_ui_command command { std::move(batch.commands[batch.next++]) };
                run_app_ui_command(command);
            }
            batch = {};
        };
        drain(deferred_batch_, std::exchange(deferred_app_ui_commands_, {}));
        if (host_ != nullptr)
            drain(host_batch_, host_->take_app_ui_commands());
    }

    bool application_window::request_signal_lost() const noexcept
    {
        return request_signal_lost_ != nullptr && request_signal_lost_->load();
    }

    // 신호가 온 큐를 비운다. 요청은 넣은 순서대로 꺼내 실행한다.
    //  - 게시하지 못한 신호가 있었으면 네 큐를 함께 비운다. 요청은 큐에 남아 있지만 어느 큐의 신호를 잃었는지는 모르고, 그
    //    큐의 다음 신호는 오지 않을 수 있다.
    //  - 표시는 비우기 전에 내린다. 비우는 동안 잃은 신호는 다음 차례가 본다.
    //  - 앞 요청이 돌린 모달 안에서 host가 멈출 수 있어 큐마다 다시 본다.
    void application_window::handle_requests(const UINT signal)
    {
        repost_refused_signals();
        const bool every_queue { request_signal_lost_ != nullptr && request_signal_lost_->exchange(false) };
        if (host_ != nullptr && (every_queue || signal == ui_command_request_message))
            for (const app_host::ui_command_request& request : host_->take_ui_command_requests())
                execute_ui_command(request.command, request.from_app);
        if (every_queue || signal == app_ui_command_request_message)
            run_waiting_app_ui_commands();
        if (host_ != nullptr && (every_queue || signal == clipboard_request_message))
            for (const clipboard_request& request : host_->take_clipboard_requests())
                execute_clipboard_request(request, app_command_turn::now);
        if (host_ != nullptr && (every_queue || signal == capture_request_message))
            for (capture_command& request : host_->take_capture_requests())
                std::visit([this](auto&& value) { distribute_action(input_action { std::move(value) }, app_command_turn::now); }, std::move(request));
    }

    // frame과 미룬 대조를 다시 볼 차례를 청한다.
    void application_window::signal_snapshot() noexcept
    {
        if (window_ != nullptr && snapshot_signal_lost_ != nullptr)
            static_cast<void>(post_signal(window_, snapshot_wake_message, *snapshot_signal_lost_));
    }

    // 자기 닫기를 다음 차례로 넘긴다. 게시하지 못하면 다시 낼 때까지 들고 있는다.
    //  - 앱이 낸 종료와 닫기는 다시 낼 주체가 없다. 종료는 `exiting_`까지 세운 뒤라, 잃으면 창은 남고 나중에 사용자가 닫을 때
    //    앱의 닫힘 훅만 건너뛴다.
    //  - 앱이 낸 닫기는 빗장을 비켜 가므로 사용자의 것에 묻히지 않게 한다 (`deferred_close_`와 같다).
    void application_window::post_close(const UINT message) noexcept
    {
        if (window_ != nullptr && PostMessageW(window_, message, 0, 0) == FALSE && refused_close_ != app_close_message)
            refused_close_ = message;
    }

    // 메시지 큐가 가득 차 게시하지 못한 신호를 다시 낸다. 요청의 신호는 `handle_requests`의 몫이다.
    //  - 메시지 고리의 매 바퀴와, 앱이 돌리는 모달의 루프에서도 오는 주 창의 그리기와 신호에서 부른다.
    //  - 쌓인 일을 여기서 실행하지 않는다. 게시만 하므로 도는 동안 표면의 목록이 바뀌지 않는다.
    void application_window::repost_refused_signals() noexcept
    {
        if (window_ == nullptr)
            return;
        if (snapshot_signal_lost_ != nullptr && snapshot_signal_lost_->exchange(false))
            signal_snapshot();
        if (const UINT close { std::exchange(refused_close_, 0u) }; close != 0)
            post_close(close);
        repost_refused_notification_signal();
        main_.repost_refused_signals();
        for (const std::unique_ptr<secondary_surface>& secondary : windows_)
            secondary->repost_refused_signals();
        for (const std::unique_ptr<docked_surface>& docked : docks_)
            docked->repost_refused_signals();
        for (const std::unique_ptr<popup_surface>& popup : popups_)
            popup->repost_refused_signals();
    }

    void application_window::stop_native_delegate()
    {
        if (native_delegate_started_ && host_ != nullptr && environment_.delegate != nullptr)
        {
            native_delegate_started_ = false;
            // 앱의 정리 훅이 던져도 thread를 멈추고 종료 저장을 마치는 일은 이어진다 (`stop_host`).
            try
            {
                environment_.delegate->on_native_window_destroying(*host_);
            }
            catch (...)
            {
                report_runtime_error(u8"The native window delegate threw an exception.");
            }
        }
    }

    // 스레드를 정리하고 host에서 손을 뗀다. 닫기, 세션 종료, 창 파괴가 함께 쓴다.
    //  - 객체는 놓지 않는다. 앱의 훅이 모달을 돌리는 사이에도 불려, 훅이 돌아와 쥔 참조를 다시 쓸 수 있다 (`owned_host_`).
    void application_window::stop_host()
    {
        stop_native_delegate();
        // 정리 훅의 모달 중에 다른 길이 먼저 끝냈다.
        if (host_ == nullptr)
            return;
        host_->shutdown();
        // 종료 저장이 던졌을 수 있다. 앱의 훅은 이미 정리에 들어갔으므로 진단만 남긴다.
        if (host_->faulted() && worker_failure_queued_ == false)
            report_runtime_error(host_->fault_message());
        host_ = nullptr;
        // 끝나는 창에는 다음 차례가 없다.
        deferred_app_ui_commands_.clear();
    }

    // popup이 붙는 표면이다.
    // 앵커 id가 비어 있으면 주 창이고, 가리키는 보조 창이 없으면 nullptr다
    // (아직 만들어지지 않았거나 이미 닫힌 창이다).
    window_surface* application_window::anchor_surface(const std::u8string& anchor)
    {
        if (anchor.empty())
            return &main_;
        if (auto* const popup { find_popup(anchor) }; popup != nullptr)
            return popup;
        if (auto* const secondary { find_secondary(anchor) }; secondary != nullptr)
            return secondary;
        return find_docked(anchor);
    }

    // 표면 하나가 keyboard focus를 잃었다.
    // 그 표면과 **그 표면에 붙은 popup들**의 텍스트 초점을 거둔다.
    // 초점이 popup에 있으면 앵커 창의 이벤트만으로는 id가 달라 거둬지지
    // 않고, 그대로 두면 다음에 focus를 얻은 창에서 친 글자가 popup의
    // 박스로 간다 (popup-ime-design.md).
    //  - popup을 닫지는 않는다. 텍스트 칸이 있는 popup은 명시적인
    //    취소로만 닫혀야 한다.
    void application_window::surface_focus_lost(const std::u8string& surface)
    {
        if (host_ == nullptr)
            return;
        host_->post_raw_input(surface_focus_lost_event { surface });
        for (const std::unique_ptr<popup_surface>& popup : popups_)
            if (anchored_popup(surface, popup->id()) != nullptr)
                host_->post_raw_input(surface_focus_lost_event { popup->id() });
    }

    // 표면 하나가 keyboard focus를 얻었다.
    // 상실과 달리 붙은 popup에 퍼뜨리지 않는다 — 이것이 답하는 질문은
    // "어느 **창**이 활성인가"이고 popup은 창 초점을 받지 못한다
    // (active-surface-design.md).
    void application_window::surface_focus_gained(const std::u8string& surface)
    {
        if (host_ == nullptr)
            return;
        host_->post_raw_input(surface_focus_gained_event { surface });
    }

    // 이 앵커에 붙은 popup 표면 중 id가 같은 것이다.
    // popup은 keyboard focus를 받지 못해 자기 TSF session이 없다 —
    // 앵커 표면의 session이 이것으로 popup의 tree와 창을 함께 본다
    // (popup-ime-design.md).
    //  - 빈 id는 주 창을 가리키므로 popup일 수 없다.
    const window_surface* application_window::surface_by_id(const std::u8string& id) const noexcept
    {
        if (id.empty())
            return &main_;
        for (const std::unique_ptr<secondary_surface>& secondary : windows_)
            if (secondary->id() == id)
                return secondary.get();
        for (const std::unique_ptr<docked_surface>& docked : docks_)
            if (docked->id() == id)
                return docked.get();
        for (const std::unique_ptr<popup_surface>& popup : popups_)
            if (popup->id() == id)
                return popup.get();
        return nullptr;
    }

    const window_surface* application_window::surface_of_window(const HWND window) const noexcept
    {
        if (window == nullptr)
            return nullptr;
        if (main_.window() == window)
            return &main_;
        for (const std::unique_ptr<secondary_surface>& secondary : windows_)
            if (secondary->window() == window)
                return secondary.get();
        for (const std::unique_ptr<docked_surface>& docked : docks_)
            if (docked->window() == window)
                return docked.get();
        for (const std::unique_ptr<popup_surface>& popup : popups_)
            if (popup->window() == window)
                return popup.get();
        return nullptr;
    }

    namespace {
        void show_startup_error(const std::u8string& error, const window_config& config)
        {
            const std::wstring wide_error { diagnostic_text(error) };
            OutputDebugStringW(wide_error.c_str());
            OutputDebugStringW(L"\n");
            if (config.smoke_test)
                return;

            // 제목·앞글은 앱이 준 것을 쓴다 (`startup_error_config`).
            // 변환에 실패한 값은 없는 것으로 본다 — 시작 실패를 알리는 자리에서
            // 설정 문자열 하나 때문에 상자를 못 띄우면 안 된다.
            std::wstring title { L"luil startup error" };
            if (const auto wide_title { utf8_to_utf16(config.startup_error.title) }; config.startup_error.title.empty() == false && wide_title.value.has_value())
                title = *wide_title.value;
            std::wstring text { wide_error };
            if (const auto wide_preface { utf8_to_utf16(config.startup_error.preface) }; config.startup_error.preface.empty() == false && wide_preface.value.has_value())
                text = *wide_preface.value + L"\n\n" + text;
            show_error_box(nullptr, text, title);
        }
    }

    cursor_handle load_system_cursor(const system_cursor cursor) noexcept
    {
        const wchar_t* name { IDC_ARROW };
        switch (cursor)
        {
        case system_cursor::hand:
            name = IDC_HAND;
            break;
        case system_cursor::text:
            name = IDC_IBEAM;
            break;
        case system_cursor::wait:
            name = IDC_WAIT;
            break;
        case system_cursor::not_allowed:
            name = IDC_NO;
            break;
        case system_cursor::resize_horizontal:
            name = IDC_SIZEWE;
            break;
        case system_cursor::resize_vertical:
            name = IDC_SIZENS;
            break;
        case system_cursor::resize_all:
            name = IDC_SIZEALL;
            break;
        case system_cursor::cross:
            name = IDC_CROSS;
            break;
        case system_cursor::help:
            name = IDC_HELP;
            break;
        case system_cursor::arrow:
        default:
            break;
        }
        return cursor_handle { LoadCursorW(nullptr, name) };
    }

    cursor_handle load_cursor_resource(const int resource_id) noexcept
    {
        return cursor_handle { LoadCursorW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(resource_id)) };
    }

    int run_application_window(const window_config& config, const window_environment& environment)
    {
        // Skia의 첫 사용보다 앞이어야 한다 (skia_setup.h). 이 줄보다 앞에 아무것도 두지 않는다.
        prepare_skia();
        std::u8string error {};
        if (verify_embedded_resources(error) == false)
        {
            show_startup_error(error, config);
            return 1;
        }

        // 창이 쓰는 COM 개체보다 먼저 서고 나중에 사라진다. 앱이 먼저 세운 STA가 있으면 그 위에 한 겹 더할 뿐이다.
        const com_sta_scope com {};
        if (com.succeeded() == false)
        {
            show_startup_error(u8"The thread that runs the window could not become a COM single-threaded apartment. It must not be initialized as a multithreaded apartment before run_application_window.", config);
            return 1;
        }

        // 앱 식별은 창보다 먼저다. 창이 서는 순간 작업 표시줄이 프로세스의 AUMID로 단추를 묶는다.
        //  - 규칙 밖의 id는 시작 실패다 (잘못된 터치 설정과 같다). 조용히 넘기면 앱은 알림이 서는 줄 안다.
        //  - 레지스트리 쓰기 같은 OS 실패는 시작을 막지 않는다. 그때 알림이 `unsupported`이고 `show_notification`이 그 글을 든다.
        if (config.identity.id.empty() == false)
        {
            if (app_identity_id_valid(config.identity.id) == false)
            {
                show_startup_error(u8"The app identity id must be 1 to 128 UTF-16 code units without spaces, control characters or backslashes.", config);
                return 1;
            }
            if (config.smoke_test == false)
            {
                // 알림 클릭이 띄운 실행이면 활성화기의 첫 눌림이 `launched`다.
                if (const std::optional<std::vector<std::u8string>> arguments { command_line_arguments() }; arguments.has_value())
                    set_notification_launch(notification_launch(*arguments));
                if (const platform_result applied { apply_app_identity(config.identity, config.caption.title) }; applied.ok() == false)
                {
                    if (const auto wide_error { utf8_to_utf16(applied.error) }; wide_error.value.has_value())
                    {
                        OutputDebugStringW(wide_error.value->c_str());
                        OutputDebugStringW(L"\n");
                    }
                }
            }
        }

        // 실행 module은 여기서 스스로 얻는다.
        // 소비자의 wWinMain이 Win32 타입을 라이브러리에 나를 필요가 없다.
        application_window window { GetModuleHandleW(nullptr), config, environment };
        if (window.create(error) == false)
        {
            show_startup_error(error, config);
            if (config.smoke_test && renderer_mode_requires_gpu(config.renderer))
                return direct3d_unavailable_exit_code;
            return 1;
        }
        return window.run();
    }

    void enable_per_monitor_dpi_awareness() noexcept
    {
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    }

    com_sta_scope::com_sta_scope() noexcept
        // OleInitialize가 같은 STA를 함께 세우고 OLE 서비스(drag & drop)를 더한다.
        // CoInitializeEx만으로는 RegisterDragDrop이 서지 않는다.
        : succeeded_ { SUCCEEDED(OleInitialize(nullptr)) }
    {
    }

    com_sta_scope::~com_sta_scope()
    {
        if (succeeded_)
            OleUninitialize();
    }

    bool com_sta_scope::succeeded() const noexcept
    {
        return succeeded_;
    }

    std::optional<std::vector<std::u8string>> command_line_arguments()
    {
        int argument_count { 0 };
        LPWSTR* wide_arguments { CommandLineToArgvW(GetCommandLineW(), &argument_count) };
        if (wide_arguments == nullptr)
            return std::nullopt;

        std::vector<std::u8string> arguments {};
        arguments.reserve(static_cast<std::size_t>(argument_count));
        for (int index = 0; index < argument_count; ++index)
        {
            auto conversion { utf16_to_utf8(wide_arguments[index]) };
            if (conversion.value.has_value() == false)
            {
                LocalFree(wide_arguments);
                return std::nullopt;
            }
            arguments.push_back(std::move(*conversion.value));
        }
        LocalFree(wide_arguments);
        return arguments;
    }
}

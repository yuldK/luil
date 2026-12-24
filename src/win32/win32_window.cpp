#include "luil/win32/win32_window.h"

#include "host/docked_placement.h"
#include "host/file_dialog_gate.h"
#include "host/focus_request_tracker.h"
#include "host/font_registry.h"
#include "host/popup_reconcile.h"
#include "host/registry_font_resolver.h"
#include "host/scale_override.h"
#include "host/screen_position.h"
#include "host/surface_invalidate.h"
#include "host/system_appearance_observer.h"
#include "host/webview_layout.h"
#include "luil/ui/draw_primitives.h"
#include "luil/ui/font_scale.h"
#include "luil/ui/webview_element.h"
#include "text/skia_setup.h"
#include "win32/app_identity.h"
#include "win32/backdrop.h"
#include "win32/caption_surface.h"
#include "win32/composition_device.h"
#include "win32/docked_surface.h"
#include "win32/dpi_scale.h"
#include "win32/drag_ghost_window.h"
#include "win32/embedded_assets.h"
#include "win32/error_box.h"
#include "win32/file_dialog.h"
#include "win32/hotkey_win32.h"
#include "win32/instance_message.h"
#include "win32/jump_list.h"
#include "win32/layered_placement.h"
#include "win32/notification_win32.h"
#include "win32/popup_surface.h"
#include "win32/secondary_surface.h"
#include "win32/skia_renderer.h"
#include "win32/surface_input.h"
#include "win32/taskbar_button.h"
#include "win32/text_scale.h"
#include "win32/tray_icon_win32.h"
#include "win32/utf8.h"
#include "win32/webview_host.h"
#include "win32/win32_clipboard.h"
#include "win32/win32_drop.h"
#include "win32/win32_error.h"
#include "win32/win32_image_clipboard.h"
#include "win32/window_messages.h"
#include "win32/window_mode.h"
#include "win32/window_surface.h"

#include "include/core/SkFont.h"
#include "include/core/SkTypeface.h"

#include <windows.h>

#include <dwmapi.h>
#include <objbase.h>
#include <shellapi.h>
#include <shellscalingapi.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <deque>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>

namespace luil::win32 {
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

        struct initial_window_placement
        {
            window_placement placement {};
            RECT screen_bounds {};
            std::uint32_t dpi { 96 };
        };

        // 저장 배치를 만들 창의 화면 사각형으로 옮긴다. 주 창과 보조 창이 같은 규칙을 쓴다.
        //  - 최소 크기는 논리 픽셀이고 창에 실제 적용할 DPI로 견준다.
        [[nodiscard]] std::optional<initial_window_placement> resolve_initial_placement(const window_placement& placement, const int minimum_width, const int minimum_height, const float scale_override) noexcept
        {
            if (placement.valid() == false || placement_in_screen_range(placement) == false)
                return std::nullopt;
            RECT bounds { placement.x, placement.y, placement.x + placement.width, placement.y + placement.height };
            const HMONITOR monitor { MonitorFromRect(&bounds, MONITOR_DEFAULTTONULL) };
            MONITORINFO information {};
            information.cbSize = sizeof(information);
            UINT dpi_x { 96 };
            UINT dpi_y { 96 };
            if (monitor == nullptr || GetMonitorInfoW(monitor, &information) == FALSE || FAILED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpi_x, &dpi_y)))
                return std::nullopt;
            dpi_x = dpi_with_override(dpi_x, scale_override);
            if (placement.width < MulDiv(minimum_width, static_cast<int>(dpi_x), 96) || placement.height < MulDiv(minimum_height, static_cast<int>(dpi_x), 96))
                return std::nullopt;

            // WINDOWPLACEMENT는 작업 영역 좌표지만 CreateWindowEx는 화면 좌표다.
            // 작업 표시줄이 왼쪽·위에 있어도 저장한 자리로 돌아가도록 한 번만 옮긴다.
            const workspace_offset offset {
                workspace_offset_for({ information.rcMonitor.left, information.rcMonitor.top, information.rcMonitor.right, information.rcMonitor.bottom }
                    , { information.rcWork.left, information.rcWork.top, information.rcWork.right, information.rcWork.bottom }),
            };
            const long long screen_x { static_cast<long long>(placement.x) + offset.x };
            const long long screen_y { static_cast<long long>(placement.y) + offset.y };
            constexpr long long minimum { std::numeric_limits<int>::min() };
            constexpr long long maximum { std::numeric_limits<int>::max() };
            if (screen_x < minimum || screen_y < minimum || screen_x + placement.width > maximum || screen_y + placement.height > maximum)
                return std::nullopt;
            bounds = { static_cast<LONG>(screen_x), static_cast<LONG>(screen_y), static_cast<LONG>(screen_x + placement.width), static_cast<LONG>(screen_y + placement.height) };
            if (MonitorFromRect(&bounds, MONITOR_DEFAULTTONULL) != monitor)
                return std::nullopt;
            return initial_window_placement { placement, bounds, dpi_x };
        }

        [[nodiscard]] std::optional<initial_window_placement> resolve_initial_placement(const window_config& config) noexcept
        {
            if (config.initial_placement.has_value() == false)
                return std::nullopt;
            return resolve_initial_placement(*config.initial_placement, config.minimum_client_width, config.minimum_client_height, config.scale_override);
        }

        constexpr int direct3d_unavailable_exit_code { 77 };
        // `WM_APP` 신호의 번호는 window_messages.h의 번호표에 있다.
        // tree가 next_update로 예고한 "다음에 그림이 달라지는 시각"에 다시 그리기 위한 timer다.
        // 매 render가 남은 시간을 다시 계산해 하나만 걸므로 반복 timer가 아니어도 이어진다.
        // 예고가 없으면 timer도 없다.
        //  - 평소에는 이벤트가 있을 때만 그린다.
        constexpr UINT_PTR update_timer_id { 1 };
        // 들고 있는 초점 요청의 기한이다 (deferred-focus-design.md).
        constexpr UINT_PTR focus_request_timer_id { 2 };
        // 레이어드 표시에서 미룬 배치가 새 tree를 기다리는 기한이다 (`layered_placement_timeout`).
        //  - 3은 표면의 커서 숨김 timer다 (window_surface.cpp). 같은 창에 걸리므로 겹치지 않게 둔다.
        constexpr UINT_PTR layered_placement_timer_id { 4 };
        // 실행 중 실패의 통지를 다시 해 보는 timer다. 메시지 큐가 가득 차 `runtime_failure_message`를 게시하지 못했거나 OS의
        // 모달 루프가 돌고 있을 때 건다. popup의 timer(5)와도 겹치지 않는다.
        constexpr UINT_PTR runtime_failure_timer_id { 6 };
        constexpr UINT runtime_failure_retry_milliseconds { 100 };
        // 현재 이하의 시각을 예고한 표면의 지연이다. 회전 표시의 16ms 미래 예고는 여유 15ms를 더한 31ms다.
        constexpr std::chrono::milliseconds continuous_repaint_interval { 33 };

        // OS의 앱 모드가 밝은지다.
        // 값을 읽지 못하면 어두운 쪽으로 본다.
        [[nodiscard]] bool read_system_prefers_light_theme() noexcept
        {
            DWORD value { 0 };
            DWORD size { sizeof(value) };
            const LSTATUS status {
                RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &value, &size),
            };
            return status == ERROR_SUCCESS && value != 0;
        }

        // 설정 앱의 "투명 효과"다. 끄면 DWM이 배경 효과를 단색으로 그리므로 우리도 바탕을 불투명하게 칠한다.
        //  - 값이 없으면 켜져 있는 것이다 (설정을 한 번도 바꾸지 않은 계정).
        [[nodiscard]] bool read_transparency_enabled() noexcept
        {
            DWORD value { 1 };
            DWORD size { sizeof(value) };
            const LSTATUS status {
                RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"EnableTransparency", RRF_RT_REG_DWORD, nullptr, &value, &size),
            };
            return status != ERROR_SUCCESS || value != 0;
        }

        [[nodiscard]] bool read_high_contrast_enabled() noexcept
        {
            HIGHCONTRASTW high_contrast {};
            high_contrast.cbSize = sizeof(high_contrast);
            return FALSE != SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(high_contrast), &high_contrast, 0) && (high_contrast.dwFlags & HCF_HIGHCONTRASTON) != 0;
        }

        // 움직임 줄이기다. 설정 앱의 "애니메이션 효과"를 끄면 클라이언트 영역 애니메이션이 꺼진다.
        //  - 읽지 못하면 움직임을 둔다 (지금까지의 그림).
        [[nodiscard]] bool read_reduce_motion() noexcept
        {
            BOOL animation { TRUE };
            return SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animation, 0) != FALSE && animation == FALSE;
        }

        // OS의 글꼴 다듬기 설정이다.
        // ClearType이면 LCD 서브픽셀, 아니면(접근성으로 껐거나 표준 다듬기) 회색조다.
        [[nodiscard]] text_render_quality read_text_render_quality() noexcept
        {
            BOOL smoothing { FALSE };
            if (SystemParametersInfoW(SPI_GETFONTSMOOTHING, 0, &smoothing, 0) == FALSE || smoothing == FALSE)
                return text_render_quality::grayscale;
            UINT type { FE_FONTSMOOTHINGSTANDARD };
            if (SystemParametersInfoW(SPI_GETFONTSMOOTHINGTYPE, 0, &type, 0) == FALSE)
                return text_render_quality::grayscale;
            return type == FE_FONTSMOOTHINGCLEARTYPE ? text_render_quality::subpixel_lcd : text_render_quality::grayscale;
        }

        [[nodiscard]] ui_color read_system_color(const int index) noexcept
        {
            const DWORD value { GetSysColor(index) };
            return make_ui_color(GetRValue(value), GetGValue(value), GetBValue(value));
        }

        // OS가 지금 쓰는 accent다 (DWM 창 색소, 0xAARRGGBB).
        // 읽지 못하면 빈 값이고 시스템 accent 항목이 서지 않는다 —
        // `u8"system"`을 고른 앱은 기본색으로 물러선다.
        [[nodiscard]] std::optional<ui_color> read_system_accent_color() noexcept
        {
            DWORD color { 0 };
            BOOL opaque_blend { FALSE };
            if (FAILED(DwmGetColorizationColor(&color, &opaque_blend)))
                return std::nullopt;
            // 알파는 합성이 무시하므로 그대로 넘긴다.
            return static_cast<ui_color>(color);
        }

        // 고대비 테마가 실제로 고른 색이다.
        // 고대비는 검정 바탕만이 아니라 흰 바탕·사용자 지정 색이 있어
        // 하드코딩하면 "고대비 흰색" 사용자에게 정반대 화면이 나온다.
        [[nodiscard]] high_contrast_colors read_high_contrast_colors() noexcept
        {
            return high_contrast_colors {
                .window_background = read_system_color(COLOR_WINDOW),
                .window_foreground = read_system_color(COLOR_WINDOWTEXT),
                .highlight_background = read_system_color(COLOR_HIGHLIGHT),
                .highlight_foreground = read_system_color(COLOR_HIGHLIGHTTEXT),
                .emphasis = read_system_color(COLOR_HOTLIGHT),
                .button_background = read_system_color(COLOR_BTNFACE),
                .button_foreground = read_system_color(COLOR_BTNTEXT),
                .disabled_foreground = read_system_color(COLOR_GRAYTEXT),
            };
        }

        [[nodiscard]] system_appearance read_system_appearance() noexcept
        {
            const bool contrast { read_high_contrast_enabled() };
            return {
                .prefers_light = read_system_prefers_light_theme(),
                .high_contrast = contrast,
                .contrast_colors = contrast ? read_high_contrast_colors() : high_contrast_colors {},
                .accent = read_system_accent_color(),
                .reduce_motion = read_reduce_motion(),
                .transparency = read_transparency_enabled(),
            };
        }

        // 사용자와 디버거에 보일 진단 글이다. 옮기지 못한 글은 고정 글로 대신해 실패 자체는 늘 알린다.
        [[nodiscard]] std::wstring diagnostic_text(const std::u8string& error)
        {
            if (auto converted { utf8_to_utf16(error) }; converted.value.has_value() && converted.value->empty() == false)
                return std::move(*converted.value);
            return L"An error occurred, but its description could not be read.";
        }

        // 이 thread가 OS의 끌기·크기 조절이나 메뉴 루프 안에 있는가다. 그 루프는 주 창을 막지 않는다.
        [[nodiscard]] bool in_system_modal_loop() noexcept
        {
            GUITHREADINFO information {};
            information.cbSize = sizeof(information);
            constexpr DWORD loops { GUI_INMOVESIZE | GUI_INMENUMODE | GUI_POPUPMENUMODE | GUI_SYSTEMMENUMODE };
            return GetGUIThreadInfo(GetCurrentThreadId(), &information) != FALSE && (information.flags & loops) != 0;
        }

        // 창을 앞으로 세운다. 최소화는 되살린다.
        //  - 앞 창을 빼앗지 않는 OS 규칙을 넘지 않는다: 이 프로세스가 앞 창이 아니면 OS가 막고 작업 표시줄 단추만 깜빡인다.
        //    초점 요청(`advance_focus_request`)과 둘째 인스턴스의 인자(`receive_instance_message`)가 같은 규칙을 쓴다.
        void bring_window_forward(const HWND window) noexcept
        {
            if (IsIconic(window) != FALSE)
                ShowWindow(window, SW_RESTORE);
            SetForegroundWindow(window);
        }

        // 주 창의 표면이다.
        // caption chrome 위에 셋을 더한다: host가 없을 때의 대체 화면(smoke),
        // tree에 등록된 caption 버튼 액션, 시간 예고 걸기.
        class main_surface final : public caption_surface
        {
        public:
            explicit main_surface(surface_context& context) noexcept
                : caption_surface { context }
            {
            }

            // 레이어드 표시에서 미룬 배치를 묻는 자리다. 표준 표시는 비워 둔다.
            void set_placement_host(layered_placement_host* const host) noexcept
            {
                placement_host_ = host;
            }

        private:
            void begin_frame(frame_state& state, const bool presenting) override
            {
                app_host* const host { context_.host() };
                if (host == nullptr)
                    return;
                // 주 tree는 그릴 때마다 게시본을 집는다.
                // 다른 표면은 frame의 목록이 실어 준다.
                //  - **크기를 정하기 전에 집는다.** 미룬 배치는 이 tree가 어느 크기 메시지까지 반영했는지로 고른다.
                static_cast<void>(set_tree(host->acquire_ui_tree()));
                if (presenting == false || placement_host_ == nullptr)
                    return;
                const std::optional<screen_bounds> placement { placement_host_->take_layered_placement(host->acquired_tree_ticket()) };
                if (placement.has_value() == false)
                    return;
                RECT current {};
                static_cast<void>(GetWindowRect(window_, &current));
                presented_from_ = { current.left, current.top, current.right - current.left, current.bottom - current.top };
                state.width = std::max(1, placement->width);
                state.height = std::max(1, placement->height);
                next_placement_ = placement;
            }

            void placement_presented(const screen_bounds& bounds) override
            {
                if (placement_host_ != nullptr)
                    placement_host_->layered_placement_presented(presented_from_, bounds);
            }

            void prepare_frame(frame_state& state) override
            {
                if (context_.host() == nullptr)
                {
                    // host가 없으면(smoke) caption만 있는 화면을 그린다.
                    // 렌더러와 글꼴·글리프 경로가 실제와 같은 코드로 검증된다.
                    static_cast<void>(set_tree(std::make_shared<const ui_tree>(make_caption_tree(static_cast<float>(state.width), state.dpi_scale, context_.config().caption))));
                }
                state.tree = tree_.get();
                caption_surface::prepare_frame(state);
                context_.schedule_update_repaint(id_, state.interaction);
            }

            // 비클라이언트 클릭을 tree 안 caption 버튼에 등록된 액션으로 실행한다.
            // tree가 아직 없으면(host 없음, 첫 frame 이전) 같은 의미의 창 명령을 직접 낸다.
            [[nodiscard]] bool execute_caption_button(const WPARAM hit) override
            {
                const ui_element_id id { caption_button_element_id(caption_hover_from_hit(hit)) };
                if (id == ui_element_id {})
                    return false;

                const std::shared_ptr<const ui_tree> tree { context_.host() != nullptr ? context_.host()->acquire_ui_tree() : nullptr };
                if (tree != nullptr)
                {
                    const ui_element* const button { tree->find(id) };
                    const ui_action* const action { button != nullptr ? button->action(ui_trigger::left_click) : nullptr };
                    if (action != nullptr)
                    {
                        const rect_f bounds { button->bounds() };
                        for (input_action& result : (*action)(ui_action_context { id, bounds.x, bounds.y, false }))
                            context_.dispatch_action(std::move(result));
                        return true;
                    }
                }

                switch (hit)
                {
                case HTMINBUTTON:
                    context_.dispatch_action(input_action { ui_command::window_minimize });
                    return true;
                case HTMAXBUTTON:
                    context_.dispatch_action(input_action { ui_command::window_toggle_maximize });
                    return true;
                case HTCLOSE:
                    context_.dispatch_action(input_action { ui_command::window_close });
                    return true;
                default:
                    return false;
                }
            }

            layered_placement_host* placement_host_ { nullptr };
            // 미룬 배치를 낸 frame의 직전 창 사각형이다. 낸 뒤의 뒤처리가 무엇이 바뀌었는지 본다.
            screen_bounds presented_from_ {};
        };

        // 주 창의 런타임이다.
        // 창 클래스 등록·조립·표면 목록 대조·프로세스 수명을 맡고,
        // 표면들이 함께 보는 것은 `surface_context`로 연다
        // (win32-surface-design.md).
        class application_window final : public surface_context, private layered_placement_host
        {
        public:
            application_window(const HINSTANCE instance, window_config config, const window_environment environment) noexcept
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

            application_window(const application_window&) = delete;
            application_window(application_window&&) = delete;
            application_window& operator=(const application_window&) = delete;
            application_window& operator=(application_window&&) = delete;

            ~application_window() override
            {
                // TSF는 창보다 먼저 정리한다.
                // 조합 중이었다면 확정된 글이 logic으로 간다.
                main_.reset_text_input();
                // 메시지 루프를 돌지 않고 끝나는 길의 안전망이다 (smoke의 한 frame,
                // `run`의 실패 반환). 없으면 숨은 창과 그 창이 쥔 OLE drop 등록이
                // 프로세스에 남는다.
                //  - 이중 파괴가 되지 않는 근거는 `WM_NCDESTROY`가 `window_`를
                //    비운다는 것 하나다. 정상 종료는 이미 그 길을 지나왔다.
                if (window_ != nullptr)
                    DestroyWindow(window_);
                set_font_fallback(nullptr);
                // 이 창이 세운 것은 이 창이 거둔다 (글꼴 해석기와 같은 규칙).
                set_system_accent(std::nullopt);
            }

            // --- surface_context ---

            [[nodiscard]] app_host* host() noexcept override
            {
                return host_;
            }

            [[nodiscard]] const window_config& config() const noexcept override
            {
                return config_;
            }

            [[nodiscard]] interaction_policy* policy() noexcept override
            {
                return environment_.policy;
            }

            [[nodiscard]] IDCompositionDevice* composition_device(std::u8string& error) noexcept override
            {
                return composition_.acquire(error);
            }

            // 웹뷰가 알려 온 초점 신호를 우리 초점 기계로 옮긴다.
            //
            // **가둠에서 나가는 것은 그냥 Tab이다.** `Ctrl+Tab`을 우리 세계의 Tab으로
            // 옮기면 초점 순서·묶음·가둠이 이미 아는 길을 그대로 탄다 — 여기에
            // "다음 자리 찾기"를 새로 쓰지 않는다 (keyboard-focus-design.md).
            void report_webview_focus(const std::u8string& id, const std::u8string& anchor, const webview_focus_signal signal)
            {
                app_host* const host { host_ };
                if (host == nullptr)
                    return;
                const auto now { std::chrono::steady_clock::now() };
                switch (signal)
                {
                case webview_focus_signal::entered:
                    webview_focus_.entered(anchor, id);
                    // 논리 초점을 자리표로 옮긴다. 클릭 진입은 raw input이 우리에게
                    // 오지 않아, 이것이 없으면 초점 테가 이전 자리에 남는다.
                    host->post_raw_input(access_focus_event { ui_element_id { ui_element_kind::webview, id }, anchor, now });
                    return;
                case webview_focus_signal::left:
                    // 거두지 않는다. 초점이 어디로 갔는지는 우리 쪽 사건이 말한다 —
                    // 여기서 지우면 우리 창을 눌러 옮긴 초점을 도로 지운다.
                    return;
                case webview_focus_signal::leave_forward:
                case webview_focus_signal::leave_backward:
                    // 창의 초점을 먼저 되찾는다. 그러지 않으면 자식 창이 초점을 쥔
                    // 채라 우리가 옮긴 논리 초점에 키가 오지 않는다.
                    focus_anchor_window(anchor);
                    host->post_raw_input(key_pressed_event {
                        .key = key_code::tab,
                        .shift = signal == webview_focus_signal::leave_backward,
                        .time = now,
                        .surface = anchor,
                    });
                    return;
                case webview_focus_signal::dismiss:
                    focus_anchor_window(anchor);
                    host->post_raw_input(key_pressed_event { .key = key_code::escape, .time = now, .surface = anchor });
                    return;
                }
            }

            // 웹뷰가 선 표면의 창으로 키보드 초점을 되찾는다. 뒤이어 보내는 키가 그 표면의 것이라, 주 창으로 가져가면
            // 보조 창에서 나온 사용자가 주 창으로 튄다.
            void focus_anchor_window(const std::u8string& anchor)
            {
                // popup은 초점을 받지 않는 창이라 (`WS_EX_NOACTIVATE`) 걸지 않는다. CPU 렌더러로 고정되어 거기에는 웹뷰가
                // 서지도 않는다 (popup-overlay-design.md).
                if (find_popup(anchor) != nullptr)
                    return;
                if (const window_surface* const surface { anchor_surface(anchor) }; surface != nullptr && surface->window() != nullptr)
                    static_cast<void>(SetFocus(surface->window()));
            }

            [[nodiscard]] bool relay_webview_pointer(const std::u8string& surface, const UINT message, const WPARAM word_parameter, const int client_x, const int client_y) override
            {
                return webviews_.relay_pointer(surface, message, word_parameter, client_x, client_y);
            }

            [[nodiscard]] std::optional<HCURSOR> webview_cursor(const std::u8string& surface, const int client_x, const int client_y, const bool surface_captured) override
            {
                return webviews_.cursor_at(surface, client_x, client_y, surface_captured);
            }

            void webview_pointer_left(const std::u8string& surface) override
            {
                webviews_.relay_pointer_left(surface);
            }

            void cancel_webview_pointer(const std::u8string& surface) override
            {
                webviews_.cancel_pointer(surface);
            }

            [[nodiscard]] bool relay_webview_pointer_input(const std::u8string& surface, const webview_pointer_input& input) override
            {
                return webviews_.relay_pointer_input(surface, input);
            }

            void cancel_webview_pointer_input(const std::u8string& surface, const std::uint32_t pointer_id) override
            {
                webviews_.cancel_pointer_input(surface, pointer_id);
            }

            [[nodiscard]] HWND webview_automation_window(const std::u8string& surface, const std::u8string& id) override
            {
                return webviews_.automation_window(surface, id);
            }

            [[nodiscard]] std::u8string webview_of_automation_window(const std::u8string& surface, const HWND window) override
            {
                return webviews_.webview_of_automation_window(surface, window);
            }

            [[nodiscard]] std::u8string webview_drop_page(const std::u8string& surface, const int client_x, const int client_y) override
            {
                return webviews_.drop_page_at(surface, client_x, client_y);
            }

            [[nodiscard]] page_drop_receiver* webview_drop_receiver() noexcept override
            {
                return &webviews_;
            }

            [[nodiscard]] std::span<const pixel_rect> apply_webviews(
                const std::u8string& surface, const ui_tree* const tree, composition_renderer* const composition, const int client_width, const int client_height) override
            {
                webview_holes_.clear();
                if (last_frame_ == nullptr)
                    return webview_holes_;

                // 이 표면의 배율이다. 다른 배율로 배치된 tree는 아래에서 자리를 주지
                // 않는다 (표면의 배율과 tree의 배율은 같은 식 `dpi / 96`으로 난다).
                const window_surface* const anchor { anchor_surface(surface) };
                const float surface_scale { anchor != nullptr ? dpi_scale(anchor->dpi()) : 1.0f };

                // 지금 논리 초점이 어디인가. 자리표에 **닿는 순간**에만 페이지로
                // 넘기려면 직전 값과 견줘야 한다.
                //  - 견줄 값은 **이 표면의** 직전 초점이다. 표면마다 이 함수가 불리므로 기록이 하나뿐이면 toast·popup·보조 창을
                //    그릴 때 (그 표면에는 초점이 없어) 기록이 비고, 다음 주 창 frame이 초점이 막 닿은 것으로 보고 페이지 안에서
                //    옮긴 초점을 첫 자리로 되돌린다.
                ui_element_id state_focus {};
                if (app_host* const focus_host { host_ }; focus_host != nullptr)
                    state_focus = interaction_for_surface(focus_host->acquire_interaction(), surface).focused;
                std::u8string focused_webview {};
                bool focused_webview_shown { false };
                bool focused_webview_reachable { false };

                for (const ui_webview& want : last_frame_->webviews)
                {
                    if (want.anchor != surface || want.id.empty())
                        continue;
                    const ui_element_id placeholder_id { ui_element_kind::webview, want.id };
                    // **자리표가 아니면 자리도 없다.** id만 같은 다른 element는 자리를
                    // 말하지 못한다 — 자리·가림·배율을 전부 자리표에서만 읽는다.
                    const auto* const placeholder { tree != nullptr ? dynamic_cast<const webview_element*>(tree->find(placeholder_id)) : nullptr };
                    const std::optional<rect_f> visible { placeholder != nullptr ? tree->visible_bounds(*placeholder) : std::nullopt };
                    // 배율은 **자리표가 배치된 값**이다. 표면의 `dpi()`가 아니다 —
                    // 자리와 배율은 같은 tree에서 나온 한 쌍이라야 한다 (webview_layout.h).
                    const webview_layout layout {
                        plan_webview_layout(visible, client_width, client_height, tree != nullptr && webview_placeholder_occluded(*tree, placeholder, visible), placeholder != nullptr ? placeholder->scale() : 1.0f, want.layer),
                    };
                    // **이 표면의 배율로 배치된 tree만 자리를 준다.** `WM_DPICHANGED`
                    // 직후 아직 옛 배율의 tree를 **새 크기의 client**에 그리는 frame이
                    // 하나 있다. 그 tree의 자리는 client에 잘려 크기가 바뀌므로 그대로
                    // 주면 옛 배율의 좁아진 자리로 한 번, 새 tree가 오면 다시 한 번
                    // 리플로한다. 그 frame에는 자리를 건드리지 않는다 — 웹뷰는 옛 자리·
                    // 옛 배율 그대로이고, 아래의 구멍은 그 자리를 client에 자른 것이라
                    // 웹뷰 밖으로 나가지 않는다. 자리표가 없는 frame(감추기)은 배율과
                    // 무관하게 그대로 준다.
                    const float tree_scale { placeholder != nullptr ? placeholder->scale() : surface_scale };
                    const bool arranged_for_this_surface { tree_scale - surface_scale < 0.001f && surface_scale - tree_scale < 0.001f };
                    if (arranged_for_this_surface || composition == nullptr || (want.layer == webview_layer::overlay && layout.visible() == false))
                        webviews_.apply_layout(want.id, layout, composition != nullptr ? composition->webview_parent(want.layer) : nullptr);
                    // **초점이 자리표에 닿으면 페이지로 넘긴다.**
                    //
                    // Tab이 자리표를 하나의 자리로 보고 거기 서면, 그 자리는 그릴
                    // 것이 없는 빈 상자다 — 사용자가 보기에 초점이 사라진다. 그때
                    // 페이지 안으로 들여보내야 그 다음 Tab이 페이지 안을 돈다.
                    //  - 웹뷰가 이미 쥐고 있으면 다시 넘기지 않는다. 매 frame 부르면
                    //    페이지 안에서 옮긴 초점이 첫 자리로 되돌아간다.
                    //  - 가려진 동안에는 넘기지 않되 이미 넘긴 기록은 둔다. 감춰지면 기록을 지워 돌아올 때 다시 넘긴다
                    //    (`webview_focus_history::deliver`).
                    if (placeholder_id == state_focus)
                    {
                        focused_webview = want.id;
                        focused_webview_shown = layout.visible();
                        focused_webview_reachable = focused_webview_shown && layout.uncovered;
                    }
                    // **웹뷰가 실제로 서 있을 때만 비운다.** 서지 않은 자리를 비우면
                    // 그 아래에 아무것도 없어 바탕 화면이 비친다 — 자리표의
                    // placeholder가 보여야 하는 자리다 (webview_element.h).
                    if (layout.punch_hole() && webviews_.opens_hole(want.id))
                        webview_holes_.push_back(pixel_rect { layout.x, layout.y, layout.width, layout.height });
                }
                webview_focus_.deliver(surface, focused_webview, focused_webview_shown, focused_webview_reachable, [this](const std::u8string& id) {
                    return webviews_.move_focus_in(id, false);
                });
                return webview_holes_;
            }

            [[nodiscard]] bool pointer_capture_active() const noexcept override
            {
                return pointer_capture_active_;
            }

            void set_pointer_capture_active(const bool active) noexcept override
            {
                pointer_capture_active_ = active;
            }

            void report_error(const std::u8string& error) noexcept override
            {
                report_runtime_error(error);
            }

            // 셸이 단추를 만들었다고 알렸다. 새 단추에는 아무것도 걸려 있지 않으므로 지금 요청을 처음부터 다시 낸다.
            //  - 탐색기가 다시 뜰 때도 같은 메시지가 와서 같은 길로 복원된다.
            //  - `taskbar_created` 방송은 알림 영역 아이콘의 것이다 (tray-icon-design.md). 새 알림 영역에는 아무것도 없으므로
            //    적용 기록을 지우고 요청을 처음부터 다시 더한다. 방송은 최상위 창마다 오므로 주 창의 것만 본다.
            void handle_shell_event(const std::u8string& surface, const shell_event event) override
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

            // dismiss_popups는 popup 구역에, dispatch_action과
            // schedule_update_repaint는 아래 구현부에 있다.

            // 주 창의 배율이다.
            // 표면과 popup 자리 계산이 같은 값을 봐야 하므로 한 곳에서 바꾼다.
            void set_dpi(const std::uint32_t dpi) noexcept
            {
                // 표면이 배율 재정의를 적용한다. 주 창의 값은 그 결과를 따른다.
                main_.set_dpi(dpi);
                dpi_ = main_.dpi();
            }

            [[nodiscard]] bool create(std::u8string& error)
            {
                // 잘못된 터치 설정은 시작 실패다. 조용히 기본값으로 물러서면 앱이
                // 준 값이 쓰이는 줄 안다.
                if (valid_touch_gesture_config(config_.touch) == false)
                {
                    error = u8"The touch gesture configuration is invalid.";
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
                    // 신호는 slot이 되돌려 다음 게시가 다시 신호한다.
                    const HWND wake_window { window_ };
                    host_config.wake.snapshot = [wake_window] { return PostMessageW(wake_window, snapshot_wake_message, 0, 0) != FALSE; };
                    host_config.wake.ui_command = [wake_window] { PostMessageW(wake_window, ui_command_request_message, 0, 0); };
                    host_config.wake.app_ui_command = [wake_window] { PostMessageW(wake_window, app_ui_command_request_message, 0, 0); };
                    host_config.wake.clipboard = [wake_window] { PostMessageW(wake_window, clipboard_request_message, 0, 0); };
                    host_config.wake.capture = [wake_window] { PostMessageW(wake_window, capture_request_message, 0, 0); };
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

            // 저장 배치 없이 여는 주 창의 크기와 자리를 정한다. 크기는 창이 뜬 모니터의 배율을 곱한 값이고, 그 모니터의
            // 작업 영역을 넘으면 작업 영역으로 줄인다. 자리가 작업 영역 밖으로 삐져나오면 안으로 민다.
            //  - 작업 영역은 최대화한 창이 서는 사각형이다 (`maximized_window_bounds`). 작업 영역을 꽉 채운 창이 자동
            //    숨김 appbar를 덮지 않는다.
            //  - 그러지 않으면 배율이 높은 화면에서 첫 화면의 오른쪽·아래가 화면 밖과 작업 표시줄 뒤로 나간다.
            //  - 최소 크기가 작업 영역보다 크면 최소 크기를 지키고 왼쪽 위가 작업 영역에 맞는다 (`first_window_area`).
            void fit_initial_bounds() noexcept
            {
                RECT current {};
                if (GetWindowRect(window_, &current) == FALSE)
                    return;
                screen_area bounds { current.left, current.top, current.left + scale_for_dpi(config_.initial_width), current.top + scale_for_dpi(config_.initial_height) };
                MONITORINFO information {};
                information.cbSize = sizeof(information);
                if (GetMonitorInfoW(MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST), &information) != FALSE)
                {
                    const RECT available { maximized_window_bounds(information) };
                    bounds = first_window_area(bounds, scale_for_dpi(config_.minimum_client_width), scale_for_dpi(config_.minimum_client_height)
                        , { available.left, available.top, available.right, available.bottom }
                    );
                }
                // 크기와 자리를 한 번에 옮긴다. 나누면 중간 사각형이 옆 모니터에 걸려 배율이 바뀔 수 있다.
                const RECT fitted { bounds.left, bounds.top, bounds.right, bounds.bottom };
                if (EqualRect(&fitted, &current) == FALSE)
                    SetWindowPos(window_, nullptr, fitted.left, fitted.top, fitted.right - fitted.left, fitted.bottom - fitted.top, SWP_NOZORDER | SWP_NOACTIVATE);
            }

            [[nodiscard]] int run()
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
                    environment_.delegate->on_native_window_created(*host_, window_);
                    if (host_ != nullptr)
                        environment_.delegate->on_started(*host_);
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

                // 초기 배치가 없으면 SW_SHOWDEFAULT로 실행한 쪽의 표시 명령을 따른다.
                // 초기 배치가 있으면 저장 상태를 표시하면서 STARTUPINFO의
                // 비활성·최소화·숨김 정책을 함께 지킨다 (accessibility-design.md).
                if (initial_placement_.has_value())
                {
                    STARTUPINFOW startup {};
                    startup.cb = sizeof(startup);
                    GetStartupInfoW(&startup);
                    const int show { (startup.dwFlags & STARTF_USESHOWWINDOW) != 0 ? startup.wShowWindow : SW_SHOWNORMAL };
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
                    ShowWindow(window_, SW_SHOWDEFAULT);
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

        private:
            [[nodiscard]] int run_message_loop()
            {
                MSG message {};
                BOOL received {};
                while ((received = GetMessageW(&message, nullptr, 0, 0)) > 0)
                {
                    TranslateMessage(&message);
                    DispatchMessageW(&message);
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

            static LRESULT CALLBACK static_window_procedure(const HWND window, const UINT message, const WPARAM word_parameter, const LPARAM long_parameter)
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
            LRESULT handle_window_message(const UINT message, const WPARAM word_parameter, const LPARAM long_parameter)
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
                    // 대조 결과를 다 쓴 뒤다. 동작이 모달을 돌리면 그 안에서 창이 사라질 수 있다.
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
                    return 0;
                }
                case ui_command_request_message:
                    // 명령은 큐에서 넣은 순서대로 꺼내 실행한다.
                    // 신호 하나가 유실돼도 내용은 큐에 남아 다음 신호가 함께 실행한다.
                    if (host_ != nullptr)
                        for (const app_host::ui_command_request& request : host_->take_ui_command_requests())
                            execute_ui_command(request.command, request.from_app);
                    return 0;
                case capture_request_message:
                    if (host_ != nullptr)
                        for (capture_command& request : host_->take_capture_requests())
                            std::visit([this](auto&& value) { dispatch_action(input_action { std::move(value) }); }, std::move(request));
                    return 0;
                case app_ui_command_request_message:
                    // 앞 명령의 모달 중에 host가 멈췄으면 남은 명령은 버린다 (`run_app_ui_command`).
                    if (host_ != nullptr)
                        for (const app_ui_command& command : host_->take_app_ui_commands())
                            run_app_ui_command(command);
                    return 0;
                case key_report_message:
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
                case clipboard_request_message:
                    if (host_ != nullptr)
                        for (const clipboard_request& request : host_->take_clipboard_requests())
                            execute_clipboard_request(request);
                    return 0;
                case WM_PAINT:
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
                        invalidate_surfaces(timer_wake_);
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
                        PostMessageW(window_, snapshot_wake_message, 0, 0);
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
            void deliver_file_drop(const std::vector<std::u8string>& paths) override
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
                    // WndProc 경계를 예외가 넘어가지 않게 한다.
                }
            }

            // 액션 목록을 통상 규칙대로 배분한다 (caption 버튼·TSF 경로).
            void dispatch_action(input_action action) override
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
                if (const auto* const app_command { std::get_if<app_ui_command>(&action) }; app_command != nullptr)
                {
                    run_app_ui_command(*app_command);
                    return;
                }
                if (auto* const copy { std::get_if<clipboard_copy_request>(&action) }; copy != nullptr)
                {
                    execute_clipboard_request(clipboard_request { std::move(*copy) });
                    return;
                }
                if (const auto* const paste { std::get_if<clipboard_paste_request>(&action) }; paste != nullptr)
                {
                    execute_clipboard_request(clipboard_request { *paste });
                    return;
                }
                if (auto* const files { std::get_if<clipboard_files_copy_request>(&action) }; files != nullptr)
                {
                    execute_clipboard_request(clipboard_request { std::move(*files) });
                    return;
                }
                if (const auto* const read { std::get_if<clipboard_files_paste_request>(&action) }; read != nullptr)
                {
                    execute_clipboard_request(clipboard_request { *read });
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

            // 찍기와 같은 자리다 — 실패해도 창을 끝내지 않고 알리기만 한다.
            void execute_record(const record_request& request)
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

            // 찍기는 실패해도 창을 끝내지 않는다. 화면을 남기려던 것이지
            // 화면을 세우려던 것이 아니라, 못 남겼다고 앱이 죽으면 손해가 크다.
            void execute_capture(const capture_request& request)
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

            // 빈 표식은 주 창이다. 보조 창과 popup은 자기 id로 찾는다.
            // 마우스를 잡은 표면(있으면 하나)의 커서를 지금 상호작용으로 맞춘다.
            void refresh_captured_cursors()
            {
                main_.refresh_captured_cursor();
                for (const std::unique_ptr<secondary_surface>& window : windows_)
                    window->refresh_captured_cursor();
                for (const std::unique_ptr<docked_surface>& docked : docks_)
                    docked->refresh_captured_cursor();
                for (const std::unique_ptr<popup_surface>& popup : popups_)
                    popup->refresh_captured_cursor();
            }

            // Ctrl만 누르고 떼어 편집 칸 링크 위의 모양이 바뀌었으면 포인터 밑 표면의 커서를 맞춘다.
            //  - 바뀐 발행본에서만 맞춘다. 포인터가 움직일 때는 `WM_SETCURSOR`가 이미 맞춘다.
            void refresh_control_cursors()
            {
                if (last_interaction_.pointer_control == cursor_control_)
                    return;
                cursor_control_ = last_interaction_.pointer_control;
                main_.refresh_hover_cursor();
                for (const std::unique_ptr<secondary_surface>& window : windows_)
                    window->refresh_hover_cursor();
                for (const std::unique_ptr<docked_surface>& docked : docks_)
                    docked->refresh_hover_cursor();
                for (const std::unique_ptr<popup_surface>& popup : popups_)
                    popup->refresh_hover_cursor();
            }

            [[nodiscard]] window_surface* surface_for_capture(const std::u8string& surface)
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

            // 최소화된 창은 건드리지 않는다. 들어가면 "최소화"가 돌아갈 배치로 갈무리되어 나올 때 창이 최소화되고,
            // 나오면 `SetWindowPlacement`가 사용자가 내려 둔 창을 되살린다.
            //  - frame이 바라는 상태는 되살아난 뒤에 다시 대조한다 (`apply_requested_window_placement`).
            //    한 번뿐인 명령(`window_toggle_fullscreen`)은 그대로 버린다.
            void change_fullscreen(const bool enter)
            {
                if (main_.fullscreen() == enter || IsIconic(window_) != FALSE)
                    return;
                bool changed { false };
                {
                    const caption_surface::placement_transition transition { main_ };
                    changed = main_.set_fullscreen(enter);
                }
                if (changed)
                    post_window_placement();
            }

            void execute_ui_command(const ui_command command, const bool from_app = false)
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
                    PostMessageW(window_, from_app ? app_close_message : WM_CLOSE, 0, 0);
                    return;
                case ui_command::text_edit_menu:
                    return;
                case ui_command::application_exit:
                    // 닫힘 훅을 비켜 간다 — 훅을 단 앱이 정말로 끝내는 길이다.
                    exiting_ = true;
                    PostMessageW(window_, WM_CLOSE, 0, 0);
                    return;
                }
            }

            // 주 창의 닫힘 요청을 앱의 훅(`ui_frame::close`)에 넘긴다. 훅이 없으면 거짓이라 지금처럼 끝낸다.
            //  - 게시된 frame당 한 번만 낸다 (보조 창의 `close`와 같은 빗장). 같은 frame에 거듭 온 요청은 삼킨다.
            //    앱이 낸 닫기(`app_host::post_ui_command`)는 빗장을 비켜 간다 — 사용자의 거듭된 입력이 아니고, 삼키면 다시 낼
            //    주체가 없다.
            [[nodiscard]] bool request_main_close(const bool from_app)
            {
                const std::shared_ptr<const ui_frame> frame { host_ != nullptr ? host_->acquire_frame() : nullptr };
                if (frame == nullptr || frame->close == nullptr)
                    return false;
                if (close_requested_frame_ == frame && from_app == false)
                    return true;
                close_requested_frame_ = frame;
                try
                {
                    dispatch_action(frame->close());
                }
                catch (...)
                {
                    report_runtime_error(u8"The main window close action threw an exception.");
                }
                return true;
            }

            // 앱이 주 창을 숨기자고 했는가를 창에 옮긴다 (`ui_frame::main_hidden`). 바뀐 때만 손댄다.
            void apply_main_visibility()
            {
                const std::shared_ptr<const ui_frame> frame { host_ != nullptr ? host_->acquire_frame() : nullptr };
                const bool hidden { frame != nullptr && frame->main_hidden };
                if (hidden == main_hidden_)
                    return;
                main_hidden_ = hidden;
                ShowWindow(window_, hidden ? SW_HIDE : SW_SHOW);
            }

            // 보이는 표면이 하나라도 있는가 (시간 예고의 사슬을 이을지).
            //  - 주 창이 최소화되면 소유된 보조 창도 숨는다. 독립 창은 따로 보인다.
            [[nodiscard]] bool any_surface_showing() const noexcept
            {
                if (IsWindowVisible(window_) != FALSE && IsIconic(window_) == FALSE)
                    return true;
                for (const std::unique_ptr<secondary_surface>& secondary : windows_)
                    if (const HWND handle { secondary->window() }; handle != nullptr && IsWindowVisible(handle) != FALSE && IsIconic(handle) == FALSE)
                        return true;
                // 주 창을 숨기고 도킹 표면만으로 도는 위젯 앱이 있다.
                for (const std::unique_ptr<docked_surface>& docked : docks_)
                    if (const HWND handle { docked->window() }; handle != nullptr && IsWindowVisible(handle) != FALSE)
                        return true;
                return false;
            }

            // 창 밖으로 끌고 나간 내부 끌기면 화면 위에 그 그림을 세우고, 아니면 거둔다.
            //  - 그림은 출발 쪽이 자기 그림을 그리지 않는 끌기(`custom_visual`이 아닌 것)에만 선다.
            //  - 자리는 발행본의 끄는 자리다. 창 밖이면 그 좌표가 출발 창 client 기준이라 그 창으로 화면에 옮긴다 —
            //    마우스 커서를 읽으면 펜·손가락으로 끄는 동안 그림이 엉뚱한 자리에 선다.
            void update_drag_ghost()
            {
                if (host_ == nullptr)
                {
                    drag_ghost_.hide();
                    return;
                }
                const interaction_snapshot published { host_->acquire_interaction() };
                const bool detached { published.drag.has_value() && published.drag->outside && published.drag->payload.external() == false && published.drag->payload.custom_visual == false };
                const window_surface* const origin { detached ? surface_by_id(published.drag->surface) : nullptr };
                POINT cursor { detached ? static_cast<LONG>(std::lround(published.drag->x)) : 0, detached ? static_cast<LONG>(std::lround(published.drag->y)) : 0 };
                if (origin == nullptr || origin->window() == nullptr || ClientToScreen(origin->window(), &cursor) == FALSE)
                {
                    drag_ghost_.hide();
                    return;
                }
                frame_state appearance {};
                const std::shared_ptr<const ui_frame> frame { host_->acquire_frame() };
                const sk_sp<SkTypeface> code { apply_frame_appearance(appearance, frame.get()) };
                drag_ghost_.show(instance_, published.drag->payload, appearance, cursor);
            }

            // 종료 직전·크기 조절 뒤·전체 화면 전환의 창 배치를 앱에 알린다.
            // 최대화·최소화 상태 에서도 `rcNormalPosition`이 복원 크기를 담으므로 그대로 보낸다.
            //  - **전체 화면인 동안은 관측값을 쓸 수 없다.** 들어갈 때의
            //    `SetWindowPos`가 `rcNormalPosition`을 모니터 사각형으로 덮어썼기
            //    때문이다. 그때 알릴 것은 표면이 갈무리해 둔 "돌아갈 자리"이고,
            //    무엇을 고를지는 `placement_to_report`가 정한다 (host/window_display_mode.h).
            void post_window_placement() noexcept
            {
                if (host_ == nullptr || environment_.delegate == nullptr)
                    return;
                // 레이어드 창이 크기 변경을 미뤄 둔 동안 OS의 배치는 아직 옛 값이다. 낸 뒤에 알린다
                // (`layered_placement_presented`).
                if (layered_ && deferred_placements_.empty() == false)
                {
                    layered_placement_report_ = true;
                    return;
                }
                WINDOWPLACEMENT placement {};
                placement.length = sizeof(placement);
                if (GetWindowPlacement(window_, &placement) == FALSE)
                    return;

                window_placement observed {};
                observed.x = placement.rcNormalPosition.left;
                observed.y = placement.rcNormalPosition.top;
                observed.width = placement.rcNormalPosition.right - placement.rcNormalPosition.left;
                observed.height = placement.rcNormalPosition.bottom - placement.rcNormalPosition.top;
                observed.maximized = IsZoomed(window_) != FALSE;
                const window_placement value { placement_to_report(observed, main_.placement_before_fullscreen()) };
                if (value.valid() == false)
                    return;
                // delegate는 noexcept가 아니다.
                // 여기서 삼키지 않으면 noexcept 경계가 예외를 즉사로 만든다.
                try
                {
                    if (app_message message { environment_.delegate->make_window_placement_message(value) }; message.empty() == false)
                        host_->post_app_message(std::move(message));
                }
                catch (...)
                {
                    report_runtime_error(u8"The window placement delegate threw an exception.");
                }
            }

            // 끌기 한 걸음이다. 앱이 고친 왼쪽 위만 받는다 (크기는 끌기가 바꾸지 않는다).
            void constrain_moving_window(RECT& bounds) noexcept
            {
                if (host_ == nullptr || environment_.delegate == nullptr)
                    return;
                screen_rect adjusted { bounds.left, bounds.top, bounds.right, bounds.bottom };
                // delegate는 noexcept가 아니다. 던지면 이번 걸음은 OS가 낸 자리를 쓴다.
                try
                {
                    const app_call_scope call { *this };
                    environment_.delegate->on_window_moving(*host_, adjusted);
                }
                catch (...)
                {
                    report_runtime_error(u8"The window moving delegate threw an exception.");
                    return;
                }
                const long long width { static_cast<long long>(bounds.right) - bounds.left };
                const long long height { static_cast<long long>(bounds.bottom) - bounds.top };
                // 끝 좌표가 `LONG`을 넘지 않게 자른다.
                const LONG left { static_cast<LONG>(std::min<long long>(adjusted.left, std::numeric_limits<LONG>::max() - width)) };
                const LONG top { static_cast<LONG>(std::min<long long>(adjusted.top, std::numeric_limits<LONG>::max() - height)) };
                bounds = { left, top, static_cast<LONG>(left + width), static_cast<LONG>(top + height) };
            }

            // 앱이 요청한 배치를 한 번만 적용한다.
            // frame마다 창을 옮기지 않도록 게시 번호가 바뀐 경우에만 움직인다.
            void apply_requested_window_placement()
            {
                if (host_ == nullptr)
                    return;
                // **창이 보인 뒤에만 적용한다.** 전체 화면 요청은 스타일과 자리를 함께
                // 바꾸는데, 아직 `ShowWindow`를 지나지 않은 창에 그것을 하면 뒤따르는
                // `ShowWindow(SW_SHOWDEFAULT)`가 그 자리를 다시 잡는다. 게시 번호를
                // 아직 소비하지 않았으므로 다음 게시가 그대로 다시 시도한다.
                if (IsWindowVisible(window_) == FALSE)
                    return;
                const std::shared_ptr<const ui_frame> frame { host_->acquire_frame() };
                if (frame == nullptr || frame->main_hidden)
                    return;
                placement_waits_for_restore_ = false;
                if (frame->window_placement_revision != applied_window_placement_revision_)
                {
                    std::optional<window_placement> requested { frame->window_placement_request };
                    if (requested)
                        requested->fullscreen = frame->fullscreen.value_or(requested->fullscreen);
                    // **최소화된 창을 전체 화면으로 넣는 요청은 미룬다** (`change_fullscreen`의 이유). 게시 번호를
                    // 소비하지 않았으므로 창이 되살아난 뒤의 wake가 그대로 다시 시도한다 (`WM_SIZE`).
                    //  - 전체 화면이 아닌 요청은 예전처럼 창을 되살리며 적용한다.
                    if (requested && requested->fullscreen && IsIconic(window_) != FALSE)
                    {
                        placement_waits_for_restore_ = true;
                        return;
                    }
                    applied_window_placement_revision_ = frame->window_placement_revision;
                    if (requested)
                        apply_window_placement(*requested);
                }
                if (frame->fullscreen.has_value() == false || *frame->fullscreen == main_.fullscreen())
                    return;
                if (IsIconic(window_) != FALSE)
                {
                    placement_waits_for_restore_ = true;
                    return;
                }
                change_fullscreen(*frame->fullscreen);
            }

            // 앱이 frame에 실은 주 창의 층을 옮긴다 (`ui_frame::topmost`). 빈 값이면 손대지 않는다.
            //  - **앱이 바꾼 값만 옮긴다.** 같은 값을 매 frame 실어도 창을 다시 옮기지 않아, 밖에서 바꾼 층과 다투지 않는다.
            //  - 소유된 창(소유된 보조 창, 주 창에 앵커한 popup)은 OS가 함께 옮긴다. 독립 창은 따라가지 않는다.
            //  - 숨기거나 최소화한 창에도 건다. 다시 보일 때 그 층에 선다.
            void apply_requested_topmost()
            {
                if (host_ == nullptr)
                    return;
                const std::shared_ptr<const ui_frame> frame { host_->acquire_frame() };
                if (frame == nullptr || frame->topmost.has_value() == false || *frame->topmost == applied_topmost_)
                    return;
                if (SetWindowPos(window_, *frame->topmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE) == FALSE)
                {
                    report_error(u8"Failed to change whether the main window stays on top.");
                    return;
                }
                applied_topmost_ = *frame->topmost;
            }

            void apply_window_placement(const window_placement& requested)
            {
                // 너무 작은 값은 창을 사실상 못 쓰게 만든다.
                // 저장이 깨진 경우의 방어다.
                if (requested.valid() == false || requested.width < scale_for_dpi(config_.minimum_client_width) || requested.height < scale_for_dpi(config_.minimum_client_height))
                    return;
                // 좌표에 크기를 더한 끝이 화면 좌표 범위를 넘는 값도 깨진 저장이다.
                // 아래 int 덧셈이 넘치면 화면 밖 검사에 닿기 전에 미정의 동작이라
                // 그 전에 거른다 (작은 값과 같은 방식으로 요청을 무시한다).
                if (placement_in_screen_range(requested) == false)
                    return;

                RECT bounds {
                    requested.x,
                    requested.y,
                    requested.x + requested.width,
                    requested.y + requested.height,
                };
                WINDOWPLACEMENT placement {};
                placement.length = sizeof(placement);
                if (GetWindowPlacement(window_, &placement) == FALSE)
                    return;
                // 모니터 구성이 바뀌어 저장된 위치가 화면 밖이면 크기만 적용한다.
                if (MonitorFromRect(&bounds, MONITOR_DEFAULTTONULL) == nullptr)
                {
                    // 자리는 지금의 복원 자리다. `rcNormalPosition`은 작업 영역 좌표라 `GetWindowRect`의 화면 좌표를 넣으면
                    // 작업 영역의 원점만큼 밀리고, 확대한 창에서는 복원 자리를 확대 사각형의 것으로 덮는다. 전체 화면에서는
                    // 지금 배치가 모니터 사각형이라 갈무리해 둔 돌아갈 자리를 본다.
                    POINT origin { placement.rcNormalPosition.left, placement.rcNormalPosition.top };
                    if (const std::optional<window_placement> restore { main_.placement_before_fullscreen() }; restore.has_value())
                        origin = { restore->x, restore->y };
                    // 물러선 자리에도 같은 덧셈이 있다 — 그 자리 기준으로 다시 거른다.
                    if (placement_in_screen_range(window_placement { origin.x, origin.y, requested.width, requested.height }) == false)
                        return;
                    bounds = { origin.x, origin.y, origin.x + requested.width, origin.y + requested.height };
                }

                const bool was_fullscreen { main_.fullscreen() };
                placement.rcNormalPosition = bounds;
                placement.showCmd = requested.maximized ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
                {
                    // 전환 중의 중간 배치는 내지 않고, 범위가 끝난 뒤 최종 배치를 한 번 알린다.
                    const caption_surface::placement_transition transition { main_ };
                    if (requested.fullscreen)
                    {
                        static_cast<void>(main_.set_fullscreen(true));
                        main_.set_fullscreen_restore(placement);
                    }
                    else if (was_fullscreen)
                    {
                        main_.set_fullscreen_restore(placement);
                        static_cast<void>(main_.set_fullscreen(false));
                    }
                    else
                        static_cast<void>(SetWindowPlacement(window_, &placement));
                }
                post_window_placement();
            }

            [[nodiscard]] app_message make_window_metrics_message() noexcept
            {
                if (environment_.delegate == nullptr)
                    return {};
                // 레이어드 창이 크기 변경을 미뤄 둔 동안 배치할 크기는 지금 창이 아니라 가장 새 미룬 배치다.
                //  - 배율 변경이 그 예다. 새 배율과 새 크기를 함께 알려야 그 크기의 tree가 온다.
                float width { 0.0f };
                float height { 0.0f };
                if (const std::optional<screen_bounds> latest { layered_ ? deferred_placements_.latest() : std::nullopt }; latest.has_value())
                {
                    width = static_cast<float>(latest->width);
                    height = static_cast<float>(latest->height);
                }
                else
                {
                    RECT client_rectangle {};
                    if (GetClientRect(window_, &client_rectangle) == FALSE)
                        return {};
                    width = static_cast<float>(client_rectangle.right - client_rectangle.left);
                    height = static_cast<float>(client_rectangle.bottom - client_rectangle.top);
                }
                const float scale { static_cast<float>(dpi_) / 96.0f };
                // delegate는 noexcept가 아니다 (`post_window_placement`와 같은 이유).
                try
                {
                    window_metrics metrics { make_window_metrics(width, height, scale) };
                    metrics.reduce_motion = system_.reduce_motion;
                    // 시스템이 키운 글자의 배율이다 (Android와 같은 대표값 — `scaled_font_size`가 실제 크기를 답한다).
                    metrics.text_scale = scaled_font_size(12.0f) / 12.0f;
                    return environment_.delegate->make_metrics_message(metrics);
                }
                catch (...)
                {
                    report_runtime_error(u8"The window metrics delegate threw an exception.");
                }
                return {};
            }

            // 텍스트 크기를 글자 크기 표에 싣는다. 1이면 표를 비워 기본 배율로 돌아간다.
            //  - 표는 선형이다 (0에서 0, 1에서 배율). Windows의 텍스트 크기는 모든 글자를 같은 비율로 키운다.
            void apply_text_scale(const float factor) noexcept
            {
                text_scale_ = factor;
                try
                {
                    static_cast<void>(set_system_font_sizes(factor > 1.0f ? std::vector<float> { 0.0f, factor } : std::vector<float> {}));
                }
                catch (...)
                {
                    // 표를 세우지 못하면 기본 배율로 남는다.
                }
            }

            // 텍스트 크기를 다시 읽는다. 바뀌었으면 모든 창에 metrics를 다시 알려 앱이 새 글자 크기로 다시 배치하게 한다.
            void refresh_text_scale() noexcept
            {
                if (config_.follow_text_scale == false)
                    return;
                const float factor { read_text_scale_factor() };
                if (factor == text_scale_)
                    return;
                apply_text_scale(factor);
                post_window_metrics();
                for (const std::unique_ptr<secondary_surface>& secondary : windows_)
                    secondary->post_metrics();
                for (const std::unique_ptr<docked_surface>& docked : docks_)
                    docked->post_metrics();
                invalidate_all_surfaces();
            }

            void post_window_metrics() noexcept
            {
                if (host_ == nullptr)
                    return;
                if (app_message message { make_window_metrics_message() }; message.empty() == false)
                    host_->post_app_message(std::move(message));
            }

            // 크기가 바뀌는 배치를 미룬다 (레이어드 창, layered-presentation-design.md).
            //
            // 일반 창은 OS가 크기를 바로 바꾸고, 다음 합성은 새 창 영역에 이전 frame을 왼쪽 위에 붙여 보인다 — 위·왼쪽
            // 끝이 움직이면 아래·오른쪽에 붙은 내용이 한 합성 동안 제자리를 벗어난다. 그래서 여기서 위치·크기 변경을
            // 걷어 내고(`SWP_NOSIZE | SWP_NOMOVE`) 그 크기를 앱에 알린 뒤, 그 크기로 배치한 tree가 오면 그 frame과 함께
            // `UpdateLayeredWindow` 한 번으로 낸다 (`main_surface::begin_frame`).
            //  - 사용자의 테두리 끌기, 최대화·복원, 배율 변경, 전체 화면 전환, 앱의 배치 요청이 모두 이 메시지를 지난다.
            //    시스템 크기 조절 루프는 창의 실제 크기가 아니라 처음 사각형과 마우스 변위로 다음 사각형을 셈하므로,
            //    걷어 내도 끌기가 어긋나지 않는다.
            //  - 크기가 화면의 frame과 같으면(자리만 옮기기, 최소화에서 되살리기) 그대로 둔다. 화면의 그림이 이미 맞다.
            //    다만 앞서 미룬 배치가 있으면 그 뒤에 줄을 세운다. 먼저 나가면 순서가 뒤집힌다.
            void defer_layered_placement(WINDOWPOS& position)
            {
                if (host_ == nullptr || IsWindowVisible(window_) == FALSE || IsIconic(window_) != FALSE)
                    return;
                if ((position.flags & SWP_NOSIZE) != 0 && (position.flags & SWP_NOMOVE) != 0)
                    return;

                RECT current {};
                if (GetWindowRect(window_, &current) == FALSE)
                    return;
                const screen_bounds base {
                    deferred_placements_.latest().value_or(screen_bounds { current.left, current.top, current.right - current.left, current.bottom - current.top }),
                };
                const screen_bounds target {
                    (position.flags & SWP_NOMOVE) != 0 ? base.x : position.x,
                    (position.flags & SWP_NOMOVE) != 0 ? base.y : position.y,
                    (position.flags & SWP_NOSIZE) != 0 ? base.width : position.cx,
                    (position.flags & SWP_NOSIZE) != 0 ? base.height : position.cy,
                };
                const SIZE shown { layered_frame_size_.value_or(SIZE { base.width, base.height }) };
                const bool resized { deferred_placements_.empty() ? target.width != shown.cx || target.height != shown.cy : target.width != base.width || target.height != base.height };
                if (deferred_placements_.empty() && resized == false)
                    return;

                main_.queue_placement_report();
                position.flags |= SWP_NOSIZE | SWP_NOMOVE;
                const auto now { std::chrono::steady_clock::now() };
                if (resized)
                {
                    // 크기가 바뀌면 popup의 닫힘 계기다 (`WM_SIZE`와 같다). 창 크기는 아직 옛 값이라 여기서 부른다.
                    static_cast<void>(dismiss_popups(popup_dismiss_reason::surface_resized));
                    // 쌓은 뒤에 알린다 — metrics는 가장 새 미룬 배치의 크기를 싣는다. 표는 그다음에 붙인다.
                    deferred_placements_.push(target, 0, now);
                    const std::uint64_t ticket { post_layered_window_metrics() };
                    deferred_placements_.set_latest_ticket(ticket);
                }
                else
                    deferred_placements_.push_move(target, now);
                arm_layered_placement_timer();
                // 기다릴 tree가 없으면(앱이 크기를 받지 않는다) 다음 그리기가 바로 낸다.
                InvalidateRect(window_, nullptr, FALSE);
            }

            // 모든 표면에 공통인 OS 사정이다. 표면마다 다른 것(표시 방식·활성화 여부)은 부른 쪽이 채운다.
            [[nodiscard]] backdrop_environment backdrop_environment_for(const bool layered, const bool activates) const noexcept
            {
                return backdrop_environment {
                    .layered = layered,
                    .activates = activates,
                    .transparency_enabled = system_.transparency,
                    .high_contrast = system_.high_contrast,
                    .remote_session = GetSystemMetrics(SM_REMOTESESSION) != 0,
                    .system_backdrop_supported = system_backdrop_supported_,
                    .accent_supported = accent_backdrop_available(),
                };
            }

            // 모든 표면의 배경 효과를 앱의 선택과 OS 사정에 맞춘다 (backdrop-design.md).
            // 게시 wake와 OS 설정 변경이 부른다. 정한 것이 그대로면 아무것도 하지 않는다.
            //  - 보조 창·popup이 고른 효과는 대조가 표면에 옮겨 둔 것이다 (`adopt`). 새로 만든 표면은 보이기 전에 따로
            //    맞춘다 — 첫 그림부터 효과 위에 선다.
            void refresh_backdrop()
            {
                if (window_ == nullptr)
                    return;
                const std::shared_ptr<const ui_frame> frame { host_ != nullptr ? host_->acquire_frame() : nullptr };
                main_.request_backdrop(frame != nullptr ? frame->backdrop : window_backdrop::none);
                post_backdrop_report(main_.refresh_backdrop(backdrop_environment_for(layered_, true), system_backdrop_supported_));
                for (const std::unique_ptr<secondary_surface>& secondary : windows_)
                    refresh_secondary_backdrop(*secondary);
                for (const std::unique_ptr<popup_surface>& popup : popups_)
                    refresh_popup_backdrop(*popup);
            }

            // 보조 창은 표준 표시이고 활성화되는 창이다 — 주 창의 표준 표시와 같은 길이다.
            void refresh_secondary_backdrop(secondary_surface& secondary)
            {
                post_backdrop_report(secondary.refresh_backdrop(backdrop_environment_for(false, true), system_backdrop_supported_));
            }

            // popup은 표준 표시이지만 활성화되지 않는다 (`WS_EX_NOACTIVATE`). 상태는 알리지 않는다 (`backdrop_report`).
            void refresh_popup_backdrop(popup_surface& popup)
            {
                static_cast<void>(popup.refresh_backdrop(backdrop_environment_for(false, false), system_backdrop_supported_));
            }

            void post_backdrop_report(const std::optional<backdrop_report>& report)
            {
                if (report.has_value() == false || host_ == nullptr || environment_.delegate == nullptr)
                    return;
                try
                {
                    if (app_message message { environment_.delegate->make_backdrop_message(*report) }; message.empty() == false)
                        host_->post_app_message(std::move(message));
                }
                catch (...)
                {
                    report_runtime_error(u8"The backdrop delegate threw an exception.");
                }
            }

            // 미룬 배치의 크기로 metrics를 알리고 그 메시지의 표를 돌려준다. 알리지 못했으면 0이다.
            [[nodiscard]] std::uint64_t post_layered_window_metrics() noexcept
            {
                if (app_message message { make_window_metrics_message() }; message.empty() == false)
                    return host_->post_app_message_ticketed(std::move(message));
                return 0;
            }

            void arm_layered_placement_timer() noexcept
            {
                const std::optional<std::chrono::steady_clock::time_point> deadline { deferred_placements_.deadline(layered_placement_timeout) };
                if (deadline.has_value() == false)
                    return;
                const long long remaining { std::chrono::duration_cast<std::chrono::milliseconds>(*deadline - std::chrono::steady_clock::now()).count() };
                SetTimer(window_, layered_placement_timer_id, static_cast<UINT>(std::max<long long>(remaining + 1, USER_TIMER_MINIMUM)), nullptr);
            }

            [[nodiscard]] std::optional<screen_bounds> take_layered_placement(const std::uint64_t tree_ticket) override
            {
                return deferred_placements_.take_ready(tree_ticket, std::chrono::steady_clock::now(), layered_placement_timeout);
            }

            // `UpdateLayeredWindow`는 위치·크기를 바꿔도 `WM_WINDOWPOSCHANGED`·`WM_SIZE`·`WM_MOVE`를 보내지 않는다
            // (실측). 그 메시지들이 하던 뒤처리를 여기서 한다. 렌더러 크기와 metrics는 이미 새 값이다.
            void layered_placement_presented(const screen_bounds& previous, const screen_bounds& bounds) override
            {
                layered_frame_size_ = SIZE { bounds.width, bounds.height };
                if (previous.x != bounds.x || previous.y != bounds.y)
                    surface_moved(main_.id());
                if (deferred_placements_.empty() == false)
                    return;
                KillTimer(window_, layered_placement_timer_id);
                if (std::exchange(layered_placement_report_, false))
                    post_window_placement();
            }

            // 클립보드 요청을 실행한다.
            // 클립보드는 Win32 자원이라 UI thread 전용이다.
            // 붙여넣기는 읽은 글을 그 텍스트 박스의 insert 편집으로 바꿔 logic에 보낸다.
            void execute_clipboard_request(const clipboard_request& request) noexcept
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
                            dispatch_action(environment_.policy->make_text_edit_action(*edit));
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
                            host_->post_app_message(std::move(message));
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
                            host_->post_app_message(std::move(message));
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
                            host_->post_app_message(std::move(message));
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
                    dispatch_action(environment_.policy->make_text_edit_action(edit));
                }
                catch (...)
                {
                    report_runtime_error(u8"The text edit policy threw an exception.");
                }
            }

            // 클립보드가 바뀌었다 (`WM_CLIPBOARDUPDATE`). 지금 임자가 이 창인지와 바뀐 번호를 앱에 알린다.
            [[nodiscard]] app_message observe_appearance() noexcept
            {
                try
                {
                    return appearance_observer_.observe(system_, environment_.delegate);
                }
                catch (...)
                {
                    report_runtime_error(u8"The system appearance delegate threw an exception.");
                    return {};
                }
            }

            void post_clipboard_change() noexcept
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

            // --- 다시 그리기 ---
            // 무엇을 다시 그릴지 고르는 규칙은 `surface_invalidate.h`의 순수 함수
            // 둘이 정하고, 여기 남는 것은 그 답을 창에 옮기는 일이다 (rendering.md).

            // 표면 id 목록을 다시 그릴 대상으로 표시한다.
            // 빈 id는 주 창이고, 이미 사라진 표면의 id는 조용히 지나간다 —
            // timer가 기억해 둔 목록은 그 사이의 대조보다 낡을 수 있다.
            void invalidate_surfaces(const std::vector<std::u8string>& surfaces) noexcept
            {
                for (const std::u8string& id : surfaces)
                {
                    if (id.empty())
                    {
                        InvalidateRect(window_, nullptr, FALSE);
                        continue;
                    }
                    if (const popup_surface* const popup { find_popup(id) }; popup != nullptr)
                    {
                        InvalidateRect(popup->window(), nullptr, FALSE);
                        continue;
                    }
                    if (const secondary_surface* const secondary { find_secondary(id) }; secondary != nullptr)
                    {
                        InvalidateRect(secondary->window(), nullptr, FALSE);
                        continue;
                    }
                    if (const docked_surface* const docked { find_docked(id) }; docked != nullptr)
                        InvalidateRect(docked->window(), nullptr, FALSE);
                }
            }

            // 살아 있는 표면을 모두 다시 그린다.
            // OS가 팔레트·글꼴 해석을 통째로 바꿨을 때의 길이다.
            void invalidate_all_surfaces() const noexcept
            {
                InvalidateRect(window_, nullptr, FALSE);
                invalidate_popups();
                invalidate_windows();
                for (const std::unique_ptr<docked_surface>& docked : docks_)
                    InvalidateRect(docked->window(), nullptr, FALSE);
            }

            // 주 창이 지금 그리는 tree와 이 게시가 실은 tree다.
            // 주 tree는 표면이 그릴 때 집으므로(`main_surface::prepare_frame`)
            // 목록 대조가 없다 — 다른 표면과 **같은 규칙**으로 견주기만 한다.
            [[nodiscard]] surface_content main_surface_content()
            {
                const std::shared_ptr<const ui_tree> posted { host_ != nullptr ? host_->acquire_ui_tree() : nullptr };
                return surface_content { main_.id(), main_.tree(), posted.get() };
            }

            // 이 게시가 모든 표면의 그림을 바꾸는지 판정한다.
            // frame과 interaction slot은 같은 wake 신호를 사용하므로 마지막 게시본과 비교한다.
            // interaction 또는 appearance가 바뀌면 모든 표면을 무효화한다.
            // 두 비교는 마지막 값을 각각 갱신하므로 단축 평가 없이 모두 실행해야 한다.
            // 발행본이 같으면 같은 element 안의 포인터 이동만으로는 다시 그리지 않는다.
            [[nodiscard]] bool posting_changes_every_surface()
            {
                if (host_ == nullptr)
                    return false;
                bool changed { false };
                if (interaction_snapshot interaction { host_->acquire_interaction() }; interaction != last_interaction_)
                {
                    last_interaction_ = std::move(interaction);
                    changed = true;
                }
                const std::shared_ptr<const ui_frame> frame { host_->acquire_frame() };
                if (frame != nullptr && (frame->appearance != last_appearance_ || frame->fonts != last_fonts_))
                {
                    last_appearance_ = frame->appearance;
                    last_fonts_ = frame->fonts;
                    changed = true;
                }
                return changed;
            }

            // 주 tree와 popup·보조 창 tree들이 next_update로 예고한 시각 중 가장 이른 것에 timer 하나를 건다.
            // caret 깜빡임·tooltip 지연·토스트 흐려짐·회전 표시가 전부 이 경로 하나로 모인다.
            //  - 위상이 각 element의 기준 시각(초점·hover·표시 시각)에서 나오므로
            //    render가 몇 번 겹쳐도 뒤집힘·넘어감 시점은 같다.
            // 예고가 없으면 timer를 꺼 평소 재그리기 비용을 0으로 되돌린다.
            void schedule_update_repaint(const std::u8string& surface, const interaction_snapshot& interaction) noexcept override
            {
                arm_update_timer(&surface, &interaction);
            }

            // 예고를 모아 timer 하나를 걸고 **그때 깨울 표면을 기억한다**.
            // 그 기억이 이 묶음의 핵심이다 — 없으면 보조 창 하나의 회전 표시가
            // 모든 창을 같은 주기로 끌고 간다 (rendering.md).
            //  - `caller`가 nullptr이면 부르는 표면이 없다 (WM_TIMER의 되걸기).
            //    그때는 모든 표면이 발행본을 자기 것으로 거른 값으로 답한다.
            void arm_update_timer(const std::u8string* const caller, const interaction_snapshot* const interaction) noexcept
            {
                const update_context context { .now = std::chrono::steady_clock::now(), .reduce_motion = system_.reduce_motion };
                std::vector<surface_update_deadline> deadlines {};
                deadlines.reserve(1 + popups_.size() + windows_.size());
                // 부르는 표면의 것은 이미 손에 있다 (거기에만 caption hover가 얹혀
                // 있어 caption tooltip의 지연 시각이 여기서 나온다). 나머지 표면에는
                // 거르기 전 발행본을 그 표면의 것으로 걸러 준다 — 부르는 표면의
                // 것을 그대로 주면 그 표면에서 난 초점·hover가 이미 지워져 있어
                // popup 안 caret이 깜빡일 시각을 아무도 예고하지 않는다
                // (multi-window-design.md).
                //  - 발행본은 **남의 표면이 실제로 있을 때만** 집는다. 이 함수는
                //    표면을 그릴 때마다 돌고 스냅샷 하나는 문자열 넷과 끌기 payload
                //    (파일 목록)를 실은 값이라, 창이 하나뿐인 앱에서 매 frame 한 벌을
                //    더 복사하게 둘 이유가 없다. `noexcept` 안의 할당도 그만큼 준다.
                //    되걸기(`caller`가 nullptr)에는 부르는 표면이 없어 첫 표면부터
                //    발행본을 집는다 — 그 길은 render마다가 아니라 tick마다다.
                std::optional<interaction_snapshot> published {};
                const auto ask = [&](const ui_tree* const tree, const std::u8string& id) {
                    if (tree == nullptr)
                        return;
                    if (caller != nullptr && id == *caller)
                    {
                        deadlines.push_back(surface_update_deadline { id, tree->next_update(context, *interaction) });
                        return;
                    }
                    if (published.has_value() == false)
                        published = host_ != nullptr ? host_->acquire_interaction() : (interaction != nullptr ? *interaction : interaction_snapshot {});
                    std::optional<std::chrono::steady_clock::time_point> next { tree->next_update(context, interaction_for_surface(*published, id)) };
                    // 부르는 표면이 아닌 것에는 **그 표면만 아는 상태가 빠져 있다.**
                    // caption hover는 비클라이언트 메시지로만 와 발행본에 실리지
                    // 않으므로 여기서는 되살릴 수 없다. 그 표면이 스스로 답했던 시각을
                    // 잊으면, 다른 표면이 애니메이션 중인 동안 그 표면은 다시 그려지지
                    // 않아 예고를 다시 낼 기회조차 없다 — **caption tooltip이 영영 뜨지
                    // 않는 길**이 그것이다. 아직 지나지 않은 이전 예고를 잇는다.
                    //  - 틀려도 방향은 더 그리는 쪽이고, 그 표면이 그려지는 순간
                    //    자기 상호작용으로 답한 값이 이것을 덮는다.
                    for (const surface_update_deadline& remembered : remembered_deadlines_)
                    {
                        if (remembered.surface != id || remembered.next.has_value() == false || *remembered.next <= context.now)
                            continue;
                        if (next.has_value() == false || *remembered.next < *next)
                            next = remembered.next;
                    }
                    deadlines.push_back(surface_update_deadline { id, next });
                };
                ask(main_.tree(), main_.id());
                for (const std::unique_ptr<popup_surface>& popup : popups_)
                    ask(popup->tree(), popup->id());
                for (const std::unique_ptr<secondary_surface>& secondary : windows_)
                    ask(secondary->tree(), secondary->id());
                for (const std::unique_ptr<docked_surface>& docked : docks_)
                    ask(docked->tree(), docked->id());

                update_timer_plan plan { plan_update_timer(deadlines, context.now, continuous_repaint_interval) };
                timer_wake_ = std::move(plan.wake);
                // 다음 되걸기가 이을 수 있게 이번 답을 남긴다.
                // 사라진 표면의 것은 목록이 살아 있는 표면으로 다시 세워지며 빠진다.
                remembered_deadlines_ = std::move(deadlines);
                if (plan.armed == false)
                {
                    update_timer_armed_ = false;
                    KillTimer(window_, update_timer_id);
                    return;
                }
                // armed는 SetTimer가 실제로 선 뒤에만 참이다.
                // 실패하면 거짓으로 남아 snapshot wake의 가드가 다음 게시에서
                // 다시 시도한다 — 실패를 참으로 적으면 그 가드가 재장전을 건너뛴다.
                update_timer_armed_ = SetTimer(window_, update_timer_id, plan.delay_milliseconds, nullptr) != 0;
            }

            // 테마·키 컬러·글꼴 선호를 state에 옮긴다.
            // frame을 아직 받지 못했으면 기본값(system·mint)이다.
            // 반환된 typeface는 render 호출 동안 살아 있어야 한다.
            [[nodiscard]] sk_sp<SkTypeface> apply_frame_appearance(frame_state& state, const ui_frame* const frame) override
            {
                const appearance_settings appearance { frame != nullptr ? frame->appearance : appearance_settings {} };
                // 고대비 여부는 밝은 모드처럼 캐시를 읽는다.
                // 매 frame·표면마다 시스템 호출을 반복하지 않고 WM_SETTINGCHANGE가 갱신한다.
                state.theme = resolve_color_theme(appearance.theme, system_.high_contrast, system_.prefers_light);
                state.accent_id = appearance.accent_id;
                // 앱이 실은 스타일이다. frame은 이 렌더 동안 살아 있으므로 포인터로 족하다.
                state.style = frame != nullptr ? frame->style.get() : nullptr;
                // 앱이 실은 검사기다. 스타일과 같은 까닭으로 포인터로 족하다.
                state.inspector = frame != nullptr ? &frame->inspector : nullptr;
                // 한 줄 도우미는 문맥 인자가 없어 스타일의 줄바꿈 처리를 프로세스 값으로 건다 (실린 것이 없으면 내장값).
                set_single_line_break(frame_style(state).text.line_break);
                state.reduce_motion = system_.reduce_motion;
                if (state.theme == color_theme::high_contrast)
                    state.high_contrast = system_.contrast_colors;
                // 여기서는 `state`에 tree가 없어 팔레트가 frame의 스타일(게시 때 주 tree의 것에 맞춘 값)에서 온다.
                // 창 테두리는 주 창 하나에 거는 값이라 어느 표면을 그리는 중이든 이 팔레트다.
                const ui_color_palette palette { frame_palette(state) };
                main_.apply_frame_theme(state.theme, palette);
                // 페이지가 배경을 정하기 전의 바닥은 창 바탕이다 — 흰색을 깔면 어두운
                // 화면에서 페이지가 뜨는 동안 흰 판이 번쩍인다. 표면이 자기 값을 걸기 전(`apply_surface_appearance`)의
                // 웹뷰가 이 값을 쓴다.
                webviews_.set_default_background(palette.window_background);

                // 글꼴은 앱 선호가 정한다.
                // registry가 이름이 그대로면 아무 일도 하지 않으므로 매 frame 갱신해도 된다.
                const font_settings fonts { frame != nullptr ? frame->fonts : font_settings {} };
                set_configured_fonts(fonts.ui_family, fonts.code_family);
                sk_sp<SkTypeface> code { configured_code_typeface() };
                state.code_typeface = code.get();
                state.fonts = &font_resolver_;
                return code;
            }

            // 웹뷰의 바닥은 그 웹뷰가 선 표면의 창 바탕이다. 보조 창의 tree가 다른 스타일을 들면 바닥도 따른다.
            void apply_surface_appearance(const std::u8string& surface, const frame_state& state) override
            {
                webviews_.set_surface_background(surface, frame_palette(state).window_background);
            }

            // --- popup 오버레이 ---
            // frame의 popup 목록이 곧 상태다: 실리면 창이 생기고 빠지면 사라진다.
            // 표면 자체(입력·커서·그리기)는 `popup_surface`가 맡고,
            // 여기 남는 것은 목록 대조와 창 수명이다 (win32-surface-design.md).

            void invalidate_popups() const noexcept
            {
                for (const std::unique_ptr<popup_surface>& popup : popups_)
                    InvalidateRect(popup->window(), nullptr, FALSE);
            }

            // popup 창 클래스는 모양마다 하나다. 그림자(`CS_DROPSHADOW`)가 창 클래스의 스타일이라 popup마다 고를 수
            // 없으므로 클래스를 나눈다 (popup-overlay-design.md).
            //  - 직각 창: 그림자는 OS의 것이다 (메뉴·tooltip이 쓰는 그 그림자). popup은 자기 창이라 우리가 그린 것은 창
            //    밖으로 드리울 수 없고, 창 클래스의 drop shadow가 창 둘레에 그것을 얹는다.
            //  - 둥근 창: drop shadow를 쓰지 않는다. 둥글게 잘린 창 밑에 사각 그림자가 깔린다. DWM이 같은 모양의
            //    그림자를 얹는다.
            [[nodiscard]] const std::wstring* ensure_popup_class(const bool rounded)
            {
                bool& registered { rounded ? rounded_popup_class_registered_ : popup_class_registered_ };
                std::wstring& name { rounded ? rounded_popup_class_name_ : popup_class_name_ };
                if (registered)
                    return &name;
                name = config_.class_name + (rounded ? L".PopupRounded" : L".Popup");
                WNDCLASSEXW popup_class {};
                popup_class.cbSize = sizeof(popup_class);
                popup_class.style = CS_HREDRAW | CS_VREDRAW | (rounded ? 0u : CS_DROPSHADOW);
                popup_class.lpfnWndProc = &popup_surface::static_procedure;
                popup_class.hInstance = instance_;
                popup_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
                popup_class.lpszClassName = name.c_str();
                registered = RegisterClassExW(&popup_class) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
                return registered ? &name : nullptr;
            }

            // popup 창의 모서리를 OS가 둥글게 잘라 줄 수 있는가다.
            //  - DWM이 모서리 선택을 받는 판(Windows 11)이어야 한다 — 주 창을 만들 때 한 번 물어 둔다.
            //  - 원격 세션이 아니어야 한다. 원격 데스크톱은 DWM 효과가 꺼져 둥근 창의 그림자와 테두리가 그려지지 않으므로
            //    클래스 그림자와 표면의 선이 있는 직각 창이라야 경계가 남는다.
            [[nodiscard]] bool rounded_popups() const noexcept
            {
                BOOL composition { FALSE };
                return corner_preference_supported_ && GetSystemMetrics(SM_REMOTESESSION) == 0 && SUCCEEDED(DwmIsCompositionEnabled(&composition)) && composition != FALSE;
            }

            // 이 프로세스가 지금 실제로 하는 일을 플랫폼 성질로 게시한다. Win32의 `ui_platform`을 적는 유일한 자리다.
            //  - popup 모양 지원 (`ui_platform::rounded_popup_corners`). 앱은 이것으로 popup 안 tree의 반지름을 고른다.
            //  - 작업 표시줄 요청을 셸에 낼 수 있는가 (`capabilities.taskbar`). 개체를 만들 수 있었는가다.
            //  - OS 알림을 올릴 수 있는가 (`capabilities.notifications`). 앱 식별이 서고 알림 개체를 얻었는가다.
            //  - 그림을 클립보드에 넣을 수 있는가 (`capabilities.clipboard_image_copy`). Win32는 늘 참이다.
            //  - 알림 영역에 아이콘을 세울 수 있는가 (`capabilities.tray`). 주 창이 섰으면 늘 참이다. 늘 참인 칸은 아래 조건에
            //    항을 더하지 않아도 된다. `clipboard_image_copy`가 첫 게시의 표지라 첫 호출에서 함께 적힌다.
            //  - 전역 단축키를 걸 수 있는가 (`capabilities.global_hotkeys`). 주 창이 섰으면 늘 참이다. 조건에는 항을 더했다.
            //  - 웹뷰를 세울 수 있는가와 프로필을 자리마다 가르는가 (`capabilities.webviews`·`webview_profile_isolation`). 웹뷰 host와
            //    Direct3D 렌더러가 build에 든 구성이면 참이다. 웹뷰는 그 렌더러의 합성 아래에만 선다.
            //  - 화면 남기기, 맨 위, 전체 화면은 늘 참이다.
            // 바뀐 때만 적는다. 새 능력은 `ui_platform_capabilities` 끝에 더하고 여기에 한 줄을 더한다.
            void publish_platform()
            {
                ui_platform platform { current_ui_platform() };
                const bool rounded { rounded_popups() };
                const bool taskbar { taskbar_.available() };
                const bool notifications { notifications_available() };
                if (platform.rounded_popup_corners == rounded && platform.capabilities.taskbar == taskbar && platform.capabilities.notifications == notifications
                    && platform.capabilities.clipboard_image_copy && platform.capabilities.global_hotkeys)
                    return;
                platform.rounded_popup_corners = rounded;
                platform.capabilities.taskbar = taskbar;
                platform.capabilities.notifications = notifications;
                platform.capabilities.clipboard_image_copy = true;
                platform.capabilities.tray = true;
                platform.capabilities.global_hotkeys = true;
                const bool webviews { webview_host::built() && direct3d_renderer_built() };
                platform.capabilities.webviews = webviews;
                platform.capabilities.webview_profile_isolation = webviews;
                platform.capabilities.screen_capture = true;
                platform.capabilities.topmost = true;
                platform.capabilities.fullscreen = true;
                set_ui_platform(platform);
            }

            // frame의 스타일과 OS 지원으로 popup 하나의 모양을 푼다 (host의 `resolve_popup_shape_for`).
            [[nodiscard]] popup_shape popup_shape_for(const ui_frame& frame, const ui_popup& popup) const noexcept
            {
                return resolve_popup_shape_for(frame, popup, rounded_popups());
            }

            // frame의 popup 목록과 살아 있는 창을 대조해 만들고·옮기고·없앤다.
            // 대조를 마친 표면들이 지금 무엇을 그리고 있고 이 frame이 무엇을 실었는지
            // 함께 돌려준다 — 다시 그릴 대상을 고르는 것은 부른 쪽이다 (rendering.md).
            // frame의 웹뷰 목록과 살아 있는 것을 대조한다.
            //
            // **창 대조 뒤다.** 앵커 표면이 이미 있어야 그 창을 컨트롤러의
            // parentWindow로 줄 수 있다 (popup과 같은 순서다).
            void synchronize_file_dialog()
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
            [[nodiscard]] file_dialog_result show_file_dialog(const HWND owner, const file_dialog_request& request)
            {
                const app_call_scope call { *this };
                return run_file_dialog(owner, request);
            }

            void complete_file_dialog(const file_dialog_result& result)
            {
                const auto wake = [this]() noexcept {
                    // modal loop나 delegate가 새 frame의 wake를 이미 읽었을 수 있다.
                    if (window_ != nullptr)
                        PostMessageW(window_, snapshot_wake_message, 0, 0);
                };
                const file_dialog_completion completion { file_dialog_gate_, wake };
                if (host_ != nullptr && environment_.delegate != nullptr)
                {
                    auto message { environment_.delegate->make_file_dialog_message(result) };
                    if (host_ != nullptr)
                        host_->post_file_dialog_message(std::move(message));
                }
            }

            // 자기 메시지 루프를 돌릴 수 있는 호출(앱의 훅, 파일 대화상자)이 도는 동안을 센다.
            //  - 그 안에서는 실패를 알리지 않는다. 알림 뒤의 닫기가 창을 없애면 부른 쪽이 사라진 창으로 돌아온다.
            //    가장 바깥 호출이 돌아온 뒤에 미룬 통지를 다시 청한다 (`deliver_failure`).
            class app_call_scope
            {
            public:
                explicit app_call_scope(application_window& self) noexcept
                    : self_ { self }
                {
                    ++self_.app_calls_;
                }
                app_call_scope(const app_call_scope&) = delete;
                app_call_scope& operator=(const app_call_scope&) = delete;
                ~app_call_scope()
                {
                    if (--self_.app_calls_ == 0)
                        self_.signal_failures();
                }

            private:
                application_window& self_;
            };

            void run_app_ui_command(const app_ui_command& command)
            {
                if (host_ == nullptr || environment_.delegate == nullptr)
                    return;
                const app_call_scope call { *this };
                environment_.delegate->execute_app_ui_command(*host_, command);
            }

            void stop_native_delegate()
            {
                if (native_delegate_started_ && host_ != nullptr && environment_.delegate != nullptr)
                {
                    native_delegate_started_ = false;
                    environment_.delegate->on_native_window_destroying(*host_);
                }
            }

            // 스레드를 정리하고 host에서 손을 뗀다. 닫기, 세션 종료, 창 파괴가 함께 쓴다.
            //  - 객체는 놓지 않는다. 앱의 훅이 모달을 돌리는 사이에도 불려, 훅이 돌아와 쥔 참조를 다시 쓸 수 있다 (`owned_host_`).
            void stop_host()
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
            }

            // --- 실행 중 실패 (`app_delegate::on_runtime_failure`) ---
            //
            // 실패는 그리기, 크기 변경, 앱의 factory 한가운데서 난다. 그 자리에서 앱의 훅이나 메시지 상자를 부르면 모달 루프가
            // 돌며 같은 자리로 다시 들어온다. 그래서 난 자리에서는 쌓기만 하고, 창이 자기 메시지를 처리하는 차례에 낸다.

            // 실패 하나를 쌓는다. 진단은 앱이 받든 말든 남긴다.
            void queue_failure(runtime_failure failure) noexcept
            {
                report_runtime_error(failure.message);
                const bool fatal { failure.fatal };
                try
                {
                    // host가 없으면(smoke, 세션 종료 뒤) 알릴 앱도 없다.
                    if (host_ != nullptr)
                    {
                        pending_failures_.push_back(std::move(failure));
                        signal_failures();
                        return;
                    }
                }
                catch (...)
                {
                    // 쌓을 메모리도 없다. 알리지 못해도 멈춘 창은 남기지 않는다.
                }
                if (fatal)
                {
                    exit_code_ = 1;
                    exiting_ = true;
                    closing_after_failure_ = true;
                    if (host_ == nullptr || PostMessageW(window_, WM_CLOSE, 0, 0) == FALSE)
                        PostQuitMessage(exit_code_);
                }
            }

            // logic이나 input thread가 멈췄으면 한 번만 쌓는다.
            void queue_worker_failure() noexcept
            {
                if (worker_failure_queued_ || host_ == nullptr || host_->faulted() == false)
                    return;
                worker_failure_queued_ = true;
                try
                {
                    runtime_failure failure { .kind = runtime_failure_kind::worker_stopped, .fatal = true };
                    failure.message = host_->fault_message();
                    queue_failure(std::move(failure));
                }
                catch (...)
                {
                    // 글을 베낄 메모리도 없다. 빈 글은 옮길 것이 없어 던지지 않는다.
                    queue_failure({ .kind = runtime_failure_kind::worker_stopped, .fatal = true });
                }
            }

            void queue_capture_failure(const std::u8string& surface, const std::u8string& path, const std::u8string& error)
            {
                runtime_failure failure { .kind = runtime_failure_kind::capture_failed };
                failure.message = error;
                failure.surface = surface;
                failure.path = path;
                queue_failure(std::move(failure));
            }

            void surface_render_failed(const std::u8string& surface, const std::u8string& error) noexcept override
            {
                // 주 창을 그리지 못하면 앱을 계속 돌릴 수 없다. 다른 표면은 알리기만 하고 계속 산다.
                const bool main_window { surface.empty() };
                if (main_window)
                    main_render_failed_ = true;
                try
                {
                    runtime_failure failure { .kind = runtime_failure_kind::render_failed, .fatal = main_window };
                    failure.message = error;
                    failure.surface = surface;
                    queue_failure(std::move(failure));
                }
                catch (...)
                {
                    // 글을 베낄 메모리도 없다. 빈 글은 옮길 것이 없어 던지지 않는다.
                    queue_failure({ .kind = runtime_failure_kind::render_failed, .fatal = main_window });
                }
            }

            // 쌓인 실패가 있으면 창의 다음 차례를 청한다.
            void signal_failures() noexcept
            {
                if (window_ == nullptr || notifying_failure_ || pending_failures_.empty())
                    return;
                if (PostMessageW(window_, runtime_failure_message, 0, 0) == FALSE)
                    SetTimer(window_, runtime_failure_timer_id, runtime_failure_retry_milliseconds, nullptr);
            }

            // 앱에 알리고, 받지 않은 치명 실패면 사용자에게 상자로 알린다. 도는 동안 닫기와 다른 통지는 기다린다.
            void notify_failure(const runtime_failure& failure) noexcept
            {
                notifying_failure_ = true;
                try
                {
                    bool accepted { false };
                    try
                    {
                        accepted = environment_.delegate != nullptr && environment_.delegate->on_runtime_failure(*host_, failure);
                    }
                    catch (...)
                    {
                        report_runtime_error(u8"The runtime failure handler threw an exception.");
                    }
                    // 훅의 모달 루프에서 창이 사라졌거나 세션이 끝났으면 상자를 띄울 자리가 없다.
                    if (failure.fatal && accepted == false && window_ != nullptr && host_ != nullptr)
                    {
                        std::wstring title { L"luil error" };
                        if (auto caption { utf8_to_utf16(config_.caption.title) }; config_.caption.title.empty() == false && caption.value.has_value())
                            title = std::move(*caption.value);
                        show_error_box(window_, diagnostic_text(failure.message), title);
                    }
                }
                catch (...)
                {
                    // 상자를 띄울 메모리도 없다. 진단은 이미 남겼고 닫기는 부르는 쪽이 잇는다.
                }
                notifying_failure_ = false;
            }

            // 쌓인 실패 하나를 낸다. 메시지 하나에 하나씩이라 사이사이 다른 메시지가 돈다.
            void deliver_failure()
            {
                if (notifying_failure_ || pending_failures_.empty())
                    return;
                if (host_ == nullptr)
                {
                    pending_failures_.clear();
                    return;
                }
                // 앱이나 OS의 모달 대화상자가 주 창을 막고 있다. 그 루프 안에서 닫으면 대화상자를 부른 쪽이 사라진 창으로
                // 돌아온다. 대화상자가 닫힐 때(`WM_ENABLE`) 다시 온다.
                //  - 앱이 훅 안에서 띄운 것과 파일 대화상자는 주 창을 막지 않을 수 있어 호출의 깊이로 본다. 다시 청하는 것은
                //    그 호출이다 (`app_call_scope`).
                if (IsWindowEnabled(window_) == FALSE || app_calls_ > 0)
                    return;
                // 창을 끌거나 메뉴를 연 채다. 까닭은 같지만 끝났다는 알림이 한 가지가 아니라 잠시 뒤 다시 본다.
                if (in_system_modal_loop())
                {
                    SetTimer(window_, runtime_failure_timer_id, runtime_failure_retry_milliseconds, nullptr);
                    return;
                }
                const runtime_failure failure { std::move(pending_failures_.front()) };
                pending_failures_.pop_front();
                // 훅 안에서 창이 사라져도 종료 코드는 실패를 말한다.
                if (failure.fatal)
                    exit_code_ = 1;
                notify_failure(failure);

                const UINT close { std::exchange(deferred_close_, 0u) };
                if (window_ == nullptr)
                    return;
                if (failure.fatal)
                {
                    // 앱의 닫힘 훅(`ui_frame::close`)을 거치지 않는다. 배치 보고와 종료 저장은 닫기의 정리 길이 한다.
                    //  - 남은 통지는 버린다. 진단은 쌓을 때 남겼다.
                    pending_failures_.clear();
                    exiting_ = true;
                    closing_after_failure_ = true;
                    SendMessageW(window_, WM_CLOSE, 0, 0);
                    return;
                }
                signal_failures();
                if (close != 0)
                    PostMessageW(window_, close, 0, 0);
            }

            void synchronize_webviews()
            {
                if (host_ == nullptr)
                    return;
                last_frame_ = host_->acquire_frame();
                if (last_frame_ == nullptr)
                    return;
                if (native_delegate_started_ && environment_.delegate != nullptr)
                {
                    environment_.delegate->on_native_frame(*host_, *last_frame_);
                    if (host_ == nullptr)
                        return;
                }
                // 배출구는 한 번만 꽂는다. 사건은 입력이 아니라 앱 메시지이고
                // 받는 곳은 logic thread다 (http_client_config::deliver와 같은 자리).
                if (webview_deliver_bound_ == false)
                {
                    // 세션이 끝나면 host는 멈추지만 창과 웹뷰는 남아 사건이 더 온다.
                    webviews_.set_deliver([this](app_message message) {
                        if (host_ != nullptr)
                            host_->post_app_message(std::move(message));
                    });
                    // 초점 신호는 **입력**이다. 앱 메시지가 아니라 raw input으로 가야
                    // input thread의 초점 상태 기계가 그것을 본다.
                    webviews_.set_structure_reporter([this](const std::u8string& anchor, const std::u8string& id) {
                        if (auto* const surface { anchor_surface(anchor) }; surface != nullptr)
                            surface->announce_webview_structure(id);
                    });
                    webviews_.set_focus_reporter([this](const std::u8string& id, const std::u8string& anchor, const webview_focus_signal signal) { report_webview_focus(id, anchor, signal); });
                    // 페이지의 커서는 포인터를 넘긴 뒤 늦게 바뀐다. 가만히 있는 포인터에는 `WM_SETCURSOR`가 오지 않는다.
                    webviews_.set_cursor_reporter([this](const std::u8string& anchor) {
                        if (auto* const surface { anchor_surface(anchor) }; surface != nullptr)
                        {
                            // 잡지 않은 창과 잡은 창 가운데 맞는 쪽만 일한다.
                            surface->refresh_hover_cursor();
                            surface->refresh_captured_cursor();
                        }
                    });
                    webview_deliver_bound_ = true;
                }

                std::vector<webview_target> targets {};
                targets.reserve(last_frame_->webviews.size());
                for (const ui_webview& want : last_frame_->webviews)
                {
                    const window_surface* const anchor { anchor_surface(want.anchor) };
                    targets.push_back(webview_target { &want, anchor != nullptr ? anchor->window() : nullptr, anchor != nullptr && anchor->has_webview_layer(want.layer) });
                }
                std::u8string composition_error {};
                webviews_.synchronize(targets, composition_.acquire(composition_error));
            }

            // 사라지는 popup에 붙은 것들의 닫힘 동작은 `dismissals`에 담는다. 부른 쪽이 자기 일을 마친 뒤에 배분한다
            // (`dispatch_popup_dismissals`).
            [[nodiscard]] std::vector<surface_content> synchronize_popups(std::vector<input_action>& dismissals)
            {
                // 주 창과 함께 파괴된 표면을 먼저 걷어낸다.
                // 표면은 자기 procedure 안에서 자기를 지울 수 없어 창만 놓고 남아 있다.
                std::erase_if(popups_, [](const std::unique_ptr<popup_surface>& popup) { return popup->attached() == false; });

                std::shared_ptr<const ui_frame> frame {};
                if (host_ != nullptr)
                    frame = host_->acquire_frame();
                // 원격 연결이 붙고 떨어지면 둥근 모서리를 쓸 수 있는지가 바뀐다. popup을 대조할 때마다 다시 본다.
                publish_platform();

                std::vector<popup_placement> alive {};
                alive.reserve(popups_.size());
                for (const std::unique_ptr<popup_surface>& popup : popups_)
                    alive.push_back(popup->placement());

                // 원하는 목록은 frame의 popup을 물리 픽셀로 옮긴 것이다.
                // 배율은 앵커 표면의 것이고, 앵커가 아직 없는 popup은 뺀다.
                std::vector<popup_placement> wanted {};
                std::vector<const ui_popup*> sources {};
                // 그 popup을 그릴 배율이다 (사슬 뿌리 표면의 DPI). 앵커가 다른 배율의 모니터로 옮기면 살아 있는 popup도 따른다.
                std::vector<std::uint32_t> wanted_dpi {};
                if (frame != nullptr)
                {
                    std::vector<popup_placement> logical {};
                    for (const auto& popup : frame->popups)
                        logical.push_back({ popup.id, 0, 0, popup.width > 0.0f ? 1 : 0, popup.height > 0.0f ? 1 : 0, popup.anchor });
                    std::vector<std::u8string> roots { u8"" };
                    for (const auto& secondary : windows_)
                        roots.push_back(secondary->id());
                    for (const auto& docked : docks_)
                        roots.push_back(docked->id());
                    for (const auto index : order_popup_placements(logical, roots))
                    {
                        const ui_popup& popup { frame->popups[index] };
                        std::u8string root { popup.anchor };
                        for (std::size_t depth { 0 }; depth < logical.size(); ++depth)
                        {
                            const auto parent { std::find_if(logical.begin(), logical.end(), [&root](const auto& item) { return item.id == root; }) };
                            if (parent == logical.end())
                                break;
                            root = parent->anchor;
                        }
                        const window_surface* const anchor { anchor_surface(root) };
                        if (anchor == nullptr)
                            continue;
                        const float scale { dpi_scale(anchor->dpi()) };
                        wanted.push_back({ popup.id, scaled_pixels(popup.x, scale), scaled_pixels(popup.y, scale),
                            scaled_pixels(popup.width, scale), scaled_pixels(popup.height, scale), popup.anchor, popup_shape_for(*frame, popup).rounded(), popup.transparent
                        });
                        sources.push_back(&popup);
                        wanted_dpi.push_back(anchor->dpi());
                    }
                }

                // frame이 더 싣지 않는 실패 기록은 잊는다.
                std::erase_if(failed_popups_, [&wanted](const std::u8string& id) {
                    for (const popup_placement& placement : wanted)
                        if (placement.id == id)
                            return false;
                    return true;
                });

                const popup_reconcile_result plan { reconcile_popups(alive, wanted) };
                for (const auto& removed : plan.destroy)
                    for (const auto& child : popups_)
                        if (child->id() != removed && anchored_popup(removed, child->id()) != nullptr)
                            collect_popup_dismiss(*child, popup_dismiss_reason::anchor_closed, dismissals);
                for (auto position { plan.destroy.rbegin() }; position != plan.destroy.rend(); ++position)
                    destroy_popup(*position, dismissals);
                for (const std::size_t index : plan.move)
                    move_popup(wanted[index]);
                // 이번 대조에서 만들어진 popup이다.
                // 그릴 것이 통째로 새것이라 아래에서 `current`를 비워 반드시 목록에
                // 들게 한다 — `ShowWindow`의 첫 그리기에 기대지 않는다.
                std::vector<std::u8string> created {};
                for (const std::size_t index : plan.create)
                {
                    // 만들다 실패한 popup은 다시 시도하지 않는다.
                    if (std::find(failed_popups_.begin(), failed_popups_.end(), wanted[index].id) != failed_popups_.end())
                        continue;
                    if (anchor_surface(wanted[index].anchor) == nullptr)
                        continue;
                    create_popup(wanted[index], *sources[index], popup_shape_for(*frame, *sources[index]));
                    if (find_popup(wanted[index].id) != nullptr)
                        created.push_back(wanted[index].id);
                }

                std::vector<surface_content> contents {};
                if (frame == nullptr)
                    return contents;
                contents.reserve(frame->popups.size());
                for (const ui_popup& popup : frame->popups)
                {
                    popup_surface* const alive_popup { find_popup(popup.id) };
                    if (alive_popup == nullptr)
                        continue;
                    const bool fresh { std::find(created.begin(), created.end(), popup.id) != created.end() };
                    // **adopt보다 먼저 견준다.** adopt가 새 tree를 표면에 옮겨 담고
                    // 나면 무엇이 달라졌는지 견줄 것이 남지 않는다.
                    contents.push_back(surface_content { popup.id, fresh ? nullptr : alive_popup->tree(), popup.tree.get() });
                    // 새 frame이 popup을 계속 실었다는 것은 앱이 상태를 유지하기로 했다는 뜻이다.
                    // adopt는 tree 말고도 닫힘 factory와 빗장을 갱신하므로 판정과 무관하게 부른다.
                    static_cast<void>(alive_popup->adopt(popup, popup_shape_for(*frame, popup)));
                    // 앵커가 다른 배율의 모니터로 옮겼으면 popup도 그 배율로 그린다. 물리 자리·크기는 위의 대조가 새 배율로 옮겼다.
                    if (const auto found { std::find_if(wanted.begin(), wanted.end(), [&popup](const popup_placement& item) { return item.id == popup.id; }) };
                        found != wanted.end())
                        if (const std::uint32_t dpi { wanted_dpi[static_cast<std::size_t>(found - wanted.begin())] }; alive_popup->dpi() != dpi)
                        {
                            alive_popup->set_dpi(dpi);
                            InvalidateRect(alive_popup->window(), nullptr, FALSE);
                        }
                    report_popup_metrics(*alive_popup);
                    report_popup_placement(*alive_popup);
                }
                return contents;
            }

            // 게시된 초점 요청을 받고, 들고 있는 요청의 대상이 섰으면 한 번 이행한다 (deferred-focus-design.md).
            //  - 초점은 입력 상태라 직접 세우지 않는다. 보조 기술의 초점 요청과 같은 길(`access_focus_event`)로 보낸다.
            //  - 활성화는 창을 앞으로 세우는 것이다. 앱이 앞 창이 아니면 OS가 막고 작업 표시줄만 깜빡인다 —
            //    앞 창을 빼앗지 않는 OS 규칙을 넘지 않는다. 가짜 누름으로 초점을 세우지도 않는다.
            void advance_focus_request()
            {
                if (host_ == nullptr)
                    return;
                const std::shared_ptr<const ui_frame> frame { host_->acquire_frame() };
                const std::chrono::steady_clock::time_point now { std::chrono::steady_clock::now() };
                const std::optional<focus_request> published { frame != nullptr ? frame->focus : std::nullopt };
                const auto ready = [this](const focus_request& request) {
                    const window_surface* const surface { anchor_surface(request.surface) };
                    if (surface == nullptr || surface->attached() == false || surface->tree() == nullptr)
                        return false;
                    return request.target == ui_element_id {} || focus_target_ready(*surface->tree(), request.target);
                };
                const focus_request_tracker::step step { focus_tracker_.advance(published, now, ready) };

                if (step.fulfil.has_value())
                {
                    const focus_request& request { *step.fulfil };
                    window_surface* const surface { anchor_surface(request.surface) };
                    // popup은 활성화를 받지 않는 표면이다 (`WS_EX_NOACTIVATE`).
                    if (request.activate && surface != nullptr && find_popup(request.surface) == nullptr)
                        bring_window_forward(surface->window());
                    if (request.target != ui_element_id {})
                        host_->post_raw_input(access_focus_event { request.target, request.surface, now });
                }

                if (frame != nullptr && frame->focus_report != nullptr)
                    for (const focus_request_tracker::report& report : step.reports)
                    {
                        try
                        {
                            if (app_message message { frame->focus_report(report.id, report.outcome) }; message.empty() == false)
                                host_->post_app_message(std::move(message));
                        }
                        catch (...)
                        {
                            report_runtime_error(u8"The focus report factory threw an exception.");
                        }
                    }

                KillTimer(window_, focus_request_timer_id);
                if (const std::optional<std::chrono::steady_clock::time_point> deadline { focus_tracker_.deadline() }; deadline.has_value())
                {
                    const auto remaining { std::chrono::ceil<std::chrono::milliseconds>(*deadline - now).count() };
                    SetTimer(window_, focus_request_timer_id, static_cast<UINT>(std::max<long long>(remaining, USER_TIMER_MINIMUM)), nullptr);
                }
            }

            // popup이 붙는 표면이다.
            // 앵커 id가 비어 있으면 주 창이고, 가리키는 보조 창이 없으면 nullptr다
            // (아직 만들어지지 않았거나 이미 닫힌 창이다).
            [[nodiscard]] window_surface* anchor_surface(const std::u8string& anchor)
            {
                if (anchor.empty())
                    return &main_;
                if (auto* const popup { find_popup(anchor) }; popup != nullptr)
                    return popup;
                if (auto* const secondary { find_secondary(anchor) }; secondary != nullptr)
                    return secondary;
                return find_docked(anchor);
            }

            [[nodiscard]] popup_surface* find_popup(const std::u8string& id)
            {
                for (const std::unique_ptr<popup_surface>& popup : popups_)
                    if (popup->id() == id)
                        return popup.get();
                return nullptr;
            }

            // 표면 하나가 keyboard focus를 잃었다.
            // 그 표면과 **그 표면에 붙은 popup들**의 텍스트 초점을 거둔다.
            // 초점이 popup에 있으면 앵커 창의 이벤트만으로는 id가 달라 거둬지지
            // 않고, 그대로 두면 다음에 focus를 얻은 창에서 친 글자가 popup의
            // 박스로 간다 (popup-ime-design.md).
            //  - popup을 닫지는 않는다. 텍스트 칸이 있는 popup은 명시적인
            //    취소로만 닫혀야 한다.
            void surface_focus_lost(const std::u8string& surface) override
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
            void surface_focus_gained(const std::u8string& surface) override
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
            const window_surface* surface_by_id(const std::u8string& id) const noexcept override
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

            const window_surface* surface_of_window(const HWND window) const noexcept override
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

            const window_surface* anchored_popup(const std::u8string& anchor, const std::u8string& id) const noexcept override
            {
                if (id.empty())
                    return nullptr;
                for (const auto& popup : popups_)
                {
                    if (popup->id() != id)
                        continue;
                    const std::u8string* current { &popup->anchor() };
                    for (std::size_t depth { 0 }; depth < popups_.size(); ++depth)
                    {
                        if (*current == anchor)
                            return popup.get();
                        const auto parent { std::find_if(popups_.begin(), popups_.end(), [current](const auto& item) { return item->id() == *current; }) };
                        if (parent == popups_.end())
                            break;
                        current = &(*parent)->anchor();
                    }
                }
                return nullptr;
            }

            // popup 창이 화면에 서는 자리와 보이는 높이다 (물리 픽셀).
            struct popup_screen_area
            {
                int x { 0 };
                int y { 0 };
                int height { 0 };
            };

            // 앵커 표면의 client 자리를 화면 자리로 옮기고 모니터 작업 영역 안으로 다듬는다.
            // 앵커가 사라진 뒤 한 frame 동안은 주 창을 기준으로 물러선다.
            //  - 작업 영역보다 긴 popup은 작업 영역 높이로 줄인다. 내용은 popup이 흘려 보인다
            //    (`popup_surface::set_viewport_height`). 줄이지 않으면 위에 붙고 아래가 화면 밖으로 잘린다.
            //  - 앵커가 흘려 보이는 popup이면 그 안의 자리는 흘린 만큼 올라가 있다 (하위 메뉴가 연 항목 곁에 선다).
            [[nodiscard]] popup_screen_area popup_screen_bounds(const popup_placement& placement)
            {
                const window_surface* const anchor { anchor_surface(placement.anchor) };
                POINT origin { 0, 0 };
                ClientToScreen(anchor != nullptr ? anchor->window() : window_, &origin);
                const popup_surface* const anchor_popup { find_popup(placement.anchor) };
                if (anchor_popup != nullptr)
                    origin.y -= anchor_popup->scroll_offset();
                int x { origin.x + placement.x };
                int y { origin.y + placement.y };
                int height { placement.height };

                RECT desired { x, y, x + placement.width, y + placement.height };
                const HMONITOR monitor { MonitorFromRect(&desired, MONITOR_DEFAULTTONEAREST) };
                MONITORINFO information {};
                information.cbSize = sizeof(information);
                if (GetMonitorInfoW(monitor, &information) != FALSE)
                {
                    const screen_area work { information.rcWork.left, information.rcWork.top, information.rcWork.right, information.rcWork.bottom };
                    height = std::min(height, std::max(1, static_cast<int>(work.bottom - work.top)));
                    if (anchor_popup != nullptr && x + placement.width > work.right)
                        x = origin.x - placement.width;
                    const auto [clamped_x, clamped_y] { clamp_popup_position(x, y, placement.width, height, work) };
                    x = clamped_x;
                    y = clamped_y;
                }
                return { x, y, height };
            }

            // popup의 실제 크기·배율을 알린다 (`ui_popup::metrics`). 같은 값이면 알리지 않는다.
            void report_popup_metrics(popup_surface& popup)
            {
                if (host_ == nullptr)
                    return;
                if (app_message changed { popup.report_metrics() }; changed.empty() == false)
                    host_->post_app_message(std::move(changed));
            }

            void report_popup_placement(popup_surface& popup)
            {
                if (host_ == nullptr || popup.reports_placement() == false)
                    return;
                const window_surface* const anchor { anchor_surface(popup.anchor()) };
                RECT bounds {};
                if (anchor == nullptr || GetWindowRect(popup.window(), &bounds) == FALSE)
                    return;
                POINT origin { bounds.left, bounds.top };
                if (ScreenToClient(anchor->window(), &origin) == FALSE)
                    return;
                if (const auto* parent { find_popup(popup.anchor()) }; parent != nullptr)
                    origin.y += parent->scroll_offset();
                const float scale { dpi_scale(anchor->dpi()) };
                const rect_f actual { origin.x / scale, origin.y / scale, (bounds.right - bounds.left) / scale, (bounds.bottom - bounds.top) / scale };
                if (app_message changed { popup.report_placement(actual) }; changed.empty() == false)
                    host_->post_app_message(std::move(changed));
            }

            void create_popup(const popup_placement& placement, const ui_popup& source, const popup_shape& shape)
            {
                const std::wstring* const class_name { ensure_popup_class(shape.drop_shadow == false) };
                if (class_name == nullptr)
                {
                    failed_popups_.push_back(placement.id);
                    return;
                }

                // 표면을 먼저 만들어 생성 인자로 넘긴다.
                // WM_NCCREATE가 창을 이 표면에 묶는다.
                auto popup { std::make_unique<popup_surface>(*this, placement.id, placement.anchor) };
                popup->set_placement(placement);
                const window_surface* const anchor { anchor_surface(placement.anchor) };
                // popup은 앵커 표면의 배율을 그대로 쓴다 (popup-overlay-design.md).
                popup->set_dpi(anchor != nullptr ? anchor->dpi() : dpi_);
                const popup_screen_area screen { popup_screen_bounds(placement) };
                popup->set_viewport_height(screen.height);
                // 앵커 창이 소유해 언제나 그 위에 있고, 초점·작업 표시줄에는 나타나지 않는다.
                // 그 창이 사라지면 popup도 함께 사라진다.
                const HWND owner { anchor != nullptr ? anchor->window() : window_ };
                const HWND handle {
                    CreateWindowExW(
                        WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | (placement.transparent ? WS_EX_LAYERED : 0), class_name->c_str(), L"", WS_POPUP, screen.x, screen.y, placement.width, screen.height, owner, nullptr, instance_, popup.get()),
                };
                if (handle == nullptr)
                {
                    failed_popups_.push_back(placement.id);
                    return;
                }

                // popup 표면은 CPU 렌더러로 고정한다 (popup-overlay-design.md).
                std::u8string error {};
                if (placement.transparent)
                    popup->set_cpu_presentation({ .layered = true, .click_through = true });
                if (popup->create_renderer(renderer_mode::cpu, {}, placement.width, screen.height, error) == false)
                {
                    popup->report_render_failure(error);
                    DestroyWindow(handle);
                    failed_popups_.push_back(placement.id);
                    return;
                }
                // 모양은 보이기 전에 건다 — 첫 그림부터 둥근 창이다. 모서리가 직각이어도 건다 (`apply_corner`).
                static_cast<void>(popup->adopt(source, shape));
                popup->apply_corner();
                // 배경 효과도 보이기 전에 건다. 첫 그림이 불투명한 판으로 한 번 서지 않는다.
                refresh_popup_backdrop(*popup);
                popups_.push_back(std::move(popup));
                ShowWindow(handle, SW_SHOWNOACTIVATE);
            }

            void move_popup(const popup_placement& placement)
            {
                popup_surface* const popup { find_popup(placement.id) };
                if (popup == nullptr)
                    return;
                const popup_placement previous { popup->placement() };
                const int previous_height { popup->viewport_height() };
                popup->set_placement(placement);
                const popup_screen_area screen { popup_screen_bounds(placement) };
                popup->set_viewport_height(screen.height);
                // 창의 크기는 보이는 높이다. 내용 높이만 바뀌었으면 창은 그대로이고 흘릴 범위만 바뀐다.
                const bool resized { previous.width != placement.width || previous_height != screen.height };
                SetWindowPos(popup->window(), nullptr, screen.x, screen.y, placement.width, screen.height, SWP_NOACTIVATE | SWP_NOZORDER);
                surface_scrolled(placement.id);
                if (previous.height != placement.height)
                    InvalidateRect(popup->window(), nullptr, FALSE);
                if (resized)
                {
                    std::u8string error {};
                    if (popup->resize_renderer(placement.width, screen.height, error) == false)
                        popup->report_render_failure(error);
                    InvalidateRect(popup->window(), nullptr, FALSE);
                }
            }

            // 창 하나가 움직였다.
            // 어느 창을 움직이든 popup 밖 상호작용이라 닫힘 계기는 전부에게 가고,
            // 닫히지 않는 popup 중 **그 표면에 붙은 것**만 따라 옮긴다.
            void surface_moved(const std::u8string& anchor) override
            {
                if (popups_.empty())
                    return;
                static_cast<void>(dismiss_popups(popup_dismiss_reason::surface_moved));
                surface_scrolled(anchor);
            }

            void surface_scrolled(const std::u8string& anchor) override
            {
                for (const std::unique_ptr<popup_surface>& popup : popups_)
                {
                    if (anchored_popup(anchor, popup->id()) == nullptr)
                        continue;
                    // 다른 모니터로 옮겨 작업 영역이 달라졌으면 보이는 높이도 다시 정한다.
                    const popup_screen_area screen { popup_screen_bounds(popup->placement()) };
                    if (screen.height != popup->viewport_height())
                        move_popup(popup->placement());
                    else
                        SetWindowPos(popup->window(), nullptr, screen.x, screen.y, 0, 0, SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOSIZE);
                    report_popup_metrics(*popup);
                    report_popup_placement(*popup);
                }
            }

            void destroy_popup(const std::u8string& id, std::vector<input_action>& dismissals)
            {
                for (const auto& child : popups_)
                    if (child->id() != id && anchored_popup(id, child->id()) != nullptr)
                        collect_popup_dismiss(*child, popup_dismiss_reason::anchor_closed, dismissals);
                for (auto position = popups_.begin(); position != popups_.end(); ++position)
                {
                    if ((*position)->id() != id)
                        continue;
                    // 항목을 먼저 꺼내야 WM_DESTROY 중에도 목록이 일관된다.
                    const std::unique_ptr<popup_surface> taken { std::move(*position) };
                    popups_.erase(position);
                    webview_focus_.forget(id);
                    DestroyWindow(taken->window());
                    return;
                }
            }

            void destroy_all_popups()
            {
                std::vector<input_action> dismissals {};
                while (popups_.empty() == false)
                    destroy_popup(popups_.back()->id(), dismissals);
                static_cast<void>(dispatch_popup_dismissals(std::move(dismissals)));
            }

            // popup 하나의 닫힘 동작을 받아 `dismissals`에 담는다.
            //  - 앱 factory의 예외는 그 popup에서 거둔다. 새면 나머지 popup이 닫히지 않고 이 계기를 낳은 메시지(크기 변경,
            //    활성 전환)의 남은 처리도 건너뛴다.
            void collect_popup_dismiss(popup_surface& popup, const popup_dismiss_reason reason, std::vector<input_action>& dismissals) noexcept
            {
                try
                {
                    if (std::optional<input_action> action { popup.take_dismiss_action(reason) }; action.has_value())
                        dismissals.push_back(std::move(*action));
                }
                catch (...)
                {
                    report_runtime_error(u8"The popup dismiss factory threw an exception.");
                }
            }

            // 모아 둔 닫힘 동작을 차례로 배분한다. 하나라도 냈으면 참이다.
            //  - **`popups_`를 도는 중에는 부르지 않는다.** 동작이 app_ui_command면 delegate가 바로 불리고, 그것이 모달을
            //    돌리면 중첩 메시지 루프가 새 frame을 대조해 popup을 만들고 없앤다. 돌던 반복자와 popup 참조가 낡는다.
            //  - 그래서 부른 뒤에는 `popups_`, `window_`, `host_`가 달라졌을 수 있다.
            bool dispatch_popup_dismissals(std::vector<input_action> dismissals)
            {
                bool dispatched { false };
                for (input_action& action : dismissals)
                {
                    try
                    {
                        dispatch_action(std::move(action));
                        dispatched = true;
                    }
                    catch (...)
                    {
                        report_runtime_error(u8"A popup dismiss action threw an exception.");
                    }
                }
                return dispatched;
            }

            // 닫힘 계기 하나를 모든 popup에 알린다.
            // 닫자는 메시지만 내고 창을 없애는 것은 다음 frame의 대조다.
            // 무엇 하나라도 냈으면 참이다.
            bool dismiss_popups(const popup_dismiss_reason reason) override
            {
                std::vector<input_action> dismissals {};
                popup_surface* deepest { nullptr };
                if (reason == popup_dismiss_reason::escape_key)
                {
                    std::size_t maximum { 0 };
                    for (const auto& popup : popups_)
                    {
                        std::size_t depth { 0 };
                        for (const auto& ancestor : popups_)
                            if (ancestor->id() != popup->id() && anchored_popup(ancestor->id(), popup->id()) != nullptr)
                                ++depth;
                        if (depth > maximum)
                        {
                            maximum = depth;
                            deepest = popup.get();
                        }
                    }
                }
                if (deepest != nullptr)
                    collect_popup_dismiss(*deepest, reason, dismissals);
                else
                {
                    for (const std::unique_ptr<popup_surface>& popup : popups_)
                        collect_popup_dismiss(*popup, reason, dismissals);
                }
                return dispatch_popup_dismissals(std::move(dismissals));
            }

            // --- 보조 top-level 창 ---
            // frame의 windows 목록이 곧 상태다: 실리면 창이 생기고 빠지면 사라진다.
            // 표면 자체(입력·키·IME·caption chrome·그리기)는 `secondary_surface`가
            // 맡고, 여기 남는 것은 목록 대조와 창 수명이다.

            void invalidate_windows() const noexcept
            {
                for (const std::unique_ptr<secondary_surface>& secondary : windows_)
                    InvalidateRect(secondary->window(), nullptr, FALSE);
            }

            [[nodiscard]] bool ensure_secondary_class()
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
            [[nodiscard]] std::vector<surface_content> synchronize_windows()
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

            // frame이 실은 작업 표시줄 요청을 단추에 맞춘다 (taskbar-design.md). 바뀐 것만 셸에 나가고 보고는 상태가
            // 바뀐 단추만 낸다. 게시 wake와 셸의 단추 생성 메시지가 부른다.
            //  - 주 창은 `ui_frame::taskbar`, 독립 창은 `ui_window::taskbar`다. 소유된 창은 단추가 없어 읽지 않는다.
            //  - 주 창이 숨은 동안은 단추가 없다. 요청은 쥐고 호출하지 않으며, 다시 보이면 단추가 새로 서고 메시지가 온다.
            void synchronize_taskbar()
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

            void post_taskbar_report(const std::optional<taskbar_report>& report)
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

            // frame이 실은 알림 영역 아이콘을 셸에 맞춘다 (tray-icon-design.md). 게시 wake·탐색기 재시작·환경 변화가 부른다.
            //  - 주 창이 숨은 동안에도 선다. 아이콘은 창 표면과 무관하다.
            //  - 메뉴가 떠 있는데 아이콘이 빠졌으면 메뉴를 닫는다. 메뉴의 modal 루프 안에서도 이 메시지는 풀린다.
            void synchronize_tray()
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
            void refresh_tray_appearance()
            {
                const tray_appearance appearance { read_tray_appearance() };
                if (appearance == tray_.appearance())
                    return;
                tray_.set_appearance(appearance);
                synchronize_tray();
            }

            // 셸의 알림 영역 콜백이다. 사건은 그 순간의 frame이 실은 것으로 낸다 (메뉴와 `activate`는 견주지 않는다).
            //  - 라이브러리는 창을 앞으로 세우지 않는다. 앱이 `main_hidden`을 끄고 활성화를 싣는다.
            void handle_tray_callback(const WPARAM word_parameter, const LPARAM long_parameter)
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
                    dispatch_action(frame->tray->activate(*event));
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
            void show_tray_menu(const menu_config menu, const screen_point point)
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
                    dispatch_action(menu.select(*key));
                }
                catch (...)
                {
                    report_runtime_error(u8"The tray menu action threw an exception.");
                }
            }

            void post_tray_report(const std::optional<tray_report>& report)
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
            void synchronize_hotkeys()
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
            void handle_hotkey(const WPARAM number)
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
                        dispatch_action(hotkey.pressed());
                    }
                    catch (...)
                    {
                        report_runtime_error(u8"The global hotkey action threw an exception.");
                    }
                    return;
                }
            }

            void post_hotkey_reports(const std::vector<hotkey_report>& reports)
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

            void post_jump_list_report(const std::optional<jump_list_report>& report)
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

            [[nodiscard]] secondary_surface* find_secondary(const std::u8string& id)
            {
                for (const std::unique_ptr<secondary_surface>& secondary : windows_)
                    if (secondary->id() == id)
                        return secondary.get();
                return nullptr;
            }

            void create_secondary(const ui_window& source)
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

            void destroy_secondary(const std::u8string& id)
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

            void destroy_all_secondary_windows()
            {
                while (windows_.empty() == false)
                    destroy_secondary(windows_.back()->id());
            }

            // --- 도킹 표면 (docked-surface-design.md) ---
            // frame의 docked_surfaces 목록이 곧 상태다. 보조 창과 달리 자리는 frame마다 앱의 것이라, 대조할 때마다 다시 풀어
            // 바뀐 것만 창에 건다. 가장자리 자리는 모니터 목록으로 풀고, 목록이 바뀌면 같은 값으로 다시 푼다.

            [[nodiscard]] bool ensure_docked_class()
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

            [[nodiscard]] docked_surface* find_docked(const std::u8string& id)
            {
                for (const std::unique_ptr<docked_surface>& docked : docks_)
                    if (docked->id() == id)
                        return docked.get();
                return nullptr;
            }

            // frame의 docked_surfaces 목록과 살아 있는 도킹 표면을 id로 대조해 만들고 없애고, 자리를 건다.
            // 돌려주는 것은 보조 창 쪽과 같다 (다시 그릴 표면을 고르는 재료).
            [[nodiscard]] std::vector<surface_content> synchronize_docks()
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

            [[nodiscard]] docked_surface* create_docked(const ui_docked_surface& source, const std::optional<screen_rect>& bounds)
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

            void destroy_docked(const std::u8string& id)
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

            void destroy_all_docked_surfaces()
            {
                while (docks_.empty() == false)
                    destroy_docked(docks_.back()->id());
            }

            // 모니터 목록을 다시 읽는다. 달라졌으면 도킹 표면의 자리를 다시 풀고 앱에 새 목록을 알린다.
            //  - 화면 변경·설정 변경·배율 변경마다 불려 자주 온다. 목록이 같으면 아무것도 하지 않는다.
            void refresh_displays()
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
            void report_displays(const ui_frame* const frame)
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

            void displays_changed() override
            {
                refresh_displays();
            }

            int scale_for_dpi(const int value) const noexcept
            {
                return MulDiv(value, static_cast<int>(dpi_), 96);
            }

            // 첫째이면 주 창에 이름 표식을 건다. 둘째 인스턴스가 이 표식으로 첫째의 주 창을 찾는다 (single-instance-args-design.md).
            //  - 표식이 서면 받을 준비가 된 것이다: 단일 인스턴스가 첫째이고 host와 delegate가 있다. 아니면 걸지 않아 보내는 쪽이 `not_found`를 본다.
            //  - 낮은 권한 프로세스가 보낸 인자는 앱이 허락한 경우에만 받는다 (UIPI).
            void publish_instance_mark()
            {
                if (environment_.instance == nullptr || environment_.instance->primary() == false || host_ == nullptr || environment_.delegate == nullptr)
                    return;
                std::optional<std::wstring> property { instance_property_name(environment_.instance->name()) };
                if (property.has_value() == false)
                {
                    report_runtime_error(u8"The instance name is empty or longer than 241 UTF-16 code units, so the main window cannot be marked.");
                    return;
                }
                if (SetPropW(window_, property->c_str(), reinterpret_cast<HANDLE>(1)) == FALSE)
                {
                    report_runtime_error(make_last_error(u8"Failed to mark the main window for the second instance"));
                    return;
                }
                instance_property_ = std::move(*property);
                if (environment_.instance_from_lower_integrity)
                    allow_instance_message(window_);
            }

            // 표식을 지운다. host를 거두기 직전에 부른다 (WM_CLOSE·WM_ENDSESSION·WM_DESTROY).
            //  - 닫기를 앱이 막아 창이 남으면 지우지 않아 표식도 남는다.
            void clear_instance_mark() noexcept
            {
                if (instance_property_.empty())
                    return;
                static_cast<void>(RemovePropW(window_, instance_property_.c_str()));
                instance_property_.clear();
            }

            // 둘째가 보낸 WM_COPYDATA를 읽어 앱에 건넨다. 앱이 받았으면 TRUE다. 모양이 맞지 않거나 앱이 받지 않았으면 FALSE다.
            //  - `lpData`는 이 호출 안에서만 유효해 그 안에서 `instance_arguments`로 옮긴다.
            //  - 앞으로 세우기는 콜백이 true를 답하든 false를 답하든 같다. 숨은 주 창(`ui_frame::main_hidden`)은 보이게 하지 않는다.
            [[nodiscard]] LRESULT receive_instance_message(const COPYDATASTRUCT& data)
            {
                if (host_ == nullptr || environment_.delegate == nullptr)
                    return FALSE;
                const std::span<const std::byte> bytes { static_cast<const std::byte*>(data.lpData), data.lpData != nullptr ? data.cbData : 0 };
                instance_decode_result message { decode_instance_message(data.dwData, bytes) };
                if (message.ok() == false)
                    return FALSE;
                bool accepted { false };
                try
                {
                    const app_call_scope call { *this };
                    accepted = environment_.delegate->on_instance_arguments(*host_, message.value);
                }
                catch (...)
                {
                    report_runtime_error(u8"The instance arguments delegate threw an exception.");
                }
                if (message.activate && IsWindowVisible(window_) != FALSE)
                    bring_window_forward(window_);
                return accepted ? TRUE : FALSE;
            }

            // 대기열의 OS 알림 사건을 앱에 낸다 (os-notification-design.md의 "thread"). UI thread에서만 부른다.
            //  - 게시하지 못한 사건은 되돌려 다음 frame 게시(`snapshot_wake_message`) 때 다시 낸다.
            //  - 눌림을 냈으면 보이는 주 창을 앞으로 세운다. 숨은 주 창(`ui_frame::main_hidden`)은 보이게 하지 않는다.
            void deliver_notification_events()
            {
                if (host_ == nullptr)
                    return;
                const auto make = [this](const notification_event& event) { return environment_.delegate != nullptr ? environment_.delegate->make_notification_message(event) : app_message {}; };
                const auto post = [this](app_message message) { return host_->post_app_message_ticketed(std::move(message)); };
                const notification_delivery delivery { luil::deliver_notification_events(notification_events(), make, post) };
                if (delivery.failed_calls > 0)
                    report_runtime_error(u8"The notification delegate threw an exception.");
                if (delivery.activated && IsWindowVisible(window_) != FALSE)
                    bring_window_forward(window_);
            }

            void report_runtime_error(const std::u8string& error) const noexcept
            {
                try
                {
                    OutputDebugStringW(diagnostic_text(error).c_str());
                }
                catch (...)
                {
                    OutputDebugStringW(L"An error occurred, but there was no memory to describe it.");
                }
                OutputDebugStringW(L"\n");
            }

            HINSTANCE instance_ { nullptr };
            window_config config_ {};
            window_environment environment_ {};
            bool native_delegate_started_ { false };
            HWND window_ { nullptr };
            // 창이 사라지면 메시지 루프를 끝낸다. `create`가 성공한 뒤에만 참이다.
            //  - 만들다 실패해 거두는 창이 `WM_QUIT`을 남기면 뒤이은 시작 실패 상자가 뜨자마자 닫힌다 (`show_error_box`).
            bool quit_on_destroy_ { false };
            // 주 창에 건 표식의 속성 이름이다. 비어 있으면 둘째 인스턴스의 인자를 받지 않는다.
            std::wstring instance_property_ {};
            std::uint32_t dpi_ { 96 };
            std::optional<initial_window_placement> initial_placement_ {};
            // 마지막으로 적용한 창 배치 게시 번호다.
            // 0은 아직 적용한 적이 없다는 뜻이다.
            std::uint64_t applied_window_placement_revision_ { 0 };
            // 최소화된 창이라 미뤄 둔 전체 화면 대조가 있다. 창이 되살아나면 wake를 하나 더 낸다.
            bool placement_waits_for_restore_ { false };
            // 마지막으로 창에 옮긴 `ui_frame::topmost`다. 주 창은 맨 위가 아닌 채로 선다.
            bool applied_topmost_ { false };
            // 대상이 설 때까지 들고 있는 초점 요청이다 (`advance_focus_request`).
            focus_request_tracker focus_tracker_ {};
            // 주 창이 레이어드 창이다 (`window_presentation::layered`).
            bool layered_ { false };
            // 새 tree를 기다리는 크기 변경들이다 (layered-presentation-design.md).
            deferred_placements deferred_placements_ {};
            // 마지막으로 화면에 낸 주 창 frame의 크기다. 크기가 이것과 같은 배치는 미루지 않는다 — 화면의 그림이
            // 이미 그 크기에 맞는다 (최소화에서 되살리기가 그렇다).
            std::optional<SIZE> layered_frame_size_ {};
            // 미룬 배치가 남은 동안 알리지 못한 배치 보고다. 낸 뒤에 알린다 — 그 전에는 OS의 배치가 아직 옛 값이다.
            bool layered_placement_report_ { false };
            // OS의 "앱 모드" 설정이다.
            // 레지스트리 조회는 프레임마다 하지 않고 시작 시 한 번,
            // 이후 WM_SETTINGCHANGE·WM_THEMECHANGED에서만 갱신한다.
            system_appearance system_ { read_system_appearance() };
            system_appearance_observer appearance_observer_ {};
            // DWM에 마지막으로 말한 명암과 테두리 색이다 (아직 말하지 않았으면 비어 있다).
            // 테마 이름이 아니라 **보낸 답**을 기억한다 — 스타일이 바뀌어 같은 테마의 답이
            // 달라지는 경우를 이름으로는 잡을 수 없다.
            // 이 Windows가 시스템 배경 효과를 받는가다. 주 창을 만들 때 한 번 묻는다. 보조 창·popup도 이 답을 쓴다.
            //  - 표면마다 세워 둔 효과와 알린 상태는 표면이 든다 (`window_surface::refresh_backdrop`).
            bool system_backdrop_supported_ { false };
            // 작업 표시줄 단추에 거는 진행률과 오버레이다. 개체는 주 창을 만들 때 연다.
            //  - 창 표면들보다 먼저 선언해 나중에 사라진다. 오버레이 아이콘은 창이 모두 사라진 뒤에 놓는다.
            taskbar_button taskbar_ {};
            // 작업 표시줄 점프 목록을 셸에 내는 자리다. 목록은 셸이 파일로 쥐므로 창이 사라져도 놓을 것이 없다.
            jump_list_writer jump_list_ {};
            // 알림 영역 아이콘이다 (tray-icon-design.md). 주 창을 만들 때 창과 셸 호출을 받는다. 그림 핸들을 쥔다.
            tray_icon_host tray_ {};
            // 알림 영역 메뉴가 떠 있다 (`show_tray_menu`의 modal 루프 안이다).
            bool tray_menu_open_ { false };
            // 전역 단축키다 (global-hotkey-design.md). 주 창을 만들 때 창과 OS 호출을 받는다. 건 장부를 쥔다.
            hotkey_host hotkeys_ {};
            // 지금 실은 텍스트 크기다 (`apply_text_scale`).
            float text_scale_ { 1.0f };
            // 텍스트 크기의 변경 알림이다. 창을 만들 때 구독하고 창이 사라질 때 푼다.
            std::unique_ptr<text_scale_watcher> text_scale_watcher_ {};
            // update timer가 깨울 표면들이다.
            // "그 시각을 답한 표면"을 timer와 함께 들고 있는 것이 표면별 다시 그리기의
            // 절반이다 — 나머지 절반은 frame 대조가 낸다 (rendering.md).
            std::vector<std::u8string> timer_wake_ {};
            // 표면마다 마지막으로 답한 예고다.
            // 되걸 때는 부르는 표면이 없어 caption hover 같은 UI thread만의 상태를
            // 되살릴 수 없으므로, 아직 지나지 않은 이전 답을 잇는 근거로 쓴다.
            std::vector<surface_update_deadline> remembered_deadlines_ {};
            // update timer가 지금 걸려 있는가다.
            // 게시가 예고의 사슬을 **켤 때만** 손대고 이미 도는 사슬은 두기 위한
            // 값이다 — 걸린 timer를 다시 걸면 tick이 뒤로 밀린다.
            bool update_timer_armed_ { false };
            // 다시 그릴 대상을 고를 때 마지막으로 본 발행본·외양이다.
            // frame slot과 interaction slot이 같은 wake를 쓰므로 이것과 견주는 것이
            // "상호작용이 바뀌었나"를 아는 유일한 길이다 (rendering.md).
            interaction_snapshot last_interaction_ {};
            // 커서를 마지막으로 맞춘 Ctrl 상태다 (`refresh_control_cursors`).
            bool cursor_control_ { false };
            appearance_settings last_appearance_ {};
            font_settings last_fonts_ {};
            // 버튼을 눌러 캡처를 잡고 있는 중이다.
            // 자기 ReleaseCapture가 낳는 WM_CAPTURECHANGED와 진짜 캡처 상실을
            // 구분하는 근거다 — 뗌 처리기가 ReleaseCapture 직전에 내린다.
            bool pointer_capture_active_ { false };
            // 앱이 끝내자고 했거나(`ui_command::application_exit`) 계속할 수 없는 실패가 났다. 주 창의 닫힘 훅을 더는 거치지 않는다.
            bool exiting_ { false };
            // 메시지 루프가 돌려줄 종료 코드다. 계속할 수 없는 실패로 끝나면 1이다.
            int exit_code_ { 0 };
            // 앱에 알리지 못한 실행 중 실패다 (`queue_failure`).
            std::deque<runtime_failure> pending_failures_ {};
            // 앱의 통지 훅이나 오류 상자가 돌고 있다. 그동안 새 통지와 닫기를 미룬다.
            bool notifying_failure_ { false };
            // 그동안 미룬 닫기 메시지다. 0이면 없다.
            UINT deferred_close_ { 0 };
            // 자기 메시지 루프를 돌릴 수 있는 호출의 깊이다 (`app_call_scope`).
            int app_calls_ { 0 };
            // 계속할 수 없는 실패를 알렸고 이제 닫는다. 멈춘 worker가 있어도 닫기를 다시 붙들지 않는다.
            bool closing_after_failure_ { false };
            // 멈춘 worker를 이미 쌓았다.
            bool worker_failure_queued_ { false };
            // 녹화 중인 표면과 그 파일 경로다. 멈추다 실패하면 이 경로를 앱에 알린다.
            std::map<std::u8string, std::u8string> recording_paths_ {};
            // 주 창을 그리지 못했다. 닫힐 때까지 그리기와 크기 변경을 건너뛴다.
            bool main_render_failed_ { false };
            // 닫힘 훅을 마지막으로 낸 frame이다. 같은 frame에 거듭 온 요청은 삼킨다.
            std::shared_ptr<const ui_frame> close_requested_frame_ {};
            // 주 창을 숨겨 두었다 (`ui_frame::main_hidden`).
            bool main_hidden_ { false };
            // 창 밖으로 끌고 나간 항목의 그림이다.
            drag_ghost_window drag_ghost_ {};
            // 가족 이름 → typeface(글꼴 미리 보기)와 글자 → 대체 typeface를 함께 맡는다 (host/registry_font_resolver.h).
            registry_font_resolver font_resolver_ {};
            // 프로세스에 하나뿐인 DirectComposition device다.
            // 표면들이 `surface_context`로 빌려 가고, 창별 target·visual은 그
            // 표면의 렌더러가 든다 (webview-composition-design.md).
            //  - **표면들보다 오래 살아야 한다.** 렌더러 소멸자가 이 device로
            //    `Commit`을 부르므로 선언 순서가 곧 파괴 순서의 계약이다.
            composition_host composition_ {};
            // 멈춘 뒤에도 이 객체가 사라질 때까지 둔다. 앱의 훅이 받은 참조가 그 안에서 창이 닫혀도 유효하다
            // (concepts/threading-model.md의 "종료").
            std::unique_ptr<app_host> owned_host_ {};
            // 살아 있는 웹뷰들이다. 창 하나에 하나이고 표면들이 나눠 쓴다.
            webview_host webviews_ {};
            bool webview_deliver_bound_ { false };
            // 이번 표면에서 비울 자리들이다. 표면 하나를 그리는 동안만 유효하다.
            std::vector<pixel_rect> webview_holes_ {};
            webview_focus_history webview_focus_ {};
            // 마지막으로 본 게시본이다. 자리 계산이 그리기 시점에 목록을 다시 본다.
            file_dialog_gate file_dialog_gate_ {};
            std::shared_ptr<const ui_frame> last_frame_ {};
            // 도는 host다. 멈추면 빈다 (`stop_host`).
            app_host* host_ { nullptr };
            // 주 창의 표면이다.
            // 자기 renderer와 TSF 연결을 들고 있다 (win32-surface-design.md).
            main_surface main_ { *this };
            // 살아 있는 popup 표면들이다.
            // frame의 popup 목록과 대조해 유지한다.
            std::vector<std::unique_ptr<popup_surface>> popups_ {};
            std::wstring popup_class_name_ {};
            bool popup_class_registered_ { false };
            // 둥근 popup의 창 클래스다 (drop shadow가 없다).
            std::wstring rounded_popup_class_name_ {};
            bool rounded_popup_class_registered_ { false };
            // DWM이 창 모서리 선택을 받는가다 (Windows 11). 주 창을 만들 때 한 번 묻는다.
            bool corner_preference_supported_ { false };
            // 만들다 실패한 popup·보조 창의 id다.
            // frame 목록에 남아 있는 한 매 frame 생성→실패가 반복되므로
            // 실패를 기억해 건너뛰고, 앱이 목록에서 빼면 잊는다
            // (뺐다가 다시 실으면 그때 새로 시도한다).
            std::vector<std::u8string> failed_popups_ {};
            std::vector<std::u8string> failed_windows_ {};
            // 살아 있는 보조 창 표면들이다.
            // frame의 windows 목록과 대조해 유지한다.
            std::vector<std::unique_ptr<secondary_surface>> windows_ {};
            std::wstring secondary_class_name_ {};
            bool secondary_class_registered_ { false };
            // 살아 있는 도킹 표면들이다 (docked-surface-design.md). frame의 docked_surfaces 목록과 대조해 유지한다.
            std::vector<std::unique_ptr<docked_surface>> docks_ {};
            std::vector<std::u8string> failed_docks_ {};
            std::wstring docked_class_name_ {};
            bool docked_class_registered_ { false };
            // 마지막으로 읽은 모니터 목록이다. 가장자리 자리를 이것으로 풀고, 바뀌면 앱에 알린다.
            std::vector<display_info> displays_ {};
            bool displays_read_ { false };
            // 앱의 알림 곳(`ui_frame::displays`)에 지금 목록을 알렸다. 알림 곳이 처음 실린 frame에서 한 번 알린다.
            bool displays_reported_ { false };
        };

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

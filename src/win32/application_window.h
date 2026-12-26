#pragma once

#include "host/file_dialog_gate.h"
#include "host/focus_request_tracker.h"
#include "host/popup_reconcile.h"
#include "host/registry_font_resolver.h"
#include "host/surface_invalidate.h"
#include "host/system_appearance_observer.h"
#include "host/webview_layout.h"
#include "luil/win32/win32_window.h"
#include "win32/backdrop.h"
#include "win32/composition_device.h"
#include "win32/docked_surface.h"
#include "win32/drag_ghost_window.h"
#include "win32/hotkey_win32.h"
#include "win32/initial_placement.h"
#include "win32/jump_list.h"
#include "win32/layered_placement.h"
#include "win32/main_surface.h"
#include "win32/popup_surface.h"
#include "win32/secondary_surface.h"
#include "win32/surface_window_class.h"
#include "win32/system_appearance_win32.h"
#include "win32/taskbar_button.h"
#include "win32/text_scale.h"
#include "win32/tray_icon_win32.h"
#include "win32/update_schedule.h"
#include "win32/webview_host.h"
#include "win32/window_surface.h"

#include <windows.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace luil::win32 {
    // 주 창의 `SetTimer` 번호다. 같은 창에 거는 표면의 번호(window_surface.cpp의 3, popup_surface.cpp의 5)와 겹치지 않게 둔다.

    // tree가 next_update로 예고한 "다음에 그림이 달라지는 시각"에 다시 그리기 위한 timer다.
    // 매 render가 남은 시간을 다시 계산해 하나만 걸므로 반복 timer가 아니어도 이어진다.
    // 예고가 없으면 timer도 없다.
    //  - 평소에는 이벤트가 있을 때만 그린다.
    inline constexpr UINT_PTR update_timer_id { 1 };
    // 들고 있는 초점 요청의 기한이다 (deferred-focus-design.md).
    inline constexpr UINT_PTR focus_request_timer_id { 2 };
    // 레이어드 표시에서 미룬 배치가 새 tree를 기다리는 기한이다 (`layered_placement_timeout`).
    //  - 3은 표면의 커서 숨김 timer다 (window_surface.cpp). 같은 창에 걸리므로 겹치지 않게 둔다.
    inline constexpr UINT_PTR layered_placement_timer_id { 4 };
    // 실행 중 실패의 통지를 다시 해 보는 timer다. 메시지 큐가 가득 차 `runtime_failure_message`를 게시하지 못했거나 OS의
    // 모달 루프가 돌고 있을 때 건다. popup의 timer(5)와도 겹치지 않는다.
    inline constexpr UINT_PTR runtime_failure_timer_id { 6 };
    inline constexpr UINT runtime_failure_retry_milliseconds { 100 };

    // 주 창의 런타임이다.
    // 창 클래스 등록·조립·표면 목록 대조·프로세스 수명을 맡고,
    // 표면들이 함께 보는 것은 `surface_context`로 연다
    // (win32-surface-design.md).
    //  - 구현은 구역마다 한 파일이고 구역 머리글이 그 이름을 적는다. 이름이 없는 구역은 win32_window.cpp에 있다.
    //  - 함수의 까닭은 구현 곁에 적는다.
    //  - **데이터 멤버의 선언 차례는 파괴 차례의 계약이다.** 구역에 맞추려고 옮기지 않는다.
    class application_window final : public surface_context, private layered_placement_host
    {
    public:
        application_window(HINSTANCE instance, window_config config, window_environment environment) noexcept;
        application_window(const application_window&) = delete;
        application_window(application_window&&) = delete;
        application_window& operator=(const application_window&) = delete;
        application_window& operator=(application_window&&) = delete;
        ~application_window() override;

        [[nodiscard]] bool create(std::u8string& error);
        [[nodiscard]] int run();

    private:
        // --- 메시지와 수명 ---
        [[nodiscard]] int run_message_loop();
        static LRESULT CALLBACK static_window_procedure(HWND window, UINT message, WPARAM word_parameter, LPARAM long_parameter);
        LRESULT handle_window_message(UINT message, WPARAM word_parameter, LPARAM long_parameter);
        void stop_native_delegate();
        void stop_host();

        // --- 표면이 함께 보는 것 (`surface_context`) ---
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

        [[nodiscard]] bool pointer_capture_active() const noexcept override
        {
            return pointer_capture_active_;
        }

        void set_pointer_capture_active(const bool active) noexcept override
        {
            pointer_capture_active_ = active;
        }

        [[nodiscard]] IDCompositionDevice* composition_device(std::u8string& error) noexcept override;
        void report_error(const std::u8string& error) noexcept override;
        void deliver_file_drop(const std::vector<std::u8string>& paths) override;
        void dispatch_action(input_action action) override;
        void surface_focus_lost(const std::u8string& surface) override;
        void surface_focus_gained(const std::u8string& surface) override;
        const window_surface* surface_by_id(const std::u8string& id) const noexcept override;
        const window_surface* surface_of_window(HWND window) const noexcept override;
        [[nodiscard]] window_surface* anchor_surface(const std::u8string& anchor);

        // --- 창 명령과 앱 호출 ---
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

        // 액션에 든 앱 UI 명령을 언제 실행하는가다.
        enum class app_command_turn
        {
            // 이 자리에서 실행한다. 주 창 자신의 차례에만 쓴다.
            now,
            // 지금 메시지가 끝난 뒤 주 창의 차례에 실행한다 (`defer_app_ui_command`).
            next,
        };

        void distribute_action(input_action action, app_command_turn turn);
        void execute_ui_command(ui_command command, bool from_app = false);
        [[nodiscard]] bool request_main_close(bool from_app);
        void run_app_ui_command(const app_ui_command& command);
        void defer_app_ui_command(app_ui_command command);
        void run_waiting_app_ui_commands();
        [[nodiscard]] bool request_signal_lost() const noexcept;
        void handle_requests(UINT signal);
        void signal_snapshot() noexcept;
        void post_close(UINT message) noexcept;
        void repost_refused_signals() noexcept;

        // --- 실행 중 실패: application_window_failures.cpp ---
        void queue_failure(runtime_failure failure) noexcept;
        void queue_worker_failure() noexcept;
        void queue_capture_failure(const std::u8string& surface, const std::u8string& path, const std::u8string& error);
        void surface_render_failed(const std::u8string& surface, const std::u8string& error) noexcept override;
        void signal_failures() noexcept;
        void notify_failure(const runtime_failure& failure) noexcept;
        void deliver_failure();
        void report_runtime_error(const std::u8string& error) const noexcept;

        // --- 주 창의 배치와 metrics: application_window_placement.cpp ---
        void set_dpi(std::uint32_t dpi) noexcept;
        int scale_for_dpi(int value) const noexcept;
        void fit_initial_bounds() noexcept;
        void change_fullscreen(bool enter);
        void apply_main_visibility();
        void post_window_placement() noexcept;
        void constrain_moving_window(RECT& bounds) noexcept;
        void apply_requested_window_placement();
        void apply_requested_topmost();
        void apply_window_placement(const window_placement& requested);
        [[nodiscard]] app_message make_window_metrics_message() noexcept;
        void post_window_metrics() noexcept;
        void defer_layered_placement(WINDOWPOS& position);
        [[nodiscard]] std::uint64_t post_layered_window_metrics() noexcept;
        void arm_layered_placement_timer() noexcept;
        [[nodiscard]] std::optional<screen_bounds> take_layered_placement(std::uint64_t tree_ticket) override;
        void layered_placement_presented(const screen_bounds& previous, const screen_bounds& bounds) override;

        // --- 다시 그리기: application_window_repaint.cpp ---
        void invalidate_surfaces(const std::vector<std::u8string>& surfaces) noexcept;
        void invalidate_all_surfaces() const noexcept;
        void invalidate_popups() const noexcept;
        void invalidate_windows() const noexcept;
        [[nodiscard]] surface_content main_surface_content();
        [[nodiscard]] bool posting_changes_every_surface();
        [[nodiscard]] bool any_surface_showing() const noexcept;
        void schedule_update_repaint(const std::u8string& surface, const interaction_snapshot& interaction) noexcept override;
        void arm_update_timer(const std::u8string* caller, const interaction_snapshot* interaction) noexcept;
        void refresh_captured_cursors();
        void refresh_control_cursors();
        void update_drag_ghost();

        // --- OS 외양과 플랫폼 성질: application_window_appearance.cpp ---
        [[nodiscard]] sk_sp<SkTypeface> apply_frame_appearance(frame_state& state, const ui_frame* frame) override;
        void apply_surface_appearance(const std::u8string& surface, const frame_state& state) override;
        [[nodiscard]] app_message observe_appearance() noexcept;
        void apply_text_scale(float factor) noexcept;
        void refresh_text_scale() noexcept;
        [[nodiscard]] backdrop_environment backdrop_environment_for(bool layered, bool activates) const noexcept;
        void refresh_backdrop();
        void refresh_secondary_backdrop(secondary_surface& secondary);
        void refresh_popup_backdrop(popup_surface& popup);
        void post_backdrop_report(const std::optional<backdrop_report>& report);
        [[nodiscard]] bool rounded_popups() const noexcept;
        void publish_platform();

        // --- popup 오버레이: application_window_popups.cpp ---
        // popup 창이 화면에 서는 자리와 보이는 높이다 (물리 픽셀).
        struct popup_screen_area
        {
            int x { 0 };
            int y { 0 };
            int height { 0 };
        };

        [[nodiscard]] const std::wstring* ensure_popup_class(bool rounded);
        [[nodiscard]] popup_shape popup_shape_for(const ui_frame& frame, const ui_popup& popup) const noexcept;
        [[nodiscard]] std::vector<surface_content> synchronize_popups(std::vector<input_action>& dismissals);
        [[nodiscard]] popup_surface* find_popup(const std::u8string& id);
        const window_surface* anchored_popup(const std::u8string& anchor, const std::u8string& id) const noexcept override;
        [[nodiscard]] popup_screen_area popup_screen_bounds(const popup_placement& placement);
        void report_popup_metrics(popup_surface& popup);
        void report_popup_placement(popup_surface& popup);
        void create_popup(const popup_placement& placement, const ui_popup& source, const popup_shape& shape);
        void move_popup(const popup_placement& placement);
        void surface_moved(const std::u8string& anchor) override;
        void surface_scrolled(const std::u8string& anchor) override;
        void destroy_popup(const std::u8string& id, std::vector<input_action>& dismissals);
        void destroy_all_popups();
        void collect_popup_dismiss(popup_surface& popup, popup_dismiss_reason reason, std::vector<input_action>& dismissals) noexcept;
        bool dispatch_popup_dismissals(std::vector<input_action> dismissals);
        bool dismiss_popups(popup_dismiss_reason reason) override;

        // --- 보조 top-level 창: application_window_secondary.cpp ---
        [[nodiscard]] std::vector<surface_content> synchronize_windows();
        [[nodiscard]] secondary_surface* find_secondary(const std::u8string& id);
        void create_secondary(const ui_window& source);
        void destroy_secondary(const std::u8string& id);
        void destroy_all_secondary_windows();

        // --- 도킹 표면과 모니터 목록: application_window_docks.cpp ---
        [[nodiscard]] docked_surface* find_docked(const std::u8string& id);
        [[nodiscard]] std::vector<surface_content> synchronize_docks();
        [[nodiscard]] docked_surface* create_docked(const ui_docked_surface& source, const std::optional<screen_rect>& bounds);
        void destroy_docked(const std::u8string& id);
        void destroy_all_docked_surfaces();
        void refresh_displays();
        void report_displays(const ui_frame* frame);
        void displays_changed() override;

        // --- 웹뷰: application_window_webviews.cpp ---
        void synchronize_webviews();
        [[nodiscard]] std::span<const pixel_rect> apply_webviews(const std::u8string& surface, const ui_tree* tree, composition_renderer* composition, int client_width, int client_height) override;
        void report_webview_focus(const std::u8string& id, const std::u8string& anchor, webview_focus_signal signal);
        void focus_anchor_window(const std::u8string& anchor);
        [[nodiscard]] bool relay_webview_pointer(const std::u8string& surface, UINT message, WPARAM word_parameter, int client_x, int client_y) override;
        [[nodiscard]] std::optional<HCURSOR> webview_cursor(const std::u8string& surface, int client_x, int client_y, bool surface_captured) override;
        void webview_pointer_left(const std::u8string& surface) override;
        void cancel_webview_pointer(const std::u8string& surface) override;
        [[nodiscard]] bool relay_webview_pointer_input(const std::u8string& surface, const webview_pointer_input& input) override;
        void cancel_webview_pointer_input(const std::u8string& surface, std::uint32_t pointer_id) override;
        [[nodiscard]] HWND webview_automation_window(const std::u8string& surface, const std::u8string& id) override;
        [[nodiscard]] std::u8string webview_of_automation_window(const std::u8string& surface, HWND window) override;
        [[nodiscard]] std::u8string webview_drop_page(const std::u8string& surface, int client_x, int client_y) override;
        [[nodiscard]] page_drop_receiver* webview_drop_receiver() noexcept override;

        // --- 셸 연동 (작업 표시줄, 점프 목록, 알림 영역, 전역 단축키): application_window_shell.cpp ---
        void handle_shell_event(const std::u8string& surface, shell_event event) override;
        void synchronize_taskbar();
        void post_taskbar_report(const std::optional<taskbar_report>& report);
        void post_jump_list_report(const std::optional<jump_list_report>& report);
        void synchronize_tray();
        void refresh_tray_appearance();
        void handle_tray_callback(WPARAM word_parameter, LPARAM long_parameter);
        void show_tray_menu(menu_config menu, screen_point point);
        void post_tray_report(const std::optional<tray_report>& report);
        void synchronize_hotkeys();
        void handle_hotkey(WPARAM number);
        void post_hotkey_reports(const std::vector<hotkey_report>& reports);

        // --- 클립보드, 화면 남기기, 파일 대화상자: application_window_requests.cpp ---
        void execute_clipboard_request(const clipboard_request& request, app_command_turn turn) noexcept;
        // 표면마다 하나인 입력기 연결을 모두 본다 (popup은 자기 것이 없다).
        void for_each_text_input(const std::function<void(tsf_input_session&)>& visit);
        void post_clipboard_change() noexcept;
        void execute_capture(const capture_request& request);
        void execute_record(const record_request& request);
        [[nodiscard]] window_surface* surface_for_capture(const std::u8string& surface);
        void synchronize_file_dialog();
        [[nodiscard]] file_dialog_result show_file_dialog(HWND owner, const file_dialog_request& request);
        void complete_file_dialog(const file_dialog_result& result);

        // --- 초점 요청, 둘째 인스턴스, OS 알림: application_window_activation.cpp ---
        void advance_focus_request();
        void publish_instance_mark();
        void clear_instance_mark() noexcept;
        [[nodiscard]] LRESULT receive_instance_message(const COPYDATASTRUCT& data);
        void deliver_notification_events();

        // --- 상태 ---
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
        // 표면들의 예고와 update timer가 깨울 표면이다.
        update_schedule update_schedule_ {};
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
        // 표면과 popup 닫힘이 내어 주 창의 다음 차례를 기다리는 앱 UI 명령이다. UI thread만 만진다.
        std::vector<app_ui_command> deferred_app_ui_commands_ {};
        // 모달에서 다음 신호를 받으면 앞 차례에 꺼낸 묶음의 남은 명령부터 잇는다.
        struct app_command_batch
        {
            std::vector<app_ui_command> commands {};
            std::size_t next { 0 };
        };
        app_command_batch deferred_batch_ {};
        app_command_batch host_batch_ {};
        // 요청의 신호를 게시하지 못했다는 표시다 (`handle_requests`). host를 만들 때 세운다.
        //  - 다른 thread의 깨우기가 세운다. 그 함수가 함께 들고 있어 창과 host가 사라진 뒤에 불려도 살아 있다.
        std::shared_ptr<std::atomic<bool>> request_signal_lost_ {};
        // `snapshot_wake_message`를 게시하지 못했다는 표시다 (`repost_refused_signals`). 수명은 위의 것과 같다.
        std::shared_ptr<std::atomic<bool>> snapshot_signal_lost_ {};
        // 게시하지 못한 닫기 메시지다. 0이면 없다 (`post_close`).
        UINT refused_close_ { 0 };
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
        file_dialog_gate file_dialog_gate_ {};
        // 마지막으로 본 게시본이다. 자리 계산이 그리기 시점에 목록을 다시 본다.
        std::shared_ptr<const ui_frame> last_frame_ {};
        // 도는 host다. 멈추면 빈다 (`stop_host`).
        app_host* host_ { nullptr };
        // 주 창의 표면이다.
        // 자기 renderer와 TSF 연결을 들고 있다 (win32-surface-design.md).
        main_surface main_ { *this };
        // 살아 있는 popup 표면들이다.
        // frame의 popup 목록과 대조해 유지한다.
        std::vector<std::unique_ptr<popup_surface>> popups_ {};
        surface_window_class popup_class_ {};
        // 둥근 popup의 창 클래스다 (drop shadow가 없다).
        surface_window_class rounded_popup_class_ {};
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
        surface_window_class secondary_class_ {};
        // 살아 있는 도킹 표면들이다 (docked-surface-design.md). frame의 docked_surfaces 목록과 대조해 유지한다.
        std::vector<std::unique_ptr<docked_surface>> docks_ {};
        std::vector<std::u8string> failed_docks_ {};
        surface_window_class docked_class_ {};
        // 마지막으로 읽은 모니터 목록이다. 가장자리 자리를 이것으로 풀고, 바뀌면 앱에 알린다.
        std::vector<display_info> displays_ {};
        bool displays_read_ { false };
        // 앱의 알림 곳(`ui_frame::displays`)에 지금 목록을 알렸다. 알림 곳이 처음 실린 frame에서 한 번 알린다.
        bool displays_reported_ { false };
    };
}

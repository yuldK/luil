#include "luil/macos/macos_app.h"

#include "host/app_call_guard.h"
#include "host/file_dialog_gate.h"
#include "host/focus_request_tracker.h"
#include "host/font_registry.h"
#include "host/docked_placement.h"
#include "host/frame_state.h"
#include "host/notification_queue.h"
#include "host/overlay_input.h"
#include "host/popup_dismiss.h"
#include "host/popup_reconcile.h"
#include "host/popup_metrics.h"
#include "host/registry_font_resolver.h"
#include "host/system_popup.h"
#include "host/skia_renderer.h"
#include "host/system_appearance_observer.h"
#include "host/text_input_host.h"
#include "host/webview_layout.h"
#include "host/window_metrics_report.h"
#include "luil/text/utf8_text.h"
#include "luil/theme/ui_theme.h"
#include "luil/ui/draw_primitives.h"
#include "luil/ui/ui_platform.h"
#include "luil/ui/webview_element.h"
#include "luil/win32/win32_window.h"
#include "macos/accessibility_macos.h"
#include "macos/accessibility_mapping.h"
#include "macos/app_menu_macos.h"
#include "macos/content_container.h"
#include "macos/cpu_skia_renderer.h"
#include "macos/dock_macos.h"
#include "macos/drag_format_rules.h"
#include "macos/file_dialog_macos.h"
#include "macos/focused_text.h"
#include "macos/frame_capture.h"
#include "macos/hotkey_macos.h"
#include "macos/ime_document.h"
#include "macos/input_script.h"
#include "macos/macos_clipboard.h"
#include "macos/macos_input.h"
#include "macos/macos_text.h"
#include "macos/menu_rules.h"
#include "macos/metal_skia_renderer.h"
#include "macos/notification_center.h"
#include "macos/paste_text.h"
#include "macos/reentry_gate.h"
#include "macos/runtime_failures.h"
#include "macos/secret_keyboard.h"
#include "macos/single_instance_receiver.h"
#include "macos/surface_capture.h"
#include "macos/tray_icon_macos.h"
#include "macos/webview_host.h"
#include "macos/window_rules.h"
#include "luil/text/fonts.h"
#include "luil/ui/caption_element.h"
#include "text/skia_setup.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkSurface.h"
#include "include/core/SkTypeface.h"

#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace luil::macos {
    class application;
    struct native_surface;
}

// 창 내용 영역의 view다. 이벤트를 C++ 앱으로 넘기고, 입력기(NSTextInputClient)의 창구가 된다.
@interface LuilView : NSView <NSTextInputClient>
@property(nonatomic, assign) luil::macos::application* owner;
@property(nonatomic, assign) luil::macos::native_surface* surface;
@end

// 메뉴의 단축키(Command+Q·H·M)는 창이 내용(Skia view·웹뷰)보다 먼저 본다. host가 세우는 세 창 class가 모두 이 규칙이다.

// 도킹 표면과 소유 보조 창의 판이다. 테두리가 없어도 활성화를 청하면(`focus_request::activate`) 키보드를 받는다.
@interface LuilDockPanel : NSPanel
@end

// 주 창과 독립 창이다. 테두리 없는 창(`application_config::borderless`, 앱이 스스로 바꾼 `styleMask`)도 키·주 창이 된다.
@interface LuilWindow : NSWindow
// 입력 대본 전용이다 (`scale` 명령). 창이 이 배율의 화면으로 옮긴 것처럼 `backingScaleFactor`를 바꾸고 배율 변경을 알린다.
// 0이면 실제 화면의 배율로 돌아간다. 배율이 다른 화면이 없는 기계에서 화면 간 이동의 host 길을 밟아 보려는 것이다.
- (void)luilSimulateBackingScale:(CGFloat)scale;
@end

// popup 하나의 판이다 (`ui_frame::popups`). 키 창·주 창이 되지 않고 눌러도 앱을 활성화하지 않는다 (Win32 `WS_EX_NOACTIVATE`).
@interface LuilPopupPanel : NSPanel
// 키 창이 될 수 있는가다. 이 앱에 키 창이 없을 때 연 시스템 항목 판만 참이다 (주 창이 숨거나 앱이 뒤에 있어도 키보드를 받는다).
//  - 키 창이 있을 때 연 판은 거짓이다. 그 판을 눌러 키를 가져가면 키 창이던 주 창이 키를 잃어 판에 `activation_changed`가 간다.
@property(nonatomic, assign) BOOL keyable;
@end

// 시스템 제목 막대에 세운 caption 앱 단추의 누름을 C++ 앱으로 넘긴다 (`caption_config::app_buttons`).
@interface LuilTitlebarTarget : NSObject
@property(nonatomic, assign) luil::macos::application* owner;
@property(nonatomic, assign) luil::macos::native_surface* surface;
- (void)press:(NSButton*)sender;
@end

// 창의 닫기·크기·배율·초점 알림을 C++ 앱으로 넘긴다.
@interface LuilWindowDelegate : NSObject <NSWindowDelegate>
@property(nonatomic, assign) luil::macos::application* owner;
@property(nonatomic, assign) luil::macos::native_surface* surface;
@end

// 앱 종료 요청(Command+Q, Dock의 종료)·앱 활성화·가리기·시스템 모양 변화와 윈도우 메뉴의 항목을 C++ 앱으로 넘긴다.
@interface LuilApplicationDelegate : NSObject <NSApplicationDelegate, LuilWindowMenuTarget>
@property(nonatomic, assign) luil::macos::application* owner;
// 건 관찰(NSApp의 모양 KVO, 알림 셋)을 거두고 owner를 끊는다. 건 적이 없으면 관찰은 그대로 둔다.
- (void)luilStopObserving;
- (void)luilShowNotices:(id)sender;
@end

namespace luil::macos {
    namespace {
        // 시간이 흘러야 바뀌는 그림을 이 간격보다 촘촘히 그리지 않는다 (iOS와 같은 60fps다. Win32·Android는 33ms다).
        constexpr std::chrono::milliseconds continuous_repaint_interval { 16 };

        void log_error(const std::u8string& message)
        {
            std::fprintf(stderr, "luil: %.*s\n", static_cast<int>(message.size()), reinterpret_cast<const char*>(message.data()));
        }

        // 앱의 함수를 부른다. 던지면 `failure`를 진단으로 남기고 빈 값을 준다 (host/app_call_guard.h).
        //  - 요소의 가상 함수(그리기, hit test 등)는 감싸지 않는다. 던지지 않아야 하는 함수다.
        template<typename call_type>
        auto call_app(const char8_t* const failure, call_type&& call) noexcept
        {
            return guard_app_call(call, [failure] { log_error(failure); });
        }

        // AppleEvent의 네 글자 코드다. 사유 상수(`AERegistry.h`·`CarbonEvents.h`)의 헤더에 기대지 않으려고 글자로 적는다.
        [[nodiscard]] constexpr std::uint32_t four_char_code(const char (&code)[5]) noexcept
        {
            return (static_cast<std::uint32_t>(static_cast<unsigned char>(code[0])) << 24)
                | (static_cast<std::uint32_t>(static_cast<unsigned char>(code[1])) << 16)
                | (static_cast<std::uint32_t>(static_cast<unsigned char>(code[2])) << 8)
                | static_cast<std::uint32_t>(static_cast<unsigned char>(code[3]))
            ;
        }

        // 지금 처리하는 종료 요청이 로그아웃·재시작·시스템 종료의 것인가다. loginwindow는 종료 AppleEvent에 사유('why?')를
        // 싣는다: 'shut'(`kAEShutDown`), 'rest'(`kAERestart`), 'rlgo'(`kAEReallyLogOut`).
        //  - 메뉴의 Command+Q는 AppleEvent가 없고 Dock 종료에는 사유가 없다. 사유를 읽지 못하면 거짓이라 그 종료는 지금처럼
        //    닫힘 훅을 거친다.
        [[nodiscard]] bool session_ending()
        {
            NSAppleEventDescriptor* const event { [[NSAppleEventManager sharedAppleEventManager] currentAppleEvent] };
            if (event == nil)
                return false;
            constexpr std::uint32_t reason_keyword { four_char_code("why?") };
            NSAppleEventDescriptor* reason { [event attributeDescriptorForKeyword:reason_keyword] };
            if (reason == nil)
                reason = [event paramDescriptorForKeyword:reason_keyword];
            if (reason == nil)
                return false;
            const std::uint32_t type_code { [reason typeCodeValue] };
            const std::uint32_t value { type_code != 0 ? type_code : static_cast<std::uint32_t>([reason enumCodeValue]) };
            return value == four_char_code("shut")
                || value == four_char_code("rest")
                || value == four_char_code("rlgo")
            ;
        }

        [[nodiscard]] std::chrono::steady_clock::time_point now() noexcept
        {
            return std::chrono::steady_clock::now();
        }

        // UI thread를 깨우는 길이다. 다른 thread가 부르면 메인 run loop에 블록을 하나 올린다.
        //  - 블록은 모든 공통 모드(`kCFRunLoopCommonModes`)에서 돈다 — 창 크기를 끄는 동안(이벤트 추적 모드)에도 깨어난다.
        //  - 같은 깨우기가 이미 올라가 있으면 다시 올리지 않는다.
        //  - 앱이 사라진 뒤 도착한 블록은 아무 일도 하지 않는다 (`target`이 비었다).
        struct wake_state
        {
            std::atomic<bool> scheduled { false };
            // 메인 thread만 읽고 쓴다.
            application* target { nullptr };
        };

        [[nodiscard]] std::optional<ui_color> color_of(NSColor* const color)
        {
            NSColor* const rgb { [color colorUsingColorSpace:[NSColorSpace sRGBColorSpace]] };
            if (rgb == nil)
                return std::nullopt;
            const auto channel = [](const CGFloat value) { return static_cast<std::uint8_t>(std::lround(std::clamp(value, CGFloat { 0 }, CGFloat { 1 }) * 255.0)); };
            return make_ui_color(channel(rgb.redComponent), channel(rgb.greenComponent), channel(rgb.blueComponent));
        }

        // 고대비 팔레트에 쓸 색이다. macOS는 대비 늘리기에도 Windows 같은 고대비 색 집합을 주지 않아 밝은 모양이면 흰 바탕,
        // 어두운 모양이면 검정 바탕의 기본 색이다 (iOS·Android와 같은 값). 그대로 두면 밝은 모양에서도 검정 바탕이 된다.
        [[nodiscard]] high_contrast_colors appearance_contrast_colors(const bool prefers_light) noexcept
        {
            high_contrast_colors colors {};
            if (prefers_light == false)
                return colors;
            const ui_color black { make_ui_color(0, 0, 0) };
            const ui_color white { make_ui_color(255, 255, 255) };
            colors.window_background = white;
            colors.window_foreground = black;
            colors.highlight_background = black;
            colors.highlight_foreground = white;
            colors.emphasis = make_ui_color(0, 0, 160);
            colors.button_background = white;
            colors.button_foreground = black;
            colors.disabled_foreground = make_ui_color(96, 96, 96);
            return colors;
        }

        [[nodiscard]] NSCursor* cursor_for(const ui_cursor cursor)
        {
            switch (cursor)
            {
            case ui_cursor::text:
                return [NSCursor IBeamCursor];
            case ui_cursor::hand:
                return [NSCursor pointingHandCursor];
            case ui_cursor::grab:
                return [NSCursor openHandCursor];
            case ui_cursor::grabbing:
                return [NSCursor closedHandCursor];
            case ui_cursor::resize_horizontal:
                return [NSCursor resizeLeftRightCursor];
            case ui_cursor::resize_vertical:
                return [NSCursor resizeUpDownCursor];
            case ui_cursor::not_allowed:
                return [NSCursor operationNotAllowedCursor];
            // macOS에는 공개된 기다림 커서가 없다 (시스템이 바쁜 앱에 회전 커서를 스스로 보인다).
            case ui_cursor::wait:
                return [NSCursor arrowCursor];
            default:
                return [NSCursor arrowCursor];
            }
        }

        // 화면 좌표의 약속이다 (`screen_point`, `window_placement`, `window_screen_anchor`).
        //  - 원점은 주 화면(메뉴 막대가 있는 화면)의 왼쪽 위이고 아래로 늘어난다 (Win32의 가상 화면처럼).
        //  - 단위는 점에 **주 화면의 배율**을 곱한 픽셀이다. 배율이 다른 화면이 섞여도 한 값으로 자리를 되돌리기 위해서다.
        [[nodiscard]] CGFloat primary_scale()
        {
            NSArray<NSScreen*>* const screens { [NSScreen screens] };
            return screens.count > 0 && screens[0].backingScaleFactor > 0 ? screens[0].backingScaleFactor : 1.0;
        }

        [[nodiscard]] CGFloat primary_height()
        {
            NSArray<NSScreen*>* const screens { [NSScreen screens] };
            return screens.count > 0 ? screens[0].frame.size.height : 0.0;
        }

        // AppKit의 화면 점(왼쪽 아래 원점) → luil의 화면 픽셀(왼쪽 위 원점).
        [[nodiscard]] screen_point to_screen_pixels(const NSPoint point)
        {
            const CGFloat scale { primary_scale() };
            return { static_cast<int>(std::lround(point.x * scale)), static_cast<int>(std::lround((primary_height() - point.y) * scale)) };
        }

        // luil의 화면 픽셀(왼쪽 위 원점) → AppKit의 화면 점(왼쪽 아래 원점).
        [[nodiscard]] NSPoint from_screen_pixels(const int x, const int y)
        {
            const CGFloat scale { primary_scale() };
            return NSMakePoint(x / scale, primary_height() - y / scale);
        }

        // 이벤트에 실린 표면 표식을 채운다. 비어 있으면 그 표면의 것이다 — router가 popup 밖의 사건을 빈 표식(주 창)으로 두므로
        // 보조 창에서는 그 창의 id로 바꾼다. popup의 사건은 이미 popup id를 갖는다.
        void label_surface(raw_input_event& event, const std::u8string& surface)
        {
            if (surface.empty())
                return;
            std::visit(
                [&surface](auto& value) {
                    if constexpr (requires { value.surface; })
                        if (value.surface.empty())
                            value.surface = surface;
                },
                event);
        }
    }

    // popup 판 하나의 상태다 (`ui_frame::popups`). 자리는 앵커 기준이고, 판이 선 화면 자리는 host가 정한다.
    struct popup_state
    {
        std::u8string anchor {};
        // 시스템 항목에 붙은 판이면 그 배치다 (`ui_popup::system_anchor`). 그때 `anchor`·`x`·`y`는 쓰지 않는다.
        std::optional<popup_system_anchor> system {};
        // 시스템 항목 판을 처음 보일 때 키 창으로 세울지 본 적이 있는가다 (한 번만 본다).
        bool key_checked { false };
        // 앵커 표면 내용 기준의 자리와 크기다 (논리 픽셀 = 점).
        float x { 0.0f };
        float y { 0.0f };
        float width { 0.0f };
        float height { 0.0f };
        // 내용이 판보다 길면 흘린 양과 그 끝이다 (물리 픽셀).
        float scroll_y { 0.0f };
        float max_scroll_y { 0.0f };
        popup_shape shape {};
        // 이 판을 실은 frame의 스타일이다 (`ui_frame::style`). 휠 한 칸의 줄 높이가 그리기와 같은 스타일을 따른다.
        std::shared_ptr<const ui_style> style {};
        bool transparent { false };
        window_backdrop backdrop { window_backdrop::none };
        std::function<input_action(popup_dismiss_reason)> dismiss {};
        bool requested { false };
        std::function<app_message(const rect_f&)> placed {};
        std::optional<rect_f> reported_bounds {};
        // 실제 크기·배율의 통지다 (`ui_popup::metrics`). 판을 다시 만들면 새로 시작한다.
        popup_metrics_report metrics {};
        // 둥근 판의 테두리에 마지막으로 칠한 색과 그때의 배율이다. 배율이 다른 화면으로 따라 옮기면 1px 두께를 다시 맞춘다.
        std::optional<ui_color> border_color {};
        float border_scale { 0.0f };
    };

    // 창 하나다. 주 창(`id`가 빈 것)과 보조 창(`ui_window::id`), 도킹 표면, popup 판이 같은 모양이다.
    //  - 자기 view·렌더러·크기·배율, 입력 router, 다시 그릴 표식과 다음 그림 예고를 갖는다.
    //  - 보조 창은 frame이 실은 `ui_window`의 사본(`want`)과 그 tree를 갖는다. 주 창의 tree는 host가 준다. popup 판은 `want.tree`에
    //    그 tree를 든다.
    struct native_surface
    {
        std::u8string id {};
        ui_window want {};
        NSWindow* window { nil };
        LuilContainerView* container { nil };
        LuilView* view { nil };
        LuilWindowDelegate* delegate { nil };
        std::unique_ptr<renderer_host> renderer {};
        std::optional<renderer_backend> reported_backend {};
        int width { 1 };
        int height { 1 };
        float scale { 1.0f };
        // popup 판이면 그 상태다. 판의 입력 router는 판 하나를 흘리는 자리로만 쓴다.
        std::optional<popup_state> popup {};
        overlay_input_router router {};
        // 앱이 caption을 그리는 창이다 (`application_config::borderless`). caption 띠의 누름은 host가 먼저 본다.
        bool custom_caption { false };
        // caption 끌기 중이다. 끌기를 시작한 창 사각형과 그때의 포인터다 (화면 픽셀).
        bool dragging { false };
        screen_rect drag_start {};
        screen_point drag_pressed {};
        // 눌린 caption 창 단추다. 같은 단추 위에서 떼면 실행한다 (Win32 `caption_click_executes`).
        caption_hit pressed_caption { caption_hit::client };
        // 제목 막대가 없는 창의 확대다. 시스템 확대(`isZoomed`)는 제목 막대가 없는 창에서 거짓 참을 내므로 host가 직접 든다.
        bool zoomed { false };
        std::optional<NSRect> restore_frame {};
        // 제목 막대가 있는 보조 창이 확대를 풀면 돌아갈 자리다. 시스템 확대는 그 자리를 알려 주지 않는다 (`report_placement`).
        zoom_memory zoom_return {};
        // 보조 창이 전체 화면으로 드나드는 중이다. 주 창은 `fullscreen_transition_`이 든다.
        bool fullscreen_transition { false };
        // 시스템 제목 막대에 세운 caption 앱 단추다 (`caption_config::app_buttons`). 마지막으로 세운 단추들의 모양을 견준다.
        NSTitlebarAccessoryViewController* titlebar { nil };
        LuilTitlebarTarget* titlebar_target { nil };
        std::vector<std::tuple<std::u8string, char32_t, std::u8string, bool>> titlebar_buttons {};
        bool dirty { true };
        std::optional<std::chrono::steady_clock::time_point> update_deadline {};
        // 앱에 알린 크기·배율이다. 창마다 따로 든다.
        window_metrics_report metrics_report {};
        std::optional<window_placement> reported_placement {};
        bool pointer_over_webview { false };
        bool cursor_hidden { false };
        // 비치는 창의 그림자를 다시 잴 때다 (크기·모양이 바뀌었다).
        bool shadow_stale { true };
        // 사용자가 가장자리를 끌어 크기를 바꾸는 중이다. 배치는 끝에 한 번 알린다 (Win32 `WM_EXITSIZEMOVE`와 같다).
        bool live_resizing { false };
        // 가림 알림이 마지막으로 알린 값이다. 알림이 오기 전의 새 창은 가리지 않은 것으로 본다 (`report_lifecycle`).
        bool occluded { false };
        // 배경 효과 view(창 내용 맨 아래)와 마지막으로 알린 상태다. 효과가 섰으면 바탕을 `backdrop_background`로 칠한다.
        NSVisualEffectView* effect { nil };
        bool backdrop_applied { false };
        std::optional<backdrop_report> reported_backdrop {};
        // 도킹 표면이다 (`ui_frame::docked_surfaces`). `want`에는 그 tree와 metrics만 옮겨 든다. 자리가 풀리지 않으면 숨는다.
        bool docked { false };
        std::optional<screen_rect> docked_bounds {};
        // 이 창에 선 웹뷰들과, 아래층이 비울 구멍, 마지막으로 본 초점이다 (`ui_webview::anchor`가 이 창).
        std::unique_ptr<webview_host> webviews {};
        std::vector<pixel_rect> webview_holes {};
        ui_element_id last_webview_focus {};
        // VoiceOver의 창구다 (NSAccessibility). view보다 먼저 끊는다.
        std::unique_ptr<accessibility_bridge> accessibility {};
        // 이 표면의 녹화다 (`record_request`).
        frame_recorder recorder {};
        // 그리지 못한 것을 이미 알렸다. 다시 그려지면 푼다 (`surface_render_failed`).
        bool render_failing { false };
        // 닫힘 요청을 낸 frame이다. 같은 frame에 거듭 온 요청은 삼킨다.
        std::shared_ptr<const ui_frame> close_requested_frame {};

        [[nodiscard]] bool main() const noexcept
        {
            return id.empty();
        }
    };

    // AppKit 앱 하나의 수명이다. 메인 thread에서만 산다 — 그 thread가 luil의 UI thread다.
    //  - 입력기가 묻는 창구(`text_input_host`)도 맡는다. 초점을 가진 텍스트 칸을 tree에서 찾는다.
    class application final : public text_input_host
    {
        // 입력기의 조합 상태다. 조합 글은 화면에만 보이고(`post_composition`), 확정되면 칸에 넣는다.
        struct composition_state
        {
            text_input_target target { text_input_target::none };
            text_field field {};
            // 조합을 시작한 때의 확정 글(`input_document`)과, 조합 글이 대신하는 그 안의 구간이다 (UTF-8 byte).
            text_input_document base {};
            std::size_t begin { 0 };
            std::size_t end { 0 };
            std::u8string marked {};
            // 조합 글 안의 선택이다 (UTF-8 byte). 끝이 caret이다.
            text_span selected {};
            // 입력기가 정한 구간을 바꾸는 조합이다 (재변환). 앱의 선택과 다른 자리라 확정도 그 구간을 바꾸는 편집이다.
            bool replaces { false };
        };

    public:
        application(const application_config& config, const application_environment& environment)
            : config_ { config }
            , environment_ { environment }
        {
        }

        application(const application&) = delete;
        application(application&&) = delete;
        application& operator=(const application&) = delete;
        application& operator=(application&&) = delete;

        ~application() override
        {
            // 앱 delegate는 이 객체와 함께 놓인다. NSApp이 놓인 delegate로 KVO·위임을 보내지 않게 먼저 끊는다.
            [application_delegate_ luilStopObserving];
            if (application_delegate_ != nil && NSApp.delegate == application_delegate_)
                [NSApp setDelegate:nil];
            wake_->target = nullptr;
            if (timer_ != nil)
                [timer_ invalidate];
            if (clipboard_timer_ != nil)
                [clipboard_timer_ invalidate];
            for (auto popup { popups_.rbegin() }; popup != popups_.rend(); ++popup)
                destroy_popup(**popup);
            popups_.clear();
            watch_outside_presses(false);
            for (std::unique_ptr<native_surface>& surface : secondary_)
                destroy_window(*surface);
            secondary_.clear();
            if (main_.accessibility != nullptr)
                main_.accessibility->detach();
            main_.accessibility.reset();
            main_.renderer.reset();
            set_font_fallback(nullptr);
            set_system_accent(std::nullopt);
        }

        // --- text_input_host ---

        [[nodiscard]] std::optional<text_input_target> focused_text_target() const override
        {
            if (host_ == nullptr || environment_.policy == nullptr)
                return std::nullopt;
            const interaction_snapshot interaction { host_->acquire_interaction() };
            // 초점이 선 곳이 이 앱이 그리는 표면(창이나 그 위의 popup)이어야 한다.
            if (interaction.focused_surface.empty() == false && find_surface(interaction.focused_surface) == nullptr && find_popup(interaction.focused_surface) == nullptr)
                return std::nullopt;
            return text_target_of(interaction.focused_input.kind);
        }

        [[nodiscard]] text_input_document committed_document() const override
        {
            const text_location location { focused_text_location() };
            if (location.element == nullptr)
                return focused_text_target().has_value() ? focused_text_.missing(focused_field()) : focused_text_.none();
            const auto ask = [&location] { return location.element->text_input(); };
            return focused_text_.read(focused_field(), ask, [] { log_error(u8"The focused text element threw an exception."); });
        }

        [[nodiscard]] std::optional<rect_f> text_rect(const text_input_document& document, const std::size_t begin, const std::size_t end) const override
        {
            const text_location location { focused_text_location() };
            if (location.element == nullptr)
                return std::nullopt;
            const auto ask = [&] { return location.element->text_span_bounds(text_span_query { document.text, document.caret, begin, end }, default_text_measurer()); };
            std::optional<rect_f> span { call_app(u8"The focused text element threw an exception.", ask) };
            if (span.has_value())
                span->y += location.origin_y;
            return span;
        }

        void post_composition(text_composition_event event) override
        {
            if (environment_.policy != nullptr)
                shadow_.note_message(dispatch_ticketed(call_app(u8"The text composition policy threw an exception.", [&] { return environment_.policy->make_text_composition_action(event); })));
        }

        // 읽기 전용 칸에 가는 편집은 버린다 (Win32 `surface_tsf_host::post_edit`과 같다). `apply_text_edit`은 읽기 전용을 모른다.
        void post_edit(text_edit_request request) override
        {
            if (drops_edit(request.target) == false)
                send_edit(request);
        }

        // --- 시작과 끝 ---

        [[nodiscard]] int run()
        {
            if (start() == false)
                return 1;
            // 시작 훅의 모달 중에 앱이 끝났다. 거둔 창을 다시 보이지 않는다.
            if (stopped_)
                return exit_code_;
            if (config_.smoke_test)
            {
                // 첫 frame이 게시될 때까지 기다렸다가 한 번 그리고 끝낸다.
                const auto deadline { now() + std::chrono::seconds { 5 } };
                while (host_->acquire_ui_tree() == nullptr && now() < deadline && host_->faulted() == false)
                    [[NSRunLoop currentRunLoop] runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
                const bool drawn { host_->acquire_ui_tree() != nullptr && render(main_) };
                stop();
                return drawn ? 0 : 1;
            }
            [main_.window makeKeyAndOrderFront:nil];
            [NSApp activateIgnoringOtherApps:YES];
            // 저장해 둔 전체 화면은 창이 보인 뒤에야 들어갈 수 있다.
            if (initial_fullscreen_)
                set_fullscreen(true);
            pump();
            // 처음 자리를 정하는 동안(가운데 놓기, 저장 배치, 앱이 `on_native_window_created`에서 고친 창)의 이동은 알리지 않았다.
            // 창이 보인 지금의 실제 자리를 한 번 알린다. 앱이 저장해 둘 첫 배치다.
            placement_ready_ = true;
            report_placement(main_);
            luil_run_input_script(main_.window, main_.view);
            // 첫 `pump`가 이미 끝냈으면 돌지 않는다. run 앞의 `stop:`은 아무 일도 하지 않는다.
            if (quitting_ == false)
                [NSApp run];
            stop();
            return exit_code_;
        }

        // frame은 그대로인데 화면에 설 것이 달라졌다 (웹뷰가 첫 문서를 다 읽었다).
        void redraw()
        {
            mark_all_dirty();
            pump();
        }

        // 다른 thread가 깨웠다.
        void on_wake()
        {
            execute_host_commands();
            // 앞서 inbox가 차서 내지 못한 알림 사건을 다시 낸다.
            deliver_notification_events();
            mark_all_dirty();
            pump();
        }

        // 주 창의 닫기 단추·Command+Q다. 앱이 닫힘을 받아 가면(`ui_frame::close`) 그 동작만 낸다.
        void request_close(const bool from_app)
        {
            if (hold_close(from_app ? deferred_close::app : deferred_close::user))
                return;
            if (exiting_ == false && host_ != nullptr)
            {
                const std::shared_ptr<const ui_frame> frame { host_->acquire_frame() };
                if (frame != nullptr && frame->close != nullptr)
                {
                    if (main_.close_requested_frame == frame && from_app == false)
                        return;
                    main_.close_requested_frame = frame;
                    try
                    {
                        dispatch(frame->close(), command_turn::now);
                    }
                    catch (...)
                    {
                        log_error(u8"The main window close action threw an exception.");
                    }
                    return;
                }
            }
            quit();
        }

        // 앱 종료 요청이다 (`applicationShouldTerminate:`). Command+Q와 Dock의 종료는 주 창의 닫기와 같은 길이다.
        //  - 로그아웃·재시작·시스템 종료는 닫힘 훅을 거치지 않고 끝낸다 (ui_frame.h의 닫힘 훅 약속, Win32 `WM_ENDSESSION`).
        //    훅이 확인 창을 띄우거나 주 창을 숨기면 앱이 남아 세션 종료가 멈춘다. `quit`이 `app_host::shutdown`을 마친다.
        //  - 참이면 AppKit이 지금 프로세스를 끝내도 된다. 세션 종료이고 정리(종료 저장까지)를 마친 때다. 세션 종료에 취소로 답하면
        //    우리가 뒤이어 끝나도 loginwindow가 로그아웃·재시작·시스템 종료 전체를 그만둔다.
        //  - 그 밖에는 거짓이다. 끝낼지는 닫힘 훅이 정하고, 끝나면 `[NSApp stop:]`으로 `run_application`이 돌아온다.
        //  - modal 창이나 sheet가 떠 있으면 AppKit이 이 물음 없이 종료를 막는다 (`NSWindow.preventsApplicationTerminationWhenModal`의
        //    기본값).
        [[nodiscard]] bool request_terminate()
        {
            const bool session { session_ending() };
            switch (terminate_step_for(quitting_, session))
            {
            // 거두었는데 run이 아직 돈다. 다시 끝낸다. 거두는 도중에 다시 들어왔으면(앱 훅의 modal 창) 아직 끝내지 못한다.
            case terminate_step::end_run:
                end_run();
                break;
            case terminate_step::quit_now:
                exiting_ = true;
                quit();
                break;
            case terminate_step::ask_app:
                request_close(false);
                break;
            }
            return terminate_allowed(session, closed_);
        }

        // 보조 창의 닫기 단추다. 창을 없애는 것은 앱이 목록에서 빼는 것이다 (`ui_window::close`). 게시된 frame당 한 번만 낸다.
        void request_window_close(native_surface& surface)
        {
            if (surface.main())
            {
                request_close(false);
                return;
            }
            if (surface.want.close == nullptr || host_ == nullptr)
                return;
            const std::shared_ptr<const ui_frame> frame { host_->acquire_frame() };
            if (surface.close_requested_frame == frame)
                return;
            surface.close_requested_frame = frame;
            try
            {
                dispatch(surface.want.close());
            }
            catch (...)
            {
                log_error(u8"A window close action threw an exception.");
            }
            pump();
        }

        // 스레드를 모두 정리하고 run loop를 끝낸다. 창은 그 뒤에 닫는다.
        // host와 창은 한 번만 거둔다. run을 끝내는 일은 거듭 불러도 된다 (`end_run`).
        void quit()
        {
            if (quitting_ == false)
            {
                quitting_ = true;
                stop();
                for (std::unique_ptr<native_surface>& surface : secondary_)
                    [surface->window orderOut:nil];
                [main_.window orderOut:nil];
                closed_ = true;
            }
            end_run();
        }

        // `[NSApp run]`을 끝낸다.
        //  - modal 세션(대화상자·패널의 `runModal`)이 도는 동안의 `stop:`은 그 세션만 끝낸다. 그대로 두면 창이 모두 사라진 프로세스가
        //    남는다. 세션을 먼저 끊고, 세션이 끝난 뒤의 바깥 run loop에서 다시 부른다 (`schedule_modal_abort`).
        //  - 거듭 불려도 된다. `stop:`은 끝낸다는 표시를 다시 세울 뿐이고, 빈 이벤트가 남아도 다루는 곳이 없다.
        void end_run()
        {
            if ([NSApp modalWindow] != nil)
            {
                schedule_modal_abort(16);
                return;
            }
            [NSApp stop:nil];
            // `stop:`은 이벤트 하나를 처리한 뒤에야 run을 끝낸다. 빈 이벤트를 넣어 곧바로 끝나게 한다.
            NSEvent* const event { [NSEvent otherEventWithType:NSEventTypeApplicationDefined location:NSZeroPoint modifierFlags:0 timestamp:0
                                                  windowNumber:0 context:nil subtype:0 data1:0 data2:0]
            };
            [NSApp postEvent:event atStart:YES];
        }

        // 다음 차례에 modal 세션을 끊는다. `abortModal`은 예외로 세션을 빠져나갈 수 있어, 다른 일이 쌓인 stack이 아닌 빈 블록에서
        // 마지막에 부른다.
        //  - 겹친 세션은 안쪽부터 하나씩 끝난다. 끊기지 않는 세션에 매달려 돌지 않게 횟수를 둔다. 남으면 종료를 다시 청할 때 잇는다.
        //  - 뒤를 이을 블록은 `abortModal` 바로 앞, 같은 블록 안에서 넣는다. run loop는 블록 목록을 떼어 내 돌리므로, 먼저 넣어 둔
        //    블록은 예외가 그 목록과 함께 버린다. 도는 중에 넣은 블록은 새 목록에 들어가 남는다.
        void schedule_modal_abort(const int attempts)
        {
            if (attempts <= 0)
                return;
            const std::shared_ptr<wake_state> state { wake_ };
            CFRunLoopRef const loop { CFRunLoopGetMain() };
            CFRunLoopPerformBlock(loop, kCFRunLoopCommonModes, ^{
              if (state->target == nullptr)
                  return;
              if ([NSApp modalWindow] == nil)
              {
                  state->target->end_run();
                  return;
              }
              state->target->schedule_modal_abort(attempts - 1);
              state->target->schedule_end_run();
              [NSApp abortModal];
            });
            CFRunLoopWakeUp(loop);
        }

        // 바깥 run loop(기본 모드)로 돌아오면 `end_run`을 부른다.
        //  - modal 세션 안에서 기본 모드가 돌 수도 있다. 그때 `end_run`을 부르면 세션 끊기가 겹겹이 불어나므로 자리만 다시 잡는다.
        //    run loop를 깨우지 않아 기다리는 동안 헛돌지 않는다.
        void schedule_end_run()
        {
            const std::shared_ptr<wake_state> state { wake_ };
            CFRunLoopPerformBlock(CFRunLoopGetMain(), kCFRunLoopDefaultMode, ^{
              if (state->target == nullptr)
                  return;
              if ([NSApp modalWindow] != nil)
                  state->target->schedule_end_run();
              else
                  state->target->end_run();
            });
        }

        // --- 창 알림 ---

        // popup 판은 이동·크기·끌기 알림을 무시한다. 판의 이동·크기는 host가 옮긴 것이라, 이 길로 다시 들어오면 판이 판을 닫고
        // 옮기는 되돌이가 된다 (Win32 popup이 `WM_MOVE`를 타지 않는 것과 같다). 판이 쓰는 알림은 가림(`on_occlusion_changed`)과
        // 시스템 항목 판의 키 상실(`on_key_window`)뿐이다.

        // popup 판의 크기 알림은 무시한다.
        void on_resized(native_surface& surface)
        {
            if (surface.popup.has_value())
                return;
            surface.metrics_report.ask_again();
            refresh_metrics(surface);
            report_placement(surface);
            pump();
        }

        void on_key_window(native_surface& surface, const bool key)
        {
            // 시스템 항목 판은 키 창이 될 수 있다. 그 판이 키를 잃으면 다른 창·앱으로 옮긴 것이다.
            if (host_ != nullptr && surface.popup.has_value() && surface.popup->system.has_value() && key == false)
            {
                static_cast<void>(dismiss_popups(popup_dismiss_reason::activation_changed));
                pump();
                return;
            }
            if (host_ == nullptr || surface.popup.has_value())
                return;
            if (key)
                host_->post_raw_input(surface_focus_gained_event { surface.id });
            else
            {
                commit_composition();
                // 앱이 주 창을 숨겨 키를 잃은 것은 사용자의 전환이 아니다. 주 창 없이 서는 시스템 항목 판에는 묻지 않는다.
                static_cast<void>(dismiss_popups(popup_dismiss_reason::activation_changed, hiding_main_ == false));
                host_->post_raw_input(surface_focus_lost_event { surface.id });
                // 닫힘을 물리치고 남은 popup(글을 치는 판)에 논리 초점이 서 있으면 함께 거둔다. 아니면 다른 창에서 친 글이
                // 그 판의 칸으로 간다 (Win32 `surface_focus_lost`, active-surface-design.md). 얻음은 퍼뜨리지 않는다.
                for (const std::unique_ptr<native_surface>& popup : popups_)
                {
                    if (anchored_to(*popup, surface.id))
                        host_->post_raw_input(surface_focus_lost_event { popup->id });
                }
            }
            surface.dirty = true;
            pump();
        }

        // 앱이 앞에 섰거나 다른 앱에 자리를 내줬다. 수명 주기는 활성이 아니라 보임을 따른다 (`report_lifecycle`).
        void on_active(const bool active)
        {
            watch_clipboard(active);
            // 걸지 못한 전역 단축키는 앱이 앞으로 올 때 한 번 다시 건다 (Win32의 주 창 활성화와 같은 자리).
            if (active && hotkeys_ != nullptr && host_ != nullptr)
            {
                hotkeys_->reactivated();
                apply_hotkeys(host_->acquire_frame().get());
            }
            if (active)
                post_unreported_metrics();
            pump();
        }

        // 앞에 있는 동안 클립보드 번호를 본다 (`check_clipboard`).
        void watch_clipboard(const bool active)
        {
            if (clipboard_timer_ != nil)
            {
                [clipboard_timer_ invalidate];
                clipboard_timer_ = nil;
            }
            if (active == false || stopped_)
                return;
            check_clipboard();
            const std::shared_ptr<wake_state> state { wake_ };
            clipboard_timer_ = [NSTimer timerWithTimeInterval:0.5
                                                      repeats:YES
                                                        block:^(NSTimer*) {
                                                          if (state->target != nullptr)
                                                              state->target->check_clipboard();
                                                        }];
            [[NSRunLoop mainRunLoop] addTimer:clipboard_timer_ forMode:NSRunLoopCommonModes];
        }

        // 가장자리 끌기의 처음과 끝이다. 끝에 그 크기를 한 번 알린다.
        void on_live_resize(native_surface& surface, const bool active)
        {
            if (surface.popup.has_value())
                return;
            surface.live_resizing = active;
            if (active == false)
                report_placement(surface);
        }

        void on_occlusion_changed(native_surface& surface)
        {
            surface.occluded = (surface.window.occlusionState & NSWindowOcclusionStateVisible) == 0;
            surface.dirty = true;
            pump();
        }

        // 창을 최소화했거나 앱을 숨기거나 다시 냈다. 수명 주기는 `pump`가 알린다.
        void on_visibility_changed()
        {
            pump();
        }

        // 창 하나가 움직였다. 어느 창이든 popup 밖의 상호작용이라 닫힘 계기는 전부에게 가고, 남는 popup은 앵커를 따라 다시 선다
        // (판은 앵커 창의 자식 창이라 함께 움직였다. 옮긴 자리를 화면 안으로 다시 다듬는다).
        //  - caption 끌기 안에서는 배치를 알리지 않는다. 끝에 한 번 알린다 (Windows와 같다).
        void on_moved(native_surface& surface)
        {
            if (surface.popup.has_value())
                return;
            static_cast<void>(dismiss_popups(popup_dismiss_reason::surface_moved));
            place_popups();
            if (surface.dragging == false)
                report_placement(surface);
            pump();
        }

        void on_appearance_changed()
        {
            refresh_appearance();
            post_appearance();
            post_unreported_metrics();
            if (host_ != nullptr)
            {
                apply_backdrops(host_->acquire_frame().get());
                if (tray_ != nullptr)
                {
                    const std::shared_ptr<const ui_frame> frame { host_->acquire_frame() };
                    tray_->update(frame != nullptr ? frame->tray : std::nullopt, system_.high_contrast);
                }
            }
            mark_all_dirty();
            pump();
        }

        // --- 입력 ---

        void mouse_moved(native_surface& surface, NSEvent* const event)
        {
            if (surface.dragging)
            {
                // 끄는 동안 전체 화면에 들었으면 창을 옮기지 않는다. 끌기는 뗄 때 풀리고 그 뗌은 tree에 가지 않는다.
                if (in_fullscreen(surface) == false)
                    drag_window(surface, event);
                return;
            }
            const NSPoint point { surface_point(surface, event) };
            // 웹뷰 위다. 웹뷰가 포인터를 받으므로 tree의 hover를 거두고 커서는 웹뷰에 맡긴다.
            if (surface.webviews != nullptr && surface.webviews->covers(static_cast<float>(point.x), static_cast<float>(point.y)))
            {
                if (surface.pointer_over_webview == false)
                {
                    surface.pointer_over_webview = true;
                    post_events(surface, { raw_input_event { pointer_left_event { {}, pointer_device::mouse } } });
                }
                return;
            }
            surface.pointer_over_webview = false;
            pointer_moved_event moved {};
            moved.x = static_cast<float>(point.x);
            moved.y = static_cast<float>(point.y);
            moved.time = now();
            moved.device = pointer_device::mouse;
            moved.in_contact = false;
            moved.scale = surface.scale;
            moved.screen = to_screen_pixels([NSEvent mouseLocation]);
            apply_modifiers(event, moved.control, moved.shift, moved.alt);
            post_events(surface, { raw_input_event { std::move(moved) } });
            update_cursor(surface, point);
        }

        void mouse_button(native_surface& surface, NSEvent* const event, const pointer_button button, const bool pressed)
        {
            const NSPoint point { surface_point(surface, event) };
            if (button == pointer_button::left && caption_mouse(surface, event, point, pressed))
                return;
            if (pressed)
            {
                pointer_pressed_event value {};
                value.x = static_cast<float>(point.x);
                value.y = static_cast<float>(point.y);
                value.button = button;
                value.time = now();
                value.device = pointer_device::mouse;
                value.scale = surface.scale;
                apply_modifiers(event, value.control, value.shift, value.alt);
                post_events(surface, { raw_input_event { std::move(value) } });
                return;
            }
            pointer_released_event value {};
            value.x = static_cast<float>(point.x);
            value.y = static_cast<float>(point.y);
            value.button = button;
            value.time = now();
            value.device = pointer_device::mouse;
            value.screen = to_screen_pixels([NSEvent mouseLocation]);
            apply_modifiers(event, value.control, value.shift, value.alt);
            post_events(surface, { raw_input_event { std::move(value) } });
        }

        void mouse_exited(native_surface& surface)
        {
            post_events(surface, { raw_input_event { pointer_left_event { {}, pointer_device::mouse } } });
            [[NSCursor arrowCursor] set];
        }

        // --- 앱이 그리는 caption (`application_config::borderless`, Win32 비클라이언트 판정의 자리) ---

        // caption 띠의 왼쪽 단추 누름·뗌을 tree보다 먼저 본다. host가 맡았으면 참이고, 그 누름과 뗌은 tree에 가지 않는다.
        //  - 창 단추는 누른 단추 위에서 떼면 그 창의 최소화·확대·닫기다 (Win32 `caption_click_executes`).
        //  - 끌기 자리는 창 끌기다. 두 번 누르면 시스템 설정(제목 막대를 두 번 클릭할 때)의 동작이다.
        //  - 띠를 누르는 것도 popup 밖 누름이다 (Win32 `WM_NCLBUTTONDOWN`).
        //  - 포인터 이동은 그대로 tree에 가므로 창 단추의 hover와 tooltip은 tree가 그린다.
        bool caption_mouse(native_surface& surface, NSEvent* const event, const NSPoint point, const bool pressed)
        {
            if (surface.custom_caption == false || host_ == nullptr || surface.window == nil)
                return false;
            if (pressed == false)
            {
                if (surface.dragging)
                {
                    surface.dragging = false;
                    report_placement(surface);
                    pump();
                    return true;
                }
                if (surface.pressed_caption == caption_hit::client)
                    return false;
                const caption_hit pressed_hit { std::exchange(surface.pressed_caption, caption_hit::client) };
                // 전체 화면에 든 뒤의 뗌은 꼬리만 버린다. 단추를 실행하지 않고, tree에 짝 없는 뗌도 보내지 않는다.
                if (caption_hit_at(surface, point) == pressed_hit && in_fullscreen(surface) == false)
                    execute_caption_button(surface, pressed_hit);
                pump();
                return true;
            }
            // 전체 화면(드나드는 동안 포함)에서는 caption을 판정하지 않고 어디를 눌러도 tree에 넘긴다 (Win32 `hit_test_window`,
            // caption-button-design.md). 창이 끌려 나가거나 확대가 돌아갈 자리를 덮지 않게 한다.
            if (in_fullscreen(surface))
                return false;
            const caption_hit hit { caption_hit_at(surface, point) };
            if (hit == caption_hit::client)
                return false;
            static_cast<void>(dismiss_popups(popup_dismiss_reason::pointer_press_outside));
            commit_composition();
            if (hit != caption_hit::drag)
            {
                surface.pressed_caption = hit;
                pump();
                return true;
            }
            // 두 번째 누름에서만이다. `clickCount`는 이중 클릭 시간 안에 3, 4로 늘어나는데, 그 누름은 새 끌기로 본다
            // (Win32는 두 번째 누름에만 `WM_NCLBUTTONDBLCLK`이 온다).
            if ([event clickCount] == 2)
            {
                switch (title_double_click_action())
                {
                case title_double_click::zoom:
                    toggle_zoom(surface);
                    break;
                case title_double_click::minimize:
                    [surface.window miniaturize:nil];
                    break;
                case title_double_click::none:
                    break;
                }
                pump();
                return true;
            }
            surface.dragging = true;
            surface.drag_start = window_bounds(surface.window.frame);
            surface.drag_pressed = event_screen_pixels(event);
            return true;
        }

        // 창이 전체 화면이거나 전체 화면으로 드나드는 중인가다.
        [[nodiscard]] bool in_fullscreen(const native_surface& surface) const
        {
            return (surface.window.styleMask & NSWindowStyleMaskFullScreen) != 0 || (surface.main() ? fullscreen_transition_ : surface.fullscreen_transition);
        }

        // caption 끌기 한 걸음이다. 주 창이면 앱이 갈 자리를 고친다 (`window_delegate::on_window_moving`).
        void drag_window(native_surface& surface, NSEvent* const event)
        {
            const screen_point pointer { event_screen_pixels(event) };
            // 확대된 창을 끌어 옮기기 시작하면 돌아갈 크기로 돌아와 포인터 밑에 선다. 잡은 자리의 가로 비율을 지킨다 (Windows와 같다).
            //  - 누르기만 하고 움직이지 않은 것(두 번 누르기의 첫 누름)은 끌기가 아니다. 시스템 끌기 문턱만큼 움직인 뒤에 돌린다.
            if (surface.zoomed && surface.restore_frame.has_value() && has_title_bar(surface.window) == false)
            {
                const CGFloat threshold { 3.0 * primary_scale() };
                if (std::abs(pointer.x - surface.drag_pressed.x) < threshold && std::abs(pointer.y - surface.drag_pressed.y) < threshold)
                    return;
                const screen_rect zoomed { surface.drag_start };
                const NSRect restore { *surface.restore_frame };
                const double ratio { zoomed.width() > 0 ? static_cast<double>(surface.drag_pressed.x - zoomed.left) / zoomed.width() : 0.5 };
                const CGFloat scale { primary_scale() };
                const NSPoint top_left { from_screen_pixels(surface.drag_pressed.x - static_cast<int>(std::lround(ratio * restore.size.width * scale)), zoomed.top) };
                surface.zoomed = false;
                [surface.window setFrame:NSMakeRect(top_left.x, top_left.y - restore.size.height, restore.size.width, restore.size.height) display:YES];
                surface.drag_start = window_bounds(surface.window.frame);
            }
            screen_rect bounds { dragged_window_bounds(surface.drag_start, surface.drag_pressed, pointer) };
            if (surface.main() && window_delegate_ != nullptr && host_ != nullptr)
            {
                screen_rect adjusted { bounds };
                try
                {
                    window_delegate_->on_window_moving(*host_, adjusted);
                }
                catch (...)
                {
                    log_error(u8"The window moving delegate threw an exception.");
                    // 던지기 전에 고치다 만 자리는 버린다.
                    adjusted = bounds;
                }
                bounds = moving_bounds_kept_size(bounds, adjusted);
            }
            const NSPoint top_left { from_screen_pixels(bounds.left, bounds.top) };
            [surface.window setFrameOrigin:NSMakePoint(top_left.x, top_left.y - surface.window.frame.size.height)];
        }

        [[nodiscard]] caption_hit caption_hit_at(const native_surface& surface, const NSPoint point) const
        {
            return custom_caption_hit(tree_of(surface).get(), static_cast<float>(point.x), static_cast<float>(point.y), surface.width, surface.scale);
        }

        void execute_caption_button(native_surface& surface, const caption_hit hit)
        {
            switch (hit)
            {
            case caption_hit::minimize:
                [surface.window miniaturize:nil];
                break;
            case caption_hit::maximize:
                toggle_zoom(surface);
                break;
            case caption_hit::close:
                request_window_close(surface);
                break;
            default:
                break;
            }
        }

        // 사용자 기본값의 "제목 막대를 두 번 클릭할 때"다. 옛 설정(`AppleMiniaturizeOnDoubleClick`)만 있는 계정은 그것을 따른다.
        [[nodiscard]] static title_double_click title_double_click_action()
        {
            NSUserDefaults* const defaults { [NSUserDefaults standardUserDefaults] };
            if (NSString* const action { [defaults stringForKey:@"AppleActionOnDoubleClick"] }; action != nil)
                return parse_title_double_click(from_ns_string(action));
            return [defaults boolForKey:@"AppleMiniaturizeOnDoubleClick"] ? title_double_click::minimize : title_double_click::zoom;
        }

        // 포인터 사건이 난 화면 자리다 (화면 픽셀). 끌기가 창을 옮기는 동안에도 창 좌표가 아니라 화면에서 읽는다.
        [[nodiscard]] static screen_point event_screen_pixels(NSEvent* const event)
        {
            if (CGEventRef const value { event.CGEvent }; value != nullptr)
            {
                // CoreGraphics의 전역 좌표는 주 화면 왼쪽 위 원점의 점이다 (이 파일의 화면 좌표 약속과 원점이 같다).
                const CGPoint location { CGEventGetLocation(value) };
                const CGFloat scale { primary_scale() };
                return { static_cast<int>(std::lround(location.x * scale)), static_cast<int>(std::lround(location.y * scale)) };
            }
            return to_screen_pixels([NSEvent mouseLocation]);
        }

        // 창 바깥 사각형이다 (화면 픽셀).
        [[nodiscard]] static screen_rect window_bounds(const NSRect frame)
        {
            const screen_point top_left { to_screen_pixels(NSMakePoint(NSMinX(frame), NSMaxY(frame))) };
            const screen_point bottom_right { to_screen_pixels(NSMakePoint(NSMaxX(frame), NSMinY(frame))) };
            return { top_left.x, top_left.y, bottom_right.x, bottom_right.y };
        }

        [[nodiscard]] static bool has_title_bar(NSWindow* const window)
        {
            return window != nil && (window.styleMask & NSWindowStyleMaskTitled) != 0;
        }

        // 창이 확대돼 있는가다. 제목 막대가 없는 창은 host가 든 값이다 — `isZoomed`는 제목 막대가 없는 창(앱이 `styleMask`를 바꾼 창,
        // 높이가 작은 창 포함)에서 참을 돌려준다.
        [[nodiscard]] static bool is_zoomed(const native_surface& surface)
        {
            if (surface.window == nil)
                return false;
            return has_title_bar(surface.window) ? surface.window.zoomed == YES : surface.zoomed;
        }

        void toggle_zoom(native_surface& surface)
        {
            set_zoomed(surface, is_zoomed(surface) == false);
        }

        // 창을 확대하거나 돌린다. 제목 막대가 있으면 시스템 확대(`zoom:`)이고, 없으면 그 화면의 보이는 영역을 채우고 돌아갈 자리를 든다.
        void set_zoomed(native_surface& surface, const bool zoom)
        {
            NSWindow* const window { surface.window };
            if (window == nil || is_zoomed(surface) == zoom)
                return;
            if (has_title_bar(window))
            {
                [window zoom:nil];
                return;
            }
            if (zoom)
            {
                if (surface.main())
                    normal_placement_ = placement_of(surface);
                surface.restore_frame = window.frame;
                NSScreen* const screen { window.screen != nil ? window.screen : screen_for(window.frame) };
                surface.zoomed = true;
                if (screen != nil)
                    [window setFrame:screen.visibleFrame display:YES];
            }
            else
            {
                surface.zoomed = false;
                if (surface.restore_frame.has_value())
                    [window setFrame:*surface.restore_frame display:YES];
            }
            surface.dirty = true;
            report_placement(surface);
        }

        void scroll_wheel(native_surface& surface, NSEvent* const event)
        {
            const NSPoint point { surface_point(surface, event) };
            // 정밀 스크롤(트랙패드)은 점 단위, 휠은 줄 단위다. 휠 한 눈금(줄 세 개 남짓)을 120으로 본다.
            //  - 자연스러운 스크롤을 켠 사용자는 delta가 이미 뒤집혀 온다. 그대로 쓰면 손가락이 내용을 끄는 방향이다.
            const CGFloat per_detent { [event hasPreciseScrollingDeltas] ? CGFloat { 40 } : CGFloat { 1 } };
            const auto wheel = [&](const CGFloat value, const bool horizontal) {
                mouse_wheel_event wheel_event {};
                wheel_event.x = static_cast<float>(point.x);
                wheel_event.y = static_cast<float>(point.y);
                // 가로는 Win32와 같이 오른쪽이 양수다. AppKit은 왼쪽으로 미는 것이 양수다.
                wheel_event.delta = static_cast<float>((horizontal ? -value : value) / per_detent * 120.0);
                wheel_event.time = now();
                bool alt { false };
                apply_modifiers(event, wheel_event.control, wheel_event.shift, alt);
                wheel_event.horizontal = horizontal;
                return raw_input_event { std::move(wheel_event) };
            };
            std::vector<raw_input_event> events {};
            if (const CGFloat dy { [event scrollingDeltaY] }; dy != 0)
                events.push_back(wheel(dy, false));
            if (const CGFloat dx { [event scrollingDeltaX] }; dx != 0)
                events.push_back(wheel(dx, true));
            if (events.empty() == false)
                post_events(surface, std::move(events));
        }

        // 키 하나다. 앞 갈래는 키 이벤트를, 뒤 갈래(입력기)는 글자를 낸다.
        void key_down(native_surface& surface, NSEvent* const event, LuilView* const view)
        {
            if (host_ == nullptr)
                return;
            const key_input input { key_input_of(event) };
            const interaction_snapshot interaction { host_->acquire_interaction() };
            const bool key_capture { interaction.key_capture || interaction.menu_keys };

            // Esc가 popup을 닫았으면 키를 삼킨다 (Win32·Android와 같다).
            if (named_key(input) == key_code::escape && composition_.has_value() == false && dismiss_popups(popup_dismiss_reason::escape_key))
            {
                pump();
                return;
            }
            // Command·Control 조합과 키 잡기는 입력기를 거치지 않는 키다.
            if (input.command || input.control || key_capture)
            {
                commit_composition();
                if (auto key { key_event_for(input, key_capture) }; key.has_value())
                {
                    if (key_capture == false)
                        track_key(*key);
                    post_events(surface, { raw_input_event { std::move(*key) } });
                }
                pump();
                return;
            }
            // 초점이 막 암호 칸으로 옮겨 왔어도 그 칸의 첫 키 전에 보안 입력이 켜지게 한다.
            synchronize_text_input();
            // 읽기 전용 칸의 키는 입력기에 넘기지 않는다. 넘기면 입력기가 칸에 서지 않는 조합을 쥐고 있다가 다음 칸에서 이어 간다.
            // 암호 칸의 키도 넘기지 않는다 (secret_keyboard.h).
            const text_input_document document { committed_document() };
            const bool direct { document.secret || (document.read_only && focused_text_.interrupted() == false) };
            if (direct)
                commit_composition();
            current_key_ = input;
            key_surface_ = &surface;
            key_handled_ = false;
            if (direct)
            {
                std::u8string characters { from_ns_string([event characters]) };
                if (document.secret)
                    characters = secret_keyboard_.characters(input, ([event modifierFlags] & NSEventModifierFlagCapsLock) != 0, characters);
                type_key(surface, input, characters);
            }
            // 그 밖의 키는 입력기가 먼저 본다. 입력기가 먹지 않은 키는 `do_command`로 돌아온다.
            else
                [view interpretKeyEvents:@[ event ]];
            current_key_.reset();
            key_surface_ = nullptr;
            pump();
        }

        // view가 받은 Command·Control 조합과 웹뷰에서 가로챈 닫기(`menu_key`)다. tree에 보냈거나 여기서 썼으면 참이다.
        //  - 앱의 단축키는 input thread의 `interaction_policy::on_key`가 가리므로 지금 답할 수 없다. 키에 표를 달아 보내고, 아무도
        //    갖지 않았다는 답이 오면 그때 시스템에 되넘긴다 (`on_key_report`). 그래서 같은 조합이면 앱의 것이 메뉴보다 앞선다.
        //  - 키 잡기 칸과 선 메뉴 막대는 모든 키를 갖는다. 표를 달지 않는다.
        [[nodiscard]] bool key_equivalent(native_surface& surface, NSEvent* const event)
        {
            if (host_ == nullptr)
                return false;
            const key_input input { key_input_of(event) };
            const interaction_snapshot interaction { host_->acquire_interaction() };
            const bool key_capture { interaction.key_capture || interaction.menu_keys };
            if (named_key(input) == key_code::escape && composition_.has_value() == false && dismiss_popups(popup_dismiss_reason::escape_key))
            {
                pump();
                return true;
            }
            commit_composition();
            std::optional<key_pressed_event> key { key_event_for(input, key_capture) };
            // 이름이 없는 키는 tree가 받지 못한다. 곧바로 시스템의 것이다.
            if (key.has_value() == false)
                return false;
            if (key_capture == false)
            {
                key->report_ticket = ++last_key_ticket_;
                held_keys_.emplace(key->report_ticket, event);
                track_key(*key);
            }
            post_events(surface, { raw_input_event { std::move(*key) } });
            pump();
            return true;
        }

        // input thread가 표를 단 키를 처리했다. 아무도 갖지 않은 조합은 AppKit의 길(메뉴의 키 등가물, 시스템 단축키)에 다시 태운다.
        //  - 키보드가 웹뷰에 있으면 닫기(Command+W)는 메뉴에만 준다. 창에 다시 태우면 페이지가 메뉴보다 먼저 받아 삼킬 수 있다.
        void on_key_report(const std::uint64_t ticket, const bool handled)
        {
            // 조합이 키의 처리보다 먼저 섰다. 표시를 다시 보내 그 표로 키의 답이 온 때를 안다.
            if (shadow_.note_key_report(ticket) && composition_.has_value())
                post_marked_text();
            const auto found { held_keys_.find(ticket) };
            if (found == held_keys_.end())
                return;
            NSEvent* const event { found->second };
            // 답은 보낸 차례로 온다. 앞선 표에 답이 없으면 입력 inbox가 버린 키다.
            held_keys_.erase(held_keys_.begin(), std::next(found));
            // 답을 기다리는 사이 다른 창으로 옮겼으면 버린다. 그 창의 키가 아니다.
            if (handled || stopped_ || event.window != [NSApp keyWindow])
                return;
            replayed_key_ = event;
            const native_surface& surface { key_surface() };
            if (menu_ != nullptr && surface.window == event.window && webview_close_key(surface, event))
                menu_->perform_close(event);
            else
                [NSApp sendEvent:event];
            replayed_key_ = nil;
        }

        // 웹뷰가 키보드를 쥔 창에 온 닫기(Command+W)인가다. 페이지로 보내지 않고 앱에 먼저 묻는 키다.
        [[nodiscard]] static bool webview_close_key(const native_surface& surface, NSEvent* const event)
        {
            return close_shortcut(key_input_of(event)) && surface.webviews != nullptr && surface.webviews->holds_keyboard();
        }

        // 지금 되넘기는 중인 키인가. view는 그 키를 다시 받지 않는다.
        [[nodiscard]] bool replaying(NSEvent* const event) const noexcept
        {
            return replayed_key_ != nil && replayed_key_ == event;
        }

        // 입력기를 거치지 않는 키 하나다. 글자를 내는 키는 `characters`를 글자로, 나머지는 앱의 키로 보낸다.
        void type_key(native_surface& surface, const key_input& input, const std::u8string& characters)
        {
            if (text_key(input))
                insert_text(surface, characters, NSMakeRange(NSNotFound, 0));
            else
                do_command();
        }

        // 입력기가 넘긴 명령이다 (`doCommandBySelector:`). 이 키는 앱의 키다.
        void do_command()
        {
            if (current_key_.has_value() == false || key_handled_ || key_surface_ == nullptr)
                return;
            key_handled_ = true;
            const key_input input { *current_key_ };
            std::vector<raw_input_event> events {};
            if (auto key { key_event_for(input, false) }; key.has_value())
            {
                // Backspace는 글자가 글을 지우고 그 결과를 그림자가 안다.
                if (backspace_key(input.key_code) == false)
                    track_key(*key);
                events.push_back(raw_input_event { std::move(*key) });
            }
            // Backspace는 누름이면서 글자다 (Win32의 WM_KEYDOWN 뒤 WM_CHAR U+0008).
            if (backspace_key(input.key_code))
            {
                note_typed(backspace_character(input));
                events.push_back(raw_input_event { character_typed_event { backspace_character(input), input.time } });
            }
            post_events(*key_surface_, std::move(events));
        }

        // 입력기가 확정한 글이다 (`insertText:`). `replacement`는 그 글이 대신할 구간이다 (UTF-16, 없으면 `NSNotFound`).
        void insert_text(native_surface& surface, const std::u8string& text, const NSRange replacement)
        {
            const std::optional<text_input_target> target { focused_text_target() };
            if (const std::optional<text_span> span { replacement_span(replacement) }; span.has_value() && target.has_value())
            {
                const text_input_document document { input_document() };
                const std::u8string_view fitted { fitting_text(document, text) };
                // 한 줄 칸에 줄 바꿈부터 온 글이다. 넣을 것이 없는데 구간만 지우지 않는다.
                if (fitted.empty() && text.empty() == false)
                    return;
                post_replacement(*target, focused_field(), document, replace_text(document, span->begin, span->end, fitted));
                return;
            }
            if (composition_.has_value())
            {
                finish_composition(text);
                return;
            }
            // 키를 거치지 않은 글이다 (받아쓰기, 문자 보기, 다른 입력 도구). 확정처럼 편집 하나로 보낸다. 글자로 나누면 줄 바꿈이
            // 사라져 줄들이 이어 붙는다. 칸이 글을 답하다 던졌으면 여러 줄 칸인지 몰라 글자로 보낸다.
            if (current_key_.has_value() == false && target.has_value() && std::ranges::none_of(decode_utf8(text), function_key_character))
            {
                const text_input_document document { input_document() };
                if (focused_text_.interrupted() == false)
                {
                    if (document.read_only == false)
                        post_insert(*target, focused_field(), document, { std::min(document.caret, document.anchor), std::max(document.caret, document.anchor) }, text);
                    return;
                }
            }
            if (current_key_.has_value() && key_handled_)
                return;
            const auto time { now() };
            std::vector<raw_input_event> events {};
            // Space는 글자이면서 실행 키다 (Win32와 같이 둘 다 보낸다).
            if (current_key_.has_value())
            {
                key_handled_ = true;
                if (text == u8" ")
                    if (auto key { key_event_for(*current_key_, false) }; key.has_value())
                        events.push_back(raw_input_event { std::move(*key) });
            }
            bool function_key { false };
            for (const char32_t character : decode_utf8(text))
            {
                if (function_key_character(character))
                {
                    function_key = true;
                    continue;
                }
                note_typed(character);
                events.push_back(raw_input_event { character_typed_event { character, time } });
            }
            // 기능 키(F5 등)는 사설 글자로 온다. 글자가 아니라 키다.
            if (function_key && current_key_.has_value())
                if (auto key { key_event_for(*current_key_, false) }; key.has_value())
                {
                    track_key(*key);
                    events.push_back(raw_input_event { std::move(*key) });
                }
            post_events(surface, std::move(events));
        }

        // 입력기의 조합 글이다 (`setMarkedText:`). `selected`는 조합 글 안의 선택이고 `replacement`는 조합 글이 대신할 구간이다 (`insert_text`).
        void set_marked_text(const std::u8string& marked, const text_span selected, const NSRange replacement)
        {
            if (current_key_.has_value())
                key_handled_ = true;
            const std::optional<text_input_target> target { focused_text_target() };
            if (target.has_value() == false)
            {
                composition_.reset();
                return;
            }
            // 읽기 전용 칸과 암호 칸에는 조합을 세우지 않는다. 키를 거치지 않는 입력(받아쓰기, 문자 보기)도 이 길로 온다.
            text_input_document document { input_document() };
            const text_field field { focused_field() };
            // 칸이 글을 답하다 던졌으면 서 있던 조합만 이어 간다. 바탕은 조합이 들고 있다.
            const bool continuing { focused_text_.interrupted() && composition_.has_value() && continues_composition(composition_->target, composition_->field, *target, field) };
            if (document.secret || (document.read_only && continuing == false))
            {
                commit_composition();
                return;
            }
            // 조합 중에 앱이 초점을 다른 칸으로 옮겼으면 앞 칸의 조합은 버리고 새로 세운다.
            if (composition_.has_value() && continues_composition(composition_->target, composition_->field, *target, field) == false)
                composition_.reset();
            if (composition_.has_value() == false)
            {
                const std::optional<text_span> span { replacement_span(replacement) };
                composition_state state {};
                state.target = *target;
                state.field = field;
                stand_on(state, std::move(document));
                if (span.has_value())
                {
                    state.begin = span->begin;
                    state.end = span->end;
                    state.replaces = true;
                }
                composition_ = std::move(state);
            }
            if (marked.empty())
            {
                // 조합 글을 다 지웠다. 확정할 것 없이 조합을 끝낸다.
                post_composition(text_composition_event { composition_->target, {}, 0, 0, 0, false });
                composition_.reset();
                return;
            }
            composition_->marked = marked;
            composition_->selected = { std::min(selected.begin, marked.size()), std::min(selected.end, marked.size()) };
            post_marked_text();
        }

        // 조합의 바탕을 세운다. 조합 글은 그 글의 선택을 대신한다.
        static void stand_on(composition_state& state, text_input_document document)
        {
            state.base = std::move(document);
            state.begin = std::min({ state.base.caret, state.base.anchor, state.base.text.size() });
            state.end = std::min(std::max(state.base.caret, state.base.anchor), state.base.text.size());
        }

        // 지금 조합 글을 바탕에 넣어 화면에 보인다. 조합 중에만 부른다.
        void post_marked_text()
        {
            const std::u8string& marked { composition_->marked };
            const std::u8string& text { composition_->base.text };
            std::u8string shown { text.substr(0, composition_->begin) };
            shown += marked;
            shown += text.substr(composition_->end);
            text_composition_event event {};
            event.target = composition_->target;
            event.text = std::move(shown);
            event.caret = composition_->begin + composition_->selected.end;
            event.composing_begin = composition_->begin;
            event.composing_end = composition_->begin + marked.size();
            event.composing = true;
            post_composition(std::move(event));
        }

        [[nodiscard]] bool has_marked_text() const noexcept
        {
            return composition_.has_value();
        }

        [[nodiscard]] std::size_t marked_length_utf16() const
        {
            return composition_.has_value() ? ax_utf16_length(composition_->marked) : 0;
        }

        [[nodiscard]] std::size_t marked_begin_utf16() const
        {
            return composition_.has_value() ? ax_utf16_offset(composition_->base.text, composition_->begin) : 0;
        }

        // 입력기가 보는 글의 선택이다 (UTF-16). 조합 중이면 조합 글 안의 선택이고, 보일 글이 없으면 `NSNotFound`다.
        [[nodiscard]] NSRange selected_range() const
        {
            const std::optional<text_input_document> document { visible_document() };
            if (document.has_value() == false)
                return NSMakeRange(NSNotFound, 0);
            const std::size_t begin { ax_utf16_offset(document->text, std::min(document->caret, document->anchor)) };
            const std::size_t end { ax_utf16_offset(document->text, std::max(document->caret, document->anchor)) };
            return NSMakeRange(begin, end - begin);
        }

        // 입력기가 읽는 주변 글이다. 글을 넘는 끝은 자르고 실제 구간을 `actual`에 적는다. 줄 글이 없으면 nil이다.
        [[nodiscard]] NSAttributedString* text_in_range(const NSRange range, const NSRangePointer actual) const
        {
            const std::optional<text_input_document> document { visible_document() };
            if (document.has_value() == false)
                return nil;
            const std::size_t total { ax_utf16_length(document->text) };
            if (range.location >= total)
                return nil;
            const std::optional<text_span> span { utf8_span(document->text, range.location, std::min<std::size_t>(range.length, total - range.location)) };
            if (span.has_value() == false || span->begin == span->end)
                return nil;
            NSString* const text { make_ns_string(std::u8string_view { document->text }.substr(span->begin, span->end - span->begin)) };
            if (text == nil)
                return nil;
            if (actual != nullptr)
                *actual = NSMakeRange(ax_utf16_offset(document->text, span->begin), text.length);
            return [[NSAttributedString alloc] initWithString:text];
        }

        // 입력기가 조합을 그대로 확정해 달라고 했다 (`unmarkText`), 또는 누름·초점 이동이 조합을 끝낸다.
        void commit_composition()
        {
            if (composition_.has_value() == false)
                return;
            const std::u8string marked { composition_->marked };
            finish_composition(marked);
            [[NSTextInputContext currentInputContext] discardMarkedText];
        }

        // 암호 칸이 지금 키보드를 받는가다.
        //  - 키 창의 첫 응답자가 이 앱이 그리는 view여야 한다. 웹뷰가 키보드를 쥐었으면 그 안의 암호 칸은 웹뷰가 맡는다.
        //  - 앱이 뒤로 가면 키 창이 없다. 활성화되지 않는 판(도킹 표면)은 앱이 뒤에 있어도 키 창이 되므로 앱의 활성으로 가르지 않는다.
        [[nodiscard]] bool secret_field_active() const
        {
            if ([[[NSApp keyWindow] firstResponder] isKindOfClass:[LuilView class]] == NO)
                return false;
            return committed_document().secret;
        }

        // 새 tree와 초점에 입력기 쪽을 맞춘다. 조합하던 칸이 읽기 전용이 되면 조합을 끝낸다 — 그 글은 `post_edit`가 버린다.
        //  - 조합하던 칸의 글을 앱이 바꿨으면 조합 글을 버린다. 확정하면 앱이 바꾼 글 위에 들어간다. caret만 옮긴 것은 이어 간다.
        //  - 조합 전에 누른 키(Enter, 화살표, 붙여넣기)의 답으로 바뀐 글이면 버리지 않고 그 글 위로 조합을 옮긴다. 입력기가 옛 자리를
        //    쥐고 있어도 조합 중에는 넘겨받은 구간을 보지 않아 (`replacement_span`) 다른 글을 바꾸지 않는다.
        //  - 암호 칸이 키보드를 받는 동안만 보안 입력을 켠다. 초점·키 창·앱 활성이 바뀌면 `pump`가 다시 부른다.
        //  - 칸이 글을 답하다 던졌으면 조합을 그대로 둔다. 다시 답할 때 맞춘다.
        void synchronize_text_input()
        {
            secret_keyboard_.protect(secret_field_active());
            // 표를 글보다 먼저 읽는다. 그 사이 새 tree가 오면 글이 표보다 새것일 뿐이다.
            const std::uint64_t handled { handled_ticket() };
            const text_input_document committed { committed_document() };
            if (focused_text_.interrupted())
                return;
            if (composition_.has_value() && focused_text_target() == composition_->target && committed.read_only)
                commit_composition();
            // tree의 글이 아니라 그림자와 견준다. 보낸 입력이 돌아오는 중의 글은 앱이 바꾼 것이 아니다.
            //  - 칸이 tree에서 사라진 것은 글을 바꾼 것이 아니다. 그 조합은 초점이 떠날 때의 길로 끝난다.
            //  - 조합이 없어도 그림자에 알린다. 먼저 누른 키의 답이 온 것을 여기서 안다.
            if (focused_text_location().element == nullptr)
                return;
            const text_field field { focused_field() };
            const bool composing { composition_.has_value() && composition_->field == field };
            composition_change change { shadow_.settle(field, composing ? &composition_->base : nullptr, committed, handled, now()) };
            if (change.step == composition_step::keep)
                return;
            // 입력기가 정한 구간을 바꾸는 조합은 옮길 자리가 없다. 글이 그대로면 그 구간도 그대로다.
            if (composition_->replaces && change.step == composition_step::follow)
                change.step = change.document.text == composition_->base.text ? composition_step::keep : composition_step::discard;
            if (change.step == composition_step::discard)
                discard_composition();
            else if (change.step == composition_step::follow)
            {
                stand_on(*composition_, std::move(change.document));
                post_marked_text();
            }
        }

        // 초점 칸의 글을 실은 tree가 처리한 앱 메시지의 표다.
        //  - popup과 보조 창의 tree는 맞춘 frame의 것이라 그 frame의 표를 답한다 (`reconcile_frame`).
        [[nodiscard]] std::uint64_t handled_ticket() const override
        {
            if (host_ == nullptr)
                return 0;
            if (host_->acquire_interaction().focused_surface.empty() == false)
                return frame_ticket_;
            static_cast<void>(host_->acquire_ui_tree());
            return host_->acquired_tree_ticket();
        }

        // 텍스트 칸에 초점이 있는 동안 tree로 보내는 키에 표를 달고 그림자에 알린다. 키를 보내기 전에 부른다.
        //  - 되넘길 키가 아니면 표의 답은 그림자만 본다 (`on_key_report`).
        void track_key(key_pressed_event& key)
        {
            if (focused_text_target().has_value() == false)
                return;
            if (key.report_ticket == 0)
                key.report_ticket = ++last_key_ticket_;
            shadow_.note_key(focused_field(), key.report_ticket, now());
        }

        // 후보 창이 설 자리다 (화면 좌표, 점). 초점 칸이 사는 창의 좌표로 옮긴다.
        [[nodiscard]] NSRect candidate_rect() const
        {
            const text_location location { focused_text_location() };
            text_input_document document { input_document() };
            std::size_t begin { std::min(document.caret, document.text.size()) };
            if (composition_.has_value())
            {
                document.text = composition_->base.text.substr(0, composition_->begin) + composition_->marked + composition_->base.text.substr(composition_->end);
                begin = composition_->begin;
                document.caret = begin + composition_->marked.size();
            }
            const std::optional<rect_f> span { text_rect(document, begin, begin) };
            const native_surface* const surface { location.surface };
            if (span.has_value() == false || surface == nullptr || surface->window == nil)
                return NSZeroRect;
            const float scale { surface->scale };
            const NSRect local { NSMakeRect(span->x / scale, span->y / scale, std::max(1.0f, span->width / scale), span->height / scale) };
            const NSRect in_window { [surface->view convertRect:local toView:nil] };
            return [surface->window convertRectToScreen:in_window];
        }

        void script_capture(const std::u8string& path, const std::u8string& surface)
        {
            dispatch(capture_request { path, surface });
        }

        // 빈 경로는 멈춤이다.
        void script_record(const std::u8string& path, const std::u8string& surface)
        {
            dispatch(record_request { path.empty() ? record_command::stop : record_command::start, path, surface });
        }

        void snapshot(NSString* const path)
        {
            snapshot_composite(main_, path);
        }

        // 창 내용의 합성을 PNG로 적는다 (개발용, 입력 대본의 `snapshot`). 아래층 웹뷰 → Skia frame → 위층 웹뷰의 차례다.
        void snapshot_composite(native_surface& surface, NSString* const path)
        {
            if (path == nil)
                return;
            // 바탕은 Skia가 그린 frame이다. Metal은 GPU에서 되읽어야 하므로 한 frame을 되읽기로 다시 그린다.
            if (surface.renderer != nullptr && host_ != nullptr && drawing_ended(surface) == false)
            {
                request_frame_readback();
                surface.dirty = true;
                static_cast<void>(render(surface));
            }
            CGImageRef const frame { copy_latest_frame() };
            if (frame == nullptr)
                return;
            const int width { surface.width };
            const int height { surface.height };
            NSString* const target { [path copy] };
            const auto compose = [frame, width, height, target](std::vector<webview_host::snapshot_layer> layers) {
                CGColorSpaceRef const space { CGColorSpaceCreateWithName(kCGColorSpaceSRGB) };
                CGContextRef const context { CGBitmapContextCreate(nullptr, static_cast<std::size_t>(width), static_cast<std::size_t>(height), 8, 0, space,
                    static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedFirst) | static_cast<CGBitmapInfo>(kCGBitmapByteOrder32Little))
                };
                CGColorSpaceRelease(space);
                if (context != nullptr)
                {
                    // CoreGraphics는 왼쪽 아래가 원점이다. 위에서부터 잰 자리를 뒤집는다.
                    const auto rect = [height](const int x, const int y, const int w, const int h) { return CGRectMake(x, height - y - h, w, h); };
                    CGContextSetFillColorWithColor(context, [NSColor windowBackgroundColor].CGColor);
                    CGContextFillRect(context, CGRectMake(0, 0, width, height));
                    for (const auto underlay : { true, false })
                    {
                        if (underlay == false)
                            CGContextDrawImage(context, CGRectMake(0, 0, width, height), frame);
                        for (const webview_host::snapshot_layer& layer : layers)
                            if (layer.image != nullptr && (layer.layer == webview_layer::underlay) == underlay)
                                CGContextDrawImage(context, rect(layer.x, layer.y, layer.width, layer.height), static_cast<CGImageRef>(layer.image));
                    }
                    if (CGImageRef const composed { CGBitmapContextCreateImage(context) }; composed != nullptr)
                    {
                        NSBitmapImageRep* const bitmap { [[NSBitmapImageRep alloc] initWithCGImage:composed] };
                        [[bitmap representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:target atomically:YES];
                        CGImageRelease(composed);
                    }
                    CGContextRelease(context);
                }
                for (const webview_host::snapshot_layer& layer : layers)
                    if (layer.image != nullptr)
                        CGImageRelease(static_cast<CGImageRef>(layer.image));
                CGImageRelease(frame);
            };
            // 웹뷰가 없는 표면(popup 판)은 Skia frame만이다.
            if (surface.webviews != nullptr)
                surface.webviews->snapshot(compose);
            else
                compose({});
        }

        // 창 id의 Skia view다 (개발용, 입력 대본의 `window <id>`). 없으면 nil이다.
        [[nodiscard]] NSView* view_of(const std::u8string& id)
        {
            native_surface* const surface { find_any_surface(id) };
            return surface != nullptr ? surface->view : nil;
        }

        // 보조 창이나 popup 판 하나의 Skia frame을 PNG로 적는다 (개발용, 입력 대본의 `snapshot <png> <창 id>`).
        void snapshot_surface(const std::u8string& id, NSString* const path)
        {
            if (native_surface* const surface { find_any_surface(id) }; surface != nullptr)
                snapshot_composite(*surface, path);
        }

        // view 좌표의 점(점 단위)이 아래층 웹뷰의 구멍 안인가. 참이면 포인터가 Skia view를 지나 웹뷰로 간다.
        [[nodiscard]] bool passes_through(const native_surface& surface, const NSPoint point) const
        {
            return surface.webviews != nullptr && surface.webviews->passes_through(static_cast<float>(point.x * surface.scale), static_cast<float>(point.y * surface.scale));
        }

        // 키 누름이 메뉴의 단축키면 메뉴에 넘기고 참이다. 창이 내용보다 먼저 부른다 (`performKeyEquivalent:`).
        //  - 항목이 꺼져 있어도 참이다. 그 키는 앱의 키로 가지 않는다.
        //  - 조합 중인 글은 다른 Command 조합처럼 먼저 확정한다.
        //  - 키보드가 웹뷰에 있을 때의 닫기(Command+W)는 Skia view가 받은 조합과 같은 길로 그 창의 tree와 앱에 먼저 묻는다.
        bool menu_key(native_surface& surface, NSEvent* const event)
        {
            if (host_ == nullptr || menu_ == nullptr)
                return false;
            const menu_shortcut shortcut { menu_shortcut_of(key_input_of(event), config_.standard_menu_items) };
            if (shortcut == menu_shortcut::none)
                return webview_close_key(surface, event) && key_equivalent(surface, event);
            commit_composition();
            menu_->perform(shortcut, event);
            pump();
            return true;
        }

        // 윈도우 메뉴의 세 항목이 켜지는가와 그 실행이다. 키 창을 겨눈다.
        [[nodiscard]] bool can_close_key_window()
        {
            return menu_can_close(menu_state(menu_surface()));
        }

        [[nodiscard]] bool can_minimize_key_window()
        {
            return menu_can_minimize(menu_state(menu_surface()));
        }

        [[nodiscard]] bool can_zoom_key_window()
        {
            return menu_can_zoom(menu_state(menu_surface()));
        }

        // 닫기 단추와 같은 길이다. 주 창은 닫힘 훅(`ui_frame::close`)을 거친다.
        //  - 누르고 있어 되풀이된 Command+W는 듣지 않는다. 창 하나를 닫은 뒤 키 창이 된 다음 창까지 닫지 않는다.
        void close_key_window()
        {
            if (can_close_key_window() == false)
                return;
            NSEvent* const event { replayed_key_ != nil ? replayed_key_ : [NSApp currentEvent] };
            if (event != nil && event.type == NSEventTypeKeyDown && event.isARepeat)
                return;
            request_window_close(*menu_surface());
        }

        void minimize_key_window()
        {
            if (can_minimize_key_window() == false)
                return;
            [menu_surface()->window miniaturize:nil];
            pump();
        }

        void zoom_key_window()
        {
            if (can_zoom_key_window() == false)
                return;
            toggle_zoom(*menu_surface());
            pump();
        }

        // 메뉴의 편집 명령이다 (오려 두기·복사하기·붙여넣기·전체 선택). Command 단축키와 같은 키로, 키 창에 보낸다.
        void menu_edit(const key_code key, const bool shift)
        {
            // 되넘긴 조합이 편집 메뉴로 온 것이면 tree는 이미 그 키를 갖지 않았다. 같은 키를 두 번 보내지 않는다.
            if (host_ == nullptr || replayed_key_ != nil)
                return;
            native_surface& surface { key_surface() };
            key_pressed_event event { key, false, shift, false, false, now() };
            event.primary_shortcut = true;
            event.word_navigation = false;
            event.meta = true;
            post_events(surface, { raw_input_event { std::move(event) } });
            pump();
        }

        // --- OS 끌어 놓기 (os-dragdrop-design.md의 macOS 갈래) ---
        //  - 끄는 동안의 들어옴·움직임·떠남은 표시(수락 대상 강조)만 세운다. 답(받음·안 받음)과 놓기의 실행은 그 창의 tree에
        //    직접 묻는다 (Win32와 같다). 앱의 함수가 던진 끌기는 진단 하나를 남기고 거둔다.
        //  - popup 판은 끌기를 받지 않는다 (Win32의 popup은 drop을 등록하지 않는다).

        // 끌기가 창에 들어왔다. 받을 수 있는 자리면 참이다.
        bool drag_entered(native_surface& surface, const NSPoint point, std::vector<std::u8string> files, std::vector<std::u8string> formats)
        {
            drag_payload_ = {};
            drag_payload_.custom_visual = true;
            drag_payload_.files = files;
            drag_payload_.formats = formats;
            const float x { static_cast<float>(point.x) };
            const float y { static_cast<float>(point.y) };
            const std::optional<bool> open { ask_drop(surface, x, y) };
            if (open.has_value() == false || host_ == nullptr)
                return false;
            file_drag_entered_event event { x, y, std::move(files), surface.id };
            event.formats = std::move(formats);
            host_->post_raw_input(std::move(event));
            drag_active_ = true;
            return *open;
        }

        bool drag_moved(native_surface& surface, const NSPoint point)
        {
            if (drag_active_ == false || host_ == nullptr)
                return false;
            const float x { static_cast<float>(point.x) };
            const float y { static_cast<float>(point.y) };
            const std::optional<bool> open { ask_drop(surface, x, y) };
            if (open.has_value() == false)
            {
                drag_left(surface);
                return false;
            }
            host_->post_raw_input(file_drag_moved_event { x, y, surface.id });
            return *open;
        }

        void drag_left(native_surface& surface)
        {
            drag_payload_ = {};
            if (std::exchange(drag_active_, false) && host_ != nullptr)
                host_->post_raw_input(file_drag_left_event { surface.id });
        }

        // 놓았다. 받았으면 참이다. `pasteboard`는 끌기의 붙여넣기 판이다 — `on_drop` 동안만 앱에 보인다.
        bool drag_dropped(native_surface& surface, const NSPoint point, NSPasteboard* const pasteboard)
        {
            if (drag_active_ == false)
                return false;
            try
            {
                return deliver_drop(surface, point, pasteboard);
            }
            catch (...)
            {
                log_error(u8"The drop handler threw an exception.");
            }
            drag_left(surface);
            return false;
        }

    private:
        // 그 자리에 놓을 수 있는가다. 앱의 판정(`drop_target::accepts`·`accepts_at`)이 던졌으면 값이 없다. 그 끌기는 거기서 끝난다.
        //  - 묻고 나서 input thread에 게시한다. 거기서 같은 판정이 던지면 worker가 멈춰 앱이 끝난다.
        [[nodiscard]] std::optional<bool> ask_drop(const native_surface& surface, const float x, const float y) noexcept
        {
            try
            {
                return drop_open(surface, x, y);
            }
            catch (...)
            {
                log_error(u8"The drop handler threw an exception.");
                return std::nullopt;
            }
        }

        bool deliver_drop(native_surface& surface, const NSPoint point, NSPasteboard* const pasteboard)
        {
            const drag_payload payload { drag_payload_ };
            const float x { static_cast<float>(point.x) };
            const float y { static_cast<float>(point.y) };
            const std::shared_ptr<const ui_tree> tree { tree_of(surface) };
            const drop_hit_result hit { tree != nullptr ? tree->drop_hit_test(x, y, payload) : drop_hit_result {} };
            const ui_element* const over { hit.target };
            if (over != nullptr && over->drop()->on_drop)
            {
                // 놓는 순간의 수식 키다 (내부 끌기의 놓기와 같은 규약).
                ui_action_context context { over->id(), x, y };
                apply_modifier_flags([NSEvent modifierFlags], context.control, context.shift, context.alt);
                // 원시 데이터는 끌기의 `NSPasteboard*`다. 이 호출 동안만 유효하다.
                context.native_drop_data = (__bridge void*)pasteboard;
                for (input_action& action : over->drop()->on_drop(payload, context))
                    dispatch(std::move(action));
                drag_left(surface);
                return true;
            }
            drag_left(surface);
            // 불투명 표면(modal·메뉴·토스트)이 가렸거나, 파일 없는 끌기면 아무도 받지 않았다.
            if (hit.blocked || payload.files.empty())
                return false;
            // 수락 element가 없으면 창 전체의 물러섬이다 (`window_delegate::on_file_dropped`, 경로 순서대로).
            if (host_ != nullptr && window_delegate_ != nullptr)
            {
                try
                {
                    // 앞 경로를 받은 훅의 모달 중에 앱이 끝났으면 나머지를 알리지 않는다.
                    for (const std::u8string& path : payload.files)
                        if (stopped_ || window_delegate_->on_file_dropped(*host_, path))
                            break;
                }
                catch (...)
                {
                    log_error(u8"The file drop delegate threw an exception.");
                }
            }
            return true;
        }

    public:

        // 대기열의 OS 알림 사건을 앱에 낸다 (os-notification-design.md). 게시하지 못한 사건은 되돌려 다음 깨우기 때 다시 낸다.
        //  - 눌림을 냈으면 보이는 주 창을 앞으로 세운다. 숨은 주 창(`ui_frame::main_hidden`)은 보이게 하지 않는다.
        void deliver_notification_events()
        {
            if (host_ == nullptr || stopped_ || notification_events_.empty())
                return;
            const auto make = [this](const notification_event& event) { return environment_.delegate != nullptr ? environment_.delegate->make_notification_message(event) : app_message {}; };
            const auto post = [this](app_message message) { return host_->post_app_message_ticketed(std::move(message)); };
            const notification_delivery delivery { luil::deliver_notification_events(notification_events_, make, post) };
            if (delivery.failed_calls > 0)
                log_error(u8"The notification delegate threw an exception.");
            if (delivery.activated)
                bring_main_window_forward();
        }

        // 둘째 인스턴스가 보낸 인자다. 앱이 받았으면 참이다 (둘째의 `ok`).
        [[nodiscard]] bool receive_instance_arguments(const instance_arguments& arguments, const bool activate)
        {
            if (host_ == nullptr || stopped_ || window_delegate_ == nullptr)
                return false;
            bool accepted { false };
            try
            {
                accepted = window_delegate_->on_instance_arguments(*host_, arguments);
            }
            catch (...)
            {
                log_error(u8"The instance arguments delegate threw an exception.");
            }
            if (activate)
                bring_main_window_forward();
            return accepted;
        }

        void post_permission(const app_permission permission, const permission_state state)
        {
            if (host_ == nullptr || environment_.delegate == nullptr || stopped_)
                return;
            const auto make = [&] { return environment_.delegate->make_permission_message(permission, state); };
            if (app_message message { call_app(u8"The permission delegate threw an exception.", make) }; message.empty() == false)
                host_->post_app_message(std::move(message));
        }

        // 파일 대화 상자의 답이다. 앱에 알리고 다음 요청을 받을 수 있게 한다.
        void complete_file_dialog(const file_dialog_result& result)
        {
            const file_dialog_completion completion { file_dialog_gate_, []() noexcept {} };
            const auto make = [&] { return environment_.delegate->make_file_dialog_message(result); };
            if (host_ != nullptr && environment_.delegate != nullptr && stopped_ == false)
                host_->post_file_dialog_message(call_app(u8"The file dialog delegate threw an exception.", make));
        }

        void on_timer()
        {
            timer_ = nil;
            timer_deadline_.reset();
            pump();
        }

    private:
        [[nodiscard]] bool start()
        {
            if (environment_.driver == nullptr)
            {
                log_error(u8"run_application needs a logic driver.");
                return false;
            }
            refresh_user_ui_language();
            // 데스크톱이다. 창의 제목 막대는 시스템의 것이라 앱이 caption을 그리지 않는다. 테두리 없는 창이면 앱이 그린다.
            //  - 웹뷰의 저장소를 자리마다 가르는 것은 macOS 14부터다. 웹뷰 host가 `dataStoreForIdentifier:`를 쓰는 조건과 같아야 한다.
            bool isolated_profiles { false };
            if (@available(macOS 14.0, *))
                isolated_profiles = true;
            set_ui_platform({
                .form_factor = ui_form_factor::desktop,
                .window_caption = config_.borderless,
                .rounded_popup_corners = true,
                .command_key_shortcuts = true,
                .standard_menu_shortcuts = config_.standard_menu_items,
                .capabilities = {
                    .haptics = true,
                    .taskbar = true,
                    .notifications = notification_center_available(),
                    .clipboard_image_copy = true,
                    .tray = true,
                    .global_hotkeys = true,
                    .tray_text = true,
                    .system_item_popups = true,
                    .webviews = true,
                    .screen_capture = true,
                    .topmost = true,
                    .fullscreen = true,
                    .webview_profile_isolation = isolated_profiles,
                },
            });
            set_font_fallback(&font_resolver_);
            window_delegate_ = dynamic_cast<window_delegate*>(environment_.delegate);

            [NSApplication sharedApplication];
            [NSApp setActivationPolicy:activation_policy_for(config_.activation)];
            application_delegate_ = [LuilApplicationDelegate new];
            application_delegate_.owner = this;
            [NSApp setDelegate:application_delegate_];
            install_menu();
            create_window(main_, NSMakeSize(config_.initial_width, config_.initial_height), NSMakeSize(config_.minimum_width, config_.minimum_height), make_ns_string(config_.title), false);
            place_main_window();
            refresh_appearance();

            wake_->target = this;
            const std::shared_ptr<wake_state> wake { wake_ };
            const auto signal = [wake]() noexcept { return request_wake(wake); };
            app_host::config host_config {};
            host_config.wake.snapshot = signal;
            host_config.wake.ui_command = [signal] { static_cast<void>(signal()); };
            host_config.wake.app_ui_command = [signal] { static_cast<void>(signal()); };
            host_config.wake.clipboard = [signal] { static_cast<void>(signal()); };
            host_config.wake.capture = [signal] { static_cast<void>(signal()); };
            // 표를 단 키의 답은 메인 thread로 넘긴다 (`on_key_report`). 올린 차례대로 돈다.
            host_config.wake.key_report = [wake](const std::uint64_t ticket, const bool handled) {
                const std::shared_ptr<wake_state> held { wake };
                CFRunLoopRef const loop { CFRunLoopGetMain() };
                CFRunLoopPerformBlock(loop, kCFRunLoopCommonModes, ^{
                  if (held->target != nullptr)
                      held->target->on_key_report(ticket, handled);
                });
                CFRunLoopWakeUp(loop);
            };
            apply_interaction_preferences(host_config.interaction, config_.interaction);
            host_config.interaction.double_click_time = std::chrono::milliseconds { static_cast<int>(std::lround([NSEvent doubleClickInterval] * 1000.0)) };
            host_config.interaction.touch = config_.touch;
            // 햅틱은 Force Touch 트랙패드의 되울림이다. 장치가 없거나 꺼졌으면 조용하다. 아무 thread에서 오므로 메인으로 넘긴다.
            host_config.haptic = [](const haptic_feedback feedback) {
                dispatch_async(dispatch_get_main_queue(), ^{
                  const NSHapticFeedbackPattern pattern { feedback == haptic_feedback::tick ? NSHapticFeedbackPatternAlignment
                          : feedback == haptic_feedback::confirm || feedback == haptic_feedback::reject ? NSHapticFeedbackPatternLevelChange
                                                                                                         : NSHapticFeedbackPatternGeneric
                  };
                  [[NSHapticFeedbackManager defaultPerformer] performFeedbackPattern:pattern performanceTime:NSHapticFeedbackPerformanceTimeNow];
                });
            };
            // 묻는 권한은 OS 알림 하나다 (UserNotifications의 허락). 답은 메인 thread에서 앱 메시지로 낸다.
            host_config.permission = [](const app_permission permission) {
                return permission == app_permission::notifications ? notification_permission() : permission_state::not_required;
            };
            host_config.request_permission = [wake](const app_permission permission) {
                if (permission != app_permission::notifications)
                    return false;
                return request_notification_permission([wake](const permission_state state) {
                    if (wake->target != nullptr)
                        wake->target->post_permission(app_permission::notifications, state);
                });
            };
            if (app_message message { observe_appearance() }; message.empty() == false)
                host_config.initial_messages.push_back(std::move(message));
            if (app_message message { metrics_message(main_) }; message.empty() == false)
                host_config.initial_messages.push_back(std::move(message));
            host_ = std::make_unique<app_host>(std::move(host_config), *environment_.driver, environment_.policy);
            create_webviews(main_);

            create_renderer(main_);
            if (main_.renderer == nullptr)
                return false;
            // 알림의 눌림·닫음이다. 꺼진 앱을 띄운 눌림도 받도록 `[NSApp run]` 전에 건다.
            set_notification_receiver([state = wake](notification_event event) {
                if (state->target == nullptr)
                    return;
                state->target->notification_events_.push(std::move(event));
                state->target->deliver_notification_events();
            });
            create_shell_hosts();
            // 주 창의 네이티브 표면을 앱에 건넨다 (`NSWindow*`). on_started 앞에 한 번이다.
            if (window_delegate_ != nullptr)
                window_delegate_->on_native_window_created(*host_, (__bridge void*)main_.window);
            if (environment_.delegate != nullptr && stopped_ == false)
                environment_.delegate->on_started(*host_);
            // 시작 훅의 모달 중에 앱이 끝났다. 거둔 것을 다시 세우지 않는다.
            if (stopped_)
                return true;
            // 둘째 인스턴스의 인자를 받는다. on_started 뒤, 창을 보이기 전에 단다.
            if (environment_.instance != nullptr && environment_.instance->primary())
            {
                const auto receive = [state = wake](const instance_arguments& arguments, const bool activate) {
                    return state->target != nullptr && state->target->receive_instance_arguments(arguments, activate);
                };
                if (const platform_result opened { set_instance_receiver(*environment_.instance, receive) }; opened.status != platform_status::ok)
                    log_error(u8"Single instance receiver: " + opened.error);
            }
            return true;
        }

        // run loop의 다음 차례에 `on_wake`를 청한다. 이미 청했으면 하나로 합친다. 아무 thread에서나 부른다.
        [[nodiscard]] static bool request_wake(const std::shared_ptr<wake_state>& wake) noexcept
        {
            if (wake->scheduled.exchange(true))
                return true;
            // 블록이 shared_ptr를 값으로 잡게 지역 사본을 둔다 (참조로 받은 인자는 참조로 잡힌다).
            const std::shared_ptr<wake_state> held { wake };
            CFRunLoopRef const loop { CFRunLoopGetMain() };
            CFRunLoopPerformBlock(loop, kCFRunLoopCommonModes, ^{
              held->scheduled.store(false);
              if (held->target != nullptr)
                  held->target->on_wake();
            });
            CFRunLoopWakeUp(loop);
            return true;
        }

        void stop()
        {
            if (stopped_ || host_ == nullptr)
                return;
            stopped_ = true;
            // 끝나는 앱에는 다음 차례가 없다.
            deferred_app_commands_.clear();
            failures_.finish();
            if (failure_timer_ != nil)
            {
                [failure_timer_ invalidate];
                failure_timer_ = nil;
            }
            // 멈춘 뒤에는 `pump`가 돌지 않는다. 켠 채로 두면 다른 앱의 키 감시와 단축키 도구가 멈춰 있다.
            secret_keyboard_.protect(false);
            if (timer_ != nil)
            {
                [timer_ invalidate];
                timer_ = nil;
            }
            set_notification_receiver(nullptr);
            if (environment_.instance != nullptr)
                clear_instance_receiver(*environment_.instance);
            // 전역 단축키를 풀고 메뉴 막대 항목과 Dock 타일을 거둔다.
            hotkeys_.reset();
            tray_.reset();
            dock_.reset();
            if (window_delegate_ != nullptr)
            {
                try
                {
                    window_delegate_->on_native_window_destroying(*host_);
                }
                catch (...)
                {
                    log_error(u8"The native window delegate threw an exception.");
                }
            }
            // 웹뷰 사건이 끝나는 host로 가지 않게 먼저 거둔다.
            if (main_.webviews != nullptr)
                main_.webviews->shutdown();
            for (std::unique_ptr<native_surface>& surface : secondary_)
                if (surface->webviews != nullptr)
                    surface->webviews->shutdown();
            host_->shutdown();
            // 종료 저장이 던졌을 수 있다. 앱은 이미 정리에 들어갔으므로 진단만 남긴다.
            if (host_->faulted() && failures_.first_worker_stop())
                log_error(host_->fault_message());
        }

        void install_menu()
        {
            menu_ = std::make_unique<app_menu>(config_.title, config_.standard_menu_items, application_delegate_);
            // 앱이 이름을 주고 번들에 제3자 고지를 실었으면 그것을 여는 항목을 앱 메뉴 맨 위에 둔다 (consumer-contract.md).
            NSString* const notices_title { config_.notices_menu_title.empty() ? nil : make_ns_string(config_.notices_menu_title) };
            if (notices_title != nil && [[NSBundle mainBundle] URLForResource:@"third_party_notices" withExtension:@"txt"] != nil)
            {
                NSMenu* const application_menu { [menu_->bar() itemAtIndex:0].submenu };
                NSMenuItem* const notices { [application_menu insertItemWithTitle:notices_title action:@selector(luilShowNotices:) keyEquivalent:@"" atIndex:0] };
                notices.target = application_delegate_;
                [application_menu insertItem:[NSMenuItem separatorItem] atIndex:1];
            }
            menu_->install();
        }

        // 윈도우 메뉴가 겨누는 창이다. 이 앱의 키 창이 주 창이나 보조 창일 때만이다 (주 창으로 물러서지 않는다).
        [[nodiscard]] native_surface* menu_surface()
        {
            NSWindow* const key { [NSApp keyWindow] };
            if (key == nil)
                return nullptr;
            if (main_.window == key)
                return &main_;
            for (std::unique_ptr<native_surface>& surface : secondary_)
                if (surface->window == key && surface->docked == false)
                    return surface.get();
            return nullptr;
        }

        [[nodiscard]] menu_window_state menu_state(const native_surface* const surface) const
        {
            if (surface == nullptr)
                return {};
            return {
                .window = true,
                .miniaturizable = (surface->window.styleMask & NSWindowStyleMaskMiniaturizable) != 0,
                .fullscreen = in_fullscreen(*surface),
                .closable = surface->main() || surface->want.close != nullptr,
            };
        }

        // 창 하나와 그 view를 세운다 (자리는 부르는 쪽이 정한다).
        //  - 주 창과 독립 창은 보통 창이다. 소유된 보조 창은 떠 있는 판(`NSPanel`)이라 주 창 위에 서고, 앱이 뒤로 가면 함께 숨는다.
        //  - 도킹 표면은 테두리 없이 활성화되지 않는 판이다. 언제나 위에 뜨고 모든 데스크톱 공간에 함께 선다.
        //  - `borderless`면 주 창·보조 창에 제목 막대가 없고 앱이 caption을 그린다. 가장자리 크기 조절과 최소화는 남는다.
        void create_window(native_surface& surface, const NSSize content, const NSSize minimum, NSString* const title, const bool panel)
        {
            const NSRect frame { NSMakeRect(0, 0, content.width, content.height) };
            const bool borderless { config_.borderless && surface.docked == false };
            surface.custom_caption = borderless;
            NSWindowStyleMask style { borderless ? NSWindowStyleMaskBorderless | NSWindowStyleMaskResizable
                                                 : NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskResizable
            };
            if (panel == false)
                style |= NSWindowStyleMaskMiniaturizable;
            if (surface.docked)
            {
                LuilDockPanel* const window { [[LuilDockPanel alloc] initWithContentRect:frame
                                                                               styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel
                                                                                 backing:NSBackingStoreBuffered
                                                                                   defer:NO]
                };
                window.floatingPanel = YES;
                window.level = NSStatusWindowLevel;
                window.becomesKeyOnlyIfNeeded = YES;
                window.hidesOnDeactivate = NO;
                window.excludedFromWindowsMenu = YES;
                window.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorStationary | NSWindowCollectionBehaviorIgnoresCycle
                    | NSWindowCollectionBehaviorFullScreenAuxiliary;
                surface.window = window;
            }
            else if (panel)
            {
                // 테두리 없는 판은 키 창이 되게 한다 (기본 `NSPanel`은 제목 막대가 없으면 키 창이 되지 않는다).
                LuilDockPanel* const window { [[LuilDockPanel alloc] initWithContentRect:frame styleMask:style backing:NSBackingStoreBuffered defer:NO] };
                window.floatingPanel = YES;
                // 주 창이 늘 위에 뜨면 소유된 판은 그 위의 층이다.
                window.level = owned_panel_level();
                window.becomesKeyOnlyIfNeeded = NO;
                window.hidesOnDeactivate = YES;
                surface.window = window;
            }
            else
                surface.window = [[LuilWindow alloc] initWithContentRect:frame styleMask:style backing:NSBackingStoreBuffered defer:NO];
            NSWindow* const window { surface.window };
            window.releasedWhenClosed = NO;
            window.title = title ?: @"luil";
            window.contentMinSize = minimum;
            window.acceptsMouseMovedEvents = YES;
            window.tabbingMode = NSWindowTabbingModeDisallowed;
            surface.delegate = [LuilWindowDelegate new];
            surface.delegate.owner = this;
            surface.delegate.surface = &surface;
            window.delegate = surface.delegate;
            install_content(surface, frame);
            if (surface.main())
                apply_main_look(surface);
            // OS 끌어 놓기다. 파일 경로와, 파일 없이 형식만 실린 끌기(주소·글·HTML·그림)를 받는다.
            if (config_.accept_file_drop)
                [surface.view registerForDraggedTypes:@[ NSPasteboardTypeFileURL, NSPasteboardTypeURL, NSPasteboardTypeString, NSPasteboardTypeHTML, NSPasteboardTypePNG, NSPasteboardTypeTIFF ]];
            read_surface_size(surface);
        }

        // 창 내용을 세운다: 그릇 view 하나와 그 안의 Skia view, 포인터 추적, 접근성 다리다 (창과 popup 판이 같다).
        //  - 그릇 안에 Skia view와 웹뷰들이 형제로 선다 (macos/webview_host.h). Skia view는 불투명하지 않다. 아래층 웹뷰의 구멍(알파 0)으로
        //    그 아래가 보인다.
        //  - 포인터 이동·들어옴·나감은 `inactive_hover`면 앱이 앞에 있지 않아도 온다 (Windows처럼 보이는 창이면 hover를 받는다).
        void install_content(native_surface& surface, const NSRect frame)
        {
            NSWindow* const window { surface.window };
            surface.container = [[LuilContainerView alloc] initWithFrame:frame];
            surface.container.wantsLayer = YES;
            surface.container.layer.backgroundColor = content_background(surface);
            surface.view = [[LuilView alloc] initWithFrame:surface.container.bounds];
            surface.view.owner = this;
            surface.view.surface = &surface;
            surface.view.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
            surface.view.wantsLayer = YES;
            surface.view.layer.contentsGravity = kCAGravityTopLeft;
            surface.view.layer.opaque = NO;
            [surface.container addSubview:surface.view];
            window.contentView = surface.container;
            [window makeFirstResponder:surface.view];
            const NSTrackingAreaOptions active { config_.inactive_hover ? NSTrackingActiveAlways : NSTrackingActiveInActiveApp };
            NSTrackingArea* const tracking { [[NSTrackingArea alloc] initWithRect:NSZeroRect
                                                                          options:NSTrackingMouseMoved | NSTrackingMouseEnteredAndExited | active | NSTrackingInVisibleRect
                                                                            owner:surface.view
                                                                         userInfo:nil]
            };
            [surface.view addTrackingArea:tracking];
            create_accessibility(surface);
        }

        // 주 창의 모양과 층이다: 비치는 바탕·둥근 모서리, 늘 위, 모든 공간.
        void apply_main_look(native_surface& surface)
        {
            NSWindow* const window { surface.window };
            if (main_translucent())
            {
                window.opaque = NO;
                window.backgroundColor = [NSColor clearColor];
                window.hasShadow = YES;
                if (config_.corner_radius > 0.0f)
                {
                    surface.container.layer.cornerRadius = config_.corner_radius;
                    surface.container.layer.masksToBounds = YES;
                    surface.container.layer.cornerCurve = kCACornerCurveContinuous;
                }
                // 알파 0인 자리의 누름도 이 창이 받는다 (Windows의 알파 1 올림과 같은 뜻). 정하지 않으면 시스템이 그 누름을 뒤 창으로 보낸다.
                if (config_.presentation == window_presentation::layered && config_.layered_click_through == false)
                    window.ignoresMouseEvents = NO;
            }
            applied_topmost_ = config_.topmost;
            window.level = config_.topmost ? NSFloatingWindowLevel : NSNormalWindowLevel;
            if (config_.all_spaces)
                window.collectionBehavior = window.collectionBehavior | NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorFullScreenAuxiliary;
        }

        // 소유된 보조 창의 층이다. 주 창보다 늘 위다.
        [[nodiscard]] NSWindowLevel owned_panel_level() const noexcept
        {
            return applied_topmost_ ? NSFloatingWindowLevel + 1 : NSFloatingWindowLevel;
        }

        // 앱이 frame에 실은 주 창의 층을 옮긴다 (`ui_frame::topmost`). 빈 값이면 그대로다.
        void apply_topmost(const ui_frame* const frame)
        {
            if (frame == nullptr || frame->topmost.has_value() == false || *frame->topmost == applied_topmost_ || main_.window == nil)
                return;
            applied_topmost_ = *frame->topmost;
            main_.window.level = *frame->topmost ? NSFloatingWindowLevel : NSNormalWindowLevel;
            for (std::unique_ptr<native_surface>& surface : secondary_)
                if (surface->docked == false && surface->want.independent == false)
                    surface->window.level = owned_panel_level();
        }

        [[nodiscard]] static NSApplicationActivationPolicy activation_policy_for(const activation_policy policy)
        {
            switch (policy)
            {
            case activation_policy::regular:
                return NSApplicationActivationPolicyRegular;
            case activation_policy::accessory:
                return NSApplicationActivationPolicyAccessory;
            case activation_policy::automatic:
                break;
            }
            id const element { [[NSBundle mainBundle] objectForInfoDictionaryKey:@"LSUIElement"] };
            const bool agent { [element respondsToSelector:@selector(boolValue)] && [element boolValue] };
            return agent ? NSApplicationActivationPolicyAccessory : NSApplicationActivationPolicyRegular;
        }

        // 주 창의 처음 자리다. 저장 배치(`initial_placement`) → 왼쪽 위 자리(`initial_position`) → 주 화면 가운데의 차례다.
        //  - 저장 배치는 Windows와 같은 규칙으로 거른다 (`accepted_initial_placement`). 확대·전체 화면이었으면 그 상태로 선다.
        void place_main_window()
        {
            NSWindow* const window { main_.window };
            const CGFloat scale { primary_scale() };
            if (config_.initial_placement.has_value())
            {
                const std::vector<display_info> displays { current_displays() };
                const int minimum_width { static_cast<int>(std::lround(config_.minimum_width * scale)) };
                const int minimum_height { static_cast<int>(std::lround(config_.minimum_height * scale)) };
                if (const std::optional<window_placement> placement { accepted_initial_placement(*config_.initial_placement, minimum_width, minimum_height, displays) };
                    placement.has_value())
                {
                    const NSSize size { placement->width / scale, placement->height / scale };
                    const NSPoint top_left { from_screen_pixels(placement->x, placement->y) };
                    [window setFrame:[window frameRectForContentRect:NSMakeRect(top_left.x, top_left.y - size.height, size.width, size.height)] display:NO];
                    normal_placement_ = content_placement_of(window.frame, window);
                    if (placement->maximized)
                        set_zoomed(main_, true);
                    initial_fullscreen_ = placement->fullscreen;
                    zoomed_before_fullscreen_ = placement->maximized;
                    return;
                }
            }
            NSRect frame { window.frame };
            if (config_.initial_position.has_value())
            {
                const NSPoint top_left { from_screen_pixels(config_.initial_position->x, config_.initial_position->y) };
                frame.origin = NSMakePoint(top_left.x, top_left.y - frame.size.height);
                [window setFrame:first_window_frame(window, frame) display:NO];
                return;
            }
            // 크기를 먼저 다듬고 가운데 놓는다. 가운데 놓은 자리도 작업 영역 안이어야 한다.
            [window setFrame:first_window_frame(window, frame) display:NO];
            [window center];
            [window setFrame:first_window_frame(window, window.frame) display:NO];
        }

        // --- 시스템 제목 막대의 caption 앱 단추 (`caption_config::app_buttons`) ---
        //  - 제목 막대가 있는 창이면 tree의 `caption_element`는 자리를 차지하지 않는다. 그 설정의 앱 단추를 제목 막대 오른쪽 끝의 부속 view
        //    (`NSTitlebarAccessoryViewController`)에 같은 글리프·tooltip·접근성 이름·켬 상태로 세운다. 누르면 그 단추의 액션을 낸다.
        //  - 게시된 tree를 frame마다 읽는다. 단추를 더하거나 빼거나 끄는 것이 다음 frame부터 그대로 선다 (Win32의 판정과 같다).

        void update_titlebars()
        {
            update_titlebar(main_);
            for (std::unique_ptr<native_surface>& surface : secondary_)
                if (surface->docked == false)
                    update_titlebar(*surface);
        }

        void update_titlebar(native_surface& surface)
        {
            NSWindow* const window { surface.window };
            if (window == nil || surface.custom_caption || has_title_bar(window) == false)
                return;
            const std::shared_ptr<const ui_tree> tree { tree_of(surface) };
            const caption_element* const caption { caption_in(tree.get()) };
            std::vector<std::tuple<std::u8string, char32_t, std::u8string, bool>> wanted {};
            if (caption != nullptr)
                for (const caption_app_button& button : caption->config().app_buttons)
                    if (button.action != nullptr)
                        wanted.emplace_back(button.key, button.glyph, button.tooltip, button.enabled);
            if (wanted == surface.titlebar_buttons)
                return;
            surface.titlebar_buttons = wanted;
            if (surface.titlebar != nil)
            {
                if (const NSUInteger index { [window.titlebarAccessoryViewControllers indexOfObject:surface.titlebar] }; index != NSNotFound)
                    [window removeTitlebarAccessoryViewControllerAtIndex:static_cast<NSInteger>(index)];
                surface.titlebar = nil;
            }
            if (wanted.empty())
                return;
            if (surface.titlebar_target == nil)
            {
                surface.titlebar_target = [LuilTitlebarTarget new];
                surface.titlebar_target.owner = this;
                surface.titlebar_target.surface = &surface;
            }
            const CGFloat icon { caption != nullptr ? static_cast<CGFloat>(caption->config().metrics.button_icon_size) : 14.0 };
            const CGFloat button_width { 28.0 };
            const CGFloat button_height { 22.0 };
            NSView* const row { [[NSView alloc] initWithFrame:NSMakeRect(0, 0, button_width * static_cast<CGFloat>(wanted.size()) + 6.0, button_height)] };
            CGFloat x { 0.0 };
            for (const auto& [key, glyph, tooltip, enabled] : wanted)
            {
                NSButton* const button { [NSButton buttonWithImage:glyph_image(glyph, icon) target:surface.titlebar_target action:@selector(press:)] };
                button.frame = NSMakeRect(x, 0, button_width, button_height);
                button.bordered = NO;
                button.imagePosition = NSImageOnly;
                button.identifier = make_ns_string(key);
                button.toolTip = make_ns_string(tooltip);
                // 보조 기술이 읽는 요소는 단추의 셀이다. 글리프뿐인 단추라 이름은 tooltip이다 (`caption_app_button::tooltip`).
                button.accessibilityLabel = make_ns_string(tooltip);
                button.cell.accessibilityLabel = make_ns_string(tooltip);
                button.enabled = enabled ? YES : NO;
                [row addSubview:button];
                x += button_width;
            }
            NSTitlebarAccessoryViewController* const controller { [NSTitlebarAccessoryViewController new] };
            controller.view = row;
            controller.layoutAttribute = NSLayoutAttributeRight;
            [window addTitlebarAccessoryViewController:controller];
            surface.titlebar = controller;
        }

    public:
        // 제목 막대의 앱 단추를 눌렀다. 지금 게시된 tree의 같은 key 단추의 액션을 낸다 (그 단추를 tree에서 누른 것과 같다).
        void titlebar_pressed(native_surface& surface, const std::u8string& key)
        {
            const std::shared_ptr<const ui_tree> tree { tree_of(surface) };
            const caption_element* const caption { caption_in(tree.get()) };
            if (caption == nullptr)
                return;
            for (const caption_app_button& button : caption->config().app_buttons)
            {
                if (button.key != key || button.action == nullptr || button.enabled == false)
                    continue;
                try
                {
                    for (input_action& action : button.action(ui_action_context { ui_element_id { ui_element_kind::caption_app_button, key } }))
                        dispatch(std::move(action));
                }
                catch (...)
                {
                    log_error(u8"A caption app button action threw an exception.");
                }
                break;
            }
            pump();
        }

    private:
        // codicon 글리프 하나의 그림이다. 제목 막대 단추가 시스템 색으로 칠하도록 틀 그림(template)이다. 글리프마다 한 번 짓는다.
        [[nodiscard]] NSImage* glyph_image(const char32_t glyph, const CGFloat size)
        {
            const std::pair<char32_t, int> key { glyph, static_cast<int>(std::lround(size)) };
            if (const auto found { glyph_images_.find(key) }; found != glyph_images_.end())
                return found->second;
            if (codicon_ == nullptr)
                codicon_ = load_codicon_typeface();
            // 레티나 화면에서도 또렷하게 두 배로 그린다.
            const int pixels { std::max(1, static_cast<int>(std::ceil(size * 2.0))) };
            sk_sp<SkSurface> raster { SkSurfaces::Raster(SkImageInfo::MakeN32Premul(pixels, pixels)) };
            NSImage* image { [[NSImage alloc] initWithSize:NSMakeSize(size, size)] };
            if (raster != nullptr && codicon_ != nullptr)
            {
                SkCanvas* const canvas { raster->getCanvas() };
                canvas->clear(SK_ColorTRANSPARENT);
                const SkFont font { codicon_, static_cast<SkScalar>(pixels) };
                const std::uint32_t text { static_cast<std::uint32_t>(glyph) };
                SkRect bounds {};
                font.measureText(&text, sizeof(text), SkTextEncoding::kUTF32, &bounds);
                SkPaint paint {};
                paint.setColor(SK_ColorBLACK);
                paint.setAntiAlias(true);
                canvas->drawSimpleText(&text, sizeof(text), SkTextEncoding::kUTF32, (pixels - bounds.width()) / 2.0f - bounds.left(),
                    (pixels - bounds.height()) / 2.0f - bounds.top(), font, paint);
                SkPixmap pixmap {};
                if (raster->peekPixels(&pixmap))
                {
                    CGColorSpaceRef const space { CGColorSpaceCreateWithName(kCGColorSpaceSRGB) };
                    CGContextRef const context { CGBitmapContextCreate(pixmap.writable_addr(), static_cast<std::size_t>(pixels), static_cast<std::size_t>(pixels), 8, pixmap.rowBytes(),
                        space, static_cast<CGBitmapInfo>(kCGImageAlphaPremultipliedFirst) | static_cast<CGBitmapInfo>(kCGBitmapByteOrder32Little))
                    };
                    CGColorSpaceRelease(space);
                    if (context != nullptr)
                    {
                        if (CGImageRef const picture { CGBitmapContextCreateImage(context) }; picture != nullptr)
                        {
                            image = [[NSImage alloc] initWithCGImage:picture size:NSMakeSize(size, size)];
                            CGImageRelease(picture);
                        }
                        CGContextRelease(context);
                    }
                }
            }
            // `template`는 C++의 낱말이라 속성 대신 설정 메서드를 부른다.
            [image setTemplate:YES];
            glyph_images_.emplace(key, image);
            return image;
        }

        void create_renderer(native_surface& surface)
        {
            CALayer* const layer { surface.view.layer };
            renderer_factories factories {};
            factories.gpu_name = u8"Metal";
            factories.create_gpu = [layer, simulate = config_.simulate_gpu_failure]() -> renderer_factory_result {
                if (simulate)
                    return { nullptr, u8"The smoke test injected a Metal creation failure." };
                renderer_factory_result result { create_metal_skia_renderer((__bridge void*)layer) };
                // `automatic`의 물러섬은 이 이유를 버리므로 여기서 남긴다.
                if (result.renderer == nullptr)
                    log_error(u8"Metal renderer: " + result.error);
                return result;
            };
            factories.create_cpu = [layer] { return create_cpu_skia_renderer((__bridge void*)layer); };
            const renderer_fault_injection fault { .at_creation = false, .after_frames = surface.main() ? config_.simulate_gpu_loss_after_frames : 0 };
            std::u8string error {};
            surface.renderer = renderer_host::create(config_.renderer, fault, std::move(factories), error);
            if (surface.renderer == nullptr)
            {
                // 주 창의 렌더러를 세우지 못한 것은 시작 실패다. 앱에 알리지 않고 `start`가 거짓을 돌려준다.
                if (surface.main())
                    log_error(error);
                else
                    surface_render_failed(surface, error);
                return;
            }
            if (surface.renderer->resize(surface.width, surface.height, error) == false)
                surface_render_failed(surface, error);
            report_renderer(surface);
        }

        // 지금 그리는 렌더러를 한 줄 남긴다. 주 창의 처음과 물러선 뒤에만이다 (Android의 logcat 줄과 같은 자리).
        void report_renderer(native_surface& surface)
        {
            if (surface.renderer == nullptr || surface.main() == false)
                return;
            const std::u8string_view name { renderer_backend_name(surface.renderer->backend()) };
            if (surface.reported_backend.has_value() && *surface.reported_backend == surface.renderer->backend())
                return;
            surface.reported_backend = surface.renderer->backend();
            std::fprintf(stderr, "luil: renderer %.*s%s\n", static_cast<int>(name.size()), reinterpret_cast<const char*>(name.data()),
                surface.renderer->used_fallback() ? " (fallback)" : "");
        }

        // 창 내용 영역의 물리 크기와 배율을 읽는다.
        static void read_surface_size(native_surface& surface)
        {
            const NSRect bounds { surface.view.bounds };
            surface.scale = static_cast<float>(surface.window.backingScaleFactor > 0 ? surface.window.backingScaleFactor : 1.0);
            surface.width = std::max(1, static_cast<int>(std::lround(bounds.size.width * surface.scale)));
            surface.height = std::max(1, static_cast<int>(std::lround(bounds.size.height * surface.scale)));
        }

        void refresh_metrics(native_surface& surface)
        {
            const int previous_width { surface.width };
            const int previous_height { surface.height };
            const float previous_scale { surface.scale };
            read_surface_size(surface);
            if (surface.width != previous_width || surface.height != previous_height)
            {
                static_cast<void>(dismiss_popups(popup_dismiss_reason::surface_resized));
                place_popups();
            }
            // 배율이 다른 화면으로 옮겼다. 붙은 popup도 그 배율로 다시 세운다 (`ui_popup::metrics`가 새 배율을 알린다).
            else if (surface.scale != previous_scale)
                place_popups();
            if (surface.renderer != nullptr)
            {
                std::u8string error {};
                if (surface.renderer->resize(surface.width, surface.height, error) == false)
                    surface_render_failed(surface, error);
            }
            surface.dirty = true;
            post_metrics(surface);
        }

        // 크기·배율을 앱에 알릴 메시지다. 같은 값이면 비었다. 주 창은 delegate가, 보조 창과 도킹 표면은 그것의 `metrics`가 짓는다.
        [[nodiscard]] app_message metrics_message(native_surface& surface)
        {
            const float width { static_cast<float>(surface.width) };
            const float height { static_cast<float>(surface.height) };
            window_metrics metrics { make_window_metrics(width, height, surface.scale) };
            if (surface.main())
            {
                if (environment_.delegate == nullptr)
                    return {};
                metrics.reduce_motion = system_.reduce_motion;
                const auto make = [this](const window_metrics& value) { return environment_.delegate->make_metrics_message(value); };
                return surface.metrics_report.take(metrics, make, [] { log_error(u8"The window metrics delegate threw an exception."); });
            }
            if (surface.want.metrics == nullptr)
                return {};
            // 이 함수는 움직임 줄이기를 받지 않는다. 채우지 않아야 그 설정만 바뀌었을 때 다시 묻지 않는다.
            const char8_t* const failure { surface.docked ? u8"The docked surface metrics factory threw an exception." : u8"The secondary window metrics factory threw an exception." };
            const auto make = [&](const window_metrics&) { return surface.want.metrics(width, height, surface.scale); };
            return surface.metrics_report.take(metrics, make, [failure] { log_error(failure); });
        }

        void post_metrics(native_surface& surface)
        {
            if (host_ == nullptr)
                return;
            if (app_message message { metrics_message(surface) }; message.empty() == false)
                host_->post_app_message(std::move(message));
        }

        // 앱이 던져 알리지 못한 크기·배율을 같은 값이어도 다시 묻는다. frame마다 도는 길에서는 부르지 않는다.
        void post_unreported_metrics()
        {
            main_.metrics_report.ask_again();
            post_metrics(main_);
            for (const std::unique_ptr<native_surface>& surface : secondary_)
            {
                // 자리가 풀리지 않아 숨은 도킹 표면은 크기가 없다.
                if (surface->docked && surface->docked_bounds.has_value() == false)
                    continue;
                surface->metrics_report.ask_again();
                post_metrics(*surface);
            }
        }

        // 창 내용의 지금 자리다. x·y는 창 내용의 왼쪽 위, 크기는 내용의 픽셀이다. 둘 다 이 파일 첫머리의 화면 좌표 약속(주 화면
        // 배율)을 따른다.
        //  - 확대 여부는 `is_zoomed`다. 제목 막대가 없는 창은 앱이 확대한 때만 참이다 (`isZoomed`는 그런 창에서 거짓 참을 낸다).
        [[nodiscard]] static window_placement placement_of(const native_surface& surface)
        {
            window_placement placement { content_placement_of(surface.window.frame, surface.window) };
            placement.maximized = is_zoomed(surface);
            return placement;
        }

        // 창의 자리를 앱에 알린다. 같은 값이면 다시 알리지 않는다.
        //  - 보조 창은 `ui_window::placement`, 주 창은 delegate의 `window_delegate::make_window_placement_message`다.
        //  - 창이 확대(zoom)됐거나 주 창이 전체 화면이면 x·y·크기는 지금 사각형이 아니라 돌아갈 자리다 (`window_placement`의 약속).
        //    그 자리는 마지막으로 보통 상태였을 때의 사각형이다.
        //  - 전체 화면으로 드나드는 동안의 크기 변화는 알리지 않는다. 다 들어가고 나온 뒤에 한 번 알린다.
        void report_placement(native_surface& surface)
        {
            if (host_ == nullptr || surface.window == nil || surface.window.miniaturized || surface.popup.has_value() || surface.live_resizing)
                return;
            window_placement placement { placement_of(surface) };
            if (surface.main())
            {
                // 처음 자리를 정하는 동안은 알리지 않는다. 창이 보인 뒤 실제 자리를 한 번 알린다 (`run`).
                if (window_delegate_ == nullptr || fullscreen_transition_ || placement_ready_ == false)
                    return;
                const bool fullscreen { (surface.window.styleMask & NSWindowStyleMaskFullScreen) != 0 };
                // 확대해 들어가는 동안(애니메이션)의 중간 크기는 보통 자리가 아니다. 확대가 다 선 뒤에 풀린다.
                if (placement.maximized)
                    zooming_in_ = false;
                if (fullscreen == false && placement.maximized == false && zooming_in_ == false)
                    normal_placement_ = placement;
                else if (normal_placement_.has_value())
                {
                    const bool maximized { fullscreen ? zoomed_before_fullscreen_ : placement.maximized };
                    placement = *normal_placement_;
                    placement.maximized = maximized;
                }
                placement.fullscreen = fullscreen;
                if (surface.reported_placement == placement)
                    return;
                surface.reported_placement = placement;
                const auto make = [&] { return window_delegate_->make_window_placement_message(placement); };
                if (app_message message { call_app(u8"The window placement delegate threw an exception.", make) }; message.empty() == false)
                    host_->post_app_message(std::move(message));
                return;
            }
            // 확대한 테두리 없는 창의 x·y·크기는 주 창처럼 돌아갈 자리다. 화면을 채운 사각형을 알리면 그 값으로 다시 연 창은
            // 돌아갈 자리를 잃는다.
            if (surface.zoomed && surface.restore_frame.has_value() && has_title_bar(surface.window) == false)
            {
                placement = content_placement_of(*surface.restore_frame, surface.window);
                placement.maximized = true;
            }
            else if (has_title_bar(surface.window))
            {
                // 보조 창의 배치에는 전체 화면을 적을 칸이 없다. 화면을 덮은 크기를 돌아갈 자리로 쥐거나 알리지 않는다.
                if (in_fullscreen(surface))
                    return;
                placement = placement_to_return(surface.zoom_return, placement);
            }
            if (surface.want.placement == nullptr || surface.reported_placement == placement)
                return;
            surface.reported_placement = placement;
            const auto make = [&] { return surface.want.placement(placement); };
            if (app_message message { call_app(u8"The window placement factory threw an exception.", make) }; message.empty() == false)
                host_->post_app_message(std::move(message));
        }

        // 앱이 낸 주 창 배치 요청을 옮긴다 (`ui_frame::window_placement_request`). revision이 바뀐 때만이다.
        //  - 너무 작은 크기는 최소 크기로 올리고, 어느 화면에도 걸치지 않는 자리는 주 화면 가운데로 옮긴다.
        //  - 전체 화면 값은 `ui_frame::fullscreen`이 없을 때만 따른다 (그쪽이 앞선다).
        void apply_placement_request(const ui_frame& frame)
        {
            if (frame.window_placement_revision == applied_placement_revision_ || frame.window_placement_request.has_value() == false || main_.window == nil)
                return;
            applied_placement_revision_ = frame.window_placement_revision;
            const window_placement& want { *frame.window_placement_request };
            if (want.valid() == false)
                return;
            NSWindow* const window { main_.window };
            const bool fullscreen { (window.styleMask & NSWindowStyleMaskFullScreen) != 0 };
            const CGFloat scale { primary_scale() };
            const NSSize minimum { window.contentMinSize };
            const NSSize size { std::max<CGFloat>(want.width / scale, minimum.width), std::max<CGFloat>(want.height / scale, minimum.height) };
            const NSPoint top_left { from_screen_pixels(want.x, want.y) };
            NSRect frame_rect { [window frameRectForContentRect:NSMakeRect(top_left.x, top_left.y - size.height, size.width, size.height)] };
            bool on_screen { false };
            for (NSScreen* const screen in [NSScreen screens])
                on_screen = on_screen || NSIntersectsRect(screen.visibleFrame, frame_rect);
            if (on_screen == false)
                if (NSScreen* const screen { [NSScreen screens].firstObject }; screen != nil)
                {
                    const NSRect visible { screen.visibleFrame };
                    frame_rect.origin = NSMakePoint(NSMidX(visible) - frame_rect.size.width / 2, NSMidY(visible) - frame_rect.size.height / 2);
                }
            // 전체 화면 안에서는 돌아갈 자리만 바꾼다. AppKit은 나올 때 들기 전의 자리로 되돌리므로, 다 나온 뒤
            // `on_fullscreen_transition`이 이 자리로 옮긴다 (Win32 `set_fullscreen_restore`와 같다).
            if (fullscreen)
            {
                normal_placement_ = content_placement_of(frame_rect, window);
                zoomed_before_fullscreen_ = want.maximized;
                pending_exit_frame_ = frame_rect;
                pending_exit_zoomed_ = want.maximized;
            }
            else
                move_main_window(frame_rect, want.maximized);
            if (frame.fullscreen.has_value() == false && want.fullscreen != fullscreen)
                set_fullscreen(want.fullscreen);
            report_placement(main_);
        }

        // 보통 상태의 주 창을 그 자리로 옮기고, 바라면 확대한다. 옮긴 자리가 돌아갈 자리다.
        void move_main_window(const NSRect frame_rect, const bool maximized)
        {
            set_zoomed(main_, false);
            [main_.window setFrame:frame_rect display:YES];
            normal_placement_ = content_placement_of(main_.window.frame, main_.window);
            if (maximized)
                set_zoomed(main_, true);
        }

        [[nodiscard]] static window_placement content_placement_of(const NSRect frame_rect, NSWindow* const window)
        {
            const NSRect content { [window contentRectForFrameRect:frame_rect] };
            const screen_point top_left { to_screen_pixels(NSMakePoint(NSMinX(content), NSMaxY(content))) };
            const CGFloat scale { primary_scale() };
            return { top_left.x, top_left.y, static_cast<int>(std::lround(content.size.width * scale)), static_cast<int>(std::lround(content.size.height * scale)) };
        }

        // 주 창의 전체 화면을 바라는 상태로 옮긴다. 드나드는 중이거나 최소화·숨김이면 미루고, 끝난 뒤 다시 대조한다.
        void set_fullscreen(const bool enter)
        {
            NSWindow* const window { main_.window };
            if (window == nil || fullscreen_transition_ || window.miniaturized || window.visible == NO || config_.smoke_test)
                return;
            const bool fullscreen { (window.styleMask & NSWindowStyleMaskFullScreen) != 0 };
            if (fullscreen != enter)
                [window toggleFullScreen:nil];
        }

        // 앱이 frame에 실은 전체 화면 상태와 대조한다 (`ui_frame::fullscreen`).
        void reconcile_fullscreen()
        {
            if (host_ == nullptr)
                return;
            const std::shared_ptr<const ui_frame> frame { host_->acquire_frame() };
            if (frame != nullptr && frame->fullscreen.has_value())
                set_fullscreen(*frame->fullscreen);
        }

    public:
        // 전체 화면으로 드나든다. 드는 순간 확대 여부를 갈무리하고, 다 끝나면 배치를 한 번 알리고 frame과 다시 대조한다.
        //  - 보조 창은 드나드는 동안의 중간 크기를 돌아갈 자리로 쥐거나 알리지 않게 표식만 든다. 실패한 알림도 끝난 것으로 온다.
        void on_fullscreen_transition(native_surface& surface, const bool entering, const bool finished)
        {
            if (surface.main() == false)
            {
                surface.fullscreen_transition = finished == false;
                if (finished)
                {
                    report_placement(surface);
                    pump();
                }
                return;
            }
            if (finished == false)
            {
                if (entering)
                    zoomed_before_fullscreen_ = is_zoomed(surface);
                fullscreen_transition_ = true;
                return;
            }
            fullscreen_transition_ = false;
            // 전체 화면 안에서 받은 배치 요청의 자리로 옮긴다. 나오기에 실패한 알림도 이 갈래로 오므로, 아직 전체 화면이면
            // 옮기지도 비우지도 않는다.
            if (entering == false && pending_exit_frame_.has_value() && (surface.window.styleMask & NSWindowStyleMaskFullScreen) == 0)
                move_main_window(*std::exchange(pending_exit_frame_, std::nullopt), pending_exit_zoomed_);
            report_placement(surface);
            reconcile_fullscreen();
            pump();
        }

        // 창이 확대(zoom)되려 한다. 보통 상태에서 들어가면 지금 자리를 돌아갈 자리로 쥐고, 다 설 때까지 붙든다.
        //  - 확대가 서지 않는 경우(이미 화면을 채운 창)에 붙든 채 남지 않게 잠시 뒤 푼다.
        void on_will_zoom(native_surface& surface)
        {
            if (surface.popup.has_value() || surface.window.zoomed || in_fullscreen(surface))
                return;
            const window_placement normal { content_placement_of(surface.window.frame, surface.window) };
            if (surface.main())
            {
                normal_placement_ = normal;
                zooming_in_ = true;
            }
            else
            {
                surface.zoom_return.normal = normal;
                surface.zoom_return.zooming_in = true;
            }
            // 그사이 보조 창이 닫힐 수 있다. 창을 붙들지 않고 id로 다시 찾는다.
            const std::u8string id { surface.id };
            const std::shared_ptr<wake_state> state { wake_ };
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 1'000'000'000), dispatch_get_main_queue(), ^{
              if (state->target != nullptr)
                  state->target->zoom_settled(id);
            });
        }

        void zoom_settled(const std::u8string& id)
        {
            native_surface* const surface { find_surface(id) };
            if (surface == nullptr)
                return;
            if (surface->main())
                zooming_in_ = false;
            else
                surface->zoom_return.zooming_in = false;
            report_placement(*surface);
        }

        // 최소화됐다. 닫히지 않고 남은 popup은 앵커 창과 함께 숨긴다 (`present_popup`).
        void on_miniaturized(native_surface& surface)
        {
            if (surface.popup.has_value())
                return;
            place_popups();
            pump();
        }

        // 가렸던 앱이 다시 보인다. 가려진 동안 미룬 일을 한다.
        //  - AppKit은 가릴 때 보이던 창을 되돌린다. 그 사이 앱이 숨긴 창(`ui_frame::main_hidden`)은 되돌리지 않는다.
        void on_unhidden()
        {
            if (host_ == nullptr)
                return;
            if (main_hidden_)
                order_out_main_windows();
            place_popups();
            reconcile_fullscreen();
            mark_all_dirty();
            pump();
        }

        // 최소화에서 되살아났다. 그동안 미룬 전체 화면 대조를 하고, 함께 숨긴 popup을 다시 세운다.
        void on_deminiaturized(native_surface& surface)
        {
            if (surface.popup.has_value())
                return;
            report_placement(surface);
            place_popups();
            if (surface.main())
                reconcile_fullscreen();
            pump();
        }

    private:
        [[nodiscard]] bool window_visible(const native_surface& surface) const
        {
            // smoke test는 창을 보이지 않은 채 한 frame을 그린다.
            return config_.smoke_test || surface.window == nil || (surface.window.occlusionState & NSWindowOcclusionStateVisible) != 0;
        }

        // 시스템의 밝은·어두운 모양, 강조색, 대비, 움직임 줄이기, 투명도 줄이기를 읽는다.
        void refresh_appearance()
        {
            NSAppearance* const appearance { [NSApp effectiveAppearance] };
            NSAppearanceName const match { [appearance bestMatchFromAppearancesWithNames:@[ NSAppearanceNameAqua, NSAppearanceNameDarkAqua ]] };
            system_.prefers_light = [match isEqualToString:NSAppearanceNameDarkAqua] == NO;
            NSWorkspace* const workspace { [NSWorkspace sharedWorkspace] };
            system_.high_contrast = workspace.accessibilityDisplayShouldIncreaseContrast;
            system_.contrast_colors = appearance_contrast_colors(system_.prefers_light);
            system_.reduce_motion = workspace.accessibilityDisplayShouldReduceMotion;
            system_.transparency = workspace.accessibilityDisplayShouldReduceTransparency == NO;
            system_.accent = color_of([NSColor controlAccentColor]);
            set_system_accent(system_.accent);
        }

        [[nodiscard]] app_message observe_appearance()
        {
            try
            {
                return appearance_observer_.observe(system_, environment_.delegate);
            }
            catch (...)
            {
                log_error(u8"The system appearance delegate threw an exception.");
                return {};
            }
        }

        void post_appearance()
        {
            if (app_message message { observe_appearance() }; host_ != nullptr && message.empty() == false)
                host_->post_app_message(std::move(message));
        }

        void post_lifecycle(const app_lifecycle lifecycle)
        {
            if (environment_.delegate == nullptr || host_ == nullptr)
                return;
            const auto make = [&] { return environment_.delegate->make_lifecycle_message(lifecycle); };
            if (app_message message { call_app(u8"The lifecycle delegate threw an exception.", make) }; message.empty() == false)
                host_->post_app_message(std::move(message));
        }

        void mark_all_dirty()
        {
            main_.dirty = true;
            for (std::unique_ptr<native_surface>& surface : secondary_)
                surface->dirty = true;
            for (std::unique_ptr<native_surface>& popup : popups_)
                popup->dirty = true;
        }

        // --- 실행 중 실패 (`app_delegate::on_runtime_failure`) ---
        //
        // 실패는 그리기나 크기 변경 한가운데서 난다. 그 자리에서 앱의 훅을 부르면 앱이 띄운 대화상자의 루프가 같은 자리로 다시
        // 들어온다. 난 자리에서는 쌓기만 하고 run loop의 한 차례를 따로 얻어 낸다 (runtime_failures.h).

        // 실패 하나를 쌓는다. 진단은 앱이 받든 말든 남긴다.
        //  - smoke 구동은 `[NSApp run]`을 돌지 않고 결과를 종료 코드로 낸다. 거둔 앱에는 알릴 곳이 없다.
        void queue_failure(runtime_failure failure)
        {
            log_error(failure.message);
            if (config_.smoke_test || stopped_ || host_ == nullptr)
                return;
            failures_.push(std::move(failure));
            request_failure_delivery(0.0);
        }

        // logic이나 input thread가 멈췄으면 한 번만 쌓는다.
        void queue_worker_failure()
        {
            if (host_ != nullptr && host_->faulted() && failures_.first_worker_stop())
                queue_failure(make_runtime_failure(runtime_failure_kind::worker_stopped, host_->fault_message()));
        }

        // 표면을 그리지 못했거나 새 크기로 맞추지 못했다. 이어지는 실패는 다시 그려질 때까지 한 번만 알린다.
        void surface_render_failed(native_surface& surface, const std::u8string& error)
        {
            if (std::exchange(surface.render_failing, true))
                log_error(error);
            else
                queue_failure(make_runtime_failure(runtime_failure_kind::render_failed, error, surface.id));
        }

        // 쌓인 실패를 낼 차례를 청한다. run loop의 기본 모드에서만 울리는 시계다.
        //  - 창 크기 끌기, 메뉴, modal 세션은 다른 모드로 돈다. 그것이 끝난 뒤에 울리므로, 통지와 종료가 그 루프를 부른 쪽의
        //    stack 안에서 일어나지 않는다. 파일 패널은 sheet라 도는 루프가 없고, 떠 있어도 기다리지 않는다.
        //  - 블록(`CFRunLoopPerformBlock`)으로 청하지 않는다. run loop는 블록 목록을 떼어 내 돌리므로, 훅이 블록 안에서
        //    대화상자의 루프를 돌리면 같은 목록의 뒤에 있던 깨우기 블록이 훅이 끝날 때까지 갇힌다.
        void request_failure_delivery(const double seconds)
        {
            if (failure_timer_ != nil || failures_.ready() == false)
                return;
            const std::shared_ptr<wake_state> state { wake_ };
            failure_timer_ = [NSTimer timerWithTimeInterval:seconds
                                                    repeats:NO
                                                      block:^(NSTimer*) {
                                                        if (state->target != nullptr)
                                                            state->target->deliver_failure();
                                                      }];
            [[NSRunLoop mainRunLoop] addTimer:failure_timer_ forMode:NSDefaultRunLoopMode];
        }

        // 앱에 알리고, 받지 않은 치명 실패면 사용자에게 알린다. 도는 동안 닫기와 다른 통지는 기다린다.
        void notify_failure(const runtime_failure& failure)
        {
            try
            {
                if (environment_.delegate != nullptr && environment_.delegate->on_runtime_failure(*host_, failure))
                    return;
            }
            catch (...)
            {
                log_error(u8"The runtime failure handler threw an exception.");
            }
            // 훅이 도는 동안 세션이 끝났으면 알릴 창이 없다.
            if (failure.fatal == false || stopped_)
                return;
            NSAlert* const alert { [NSAlert new] };
            alert.alertStyle = NSAlertStyleCritical;
            NSString* const title { make_ns_string(config_.title) };
            alert.messageText = title.length > 0 ? title : @"luil error";
            alert.informativeText = make_ns_string(failure.message) ?: @"An error occurred, but its description could not be read.";
            // 로그아웃·재시작·시스템 종료는 이 창을 기다리지 않는다. 종료 요청이 `request_terminate`까지 오게 한다.
            alert.window.preventsApplicationTerminationWhenModal = NO;
            [alert runModal];
        }

        // 쌓인 실패 하나를 낸다. 한 차례에 하나씩이라 사이사이 다른 이벤트가 돈다.
        void deliver_failure()
        {
            failure_timer_ = nil;
            // modal 세션 안에서 기본 모드가 돌 수도 있다. 그때 끝내면 세션을 부른 쪽이 거둔 앱으로 돌아온다. 잠시 뒤 다시 본다.
            if (stopped_ == false && [NSApp modalWindow] != nil)
            {
                request_failure_delivery(0.1);
                return;
            }
            const std::optional<runtime_failure> failure { failures_.begin() };
            if (failure.has_value() == false)
                return;
            // 훅 안에서 세션이 끝나도 종료 코드는 실패를 말한다.
            if (failure->fatal)
                exit_code_ = 1;
            notify_failure(*failure);
            const deferred_close close { failures_.end(failure->fatal) };
            if (stopped_)
                return;
            if (failure->fatal)
            {
                // 앱의 닫힘 훅(`ui_frame::close`)을 거치지 않는다. 그 동작을 받을 logic이 없을 수 있다.
                exiting_ = true;
                quit();
                return;
            }
            request_failure_delivery(0.0);
            if (close == deferred_close::exit)
                exit_application();
            else if (close != deferred_close::none)
                request_close(close == deferred_close::app);
        }

        // 닫기를 지금 하지 않는가다.
        //  - 통지가 도는 동안의 닫기는 미룬다. 훅이 쥔 host를 그 안에서 거두지 않는다. 훅이 돌아오면 다시 낸다.
        //  - worker가 멈췄으면 누가 어떤 까닭으로 닫든 앱에 먼저 알린다. 저장하지 않은 일을 지킬 마지막 자리다. 통지가 끝나면
        //    앱이 끝난다. 닫힘 훅의 동작은 받을 logic이 없어 거치지 않는다.
        [[nodiscard]] bool hold_close(const deferred_close close)
        {
            if (stopped_ || host_ == nullptr)
                return false;
            if (failures_.defer(close))
                return true;
            if (host_->faulted() == false)
                return false;
            queue_worker_failure();
            return true;
        }

        // 닫힘 훅을 거치지 않고 끝낸다 (`ui_command::application_exit`).
        void exit_application()
        {
            if (hold_close(deferred_close::exit))
                return;
            exiting_ = true;
            quit();
        }

        // 그릴 것과 다음에 깰 시각을 정리한다. 이벤트·깨우기·시계가 모두 여기로 온다.
        void pump()
        {
            if (host_ == nullptr || stopped_)
                return;
            reconcile_frame();
            process_file_dialog();
            process_focus_request();
            synchronize_text_input();
            queue_worker_failure();
            const auto time { now() };
            const auto paint = [this, time](native_surface& surface) {
                if (surface.update_deadline.has_value() && time >= *surface.update_deadline)
                    surface.dirty = true;
                // 보이지 않는 창(최소화, 다른 창이 다 가림)에는 그리지 않는다. Metal의 `nextDrawable`이 그동안 최대 1초를 막고,
                // caret 깜빡임 같은 예고가 그 막힘을 frame마다 되풀이한다. 다시 보이면 `on_occlusion_changed`가 그린다.
                //  - 접근성 계층은 그리지 않아도 맞춘다. 보조 기술과 자동화 도구는 가려진 창도 읽는다.
                if (window_visible(surface) == false || drawing_ended(surface))
                {
                    surface.update_deadline.reset();
                    if (surface.dirty)
                        update_accessibility(surface, tree_of(surface));
                    return;
                }
                if (surface.dirty && surface.renderer != nullptr)
                    static_cast<void>(render(surface));
            };
            paint(main_);
            for (std::unique_ptr<native_surface>& surface : secondary_)
                paint(*surface);
            for (std::unique_ptr<native_surface>& popup : popups_)
                paint(*popup);
            notify_text_geometry();
            report_lifecycle();
            arm_timer();
        }

        // 창이 보이는가가 바뀌었으면 앱에 알린다. 앱을 숨기거나 창이 모두 최소화·가림·내림이면 background다 (활성은 보지 않는다).
        //  - 보임이 바뀌는 알림(가림, 최소화, 앱 숨김)은 모두 `pump`로 온다.
        //  - smoke 구동은 창의 가림을 보지 않는다 (`window_visible`).
        void report_lifecycle()
        {
            // `pump`가 낸 동작이 앱을 끝냈다. 거두며 내린 창은 앱에 알리지 않는다.
            if (stopped_)
                return;
            const auto presence = [](const native_surface& surface) -> window_presence {
                return { surface.window.visible == YES, surface.window.miniaturized == YES, surface.occluded };
            };
            std::vector<window_presence> windows {};
            windows.reserve(1 + secondary_.size() + popups_.size());
            windows.push_back(presence(main_));
            for (const std::unique_ptr<native_surface>& surface : secondary_)
                windows.push_back(presence(*surface));
            for (const std::unique_ptr<native_surface>& popup : popups_)
                windows.push_back(presence(*popup));

            const bool shown { config_.smoke_test || application_shown([NSApp isHidden] == YES, windows) };
            if (const std::optional<app_lifecycle> changed { lifecycle_change(lifecycle_, shown) }; changed.has_value())
            {
                lifecycle_ = changed;
                post_lifecycle(*changed);
            }
        }

        // 다음에 깰 시각에 시계를 건다. 창마다의 그림 예고와 초점 요청의 기한 가운데 가장 이른 쪽이다.
        void arm_timer()
        {
            std::optional<std::chrono::steady_clock::time_point> wake { main_.update_deadline };
            const auto earlier = [&wake](const std::optional<std::chrono::steady_clock::time_point>& candidate) {
                if (candidate.has_value())
                    wake = wake.has_value() ? std::min(*wake, *candidate) : *candidate;
            };
            for (const std::unique_ptr<native_surface>& surface : secondary_)
                earlier(surface->update_deadline);
            for (const std::unique_ptr<native_surface>& popup : popups_)
                earlier(popup->update_deadline);
            earlier(focus_tracker_.deadline());
            if (wake == timer_deadline_)
                return;
            if (timer_ != nil)
            {
                [timer_ invalidate];
                timer_ = nil;
            }
            timer_deadline_ = wake;
            if (wake.has_value() == false)
                return;
            const double seconds { std::max(0.0, std::chrono::duration<double> { *wake - now() }.count()) };
            const std::shared_ptr<wake_state> state { wake_ };
            timer_ = [NSTimer timerWithTimeInterval:seconds
                                            repeats:NO
                                              block:^(NSTimer*) {
                                                if (state->target != nullptr)
                                                    state->target->on_timer();
                                              }];
            [[NSRunLoop mainRunLoop] addTimer:timer_ forMode:NSRunLoopCommonModes];
        }

        void execute_host_commands()
        {
            if (host_ == nullptr)
                return;
            for (const app_host::ui_command_request& request : host_->take_ui_command_requests())
            {
                if (stopped_)
                    return;
                execute_command(request.command, request.from_app);
            }
            run_waiting_app_commands();
            // 앞 명령의 모달 중에 앱이 끝났으면 남은 요청을 버린다.
            if (stopped_)
                return;
            for (const clipboard_request& request : host_->take_clipboard_requests())
                execute_clipboard(request, command_turn::now);
            for (capture_command& request : host_->take_capture_requests())
                std::visit([this](auto&& value) { dispatch(input_action { std::move(value) }, command_turn::now); }, std::move(request));
        }

        // 찍기·녹화는 실패해도 창을 끝내지 않고 알리기만 한다 (Win32와 같다).
        //  - 표면 표식으로 찍을 창을 찾는다. 빈 표식은 주 창이다. popup은 그 판을 찍는다 (Win32와 같다).
        void execute_capture(const capture_request& request)
        {
            std::u8string error {};
            try
            {
                native_surface* const target { find_any_surface(request.surface) };
                if (target == nullptr)
                    error = u8"The capture target surface is gone.";
                else
                {
                    prepared_frame prepared {};
                    prepare(*target, prepared, false);
                    if (write_capture(prepared.state, request.path, error))
                        return;
                }
            }
            catch (...)
            {
                // 앱의 요소가 그리다 던졌다. 여기서 거두지 않으면 어느 요청이 실패했는지 잃는다.
                error = u8"The capture threw an exception.";
            }
            queue_failure(make_runtime_failure(runtime_failure_kind::capture_failed, std::move(error), request.surface, request.path));
        }

        void execute_record(const record_request& request)
        {
            std::u8string path { request.path };
            std::u8string error {};
            bool done { false };
            try
            {
                native_surface* const target { find_any_surface(request.surface) };
                if (request.command == record_command::start)
                {
                    done = target != nullptr && target->recorder.start(request.path, error);
                    if (done)
                        recording_paths_[request.surface] = request.path;
                }
                else
                {
                    // 멈추는 요청에는 경로가 없다. 저장하지 못한 파일을 앱이 알게 시작할 때의 경로를 찾는다. 표면이 녹화 도중에
                    // 사라졌어도 찾을 수 있게 표면이 아니라 여기에 둔다.
                    if (const auto found { recording_paths_.find(request.surface) }; found != recording_paths_.end())
                    {
                        path = std::move(found->second);
                        recording_paths_.erase(found);
                    }
                    done = target != nullptr && target->recorder.stop(error);
                }
                if (target == nullptr)
                    error = u8"The recording target surface is gone.";
                // 녹화는 그리는 장을 모은다. 시작하면 바로 한 장을 그린다.
                else
                    target->dirty = true;
            }
            catch (...)
            {
                error = u8"The recording threw an exception.";
            }
            if (done == false)
                queue_failure(make_runtime_failure(runtime_failure_kind::capture_failed, std::move(error), request.surface, std::move(path)));
        }

        // 창 명령은 주 창의 것이다 (Win32와 같다). 닫기는 주 창의 닫힘 훅을 거친다.
        //  - 앱이 낸 닫기(`from_app`)만 훅의 frame당 한 번 빗장을 비켜 간다. 사용자 입력(트리의 단추·단축키·메뉴·접근성)은
        //    빗장을 따른다. 훅이 다시 닫기를 돌려주어도 되돌이가 빗장에서 끊긴다.
        void execute_command(const ui_command command, const bool from_app = false)
        {
            switch (command)
            {
            case ui_command::window_close:
                request_close(from_app);
                break;
            case ui_command::application_exit:
                exit_application();
                break;
            case ui_command::window_minimize:
                [main_.window miniaturize:nil];
                break;
            case ui_command::window_toggle_maximize:
                toggle_zoom(main_);
                break;
            case ui_command::window_toggle_fullscreen:
                // `set_fullscreen`을 거쳐 드나드는 중·최소화·숨김이면 버린다 (Win32 `change_fullscreen`과 같다).
                set_fullscreen((main_.window.styleMask & NSWindowStyleMaskFullScreen) == 0);
                break;
            default:
                break;
            }
        }

        // 이벤트를 input thread에 보낸다. popup 판의 사건은 판의 router가 흘린 만큼 옮겨 popup id를 단다.
        //  - popup 아닌 표면(주 창·보조 창·도킹 표면)의 누름과 휠은 popup 밖의 상호작용이다 (Win32 `input_dismisses_popups`).
        //    닫자는 메시지를 내고 누름은 그대로 간다. 닫았으면 누름에 싣는다 (`pointer_pressed_event::closed_popup`).
        void post_events(native_surface& surface, std::vector<raw_input_event> events)
        {
            if (host_ == nullptr)
                return;
            // 앱은 새 frame 없이도 터치 설정을 바꾼다. 표면마다의 router를 보내기 전에 맞춘다.
            surface.router.follow_touch_config(host_->touch_config_in_effect());
            for (raw_input_event& event : events)
            {
                bool closed_popup { false };
                if (surface.popup.has_value() == false)
                {
                    if (std::holds_alternative<pointer_pressed_event>(event))
                        closed_popup = dismiss_popups(popup_dismiss_reason::pointer_press_outside);
                    else if (std::holds_alternative<mouse_wheel_event>(event))
                        static_cast<void>(dismiss_popups(popup_dismiss_reason::wheel_scrolled));
                }
                routed_input routed { surface.router.route(std::move(event)) };
                if (routed.scroll.has_value())
                    scroll_popup(surface, *routed.scroll);
                for (raw_input_event& value : routed.events)
                {
                    label_surface(value, surface.id);
                    if (auto* const pressed { std::get_if<pointer_pressed_event>(&value) }; pressed != nullptr)
                    {
                        pressed->closed_popup = closed_popup;
                        // 조합 중의 누름은 조합을 먼저 확정한다. 확정 글이 먼저 들어가야 누름이 낸 caret 이동이 그 위에 선다.
                        commit_composition();
                    }
                    host_->post_raw_input(std::move(value));
                }
            }
        }

        [[nodiscard]] static NSPoint surface_point(const native_surface& surface, NSEvent* const event)
        {
            const NSPoint local { [surface.view convertPoint:[event locationInWindow] fromView:nil] };
            return NSMakePoint(local.x * surface.scale, local.y * surface.scale);
        }

        static void apply_modifier_flags(const NSEventModifierFlags flags, bool& control, bool& shift, bool& alt)
        {
            // macOS의 주 수정자는 Command다. Command+클릭은 Windows의 Ctrl+클릭(여럿 고르기)이다. 놓기의 수식 키도 같은 규약이다.
            control = (flags & (NSEventModifierFlagCommand | NSEventModifierFlagControl)) != 0;
            shift = (flags & NSEventModifierFlagShift) != 0;
            alt = (flags & NSEventModifierFlagOption) != 0;
        }

        static void apply_modifiers(NSEvent* const event, bool& control, bool& shift, bool& alt)
        {
            apply_modifier_flags([event modifierFlags], control, shift, alt);
        }

        [[nodiscard]] static key_input key_input_of(NSEvent* const event)
        {
            key_input input {};
            input.key_code = [event keyCode];
            const NSEventModifierFlags flags { [event modifierFlags] };
            input.command = (flags & NSEventModifierFlagCommand) != 0;
            input.control = (flags & NSEventModifierFlagControl) != 0;
            input.option = (flags & NSEventModifierFlagOption) != 0;
            input.shift = (flags & NSEventModifierFlagShift) != 0;
            input.repeat = [event isARepeat];
            NSString* const base { [event charactersIgnoringModifiers] };
            if (base.length > 0)
                input.base_character = static_cast<char32_t>([base characterAtIndex:0]);
            input.time = now();
            return input;
        }

        // 키보드를 받는 창이다. 이 앱의 키 창이 없으면 주 창이다.
        [[nodiscard]] native_surface& key_surface()
        {
            NSWindow* const key { [NSApp keyWindow] };
            for (std::unique_ptr<native_surface>& surface : secondary_)
                if (surface->window == key)
                    return *surface;
            return main_;
        }

        // 표면이 그리는 tree다. 주 창은 host가 준 tree, 보조 창·도킹 표면·popup 판은 frame의 그 tree다.
        //  - 쓰는 동안 쥐고 있도록 shared_ptr로 돌려준다.
        [[nodiscard]] std::shared_ptr<const ui_tree> tree_of(const native_surface& surface) const
        {
            if (surface.main())
                return host_ != nullptr ? host_->acquire_ui_tree() : nullptr;
            return surface.want.tree;
        }

        // tree의 caption이다. 없으면 null이다.
        [[nodiscard]] static const caption_element* caption_in(const ui_tree* const tree)
        {
            return tree != nullptr ? dynamic_cast<const caption_element*>(tree->find(ui_element_id { ui_element_kind::caption })) : nullptr;
        }

        // 그 자리에 놓으면 누가 받는가다. 놓기와 같은 탐색이다 — 커서가 "받음"을 보인 자리에서 놓기가 사라지지 않는다.
        //  - 받는 element가 없어도 파일이 실렸으면 창 전체가 받는다 (물러섬).
        [[nodiscard]] bool drop_open(const native_surface& surface, const float x, const float y)
        {
            const std::shared_ptr<const ui_tree> tree { tree_of(surface) };
            if (tree == nullptr)
                return drag_payload_.files.empty() == false;
            const drop_hit_result hit { tree->drop_hit_test(x, y, drag_payload_) };
            if (hit.blocked)
                return false;
            return drag_payload_.files.empty() == false || hit.target != nullptr;
        }

        void update_cursor(native_surface& surface, const NSPoint point)
        {
            if (host_ == nullptr)
                return;
            const float x { static_cast<float>(point.x) };
            const float y { static_cast<float>(point.y) };
            const interaction_snapshot interaction { host_->acquire_interaction() };
            ui_cursor cursor { ui_cursor::inherit };
            // popup 판의 tree는 흘린 만큼 위로 올라가 있다.
            const float scroll { surface.popup.has_value() ? surface.popup->scroll_y : 0.0f };
            const std::shared_ptr<const ui_tree> tree { tree_of(surface) };
            if (tree != nullptr)
                cursor = tree->cursor_at(x, y + scroll, interaction_for_surface(interaction, surface.id));
            if (cursor == ui_cursor::none)
            {
                if (surface.cursor_hidden == false)
                    [NSCursor setHiddenUntilMouseMoves:YES];
                surface.cursor_hidden = true;
                return;
            }
            surface.cursor_hidden = false;
            NSCursor* resolved { nil };
            if (config_.resolve_cursor != nullptr)
                resolved = (__bridge NSCursor*)call_app(u8"The cursor resolver threw an exception.", [&] { return config_.resolve_cursor(cursor); });
            [(resolved != nil ? resolved : cursor_for(cursor)) set];
        }

        void process_file_dialog()
        {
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
            // popup은 소유 창으로 쓰지 않고 그 사슬의 뿌리(주 창·보조 창)를 쓴다 (Win32와 같다). sheet가 열리면 popup은 초점을 잃어 닫힌다.
            const std::u8string owner_id { file_dialog_owner_root(*frame) };
            const native_surface* const owner { find_surface(owner_id) };
            if (owner == nullptr || owner->window == nil)
            {
                complete_file_dialog({ frame->file_dialog->id, file_dialog_status::failed, {}, u8"The owner window is no longer available." });
                return;
            }
            const std::shared_ptr<wake_state> state { wake_ };
            // 패널은 비동기다. 답은 run loop가 나중에 돌려준다 — 그 사이 앱이 끝났으면 버린다.
            run_file_dialog(owner->window, *frame->file_dialog, [state](file_dialog_result result) {
                if (state->target != nullptr)
                    state->target->complete_file_dialog(result);
            });
        }

        void process_focus_request()
        {
            const std::shared_ptr<const ui_frame> frame { host_->acquire_frame() };
            const std::chrono::steady_clock::time_point time { now() };
            const std::optional<focus_request> published { frame != nullptr ? frame->focus : std::nullopt };
            const auto ready = [this, &frame](const focus_request& request) {
                if (request.target == ui_element_id {})
                    return true;
                const ui_tree* tree { nullptr };
                if (request.surface.empty())
                    tree = frame != nullptr ? frame->tree.get() : nullptr;
                else if (const native_surface* const surface { find_surface(request.surface) }; surface != nullptr)
                    tree = surface->want.tree.get();
                else if (const native_surface* const popup { find_popup(request.surface) }; popup != nullptr)
                    tree = popup->want.tree.get();
                return tree != nullptr && focus_target_ready(*tree, request.target);
            };
            const focus_request_tracker::step step { focus_tracker_.advance(published, time, ready) };
            if (step.fulfil.has_value())
            {
                // 활성화(`focus_request::activate`)를 청했을 때만 그 창을 앞으로 세우고 키 창으로 만든다 (Win32와 같다).
                // popup 판은 `find_surface`에 잡히지 않아 활성화받지 않는다.
                //  - 최소화된 창은 되살린다. 앱이 숨긴 창(`main_hidden`과 함께 숨는 주 창·소유 창, 자리가 없는 도킹 표면)은
                //    보이게 하지 않는다.
                if (native_surface* const surface { step.fulfil->surface.empty() ? &main_ : find_surface(step.fulfil->surface) }; step.fulfil->activate && surface != nullptr && surface->window != nil)
                {
                    NSWindow* const window { surface->window };
                    const bool hidden_by_app { main_hidden_ && surface->want.independent == false };
                    const bool miniaturized { window.miniaturized && hidden_by_app == false };
                    if (miniaturized)
                        [window deminiaturize:nil];
                    if (window.keyWindow == NO && (window.visible || miniaturized))
                        [window makeKeyAndOrderFront:nil];
                }
                if (step.fulfil->target != ui_element_id {})
                    host_->post_raw_input(access_focus_event { step.fulfil->target, step.fulfil->surface, time });
            }
            if (frame != nullptr && frame->focus_report != nullptr)
                for (const focus_request_tracker::report& report : step.reports)
                {
                    const auto make = [&] { return frame->focus_report(report.id, report.outcome); };
                    if (app_message message { call_app(u8"The focus report factory threw an exception.", make) }; message.empty() == false)
                        host_->post_app_message(std::move(message));
                }
        }

        // frame이 바뀌면 창·popup·웹뷰를 거기에 맞춘다. 같은 frame이면 전역 단축키만 맞춘다.
        //  - 키 잡기 칸의 초점 변화는 interaction 발행만 바꾸고 새 frame을 내지 않는다. 그 wake에서도 건 조합을 풀거나 다시 건다
        //    (Win32 `synchronize_hotkeys`와 같다). 바뀐 것이 없으면 `hotkey_host::update`는 아무 호출도 내지 않는다.
        //  - 창을 세우고 옮기고 내리는 동안 AppKit의 알림이 이 함수를 다시 부른다. 그 부름은 미루고 다 맞춘 뒤 한 번 더 돈다
        //    (`reentry_gate`). 앱의 훅과 popup 닫힘 액션은 문 밖에서 부른다. 앱이 그 안에서 모달을 돌려도 새 frame을 계속 맞춘다.
        void reconcile_frame()
        {
            do
            {
                std::shared_ptr<const ui_frame> frame {};
                std::optional<std::vector<input_action>> dismissals {};
                const auto align = [&] {
                    frame = host_->acquire_frame();
                    dismissals = align_surfaces(frame);
                };
                if (reconcile_gate_.run(align) == false)
                    return;
                if (dismissals.has_value())
                    finish_frame(frame, std::move(*dismissals));
            } while (reconcile_gate_.take_missed() && stopped_ == false);
        }

        // 창·popup·웹뷰를 frame에 맞추고 popup 닫힘 액션을 돌려준다. 이미 맞춘 frame이면 빈 값이다.
        [[nodiscard]] std::optional<std::vector<input_action>> align_surfaces(const std::shared_ptr<const ui_frame>& frame)
        {
            const std::uint64_t frame_ticket { host_->acquired_frame_ticket() };
            if (frame == reconciled_frame_ && frame != nullptr)
            {
                // 앞서 맞추다 던졌으면 popup과 보조 창이 아직 옛 tree를 쥐고 있을 수 있다.
                if (ticketed_frame_ == frame)
                    frame_ticket_ = frame_ticket;
                apply_hotkeys(frame.get());
                return std::nullopt;
            }
            reconciled_frame_ = frame;
            // 앱이 언어를 바꿨으면 막대에 늘 보이는 메뉴 제목도 함께 바꾼다. 항목의 글은 열 때도 다시 맞춘다.
            if (menu_ != nullptr)
                menu_->refresh_texts();
            const std::span<const ui_webview> webviews { frame != nullptr ? std::span<const ui_webview> { frame->webviews } : std::span<const ui_webview> {} };
            if (main_.webviews != nullptr)
                main_.webviews->synchronize(webviews);
            reconcile_windows(frame.get());
            // 보조 창의 웹뷰는 창이 선 뒤에 맞춘다. 창이 아직 없는 앵커의 웹뷰는 서지 않는다 (popup 앵커와 같은 규칙).
            for (std::unique_ptr<native_surface>& surface : secondary_)
                if (surface->webviews != nullptr)
                    surface->webviews->synchronize(webviews);
            apply_main_visibility(frame != nullptr && frame->main_hidden);
            apply_topmost(frame.get());
            // 알림 영역 아이콘을 먼저 맞춘다. 그것에 붙은 popup이 이 frame의 항목을 앵커로 읽는다.
            apply_shell(frame.get());
            std::vector<input_action> dismissals { update_popups(frame.get()) };
            // 창과 popup이 이 frame의 tree를 쥔 뒤에 적는다. 앞서 적으면 옛 글을 새 표로 읽는다.
            frame_ticket_ = frame_ticket;
            ticketed_frame_ = frame;
            update_titlebars();
            apply_backdrops(frame.get());
            report_displays(frame.get(), false);
            return dismissals;
        }

        // 창이 선 뒤의 일이다. 앱의 훅을 부르고, frame이 청한 자리와 전체 화면을 따르고, popup 닫힘 액션을 낸다.
        void finish_frame(const std::shared_ptr<const ui_frame>& frame, std::vector<input_action> dismissals)
        {
            if (frame != nullptr && window_delegate_ != nullptr)
            {
                try
                {
                    window_delegate_->on_native_frame(*host_, *frame);
                }
                catch (...)
                {
                    log_error(u8"The native frame delegate threw an exception.");
                }
            }
            // 훅이나 창 알림 안에서 새 frame을 이미 맞췄으면 옛 frame의 청으로 되돌리지 않는다.
            if (frame != nullptr && reconciled_frame_ == frame)
                apply_placement_request(*frame);
            if (frame != nullptr && reconciled_frame_ == frame && frame->fullscreen.has_value())
                set_fullscreen(*frame->fullscreen);
            mark_all_dirty();
            for (input_action& action : dismissals)
                dispatch(std::move(action));
        }

        // 창 하나의 접근성 다리를 세운다 (accessibility-design.md의 macOS 갈래).
        //  - 누름·초점은 곧바로 입력으로, 나머지 실행(값·펼침·여럿 고르기)은 액션으로, 글 바꿈은 편집 요청으로 낸다.
        //  - 다리가 부르는 함수는 앱이 사라진 뒤에 올 수 있다 (run loop에 미룬 실행). 깨우기 상태로 살아 있는지 본다.
        void create_accessibility(native_surface& surface)
        {
            const std::shared_ptr<wake_state> state { wake_ };
            accessibility_callbacks callbacks {};
            callbacks.post_input = [state](raw_input_event event) {
                if (state->target != nullptr && state->target->host_ != nullptr)
                    state->target->host_->post_raw_input(std::move(event));
            };
            callbacks.dispatch = [state](std::vector<input_action> actions) {
                for (input_action& action : actions)
                    if (state->target != nullptr)
                        state->target->dispatch(std::move(action));
            };
            callbacks.text_target = [state](const ui_element_kind kind) -> std::optional<text_input_target> {
                if (state->target == nullptr || state->target->environment_.policy == nullptr)
                    return std::nullopt;
                return state->target->text_target_of(kind);
            };
            callbacks.text_edit = [state](text_edit_request request) {
                if (state->target != nullptr)
                    state->target->post_edit(std::move(request));
            };
            surface.accessibility = std::make_unique<accessibility_bridge>(surface.view, std::move(callbacks));
        }

        // 그린 상태를 접근성 다리에 건넨다. 바뀐 tree만 견줘 알림을 쏜다.
        void update_accessibility(native_surface& surface, const std::shared_ptr<const ui_tree>& tree)
        {
            if (surface.accessibility == nullptr || host_ == nullptr)
                return;
            accessibility_update update {};
            // popup 판은 판 하나를 덮는 겹 하나로 건넨다. 흘린 양을 다리가 함께 본다. 표면 표식은 앵커의 것이다 —
            // 판의 표식을 두 자리에 실으면 요소가 겹의 tree를 찾지 못한다 (`accessibility_update::surface`).
            update.surface = surface.popup.has_value() ? surface.popup->anchor : surface.id;
            if (surface.popup.has_value())
                update.overlays.push_back(accessibility_overlay { surface.id, tree,
                    rect_f { 0.0f, 0.0f, static_cast<float>(surface.width), static_cast<float>(surface.height) }, surface.popup->scroll_y
                });
            else
                update.tree = tree;
            update.interaction = host_->acquire_interaction();
            update.scale = surface.scale;
            surface.accessibility->update(std::move(update));
        }

        // 창 하나의 웹뷰 host를 세운다. 페이지의 메시지는 앱으로, 페이지를 눌러 옮겨 간 키보드 초점은 그 자리표의 논리 초점으로 낸다
        // (Windows의 `GotFocus`와 같은 자리).
        void create_webviews(native_surface& surface)
        {
            surface.webviews = std::make_unique<webview_host>(surface.container, surface.view, surface.id);
            surface.webviews->set_deliver([this](app_message message) {
                if (host_ != nullptr)
                    host_->post_app_message(std::move(message));
            });
            surface.webviews->set_focus_reporter([this, surface_id = surface.id](const std::u8string& id) {
                if (host_ != nullptr)
                    host_->post_raw_input(access_focus_event { ui_element_id { ui_element_kind::webview, id }, surface_id, now() });
            });
            // 웹뷰의 delegate 안에서는 그리지 않는다. 그리면서 웹뷰 목록이 바뀌면 부르는 중인 delegate가 풀린다.
            surface.webviews->set_redraw_requester([wake = wake_] {
                const std::shared_ptr<wake_state> held { wake };
                dispatch_async(dispatch_get_main_queue(), ^{
                  if (held->target != nullptr)
                      held->target->redraw();
                });
            });
        }

        // 셸 쪽 표시다: 메뉴 막대 상태 항목(알림 영역 아이콘), Dock 타일·메뉴(작업 표시줄), 전역 단축키.
        //  - 보고는 Win32와 같은 `window_delegate`의 메시지로 낸다. delegate가 그것을 구현하지 않았으면 내지 않는다.
        void create_shell_hosts()
        {
            const auto post = [this](app_message message) {
                if (host_ != nullptr && message.empty() == false)
                    host_->post_app_message(std::move(message));
            };
            const auto report = [this, post](auto make) {
                if (window_delegate_ == nullptr)
                    return;
                try
                {
                    post(make(*window_delegate_));
                }
                catch (...)
                {
                    log_error(u8"The shell report delegate threw an exception.");
                }
            };
            tray_ = std::make_unique<tray_icon_host>();
            tray_->set_dispatch([this](input_action action) { dispatch(std::move(action), command_turn::now); });
            tray_->set_report([report](const tray_report& value) { report([&value](window_delegate& delegate) { return delegate.make_tray_message(value); }); });
            tray_->set_error_log([](const std::u8string& error) { log_error(error); });
            // 상태 항목이 움직이면 거기 붙은 popup을 닫힘 계기 없이 새 자리로 옮긴다.
            tray_->set_anchor_moved([this] {
                if (std::ranges::any_of(popups_, [](const std::unique_ptr<native_surface>& popup) { return popup->popup->system.has_value(); }))
                {
                    place_popups();
                    pump();
                }
            });
            dock_ = std::make_unique<dock_host>();
            dock_->set_report([report](const taskbar_report& value) { report([&value](window_delegate& delegate) { return delegate.make_taskbar_message(value); }); });
            dock_->set_jump_list_report(
                [report](const jump_list_report& value) { report([&value](window_delegate& delegate) { return delegate.make_jump_list_message(value); }); });
            hotkeys_ = std::make_unique<hotkey_host>();
            hotkeys_->set_report([report](const hotkey_report& value) { report([&value](window_delegate& delegate) { return delegate.make_hotkey_message(value); }); });
            // 눌림은 눌린 순간의 frame에 실린 같은 id의 것을 부른다.
            hotkeys_->set_pressed([this](const std::u8string& id) {
                if (host_ == nullptr)
                    return;
                const std::shared_ptr<const ui_frame> frame { host_->acquire_frame() };
                if (frame == nullptr)
                    return;
                for (const global_hotkey& hotkey : frame->hotkeys)
                    if (hotkey.id == id && hotkey.pressed != nullptr)
                    {
                        try
                        {
                            dispatch(hotkey.pressed(), command_turn::now);
                        }
                        catch (...)
                        {
                            log_error(u8"The global hotkey action threw an exception.");
                        }
                        return;
                    }
            });
        }

        void apply_shell(const ui_frame* const frame)
        {
            if (tray_ != nullptr)
                tray_->update(frame != nullptr ? frame->tray : std::nullopt, system_.high_contrast);
            // Dock 타일은 앱마다 하나라 주 창의 요청만 읽는다. 독립 창의 `ui_window::taskbar`는 받기만 한다.
            if (dock_ != nullptr)
                dock_->update(frame != nullptr ? frame->taskbar : taskbar_request {});
            apply_hotkeys(frame);
        }

        void apply_hotkeys(const ui_frame* const frame)
        {
            if (hotkeys_ == nullptr || host_ == nullptr)
                return;
            // 키 잡기 칸이 초점을 가진 동안은 건 조합을 풀어 그 칸이 키를 받게 한다 (Win32와 같다).
            const bool key_capture { frame != nullptr && frame->hotkeys.empty() == false && host_->acquire_interaction().key_capture };
            hotkeys_->update(frame != nullptr ? std::span<const global_hotkey> { frame->hotkeys } : std::span<const global_hotkey> {}, key_capture);
        }

    public:
        // Dock 아이콘의 메뉴다 (점프 목록). 작업이 없으면 nil이다.
        [[nodiscard]] NSMenu* dock_menu() const noexcept
        {
            return dock_ != nullptr ? dock_->dock_menu() : nil;
        }

    private:
        // 창마다 배경 효과를 세우거나 거둔다 (docs/backdrop-design.md의 macOS 갈래).
        //  - 효과는 창 내용 맨 아래의 `NSVisualEffectView`(창 뒤를 섞는다)다. mica는 창 바탕 재질, mica_alt는 창 아래 바탕 재질,
        //    acrylic은 떠 있는 판(HUD) 재질이다. Skia view는 그 위에 `backdrop_background`의 알파만큼 비치게 칠한다.
        //  - 투명도 줄이기와 대비 늘리기가 켜져 있으면 세우지 않고 그 까닭을 알린다.
        //  - popup 판은 활성화되지 않는 표면이라 acrylic만 선다 (Win32와 같다). 판의 상태는 알리지 않는다 (`ui_popup::backdrop`).
        void apply_backdrops(const ui_frame* const frame)
        {
            if (frame == nullptr)
                return;
            apply_backdrop(main_, frame->backdrop);
            for (std::unique_ptr<native_surface>& surface : secondary_)
                apply_backdrop(*surface, surface->want.backdrop);
            for (std::unique_ptr<native_surface>& popup : popups_)
                apply_backdrop(*popup, popup->popup->transparent ? window_backdrop::none : popup->popup->backdrop);
        }

        // 창 내용 그릇의 바탕이다. 비치는 창(`layered`·둥근 주 창)과 popup 판은 비워 두고 Skia가 바탕을 칠한다.
        [[nodiscard]] CGColorRef content_background(const native_surface& surface) const
        {
            if (surface.popup.has_value() || (surface.main() && main_translucent()))
                return [NSColor clearColor].CGColor;
            return [NSColor windowBackgroundColor].CGColor;
        }

        // 주 창이 불투명하지 않은가다. 투명 표시(`layered`)이거나 모서리를 둥글게 자른 창이다.
        [[nodiscard]] bool main_translucent() const noexcept
        {
            return config_.presentation == window_presentation::layered || config_.corner_radius > 0.0f;
        }

        // Win32 `decide_backdrop`처럼 대비 늘리기를 투명도 줄이기보다 먼저 본다. 둘 다 켜지면 `high_contrast`를 알린다.
        void apply_backdrop(native_surface& surface, const window_backdrop requested)
        {
            if (surface.window == nil)
                return;
            backdrop_status status { backdrop_status::off };
            if (requested != window_backdrop::none)
                status = surface.popup.has_value() && requested != window_backdrop::acrylic ? backdrop_status::unsupported_presentation
                    : system_.high_contrast                                               ? backdrop_status::high_contrast
                    : system_.transparency == false                                       ? backdrop_status::transparency_disabled
                                                                                          : backdrop_status::applied;
            const bool applied { status == backdrop_status::applied };
            if (applied)
            {
                if (surface.effect == nil)
                {
                    surface.effect = [[NSVisualEffectView alloc] initWithFrame:surface.container.bounds];
                    surface.effect.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
                    surface.effect.blendingMode = NSVisualEffectBlendingModeBehindWindow;
                    // popup 판은 키 창이 되지 않는다. 창 활성을 따르면 늘 꺼진 재질이다.
                    surface.effect.state = surface.popup.has_value() ? NSVisualEffectStateActive : NSVisualEffectStateFollowsWindowActiveState;
                    [surface.container addSubview:surface.effect positioned:NSWindowBelow relativeTo:nil];
                }
                surface.effect.material = requested == window_backdrop::acrylic ? NSVisualEffectMaterialHUDWindow
                    : requested == window_backdrop::mica_alt                    ? NSVisualEffectMaterialUnderWindowBackground
                                                                                : NSVisualEffectMaterialWindowBackground;
                surface.container.layer.backgroundColor = [NSColor clearColor].CGColor;
            }
            else if (surface.effect != nil)
            {
                [surface.effect removeFromSuperview];
                surface.effect = nil;
                surface.container.layer.backgroundColor = content_background(surface);
            }
            if (surface.backdrop_applied != applied)
            {
                surface.backdrop_applied = applied;
                surface.dirty = true;
            }
            // 상태가 바뀔 때 한 번 알린다. 보조 창은 효과를 고른 적이 없으면 알리지 않는다. popup 판은 알리지 않는다.
            const backdrop_report report { requested, status, surface.id };
            if (surface.popup.has_value() || surface.reported_backdrop == report || window_delegate_ == nullptr || host_ == nullptr)
                return;
            if (surface.main() == false && surface.reported_backdrop.has_value() == false && requested == window_backdrop::none)
                return;
            surface.reported_backdrop = report;
            const auto make = [&] { return window_delegate_->make_backdrop_message(report); };
            if (app_message message { call_app(u8"The backdrop delegate threw an exception.", make) }; message.empty() == false)
                host_->post_app_message(std::move(message));
        }

        [[nodiscard]] static std::vector<display_info> current_displays()
        {
            std::vector<display_info> displays {};
            NSArray<NSScreen*>* const screens { [NSScreen screens] };
            for (NSUInteger index { 0 }; index < screens.count; ++index)
            {
                NSScreen* const screen { screens[index] };
                NSNumber* const number { screen.deviceDescription[@"NSScreenNumber"] };
                display_info display {};
                display.id = from_ns_string([NSString stringWithFormat:@"display-%u", number != nil ? number.unsignedIntValue : static_cast<unsigned>(index)]);
                display.bounds = window_bounds(screen.frame);
                display.work_area = window_bounds(screen.visibleFrame);
                display.scale = static_cast<float>(screen.backingScaleFactor);
                display.primary = index == 0;
                displays.push_back(std::move(display));
            }
            return displays;
        }

        // 조건에 맞는 보조 창·도킹 표면을 목록에서 먼저 빼고 그 뒤에 창을 없앤다 (`update_popups`의 `removed`와 같은 모양).
        //  - 키 창을 내리면 AppKit이 같은 호출 안에서 다음 창의 키 알림을 보내고 `pump`가 `secondary_`를 돈다. 목록을 지우는
        //    도중에 창을 없애면 그때 옮겨지고 남은 빈 칸을 밟는다.
        template <typename predicate>
        void remove_secondary(const predicate& gone)
        {
            std::vector<std::unique_ptr<native_surface>> removed {};
            for (auto position { secondary_.begin() }; position != secondary_.end();)
            {
                if (gone(**position))
                {
                    removed.push_back(std::move(*position));
                    position = secondary_.erase(position);
                }
                else
                    ++position;
            }
            for (std::unique_ptr<native_surface>& surface : removed)
                destroy_window(*surface);
        }

        // frame의 도킹 표면 목록에 맞춘다 (docked-surface-design.md의 macOS 갈래). 새 id는 세우고, 빠진 id는 거두고, 있는 id는
        // tree·metrics를 바꿔 들고 자리를 다시 푼다.
        //  - 자리는 `resolve_docked_bounds`가 모니터 목록으로 푼 화면 사각형이다 (이 파일 첫머리의 화면 좌표 약속). 풀리지 않으면 숨긴다.
        //  - 판은 테두리·제목 막대·Dock 항목이 없고, 눌러도 앱을 앞으로 세우지 않는다. 키보드는 앱이 활성화를 청할 때만 받는다.
        //  - 주 창을 숨겨도 남는다 (`main_hidden`과 무관하다).
        void reconcile_docked(const ui_frame* const frame)
        {
            std::vector<const ui_docked_surface*> wanted {};
            if (frame != nullptr)
                for (const ui_docked_surface& docked : frame->docked_surfaces)
                    if (docked.id.empty() == false && std::ranges::none_of(wanted, [&docked](const ui_docked_surface* const other) { return other->id == docked.id; }))
                        wanted.push_back(&docked);
            remove_secondary([&wanted](const native_surface& surface) {
                return surface.docked && std::ranges::none_of(wanted, [&surface](const ui_docked_surface* const docked) { return docked->id == surface.id; });
            });
            if (wanted.empty())
                return;
            // host의 화면 픽셀은 점 × 주 화면 배율이므로 가장자리의 논리 값(두께·길이·거리)은 주 화면 배율로 옮긴다
            // (`place_item_popup`과 같다). 앱에 알리는 모니터 목록의 배율은 그 화면의 실제 값으로 둔다.
            std::vector<display_info> displays { current_displays() };
            for (display_info& display : displays)
                display.scale = static_cast<float>(primary_scale());
            for (const ui_docked_surface* const docked : wanted)
            {
                native_surface* surface { find_surface(docked->id) };
                if (surface != nullptr && surface->docked == false)
                    continue;
                const bool created { surface == nullptr };
                if (created)
                {
                    secondary_.push_back(std::make_unique<native_surface>());
                    surface = secondary_.back().get();
                    surface->id = docked->id;
                    surface->docked = true;
                    surface->want.independent = true;
                }
                surface->want.tree = docked->tree;
                surface->want.metrics = docked->metrics;
                if (created)
                {
                    create_window(*surface, NSMakeSize(1, 1), NSMakeSize(1, 1), make_ns_string(docked->title), false);
                    create_renderer(*surface);
                    create_webviews(*surface);
                }
                if (NSString* const title { make_ns_string(docked->title) }; title != nil)
                    surface->window.title = title;
                place_docked(*surface, resolve_docked_bounds(docked->placement, displays));
                surface->dirty = true;
            }
        }

        // 도킹 표면 하나를 풀린 자리에 앉힌다. 같은 자리면 그대로 둔다.
        void place_docked(native_surface& surface, const std::optional<screen_rect> bounds)
        {
            if (bounds == surface.docked_bounds && surface.window.visible == (bounds.has_value() ? YES : NO))
                return;
            surface.docked_bounds = bounds;
            if (bounds.has_value() == false)
            {
                [surface.window orderOut:nil];
                return;
            }
            const CGFloat scale { primary_scale() };
            const NSPoint top_left { from_screen_pixels(bounds->left, bounds->top) };
            const NSSize size { std::max<CGFloat>(1, bounds->width() / scale), std::max<CGFloat>(1, bounds->height() / scale) };
            [surface.window setFrame:NSMakeRect(top_left.x, top_left.y - size.height, size.width, size.height) display:NO];
            [surface.window orderFrontRegardless];
            refresh_metrics(surface);
        }

        // 모니터 목록을 앱에 알린다 (`ui_frame::displays`). 처음 실린 frame에서 한 번, 그 뒤로는 화면 구성이 바뀔 때마다다.
        //  - id는 CoreGraphics 화면 번호다. 사각형은 이 파일 첫머리의 화면 좌표 약속을 따르고, 작업 영역은 메뉴 막대와 Dock을 뺀 곳이다.
        void report_displays(const ui_frame* const frame, const bool changed)
        {
            if (frame == nullptr || frame->displays == nullptr || host_ == nullptr || (displays_reported_ && changed == false))
                return;
            displays_reported_ = true;
            const auto make = [&] { return frame->displays(current_displays()); };
            if (app_message message { call_app(u8"The display report factory threw an exception.", make) }; message.empty() == false)
                host_->post_app_message(std::move(message));
        }

    public:
        // 화면이 붙거나 떨어졌거나, 해상도·배율·작업 영역이 바뀌었다.
        void on_screens_changed()
        {
            if (host_ == nullptr)
                return;
            const std::shared_ptr<const ui_frame> frame { host_->acquire_frame() };
            report_displays(frame.get(), true);
            report_placement(main_);
            // 도킹 표면의 자리는 모니터에 달렸다. 같은 요청으로 다시 푼다.
            reconcile_docked(frame.get());
            pump();
        }

    private:
        // frame의 보조 창 목록에 맞춘다. 새 id는 세우고, 빠진 id는 거두고, 있는 id는 tree와 훅을 바꿔 든다.
        //  - 소유 여부(`independent`)는 만들 때만 본다 (ui_window.h의 약속).
        void reconcile_windows(const ui_frame* const frame)
        {
            std::vector<const ui_window*> wanted {};
            if (frame != nullptr)
                for (const ui_window& window : frame->windows)
                    if (window.id.empty() == false && window.width > 0.0f && window.height > 0.0f)
                        wanted.push_back(&window);
            remove_secondary([&wanted](const native_surface& surface) {
                return surface.docked == false && std::ranges::none_of(wanted, [&surface](const ui_window* const window) { return window->id == surface.id; });
            });
            for (const ui_window* const window : wanted)
            {
                native_surface* surface { find_surface(window->id) };
                if (surface == nullptr)
                {
                    secondary_.push_back(std::make_unique<native_surface>());
                    surface = secondary_.back().get();
                    surface->id = window->id;
                    surface->want = *window;
                    open_window(*surface);
                }
                else
                {
                    const bool independent { surface->want.independent };
                    surface->want = *window;
                    surface->want.independent = independent;
                    if (NSString* const title { make_ns_string(window->caption.title) }; title != nil && [title isEqualToString:surface->window.title] == NO)
                        surface->window.title = title;
                    surface->window.contentMinSize = NSMakeSize(window->minimum_width, window->minimum_height);
                }
                surface->dirty = true;
            }
            reconcile_docked(frame);
        }

        // 보조 창 하나를 세운다. 자리는 저장 배치 → 화면 닻 → 주 창 기준 자리의 차례로 정한다 (ui_window.h의 약속).
        void open_window(native_surface& surface)
        {
            const ui_window& want { surface.want };
            NSSize content { want.width, want.height };
            const CGFloat scale { primary_scale() };
            std::optional<NSPoint> top_left {};
            // 주 창과 같은 규칙으로 거른다. 받지 않은 배치는 최대화까지 통째로 무시한다.
            std::optional<window_placement> saved {};
            if (want.initial_placement.has_value())
                saved = accepted_initial_placement(*want.initial_placement, static_cast<int>(std::lround(want.minimum_width * scale)),
                    static_cast<int>(std::lround(want.minimum_height * scale)), current_displays());
            if (saved.has_value())
            {
                content = NSMakeSize(saved->width / scale, saved->height / scale);
                top_left = from_screen_pixels(saved->x, saved->y);
            }
            else if (want.screen_anchor.has_value())
            {
                const NSPoint anchor { from_screen_pixels(want.screen_anchor->screen.x, want.screen_anchor->screen.y) };
                top_left = NSMakePoint(anchor.x - want.screen_anchor->client_x, anchor.y + want.screen_anchor->client_y);
            }
            else if (main_.window != nil)
            {
                const NSRect main_content { [main_.window contentRectForFrameRect:main_.window.frame] };
                top_left = NSMakePoint(NSMinX(main_content) + want.x, NSMaxY(main_content) - want.y);
            }
            create_window(surface, content, NSMakeSize(want.minimum_width, want.minimum_height), make_ns_string(want.caption.title), want.independent == false);
            if (top_left.has_value())
            {
                const NSRect content_rect { NSMakeRect(top_left->x, top_left->y - content.height, content.width, content.height) };
                const NSRect frame { [surface.window frameRectForContentRect:content_rect] };
                // 저장 배치는 사용자가 둔 자리라 다듬지 않는다.
                [surface.window setFrame:saved.has_value() ? frame : first_window_frame(surface.window, frame) display:NO];
            }
            // `zoom:`을 직접 부르지 않는다. 제목 막대가 없는 창의 확대는 host가 드는 값이라 `set_zoomed`를 거쳐야 선다.
            if (saved.has_value() && saved->maximized)
            {
                // 저장 배치의 사각형이 돌아갈 자리다. 그 사각형이 이미 화면을 채워 확대가 새로 일어나지 않아도 쥔다.
                surface.zoom_return.normal = content_placement_of(surface.window.frame, surface.window);
                set_zoomed(surface, true);
            }
            read_surface_size(surface);
            create_renderer(surface);
            create_webviews(surface);
            if (main_hidden_ == false || want.independent)
                [surface.window makeKeyAndOrderFront:nil];
            post_metrics(surface);
            report_placement(surface);
        }

        // 저장 배치 없이 처음 여는 창의 바깥 사각형이다. 청한 사각형을 작업 영역 안에 다듬는다 (`first_window_bounds`).
        //  - 창의 최소 크기(`contentMinSize`)를 쓰므로 창을 만든 뒤에 부른다.
        [[nodiscard]] static NSRect first_window_frame(NSWindow* const window, const NSRect requested)
        {
            const CGFloat scale { primary_scale() };
            const NSSize content { window.contentMinSize };
            const NSSize minimum { [window frameRectForContentRect:NSMakeRect(0, 0, content.width, content.height)].size };
            const screen_rect wanted { window_bounds(requested) };
            const screen_rect bounds { first_window_bounds(
                wanted, static_cast<int>(std::lround(minimum.width * scale)), static_cast<int>(std::lround(minimum.height * scale)), current_displays())
            };
            // 다듬을 것이 없으면 픽셀로 반올림하지 않은 사각형 그대로다.
            if (bounds == wanted)
                return requested;
            const NSPoint bottom_left { from_screen_pixels(bounds.left, bounds.bottom) };
            return NSMakeRect(bottom_left.x, bottom_left.y, bounds.width() / scale, bounds.height() / scale);
        }

        // 그 사각형이 가장 많이 걸친 화면이다. 없으면 주 화면이다.
        [[nodiscard]] static NSScreen* screen_for(const NSRect frame)
        {
            NSScreen* best { [NSScreen mainScreen] };
            CGFloat area { 0 };
            for (NSScreen* const screen in [NSScreen screens])
            {
                const NSRect overlap { NSIntersectionRect(screen.frame, frame) };
                if (const CGFloat value { overlap.size.width * overlap.size.height }; value > area)
                {
                    area = value;
                    best = screen;
                }
            }
            return best;
        }

        void destroy_window(native_surface& surface)
        {
            // 웹뷰 사건과 접근성 질문이 사라지는 창으로 가지 않게 먼저 거둔다.
            if (surface.accessibility != nullptr)
                surface.accessibility->detach();
            surface.accessibility.reset();
            if (surface.webviews != nullptr)
                surface.webviews->shutdown();
            surface.webviews.reset();
            surface.renderer.reset();
            if (surface.window == nil)
                return;
            surface.view.owner = nullptr;
            surface.view.surface = nullptr;
            surface.delegate.owner = nullptr;
            surface.delegate.surface = nullptr;
            surface.window.delegate = nil;
            [surface.window orderOut:nil];
            [surface.window close];
            surface.window = nil;
            surface.view = nil;
            surface.container = nil;
            surface.delegate = nil;
        }

        // 보이는 주 창을 앞으로 세운다 (알림 눌림, 둘째 인스턴스의 활성화). 숨은 주 창(`ui_frame::main_hidden`)은 보이게 하지 않는다.
        void bring_main_window_forward()
        {
            if (main_hidden_ == false && main_.window != nil)
            {
                [NSApp activateIgnoringOtherApps:YES];
                [main_.window makeKeyAndOrderFront:nil];
            }
        }

        // 주 창과 소유된 보조 창을 숨긴다. 사용자의 전환이 아니라 앱이 숨긴 것이다 (`on_key_window`).
        void order_out_main_windows()
        {
            hiding_main_ = true;
            [main_.window orderOut:nil];
            for (std::unique_ptr<native_surface>& surface : secondary_)
                if (surface->want.independent == false)
                    [surface->window orderOut:nil];
            hiding_main_ = false;
        }

        // 앱이 주 창을 숨기자고 했는가를 창에 옮긴다 (`ui_frame::main_hidden`). 소유된 보조 창도 함께 숨는다.
        void apply_main_visibility(const bool hidden)
        {
            if (hidden == main_hidden_ || config_.smoke_test || main_.window == nil)
                return;
            main_hidden_ = hidden;
            if (hidden)
            {
                order_out_main_windows();
                // 키 창이 사라졌으면 떠 있는 시스템 항목 판(맨 위의 것)이 키보드를 이어 받는다.
                if ([NSApp keyWindow] == nil)
                    for (auto position { popups_.rbegin() }; position != popups_.rend(); ++position)
                        if ((*position)->popup->system.has_value() && (*position)->window.visible)
                        {
                            ((LuilPopupPanel*)(*position)->window).keyable = YES;
                            [(*position)->window makeKeyWindow];
                            break;
                        }
                return;
            }
            [main_.window makeKeyAndOrderFront:nil];
            for (std::unique_ptr<native_surface>& surface : secondary_)
                if (surface->want.independent == false)
                    [surface->window orderFront:nil];
        }

        // --- popup 판 (popup-overlay-design.md의 macOS 갈래) ---
        //  - popup마다 테두리 없는 판(`LuilPopupPanel`) 하나다. 앵커 표면 창의 자식 창이라 그 위에 서고, 함께 움직이고 함께 숨는다.
        //  - 자리는 앵커 표면 내용 기준 그대로 화면에 선다 (`place_popup_on_screen`, Win32 `popup_screen_bounds`와 같은 규칙). 창 밖으로
        //    나가고, 그 화면의 작업 영역 안으로만 민다. 작업 영역보다 긴 판은 그 높이로 줄고 휠로 흘린다.
        //  - 판은 앵커 표면의 배율을 쓴다. 판의 tree는 앱이 앵커의 배율로 배치했다 (Win32와 같다).
        //  - 키 창이 되지 않고 눌러도 앱을 활성화하지 않는다. 키보드는 앵커 쪽 키 창이 받고 논리 초점이 popup으로 보낸다
        //    (popup-ime-design.md와 같은 길이다).
        //  - 예외는 부모 없이 `NSPopUpMenuWindowLevel`에 서는 시스템 항목 판이다. 이 앱에 키 창이 없을 때 처음 보이거나, 주 창이 숨어
        //    키 창이 사라질 때 떠 있으면 `keyable`을 켜고 키 창이 되어 Esc와 키보드 탐색을 받는다 (macos-window-design.md).

        // 시스템 항목 popup의 앵커 단추다. 항목이 서지 않았으면 nil이다 (그 frame에는 판을 세우지 않는다).
        [[nodiscard]] NSStatusBarButton* system_anchor_button(const popup_system_anchor& anchor) const
        {
            if (anchor.item != popup_system_item::tray || tray_ == nullptr)
                return nil;
            NSStatusItem* const item { (__bridge NSStatusItem*)tray_->native_item() };
            if (item == nil || item.button == nil || item.button.window == nil)
                return nil;
            return item.button;
        }

        [[nodiscard]] static bool same_system_item(const std::optional<popup_system_anchor>& left, const std::optional<popup_system_anchor>& right) noexcept
        {
            if (left.has_value() != right.has_value())
                return false;
            return left.has_value() == false || left->item == right->item;
        }

        // frame의 popup 목록에 판을 맞춘다. 빠진 id와 앵커·투명이 바뀐 id는 거두고, 새 id는 세우고, 있는 id는 tree와 훅을 바꿔 든다.
        //  - 앵커가 아직 없는 popup은 세우지 않는다 (`ui_popup::anchor`). 부모가 먼저인 차례로 세운다.
        //  - 거둔 popup의 앵커가 사라졌으면 그 popup에 `anchor_closed`를 묻는다. 그 동작은 돌려준다. frame을 다 맞춘 뒤에 배분한다.
        [[nodiscard]] std::vector<input_action> update_popups(const ui_frame* const frame)
        {
            std::vector<input_action> dismissals {};
            std::vector<const ui_popup*> wanted {};
            if (frame != nullptr)
            {
                std::vector<popup_placement> logical {};
                // 시스템 항목 popup은 창 사슬의 뿌리다 (주 창 자리에 세워 차례만 정한다). 그것에 붙은 하위 popup은 보통 규칙이다.
                //  - 항목이 서 있지 않은 시스템 판은 사슬에서 뺀다. 그래야 그 판에 붙은 하위 popup도 함께 거둬지고 `anchor_closed`를
                //    받는다 (Win32는 부모 popup을 거둘 때 붙은 popup도 거둔다).
                for (const ui_popup& popup : frame->popups)
                {
                    const bool standing { popup.system_anchor.has_value() == false || system_anchor_button(*popup.system_anchor) != nil };
                    logical.push_back({ popup.id, 0, 0, standing && popup.tree != nullptr && popup.width > 0.0f ? 1 : 0, popup.height > 0.0f ? 1 : 0
                        , popup.system_anchor.has_value() ? std::u8string {} : popup.anchor
                    });
                }
                std::vector<std::u8string> roots { u8"" };
                for (const std::unique_ptr<native_surface>& surface : secondary_)
                    roots.push_back(surface->id);
                for (const std::size_t index : order_popup_placements(logical, roots))
                    wanted.push_back(&frame->popups[index]);
            }
            const auto wanted_index = [&wanted](const std::u8string& id) {
                const auto found { std::ranges::find_if(wanted, [&id](const ui_popup* const popup) { return popup->id == id; }) };
                return static_cast<std::size_t>(found - wanted.begin());
            };
            std::vector<std::unique_ptr<native_surface>> removed {};
            for (auto position { popups_.begin() }; position != popups_.end();)
            {
                const std::size_t index { wanted_index((*position)->id) };
                const popup_state& alive { *(*position)->popup };
                // 시스템 항목 판은 항목이 사라지면 거둔다 (아래에서 `anchor_closed`를 묻는다).
                const bool keep { index < wanted.size() && same_system_item(wanted[index]->system_anchor, alive.system)
                    && (alive.system.has_value() ? system_anchor_button(*alive.system) != nil : wanted[index]->anchor == alive.anchor)
                    && wanted[index]->transparent == alive.transparent
                };
                if (keep)
                {
                    ++position;
                    continue;
                }
                removed.push_back(std::move(*position));
                position = popups_.erase(position);
            }
            for (const ui_popup* const want : wanted)
            {
                // 시스템 항목 판은 창이 아니라 항목에 선다. 배율은 자리를 잡을 때 항목의 화면에서 읽으므로 만들 때는 주 창 것을 빌린다.
                native_surface* const anchor { want->system_anchor.has_value() ? (system_anchor_button(*want->system_anchor) != nil ? &main_ : nullptr)
                                                                               : find_any_surface(want->anchor)
                };
                if (anchor == nullptr || (want->system_anchor.has_value() == false && anchor->window == nil))
                    continue;
                native_surface* popup { find_popup(want->id) };
                const bool created { popup == nullptr };
                if (created)
                {
                    popups_.push_back(std::make_unique<native_surface>());
                    popup = popups_.back().get();
                    popup->id = want->id;
                    popup->popup = popup_state {};
                    popup->popup->anchor = want->system_anchor.has_value() ? std::u8string {} : want->anchor;
                    popup->popup->transparent = want->transparent;
                }
                // 변·맞춤·간격은 옮기기만 한다 (같은 항목이면 판을 다시 만들지 않는다).
                popup->popup->system = want->system_anchor;
                popup_state& state { *popup->popup };
                state.x = want->x;
                state.y = want->y;
                state.width = want->width;
                state.height = want->height;
                state.shape = resolve_popup_shape_for(*frame, *want, true);
                state.style = frame->style;
                state.backdrop = want->backdrop;
                // 새 frame이 popup을 계속 실었다는 것은 앱이 상태를 유지하기로 했다는 뜻이다. 닫힘 빗장을 푼다.
                state.dismiss = want->dismiss;
                state.requested = false;
                if (want->placed == nullptr)
                    state.reported_bounds.reset();
                state.placed = want->placed;
                state.metrics.adopt(want->metrics);
                popup->want.tree = want->tree;
                popup->dirty = true;
                if (created)
                    create_popup(*popup, *anchor);
            }
            // 부모가 먼저인 차례로 둔다. 자리를 잡을 때 앵커 판의 자리가 먼저 서 있어야 한다.
            std::ranges::stable_sort(popups_, {}, [&wanted_index](const std::unique_ptr<native_surface>& popup) { return wanted_index(popup->id); });
            for (std::unique_ptr<native_surface>& gone : removed)
            {
                popup_state& state { *gone->popup };
                const bool anchor_gone { state.system.has_value() ? system_anchor_button(*state.system) == nil
                                                                  : state.anchor.empty() == false && find_any_surface(state.anchor) == nullptr
                };
                if (anchor_gone)
                    if (auto action { take_dismiss_action(state, popup_dismiss_reason::anchor_closed) }; action.has_value())
                        dismissals.push_back(std::move(*action));
            }
            // 자식 판부터 거둔다.
            for (auto position { removed.rbegin() }; position != removed.rend(); ++position)
                destroy_popup(**position);
            place_popups();
            watch_outside_presses(std::ranges::any_of(popups_, [](const std::unique_ptr<native_surface>& popup) { return popup->popup->system.has_value(); }));
            return dismissals;
        }

        // 시스템 항목 판이 떠 있는 동안 다른 앱·바탕화면의 누름을 바깥 누름으로 받는다.
        //  - 이 앱의 창 누름은 원래 길(`post_events`)이 맡는다. 전역 감시는 다른 프로세스의 사건만 받는다.
        //  - 마우스 사건의 전역 감시에는 손쉬운 사용 권한이 필요 없다.
        //  - 상태 항목 자체의 누름은 이 앱의 사건이라 여기 오지 않는다. 그 누름은 `tray_icon::activate`로 가 앱이 열고 닫는다.
        void watch_outside_presses(const bool on)
        {
            if (on == (outside_monitor_ != nil))
                return;
            if (on == false)
            {
                [NSEvent removeMonitor:outside_monitor_];
                outside_monitor_ = nil;
                return;
            }
            outside_monitor_ = [NSEvent addGlobalMonitorForEventsMatchingMask:NSEventMaskLeftMouseDown | NSEventMaskRightMouseDown | NSEventMaskOtherMouseDown
                                                                      handler:^(NSEvent*) {
                                                                          if (dismiss_popups(popup_dismiss_reason::pointer_press_outside))
                                                                              pump();
                                                                      }];
        }

        void create_popup(native_surface& popup, const native_surface& anchor)
        {
            LuilPopupPanel* const panel { [[LuilPopupPanel alloc] initWithContentRect:NSMakeRect(0, 0, 1, 1)
                                                                            styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel
                                                                              backing:NSBackingStoreBuffered
                                                                                defer:NO]
            };
            panel.releasedWhenClosed = NO;
            panel.floatingPanel = NO;
            panel.hidesOnDeactivate = NO;
            panel.becomesKeyOnlyIfNeeded = YES;
            panel.worksWhenModal = YES;
            panel.excludedFromWindowsMenu = YES;
            panel.opaque = NO;
            panel.backgroundColor = [NSColor clearColor];
            // 그림자는 판이 그린 모양(둥근 모서리)을 따른다. 투명 popup은 모양을 스스로 그리므로 그림자도 없다 (Win32와 같다).
            panel.hasShadow = popup.popup->transparent == false;
            panel.acceptsMouseMovedEvents = YES;
            panel.collectionBehavior = NSWindowCollectionBehaviorTransient | NSWindowCollectionBehaviorIgnoresCycle | NSWindowCollectionBehaviorFullScreenAuxiliary;
            panel.title = make_ns_string(popup.id) ?: @"";
            // 키 창이 될 수 있는가는 처음 보일 때 정한다 (`present_popup`).
            panel.keyable = NO;
            popup.window = panel;
            // 판이 처음 보이는 순간(가림 상태가 풀리는 때) 그린다. 그 전의 그리기는 보이지 않는 창이라 건너뛴다 (`pump`).
            popup.delegate = [LuilWindowDelegate new];
            popup.delegate.owner = this;
            popup.delegate.surface = &popup;
            panel.delegate = popup.delegate;
            popup.scale = anchor.scale;
            install_content(popup, NSMakeRect(0, 0, 1, 1));
            create_renderer(popup);
        }

        void destroy_popup(native_surface& popup)
        {
            if (popup.window != nil && popup.window.parentWindow != nil)
                [popup.window.parentWindow removeChildWindow:popup.window];
            destroy_window(popup);
        }

        void place_popups()
        {
            for (std::unique_ptr<native_surface>& popup : popups_)
                place_popup(*popup);
        }

        // 시스템 항목 판 하나를 항목의 화면 사각형 곁에 앉힌다 (core의 `place_system_popup`).
        //  - 자리는 항목이 가장 많이 걸친 화면의 작업 영역 안이고, 그림은 그 화면의 배율로 그린다. 포인터로 열었든 키보드로
        //    열었든 같은 단추 사각형을 쓴다.
        //  - 부모 창이 없다. 주 창이 숨어도 메뉴 막대 위 층(`NSPopUpMenuWindowLevel`)에 선다.
        void place_item_popup(native_surface& popup)
        {
            popup_state& state { *popup.popup };
            NSStatusBarButton* const button { system_anchor_button(*state.system) };
            if (button == nil || popup.window == nil)
                return;
            const CGFloat primary { primary_scale() };
            const screen_rect anchor { window_bounds([button.window convertRectToScreen:[button convertRect:button.bounds toView:nil]]) };
            const std::vector<display_info> displays { current_displays() };
            const std::optional<std::size_t> display { display_for_anchor(anchor, displays) };
            const screen_rect work { display.has_value() ? displays[*display].work_area : anchor };
            // host의 화면 픽셀은 점 × 주 화면 배율이다. 논리 크기는 그 배율로 화면 자리에 옮기고, 그림은 그 화면의 배율로 그린다.
            const system_popup_frame placed { place_system_popup(anchor, work, static_cast<float>(primary), state.width, state.height, *state.system) };
            popup.scale = display.has_value() && displays[*display].scale > 0.0f ? displays[*display].scale : 1.0f;
            present_popup(popup, { anchor.left, anchor.top }, { placed.x, placed.y, placed.width, placed.height }, nil);
        }

        // popup 판 하나를 앵커 기준 자리에서 화면 자리로 옮겨 앉힌다. 앵커 창이 보이지 않으면 판도 숨긴다.
        void place_popup(native_surface& popup)
        {
            popup_state& state { *popup.popup };
            if (state.system.has_value())
            {
                place_item_popup(popup);
                return;
            }
            native_surface* const anchor { find_any_surface(state.anchor) };
            if (anchor == nullptr || anchor->window == nil || popup.window == nil)
                return;
            const CGFloat primary { primary_scale() };
            // 앵커 내용의 왼쪽 위다 (화면 픽셀). 앵커가 흘려 보이는 판이면 그 안의 자리는 흘린 만큼 올라가 있다.
            const NSRect content { [anchor->window contentRectForFrameRect:anchor->window.frame] };
            screen_point origin { to_screen_pixels(NSMakePoint(NSMinX(content), NSMaxY(content))) };
            const bool anchor_popup { anchor->popup.has_value() };
            if (anchor_popup)
                origin.y -= static_cast<int>(std::lround(anchor->popup->scroll_y / anchor->scale * primary));
            const auto pixels = [primary](const float points) { return static_cast<int>(std::lround(points * primary)); };
            const int width { std::max(1, pixels(state.width)) };
            const int height { std::max(1, pixels(state.height)) };
            const int offset_x { pixels(state.x) };
            const int offset_y { pixels(state.y) };
            const NSPoint desired { from_screen_pixels(origin.x + offset_x, origin.y + offset_y) };
            NSScreen* const screen { screen_for(NSMakeRect(desired.x, desired.y - height / primary, width / primary, height / primary)) };
            const screen_rect visible { window_bounds(screen != nil ? screen.visibleFrame : content) };
            const popup_screen_frame placed { place_popup_on_screen(origin, offset_x, offset_y, width, height, { visible.left, visible.top, visible.right, visible.bottom }, anchor_popup) };
            // 판의 그림은 앵커의 배율로 그린다.
            popup.scale = anchor->scale;
            present_popup(popup, origin, placed, anchor->window);
        }

        // 판을 화면 자리(`placed`, 화면 픽셀)에 앉히고 그림 크기·흘림·모서리·보이기를 맞춘 뒤 최종 자리를 알린다.
        //  - `origin`은 앵커 기준 자리의 원점이다 (`ui_popup::placed`가 알리는 자리의 기준).
        //  - `parent`가 있으면 그 창의 자식 창으로 서고 그 창이 숨으면 숨는다. 없으면(시스템 항목 판) 메뉴 막대 위 층에 홀로 선다.
        //  - 그림 배율(`popup.scale`)은 부른 쪽이 먼저 정한다.
        void present_popup(native_surface& popup, const screen_point origin, const popup_screen_frame& placed, NSWindow* const parent)
        {
            popup_state& state { *popup.popup };
            NSWindow* const panel { popup.window };
            const CGFloat primary { primary_scale() };
            const NSPoint top_left { from_screen_pixels(placed.x, placed.y) };
            const NSRect frame { NSMakeRect(top_left.x, top_left.y - placed.height / primary, placed.width / primary, placed.height / primary) };
            if (NSEqualRects(panel.frame, frame) == NO)
                [panel setFrame:frame display:NO];

            // 보이는 높이가 내용보다 짧으면 흘린다. 보이는 높이는 화면 자리(`placed`)가 작업 영역에 맞춰 줄인 것이다.
            const popup_metrics measured { measure_popup(state.width, state.height, popup.scale, 0,
                std::max(1, static_cast<int>(std::lround(placed.height / primary * popup.scale))))
            };
            const int physical_width { static_cast<int>(measured.width) };
            const int physical_height { static_cast<int>(measured.height) };
            state.max_scroll_y = std::max(0.0f, measured.content_height - measured.height);
            state.scroll_y = std::clamp(state.scroll_y, 0.0f, state.max_scroll_y);
            if (physical_width != popup.width || physical_height != popup.height)
            {
                popup.width = physical_width;
                popup.height = physical_height;
                popup.shadow_stale = true;
                if (popup.renderer != nullptr)
                {
                    std::u8string error {};
                    if (popup.renderer->resize(popup.width, popup.height, error) == false)
                        surface_render_failed(popup, error);
                }
            }
            const CGFloat radius { state.shape.rounded() ? popup_corner_logical_radius(state.shape.corner) : 0.0 };
            if (popup.container.layer.cornerRadius != radius)
            {
                popup.container.layer.cornerRadius = radius;
                popup.container.layer.masksToBounds = radius > 0 ? YES : NO;
                popup.shadow_stale = true;
            }
            popup.router.set_areas({
                overlay_area { popup.id, { 0.0f, 0.0f, static_cast<float>(popup.width), static_cast<float>(popup.height) }, state.scroll_y,
                    state.max_scroll_y, popup.want.tree.get(), popup.scale, state.style
                }
            });

            if (parent == nil)
            {
                // 시스템 항목 판은 부모가 없다. 메뉴 막대 위 층에 서고, 처음 보일 때 이 앱에 키 창이 없으면(앱이 뒤에 있거나
                // 주 창이 숨었다) 키 창이 된다 — Esc와 키보드 탐색이 이 판으로 온다. 키 창이 있으면 원래 길대로 그 창이 받는다.
                panel.level = NSPopUpMenuWindowLevel;
                if (panel.visible == NO)
                {
                    if (state.key_checked == false && [NSApp keyWindow] == nil)
                    {
                        ((LuilPopupPanel*)panel).keyable = YES;
                        [panel makeKeyAndOrderFront:nil];
                    }
                    else
                        [panel orderFront:nil];
                }
                state.key_checked = true;
            }
            // 앵커 창의 자식 창으로 그 위에 선다. 앵커 창이 숨었으면 판도 숨긴다.
            else
            {
                panel.level = parent.level;
                if (parent.visible)
                {
                    if (panel.parentWindow != parent)
                    {
                        if (panel.parentWindow != nil)
                            [panel.parentWindow removeChildWindow:panel];
                        [parent addChildWindow:panel ordered:NSWindowAbove];
                    }
                    if (panel.visible == NO)
                        [panel orderFront:nil];
                }
                else if (panel.visible)
                    [panel orderOut:nil];
            }

            // 실제 크기·배율을 알린다 (`ui_popup::metrics`). 같은 값이면 알리지 않는다 — 항목이 옮겨 자리만 바뀐 것은 알릴 일이 아니다.
            if (host_ != nullptr)
            {
                const auto make = [&] { return state.metrics.take(measured); };
                if (app_message message { call_app(u8"The popup metrics factory threw an exception.", make) }; message.empty() == false)
                    host_->post_app_message(std::move(message));
            }
            // 작업 영역에 맞춘 최종 자리를 앵커 기준 논리 픽셀로 알린다 (`ui_popup::placed`).
            if (state.placed != nullptr && host_ != nullptr)
            {
                const rect_f bounds { (placed.x - origin.x) / static_cast<float>(primary), (placed.y - origin.y) / static_cast<float>(primary),
                    placed.width / static_cast<float>(primary), placed.height / static_cast<float>(primary)
                };
                if (state.reported_bounds != bounds)
                {
                    state.reported_bounds = bounds;
                    const auto make = [&] { return state.placed(bounds); };
                    if (app_message message { call_app(u8"The popup placement factory threw an exception.", make) }; message.empty() == false)
                        host_->post_app_message(std::move(message));
                }
            }
            popup.dirty = true;
        }

        // 판의 router가 흘리자고 했다. 흘린 판에 붙은 자식 판도 따라 옮긴다.
        void scroll_popup(native_surface& surface, const overlay_scroll& scroll)
        {
            if (surface.popup.has_value() == false || scroll.surface != surface.id || surface.popup->scroll_y == scroll.offset)
                return;
            surface.popup->scroll_y = scroll.offset;
            place_popups();
            surface.dirty = true;
        }

        [[nodiscard]] native_surface* find_surface(const std::u8string& id)
        {
            if (id.empty())
                return &main_;
            const auto found { std::ranges::find_if(secondary_, [&id](const std::unique_ptr<native_surface>& surface) { return surface->id == id; }) };
            return found != secondary_.end() ? found->get() : nullptr;
        }

        [[nodiscard]] const native_surface* find_surface(const std::u8string& id) const
        {
            return const_cast<application*>(this)->find_surface(id);
        }

        [[nodiscard]] native_surface* find_popup(const std::u8string& id)
        {
            if (id.empty())
                return nullptr;
            const auto found { std::ranges::find_if(popups_, [&id](const std::unique_ptr<native_surface>& popup) { return popup->id == id; }) };
            return found != popups_.end() ? found->get() : nullptr;
        }

        [[nodiscard]] const native_surface* find_popup(const std::u8string& id) const
        {
            return const_cast<application*>(this)->find_popup(id);
        }

        // 창(주 창·보조 창·도킹 표면)이나 popup 판이다. 창을 먼저 찾는다 (popup의 앵커 표면, 찍기·녹화·입력 대본의 대상).
        [[nodiscard]] native_surface* find_any_surface(const std::u8string& id)
        {
            if (native_surface* const surface { find_surface(id) }; surface != nullptr)
                return surface;
            return find_popup(id);
        }

        // 그 판에 닫을지 묻는다. 던지면 닫지 않는 답으로 보고 나머지 판에 이어 묻는다.
        [[nodiscard]] static std::optional<input_action> take_dismiss_action(popup_state& state, const popup_dismiss_reason reason)
        {
            return call_app(u8"The popup dismiss factory threw an exception.", [&] { return take_popup_dismiss_action(state.dismiss, state.requested, reason); });
        }

        // 닫힘 계기 하나를 popup들에 묻는다. 하나라도 닫자는 메시지를 냈으면 참이다.
        //  - 동작은 모아 두고 목록을 다 돈 뒤에 배분한다. 창 명령이 창의 알림을 부르면 그 안에서 popup 목록이 바뀔 수 있다.
        //  - Esc는 맨 위의 자식 popup 하나만 닫는다 (Android·Win32와 같다).
        //  - `system`이 거짓이면 시스템 항목 판과 그 사슬에는 묻지 않는다 (앱이 주 창을 숨긴 키 상실).
        bool dismiss_popups(const popup_dismiss_reason reason, const bool system = true)
        {
            if (reason == popup_dismiss_reason::escape_key)
                for (auto position { popups_.rbegin() }; position != popups_.rend(); ++position)
                {
                    popup_state& state { *(*position)->popup };
                    if (state.anchor.empty() || find_surface(state.anchor) != nullptr)
                        continue;
                    if (auto action { take_dismiss_action(state, reason) }; action.has_value())
                    {
                        dispatch(std::move(*action));
                        return true;
                    }
                    return false;
                }
            std::vector<input_action> dismissals {};
            for (std::unique_ptr<native_surface>& popup : popups_)
                if (system == false && system_rooted(*popup))
                    continue;
                else if (std::optional<input_action> action { take_dismiss_action(*popup->popup, reason) }; action.has_value())
                    dismissals.push_back(std::move(*action));
            for (input_action& action : dismissals)
                dispatch(std::move(action));
            return dismissals.empty() == false;
        }

        // 그 판이 시스템 항목 판이거나 그것에 (사슬로) 붙은 판인가다.
        [[nodiscard]] bool system_rooted(const native_surface& popup)
        {
            const native_surface* current { &popup };
            for (std::size_t depth { 0 }; current != nullptr && current->popup.has_value() && depth <= popups_.size(); ++depth)
            {
                if (current->popup->system.has_value())
                    return true;
                current = find_popup(current->popup->anchor);
            }
            return false;
        }

        // 그 판이 이 창에 (사슬로) 붙은 판인가다.
        //  - 시스템 항목 판과 그 사슬은 아니다. 그 판의 앵커는 쓰지 않는 빈 값이라 주 창 id(빈 값)와 같아 보이고, 주 창을 숨긴
        //    키 상실에서는 그 판이 키보드를 이어 받는다 (popup-system-anchor-design.md).
        [[nodiscard]] bool anchored_to(const native_surface& popup, const std::u8string& surface_id)
        {
            const native_surface* current { &popup };
            for (std::size_t depth { 0 }; current != nullptr && current->popup.has_value() && depth <= popups_.size(); ++depth)
            {
                if (current->popup->system.has_value())
                    return false;
                if (current->popup->anchor == surface_id)
                    return true;
                current = find_popup(current->popup->anchor);
            }
            return false;
        }

        // 초점을 가진 텍스트 칸과 그것이 사는 tree, 그 tree의 표면 세로 원점(물리 픽셀), 그 표면의 창이다.
        //  - 가로 원점은 늘 0이다. popup 판의 view 좌표도 판 원점이라 흘린 만큼의 세로 보정만 있다.
        struct text_location
        {
            std::shared_ptr<const ui_tree> tree {};
            const ui_element* element { nullptr };
            float origin_y { 0.0f };
            const native_surface* surface { nullptr };
        };

        [[nodiscard]] text_location focused_text_location() const
        {
            text_location location {};
            if (host_ == nullptr || focused_text_target().has_value() == false)
                return location;
            const interaction_snapshot interaction { host_->acquire_interaction() };
            if (interaction.focused_surface.empty())
            {
                location.tree = host_->acquire_ui_tree();
                location.surface = &main_;
            }
            else if (const native_surface* const surface { find_surface(interaction.focused_surface) }; surface != nullptr)
            {
                location.tree = surface->want.tree;
                location.surface = surface;
            }
            else if (const native_surface* const popup { find_popup(interaction.focused_surface) }; popup != nullptr)
            {
                // popup 판의 tree는 흘린 만큼 위로 올라가 있다. 후보 창은 판의 view 좌표로 선다.
                location.tree = popup->want.tree;
                location.origin_y = -popup->popup->scroll_y;
                location.surface = popup;
            }
            if (location.tree != nullptr)
                location.element = location.tree->find(interaction.focused_input);
            return location;
        }

        [[nodiscard]] text_field focused_field() const
        {
            if (host_ == nullptr)
                return {};
            const interaction_snapshot interaction { host_->acquire_interaction() };
            return { interaction.focused_surface, interaction.focused_input };
        }

        // 입력기에 보일 초점 칸의 글이다. 방금 확정해 아직 tree에 실리지 않은 글까지 든다.
        [[nodiscard]] text_input_document input_document() const
        {
            return input_document(committed_document());
        }

        [[nodiscard]] text_input_document input_document(text_input_document committed) const
        {
            const text_field field { focused_field() };
            std::optional<std::u8string_view> base {};
            if (composition_.has_value() && composition_->field == field)
                base = composition_->base.text;
            return shadow_.resolve(field, std::move(committed), now(), base);
        }

        // 확정 편집을 그림자에 적고 편집에 달 번호를 받는다. 편집을 보내기 전에 부른다. `base`는 편집이 딛고 선 글이다.
        [[nodiscard]] std::uint64_t record_edit(const text_field& field, const text_input_document& base, text_input_document document)
        {
            // 초점이 이미 옮겨 갔으면 tree에서 찾는 글은 다른 칸의 것이다.
            return shadow_.record(field, std::move(document), now(), field == focused_field() ? committed_document() : text_input_document {}, base.text);
        }

        // 조합을 거치지 않고 글자 경로로 가는 글자를 그림자에도 넣는다. 글자를 보내기 전에 부른다.
        void note_typed(const char32_t character)
        {
            if (composition_.has_value() == false && focused_text_target().has_value())
                shadow_.note_typed(focused_field(), character, committed_document(), now());
        }

        // 입력기가 보는 글이다. 조합 중이면 조합 글을 넣은 글과 그 안의 선택이다.
        //  - 텍스트 칸에 초점이 없거나 암호 칸이면 없다. 암호는 입력기에 보이지 않는다.
        [[nodiscard]] std::optional<text_input_document> visible_document() const
        {
            if (focused_text_target().has_value() == false)
                return std::nullopt;
            text_input_document document { input_document() };
            if (document.secret)
                return std::nullopt;
            if (composition_.has_value() && composition_->field == focused_field())
            {
                document = replace_text(composition_->base, composition_->begin, composition_->end, composition_->marked);
                document.anchor = composition_->begin + composition_->selected.begin;
                document.caret = composition_->begin + composition_->selected.end;
            }
            return document;
        }

        // 입력기가 바꾸라고 한 구간이다 (`replacementRange`, 입력기가 보는 글의 자리).
        //  - 구간이 없거나, 글을 넘거나, 어차피 바뀔 자리(선택)면 nullopt다. 그때는 보통의 넣기가 맡는다.
        //  - 조합 중에는 보지 않고 늘 조합 글을 바꾼다. setMarkedText의 구간은 조합 글의 처음부터, insertText의 구간은 글의
        //    처음부터 세어 뜻이 다르다. 조합 글의 일부만 바꾸라는 요청은 받지 않는다.
        [[nodiscard]] std::optional<text_span> replacement_span(const NSRange range) const
        {
            if (range.location == NSNotFound || composition_.has_value())
                return std::nullopt;
            const std::optional<text_input_document> document { visible_document() };
            if (document.has_value() == false || document->read_only)
                return std::nullopt;
            const std::optional<text_span> span { utf8_span(document->text, range.location, range.length) };
            const text_span selected { std::min(document->caret, document->anchor), std::max(document->caret, document->anchor) };
            return span != selected ? span : std::nullopt;
        }

        // 구간을 바꾼 글을 보낸다. 구간만 바꾸는 편집 명령이 없어 글 전체를 바꾼다 (Win32 TSF의 확정과 같다). 실행 취소는 한 번이다.
        //  - `base`는 바꾸기 전에 입력기가 본 글이다. 그 사이 앱이 글을 바꿨으면 앱의 글이 남는다.
        void post_replacement(const text_input_target target, const text_field& field, const text_input_document& base, const text_input_document& document)
        {
            if (drops_edit(target))
                return;
            const std::uint64_t sequence { record_edit(field, base, document) };
            send_edit(replacement_request(target, base, document, sequence));
        }

        // 그 칸으로 가는 편집을 버리는가다. 칸이 글을 답하다 던졌으면 읽기 전용인지 몰라 버린다.
        //  - 버릴 편집은 그림자에 적기 전에 가린다. 적으면 보내지 않은 글을 앱의 답이 올 글로 기다린다.
        [[nodiscard]] bool drops_edit(const text_input_target target) const
        {
            return focused_text_target() == target && committed_document().read_only;
        }

        // 버릴 편집이 아닌 것을 앱에 보내고 표를 그림자에 알린다.
        void send_edit(const text_edit_request& request)
        {
            shadow_.note_sent(request.sequence, dispatch_ticketed(make_edit_action(request)));
        }

        // 앱이 글을 바꿔 조합을 버린다. 조합 글은 어디에도 넣지 않는다.
        void discard_composition()
        {
            if (composition_.has_value() == false)
                return;
            const text_input_target target { composition_->target };
            composition_.reset();
            post_composition(text_composition_event { target, {}, 0, 0, 0, false });
            NSTextInputContext* const context { [NSTextInputContext currentInputContext] };
            [context discardMarkedText];
            // 입력기가 물어 둔 글과 자리도 낡았다. 키 이벤트가 없어 AppKit이 스스로 알지 못한다.
            [context invalidateCharacterCoordinates];
        }

        // 조합 글의 자리나 선택이 바뀌었으면 입력기에 알린다. 후보 창이 자리를 다시 물을 수 있다.
        //  - 키는 `handleEvent:`가 알림을 겸한다. 늦게 온 답으로 조합을 옮긴 때와 칸이 스크롤된 때에는 키가 없다.
        //  - 조합 글의 자리는 새 배치에서 잰다. 그래서 그린 뒤에 부른다 (`pump`).
        void notify_text_geometry()
        {
            if (composition_.has_value() == false)
            {
                notified_geometry_.reset();
                return;
            }
            const text_geometry geometry { NSMakeRange(marked_begin_utf16(), marked_length_utf16()), selected_range(), candidate_rect() };
            // 방금 선 조합은 그 키가 알렸다. 견줄 자리만 적는다.
            const std::optional<text_geometry> before { std::exchange(notified_geometry_, geometry) };
            if (before.has_value() == false)
                return;
            const bool ranges_kept { NSEqualRanges(before->marked, geometry.marked) == YES && NSEqualRanges(before->selected, geometry.selected) == YES };
            if (ranges_kept == false || NSEqualRects(before->candidate, geometry.candidate) == NO)
                [[NSTextInputContext currentInputContext] invalidateCharacterCoordinates];
        }

        // 조합을 끝내고 확정 글을 칸에 넣는다. 조합이 대신하던 구간(시작할 때의 선택)을 확정 글로 바꾼다.
        void finish_composition(const std::u8string& committed)
        {
            if (composition_.has_value() == false)
                return;
            const composition_state state { std::move(*composition_) };
            composition_.reset();
            post_composition(text_composition_event { state.target, {}, 0, 0, 0, false });
            if (state.replaces == false)
            {
                post_insert(state.target, state.field, state.base, { state.begin, state.end }, committed);
                return;
            }
            if (const std::u8string_view text { fitting_text(state.base, committed) }; text.empty() == false)
                post_replacement(state.target, state.field, state.base, replace_text(state.base, state.begin, state.end, text));
        }

        // 글을 앱의 선택에 넣는다. `base`는 입력기가 본 글이고 `span`은 넣은 글이 대신할 그 안의 구간이다.
        //  - 한 줄 칸에는 첫 줄만 넣는다 (`fitting_text`).
        //  - 암호 칸의 글은 그림자에 들지 않는다. 입력기가 그 칸에 서지 않는다.
        void post_insert(const text_input_target target, const text_field& field, const text_input_document& base, const text_span span, const std::u8string& text)
        {
            text_edit_request request {};
            request.target = target;
            request.command = text::text_edit_command::insert;
            request.text = fitting_text(base, text);
            if (request.text.empty() || drops_edit(target))
                return;
            if (base.secret == false)
                request.sequence = record_edit(field, base, replace_text(base, span.begin, span.end, request.text));
            send_edit(request);
        }

        // 요소 종류가 받는 편집의 대상이다. 앱의 policy가 던지면 텍스트 칸이 아닌 것으로 본다.
        [[nodiscard]] std::optional<text_input_target> text_target_of(const ui_element_kind kind) const
        {
            return call_app(u8"The text target policy threw an exception.", [&] { return environment_.policy->text_target_of(kind); });
        }

        // 편집을 옮긴 앱의 동작이다. policy가 던지면 `failure`를 진단으로 남기고 그 편집은 버려진다
        // (`interaction_policy::make_text_edit_action`의 약속).
        [[nodiscard]] input_action make_edit_action(const text_edit_request& request, const char8_t* const failure = u8"The text edit policy threw an exception.") const
        {
            if (environment_.policy == nullptr)
                return {};
            return call_app(failure, [&] { return environment_.policy->make_text_edit_action(request); });
        }

        // 앱 UI 명령을 언제 실행하는가다.
        enum class command_turn
        {
            // 지금 일이 끝난 뒤 run loop의 다음 차례다 (`defer_app_command`).
            next,
            // 그 자리다.
            now,
        };

        // 액션을 배분한다.
        //  - 표면과 popup 닫힘이 낸 앱 UI 명령은 미룬다. 앱은 명령 안에서 모달을 돌려도 되고(`execute_app_ui_command`의 약속), 그 run
        //    loop가 새 frame을 맞추면 부른 표면이나 돌고 있는 목록이 사라진다.
        //  - 주 창의 닫기, 메뉴 막대 항목, 전역 단축키, host의 큐에서 꺼낸 요청은 `now`로 부른다. 부른 표면이 없다
        //    (multi-window-design.md의 "앱 UI 명령의 차례").
        void dispatch(input_action action, const command_turn turn = command_turn::next)
        {
            if (host_ == nullptr)
                return;
            if (auto* const message { std::get_if<app_message>(&action) }; message != nullptr && message->empty() == false)
                host_->post_app_message(std::move(*message));
            else if (const auto* const command { std::get_if<ui_command>(&action) }; command != nullptr)
                execute_command(*command);
            else if (auto* const command { std::get_if<app_ui_command>(&action) }; command != nullptr)
            {
                if (turn == command_turn::next)
                    defer_app_command(std::move(*command));
                else
                    run_app_command(*command);
            }
            else if (const auto* const copy { std::get_if<clipboard_copy_request>(&action) }; copy != nullptr)
                execute_clipboard(*copy, turn);
            else if (const auto* const paste { std::get_if<clipboard_paste_request>(&action) }; paste != nullptr)
                execute_clipboard(*paste, turn);
            else if (auto* const files { std::get_if<clipboard_files_copy_request>(&action) }; files != nullptr)
                execute_clipboard(std::move(*files), turn);
            else if (const auto* const read { std::get_if<clipboard_files_paste_request>(&action) }; read != nullptr)
                execute_clipboard(*read, turn);
            else if (const auto* const haptic { std::get_if<haptic_request>(&action) }; haptic != nullptr)
                host_->perform_haptic(haptic->feedback);
            else if (const auto* const shot { std::get_if<capture_request>(&action) }; shot != nullptr)
                execute_capture(*shot);
            else if (const auto* const record { std::get_if<record_request>(&action) }; record != nullptr)
                execute_record(*record);
        }

        // `dispatch`와 같고, 앱 메시지면 그 표를 돌려준다. 앱 메시지가 아니거나 inbox가 받지 않았으면 0이다.
        [[nodiscard]] std::uint64_t dispatch_ticketed(input_action action, const command_turn turn = command_turn::next)
        {
            if (auto* const message { std::get_if<app_message>(&action) }; host_ != nullptr && message != nullptr && message->empty() == false)
                return host_->post_app_message_ticketed(std::move(*message));
            dispatch(std::move(action), turn);
            return 0;
        }

        // 명령마다 거둔다. 새면 함께 꺼낸 나머지 명령을 잃는다.
        //  - 앞 명령의 모달 중에 앱이 끝났으면 부르지 않는다.
        void run_app_command(const app_ui_command& command)
        {
            if (host_ == nullptr || environment_.delegate == nullptr || stopped_)
                return;
            call_app(u8"The app UI command delegate threw an exception.", [&] { environment_.delegate->execute_app_ui_command(*host_, command); });
        }

        // host의 큐에 넣지 않는다. popup 닫힘은 한 번 낸 뒤 다시 묻지 않으므로, 상한에 걸려 버려지면 popup이 닫히지 않는다.
        void defer_app_command(app_ui_command command)
        {
            if (environment_.delegate == nullptr || stopped_)
                return;
            deferred_app_commands_.push_back(std::move(command));
            static_cast<void>(request_wake(wake_));
        }

        // 미뤄 둔 명령을 먼저, 이어서 host의 큐를 비운다. 명령 안의 모달이 다시 들어올 수 있어 목록을 옮겨 놓고 돈다.
        void run_waiting_app_commands()
        {
            for (const app_ui_command& command : std::exchange(deferred_app_commands_, {}))
                run_app_command(command);
            for (const app_ui_command& command : host_->take_app_ui_commands())
                run_app_command(command);
        }

        // 클립보드 요청이다 (macos/macos_clipboard.h). 텍스트 칸의 붙여넣기는 그 칸의 insert 편집으로 보낸다.
        //  - 넣은 뒤의 번호를 기억한다. 번호가 그대로면 클립보드의 임자가 이 앱이다 (`clipboard_change::owned`).
        //  - 앱에 줄 답은 앱의 inbox가 가득 차도 잃지 않는 길로 보낸다.
        void execute_clipboard(const clipboard_request& request, const command_turn turn)
        {
            if (const auto* const files { std::get_if<clipboard_files_copy_request>(&request) }; files != nullptr)
            {
                if (write_clipboard_files(*files))
                    note_clipboard_written();
                return;
            }
            if (const auto* const read { std::get_if<clipboard_files_paste_request>(&request) }; read != nullptr)
            {
                if (environment_.delegate == nullptr || host_ == nullptr)
                    return;
                const auto make = [&] { return environment_.delegate->make_file_clipboard_message(read_clipboard_files(read->tag)); };
                if (app_message message { call_app(u8"The file clipboard delegate threw an exception.", make) }; message.empty() == false)
                    host_->post_app_message_holding(std::move(message), {});
                return;
            }
            if (const auto* const read { std::get_if<clipboard_data_paste_request>(&request) }; read != nullptr)
            {
                if (environment_.delegate == nullptr || host_ == nullptr)
                    return;
                const auto make = [&] { return environment_.delegate->make_clipboard_data_message(read_clipboard_data(read->tag, read->max_units)); };
                if (app_message message { call_app(u8"The clipboard data delegate threw an exception.", make) }; message.empty() == false)
                    host_->post_app_message_holding(std::move(message), {});
                return;
            }
            if (const auto* const copy { std::get_if<clipboard_copy_request>(&request) }; copy != nullptr)
            {
                NSPasteboard* const board { [NSPasteboard generalPasteboard] };
                if (NSString* const text { make_ns_string(copy->text) }; text != nil)
            {
                [board clearContents];
                if ([board setString:text forType:NSPasteboardTypeString])
                {
                    note_clipboard_written();
                    if (const auto edit { complete_text_copy(*copy, true) }; edit)
                        post_clipboard_edit(edit->target, make_edit_action(*edit, u8"The cut policy threw an exception."), turn);
                }
            }
                return;
            }
            if (const auto* const data { std::get_if<clipboard_data_copy_request>(&request) }; data != nullptr)
            {
                std::u8string error {};
                if (write_clipboard_data(*data, error))
                    note_clipboard_written();
                else if (error.empty() == false)
                    log_error(error);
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
                log_error(u8"The text edit policy threw an exception.");
                return;
            }
            // 한 줄 칸은 첫 줄만 넣고 그 길이를 잰다. UTF-8로 옮기기 전에 판정한다.
            NSString* const copied { [[NSPasteboard generalPasteboard] stringForType:NSPasteboardTypeString] };
            NSString* source { copied };
            if (paste->multiline == false)
            {
                const std::size_t units { single_line_paste_units<unichar>(copied.length, [copied](unichar* const buffer, const std::size_t begin, const std::size_t count) {
                    [copied getCharacters:buffer range:NSMakeRange(begin, count)];
                })
                };

                if (units < copied.length)
                    source = [copied substringToIndex:units];
            }
            if (source.length > max_units)
            {
                reject_paste({ paste->target, paste->multiline, source.length, max_units });
                return;
            }
            std::u8string text { from_ns_string(source) };
            if (text.empty())
                return;
            text_edit_request edit {};
            edit.target = paste->target;
            edit.command = text::text_edit_command::insert;
            edit.text = std::move(text);
            post_clipboard_edit(edit.target, make_edit_action(edit), turn);
        }

        // 클립보드 요청으로 지은 번호 없는 편집을 보낸다. 그 답을 앱의 변경으로 읽지 않게 그림자에 알린다.
        void post_clipboard_edit(const text_input_target target, input_action action, const command_turn turn)
        {
            const std::uint64_t ticket { dispatch_ticketed(std::move(action), turn) };
            if (focused_text_target() == target)
                shadow_.note_unnumbered(focused_field(), ticket);
        }

        // 상한을 넘은 붙여넣기다. 일부만 넣지 않는다. 넣지 않은 까닭은 앱이 알린다.
        void reject_paste(const clipboard_paste_rejection& rejection)
        {
            if (environment_.delegate == nullptr)
                return;
            try
            {
                if (app_message message { environment_.delegate->make_paste_rejected_message(rejection) }; message.empty() == false)
                    host_->post_app_message_holding(std::move(message), {});
            }
            catch (...)
            {
                log_error(u8"The clipboard paste delegate threw an exception.");
            }
        }

        void note_clipboard_written()
        {
            owned_clipboard_sequence_ = clipboard_sequence();
            check_clipboard();
        }

    public:
        // 클립보드가 바뀌었으면 앱에 알린다 (`clipboard_change`). macOS에는 바뀜 알림이 없어 번호(`changeCount`)를 견준다.
        //  - 이 앱이 넣은 뒤, 앱이 앞으로 올 때, 앞에 있는 동안 반 초마다 본다. 뒤에 있는 동안은 다른 앱만 넣을 수 있고, 앞으로
        //    오면 바로 본다.
        void check_clipboard()
        {
            if (host_ == nullptr || environment_.delegate == nullptr || stopped_)
                return;
            const std::uint32_t sequence { clipboard_sequence() };
            if (reported_clipboard_sequence_ == sequence)
                return;
            reported_clipboard_sequence_ = sequence;
            const clipboard_change change { owned_clipboard_sequence_ == sequence, sequence, clipboard_has_files(), clipboard_has_image() };
            const auto make = [&] { return environment_.delegate->make_clipboard_changed_message(change); };
            if (app_message message { call_app(u8"The clipboard change delegate threw an exception.", make) }; message.empty() == false)
                host_->post_app_message(std::move(message));
        }

    private:

        // frame의 웹뷰마다 자리표의 자리를 웹뷰에 앉히고, 아래층이 비울 구멍을 낸다 (Win32 `apply_webviews`와 같은 규칙).
        //  - 가림은 자리표의 가운데와 안쪽 네 모서리 hit test다.
        //  - 초점이 자리표에 **닿는 순간** 키보드 초점을 페이지로 넘긴다.
        [[nodiscard]] std::span<const pixel_rect> apply_webviews(native_surface& surface, const ui_tree* const tree, const interaction_snapshot& interaction)
        {
            surface.webview_holes.clear();
            if (surface.webviews == nullptr || reconciled_frame_ == nullptr)
                return surface.webview_holes;
            const ui_element_id focused { interaction_for_surface(interaction, surface.id).focused };
            for (const ui_webview& want : reconciled_frame_->webviews)
            {
                if (want.anchor != surface.id || want.id.empty())
                    continue;
                const ui_element_id placeholder_id { ui_element_kind::webview, want.id };
                const auto* const placeholder { tree != nullptr ? dynamic_cast<const webview_element*>(tree->find(placeholder_id)) : nullptr };
                const std::optional<rect_f> visible { placeholder != nullptr ? tree->visible_bounds(*placeholder) : std::nullopt };
                const float tree_scale { placeholder != nullptr ? placeholder->scale() : surface.scale };
                // 가림은 이 tree만 본다. popup은 따로 선 판이라 웹뷰를 가리지 않는다 (판이 웹뷰 창 위에 선다).
                const webview_layout layout {
                    plan_webview_layout(visible, surface.width, surface.height, tree != nullptr && webview_placeholder_occluded(*tree, placeholder, visible), tree_scale, want.layer),
                };
                // 다른 배율로 배치된 tree(화면을 옮긴 직후)의 자리는 주지 않는다. 새 배율의 tree가 오면 크기와 배율을 함께 준다.
                const bool arranged_for_surface { std::abs(tree_scale - surface.scale) < 0.001f };
                // 넷째 값은 자리표가 접근 tree에 섰는가다. modal 뒤의 페이지를 화면 읽기에서 감춘다. 자리표가 없는 웹뷰는 읽힌다.
                if (arranged_for_surface || placeholder == nullptr)
                    surface.webviews->apply_layout(want.id, layout, surface.scale, placeholder == nullptr || tree->access_contains(placeholder_id));
                if (surface.last_webview_focus != placeholder_id && focused == placeholder_id)
                    static_cast<void>(surface.webviews->move_focus_in(want.id));
                if (layout.punch_hole() && surface.webviews->opens_hole(want.id))
                    surface.webview_holes.push_back(pixel_rect { layout.x, layout.y, layout.width, layout.height });
            }
            [surface.container luilHideFromAccessibility:surface.webviews->inaccessible_views()];
            surface.last_webview_focus = focused;
            return surface.webview_holes;
        }

        // 한 표면을 그릴 상태다. `state`가 가리키는 tree·popup 층·글꼴을 함께 쥔다.
        struct prepared_frame
        {
            frame_state state {};
            std::shared_ptr<const ui_frame> frame {};
            std::shared_ptr<const ui_tree> tree {};
            sk_sp<SkTypeface> code {};
        };

        // 그리기와 남기기가 같은 상태를 짓는다. 웹뷰의 자리 맞춤과 구멍은 화면 그리기에서만 한다 (`with_webviews`).
        void prepare(native_surface& surface, prepared_frame& prepared, const bool with_webviews)
        {
            frame_state& state { prepared.state };
            state.width = surface.width;
            state.height = surface.height;
            state.dpi_scale = surface.scale;
            state.reduce_motion = system_.reduce_motion;

            prepared.frame = host_->acquire_frame();
            const ui_frame* const frame { prepared.frame.get() };
            const interaction_snapshot interaction { host_->acquire_interaction() };
            state.interaction = interaction_for_surface(interaction, surface.id);
            // 보조 창·popup 판은 frame의 그 tree를, 주 창은 host가 준 tree를 그린다.
            prepared.tree = tree_of(surface);
            state.tree = prepared.tree.get();
            // 창 상태다. caption이 확대 글리프를 고른다 (Win32 `caption_surface::prepare_frame`).
            state.maximized = is_zoomed(surface);
            state.fullscreen = surface.window != nil && (surface.window.styleMask & NSWindowStyleMaskFullScreen) != 0;
            if (state.fullscreen)
                state.maximized = false;
            // 직접 그린 caption은 키 창이 아니면 흐리다. 바뀌는 때는 `on_key_window`가 다시 그린다.
            //  - popup 판과 도킹 표면은 활성화되지 않는 창이라 기본값(활성 모양)을 둔다.
            if (surface.popup.has_value() == false && surface.docked == false && surface.window != nil)
                state.window_active = surface.window.isKeyWindow == YES;
            // popup 판이다 (Win32 `popup_surface::prepare_frame`). 직각 판은 표면이 1px 선을 긋고, 흘린 만큼 tree를 올려 그린다.
            if (surface.popup.has_value())
            {
                state.popup = true;
                state.border = surface.popup->shape.line;
                state.transparent = surface.popup->transparent;
                state.origin_y = -static_cast<int>(std::lround(surface.popup->scroll_y));
            }
            // 투명 표시의 주 창은 바탕을 비운다. 그린 알파대로 뒤가 비친다.
            else if (surface.main() && config_.presentation == window_presentation::layered)
                state.transparent = true;
            if (with_webviews)
                state.holes = apply_webviews(surface, prepared.tree.get(), interaction);
            const appearance_settings appearance { frame != nullptr ? frame->appearance : appearance_settings {} };
            state.theme = resolve_color_theme(appearance.theme, system_.high_contrast, system_.prefers_light);
            state.high_contrast = system_.contrast_colors;
            state.accent_id = appearance.accent_id;
            state.style = frame != nullptr ? frame->style.get() : nullptr;
            state.inspector = frame != nullptr && surface.main() ? &frame->inspector : nullptr;
            state.backdrop = surface.backdrop_applied;
            set_single_line_break(frame_style(state).text.line_break);

            const font_settings fonts { frame != nullptr ? frame->fonts : font_settings {} };
            set_configured_fonts(fonts.ui_family, fonts.code_family);
            prepared.code = configured_code_typeface();
            state.code_typeface = prepared.code.get();
            state.fonts = &font_resolver_;
        }

        // 둥근 popup 판의 테두리다. 시스템이 긋는 테두리가 없어 판 그릇 layer의 1px 선을 팔레트의 `tooltip_border`로 긋는다
        // (Win32의 DWM 테두리 색과 같은 값). 직각 판은 표면의 선이 경계라 긋지 않는다.
        void apply_popup_border(native_surface& surface, const frame_state& state)
        {
            if (surface.popup.has_value() == false || surface.container == nil)
                return;
            popup_state& popup { *surface.popup };
            const std::optional<ui_color> color { popup.shape.system_border ? std::optional<ui_color> { frame_palette(state).tooltip_border } : std::nullopt };
            if (popup.border_color == color
                && popup.border_scale == surface.scale)
                return;
            popup.border_color = color;
            popup.border_scale = surface.scale;
            CALayer* const layer { surface.container.layer };
            if (color.has_value() == false)
            {
                layer.borderWidth = 0;
                return;
            }
            const auto channel = [value = *color](const int shift) { return static_cast<CGFloat>((value >> shift) & 0xFFu) / 255.0; };
            layer.borderColor = [NSColor colorWithSRGBRed:channel(16) green:channel(8) blue:channel(0) alpha:channel(24)].CGColor;
            layer.borderWidth = 1.0 / std::max(1.0f, surface.scale);
        }

        // 주 창을 그리지 못했다. 앱이 끝날 때까지 다시 그리지 않는다. 다른 표면은 계속 그려 본다.
        [[nodiscard]] static bool drawing_ended(const native_surface& surface) noexcept
        {
            return surface.main() && surface.render_failing;
        }

        [[nodiscard]] bool render(native_surface& surface)
        {
            // 그림의 시각과 다음 기한은 그리기를 시작한 때에서 잰다. 그린 뒤에 재면 연속 애니메이션의 간격에 그리는 시간이 더해진다.
            // 그리기가 간격보다 길면 기한이 이미 지나 있어 시계가 곧바로 울린다.
            const std::chrono::steady_clock::time_point started { now() };
            prepared_frame prepared {};
            prepare(surface, prepared, true);
            prepared.state.now = started;
            update_accessibility(surface, prepared.tree);
            const frame_state& state { prepared.state };
            const std::shared_ptr<const ui_tree>& tree { prepared.tree };
            apply_popup_border(surface, state);

            std::u8string error {};
            const bool drawn { surface.renderer->render(state, error) };
            // 그리는 도중이다. 앱에 알리고 끝내는 일은 다음 차례가 한다.
            if (drawn == false)
                surface_render_failed(surface, error);
            else
            {
                surface.render_failing = false;
                if (error.empty() == false)
                    log_error(error);
            }
            report_renderer(surface);
            // 녹화 중이면 같은 상태를 한 장 더 태워 모은다.
            if (drawn && surface.recorder.recording())
                surface.recorder.collect(state);
            // 비치는 창의 그림자는 그린 알파의 모양이다. 크기나 모양이 바뀐 뒤 처음 그린 장으로 다시 잰다.
            if (drawn && surface.shadow_stale && surface.window != nil && surface.window.opaque == NO)
            {
                surface.shadow_stale = false;
                [surface.window invalidateShadow];
            }
            surface.dirty = false;

            // 시간이 흘러야 바뀌는 그림(애니메이션·tooltip 지연·caret 깜빡임)의 다음 시각이다.
            const update_context update { .now = started, .reduce_motion = system_.reduce_motion };
            surface.update_deadline = tree != nullptr ? tree->next_update(update, state.interaction) : std::nullopt;
            if (surface.update_deadline.has_value() && *surface.update_deadline <= started)
                surface.update_deadline = started + continuous_repaint_interval;
            return drawn;
        }

        [[nodiscard]] static std::vector<char32_t> decode_utf8(const std::u8string_view text)
        {
            std::vector<char32_t> characters {};
            std::size_t offset { 0 };
            while (offset < text.size())
            {
                const text::utf8_decoded decoded { text::utf8_decode(text, offset) };
                characters.push_back(decoded.codepoint);
                offset += std::max<std::size_t>(1, decoded.length);
            }
            return characters;
        }

        application_config config_;
        application_environment environment_;
        std::shared_ptr<wake_state> wake_ { std::make_shared<wake_state>() };
        std::unique_ptr<app_host> host_ {};
        native_surface main_ {};
        // 보조 창들이다. 주소가 변하지 않게 따로 잡는다 (view와 delegate가 그 주소를 쥔다).
        std::vector<std::unique_ptr<native_surface>> secondary_ {};
        // popup 판들이다. 부모가 먼저인 차례다.
        std::vector<std::unique_ptr<native_surface>> popups_ {};
        // 시스템 항목 판이 떠 있는 동안 다른 앱의 누름을 받는 전역 감시다 (`watch_outside_presses`).
        id outside_monitor_ { nil };
        // 앱이 주 창을 숨기는 동안이다. 그 키 상실은 시스템 항목 판을 닫는 활성 전환이 아니다.
        bool hiding_main_ { false };
        LuilApplicationDelegate* application_delegate_ { nil };
        NSTimer* timer_ { nil };
        std::optional<std::chrono::steady_clock::time_point> timer_deadline_ {};
        std::shared_ptr<const ui_frame> reconciled_frame_ {};
        reentry_gate reconcile_gate_ {};
        // 창과 popup이 tree까지 쥔 frame과, 그 frame을 짓기 전에 처리한 앱 메시지의 표다 (`handled_ticket`).
        std::shared_ptr<const ui_frame> ticketed_frame_ {};
        std::uint64_t frame_ticket_ { 0 };
        file_dialog_gate file_dialog_gate_ {};
        // 표면이 낸 앱 UI 명령이다. 다음 깨우기 때 실행한다 (`defer_app_command`).
        std::vector<app_ui_command> deferred_app_commands_ {};
        // 지금 들어와 있는 OS 끌기의 내용이다 (들어올 때 한 번 읽는다).
        drag_payload drag_payload_ {};
        // 지금의 끌기를 input thread가 아는가다. 앱의 판정이 던지면 내려 다음 끌기까지 묻지 않는다.
        bool drag_active_ { false };
        notification_queue notification_events_ {};
        std::unique_ptr<app_menu> menu_ {};
        std::unique_ptr<tray_icon_host> tray_ {};
        std::unique_ptr<dock_host> dock_ {};
        std::unique_ptr<hotkey_host> hotkeys_ {};
        // 이 앱이 마지막으로 넣은 클립보드 번호와 마지막으로 알린 번호다.
        std::optional<std::uint32_t> owned_clipboard_sequence_ {};
        std::optional<std::uint32_t> reported_clipboard_sequence_ {};
        NSTimer* clipboard_timer_ { nil };
        // 쌓인 실행 중 실패와 그것을 낼 시계다 (`queue_failure`). 치명적인 실패로 끝나면 `run`이 1을 돌려준다.
        runtime_failure_queue failures_ {};
        NSTimer* failure_timer_ { nil };
        int exit_code_ { 0 };
        // 녹화를 시작한 표면과 그 파일 경로다. 멈추다 실패하면 앱에 알린다.
        std::map<std::u8string, std::u8string> recording_paths_ {};
        // 앱 delegate가 Windows의 창 delegate도 구현했으면 그것이다. 플랫폼 중립 밖의 훅(파일 놓기의 물러섬 등)을 그리로 부른다.
        window_delegate* window_delegate_ { nullptr };
        focus_request_tracker focus_tracker_ {};
        registry_font_resolver font_resolver_ {};
        system_appearance system_ {};
        system_appearance_observer appearance_observer_ {};
        std::optional<composition_state> composition_ {};
        committed_shadow shadow_ {};
        // 초점 칸의 글을 묻는 자리다. 칸이 던졌을 때의 답을 정한다.
        mutable focused_text focused_text_ {};
        // `interpretKeyEvents:`가 도는 동안의 키와 그 창이다. 입력기가 먹었는지(`key_handled_`)를 함께 본다.
        std::optional<key_input> current_key_ {};
        native_surface* key_surface_ { nullptr };
        bool key_handled_ { false };
        // 암호 칸의 글자와 보안 입력이다.
        secret_keyboard secret_keyboard_ {};
        // 앱에 마지막으로 알린 수명 주기다 (`report_lifecycle`).
        std::optional<app_lifecycle> lifecycle_ {};
        // 입력기에 마지막으로 알린 조합 글의 자리다 (`notify_text_geometry`). 구간은 UTF-16, 사각형은 화면 좌표다.
        struct text_geometry
        {
            NSRange marked {};
            NSRange selected {};
            NSRect candidate {};
        };
        std::optional<text_geometry> notified_geometry_ {};
        // 답을 기다리는 Command·Control 조합과 되넘기는 중인 키다 (`key_equivalent`).
        std::map<std::uint64_t, NSEvent*> held_keys_ {};
        std::uint64_t last_key_ticket_ { 0 };
        NSEvent* replayed_key_ { nil };
        // 주 창 배치다. 마지막으로 옮긴 요청의 revision, 마지막 보통 상태의 사각형, 전체 화면에 들기 전의 확대 여부다.
        std::uint64_t applied_placement_revision_ { 0 };
        std::optional<window_placement> normal_placement_ {};
        bool zoomed_before_fullscreen_ { false };
        // 전체 화면 안에서 받은 배치 요청의 창 사각형과 확대 여부다. 다 나온 뒤 그 자리로 옮긴다.
        std::optional<NSRect> pending_exit_frame_ {};
        bool pending_exit_zoomed_ { false };
        bool fullscreen_transition_ { false };
        bool displays_reported_ { false };
        bool zooming_in_ { false };
        bool main_hidden_ { false };
        // 주 창이 보여 처음 자리를 알렸는가다. 그 전의 이동·크기 변경(가운데 놓기, 저장 배치, 앱이 고친 창)은 알리지 않는다.
        bool placement_ready_ { false };
        // 저장 배치가 전체 화면이었다. 창이 보인 뒤에 들어간다.
        bool initial_fullscreen_ { false };
        // 제목 막대 단추의 글리프 그림과 그 서체다 (글리프·크기마다 한 번).
        std::map<std::pair<char32_t, int>, NSImage*> glyph_images_ {};
        sk_sp<SkTypeface> codicon_ {};
        // 마지막으로 옮긴 주 창의 층이다 (`ui_frame::topmost`). 주 창을 만들 때 `config_.topmost`로 채운다 (`apply_main_look`).
        bool applied_topmost_ { false };
        bool stopped_ { false };
        bool quitting_ { false };
        // `quit`이 정리를 마쳤다. 프로세스를 지금 끝내도 잃는 것이 없다 (`request_terminate`).
        bool closed_ { false };
        bool exiting_ { false };
    };

    int run_application(const application_config& config, const application_environment& environment)
    {
        // Skia의 첫 사용보다 앞이어야 한다 (skia_setup.h). 이 줄보다 앞에 아무것도 두지 않는다.
        prepare_skia();
        @autoreleasepool
        {
            if ([NSThread isMainThread] == NO)
            {
                log_error(u8"run_application must be called on the main thread.");
                return 1;
            }
            application app { config, environment };
            return app.run();
        }
    }

    void* system_cursor(const ui_cursor cursor) noexcept
    {
        return (__bridge void*)cursor_for(cursor);
    }

    std::vector<std::u8string> command_line_arguments(const int argc, const char* const* const argv)
    {
        std::vector<std::u8string> arguments {};
        for (int index { 0 }; index < argc; ++index)
            if (argv[index] != nullptr)
                arguments.push_back(widen(argv[index]));
        return arguments;
    }
}

namespace {
    // 입력기가 넘긴 글이다. `NSAttributedString`이면 그 글만 꺼낸다.
    [[nodiscard]] NSString* plain_string_of(id const value)
    {
        return [value isKindOfClass:[NSAttributedString class]] ? [(NSAttributedString*)value string] : (NSString*)value;
    }

    [[nodiscard]] std::u8string utf8_of(id const value)
    {
        return luil::macos::from_ns_string(plain_string_of(value));
    }
}

// 메뉴의 단축키면 메뉴에, 키보드가 웹뷰에 있을 때의 닫기면 앱에 넘기고 YES다. 창마다 내용보다 먼저 부른다.
static BOOL luil_perform_menu_key(NSWindow* window, NSEvent* event)
{
    id const delegate { window.delegate };
    if ([event type] != NSEventTypeKeyDown || [delegate isKindOfClass:[LuilWindowDelegate class]] == NO)
        return NO;
    luil::macos::application* const owner { ((LuilWindowDelegate*)delegate).owner };
    luil::macos::native_surface* const surface { ((LuilWindowDelegate*)delegate).surface };
    return owner != nullptr && surface != nullptr && owner->menu_key(*surface, event) ? YES : NO;
}

@implementation LuilDockPanel

- (BOOL)performKeyEquivalent:(NSEvent*)event
{
    return luil_perform_menu_key(self, event) || [super performKeyEquivalent:event];
}

- (BOOL)canBecomeKeyWindow
{
    return YES;
}

@end

@implementation LuilWindow {
    CGFloat _simulatedScale;
}

- (BOOL)performKeyEquivalent:(NSEvent*)event
{
    return luil_perform_menu_key(self, event) || [super performKeyEquivalent:event];
}

- (CGFloat)backingScaleFactor
{
    return _simulatedScale > 0 ? _simulatedScale : [super backingScaleFactor];
}

- (void)luilSimulateBackingScale:(CGFloat)scale
{
    const CGFloat previous { self.backingScaleFactor };
    _simulatedScale = scale > 0 ? scale : 0;
    if (previous == self.backingScaleFactor)
        return;
    [[NSNotificationCenter defaultCenter] postNotificationName:NSWindowDidChangeBackingPropertiesNotification
                                                        object:self
                                                      userInfo:@{ NSBackingPropertyOldScaleFactorKey : @(previous) }];
}

// 제목 막대가 없는 창도 키보드를 받고 주 창이 된다. `NSWindow`의 기본은 제목 막대(또는 크기 조절 막대)가 있는 창만 참이다.
- (BOOL)canBecomeKeyWindow
{
    return YES;
}

- (BOOL)canBecomeMainWindow
{
    return YES;
}

@end

@implementation LuilPopupPanel

- (BOOL)performKeyEquivalent:(NSEvent*)event
{
    return luil_perform_menu_key(self, event) || [super performKeyEquivalent:event];
}

- (BOOL)canBecomeKeyWindow
{
    return self.keyable;
}

- (BOOL)canBecomeMainWindow
{
    return NO;
}

@end

@implementation LuilTitlebarTarget

- (void)press:(NSButton*)sender
{
    if (self.owner != nullptr && self.surface != nullptr && sender.identifier != nil)
        self.owner->titlebar_pressed(*self.surface, luil::macos::from_ns_string(sender.identifier));
}

@end

// 단추 번호 2가 가운데, 3·4가 뒤로·앞으로다 (Windows의 X1·X2와 같은 단추).
static luil::pointer_button luil_other_mouse_button(NSEvent* event) noexcept
{
    switch ([event buttonNumber])
    {
    case 2:
        return luil::pointer_button::middle;
    case 3:
        return luil::pointer_button::back;
    case 4:
        return luil::pointer_button::forward;
    default:
        return luil::pointer_button::none;
    }
}

@implementation LuilView {
    BOOL secondaryPress;
}

- (BOOL)isFlipped
{
    return YES;
}

- (BOOL)acceptsFirstResponder
{
    return YES;
}

- (BOOL)acceptsFirstMouse:(NSEvent*)event
{
    static_cast<void>(event);
    return YES;
}

// 레이어 내용(`layer.contents`)은 렌더러가 직접 채운다. `updateLayer` 길로 두고 그 몸통을 비워 두는 것은 view가 그 내용을
// 다시 칠하지 않게 하려는 것이다.
- (BOOL)wantsUpdateLayer
{
    return YES;
}

// 아래층 웹뷰의 구멍 자리는 이 view를 지나 그 아래의 웹뷰로 간다.
- (NSView*)hitTest:(NSPoint)point
{
    if (self.owner != nullptr && self.surface != nullptr && self.superview != nil && self.owner->passes_through(*self.surface, [self convertPoint:point fromView:self.superview]))
        return nil;
    return [super hitTest:point];
}

// 일부러 비워 둔다 (위 `wantsUpdateLayer` 참고). 빈 메서드라고 지우지 않는다.
- (void)updateLayer
{
}

// --- OS 끌어 놓기 ---

- (NSPoint)luilDragPoint:(id<NSDraggingInfo>)info
{
    const NSPoint local { [self convertPoint:[info draggingLocation] fromView:nil] };
    const CGFloat scale { self.window.backingScaleFactor > 0 ? self.window.backingScaleFactor : 1.0 };
    return NSMakePoint(local.x * scale, local.y * scale);
}

- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)info
{
    if (self.owner == nullptr || self.surface == nullptr)
        return NSDragOperationNone;
    NSPasteboard* const board { [info draggingPasteboard] };
    std::vector<std::u8string> files {};
    NSArray<NSURL*>* const urls { [board readObjectsForClasses:@[ [NSURL class] ] options:@{ NSPasteboardURLReadingFileURLsOnlyKey : @YES }] };
    for (NSURL* const url in urls)
        if (url.fileURL && url.path != nil)
            files.push_back(luil::macos::from_ns_string(url.path));
    std::vector<std::u8string> types {};
    for (NSPasteboardType const type in board.types)
        types.push_back(luil::macos::from_ns_string(type));
    std::vector<std::u8string> formats { luil::macos::drag_formats_of(types, files.empty() == false) };
    // 받는 쪽이 놓기를 복사로 본다 (Win32와 같다). 원본은 끄는 쪽이 지우지 않는다.
    return self.owner->drag_entered(*self.surface, [self luilDragPoint:info], std::move(files), std::move(formats)) ? NSDragOperationCopy : NSDragOperationNone;
}

- (NSDragOperation)draggingUpdated:(id<NSDraggingInfo>)info
{
    if (self.owner == nullptr || self.surface == nullptr)
        return NSDragOperationNone;
    return self.owner->drag_moved(*self.surface, [self luilDragPoint:info]) ? NSDragOperationCopy : NSDragOperationNone;
}

- (void)draggingExited:(id<NSDraggingInfo>)info
{
    static_cast<void>(info);
    if (self.owner != nullptr && self.surface != nullptr)
        self.owner->drag_left(*self.surface);
}

- (BOOL)prepareForDragOperation:(id<NSDraggingInfo>)info
{
    static_cast<void>(info);
    return self.owner != nullptr && self.surface != nullptr;
}

- (BOOL)performDragOperation:(id<NSDraggingInfo>)info
{
    if (self.owner == nullptr || self.surface == nullptr)
        return NO;
    return self.owner->drag_dropped(*self.surface, [self luilDragPoint:info], [info draggingPasteboard]) ? YES : NO;
}

// 놓기가 끝나지 않고 끝났다 (Esc, 창 밖에서 놓음). 떠남은 `draggingExited:`가 이미 알렸다.
- (void)draggingEnded:(id<NSDraggingInfo>)info
{
    static_cast<void>(info);
}

- (void)mouseMoved:(NSEvent*)event
{
    if (self.owner != nullptr && self.surface != nullptr)
        self.owner->mouse_moved(*self.surface, event);
}

- (void)mouseDragged:(NSEvent*)event
{
    [self mouseMoved:event];
}

- (void)rightMouseDragged:(NSEvent*)event
{
    [self mouseMoved:event];
}

// 가운데(와 그 밖의) 단추를 누른 채 움직이면 AppKit은 `mouseMoved:` 대신 이것만 보낸다.
//  - 이동이 와야 가운데 누름의 끌기 문턱 취소와 hover·커서가 Win32 `WM_MOUSEMOVE`처럼 맞는다. 단추 번호로 거르지 않는다.
- (void)otherMouseDragged:(NSEvent*)event
{
    [self mouseMoved:event];
}

- (void)mouseDown:(NSEvent*)event
{
    if (self.owner == nullptr || self.surface == nullptr)
        return;
    // 웹뷰가 쥐고 있던 키보드 초점을 되찾는다.
    if (self.window.firstResponder != self)
        [self.window makeFirstResponder:self];
    // Control+클릭은 macOS의 오른쪽 클릭이다.
    const bool secondary { ([event modifierFlags] & NSEventModifierFlagControl) != 0 };
    self.owner->mouse_button(*self.surface, event, secondary ? luil::pointer_button::right : luil::pointer_button::left, true);
    secondaryPress = secondary;
}

- (void)mouseUp:(NSEvent*)event
{
    if (self.owner != nullptr && self.surface != nullptr)
        self.owner->mouse_button(*self.surface, event, secondaryPress ? luil::pointer_button::right : luil::pointer_button::left, false);
    secondaryPress = NO;
}

- (void)rightMouseDown:(NSEvent*)event
{
    if (self.window.firstResponder != self)
        [self.window makeFirstResponder:self];
    if (self.owner != nullptr && self.surface != nullptr)
        self.owner->mouse_button(*self.surface, event, luil::pointer_button::right, true);
}

- (void)rightMouseUp:(NSEvent*)event
{
    if (self.owner != nullptr && self.surface != nullptr)
        self.owner->mouse_button(*self.surface, event, luil::pointer_button::right, false);
}

- (void)otherMouseDown:(NSEvent*)event
{
    const luil::pointer_button button { luil_other_mouse_button(event) };
    if (self.owner != nullptr && self.surface != nullptr && button != luil::pointer_button::none)
        self.owner->mouse_button(*self.surface, event, button, true);
}

- (void)otherMouseUp:(NSEvent*)event
{
    const luil::pointer_button button { luil_other_mouse_button(event) };
    if (self.owner != nullptr && self.surface != nullptr && button != luil::pointer_button::none)
        self.owner->mouse_button(*self.surface, event, button, false);
}

- (void)mouseExited:(NSEvent*)event
{
    static_cast<void>(event);
    if (self.owner != nullptr && self.surface != nullptr)
        self.owner->mouse_exited(*self.surface);
}

- (void)scrollWheel:(NSEvent*)event
{
    if (self.owner != nullptr && self.surface != nullptr)
        self.owner->scroll_wheel(*self.surface, event);
}

- (void)keyDown:(NSEvent*)event
{
    // 되넘긴 조합을 아무도 갖지 않아 돌아온 것이다. tree는 이미 보았다.
    if (self.owner != nullptr && self.surface != nullptr && self.owner->replaying(event) == false)
        self.owner->key_down(*self.surface, event, self);
}

// Command·Control 조합은 메뉴보다 먼저 view가 받아 tree에 보낸다. 메뉴의 단축키는 창이 이보다 먼저 가져갔다 (`luil_perform_menu_key`).
// tree와 앱이 갖지 않은 조합은 답이 온 뒤 시스템에 되넘긴다 (`application::key_equivalent`).
- (BOOL)performKeyEquivalent:(NSEvent*)event
{
    if (self.owner == nullptr || self.surface == nullptr || [self.window firstResponder] != self || self.owner->replaying(event))
        return NO;
    if (([event modifierFlags] & (NSEventModifierFlagCommand | NSEventModifierFlagControl)) == 0)
        return NO;
    return self.owner->key_equivalent(*self.surface, event) ? YES : NO;
}

- (void)doCommandBySelector:(SEL)selector
{
    static_cast<void>(selector);
    if (self.owner != nullptr)
        self.owner->do_command();
}

- (void)luilSnapshot:(NSString*)path
{
    if (self.owner != nullptr)
        self.owner->snapshot(path);
}

// 개발용 입력 대본의 `capture`·`record`다. 앱 액션과 같은 길(`dispatch`)로 낸다.
- (void)luilCapture:(NSString*)path
{
    if (self.owner != nullptr && self.surface != nullptr)
        self.owner->script_capture(luil::macos::from_ns_string(path), self.surface->id);
}

- (void)luilRecord:(NSString*)path
{
    if (self.owner != nullptr && self.surface != nullptr)
        self.owner->script_record(luil::macos::from_ns_string(path), self.surface->id);
}

// --- 접근성: 요소는 다리가 세운다. view 자신은 접근 요소가 아니다 (`isAccessibilityElement`는 기본값 NO). ---

// 이 view의 접근성 다리다. 앱이나 표면이 떨어졌으면 null이다.
- (luil::macos::accessibility_bridge*)luilBridge
{
    return self.owner != nullptr && self.surface != nullptr ? self.surface->accessibility.get() : nullptr;
}

- (NSArray*)accessibilityChildren
{
    luil::macos::accessibility_bridge* const bridge { [self luilBridge] };
    return bridge != nullptr ? bridge->children() : @[];
}

- (id)accessibilityHitTest:(NSPoint)point
{
    luil::macos::accessibility_bridge* const bridge { [self luilBridge] };
    id const hit { bridge != nullptr ? bridge->hit_test(point) : nil };
    return hit != nil ? hit : [super accessibilityHitTest:point];
}

- (id)accessibilityFocusedUIElement
{
    luil::macos::accessibility_bridge* const bridge { [self luilBridge] };
    id const focused { bridge != nullptr ? bridge->focused_element() : nil };
    return focused != nil ? focused : [super accessibilityFocusedUIElement];
}

- (NSView*)luilViewForSurface:(NSString*)surface
{
    return self.owner != nullptr ? self.owner->view_of(luil::macos::from_ns_string(surface)) : nil;
}

- (void)luilSnapshot:(NSString*)path surface:(NSString*)surface
{
    if (self.owner != nullptr)
        self.owner->snapshot_surface(luil::macos::from_ns_string(surface), path);
}

// 편집 메뉴의 표준 selector다 (`install_menu`).
- (void)undo:(id)sender
{
    static_cast<void>(sender);
    if (self.owner != nullptr)
        self.owner->menu_edit(luil::key_code::key_z, false);
}

- (void)redo:(id)sender
{
    static_cast<void>(sender);
    if (self.owner != nullptr)
        self.owner->menu_edit(luil::key_code::key_z, true);
}

- (void)cut:(id)sender
{
    static_cast<void>(sender);
    if (self.owner != nullptr)
        self.owner->menu_edit(luil::key_code::key_x, false);
}

- (void)copy:(id)sender
{
    static_cast<void>(sender);
    if (self.owner != nullptr)
        self.owner->menu_edit(luil::key_code::key_c, false);
}

- (void)paste:(id)sender
{
    static_cast<void>(sender);
    if (self.owner != nullptr)
        self.owner->menu_edit(luil::key_code::key_v, false);
}

- (void)selectAll:(id)sender
{
    static_cast<void>(sender);
    if (self.owner != nullptr)
        self.owner->menu_edit(luil::key_code::key_a, false);
}

// --- NSTextInputClient ---

- (void)insertText:(id)string replacementRange:(NSRange)replacementRange
{
    if (self.owner != nullptr && self.surface != nullptr)
        self.owner->insert_text(*self.surface, utf8_of(string), replacementRange);
}

- (void)setMarkedText:(id)string selectedRange:(NSRange)selectedRange replacementRange:(NSRange)replacementRange
{
    if (self.owner == nullptr)
        return;
    // 선택(UTF-16 자리)을 조합 글의 UTF-8 byte 자리로 옮긴다. 서로게이트 짝 가운데면 그 글자 앞으로 간다.
    const std::u8string marked { luil::macos::from_ns_string(plain_string_of(string)) };
    const luil::macos::text_span selected { luil::macos::ax_utf8_offset(marked, selectedRange.location),
        luil::macos::ax_utf8_offset(marked, selectedRange.location + selectedRange.length)
    };
    self.owner->set_marked_text(marked, selected, replacementRange);
}

- (void)unmarkText
{
    if (self.owner != nullptr)
        self.owner->commit_composition();
}

- (NSRange)selectedRange
{
    return self.owner != nullptr ? self.owner->selected_range() : NSMakeRange(NSNotFound, 0);
}

- (NSRange)markedRange
{
    if (self.owner == nullptr || self.owner->has_marked_text() == false)
        return NSMakeRange(NSNotFound, 0);
    return NSMakeRange(self.owner->marked_begin_utf16(), self.owner->marked_length_utf16());
}

- (BOOL)hasMarkedText
{
    return self.owner != nullptr && self.owner->has_marked_text();
}

- (NSAttributedString*)attributedSubstringForProposedRange:(NSRange)range actualRange:(NSRangePointer)actualRange
{
    return self.owner != nullptr ? self.owner->text_in_range(range, actualRange) : nil;
}

- (NSArray<NSAttributedStringKey>*)validAttributesForMarkedText
{
    return @[];
}

- (NSRect)firstRectForCharacterRange:(NSRange)range actualRange:(NSRangePointer)actualRange
{
    static_cast<void>(range);
    static_cast<void>(actualRange);
    return self.owner != nullptr ? self.owner->candidate_rect() : NSZeroRect;
}

- (NSUInteger)characterIndexForPoint:(NSPoint)point
{
    static_cast<void>(point);
    return NSNotFound;
}

@end

@implementation LuilWindowDelegate

- (BOOL)windowShouldClose:(NSWindow*)sender
{
    static_cast<void>(sender);
    if (self.owner != nullptr && self.surface != nullptr)
        self.owner->request_window_close(*self.surface);
    return NO;
}

- (void)windowDidResize:(NSNotification*)notification
{
    static_cast<void>(notification);
    if (self.owner != nullptr && self.surface != nullptr)
        self.owner->on_resized(*self.surface);
}

- (void)windowWillStartLiveResize:(NSNotification*)notification
{
    static_cast<void>(notification);
    if (self.owner != nullptr && self.surface != nullptr)
        self.owner->on_live_resize(*self.surface, true);
}

- (void)windowDidEndLiveResize:(NSNotification*)notification
{
    static_cast<void>(notification);
    if (self.owner != nullptr && self.surface != nullptr)
        self.owner->on_live_resize(*self.surface, false);
}

- (void)windowDidChangeBackingProperties:(NSNotification*)notification
{
    static_cast<void>(notification);
    if (self.owner != nullptr && self.surface != nullptr)
        self.owner->on_resized(*self.surface);
}

- (void)windowDidChangeOcclusionState:(NSNotification*)notification
{
    static_cast<void>(notification);
    if (self.owner != nullptr && self.surface != nullptr)
        self.owner->on_occlusion_changed(*self.surface);
}

- (void)windowDidMove:(NSNotification*)notification
{
    static_cast<void>(notification);
    if (self.owner != nullptr && self.surface != nullptr)
        self.owner->on_moved(*self.surface);
}

- (void)windowWillEnterFullScreen:(NSNotification*)notification
{
    static_cast<void>(notification);
    if (self.owner != nullptr && self.surface != nullptr)
        self.owner->on_fullscreen_transition(*self.surface, true, false);
}

- (void)windowDidEnterFullScreen:(NSNotification*)notification
{
    static_cast<void>(notification);
    if (self.owner != nullptr && self.surface != nullptr)
        self.owner->on_fullscreen_transition(*self.surface, true, true);
}

- (void)windowWillExitFullScreen:(NSNotification*)notification
{
    static_cast<void>(notification);
    if (self.owner != nullptr && self.surface != nullptr)
        self.owner->on_fullscreen_transition(*self.surface, false, false);
}

- (void)windowDidExitFullScreen:(NSNotification*)notification
{
    static_cast<void>(notification);
    if (self.owner != nullptr && self.surface != nullptr)
        self.owner->on_fullscreen_transition(*self.surface, false, true);
}

- (void)windowDidFailToEnterFullScreen:(NSWindow*)window
{
    static_cast<void>(window);
    if (self.owner != nullptr && self.surface != nullptr)
        self.owner->on_fullscreen_transition(*self.surface, true, true);
}

- (void)windowDidFailToExitFullScreen:(NSWindow*)window
{
    static_cast<void>(window);
    if (self.owner != nullptr && self.surface != nullptr)
        self.owner->on_fullscreen_transition(*self.surface, false, true);
}

- (BOOL)windowShouldZoom:(NSWindow*)window toFrame:(NSRect)frame
{
    static_cast<void>(window);
    static_cast<void>(frame);
    if (self.owner != nullptr && self.surface != nullptr)
        self.owner->on_will_zoom(*self.surface);
    return YES;
}

- (void)windowDidMiniaturize:(NSNotification*)notification
{
    static_cast<void>(notification);
    if (self.owner != nullptr && self.surface != nullptr)
        self.owner->on_miniaturized(*self.surface);
}

- (void)windowDidDeminiaturize:(NSNotification*)notification
{
    static_cast<void>(notification);
    if (self.owner != nullptr && self.surface != nullptr)
        self.owner->on_deminiaturized(*self.surface);
}

- (void)windowDidBecomeKey:(NSNotification*)notification
{
    static_cast<void>(notification);
    if (self.owner != nullptr && self.surface != nullptr)
        self.owner->on_key_window(*self.surface, true);
}

- (void)windowDidResignKey:(NSNotification*)notification
{
    static_cast<void>(notification);
    if (self.owner != nullptr && self.surface != nullptr)
        self.owner->on_key_window(*self.surface, false);
}

@end

// 관찰은 `applicationDidFinishLaunching:`에서 걸고 앱 객체가 사라질 때(`~application`) 거둔다. 보통의 종료는 `[NSApp stop:]`이라
// `applicationWillTerminate:`가 오지 않는다. 세션 종료는 AppKit이 프로세스를 끝내 `~application`이 돌지 않으므로 거기서 거둔다.
// 걸었는가를 따로 드는 것은 smoke test가 run loop를 돌리지 않아 걸지 않은 채 끝나기 때문이다 (걸지 않은 KVO를 빼면 예외가 난다).
@implementation LuilApplicationDelegate {
    BOOL _observing;
}

- (void)applicationDidFinishLaunching:(NSNotification*)notification
{
    static_cast<void>(notification);
    [NSApp addObserver:self forKeyPath:@"effectiveAppearance" options:0 context:nullptr];
    NSNotificationCenter* const workspace { [[NSWorkspace sharedWorkspace] notificationCenter] };
    [workspace addObserver:self selector:@selector(systemSettingsChanged:) name:NSWorkspaceAccessibilityDisplayOptionsDidChangeNotification object:nil];
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(systemSettingsChanged:) name:NSSystemColorsDidChangeNotification object:nil];
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(screensChanged:) name:NSApplicationDidChangeScreenParametersNotification object:nil];
    _observing = YES;
}

- (void)luilStopObserving
{
    if (_observing)
    {
        [NSApp removeObserver:self forKeyPath:@"effectiveAppearance"];
        [[[NSWorkspace sharedWorkspace] notificationCenter] removeObserver:self];
        [[NSNotificationCenter defaultCenter] removeObserver:self];
        _observing = NO;
    }
    self.owner = nullptr;
}

- (void)applicationWillTerminate:(NSNotification*)notification
{
    static_cast<void>(notification);
    [self luilStopObserving];
}

- (void)applicationDidBecomeActive:(NSNotification*)notification
{
    static_cast<void>(notification);
    if (self.owner != nullptr)
        self.owner->on_active(true);
}

- (void)applicationDidResignActive:(NSNotification*)notification
{
    static_cast<void>(notification);
    if (self.owner != nullptr)
        self.owner->on_active(false);
}

- (void)applicationDidHide:(NSNotification*)notification
{
    static_cast<void>(notification);
    if (self.owner != nullptr)
        self.owner->on_visibility_changed();
}

- (void)applicationDidUnhide:(NSNotification*)notification
{
    static_cast<void>(notification);
    if (self.owner != nullptr)
        self.owner->on_unhidden();
}

- (void)luilCloseKeyWindow:(id)sender
{
    static_cast<void>(sender);
    if (self.owner != nullptr)
        self.owner->close_key_window();
}

- (void)luilMinimizeKeyWindow:(id)sender
{
    static_cast<void>(sender);
    if (self.owner != nullptr)
        self.owner->minimize_key_window();
}

- (void)luilZoomKeyWindow:(id)sender
{
    static_cast<void>(sender);
    if (self.owner != nullptr)
        self.owner->zoom_key_window();
}

- (BOOL)validateMenuItem:(NSMenuItem*)item
{
    if (item.action == @selector(luilCloseKeyWindow:))
        return self.owner != nullptr && self.owner->can_close_key_window();
    if (item.action == @selector(luilMinimizeKeyWindow:))
        return self.owner != nullptr && self.owner->can_minimize_key_window();
    if (item.action == @selector(luilZoomKeyWindow:))
        return self.owner != nullptr && self.owner->can_zoom_key_window();
    return YES;
}

- (void)observeValueForKeyPath:(NSString*)keyPath ofObject:(id)object change:(NSDictionary<NSKeyValueChangeKey, id>*)change context:(void*)context
{
    static_cast<void>(keyPath);
    static_cast<void>(object);
    static_cast<void>(change);
    static_cast<void>(context);
    if (self.owner != nullptr)
        self.owner->on_appearance_changed();
}

// 윈도우 메뉴와 앱 메뉴의 고지 항목의 target이다. 앱 modal 패널이 떠 있어도 명령을 받는다 (`NSMenuItem.target`의 약속).
- (BOOL)worksWhenModal
{
    return YES;
}

- (void)luilShowNotices:(id)sender
{
    static_cast<void>(sender);
    // 글 파일이라 기본 편집기가 연다.
    if (NSURL* const notices { [[NSBundle mainBundle] URLForResource:@"third_party_notices" withExtension:@"txt"] }; notices != nil)
        [[NSWorkspace sharedWorkspace] openURL:notices];
}

- (NSMenu*)applicationDockMenu:(NSApplication*)sender
{
    static_cast<void>(sender);
    return self.owner != nullptr ? self.owner->dock_menu() : nil;
}

- (void)screensChanged:(NSNotification*)notification
{
    static_cast<void>(notification);
    if (self.owner != nullptr)
        self.owner->on_screens_changed();
}

- (void)systemSettingsChanged:(NSNotification*)notification
{
    static_cast<void>(notification);
    if (self.owner != nullptr)
        self.owner->on_appearance_changed();
}

// Command+Q와 Dock의 종료는 주 창의 닫기와 같은 길이다. 끝은 앱이 정한다. 세션 종료는 훅 없이 끝낸다 (`request_terminate`).
//  - 보통의 종료는 끝내는 경우도 취소로 답한다. 종료는 `quit`의 `[NSApp stop:]`이 맡아 `run_application`이 돌아온다.
//  - 세션 종료는 정리를 마치고 지금 끝내라고 답한다. 취소로 답하면 로그아웃·재시작·시스템 종료가 그만둬진다.
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication*)sender
{
    static_cast<void>(sender);
    if (self.owner != nullptr && self.owner->request_terminate())
        return NSTerminateNow;
    return NSTerminateCancel;
}

@end

#include "win32/application_window.h"

#include "host/font_registry.h"
#include "luil/ui/draw_primitives.h"
#include "luil/ui/font_scale.h"
#include "luil/ui/ui_platform.h"
#include "win32/notification_win32.h"
#include "win32/skia_renderer.h"

#include <dwmapi.h>

#include <utility>

namespace luil::win32 {
    // 테마·키 컬러·글꼴 선호를 state에 옮긴다.
    // frame을 아직 받지 못했으면 기본값(system·mint)이다.
    // 반환된 typeface는 render 호출 동안 살아 있어야 한다.
    sk_sp<SkTypeface> application_window::apply_frame_appearance(frame_state& state, const ui_frame* const frame)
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
    void application_window::apply_surface_appearance(const std::u8string& surface, const frame_state& state)
    {
        webviews_.set_surface_background(surface, frame_palette(state).window_background);
    }

    app_message application_window::observe_appearance() noexcept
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

    // 텍스트 크기를 글자 크기 표에 싣는다. 1이면 표를 비워 기본 배율로 돌아간다.
    //  - 표는 선형이다 (0에서 0, 1에서 배율). Windows의 텍스트 크기는 모든 글자를 같은 비율로 키운다.
    void application_window::apply_text_scale(const float factor) noexcept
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
    void application_window::refresh_text_scale() noexcept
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

    // 모든 표면에 공통인 OS 사정이다. 표면마다 다른 것(표시 방식·활성화 여부)은 부른 쪽이 채운다.
    backdrop_environment application_window::backdrop_environment_for(const bool layered, const bool activates) const noexcept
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
    void application_window::refresh_backdrop()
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
    void application_window::refresh_secondary_backdrop(secondary_surface& secondary)
    {
        post_backdrop_report(secondary.refresh_backdrop(backdrop_environment_for(false, true), system_backdrop_supported_));
    }

    // popup은 표준 표시이지만 활성화되지 않는다 (`WS_EX_NOACTIVATE`). 상태는 알리지 않는다 (`backdrop_report`).
    void application_window::refresh_popup_backdrop(popup_surface& popup)
    {
        static_cast<void>(popup.refresh_backdrop(backdrop_environment_for(false, false), system_backdrop_supported_));
    }

    void application_window::post_backdrop_report(const std::optional<backdrop_report>& report)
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

    // popup 창의 모서리를 OS가 둥글게 잘라 줄 수 있는가다.
    //  - DWM이 모서리 선택을 받는 판(Windows 11)이어야 한다 — 주 창을 만들 때 한 번 물어 둔다.
    //  - 원격 세션이 아니어야 한다. 원격 데스크톱은 DWM 효과가 꺼져 둥근 창의 그림자와 테두리가 그려지지 않으므로
    //    클래스 그림자와 표면의 선이 있는 직각 창이라야 경계가 남는다.
    bool application_window::rounded_popups() const noexcept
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
    void application_window::publish_platform()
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
}

#include "win32/window_surface.h"

#include "host/font_registry.h"
#include "host/scale_override.h"
#include "luil/ui/accessibility.h"
#include "luil/ui/draw_primitives.h"
#include "luil/ui/menu_bar_element.h"
#include "luil/ui/webview_element.h"
#include "win32/embedded_assets.h"
#include "win32/surface_input.h"
#include "win32/utf8.h"
#include "win32/win32_error.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkData.h"
#include "include/core/SkFont.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/core/SkSurfaceProps.h"
#include "include/encode/SkEncoder.h"
#include "include/encode/SkWebpEncoder.h"

#include <windowsx.h>

#include <dwmapi.h>
#include <uiautomationcoreapi.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace luil::win32 {
    namespace {
        // `ui_cursor`의 기본 매핑이다.
        // 소비자가 `resolve_cursor`를 주지 않았거나 그쪽이 nullptr를 돌려줄 때 쓴다.
        // 멈춘 커서 감추기의 기한이다 (`ui_element::set_cursor_idle_hide`).
        //  - 주 창의 timer(1·2)와 겹치지 않는다. 주 창이 모르는 번호는 표면으로 흘러온다.
        constexpr UINT_PTR cursor_idle_timer_id { 3 };

        [[nodiscard]] HCURSOR default_cursor_handle(const ui_cursor cursor) noexcept
        {
            switch (cursor)
            {
            // 감춘 커서다. `SetCursor(nullptr)`가 그리지 않는 모양이다.
            case ui_cursor::none:
                return nullptr;
            case ui_cursor::text:
                return LoadCursorW(nullptr, IDC_IBEAM);
            case ui_cursor::hand:
            case ui_cursor::grab:
                return LoadCursorW(nullptr, IDC_HAND);
            // Win32에는 "쥔 손" 커서가 없다.
            // 옮기는 중이라는 뜻으로는 네 방향 화살표가 관례에 가깝다.
            case ui_cursor::grabbing:
                return LoadCursorW(nullptr, IDC_SIZEALL);
            case ui_cursor::resize_horizontal:
                return LoadCursorW(nullptr, IDC_SIZEWE);
            case ui_cursor::resize_vertical:
                return LoadCursorW(nullptr, IDC_SIZENS);
            case ui_cursor::not_allowed:
                return LoadCursorW(nullptr, IDC_NO);
            case ui_cursor::wait:
                return LoadCursorW(nullptr, IDC_WAIT);
            default:
                return LoadCursorW(nullptr, IDC_ARROW);
            }
        }

        // 앱의 함수가 던진 것을 거둔 자리에서 진단을 남긴다. OLE와 TSF가 부르는 길에는 바깥 방벽이 없으므로, 진단 글을
        // 담을 메모리가 없어도 던지지 않는다.
        void report_app_failure(surface_context& context, const std::u8string_view error) noexcept
        {
            try
            {
                context.report_error(std::u8string { error });
            }
            catch (...)
            {
                // 글을 담지 못했다. 거둔 일은 그대로 물러선다.
            }
        }

        // input thread의 답을 기다릴 키와 글자에 다는 표다. 표면마다 따로 세면 답이 어느 표면의 것인지 가려지지 않으므로
        // 프로세스에 하나다. UI thread에서만 쓴다.
        [[nodiscard]] std::uint64_t next_input_ticket() noexcept
        {
            static std::uint64_t last { 0 };
            return ++last;
        }

        // 녹화의 마지막 장이 머무는 시간이다 (한 장짜리 녹화의 몫이기도 하다).
        // 이을 frame이 없어 잴 수 없는 자리의 값이라, 60Hz 한 frame으로 둔다.
        constexpr int default_frame_milliseconds { 16 };

        // **무손실이다.** 화면을 다시 볼 값이라 손실 압축은 글자 가장자리를 뭉갠다.
        // PNG가 아닌 이유는 크기다. 이 파일은 창이 있는 모든 앱에 링크되므로, 여기서
        // png 인코더를 부르면 캡처를 쓰지 않는 앱도 그 인코더를 싣는다. webp 인코더는
        // 캡처가 처음부터 써 온 것이라 그대로 둔다. PNG가 필요한 앱은 캡처를 읽어
        // `encode_png`로 다시 짓는다 (image_encode.h).
        [[nodiscard]] SkWebpEncoder::Options lossless_webp_options() noexcept
        {
            SkWebpEncoder::Options options {};
            options.fCompression = SkWebpEncoder::Compression::kLossless;
            return options;
        }

        // `BeginPaint`와 `EndPaint`의 짝이다. 앱의 element가 그리다 던져도 짝이 맞는다 — 건너뛰면 창의 그리기 DC가 새고
        // 감춘 시스템 캐럿이 돌아오지 않는다.
        class paint_scope
        {
        public:
            explicit paint_scope(const HWND window) noexcept
                : window_ { window }
            {
                BeginPaint(window_, &paint_);
            }
            paint_scope(const paint_scope&) = delete;
            paint_scope& operator=(const paint_scope&) = delete;
            ~paint_scope()
            {
                EndPaint(window_, &paint_);
            }

        private:
            HWND window_ { nullptr };
            PAINTSTRUCT paint_ {};
        };

        // `SkFILEWStream`은 좁은 경로만 받아 한글 경로에서 끊긴다.
        // 그래서 인코딩은 메모리에 하고 파일은 Win32로 연다.
        [[nodiscard]] bool write_binary_file(const std::u8string& path, const SkData& data, std::u8string& error)
        {
            const auto native { utf8_to_utf16(path) };
            if (native.value.has_value() == false)
            {
                error = u8"The output path is not valid UTF-8.";
                return false;
            }
            const HANDLE file { CreateFileW(native.value->c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr) };
            if (file == INVALID_HANDLE_VALUE)
            {
                error = make_hresult_error(u8"Failed to create the output file.", HRESULT_FROM_WIN32(GetLastError()));
                return false;
            }

            DWORD written { 0 };
            const BOOL wrote { WriteFile(file, data.data(), static_cast<DWORD>(data.size()), &written, nullptr) };
            const DWORD failure { GetLastError() };
            CloseHandle(file);
            if (wrote == FALSE || written != data.size())
            {
                error = make_hresult_error(u8"Failed to write the output file.", HRESULT_FROM_WIN32(failure));
                return false;
            }
            return true;
        }
    }

    void apply_surface_cursor(const HWND window, const ui_tree* const tree, surface_context& context, const std::u8string& surface, const std::optional<POINT> client_position)
    {
        app_host* const host { context.host() };
        ui_cursor cursor { ui_cursor::inherit };
        POINT position {};
        // 그리기와 같은 필터를 지난 것으로 묻는다 — `cursor_at`은 끌기와 눌림을
        // 보고 모양을 정하므로, 거르지 않으면 A창에서 끄는 동안 B창 위의 포인터가
        // 함께 "잡은 모양"이 된다 (multi-window-design.md).
        // 소비한 펜 입력은 마우스 위치를 갱신하지 않을 수 있으므로 원본 좌표로 묻는다.
        const bool positioned { client_position.has_value() || (GetCursorPos(&position) != FALSE && ScreenToClient(window, &position) != FALSE) };
        if (client_position.has_value())
            position = *client_position;
        if (tree != nullptr && host != nullptr && positioned)
            cursor = tree->cursor_at(static_cast<float>(position.x), static_cast<float>(position.y), interaction_for_surface(host->acquire_interaction(), surface));

        HCURSOR handle { nullptr };
        if (const window_config& config { context.config() }; config.resolve_cursor)
        {
            try
            {
                handle = static_cast<HCURSOR>(config.resolve_cursor(cursor).value);
            }
            catch (...)
            {
                report_app_failure(context, u8"The cursor resolver threw an exception.");
            }
        }
        if (handle == nullptr)
            handle = default_cursor_handle(cursor);
        SetCursor(handle);
    }

    window_surface::window_surface(surface_context& context, std::u8string id) noexcept
        : context_ { context }
        , id_ { std::move(id) }
        , backdrop_ { id_.empty() == false }
    {
    }

    std::optional<backdrop_report> window_surface::refresh_backdrop(const backdrop_environment& environment, const bool system_supported)
    {
        const surface_backdrop::update update { backdrop_.refresh(requested_backdrop_, environment) };
        if (update.apply.has_value() && window_ != nullptr)
        {
            apply_backdrop_mechanism(window_, *update.apply, update.previous, system_supported, backdrop_dark_, context_.config().acrylic_accent);
            // 바탕을 옅게 칠하는 것은 효과가 선 뒤다. 프레임을 넓히는 것도 같은 값을 따른다 — 넓힌 창에 효과가 없으면
            // 옅은 바탕 자리가 검게 보인다.
            if (backdrop_active() != (update.previous != backdrop_mechanism::none))
                backdrop_frame_changed(backdrop_active());
            InvalidateRect(window_, nullptr, FALSE);
        }
        std::optional<backdrop_report> report { update.report };
        if (report.has_value())
            report->surface = id_;
        return report;
    }

    void window_surface::set_backdrop_dark(const bool dark) noexcept
    {
        if (backdrop_dark_ == dark)
            return;
        backdrop_dark_ = dark;
        const backdrop_mechanism mechanism { backdrop_.decision().mechanism };
        if (mechanism == backdrop_mechanism::accent_acrylic)
            apply_backdrop_mechanism(window_, mechanism, mechanism, false, dark, context_.config().acrylic_accent);
    }

    void window_surface::backdrop_frame_changed(const bool active) noexcept
    {
        if (window_ == nullptr)
            return;
        const MARGINS margins { active ? MARGINS { -1, -1, -1, -1 } : MARGINS { 0, 0, 0, 0 } };
        static_cast<void>(DwmExtendFrameIntoClientArea(window_, &margins));
    }

    void window_surface::attach_window(const HWND window) noexcept
    {
        window_ = window;
        register_drop_target();
    }

    void window_surface::detach_window() noexcept
    {
        // 감춘 커서는 스레드의 커서라 창이 사라져도 남는다. 보이는 모양으로 되돌려 둔다.
        if (window_ != nullptr)
            KillTimer(window_, cursor_idle_timer_id);
        if (cursor_idle_.reveal())
            SetCursor(LoadCursorW(nullptr, IDC_ARROW));
        // UIA 클라이언트가 쥔 참조부터 푼다 — 창이 사라진 뒤에는 풀 길이 없다.
        revoke_uia_provider();
        revoke_drop_target();
        // TSF는 창보다 먼저 정리한다.
        reset_text_input();
        renderer_.reset();
        window_ = nullptr;
    }

    const ui_tree* window_surface::accessibility_tree() const noexcept
    {
        return tree_.get();
    }

    HWND window_surface::accessibility_window() const noexcept
    {
        return window_;
    }

    int window_surface::accessibility_content_offset_y() const noexcept
    {
        return content_offset_y();
    }

    std::optional<rect_f> window_surface::accessibility_viewport() const noexcept
    {
        if (const auto viewport { content_viewport() }; viewport.has_value())
            return viewport;
        RECT client {};
        if (window_ == nullptr || GetClientRect(window_, &client) == FALSE)
            return std::nullopt;
        return rect_f { 0.0f, 0.0f, static_cast<float>(client.right), static_cast<float>(client.bottom) };
    }

    ui_element_id window_surface::accessibility_focus() const
    {
        app_host* const host { context_.host() };
        if (host == nullptr)
            return {};
        // 그리기와 같은 필터를 지난 발행본이다 — id는 tree 안에서만 안정적이라
        // 남의 표면의 초점을 자기 것으로 답하면 안 된다 (multi-window-design.md).
        //  - 초점 이벤트·`GetFocus`·`HasKeyboardFocus`가 이 답 하나를 쓴다. 메뉴 강조와 막대 항목도 여기서 갈린다
        //    (`access_announced_focus`).
        const interaction_snapshot interaction { interaction_for_surface(host->acquire_interaction(), id_) };
        return tree_ != nullptr ? access_announced_focus(*tree_, interaction) : interaction.focused;
    }

    ui_element_id window_surface::accessibility_action_focus() const
    {
        app_host* const host { context_.host() };
        if (host == nullptr)
            return {};
        // 포인터·키보드 실행이 문맥에 싣는 그 초점이다 (`interaction_snapshot::focused`). 접근 tree에 맞춰 바꾸지 않는다.
        return interaction_for_surface(host->acquire_interaction(), id_).focused;
    }

    void window_surface::accessibility_dispatch(std::vector<input_action> actions)
    {
        // 창이 없으면 배분할 자리도 없다 (죽는 중인 표면).
        if (actions.empty() || window_ == nullptr)
            return;
        pending_access_actions_.insert(pending_access_actions_.end(), std::make_move_iterator(actions.begin()), std::make_move_iterator(actions.end()));
        // 실행은 이 창의 다음 차례다 — 지금 stack에는 남의 pump가 있을 수 있다.
        signal_access_actions();
    }

    void window_surface::signal_access_actions() noexcept
    {
        access_signal_refused_ = PostMessageW(window_, access_dispatch_message, 0, 0) == FALSE;
    }

    void window_surface::repost_refused_signals() noexcept
    {
        if (access_signal_refused_ && window_ != nullptr)
            signal_access_actions();
    }

    void window_surface::accessibility_request_focus(const ui_element_id& id)
    {
        // 초점은 입력 상태라 input thread가 세운다 (accessibility-action-design.md).
        // 표식은 이 표면의 것이고 시각은 게시 시점이다 — 포인터·키와 같은 규약이다.
        if (app_host* const host { context_.host() }; host != nullptr)
            host->post_raw_input(access_focus_event { id, id_, std::chrono::steady_clock::now() });
        // 초점이 설 항목을 보인다. 키보드 초점의 따라가기는 초점 테가 보일 때만이라 이 요청에는 서지 않는다.
        if (const ui_element* const element { tree_ != nullptr ? tree_->find(id) : nullptr }; element != nullptr)
            accessibility_reveal(element->bounds());
    }

    void window_surface::accessibility_clicked(const ui_element_id& id, std::vector<input_action> actions)
    {
        // 정책 훅은 input thread에서 부른다 — 초점 요청과 같은 길이고 같은 표식이다.
        //  - 액션을 함께 실어 마우스 클릭처럼 훅 뒤에 나가게 한다 (`access_click_event`).
        app_host* const host { context_.host() };
        if (host == nullptr)
        {
            accessibility_dispatch(std::move(actions));
            return;
        }
        host->post_raw_input(access_click_event { id, id_, std::chrono::steady_clock::now(), std::move(actions) });
    }

    std::optional<text_input_target> window_surface::accessibility_text_target(const ui_element_kind kind) const
    {
        // 대상 해석은 TSF와 같은 정책 훅이다 (`text_target_of`).
        interaction_policy* const policy { context_.policy() };
        if (policy == nullptr)
            return std::nullopt;
        return policy->text_target_of(kind);
    }

    void window_surface::accessibility_text_edit(text_edit_request request)
    {
        // TSF의 post_edit와 같은 변환을 지나, 접근 실행과 같은 미룸으로 배분한다 —
        // UIA 호출은 thread가 메시지를 푸는 아무 자리에나 온다 (3.3).
        interaction_policy* const policy { context_.policy() };
        if (policy == nullptr)
            return;
        std::vector<input_action> actions {};
        actions.push_back(policy->make_text_edit_action(std::move(request)));
        accessibility_dispatch(std::move(actions));
    }

    std::optional<RECT> window_surface::accessibility_text_span(
        const ui_element_id& id, const std::u8string_view document, const std::size_t caret, const std::size_t begin, const std::size_t end) const
    {
        if (tree_ == nullptr || window_ == nullptr)
            return std::nullopt;
        const ui_element* const element { tree_->find(id) };
        if (element == nullptr)
            return std::nullopt;

        // 측정은 TSF의 구간 질의와 같은 함수다 — 글꼴이 다르면 후보 창과 읽기
        // 구간이 서로 다른 자리를 가리킨다.
        const text_measurer measure = [](const std::u8string_view text, const float pixel_size) {
            const SkFont font { configured_ui_typeface(), pixel_size };
            return measure_text(text, font);
        };
        std::optional<rect_f> span { element->text_span_bounds(text_span_query { document, caret, begin, end }, measure) };
        if (span.has_value())
            span = accessibility_client_bounds(*span);
        if (span.has_value() == false)
            return std::nullopt;

        POINT top_left { static_cast<LONG>(span->x), static_cast<LONG>(span->y) };
        POINT bottom_right { static_cast<LONG>(span->x + span->width), static_cast<LONG>(span->y + span->height) };
        if (bottom_right.x < top_left.x)
            bottom_right.x = top_left.x;
        if (ClientToScreen(window_, &top_left) == FALSE || ClientToScreen(window_, &bottom_right) == FALSE)
            return std::nullopt;
        return RECT { top_left.x, top_left.y, bottom_right.x, bottom_right.y };
    }

    std::optional<std::size_t> window_surface::accessibility_text_offset(const ui_element_id& id, const float screen_x, const float screen_y) const
    {
        if (tree_ == nullptr || window_ == nullptr)
            return std::nullopt;
        const ui_element* const element { tree_->find(id) };
        if (element == nullptr)
            return std::nullopt;
        POINT point { static_cast<LONG>(std::lround(screen_x)), static_cast<LONG>(std::lround(screen_y)) };
        if (ScreenToClient(window_, &point) == FALSE)
            return std::nullopt;
        const text_measurer measure = [](const std::u8string_view text, const float pixel_size) {
            const SkFont font { configured_ui_typeface(), pixel_size };
            return measure_text(text, font);
        };
        return element->offset_at(static_cast<float>(point.x), measure);
    }

    HWND window_surface::accessibility_embedded_window(const ui_element& element) const
    {
        // 자리를 칠하는 것과 같은 규칙이다 — 자리표만 웹뷰를 말하고, 그 id의 owner가 웹뷰 id다 (`apply_webviews`).
        if (element.id().kind != ui_element_kind::webview || dynamic_cast<const webview_element*>(&element) == nullptr)
            return nullptr;
        return context_.webview_automation_window(id_, element.id().owner);
    }

    ui_element_id window_surface::accessibility_window_element(const HWND window) const
    {
        // 자리표의 id는 웹뷰 id를 owner로 갖는다 (`apply_webviews`와 같은 짝).
        const std::u8string webview { context_.webview_of_automation_window(id_, window) };
        if (webview.empty())
            return {};
        return ui_element_id { ui_element_kind::webview, webview };
    }

    void window_surface::announce_accessibility_focus(const ui_element_id& focused)
    {
        app_host* const host { context_.host() };
        const interaction_snapshot published { host != nullptr ? host->acquire_interaction() : interaction_snapshot {} };
        const bool highlighting { published.menu_highlight != ui_element_id {} };
        const bool highlighting_here { highlighting && published.menu_surface == id_ };
        const ui_element_id next { take_focus_announcement(announced_focus_, focused, highlighting && highlighting_here == false) };
        if (next == ui_element_id {} || UiaClientsAreListening() == FALSE)
            return;
        if (uia_root_ == nullptr)
        {
            // 방금 뜬 메뉴 popup은 클라이언트가 아직 묻지 않아 provider가 없다. 강조를 알릴 때는 먼저 세운다 —
            // 없으면 메뉴를 연 뒤의 첫 강조가 알려지지 않는다. 그 밖의 초점은 클라이언트가 물은 표면만 알린다.
            if (window_ == nullptr || highlighting_here == false)
                return;
            uia_root_ = new uia_root_provider { *this };
            seed_accessibility_baseline();
        }
        uia_root_->announce_focus(next);
    }

    void window_surface::seed_accessibility_baseline()
    {
        // 이미 선 기준선은 덮지 않는다 — 아직 그리지 않은 새 발행본의 diff가
        // 여기서 지워지면 그 변화가 통째로 사라진다.
        if (uia_root_ == nullptr || tree_ == nullptr)
            return;
        uia_root_->seed_text(accessibility_action_focus());
        if (announced_access_valid_)
            return;
        announced_access_ = make_access_snapshot(*tree_);
        announced_access_tree_ = tree_.get();
        announced_access_valid_ = true;
    }

    void window_surface::announce_webview_structure(const std::u8string& id)
    {
        if (uia_root_ == nullptr || tree_ == nullptr || UiaClientsAreListening() == FALSE)
            return;
        const ui_element_id slot { ui_element_kind::webview, id };
        if (tree_->find(slot) != nullptr)
            uia_root_->announce_changes({ { .kind = access_change_kind::structure, .id = slot } });
    }

    void window_surface::announce_accessibility_changes()
    {
        // provider를 만들기 전에는 접근성 발행본을 비교하지 않는다.
        // provider 생성 이후에는 수신 클라이언트가 잠시 없어도 기준선을 유지한다.
        // 기준선을 버리면 다시 연결한 뒤의 첫 변경 알림을 놓칠 수 있다.
        if (uia_root_ == nullptr || tree_ == nullptr)
        {
            announced_access_valid_ = false;
            announced_access_tree_ = nullptr;
            return;
        }
        // 같은 발행본의 재그리기(크기 조절·가림 복구)는 변화가 아니다.
        if (announced_access_tree_ == tree_.get())
            return;
        access_snapshot current { make_access_snapshot(*tree_) };
        if (announced_access_valid_ && UiaClientsAreListening() != FALSE)
        {
            const std::vector<access_change> changes { diff_access_snapshots(announced_access_, current) };
            if (changes.empty() == false)
                uia_root_->announce_changes(changes);
        }
        announced_access_ = std::move(current);
        announced_access_tree_ = tree_.get();
        announced_access_valid_ = true;
    }

    void window_surface::revoke_uia_provider() noexcept
    {
        // 아직 배분하지 않은 실행은 창과 함께 사라진다 — 신호가 올 창이 없다.
        pending_access_actions_.clear();
        access_signal_refused_ = false;
        if (uia_root_ == nullptr)
            return;
        if (window_ != nullptr)
            static_cast<void>(UiaReturnRawElementProvider(window_, 0, 0, nullptr));
        // 끊긴 provider는 남은 참조가 있어도 모든 질문에
        // `UIA_E_ELEMENTNOTAVAILABLE`로 답한다.
        uia_root_->detach();
        uia_root_->Release();
        uia_root_ = nullptr;
    }

    void window_surface::register_drop_target() noexcept
    {
        if (window_ == nullptr || accepts_file_drop() == false)
            return;
        // COM 껍데기는 참조 수가 수명이라 new로 만든다.
        // OLE가 등록하며 하나 더 쥐고, 우리 몫은 해제 때 놓는다.
        drop_target_ = new surface_drop_target { window_, *this };
        if (FAILED(RegisterDragDrop(window_, drop_target_)))
        {
            drop_target_->Release();
            drop_target_ = nullptr;
        }
    }

    void window_surface::revoke_drop_target() noexcept
    {
        if (drop_target_ == nullptr)
            return;
        // 놓기의 액션이 도는 동안 불릴 수 있다. 그 부름이 target을 붙들고 있어 이 뒤에도 살아 있으므로 표면을 먼저 뗀다.
        drop_target_->detach_host();
        static_cast<void>(RevokeDragDrop(window_));
        drop_target_->Release();
        drop_target_ = nullptr;
    }

    std::u8string window_surface::drop_page_at(const float x, const float y)
    {
        return context_.webview_drop_page(id_, static_cast<int>(x), static_cast<int>(y));
    }

    page_drop_receiver* window_surface::page_receiver() noexcept
    {
        return context_.webview_drop_receiver();
    }

    bool window_surface::file_drop_open(const float x, const float y) const
    {
        // 놓기와 같은 탐색이다 — 커서가 "받음"을 보인 자리에서 놓기가 사라지지 않는다.
        if (tree_ == nullptr)
            return file_drag_payload_.files.empty() == false;
        const drop_hit_result hit { tree_->drop_hit_test(x, y, file_drag_payload_) };
        if (hit.blocked)
            return false;
        return file_drag_payload_.files.empty() == false || hit.target != nullptr;
    }

    bool window_surface::file_drag_entered(const float x, const float y, os_drag_data drag)
    {
        file_drag_payload_.custom_visual = true;
        file_drag_payload_.files = drag.files;
        file_drag_payload_.formats = drag.formats;
        // OLE가 준 자리는 client다. tree의 자리로 옮긴다 (`content_offset_y`).
        const float tree_y { y + static_cast<float>(content_offset_y()) };
        // 판정을 먼저 묻는다. input thread도 같은 앱의 함수에 물으므로, 여기서 던진 끌기를 게시하면 worker가 멈춘다.
        const bool open { file_drop_open(x, tree_y) };
        if (app_host* const host { context_.host() }; host != nullptr)
        {
            file_drag_entered_event event { x, tree_y, std::move(drag.files), id_ };
            event.formats = std::move(drag.formats);
            host->post_raw_input(std::move(event));
        }
        return open;
    }

    bool window_surface::file_drag_moved(const float x, const float y)
    {
        const float tree_y { y + static_cast<float>(content_offset_y()) };
        const bool open { file_drop_open(x, tree_y) };
        if (app_host* const host { context_.host() }; host != nullptr)
            host->post_raw_input(file_drag_moved_event { x, tree_y, id_ });
        return open;
    }

    void window_surface::file_drag_left()
    {
        // 놓기에서 이미 떠남을 알렸으면 예외를 정리할 때 거듭 알리지 않는다.
        if (file_drag_payload_.external() == false)
            return;
        file_drag_payload_ = {};
        if (app_host* const host { context_.host() }; host != nullptr)
            host->post_raw_input(file_drag_left_event { id_ });
    }

    bool window_surface::file_drag_dropped(const float x, const float y, const os_drag_data& drag, IDataObject* const data, const DWORD key_state)
    {
        // 앱이 놓기를 받으며 연 모달에서 이 표면을 없애거나 tree를 바꿀 수 있다 (os-dragdrop-design.md).
        // 실행할 함수가 든 tree를 붙들고, 표면보다 오래 사는 창의 문맥으로 액션을 보낸다.
        const std::shared_ptr<const ui_tree> tree { tree_ };
        surface_context& owner { context_ };
        drag_payload payload {};
        payload.custom_visual = true;
        payload.files = drag.files;
        payload.formats = drag.formats;
        const float tree_y { y + static_cast<float>(content_offset_y()) };
        // 앱을 부르기 전에 앞 끌기를 끝낸다. 여기부터는 표면을 다시 읽지 않는다.
        file_drag_left();
        const drop_hit_result hit { tree != nullptr ? tree->drop_hit_test(x, tree_y, payload) : drop_hit_result {} };
        const ui_element* const over { hit.target };
        if (over != nullptr && over->drop()->on_drop)
        {
            // 놓는 순간의 수식 키다 (내부 끌기의 놓기와 같은 규약). OLE에 답하는 효과는 그대로 복사다
            // (win32_drop.cpp) — 앱이 이 값으로 무엇을 하든 원본은 탐색기가 지우지 않는다.
            //  - OLE가 실은 키 상태로 읽는다. 끌어오는 동안 키보드 입력은 끄는 쪽 프로그램에 있다.
            ui_action_context context { over->id(), x, tree_y };
            context.control = (key_state & MK_CONTROL) != 0;
            context.shift = (key_state & MK_SHIFT) != 0;
            context.alt = (key_state & MK_ALT) != 0;
            // 원시 데이터 객체는 이 호출 동안만 산다. 앱은 on_drop 안에서 내용을 꺼낸다 (OLE 규칙).
            context.native_drop_data = data;
            auto actions { over->drop()->on_drop(payload, context) };
            for (input_action& action : actions)
                owner.dispatch_action(std::move(action));
            return true;
        }
        // 위에 뜬 불투명 표면(modal·메뉴·토스트)이 가렸으면 아무도 받지 않았다.
        if (hit.blocked)
            return false;
        // 파일 없는 끌기는 창 전체 물러섬이 없다 — 받는 element가 없으면 아무도 받지 않았다.
        if (payload.files.empty())
            return false;
        // 수락 element가 없으면 지금까지의 물러섬이다 (delegate의 on_file_dropped).
        owner.deliver_file_drop(payload.files);
        return true;
    }

    void window_surface::drop_failed() noexcept
    {
        report_app_failure(context_, u8"The drop handler threw an exception.");
    }

    void window_surface::set_dpi(const std::uint32_t dpi) noexcept
    {
        // 배율 재정의가 있으면 시스템이 알린 값 대신 그 배율이다. 모든 표면이 여기를 지나므로 주 창·보조 창·popup이
        // 한 배율을 본다 (scale-override-design.md).
        dpi_ = dpi_with_override(dpi, context_.config().scale_override);
    }

    void window_surface::create_text_input()
    {
        text_input_host_ = std::make_unique<surface_tsf_host>(context_, *this);
        text_input_ = tsf_input_session::create(window_, *text_input_host_);
        if (text_input_ == nullptr)
            text_input_host_.reset();
    }

    void window_surface::reset_text_input() noexcept
    {
        text_input_.reset();
        text_input_host_.reset();
    }

    bool window_surface::set_tree(std::shared_ptr<const ui_tree> tree)
    {
        if (tree_ == tree)
            return false;
        tree_ = std::move(tree);
        // 재그리기 거름의 표식을 비운다 — 새 tree가 옛 주소를 재사용해도
        // "같은 발행본"으로 오인하지 않는다.
        announced_access_tree_ = nullptr;
        // 새 tree에서 정책이 빠졌으면 감춘 커서를 되돌리고, 새로 섰으면 시계를 건다.
        if (window_ != nullptr && cursor_idle_point_.has_value())
            schedule_cursor_idle();
        return true;
    }

    bool window_surface::create_renderer(const renderer_mode mode, const renderer_fault_injection fault, const int width, const int height, std::u8string& error)
    {
        // CPU로 고정된 표면(popup)과 Direct3D 렌더러를 뺀 빌드는 device를 묻지 않는다 —
        // 만들 이유가 없고, 물으면 그 표면 때문에 프로세스에 device가 생긴다.
        IDCompositionDevice* composition { nullptr };
        if (mode != renderer_mode::cpu && fault.at_creation == false && direct3d_renderer_built())
        {
            std::u8string composition_error {};
            composition = context_.composition_device(composition_error);
            // device가 없으면 Direct3D를 못 세운다. 그 판단(물러설 것인가 멈출
            // 것인가)은 mode를 아는 renderer_host의 몫이라 여기서는 넘기기만 한다.
            if (composition == nullptr && renderer_mode_requires_gpu(mode))
            {
                error = std::move(composition_error);
                return false;
            }
        }
        renderer_ = create_renderer_host(window_, mode, fault, composition, presentation_, error);
        return renderer_ != nullptr && renderer_->resize(std::max(1, width), std::max(1, height), error);
    }

    bool window_surface::resize_renderer(const int width, const int height, std::u8string& error)
    {
        if (renderer_ == nullptr)
            return true;
        return renderer_->resize(std::max(1, width), std::max(1, height), error);
    }

    std::optional<LRESULT> window_surface::handle_surface_message(const UINT message, const WPARAM word_parameter, const LPARAM long_parameter)
    {
        // 앱이 돌리는 모달 안에서는 이 표면의 메시지가 유일한 차례일 수 있다.
        repost_refused_signals();
        // 셸의 등록 메시지는 번호가 실행마다 달라 아래 switch의 상수로 가를 수 없다. 주 창·보조 창·popup의 프로시저가
        // 모두 이 함수를 지나므로 여기서 한 번만 걸러 소유자에게 알린다.
        if (const shell_event event { shell_event_of(message) }; event != shell_event::none)
        {
            context_.handle_shell_event(id_, event);
            return LRESULT { 0 };
        }
        // 마우스·펜·터치의 누름은 Alt 단독의 무장을 푼다. Alt를 쥔 채 누른 것은 Alt 단독이 아니다.
        if (message == WM_POINTERDOWN || message == WM_LBUTTONDOWN || message == WM_RBUTTONDOWN || message == WM_MBUTTONDOWN || message == WM_LBUTTONDBLCLK
            || message == WM_RBUTTONDBLCLK || message == WM_MBUTTONDBLCLK || message == WM_XBUTTONDOWN || message == WM_XBUTTONDBLCLK)
            alt_tap_.cancel();
        switch (message)
        {
        case WM_POINTERDOWN:
        case WM_POINTERUPDATE:
        case WM_POINTERUP:
        case WM_POINTERENTER:
        case WM_POINTERLEAVE:
            if (handle_pointer_message(message, word_parameter))
                return LRESULT { 0 };
            return std::nullopt;
        case WM_POINTERCAPTURECHANGED:
            // 캡처 상실은 뗌이 아니다. 그 접촉을 취소한다.
            //  - 기록은 지운다. 캡처가 넘어간 뒤로는 UP이 우리에게 오지 않을 수 있고,
            //    남은 기록은 마우스 호환 메시지의 중복 거름을 그 id가 재사용될 때까지 켜 둔다.
            //    늦게 온 UP은 임자 없는 비접촉 메시지라 아무것도 내지 않는다.
            {
                const std::uint32_t pointer_id { GET_POINTERID_WPARAM(word_parameter) };
                const bool owned { std::any_of(pointer_owners_.begin(), pointer_owners_.end(), [pointer_id](const auto& value) { return value.first == pointer_id; }) };
                cancel_pointer_contact(pointer_id);
                std::erase_if(pointer_owners_, [pointer_id](const auto& value) { return value.first == pointer_id; });
                if (owned)
                    return LRESULT { 0 };
            }
            return std::nullopt;
        case WM_MOUSEMOVE:
            if (duplicate_pointer_mouse_message())
                return LRESULT { 0 };
            track_mouse_leave();
            note_pointer_activity(POINT { GET_X_LPARAM(long_parameter), GET_Y_LPARAM(long_parameter) }, false);
            if (post_pointer_message(message, word_parameter, long_parameter))
                return LRESULT { 0 };
            return std::nullopt;
        case WM_MOUSELEAVE:
            // hover 강조가 창 밖에서 남지 않게 한다.
            tracking_mouse_ = false;
            // 창 밖의 커서는 OS의 것이다. 감춤도 시계도 놓는다.
            reveal_idle_cursor(false);
            cursor_idle_point_.reset();
            context_.webview_pointer_left(id_);
            if (app_host* const host { context_.host() }; host != nullptr)
                host->post_raw_input(pointer_left_event { id_ });
            return LRESULT { 0 };
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK:
        case WM_RBUTTONDOWN:
        case WM_RBUTTONDBLCLK:
        case WM_MBUTTONDOWN:
        case WM_MBUTTONDBLCLK: {
            if (duplicate_pointer_mouse_message())
                return LRESULT { 0 };
            commit_composition_before_press();
            note_pointer_activity(POINT { GET_X_LPARAM(long_parameter), GET_Y_LPARAM(long_parameter) }, true);
            // 이 표면 위의 누름은 popup 밖 클릭이다.
            // 닫자는 메시지를 내고 클릭 자체는 그대로 진행한다.
            //  - 닫았으면 누름에 싣는다. 앱이 닫힌 frame을 누름보다 먼저 게시해도 controller가 여는 요소를 다시 열지 않는다
            //    (menu-focus-fixes-design.md의 X-4).
            const bool closed_popup { input_dismisses_popups() && context_.dismiss_popups(popup_dismiss_reason::pointer_press_outside) };
            capture_pointer();
            if (post_pointer_message(message, word_parameter, long_parameter, std::nullopt, closed_popup))
                return LRESULT { 0 };
            return std::nullopt;
        }
        case WM_LBUTTONUP:
        case WM_RBUTTONUP:
        case WM_MBUTTONUP: {
            if (duplicate_pointer_mouse_message())
                return LRESULT { 0 };
            note_pointer_activity(POINT { GET_X_LPARAM(long_parameter), GET_Y_LPARAM(long_parameter) }, true);
            // 놓은 자리를 다른 창에서 찾으려면 캡처를 쥐고 있었는지를 풀기 전에 적어 둔다.
            const bool captured { GetCapture() == window_ };
            if ((word_parameter & (MK_LBUTTON | MK_RBUTTON | MK_MBUTTON)) == 0)
                release_pointer_capture();
            if (post_pointer_message(message, word_parameter, long_parameter, captured))
                return LRESULT { 0 };
            return std::nullopt;
        }
        case WM_XBUTTONDOWN:
        case WM_XBUTTONDBLCLK:
        case WM_XBUTTONUP: {
            // 뒤로·앞으로 단추다. 캡처를 쥐지 않는다 — 선택·끌기를 바꾸지 않는 부가 단추라, 창 밖에서 떼면 누름이 그대로
            // 사라질 뿐이다 (같은 자리에서 떼야 클릭이다).
            //  - **TRUE를 돌려준다.** 기본 처리(`DefWindowProc`)가 이 뗌을 `WM_APPCOMMAND`(브라우저 뒤로·앞으로)로 다시 보내므로,
            //    여기서 끝내야 같은 동작이 두 번 오지 않는다.
            if (duplicate_pointer_mouse_message())
                return LRESULT { TRUE };
            const bool press { message != WM_XBUTTONUP };
            if (press)
                commit_composition_before_press();
            note_pointer_activity(POINT { GET_X_LPARAM(long_parameter), GET_Y_LPARAM(long_parameter) }, true);
            const bool closed_popup { press && input_dismisses_popups() && context_.dismiss_popups(popup_dismiss_reason::pointer_press_outside) };
            if (post_pointer_message(message, word_parameter, long_parameter, std::nullopt, closed_popup))
                return LRESULT { TRUE };
            return std::nullopt;
        }
        case WM_MOUSEHWHEEL:
        case WM_MOUSEWHEEL:
            // popup의 자리는 이번 frame element의 자리에서 왔다.
            // 내용이 스크롤되면 닻이 움직이므로 popup도 닫는 계기다 —
            // 안 닫으면 메뉴가 옛 자리에 떠 있게 된다.
            if (input_dismisses_popups())
                static_cast<void>(context_.dismiss_popups(popup_dismiss_reason::wheel_scrolled));
            if (post_pointer_message(message, word_parameter, long_parameter))
                return LRESULT { 0 };
            return std::nullopt;
        case WM_CAPTURECHANGED:
            if (pointer_capture_lost(long_parameter))
                cancel_captured_presses();
            return std::nullopt;
        case WM_SETCURSOR:
            // 비클라이언트(크기 조절 테두리)는 시스템에 맡긴다.
            if (LOWORD(long_parameter) != HTCLIENT)
                return std::nullopt;
            apply_cursor();
            return LRESULT { TRUE };
        case WM_TIMER:
            if (word_parameter == tsf_input_session::wait_timer_id)
            {
                if (text_input_ != nullptr)
                    text_input_->wait_elapsed();
                return LRESULT { 0 };
            }
            if (word_parameter != cursor_idle_timer_id)
                return std::nullopt;
            KillTimer(window_, cursor_idle_timer_id);
            hide_idle_cursor();
            return LRESULT { 0 };
        case WM_KEYUP:
            static_cast<void>(alt_tap_.key_up(word_parameter));
            if (word_parameter == VK_CONTROL)
                post_control_move(false);
            // TIP이 먼저 볼 기회를 준다.
            // 먹었으면 앱은 손대지 않는다.
            if (text_input_ != nullptr && text_input_->handle_key(message, word_parameter, long_parameter))
                return LRESULT { 0 };
            return std::nullopt;
        case WM_KEYDOWN:
            // Alt가 아닌 키의 누름은 Alt 단독의 무장을 푼다. Ctrl을 쥔 채 누른 Alt도 여기로 와 무장하지 않는다.
            alt_tap_.key_down(word_parameter, (long_parameter & (LPARAM { 1 } << 30)) != 0, true, false);
            if (word_parameter == VK_CONTROL && (long_parameter & (LPARAM { 1 } << 30)) == 0)
                post_control_move(true);
            // 조합 키는 TIP의 것이다.
            // 먹지 않은 키만 앱의 단축키로 간다.
            //  - 메뉴 막대가 선 동안(`menu_keys`)은 TIP에 먼저 주지 않는다. 글자 키가 막대·메뉴의 접근 키다.
            if (text_input_ != nullptr && menu_keys_active() == false && text_input_->handle_key(message, word_parameter, long_parameter))
                return LRESULT { 0 };
            // popup이 떠 있는 동안의 Esc는 popup을 닫는 뜻이 먼저다.
            // 닫자는 메시지를 냈으면 키를 삼켜 앱 라우팅으로 가지 않는다.
            // 어느 popup도 닫자고 하지 않으면(전부 빈 액션) Esc는 그대로 앱으로 간다.
            if (word_parameter == VK_ESCAPE && input_dismisses_popups() && context_.dismiss_popups(popup_dismiss_reason::escape_key))
                return LRESULT { 0 };
            if (const std::uint64_t ticket { next_input_ticket() }; post_key_event(word_parameter, long_parameter, ticket))
            {
                // 입력기도 안다. 이 키의 결과가 돌아오기 전에 시작한 조합을 앱이 바꾼 글로 보고 버리지 않는다.
                if (text_input_ != nullptr)
                    text_input_->note_key(ticket);
                return LRESULT { 0 };
            }
            return std::nullopt;
        case WM_SYSKEYDOWN:
            // Alt 조합 키다 — 앱 단축키(Alt+X 등)를 같은 경로로 나른다.
            // Alt+Space(시스템 메뉴)는 caption chrome이 먼저 보고 여기까지 오지 않는다.
            // Alt+F4는 창 닫기라 삼키지 않고 시스템에 맡긴다.
            //  - 키 잡기 모드에서는 Alt+F4·Alt+Space도 잡는 칸의 것이다. 단축키를 고르다 창이 닫히면 안 된다.
            //    잡는 칸은 그것이 시스템 예약 키라는 것을 보여 준다 (`system_reserved_chord`).
            // 막대의 Alt 단독 추적과 앱 조합의 처리 보고를 함께 유지한다. 막대를 세울 키를 보내기 전에는 조합을 확정한다.
            {
                const bool menu_bar { menu_bar_present() };
                const bool capturing { key_capturing() };
                alt_tap_.key_down(word_parameter, (long_parameter & (LPARAM { 1 } << 30)) != 0, (GetKeyState(VK_CONTROL) & 0x8000) != 0, menu_bar && capturing == false);
                if (menu_bar && capturing == false
                    && (word_parameter == VK_F10 || (word_parameter >= 'A' && word_parameter <= 'Z') || (word_parameter >= '0' && word_parameter <= '9')))
                    commit_composition_before_press();
                // 새 Alt의 뗌을 이전 조합의 보고가 삼키지 않게 한다.
                if (word_parameter == VK_MENU && (long_parameter & (LPARAM { 1 } << 30)) == 0)
                    alt_chord_.reset();
                if (word_parameter != VK_F4 || capturing)
                {
                    const std::uint64_t ticket { capturing ? 0 : next_input_ticket() };
                    if (post_key_event(word_parameter, long_parameter, ticket))
                    {
                        if (ticket != 0)
                            alt_chord_ = alt_chord { ticket };
                        if (text_input_ != nullptr)
                            text_input_->note_key(ticket);
                        return LRESULT { 0 };
                    }
                }
            }
            return std::nullopt;
        case WM_SYSKEYUP:
        case WM_SYSCHAR:
            // Alt를 홀로 뗐으면 막대를 세우는 키를 보낸다. 조합 중이면 먼저 확정한다 (누름 전 확정과 같다).
            if (message == WM_SYSKEYUP && alt_tap_.key_up(word_parameter))
            {
                commit_composition_before_press();
                post_alt_tap();
            }
            // 키 잡기 모드와 막대가 있는 창에서 Alt를 떼면 메뉴 모드(SC_KEYMENU)로 들어가 다음 키를 OS가 가져간다. 그것을 막는다.
            // 막대가 있으면 Alt+글자의 `WM_SYSCHAR`도 삼켜 경고음을 막는다 (`swallow_system_key`).
            if (swallow_system_key(message, word_parameter, menu_bar_present(), key_capturing()))
                return LRESULT { 0 };
            if (hold_alt_chord_message(message, word_parameter, long_parameter))
                return LRESULT { 0 };
            return std::nullopt;
        case WM_IME_SETCONTEXT:
            // TSF가 조합을 그리므로 시스템 조합 창 UI를 끈다.
            // 켜 두면 같은 글자가 두 번 그려진다.
            return DefWindowProcW(window_, message, word_parameter, long_parameter & ~static_cast<LPARAM>(ISC_SHOWUICOMPOSITIONWINDOW));
        case WM_CHAR:
            // BMP 밖 문자는 surrogate **쌍**으로 두 번에 나눠 오므로 앞쪽을
            // 잠시 들고 있다가 뒤쪽이 오면 합쳐 codepoint 하나로 보낸다.
            //
            // 조합 중에는 흘리지 않는다.
            //  - 확정 글은 TSF가 이미 보냈고, 여기서 또 넣으면 같은 글자가 두 번 들어간다.
            if (text_input_ != nullptr && text_input_->composing())
                return LRESULT { 0 };
            if (app_host* const host { context_.host() }; host != nullptr)
            {
                if (const std::optional<char32_t> codepoint { merge_utf16_code_unit(pending_high_surrogate_, static_cast<char16_t>(word_parameter)) }; codepoint.has_value())
                {
                    const std::uint64_t ticket { next_input_ticket() };
                    host->post_raw_input(character_typed_event { *codepoint, std::chrono::steady_clock::now(), ticket });
                    // 입력기도 이 글자를 안다. 다음 음절의 조합이 앱보다 먼저 시작해도 글자 뒤에 선다.
                    //  - controller가 버리는 글자(키 잡기, 메뉴 막대)는 칸에 닿지 않는다.
                    if (text_input_ != nullptr && key_capturing() == false && menu_keys_active() == false)
                        text_input_->note_typed_character(*codepoint, ticket);
                }
                return LRESULT { 0 };
            }
            return std::nullopt;
        case WM_SETFOCUS:
            // 웹뷰에서 돌아온 것이면 잃은 적이 없다. 알린 적도 없으므로 알리지 않는다.
            if (webview_focused_)
            {
                webview_focused_ = false;
                if (text_input_ != nullptr)
                    text_input_->set_window_focused(true);
                return LRESULT { 0 };
            }
            // 창 focus만 돌아왔다고 text focus를 복구하지 않는다.
            // 새 text focus는 사용자가 텍스트 박스를 다시 눌러야 생긴다.
            if (text_input_ != nullptr)
                text_input_->set_window_focused(true);
            // input thread에는 **활성 표면이 바뀌었다**고 알린다. 초점을 세우는
            // 것이 아니라 가둠 진입이 고를 tree를 정하는 값이다
            // (active-surface-design.md).
            context_.surface_focus_gained(id_);
            return std::nullopt;
        case WM_KILLFOCUS:
            // **웹뷰가 가져간 초점은 창이 초점을 잃은 것이 아니다.**
            // 이 저장소에는 웹뷰 말고 자식 창이 없으므로 "자식이 가져갔는가"가 곧
            // 그 판정이다. 창은 여전히 활성이라 popup도 살아 있어야 하고, TSF
            // composition도 끝내지 않는다 — 끝내면 캐럿이 영영 사라진다.
            if (const HWND taker { reinterpret_cast<HWND>(word_parameter) }; window_ != nullptr && taker != nullptr && IsChild(window_, taker) != FALSE)
            {
                webview_focused_ = true;
                return LRESULT { 0 };
            }
            // 초점을 잃은 창 위의 커서는 다른 창의 일을 보러 가는 중이다. 감춘 채 두지 않는다.
            reveal_idle_cursor(true);
            // 쥔 Alt의 뗌은 다른 창에서 난다. 돌아와 받은 뗌을 Alt 단독으로 읽지 않는다.
            alt_tap_.cancel();
            // 먼저 이전 target이 살아 있을 때 실제 TSF composition을 끝낸다.
            // 그 뒤 input thread에도 알려 이 표면의 text focus를 거둔다.
            if (text_input_ != nullptr)
                text_input_->set_window_focused(false);
            // 이 표면에 붙은 popup의 초점도 함께 거둔다 — popup은 자기 focus가
            // 없어 이 창의 keyboard focus에 얹혀 있었다. 어느 popup이 붙어
            // 있는지는 소유자만 안다 (popup-ime-design.md).
            context_.surface_focus_lost(id_);
            return std::nullopt;
        case WM_GETOBJECT:
            // 언제든 오는 OS 질문은 표면이 든 최신 값으로 답한다.
            // UIA 밖의 질문(다른 object id)은 기본 처리에 맡긴다.
            if (window_ != nullptr && static_cast<LONG>(long_parameter) == static_cast<LONG>(UiaRootObjectId))
            {
                if (uia_root_ == nullptr)
                    uia_root_ = new uia_root_provider { *this };
                // 기준선이 없으면 현재 발행본으로 초기화한다.
                // SendMessage 재진입 경로이므로 여기서는 변경 알림을 보내지 않는다.
                // 첫 WM_GETOBJECT가 첫 frame 전에 올 수 있어 매 조회마다 초기화를 시도한다.
                seed_accessibility_baseline();
                return UiaReturnRawElementProvider(window_, word_parameter, long_parameter, uia_root_);
            }
            return std::nullopt;
        case access_dispatch_message: {
            // 계획은 이미 끝났다. 여기서는 통상 규칙대로 배분만 한다.
            std::vector<input_action> pending {};
            pending.swap(pending_access_actions_);
            // 액션을 받은 쪽이 이 표면을 없애도 되게 `this`를 읽지 않는다 (`file_drag_dropped`).
            surface_context& owner { context_ };
            for (input_action& action : pending)
                owner.dispatch_action(std::move(action));
            return LRESULT { 0 };
        }
        case WM_ERASEBKGND:
            return LRESULT { 1 };
        case WM_PAINT: {
            std::u8string error {};
            bool rendered { false };
            {
                const paint_scope paint { window_ };
                rendered = render(error);
            }
            if (rendered)
                render_failing_ = false;
            else
                report_render_failure(error);
            return LRESULT { 0 };
        }
        default:
            return std::nullopt;
        }
    }

    bool window_surface::build_frame(frame_state& state, std::shared_ptr<const ui_frame>& frame, sk_sp<SkTypeface>& code, const bool presenting, std::u8string& error)
    {
        RECT client {};
        if (GetClientRect(window_, &client) == FALSE)
        {
            error = u8"Failed to read the client area before rendering.";
            return false;
        }

        state.width = std::max(1L, client.right - client.left);
        state.height = std::max(1L, client.bottom - client.top);
        state.dpi_scale = static_cast<float>(dpi_) / 96.0F;
        // 최대화는 OS에 묻는다. 전체 화면은 여기서 알 수 없는 상태라 기본값(거짓)으로
        // 두고, 그 상태를 든 표면이 `prepare_frame`에서 둘을 한 모드로 함께 세운다
        // (`caption_surface::prepare_frame` — 둘이 동시에 참이 되지 않는 자리다).
        state.maximized = IsZoomed(window_) != FALSE;
        state.backdrop = backdrop_active();
        begin_frame(state, presenting);

        if (app_host* const host { context_.host() }; host != nullptr)
        {
            frame = host->acquire_frame();
            // **이 표면이 볼 상호작용 상태다.** 발행본은 하나이고 모든 표면이
            // 같은 것을 집으므로, 남의 표면에서 난 hover·눌림·초점·메뉴 강조·
            // 끌기를 여기서 지운다 — `ui_element_id`는 tree 안에서만 안정적이라
            // 두 표면에 같은 id가 사는 것이 유효하다 (multi-window-design.md).
            //  - 거르는 자리가 여기인 이유: 표면 id를 아는 것은 이쪽뿐이다.
            //    `ui_tree::draw`도 element도 자기가 어느 창에 그려지는지 모른다.
            //  - **`prepare_frame`보다 먼저다.** caption 표면은 비클라이언트
            //    hover를 그 뒤에 얹으므로, 순서가 뒤집히면 방금 얹은 것이 도로
            //    지워진다.
            state.interaction = interaction_for_surface(host->acquire_interaction(), id_);
        }
        state.prefer_latest_presentation = id_.empty() && frame && frame->prefer_latest_presentation;
        code = context_.apply_frame_appearance(state, frame.get());
        state.tree = tree_.get();
        prepare_frame(state);
        // `apply_frame_appearance`는 tree를 싣기 전이라 frame의 스타일을 본다. 표면마다 갈리는 값은 이 표면 tree의 것으로
        // 다시 건다 (`frame_style`의 차례). 줄바꿈 처리는 프로세스에 하나라 그리는 표면이 저마다 건다.
        set_single_line_break(frame_style(state).text.line_break);
        context_.apply_surface_appearance(id_, state);
        return true;
    }

    bool window_surface::render(std::u8string& error)
    {
        if (renderer_ == nullptr)
        {
            error = u8"The surface has no renderer.";
            return false;
        }

        frame_state state {};
        std::shared_ptr<const ui_frame> frame {};
        // typeface는 이 호출이 끝날 때까지 살아 있어야 한다.
        sk_sp<SkTypeface> code {};
        if (build_frame(state, frame, code, true, error) == false)
            return false;

        // 초점 변화는 언제나 발행본 게시로 오고 게시는 모든 표면을 깨우므로,
        // 그리는 길이 곧 알리는 길이다 (accessibility-design.md).
        //  - 열린 메뉴의 강조와 키보드로 선 메뉴 막대 항목도 알릴 초점이다 (`access_announced_focus`). 키보드
        //    초점(텍스트 칸)은 그대로이고 강조나 막대가 걷히면 다시 그 자리를 알린다.
        announce_accessibility_focus(accessibility_focus());
        // 웹뷰를 자리에 앉히고 비울 자리를 받는다. **`prepare_frame` 뒤라야 한다** —
        // 주 표면은 자기 tree를 거기서 집으므로, 앞에 두면 한 frame 낡은 tree에서
        // 자리표를 찾게 된다.
        composition_renderer* const composition { renderer_composition(*renderer_) };
        state.holes = context_.apply_webviews(id_, state.tree, composition, state.width, state.height);
        // 값·상태·구조 변경을 prepare_frame 뒤에 직전 접근성 발행본과 비교한다.
        // prepare_frame 전에 비교하면 주 표면이 이전 tree를 사용해 변경 알림을 놓친다.
        announce_accessibility_changes();
        // 글·caret·선택은 접근 발행본에 없어 따로 견준다. tree가 그대로여도 초점이 옮겨 가면 기준선이 바뀌므로 매번 부른다.
        if (uia_root_ != nullptr)
            uia_root_->announce_text(accessibility_action_focus());

        // 이 표면의 초점과 확정된 글이 바뀌었을 수 있다.
        // 조합 중에 앱이 글을 바꿨으면 session이 조합을 끝내고 앱의 글을 싣는다.
        if (text_input_ != nullptr)
            text_input_->synchronize();
        const std::optional<screen_bounds> placement { std::exchange(next_placement_, std::nullopt) };
        if (layered_renderer* const layered { renderer_layered(*renderer_) }; layered != nullptr)
            layered->place_next_frame(placement);
        if (renderer_->render(state, error) == false)
            return false;
        // 그리는 도중 CPU로 물러났으면 웹뷰를 숨기고 비웠던 자리를 다시 칠한다.
        if (composition != nullptr && renderer_composition(*renderer_) == nullptr)
        {
            static_cast<void>(context_.apply_webviews(id_, state.tree, nullptr, state.width, state.height));
            InvalidateRect(window_, nullptr, FALSE);
        }
        if (placement.has_value())
            placement_presented(*placement);

        // 그린 뒤에 모은다. 실패한 frame은 화면에 닿지 않았으므로 녹화에도 없다.
        if (recording_)
            collect_recorded_frame(state);
        return true;
    }

    bool window_surface::capture(const std::u8string& path, std::u8string& error)
    {
        if (window_ == nullptr)
        {
            error = u8"The surface has no window to capture.";
            return false;
        }

        frame_state state {};
        std::shared_ptr<const ui_frame> frame {};
        sk_sp<SkTypeface> code {};
        if (build_frame(state, frame, code, false, error) == false)
            return false;

        // 알리지 않는다. 캡처는 **보는 일**이라 접근성 발행본의 기준선을 옮기면
        // 다음 그리기가 그 사이의 변화를 놓친다 (`announce_accessibility_changes`는
        // 직전 발행본과 대조하고 그 자리에서 기준선을 새로 잡는다).
        SkBitmap image {};
        if (draw_to_bitmap(state, image, error) == false)
            return false;

        SkDynamicMemoryWStream memory {};
        if (SkWebpEncoder::Encode(&memory, image.pixmap(), lossless_webp_options()) == false)
        {
            error = u8"Failed to encode the capture.";
            return false;
        }
        return write_binary_file(path, *memory.detachAsData(), error);
    }

    bool window_surface::draw_to_bitmap(const frame_state& state, SkBitmap& image, std::u8string& error)
    {
        if (state.width <= 0 || state.height <= 0)
        {
            error = u8"The surface has no area to draw.";
            return false;
        }
        if (image.tryAllocPixels(SkImageInfo::MakeN32Premul(state.width, state.height)) == false)
        {
            error = u8"Failed to allocate the capture bitmap.";
            return false;
        }

        // 웹뷰 자리는 비우지 않는다. 그 그림은 합성이 우리 **아래**에 얹는 것이라
        // 어차피 담기지 않고, 구멍을 내면 그 자리가 검게 남는다.
        //
        // 렌더러가 부르는 것과 **같은 인자**다. codicon 자리에 code(고정폭) typeface를
        // 넘기면 캡션 버튼처럼 글리프로 그리는 것만 조용히 사라진다 — 나머지는
        // 멀쩡해서 그림을 눈으로 볼 때에야 드러난다.
        const SkSurfaceProps properties { 0, kRGB_H_SkPixelGeometry };
        SkCanvas canvas { image, properties };
        const sk_sp<SkTypeface> codicon { load_codicon_typeface() };
        const sk_sp<SkTypeface> ui { configured_ui_typeface() };
        draw_frame(canvas, codicon.get(), ui.get(), state);
        return true;
    }

    bool window_surface::start_recording(const std::u8string& path, std::u8string& error)
    {
        if (window_ == nullptr)
        {
            error = u8"The surface has no window to record.";
            return false;
        }
        if (recording_)
        {
            error = u8"The surface is already recording.";
            return false;
        }
        recorded_.clear();
        recording_path_ = path;
        recording_width_ = 0;
        recording_height_ = 0;
        recording_dropped_ = 0;
        recording_ = true;
        return true;
    }

    void window_surface::collect_recorded_frame(const frame_state& state)
    {
        // 첫 frame이 캔버스 크기를 정한다. 인코더는 모든 frame이 그 크기이기를
        // 요구하므로, 창 크기가 바뀐 동안의 frame은 담지 못한다 — 조용히 흘리지
        // 않고 세어 두었다가 멈출 때 알린다.
        if (recorded_.empty())
        {
            recording_width_ = state.width;
            recording_height_ = state.height;
        }
        else if (state.width != recording_width_ || state.height != recording_height_)
        {
            ++recording_dropped_;
            return;
        }

        recorded_frame frame {};
        if (std::u8string error {}; draw_to_bitmap(state, frame.image, error) == false)
        {
            ++recording_dropped_;
            return;
        }
        frame.time = std::chrono::steady_clock::now();
        recorded_.push_back(std::move(frame));
    }

    bool window_surface::stop_recording(std::u8string& error)
    {
        if (recording_ == false)
        {
            error = u8"The surface is not recording.";
            return false;
        }
        recording_ = false;
        const std::u8string path { std::move(recording_path_) };
        recording_path_.clear();
        std::vector<recorded_frame> frames {};
        frames.swap(recorded_);
        const std::size_t dropped { recording_dropped_ };
        recording_dropped_ = 0;

        if (frames.empty())
        {
            error = u8"The recording has no frames.";
            return false;
        }

        // 지속 시간은 **다음 frame까지의 간격**이다. 마지막 장은 이을 것이 없어
        // 직전 간격을 그대로 쓴다 (한 장뿐이면 한 frame 몫으로 친다).
        // 0ms는 인코더가 건너뛰므로 최소 1ms로 든다.
        std::vector<SkEncoder::Frame> encoded {};
        encoded.reserve(frames.size());
        for (std::size_t index = 0; index < frames.size(); ++index)
        {
            int duration { default_frame_milliseconds };
            if (index + 1u < frames.size())
                duration = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(frames[index + 1u].time - frames[index].time).count());
            else if (frames.size() > 1u)
                duration = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(frames.back().time - frames[frames.size() - 2u].time).count());
            encoded.push_back(SkEncoder::Frame { frames[index].image.pixmap(), std::max(1, duration) });
        }

        SkDynamicMemoryWStream memory {};
        if (SkWebpEncoder::EncodeAnimated(&memory, encoded, lossless_webp_options()) == false)
        {
            error = u8"Failed to encode the recording.";
            return false;
        }
        if (write_binary_file(path, *memory.detachAsData(), error) == false)
            return false;

        if (dropped > 0)
        {
            error = u8"The recording was written, but frames were dropped because the window size changed.";
            return false;
        }
        return true;
    }

    void window_surface::report_render_failure(const std::u8string& error)
    {
        if (std::exchange(render_failing_, true))
            context_.report_error(error);
        else
            context_.surface_render_failed(id_, error);
    }

    bool window_surface::post_pointer_message(const UINT message, const WPARAM word_parameter, const LPARAM long_parameter, const std::optional<bool> captured, const bool closed_popup)
    {
        app_host* const host { context_.host() };
        if (host == nullptr)
            return false;
        POINT point { GET_X_LPARAM(long_parameter), GET_Y_LPARAM(long_parameter) };
        // 휠의 lparam만 화면 좌표다.
        // 나머지는 이미 그 표면의 client 좌표다.
        if ((message == WM_MOUSEWHEEL || message == WM_MOUSEHWHEEL) && ScreenToClient(window_, &point) == FALSE)
            return false;

        // **웹뷰가 먼저다.** 그 자리의 포인터는 웹 콘텐츠의 것이고, 같은 포인터를
        // 양쪽에 주면 웹뷰 위에서 굴린 휠이 뒤의 목록도 함께 스크롤한다.
        //  - 자식 창이 0x0이라 마우스 메시지가 전부 우리에게 온다. 넘기지 않으면
        //    페이지는 아무것도 받지 못한다.
        if (context_.relay_webview_pointer(id_, message, word_parameter, point.x, point.y))
            return true;

        pointer_message translated {};
        translated.message = message;
        translated.word_parameter = word_parameter;
        translated.x = static_cast<float>(point.x);
        // 흘려 보이는 표면이면 tree의 자리로 옮긴다 (`content_offset_y`).
        translated.y = static_cast<float>(point.y + content_offset_y());
        translated.time = std::chrono::steady_clock::now();
        translated.surface = id_;
        // 이 메시지가 꺼내진 시점의 큐에 동기화된 상태다 (펜의 키 상태와 같은 규칙).
        translated.alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
        translated.scale = static_cast<float>(dpi_) / 96.0f;
        std::optional<raw_input_event> event { translate_pointer_message(translated) };
        if (event.has_value() == false)
            return false;
        if (auto* const pressed { std::get_if<pointer_pressed_event>(&*event) }; pressed != nullptr)
            pressed->closed_popup = closed_popup;
        // 휠의 점은 위에서 client로 옮겼다. 화면 자리는 이동·뗌만 싣는다.
        if (message != WM_MOUSEWHEEL && message != WM_MOUSEHWHEEL)
        {
            POINT screen { point };
            if (ClientToScreen(window_, &screen) != FALSE)
                annotate_pointer_event(*event, screen, captured.value_or(GetCapture() == window_));
        }
        host->post_raw_input(std::move(*event));
        return true;
    }

    void window_surface::annotate_pointer_event(raw_input_event& event, const POINT screen, const bool captured) const
    {
        auto* const moved { std::get_if<pointer_moved_event>(&event) };

        auto* const released { std::get_if<pointer_released_event>(&event) };
        if (moved == nullptr && (released == nullptr || released->cancelled))
            return;
        const screen_point point { static_cast<int>(screen.x), static_cast<int>(screen.y) };
        if (moved != nullptr)
            moved->screen = point;
        else
            released->screen = point;

        // 포인터 밑을 다시 찾는 것은 이 창이 포인터를 잡고 내부 끌기가 서 있을 때만이다. 그 밖에는 이벤트가 난 창이
        // 곧 포인터 밑이라 찾을 것이 없다.
        //  - 끌기는 input thread의 발행본으로 본다. 끌기가 선 바로 그 이동은 아직 발행 전이라 싣지 않는다 — 그 한 번은
        //    이벤트의 창과 좌표가 답한다.
        app_host* const host { context_.host() };
        if (host == nullptr || captured == false || IsWindowVisible(window_) == FALSE)
            return;
        const interaction_snapshot published { host->acquire_interaction() };
        if (published.drag.has_value() == false || published.drag->payload.external())
            return;
        pointer_over over {};
        const HWND hit { WindowFromPoint(screen) };
        const HWND root { hit != nullptr ? GetAncestor(hit, GA_ROOT) : nullptr };
        const window_surface* const under { root != nullptr ? context_.surface_of_window(root) : nullptr };
        POINT client { screen };
        if (under == nullptr || under->window() == nullptr || ScreenToClient(under->window(), &client) == FALSE)
            over.outside = true;
        else
        {
            over.surface = under->id();
            over.x = static_cast<float>(client.x);
            // tree의 자리다. 포인터 밑이 흘린 popup이면 그만큼 더한다 (`content_offset_y`).
            over.y = static_cast<float>(client.y + under->content_offset_y());
        }
        if (moved != nullptr)
            moved->over = std::move(over);
        else
            released->over = std::move(over);
    }

    void window_surface::capture_pointer() noexcept
    {
        SetCapture(window_);
        context_.set_pointer_capture_active(GetCapture() == window_);
    }

    void window_surface::release_pointer_capture() noexcept
    {
        context_.set_pointer_capture_active(false);
        ReleaseCapture();
    }

    bool window_surface::pointer_capture_lost(const LPARAM long_parameter) noexcept
    {
        if (context_.pointer_capture_active() == false || reinterpret_cast<HWND>(long_parameter) == window_)
            return false;
        context_.set_pointer_capture_active(false);
        return true;
    }

    void window_surface::cancel_captured_presses()
    {
        context_.cancel_webview_pointer(id_);
        for (const pointer_button button : { pointer_button::left, pointer_button::right, pointer_button::middle })
            post_cancelled_release(button);
    }

    void window_surface::cancel_pointer_press(const pointer_button button)
    {
        context_.cancel_webview_pointer(id_);
        post_cancelled_release(button);
    }

    void window_surface::post_cancelled_release(const pointer_button button)
    {
        app_host* const host { context_.host() };
        if (host == nullptr)
            return;
        pointer_released_event event {};
        event.x = -10000.0f;
        event.y = -10000.0f;
        event.button = button;
        event.time = std::chrono::steady_clock::now();
        event.surface = id_;
        event.cancelled = true;
        host->post_raw_input(std::move(event));
    }

    void window_surface::commit_composition_before_press()
    {
        // 확정은 이 호출 안에서 앱 inbox에 들어가고(`surface_tsf_host::post_edit`), 누름은 그 뒤에
        // `post_raw_input`으로 나간다. 그래서 controller가 낸 caret 이동이 확정 글 뒤에 적용된다.
        //  - controller는 아직 조합 중인 tree로 자리를 잰다. 칸이 조합 글(= 확정될 글)에서 재므로 offset이 맞는다.
        if (text_input_ != nullptr && text_input_->composing())
            text_input_->commit_composition();
    }

    bool window_surface::handle_pointer_message(const UINT message, const WPARAM word_parameter)
    {
        const std::uint32_t pointer_id { GET_POINTERID_WPARAM(word_parameter) };
        // 새 접촉은 언제나 새 시퀀스다. 캡처를 잃고 UP을 받지 못한 옛 기록을 지운다.
        if (message == WM_POINTERDOWN)
        {
            std::erase_if(pointer_owners_, [pointer_id](const auto& value) { return value.first == pointer_id; });
            std::erase_if(pen_frames_, [pointer_id](const auto& value) { return value.first == pointer_id; });
        }
        const auto owner_it { std::find_if(pointer_owners_.begin(), pointer_owners_.end(), [pointer_id](const auto& value) { return value.first == pointer_id; }) };
        const std::optional<pointer_owner> owner { owner_it != pointer_owners_.end() ? std::optional<pointer_owner> { owner_it->second } : std::nullopt };
        const auto forget = [this, pointer_id] { std::erase_if(pointer_owners_, [pointer_id](const auto& value) { return value.first == pointer_id; }); };

        // 이 값들은 받은 thread와 지금 메시지에만 매인다 — 받는 즉시 복사한다.
        // 조회가 접촉 도중 실패하면 그 접촉을 취소하고 남은 시퀀스를 삼킨다.
        // 처음부터 읽을 수 없는 것은 기본 처리에 맡긴다.
        POINTER_INPUT_TYPE type {};
        webview_pointer_input input {};
        input.message = message;
        bool read { GetPointerType(pointer_id, &type) != FALSE };
        if (read && type == PT_PEN)
        {
            read = GetPointerPenInfo(pointer_id, &input.pen) != FALSE;
            input.info = input.pen.pointerInfo;
        }
        else if (read && type == PT_TOUCH)
        {
            read = GetPointerTouchInfo(pointer_id, &input.touch) != FALSE;
            input.info = input.touch.pointerInfo;
        }
        else if (read)
        {
            // 마우스·터치패드는 지금의 마우스 메시지 경로가 받는다.
            return owner.has_value();
        }
        // 합성 포인터에서는 dwKeyStates가 0일 수 있다. 이 메시지가 꺼내진 시점의
        // 큐에 동기화된 키 상태를 함께 복사한다 (GetAsyncKeyState의 현재 상태가 아니다).
        if (read)
        {
            if ((GetKeyState(VK_SHIFT) & 0x8000) != 0)
                input.info.dwKeyStates |= POINTER_MOD_SHIFT;
            if ((GetKeyState(VK_CONTROL) & 0x8000) != 0)
                input.info.dwKeyStates |= POINTER_MOD_CTRL;
        }
        POINT client { input.info.ptPixelLocation };
        if (read == false || ScreenToClient(window_, &client) == FALSE)
        {
            if (owner.has_value() && *owner != pointer_owner::discarded)
                cancel_pointer_contact(pointer_id);
            if (owner.has_value() && message == WM_POINTERUP)
                forget();
            return owner.has_value();
        }
        const POINT surface_point { client };
        // 흘려 보이는 표면이면 tree의 자리로 옮긴다 (`content_offset_y` — 마우스와 같다).
        client.y += content_offset_y();
        input.client = client;
        input.screen_to_client = POINT { client.x - input.info.ptPixelLocation.x, client.y - input.info.ptPixelLocation.y };
        static_cast<void>(GetPointerDeviceRects(input.info.sourceDevice, &input.device_rect, &input.display_rect));
        const bool contact { (input.info.pointerFlags & POINTER_FLAG_INCONTACT) != 0 };
        const bool ends { message == WM_POINTERUP || (input.info.pointerFlags & POINTER_FLAG_CANCELED) != 0 };

        app_host* const host { context_.host() };
        // 이미 임자가 선 접촉은 끝까지 그 임자의 것이다.
        if (owner == pointer_owner::discarded || owner == pointer_owner::webview)
        {
            if (owner == pointer_owner::webview)
                static_cast<void>(context_.relay_webview_pointer_input(id_, input));
            if (ends)
                forget();
            return true;
        }
        if (handle_pointer_overlay(surface_point, message == WM_POINTERDOWN))
        {
            // 내용에서 시작했어도 가려진 영역에 닿은 접촉은 취소한다. 남은 시퀀스가 내용으로 다시 새지 않는다.
            if (owner.has_value())
                cancel_pointer_contact(pointer_id);
            else if (message == WM_POINTERDOWN)
                pointer_owners_.emplace_back(pointer_id, pointer_owner::discarded);
            if (host != nullptr)
                host->post_raw_input(pointer_left_event { id_, type == PT_PEN ? pointer_device::pen : pointer_device::touch });
            if (ends)
                forget();
            return true;
        }
        // 이 누름이 popup을 닫았는가다. 누름 이벤트에 싣는다 (`pointer_pressed_event::closed_popup`).
        bool closed_popup { false };
        if (owner.has_value() == false)
        {
            if (message == WM_POINTERDOWN)
            {
                // 펜·터치도 마우스 누름처럼 조합을 먼저 확정한다.
                commit_composition_before_press();
                // 이 표면 위의 누름은 popup 밖 누름이다 (마우스 누름과 같은 규칙). 닫았으면 아래에서 누름에 싣는다.
                closed_popup = input_dismisses_popups() && context_.dismiss_popups(popup_dismiss_reason::pointer_press_outside);
                // 접촉이 시작될 때 웹뷰와 luil UI 중 임자를 하나 고른다.
                if (context_.relay_webview_pointer_input(id_, input))
                {
                    pointer_owners_.emplace_back(pointer_id, pointer_owner::webview);
                    return true;
                }
                if (host == nullptr)
                    return false;
                pointer_owners_.emplace_back(pointer_id, pointer_owner::luil);
            }
            else if (contact)
            {
                // 시작을 보지 못한 접촉이다. 우리 것이 아니다.
                return false;
            }
            else
            {
                // 비접촉(펜 hover)·이탈은 자리로 매번 고른다. 웹뷰로 넘어가는
                // 순간 우리 hover를 한 번 거둔다.
                const bool on_webview { context_.relay_webview_pointer_input(id_, input) };
                const bool was_on_webview { std::find(webview_pen_hovers_.begin(), webview_pen_hovers_.end(), pointer_id) != webview_pen_hovers_.end() };
                if (on_webview && was_on_webview == false)
                {
                    webview_pen_hovers_.push_back(pointer_id);
                    if (host != nullptr)
                        host->post_raw_input(pointer_left_event { id_, pointer_device::pen });
                }
                if (on_webview == false || message == WM_POINTERLEAVE)
                    std::erase(webview_pen_hovers_, pointer_id);
                if (on_webview)
                    return true;
                if (host == nullptr)
                    return false;
            }
        }

        // 시각은 OS가 기록한 값을 공통 단조 시계로 옮긴다 — 큐에서 기다린 시간을
        // 접촉 시간으로 오인하면 빠른 쓸기가 길게 누르기가 된다.
        //  - 합쳐 온 과거 표본도 자기 기록 시각으로 옮기므로 같은 기준을 한 번 읽어 둔다.
        const std::chrono::steady_clock::time_point now { std::chrono::steady_clock::now() };
        LARGE_INTEGER now_count {};
        LARGE_INTEGER frequency {};
        const bool counter { QueryPerformanceCounter(&now_count) != FALSE && QueryPerformanceFrequency(&frequency) != FALSE };
        const DWORD now_tick { GetTickCount() };
        const auto time_of = [&](const POINTER_INFO& info) {
            if (info.PerformanceCount != 0u && counter)
                return pointer_counter_time(info.PerformanceCount, static_cast<std::uint64_t>(now_count.QuadPart), static_cast<std::uint64_t>(frequency.QuadPart), now);
            return pointer_tick_time(info.dwTime, now_tick, now);
        };
        const std::chrono::steady_clock::time_point time { time_of(input.info) };

        // 추적기가 쓰지 않는 메시지(ENTER)는 시퀀스를 소비만 하고 이벤트를 내지 않는다.
        const std::optional<pointer_phase> phase { pointer_phase_of(message) };
        pointer_sample sample {};
        sample.phase = phase.value_or(pointer_phase::update);
        sample.device = type == PT_PEN ? pointer_device::pen : pointer_device::touch;
        sample.pointer_id = pointer_id;
        sample.in_contact = contact;
        sample.canceled = (input.info.pointerFlags & POINTER_FLAG_CANCELED) != 0;
        sample.barrel = type == PT_PEN && (input.pen.penFlags & PEN_FLAG_BARREL) != 0;
        sample.eraser = type == PT_PEN && (input.pen.penFlags & (PEN_FLAG_ERASER | PEN_FLAG_INVERTED)) != 0;
        sample.shift = (input.info.dwKeyStates & POINTER_MOD_SHIFT) != 0;
        sample.control = (input.info.dwKeyStates & POINTER_MOD_CTRL) != 0;
        // 포인터 메시지는 Alt를 싣지 않는다 (POINTER_MOD_*에 없다).
        sample.alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
        sample.x = static_cast<float>(client.x);
        sample.y = static_cast<float>(client.y);
        sample.scale = static_cast<float>(dpi_) / 96.0F;
        sample.time = time;
        sample.surface = id_;
        if (type == PT_PEN)
        {
            const pen_values pen { pen_values_of(input.pen) };
            sample.pressure = pen.pressure;
            sample.tilt_x = pen.tilt_x;
            sample.tilt_y = pen.tilt_y;
        }
        const auto frame_it { std::find_if(pen_frames_.begin(), pen_frames_.end(), [pointer_id](const auto& value) { return value.first == pointer_id; }) };
        // 쥔 펜 접촉의 이동이면 합쳐 온 과거 표본을 현재 표본 앞에 오래된 것부터 보낸다 (ink-input-design.md).
        //  - 자리와 시각만 그 표본의 것이고 나머지(버튼·수식 키)는 현재 표본의 값이다. 기록 조회가 실패하면 현재 표본만이다.
        if (host != nullptr && type == PT_PEN && message == WM_POINTERUPDATE && contact && pointer_tracker_.in_contact(pointer_id) && input.info.historyCount > 1)
        {
            std::vector<POINTER_PEN_INFO> history(input.info.historyCount);
            UINT32 count { input.info.historyCount };
            if (GetPointerPenInfoHistory(pointer_id, &count, history.data()) != FALSE)
            {
                history.resize(std::min<std::size_t>(count, history.size()));
                const std::optional<std::uint32_t> last_frame { frame_it != pen_frames_.end() ? std::optional<std::uint32_t> { frame_it->second } : std::nullopt };
                for (const std::size_t index : pen_history_order(history, last_frame))
                {
                    const POINTER_PEN_INFO& entry { history[index] };
                    pointer_sample past { sample };
                    past.x = static_cast<float>(entry.pointerInfo.ptPixelLocation.x + input.screen_to_client.x);
                    past.y = static_cast<float>(entry.pointerInfo.ptPixelLocation.y + input.screen_to_client.y);
                    past.time = time_of(entry.pointerInfo);
                    const pen_values values { pen_values_of(entry) };
                    past.pressure = values.pressure;
                    past.tilt_x = values.tilt_x;
                    past.tilt_y = values.tilt_y;
                    for (raw_input_event& event : pointer_tracker_.accept(past))
                    {
                        annotate_pointer_event(event, entry.pointerInfo.ptPixelLocation, true);
                        host->post_raw_input(std::move(event));
                    }
                }
            }
        }
        if (host != nullptr && phase.has_value())
            for (raw_input_event& event : pointer_tracker_.accept(sample))
            {
                // 펜·손가락으로 끄는 탭도 다른 창에 놓을 수 있다. 포인터 메시지의 자리는 원래 화면 좌표다.
                //  - 이 길에 온 접촉은 이 창이 받은 것이라 끝날 때까지 이 창이 쥔다 (암묵 캡처).
                annotate_pointer_event(event, input.info.ptPixelLocation, true);
                if (auto* const pressed { std::get_if<pointer_pressed_event>(&event) }; pressed != nullptr)
                    pressed->closed_popup = closed_popup;
                host->post_raw_input(std::move(event));
            }
        if (type == PT_PEN)
        {
            if (frame_it != pen_frames_.end())
                frame_it->second = input.info.frameId;
            else
                pen_frames_.emplace_back(pointer_id, input.info.frameId);
        }
        if (ends)
        {
            forget();
            std::erase_if(pen_frames_, [pointer_id](const auto& value) { return value.first == pointer_id; });
        }
        // 펜은 메시지를 소비하므로 마우스 변환이 없다 — 커서를 여기서 맞춘다.
        if (type == PT_PEN && message == WM_POINTERUPDATE)
        {
            if ((input.info.pointerFlags & POINTER_FLAG_INRANGE) != 0)
                apply_cursor(surface_point);
            else
                apply_cursor();
        }
        return true;
    }

    void window_surface::cancel_pointer_contact(const std::uint32_t pointer_id)
    {
        const auto found { std::find_if(pointer_owners_.begin(), pointer_owners_.end(), [pointer_id](const auto& value) { return value.first == pointer_id; }) };
        if (found == pointer_owners_.end() || found->second == pointer_owner::discarded)
            return;
        if (found->second == pointer_owner::webview)
            context_.cancel_webview_pointer_input(id_, pointer_id);
        else if (app_host* const host { context_.host() }; host != nullptr)
            for (raw_input_event& event : pointer_tracker_.cancel(pointer_id, std::chrono::steady_clock::now(), id_))
                host->post_raw_input(std::move(event));
        else
            static_cast<void>(pointer_tracker_.cancel(pointer_id, std::chrono::steady_clock::now(), id_));
        found->second = pointer_owner::discarded;
    }

    bool window_surface::duplicate_pointer_mouse_message() const noexcept
    {
        // OS가 터치·펜에서 만든 마우스 메시지는 표식을 단다 (MI_WP_SIGNATURE).
        // 우리가 소비 중인 시퀀스가 있을 때의 것만 버린다 — 정상 마우스 입력과
        // 우리가 기본 처리에 맡긴 시퀀스의 변환은 그대로 받는다.
        constexpr LPARAM signature_mask { static_cast<LPARAM>(0xFFFFFF00) };
        constexpr LPARAM signature { static_cast<LPARAM>(0xFF515700) };
        return pointer_owners_.empty() == false && (GetMessageExtraInfo() & signature_mask) == signature;
    }

    bool window_surface::hold_alt_chord_message(const UINT message, const WPARAM word_parameter, const LPARAM long_parameter)
    {
        if (alt_chord_.has_value() == false)
            return false;
        alt_chord& chord { *alt_chord_ };
        const bool alt_released { message == WM_SYSKEYUP && word_parameter == VK_MENU };
        bool swallow { false };
        if (chord.handled.has_value())
            // 답이 왔다. 받은 조합이면 뒷 메시지를 삼키고, 아니면 지금까지처럼 기본 처리에 맡긴다.
            swallow = *chord.handled;
        else
        {
            // 답이 아직이다. 붙들어 두고 답에 맞춰 정리한다.
            chord.held.push_back(held_message { message, word_parameter, long_parameter });
            swallow = true;
        }
        if (alt_released)
        {
            chord.released = true;
            if (chord.handled.has_value())
                alt_chord_.reset();
        }
        return swallow;
    }

    bool window_surface::alt_chord_reported(const std::uint64_t ticket, const bool handled)
    {
        if (alt_chord_.has_value() == false || alt_chord_->ticket != ticket || alt_chord_->handled.has_value())
            return false;
        alt_chord_->handled = handled;
        std::vector<held_message> held { std::exchange(alt_chord_->held, {}) };
        const bool released { alt_chord_->released };
        if (released)
            alt_chord_.reset();
        // 아무도 받지 않은 조합이다. 붙든 메시지를 늦게라도 기본 처리에 넘긴다 — 붙들지 않았을 때와 같은 경고음·메뉴다.
        //  - 기본 처리는 시스템 메뉴의 모달 루프로 들어갈 수 있다. 그 안의 frame 대조가 이 표면을 없앨 수 있으므로
        //    여기서부터는 멤버를 만지지 않고 지역 값만 쓴다.
        const HWND window { window_ };
        if (handled == false && window != nullptr)
            for (const held_message& message : held)
                if (IsWindow(window) != FALSE)
                    static_cast<void>(DefWindowProcW(window, message.message, message.word_parameter, message.long_parameter));
        return true;
    }

    bool window_surface::post_key_event(const WPARAM virtual_key, const LPARAM long_parameter, const std::uint64_t report_ticket)
    {
        app_host* const host { context_.host() };
        if (host == nullptr)
            return false;
        const bool control { (GetKeyState(VK_CONTROL) & 0x8000) != 0 };
        const bool shift { (GetKeyState(VK_SHIFT) & 0x8000) != 0 };
        const bool alt { (GetKeyState(VK_MENU) & 0x8000) != 0 };
        key_code key { named_key_from_virtual(virtual_key) };
        if (key == key_code::none)
        {
            // 문자를 만드는 키인지는 layout이 안다 (번역은 layout을 모른다).
            // 죽은 키(dead key) 표시 비트는 무시한다.
            //  - 키 잡기 모드에서는 글자 키도 수정자 없이 키로 보낸다. 잡는 칸이 "N" 하나도 받아야 한다.
            //  - 메뉴 막대가 선 동안도 같다. 수식 키 없는 글자가 막대·메뉴의 접근 키다 (같은 글자의 문자는 controller가 버린다).
            const bool character_key { key_capturing() == false && menu_keys_active() == false && (MapVirtualKeyW(static_cast<UINT>(virtual_key), MAPVK_VK_TO_CHAR) & 0x7FFFFFFFu) != 0 };
            // 칸에 글을 치는 AltGr 키다. 글자는 `WM_CHAR`로 가므로 앱의 Ctrl+Alt 명령까지 실행하지 않는다.
            if (character_key && control && alt && typing_with_altgr(virtual_key, long_parameter))
                return false;
            key = modified_key_from_virtual(virtual_key, control, alt, character_key);
        }
        if (key == key_code::none)
            return false;
        // bit 30은 "이전에도 눌려 있었다" — 자동 반복이다.
        const bool repeat { (long_parameter & (1LL << 30)) != 0 };
        // 이 표면이 나른 키다 — 포인터·파일 끌기와 같은 표식이다.
        // 초점이 없을 때 Tab·Enter·Esc가 어느 tree에서 시작할지의 근거가 된다
        // (key-surface-routing-design.md).
        // 편집 역할은 비워 Windows 기본(Control)을 따르게 한다.
        key_pressed_event event { key, control, shift, alt, repeat, std::chrono::steady_clock::now(), id_ };
        event.meta = (GetKeyState(VK_LWIN) & 0x8000) != 0 || (GetKeyState(VK_RWIN) & 0x8000) != 0;
        event.report_ticket = report_ticket;
        host->post_raw_input(std::move(event));
        return true;
    }

    bool window_surface::typing_with_altgr(const WPARAM virtual_key, const LPARAM long_parameter) const
    {
        // 글을 받는 칸이 없으면 칠 글자도 없다. 그때의 조합은 지금까지처럼 단축키다.
        if (text_input_host_ == nullptr || text_input_host_->focused_text_target().has_value() == false || text_input_host_->committed_document().read_only)
            return false;
        BYTE state[256] {};
        if (GetKeyboardState(state) == FALSE)
            return false;
        // 셋째 비트를 세워 묻기만 한다. 세우지 않으면 앞서 누른 죽은 키의 상태가 이 물음에 쓰여 사라진다.
        constexpr UINT keep_keyboard_state { 1u << 2 };
        wchar_t characters[8] {};
        const int translated {
            ToUnicodeEx(static_cast<UINT>(virtual_key), static_cast<UINT>(HIWORD(long_parameter) & 0xFFu), state, characters, static_cast<int>(std::size(characters)), keep_keyboard_state, GetKeyboardLayout(0)),
        };
        return altgr_types_character((GetKeyState(VK_CONTROL) & 0x8000) != 0, (GetKeyState(VK_RMENU) & 0x8000) != 0, translated, characters[0]);
    }

    void window_surface::post_control_move(const bool control)
    {
        // Ctrl을 누르고 떼는 것만으로 편집 칸의 링크가 "지금 누르면 열린다"를 보인다 (`interaction_snapshot::pointer_control`).
        // controller는 그 상태를 포인터 이동에서 읽으므로 같은 자리의 이동을 다시 알린다. 같은 자리라 tooltip 시계는 서지 않는다.
        //  - 버튼을 누른 채면 끄는 중이다. 이동을 지어 끼우지 않는다.
        //  - 포인터가 이 창 위에 있을 때만이다. 키는 초점 창으로 오지만 포인터는 다른 창 위일 수 있다.
        if (window_ == nullptr || (GetKeyState(VK_LBUTTON) & 0x8000) != 0 || (GetKeyState(VK_RBUTTON) & 0x8000) != 0 || (GetKeyState(VK_MBUTTON) & 0x8000) != 0)
            return;
        POINT position {};
        if (GetCursorPos(&position) == FALSE || WindowFromPoint(position) != window_ || ScreenToClient(window_, &position) == FALSE)
            return;
        WPARAM keys { control ? WPARAM { MK_CONTROL } : WPARAM { 0 } };
        if ((GetKeyState(VK_SHIFT) & 0x8000) != 0)
            keys |= MK_SHIFT;
        static_cast<void>(post_pointer_message(WM_MOUSEMOVE, keys, MAKELPARAM(position.x, position.y)));
    }

    void window_surface::refresh_hover_cursor()
    {
        if (window_ == nullptr || GetCapture() != nullptr)
            return;
        POINT position {};
        if (GetCursorPos(&position) == FALSE || WindowFromPoint(position) != window_)
            return;
        // 크기 조절 테두리·캡션 끌기 자리는 시스템 모양이다 (`WM_SETCURSOR`와 같은 판정).
        if (SendMessageW(window_, WM_NCHITTEST, 0, MAKELPARAM(position.x, position.y)) != HTCLIENT)
            return;
        apply_cursor();
    }

    void window_surface::refresh_captured_cursor()
    {
        if (window_ == nullptr || GetCapture() != window_)
            return;
        // 끄는 포인터가 다른 창 위에 있으면 그 창의 tree가 그 창 좌표로 모양을 정한다 — 놓을 수 없는 자리의 금지
        // 모양도 그 창의 대상이 답한다. 이 창의 것으로 물으면 다른 창 위에서도 "창 밖" 모양이 된다.
        if (app_host* const host { context_.host() }; host != nullptr)
        {
            const interaction_snapshot published { host->acquire_interaction() };
            if (published.drag.has_value() && published.drag->outside == false && published.drag->pointer_on() != id_)
                if (const window_surface* const other { context_.surface_by_id(published.drag->pointer_on()) }; other != nullptr && other->window() != nullptr)
                {
                    apply_surface_cursor(other->window(), other->tree(), context_, other->id());
                    return;
                }
        }
        apply_cursor();
    }

    void window_surface::track_mouse_leave() noexcept
    {
        if (tracking_mouse_)
            return;
        TRACKMOUSEEVENT tracking {
            static_cast<DWORD>(sizeof(TRACKMOUSEEVENT)),
            TME_LEAVE,
            window_,
            HOVER_DEFAULT,
        };
        tracking_mouse_ = TrackMouseEvent(&tracking) != FALSE;
    }

    void window_surface::apply_cursor(const std::optional<POINT> client_position)
    {
        // 감춘 동안에는 누가 모양을 다시 걸어도(끌기가 끝남·tree 교체) 감춘 그대로다. 되돌리는 것은 움직임이다.
        if (cursor_idle_.hidden())
        {
            SetCursor(nullptr);
            return;
        }
        std::optional<POINT> position { client_position };
        POINT cursor {};
        if (position.has_value() == false && GetCursorPos(&cursor) != FALSE && ScreenToClient(window_, &cursor) != FALSE)
            position = cursor;
        if (position.has_value())
        {
            if (const std::optional<rect_f> viewport { content_viewport() }; viewport.has_value() && viewport->contains(static_cast<float>(position->x), static_cast<float>(position->y)) == false)
            {
                SetCursor(LoadCursorW(nullptr, IDC_ARROW));
                return;
            }
            // 웹뷰 위에서는 페이지가 정한 모양이다. 자리는 웹뷰로 포인터를 넘길 때처럼 표면 client 좌표다.
            if (const std::optional<HCURSOR> page { context_.webview_cursor(id_, position->x, position->y, GetCapture() == window_) }; page.has_value())
            {
                SetCursor(*page);
                return;
            }
            // 흘려 보이는 표면이면 tree의 자리로 묻는다 (`content_offset_y`).
            position->y += content_offset_y();
        }
        apply_surface_cursor(window_, tree_.get(), context_, id_, position);
    }

    bool window_surface::key_capturing() const
    {
        app_host* const host { context_.host() };
        return host != nullptr && host->acquire_interaction().key_capture;
    }

    bool window_surface::menu_keys_active() const
    {
        app_host* const host { context_.host() };
        return host != nullptr && host->acquire_interaction().menu_keys;
    }

    bool window_surface::menu_bar_present() const
    {
        // 모드는 발행된 상호작용을 보고(`key_capturing`), 막대가 있는지는 게시된 tree를 본다 (`caption_band_in`처럼).
        return tree_ != nullptr && active_menu_bar(*tree_) != nullptr;
    }

    void window_surface::cancel_alt_tap() noexcept
    {
        alt_tap_.cancel();
    }

    void window_surface::post_alt_tap()
    {
        app_host* const host { context_.host() };
        if (host == nullptr)
            return;
        // Alt를 뗀 뒤라 Alt는 눌려 있지 않다. 다른 수식 키가 함께였다면 무장이 이미 풀렸다.
        key_pressed_event event { key_code::alt_tap };
        event.time = std::chrono::steady_clock::now();
        event.surface = id_;
        host->post_raw_input(std::move(event));
    }

    void window_surface::note_pointer_activity(const std::optional<POINT> client_position, const bool pressed)
    {
        if (client_position.has_value())
        {
            // 같은 자리의 이동 메시지는 창이 움직이거나 덮개가 걷힐 때 OS가 다시 보낸 것이다.
            if (pressed == false && cursor_idle_point_.has_value() && cursor_idle_point_->x == client_position->x && cursor_idle_point_->y == client_position->y)
                return;
            cursor_idle_point_ = client_position;
        }
        if (cursor_idle_.activity(std::chrono::steady_clock::now()))
            apply_cursor(client_position);
        schedule_cursor_idle();
    }

    void window_surface::schedule_cursor_idle()
    {
        if (window_ == nullptr)
            return;
        KillTimer(window_, cursor_idle_timer_id);
        std::chrono::milliseconds delay { 0 };
        if (tree_ != nullptr && cursor_idle_point_.has_value())
            delay = tree_->cursor_idle_hide_at(static_cast<float>(cursor_idle_point_->x), static_cast<float>(cursor_idle_point_->y));
        const std::chrono::steady_clock::time_point now { std::chrono::steady_clock::now() };
        // 정책이 빠졌으면 되돌리고, 새로 섰으면 시계를 지금부터 잰다.
        if (delay <= std::chrono::milliseconds { 0 })
            reveal_idle_cursor(true);
        else if (cursor_idle_delay_ <= std::chrono::milliseconds { 0 })
            cursor_idle_.restart(now);
        cursor_idle_delay_ = delay;
        if (const std::optional<std::chrono::steady_clock::time_point> deadline { cursor_idle_.deadline(delay) }; deadline.has_value())
        {
            const auto remaining { std::chrono::ceil<std::chrono::milliseconds>(*deadline - now).count() };
            SetTimer(window_, cursor_idle_timer_id, static_cast<UINT>(std::max<long long>(remaining, USER_TIMER_MINIMUM)), nullptr);
        }
    }

    void window_surface::reveal_idle_cursor(const bool apply)
    {
        if (window_ != nullptr)
            KillTimer(window_, cursor_idle_timer_id);
        if (cursor_idle_.reveal() && apply)
            apply_cursor(cursor_idle_point_);
    }

    void window_surface::hide_idle_cursor()
    {
        if (tree_ == nullptr || cursor_idle_point_.has_value() == false)
            return;
        // 누른 채 멈춘 포인터(끌기를 붙잡고 있다)는 멈춘 것이 아니다.
        if (GetKeyState(VK_LBUTTON) < 0 || GetKeyState(VK_RBUTTON) < 0 || GetKeyState(VK_MBUTTON) < 0)
        {
            static_cast<void>(cursor_idle_.activity(std::chrono::steady_clock::now()));
            schedule_cursor_idle();
            return;
        }
        const std::chrono::milliseconds delay { tree_->cursor_idle_hide_at(static_cast<float>(cursor_idle_point_->x), static_cast<float>(cursor_idle_point_->y)) };
        if (cursor_idle_.hide_if_due(std::chrono::steady_clock::now(), delay))
            SetCursor(nullptr);
        else
            schedule_cursor_idle();
    }

    surface_tsf_host::surface_tsf_host(surface_context& context, const window_surface& surface) noexcept
        : context_ { &context }
        , surface_ { &surface }
    {
    }

    // 이 host가 TSF로 대신 볼 표면이다.
    // popup은 keyboard focus를 받지 못해 자기 session이 없으므로, 자기에게
    // 붙은 popup에 초점이 있으면 앵커인 이 표면이 대신 본다
    // (popup-ime-design.md).
    const window_surface* surface_tsf_host::text_surface() const
    {
        if (context_->host() == nullptr)
            return nullptr;
        const std::u8string focused { context_->host()->acquire_interaction().focused_surface };
        if (focused == surface_->id())
            return surface_;
        // 그 밖의 표면은 그 표면의 몫이다 — 붙은 popup만 대신 본다.
        return context_->anchored_popup(surface_->id(), focused);
    }

    std::optional<text_input_target> surface_tsf_host::focused_text_target() const
    {
        if (context_->host() == nullptr || context_->policy() == nullptr || text_surface() == nullptr)
            return std::nullopt;
        // **웹뷰가 Win32 초점을 쥐고 있으면 TSF를 양보한다.**
        //
        // WebView2는 우리 스레드의 **같은** thread manager에 자기 document manager를
        // 얹는다. 그동안 우리가 초점을 가져오면 `SetFocus`가 S_OK로 성공하면서
        // 웹뷰의 IME가 조용히 죽는다 — 한글 조합 중이면 이어 친 키가 날 라틴으로
        // 들어간다.
        //  - 오류가 아니라 조용한 양보다. 웹뷰가 자기 IME를 갖는 것이 옳고, 우리가
        //    되찾을 계기는 사용자가 우리 쪽을 누르는 것뿐이다.
        if (surface_ != nullptr && surface_->webview_has_focus())
            return std::nullopt;
        // TSF가 창 메시지 밖에서도 부른다. 앱의 함수가 던진 것은 이 창구의 함수마다 여기서 거둔다. 예외가 TSF의 COM을
        // 거슬러 가면 TSF가 잠금의 끝을 보지 못해 뒤의 입력이 앱에 닿지 않는다.
        try
        {
            return context_->policy()->text_target_of(context_->host()->acquire_interaction().focused_input.kind);
        }
        catch (...)
        {
            report_app_failure(*context_, u8"The text target policy threw an exception.");
            return std::nullopt;
        }
    }

    shadow_document surface_tsf_host::committed_document() const
    {
        const window_surface* surface { nullptr };
        const ui_element* element { nullptr };
        const auto answered_here = [&] { return answered_.has_value() && answered_->element == element->id() && answered_->surface == surface->id(); };
        try
        {
            surface = text_surface();
            element = surface != nullptr ? focused_element(*surface) : nullptr;
            if (element == nullptr)
                return {};
            const std::optional<text_input_snapshot> value { element->text_input() };
            if (value.has_value() == false)
                return {};
            if (answered_here())
                answered_->secret = value->secret;
            else
                answered_ = answered_field { surface->id(), element->id(), value->secret };
            shadow_document document { std::u8string { value->text }, value->caret, value->anchor, value->applied_sequence };
            document.secret = value->secret;
            document.multiline = value->multiline;
            document.read_only = value->read_only;
            return document;
        }
        catch (...)
        {
            // 무엇이 든 칸인지 모른다.
            //  - 쓸 수 있는 빈 글로 답하면 다음 확정이 그 위에 선다.
            //  - 암호 칸이 아니라고 답하면 창의 입력기가 다시 붙어 암호를 조합 창에 띄운다. 언제나 암호 칸이라고 답하면 한 번
            //    던진 보통 칸의 조합이 끊긴다. 그 칸의 마지막 답을 따르고, 답한 적이 없으면 암호 칸으로 다룬다.
            shadow_document unknown {};
            unknown.read_only = true;
            unknown.read_failed = true;
            unknown.secret = element == nullptr || answered_here() == false || answered_->secret;
            report_app_failure(*context_, u8"The focused text element threw an exception.");
            return unknown;
        }
    }

    // 그림자 문서의 byte 구간이 그 element가 사는 표면에서 차지하는 자리다.
    // 글꼴 크기·안쪽 여백·가로 스크롤은 element가 계산한다
    // (`ui_element::text_span_bounds`) — 여기서 상수를 다시 들면
    // element가 값을 바꿀 때 후보 창 자리만 조용히 틀어진다.
    std::optional<rect_f> surface_tsf_host::text_rect(const shadow_document& document, const std::size_t begin, const std::size_t end) const
    {
        try
        {
            const window_surface* const surface { text_surface() };
            const ui_element* const element { surface != nullptr ? focused_element(*surface) : nullptr };
            if (element == nullptr)
                return std::nullopt;

            text_measurer measure {};
            measure = [](const std::u8string_view text, const float pixel_size) {
                const SkFont font { configured_ui_typeface(), pixel_size };
                return measure_text(text, font);
            };
            return element->text_span_bounds(text_span_query { document.text, document.caret, begin, end }, measure);
        }
        catch (...)
        {
            report_app_failure(*context_, u8"The focused text element threw an exception.");
            return std::nullopt;
        }
    }

    // 화면으로 옮기는 창은 **그 element가 사는 표면**의 창이다.
    // element가 재는 것은 자기 tree의 좌표라, popup에 초점이 있는데 앵커 창으로
    // 옮기면 후보 창이 popup 자리만큼 어긋난다 (popup-ime-design.md).
    std::optional<RECT> surface_tsf_host::text_screen_rect(const shadow_document& document, const std::size_t begin, const std::size_t end) const
    {
        try
        {
            const window_surface* const surface { text_surface() };
            std::optional<rect_f> span { text_rect(document, begin, end) };
            if (surface == nullptr || span.has_value() == false)
                return std::nullopt;
            span = static_cast<const uia_surface_host&>(*surface).accessibility_client_bounds(*span);
            if (span.has_value() == false)
                return std::nullopt;

            POINT top_left { static_cast<LONG>(span->x), static_cast<LONG>(span->y) };
            POINT bottom_right { static_cast<LONG>(span->x + span->width), static_cast<LONG>(span->y + span->height) };
            if (bottom_right.x < top_left.x)
                bottom_right.x = top_left.x;
            if (ClientToScreen(surface->window(), &top_left) == FALSE || ClientToScreen(surface->window(), &bottom_right) == FALSE)
                return std::nullopt;
            return RECT { top_left.x, top_left.y, bottom_right.x, bottom_right.y };
        }
        catch (...)
        {
            report_app_failure(*context_, u8"The focused text element threw an exception.");
            return std::nullopt;
        }
    }

    void surface_tsf_host::post_composition(text_composition_event event)
    {
        // 배분하는 동안 앱이 이 표면을 없앨 수 있다. 문맥은 창이 들고 있어 이 창구보다 오래 산다.
        surface_context& context { *context_ };
        try
        {
            if (context.policy() != nullptr)
                context.dispatch_action(context.policy()->make_text_composition_action(std::move(event)));
        }
        catch (...)
        {
            report_app_failure(context, u8"The text composition policy threw an exception.");
        }
    }

    void surface_tsf_host::post_edit(text_edit_request request)
    {
        surface_context& context { *context_ };
        try
        {
            if (focused_text_target() == request.target && committed_document().read_only)
                return;
            if (context.policy() != nullptr)
                context.dispatch_action(context.policy()->make_text_edit_action(std::move(request)));
        }
        catch (...)
        {
            report_app_failure(context, u8"The text edit policy threw an exception.");
        }
    }

    std::uint64_t surface_tsf_host::posted_ticket() const
    {
        return context_->host() != nullptr ? context_->host()->posted_app_message_ticket() : 0;
    }

    std::uint64_t surface_tsf_host::handled_ticket() const
    {
        const window_surface* const surface { text_surface() };
        return surface != nullptr ? surface->tree_ticket() : 0;
    }

    const ui_element* surface_tsf_host::focused_element(const window_surface& surface) const
    {
        if (focused_text_target().has_value() == false || surface.tree() == nullptr)
            return nullptr;
        return surface.tree()->find(context_->host()->acquire_interaction().focused_input);
    }
}

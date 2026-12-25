#pragma once

#include "host/cursor_idle.h"
#include "host/frame_state.h"
#include "luil/app/app_host.h"
#include "luil/app/renderer_policy.h"
#include "luil/ui/ui_tree.h"
#include "luil/win32/win32_window.h"
#include "win32/backdrop.h"
#include "win32/skia_renderer.h"
#include "win32/surface_input.h"
#include "win32/uia_provider.h"
#include "win32/win32_drop.h"
#include "win32/win32_tsf_input.h"
#include "win32/window_messages.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkTypeface.h"

#include <windows.h>

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

// 표면은 포인터로만 나른다 — dcomp.h는 실제로 합성을 세우는 자리에서만 든다.
struct IDCompositionDevice;

namespace luil::win32 {
    class surface_context;

    // 표면 하나의 포인터 모양을 그 창에 적용한다.
    // 어느 모양인지는 그 표면의 tree가 정하고, 실제 커서로 옮기는 것은
    // 소비자가 준 해석기(`window_config::resolve_cursor`)다 —
    // 없거나 던지거나 빈 핸들을 돌려주면 라이브러리의 기본 매핑으로 물러선다.
    //  - `surface`는 그 표면의 id다 (주 창은 빈 문자열). 상호작용 발행본을
    //    그리기와 같은 규칙으로 걸러 묻는다 (`interaction_for_surface`).
    //  - `client_position`은 펜 메시지의 물리 client 좌표다. 없으면 마우스 위치로 묻는다.
    void apply_surface_cursor(HWND window, const ui_tree* tree, surface_context& context, const std::u8string& surface, std::optional<POINT> client_position = std::nullopt);

    class window_surface;

    // 표면 여럿이 함께 보는 창 전체의 상태다.
    // 주 창(`application_window`)이 구현하고 표면들은 참조로만 받는다.
    // 표면이 서로를, 또는 소유자를 직접 알지 않게 하는 경계다
    // (win32-surface-design.md).
    class surface_context
    {
    public:
        surface_context() = default;
        surface_context(const surface_context&) = delete;
        surface_context(surface_context&&) = delete;
        surface_context& operator=(const surface_context&) = delete;
        surface_context& operator=(surface_context&&) = delete;
        virtual ~surface_context() = default;

        // 스레드 조립체다.
        // 아직 없으면 nullptr다 (smoke 모드·조립 전).
        [[nodiscard]] virtual app_host* host() noexcept = 0;
        [[nodiscard]] virtual const window_config& config() const noexcept = 0;
        // 앱이 꽂은 상호작용 정책이다 (텍스트 대상 해석·편집 메시지 factory).
        [[nodiscard]] virtual interaction_policy* policy() noexcept = 0;

        // Direct3D 제시가 붙을 DirectComposition device다.
        // 아직 없으면 만들고, 만들 수 없으면 nullptr다 (그러면 Direct3D 렌더러가
        // 서지 않아 automatic 모드는 CPU로 물러선다).
        //  - 포인터 캡처 플래그와 같은 자리다 — **프로세스에 하나뿐인 자원**이라
        //    표면마다 갖는 것이 틀렸다 (win32-surface-design.md). 창별로 갖는
        //    것은 target·visual·스왑체인이고 device는 소유자 하나가 든다
        //    (webview-composition-design.md).
        [[nodiscard]] virtual IDCompositionDevice* composition_device(std::u8string& error) noexcept = 0;

        // 이 표면의 웹뷰들을 자리에 앉히고, 이번 frame에 **비울** 사각형들을 답한다.
        //
        // 자리는 tree의 자리표가 정하므로 그리기 직전에야 알 수 있다 — 그래서
        // 대조(수명)와 달리 이것은 표면마다 render 안에서 불린다.
        //  - `composition`은 이 표면에서 합성 층을 제공한다. nullptr이면(CPU 백엔드)
        //    웹뷰가 설 자리가 없어 아무것도 앉히지 않고 빈 span을 답한다.
        //  - 돌려준 span은 **다음 호출까지만** 유효하다. 표면 하나를 그리는 동안만
        //    쓰이고, 그리기가 끝나면 다음 표면이 같은 자리를 다시 채운다.
        [[nodiscard]] virtual std::span<const pixel_rect> apply_webviews(const std::u8string& surface, const ui_tree* tree, composition_renderer* composition, int client_width, int client_height) = 0;

        // 이 표면의 웹뷰가 이 포인터를 가져갔는가.
        // 참이면 우리 tree는 그것을 보지 않는다 — 같은 포인터를 양쪽에 주면 웹뷰
        // 위에서 굴린 휠이 뒤의 목록도 함께 스크롤한다.
        [[nodiscard]] virtual bool relay_webview_pointer(const std::u8string& surface, UINT message, WPARAM word_parameter, int client_x, int client_y) = 0;
        // 이 표면의 이 자리에서 웹뷰가 원하는 커서다 (`webview_host::cursor_at`). 값이 없으면 tree가 정한다.
        //  - 기본은 없다 — 웹뷰를 모르는 test 대역이 그대로 선다.
        [[nodiscard]] virtual std::optional<HCURSOR> webview_cursor(const std::u8string& surface, int client_x, int client_y, bool surface_captured)
        {
            static_cast<void>(surface);
            static_cast<void>(client_x);
            static_cast<void>(client_y);
            static_cast<void>(surface_captured);
            return std::nullopt;
        }
        // 포인터가 이 표면을 떠났다.
        virtual void webview_pointer_left(const std::u8string& surface) = 0;
        virtual void cancel_webview_pointer(const std::u8string& surface) = 0;
        // 터치·펜 원본을 이 표면의 웹뷰에 넘긴다. 받았으면 참이다.
        // 접촉은 DOWN을 받은 웹뷰가 끝까지 갖는다 (`webview_host::relay_pointer_input`).
        //  - 기본은 웹뷰가 없는 것이다 — 웹뷰를 모르는 test 대역이 그대로 선다.
        [[nodiscard]] virtual bool relay_webview_pointer_input(const std::u8string& surface, const webview_pointer_input& input)
        {
            static_cast<void>(surface);
            static_cast<void>(input);
            return false;
        }
        virtual void cancel_webview_pointer_input(const std::u8string& surface, std::uint32_t pointer_id)
        {
            static_cast<void>(surface);
            static_cast<void>(pointer_id);
        }
        // 이 표면에 서 있는 이 웹뷰의 접근성 창이다 (`webview_host::automation_window`).
        //  - 기본은 없다 — 웹뷰를 모르는 test 대역이 그대로 선다.
        [[nodiscard]] virtual HWND webview_automation_window(const std::u8string& surface, const std::u8string& id)
        {
            static_cast<void>(surface);
            static_cast<void>(id);
            return nullptr;
        }
        // 그 접근성 창을 가진 이 표면의 웹뷰 id다. 없으면 빈 값이다.
        [[nodiscard]] virtual std::u8string webview_of_automation_window(const std::u8string& surface, HWND window)
        {
            static_cast<void>(surface);
            static_cast<void>(window);
            return {};
        }
        // 이 표면의 이 자리(client 물리 픽셀)에서 OS 끌기를 받는 웹뷰의 id다 (`webview_host::drop_page_at`).
        //  - 기본은 없다 — 웹뷰를 모르는 test 대역이 그대로 선다.
        [[nodiscard]] virtual std::u8string webview_drop_page(const std::u8string& surface, int client_x, int client_y)
        {
            static_cast<void>(surface);
            static_cast<void>(client_x);
            static_cast<void>(client_y);
            return {};
        }
        // 그 웹뷰에 끌기를 넘기는 창구다. 없으면 nullptr이다.
        [[nodiscard]] virtual page_drop_receiver* webview_drop_receiver() noexcept
        {
            return nullptr;
        }

        // frame의 외양 선호를 `frame_state`로 옮긴다 (테마·고대비·글꼴).
        // 돌려준 typeface는 그 frame을 그리는 동안 살아 있어야 한다.
        [[nodiscard]] virtual sk_sp<SkTypeface> apply_frame_appearance(frame_state& state, const ui_frame* frame) = 0;
        // 표면에 tree를 실은 뒤의 외양이다. 그 표면 tree의 스타일에서 오는 값을 창 쪽 자원에 건다.
        //  - `state`에는 tree가 실려 있어 `frame_style`·`frame_palette`가 그 표면의 답을 낸다.
        //  - 기본은 아무것도 하지 않는다 — 웹뷰를 모르는 test 대역이 그대로 선다.
        virtual void apply_surface_appearance(const std::u8string& surface, const frame_state& state)
        {
            static_cast<void>(surface);
            static_cast<void>(state);
        }

        // 닫힘 계기 하나를 모든 popup에 알린다.
        // 무엇 하나라도 냈으면 참이다.
        virtual bool dismiss_popups(popup_dismiss_reason reason) = 0;

        // 이 표면의 창이 움직였다.
        // 닫힐 popup은 닫자는 메시지를 내고, **이 표면에 붙은** popup은 따라 옮긴다
        // (popup-anchor-design.md).
        virtual void surface_moved(const std::u8string& anchor) = 0;

        // 내용만 흘러 앵커의 화면 자리가 바뀌었다. 창 이동의 닫힘 정책은 부르지 않는다.
        virtual void surface_scrolled(const std::u8string& anchor)
        {
            static_cast<void>(anchor);
        }

        // 표면이 만든 액션을 통상 규칙대로 배분한다 (앱 메시지·창 명령·클립보드).
        //  - 앱 UI 명령은 이 호출 안에서 실행하지 않는다. 지금 메시지가 끝난 뒤 주 창의 차례에 실행한다 — 명령이 돌리는
        //    모달 안에서 부른 표면이 사라질 수 있다. `dismiss_popups`가 낸 닫힘 동작도 같다.
        virtual void dispatch_action(input_action action) = 0;

        // 수락한 element가 없는 파일 드롭은 경로 순서대로 delegate에 전달한다.
        // delegate가 true를 반환하면 나머지 경로는 전달하지 않는다.
        virtual void deliver_file_drop(const std::vector<std::u8string>& paths) = 0;

        // 모든 표면 tree가 `next_update`로 예고한 시각 중 가장 이른 것에 timer 하나를 건다.
        //  - `surface`는 부르는 표면의 id이고 `interaction`은 **그 표면의 것**이다
        //    (표면 필터를 지났고 caption hover까지 얹혀 있다). 그것을 다른 표면의
        //    tree에 그대로 주면 그 표면에서 난 초점·hover가 이미 지워져 있어,
        //    예컨대 popup 안 caret이 깜빡일 시각을 아무도 예고하지 않는다.
        //    그래서 나머지 표면에는 발행본을 그 표면의 것으로 다시 걸러 넘긴다
        //    (multi-window-design.md).
        virtual void schedule_update_repaint(const std::u8string& surface, const interaction_snapshot& interaction) noexcept = 0;

        // 이 표면이 keyboard focus를 잃었다.
        // 그 표면과 **그 표면에 붙은 popup들**의 텍스트 초점을 거둔다 —
        // popup은 자기 focus가 없어 앵커 창의 keyboard focus에 얹혀 있었다
        // (popup-ime-design.md).
        //  - popup을 닫지는 않는다. focus 상실은 활성 전환과 **같은 사건에 두 번
        //    오는 알림**이라(`WM_KILLFOCUS`와 `WM_ACTIVATE`) 계기로 삼으면 앱이
        //    같은 일을 두 번 받는다. 텍스트 칸이 있는 popup을 남기는 것은 이제
        //    `activation_changed`를 앱이 빈 액션으로 물리쳐서 한다.
        virtual void surface_focus_lost(const std::u8string& surface) = 0;

        // 이 표면이 keyboard focus를 얻었다 (상실의 짝).
        // input thread가 이것으로 **활성 표면**을 안다 — 가둠 진입이 어느 tree를
        // 고를지가 그 값이다 (active-surface-design.md).
        //  - 상실과 달리 **붙은 popup에 퍼뜨리지 않는다.** 상실이 퍼뜨리는 것은
        //    앵커에 얹혀 있던 popup의 텍스트 초점이 함께 죽기 때문이고, 얻음이
        //    답하는 질문은 "어느 **창**이 활성인가"인데 popup은
        //    `WS_EX_NOACTIVATE`라 그 답이 될 수 없다.
        virtual void surface_focus_gained(const std::u8string& surface) = 0;

        // 이 앵커에 붙은 popup 표면 중 id가 같은 것이다. 없으면 nullptr.
        // popup은 `WS_EX_NOACTIVATE`라 keyboard focus를 받지 못해 자기 TSF
        // session이 없다 — 앵커 표면의 session이 이것으로 popup의 tree와 창을
        // 함께 본다 (popup-ime-design.md).
        //  - popup은 popup에 앵커할 수 없어 한 단계로 끝난다.
        [[nodiscard]] virtual const window_surface* anchored_popup(const std::u8string& anchor, const std::u8string& id) const noexcept = 0;

        // id가 같은 표면이다 (주 창·보조 창·popup). 없으면 nullptr다.
        //  - 끄는 포인터가 다른 창 위에 있을 때 잡은 창이 그 창의 tree로 커서 모양을 묻는다 (multi-window-design.md).
        //  - 기본은 없다 — 창 하나로 재는 test 대역이 그대로 선다.
        [[nodiscard]] virtual const window_surface* surface_by_id(const std::u8string& id) const noexcept
        {
            static_cast<void>(id);
            return nullptr;
        }
        // 이 최상위 창이 이 앱의 표면이면 그 표면이다. 아니면 nullptr다.
        //  - 끄는 포인터 밑의 창을 OS hit test로 찾은 뒤 표면으로 옮긴다 (`pointer_over`).
        [[nodiscard]] virtual const window_surface* surface_of_window(HWND window) const noexcept
        {
            static_cast<void>(window);
            return nullptr;
        }

        // 포인터 캡처 무장 상태다.
        // 캡처는 프로세스에 하나뿐인 자원이라 표면마다 갖지 않는다.
        [[nodiscard]] virtual bool pointer_capture_active() const noexcept = 0;
        virtual void set_pointer_capture_active(bool active) noexcept = 0;

        virtual void report_error(const std::u8string& error) noexcept = 0;

        // 셸이 이 표면의 창에 등록 메시지로 사건을 알렸다 (작업 표시줄 단추가 섰다 등).
        // `surface`는 그 표면의 id다 (주 창은 빈 문자열).
        //  - 기본은 아무 일도 하지 않는다. 순수 가상으로 더하면 모든 test 대역이 깨진다.
        virtual void handle_shell_event(const std::u8string& surface, shell_event event)
        {
            static_cast<void>(surface);
            static_cast<void>(event);
        }

        // 모니터 구성·작업 영역·배율이 바뀌었을 수 있다 (표면이 받은 `WM_DPICHANGED`·`WM_DISPLAYCHANGE`·`WM_SETTINGCHANGE`).
        // 소유자가 모니터 목록을 다시 읽고, 달라졌으면 도킹 표면의 자리를 다시 풀고 앱에 알린다 (docked-surface-design.md).
        //  - 기본은 아무 일도 하지 않는다 — 모니터를 모르는 test 대역이 그대로 선다.
        virtual void displays_changed()
        {
        }

        // 표면을 그리지 못했다. 소유자가 앱에 알리고, 주 창이면 앱을 끝낸다 (`app_delegate::on_runtime_failure`).
        //  - 실패가 이어지면 처음 한 번만 부른다. 다시 그려진 뒤의 실패는 새 실패다 (`window_surface::report_render_failure`).
        //  - 기본은 진단만 남긴다 — 앱을 모르는 test 대역이 그대로 선다.
        virtual void surface_render_failed(const std::u8string& surface, const std::u8string& error) noexcept
        {
            static_cast<void>(surface);
            report_error(error);
        }
    };

    // 창 프로시저의 본체를 부르고, 예외가 User32 경계를 넘지 못하게 막는다.
    // 앱이 준 factory·element·policy와 할당이 던진 것은 여기서 보고하고 안전한 기본값으로 물러선다.
    //  - 주 창·보조 창·popup·도킹 표면이 모두 이것을 지난다. 같은 element가 어느 창에 있든 결과가 같다.
    //  - 커널 콜백 스택에서 배달되는 중첩 메시지는 경계를 되감을 수조차 없다. MSVC에서 try 진입 비용은 사실상 0이다.
    //  - `window`는 프로시저가 받은 창이다. 본체가 표면에서 창을 떼었을 수 있어 표면의 값을 쓰지 않는다.
    template<typename body_type>
    [[nodiscard]] LRESULT guard_window_procedure(surface_context& context, const HWND window, const UINT message, const WPARAM word_parameter, const LPARAM long_parameter, body_type&& body)
    {
        try
        {
            return body();
        }
        catch (...)
        {
            context.report_error(u8"An exception escaped a window message handler.");
            // 앱 신호 메시지(WM_APP 계열)는 기본 처리가 없어 0으로 답한다.
            // 나머지는 OS 기본 처리가 창을 일관된 상태로 이끈다.
            if (message >= WM_APP)
                return 0;
            return DefWindowProcW(window, message, word_parameter, long_parameter);
        }
    }

    // 표면 하나의 TSF 창구다.
    // 초점 표면(`focused_surface`)이 이 표면의 것일 때만 대상을 보고해
    // 세션들이 thread manager의 초점을 서로 다투지 않는다
    // (multi-window-design.md).
    //  - 주 창의 표면 id는 **빈 문자열**이라 "다른 표면인가"를 묻는 같은 식이
    //    "보조 창 표면인가"와 정확히 같아진다 (win32-surface-design.md).
    //  - "이 표면의 것"에는 **이 표면에 붙은 popup**도 든다. popup은 focus를
    //    받지 못해 자기 session이 없으므로 앵커의 session이 대신 본다
    //    (popup-ime-design.md).
    class surface_tsf_host final : public tsf_host
    {
    public:
        surface_tsf_host(surface_context& context, const window_surface& surface) noexcept;

        [[nodiscard]] std::optional<text_input_target> focused_text_target() const override;
        [[nodiscard]] shadow_document committed_document() const override;
        [[nodiscard]] std::optional<RECT> text_screen_rect(const shadow_document& document, std::size_t begin, std::size_t end) const override;
        [[nodiscard]] std::optional<rect_f> text_rect(const shadow_document& document, std::size_t begin, std::size_t end) const override;
        void post_composition(text_composition_event event) override;
        void post_edit(text_edit_request request) override;
        [[nodiscard]] std::uint64_t posted_ticket() const override;
        [[nodiscard]] std::uint64_t handled_ticket() const override;

    private:
        // 이 host가 TSF로 대신 볼 표면이다. 없으면 nullptr.
        //  - 초점 표면이 자기면 자기다.
        //  - 자기에게 붙은 popup이면 그 popup이다.
        //  - 그 밖이면 없다 — 다른 표면의 몫이다.
        [[nodiscard]] const window_surface* text_surface() const;
        // 그 표면의 tree에서 초점을 가진 텍스트 박스를 찾는다.
        [[nodiscard]] const ui_element* focused_element(const window_surface& surface) const;

        // 글을 답한 마지막 칸과, 그 칸이 암호 칸이라고 답했는가다. 칸이 던져 물을 수 없을 때 읽는다.
        struct answered_field
        {
            std::u8string surface {};
            ui_element_id element {};
            bool secret { false };
        };

        surface_context* context_ { nullptr };
        const window_surface* surface_ { nullptr };
        mutable std::optional<answered_field> answered_ {};
    };

    // 창 하나에 대응하는 표면이다.
    // 주 창·보조 창·popup이 공통으로 갖는 것을 담는다: HWND, 자기 renderer,
    // 그릴 tree, 자기 배율, 표면 id, 마우스 추적, OS 파일 끌기의 창구.
    //  - 표면 id는 입력 이벤트에 붙는 표식이다. **주 창은 비어 있다.**
    class window_surface : public drop_target_host, public uia_surface_host
    {
    public:
        explicit window_surface(surface_context& context, std::u8string id = {}) noexcept;
        window_surface(const window_surface&) = delete;
        window_surface(window_surface&&) = delete;
        window_surface& operator=(const window_surface&) = delete;
        window_surface& operator=(window_surface&&) = delete;
        virtual ~window_surface() = default;

        [[nodiscard]] HWND window() const noexcept
        {
            return window_;
        }

        [[nodiscard]] const std::u8string& id() const noexcept
        {
            return id_;
        }

        // 메시지 큐가 가득 차 게시하지 못한 신호를 다시 낸다. 없으면 아무 일도 없다. UI thread에서만 부른다.
        //  - 쌓인 일을 여기서 실행하지 않는다. 부른 자리의 stack에는 남의 pump나 앱의 모달이 있을 수 있다.
        virtual void repost_refused_signals() noexcept;

        // 이 창이 마우스를 잡고 있으면(누른 채 끄는 중) 커서 모양을 지금 상호작용으로 다시 맞춘다.
        // 잡은 동안에는 `WM_SETCURSOR`가 오지 않아, 끄는 동안 바뀐 모양(잡은 모양·놓을 수 없는 자리의 금지 모양)이
        // 누를 때의 모양에 묶인다. 새 상호작용 발행본이 올 때 부른다.
        void refresh_captured_cursor();
        // 포인터가 이 창의 client 위에 있고 아무도 마우스를 잡지 않았으면 커서 모양을 지금 상호작용으로 다시 맞춘다.
        // Ctrl만 누르고 떼어 모양이 바뀔 때 부른다 (편집 칸의 링크) — 포인터가 그대로면 `WM_SETCURSOR`가 오지 않는다.
        void refresh_hover_cursor();

        // 창이 아직 살아 있는지다.
        // `WM_DESTROY`가 오면 거짓이 되고 소유자가 목록에서 걷어낸다.
        // 이 표면의 웹뷰가 Win32 초점을 쥐고 있는가 (TSF 양보의 판정).
        [[nodiscard]] bool webview_has_focus() const noexcept
        {
            return webview_focused_;
        }

        [[nodiscard]] bool attached() const noexcept
        {
            return window_ != nullptr;
        }

        [[nodiscard]] std::uint32_t dpi() const noexcept
        {
            return dpi_;
        }

        [[nodiscard]] const ui_tree* tree() const noexcept
        {
            return tree_.get();
        }

        // 이 표면이 그릴 tree다.
        // 바뀌면 참이라 소유자가 다시 그리기를 건다.
        bool set_tree(std::shared_ptr<const ui_tree> tree);

        // 지금 tree를 짓기 전에 앱이 처리한 메시지의 표다 (`app_host::acquired_tree_ticket`, `acquired_frame_ticket`).
        //  - 같은 tree를 다시 실은 frame에서도 갱신한다. 앱이 처리하고도 바꾸지 않았다는 뜻이다.
        void set_tree_ticket(const std::uint64_t ticket) noexcept
        {
            tree_ticket_ = ticket;
        }
        [[nodiscard]] std::uint64_t tree_ticket() const noexcept
        {
            return tree_ticket_;
        }

        // 창을 이 표면에 붙인다 (`WM_NCCREATE`).
        void attach_window(HWND window) noexcept;
        // 창이 사라졌다 (`WM_DESTROY`).
        void detach_window() noexcept;
        void set_dpi(std::uint32_t dpi) noexcept;

        // 이 창의 renderer를 만든다.
        // 창을 붙인 뒤(`WM_NCCREATE`) 한 번 부른다.
        [[nodiscard]] bool create_renderer(renderer_mode mode, renderer_fault_injection fault, int width, int height, std::u8string& error);
        [[nodiscard]] bool resize_renderer(int width, int height, std::u8string& error);
        // 그리지 못했거나 그릴 자리를 새 크기로 맞추지 못했다. 소유자에게 알린다 (`surface_context::surface_render_failed`).
        void report_render_failure(const std::u8string& error);
        [[nodiscard]] bool has_webview_layer(const webview_layer layer) const noexcept
        {
            auto* const composition { renderer_ != nullptr ? renderer_composition(*renderer_) : nullptr };
            return composition != nullptr && composition->webview_parent(layer) != nullptr;
        }

        // CPU 렌더러가 frame을 내는 방식이다. `create_renderer` 전에 정한다.
        //  - 레이어드면 창이 `WS_EX_LAYERED`로 만들어져 있어야 한다.
        void set_cpu_presentation(const cpu_presentation& presentation) noexcept
        {
            presentation_ = presentation;
        }

        // --- 배경 효과 (backdrop-design.md) ---
        // 앱이 이 표면에 고른 효과다. 주 창은 frame에서, 보조 창·popup은 자기 목록 항목에서 소유자가 옮겨 준다.
        void request_backdrop(const window_backdrop requested) noexcept
        {
            requested_backdrop_ = requested;
        }

        // 고른 효과를 OS·표면 사정에 맞춘다. 길이 바뀌면 다시 걸고 frame을 다시 그리게 한다.
        // 알릴 보고가 있으면 돌려준다 (알릴지는 소유자가 정한다 — popup은 알리지 않는다).
        //  - 같은 길이면 DWM에 아무것도 말하지 않는다. 효과를 고른 적 없는 표면은 지금과 픽셀 단위로 같다.
        //  - `system_supported`는 이 Windows가 시스템 배경 효과를 받는가다 (주 창을 만들 때 물은 값).
        [[nodiscard]] std::optional<backdrop_report> refresh_backdrop(const backdrop_environment& environment, bool system_supported);

        // 효과의 색 막 명암이다 (바탕 밝기, `is_dark_background`). 바뀌면 accent 길의 색 막을 다시 건다.
        void set_backdrop_dark(bool dark) noexcept;

        // 이 표면 뒤에 효과가 실제로 섰는가다. 참이면 frame의 바탕과 캡션이 `backdrop_background`다
        // (`frame_state::backdrop`).
        [[nodiscard]] bool backdrop_active() const noexcept
        {
            return backdrop_.decision().active();
        }

        // 이 표면의 IME 연결을 만든다 (multi-window-design.md — 표면마다 문서 하나).
        // 만들지 못하면 조용히 없이 간다 — 그 표면은 `WM_CHAR` 경로만으로 동작하고
        // 조합은 시스템 창이 그린다.
        void create_text_input();
        // TSF는 창보다 먼저 정리한다.
        // 조합 중이었다면 확정된 글이 logic으로 간다.
        void reset_text_input() noexcept;

        [[nodiscard]] tsf_input_session* text_input() const noexcept
        {
            return text_input_.get();
        }

        // 표면이 공통으로 번역하는 메시지다 (포인터·휠·커서·배경·그리기).
        // 처리했으면 그 결과고, 아니면 nullopt라 호출자가 자기 처리를 이어 본다.
        [[nodiscard]] std::optional<LRESULT> handle_surface_message(UINT message, WPARAM word_parameter, LPARAM long_parameter);

        // input thread가 Alt 조합 하나(`key_pressed_event::report_ticket`)를 처리했다 (`app_host::wake_signals::key_report`).
        // 이 표면이 그 조합을 기다리고 있었으면 붙들어 둔 `WM_SYSCHAR`·`WM_SYSKEYUP`을 정리한다 — 받은 조합이면
        // 버리고, 아무도 받지 않았으면 기본 처리(`DefWindowProc`)에 늦게라도 넘긴다. 다른 표면의 표는 무시한다.
        //  - 이 표면의 표였으면 참이다. 참이면 표면 목록을 더 돌지 않는다 — 기본 처리의 모달 루프가 목록과 이 표면을
        //    바꿔 놓았을 수 있다.
        [[nodiscard]] bool alt_chord_reported(std::uint64_t ticket, bool handled);

        void announce_webview_structure(const std::u8string& id);

        // 이 표면 한 장을 그린다.
        [[nodiscard]] bool render(std::u8string& error);

        // 이 표면의 지금 화면을 파일로 남긴다 (무손실 WebP).
        //
        // 화면을 긁거나 스왑체인을 되읽지 않는다. **같은 `draw_frame`을 raster
        // surface에 한 번 더 태운다** — 그래서 백엔드를 묻지 않고, 창이 가려져
        // 있거나 최소화되어 있거나 다른 데스크톱에 있어도 같은 그림이 나온다.
        //  - 웹뷰는 우리가 그리는 것이 아니라 합성이 얹는 층이라 담기지 않는다.
        [[nodiscard]] bool capture(const std::u8string& path, std::u8string& error);

        // 그리는 frame마다 한 장씩 모은다. 멈출 때 애니메이션 WebP로 낸다.
        //
        // **상한이 없다.** 인코더가 프레임 전부를 한 번에 받으므로 멈출 때까지
        // 메모리에 쌓이고, 한 장이 너비×높이×4바이트다. 언제 멈출지는 부르는
        // 쪽이 안다 — 여기서 임의의 문턱을 정하면 필요한 녹화가 잘린다.
        [[nodiscard]] bool start_recording(const std::u8string& path, std::u8string& error);
        [[nodiscard]] bool stop_recording(std::u8string& error);

        [[nodiscard]] bool recording() const noexcept
        {
            return recording_;
        }

        // Alt 단독의 무장을 푼다 (docs/menu-bar-design.md의 Win32 절). 전역 단축키(`RegisterHotKey`)로 건 Alt 조합은
        // OS가 글자 키를 가져가 창에 Alt의 누름과 뗌만 오므로, 그 눌림(`WM_HOTKEY`)을 받은 쪽이 키보드 초점 표면을 포함한
        // 모든 표면에 부른다. 풀지 않으면 뗌이 Alt 단독으로 읽혀 막대가 선다.
        void cancel_alt_tap() noexcept;

    protected:
        // 이 표면 위의 입력이 popup 밖 입력인가다.
        // popup 자신만 거짓이다 — 자기 위 클릭은 popup 안 클릭이다.
        [[nodiscard]] virtual bool input_dismisses_popups() const noexcept
        {
            return true;
        }

        // 누름이 input thread로 가기 전에 진행 중인 IME 조합을 확정한다.
        // 확정 글이 앱에 먼저 닿아야 누름이 놓은 caret·끌어 잡은 선택이 그 글 위에 선다 —
        // 미루면 조합이 끝날 때의 `replace_all`이 caret을 조합 끝으로 되돌린다.
        // 기본은 이 표면의 session이다. popup은 자기 session이 없어 앵커의 것을 확정한다.
        virtual void commit_composition_before_press();

        // 이 표면이 OS 파일 끌기를 받는가다.
        // 기본은 받지 않는다 — popup은 메뉴류라 드롭 소비자가 없다
        // (os-dragdrop-design.md). 주 창·보조 창(caption_surface)만 설정을 따른다.
        [[nodiscard]] virtual bool accepts_file_drop() const noexcept
        {
            return false;
        }

        // `frame_state`에 표면마다 다른 것을 얹는다
        // (caption hover, TSF 동기, 시간 예고, tree가 없을 때의 대체 화면).
        virtual void prepare_frame(frame_state& state)
        {
            static_cast<void>(state);
        }

        // 배경 효과가 서거나 거둬졌다. DWM 프레임을 창 전체로 넓히거나(`MARGINS` -1) 되돌린다 — 넓히지 않은 자리는
        // client의 알파가 버려져 검게 보인다.
        //  - 기본은 프레임을 다시 걸지 않는 표면(popup)의 것이다. 캡션 표면은 전체 화면·합성 재시작에서도 같은 값을
        //    따라야 해 자기 것을 쓴다 (`caption_surface::backdrop_frame_changed`).
        virtual void backdrop_frame_changed(bool active) noexcept;

        // frame의 크기를 client 크기로 세운 직후, 발행본을 집기 전에 부른다.
        // 레이어드 주 창은 여기서 tree를 집고, 그 tree가 반영한 미룬 배치가 있으면 frame을 그 크기로 세우고
        // `next_placement_`에 담는다 (layered-presentation-design.md).
        //  - `presenting`이 거짓이면(캡처) 미룬 배치를 꺼내지 않는다. 꺼낸 배치는 화면에 내야 사라진다.
        virtual void begin_frame(frame_state& state, bool presenting)
        {
            static_cast<void>(state);
            static_cast<void>(presenting);
        }

        // `next_placement_`를 실어 낸 frame이 화면에 닿았다.
        virtual void placement_presented(const screen_bounds& bounds)
        {
            static_cast<void>(bounds);
        }

        // 이번 frame에 **그릴 것**을 세운다. 알리기·웹뷰·TSF는 하지 않는다.
        //
        // `render`와 `capture`가 여기 하나를 함께 본다. 갈라 두면 화면과 캡처가
        // 다른 그림을 내고, 그 어긋남은 캡처를 볼 때에야 드러난다.
        //  - `frame`과 `code`는 **`state`를 쓰는 동안 살아 있어야 한다.** 외양은
        //    발행본에서 오고 글리프는 typeface가 쥐고 있어, 먼저 놓으면 그리는
        //    중에 사라진다. 그래서 수명을 부르는 쪽에 돌려준다.
        //  - `presenting`은 이 frame을 화면에 내는가다 (`begin_frame`).
        [[nodiscard]] bool build_frame(frame_state& state, std::shared_ptr<const ui_frame>& frame, sk_sp<SkTypeface>& code, bool presenting, std::u8string& error);

        // 이번 frame이 창을 옮기며 낼 배치다 (레이어드 주 창만 채운다). `render`가 렌더러에 넘기고 비운다.
        std::optional<screen_bounds> next_placement_ {};

    private:
        // 메뉴 막대가 선 동안이다 (발행된 `interaction_snapshot::menu_keys`).
        [[nodiscard]] bool menu_keys_active() const;
        // 이 표면의 게시된 tree에 키를 받을 메뉴 막대가 있다 (`active_menu_bar`).
        [[nodiscard]] bool menu_bar_present() const;
        // Alt 단독(`key_code::alt_tap`)을 이 표면의 키로 보낸다.
        void post_alt_tap();

        // Alt 단독의 무장이다. 키보드 초점 표면에 선다.
        alt_tap_tracker alt_tap_ {};

        // 세워 둔 frame을 raster bitmap에 그린다 (찍기와 녹화가 함께 쓴다).
        [[nodiscard]] bool draw_to_bitmap(const frame_state& state, SkBitmap& image, std::u8string& error);
        // 녹화 중이면 이 frame을 모은다. 그린 뒤에 부른다.
        void collect_recorded_frame(const frame_state& state);

        // 녹화가 모아 둔 한 장이다.
        // 시각은 멈출 때 프레임 간격(ms)으로 환산한다 — 인코더가 지속 시간을
        // 프레임마다 받으므로, 고정 fps로 가정하지 않고 실제로 그린 간격을 쓴다.
        struct recorded_frame
        {
            SkBitmap image {};
            std::chrono::steady_clock::time_point time {};
        };

        bool recording_ { false };
        std::u8string recording_path_ {};
        // 첫 frame이 캔버스 크기를 정한다 (인코더가 모든 frame이 같기를 요구한다).
        int recording_width_ { 0 };
        int recording_height_ { 0 };
        // 크기가 달라 담지 못한 frame 수다. 멈출 때 알린다 — 조용히 흘리지 않는다.
        std::size_t recording_dropped_ { 0 };
        std::vector<recorded_frame> recorded_ {};
        // 마지막 그리기가 실패했고 이미 알렸다. 실패가 frame마다 이어져도 앱에는 한 번만 간다.
        bool render_failing_ { false };

    protected:

        // 포인터·휠 메시지 하나를 번역해 같은 pump에 넣는다.
        // 번역이 됐으면 참이라 호출자가 메시지를 삼킨다.
        //  - `captured`는 이 메시지가 올 때 이 창이 포인터를 잡고 있었는가다. 뗌 처리기는 캡처를 먼저 풀고 부르므로
        //    풀기 전의 값을 넘긴다. 비어 있으면 지금 캡처를 본다.
        //  - `closed_popup`은 이 누름이 popup을 닫았는가다. 누름 이벤트에만 싣는다 (`pointer_pressed_event::closed_popup`).
        [[nodiscard]] bool post_pointer_message(UINT message, WPARAM word_parameter, LPARAM long_parameter, std::optional<bool> captured = std::nullopt, bool closed_popup = false);
        // Ctrl을 누르거나 뗐다. 포인터가 이 창 위에 있으면 그 자리의 이동을 다시 알린다 (`interaction_snapshot::pointer_control`).
        void post_control_move(bool control);
        // 창 client의 y에 더해야 tree의 y가 되는 양이다 (물리 픽셀). 내용을 흘려 보이는 표면(작업 영역보다 긴 popup)만
        // 0이 아니다 — 그림은 그만큼 위로 옮겨 그리고(`frame_state::origin_y`), 포인터·커서는 그만큼 더해 tree에 묻는다.
        [[nodiscard]] virtual int content_offset_y() const noexcept
        {
            return 0;
        }

        // tree를 그리는 client 영역이다. 화살표처럼 내용 위를 덮는 부분은 뺀다.
        [[nodiscard]] virtual std::optional<rect_f> content_viewport() const noexcept
        {
            return std::nullopt;
        }
        // 터치·펜이 내용 위의 별도 영역에 닿았다. 누름이면 그 영역을 실행하고 참을 돌려준다.
        [[nodiscard]] virtual bool handle_pointer_overlay(POINT position, bool pressed)
        {
            static_cast<void>(position);
            static_cast<void>(pressed);
            return false;
        }

        // 누름 동안 포인터를 이 창에 묶는다.
        // 배경 스레드의 `SetCapture`는 실제로 캡처를 얻지 못할 수 있어,
        // 얻은 경우에만 상실 취소를 무장한다.
        void capture_pointer() noexcept;
        // 뗌 처리기가 `ReleaseCapture` **직전에** 무장을 푼다.
        // 자기 `ReleaseCapture`도 `WM_CAPTURECHANGED`를 동기로 보내기 때문이다.
        void release_pointer_capture() noexcept;
        // 버튼을 잡은 채(무장한 채) **빼앗긴** 경우다.
        // 무장 없이 좌표만 보면 정상 클릭의 뗌보다 합성 뗌이 먼저 들어가
        // 모든 클릭이 무효가 된다.
        [[nodiscard]] bool pointer_capture_lost(LPARAM long_parameter) noexcept;
        // 캡처를 빼앗겨 `WM_xBUTTONUP`이 오지 않는 경우의 정리다. 캡처를 쥐게 하는 세 단추의 취소된 뗌을 모두 보낸다.
        //  - controller는 뗀 단추를 누른 단추와 견준다. 쥔 단추의 뗌이 빠지면 그 누름이 남아 뒤의 터치를 삼키고, 늦게 온
        //    진짜 뗌이 클릭이 된다. 쥐지 않은 단추의 뗌은 controller가 버린다.
        void cancel_captured_presses();
        // 그 단추의 누름 하나만 취소한다. 다른 단추는 아직 쥐고 있을 수 있다.
        void cancel_pointer_press(pointer_button button);
        // 취소된 뗌 하나를 먼 좌표로 합성해 보낸다. 클릭이 되지 않고 그 단추의 press·끌기만 풀린다.
        void post_cancelled_release(pointer_button button);
        // 이동·뗌 이벤트에 화면 자리를 싣고, 이 창이 포인터를 잡은 채 내부 끌기 중이면 포인터 밑에 실제로 보이는
        // 표면도 싣는다 (`pointer_over`). 잡은 창 밖으로 끌고 나가도 다른 창의 tree에 놓을 수 있는 것이 이것이다.
        //  - 밑의 창은 OS hit test(`WindowFromPoint`)로 찾는다 — 그 점에서 맨 위에 보이는 창이 답이다(Z 순서).
        //  - 보이지 않는 창(test의 숨은 창)은 싣지 않는다. 화면의 점이 그 창을 가리키지 않아 엉뚱한 답이 된다.
        //  - `captured`는 이 창이 그 포인터를 잡고 있는가다 (마우스 캡처, 또는 터치·펜 접촉의 암묵 캡처).
        void annotate_pointer_event(raw_input_event& event, POINT screen, bool captured) const;

        // 터치·펜 `WM_POINTER*` 메시지다. 소비했으면 참이고, 아니면 기본 처리에 맡긴다.
        //  - 소비하기로 한 시퀀스는 처음부터 끝까지 이 길로 간다. 일부만 기본 처리에
        //    넘겨 OS의 제스처·마우스 변환을 섞지 않는다.
        [[nodiscard]] bool handle_pointer_message(UINT message, WPARAM word_parameter);
        // 그 포인터의 접촉을 정상적인 뗌 없이 끝내고 남은 시퀀스를 삼킨다.
        void cancel_pointer_contact(std::uint32_t pointer_id);
        // 터치·펜에서 OS가 만든 마우스 호환 메시지인가 (우리가 소비 중인 시퀀스의 것).
        [[nodiscard]] bool duplicate_pointer_mouse_message() const noexcept;

        // 편집할 수 있는 칸에 AltGr로 글자를 치는 키인가다 (`altgr_types_character`).
        [[nodiscard]] bool typing_with_altgr(WPARAM virtual_key, LPARAM long_parameter) const;
        // 눌린 키를 이벤트로 만들어 input thread에 보낸다.
        // 이벤트가 됐으면 참이라 호출자가 메시지를 삼킨다.
        //  - `report_ticket`이 0이 아니면 처리한 뒤 누가 받았는지 돌려받는다 (Alt 조합).
        [[nodiscard]] bool post_key_event(WPARAM virtual_key, LPARAM long_parameter, std::uint64_t report_ticket = 0);
        // Alt 조합의 뒷 메시지(`WM_SYSCHAR`·`WM_SYSKEYUP`)를 볼지다. 삼키면 참이다 (`alt_chord_`).
        [[nodiscard]] bool hold_alt_chord_message(UINT message, WPARAM word_parameter, LPARAM long_parameter);

        void track_mouse_leave() noexcept;
        // 초점을 가진 element가 다음 키를 모두 받는 중인가 (`ui_element::set_key_capture`).
        // 발행된 상호작용에서 읽는다 — 초점이 바뀔 때만 달라져 키마다 읽어도 싸다.
        [[nodiscard]] bool key_capturing() const;
        // 지금 포인터 자리의 모양을 이 창에 적용한다.
        // 어느 모양인지는 이 표면의 tree가 정하고, 실제 커서로 옮기는 것은
        // 소비자가 준 해석기(없으면 기본 매핑)다.
        void apply_cursor(std::optional<POINT> client_position = std::nullopt);
        // 포인터가 움직였거나 눌렸다 (멈춘 커서 감추기 — `ui_element::set_cursor_idle_hide`).
        //  - 같은 자리의 `WM_MOUSEMOVE`(창이 움직이면 OS가 다시 보낸다)는 움직임이 아니다.
        void note_pointer_activity(std::optional<POINT> client_position, bool pressed);

    private:
        // --- uia_surface_host ---
        // provider가 묻는 것 전부다. 표면이 이미 frame마다 갱신해 드는 값을
        // 그대로 내준다.
        [[nodiscard]] const ui_tree* accessibility_tree() const noexcept override;
        [[nodiscard]] HWND accessibility_window() const noexcept override;
        [[nodiscard]] int accessibility_content_offset_y() const noexcept override;
        [[nodiscard]] std::optional<rect_f> accessibility_viewport() const noexcept override;
        [[nodiscard]] ui_element_id accessibility_focus() const override;
        [[nodiscard]] ui_element_id accessibility_action_focus() const override;
        void accessibility_dispatch(std::vector<input_action> actions) override;
        void accessibility_request_focus(const ui_element_id& id) override;
        void accessibility_clicked(const ui_element_id& id, std::vector<input_action> actions) override;
        // 텍스트 칸의 Text pattern·값 쓰기다 — 대상 해석은 앱 정책,
        // 편집 배분은 `accessibility_dispatch`와 같은 미룸, 좌표·측정은 TSF가
        // 쓰는 그 함수다.
        [[nodiscard]] std::optional<text_input_target> accessibility_text_target(ui_element_kind kind) const override;
        void accessibility_text_edit(text_edit_request request) override;
        [[nodiscard]] std::optional<RECT> accessibility_text_span(const ui_element_id& id, std::u8string_view document, std::size_t caret, std::size_t begin, std::size_t end) const override;
        [[nodiscard]] std::optional<std::size_t> accessibility_text_offset(const ui_element_id& id, float screen_x, float screen_y) const override;
        // 웹뷰 자리표 아래로 그 웹뷰의 접근성 창을 옮긴다.
        [[nodiscard]] HWND accessibility_embedded_window(const ui_element& element) const override;
        [[nodiscard]] ui_element_id accessibility_window_element(HWND window) const override;

        // 이 표면이 알릴 초점(`accessibility_focus`)이 바뀌었으면 UIA에 알린다.
        // 그리는 길에 얹는다 — 초점 변화는 언제나 발행본 게시로 오고 게시는 모든
        // 표면을 깨운다 (accessibility-design.md).
        void announce_accessibility_focus(const ui_element_id& focused);
        // 기준선(접근 발행본 사본)이 없으면 지금 발행본으로 심는다 — 알림은
        // 내지 않는다 (`WM_GETOBJECT`의 SendMessage 재진입에서 부르는 자리라
        // 읽어 답만 한다). 기준선이 그리기에서만 서면, 클라이언트가 붙은 뒤 첫
        // 변화의 frame이 곧 첫 그리기가 되어 그 변화가 기준선으로 삼켜진다.
        void seed_accessibility_baseline();
        // 이 표면의 접근 발행본을 직전 것과 견줘 값·상태·구조 변경을 UIA에
        // 알린다. 초점과 같은 자리(그리는 길)에 얹는다.
        //  - provider가 없으면 아무것도 재지 않는다 (평소 비용 0). 선 뒤에는
        //    듣는 클라이언트가 잠시 없어도 사본을 이어 간다 — 기준선을 버리면
        //    다시 붙은 클라이언트의 첫 변화가 새 기준선으로 삼켜진다. 알림
        //    자체는 들을 때만 나간다.
        void announce_accessibility_changes();
        // 창이 죽는다. 클라이언트가 쥔 참조를 풀고 provider를 끊는다.
        void revoke_uia_provider() noexcept;

        // 첫 `WM_GETOBJECT`나, 듣는 클라이언트가 있을 때의 첫 메뉴 강조 알림에서 만든다. UIA 클라이언트가 없으면 영영 없다.
        uia_root_provider* uia_root_ { nullptr };
        // 마지막으로 알린 초점이다 (빈 id면 없음).
        ui_element_id announced_focus_ {};
        // 마지막으로 알린 접근 발행본과 그 tree다.
        // tree 포인터는 "같은 발행본의 재그리기"를 거르는 표식일 뿐이고
        // (`set_tree`가 비운다 — 해제된 주소의 재사용과 헷갈리지 않게), 내용은
        // 사본이 든다 — 이전 tree는 이미 사라졌기 때문이다.
        access_snapshot announced_access_ {};
        const ui_tree* announced_access_tree_ { nullptr };
        bool announced_access_valid_ { false };
        // 아직 배분하지 않은 접근 실행의 액션이다 (`access_dispatch_message`가 비운다).
        std::vector<input_action> pending_access_actions_ {};
        // 그 신호를 게시하지 못했다. 다음 메시지나 메시지 고리의 다음 바퀴가 다시 낸다 (`repost_refused_signals`).
        bool access_signal_refused_ { false };
        void signal_access_actions() noexcept;

        // --- drop_target_host ---
        // 표시(entered·moved·left)는 input thread의 스냅샷으로 보내고,
        // 놓기는 이 표면의 tree에 직접 물어 그 자리에서 실행한다
        // (os-dragdrop-design.md — caption 버튼의 동기 실행과 같은 자리다).
        bool file_drag_entered(float x, float y, os_drag_data drag) override;
        bool file_drag_moved(float x, float y) override;
        void file_drag_left() override;
        bool file_drag_dropped(float x, float y, const os_drag_data& drag, IDataObject* data, DWORD key_state) override;
        void drop_failed() noexcept override;
        // 웹뷰 자리의 끌기는 페이지의 것이다. 포인터처럼 client 좌표 그대로 묻는다.
        [[nodiscard]] std::u8string drop_page_at(float x, float y) override;
        [[nodiscard]] page_drop_receiver* page_receiver() noexcept override;
        // 그 자리에 놓을 수 있는가 (진입·이동의 답).
        //  - 불투명 표면이 가린 자리는 아니다.
        //  - 파일 끌기는 그 밖이면 어디나 받는다 — 받는 element가 없으면 창 전체 물러섬(`on_file_dropped`)이 받는다.
        //  - 파일 없는 끌기(가상 파일·URL·글)는 물러섬이 없어 그 자리의 element가 받을 때만이다. 그렇지 않으면 OS 끌기를
        //    켠 앱이 모든 글 끌기에 복사 커서를 보인다.
        [[nodiscard]] bool file_drop_open(float x, float y) const;
        // 지금 끄는 것이다. 이동마다 목록을 다시 받지 않으려고 진입 때 쥔다.
        drag_payload file_drag_payload_ {};

        // OS 파일 끌기의 등록·해제다 (attach·detach에서 부른다).
        // OLE가 없거나 등록이 실패하면 드롭만 조용히 꺼진다 (com_sta_scope의 계약).
        void register_drop_target() noexcept;
        void revoke_drop_target() noexcept;

        surface_drop_target* drop_target_ { nullptr };

    protected:
        surface_context& context_;
        HWND window_ { nullptr };
        std::u8string id_ {};
        // 이 표면의 웹뷰가 Win32 초점을 갖는지 나타낸다.
        // 페이지 클릭으로 크기 0인 자식 창에 초점이 옮겨도 부모 창은 활성을 유지한다.
        // WM_KILLFOCUS를 창 비활성으로 처리하지 않아 열린 메뉴와 텍스트 캐럿을 유지한다.
        bool webview_focused_ { false };
        std::uint32_t dpi_ { 96 };
        std::unique_ptr<renderer_host> renderer_ {};
        cpu_presentation presentation_ {};
        window_backdrop requested_backdrop_ { window_backdrop::none };
        // 세워 둔 길과 알린 상태다. 보조 창은 효과를 고른 적 없으면 알리지 않는다 (주 창만 처음 상태를 알린다).
        surface_backdrop backdrop_;
        bool backdrop_dark_ { true };
        // host가 session보다 오래 살아야 한다 (선언 순서가 곧 파괴 순서의 역이다).
        std::unique_ptr<surface_tsf_host> text_input_host_ {};
        std::unique_ptr<tsf_input_session> text_input_ {};
        // `WM_CHAR`로 앞쪽만 도착한 surrogate다.
        // 표면마다 따로다 — UI thread 전용이다.
        std::optional<char16_t> pending_high_surrogate_ {};
        // input thread에 보낸 Alt 조합 하나다. 처리는 input thread의 일이라 `WM_SYSKEYDOWN`이 돌아온 순간에는 누가
        // 받았는지 모른다. 그 사이 온 `WM_SYSCHAR`·`WM_SYSKEYUP`을 붙들어 두었다가 답(`alt_chord_reported`)에 맞춰
        // 버리거나 기본 처리에 넘긴다 — 받은 조합의 뒷 메시지가 기본 처리로 가면 경고음이 나거나 메뉴 모드
        // (SC_KEYMENU)에 들어간다.
        //  - 조합은 Alt를 뗄 때(`WM_SYSKEYUP` VK_MENU) 끝난다. 답이 아직이면 답이 올 때까지 남는다.
        //  - 새 조합(자동 반복 포함)이 오면 앞의 것은 끝난다. 답을 못 받은 앞의 붙든 메시지는 버린다 — 같은 조합의
        //    반복이라 경고음 하나를 잃을 뿐이다.
        struct held_message
        {
            UINT message { 0 };
            WPARAM word_parameter { 0 };
            LPARAM long_parameter { 0 };
        };
        struct alt_chord
        {
            std::uint64_t ticket { 0 };
            std::optional<bool> handled {};
            std::vector<held_message> held {};
            bool released { false };
        };
        std::optional<alt_chord> alt_chord_ {};
        std::shared_ptr<const ui_tree> tree_ {};
        std::uint64_t tree_ticket_ { 0 };
        bool tracking_mouse_ { false };
        // 멈춘 커서 감추기의 장부와, 마지막 포인터 자리·그 자리의 감춤 시간이다.
        cursor_idle_tracker cursor_idle_ {};
        std::optional<POINT> cursor_idle_point_ {};
        std::chrono::milliseconds cursor_idle_delay_ { 0 };
        // 마지막 자리의 정책으로 기한 timer를 다시 건다 (정책이 새로 섰으면 시계를 지금부터 잰다).
        void schedule_cursor_idle();
        // 감춰 둔 커서를 되돌린다 (창을 떠남·초점 상실·정책이 빠짐). `apply`면 그 자리의 모양을 다시 건다.
        void reveal_idle_cursor(bool apply);
        // 기한이 됐다. 아직 멈춰 있고 정책이 그대로면 감춘다.
        void hide_idle_cursor();

        // 이 표면이 소비 중인 터치·펜 시퀀스의 임자다. 접촉의 DOWN에서 정하고
        // 그 접촉의 UP까지 바꾸지 않는다.
        //  - `discarded`는 취소된 접촉이다. 남은 메시지를 삼키기만 한다.
        enum class pointer_owner
        {
            luil,
            webview,
            discarded,
        };
        std::vector<std::pair<std::uint32_t, pointer_owner>> pointer_owners_ {};
        // 펜 포인터마다 마지막으로 추적기에 보낸 `frameId`다. 합쳐 온 과거 표본에서 이미 보낸 것을 거른다 (ink-input-design.md).
        std::vector<std::pair<std::uint32_t, std::uint32_t>> pen_frames_ {};
        pointer_sequence_tracker pointer_tracker_ {};
        // 웹뷰 위에 떠 있는 펜이다. 그리로 넘어갈 때 우리 hover를 한 번 거둔다.
        std::vector<std::uint32_t> webview_pen_hovers_ {};
    };
}

#pragma once

#include "luil/theme/ui_theme.h"
#include "luil/ui/caption_element.h"
#include "win32/window_mode.h"
#include "win32/window_surface.h"

#include <optional>
#include <type_traits>

namespace luil::win32 {
    // 스타일 계산은 창을 모르는 자리(window_mode.h)에 있다.
    // 그 자리가 쓰는 비트가 실제로 `WS_*`와 같은 값·같은 타입이라는 것만 windows.h를
    // 든 여기서 못 박는다 — 값이 갈리면 컴파일이 서지 않으므로, 창 없이 재는 test와
    // 실제 창의 스타일이 어긋난 채로 굳을 길이 없다.
    static_assert(std::is_same_v<window_style_bits, DWORD>);
    static_assert(style_caption == WS_CAPTION);
    static_assert(style_system_menu == WS_SYSMENU);
    static_assert(style_thick_frame == WS_THICKFRAME);
    static_assert(style_minimize_box == WS_MINIMIZEBOX);
    static_assert(style_maximize_box == WS_MAXIMIZEBOX);
    static_assert(style_maximize == WS_MAXIMIZE);
    static_assert(style_overlapped_window == WS_OVERLAPPEDWINDOW);
    static_assert(extended_style_window_edge == WS_EX_WINDOWEDGE);

    // custom caption 창의 비클라이언트 판정이다.
    // 판정 자체는 `hit_test_window`가 하고 여기서는 창에서 좌표를 읽어 Win32 `HT*`로
    // 옮긴다. 모드를 받는 이유는 그 판정이 모드마다 다르기 때문이다 —
    // 전체 화면이면 어디를 눌러도 `HTCLIENT`다 (window_mode.h).
    //  - 캡션 띠의 자리는 `tree`에 담긴 `caption_element`가 선 자리다 (`caption_band_in`).
    //    tree가 없으면 client 맨 위다.
    [[nodiscard]] LRESULT caption_hit_test(
        HWND window, LPARAM long_parameter, std::uint32_t dpi, const caption_config& caption, const window_config& config, window_display_mode mode, const ui_tree* tree = nullptr);

    // 게시된 tree에서 (x, y)(client 물리 픽셀)에 제목 표시줄 안의 client 자리가 보이는가
    // (`ui_element::caption_client` — 앱 단추·앱이 세운 검색 칸 등).
    //  - 끌기 자리로 판정된 곳이 이것이면 `HTCLIENT`로 답한다. 그 칸은 tree가 그리고 tree가 누르므로,
    //    판정도 같은 tree에 물어야 칸을 더하고 빼는 것이 곧바로 판정에 든다.
    //  - 비활성 칸도 끌기 자리가 아니다. 칸 위를 눌러 창이 딸려 가면 안 된다.
    [[nodiscard]] bool caption_client_at(const ui_tree* tree, int x, int y) noexcept;

    // 이 모니터에서 최대화한 창이 설 화면 사각형이다 (`maximized_area_for`).
    // 작업 영역이 모니터와 같을 때만 자동 숨김 appbar가 있는 가장자리를 셸에 묻는다.
    [[nodiscard]] RECT maximized_window_bounds(const MONITORINFO& monitor) noexcept;

    // 최소 크기와 최대화 크기를 함께 정한다.
    // 최소 크기는 client 기준 물리 픽셀이고 그대로 창 크기로 넣는다 (비클라이언트가 0이라 더할 프레임이 없다).
    //  - 최대화 크기를 작업 영역으로 자르는 것은 **전체 화면이 아닐 때만**이다.
    //    덮으라고 준 자리를 작업 표시줄 두께만큼 스스로 비우게 된다.
    void apply_size_limits(MINMAXINFO* information, HWND window, int minimum_client_width, int minimum_client_height, window_display_mode mode) noexcept;

    // OS가 그리는 창 요소의 명암(`DWMWA_USE_IMMERSIVE_DARK_MODE`)과 DWM 테두리 색(`DWMWA_BORDER_COLOR`)이다.
    struct window_frame_theme
    {
        bool dark { false };
        COLORREF border { 0 };

        [[nodiscard]] bool operator==(const window_frame_theme&) const noexcept = default;
    };

    // 팔레트에서 명암과 테두리 색을 낸다.
    //  - 명암은 테마의 이름이 아니라 바탕의 밝기가 정한다.
    //  - 테두리는 구분선 색을 창 바탕 위에 얹은 불투명 색이다. DWM은 알파를 받지 않는다.
    [[nodiscard]] window_frame_theme window_frame_theme_of(const ui_color_palette& palette) noexcept;

    // custom caption을 가진 표면이다 (주 창·보조 창).
    // 시스템 캡션을 떼고 비클라이언트를 client로 만든 뒤, 캡션 자리·버튼·
    // 크기 조절 테두리를 직접 판정한다 (multi-window-design.md).
    //  - 캡션을 **그리는** 것은 앱이 tree에 담은 `caption_element`다.
    //    여기 있는 것은 OS가 비클라이언트로 묻는 것에 답하는 부분뿐이다.
    class caption_surface : public window_surface
    {
    public:
        explicit caption_surface(surface_context& context, std::u8string id = {}) noexcept;

        // 시스템 캡션을 뗀다 (창을 만든 직후 한 번).
        [[nodiscard]] static bool remove_system_caption(HWND window, std::u8string& error);
        // 캡션 자리에 DWM 그림자·테두리를 남긴다.
        // 모드를 받는 이유는 그 테두리의 한 줄이 전체 화면에서는 화면 맨 위의
        // 이음매로 보이기 때문이다 (`dwm_frame_top_margin_for`).
        //  - `WM_DWMCOMPOSITIONCHANGED`가 이것을 다시 적용하므로, 그 자리도 지금
        //    모드를 넘겨야 전체 화면 중의 합성 재시작이 이음매를 되살리지 않는다.
        //  - `glass`면 프레임을 창 전체로 넓힌다 (`MARGINS` -1). 배경 효과가 선 창은 그래야 client가 효과 위에
        //    알파대로 겹친다. 넓히지 않은 자리의 알파는 버려져 검게 보인다 (backdrop-design.md).
        static void apply_dwm_frame(HWND window, window_display_mode mode, bool glass = false) noexcept;

        // 창 테두리와 OS가 그리는 창 요소의 명암을 팔레트에 맞춘다. 주 창과 보조 창이 같은 규칙을 쓴다.
        //  - 같은 답에는 DWM을 다시 부르지 않는다. 매 frame 오는 길이다.
        //  - 고대비에서는 OS의 색을 쓴다. 걸어 둔 것이 있으면 기본값으로 되돌린다.
        void apply_frame_theme(color_theme theme, const ui_color_palette& palette) noexcept;
        // 마지막으로 DWM에 건 값이다. 걸지 않았거나 거두었으면 비어 있다.
        [[nodiscard]] const std::optional<window_frame_theme>& applied_frame_theme() const noexcept
        {
            return frame_theme_;
        }

        // 비클라이언트 hit test가 쓰는 캡션 치수다 (논리 픽셀).
        // 이 표면이 그리는 caption의 치수와 버튼 집합이다.
        // 비클라이언트 hit test와 창 스타일이 같은 값을 본다.
        //
        // **창이 붙어 있으면 OS 쪽도 함께 잇는다.** 버튼 집합은 창 스타일을
        // 정하고 제목은 Alt+Tab·작업 표시줄이 읽는데, 그 둘은 tree에 실려 있지
        // 않아 여기서만 갱신될 수 있다. 셋이 어긋나면 "버튼은 없는데 그 자리가
        // 최대화"인 창이 된다 (`caption_buttons`의 주석).
        //  - 바뀐 것이 없으면 OS를 부르지 않는다. 매 frame 오는 길이다.
        //  - 창을 만들기 **전**에 부르는 것이 그대로 남는다. 그때는 창이 없어
        //    값만 실리고, 스타일은 생성 인자가, 제목은 `CreateWindowExW`가 맡는다.
        void set_caption(const caption_config& caption);
        // 마지막으로 실린 캡션이다.
        // 비클라이언트 hit test·창 스타일·크기 한계가 전부 이 값에서 나오므로,
        // "새 frame이 실은 값이 실제로 여기 닿았는가"를 이것으로 묻는다.
        [[nodiscard]] const caption_config& caption() const noexcept
        {
            return caption_;
        }
        // 사용자가 이보다 작게 줄일 수 없는 client 크기다 (논리 픽셀).
        void set_minimum_client_size(float width, float height) noexcept;
        [[nodiscard]] float minimum_client_width() const noexcept
        {
            return minimum_client_width_;
        }
        [[nodiscard]] float minimum_client_height() const noexcept
        {
            return minimum_client_height_;
        }

        // 이 표면이 지금 서 있는 모습이다.
        // 창 스타일·비클라이언트 판정·크기 한계·DWM 프레임이 **모두 이 값 하나를**
        // 본다. `set_caption`이 버튼 집합에서 스타일을 다시 세울 때도 이 값을 함께
        // 넣으므로, 전체 화면이 스타일을 뒤에서 손보다 캡션 갱신 한 번에 지워지는
        // 길이 없다 (window_mode.h).
        [[nodiscard]] window_display_mode display_mode() const noexcept;
        // 테두리 없는 전체 화면인가다.
        [[nodiscard]] bool fullscreen() const noexcept
        {
            return before_fullscreen_.has_value();
        }
        // OS가 이 창의 제목 표시줄을 활성 모양으로 그리라고 한 상태인가다 (`WM_NCACTIVATE`). caption의 모습이 이것을
        // 따른다 (`frame_state::window_active`).
        [[nodiscard]] bool window_active() const noexcept
        {
            return window_active_;
        }
        // 첫 표시 뒤에 켠다. 그 전의 동기 메시지는 창이 자리를 잡는 중이라 배치로 보고하지 않는다.
        void track_placement(bool enabled) noexcept;
        // 명시적 배치 전환 한 번이다 (전체 화면 전환, 앱의 배치 요청).
        //  - 사는 동안 `SetWindowPlacement`·`SetWindowPos`의 동기 메시지가 중간 배치를 보고하지 않는다. 끝난 뒤
        //    부른 쪽이 최종 배치를 한 번 알린다.
        //  - 그 사이의 `WM_DPICHANGED`는 제안 사각형을 쓰지 않는다 (`applying_placement`). 자리를 이미 물리
        //    픽셀로 주었다.
        //  - **보고를 켜고 끄는 값과 따로 둔다.** 한 값이 둘을 겸하면 첫 표시 전의 배율 변경까지 제안 사각형을
        //    잃는다. 끝날 때는 직전 값으로 돌아가므로 겹쳐 써도 바깥 범위가 끝날 때까지 전환 중이다.
        class placement_transition
        {
        public:
            explicit placement_transition(caption_surface& surface) noexcept;
            ~placement_transition();
            placement_transition(const placement_transition&) = delete;
            placement_transition& operator=(const placement_transition&) = delete;

        private:
            caption_surface& surface_;
            bool previous_ { false };
        };
        [[nodiscard]] bool applying_placement() const noexcept
        {
            return applying_placement_;
        }
        void queue_placement_report() noexcept;
        // 배치 추적에 쓰는 메시지를 처리한다. 지금 최종 배치를 알릴 때면 참이다.
        //  - 끌기·최대화·모아 둔 보고의 상태를 바꾸므로 메시지마다 한 번만 부른다.
        [[nodiscard]] bool handle_placement_message(UINT message, WPARAM word_parameter, LPARAM parameter) noexcept;

        // 전체 화면으로 넣거나 뺀다.
        // 실제로 상태가 바뀌었으면 참이다 (이미 그 상태이거나 모니터·배치를 읽지
        // 못하면 거짓이고 아무것도 건드리지 않는다).
        //
        // 들어갈 때 갈무리하는 것은 **둘**이다: `GWL_EXSTYLE`와 `WINDOWPLACEMENT`
        // 전부(`rcNormalPosition`과 `showCmd`). 앞의 것은 나머지 비트가 우리 것이
        // 아니라 되돌릴 수밖에 없는 값이고, 뒤의 것은 **전체 화면으로 옮기는
        // `SetWindowPos`가 덮어쓰는** 값이다 — 갈무리하지 않으면 들어서는 순간
        // 돌아갈 자리가 사라진다 (`placement_to_report`).
        //  - **`GWL_STYLE`은 갈무리하지 않는다.** 들어갈 때가 버튼 집합과 모드로
        //    계산해 세우는 값이라 나올 때도 같은 계산이어야 한다. 갈무리한 비트를
        //    되돌리면 전체 화면인 동안 앱이 바꾼 버튼 집합이 그 순간 지워져,
        //    캡션이 그리지 않는 버튼의 시스템 기능만 되살아난다 (window_mode.h의
        //    `window_style_for`).
        bool set_fullscreen(bool enter);
        // 전체 화면 배치 요청이 명시한 복원 자리만 바꾼다. 덮고 있는 창은 움직이지 않는다.
        void set_fullscreen_restore(const WINDOWPLACEMENT& placement) noexcept;
        // 전체 화면 창을 **지금** 모니터의 사각형에 다시 앉힌다.
        // 다시 앉혔으면 참이다 (전체 화면이 아니거나 모니터를 읽지 못하면 거짓이고
        // 아무것도 건드리지 않는다).
        //  - 배율 변화와 화면 변화가 부른다 (`WM_DPICHANGED`·`WM_DISPLAYCHANGE`).
        //    덮을 자리를 정하는 것은 배율도 옛 사각형도 아닌 **모니터**라, 배율
        //    변화에서 OS가 제안하는 사각형(지금 창을 새 배율로 곱한 것)은 전체
        //    화면 창에 쓸 수 없다 (win32_window.cpp).
        bool reapply_fullscreen_bounds();
        // 전체 화면에 들어가기 전에 갈무리해 둔 배치다.
        // **비어 있다는 것이 곧 "전체 화면이 아니다"이다** — 앱에 알릴 배치를 고르는
        // `placement_to_report`가 이 값을 그대로 받는다.
        [[nodiscard]] std::optional<window_placement> placement_before_fullscreen() const noexcept;

        // caption 버튼의 hover는 비클라이언트 메시지로만 도착하므로
        // UI thread가 따로 추적한다.
        void update_caption_hover(caption_button_hover hover) noexcept;

        // caption chrome이 맡는 메시지다 (비클라이언트 판정·hover·버튼·
        // 크기 한계·시스템 메뉴·DWM 프레임).
        // 처리했으면 그 결과고, 아니면 nullopt라 호출자가 자기 처리를 이어 본다.
        [[nodiscard]] std::optional<LRESULT> handle_caption_message(UINT message, WPARAM word_parameter, LPARAM long_parameter);

        [[nodiscard]] static bool is_caption_button(WPARAM hit) noexcept;
        [[nodiscard]] static caption_button_hover caption_hover_from_hit(WPARAM hit) noexcept;

    protected:
        // 비클라이언트 캡션 버튼의 클릭이다.
        // 주 창은 tree에 등록된 액션으로, 보조 창은 그 창에 직접 실행한다
        // (multi-window-design.md).
        [[nodiscard]] virtual bool execute_caption_button(WPARAM hit) = 0;

        // 창의 모습(최대화·전체 화면·활성)을 싣고 비클라이언트 hover를 상호작용 상태에 합친다.
        void prepare_frame(frame_state& state) override;

        // 주 창·보조 창은 설정을 따라 OS 파일 끌기를 받는다
        // (os-dragdrop-design.md — popup만 기본값 그대로 받지 않는다).
        [[nodiscard]] bool accepts_file_drop() const noexcept override
        {
            return context_.config().accept_file_drop;
        }

        // 배경 효과가 선 창은 DWM 프레임을 창 전체로 넓힌다. 이 표면이 프레임을 다시 거는 자리(전체 화면 전환·합성
        // 재시작)도 이 값을 따른다.
        void backdrop_frame_changed(bool active) noexcept override;

    private:
        // 활성 상태가 바뀌면 창을 다시 그린다.
        void update_window_active(bool active) noexcept;
        void track_non_client_mouse_leave() noexcept;
        void show_system_menu(POINT position) const;
        // 이 창이 지금 있는 모니터를 덮는 사각형이다.
        // 모니터를 읽지 못하면 빈 값이라 부른 쪽이 아무것도 하지 않는다.
        //  - 들어갈 때와 다시 앉힐 때가 **같은 유도**를 본다. 둘이 갈리면 "전체
        //    화면은 rcMonitor를 덮는다"가 들어선 순간에만 참인 말이 된다.
        [[nodiscard]] std::optional<window_bounds> fullscreen_bounds_of_monitor() const noexcept;
        // 이 창이 지금 있는 모니터다. 읽지 못하면 빈 값이다.
        //  - 덮을 사각형과 돌아갈 자리의 좌표 변환이 **한 번 읽은 값**을 함께 본다.
        [[nodiscard]] std::optional<MONITORINFO> monitor_information() const noexcept;
        // 지금 배치를 보고해도 되는 창인가 (추적 중이고, 전환·끌기·전체 화면·숨김·최소화가 아니다).
        [[nodiscard]] bool placement_reportable() const noexcept;

        // 전체 화면에 들어가기 전의 창이다.
        // 나올 때 이 둘을 그대로 되돌리면 프레임과 자리가 제자리로 온다.
        //  - **창 스타일은 여기 없다.** 그것은 갈무리해 둘 값이 아니라 버튼 집합과
        //    모드에서 다시 나는 값이다 (`set_fullscreen`). 갈무리해 두면 전체 화면
        //    동안의 캡션 갱신보다 낡은 비트가 나올 때 되살아난다.
        struct saved_window_frame
        {
            window_style_bits extended_style { 0 };
            WINDOWPLACEMENT placement {};
        };

        bool tracking_placement_ { false };
        bool applying_placement_ { false };
        bool in_size_move_ { false };
        bool placement_pending_ { false };
        bool last_maximized_ { false };
        // 새 창은 활성이 아니다. 활성화 없이 보인 창(`SW_SHOWNOACTIVATE`)에는 `WM_NCACTIVATE`가 오지 않는다.
        bool window_active_ { false };
        caption_config caption_ {};
        // 전체 화면이면 값이 있고 아니면 비어 있다.
        // **곁에 `bool`을 두지 않는다** — 없음이 곧 상태다 (app_host.h의 "빈 값이 곧
        // 스위치"와 같은 규칙). 둘로 나누면 "전체 화면인데 되돌릴 것이 없는" 상태가
        // 표현 가능해지고, 그 상태로 빠지면 창은 영영 화면에 붙박인다.
        std::optional<saved_window_frame> before_fullscreen_ {};
        std::optional<window_frame_theme> frame_theme_ {};
        float minimum_client_width_ { 0.0f };
        float minimum_client_height_ { 0.0f };
        // 배경 효과가 선 창이라 DWM 프레임을 창 전체로 넓혔다 (`backdrop_frame_changed`).
        bool backdrop_glass_ { false };
        caption_button_hover hovered_caption_button_ { caption_button_hover::none };
        std::chrono::steady_clock::time_point nc_hover_since_ {};
        bool tracking_non_client_mouse_ { false };
        // 왼쪽 버튼을 누른 캡션 단추의 판정이다 (`HTMINBUTTON`·`HTMAXBUTTON`·`HTCLOSE`, 아니면 `HTNOWHERE`).
        WPARAM pressed_caption_hit_ { HTNOWHERE };
    };

    // 캡션 단추의 뗌이 그 단추를 실행하는가다.
    //  - 누른 단추와 뗀 단추가 같아야 한다. 다른 곳에서 눌러 닫기 위에서 떼면 닫지 않는다 (OS의 캡션 단추와 같다).
    //  - 전체 화면이면 실행하지 않는다. 틀(`WS_THICKFRAME`)이 빠진 동안 오는 비클라이언트 메시지는 들어가기 전에
    //    시작된 누름의 꼬리라, 실행하면 전체 화면으로 들어가는 순간 창이 닫히거나 줄어든다.
    [[nodiscard]] bool caption_click_executes(WPARAM pressed_hit, WPARAM released_hit, window_display_mode mode) noexcept;
}

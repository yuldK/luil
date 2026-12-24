#pragma once

// 탭 페이지다: 선택·닫기·끌어서 순서 바꾸기·가로 스크롤과,
// 넘칠 때 나타나는 넘침 메뉴 버튼(popup으로 탭 목록을 띄운다),
// 우클릭으로 여는 탭 컨텍스트 메뉴, 가운데 버튼 닫기.
// 탭 막대의 모양·닫기 단추·상태 표시·넘침 방식을 고르고 견본 막대로 미리 본다.

#include "demo/common.h"
#include "luil/app/app_host.h"
#include "luil/theme/ui_style.h"
#include "luil/ui/ui_events.h"
#include "luil/ui/ui_tree.h"

#include <vector>

namespace demo {
    // --- 이 페이지의 메시지 ---
    struct tab_select_intent
    {
        std::u8string key {};
    };

    struct tab_close_intent
    {
        std::u8string key {};
    };

    struct tab_reorder_intent
    {
        std::u8string moved {};
        std::u8string target {};
        luil::drop_side side { luil::drop_side::before };
    };

    struct tab_scroll_intent
    {
        float delta { 0.0f };
    };

    struct tab_overflow_intent
    {
        bool open { false };
    };

    // 탭을 우클릭했다. 좌표는 물리 픽셀(창 좌표)이다.
    struct tab_menu_intent
    {
        std::u8string key {};
        float x { 0.0f };
        float y { 0.0f };
    };

    // 탭 컨텍스트 메뉴에서 고른 명령이다.
    struct tab_menu_command_intent
    {
        std::u8string command {};
    };

    struct tab_menu_close_intent
    {
    };

    struct tab_detach_intent
    {
        std::u8string key {};
        std::optional<luil::window_screen_anchor> anchor {};
    };

    struct tab_attach_intent
    {
        std::u8string key {};
        std::u8string target {};
        luil::drop_side side { luil::drop_side::after };
    };

    struct tab_window_metrics_intent
    {
        std::u8string key {};
        float width { 640.0f };
        float height { 360.0f };
        float scale { 1.0f };
    };

    // 탭 막대 설정 한 칸을 바꿨다 (`setting`은 칸 이름, `value`는 고른 값).
    struct tab_setting_intent
    {
        std::u8string setting {};
        std::u8string value {};
    };

    class tabs_page
    {
    public:
        tabs_page();

        bool handle(const luil::app_message& message);
        [[nodiscard]] std::unique_ptr<luil::ui_element> build(float width, float height, float scale);

        // 셸이 고른 앱 스타일이다. 이 페이지의 막대·분리된 창·메뉴가 그 색과 치수를 쓰고, 여기서 고른 막대 모양만 얹는다.
        // 그 frame의 막대가 이 값으로 배치되도록 build 전에 부른다.
        // 비었으면 내장 스타일이다. 같은 포인터를 다시 주면 아무것도 바꾸지 않는다.
        void set_app_style(const std::shared_ptr<const luil::ui_style>& style);
        // 넘침 메뉴가 열려 있으면 탭 막대 오른쪽 아래에 popup을 단다.
        // 같은 frame에서 build가 만든 element의 자리(bounds)를 쓰므로 build 뒤에 불러야 한다.
        [[nodiscard]] std::vector<luil::ui_popup> make_popups(float scale) const;
        [[nodiscard]] std::vector<luil::ui_window> make_windows() const;
        [[nodiscard]] static std::vector<luil::input_action> route_key(const luil::ui_tree* tree, const luil::key_pressed_event& event);

        // 떠 있는 popup을 닫는다 (페이지 이동·Esc·바깥 클릭).
        void close_popups() noexcept
        {
            overflow_open_ = false;
            menu_key_.clear();
        }

        [[nodiscard]] static std::vector<luil::input_action> route_wheel(const luil::ui_tree& tree, const luil::mouse_wheel_event& event, float delta);

        // Tab이 옮긴 초점을 탭 띠 안으로 들인다.
        [[nodiscard]] static std::vector<luil::input_action> route_reveal(const luil::ui_tree& tree, const luil::ui_element_id& focused);

    private:
        struct tab_entry
        {
            std::u8string key {};
            std::u8string label {};
        };

        // 탭을 닫고, 고른 탭이었으면 이웃 탭을 고른다.
        void close_tab(const std::u8string& key);

        struct detached_tab
        {
            tab_entry tab {};
            float width { 640.0f };
            float height { 360.0f };
            float scale { 1.0f };
            std::optional<luil::window_screen_anchor> anchor {};
        };

        void reveal_selected();
        void run_command(const std::u8string& command, const std::u8string& key);
        // 모양·닫기 단추·상태 표시를 고르는 줄과 그 견본이다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> make_settings() const;
        // 이번 build의 탭 폭이다 (논리 픽셀, 줄이기를 켜면 자리에 맞춰 준다). 고른 탭을 레인 안으로 들일 때 쓴다.
        float tab_width_ { 150.0f };
        // 이 페이지가 앱 스타일로 쓰는 값이다. 탭 막대는 config에 모양을 적지 않고 배치 문맥에서 이 값을 읽는다 —
        // 본 막대와 분리된 창의 막대가 한 번 고른 모양으로 함께 바뀐다 (공용 스타일).
        luil::ui_style style_ { luil::default_ui_style() };
        // 셸이 고른 스타일과, 이 페이지에서 고른 막대 모양이다. 고르지 않은 칸은 앱 스타일의 값이 선다.
        std::shared_ptr<const luil::ui_style> app_style_ {};
        std::optional<luil::tab_bar_variant> variant_ {};
        std::optional<luil::tab_close_visibility> close_visibility_ {};
        std::optional<luil::tab_indicator_placement> indicator_ {};
        void compose_style();
        // 한 탭씩 넘기기와 자리가 모자라면 줄이기다.
        bool step_overflow_ { false };
        bool shrink_ { false };
        std::vector<tab_entry> closed_ {};
        std::vector<detached_tab> detached_ {};
        float lane_width_ { 0.0f };
        std::vector<tab_entry> tabs_ {};
        std::u8string selected_ {};
        float scroll_ { 0.0f };
        bool overflow_open_ { false };
        // 컨텍스트 메뉴를 연 탭이다. 비어 있으면 메뉴가 닫혀 있다.
        std::u8string menu_key_ {};
        float menu_x_ { 0.0f };
        float menu_y_ { 0.0f };
        int next_tab_ { 0 };
        // 이번 build가 만든 탭 막대다.
        // popup의 자리 계산에만 쓰고 frame이 게시되기 전까지만 유효하다.
        const luil::ui_element* bar_ { nullptr };
    };
}

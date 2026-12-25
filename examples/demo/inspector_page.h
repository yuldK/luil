#pragma once

#include "demo/common.h"
#include "demo/inspector_state.h"

#include "luil/theme/ui_style.h"
#include "luil/ui/commands.h"
#include "luil/ui/ui_inspect.h"

#include <memory>
#include <string>
#include <utility>

namespace demo {
    // 검사기를 켜는 단축키다 (palette_shortcut의 Ctrl+Shift+P와 겹치지 않는다).
    inline constexpr luil::key_chord inspector_shortcut { luil::key_code::key_i, true, true };

    // 데모 셸의 확인용 상태 글이다. 글은 셸이 짓고 검사기 페이지는 받은 대로 그린다.
    struct inspector_shell_status
    {
        // 메뉴 막대의 상태와 마지막 메뉴 명령이다 (`shell_menu::state_text`, `shell_menu::last_command_text`).
        std::u8string menu_state {};
        std::u8string menu_last {};
        // 사이드바 접힘 스프링의 상태와 페이지 전환의 상태다.
        std::u8string sidebar_motion {};
        std::u8string page_transition {};
    };

    // 낮은 창에서 페이지를 흘린다.
    struct inspector_scroll_intent
    {
        float delta { 0.0f };
    };

    // 실행 중 검사기 overlay다 (inspector-design.md). 켜면 마우스를 올린 요소의 윤곽과 정보 상자가 창 위에 얹히고, 단추로
    // 조상 단계와 선택을 옮긴다. 상태 줄 다섯(`inspector-state`·`inspector-pick`·`inspector-levels`·`inspector-selected`·
    // `inspector-count`)을 UIA와 화면으로 되읽는다.
    //  - 데모 셸의 상태 넷(`shell-menu-state`·`shell-menu-last`·`sidebar-motion`·`page-transition-state`)도 이 페이지가
    //    보인다. 셸 화면에 늘 서 있으면 처음 보는 사람에게 디버그 화면으로 읽히고 탐색 목록이나 본문에 겹친다.
    //  - 내용이 창보다 높으면 흘린다. 셸 상태 넷이 맨 아래라 잘리면 읽을 길이 없다.
    class inspector_page
    {
    public:
        bool handle(const luil::app_message& message);
        // 셸이 frame마다 이 페이지를 짓기 전에 넘긴다.
        void set_shell_status(inspector_shell_status status) noexcept
        {
            shell_status_ = std::move(status);
        }
        // 셸이 주 tree에 싣는 스타일이다. 선택 이동이 화면과 같은 배치 위에서 움직이게 같은 값으로 배치한다.
        void set_style(std::shared_ptr<const luil::ui_style> style) noexcept
        {
            style_ = std::move(style);
        }
        [[nodiscard]] std::unique_ptr<luil::ui_element> build(float width, float height, float scale);
        // frame에 실을 설정이다 (`ui_frame::inspector`).
        [[nodiscard]] luil::inspector_config config() const;
        [[nodiscard]] const inspector_state& state() const noexcept;

    private:
        // 흘리는 창까지 지은 페이지다. 글 길이가 달라도 요소 수는 같다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> assemble(float& content_height) const;
        [[nodiscard]] luil::ui_tree page_tree() const;

        inspector_state state_ { luil::inspector_pick::hovered };
        inspector_shell_status shell_status_ {};
        std::shared_ptr<const luil::ui_style> style_ {};
        float scroll_ { 0.0f };
        // 마지막으로 지은 크기다. 선택 이동이 같은 크기의 tree 위에서 움직인다.
        float width_ { 1000.0f };
        float height_ { 700.0f };
        // 지난 build가 센 내용의 높이다 (논리 픽셀). 흘림의 한계를 이 값으로 다듬는다.
        float content_height_ { 0.0f };
        float scale_ { 1.0f };
    };
}

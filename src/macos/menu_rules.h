#pragma once

#include "luil/text/string_table.h"
#include "macos/macos_input.h"

#include <string>
#include <string_view>

// macOS 메뉴 막대의 값 규칙이다. AppKit을 모르는 층이라 core test로 돈다 (app_menu_macos.mm과 macos_app.mm이 쓴다).
namespace luil::macos {
    // 앱보다 메뉴가 먼저 받는 단축키다. 닫기(Command+W)는 여기에 없다. 앱이 갖지 않은 때에만 메뉴에 간다.
    enum class menu_shortcut
    {
        // 메뉴의 것이 아니다. 앱의 키로 간다.
        none,
        // Command+Q
        quit,
        // Command+H
        hide,
        // Option+Command+H
        hide_others,
        // Command+M
        minimize,
    };

    // 키 누름 하나가 메뉴의 단축키인가다.
    //  - 수정자가 정확히 맞을 때만이다. Shift나 Control이 더 있으면 앱의 키다. Caps Lock은 수정자로 보지 않는다.
    //  - 키 이름은 앱 단축키와 같은 규칙(`named_key`)이다. 한글 입력 소스처럼 배열이 영문자를 내지 않으면 자리로 고른다.
    //  - `standard_items`가 거짓이면 Command+Q만 메뉴의 것이다 (`application_config::standard_menu_items`).
    [[nodiscard]] menu_shortcut menu_shortcut_of(const key_input& input, bool standard_items) noexcept;

    // 키 누름 하나가 닫기(Command+W)인가다. 수정자가 정확히 맞아야 하고, 배열이 W가 아닌 ASCII 글자를 내면 아니다.
    // 한글 입력 소스처럼 ASCII 글자를 내지 않으면 자리로 고른다.
    //  - 메뉴가 앞서 가져가는 단축키가 아니다. 키보드가 웹뷰에 있을 때 페이지보다 앱에 먼저 물을 키를 가른다.
    [[nodiscard]] bool close_shortcut(const key_input& input) noexcept;

    // 윈도우 메뉴의 항목이 겨누는 창(키 창)의 상태다.
    struct menu_window_state
    {
        // 이 앱의 host가 세운 주 창·보조 창이 키 창인가다. 키 창이 없거나 popup 판·도킹 표면·파일 패널이면 거짓이다.
        bool window { false };
        // 창 모양이 최소화를 받는가다. 소유된 보조 창(`NSPanel`)은 거짓이다.
        bool miniaturizable { false };
        // 전체 화면이거나 드나드는 중이다.
        bool fullscreen { false };
        // 닫기를 받는가다. 주 창은 늘 받고, 보조 창은 앱이 닫기(`ui_window::close`)를 준 것만 받는다.
        bool closable { false };
    };
    [[nodiscard]] bool menu_can_close(const menu_window_state& state) noexcept;
    [[nodiscard]] bool menu_can_minimize(const menu_window_state& state) noexcept;
    [[nodiscard]] bool menu_can_zoom(const menu_window_state& state) noexcept;

    // 메뉴 막대의 글이다.
    struct app_menu_labels
    {
        std::u8string hide {};
        std::u8string hide_others {};
        std::u8string show_all {};
        std::u8string quit {};
        std::u8string edit {};
        std::u8string undo {};
        std::u8string redo {};
        std::u8string cut {};
        std::u8string copy {};
        std::u8string paste {};
        std::u8string select_all {};
        std::u8string window {};
        std::u8string close {};
        std::u8string minimize {};
        std::u8string zoom {};

        [[nodiscard]] bool operator==(const app_menu_labels&) const = default;
    };
    // 라이브러리 표의 조회와 앱 제목으로 글을 짓는다. 언어는 텍스트 편집 메뉴와 같은 규칙으로 고른 조회(`text_edit_menu_strings`)를 준다.
    [[nodiscard]] app_menu_labels make_app_menu_labels(const string_lookup& strings, std::u8string_view title);
}

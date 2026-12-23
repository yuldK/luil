#pragma once

#include "luil/ui/ui_element.h"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace luil {
    // 메뉴 항목 하나의 설정이다.
    //  - `header`는 누르지 않는 묶음 제목 줄이다 ("최근 항목"). 강조·↑↓·접근 키·기본 항목이 건너뛰고, 보조 기술에는
    //    메뉴 항목이 아니라 이름만 있는 글(`static_text`)로 읽혀 항목 수·위치에 들지 않는다. 흐리게 그리지 않는다 —
    //    꺼진 항목이 아니라 제목이다.
    enum class menu_item_kind
    {
        action,
        check,
        radio,
        header
    };

    // 항목 오른쪽 글(`menu_item_config::shortcut_text`)의 뜻이다.
    enum class menu_trailing_kind
    {
        // 단축키다 ("Ctrl+O"). 보조 기술에는 단축키(UIA AcceleratorKey)로 알린다.
        shortcut,
        // 부가 정보다 ("12개 · 1.2 GB"). 단축키로 알리면 오답이라 도움말(UIA HelpText)로 알린다.
        detail,
    };

    struct menu_item_config
    {
        // 항목을 가리키는 앱 정의 키다 (ui_element_id::owner 규약).
        std::u8string key {};
        std::u8string label {};
        // 0이면 아이콘이 없다.
        char32_t icon { 0 };
        // 거짓이면 흐리게 그리고 눌리지 않으며 키보드 탐색이 건너뛴다.
        bool enabled { true };
        // 참이면 이 항목 위에 구분선을 긋는다.
        bool separator_above { false };
        menu_item_kind kind { menu_item_kind::action };
        bool checked { false };
        // 오른쪽에 그리는 글이다 (단축키나 부가 정보, `trailing_kind`). 표시만 하는 열이다. 실행의 일치 판정은 명령표가 맡는다.
        std::u8string shortcut_text {};
        std::vector<menu_item_config> children {};
        // 접근 키다. 영문자나 숫자 하나이고 대소문자를 가리지 않는다. 0이면 없다 (docs/menu-bar-design.md).
        //  - 메뉴 막대에서 연 메뉴(하위 메뉴 포함)만 받는다. 수식 키 없는 그 글자 키가 이 항목을 고른다. 맞는 항목이
        //    하나면 실행하고(하위 메뉴가 있으면 연다) 여럿이면 다음 것으로 강조만 옮긴다.
        //  - 컨텍스트 메뉴·명령 팔레트에서는 쓰지 않는다. 그 글자는 문자 경로(검색 칸)의 것이다.
        //  - 글자가 라벨에 없으면 라벨 뒤에 "(N)"을 붙여 그린다 (폭에도 든다). 접근 이름에는 붙이지 않는다.
        //  - 밑줄은 그 글자 아래에 긋는다. 긋는지는 메뉴가 정한 값(`menu_config::show_access_underline`)을 따르고, 그 값이
        //    비어 있으면 막대가 선 동안(`interaction_snapshot::menu_keys`)이다. `make_menu_bar_popup`은 앱이 비워 둔 값을
        //    막대를 연 방법으로 채워, 키보드로 연 막대의 메뉴에만 긋는다. 밑줄이 없어도 "(N)"과 글자 키의 고르기는 그대로다.
        char32_t access_key { 0 };
        // 일부 켜짐이다 ("모두 선택" 아래 일부만 켜진 것). `check`에서만 뜻이 있다.
        //  - 참이면 `checked`보다 앞서 가운데 줄로 그리고, 보조 기술에는 일부 상태(UIA ToggleState_Indeterminate)로 읽힌다.
        //  - 누름의 결과(다음 상태)는 앱이 정한다.
        bool mixed { false };
        menu_trailing_kind trailing_kind { menu_trailing_kind::shortcut };
        // 항목 글 아래에 흐리게 그리는 한 줄이다 — 꺼진 이유("먼저 폴더를 열어야 합니다")나 한 줄 안내.
        //  - 비면 줄을 만들지 않는다. 있으면 그 항목의 줄이 `menu_description_height`만큼 높아진다 (`menu_item_height_for`).
        //  - 보조 기술에는 도움말(UIA HelpText)로 나간다. 꺼진 항목에서도 읽힌다. 키보드가 꺼진 항목을 건너뛰는 규약은 그대로다.
        //  - 묶음 제목(`header`)에는 쓰지 않는다.
        std::u8string description {};
    };

    // 고른 항목의 키를 담은 메시지다.
    using menu_message_factory = std::function<input_action(const std::u8string& key)>;

    struct menu_config
    {
        // 같은 화면에 메뉴가 여럿일 때 구분하는 키다.
        // 채워도 키보드 탐색은 그대로 붙는다 — 정책의 `menu_kinds`는 kind로만 찾는다.
        std::u8string owner {};
        std::vector<menu_item_config> items {};
        // 없으면 항목이 눌리지 않는다.
        menu_message_factory select {};
        // 열림 경로는 앱 상태다. 자식이 있는 항목만 이 메시지를 낸다.
        menu_message_factory open_submenu {};
        ui_action close_submenu {};
        std::size_t depth { 0 };
        std::u8string opened_key {};
        std::u8string parent_surface {};
        std::u8string anchor_key {};
        std::chrono::milliseconds hover_delay { 300 };
        // 메뉴 둘레에 1px 선을 긋는다. 둥근 popup 창에 담을 때는 끈다 — 사각 선이 모서리에서 튀어나오고, OS가 같은
        // 모양의 테두리를 긋는다 (`make_menu_popup`이 popup 모양에 맞춰 정한다).
        bool border { true };
        // 강조가 없거나 강조한 항목이 사라졌을 때 Enter가 고를 항목의 키다 (명령 팔레트의 첫 결과).
        //  - 강조가 없는 동안 그 항목을 강조와 같은 바탕으로 그려 무엇이 실행될지 보인다.
        //  - 비어 있으면 지금처럼 강조 없는 Enter는 아무것도 하지 않는다.
        std::u8string default_key {};
        // 끝 항목(하위 메뉴가 없는 것)을 고르면 `select` 다음에 함께 내는 메시지다 (고르면 닫히는 메뉴).
        ui_action after_select {};
        // 참이면 체크·라디오 표식 칸을 아이콘 칸과 따로 둔다. 체크·라디오 항목이 표식과 자기 아이콘(`icon`)을 함께 보인다.
        //  - 메뉴 전체의 열 구성이라 모든 항목의 글 시작 자리가 같다. 표식 칸만큼 메뉴가 넓어진다 (`width_for`).
        //  - 거짓(기본)이면 지금처럼 한 칸이다. 체크는 표식만, 라디오는 점만 그리고 아이콘을 그리지 않는다.
        bool separate_mark_column { false };
        // 메뉴 높이의 상한이다 (논리 픽셀). 0이면 제한이 없다 — 지금과 같다 (docs/menu-scroll-design.md).
        //  - 항목이 상한보다 길면 메뉴 안쪽이 흐른다. `height_for`가 상한을 반영하고 `content_height_for`가 전체 높이다.
        float maximum_height { 0.0f };
        // 흘러간 양이다 (논리 픽셀, 앱 상태). `arrange`가 [0, `maximum_scroll_for`]로 다듬는다.
        float scroll_offset { 0.0f };
        // 메뉴 안쪽을 흘리자는 메시지다 (delta는 논리 픽셀, 휠과 같은 부호 — 양수면 아래 항목이 드러난다).
        //  - 휠·터치 끌기와, ↑↓·접근 키가 옮긴 강조를 창 안으로 들이는 따라가기가 이것을 쓴다.
        //  - 없으면 넘치는 메뉴도 흐르지 않고 아래가 잘린다. 상한을 둔 앱은 이것을 함께 준다.
        std::function<input_action(float delta)> scroll {};
        // 흘린 자리를 이 백분율로 하라는 절대 메시지다 (0~100, 100은 끝). 있으면 보조 기술에 흘리는 메뉴(UIA Scroll 패턴)로 선다.
        std::function<input_action(float percent)> scroll_to_percent {};
        // 접근 키 밑줄을 긋는가 (docs/menu-bar-design.md의 결정 8).
        //  - 비어 있으면 지금처럼 메뉴 막대가 선 동안(`interaction_snapshot::menu_keys`) 긋는다.
        //  - `make_menu_bar_popup`이 `menu_bar_state::keyboard`로 채운다 — 포인터로 연 막대 메뉴에는 밑줄이 없고 Alt·F10으로
        //    연 메뉴에는 선다. `make_submenu_popup`은 하위 메뉴가 비워 두면 부모 값을 물려준다.
        //  - 그리기만 바꾼다. "(N)" 덧붙임과 폭(`width_for`), 글자 키의 고르기는 그대로다.
        std::optional<bool> show_access_underline {};
    };

    // 고를 수 있는 항목인가다. 꺼진 항목과 묶음 제목은 강조·↑↓·접근 키가 건너뛴다.
    [[nodiscard]] constexpr bool menu_item_selectable(const menu_item_config& item) noexcept
    {
        return item.enabled && item.kind != menu_item_kind::header;
    }

    // 항목 한 줄의 데스크톱 기본 높이, 구분선 줄의 높이, 메뉴 둘레 여백이다 (논리 픽셀). 실제 줄 높이는 스타일이 정한다
    // (`ui_control_sizes::menu_item_height`).
    inline constexpr float menu_item_height { 26.0f };
    inline constexpr float menu_separator_height { 9.0f };
    inline constexpr float menu_padding { 4.0f };
    // 설명 줄(`menu_item_config::description`)이 항목에 더하는 높이다 (논리 픽셀, 글자 크기에 따라 `menu_row_height`처럼 큰다).
    inline constexpr float menu_description_height { 16.0f };
    // 글 앞의 칸 하나(표식 또는 아이콘 16과 간격 6)의 폭이다 (논리 픽셀). 표식 칸을 따로 두면 두 칸이다.
    inline constexpr float menu_mark_column { 22.0f };
    // 지금 글자 크기에서 항목 한 줄의 높이다 (논리 픽셀). 시스템이 글자를 키운 만큼 스타일의 줄 높이를 키운다.
    //  - 이 줄과 아래 높이 함수들의 `metrics`는 메뉴를 배치할 스타일의 치수다. 주지 않으면 내장 스타일의 것이다.
    //  - 줄을 그대로 두면 키운 글자가 줄을 넘어 이웃 항목에 닿는다. 메뉴 자리를 세는 쪽은 상수가 아니라 이것을 쓴다.
    [[nodiscard]] float menu_row_height() noexcept;
    [[nodiscard]] float menu_row_height(const ui_metrics& metrics) noexcept;
    // 항목 하나의 높이다 (논리 픽셀). 설명 줄이 있으면 그만큼 높다. 높이·배치·popup 크기가 모두 이것을 쓴다.
    [[nodiscard]] float menu_item_height_for(const menu_item_config& item) noexcept;
    [[nodiscard]] float menu_item_height_for(const menu_item_config& item, const ui_metrics& metrics) noexcept;

    // 컨텍스트 메뉴·드롭다운 목록의 본체다.
    // 통상 popup tree의 root로 두고, 정책의 menu_kinds가
    // {menu, menu_item}을 돌려주면 ↑/↓/Enter/Esc 탐색이 붙는다.
    // 어느 항목을 고를지는 메시지로만 내고 열림·닫힘은 앱 상태다.
    class menu_element final : public ui_element
    {
    public:
        explicit menu_element(menu_config config);
        [[nodiscard]] const menu_config& config() const noexcept;
        [[nodiscard]] bool has_submenu(std::u8string_view key) const noexcept;
        [[nodiscard]] std::optional<std::vector<input_action>> open_submenu(std::u8string_view key) const;

        // 이 설정의 전체 높이다 (논리 픽셀).
        // 담는 쪽이 popup 크기에 같은 값을 쓴다.
        //  - `maximum_height`가 있으면 그것을 넘지 않는다.
        [[nodiscard]] static float height_for(const menu_config& config) noexcept;
        [[nodiscard]] static float height_for(const menu_config& config, const ui_metrics& metrics) noexcept;
        // 상한 없이 모든 항목을 담는 높이다 (논리 픽셀, 둘레 여백 포함).
        [[nodiscard]] static float content_height_for(const menu_config& config) noexcept;
        [[nodiscard]] static float content_height_for(const menu_config& config, const ui_metrics& metrics) noexcept;
        // 흘릴 수 있는 가장 큰 양이다 (논리 픽셀). 넘치지 않으면 0이다. 앱이 `scroll_offset` 상태를 다듬을 때 쓴다.
        [[nodiscard]] static float maximum_scroll_for(const menu_config& config) noexcept;
        [[nodiscard]] static float maximum_scroll_for(const menu_config& config, const ui_metrics& metrics) noexcept;
        // `key` 항목의 위 끝이다 (메뉴 위 끝에서 잰 논리 픽셀). 둘레 여백·앞 항목 높이·구분선 줄과 다듬은 흘린 양을 반영한다.
        //  - 항목이 없으면 nullopt다. 하위 메뉴를 놓는 쪽(`make_submenu_popup`)과 같은 계산이다.
        [[nodiscard]] static std::optional<float> item_top(const menu_config& config, std::u8string_view key) noexcept;
        [[nodiscard]] static std::optional<float> item_top(const menu_config& config, std::u8string_view key, const ui_metrics& metrics) noexcept;
        // 이 설정의 폭이다 (논리 픽셀). 담는 쪽이 popup 크기에 같은 값을 쓴다.
        //  - 글은 그릴 때와 같은 물리 크기(`scaled_font_size(font_size, scale)`)로 재고 `scale`로 나눈다. 글자 advance를
        //    정수로 맞추는 글꼴은 `폭(12 * 1.1)`이 `폭(12) * 1.1`과 달라, 논리 크기로 재면 배율 1.1 이상에서 가장 긴 항목이
        //    자리보다 넓어져 말줄임된다. 시스템 글자 크기 표는 `scaled_font_size`가 이미 반영하므로 따로 곱하지 않는다.
        //  - `scale`은 그리는 문맥의 배율(`draw_context::scale`)이다. 0 이하거나 유한하지 않으면 1로 본다.
        //  - 각 글 폭은 논리 픽셀로 되돌린 뒤 올림한다. 나눗셈 잔차로 글이 자리보다 한 올 모자라지 않게 한다.
        [[nodiscard]] static float width_for(const menu_config& config, const text_measurer& measurer = default_text_measurer(), float font_size = 12.0f, float scale = 1.0f);

        void arrange(const arrange_context& context) override;
        void draw(draw_context& context, const interaction_snapshot& interaction) const override;
        [[nodiscard]] access_info accessibility() const override;
        // `set_scroll_percent`를 `scroll_to_percent`로 낸다.
        [[nodiscard]] std::optional<std::vector<input_action>> access_actions(const access_request& request) const override;
        // 항목을 메뉴 안쪽(둘레 여백 안)으로 들이는 스크롤 변화량이다 (논리 픽셀). 넘치지 않으면 0이다.
        [[nodiscard]] float scroll_delta_to_reveal(const rect_f& target) const override;

        // `arrange`가 다듬은 흘린 양과 흘릴 수 있는 가장 큰 양이다 (논리 픽셀).
        [[nodiscard]] float scroll_offset() const noexcept;
        [[nodiscard]] float maximum_scroll() const noexcept;

    private:
        menu_config config_ {};
        float scale_ { 1.0f };
        float content_height_ { 0.0f };
        float scroll_offset_ { 0.0f };
        float maximum_scroll_ { 0.0f };
    };
}

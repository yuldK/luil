#pragma once

#include "demo/common.h"
#include "luil/ui/color_space.h"
#include "luil/ui/commands.h"

#include <memory>
#include <optional>

namespace demo {
    struct gallery_toggle_intent
    {
        std::u8string key {};
    };

    struct gallery_value_intent
    {
        float value { 0.0f };
        bool relative { false };
        // 어느 막대의 값인지다. 비어 있으면 진행률 막대다.
        std::u8string key {};
    };

    // 별점 줄의 값이다. key는 어느 줄인지(`whole` 정수 별, `half` 반 별)이고 `reset`은 두 줄을 아직 매기지 않음(0)으로 되돌린다.
    // 값은 절대 값이라 몇 번 겹쳐 와도 마지막 값 그대로다.
    struct gallery_rating_intent
    {
        std::u8string key {};
        float value { 0.0f };
    };

    // 색 고르기의 값이다 (`color_picker_config::change_to`). 절대 값이라 몇 번 겹쳐 와도 마지막 값 그대로다.
    struct gallery_color_intent
    {
        luil::hsv_color value {};
    };

    // 색 고르기의 16진 칸을 확정한다 (칸을 떠날 때와 Enter).
    struct gallery_color_commit_intent
    {
    };

    // 단축키 잡기 칸이 받은 키다 (`ui_element::set_key_capture`). 비어 있으면 지우기다.
    struct gallery_shortcut_intent
    {
        luil::key_chord chord {};
    };

    // 머무름 카드의 미리보기를 연다·닫는다 (`ui_element::set_hover_dwell`).
    struct gallery_preview_intent
    {
        bool open { false };
    };

    // 숨은 도구 막대 띠에 포인터가 들었다·나갔다 (`ui_element::set_hover_region`).
    struct gallery_toolbar_intent
    {
        bool shown { false };
    };

    struct gallery_scroll_intent
    {
        bool controls { false };
        float delta { 0.0f };
    };

    struct gallery_reset_intent
    {
    };

    struct gallery_choice_intent
    {
        std::u8string value {};
        // 어느 묶음의 값인지다. 비면 표시 밀도이고, `sample`은 모양을 견주는 견본 묶음들이다.
        std::u8string group {};
    };

    // 기능 색인과 조작 가능한 컨트롤 갤러리다. 모든 상태는 앱에 있고 공용 요소를 조립한다.
    class gallery_page
    {
    public:
        gallery_page();

        bool handle(const luil::app_message& message);
        // 셸이 고른 앱 스타일이다. 마크다운 tooltip의 내용은 주인보다 먼저 지어지므로 앱이 넘긴 값으로 배치한다.
        // 컨트롤 화면을 짓기 전에 부른다. 비었으면 내장 스타일이다.
        void set_app_style(std::shared_ptr<const luil::ui_style> style) noexcept;
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_overview(float width, float scale = 1.0f);
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_controls(float width = 0.0f, float scale = 1.0f);

    private:
        bool autosave_ { true };
        bool bold_ { false };
        bool italic_ { false };
        bool pinned_ { true };
        float value_ { 65.0f };
        // 자석 막대의 값이다: 볼륨(%), 좌우 균형(-100..100), 재생 위치(초).
        float volume_ { 72.0f };
        float balance_ { -18.0f };
        float position_ { 400.0f };
        // 별점 둘의 값이다: 정수 별과 반 별. 평균 줄은 표시 전용이라 상태가 없다.
        float rating_whole_ { 3.0f };
        float rating_half_ { 3.5f };
        // 색 고르기의 값과 16진 칸의 초안이다. 값은 HSV로 들고 8비트 색은 내보낼 때만 짓는다 (color-space-design.md).
        luil::hsv_color color_ { 225.0f, 0.8f, 1.0f, 0.5f };
        luil::text::text_edit_state color_hex_ {};
        std::optional<luil::text_composition_event> color_composition_ {};
        bool color_hex_invalid_ { false };
        // 단축키 잡기 칸의 값과, 예약 키를 눌렀을 때의 안내다.
        luil::key_chord shortcut_ { luil::key_code::key_p, true, true };
        std::u8string shortcut_note_ {};
        // 머무름 미리보기와 숨은 도구 막대의 표시 상태다.
        bool preview_open_ { false };
        bool toolbar_shown_ { false };
        float overview_scroll_ { 0.0f };
        float controls_scroll_ { 0.0f };
        std::u8string choice_ { u8"comfortable" };
        std::u8string language_ { u8"system" };
        // 모양을 견주는 견본 묶음들이 함께 쓰는 값이다.
        std::u8string sample_ { u8"day" };
        std::shared_ptr<const luil::ui_style> app_style_ {};
    };
}

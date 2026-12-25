#pragma once

// mobile demo 전체가 공유하는 기반이다.
//  - 앱 정의 kind·텍스트 입력 대상의 등록부 (한곳에 모아 충돌을 막는다)
//  - 셸 수준 메시지 (종료·화면 크기·페이지 이동·뒤로 가기·팝업 닫기·토스트 요청)
//  - 페이지들이 같이 쓰는 작은 element와 도우미
//
// 데스크톱 demo(examples/demo)에서 휴대폰·태블릿에 맞는 페이지만 옮겼다. 별도 창, 웹뷰, 되돌이
// HTTP, 파일 끌어 놓기·열기 dialog처럼 모바일 앱의 UI와 맞지 않는 것은 뺐다.

#include "demo/sentence.h"

#include "luil/app/app_host.h"
#include "luil/text/text_edit.h"
#include "luil/theme/ui_style.h"
#include "luil/ui/app_message.h"
#include "luil/ui/dialog_elements.h"
#include "luil/ui/label_element.h"
#include "luil/ui/layout_metrics.h"
#include "luil/ui/menu_element.h"
#include "luil/ui/panel_element.h"
#include "luil/ui/root_element.h"
#include "luil/ui/stack_element.h"
#include "luil/ui/text_input_state.h"
#include "luil/ui/toast_element.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_interaction.h"
#include "luil/theme/ui_style.h"
#include "luil/ui/ui_tree.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mobile_demo {
    // --- kind 등록부 ---
    // 라이브러리는 값을 해석하지 않고 정체성으로만 쓴다.
    constexpr luil::ui_element_kind kind_counter_label { luil::application_element_kind(1) };
    constexpr luil::ui_element_kind kind_increment { luil::application_element_kind(2) };
    constexpr luil::ui_element_kind kind_text { luil::application_element_kind(3) };
    constexpr luil::ui_element_kind kind_number_input { luil::application_element_kind(4) };
    constexpr luil::ui_element_kind kind_note_input { luil::application_element_kind(5) };
    // 여러 줄 메모 칸이다 (`text_area_element`).
    constexpr luil::ui_element_kind kind_memo_input { luil::application_element_kind(42) };
    // 구문 강조를 보이는 코드 칸이다 (`text_area_element`와 `syntax_highlighter`).
    constexpr luil::ui_element_kind kind_code_input { luil::application_element_kind(43) };
    // 줄 나눔 정책을 시연하는 여러 줄 칸이다 (demo/line_break_sample.h).
    constexpr luil::ui_element_kind kind_line_break_input { luil::application_element_kind(44) };
    // 기본 페이지의 둘째 확인 대화(긴 본문·단추 셋·확인 칸)를 여는 단추다.
    constexpr luil::ui_element_kind kind_dialog_details_open { luil::application_element_kind(45) };
    // 읽기 전용 안내 칸이다 (`text_area_element`). 하드웨어 키보드의 Ctrl+Z·Ctrl+Y가 칸을 지나 앱 on_key에 닿는지 본다.
    constexpr luil::ui_element_kind kind_readonly_input { luil::application_element_kind(47) };
    // 기본 페이지 색 고르기의 16진 칸이다 (`color_picker_hex::id`).
    constexpr luil::ui_element_kind kind_color_hex_input { luil::application_element_kind(48) };
    // 기본 페이지의 서식 칸이다 (`demo/rich_text_sample.h`).
    constexpr luil::ui_element_kind kind_rich_editor_input { luil::application_element_kind(49) };
    constexpr luil::ui_element_kind kind_list_panel { luil::application_element_kind(6) };
    constexpr luil::ui_element_kind kind_dialog_open { luil::application_element_kind(10) };
    // 확인 대화 상자의 scrim·내용·단추는 라이브러리 kind(modal_host·message_box·message_box_button)가 짓는다.
    // 11~14는 옛 손조립 대화의 자리였다. 당겨 메우지 않는다.
    constexpr luil::ui_element_kind kind_theme { luil::application_element_kind(15) };
    // 배치만 하는 컨테이너들이다. 상호작용이 없어 owner로만 구분한다.
    constexpr luil::ui_element_kind kind_layout { luil::application_element_kind(17) };
    constexpr luil::ui_element_kind kind_toast_trigger { luil::application_element_kind(18) };
    constexpr luil::ui_element_kind kind_card { luil::application_element_kind(19) };
    constexpr luil::ui_element_kind kind_grouped_list { luil::application_element_kind(20) };
    constexpr luil::ui_element_kind kind_page_panel { luil::application_element_kind(21) };
    // popup 안의 검색 칸이다 (드롭다운 목록).
    constexpr luil::ui_element_kind kind_dropdown_search_input { luil::application_element_kind(26) };
    // 목록 페이지의 두 판을 나눈 자리다.
    constexpr luil::ui_element_kind kind_list_split { luil::application_element_kind(28) };
    // SMB 페이지의 글 칸(주소·사용자·암호)과 열거한 항목이다.
    constexpr luil::ui_element_kind kind_smb_address_input { luil::application_element_kind(31) };
    constexpr luil::ui_element_kind kind_smb_user_input { luil::application_element_kind(32) };
    constexpr luil::ui_element_kind kind_smb_password_input { luil::application_element_kind(33) };
    constexpr luil::ui_element_kind kind_smb_entry { luil::application_element_kind(34) };
    // 기본 페이지의 암호 칸이다.
    constexpr luil::ui_element_kind kind_secret_input { luil::application_element_kind(35) };
    // 기본 페이지의 이미지 견본이다 (fit별로 owner가 갈린다).
    constexpr luil::ui_element_kind kind_picture { luil::application_element_kind(29) };
    // 셸의 페이지 목록 항목이다 (owner가 페이지 키다).
    constexpr luil::ui_element_kind kind_page_entry { luil::application_element_kind(40) };
    // 흘리는 페이지 창이다 (owner가 페이지 키다).
    constexpr luil::ui_element_kind kind_page_scroll { luil::application_element_kind(41) };

    // 앱이 정의하는 포인터 모양이다 (세로 목록의 순서 바꾸기). 마우스를 꽂은 태블릿에서만 보인다.
    constexpr luil::ui_cursor cursor_reorder { luil::application_cursor(0) };

    // 텍스트 입력 대상이다.
    constexpr luil::text_input_target target_number { static_cast<luil::text_input_target>(1) };
    constexpr luil::text_input_target target_note { static_cast<luil::text_input_target>(2) };
    constexpr luil::text_input_target target_dropdown_search { static_cast<luil::text_input_target>(4) };
    constexpr luil::text_input_target target_secret { static_cast<luil::text_input_target>(5) };
    constexpr luil::text_input_target target_memo { static_cast<luil::text_input_target>(6) };
    constexpr luil::text_input_target target_code { static_cast<luil::text_input_target>(7) };
    constexpr luil::text_input_target target_line_break { static_cast<luil::text_input_target>(8) };
    constexpr luil::text_input_target target_smb_address { static_cast<luil::text_input_target>(10) };
    constexpr luil::text_input_target target_smb_user { static_cast<luil::text_input_target>(11) };
    constexpr luil::text_input_target target_smb_password { static_cast<luil::text_input_target>(12) };
    constexpr luil::text_input_target target_readonly { static_cast<luil::text_input_target>(13) };
    constexpr luil::text_input_target target_color_hex { static_cast<luil::text_input_target>(14) };
    constexpr luil::text_input_target target_rich_editor { static_cast<luil::text_input_target>(15) };

    // --- 페이지 키 ---
    inline constexpr std::u8string_view page_basics { u8"basics" };
    inline constexpr std::u8string_view page_lists { u8"lists" };
    inline constexpr std::u8string_view page_tabs { u8"tabs" };
    inline constexpr std::u8string_view page_groups { u8"groups" };
    inline constexpr std::u8string_view page_toasts { u8"toasts" };
    inline constexpr std::u8string_view page_popups { u8"popups" };
    inline constexpr std::u8string_view page_zoom { u8"zoom" };
    inline constexpr std::u8string_view page_ink { u8"ink" };
    inline constexpr std::u8string_view page_inspector { u8"inspector" };
    inline constexpr std::u8string_view page_theme { u8"theme" };
    inline constexpr std::u8string_view page_device { u8"device" };
    inline constexpr std::u8string_view page_sheets { u8"sheets" };
    inline constexpr std::u8string_view page_smb { u8"smb" };

    // --- 셸 수준 메시지 ---
    struct close_intent
    {
    };

    struct window_metrics_intent
    {
        float width { 0.0f };
        float height { 0.0f };
        float scale { 1.0f };
        // 논리 폭의 등급이다. 셸이 한 판과 두 판을 이것으로 고른다.
        luil::window_width_class width_class { luil::window_width_class::compact };
        // 그릴 수 있는 표면 전체다 (tree 좌표). 시트·dialog의 scrim과 시트 바탕이 안전 영역 밖까지 닿는다.
        luil::rect_f surface {};
        // 시스템의 움직임 줄이기 설정이다 (`window_metrics::reduce_motion`). 기기 페이지가 상태를 보인다.
        bool reduce_motion { false };
    };

    // 페이지를 연다. 좁은 화면에서는 목록 위로 페이지가 들어서고, 넓은 화면에서는 오른쪽 판이 바뀐다.
    struct navigate_intent
    {
        std::u8string page {};
    };

    // 뒤로 간다 (앱 바의 뒤로 단추, Android의 뒤로 가기). 좁은 화면에서 페이지를 닫고 목록으로 간다.
    struct back_intent
    {
    };

    // 떠 있는 popup(드롭다운·컨텍스트 메뉴·탭 넘침)을 모두 닫자는 요청이다.
    struct popup_close_intent
    {
    };

    // 텍스트 편집·IME 조합 메시지다.
    // policy가 모든 텍스트 칸의 요청을 이 타입으로 나르고, 페이지들이 target을 보고 자기 것만 갖는다.
    struct edit_intent
    {
        luil::text_edit_request request {};
    };

    struct composition_intent
    {
        luil::text_composition_event event {};
    };

    // 토스트를 하나 띄우자는 요청이다.
    // 어느 페이지에서든 보낼 수 있고 토스트 목록은 토스트 페이지가 소유한다.
    struct toast_request_intent
    {
        std::u8string text {};
        luil::toast_severity severity { luil::toast_severity::info };
        // 0이면 계속 남는 토스트다.
        std::chrono::milliseconds duration { 3000 };
    };

    // --- 공용 도우미 ---
    [[nodiscard]] std::u8string to_u8(int value);

    // 어느 element가 텍스트 칸인지다 (`interaction_policy::text_target_of`).
    //  - 여기에 없는 kind는 편집 대상이 없어 키 입력이 닿지 않고, 접근성 값도 읽기 전용으로 답한다.
    //  - 정책 밖의 함수로 둔 것은 page test가 데모의 모든 편집 칸이 등록됐는지 묻게 하려는 것이다.
    [[nodiscard]] std::optional<luil::text_input_target> text_target_of_kind(luil::ui_element_kind kind) noexcept;

    [[nodiscard]] std::unique_ptr<luil::label_element> make_label(luil::ui_element_id id, std::u8string text, float font_size, luil::label_color_role color);

    // 암호 칸의 설정이다. 칸 오른쪽의 눈 단추가 보이기를 켜고 끈다 (누르면 `toggle`).
    [[nodiscard]] luil::text_input_config make_secret_input_config(std::u8string placeholder, bool reveal, luil::ui_action toggle);

    // 페이지 글의 크기와 그 줄의 높이다 (논리 픽셀). 손가락이 가리는 화면이라 데스크톱 demo보다 한
    // 단계 크게 쓴다. 줄 높이는 시스템 글자 크기 1배의 값이다. 페이지는 이 값을 바로 줄 높이로 쓰지 않고 문장은 `demo::make_sentence`에,
    // 한 줄 글은 `demo::text_row_height`에 건넨다.
    inline constexpr float body_text_size { 15.0f };
    inline constexpr float note_text_size { 13.0f };
    inline constexpr float heading_text_size { 17.0f };
    inline constexpr float body_line_height { 26.0f };
    inline constexpr float note_line_height { 22.0f };
    inline constexpr float heading_line_height { 30.0f };
    // 페이지 가장자리 여백이다. 휴대폰은 화면이 좁아 데스크톱의 24보다 작다.
    inline constexpr float page_padding { 16.0f };
    // 손가락으로 누르는 단추의 높이다. 44pt는 Apple 지침의 최소 누름 자리이고, Android의 최소(Material의 48dp)는
    // 더 커서 플랫폼의 값(`default_min_hit_size`)을 따른다. 데스크톱에서 미리 볼 때는 44다. 스타일과 글자 배율을 따르지 않는
    // 바닥이라, 스타일이 높이를 정하는 컨트롤의 자리에는 `pressable_height`를 쓴다.
    inline constexpr float touch_height { std::max(44.0f, luil::default_min_hit_size(luil::current_control_platform())) };

    // 누르는 행과 칸의 높이다 (논리 픽셀). `style_height`는 고른 스타일의 크기(`ui_control_sizes`의 높이)이고 시스템 글자
    // 배율만큼 커진다.
    //  - 내장 기본은 어느 플랫폼에서나 데스크톱 크기라 손가락에는 낮다. 기본 모양을 고른 화면도 손가락으로 쓰므로
    //    `touch_height`보다 낮아지지 않는다.
    [[nodiscard]] float pressable_height(float style_height) noexcept;

    // 줄(`row_height`), 토글 묶음(`choice_height`), 접이식 머리(`header_height`)의 높이를 `pressable_height`까지 올린 치수다. 나머지는 그대로다.
    [[nodiscard]] luil::ui_metrics pressable_metrics(const luil::ui_metrics& metrics);

    // `child`를 `pressable_metrics`로 배치하는 자리다.
    //  - 선택 묶음과 접이식 상자는 스타일이 정한 높이로 자리의 위에 선다. 자리만 높이면 아래가 비고, 붙어 서는 라디오 줄은
    //    이웃이 누름 자리를 나눠 가져 그 높이만큼만 눌린다. 그래서 이 자리 안에만 다른 치수를 준다.
    //  - 확인란은 높은 자리의 가운데 서고 누름 자리가 저절로 넓어져 이 함수가 필요 없다.
    //  - 담는 높이도 같은 치수의 `height_for`로 셈한다. 치수의 사본은 이 자리가 든다.
    [[nodiscard]] std::unique_ptr<luil::ui_element> make_pressable(std::unique_ptr<luil::ui_element> child, const luil::ui_metrics& metrics);

    // 흘려 보는 페이지의 내용과 그 높이다 (논리 픽셀). 셸이 scroll view에 담는다.
    struct page_content
    {
        std::unique_ptr<luil::ui_element> element {};
        float height { 0.0f };
    };

    // 위에서 아래로 쌓으며 높이를 함께 세는 페이지 기둥이다. stack은 측정 단계가 없어 흘리는 창에
    // 내용 높이를 앱이 알려 줘야 한다.
    //  - `page_width`(페이지 전체 폭, 논리 픽셀)와 `scale`(창의 배율)로 글의 줄 수를 센다.
    class page_column
    {
    public:
        page_column(std::u8string owner, float page_width, float scale, float padding = page_padding);

        void add(std::unique_ptr<luil::ui_element> child, float height);
        // 가로 폭이 정해진 항목이다 (나머지는 비운다).
        void add(std::unique_ptr<luil::ui_element> child, float height, float width);
        // 기둥의 폭에서 그 항목이 바라는 높이로 담는다.
        void add_fit(std::unique_ptr<luil::ui_element> child);
        void gap(float height);
        // 회색 설명, 본문, 머리글이다. 한 줄에 다 들지 못하면 폭에서 줄을 바꾼다.
        void note(std::u8string owner, std::u8string text);
        // 줄 수를 고를 수 있는 회색 설명이다. 높이는 `page_width`(페이지 전체 폭)에서 바꾼 줄 수만큼 잡는다.
        //  - `measurer`는 글 폭을 재는 쪽이다. 비면 설치 글꼴로 잰다. 글꼴이 없는 test가 고정 폭 측정기를 넣는다.
        //  - `minimum_lines`는 잡아 두는 줄 수다. 값이 바뀌는 상태 줄에 주면 아래가 덜 들썩인다.
        void wrapped_note(
            std::u8string owner, std::u8string text, float page_width, float scale, const luil::text_measurer* measurer = nullptr, std::size_t minimum_lines = 1);
        void body(std::u8string owner, std::u8string text);
        void heading(std::u8string owner, std::u8string text);

        [[nodiscard]] page_content finish();

    private:
        std::unique_ptr<luil::stack_element> column_ {};
        float content_width_ { 0.0f };
        float scale_ { 1.0f };
        float padding_ { page_padding };
        float height_ { 0.0f };
    };

    // --- 검색 칸이 달린 메뉴 popup ---
    // popup은 keyboard focus를 받지 못해 자기 IME session이 없다. 앵커 표면의 session이
    // 이 popup의 tree를 대신 본다 (popup-ime-design.md).

    // 검색 칸의 높이와 둘레·사이 여백이다 (논리 픽셀).
    inline constexpr float search_menu_field_height { 36.0f };
    inline constexpr float search_menu_padding { 6.0f };

    // 싣는 스타일의 치수다. 비면 내장 스타일이다.
    [[nodiscard]] const luil::ui_metrics& metrics_of(const std::shared_ptr<const luil::ui_style>& style) noexcept;

    // 이 설정으로 popup이 차지할 높이다 (논리 픽셀).
    [[nodiscard]] float search_menu_height(const luil::menu_config& menu, const luil::ui_metrics& metrics) noexcept;

    // 검색 칸의 글로 메뉴 항목을 좁힌다 (부분 일치). 남는 것이 없으면 눌리지 않는 한 줄로 "없다"를 말한다.
    [[nodiscard]] std::vector<luil::menu_item_config> narrow_menu_items(std::vector<luil::menu_item_config> items, const luil::text_input_view& search);

    // 검색 칸이 있는 popup이 이 계기에 남을지다. 다른 창을 잠깐 보는 것(알림 창)은 "이 검색을
    // 그만두자"가 아니다. 바깥 누름·뒤로 가기·회전에는 닫는다.
    [[nodiscard]] bool search_popup_stays(luil::popup_dismiss_reason reason) noexcept;

    // 검색 칸 + 메뉴로 된 popup tree다. 배경 panel이 popup 전체를 칠하고 누름을 흡수한다. `style`로 배치하고 tree에 싣는다.
    [[nodiscard]] std::shared_ptr<const luil::ui_tree> make_search_menu_tree(
        luil::menu_config menu, luil::ui_element_kind search_kind, luil::text_input_view search, std::u8string placeholder, float width, float scale,
        const std::shared_ptr<const luil::ui_style>& style = {});
}

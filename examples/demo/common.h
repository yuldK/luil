#pragma once

// 데모 전체가 공유하는 기반이다.
//  - 앱 정의 kind·커서·텍스트 입력 대상의 등록부 (한곳에 모아 충돌을 막는다)
//  - 셸 수준 메시지 (종료·창 크기·페이지 이동·사이드바·팝업 닫기·토스트 요청)
//  - 페이지들이 같이 쓰는 작은 element와 도우미

#include "demo/sentence.h"
#include "luil/app/app_host.h"
#include "luil/app/file_dialog.h"
#include "luil/text/text_edit.h"
#include "luil/theme/ui_style.h"
#include "luil/ui/app_message.h"
#include "luil/ui/label_element.h"
#include "luil/ui/menu_element.h"
#include "luil/ui/panel_element.h"
#include "luil/ui/root_element.h"
#include "luil/ui/stack_element.h"
#include "luil/ui/text_input_state.h"
#include "luil/ui/toast_element.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_interaction.h"
#include "luil/ui/ui_tree.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace demo {
    // --- 플랫폼의 자리 ---
    // 페이지마다 따로 OS를 부르지 않게 한곳에 둔다 (Windows와 macOS의 몸이 common.cpp에 있다).

    // 실행 파일과 그 폴더다. 자산은 그 옆에 선다 — 작업 폴더로 찾으면 무엇으로 띄웠느냐에 따라 자리가 달라진다.
    // 읽지 못하면 빈 경로다.
    //  - macOS 앱 번들 안이면 폴더는 실행 파일 옆(`Contents/MacOS`)이 아니라 자원 폴더(`Contents/Resources`)다.
    [[nodiscard]] std::filesystem::path executable_path();
    [[nodiscard]] std::filesystem::path executable_directory();
    // 데모가 사용자별로 적는 자료(창 배치·웹뷰 프로필)의 폴더다. 만들지는 않는다. 읽지 못하면 빈 경로다.
    //  - Windows: `%LOCALAPPDATA%\luil-demo`, macOS: `~/Library/Application Support/luil-demo`
    [[nodiscard]] std::filesystem::path user_data_directory();
    // 이 프로세스의 번호다. 같은 데모를 둘 띄워도 임시 폴더가 겹치지 않게 이름에 붙인다.
    [[nodiscard]] unsigned long process_id() noexcept;

    // --- kind 등록부 ---
    // 라이브러리는 값을 해석하지 않고 정체성으로만 쓴다.
    // 앱 kind는 application_element_kind()로 정의한다.
    // 최상위 컨테이너는 예약 kind인 root_element를 사용한다.
    constexpr luil::ui_element_kind kind_counter_label { luil::application_element_kind(1) };
    constexpr luil::ui_element_kind kind_increment { luil::application_element_kind(2) };
    constexpr luil::ui_element_kind kind_text { luil::application_element_kind(3) };
    constexpr luil::ui_element_kind kind_number_input { luil::application_element_kind(4) };
    constexpr luil::ui_element_kind kind_note_input { luil::application_element_kind(5) };
    // 7~9는 목록이 라이브러리로 간 자리다 (창·행·막대는 이제 `list_element`가 짓는다).
    // 남은 상수를 당겨 메우지 않는다 — 무관한 줄이 전부 바뀌고, 번호는 이름의 일부가 아니다.
    constexpr luil::ui_element_kind kind_list_panel { luil::application_element_kind(6) };
    constexpr luil::ui_element_kind kind_dialog_open { luil::application_element_kind(10) };
    // 확인 대화 상자의 scrim·내용·단추는 라이브러리 kind(modal_host·message_box·message_box_button)가 짓는다.
    // 11~14는 옛 손조립 대화의 자리였다. 당겨 메우지 않는다.
    constexpr luil::ui_element_kind kind_theme { luil::application_element_kind(15) };
    constexpr luil::ui_element_kind kind_accent { luil::application_element_kind(16) };
    // 배치만 하는 컨테이너들이다. 상호작용이 없어 owner로만 구분한다.
    constexpr luil::ui_element_kind kind_layout { luil::application_element_kind(17) };
    constexpr luil::ui_element_kind kind_toast_trigger { luil::application_element_kind(18) };
    constexpr luil::ui_element_kind kind_card { luil::application_element_kind(19) };
    constexpr luil::ui_element_kind kind_grouped_list { luil::application_element_kind(20) };
    constexpr luil::ui_element_kind kind_page_panel { luil::application_element_kind(21) };
    // 창 페이지의 도구 창 토글과 도구 창 안의 element들이다.
    constexpr luil::ui_element_kind kind_tool_toggle { luil::application_element_kind(22) };
    constexpr luil::ui_element_kind kind_tool_note_input { luil::application_element_kind(23) };
    constexpr luil::ui_element_kind kind_tool_toast { luil::application_element_kind(24) };
    // popup 안의 검색 칸이다 (드롭다운 목록·도구 창 메뉴).
    // popup마다 kind가 달라야 policy가 서로 다른 대상으로 나른다.
    constexpr luil::ui_element_kind kind_dropdown_search_input { luil::application_element_kind(26) };
    constexpr luil::ui_element_kind kind_tool_menu_search_input { luil::application_element_kind(27) };
    // 목록 페이지의 두 판을 나눈 자리다.
    constexpr luil::ui_element_kind kind_list_split { luil::application_element_kind(28) };
    // 기본 페이지의 이미지 견본이다 (fit별로 owner가 갈린다).
    constexpr luil::ui_element_kind kind_picture { luil::application_element_kind(29) };
    // 이미지 페이지의 드롭 영역과 미리 보기 칸이다.
    constexpr luil::ui_element_kind kind_image_drop { luil::application_element_kind(30) };
    constexpr luil::ui_element_kind kind_image_preview { luil::application_element_kind(31) };
    // 네트워크 페이지다. 미리 놓은 과녁 단추들은 kind 하나를 owner로 가른다.
    constexpr luil::ui_element_kind kind_network_target { luil::application_element_kind(32) };
    constexpr luil::ui_element_kind kind_network_url_input { luil::application_element_kind(33) };
    constexpr luil::ui_element_kind kind_network_send { luil::application_element_kind(34) };
    constexpr luil::ui_element_kind kind_network_cancel { luil::application_element_kind(35) };
    constexpr luil::ui_element_kind kind_network_beat { luil::application_element_kind(36) };
    // 결과 칸이다 (띠·흘리는 창·그림이 owner로 갈린다).
    constexpr luil::ui_element_kind kind_network_preview { luil::application_element_kind(37) };
    // 여러 줄 메모 칸이다 (`text_area_element`).
    constexpr luil::ui_element_kind kind_memo_input { luil::application_element_kind(38) };
    // 링크를 보이는 읽기 전용 안내 칸이다 (`text_area_config::read_only`·`links`).
    constexpr luil::ui_element_kind kind_link_view_input { luil::application_element_kind(62) };
    // 구문 강조를 보이는 코드 칸이다 (`text_area_element`와 `syntax_highlighter`).
    constexpr luil::ui_element_kind kind_code_input { luil::application_element_kind(63) };
    // 줄 나눔 정책을 시연하는 여러 줄 칸이다 (line_break_sample.h).
    constexpr luil::ui_element_kind kind_line_break_input { luil::application_element_kind(64) };
    // 기본 페이지의 둘째 확인 대화(긴 본문·단추 셋·확인 칸)를 여는 단추다.
    constexpr luil::ui_element_kind kind_dialog_details_open { luil::application_element_kind(65) };
    // 갤러리와 popups 페이지의 색 고르기 16진 칸이다 (`color_picker_hex::id`). 편집 메시지가 대상으로만 갈려 페이지마다 하나다.
    constexpr luil::ui_element_kind kind_gallery_color_hex_input { luil::application_element_kind(67) };
    constexpr luil::ui_element_kind kind_popups_color_hex_input { luil::application_element_kind(68) };
    // 서식 있는 글 페이지의 서식 칸이다 (`rich_text_sample.h`).
    constexpr luil::ui_element_kind kind_rich_editor_input { luil::application_element_kind(69) };
    // 웹뷰 페이지의 "페이지로 글 보내기" 단추들이다.
    constexpr luil::ui_element_kind kind_webview_post { luil::application_element_kind(70) };

    // 이미지 선택은 logic에서 frame의 파일 대화상자 요청으로 바꾼다.
    struct image_pick_intent
    {
    };

    // 파일 페이지의 대화 상자 단추다. logic이 그 종류의 파일 대화 상자 요청으로 바꾼다 (폴더·여러 파일·저장).
    struct dialog_pick_intent
    {
        luil::file_dialog_kind kind { luil::file_dialog_kind::open };
    };

    // 그 대화 상자의 답을 파일 페이지가 적는다.
    struct file_dialog_report_intent
    {
        std::u8string text {};
    };

    // 앱이 정의하는 포인터 모양이다 (세로 목록의 순서 바꾸기).
    constexpr luil::ui_cursor cursor_reorder { luil::application_cursor(0) };

    // 텍스트 입력 대상이다.
    constexpr luil::text_input_target target_number { static_cast<luil::text_input_target>(1) };
    constexpr luil::text_input_target target_note { static_cast<luil::text_input_target>(2) };
    constexpr luil::text_input_target target_tool_note { static_cast<luil::text_input_target>(3) };
    constexpr luil::text_input_target target_dropdown_search { static_cast<luil::text_input_target>(4) };
    constexpr luil::text_input_target target_tool_menu_search { static_cast<luil::text_input_target>(5) };
    constexpr luil::text_input_target target_network_url { static_cast<luil::text_input_target>(6) };
    constexpr luil::text_input_target target_memo { static_cast<luil::text_input_target>(7) };
    constexpr luil::text_input_target target_workbench_summary { static_cast<luil::text_input_target>(8) };
    constexpr luil::text_input_target target_workbench_author { static_cast<luil::text_input_target>(9) };
    constexpr luil::text_input_target target_workbench_diff { static_cast<luil::text_input_target>(10) };
    constexpr luil::text_input_target target_workbench_find { static_cast<luil::text_input_target>(11) };
    // 12는 명령 팔레트의 검색 칸이다 (palette.h).
    constexpr luil::text_input_target target_link_view { static_cast<luil::text_input_target>(13) };
    constexpr luil::text_input_target target_code { static_cast<luil::text_input_target>(14) };
    constexpr luil::text_input_target target_line_break { static_cast<luil::text_input_target>(15) };
    constexpr luil::text_input_target target_gallery_color_hex { static_cast<luil::text_input_target>(17) };
    constexpr luil::text_input_target target_popups_color_hex { static_cast<luil::text_input_target>(18) };
    constexpr luil::text_input_target target_rich_editor { static_cast<luil::text_input_target>(19) };

    // --- 페이지 키 ---
    // 사이드바 내비게이션과 셸의 페이지 전환이 쓴다.
    inline constexpr std::u8string_view page_overview { u8"overview" };
    inline constexpr std::u8string_view page_controls { u8"controls" };
    inline constexpr std::u8string_view page_basics { u8"basics" };
    inline constexpr std::u8string_view page_lists { u8"lists" };
    inline constexpr std::u8string_view page_files { u8"files" };
    inline constexpr std::u8string_view page_tabs { u8"tabs" };
    inline constexpr std::u8string_view page_groups { u8"groups" };
    inline constexpr std::u8string_view page_toasts { u8"toasts" };
    inline constexpr std::u8string_view page_popups { u8"popups" };
    inline constexpr std::u8string_view page_windows { u8"windows" };
    inline constexpr std::u8string_view page_images { u8"images" };
    inline constexpr std::u8string_view page_network { u8"network" };
    inline constexpr std::u8string_view page_webview { u8"webview" };
    inline constexpr std::u8string_view page_zoom { u8"zoom" };
    inline constexpr std::u8string_view page_ink { u8"ink" };
    inline constexpr std::u8string_view page_inspector { u8"inspector" };
    inline constexpr std::u8string_view page_theme { u8"theme" };
    inline constexpr std::u8string_view page_workbench { u8"workbench" };
    inline constexpr std::u8string_view page_rich_text { u8"rich-text" };

    // --- 페이지 목록 ---
    // 사이드바의 이름과 차례다. 페이지 전환의 쪽도 이 차례로 정한다 (목록에서 아래 페이지로 가면 forward).
    // 기능 색인의 카드, 명령 팔레트의 페이지 명령, 페이지 제목도 이 표를 읽는다.
    struct navigation_page
    {
        std::u8string_view key {};
        std::u8string_view label {};
    };

    inline constexpr navigation_page navigation_pages[] {
        { page_overview, u8"시작 / 기능 색인" },
        { page_controls, u8"단추와 컨트롤" },
        { page_basics, u8"입력과 다이얼로그" },
        { page_lists, u8"목록" },
        { page_files, u8"파일" },
        { page_tabs, u8"탭" },
        { page_groups, u8"그룹" },
        { page_toasts, u8"토스트" },
        { page_popups, u8"메뉴·팝업" },
        { page_windows, u8"창" },
        { page_images, u8"이미지" },
        { page_network, u8"네트워크" },
        { page_webview, u8"웹뷰" },
        { page_zoom, u8"확대 보기" },
        { page_ink, u8"잉크" },
        { page_inspector, u8"검사기" },
        { page_theme, u8"모양과 색" },
        { page_workbench, u8"변경 작업대" },
        { page_rich_text, u8"서식 있는 글" },
    };

    // --- 셸 수준 메시지 ---
    struct close_intent
    {
    };

    struct window_metrics_intent
    {
        float width { 0.0f };
        float height { 0.0f };
        float scale { 1.0f };
        // 시스템의 움직임 줄이기 설정이다 (`window_metrics::reduce_motion`). 참이면 사이드바 접힘이 스프링 없이 끝 폭에 선다.
        bool reduce_motion { false };
    };

    // 창 배치 보고다 (이동·크기 조절 끝, 최대화 전환, 종료 직전 — 라이브러리가 낸다).
    // 셸이 마지막 값을 들고 있다가 종료 저장에 쓴다.
    struct placement_intent
    {
        luil::window_placement placement {};
    };

    struct navigate_intent
    {
        std::u8string page {};
    };

    struct navigation_scroll_intent
    {
        float delta { 0.0f };
    };

    struct sidebar_toggle_intent
    {
    };

    // 손잡이를 끈 만큼의 폭 변화다 (+가 넓어지는 쪽, 논리 픽셀).
    struct sidebar_resize_intent
    {
        float delta { 0.0f };
    };

    // 손잡이 조절이 끝났다 (뗌·키 한 번). 끝난 폭을 저장할 자리다.
    struct sidebar_resize_finish_intent
    {
    };

    // 떠 있는 popup(드롭다운·컨텍스트 메뉴·탭 넘침)을 모두 닫자는 요청이다.
    // popup을 소유한 페이지들이 각자 자기 열림 상태를 지운다.
    struct popup_close_intent
    {
    };

    // 텍스트 편집·IME 조합 메시지다.
    // policy가 모든 텍스트 칸의 요청을 이 타입으로 나르고,
    // 페이지들이 target을 보고 자기 것만 갖는다 (기본 페이지·창 페이지).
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
        // 사라지는 토스트에도 "실행 취소" 단추를 단다. 계속 남는 토스트는 늘 단다.
        bool undoable { false };
    };

    // --- 공용 도우미 ---
    // 편집 적용(apply_text_edit)과 view 합성(make_text_input_view)은
    // 라이브러리(luil)의 것을 그대로 쓴다.
    [[nodiscard]] std::u8string to_u8(int value);

    // 페이지 본문의 기본 최대 폭이다 (논리 픽셀). 설정·컨트롤 화면은 이보다 넓어지지 않고 왼쪽에 붙는다.
    //  - 창이 넓어져도 줄 길이와 컨트롤의 비율이 그대로라 화면이 늘어져 보이지 않는다.
    inline constexpr float page_max_width { 720.0f };

    // 페이지 본문의 바깥 여백이다 (논리 픽셀). 흘리는 페이지와 흘리지 않는 페이지가 같은 값을 써서 제목의 자리가 같다.
    inline constexpr luil::edge_insets page_padding { 40.0f, 32.0f, 40.0f, 32.0f };
    // 페이지 머리의 제목 줄, 설명 줄, 그 아래 여백이다.
    inline constexpr float page_title_height { 28.0f };
    inline constexpr float page_description_height { 20.0f };
    inline constexpr float page_header_gap { 20.0f };
    // 페이지 머리의 제목과 설명 글자 크기다.
    inline constexpr float page_title_font { 18.0f };
    inline constexpr float page_description_font { 12.0f };
    // 화면 읽기에 알리는 제목의 수준이다. 페이지 제목 하나 아래에 카드와 구역의 제목이 선다.
    inline constexpr int page_title_level { 1 };
    inline constexpr int section_title_level { 2 };

    // 사이드바 목록에서 그 페이지의 이름을 찾는다. 없는 키면 빈 글이다.
    [[nodiscard]] std::u8string_view navigation_label(std::u8string_view page) noexcept;

    // 흘림 영역 없이 창의 자리를 나눠 갖는 페이지의 머리다. `page_layout::heading`과 같은 두 줄이고 제목은 사이드바의 이름이다.
    //  - `column`은 머리를 담을 세로 stack이고 `spacing`은 그 stack의 항목 간격이다.
    //    머리 다음 요소는 `page_layout`의 첫 내용과 같은 자리에서 시작한다.
    //  - `description_key`는 설명 label의 owner다.
    //  - 머리는 제 높이를 스스로 바라는 맞춤 항목이다. 폭이 모자라 설명이 여러 줄이 되면 그만큼 아래 내용이 내려간다.
    void add_page_header(luil::stack_element& column, std::u8string_view page, std::u8string description_key, std::u8string description, float spacing = 0.0f);

    // 고정 높이 예제의 내용 높이를 함께 모아 공용 scroll_area에 넘긴다.
    // 페이지가 길어지거나 창이 작아져도 휠·막대·초점 드러내기가 함께 동작한다.
    //  - 본문은 `max_width`를 넘지 않는다. 폭에서 높이를 재는 element는 `add_fit`으로 담거나 `content_width`로 잰다.
    //  - `begin_card`와 `end_card` 사이에 담은 것은 카드 하나(옅은 바탕·1px 테·8px 모서리)에 들어간다.
    class page_layout
    {
    public:
        // `width`와 `scale`은 페이지가 받은 폭(논리 픽셀)과 창의 배율이다. 문장의 줄 수를 여기서 센다. 폭이 0이면 한 줄로 센다.
        explicit page_layout(std::u8string owner, float width = 0.0f, float scale = 1.0f, float max_width = page_max_width);
        // 페이지가 `width`(논리 픽셀)를 받았을 때 본문 한 줄이 실제로 받는 폭이다.
        // 카드 안이면 카드의 안쪽 여백까지 뺀다.
        [[nodiscard]] static float content_width(float width, float max_width = page_max_width) noexcept;
        [[nodiscard]] static float card_content_width(float width, float max_width = page_max_width) noexcept;
        void add(std::unique_ptr<luil::ui_element> element, float height);
        void add(std::unique_ptr<luil::ui_element> element, luil::stack_item item);
        // 지금 담는 자리(본문이나 열린 카드)의 폭에서 element가 바라는 높이로 담는다.
        void add_fit(std::unique_ptr<luil::ui_element> element);
        void gap(float height = 12.0f);
        // 첫 제목은 흘림 영역의 이름도 된다 (`finish`).
        void heading(std::u8string title, std::u8string description);
        // 카드를 연다. 제목이 비어 있지 않으면 첫 줄에 둔다.
        void begin_card(std::u8string title, std::u8string description = {});
        void end_card();
        // 흘림 영역으로 감싸 낸다. 영역과 막대는 첫 제목으로 읽힌다. 이름이 없으면 보조 기술에서 막대가 무엇을 흘리는지 모른다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> finish(float offset, std::function<luil::input_action(float)> scroll);

    private:
        [[nodiscard]] luil::stack_element& target() noexcept;

        std::u8string owner_ {};
        float width_ { 0.0f };
        float scale_ { 1.0f };
        float max_width_ { page_max_width };
        std::unique_ptr<luil::stack_element> column_ {};
        float height_ { 0.0f };
        int heading_ { 0 };
        // 첫 제목이다. 비어 있으면 영역에 이름을 주지 않는다.
        std::u8string first_heading_ {};
        std::unique_ptr<luil::stack_element> card_ {};
        float card_height_ { 0.0f };
        int cards_ { 0 };
    };

    // `heading_level`이 0보다 크면 화면 읽기가 건너뛰어 서는 제목이다 (`label_config::heading_level`). 페이지 제목은 `page_title_level`,
    // 카드와 구역의 제목은 `section_title_level`이다.
    [[nodiscard]] std::unique_ptr<luil::label_element> make_label(luil::ui_element_id id, std::u8string text, float font_size, luil::label_color_role color, int heading_level = 0);

    // --- 검색 칸이 달린 메뉴 popup ---
    // popup은 keyboard focus를 받지 못해 자기 IME session이 없다.
    // 그래도 앱이 하는 일은 여느 텍스트 칸과 똑같다 — 앵커 표면의 session이
    // 이 popup의 tree와 창을 대신 본다 (popup-ime-design.md).

    // 검색 칸의 높이와 둘레·사이 여백이다 (논리 픽셀).
    inline constexpr float search_menu_field_height { 26.0f };
    inline constexpr float search_menu_padding { 4.0f };

    // 셸이 고른 스타일의 치수다. 비었으면 내장 스타일의 것이다. 높이를 배치 전에 세는 곳이 배치와 같은 값을 읽는다.
    [[nodiscard]] const luil::ui_metrics& metrics_of(const std::shared_ptr<const luil::ui_style>& style) noexcept;

    // --- 고른 스타일에 맞춘 줄 높이 ---
    // 페이지는 줄의 높이를 담을 때 정한다. 상수로 두면 컨트롤이 큰 스타일(comfort, touch)과 큰 시스템 글자에서 컨트롤이
    // 스타일의 크기로 서지 못하므로 아래 함수로 센다. 값은 논리 픽셀이다.

    // 글자 단추·드롭다운·분리 단추의 줄이다.
    [[nodiscard]] float button_row_height(const luil::ui_metrics& metrics) noexcept;
    // 체크·라디오·스위치의 줄이다.
    [[nodiscard]] float check_line_height(const luil::ui_metrics& metrics) noexcept;
    // 토글 꼴 선택 묶음의 줄이다.
    [[nodiscard]] float choice_row_height(const luil::ui_metrics& metrics) noexcept;
    // 여백을 두거나 낮게 잡은 줄(`base`)이다. 컨트롤이 기본 크기보다 크면 컨트롤이 들어가게 키우고, 아니면 `base` 그대로다.
    [[nodiscard]] float control_slot(const luil::ui_metrics& metrics, float base) noexcept;

    // 줄 높이를 고른 스타일에서 세는 페이지의 바탕이다. 셸은 짓기 전에 `set_app_style`로 스타일을 넘긴다.
    // 넘기지 않으면 내장 스타일이다.
    class styled_page
    {
    public:
        void set_app_style(std::shared_ptr<const luil::ui_style> style) noexcept
        {
            app_style_ = std::move(style);
        }

    protected:
        [[nodiscard]] const luil::ui_metrics& app_metrics() const noexcept
        {
            return metrics_of(app_style_);
        }
        [[nodiscard]] const luil::ui_style* app_style() const noexcept
        {
            return app_style_.get();
        }

    private:
        std::shared_ptr<const luil::ui_style> app_style_ {};
    };

    // 이 설정으로 popup이 차지할 높이다 (논리 픽셀). `metrics`는 popup을 배치할 스타일의 치수다.
    [[nodiscard]] float search_menu_height(const luil::menu_config& menu, const luil::ui_metrics& metrics) noexcept;

    // 검색 칸의 글로 메뉴 항목을 좁힌다.
    // 어떤 글이 맞는지는 앱 정책이고(여기서는 부분 일치), 조합 중인 글자를
    // 어떻게 다룰지는 라이브러리의 `search_query`가 정한다 — "토ㅅ"처럼 아직
    // 어디에도 없는 중간 단계에서 목록이 사라졌다 나타나지 않는다.
    // 남는 것이 없으면 눌리지 않는 한 줄로 "없다"를 말한다 (빈 상자를 두지 않는다).
    [[nodiscard]] std::vector<luil::menu_item_config> narrow_menu_items(std::vector<luil::menu_item_config> items, const luil::text_input_view& search);

    // 검색 칸이 있는 popup이 이 계기에 남을지다.
    // 창을 옮기거나 다른 창을 잠깐 보는 것은 "이 검색을 그만두자"가 아니다 —
    // 치던 글이 그것으로 사라지면 안 된다. 남는 popup은 앵커 표면을 따라 함께
    // 옮겨지므로 자리도 어긋나지 않는다.
    // 밖 클릭·Esc·휠에는 그대로 닫는다 (휠은 popup이 붙어 있던 자리를 움직인다).
    [[nodiscard]] bool search_popup_stays(luil::popup_dismiss_reason reason) noexcept;

    // 검색 칸 + 메뉴로 된 popup tree다.
    // 배경 panel이 popup 창 전체를 칠하고 클릭을 흡수한다 — popup 여백을 눌러도
    // 아래로 새지 않는다.
    // 같은 화면에 여럿이면 `menu.owner`가 element들을 구분한다.
    //  - `style`로 배치하고 tree에 싣는다. 비었으면 내장 스타일이다.
    [[nodiscard]] std::shared_ptr<const luil::ui_tree> make_search_menu_tree(
        luil::menu_config menu, luil::ui_element_kind search_kind, luil::text_input_view search, std::u8string placeholder, float width, float scale,
        const std::shared_ptr<const luil::ui_style>& style = {});

    // 최상위 컨테이너(root_element)와 배경 panel(panel_element)은
    // 라이브러리의 것을 그대로 쓴다.
}

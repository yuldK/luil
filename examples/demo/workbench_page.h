#pragma once

// 변경 작업대 페이지다: 저장소 계층(펼치면 불러오는 지연 로딩), 변경 표(체크·정렬·여럿 고르기·하위 메뉴가 있는 행 메뉴),
// 변경 내용 보기(읽기 전용 문서 칸의 줄 장식·구간 색·검색 강조), 커밋 양식(편집형 콤보의 작성자 칸)을 한 화면에 모은다.
// 패치 파일은 공용 파일 대화상자로 불러와 같은 보기에 띄운다.
//
// **이 페이지에는 `ui_element`를 상속한 것이 없다.** 그리기·hit test·접근성을 재정의한 커스텀 element 없이
// 라이브러리 부품만으로 버전 관리 도구의 한 화면을 조립하는 것이 이 페이지의 목적이다.

#include "demo/common.h"
#include "luil/app/app_host.h"
#include "luil/app/file_dialog.h"
#include "luil/text/text_edit.h"
#include "luil/ui/combo_box_element.h"
#include "luil/ui/item_model.h"
#include "luil/ui/selection_model.h"
#include "luil/ui/table_element.h"
#include "luil/ui/text_area_element.h"
#include "luil/ui/text_input_state.h"
#include "luil/ui/ui_interaction.h"
#include "luil/ui/undo_commands.h"
#include "luil/ui/undo_stack.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace demo {
    constexpr luil::ui_element_kind kind_workbench { luil::application_element_kind(39) };
    constexpr luil::ui_element_kind kind_workbench_summary_input { luil::application_element_kind(40) };
    // 작성자 콤보는 root와 안쪽 입력 칸이 이 kind를 같이 쓴다 (owner만 다르다, combo_box_element.h).
    constexpr luil::ui_element_kind kind_workbench_author_input { luil::application_element_kind(41) };
    constexpr luil::ui_element_kind kind_workbench_diff { luil::application_element_kind(42) };
    constexpr luil::ui_element_kind kind_workbench_find_input { luil::application_element_kind(43) };

    // 변경 하나다 (앱의 모델). 버린 행을 되돌리는 메시지에도 실린다.
    struct workbench_change
    {
        std::u8string path {};
        std::u8string status {};
        int size { 0 };
        bool staged { false };
    };

    // --- 저장소 계층의 메시지 ---
    struct workbench_tree_expand_intent
    {
        std::u8string key {};
        bool expanded { false };
    };

    struct workbench_tree_cursor_intent
    {
        std::u8string key {};
    };

    // Enter·Space다. 실패 줄이면 다시 묻는다.
    struct workbench_tree_activate_intent
    {
        std::u8string key {};
    };

    // 실패 줄의 "다시 시도"다 (노드 키).
    struct workbench_tree_retry_intent
    {
        std::u8string key {};
    };

    // 창에 다 들지 않는 작업대를 흘린다.
    struct workbench_page_scroll_intent
    {
        float delta { 0.0f };
    };

    struct workbench_tree_scroll_intent
    {
        float delta { 0.0f };
    };

    // --- 변경 표의 메시지 ---
    struct workbench_change_pick_intent
    {
        std::u8string key {};
        luil::ui_action_context context {};
    };

    struct workbench_change_move_intent
    {
        std::u8string key {};
        luil::virtual_list_move_context context {};
    };

    struct workbench_change_toggle_intent
    {
        std::u8string key {};
    };

    struct workbench_change_select_all_intent
    {
    };

    struct workbench_change_selection_intent
    {
        std::u8string key {};
        bool selected { false };
    };

    // 체크 칸을 눌렀다 (그 행의 스테이지를 뒤집는다).
    struct workbench_change_check_intent
    {
        std::u8string key {};
    };

    struct workbench_sort_intent
    {
        std::u8string column {};
    };

    struct workbench_resize_intent
    {
        std::u8string column {};
        float delta { 0.0f };
    };

    // 열 경계를 끌어 놓았다. 끌기 하나가 걸음 하나가 되도록 다음 조절은 합치지 않는다.
    struct workbench_resize_end_intent
    {
        std::u8string column {};
    };

    // 머리글 커서의 Alt+←·→와 보조 기술의 값 설정이 폭을 이 값으로 정하자고 한다 (논리 픽셀, 절대 값).
    struct workbench_resize_to_intent
    {
        std::u8string column {};
        float width { 0.0f };
    };

    // 표의 머리글 줄에 선 키보드 커서를 이 열로 옮긴다. 빈 키면 본문이다 (보기 상태라 걸음이 쌓이지 않는다).
    struct workbench_header_column_intent
    {
        std::u8string column {};
    };

    // 머리글의 열 메뉴를 연다 (우클릭, 머리글 커서의 Shift+F10·메뉴 키). 메뉴는 그 자리에 선다 (물리 픽셀).
    struct workbench_column_menu_intent
    {
        std::u8string column {};
        float x { 0.0f };
        float y { 0.0f };
    };

    struct workbench_change_scroll_intent
    {
        float delta { 0.0f };
    };

    struct workbench_change_scroll_x_intent
    {
        float delta { 0.0f };
    };

    // 표의 가로 막대에서 보조 기술이 자리를 정했다 (논리 픽셀, 절대 값).
    struct workbench_change_scroll_x_to_intent
    {
        float offset { 0.0f };
    };

    // 머리글 칸을 끌어 다른 머리글 칸에 놓았다. 옮긴 열이 대상 열의 자리로 간다 (보기 상태라 걸음이 쌓이지 않는다).
    struct workbench_reorder_column_intent
    {
        std::u8string moved {};
        std::u8string target {};
    };

    // 행을 우클릭했다. 메뉴는 그 자리에 선다 (물리 픽셀).
    struct workbench_menu_intent
    {
        std::u8string key {};
        float x { 0.0f };
        float y { 0.0f };
    };

    struct workbench_menu_close_intent
    {
    };

    struct workbench_menu_select_intent
    {
        std::u8string command {};
    };

    // 행 메뉴의 하위 메뉴를 연다. 빈 키면 닫는다 (열림 경로는 앱 상태다).
    struct workbench_submenu_intent
    {
        std::u8string key {};
    };

    // --- 변경 내용 보기의 메시지 ---
    // 패치 파일을 고르자는 요청이다. 셸이 공용 파일 대화상자 요청으로 바꾼다.
    struct workbench_import_intent
    {
    };

    // 고른 패치 파일이다. 페이지가 읽어 보기에 띄운다.
    struct workbench_patch_intent
    {
        std::u8string path {};
    };

    // 불러온 패치를 닫고 표의 커서 행으로 돌아간다.
    struct workbench_patch_close_intent
    {
    };

    struct workbench_diff_scroll_intent
    {
        bool horizontal { false };
        float delta { 0.0f };
    };

    struct workbench_diff_scroll_to_intent
    {
        bool horizontal { false };
        float offset { 0.0f };
    };

    // 찾은 곳 사이를 옮긴다 (1이면 다음, -1이면 이전).
    struct workbench_find_step_intent
    {
        int direction { 1 };
    };

    // --- 양식의 메시지 ---
    // 전체 체크다. 일부만 스테이지했으면 모두 스테이지한다.
    struct workbench_stage_all_intent
    {
    };

    struct workbench_commit_intent
    {
    };

    // 작성자 콤보의 메시지다. 후보·열림·강조·스크롤은 전부 앱 상태다 (combo-box-design.md).
    struct workbench_author_open_intent
    {
        bool open { false };
    };

    struct workbench_author_move_intent
    {
        std::u8string key {};
        std::uint64_t token {};
    };

    struct workbench_author_select_intent
    {
        std::u8string key {};
    };

    // 후보 밖의 글을 Enter로 확정했다.
    struct workbench_author_commit_intent
    {
        std::u8string text {};
    };

    // 닫힌 콤보의 Esc다. 마지막으로 확정한 작성자로 되돌린다.
    struct workbench_author_restore_intent
    {
    };

    struct workbench_author_scroll_intent
    {
        float delta { 0.0f };
    };

    struct workbench_author_scroll_to_intent
    {
        float offset { 0.0f };
    };

    // --- 실행 취소 ---
    // 단추와 팔레트 명령과 Ctrl+Z·Ctrl+Y가 같은 요청을 낸다. 단추는 포인터·보조 기술의 길이다 (읽기 전용 차이 보기는
    // 이 키를 삼키지 않고 넘긴다).
    struct workbench_undo_intent
    {
    };

    struct workbench_redo_intent
    {
    };

    // 지금 자리를 저장 지점으로 삼는다.
    struct workbench_mark_saved_intent
    {
    };

    // 경로 열 고정을 뒤집는다. 보기 상태라 실행 취소 걸음을 만들지 않는다.
    struct workbench_freeze_intent
    {
    };

    // 걸음이 싣는 재생 전용 메시지다. 사용자 동작은 걸음을 쌓은 뒤 다시 실행과 같은 메시지를 적용하므로 처음 실행과 다시 실행이
    // 한 길이고, 모두 절대 값을 담는다.
    struct workbench_staged_entry
    {
        std::u8string key {};
        bool staged { false };
    };

    // 행마다 스테이지를 이 값으로 정한다.
    struct workbench_set_staged_intent
    {
        std::vector<workbench_staged_entry> entries {};
    };

    // 이 키의 행을 모델에서 뺀다.
    struct workbench_remove_intent
    {
        std::vector<std::u8string> keys {};
    };

    // 지운 행과 모델에서 있던 자리다.
    struct workbench_restored_change
    {
        workbench_change change {};
        std::size_t position { 0 };
    };

    // 지운 행을 자리로 돌려놓는다. 자리가 앞선 행부터 오른다.
    struct workbench_restore_intent
    {
        std::vector<workbench_restored_change> rows {};
    };

    // 열 폭을 이 값으로 정한다.
    struct workbench_set_width_intent
    {
        std::u8string column {};
        float width { 0.0f };
    };

    class workbench_page : public styled_page
    {
    public:
        workbench_page();

        bool handle(const luil::app_message& message);
        [[nodiscard]] std::unique_ptr<luil::ui_element> build(float width, float height, float scale);
        [[nodiscard]] std::vector<luil::ui_popup> make_popups(float scale, const std::shared_ptr<const luil::ui_style>& style = {}) const;
        void close_popups() noexcept;

        // 팔레트와 메뉴에 보일 실행 취소·다시 실행의 글과 켜짐이다. 걸음 이름을 잇는 문장은 앱의 말이다.
        [[nodiscard]] luil::undo_command_state undo_state() const;

        // 흉내 낸 불러오기(폴더 목록·작성자 후보)가 끝나는 가장 이른 시각이다. 없으면 기다릴 것이 없다.
        [[nodiscard]] std::optional<std::chrono::steady_clock::time_point> next_due() const;
        // 그 시각까지 끝난 불러오기를 들인다.
        void tick(std::chrono::steady_clock::time_point now);
        // 패치 파일 대화상자에 실을 거름틀이다.
        [[nodiscard]] static luil::file_dialog_request patch_dialog_request(std::uint64_t id);

    private:
        using change = workbench_change;

        // 묻는 중인 폴더 하나다. 끝나는 시각에 결과가 온 것처럼 들인다.
        struct pending_load
        {
            std::u8string key {};
            luil::request_token token {};
            std::chrono::steady_clock::time_point due {};
        };

        // 펼쳤지만 묻지 않은 폴더에 요청을 낸다.
        void start_loads(std::chrono::steady_clock::time_point now);
        [[nodiscard]] luil::tree_node* find_node(const std::u8string& key);
        // 정렬한 보기의 변경 항목이다 (표의 행 모델).
        [[nodiscard]] std::vector<luil::virtual_list_item> change_items() const;
        [[nodiscard]] std::vector<change>::iterator find_change(const std::u8string& key);
        // 모델이 바뀐 뒤 선택을 새 보기에 맞춘다.
        void reconcile(const std::vector<luil::virtual_list_item>& previous);
        // 그 열의 폭을 `delta`만큼 바꾸는 걸음을 쌓고 적용한다. 최소 폭에 닿아 바뀌지 않으면 걸음도 없다.
        void resize_column(const std::u8string& key, float delta, bool merge);
        [[nodiscard]] std::vector<luil::table_column>::const_iterator find_column(const std::u8string& key) const;
        // 선택한 행들(없으면 커서 행)의 스테이지를 정한다.
        void stage_selection(bool staged);
        // 이 행들의 스테이지를 `staged`로 정하는 걸음을 쌓고 적용한다. 바뀌는 행이 없으면 걸음도 없다.
        void stage_changes(std::u8string label, const std::vector<std::u8string>& keys, bool staged);
        // 선택한 행들을 버리는 걸음을 쌓고 적용한다. 되돌림은 지운 행을 있던 자리에 돌려놓는다.
        void discard_selection();
        // 걸음을 쌓고 그 다시 실행 메시지를 적용한다. 처음 실행과 다시 실행이 한 길이다.
        void commit_step(luil::undo_step step);
        // 실행 취소 기록의 상태를 말하는 글이다 ("되돌리기 2 · 다시 실행 1 · 다음: 변경 버리기 · 저장 지점 일치").
        [[nodiscard]] std::u8string history_text() const;
        // 경로 열 고정의 상태를 말하는 글이다 ("고정 열 1: 경로"). 서 있는지는 창 폭에 달려 이 글이 말하지 않는다.
        [[nodiscard]] std::u8string freeze_text() const;
        // 보기에 띄울 문서(불러온 패치, 없으면 표의 커서 행)가 바뀌었으면 글·장식을 다시 짓는다.
        void refresh_diff();
        // 찾는 글이 바뀌었으면 찾은 곳을 다시 모으고 참을 돌려준다.
        [[nodiscard]] bool refresh_matches();
        // 지금 찾은 곳으로 caret을 옮기고 보이게 한다.
        void reveal_match();
        void apply_author_edit(const luil::text_edit_request& request);
        // 작성자 후보를 칸의 보이는 글로 새로 묻는다. 앞선 물음의 답은 token이 달라 버려진다.
        void query_authors(std::chrono::steady_clock::time_point now);
        void set_author(std::u8string text);

        // 이 폭에 세운 페이지의 줄들이다. 흘리는 영역에 담기 전의 모습이다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> make_content(float width, float scale);
        [[nodiscard]] std::unique_ptr<luil::ui_element> make_header(float width, float scale);
        [[nodiscard]] std::unique_ptr<luil::ui_element> make_history_bar();
        [[nodiscard]] std::unique_ptr<luil::ui_element> make_tree_panel();
        [[nodiscard]] std::unique_ptr<luil::ui_element> make_changes_table();
        [[nodiscard]] std::unique_ptr<luil::ui_element> make_diff_panel();
        [[nodiscard]] std::unique_ptr<luil::ui_element> make_form();

        // 페이지가 창에 다 들지 않을 때 흘린 거리다 (논리 픽셀).
        float page_scroll_ { 0.0f };

        // 저장소 계층의 앱 상태다.
        std::vector<luil::tree_node> repository_ {};
        std::unordered_set<std::u8string> expanded_ {};
        std::u8string tree_cursor_ {};
        float tree_scroll_ { 0.0f };
        luil::request_ledger loads_ {};
        std::vector<pending_load> pending_ {};
        // 보관함은 처음 한 번 실패한다 (실패 줄과 다시 시도의 시연).
        int archive_attempts_ { 0 };

        // 변경 표의 앱 상태다.
        std::vector<change> changes_ {};
        // 체크·스테이지·버리기·열 폭의 실행 취소 기록이다. 상태는 handle에서만 바뀌고 기록은 그 메시지만 쥔다.
        luil::undo_stack history_ {};
        std::vector<luil::table_column> columns_ {};
        // 처음 열 구성이다. 열 메뉴의 "기본 폭"이 읽는다.
        std::vector<luil::table_column> default_columns_ {};
        // 머리글 줄의 키보드 커서가 선 열이다. 비면 커서는 본문에 있다.
        std::u8string header_column_ {};
        std::u8string sort_column_ { u8"path" };
        luil::sort_direction sort_direction_ { luil::sort_direction::ascending };
        luil::item_selection selection_ {};
        float changes_scroll_ { 0.0f };
        float changes_scroll_x_ { 0.0f };
        // 경로 열을 가로 스크롤에서 고정하는가. 보기 상태라 실행 취소 기록에 들지 않는다.
        bool freeze_path_ { false };
        bool menu_open_ { false };
        float menu_x_ { 0.0f };
        float menu_y_ { 0.0f };
        // 행 메뉴에서 연 하위 메뉴의 항목 키다. 비면 닫혀 있다.
        std::u8string submenu_ {};
        // 열 메뉴를 연 열이다. 비면 열린 메뉴(`menu_open_`)는 행 메뉴다.
        std::u8string menu_column_ {};

        // 변경 내용 보기의 앱 상태다. 글은 읽기 전용이고 caret·선택만 움직인다.
        std::u8string diff_source_ {};
        luil::text::text_edit_state diff_ {};
        std::shared_ptr<const std::vector<luil::text_span>> diff_spans_ {};
        std::shared_ptr<const std::vector<luil::line_decoration>> diff_lines_ {};
        std::shared_ptr<luil::text_area_wrap_cache> diff_wrap_ { std::make_shared<luil::text_area_wrap_cache>() };
        float diff_scroll_ { 0.0f };
        float diff_scroll_x_ { 0.0f };
        // 불러온 패치다. 경로가 비면 표의 커서 행을 보인다.
        std::u8string patch_path_ {};
        std::u8string patch_text_ {};
        std::u8string patch_error_ {};
        // 찾는 칸과 찾은 곳이다.
        luil::text::text_edit_state find_ {};
        std::optional<luil::text_composition_event> find_composition_ {};
        std::u8string matched_query_ {};
        // 문서가 바뀌어 같은 글이어도 다시 찾아야 한다.
        bool matches_stale_ { false };
        std::vector<luil::text_highlight> matches_ {};
        std::size_t current_match_ { 0 };

        // 양식의 앱 상태다.
        luil::text::text_edit_state summary_ {};
        std::optional<luil::text_composition_event> composition_ {};
        std::u8string last_commit_ {};

        // 작성자 콤보의 앱 상태다. 후보는 흉내 낸 서버가 늦게 답한다.
        struct pending_authors
        {
            std::uint64_t token { 0 };
            std::u8string query {};
            std::chrono::steady_clock::time_point due {};
        };
        luil::text::text_edit_state author_ {};
        std::optional<luil::text_composition_event> author_composition_ {};
        std::u8string author_committed_ {};
        // ↑↓·Page 이동을 `record_combo_move`로 적는다. 첫 이동 전의 자동 강조도 받는 중에는 확정하지 않는다.
        luil::combo_suggestion_state author_suggestions_ { .records_moves = true };
        std::optional<pending_authors> author_pending_ {};
        std::u8string author_highlight_ {};
        std::u8string author_error_ {};
        float author_scroll_ { 0.0f };
        bool author_open_ { false };
        // 이번 frame에 배치한 콤보다. 후보 popup은 그 자리를 따라 선다.
        const luil::combo_box_element* author_combo_ { nullptr };
    };
}

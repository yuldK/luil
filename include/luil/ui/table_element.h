#pragma once

#include "luil/ui/check_element.h"
#include "luil/ui/label_element.h"
#include "luil/ui/scroll_area_element.h"
#include "luil/ui/scrollbar_element.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/virtual_list_element.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace luil {
    // 열 머리글이 보이는 정렬 방향이다. 정렬을 **하는** 것은 앱이다 (`table_config::sort_request`).
    enum class sort_direction
    {
        none,
        ascending,
        descending,
    };

    // 칸 안에서 글이 붙는 쪽이다. 숫자·날짜 열은 끝(`end`)에, 상태·점수·순위처럼 한두 글자인 좁은 열은 가운데(`center`)에 둔다.
    //  - 넘치면 어느 쪽이든 시작에서 잘라 그린다 (`end`와 같은 까닭 — 넘친 글을 끝이나 가운데에 붙이면 앞이 잘린다).
    enum class column_align
    {
        start,
        end,
        center,
    };

    // 머리글 칸 사이의 세로 구분선을 어디에 긋는가다 (`table_config::header_separators`).
    enum class table_header_separators
    {
        // 모든 칸의 오른쪽이다 (지금과 같다).
        all,
        // 경계를 끌 수 있는 열(`resizable`이고 표에 `resize_column`이 있다)의 오른쪽에만 — 선이 "끌 수 있는 경계"를 알린다.
        resizable_only,
        // 긋지 않는다. 머리글 아래 가로선 하나로 끝나는 모양이다. 손잡이의 끌기·커서는 그대로다.
        none,
    };

    // 체크 열이 있는 표에서 Space를 어떻게 쓰는가다 (`table_config::check_space`).
    enum class table_check_space
    {
        // 본문이 Space를 쓰지 않으면 커서 행의 체크다 (지금과 같다).
        toggle,
        // 표가 Space를 쓰지 않고 위로 흘린다 (`key_handler`·앱 단축키 — 미리 보기·열기). 상자 클릭은 그대로 `toggle_check`다.
        ignore,
    };

    // 머리글이 정렬 방향을 보이는 글리프다 (`table_config::sort_glyphs`). 0이면 기본 화살표(codicon `arrow-up`·`arrow-down`)다.
    //  - 코드 포인트는 codicon 글꼴에서 찾는다. 꺾쇠(`chevron-up`·`chevron-down`)나 삼각형(`triangle-up`·`triangle-down`)처럼
    //    디자인 체계의 모양을 고르는 자리다. 자리·크기·색은 그대로다.
    struct table_sort_glyphs
    {
        char32_t ascending { 0 };
        char32_t descending { 0 };

        [[nodiscard]] bool operator==(const table_sort_glyphs&) const = default;
    };

    // 표의 열 하나다 (table-design.md).
    // 폭·순서·정렬 표시는 전부 **앱 상태**다. 표는 그것을 그리고, 바꾸자는 메시지만 낸다.
    struct table_column
    {
        // 열을 가리키는 앱 정의 키다. 표 안에서 유일해야 한다 — 메시지와 자리표가 전부 이 값이다.
        std::u8string key {};
        // 머리글의 글이자 보조 기술이 읽는 열 이름이다.
        std::u8string header {};
        // 폭이다 (논리 픽셀). 끌어서 바꾸는 것은 `resize_column`이 알린다.
        float width { 120.0f };
        // 끌어도 이 아래로는 줄지 않는다 (논리 픽셀).
        float min_width { 40.0f };
        column_align align { column_align::start };
        // 칸 글이 넘칠 때 줄이는 자리다. 경로처럼 앞뒤가 다 중요한 열은 `middle`로 가운데를 줄인다.
        //  - `end`는 지금처럼 뒤를 잘라 그린다. 머리글은 이 값과 무관하게 `end`다.
        //  - 표가 그리는 글(`cell_text`)에만 쓰인다. 앱이 지은 칸(`build_cell`)은 그 칸이 정한다.
        text_elide elide { text_elide::end };
        sort_direction sort { sort_direction::none };
        // 거짓이면 오른쪽 경계를 끌 수 없다.
        bool resizable { true };
        // 거짓이면 머리글을 눌러도 정렬을 청하지 않는다.
        bool sortable { true };
        // 참이면 F2로 이 열의 칸을 편집할 수 있다 (`table_config::begin_edit`).
        bool editable { false };
        // 아래 둘은 끝에 둔다 — `{ 키, 머리글, 폭 }`처럼 앞에서부터 채우는 앱 코드가 그대로 산다.
        // 보조 기술이 읽는 열 이름이다. 비어 있으면 `header`다.
        //  - 머리글에 보일 글이 없거나 한두 글자뿐인 열(선택 상자·아이콘·상태 점)이 "선택"·"상태"로 읽히는 자리다.
        //  - 머리글 칸(HeaderItem)과 열 경계 손잡이의 이름이 이것이다. 화면에는 그리지 않는다.
        std::u8string access_name {};
        // 칸 글의 좌우 안쪽 여백이다 (논리 픽셀). 음수(기본)면 `table_cell_padding`이다 (`table_column_padding`).
        //  - 머리글과 본문이 같은 값을 써서 글의 끝이 맞는다. 정렬 화살표도 이 여백 안쪽에 선다.
        //  - 표가 그리는 글(`cell_text`)과 머리글에만 쓰인다. 앱이 지은 칸(`build_cell`)은 칸 전체를 받고(`inset_built_cells`가
        //    참이면 이 여백 안쪽이다), 트리 열의
        //    삼각형·체크 칸 자리는 그대로 `table_cell_padding`이다.
        float cell_padding { -1.0f };
        // 남는 폭을 나눠 갖는 비율이다. 0(기본)이면 `width`의 고정 폭이다 (지금과 같다).
        //  - 0보다 큰 열은 표의 가로 창(세로 막대를 뺀 본문의 폭)에서 고정 폭 열을 뺀 나머지를 `weight` 비율로 나눠 갖고,
        //    `min_width` 밑으로는 줄지 않는다 (`table_column_widths`). 그때 `width`는 읽지 않는다.
        //  - 표 폭이 바뀌면 같은 배치에서 따라간다. 최소 폭의 합이 나머지보다 크면 최소 폭으로 서고 가로로 넘친다.
        //  - 경계를 끌면 `resize_column`이 지금처럼 변화량을 알린다 (지금 차지한 폭 기준). 그 열을 고정 폭으로 바꿀지는 앱이 정한다.
        float weight { 0.0f };
    };

    // 칸 하나다. 행 키와 열 키다.
    struct table_cell_ref
    {
        std::u8string row {};
        std::u8string column {};

        [[nodiscard]] bool operator==(const table_cell_ref&) const = default;
    };

    // 칸에 보일 글이다. 칸을 따로 짓지 않은 열(`build_cell`이 nullptr을 돌려준 열)은 표가 이 글을 한 줄로 그린다.
    using table_cell_text_factory = std::function<std::u8string(const virtual_list_item& row, std::size_t index, const table_column& column)>;
    // 칸 하나를 앱이 짓는다 (상태 배지·아이콘·체크 같은 것).
    //  - nullptr이면 그 칸은 `cell_text`의 글 한 줄이다.
    //  - **자리표는 앱이 정하고 표 안에서 유일해야 한다.** 행 키와 열 키를 함께 담는 것이 보통이다.
    //  - tree를 짓는 동안 불린다 (`virtual_row_builder`와 같은 규약). 앱 상태를 바꾸지 않는 순수한 함수여야 한다.
    using table_cell_builder = std::function<std::unique_ptr<ui_element>(const virtual_list_item& row, std::size_t index, const table_column& column, bool selected)>;
    // 머리글 칸 하나의 내용을 앱이 짓는다 (전체 선택 체크 상자·거르기 단추·아이콘). nullptr이면 지금처럼 글 한 줄이다.
    //  - 자리표는 앱이 정하고 표 안에서 유일해야 한다. tree를 짓는 동안 불린다 — 순수한 함수여야 한다.
    using table_header_builder = std::function<std::unique_ptr<ui_element>(const table_column& column)>;
    using table_column_message_factory = std::function<input_action(const std::u8string& column)>;
    using table_cell_message_factory = std::function<input_action(const table_cell_ref& cell)>;
    // 편집 중인 칸의 편집기를 앱이 짓는다 (보통 `text_input_element`). 자리표는 앱이 정하고 표 안에서 유일해야 한다.
    using table_editor_builder = std::function<std::unique_ptr<ui_element>(const virtual_list_item& row, std::size_t index, const table_column& column)>;
    // 열 폭 변화량이다 (논리 픽셀, + = 넓어진다). 최소 폭 아래로 가는 몫은 표가 미리 잘라 낸다.
    using table_resize_message_factory = std::function<input_action(const std::u8string& column, float delta)>;

    // 머리글의 데스크톱 기본 높이다 (논리 픽셀). 실제 높이는 스타일이 정한다 (`ui_control_sizes::header_height`).
    inline constexpr float table_header_height { 28.0f };
    // 칸 글의 좌우 여백이다 (논리 픽셀). 머리글과 본문이 같은 값을 써서 글의 끝이 맞는다.
    inline constexpr float table_cell_padding { 8.0f };
    // 열 경계를 잡는 띠의 폭이다 (논리 픽셀). 경계에 절반씩 걸친다.
    inline constexpr float table_grip_width { 8.0f };
    // ←·→ 한 번이 가로로 흘리는 거리다 (논리 픽셀).
    inline constexpr float table_key_scroll_step { 48.0f };
    // 머리글에서 Alt+←·→ 한 번이 바꾸는 열 폭이다 (논리 픽셀).
    inline constexpr float table_key_resize_step { 8.0f };
    // 열 경계 손잡이가 보조 기술에 알리는 폭의 위 끝이다 (논리 픽셀). 지금 폭이 더 넓으면 그 폭이다.
    //  - 열 폭에는 위 한도가 없다. 범위(UIA RangeValue)는 위 끝이 있어야 서므로 알리는 값일 뿐이고, 끌기와 값 정하기를
    //    막지 않는다.
    inline constexpr float table_access_max_width { 2000.0f };

    struct table_config
    {
        // 같은 화면에 표가 여럿일 때 구분하는 키다. 본문 목록의 owner도 이 값이다.
        std::u8string owner {};
        // 보이는 열이다. 그리는 순서가 곧 이 순서다.
        std::vector<table_column> columns {};
        // 본문이다. 행 모델·선택·커서·세로 스크롤·키보드·행 메시지가 전부 가상 목록의 값 그대로다.
        //  - `owner`·`build_row`·`role`·`row_role`·`tree_gutter`·`tree_keys`는 표가 정한다 (넣어도 덮어쓴다).
        //  - 키보드 범위 선택은 `move_with`로 선다 (keyboard-selection-design.md).
        virtual_list_config rows {};
        table_cell_text_factory cell_text {};
        table_cell_builder build_cell {};
        // 가로로 흘러간 양이다 (논리 픽셀, 앱 상태). 머리글과 본문이 이 값 하나로 함께 흐른다.
        //  - 범위 밖 값은 `arrange`가 다듬고 `scroll_x()`가 다듬은 값을 돌려준다.
        //  - 고정 열(`frozen_columns`)이 서 있으면 흐르는 열만 이만큼 간다. 고정 열은 제자리다.
        float scroll_x { 0.0f };
        // 가로로 이만큼 흘리자는 메시지다 (+ = 오른쪽 내용이 보인다). 가로 휠·←·→가 낸다.
        //  - 없으면 가로로 흐르지 않는다. 넘친 열은 잘린다.
        //  - 있으면 열이 창보다 넓을 때 표 아래에 가로 막대가 선다 (`horizontal_bar`). 막대의 끌기·클릭·키도 이 메시지다.
        std::function<input_action(float delta)> scroll_horizontal {};
        // 가로 스크롤을 **이 자리로** 하라는 절대 메시지다 (논리 픽셀). 가로 막대의 보조 기술 값 설정(UIA `SetValue`)이 낸다.
        //  - 없으면 막대의 값이 읽기 전용으로 선다. 변화량으로 환산하지 않는 이유는 `scrollbar_config::scroll_to`와 같다.
        std::function<input_action(float offset)> scroll_horizontal_to {};
        // 가로 막대를 언제 세울지다. `automatic`이면 열 폭의 합이 창보다 넓을 때만 선다.
        //  - 막대가 서면 그 높이만큼 본문의 창이 준다. 마지막 행이 막대 밑에 숨지 않는다.
        //  - 세로 막대가 서 있으면 그 폭만큼 짧게 서서 구석을 비운다.
        scrollbar_visibility horizontal_bar { scrollbar_visibility::automatic };
        // 머리글을 눌렀다. 정렬 순서를 정하고 행을 다시 늘어놓는 것은 앱이다 — 표는 `table_column::sort`를 그릴 뿐이다.
        table_column_message_factory sort_request {};
        // 열 경계를 끌었다. 끄는 동안 이어서 오고, 끝나면 `resize_column_end`가 한 번 온다.
        table_resize_message_factory resize_column {};
        table_column_message_factory resize_column_end {};
        // 머리글 칸을 끌어 다른 머리글 칸에 놓았다. `moved` 열을 `target` 열 자리로 옮기자는 메시지다 (탭 재배치와 같은
        // 규약). 끌기는 누른 채 시작 거리를 넘겨야 서므로 머리글 누름(정렬)과 함께 산다.
        std::function<input_action(const std::u8string& moved, const std::u8string& target)> reorder_column {};
        // 머리글을 우클릭했다. 열 숨김·보이기 같은 메뉴를 앱이 연다 — 문맥의 좌표가 메뉴 자리다.
        //  - 숨긴 열은 앱이 `columns`에서 뺀다. 표는 받은 열만 그린다.
        std::function<input_action(const std::u8string& column, const ui_action_context& context)> column_menu {};
        // 계층을 그리는 열이다 (열 키). 비어 있으면 표는 평평하다.
        //  - 깊이와 펼침은 행 모델의 값(`virtual_list_item::depth`·`expansion`)이고, 펼치기는 `rows.set_expanded`다.
        //  - 그 열의 칸 앞에 깊이만큼 들여쓰고 가지에는 삼각형을 세운다. ←·→는 본문 목록이 계층으로 쓰고
        //    (접기·부모로·펴기·첫 자식으로), 갈 곳이 없을 때만 표의 가로 스크롤이 된다.
        std::u8string tree_column {};
        // 체크 칸을 둘 열이다 (열 키). 비어 있으면 체크 칸이 없다.
        //  - 칸 앞에 체크박스가 서고, 상태는 `check_state_of`가 답한다. 폴더처럼 일부만 고른 행은 `mixed`다
        //    (`aggregate_check`). 트리 열과 같은 열이면 삼각형 뒤에 선다.
        //  - 누르거나, 본문이 Space를 쓰지 않을 때(`rows.activate`·`activate_with`가 비었을 때) Space가 `toggle_check(행 키)`를 낸다.
        //    다음 상태는 앱이 정한다. Space를 다른 명령에 쓰려면 `check_space`를 `ignore`로 둔다.
        //  - `check_state::none`인 행에는 상자가 서지 않고 칸 자리만 빈다 (글이 다른 행과 줄을 맞춘다). Space·클릭이 아무 일도 하지 않는다.
        std::u8string check_column {};
        std::function<check_state(const virtual_list_item& row, std::size_t index)> check_state_of {};
        std::function<input_action(const std::u8string& row)> toggle_check {};

        // 셀 커서가 선 열이다 (열 키, 앱 상태). 행은 본문의 커서(`rows.cursor`)다.
        //  - 커서 칸에 초점 테가 선다 (초점이 키보드로 왔을 때만, 행의 커서 표시와 같은 규칙).
        //  - 비어 있으면 F2는 첫 편집 가능 열을 편집한다.
        std::u8string cell_column {};
        // ←·→가 셀 커서를 옆 열로 옮기자는 메시지다. **있으면 셀 탐색이 켜진다.**
        //  - ←·→는 가로 스크롤 대신 열 이동이 되고, 옮긴 칸이 창 밖이면 `scroll_horizontal`로 그 칸을 들인다.
        //  - 셀 커서가 트리 열에 서 있으면 계층 키(접기·부모로·펴기·첫 자식으로)가 먼저다. 갈 곳이 없을 때만 열 이동이다.
        //  - ↑↓·Page·Home·End는 지금처럼 행의 것이다.
        table_column_message_factory move_column {};
        // 편집 중인 칸이다 (앱 상태). 그 칸 자리에 `build_editor`의 편집기가 서고 초점이 그 안에 갇힌다.
        //  - 편집기가 서면 초점이 편집기로 옮겨 가고, 편집이 끝나 편집기가 사라지면 본문으로 돌아온다
        //    (가둠의 진입·복귀, focus-entry-design.md). 앱은 초점을 다루지 않는다.
        //  - 편집 중의 Enter는 `commit_edit`, Esc는 `cancel_edit`다. IME 조합 중의 Enter·Esc는 조합의 것이다.
        //  - 편집하는 행은 본문의 커서 행이어야 한다 — 커서 행은 창 밖에서도 지어져 흘려도 편집기가 남는다.
        //  - 편집 중에 다른 행을 누르면 그 행의 고르기 메시지가 온다. 편집을 확정할지 버릴지는 그것을 받은 앱이 정한다.
        std::optional<table_cell_ref> editing {};
        // F2가 커서 칸의 편집을 시작하자는 메시지다. 편집할 수 있는 열(`table_column::editable`)에서만 낸다.
        //  - 두 번 누름으로도 시작하려면 앱이 `rows.double_click`에서 같은 메시지를 낸다.
        table_cell_message_factory begin_edit {};
        table_cell_message_factory commit_edit {};
        table_cell_message_factory cancel_edit {};
        table_editor_builder build_editor {};

        // 앞(시작 쪽)에서 이 수만큼의 열은 가로로 흘러도 제자리에 선다 (frozen-columns-design.md).
        //  - 0이면 지금과 같다. 열 수보다 크면 열 수로 본다.
        //  - 고정 열이 창을 거의 채우면(`table_frozen_fits`가 거짓) 그 배치에서는 고정이 풀려 모든 열이 흐른다.
        //  - 앞 열을 숨기거나 옮기는 앱이 이 수를 함께 맞춘다. 표는 끌어서 고정 집합을 바꾸지 않는다 —
        //    머리글 칸을 끌어 놓는 일은 같은 구역 안에서만 받는다.
        std::size_t frozen_columns { 0 };
        // 머리글 칸 사이 세로 구분선이다. 기본은 모든 칸이다 (`table_header_separators`).
        table_header_separators header_separators { table_header_separators::all };
        // 열 폭을 **이 값으로** 하라는 절대 메시지다 (논리 픽셀). 열 경계 손잡이의 보조 기술 값 정하기(UIA RangeValue `SetValue`)가
        // 낸다.
        //  - 손잡이는 폭의 범위(최솟값 `min_width`, 값은 지금 폭)를 싣는다. 이 factory가 없으면 그 값이 읽기 전용이다.
        //  - 최소 폭 아래 값은 최소 폭으로 다듬는다. 고정 열의 손잡이는 끌기와 같은 한도까지만 넓힌다.
        //  - 변화량(`resize_column`)으로 환산하지 않는 이유는 `scroll_horizontal_to`와 같다 — 오래된 발행본 기준의
        //    변화량은 다음 frame 전에 같은 목표가 두 번 오면 두 배로 움직인다.
        std::function<input_action(const std::u8string& column, float width)> resize_column_to {};
        // 정렬 방향을 보이는 글리프다. 비면(0) 지금의 화살표다 (`table_sort_glyph`).
        table_sort_glyphs sort_glyphs {};
        // 참이면 앱이 지은 칸(`build_cell`)도 표가 그리는 글과 같은 여백(`table_column_padding`) 안쪽에 선다.
        //  - 거짓(기본)이면 지금처럼 칸 전체를 받는다 — 지은 칸이 스스로 여백을 둔다.
        //  - 참이면 지은 칸의 왼쪽이 같은 열 글의 왼쪽과 같다 (트리 열의 들여쓰기·삼각형, 체크 칸 뒤도 같다). 오른쪽도 같은 여백만큼 준다.
        //  - 편집기(`build_editor`)는 지금처럼 칸 전체를 받는다.
        bool inset_built_cells { false };
        // 체크 열이 있을 때 Space의 쓰임이다. 기본은 지금처럼 체크다 (`table_check_space`).
        table_check_space check_space { table_check_space::toggle };
        // 머리글 칸의 내용을 앱이 짓는다 (`table_header_builder`). 비면 지금처럼 머리글 글 한 줄이다.
        //  - 지은 요소는 칸의 여백(`table_column_padding`) 안쪽에 선다. 정렬 화살표가 서면 그 몫만큼 좁아진다. 머리글 글은 그리지 않는다.
        //  - 요소 밖 자리의 누름은 지금처럼 정렬 요청이고, 열 경계 끌기·끌어 옮기기·우클릭 메뉴도 그대로다.
        //    요소 안의 누를 수 있는 것(단추·체크 상자)을 누르면 그것의 동작이고 정렬은 청하지 않는다.
        //  - 보조 기술은 머리글 칸(HeaderItem) 아래에 그 요소를 자식으로 읽는다. 칸의 이름은 그대로 열 이름이다.
        table_header_builder build_header {};
        // 머리글 줄의 키보드 커서가 선 열이다 (열 키, 앱 상태). 비었거나 `columns`에 없는 키면 커서는 본문에 있다.
        std::u8string header_column {};
        // 머리글 커서를 이 열로 옮기자는 메시지다. **있으면 머리글 줄이 화살표 이동에 든다.** 빈 키는 본문으로 돌아가자는 것이다.
        //  - 본문의 첫 행에서 ↑가 머리글로 들어간다. 들어가는 열은 `cell_column`이고, 없으면 창에 보이는 첫 열이다.
        //  - 머리글에서 ←·→·Home·End는 열 이동, ↓는 본문, Enter·Space는 `sort_request`, Alt+←·→는 열 폭
        //    (`table_key_resize_step`), Ctrl+Shift+←·→는 열 순서(`reorder_column`)다. 옮긴 열이 창 밖이면
        //    `scroll_horizontal`로 들인다. 키보드 컨텍스트 메뉴는 그 열의 `column_menu`다.
        //  - 폭은 `resizable`이고 `resize_column`이 있는 열만 바뀐다. `resize_column_to`가 있으면 그 값으로, 없으면
        //    변화량으로 내고 `resize_column_end`가 뒤따른다. 순서는 끌어 놓기처럼 고정 구역 경계를 넘지 않는다.
        //  - 열 순서 키는 목록 행·탭의 순서 키와 같은 규칙이다 (keyboard-reorder-design.md). 앱이 같은 조합을 쓰면 앱의
        //    것이고, 발행본 하나에 한 번만 낸다. 누르고 있는 키는 옮긴 순서가 실린 tree가 온 뒤에 다시 낸다.
        //  - 초점은 본문에 남는다. 머리글은 Tab의 자리가 아니고 본문 하나가 자리다. 행 동작(`rows.move`·`move_with`·
        //    `activate`)이 없어 본문이 자리가 아니던 표도 열이 있으면 본문이 자리가 된다. 그 본문에서는 어디서든 ↑가
        //    머리글로 들어간다.
        //  - 커서가 머리글에 선 채 본문의 행을 누르면 행 메시지 뒤에 빈 키를 함께 낸다. 이미 커서가 선 행이라 행 메시지가
        //    없어도 낸다. 눌러도 초점이 본문에 남는 행 안의 부품(체크 상자·삼각형)도 같다. 초점이 표를 떠나도 빈 키를 낸다.
        //  - **앱은 그 밖의 길로 행 커서를 옮기거나 행을 고르면(앱 명령, 화면 밖 행을 고르는 보조 기술)
        //    `header_column`도 비운다.** 편집 중(`editing`)에는 서지 않는다.
        //  - 머리글의 키는 초점이 본문 자신에 있을 때만 받는다. `build_header`의 단추나 칸 안 단추에 초점이 있으면
        //    `header_column`이 남아 있어도 그 단추에서 올라온 키는 머리글 커서가 없을 때와 같다. 행 메뉴 없이
        //    `column_menu`만 준 표에서 칸 안 단추의 메뉴 키는 표를 감싼 요소의 메뉴로 넘어간다. 행 메뉴가 있으면 그 행의
        //    메뉴이고, 고를 수 없는 행(비활성·제목 줄)의 단추에서는 커서 행의 메뉴다. 고를 수 있는 행이 없으면 넘어간다.
        table_column_message_factory move_header_column {};
    };

    // 열 하나가 차지하는 가로 자리다 (논리 픽셀, 가로 스크롤 전).
    struct table_column_span
    {
        float begin { 0.0f };
        float width { 0.0f };

        [[nodiscard]] bool operator==(const table_column_span&) const = default;
    };

    // 열들의 가로 자리다. 폭이 음수인 열은 0으로 본다. 비율 열(`weight`)도 `width`로 본다 — 표는 배치에서 창 폭으로
    // 다시 잰다 (`table_column_widths`).
    [[nodiscard]] std::vector<table_column_span> table_column_spans(std::span<const table_column> columns);
    // 열 `width`의 합이다 (가로로 흐를 내용의 폭). 폭이 음수인 열은 0으로 본다.
    //  - 비율 열(`weight`)도 `width`로 센다 (`table_column_spans`와 같다). 창 폭을 모르는 함수라 차지한 폭이 아니다 —
    //    배치된 표의 내용 폭은 창 폭으로 다시 잰 `table_element::content_width`다.
    [[nodiscard]] float table_content_width(std::span<const table_column> columns) noexcept;
    // 가로 창 폭이 `available`(논리 픽셀)일 때 열마다 차지하는 폭이다 (논리 픽셀).
    //  - 고정 열(`weight` 0)은 `width`(음수면 0)다. 비율 열은 남는 폭을 `weight` 비율로 나누고 `min_width` 밑으로는 줄지 않는다.
    //  - 비율 열의 내부 경계는 최소 폭을 지키는 범위에서 물리 픽셀에 맞춘다. 마지막 비율 열은 남은 폭을 채운다.
    //  - 비율 열이 없으면 `table_column_spans`와 같은 폭이다.
    [[nodiscard]] std::vector<float> table_column_widths(std::span<const table_column> columns, float available, float scale = 1.0f);
    // 끈 변화량에서 최소 폭 아래로 가는 몫을 잘라 낸 값이다.
    [[nodiscard]] float table_resize_delta(const table_column& column, float delta) noexcept;
    // 그 열의 칸 글 여백이다 (논리 픽셀). `cell_padding`이 음수거나 유한하지 않으면 `table_cell_padding`이다.
    [[nodiscard]] float table_column_padding(const table_column& column) noexcept;
    // 보조 기술이 읽는 그 열의 이름이다. `access_name`이 비면 `header`다.
    [[nodiscard]] const std::u8string& table_column_access_name(const table_column& column) noexcept;
    // 그 정렬 방향에 머리글이 그리는 글리프다. `none`이면 0(그리지 않는다), 고른 값이 0이면 기본 화살표다.
    [[nodiscard]] char32_t table_sort_glyph(const table_sort_glyphs& glyphs, sort_direction direction) noexcept;
    // 칸 글이 시작하는 x다 (물리 픽셀). `padding`도 물리 값이다.
    //  - 글(`text_width`)이 여백 안쪽에 들어가면 `align`대로 서고, 넘치면 정렬과 무관하게 시작(`cell_x + padding`)이다.
    [[nodiscard]] float table_cell_text_left(column_align align, float cell_x, float cell_width, float padding, float text_width) noexcept;
    // 가로 스크롤을 범위 안으로 다듬는다. 내용이 창보다 좁으면 0이다.
    [[nodiscard]] float table_clamp_scroll(float scroll_x, float content_width, float viewport_width) noexcept;
    // 앞 count개 열의 폭 합이다 (논리 픽셀). count가 열 수보다 크면 열 수로 다듬고, 폭이 음수인 열은 0으로 본다.
    //  - 비율 열(`weight`)도 `width`로 센다. 배치된 표의 고정 폭은 차지한 폭으로 다시 잰 `table_element::frozen_width`다.
    [[nodiscard]] float table_frozen_width(std::span<const table_column> columns, std::size_t count) noexcept;
    // 고정 폭을 두고도 흐르는 창이 `table_key_scroll_step`(48) 이상 남는가.
    [[nodiscard]] bool table_frozen_fits(float frozen_width, float viewport_width) noexcept;

    // 표의 두 스크롤 막대가 서는가다 (`table_scrollbars_for`).
    struct table_scrollbars
    {
        bool vertical { false };
        bool horizontal { false };

        [[nodiscard]] bool operator==(const table_scrollbars&) const noexcept = default;
    };
    // 그 자리에서 표의 막대가 서는가 — 배치(`table_element::arrange`)가 쓰는 판정 그대로다.
    // 앱이 표를 짓기 전에 행 수나 열 폭, 막대 자리를 셈할 때 쓴다.
    //  - `width`·`height`는 표의 자리(물리 픽셀, 머리글 포함), `body_content_height`는 본문 행 높이의 합(논리 픽셀)이다.
    //  - 세로 막대는 `rows.scroll`이 있을 때만 `rows.bar`를 따르고, 가로 막대는 `scroll_horizontal`이 있고
    //    `horizontal_bar`가 `never`가 아닐 때만 선다.
    //  - 두 막대는 서로의 자리를 줄인다: 세로 막대가 서면 가로 창이 좁아져 열이 넘치고, 가로 막대가 서면 본문이 낮아져
    //    행이 넘친다. 비율 열(`table_column::weight`)은 세로 막대를 뺀 창 폭으로 잰 내용 폭이라, 최소 폭 밑으로
    //    눌릴 때만 가로로 넘친다.
    //  - `metrics`는 배치에 쓸 스타일의 치수다 (머리글의 높이). 주지 않으면 내장 스타일의 것이다.
    [[nodiscard]] table_scrollbars table_scrollbars_for(const table_config& config, float body_content_height, float width, float height, float scale = 1.0f);
    [[nodiscard]] table_scrollbars table_scrollbars_for(const table_config& config, float body_content_height, float width, float height, float scale, const ui_metrics& metrics);
    // 그 열을 흐르는 창 [frozen_width + scroll_x, scroll_x + viewport_width]로 들이는 가로 스크롤 변화량이다 (이미 보이면 0).
    //  - 창보다 넓은 열은 시작을 창의 시작에 맞춘다.
    //  - frozen_width가 0이면 창이 [scroll_x, scroll_x + viewport_width]라 고정 없는 표의 들이기와 같은 값이다.
    [[nodiscard]] float table_reveal_delta(const table_column_span& span, float scroll_x, float frozen_width, float viewport_width) noexcept;

    // 열 머리글이 있고 행을 고를 수 있는 표다 (Qt `QTreeView`+`QHeaderView`, WPF `DataGrid`의 1단계).
    //
    // **본문은 가상 목록 그대로다.** 행의 가상화·선택·커서·키보드·컨텍스트 메뉴·끌어 옮기기가 `rows`의 값으로
    // 그대로 선다. 표가 더하는 것은 열이다.
    //  - 머리글과 본문의 열 경계가 같은 계산(`table_column_spans`)에서 나와 어느 배율에서나 맞는다.
    //  - 가로 스크롤은 값 하나(`scroll_x`)라 머리글과 본문이 함께 흐른다. 가로 휠·←·→·가로 막대가 그것을 청한다.
    //  - 가로 창 폭은 세로 막대를 뺀 본문의 폭이다. 끝까지 흘리면 마지막 열의 끝이 세로 막대 앞에 선다.
    //  - 열 경계를 끌면 폭 변화량을, 머리글을 누르면 정렬 요청을 낸다. 정렬과 폭 저장은 앱의 몫이다.
    //  - 보조 기술은 본문을 표(DataGrid)로, 행을 DataItem으로, 머리글 칸을 HeaderItem으로 읽는다.
    //  - 앞 열 몇 개는 가로 스크롤에서 제자리에 세울 수 있다 (`table_config::frozen_columns`). 흐르는 열은 고정 구역 밖으로 잘린다.
    //  - 머리글 줄은 화살표 이동에 넣을 수 있다 (`table_config::move_header_column`). 정렬·열 폭·열 순서가 키로 선다.
    //  - 열 순서를 바꿀 수 있는 표(`reorder_column`)의 머리글 칸은 그 열의 자리를 값(RangeValue)으로도 읽고 바꾼다.
    //
    // 아직 없는 것은 table-design.md의 "범위"에 있다 (열 가상화, 셀 범위 선택, Grid·Table 패턴, 오른쪽 고정).
    class table_element final : public ui_element
    {
    public:
        explicit table_element(table_config config);

        // `arrange`가 범위 안으로 다듬은 가로 스크롤이다.
        [[nodiscard]] float scroll_x() const noexcept;
        // 열 폭의 합이다 (논리 픽셀).
        [[nodiscard]] float content_width() const noexcept;
        // 본문 목록이다.
        [[nodiscard]] const virtual_list_element& body() const noexcept;
        // 가로 막대다. `scroll_horizontal`이 없거나 `horizontal_bar`가 `never`면 nullptr다.
        //  - 열이 넘치지 않는 배치에서는 숨는다 (`visible()`이 거짓).
        [[nodiscard]] const scrollbar_element* horizontal_bar() const noexcept;
        // 이번 배치에 서 있는 고정 열 수와 폭이다 (논리 픽셀). 고정이 없거나 풀렸으면 0이다. `arrange` 뒤에 유효하다.
        [[nodiscard]] std::size_t frozen_columns() const noexcept;
        [[nodiscard]] float frozen_width() const noexcept;
        // 가로 창 폭이다 (논리 픽셀, 세로 막대를 뺀 본문의 폭). `arrange` 뒤에 유효하다.
        //  - 고정 열의 폭 끌기가 한도(`창 - 48 - 고정 폭`)를 잰다.
        [[nodiscard]] float viewport_width() const noexcept;
        // 잘린 행 사각형과 고정 열 경계를 모두 적용한 물리 픽셀 좌표다.
        [[nodiscard]] std::optional<rect_f> visible_cell_bounds(rect_f row, std::size_t column) const noexcept;

        void arrange(const arrange_context& context) override;
        void draw(draw_context& context, const interaction_snapshot& interaction) const override;
        [[nodiscard]] access_info accessibility() const override;
        // 칸 안 컨트롤에 초점이 갈 때 흐르는 창으로 들이는 가로 스크롤 변화량이다 (논리 픽셀).
        //  - **왼쪽 끝이 고정 경계 이상인 대상에만** 답하고 나머지는 0이다 (0.5 물리 픽셀의 여유를 둔다). 본문·행·머리글은
        //    왼쪽 끝이 표의 시작이라 늘 0이다 — 경계와 맞춰 답하면 본문에 초점이 갈 때마다 표가 되돌아간다.
        //  - 한계: 왼쪽 밖이나 고정 구역 아래에 일부 숨은 칸은 이 길로 들이지 못한다. 셀 커서와 F2 길은 들인다.
        [[nodiscard]] float scroll_delta_to_reveal(const rect_f& target) const override;
        // 머리글 커서가 서 있을 때만 본문에 초점이 있는 동안의 키인 Alt+←·→(`u8"resize-column"`, `resize_column`이 있을 때)와
        // Ctrl+Shift+←·→(`u8"move-column"`, `reorder_column`이 있을 때)를 답한다. 뒤의 것은 앱이 쓰지 않은 키만 받는다.
        [[nodiscard]] std::vector<key_hint> key_hints() const override;

        // 행 칸과 머리글이 배치에서 읽는다 (같은 tree 안의 부품이라 표가 먼저 배치된다).
        [[nodiscard]] const table_config& config() const noexcept;
        [[nodiscard]] const std::vector<table_column_span>& spans() const noexcept;
        // 행 모델에서 옮겨 둔 펼침 메시지다 (`rows.set_expanded`). 트리 열의 삼각형이 쓴다.
        [[nodiscard]] const std::function<input_action(const std::u8string& key, bool expanded)>& expand_message() const noexcept;
        // 본문 커서 행의 키다 (본문이 다듬은 커서, 배치 뒤에 유효하다). 셀 커서가 이 행에 선다.
        [[nodiscard]] std::u8string_view cursor_key() const noexcept;

    private:
        table_config config_ {};
        std::function<input_action(const std::u8string& key, bool expanded)> expand_ {};
        std::vector<table_column_span> spans_ {};

        // 키 처리기의 갈래들이다 (`set_key_handler`).
        [[nodiscard]] std::optional<std::vector<input_action>> handle_key(const key_pressed_event& event) const;
        [[nodiscard]] std::optional<std::vector<input_action>> move_cell(bool forward) const;
        [[nodiscard]] std::optional<std::vector<input_action>> start_edit() const;
        // 머리글 줄의 키보드다 (`table_config::move_header_column`).
        //  - 본문의 걸음 키·Enter·Space·메뉴 키는 본문이 먼저 받으므로, 지은 본문의 그 자리를 표가 감싼다.
        void install_header_keys();
        // 걸음 키가 머리글의 것이면 낼 메시지다. 본문의 것이면 nullopt다. `modified`는 Shift·Ctrl이 함께인가다.
        [[nodiscard]] std::optional<std::vector<input_action>> step_header(value_step step, bool modified) const;
        // 머리글 커서가 서 있고 초점이 본문 자신에 있을 때, 본문의 걸음·실행이 받지 않은 키다.
        [[nodiscard]] std::optional<std::vector<input_action>> handle_header_key(const key_pressed_event& event) const;
        [[nodiscard]] std::vector<input_action> go_header(std::size_t column) const;
        [[nodiscard]] std::vector<input_action> sort_header_column() const;
        [[nodiscard]] std::vector<input_action> resize_header_column(bool wider) const;
        [[nodiscard]] std::vector<input_action> reorder_header_column(bool forward) const;
        [[nodiscard]] input_action open_header_menu(const ui_action_context& context) const;
        // 그 자리에 설 열이 창 밖이면 들이는 메시지를 `actions`에 더한다.
        void append_reveal(std::vector<input_action>& actions, const table_column_span& span, std::size_t column) const;
        // 그 열을 창 안으로 들이는 가로 스크롤 변화량이다 (이미 보이면 0).
        [[nodiscard]] float reveal_delta(std::size_t column) const noexcept;
        [[nodiscard]] std::optional<std::size_t> column_index(std::u8string_view key) const noexcept;
        // 가로 창 폭(논리 픽셀)에서 열 자리와 내용 폭을 다시 잰다. 비율 열(`table_column::weight`)이 없으면 바뀌지 않는다.
        void resolve_columns(float available, float scale);
        // 비율 열이 하나라도 있는가다.
        bool weighted_ { false };
        // 머리글 줄이 화살표 이동에 드는가다 (`move_header_column`이 있고 편집 중이 아니다).
        bool header_keys_ { false };
        // 머리글 커서가 선 열이다. 비면 커서는 본문에 있다.
        std::optional<std::size_t> header_cursor_ {};
        // 본문의 누름에 머리글 커서를 돌려보내는 메시지를 달았는가다 (`arrange`).
        bool body_presses_ { false };
        ui_element* header_ { nullptr };
        virtual_list_element* body_ { nullptr };
        scrollbar_element* horizontal_bar_ { nullptr };
        // 본문의 세로 막대가 서는 규칙이다 (본문이 흘리지 않으면 `never`). 행 설정은 본문으로 옮겨 가므로 따로 든다 —
        // 가로 막대의 구석과 가로 창 폭이 이것으로 정해진다.
        scrollbar_visibility vertical_bar_ { scrollbar_visibility::never };
        float content_width_ { 0.0f };
        float scroll_x_ { 0.0f };
        float viewport_width_ { 0.0f };
        float scale_ { 1.0f };
        // 구성 때 정한 고정 열 수다 (`table_config::frozen_columns`를 열 수로 다듬은 값). 레인이 서는지를 가른다.
        std::size_t configured_frozen_ { 0 };
        // 이번 배치에서 서 있는 고정 열 수와 폭이다. 창이 좁으면 풀려 0이다.
        std::size_t frozen_columns_ { 0 };
        float frozen_width_ { 0.0f };
    };
}

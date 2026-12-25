#pragma once

#include "luil/ui/ui_events.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace luil {
    class ui_element;
    class ui_tree;
    struct ui_element_id;
    struct interaction_snapshot;

    // 보조 기술이 읽는 역할이다.
    // platform 어휘(UIA ControlType)가 아니라 이 저장소의 element가 실제로 하는
    // 일의 목록이다 — platform 번역은 win32 계층의 표 하나다
    // (accessibility-design.md).
    enum class access_role
    {
        // 구조일 뿐이다 (stack·panel·lane).
        // 접근 tree에서 접히고 자식이 이 자리로 승격된다.
        none,
        button,
        link,
        check_box,
        radio_button,
        toggle_switch,
        slider,
        scroll_bar,
        progress,
        // 판 크기를 조절하는 손잡이다.
        handle,
        image,
        edit,
        combo_box,
        list,
        list_item,
        header,
        tab_list,
        tab,
        // 서로 배타적인 선택지의 묶음이다 (`choice_group`의 라디오 스타일).
        // 항목(radio_button)의 선택 container라, 구조(none)로 접히지 않고 접근
        // tree에 선다 — SelectionItem의 짝인 Selection 패턴이 설 자리다.
        radio_group,
        menu,
        menu_item,
        group,
        title_bar,
        dialog,
        alert,
        static_text,
        pane,
        // 펼치고 접는 계층이다. 항목(tree_item)의 선택 container다 (목록과 같은 Selection 패턴).
        tree,
        // 계층의 줄 하나다. 깊이와 펼침은 `access_info::expanded`가 알린다.
        tree_item,
        // 행과 열이 있는 표다. 행(data_item)의 선택 container다.
        //  - UIA에서는 DataGrid다. 읽기만 하는 정적 표(Table)와 갈리는 자리는 행을 고를 수 있는가다 —
        //    luil의 표는 행을 고르는 컨트롤이라 DataGrid 하나로 둔다.
        table,
        // 표의 행 하나다.
        data_item,
        // 머리글 줄(`header`) 안의 칸 하나다 (표의 열 머리글).
        header_item,
        // 도구 단추들의 줄이다.
        tool_bar,
        // 구분선이다. 이름이 없고 실행할 것도 없다 — 보조 기술이 묶음의 경계를 읽는 자리다.
        separator,
        // 창 아래의 상태 줄이다.
        status_bar,
        // 이동 길잡이 묶음이다 (경로 조각 막대). UIA에서는 Group에 navigation 랜드마크를 단다.
        navigation,
        // 창 위의 최상위 메뉴 줄이다 (`menu_bar_element`). 항목은 `menu_item`이다. UIA에서는 MenuBar다.
        menu_bar,
        // 글의 제목이다. 수준은 `access_info::heading_level`이다. 화면 읽기가 제목 단위로 건너뛰는 자리다.
        //  - UIA에서는 HeadingLevel 속성을 단 Text다. macOS에서는 수준을 값으로 답하는 AXHeading이다.
        heading,
    };

    // 범위 값이다 (막대·스크롤 막대·진행률).
    struct access_range
    {
        float minimum { 0.0f };
        float maximum { 0.0f };
        float value { 0.0f };
        // 보조 기술에 알리는 걸음이다 (UIA RangeValue의 SmallChange·LargeChange). 값을 단계만큼 올리는 클라이언트가 이 크기로 움직인다.
        //  - 0(기본)이면 알리지 않는다. 막대·스크롤 막대·진행률은 걸음을 element 안에서 델타로 정하므로 채우지 않고 지금처럼 0을 알린다.
        //  - 값이 이산이라 걸음이 곧 본질인 요소(별점)가 채운다.
        // 화살표 한 번이 옮기는 값이다.
        float step { 0.0f };
        // Page 키 한 번이 옮기는 값이다.
        float page { 0.0f };

        [[nodiscard]] bool operator==(const access_range&) const = default;
    };

    enum class access_orientation { horizontal, vertical };

    // 정렬할 수 있는 머리글 칸의 지금 정렬이다 (`access_info::sort`).
    enum class access_sort
    {
        none,
        ascending,
        descending,
    };

    // 글이 바뀌면 보조 기술이 저절로 읽는 자리(live region)인가다 (UIA LiveSetting).
    enum class access_live
    {
        // 바뀌어도 알리지 않는다.
        off,
        // 하던 말을 마친 뒤 읽는다 (상태 글).
        polite,
        // 하던 말을 끊고 곧바로 읽는다 (입력 거절 사유 같은 경고).
        assertive,
    };

    // 흘리는 창의 지금 자리다 (UIA Scroll 패턴). 자리는 백분율이고 100이 끝이다.
    //  - 픽셀이 아니라 백분율인 것이 요점이다. 내용이 계속 늘어나는 목록에서 "끝까지"는 어느 offset으로도 정확히
    //    말할 수 없다 — 그 사이에 내용이 늘면 그 offset은 끝이 아니다. 100은 늘어도 끝이다.
    struct access_scroll_state
    {
        // 그 축의 자리다 (0~100). 음수(`access_no_scroll`)면 그 축으로는 흘리지 않는다.
        float horizontal_percent { -1.0f };
        float vertical_percent { -1.0f };
        // 창이 내용의 몇 %를 보이는가 (0~100). 흘리지 않는 축은 100이다.
        float horizontal_view_size { 100.0f };
        float vertical_view_size { 100.0f };

        [[nodiscard]] bool operator==(const access_scroll_state&) const = default;
    };

    // 흘리지 않는 축의 자리이자 "이 축은 그대로 두라"는 목표다 (UIA `UIA_ScrollPatternNoScroll`과 같은 값).
    inline constexpr float access_no_scroll { -1.0f };

    // 순서를 바꿀 수 있는 항목(목록 행·탭)이 지금 옮길 수 있는 쪽이다. platform이 동작 이름을 고를 때 본다.
    struct access_move
    {
        // 가로로 늘어선 자리(탭)다. 거짓이면 위아래(목록 행)다.
        bool horizontal { false };
        // 앞(위·왼쪽)과 뒤(아래·오른쪽)로 옮길 자리가 있는가다.
        bool previous { false };
        bool next { false };

        [[nodiscard]] bool operator==(const access_move&) const = default;
    };

    // 요소 하나가 보조 기술에 내주는 정보다.
    // 요소가 `accessibility()`로 답하는 것은 역할에서 흘림 자리(`scroll`)까지다. 뒤의 공통 값(활성·도움말·live region)은 모든 요소에
    // 같은 규칙이라 `access_info_of`가 요소의 상태에서 채운다 — 요소마다 재정의하면 하나쯤 빠뜨린다.
    struct access_info
    {
        access_role role { access_role::none };
        std::u8string name {};
        std::optional<bool> checked {};
        // 일부만 켜진 체크다 (삼상 체크박스의 가운데 상태). 참이면 `checked`의 값과 무관하게 일부 상태로 읽힌다
        // (UIA ToggleState_Indeterminate). `checked`가 없는 요소에서는 뜻이 없다.
        bool mixed { false };
        std::optional<bool> selected {};
        std::optional<bool> expanded {};
        std::optional<access_range> range {};
        // 텍스트 칸의 글, 드롭다운의 현재 선택 같은 "지금 값"이다.
        std::u8string value {};
        // 암호 칸이다. 값은 화면처럼 가린 점이고, 보조 기술에 암호 칸으로 알린다 (UIA IsPassword).
        bool secret { false };
        // 선택 container(`access_selection_container`)가 여러 항목을 함께 고른다.
        //  - 켜진 container는 골라진 항목 모두를 내주고(UIA `GetSelection`), 비워 둘 수 있다 (`IsSelectionRequired`
        //    거짓). 그 항목의 더하기·빼기·고르기가 각각 `access_command::add_to_selection`·`remove_from_selection`·
        //    `select`로 요소에 온다 (`access_request::multiple_selection`이 참).
        //  - 항목에는 뜻이 없다. 항목은 지금처럼 `selected`만 답한다.
        bool multiple_selection { false };
        std::optional<access_orientation> orientation {};
        // 메뉴의 라디오 항목처럼 역할을 바꾸지 않고 선택 container를 알린다.
        bool selection_container { false };
        // 입력 칸의 값이 받아들여지지 않는다 (UIA IsDataValidForForm의 반대). 오류 글이 있으면 그것이 까닭이다.
        bool invalid { false };
        // 입력 칸 아래의 오류 글이다. 새로 생기거나 바뀌면 platform이 그 글을 읽게 알린다 (number-input-design.md).
        std::u8string error {};
        // 복합 입력의 바깥 노드는 오류를 조회할 수 있지만 알림은 실제 편집 칸 한 곳에서만 낸다.
        bool mirrors_error { false };
        // 이 요소를 고르는 키다 ("Alt+F", 메뉴 안 항목은 "N"). 비면 없다. UIA에서는 AccessKey 속성이다.
        std::u8string access_key {};
        // 흘리는 창의 자리다 (UIA Scroll). 있으면 `access_command::set_scroll_percent`를 받는다.
        std::optional<access_scroll_state> scroll {};
        // 한 자리씩 옮길 수 있는 항목이면 지금 옮길 수 있는 쪽이다. 있으면 `access_command::move_previous`·`move_next`를 받는다.
        std::optional<access_move> move {};
        // 실행을 받는가다 (UIA IsEnabled). `access_info_of`가 `ui_element::enabled()`로 채운다.
        //  - 비활성 단추도 이름과 까닭(`help`)을 지닌 채 tree에 남는다. 활성이 바뀌면 platform이 알린다.
        bool enabled { true };
        // 도움말이다 (UIA HelpText). 비어 있으면 `access_info_of`가 tooltip 글로 채운다.
        //  - 비활성 단추의 "왜 누를 수 없는가"를 싣는 자리다. 바뀌면 platform이 알린다.
        //  - 오류 글(`error`)이 있으면 platform은 그것을 먼저 읽는다 — 지금 들어야 하는 것이 그 글이다.
        std::u8string help {};
        // live region이다. `access_info_of`가 `ui_element::live_region()`으로 채우고, 정하지 않은 경고(`alert`)는
        // `assertive`다. 켜진 요소의 글(이름·값·도움말·오류)이나 그 안의 글이 바뀌면 platform이 읽게 알린다
        // (`access_change_kind::live_region`).
        access_live live { access_live::off };
        // 이 요소를 실행하는 단축키다 ("Ctrl+O"). 비면 없다. UIA에서는 AcceleratorKey 속성이다.
        //  - 접근 키(`access_key`)와 다르다. 저쪽은 메뉴 안에서 고르는 글자, 이쪽은 메뉴를 열지 않고도 실행하는 조합이다.
        //  - 비어 있고 키로 옮길 수 있는 항목(`move`와 `ui_element::key_reorder`)이면 Windows는 옮기는 키를 대신 알린다.
        std::u8string accelerator_key {};
        // 눌러서 정렬하는 머리글 칸의 지금 정렬이다. 없으면 정렬할 수 없는 칸이다.
        //  - 값이 있는 머리글 칸(`header_item`)은 실행(UIA Invoke)을 받는다 — 정렬을 청하는 누름이다.
        //  - platform은 방향을 상태 글(UIA ItemStatus)과 ARIA 정렬(`AriaProperties`의 `sort=`)로 알린다.
        std::optional<access_sort> sort {};
        // 제목(`access_role::heading`)의 수준이다 (1이 가장 바깥, 9까지). 다른 역할에서는 뜻이 없다.
        //  - platform은 `access_heading_level`로 읽는다. 범위 밖의 값은 거기서 다듬는다.
        int heading_level { 0 };
        // 글이 다른 요소의 글에 이미 들어 있다 (문단 안의 링크). 같은 글을 두 번 읽지 않도록, 바뀌거나 들고 나도 live region이
        // 알리지 않는다.
        bool mirrors_text { false };
        // id가 형제 가운데의 차례다 (문서의 블록). 앞에 하나가 끼면 뒤의 id가 저마다 앞 형제의 글을 물려받는다.
        //  - 스스로 live region인 요소에만 뜻이 있다. 이전 발행본의 같은 부모 아래에 있던 글이면 자리만 옮긴 것으로 보아
        //    알리지 않는다. 부모가 남아 있으면 사라진 것도 새로 읽을 글이 없어 알리지 않는다.
        bool positional_id { false };

        [[nodiscard]] bool operator==(const access_info&) const = default;
    };

    // 요소의 `accessibility()`에 공통 값(활성·도움말·live region)을 채운 정보다.
    // 접근 발행본(`make_access_snapshot`)과 platform의 읽기가 모두 이것으로 읽는다 — 한 값을 두 길로 읽으면 알림과
    // 질의의 답이 어긋난다.
    [[nodiscard]] access_info access_info_of(const ui_element& element);

    // 제목의 수준이다 (1~9). 제목이 아니면 0이다.
    // 수준을 적지 않았거나 범위 밖인 제목은 가까운 끝으로 다듬는다 — 제목이라고 말하고 수준이 없으면 화면 읽기의 제목
    // 이동에서 빠진다.
    [[nodiscard]] int access_heading_level(const access_info& info) noexcept;

    // 보조 기술이 시키는 실행이다.
    // 읽기(`access_info`)의 짝이고, 어휘가 platform을 모르는 것도 같다 —
    // UIA 패턴으로의 번역은 win32 계층의 표 하나다
    // (accessibility-action-design.md).
    enum class access_command
    {
        // 눌러라.
        invoke,
        // 켬/끔을 뒤집어라.
        toggle,
        // 골라라.
        select,
        // 펼쳐라 / 접어라.
        expand,
        collapse,
        // 값을 이것으로 하라.
        set_value,
        // 이 항목을 고른 것에 더하라 / 고른 것에서 빼라 (다중 선택 container의 항목).
        // 목표 상태를 나르는 절대 명령이다 — 이미 그 상태면 할 일이 없다. 기본 실행(클릭)이 없어 요소가
        // 답하지 않으면 할 수 없는 일이다 (`ui_element::set_access_handler`).
        add_to_selection,
        remove_from_selection,
        // 흘리는 창의 자리를 백분율로 하라 (`access_request::horizontal_percent`·`vertical_percent`, 100은 끝).
        // 목표 자리를 나르는 절대 명령이라 기본 실행(클릭)이 없다. 요소가 답해야 한다 (`scroll_area_config::scroll_to_percent`).
        set_scroll_percent,
        // 요소의 컨텍스트 메뉴를 열어라 (UIA `ShowContextMenu`).
        // 기본은 요소의 `right_click` 액션을 요소 가운데 좌표로 실행하는 것이다 — 키보드의 Shift+F10·메뉴 키와 같은 액션이다.
        // 그 액션이 없으면 할 수 없는 일이다. 클릭(`left_click`)으로 대신하지 않는다.
        show_context_menu,
        // 항목을 앞(위·왼쪽)이나 뒤(아래·오른쪽)로 한 자리 옮겨라 (`access_info::move`).
        // 옮길 쪽이 없으면 할 수 없는 일이고, 클릭으로 대신하지 않는다.
        move_previous,
        move_next,
    };

    struct access_request
    {
        access_command command { access_command::invoke };
        // `set_value`일 때의 목표 값이다. 그 밖의 명령에는 뜻이 없다.
        float value { 0.0f };
        // 선택 명령(`select`·`add_to_selection`·`remove_from_selection`)의 항목을 감싼 container가 여러 항목을
        // 함께 고른다 (`access_info::multiple_selection`). 부르는 쪽(provider)이 container에 물어 싣는다.
        //  - 참이면 `select`는 "이것 **하나만** 골라라"라 이미 골라져 있어도 요소에 간다 — 다른 항목이 함께
        //    골라져 있을 수 있고, 그것을 아는 것은 앱이다.
        bool multiple_selection { false };
        // `set_scroll_percent`의 목표 자리다 (0~100, 100은 끝). `access_no_scroll`이면 그 축은 그대로 둔다.
        float horizontal_percent { access_no_scroll };
        float vertical_percent { access_no_scroll };
        // 그 요소의 표면에서 지금 키보드 초점이 있는 요소다 (부르는 쪽이 아는 만큼). 기본 실행의 문맥
        // (`ui_action_context::focused`)으로 넘어간다 — 비어 있으면 모른다. 채우는 것은 Windows(UIA) provider뿐이다.
        ui_element_id focused {};

        [[nodiscard]] bool operator==(const access_request&) const = default;
    };

    // 그 실행이 이 요소에서 무슨 액션인가.
    //
    // 답의 규약은 `key_step_target::on_step`과 같다 — **없으면(nullopt) 이 자리에서
    // 할 수 없는 일이고, 빈 목록이면 내 것이지만 할 일이 없다**(이미 그 상태다).
    // 판정은 요소가 이미 내주는 `accessibility()`로 하므로 "무엇을 답했는가"와
    // "무엇을 할 수 있는가"가 어긋날 수 없다.
    //  - `select`·`expand`·`collapse`는 **방향을 본다.** 이 저장소의 실행은 전부
    //    클릭 하나라 뒤집기인데, UIA의 Expand는 "펼쳐진 상태로 만들라"이지
    //    "펼침을 뒤집으라"가 아니다.
    //  - `move_previous`·`move_next`는 목록 행과 탭이 발행본(그 element) 하나에 한 번만 낸다. 두 번째는 빈 목록이다 —
    //    앱이 새 tree를 싣기 전의 element는 옛 순서를 들고 있어, 다시 내면 앞의 옮김을 되돌린다
    //    (keyboard-reorder-design.md). 그래서 이 두 명령은 실행할 때만 묻는다. 할 수 있는지는 `access_info::move`가 답한다.
    //  - 표의 열 순서 값(`table_column_position`)에 다른 자리를 정하는 `set_value`도 같다. 지금 자리와 같은 값으로 묻는 것은
    //    빗장을 걸지 않는다. 플랫폼 다리가 값이 읽기 전용인지를 지금 값의 `set_value`로 묻기 때문이다.
    //  - **비활성은 보지 않는다.** `enabled()`는 info에 싣지 않고 부르는 쪽이 직접
    //    읽는 값이고(accessibility-design.md), 어느 낱말로 거절할지를 아는 것도
    //    그쪽이다 (accessibility-action-design.md).
    [[nodiscard]] std::optional<std::vector<input_action>> plan_access_request(const ui_element& element, const access_request& request);

    // 접근 tree의 자식이다.
    // `none`은 접히고 그 자식이 이 자리로 승격되며, 보이지 않는 가지는 통째로
    // 건너뛴다 — hit test와 같은 규칙이다. 보이지 않는 것은 읽을 자리도 아니다.
    //  - 요소만 보므로 가둠이 덮어 막은 것은 거르지 않는다. 지금 화면의 접근 tree를 걸을 때는
    //    `ui_tree::access_children_of`를 쓴다.
    [[nodiscard]] std::vector<const ui_element*> access_children(const ui_element& element);

    // 지금 사람의 손이 닿는 자리인가.
    // 보이지 않는 것은 읽을 자리도 실행할 자리도 아니고, 가둠(modal)이 서 있으면
    // 그 안이 자리다 — scrim이 포인터를 막고 가둠이 키보드를 막는 그 경계를
    // 보조 기술도 함께 지난다 (accessibility-action-design.md: "UIA로 할 수
    // 있는 일은 사람이 할 수 있는 일의 부분집합이다").
    //  - **가둠 밖이어도 포인터가 닿으면 자리다.** modal은 자기가 받은 자리만
    //    덮으므로 그 밖에 남는 캡션 단추는 사람이 그대로 누른다. 가둠만 보고
    //    거절하면 보조 기술만 창을 닫지 못해 규약이 거꾸로 선다. 창 전체를 덮는
    //    modal에서는 scrim이 좌표의 답이라 여전히 거절이다.
    //    묻는 술어는 **사람이 쓰는 그것**이다 (`ui_tree::hit_test`) — 좌표
    //    질의(`access_element_at`)는 역할이 있는 것에서 멈추므로 눌러도 통과하는
    //    이름표 하나에 답이 갈린다. 상자는 아홉 자리로 훑는다. 절반만 덮인
    //    단추는 사람이 드러난 쪽을 누르기 때문이다.
    //  - 접근 tree에 서야 한다 (`ui_tree::access_contains`) — 잎 아래의 자식, 조상만
    //    숨은 자식, modal이 덮어 막은 것은 여기서 걸러진다 (탐색이 거르는 것과 같은
    //    답이다). 이 술어는 **id로 곧장 묻는 길**의 몫이다 — 클라이언트가 쥔
    //    provider는 tree 재빌드를 넘어 살아남는다.
    //  - 잘려서 화면 밖에 있는 것은 막지 않는다. 스크롤로 밀려난 행은 키보드로
    //    닿을 수 있고, 닿으면 화면 안으로 들어온다 (focus-reveal-design.md).
    [[nodiscard]] bool access_reachable(const ui_tree& tree, const ui_element_id& id);

    // 보조 기술에 알릴 초점 자리다.
    // 접근 tree에 선 자리면 그 id 그대로다. 접근 잎 안에 있으면 가장 바깥 잎의 id, 그 잎도 노출되지 않으면 빈 id다.
    // 잎의 자식은 접근 tree에 없으므로 그 id를 초점으로 알리면 클라이언트가 부모·형제를 되물을 자리가 없다.
    [[nodiscard]] ui_element_id access_focus_target(const ui_tree& tree, const ui_element_id& id);

    // 그 id를 감싸는 가장 안쪽 접근 요소다.
    // 없으면(최상위거나 tree에 없으면) nullptr다 — 그 자리는 창(fragment root)이다.
    [[nodiscard]] const ui_element* access_parent(const ui_tree& tree, const ui_element_id& id);

    // 접근 tree에서 같은 부모 아래 앞(`forward`)·뒤 형제다.
    // 끝이거나 형제 줄에 서지 않는 자리(구조·숨은 가지·없는 id)면 nullptr다.
    // tree가 생성 때 지은 색인으로 답하므로 목록 길이와 무관하게 싸다 —
    // 형제마다 root에서 부모를 재귀 탐색하면 긴 목록의 UIA 순회가 형제 수의
    // 제곱이 된다.
    [[nodiscard]] const ui_element* access_sibling(const ui_tree& tree, const ui_element_id& id, bool forward);

    // 이 역할이 선택 항목들을 담는 container인가 (목록·탭 막대·라디오 묶음·계층·표).
    // SelectionItem(`selected`)의 짝인 Selection 패턴이 서는 자리다 — 항목의
    // container 질의(`access_selection_container_of`)와 패턴 광고가 같은 술어를
    // 쓴다 (accessibility-action-design.md의 `ISelectionProvider`).
    [[nodiscard]] bool access_selection_container(access_role role) noexcept;
    [[nodiscard]] bool access_selection_container(const access_info& info) noexcept;

    // 이 자리를 흘리는 창 안으로 **들일 수 있는가** (`ui_tree::scroll_container_of`).
    // 감싸는 창이 없으면 들일 자리도 없다.
    //  - **그 창의 막대는 그 창의 내용이 아니다.** 창이 자기 안에 세우는 손잡이라
    //    배치로는 창 안에 있지만, 자기를 자기 안으로 들이라는 명령은 없는 일이다.
    //  - 거르는 것은 **그 창이 세운** 막대뿐이다. 짧아서 스스로 창이 되지 못한
    //    안쪽 목록의 막대는 바깥 창이 들일 수 있는 자리라 그대로 대상이다 —
    //    역할만 보고 막대를 통째로 거르면 그 자리를 함께 잃는다.
    // ScrollItem을 내걸 때와 실행할 때가 같은 술어를 쓴다
    // (accessibility-action-design.md).
    [[nodiscard]] bool access_scroll_item(const ui_tree& tree, const ui_element_id& id);

    // 그 id를 감싸는 가장 안쪽 **선택 container**다. 없으면 nullptr다 —
    // 홀로 선 라디오(`check_element`)처럼 묶음 밖의 선택 항목이 그렇다.
    // 감싸는 접근 요소가 container가 아니면(패턴 없는 부모를 container로 내주면
    // 계약이 깨진다) 더 바깥으로 걸어 올라간다.
    [[nodiscard]] const ui_element* access_selection_container_of(const ui_tree& tree, const ui_element_id& id);

    // container의 접근 자식 중 지금 골라진 항목들이다 (발행 순서 그대로).
    // 단일 선택 container는 0개 또는 1개이고, 다중 선택 container(`access_info::multiple_selection`)는 골라진 것
    // 모두다.
    [[nodiscard]] std::vector<const ui_element*> access_selected_items(const ui_element& container);

    // 그 항목을 감싼 선택 container가 여러 항목을 함께 고르는가다. container가 없으면 거짓이다.
    [[nodiscard]] bool access_multiple_selection(const ui_tree& tree, const ui_element_id& id);

    // 모델 안 항목의 자리다 (보조 기술의 "몇 개 중 몇 번째"와 깊이).
    struct access_item_position
    {
        // 같은 부모 아래 형제 중 몇 번째인가 (1부터).
        std::size_t position { 0 };
        // 그 형제의 수다.
        std::size_t size { 0 };
        // 계층의 깊이다 (뿌리 줄이 0).
        int depth { 0 };

        [[nodiscard]] bool operator==(const access_item_position&) const = default;
    };

    // 화면 밖 항목까지 답하는 선택 container의 모델이다 (가상 목록·표 본문).
    //
    // tree에는 창에 걸치는 행만 선다. 그런데 보조 기술의 항목 찾기(ItemContainer)·선택 읽기·"n개 중 m번째"는
    // 모델 전체를 봐야 옳다 — 지어진 행만 보면 고른 것 셋 중 창 밖의 둘이 빠지고, 찾기는 스크롤 자리에 따라 답이
    // 갈린다. 그래서 행을 짓지 않고 모델에서 답하는 창구가 이것이다 (`ui_element::access_items`).
    //  - **항목의 id는 행이 지어지면 서는 id와 같다.** 보조 기술이 쥔 자리표가 행이 지어진 뒤에도 같은 요소로
    //    이어진다 (UIA RuntimeId가 id에서 난다).
    //  - 행 하나에 대한 질문(이름·상태·실행)은 `access_item_probe`가 지은 행에 그대로 묻는다. 지어진 행과 같은
    //    코드가 답하므로 둘의 답이 어긋날 수 없다.
    //  - 게시된 tree의 element가 구현하므로 모든 메서드는 const이고 tree를 바꾸지 않는다.
    class access_item_model
    {
    public:
        access_item_model() = default;
        access_item_model(const access_item_model&) = delete;
        access_item_model(access_item_model&&) = delete;
        access_item_model& operator=(const access_item_model&) = delete;
        access_item_model& operator=(access_item_model&&) = delete;
        virtual ~access_item_model() = default;

        // 모델의 항목 수다.
        [[nodiscard]] virtual std::size_t access_item_count() const noexcept = 0;
        // `index`번 항목의 id다. 범위 밖이면 빈 id다.
        [[nodiscard]] virtual ui_element_id access_item_id(std::size_t index) const = 0;
        // 그 id가 모델의 몇 번째인가. 이 모델의 항목이 아니면 nullopt다.
        [[nodiscard]] virtual std::optional<std::size_t> access_item_index(const ui_element_id& id) const = 0;
        // `index`번 항목의 이름이다 (이름 찾기가 항목마다 행을 짓지 않게 따로 둔다).
        [[nodiscard]] virtual std::u8string_view access_item_name(std::size_t index) const = 0;
        // 지금 골라진 항목들이다 (모델 순서). 개수에 한계가 없다.
        [[nodiscard]] virtual std::vector<std::size_t> access_selected_indices() const = 0;
        // `index`번 항목의 형제 자리와 깊이다.
        [[nodiscard]] virtual access_item_position access_item_position_of(std::size_t index) const = 0;
        // `index`번 항목의 행을 tree 밖에 따로 짓는다. 부르는 쪽이 묻는 동안만 쥔다.
        //  - 앱의 행 내용(`build_row`)은 짓지 않는다. 게시된 뒤에 앱 함수를 부르지 않는다는 약속을 지키고, 행 하나의
        //    이름·상태·실행은 내용 없이도 행이 답한다.
        //  - 범위 밖이면 nullptr다.
        [[nodiscard]] virtual std::unique_ptr<ui_element> access_item_probe(std::size_t index) const = 0;
        // `index`번 항목을 짓게 하는 메시지다 (창 안으로 흘리기 — UIA Realize·ScrollIntoView).
        //  - 이미 창 안이면 빈 목록이다. 흘릴 길이 없으면 nullopt다.
        //  - 메시지가 앱에 가 다음 frame의 tree에 그 행이 선다. 쓰기는 비동기다.
        [[nodiscard]] virtual std::optional<std::vector<input_action>> access_realize(std::size_t index) const = 0;
    };

    // 그 id를 항목으로 가진 모델 container다 (`access_selection_container_of`가 `access_items`를 낼 때).
    // 없으면 nullptr다 — 모델이 없는 container의 항목은 tree가 전부라 모델이 따로 답할 것이 없다.
    [[nodiscard]] const ui_element* access_item_container_of(const ui_tree& tree, const ui_element_id& id);

    // container의 골라진 항목 id다 (모델 순서).
    // 모델 container면 모델이 답한다 — 창 밖의 고른 항목까지 한계 없이 담긴다. 아니면 `access_selected_items`다.
    [[nodiscard]] std::vector<ui_element_id> access_selected_ids(const ui_element& container);

    // 접근 tree의 발행본 하나를 편 것이다 — 접기(none)와 숨김, modal의 가림을 지난 요소들이
    // 게시 순서(pre-order)로 늘어선다. tree는 frame마다 통째로 새로 지어지므로,
    // "무엇이 바뀌었는가"는 이전 발행본의 사본과 견줘야만 알 수 있다 —
    // 값·상태·구조 변경 알림의 재료다.
    struct access_snapshot_entry
    {
        ui_element_id id {};
        // 감싸는 접근 요소다. 빈 id면 표면 root 바로 아래다.
        ui_element_id parent {};
        access_info info {};

        [[nodiscard]] bool operator==(const access_snapshot_entry&) const = default;
    };

    struct access_snapshot
    {
        std::vector<access_snapshot_entry> entries {};

        [[nodiscard]] bool operator==(const access_snapshot&) const = default;
    };

    [[nodiscard]] access_snapshot make_access_snapshot(const ui_tree& tree);

    // 두 발행본 사이에서 보조 기술에 알릴 변화 하나다.
    enum class access_change_kind
    {
        // 같은 요소의 정보(이름·값·켬끔·펼침·범위 값)가 바뀌었다.
        property,
        // 이 항목이 골라졌다 — 단일 선택 container에서는 새로 골라진 항목이다 (풀린 쪽은 이 알림이 말한다).
        // 다중 선택 container에서는 이 항목 **하나만** 골라진 상태가 됐다 (UIA ElementSelected의 뜻).
        selected,
        // 이 요소(빈 id면 표면 root)의 접근 자식 구성이 바뀌었다.
        structure,
        // 다중 선택 container의 이 항목이 고른 것에 더해졌다 / 빠졌다. 단일 선택에서는 새로 골라진 항목 없이
        // 풀린 항목이 removed_from_selection이다.
        added_to_selection,
        removed_from_selection,
        // 이 다중 선택 container의 선택이 한꺼번에 많이 바뀌었다 (`access_selection_burst`보다 많이).
        // 항목마다 알리지 않고 다시 읽으라고 한다 (UIA Selection_Invalidated).
        selection_invalidated,
        // 이 live region(`access_info::live`)의 글이 바뀌었다 — 지금 다시 읽으라 (UIA LiveRegionChanged).
        //  - 자기 글(이름·값·도움말·오류)이 바뀌었거나, 글을 가진 채 새로 나타났거나, 안쪽 요소의 글이 바뀌거나 들고 났다.
        //  - live region 하나에 한 frame에 하나다. 안쪽이 여럿 바뀌어도 가장 안쪽 live region이 한 번 알린다.
        //  - `access_info::mirrors_text`인 요소와, 자리만 옮긴 `positional_id` 요소는 알리지 않는다.
        live_region,
    };

    // 다중 선택 container 하나의 선택 변화를 항목마다 알리는 한계다. 넘으면 `selection_invalidated` 하나다.
    // UIA가 권하는 값(MaxSelectionChanges)과 같다.
    inline constexpr std::size_t access_selection_burst { 20 };

    struct access_change
    {
        access_change_kind kind { access_change_kind::property };
        // property·selected는 그 요소, structure는 부모다 (빈 id면 표면 root).
        ui_element_id id {};
        // property일 때의 이전·현재 정보다. 어느 낱말(UIA property)로 알릴지는
        // platform 계층이 이 짝을 견줘 정한다 — 어휘는 platform을 모른다.
        access_info previous {};
        access_info current {};

        [[nodiscard]] bool operator==(const access_change&) const = default;
    };

    // 이전/현재 접근 발행본을 견줘 알릴 변화를 편다.
    // 순서는 property·selected(현재 발행본의 게시 순서) 뒤에 풀린 단일 선택, 다중 선택(container 차례), structure,
    // 마지막에 live region이다 — 클라이언트가 바뀐 구조를 다시 읽은 뒤에 그 글을 읽는다.
    //  - 단일 선택은 새로 골라진 항목의 `selected` 하나로 말한다. 선택 container에 새로 골라진 항목이 없이
    //    풀리기만 하면 풀린 항목의 `removed_from_selection`이다. container 밖의 항목은 풀림을 따로 알리지 않는다.
    //  - 다중 선택 container의 항목은 골라짐이 바뀐 것을 container마다 모은다. 바뀐 것이 `access_selection_burst`
    //    보다 많으면 container의 `selection_invalidated` 하나, 지금 골라진 것이 바뀐 항목 하나뿐이고 그것이
    //    새로 골라졌으면 그 항목의 `selected` 하나, 그 밖에는 항목마다 `added_to_selection`·`removed_from_selection`
    //    이다. 두 발행본 모두에 있는 항목만 본다 — 들고 나는 항목은 structure가 말한다.
    //  - 역할(role)이 바뀐 요소는 다른 요소가 된 것이다 — property가 아니라
    //    부모의 structure 변화로 접는다.
    //  - 새로 나타나거나 사라진 요소도 부모의 structure 변화 하나로 접는다.
    //    사라진 부모 자신의 기록은 내지 않는다 — 그 조상의 변화가 이미 말한다.
    [[nodiscard]] std::vector<access_change> diff_access_snapshots(const access_snapshot& previous, const access_snapshot& current);

    // 좌표를 덮는 가장 위의 접근 요소다.
    // `hit_test`와 달리 읽기 전용 요소(라벨·진행률)도 맞힌다 — 그쪽의 술어
    // (`interactive() || hit_opaque()`)로는 읽을 것이 빠진다.
    // hit를 흡수하는 자리(scrim)에 가리면 아무것도 아니다 (nullptr).
    [[nodiscard]] const ui_element* access_element_at(const ui_tree& tree, float x, float y);

    // 이 tree에서 보조 기술에 알릴 초점이다. `interaction`은 그 표면으로 거른 발행본이다 (`interaction_for_surface`).
    //  - 열린 메뉴에 키보드 강조(`menu_highlight`)가 있으면 그 항목이다. 메뉴 항목은 초점을 받지 않고 방향키는 논리
    //    초점을 옮기지 않으므로, 강조를 알리지 않으면 메뉴를 고르는 동안 보조 기술이 아무것도 듣지 못한다.
    //  - 강조가 이 tree에 없고 메뉴 막대가 키보드로 섰으면 그 막대 항목이다.
    //  - 그 밖에는 논리 초점이다.
    //  - 어느 것이든 접근 tree에 선 자리로 옮겨 답한다 (`access_focus_target`). 알릴 것이 없으면 빈 id다.
    //  - 알릴 자리만 정한다. 논리 초점은 그대로라 키와 글은 여전히 초점 자리로 간다.
    [[nodiscard]] ui_element_id access_announced_focus(const ui_tree& tree, const interaction_snapshot& interaction);
}

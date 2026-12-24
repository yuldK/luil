#pragma once

#include "luil/ui/ui_element.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace luil {
    // 초점이 든 묶음이다.
    // 묶음 안이 아니면 `axis`가 `none`이고 `members`가 비어 있다.
    struct focus_group_scope
    {
        focus_axis axis { focus_axis::none };
        // 그리기 순서의 항목들이다 (안에 든 다른 묶음은 자리 하나로 접힌다).
        std::vector<ui_element_id> members {};
    };

    // 끌기 표시를 무엇까지 그릴지 고른다.
    // custom_visual은 ghost만 누른다 — 수락 대상의 강조는 밖에서 온 끌기에도 선다
    // (os-dragdrop-design.md).
    struct drag_overlay_plan
    {
        bool highlight_target { false };
        bool ghost { false };
    };

    // 표시 판정은 canvas와 독립적인 `plan_drag_overlay()`가 계산한다.
    // 렌더러와 테스트가 같은 payload 규칙을 사용하도록 그리기 단계와 분리한다.
    [[nodiscard]] drag_overlay_plan plan_drag_overlay(const drag_payload& payload) noexcept;

    // 기본 ghost에 쓰는 글이다.
    // `text`는 `label` → `dragged_owner` → `dragged_owners`의 첫 키 순서로 고른 이름이고, `more`는 그 밖에 함께
    // 끌리는 항목 수다 (ghost가 `+N`으로 보인다 — 말이 아니라 수라 어느 언어의 앱에도 맞는다).
    struct drag_ghost_label
    {
        std::u8string_view text {};
        std::size_t more { 0 };
    };

    [[nodiscard]] drag_ghost_label drag_ghost_label_of(const drag_payload& payload) noexcept;

    // 포인터가 이 앱의 창 밖에 있는 동안 화면 위를 따라오는 끌기 그림의 크기다 (논리 픽셀).
    // 플랫폼이 이 크기의 투명 창을 띄우고 아래 함수로 채운다 (multi-window-design.md).
    inline constexpr float detached_drag_ghost_width { 160.0f };
    inline constexpr float detached_drag_ghost_height { 28.0f };

    // 창 밖 끌기 그림을 (0,0)부터 그린다 — 창 안의 ghost와 같은 상자에 "새 창" 글리프를 얹은 것이다.
    //  - 그리기 문맥의 배율로 위 크기를 곱한 자리를 채운다. 바깥은 그리지 않으므로 투명하게 남는다.
    //  - `custom_visual`인 끌기(출발 쪽이 자기 그림을 그린다)에는 플랫폼이 이 창을 띄우지 않는다.
    void draw_detached_drag_ghost(draw_context& context, const drag_payload& payload);

    // tooltip 상자가 놓인 자리다 (`ui_tree::place_tooltip`).
    struct tooltip_placement
    {
        rect_f anchor {};
        rect_f box {};
        rect_f content {};
        // 원래 요소와 상자를 잇는 좁은 띠다. 이 틈을 건너는 동안에는 닫지 않는다.
        rect_f bridge {};
    };

    // 배치가 끝난 element tree다.
    // 게시 후 불변이며 UI thread(그리기), input thread(hit test),
    // UI thread의 동기 조회(caption NC 클릭)가 공유한다.
    class ui_tree
    {
    public:
        // `style`은 이 tree를 배치한 앱 스타일이다 (`style()`). 손으로 배치한 tree는 뿌리의 `arrange_context::style`에
        // 준 것과 같은 값을 싣는다. 비우면 싣지 않는다.
        //  - `scale`과 `metrics`는 배치에 쓴 배율과 치수다. 최소 누름 자리(`hit_test`)만 쓰고 담아 두지 않는다.
        //  - 배율을 주지 않으면(0) 뿌리가 `root_element`일 때 그 배치의 것, 아니면 1이다. 치수는 `metrics`, `style`,
        //    `root_element`의 배치, 내장 스타일 차례로 먼저 있는 것이다.
        explicit ui_tree(std::unique_ptr<ui_element> root, std::shared_ptr<const ui_style> style = {}, float scale = 0.0f, const ui_metrics* metrics = nullptr);
        ui_tree(ui_tree&&) noexcept = default;
        ui_tree& operator=(ui_tree&&) noexcept = default;
        ui_tree(const ui_tree&) = delete;
        ui_tree& operator=(const ui_tree&) = delete;
        ~ui_tree() = default;

        // root element다. 빈 tree(null root)면 nullptr다 — 생성자가 null을
        // 허용하므로 다른 질의(find·hit_test)와 같은 규칙으로 답한다.
        [[nodiscard]] const ui_element* root() const noexcept;
        // 이 tree를 배치한 앱 스타일이다. 싣지 않았으면 빈 포인터다.
        //  - host는 이 tree를 이 스타일의 팔레트와 치수로 그린다. 비었으면 `ui_frame::style`, 그것도 비었으면 내장
        //    스타일이다 (theme-preset-design.md의 "스타일이 닿는 길").
        [[nodiscard]] const std::shared_ptr<const ui_style>& style() const noexcept;
        // 좌표에서 누름을 받을 element다. 없으면 nullptr다.
        //  - 그려진 자리로 하는 판정(`ui_element::hit_test`)이 먼저다. 맞은 것이 있으면 이웃의 넓힌 자리에 빼앗기지 않는다.
        //  - 아무것도 맞지 않았거나 작은 요소의 조상(행, 입력 칸)만 맞았으면, 최소 누름 자리까지 넓힌 자리에 좌표가 든
        //    요소 중 그려진 자리가 가장 가까운 것이다. 거리가 같으면 위에 그려진 쪽이다
        //    (theme-preset-design.md의 "최소 누름 자리").
        //  - 꺼진 요소의 그려진 자리에서는 이웃을 넓히지 않는다. 그 자리에서 맞은 것이 꺼진 요소보다 위에 그려졌으면
        //    (대화 상자, 불투명 판) 꺼진 요소는 가려진 것이라 없는 것으로 본다.
        [[nodiscard]] const ui_element* hit_test(float x, float y) const;
        // 좌표에서 tooltip을 보일, 누름을 통과시키는 요소다 (`ui_element::set_tooltip_passthrough`). 없으면 nullptr다.
        //  - hit test와 같은 순서(위에 그려진 것 먼저, 자르는 컨테이너 밖은 보지 않는다)로 훑어, 그 칸보다 위에서 누름을
        //    받는 것(또는 흡수하는 것)이 먼저 걸리면 없다.
        [[nodiscard]] const ui_element* tooltip_passthrough_at(float x, float y) const;
        // 커스텀 tooltip의 상자 자리다. 그리기·hit test·커서가 모두 이 답을 쓴다.
        //  - `pointer`(`interaction_snapshot::hover_point`)가 있으면 그 커서 그림 아래에, 없으면 대상의 보이는 영역 아래에 놓는다.
        [[nodiscard]] std::optional<tooltip_placement> place_tooltip(const ui_element_id& owner, float scale, const std::optional<point_f>& pointer = std::nullopt) const;
        [[nodiscard]] const ui_element* hit_tooltip(const ui_element_id& owner, const tooltip_placement& placement, float scale, float x, float y, float scroll_offset = 0.0f) const;
        // 좌표에서 payload를 수락하는 가장 위의 drop 대상을 찾는다.
        // 일반 hit test와 달리 drop 대상이 아닌 element(예: 끌 수 있는 항목 위의 버튼)를 건너뛰고,
        // hit test와 같은 규칙으로 잘려 보이지 않는 자리는 대상이 아니다.
        // `hit_opaque` element(modal scrim·메뉴·토스트)가 가린 아래는 찾지 않는다.
        [[nodiscard]] const ui_element* find_drop_target(float x, float y, const drag_payload& payload) const;
        // 불투명 요소가 위에서 가리면 target 없이 blocked를 돌려준다.
        [[nodiscard]] drop_hit_result drop_hit_test(float x, float y, const drag_payload& payload) const;
        // id로 찾는다 (해시 색인이라 크기와 무관하게 싸다).
        // 같은 id가 여럿이면 그리기 순서의 첫 element가 임자다 — 중복은
        // 앱 버그이므로 duplicate_ids로 드러난다.
        [[nodiscard]] const ui_element* find(const ui_element_id& id) const noexcept;
        // 색인 중 발견한 중복 id다 (그리기 순서, 중복된 뒤쪽 것만).
        // 비어 있어야 정상이다. find·hover·초점이 전부 id로 상태를 이으므로
        // 중복은 조용한 오동작(첫 것이 늘 이김)이 된다 — test가 이 값을 확인한다.
        [[nodiscard]] const std::vector<ui_element_id>& duplicate_ids() const noexcept;
        // 색인 중 발견한, **배치되지 않은 보이는 element**들이다 (그리기 순서).
        // 비어 있어야 정상이다. 배치 사슬은 어디서든 끊길 수 있고 끊긴 element는
        // bounds가 0이라 그려지지도 맞지도 않아 화면에서 조용히 사라진다 —
        // 중복 id와 같은 종류의 조용한 오동작이라 같은 방법으로 드러낸다
        // (tree-arrange-design.md).
        //  - 보이지 않는 element는 세지 않는다. 그리지도 맞지도 않으므로 배치할
        //    이유가 없다 (넘치지 않는 탭 막대의 넘침 버튼이 그렇다).
        [[nodiscard]] const std::vector<ui_element_id>& unarranged() const noexcept;
        // element가 조상의 잘라내기를 거치고 남는 화면 영역이다.
        // tree에 없거나 완전히 잘렸으면 nullopt다.
        // drag 오버레이가 잘린 부분에 강조를 그리지 않을 때 쓴다.
        [[nodiscard]] std::optional<rect_f> visible_bounds(const ui_element& target) const;
        // (x, y)에 제목 표시줄 안의 client 자리(`ui_element::caption_client`)가 보이는가.
        // 창의 비클라이언트 판정이 끌기 띠로 계산한 자리에서 묻는다 (caption-button-design.md).
        //  - 숨긴 조상 아래는 없는 것이고, 자르는 조상이 있으면 그 안으로 자른 자리만 본다.
        //  - hit test와 달리 비활성 element도 센다. 눌러도 아무 일이 없는 칸을 잡고 창이 딸려 가면 안 된다.
        [[nodiscard]] bool caption_client_at(float x, float y) const;
        // (x, y)에서 커서를 감출 때까지 멈춰 있어야 하는 시간이다 (`ui_element::set_cursor_idle_hide`). 0이면 감추지 않는다.
        //  - 정책을 단 element의 보이는 자리 안이고, 그 자리의 hit가 그 element이거나 그 자손일 때만이다.
        //    위를 덮은 도구 막대·대화 상자는 그쪽의 자리다.
        //  - 여럿이 겹치면 가장 안쪽(나중에 담은) 것이 정한다.
        [[nodiscard]] std::chrono::milliseconds cursor_idle_hide_at(float x, float y) const;
        // (x, y)를 보이는 자리 안에 둔 hover 영역 element들이다 (`ui_element::set_hover_region`, 그리기 순서).
        //  - hit test가 아니라 자리다. 위를 덮은 element가 hit를 받아도 영역 안이다.
        [[nodiscard]] std::vector<const ui_element*> hover_regions_at(float x, float y) const;
        // 그 자리에서 그릴 포인터 모양이다.
        // 잡고 끄는 중이면 포인터가 어디에 있든 잡은 element가 정하고,
        // 아니면 좌표 아래 element가 정한다.
        // 정한 것이 없으면 `inherit`이라 창의 기본 모양을 쓴다.
        [[nodiscard]] ui_cursor cursor_at(float x, float y, const interaction_snapshot& interaction) const;
        // 그리기 순서(pre-order)대로 해당 종류의 id를 모은다.
        // 키보드 탐색이 쓴다.
        [[nodiscard]] std::vector<ui_element_id> ids_of_kind(ui_element_kind kind) const;
        // 초점을 받을 수 있는 element의 id를 그리기 순서로 모은다.
        // Tab이 이 목록을 앞으로, Shift+Tab이 뒤로 돈다
        // (keyboard-focus-design.md).
        //  - **화면에 보이는 순서가 곧 도는 순서다.** 따로 매기는 번호를 두면
        //    배치와 순서가 두 곳에 살고 반드시 어긋난다.
        //  - 보이지 않는 가지는 통째로 건너뛴다 (hit test와 같은 규칙).
        //  - **묶음은 자리 하나로 접힌다.** 탭 막대·라디오 묶음처럼 항목이 줄선
        //    것은 Tab에서 한 자리이고 그 안은 화살표가 돈다
        //    (focus-group-design.md).
        [[nodiscard]] std::vector<ui_element_id> focus_order() const;
        // 이 자리를 감싸는 가장 안쪽 묶음이다.
        // 화살표가 그 안을 돌 때 쓴다 — 방향은 묶음이 정하고 순서는 자식 순서다.
        [[nodiscard]] focus_group_scope focus_group_of(const ui_element_id& id) const;
        // 이 자리를 Tab 순서에서 대신하는 자리다 (`focus_order`가 접은 것과 같은 규칙, menu-focus-fixes-design.md).
        //  - 묶음 안이면 그 자리를 접은 가장 바깥 묶음의 대표다. 묶음 밖이면 자리일 때 자신이고, 자리가 아니면 nullopt다.
        //  - 가둠이 있으면 가둠 안의 묶음만 센다. 가둠 자신은 접히지 않고, 가둠 밖의 자리는 nullopt다 (`focus_order`와 같다).
        //  - 보이지 않거나 tree에 없으면 nullopt다.
        //  - Tab이 묶음의 대표가 아닌 구성원(분할 버튼의 화살표, 고르지 않은 칸)에서 다음 자리로 가는 데 쓴다.
        [[nodiscard]] std::optional<ui_element_id> focus_stop_of(const ui_element_id& id) const;
        // 초점을 가두는 element다 (없으면 nullptr).
        // modal dialog가 떠 있으면 Tab이 그 안만 돈다
        // (modal-dialog-design.md).
        //  - 여럿이면 **그리기 순서의 마지막**이 임자다. 나중에 그린 것이 위에
        //    있고, 겹친 dialog 중 위의 것이 키보드를 갖는다. 중첩(가둠 안의
        //    가둠)도 pre-order에서 뒤에 오므로 같은 규칙으로 풀린다.
        //  - 보이지 않는 가지의 가둠은 없는 것이다 (hit test와 같은 규칙).
        [[nodiscard]] const ui_element* focus_trap() const noexcept;
        // 가둠이 서면 초점이 설 자리다 (없으면 nullopt).
        // 가두는 것이 없거나 **가둠이 이름 짓지 않았으면 nullopt다** — 빈 이름이
        // "자동 초점이 없다"라, 자동 초점을 켜는 것은 언제나 앱의 뜻이다.
        //  - 이름 지은 자리가 지금 초점을 받을 수 없으면 묶음과 같은 규칙으로
        //    **가둠 안 첫 자리로 물러선다** (focus-entry-design.md).
        [[nodiscard]] std::optional<ui_element_id> focus_trap_entry() const;
        // 그 id가 가둠 안에 있는가.
        // 가둠이 없으면 언제나 참이다 — "가두는 것이 없으면 어디든 안이다".
        [[nodiscard]] bool within_focus_trap(const ui_element_id& id) const;
        // F6 순환이 옮겨 갈 자리다 (없으면 nullopt, focus-region-design.md).
        //  - 영역은 `focus_region`이 참인 보이는 element이고 순서는 tree 순서(pre-order)다.
        //  - 가둠이 있으면 가둠 안(가둠 자신 포함)의 영역만 센다. 밖의 영역으로는 나가지 않는다.
        //  - 초점이 든 영역은 그것을 담은 **가장 안쪽** 영역이다. 앞으로면 다음, 뒤로면 앞 영역이며 끝에서 돈다.
        //    초점이 어느 영역에도 없으면 앞으로는 첫 영역, 뒤로는 마지막 영역이다.
        //  - 서는 자리는 영역의 `focus_entry`가 지금 자리면 그것, 아니면 첫 Tab 자리다. 자리가 없는 영역은 건너뛴다.
        [[nodiscard]] std::optional<ui_element_id> next_focus_region(const ui_element_id& focused, bool forward) const;
        // root부터 그 id까지의 경로가 전부 보이는가 (대상 자신의 표시도 포함).
        // 색인(lookup_)은 보이지 않는 가지도 담으므로 find로는 답할 수 없는
        // 질문이다 — 조상만 숨은 자식이 여기서 걸러진다 (hit test와 같은 규칙).
        // 접근 색인이 보이는 경로 위의 것만 담으므로 답은 색인에서 O(1)이다.
        [[nodiscard]] bool visibly_contains(const ui_element_id& id) const;
        // 접근 tree에 실제로 선 자리인가. 화면에 보여도 구조 요소와 접근 잎의 자손, 가둠이 덮어 막은 것은 빠진다.
        //  - "덮어 막았다"는 보이는 어느 가둠(`focus_trap`) 안의 `hit_opaque` 자리 하나가 보이는 자리를 통째로 품고,
        //    그 요소가 그 가둠보다 먼저 그려졌다는 뜻이다. 포인터까지 막는 가둠(modal dialog)의 뒤가 그것이다. 초점만
        //    가두는 것(표의 칸 편집기)은 아무것도 빼지 않는다. 덮이지 않은 창 제목 줄의 단추와 위에 그린 toast·메뉴는 남는다.
        //    창(root의 자리) 밖으로 넘친 부분은 보이는 자리가 아니라 견주지 않는다 (accessibility-design.md의 "modal 뒤의 내용").
        //  - 빠진 것도 `visibly_contains`에는 남는다. 아래의 접근 탐색(`access_top_level`·`access_children_of`·
        //    `access_parent_of`·`access_sibling_of`)은 모두 이 답을 따른다.
        [[nodiscard]] bool access_contains(const ui_element_id& id) const;
        // 최상위 접근 요소들이다 (생성 때 한 번 지은 색인).
        // root가 구조(`none`)면 접혀 그 자식들이고, 접근 요소면 root 하나다 —
        // 접근 tree의 통상 규칙 그대로다. 빈 tree(null root)면 비어 있다.
        [[nodiscard]] const std::vector<const ui_element*>& access_top_level() const noexcept;
        // 이 요소의 접근 자식들이다 (색인 답, 발행 순서).
        // 형제 줄 그 자체이므로 `access_sibling_of`와 **반드시 같은 줄이다** —
        // 탐색의 네 방향이 한 줄을 읽어야 앞뒤로 훑은 답이 같다. 숨은 가지 위나
        // 자식이 없는 요소면 빈 줄이다.
        //  - 요소를 들고 묻는 `access_children`와 갈리는 자리가 둘 있다. 줄에는
        //    **id의 임자만** 서고 (같은 id가 둘 서면 뒤의 것은 접힌다), 가둠이 덮어
        //    막은 것은 서지 않는다. 요소만 보는 그쪽은 tree 전체의 임자도 가둠도 알 수 없다.
        [[nodiscard]] const std::vector<const ui_element*>& access_children_of(const ui_element& element) const;
        // 그 id를 감싸는 가장 안쪽 접근 요소다 (색인 답).
        // 없으면(최상위거나, 숨은 가지 위거나, tree에 없으면) nullptr다.
        [[nodiscard]] const ui_element* access_parent_of(const ui_element_id& id) const;
        // 접근 tree에서 같은 부모 아래 앞(`forward`)·뒤 형제다 (색인 답).
        // 끝이거나 형제 줄에 서지 않는 자리(구조·숨은 가지·없는 id)면 nullptr다.
        // 색인이 자리(부모·위치)를 들고 있어 목록 길이와 무관하게 싸다 —
        // 형제마다 root에서 부모를 재귀 탐색하면 긴 목록의 UIA 순회가
        // 형제 수의 제곱이 된다.
        [[nodiscard]] const ui_element* access_sibling_of(const ui_element_id& id, bool forward) const;
        // 이 요소를 감싸는 가장 안쪽 **흘리는 창**이다 (색인 답, 없으면 nullptr).
        // 보조 기술의 "이 자리를 화면에 들여라"가 설 자리가 있는지를 묻는다
        // (`route_reveal`이 실제로 얼마나 흘릴지 답한다).
        //  - 색인이 지을 때 적어 둔 값이라 O(1)이다. 형제마다 root에서 거슬러
        //    오르면 긴 목록의 UIA 순회가 제곱이 된다 (`access_sibling_of`와 같은
        //    이유다).
        [[nodiscard]] const ui_element* scroll_container_of(const ui_element_id& id) const;
        // 초점이 받지 못한 Enter가 갈 자리다 (없으면 nullptr).
        //  - 여럿이면 **그리기 순서의 마지막**이 임자다 (가둠과 같은 규칙).
        //  - **가둠이 서 있으면 그 안에 있어야 한다.** 밖의 기본 버튼은 없는
        //    것이다 — 초점을 거두는 규칙과 같은 문장이다
        //    (enter-default-design.md).
        //  - 보이지 않는 가지의 것은 없는 것이다 (hit test와 같은 규칙).
        [[nodiscard]] const ui_element* default_button() const noexcept;
        // `id`가 `ancestor`이거나 그 자손인지다.
        // 어느 element가 **자기 안에 둔 부품**을 누른 것인지를 묻는 자리다
        // (텍스트 칸 안의 지우기 버튼). 가둠 판정과 같은 걸음을 쓴다.
        [[nodiscard]] bool within(const ui_element_id& ancestor, const ui_element_id& id) const;
        // 그 id의 element부터 root까지다 (자신이 맨 앞, root가 맨 뒤).
        // 소비하지 않은 키가 위로 흐르는 길이다 (`key_handler`, key-propagation-design.md).
        //  - 보이지 않는 가지 위거나 tree에 없으면 비어 있다 — 초점이 설 수 없는 자리다.
        //  - 같은 id가 여럿이면 그리기 순서의 첫 것이 임자다 (`find`와 같은 규칙).
        //  - 부모를 담아 두지 않으므로 root에서 내려가며 찾는다. 키 하나에 한 번이라 색인을 두지 않는다.
        [[nodiscard]] std::vector<const ui_element*> ancestry_of(const ui_element_id& id) const;
        // tree 전체에서 가장 이른 "다음 update 시각"이다.
        // element들의 답에 tree가 직접 그리는 tooltip(지연 경과)의 몫을 더한다.
        // nullopt면 시간이 흘러도 그대로라 platform이 timer를 걸지 않는다.
        [[nodiscard]] std::optional<std::chrono::steady_clock::time_point> next_update(const update_context& context, const interaction_snapshot& interaction) const;

        // 지금 tooltip을 보일 요소다 (hover 지연이 시작된 대상). 없으면 nullptr다.
        //  - 누름을 통과시키는 칸이 자리를 쥐었으면 `hovered`가 아니라 그 칸이다 (`interaction_snapshot::tooltip_owner`).
        //  - 숨거나 완전히 잘린 대상, 끌기 중에는 없다. 그리기가 이 답으로 상자를 세운다.
        [[nodiscard]] const ui_element* tooltip_target(const interaction_snapshot& interaction) const;

        // root와 자식을 그린 뒤 초점 테·tooltip·drag 표시를 최상위에 얹는다.
        void draw(draw_context& context, const interaction_snapshot& interaction) const;

    private:
        // `in_leaf`는 접근 잎(`ui_element::access_leaf`) 아래다 — 색인에는 서되 접근 형제 줄에는 서지 않는다.
        // `blocked`는 가둠이 덮어 막은 것들이다. 같은 규칙으로 줄에 서지 않는다.
        void index_element(
            const ui_element& element, const ui_element* scroll_container, const ui_element* access_parent, bool visible_path, const std::unordered_set<const ui_element*>& blocked, bool in_leaf = false);
        // F6 진입점을 고를 때만 영역을 넘긴다. 중첩된 영역의 자리는 그 영역이 직접 센다.
        static void collect_focus_stops(const ui_element& element, std::vector<ui_element_id>& order, const ui_element* region = nullptr);
        // 묶음의 항목들이다 (그리기 순서). 안에 든 다른 묶음은 접힌다.
        static void collect_group_members(const ui_element& group, std::vector<ui_element_id>& members, const ui_element* region = nullptr);
        // 묶음에 들어올 때 서는 자리다. 항목이 하나도 없으면 nullopt다.
        [[nodiscard]] static std::optional<ui_element_id> group_entry(const ui_element& group, const ui_element* region = nullptr);
        // 그 id를 감싸는 가장 안쪽 묶음이다.
        // nullopt는 "찾지 못했다", 값이 nullptr이면 "찾았으나 묶음 밖"이다.
        [[nodiscard]] static std::optional<const ui_element*> find_focus_group(const ui_element& element, const ui_element_id& id, const ui_element* group);
        // 보이는 가지에서 가장 뒤의 가둠을 찾는다 (그리기 순서).
        static void find_focus_trap(const ui_element& element, const ui_element*& trap);
        static void collect_focus_regions(const ui_element& element, std::vector<const ui_element*>& regions);
        // 보이는 가지에서 가장 뒤의 기본 버튼을 찾는다 (그리기 순서).
        static void find_default_button(const ui_element& element, const ui_element*& button);
        // element 아래에 그 id가 있는가 (보이지 않는 가지는 세지 않는다).
        [[nodiscard]] static bool contains_id(const ui_element& element, const ui_element_id& id);
        // element에서 그 id까지의 경로를 path에 쌓는다 (root 쪽이 앞). 찾지 못하면 path는 그대로다.
        [[nodiscard]] static bool find_path(const ui_element& element, const ui_element_id& id, std::vector<const ui_element*>& path);
        // `minimum`(물리 픽셀)까지 넓힐 요소와 꺼진 요소의 자리를 그리기 순서로 모은다. `clip`은 조상이 자른 자리다 (없으면 자르지 않는다).
        // 가둠이 있으면 넓힐 요소는 그 안의 것만 모은다. 꺼진 요소는 가둠 밖의 것도 모은다. 덮지 않는 가둠(표의 칸
        // 편집기) 옆의 꺼진 행을 누를 때 편집기의 작은 단추가 받지 않게 하기 위해서다.
        void collect_hit_targets(const ui_element& element, float minimum, std::optional<rect_f> clip, bool inside_trap);
        void draw_focus_ring(draw_context& context, const interaction_snapshot& interaction) const;
        void draw_tooltip(draw_context& context, const interaction_snapshot& interaction) const;
        void draw_drag_visual(draw_context& context, const drag_visual& drag) const;

        struct id_hash
        {
            [[nodiscard]] std::size_t operator()(const ui_element_id& id) const noexcept
            {
                // FNV 소수로 kind를 섞는다.
                return std::hash<std::u8string> {}(id.owner) ^ (static_cast<std::size_t>(id.kind) * 1099511628211ull);
            }
        };

        // 접근 tree에서의 자리다 — 생성 때 한 번 적어 둔다.
        struct access_entry
        {
            // 감싸는 가장 안쪽 접근 요소다 (없으면 nullptr — 그 자리는 창이다).
            const ui_element* parent { nullptr };
            // 이 자리를 감싸는 가장 안쪽 흘리는 창이다 (자기 자신은 세지 않는다).
            // 색인이 지을 때 적어 두므로 되묻는 값이 O(1)이고, 같은 id를 가진
            // element가 둘 있어도 흔들리지 않는다 (포인터로 내려온 값이다).
            const ui_element* scroll_container { nullptr };
            // 부모의 접근 자식 목록에서의 자리다.
            // 구조(`none`)는 줄에 서지 않으므로 `no_access_position`이다.
            std::size_t position { 0 };
        };
        static constexpr std::size_t no_access_position { static_cast<std::size_t>(-1) };

        // 최소 누름 자리까지 넓힌 요소다. `drawn`은 보이는 자리, `area`는 넓혀서 다시 자른 자리다.
        struct hit_target
        {
            const ui_element* element { nullptr };
            rect_f drawn {};
            rect_f area {};
        };

        // 꺼진 요소와 그 보이는 자리다. 위에 그려진 것이 가렸는지는 `index_`의 순서로 본다.
        struct disabled_area
        {
            const ui_element* element { nullptr };
            rect_f area {};
        };

        std::unique_ptr<ui_element> root_ {};
        // 배치에 쓴 앱 스타일이다 (`style()`).
        std::shared_ptr<const ui_style> style_ {};
        // 그리기 순서로 평탄화한 색인이다.
        // 화면에 걸친 element만 담기므로 작다.
        std::vector<const ui_element*> index_ {};
        // 색인 중 **보이는 경로 위의** element만이다 (그리기 순서).
        // `next_update`가 이것만 훑는다 — 숨긴 가지의 애니메이션은 화면에 그릴
        // 변화가 없으니 창을 깨울 이유도 없다 (hit test·접근 색인과 같은 규칙).
        std::vector<const ui_element*> visible_index_ {};
        // 보이는 경로 위의 hover 영역 element들이다 (`hover_regions_at`). 대개 비어 있어 이동마다 훑어도 싸다.
        std::vector<const ui_element*> hover_regions_ {};
        // 최소 누름 자리보다 작아 넓힌 요소들이다 (그리기 순서). 넓히지 않는 tree에서는 비어 있어 `hit_test`가 지는 값이 없다.
        std::vector<hit_target> hit_targets_ {};
        // 꺼진 요소의 보이는 자리다. 넓히지 않는 tree에서는 비어 있다.
        std::vector<disabled_area> disabled_areas_ {};
        // id → element 해시 색인이다. find가 문자열 선형 비교 대신 이것을 쓴다.
        // 같은 id는 첫 등록이 이긴다.
        std::unordered_map<ui_element_id, const ui_element*, id_hash> lookup_ {};
        // kind → 그리기 순서 id 목록이다. ids_of_kind가 쓴다.
        std::unordered_map<std::uint32_t, std::vector<ui_element_id>> kinds_ {};
        std::vector<ui_element_id> duplicates_ {};
        std::vector<ui_element_id> unarranged_ {};
        // 접근 tree 색인이다 (게시 후 불변 — lookup_과 같은 계약).
        // **보이는 경로 위의 것만** 담는다 (`contains_id`와 같은 규칙) — 담겨
        // 있음이 곧 `visibly_contains`의 답이고, 같은 id는 첫 등록이 이긴다.
        std::unordered_map<ui_element_id, access_entry, id_hash> access_index_ {};
        // 접근 요소 → 접근 자식들이다 (그리기 순서, `none` 접기를 거친 목록).
        // 자식이 없는 요소는 담기지 않는다. 같은 id의 뒤쪽 것도 접히므로
        // `access_children`와 그 자리에서만 갈린다 (`access_children_of`).
        std::unordered_map<const ui_element*, std::vector<const ui_element*>> access_children_ {};
        // 최상위 접근 요소들이다 (감싸는 접근 요소가 없어 부모가 창인 것들).
        std::vector<const ui_element*> access_top_ {};
        // 초점을 가두는 element다 (게시 때 한 번 찾는다).
        // 매 frame 묻는 자리(초점 갱신)가 있어 tree가 들고 있는다.
        const ui_element* trap_ { nullptr };
        // 기본 버튼이다 (게시 때 한 번 찾는다).
        // 가둠 밖의 것은 그때 걸러 두므로 여기 남는 것은 언제나 지금 닿을 수 있는
        // 자리다.
        const ui_element* default_button_ { nullptr };
    };

    // root를 이 자리에 배치한 뒤 tree로 만든다.
    // root가 자식까지 배치하는 tree(메뉴·패널·stack이 뿌리인 popup들)의 표준
    // 입구다 — "배치하고 감싼다"는 언제나 같은 두 줄이었다.
    //  - `root_element`처럼 호출자가 caption과 내용을 **각자** 배치해 담는
    //    tree는 지금처럼 생성자를 그대로 쓴다. 조립 방식이 실제로 다르고,
    //    빠뜨린 배치는 어느 쪽이든 `unarranged()`가 드러낸다.
    //  - `surface`는 그릴 수 있는 표면 전체다 (`arrange_context::surface`). 비우면 자리 밖을 모른다.
    //  - `metrics`는 내용 크기를 재는 스타일 치수다 (`arrange_context::metrics`). 비우면 내장 스타일이다.
    //  - `style`은 컴포넌트가 배치에서 읽는 앱 스타일이다 (`arrange_context::style`). `metrics`를 비우고 `style`을 주면
    //    그 스타일의 치수를 쓴다 — 스타일 하나를 넘기면 둘이 맞는다.
    //  - `style`을 주면 그 **사본**을 tree에 싣는다 (`ui_tree::style`). `metrics`를 함께 주면 치수를 그것으로 바꾼 사본이다.
    //    `metrics`만 주면 싣지 않는다 — 치수만 넘긴 앱의 색이 바뀌지 않는다. 그 tree의 그리기 치수는 `ui_frame::style`이
    //    정하므로 앱이 둘을 맞춘다.
    [[nodiscard]] ui_tree make_arranged_tree(
        std::unique_ptr<ui_element> root, const rect_f& slot, float scale, const rect_f& surface = {}, const ui_metrics* metrics = nullptr, const ui_style* style = nullptr);

    // 스타일을 `shared_ptr`로 넘기는 길이다. 복사하지 않고 그 포인터를 tree에 싣는다. 배치·그리기·popup이 이 한 값을
    // 보므로 앱은 스타일을 여기 한 곳에만 넘긴다.
    //  - 비었으면 내장 스타일로 배치하고 싣지 않는다.
    //  - `style`에 기본값이 없는 것은 `surface` 자리에 `{}`를 주는 호출이 모호해지지 않게 하기 위해서다.
    [[nodiscard]] ui_tree make_arranged_tree(std::unique_ptr<ui_element> root, const rect_f& slot, float scale, const rect_f& surface, std::shared_ptr<const ui_style> style);
}

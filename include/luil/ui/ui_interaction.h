#pragma once

#include "luil/messaging/channel.h"
#include "luil/messaging/latest_slot.h"
#include "luil/text/text_change.h"
#include "luil/text/text_edit.h"
#include "luil/ui/text_input_state.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_tree.h"

#include <chrono>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace luil {
    class menu_element;
    class menu_bar_element;
    // 텍스트 편집 한 동작이다.
    // controller가 만들고 policy가 앱 메시지로 바꾼다.
    struct text_edit_request
    {
        text_input_target target { text_input_target::none };
        text::text_edit_command command { text::text_edit_command::insert };
        bool extend { false };
        std::size_t offset { 0 };
        std::u8string text {};
        // replace_all의 선택 시작점이다. 비어 있으면 caret으로 접는다.
        std::optional<std::size_t> anchor {};
        // place_caret이 놓는 caret이 앞 글자 쪽에 붙는다 (`text_edit_state::caret_upstream`).
        bool upstream { false };
        // IME가 발번한다. apply_text_edit와 make_text_input_view가 처리 완료 번호를 되돌린다.
        std::uint64_t sequence { 0 };
        std::shared_ptr<const text_cut_snapshot> cut {};
        // replace_all이 바탕으로 삼은 글이다 (IME가 싣는다). 있으면 `apply_text_edit`이 초안의 글이 아직 그 바탕일 때만
        // 바꾼다. 글 전체를 바꾸는 편집이라, 그 사이 앱이 바꾼 글을 모른 채 적용하면 앱의 변경이 조용히 사라진다.
        //  - 판본 번호가 아니라 글로 견준다. 번호는 IME가 앞서 보낸 편집과 caret 이동에도 올라 이어 친 글이 거절된다.
        //  - 앞 전체 교체를 필터가 다듬었으면 IME는 답을 받기 전까지 다듬기 전의 글을 싣는다. 그 글도 바탕으로 받는다.
        //  - 비어 있으면 견주지 않는다. 앱이나 보조 기술이 지은 전체 교체는 글이 무엇이었든 바꾸려는 것이다.
        std::shared_ptr<const std::u8string> base {};
        // replace_all에서 값 전체를 한 번에 지정했다 (보조 기술의 값 설정 등). 새 구간만 거르는 필터도 글 전체를 한 조각으로 받는다.
        //  - 입력기는 글자 하나를 넣어도 글 전체를 보내므로 이 값은 거짓이다.
        bool whole_value { false };
        // replace_all로 보낸 문서에서 입력기가 실제로 바꾼 구간이다. 바탕과 새 글의 UTF-8 바이트 단위다.
        //  - 구간을 모르거나 두 글에 맞지 않으면 선택과 글의 차이로 찾는다.
        std::optional<text::text_change> replacement {};
    };

    [[nodiscard]] clipboard_copy_request copy_text_selection(text_input_target target, const text_input_snapshot& value, bool erase);
    [[nodiscard]] std::optional<text_edit_request> complete_text_copy(const clipboard_copy_request& copy, bool success);

    // IME 조합의 표시 상태다.
    // TSF session이 만들고 policy가 앱 메시지로 바꾼다.
    // `composing == false`는 조합이 끝났다는 뜻이라 표시 상태를 버린다.
    struct text_composition_event
    {
        text_input_target target { text_input_target::none };
        // 조합 중 화면에 보이는 글 전체다 (확정된 글 + 조합 글).
        std::u8string text {};
        std::size_t caret { 0 };
        // `text` 안에서 밑줄을 그을 구간이다 (UTF-8 byte offset).
        std::size_t composing_begin { 0 };
        std::size_t composing_end { 0 };
        bool composing { false };
    };

    // insert·replace 전에 글을 다듬는 앱 훅이다 (숫자만 남기기, 길이 제한 등).
    // 비어 있으면 그대로 넣는다.
    using text_insert_filter = std::function<std::u8string(std::u8string_view)>;

    struct filtered_text
    {
        std::u8string text {};
        std::size_t caret {};
        std::size_t anchor {};
    };

    // 길이를 바꾸는 필터는 이 객체로 쓴다. 전체 교체는 원문 UTF-8
    // 두 끝점을 함께 옮기고, 단순 삽입은 같은 규칙으로 글만 받는다.
    //  - `text_insert_filter`에 그대로 담아 넘겨도 `apply_text_edit`이 꺼내 쓴다. 다른 람다로 한 번 감싸면 글만 거르는
    //    필터가 되어 끝점이 옮겨지지 않는다. 필터를 합칠 때는 이 타입으로 합쳐 `apply_text_edit`의 둘째 꼴에 넘긴다.
    struct text_selection_filter
    {
        std::function<filtered_text(std::u8string_view, std::size_t, std::size_t)> transform;
        // 참이면 전체 교체(`replace_all`)에서도 새로 들어온 구간만 `transform`에 준다. 거짓이면 글 전체를 준다.
        //  - 입력기의 새 구간은 바탕으로 삼은 글(없으면 지금 초안)에서 replacement로 찾는다. 값을 통째로 지정하면(`whole_value`) 글 전체가 새 구간이다.
        //  - 그런 필터를 감싸 합칠 때는 이 값도 함께 옮긴다.
        bool inserted_only { false };

        [[nodiscard]] std::u8string operator()(const std::u8string_view text) const
        {
            return transform(text, text.size(), text.size()).text;
        }
    };

    // 편집 명령 하나를 초안 상태에 적용한다.
    // 명령 enum(text_edit_command)과 상태 기계 함수(text_edit_*)가 둘 다
    // 라이브러리의 것이라 이 다리도 라이브러리가 놓는다 — 앱 logic은
    // policy가 만든 요청을 자기 초안에 이 함수로 적용하기만 하면 된다.
    //  - 바탕(`text_edit_request::base`)이 초안과 어긋난 전체 교체는 글을 두고 처리 번호만 옮긴다. 그 번호로 IME가
    //    처리가 끝난 것을 알고 앱의 글을 다시 싣는다.
    void apply_text_edit(text::text_edit_state& state, const text_edit_request& request, const text_insert_filter& filter = {});
    // 선택 끝점을 함께 옮기는 필터로 적용한다. 앱이 합쳐 만든 필터도 타입으로 받으므로 끝점 사상이 빠지지 않는다.
    //  - template으로 둔다. 셋째 인자를 `{}`로 적은 기존 호출이 위의 꼴 하나로만 풀려야 한다.
    template<typename filter_type>
        requires std::same_as<filter_type, text_selection_filter>
    void apply_text_edit(text::text_edit_state& state, const text_edit_request& request, const filter_type& filter)
    {
        // 필터를 그대로 담아 넘긴다. 위의 꼴이 담긴 객체를 꺼내 전체 교체의 끝점까지 옮긴다.
        apply_text_edit(state, request, filter.transform != nullptr ? text_insert_filter { filter } : text_insert_filter {});
    }

    // 초안과 조합 표시 상태를 텍스트 박스가 그릴 view로 합친다.
    // 조합 이벤트가 없거나 다른 target의 것이면 확정 글만 담긴다.
    [[nodiscard]] text_input_view make_text_input_view(const text::text_edit_state& state, const std::optional<text_composition_event>& composition, text_input_target target);

    // 점진 검색(검색 칸이 목록을 좁히는 것)이 쓸 질의를 고른다.
    // 조합 중인 글자를 포함한 글로 먼저 찾고(`text_input_view::displayed_text`),
    // 그것이 **아무것도 맞히지 못하면** 조합 중인 글자를 뺀 확정된 글로 물러선다.
    //  - 한글은 한 글자가 여러 단계로 완성된다. "토스"의 중간인 "토ㅅ"은 어디에도
    //    없으므로, 물러서지 않으면 목록이 사라졌다 나타나기를 반복한다.
    //  - **확정된 글이 비어 있으면 물러서지 않는다.** 빈 질의는 좁히기가 아니라
    //    "전부"라서, 첫 글자를 조합하는 동안 목록 전체가 되살아난다.
    //  - 무엇이 맞는지는 앱이 정한다 (부분 일치·대소문자·초성 검색 등).
    //    `any_match`는 그 질의로 맞는 것이 하나라도 있는지만 답한다.
    [[nodiscard]] std::u8string_view search_query(const text_input_view& value, const std::function<bool(std::u8string_view)>& any_match);

    // 스크롤 라우팅 표의 한 줄이다.
    // "이 element를 이 메시지로 흘린다"가 전부다.
    //  - 계기가 아니라 **모양**을 이름 삼는다. 휠(`route_wheel`)과 키보드
    //    되살리기(`route_reveal`)가 같은 줄을 쓰고, 같은 모양의 struct를 둘
    //    세우면 `layout_metrics.h`가 경고한 "식이 두 벌"이 타입에서 일어난다.
    //  - 표 자체는 둘이 다를 수 있다. 넘침 버튼이 있는 탭 막대가 그렇다 —
    //    휠은 바깥 막대를, 되살리기는 안쪽 레인을 이름 대야 한다
    //    (focus-reveal-design.md).
    struct scroll_route
    {
        ui_element_id id {};
        std::function<input_action(float delta)> scroll {};
    };

    // 표에서 (x, y)를 덮는 첫 일치가 임자다.
    // policy::on_wheel의 몸통이 이 한 줄이 된다 — 어느 목록을 어떤 메시지로
    // 스크롤할지(표)는 앱 정책으로 남고, 좌표 판정은 라이브러리가 한다.
    // 덮는 것이 없으면 빈 목록이다.
    //  - **"덮는다"는 포인터가 닿는다는 뜻이다.** 숨겼거나 비활성인 것, 자르는 조상 밖으로 나간 것, 위에 뜬
    //    `hit_opaque`(modal의 scrim)에 가린 것은 표에 있어도 건너뛴다. 표에 적은 element를 감싼 창은 그 안의
    //    `hit_opaque`에 막히지 않는다.
    [[nodiscard]] std::vector<input_action> route_wheel(const ui_tree& tree, float x, float y, float delta, std::span<const scroll_route> routes);

    // 표에서 `target`을 **품은** 첫 일치가 임자다.
    // policy::on_focus_moved의 몸통이 이 한 줄이 된다 — 어느 창을 어떤 메시지로
    // 흘릴지(표)는 앱 정책으로 남고, 얼마나 흘릴지는 그 창이 답한다
    // (`ui_element::scroll_delta_to_reveal`).
    //  - **이미 보이면 빈 목록이다.** 이것이 방벽이다 — 없으면 화살표를 누를
    //    때마다 0짜리 스크롤 메시지가 logic을 깨워 tree를 다시 짓는다.
    [[nodiscard]] std::vector<input_action> route_reveal(const ui_tree& tree, const ui_element_id& target, std::span<const scroll_route> routes);

    // 표 없는 짝이다 — 임자를 `ui_element::scroll()`에서 찾는다.
    //
    // 앱이 표를 짓지 않는다. 흘리는 컨테이너가 자기 메시지를 들고 있으므로
    // (`scroll_source`), policy의 몸통이 `return route_wheel(tree, event, delta);`(아래 이벤트 짝)
    // 한 줄이 된다 — 화면에 창이 몇이든, 어느 페이지가 떠 있든 같은 줄이다.
    //  - **표를 지우지 않는다.** 위의 표 있는 짝은 그대로 남는다. `scroll_source`를
    //    세우지 않은 컨테이너(앱이 만든 것, 넘침 버튼이 있는 탭 막대처럼 휠과
    //    되살리기의 임자가 갈리는 것)는 여전히 표로 이름 댄다.
    //  - **휠은 하나가 가진다.** 그리기 순서를 거슬러 가장 안쪽·가장 위의 흘리는
    //    컨테이너가 임자이고, 거기서 끝난다. 흘리지 않지만 포인터를 막는 것
    //    (modal scrim 같은 `hit_opaque`)이 먼저 걸리면 아무 일도 하지 않는다 —
    //    포인터를 막는 것이 modal의 몫이라면 휠도 포인터다.
    //  - **되살리기는 겹겹이 이어진다.** 안쪽 창이 초점을 들인 다음에는 그 안쪽
    //    창 자체가 바깥 창의 대상이 된다. 한 겹만 보고 끝내면 행은 안쪽 목록
    //    안에서 보이는데 그 목록이 바깥 판에서 밀려 나가 있는 경우를 놓친다.
    //    **표 있는 짝과 답의 모양이 여기서 갈린다** — 그쪽은 표에서 처음 맞은
    //    한 줄로 끝난다.
    //  - 전부 이미 보이면 빈 목록이다 (delta 0의 방벽과 같은 자리).
    [[nodiscard]] std::vector<input_action> route_wheel(const ui_tree& tree, float x, float y, float delta);
    // 이벤트를 받는 짝이다. 좌표만 받는 위의 짝에 두 가지를 더한다.
    //  - 확대 보기(`zoom_source`)의 확대·이동.
    //  - **휠의 축.** 가로 휠(`mouse_wheel_event::horizontal`)은 가로 창(`scroll_axis::horizontal`)과 확대 보기만
    //    받는다. 축이 다른 세로 창은 지나쳐 그것을 감싼 가로 창으로 가고, 없으면 아무 일도 없다. 가로 휠의 양수
    //    (오른쪽)는 offset을 늘린다. 세로 휠은 위의 짝처럼 축을 묻지 않는다.
    //  policy의 몸통은 이 짝을 부르는 것이 낫다 — 위의 짝은 축을 모르므로 가로 휠을 세로 창에 보낸다.
    [[nodiscard]] std::vector<input_action> route_wheel(const ui_tree& tree, const mouse_wheel_event& event, float scroll_delta);
    [[nodiscard]] const ui_element* zoom_owner_at(const ui_tree& tree, float x, float y);
    // 이 자리의 세로 휠을 tree 안의 창이 받아 쓰는가다. 표면이 내용을 통째로 흘리는 popup이 자기보다 안쪽을 먼저 묻는다.
    //  - 확대 보기는 언제나 받는다. 흘리는 창은 `rolling_up`(위로 굴림) 쪽 끝(`scroll_source::at_start`·`at_end`)에 닿지 않았을 때 받는다.
    //  - 휠의 창 찾기는 `route_wheel`과 같다. 삼키기만 하는 방벽은 받아 쓰지 않는다.
    [[nodiscard]] bool wheel_taken_inside(const ui_tree& tree, float x, float y, bool rolling_up);
    // `revealed_bounds`에는 안쪽부터 스크롤한 뒤 대상이 보일 구간을 쓴다 (tree 좌표).
    // 표면 자체도 흐르면 그 구간을 이어서 들인다 — 큰 내부 컨테이너 전체를 들이면 대상이 다시 가려진다.
    [[nodiscard]] std::vector<input_action> route_reveal(const ui_tree& tree, const ui_element_id& target, rect_f* revealed_bounds = nullptr);

    // 터치 끌기가 흘릴 컨테이너다 (touch-pen-input-design.md).
    // 휠의 `scroll_route`와 달리 축과 배율을 함께 든다 — 손가락의 물리 이동을
    // 그 컨테이너의 논리 변화량으로 옮기려면 둘 다 있어야 하고, 모르는 값을
    // 세로·배율 1로 추측하면 가로 띠가 세로 손짓에 흐른다.
    struct pan_target
    {
        ui_element_id id {};
        scroll_axis axis { scroll_axis::vertical };
        // 물리 픽셀 / 논리 픽셀이다 (`scroll_source::scale`과 같은 값).
        float scale { 1.0f };
        std::function<input_action(float delta)> scroll {};
        // 내용이 처음에 있다 (`scroll_source::at_start`). 바깥 시트가 끌기를 넘겨받는 판정에 쓴다.
        bool at_start { false };
        // 내용이 끝에 있다. 관성이 경계 밖으로 메시지를 계속 보내지 않게 한다.
        bool at_end { false };
        std::function<input_action(float final_delta, float velocity)> settle {};
    };

    // 표로 끌기를 이름 대는 앱의 한 줄이다.
    // 탐색 규칙(가시성·활성·clip·`hit_opaque` 방벽)은 표 없는 짝과 같다.
    struct pan_route
    {
        ui_element_id id {};
        scroll_axis axis { scroll_axis::vertical };
        float scale { 1.0f };
        std::function<input_action(float delta)> scroll {};
        // 앱 상태에서 읽은 양 끝이다 (`scroll_source`와 같은 뜻).
        bool at_start { false };
        bool at_end { false };
        std::function<input_action(float final_delta, float velocity)> settle {};
    };

    // (x, y)를 덮고 `axis`로 흐르는 가장 안쪽·가장 위의 컨테이너다.
    // 축이 다른 컨테이너는 지나쳐 바깥을 본다 — 세로 화면 안의 가로 탭 막대
    // 위를 세로로 쓸면 화면이 흐른다. 흘리지 않고 포인터를 막는 것
    // (`hit_opaque`)이 먼저 걸리면 없다.
    [[nodiscard]] std::optional<pan_target> route_pan(const ui_tree& tree, float x, float y, scroll_axis axis);
    [[nodiscard]] std::optional<pan_target> route_pan(const ui_tree& tree, float x, float y, scroll_axis axis, std::span<const pan_route> routes);
    // 시트처럼 안쪽 창에서 끌기를 넘겨받을 수 있는 컨테이너다.
    [[nodiscard]] const ui_element* pan_handoff_owner_at(const ui_tree& tree, float x, float y, scroll_axis axis);

    // 터치 몸짓의 설정이다. 마우스·펜·키보드에는 몸짓을 켜는 설정이 없다.
    //  - 끄는 것은 bool이다. 거리·시간 0을 "끔"으로 읽는 중의적 계약을 두지 않는다.
    //  - 거리는 논리 픽셀이다 (누른 표면의 배율로 나눠 잰다).
    struct touch_gesture_config
    {
        // 축에 맞는 빠른 쓸기가 스크롤한다.
        bool pan_enabled { true };
        // 움직이지 않고 오래 누르고 있으면 손을 떼기 전에 우클릭이다.
        bool long_press_enabled { true };
        float pan_start_distance { 12.0f };
        // 이 시간 안에 시작 거리를 넘어야 스크롤이다. 넘긴 뒤의 이동은 일반 끌기다.
        std::chrono::milliseconds pan_start_time { 400 };
        // 탭·길게 누르기의 최대 이동 허용치이자 터치 일반 끌기의 시작 거리다.
        // 연속 탭의 거리 한계로도 쓴다 — 마우스의 4px로는 두 번 탭이 서지 않는다.
        float press_move_tolerance { 12.0f };
        std::chrono::milliseconds long_press_time { 600 };
        // 같은 확대 보기의 두 접촉만 핀치로 잇는다. 원시 웹뷰 입력과는 별개다.
        bool pinch_enabled { true };
        // 이전·현재 간격이 모두 이 거리 이상일 때만 비율과 각도를 만든다.
        float minimum_pinch_distance { 24.0f };
        // 길게 누르기로 우클릭 액션이 실제로 나갈 때 햅틱(`haptic_feedback::long_press`)을 한 번 낸다.
        //  - 대상에 우클릭 액션이 없거나 그 액션이 아무것도 내지 않으면 내지 않는다.
        //  - 기본은 끔이다. 플랫폼 host가 자기 관례대로 켠다 — Android의 `application_config::touch`는 켜고,
        //    햅틱이 없는 Windows는 끈 채다.
        bool long_press_haptic { false };
        // 빠르게 쓸고 놓으면 최근 속도로 스크롤을 잇고 서서히 멈춘다.
        bool inertia_enabled { true };
        // 같은 확대 보기의 핀치가 각도도 알린다 (rotate-gesture-design.md). 보기가 `rotate_by`를 줘야 선다.
        //  - 진행 중에 끄면 그 접촉의 회전만 멈추고 핀치와 이동은 이어진다. 다시 켜도 되살아나지 않는다.
        bool rotate_enabled { true };
        // 두 접촉의 선이 쌓아 돈 각도(도)가 이만큼 되어야 회전이 선다. 유한한 양수여야 한다.
        float minimum_rotation_angle { 6.0f };

        [[nodiscard]] bool operator==(const touch_gesture_config&) const noexcept = default;
    };

    // 거리와 회전 문턱 각도는 유한한 양수, 시간은 양수, 그리고 스크롤 시간 창이 길게 누르기보다 짧아야 한다.
    [[nodiscard]] bool valid_touch_gesture_config(const touch_gesture_config& config) noexcept;

    // 끄는 동안의 가장자리 자동 스크롤이다 (drag-auto-scroll-design.md).
    //
    // 끄는 포인터가 흘리는 창(`scroll_source`를 세운 컨테이너 — `scroll_area_element`·`virtual_list_element`·
    // `list_element`·`strip_element`)의 가장자리 띠 안이나 그 밖에 있으면 그 창이 스스로 흐른다.
    //  - 켜지는 끌기는 둘이다. drag & drop(`drag_and_drop`)과, 켠 끌기 손잡이(`pointer_drag_target::auto_scroll`)다.
    //  - 흐름은 휠·막대와 **같은 메시지**(`scroll_source::scroll`)로 나간다. 스크롤 위치는 앱 상태다.
    //  - 시계는 보지 않는다. 입력 pump가 `next_deadline`까지 기다렸다 `advance`로 지금 시각을 알리면 그 사이에
    //    흐른 시간만큼 낸다 — test는 시각을 손으로 정한다.
    struct drag_auto_scroll_config
    {
        // 흘리기 시작하는 가장자리 띠의 폭이다 (논리 픽셀, 창 안쪽). 창이 띠 둘보다 좁으면 반씩 나눈다.
        float edge_band { 32.0f };
        // 가장 빠른 속도다 (논리 픽셀/초).
        // 띠의 안쪽 끝에서 0이고 창 가장자리에서 절반, 가장자리 밖으로 띠 폭만큼 나가면 이 값이다. 그보다 멀어도
        // 이 값이다.
        float maximum_speed { 1500.0f };
        // 흐름을 내는 간격이다. 늦게 깨어나도 흐른 시간만큼 한 번에 낸다.
        std::chrono::milliseconds interval { 16 };
        // drag & drop 동안 켠다. 끌기 손잡이는 손잡이마다 켠다.
        bool drag_and_drop { true };

        [[nodiscard]] bool operator==(const drag_auto_scroll_config&) const noexcept = default;
    };

    // 위치 하나가 그 창의 가장자리 띠에서 내는 속도다 (논리 픽셀/초, 처음 쪽이 음수).
    //  - `start`·`end`는 창의 그 축 양 끝(물리 픽셀), `scale`은 물리 / 논리 배율이다.
    //  - 띠 밖(창 안쪽)이면 0이다. 창 밖으로 나가도 그쪽 끝의 속도가 이어진다.
    [[nodiscard]] float drag_auto_scroll_speed(float position, float start, float end, float scale, const drag_auto_scroll_config& config) noexcept;

    // 컨텍스트 메뉴의 키보드 탐색에 필요한 kind 짝이다.
    // container가 tree에 있으면 메뉴가 열린 것으로 보고 ↑/↓/Enter/Esc를 메뉴가 가져간다.
    //  - owner는 보지 않는다. `menu_config::owner`로 구분한 메뉴도 같은 kind면 찾는다.
    struct menu_kinds
    {
        ui_element_kind container { ui_element_kind::none };
        ui_element_kind item { ui_element_kind::none };
    };

    // 상태 기계가 모르는 앱 정책이다.
    // 휠·키 라우팅, 텍스트 입력 대상 판정, 편집 명령의 앱 메시지 변환을 앱이 구현한다.
    // 모든 기본 구현은 "아무 일도 하지 않음"이라 필요한 것만 재정의한다.
    //
    // 구현은 대부분 input thread에서 불린다.
    //  - `text_target_of`·`make_text_edit_action`·`make_text_composition_action`·`paste_limit_of`는 host가 UI thread에서도
    //    부른다 (IME·편집 메뉴·키보드 확정·붙여넣기). 이 넷은 어느 thread에서 불려도 되게 짓는다.
    // tree는 게시된 불변 tree다.
    class interaction_policy
    {
    public:
        interaction_policy() = default;
        interaction_policy(const interaction_policy&) = delete;
        interaction_policy(interaction_policy&&) = delete;
        interaction_policy& operator=(const interaction_policy&) = delete;
        interaction_policy& operator=(interaction_policy&&) = delete;
        virtual ~interaction_policy() = default;

        // 그 element가 문자 입력을 받는 텍스트 박스인지와 그 대상 id다.
        // nullopt면 텍스트 박스가 아니다.
        [[nodiscard]] virtual std::optional<text_input_target> text_target_of(ui_element_kind kind) const
        {
            static_cast<void>(kind);
            return std::nullopt;
        }

        // 편집 동작을 앱 메시지로 바꾼다.
        // 기본은 무시(monostate)다.
        // 던지면 그 편집은 앱에 가지 않는다. 뒤의 일은 부른 thread에 따라 다르다.
        //  - host가 UI thread에서 부른 호출이면 host가 부른 자리에서 예외를 거두고 진단 하나를 남긴다. 그 편집은 확정한
        //    글이어도 버려지고 다시 부르지 않는다. 앱은 계속 돈다.
        //  - input thread의 `interaction_controller`가 부른 호출(키와 포인터가 낸 편집)이면 다른 훅처럼 거두지 않는다.
        //    예외가 thread의 입구까지 나가 입력 처리가 멈추고 `worker_stopped`로 알린다 (docs/concepts/threading-model.md).
        [[nodiscard]] virtual input_action make_text_edit_action(const text_edit_request& request) const
        {
            static_cast<void>(request);
            return {};
        }

        // 그 대상의 칸에 한 번에 붙여넣는 글의 상한이다 (UTF-16 코드 단위 수). 붙여넣기 요청이 `max_units`를 비웠을 때
        // UI thread가 묻는다.
        //  - 큰 글을 받는 칸은 올리거나 `unlimited_paste_units`를, 짧은 값의 칸은 낮춘다. 대상을 가리지 않고 같은 값을
        //    답하면 앱 전체의 상한이다.
        //  - 넘는 글은 넣지 않고 `app_delegate::make_paste_rejected_message`로 알린다.
        [[nodiscard]] virtual std::size_t paste_limit_of(text_input_target target) const
        {
            static_cast<void>(target);
            return default_max_paste_units;
        }

        // IME 조합 표시를 앱 메시지로 바꾼다.
        // 기본은 무시(monostate)다.
        // host가 UI thread에서 부르므로(Windows는 TSF session 안이다) 구현은 순수 변환이어야 한다.
        //  - 던지면 `make_text_edit_action`의 UI thread 호출과 같다. host가 예외를 거두어 진단 하나를 남기고, 그 조합 표시는
        //    앱에 가지 않으며 다시 부르지 않는다.
        [[nodiscard]] virtual input_action make_text_composition_action(const text_composition_event& event) const
        {
            static_cast<void>(event);
            return {};
        }

        // 컨텍스트 메뉴 kind다.
        // 값이 있어야 메뉴 키보드 탐색이 켜진다.
        [[nodiscard]] virtual std::optional<menu_kinds> menu() const
        {
            return std::nullopt;
        }

        // 메뉴가 열린 채 Esc다.
        // 통상 닫기 메시지를 돌려준다.
        [[nodiscard]] virtual std::vector<input_action> close_menu() const
        {
            return {};
        }

        // 휠 라우팅이다. 재정의하지 않으면 정책이 없을 때처럼 요소의 scroll_source를 따른다.
        //  - 앱이 재정의하여 빈 목록을 돌려주면 그 입력은 소비된 것이다.
        // scroll_delta는 논리 픽셀로 변환된 값이다 (위로 굴리면 음수 — 내용이 위로 돌아간다).
        [[nodiscard]] virtual std::vector<input_action> on_wheel(const ui_tree& tree, const mouse_wheel_event& event, float scroll_delta)
        {
            return route_wheel(tree, event, scroll_delta);
        }

        // 키보드가 초점을 옮긴 직후다 (Tab·화살표·Home/End·글자 탐색).
        // 그 자리가 흘리는 창 밖이면 앱이 자기 스크롤 메시지를 돌려준다 —
        // 스크롤 값은 **앱 상태**라 라이브러리가 고칠 수 없다
        // (keyboard-focus-design.md이 미뤄 둔 그 계기다).
        //  - 몸통은 통상 `route_reveal(tree, focused, 표)` 한 줄이다.
        //  - **눌러서 잡은 초점에는 부르지 않는다.** 누른 자리는 이미 보인다.
        //  - 키로 순서를 바꾼 초점 항목이 새 tree에서 자리를 옮겼을 때도 부른다 (`follow_moved_item`).
        //  - 기본이 빈 목록인 것이 계약이다. Tab·화살표가 액션을 내지 않는 것을
        //    잠근 기존 test들이 그 위에 선다.
        [[nodiscard]] virtual std::vector<input_action> on_focus_moved(const ui_tree& tree, const ui_element_id& focused)
        {
            static_cast<void>(tree);
            static_cast<void>(focused);
            return {};
        }

        // 텍스트 박스·메뉴가 소비하지 않은 키다.
        // tree는 없을 수 있다.
        [[nodiscard]] virtual std::vector<input_action> on_key(const ui_tree* tree, const key_pressed_event& event, const interaction_snapshot& snapshot)
        {
            static_cast<void>(tree);
            static_cast<void>(event);
            static_cast<void>(snapshot);
            return {};
        }

        // Tab 순회의 순서다.
        // 기본은 라이브러리가 만든 **그리기 순서** 그대로다 (`ui_tree::focus_order`).
        // 걸러 내도 되고(그 자리에는 Tab이 서지 않는다) 다시 늘어놓아도 된다.
        //  - element마다 번호를 심지 않는 이유가 이것이다. 번호를 심으면 배치와
        //    순서가 두 곳에 살고, 배치를 옮기는 사람이 번호를 모른 채 옮기는 순간
        //    조용히 어긋난다. 앱은 여기 한곳에서 전부 본다
        //    (focus-group-design.md).
        //  - Tab을 누를 때만 불린다. 매 frame이 아니다.
        //  - **묶음 안의 순서는 여기서 정하지 않는다.** 그것은 묶음의 자식 순서다.
        [[nodiscard]] virtual std::vector<ui_element_id> order_focus(const ui_tree& tree, std::vector<ui_element_id> order)
        {
            static_cast<void>(tree);
            return order;
        }

        // 클릭이 확정된 직후다 (액션 실행 전).
        // 키보드 탐색 초점 등 앱 쪽 입력 상태를 잇는 데 쓴다.
        //  - 터치 탭·터치 길게 누르기·펜 클릭도 같은 자리에서 부른다.
        //    스크롤로 끝난 접촉에는 부르지 않는다.
        //  - 보조 기술의 누름(UIA Invoke·Toggle·Select)에도 부른다 (`access_click_event`). 마우스처럼 이 훅 다음에 액션이
        //    나가고, 같은 input thread의 다음 입력보다 앞선다.
        virtual void on_click(const ui_element& element)
        {
            static_cast<void>(element);
        }

        // 활성 element를 왼쪽 버튼(터치 접촉·펜촉)으로 누른 순간이다 (클릭이 확정되기 전).
        // 어느 판을 만졌는가로 화면을 바꾸는 앱이 쓴다 — 판 안의 무엇을 눌렀든 같은
        // 답이어야 해서 element마다 액션을 다는 대신 `ui_tree::within`으로 묻는다.
        //  - 돌려준 액션은 그 누름의 다른 액션(끌기 손잡이의 누름)보다 앞선다.
        //  - **관찰 hook이다.** 이 누름이 탭·스크롤·길게 누르기 중 무엇이 될지는
        //    아직 모른다. 장치는 `event.device`로 본다. 앱이 여기서 화면을 바꾸면
        //    이후의 몸짓은 다음 tree에서 임자를 다시 확인한다.
        //  - 클릭 대상이 없는 여백(흘리는 창의 빈 곳)에서는 부르지 않는다.
        //  - 기본이 빈 목록인 것이 계약이다.
        [[nodiscard]] virtual std::vector<input_action> on_press(const ui_tree& tree, const ui_element& element, const pointer_pressed_event& event)
        {
            static_cast<void>(tree);
            static_cast<void>(element);
            static_cast<void>(event);
            return {};
        }

        // 터치 끌기가 흘릴 컨테이너다.
        // 기본은 표 없는 탐색(`route_pan`)이다. 표로만 흘리는 컨테이너는
        // `route_pan(tree, x, y, axis, 표)`로 답한다.
        //  - 끄는 동안 매 이동마다 새 tree로 다시 묻는다. 같은 id와 축이 답할 때만
        //    이어 흘리고, 아니면 그 접촉을 취소한다.
        [[nodiscard]] virtual std::optional<pan_target> pan_target_at(const ui_tree& tree, float x, float y, scroll_axis axis)
        {
            return route_pan(tree, x, y, axis);
        }
    };

    // 키보드 초점을 쥔 요소가 tree에서 빠지거나, 숨거나, 꺼졌을 때 할 일이다 (`interaction_config::focus_on_removal`).
    enum class focus_removal
    {
        // 초점을 거둔다 (지금과 같다). 다음 Tab은 처음부터다.
        clear,
        // 옛 자리에서 가장 가까운 초점 가능 요소로 옮긴다 — 앞 형제, 뒤 형제, 조상 순으로 한 층씩 올라간다.
        //  - 형제는 그 가지 안의 초점 가능 요소를 본다 (앞 형제는 가지의 마지막, 뒤 형제는 첫 자리). 조상은 그 자신이다.
        //  - 같은 표면의 새 tree에 있고 가둠 안인 것만이다. 가둠 밖이 되어 거둔 초점은 지금처럼 거둔다.
        //  - 초점 테(`focus_visible`)는 직전 상태 그대로다.
        nearest,
    };

    struct interaction_config
    {
        // Win32에서는 GetDoubleClickTime()을 주입한다.
        // test는 고정값을 쓴다.
        std::chrono::milliseconds double_click_time { 500 };
        float double_click_distance { 4.0f };
        // 이 거리만큼 끌면 클릭 대신 drag다. 창 좌표(물리 픽셀)로 견주고 배율을 곱하지 않는다 —
        // 배율이 2인 화면에서 6은 논리 3픽셀이다.
        float drag_start_distance { 6.0f };
        // 연달아 친 글자를 한 질의로 묶는 한계다 (묶음 안 글자 탐색).
        // 이 시간이 지나 다시 치면 앞의 글자는 잊고 새 질의가 시작된다.
        std::chrono::milliseconds typeahead_reset_time { 1000 };
        // 텍스트 박스가 포인터 x를 글 안의 offset으로 옮길 때 쓰는 측정 함수다.
        // 앱은 내장 글꼴로 만들고 test는 고정 폭 가짜를 넣는다.
        // 비어 있으면 caret이 글 끝으로 간다.
        text_measurer measure_text {};
        // 터치 몸짓이다. 실행 중 변경은 `interaction_controller::set_touch_config`가 받는다.
        touch_gesture_config touch {};
        // 우클릭 동작이 없는 텍스트 칸의 길게 누름에 편집 메뉴를 연다. Android·iOS host가 켠다.
        bool text_edit_menu { false };
        // 끄는 동안의 가장자리 자동 스크롤이다.
        drag_auto_scroll_config auto_scroll {};
        // 거짓이면 Ctrl·Shift·Alt가 눌린 누름은 두 번 누르기로 세지 않는다 — 각각 `left_click`이고, 다음 누름의 짝도 되지
        //  않는다. Ctrl+누르기가 "고르기에 더하기"이고 두 번 누르기가 "열기"인 목록에서 빠른 Ctrl+누르기 둘이 열기로
        //  둔갑하지 않게 한다. 기본(참)은 지금처럼 수식 키를 보지 않고 결과 액션의 문맥(`ui_action_context`)으로만 넘긴다.
        //  - 마우스·펜의 누름에 쓰인다. 터치의 탭에는 수식 키가 없다. 텍스트 칸의 낱말 고르기(두 번 누름)는 그대로다.
        bool double_click_with_modifiers { true };
        // 참이면 F6·Shift+F6이 `focus_region`으로 표시한 영역을 tree 순서로 돈다 (focus-region-design.md).
        //  - 기본(거짓)은 F6을 지금처럼 앱 정책의 키 라우팅으로 흘린다. 라이브러리는 키를 예약하지 않는다.
        //  - Ctrl·Alt가 함께면 돌지 않는다 (Ctrl+F6은 흔히 문서 창 순환이다). 돌 영역이 없어도 앱으로 흐른다.
        bool region_cycle_keys { false };
        // 초점을 쥔 요소가 빠지거나, 숨거나, 꺼졌을 때 할 일이다. 기본은 지금처럼 거둔다 (`focus_removal`).
        focus_removal focus_on_removal { focus_removal::clear };
    };

    // `interaction_config`에서 앱이 고르는 값이다. 플랫폼의 창 runner가 설정으로 받아 controller에 넘긴다.
    //  - Windows는 `win32::window_config::interaction`, macOS·iOS·Android는 각자의 `application_config::interaction`이다.
    //  - 뜻과 기본값은 `interaction_config`의 같은 이름의 칸과 같다. 시작할 때 정하고 실행 중에는 바꾸지 않는다.
    //  - 플랫폼이 채우는 칸(`double_click_time`·`touch`·`measure_text`·`text_edit_menu`)은 여기 없다. 함께 받으면 앱의 기본값이
    //    시스템 설정과 글꼴 측정기를 덮는다. 터치 몸짓은 runner 설정의 `touch`로 정한다.
    struct interaction_preferences
    {
        float double_click_distance { 4.0f };
        float drag_start_distance { 6.0f };
        std::chrono::milliseconds typeahead_reset_time { 1000 };
        drag_auto_scroll_config auto_scroll {};
        bool double_click_with_modifiers { true };
        bool region_cycle_keys { false };
        focus_removal focus_on_removal { focus_removal::clear };

        [[nodiscard]] bool operator==(const interaction_preferences&) const noexcept = default;
    };

    // 앱이 고른 값을 controller 설정의 같은 이름의 칸에 옮긴다. 플랫폼이 채우는 칸은 건드리지 않는다.
    inline void apply_interaction_preferences(interaction_config& config, const interaction_preferences& preferences) noexcept
    {
        config.double_click_distance = preferences.double_click_distance;
        config.drag_start_distance = preferences.drag_start_distance;
        config.typeahead_reset_time = preferences.typeahead_reset_time;
        config.auto_scroll = preferences.auto_scroll;
        config.double_click_with_modifiers = preferences.double_click_with_modifiers;
        config.region_cycle_keys = preferences.region_cycle_keys;
        config.focus_on_removal = preferences.focus_on_removal;
    }

    // 주 창 밖 표면(popup·보조 창)들의 tree다.
    // 순서는 frame의 순서 그대로다.
    // controller에는 "표면"만 있고 popup인지 창인지 구분이 없다 (multi-window-design.md).
    using surface_tree_list = std::vector<std::pair<std::u8string, std::shared_ptr<const ui_tree>>>;

    // raw input을 tree로 hit test해 액션과 interaction snapshot으로 바꾸는 상태 기계다.
    // input thread가 소유하는 입력 정규화 상태다.
    // 시각은 이벤트에 담긴 timestamp만 사용하므로 test가 결정적이다.
    // policy는 nullptr일 수 있다. 그 경우 텍스트 입력과 앱 정책의 키 처리는 꺼지고, 휠은 표 없는 `route_wheel`이 맡는다.
    //
    // 포인터 이벤트는 surface 표식으로 어느 tree에 hit할지 고른다.
    // 키·문자는 OS 초점을 가진 창(주 또는 보조)이 보낸다 — popup만 초점을 받지 않아
    // 앵커 창이 대신 나른다.
    // 텍스트 초점은 눌린 표면을 기억해(`focused_surface`) 그 표면의 tree에서 잇는다.
    // 그 표면이 keyboard focus를 잃으면 표면 id가 맞을 때만 텍스트 초점을 거둔다.
    // 키도 표식을 싣지만 그것은 **초점이 없을 때의 시작 표면**일 뿐이다 — 논리
    // 초점이 있으면 그것이 이긴다 (key-surface-routing-design.md).
    //
    // 이벤트가 아니라 **tree가 계기인 자리**(가둠 진입·되돌리기)는 실어 올 표식이
    // 없어 활성 표면(`active_surface_`)을 본다. 곧 라우팅은 이벤트가 답하고 진입은
    // 활성 표면이 답한다 — 근거가 둘이 아니라 질문이 둘이다
    // (active-surface-design.md).
    class interaction_controller
    {
    public:
        explicit interaction_controller(interaction_policy* policy = nullptr, interaction_config config = {}) noexcept;

        // 새 tree를 받는다. 마지막 포인터 자리로 hover와 끄는 동안의 놓을 자리를 다시 찾는다.
        //  - 놓을 자리를 찾으며 앱의 콜백(`drop_target::accepts`, 가상 목록의 `accepts_drop`)을 부른다. 그것이 던지면
        //    그대로 나간다 — 입력 pump를 감싼 host가 받아 faulted로 알린다 (`process`와 같은 길이다).
        void set_tree(std::shared_ptr<const ui_tree> tree);
        // 주 창 밖 표면의 tree들을 통째로 바꾼다.
        // 이벤트의 surface가 여기 없는 id면 그 이벤트는 아무것도 맞히지 않는다. 예외는 `set_tree`와 같다.
        void set_surface_trees(surface_tree_list surfaces);
        [[nodiscard]] std::vector<input_action> process(const raw_input_event& event);
        // raw 입력 큐가 넘쳐 이벤트가 잘려 나간 뒤에 부른다 (envelope.sequence의 건너뜀).
        // 유실분에 뗌·이탈 같은 상태 전이가 있었을 수 있으므로 진행 중이던 몸짓을 모두 거둔다 — 남긴 채 틀리면 유령 선택
        // 확장·유령 drop·유령 클릭이 되고, 거둬서 틀리면 다음 누름이 다시 시작할 뿐이다.
        //  - 거두는 것: 마우스·펜·터치의 누름과 끌기(글 칸의 범위 끌기, drag & drop, 손잡이, 스크롤, 확대 보기), 관성,
        //    가운데·뒤로·앞으로 누름, 확대 보기에서 두 번 탭을 기다리던 앞 탭, OS 파일 끌기의 강조, 가장자리 자동 스크롤,
        //    떠 있거나 기다리던 tooltip. 거둔 접촉의 남은 이벤트는 삼킨다.
        //  - 끝을 듣는 손잡이·넘겨받은 컨테이너·넘기던 쪽(`scroll_source::settle`)에는 속도 0으로 끝을 알린다. 시트와 쪽이
        //    끌던 자리에 남지 않고 멈춤점으로 간다.
        //  - 그리던 획은 받은 표본까지로 닫는다 (`ink_phase::end`와 `interrupted`).
        //  - 초점은 건드리지 않는다 — 다음 focus 이벤트가 바로잡는다. 끝을 알린 콜백이 `ui_command::focus_toasts`를
        //    돌려줬을 때만 토스트로 옮긴다.
        // 돌려준 액션은 `process`의 것처럼 내보낸다.
        [[nodiscard]] std::vector<input_action> cancel_dropped_gestures();
        // 실행 중 터치 설정을 바꾼다. 잘못된 값이면 거짓이고 직전 값이 남는다.
        //  - 진행 중 접촉의 거리·시간은 누를 때의 값 그대로다.
        //  - 끈 몸짓이 진행 중이면(스크롤을 끄면 대기·스크롤, 길게 누르기를 끄면 대기)
        //    그 접촉을 취소하고 남은 이벤트를 삼킨다. 다시 켜도 아직 닿아 있는
        //    손가락이 새 접촉이 되지 않는다.
        //  - 손잡이 조작에서 길게 누르기를 끄면 조작은 이어가고 메뉴 후보만 거둔다.
        //  - 거둔 접촉이 쪽을 넘기던 중이면 그 끝(`scroll_source::settle`)은 다음 `process`나 `advance`가 다른 액션보다 앞서
        //    낸다. 그때까지 `next_deadline`은 이미 지난 시각을 답한다.
        //  - 스크롤·관성을 끄면 진행 중 관성을 멈춘다. 관성만 끄면 직접 스크롤은 이어간다.
        bool set_touch_config(const touch_gesture_config& config) noexcept;
        // 이벤트 없이 시간이 흘러야 일어날 다음 판정의 시각이다 (터치 길게 누르기·관성 스크롤·끄는 동안의
        // 가장자리 자동 스크롤, 설정 변경이 거둔 접촉의 끝 알림).
        // 없으면 기다릴 것이 없다.
        //  - controller는 시계를 조회하지 않는다. 입력 pump가 이 시각까지만 기다렸다가
        //    `advance`로 지금 시각을 알린다 — test는 시각을 손으로 정한다.
        [[nodiscard]] std::optional<std::chrono::steady_clock::time_point> next_deadline() const noexcept;
        // 지금 시각까지 흘러 생긴 판정을 실행한다. 길게 누르기가 차면 손을 떼기 전에
        // 우클릭 액션을 내고, 손을 뗀 뒤에는 관성 스크롤의 변화량을 낸다. 끄는 동안 가장자리에
        // 머물면 그 창의 스크롤과 (손잡이면) 같은 자리의 `on_move`를 낸다.
        [[nodiscard]] std::vector<input_action> advance(std::chrono::steady_clock::time_point now);
        // 새 tree를 받은 뒤에 부른다. 초점을 가진 여러 줄 칸의 caret이나 글이 **바뀌었으면** caret이 선 줄을
        // 그 칸의 흘리는 창 안으로 들이는 스크롤 메시지를 낸다 (`text_area_element`).
        //  - 편집은 logic이 적용한 뒤에야 caret 자리가 정해지므로 그 결과가 실린 tree에서 한다.
        //  - 바뀌지 않았으면 아무것도 내지 않는다. 휠로 caret에서 멀리 흘린 frame이 되돌아가지 않는 것이 그래서다.
        //  - 돌려준 액션은 `process`의 것처럼 내보낸다. 입력 pump가 tree를 받을 때마다 부른다.
        [[nodiscard]] std::vector<input_action> follow_text_caret();
        // 새 tree를 받은 뒤에 부른다. 키로 순서를 바꾼 초점 항목이 **자리를 옮겼으면** 보이게 들이는 메시지를 낸다
        // (`interaction_policy::on_focus_moved`). 초점은 같은 id를 따라가므로 옮겨지지 않는다.
        //  - 입력 pump가 tree를 받을 때마다 부른다.
        [[nodiscard]] std::vector<input_action> follow_moved_item();
        // 새 tree를 받은 뒤 머무름과 hover 영역을 다시 본다. 포인터가 머문 채 덮개가 서거나 영역이 사라졌으면
        // 끝·나감을, 영역이 새로 섰으면 들어옴을 낸다 (hover-dwell-design.md). 입력 pump가 tree를 받을 때마다 부른다.
        //  - 잉크 캔버스가 쥔 접촉의 캔버스(나 그 표면)가 새 tree에서 사라졌으면 여기서 `cancel`을 낸다 (ink-design.md).
        //    표면이 사라지면 그 접촉의 이벤트가 더 오지 않아, 다음 이동을 기다리면 진행 중 획이 남는다.
        [[nodiscard]] std::vector<input_action> refresh_hover_tracking();
        [[nodiscard]] const interaction_snapshot& snapshot() const noexcept;
        // 마지막으로 처리한 키를 누가 받았는가다 (`process`의 키 이벤트).
        //  - 라이브러리의 소비자(키 잡기 칸·메뉴·초점 이동·텍스트 칸·값·묶음·키 handler·가둠·기본 버튼)가 가져갔거나
        //    앱 정책(`interaction_policy::on_key`)이 액션을 하나라도 돌려줬으면 참이다. 앱이 쓰지 않은 순서 바꾸기 키를
        //    초점 항목이 받았을 때도 참이다.
        //  - 아무도 가져가지 않았으면 거짓이다 — 열린 메뉴가 갖지 않은 키를 삼킨 것도 받은 것이 아니다.
        //  - 플랫폼이 그 키의 뒷처리(Win32 Alt 조합의 `WM_SYSCHAR`)를 기본 처리에 넘길지 가르는 값이다.
        [[nodiscard]] bool last_key_handled() const noexcept
        {
            return key_handled_;
        }

    private:
        // `follow_text_caret`이 마지막으로 본 caret이다. 같은 칸·같은 글·같은 caret이면 다시 들이지 않는다.
        struct followed_caret
        {
            ui_element_id input {};
            std::size_t caret { 0 };
            // 넘겨 접은 자리에서 윗줄 끝과 아랫줄 처음은 offset이 같다 — 둘 사이를 오가도 따라가게 함께 본다.
            bool upstream { false };
            std::size_t text_hash { 0 };

            [[nodiscard]] bool operator==(const followed_caret&) const = default;
        };
        // 포인터 동작의 순간에 눌려 있던 수식 키다 (`ui_action_context`의 control·shift·alt).
        // 이벤트에서 꺼내 문맥으로 옮기기까지 셋을 함께 나른다.
        struct modifier_keys
        {
            bool control { false };
            bool shift { false };
            bool alt { false };
        };

        template<typename event_type>
        [[nodiscard]] static modifier_keys modifiers_of(const event_type& event) noexcept
        {
            return { event.control, event.shift, event.alt };
        }

        // 실행 문맥이다. 지금의 키보드 초점(`ui_action_context::focused`)을 함께 싣는다.
        [[nodiscard]] ui_action_context action_context(const ui_element_id& element, float x, float y, modifier_keys modifiers, action_origin origin = action_origin::pointer) const;

        // 터치 접촉 하나의 판정 단계다.
        enum class touch_phase
        {
            // 탭·길게 누르기·스크롤·끌기 중 무엇이 될지 아직 모른다.
            pending,
            panning,
            view_pan,
            pinching,
            // 일반 drag & drop이다 (`snapshot_.drag`가 선다).
            dragging,
            // 누르는 즉시 시작하는 전용 조작이다 (`pointer_drag_target`).
            handle,
            // 안쪽 창의 끝에서 바깥 컨테이너(시트)가 넘겨받은 끌기다 (`pan_handoff_target`).
            handoff,
        };

        // 터치 접촉 하나의 길게 누르기다.
        enum class long_press_state
        {
            // 아직 시간이 차지 않았다.
            waiting,
            // 누르고 있는 동안 우클릭을 냈다. 그 뒤의 이동·뗌은 삼킨다.
            fired,
            // 시간이 찼지만 대상에 우클릭 액션이 없었다. 뗌은 그냥 탭이다.
            unavailable,
        };

        // 확대 보기를 끄는 접촉 하나의 경계 기록이다 (경계 쓸기).
        //  - 누를 때 보기가 준 `pan_room`으로 보낸 이동을 차례로 견줘 옮겨진 몫과 막힌 몫을 쌓는다.
        //  - 최근 표본으로 뗄 때의 속도를 잰다. 시각은 이벤트의 것이다 (controller는 시계를 보지 않는다).
        // 접촉이 지나온 이동이다. 놓는 순간의 속도를 잰다 — 마지막 100ms의 표본만 남긴다.
        struct motion_track
        {
            struct sample
            {
                std::chrono::steady_clock::time_point time {};
                float x { 0.0f };
                float y { 0.0f };
            };
            std::vector<sample> samples {};

            // 이동 하나를 더하고 그 시각에서 100ms보다 오래된 표본을 버린다.
            void add(std::chrono::steady_clock::time_point time, float x, float y);
            // `time`에서 100ms 안에 남은 표본의 처음과 끝으로 잰 속도다 (초당 물리 픽셀). 둘보다 적으면 0이다.
            [[nodiscard]] drag_velocity velocity_at(std::chrono::steady_clock::time_point time) const noexcept;
        };

        struct view_edge_track
        {
            std::function<zoom_point(zoom_point offset, zoom_point delta)> pan_room {};
            zoom_point moved {};
            zoom_point blocked {};
            motion_track motion {};
            // 핀치가 한 번이라도 섞였다. 그 접촉은 알리지 않는다.
            bool pinched { false };
        };

        // 확대 보기에서 탭으로 끝난 접촉 하나다. 다음 탭이 이것과 짝을 이루면 두 번 탭 확대다.
        struct view_tap
        {
            ui_element_id view {};
            std::u8string surface {};
            // 뗀 시각과 자리다. 다음 탭의 누름이 이 시각부터 더블 클릭 시간 안이어야 한다.
            std::chrono::steady_clock::time_point time {};
            float x { 0.0f };
            float y { 0.0f };
        };

        // 보통 조작은 한 접촉이다. 같은 확대 보기의 핀치만 둘째 접촉을 품는다.
        //  - 쥐지 않은 id의 이동·뗌·취소는 무시한다. 핀치 뒤 남은 접촉은
        //    이동만 잇고 새 누름·탭으로 승격하지 않는다.
        //  - `clear_press`가 지우지 않는다. 누름이 스크롤로 바뀌어도 접촉은 남는다.
        struct touch_contact
        {
            std::uint32_t id { 0 };
            std::u8string surface {};
            // 누를 때의 값이다. 진행 중에 설정이 바뀌어도 판정 기준은 그대로다.
            touch_gesture_config config {};
            float scale { 1.0f };
            std::chrono::steady_clock::time_point pressed_at {};
            float start_x { 0.0f };
            float start_y { 0.0f };
            float last_x { 0.0f };
            float last_y { 0.0f };
            // 이 접촉의 이동이다. 스크롤·손잡이·넘겨받은 끌기를 놓을 때 속도를 잰다.
            motion_track motion {};
            // 누른 자리에서 가장 멀리 간 거리(논리 픽셀)다.
            // 돌아와도 줄지 않는다 — 한 번 허용치를 넘은 접촉은 탭도 길게 누르기도 아니다.
            float max_distance { 0.0f };
            touch_phase phase { touch_phase::pending };
            // 아직 스크롤로 바뀔 수 있는가. 시간 창이 지났거나 축에 맞는 후보가
            // 없다고 판정되면 닫힌다.
            bool pan_open { false };
            // 전용 조작이 실제 이동 액션을 냈다. 그 뒤로는 길게 누르기가 아니다.
            bool moved_action { false };
            long_press_state long_press { long_press_state::waiting };
            std::optional<pan_target> pan {};
            ui_element_id view {};
            struct second_contact
            {
                std::uint32_t id { 0 };
                float x { 0.0f };
                float y { 0.0f };
                // 두 접촉의 선이 돈 각도의 부호째 합이다 (도). 문턱을 넘기 전에만 쌓는다.
                float rotation_sum { 0.0f };
                // 합이 문턱에 닿아 회전이 섰다. 그 쌍이 끝날 때까지 유지한다 (쌍의 것이라 하나를 떼면 둘 다 지워진다).
                bool rotating { false };
            };
            std::optional<second_contact> second {};
            // 누른 자리의 활성 element다. 없으면 빈 곳(또는 비활성)을 누른 것이다.
            ui_element_id target {};
            // 누를 때 대상이 펼쳐 있었으면 그 표면의 tree다 (`pressed_open_tree_`의 터치 짝). 탭은 이 tree의 액션을 낸다.
            //  - 접촉에 둔다. 탭이 확정되기 앞에서 `clear_press`가 불리고, 접촉은 뗌·취소와 함께 버려진다.
            std::shared_ptr<const ui_tree> open_tree {};
            // 경계 쓸기를 알리는 확대 보기 위의 접촉이면 그 기록이다.
            std::optional<view_edge_track> edge {};
            // 둘째 손가락이 한 번이라도 합류했다. 핀치가 섞인 접촉은 탭이 아니다.
            bool pinched { false };
            // 끌기를 넘겨받은 컨테이너와 그 축이다 (`touch_phase::handoff`).
            ui_element_id handoff {};
            scroll_axis handoff_axis { scroll_axis::vertical };
            // 마지막 이벤트(누름·이동·뗌)의 수식 키다. 이벤트 없이 시간이 차는 길게 누르기와 취소가 이 값을 쓴다.
            modifier_keys modifiers {};
        };

        // 접촉을 놓은 뒤에도 스크롤의 임자와 누른 자리는 그대로다.
        // 콜백은 저장하지 않고 매 갱신에서 최신 tree로 다시 찾는다.
        struct inertial_pan
        {
            ui_element_id id {};
            std::u8string surface {};
            scroll_axis axis { scroll_axis::vertical };
            float x { 0.0f };
            float y { 0.0f };
            float velocity { 0.0f };
            std::chrono::steady_clock::time_point updated_at {};
        };

        [[nodiscard]] std::vector<input_action> advance_inertia(std::chrono::steady_clock::time_point now);
        // 이벤트 하나의 판정이다 (`process`의 몸).
        [[nodiscard]] std::vector<input_action> process_event(const raw_input_event& event);
        // 터치 길게 누르기·관성의 다음 판정 시각이다 (자동 스크롤을 뺀 `next_deadline`).
        [[nodiscard]] std::optional<std::chrono::steady_clock::time_point> gesture_deadline() const noexcept;
        // 자동 스크롤의 다음 흐름 시각이다. 흘릴 창이 없으면 없다.
        [[nodiscard]] std::optional<std::chrono::steady_clock::time_point> auto_scroll_deadline() const noexcept;
        // 끄는 포인터의 자리가 바뀌었다 (이동·끌기의 시작). 흘릴 창을 다시 정한다.
        void track_auto_scroll(const std::u8string& surface, float x, float y, std::chrono::steady_clock::time_point time);
        // 흐를 시각이 지났으면 흐른 시간만큼 창을 흘리고, 손잡이면 같은 자리의 `on_move`를 다시 부른다.
        [[nodiscard]] std::vector<input_action> advance_auto_scroll(std::chrono::steady_clock::time_point now);
        // 자동 스크롤이 매인 끌기가 끝났으면 거둔다.
        void settle_auto_scroll() noexcept;
        // 끝에 닿아 멈춘 흐름을 새 tree로 다시 본다. 앱이 항목을 덧붙여 끝이 물러났으면 포인터가 멈춰 있어도 다시 흐른다.
        void resume_auto_scroll();
        // 끄고 있는 손잡이의 handler다. 손잡이가 사라졌거나 덮였으면 없다 (그 끌기는 끊긴다).
        //  - 자동 스크롤을 켠 손잡이는 내용과 함께 흐르므로 누른 자리가 아니라 id·사용 가능·가둠으로 본다. 창 밖으로
        //    흘러 지어지지 않았으면(가상 목록) 흘리던 창이 남아 있는 동안 끌기를 시작할 때 쥐어 둔 handler로 잇는다.
        [[nodiscard]] const pointer_drag_target* live_drag_handler(const ui_tree* tree, const ui_element_id& id, float x, float y) const;
        [[nodiscard]] std::vector<input_action> process_touch_press(const pointer_pressed_event& event);
        [[nodiscard]] std::vector<input_action> process_touch_move(const pointer_moved_event& event);
        [[nodiscard]] std::vector<input_action> process_touch_release(const pointer_released_event& event);
        [[nodiscard]] std::vector<input_action> process_cancel(const pointer_cancelled_event& event);
        // 탭으로 확정된 뗌이다 (클릭·더블 탭·caret·길게 누르기).
        [[nodiscard]] std::vector<input_action> finish_touch_tap(const touch_contact& contact, const pointer_released_event& event);
        // 길게 누르기의 우클릭을 실행한다. 액션이 나가면 그 접촉의 설정대로 햅틱을 앞에 붙인다.
        //  - 누르고 있는 동안(`advance`)과 pump보다 뗌이 먼저 온 두 자리(탭, 손잡이)가 함께 쓴다 — 셋 중 하나에서
        //    햅틱을 잊으면 같은 몸짓이 입력 큐의 사정에 따라 울리기도 하고 안 울리기도 한다.
        [[nodiscard]] std::vector<input_action> run_long_press(const touch_contact& contact, const ui_element& target, float x, float y);
        [[nodiscard]] bool has_long_press_action(const ui_element& target) const;
        [[nodiscard]] std::optional<pan_target> resolve_pan(const ui_tree& tree, float x, float y, scroll_axis axis);
        // 진행 중인 터치 접촉을 액션 없이 거둔다.
        void cancel_touch() noexcept;
        // 끌기를 쥔 터치 접촉이 끝난다 (뗌·취소·유실·새 누름의 인계). 넘겨받은 컨테이너의 `release`, 손잡이의 `on_release`다.
        //  - `velocity`는 놓은 순간의 속도다. 뗌이 아니면 0을 넘긴다.
        [[nodiscard]] std::vector<input_action> end_touch_drag(const touch_contact& contact, float x, float y, drag_velocity velocity, float final_delta = 0.0f);
        // `set_touch_config`가 거두고 아직 알리지 않은 접촉의 끝을 꺼낸다. 없으면 비어 있다.
        [[nodiscard]] std::vector<input_action> take_ended_touch();
        // 마우스·펜이 쥔 손잡이 끌기가 끝난다 (뗌·취소·입력 큐 유실·새 누름의 인계). 손잡이의 `on_release`다. 끝 상태를
        // 지우기 전에 부른다 — 누른 표면으로 손잡이를 찾는다.
        [[nodiscard]] std::vector<input_action> end_pointer_drag(float x, float y, drag_velocity velocity, modifier_keys modifiers) const;
        // 마우스·펜 손잡이 끌기의 뗌이 손잡이의 두 번 누르기를 이루면 그 액션이다. 짝 상태(`last_click_*`)를 갱신한다.
        [[nodiscard]] std::vector<input_action> pointer_drag_double_click(const pointer_released_event& event);
        // 보기에 보낸 이동 하나와 그 시각의 자리를 경계 기록에 더한다.
        static void record_view_pan(view_edge_track& edge, zoom_point delta, std::chrono::steady_clock::time_point time, float x, float y);
        // 접촉이 끝났다. 경계 쓸기의 기준을 넘었으면 보기의 메시지를 돌려준다.
        [[nodiscard]] static std::optional<input_action> finish_view_edge(const view_edge_track& edge, const ui_element& owner);
        // 확대 보기 위에서 탭으로 끝난 접촉이다. 앞의 탭과 짝을 이루면 보기의 두 번 탭 액션이고, 아니면 이 탭을 첫
        // 탭으로 적고 nullopt다. 보기가 두 번 탭 확대를 켜지 않았으면 적지도 않는다.
        [[nodiscard]] std::optional<std::vector<input_action>> view_double_tap(const touch_contact& contact, const pointer_released_event& event);
        // 마우스·펜 조작을 액션 없이 거둔다. OS 파일 끌기는 별도 소유권이다.
        void cancel_pointer_gesture() noexcept;
        // 마우스·펜의 진행 중 몸짓이 있는가 (누름·텍스트 끌기·전용 조작·내부 끌기).
        [[nodiscard]] bool pointer_gesture_active() const noexcept;
        // 누른 element로 초점을 옮기거나 거둔다 (마우스는 누를 때, 터치는 탭이 확정될 때).
        void apply_press_focus(const ui_tree& tree, const ui_element* hit, const std::u8string& surface, std::chrono::steady_clock::time_point time);
        // 끄는 포인터가 놓인 자리다 (multi-window-design.md).
        //  - `outside`면 이 앱의 어느 표면 위도 아니다. 그때 `surface`는 끌기를 시작한 표면이고 좌표는 그 표면 기준이다
        //    (창 밖의 값) — 가장자리 자동 스크롤이 창 밖으로 끌고 나간 목록을 계속 흘리는 것이 이 좌표다.
        struct drag_location
        {
            std::u8string surface {};
            float x { 0.0f };
            float y { 0.0f };
            bool outside { false };
        };
        // 이동·뗌이 실은 자리를 끄는 포인터의 자리로 옮긴다.
        //  - 플랫폼이 포인터 밑을 다시 찾아 실었으면(`pointer_over`) 그것이 답이다. 다른 창 위면 그 창의 좌표다.
        //  - 싣지 않았으면 이벤트의 표면과 좌표가 답이고, 그 표면 tree의 root 밖이면 창 밖으로 본다.
        template<typename event_type>
        [[nodiscard]] drag_location locate_drag(const event_type& event) const;
        // 끌기를 세운다. 놓을 자리 없이 끝날 때 알릴 곳(`drag_source::on_unclaimed_drop`)을 함께 쥔다.
        void begin_drag(const drag_source& source, const ui_action_context& context, float x, float y, const std::u8string& surface);
        // 끌리는 그림의 자리와 수락 중인 drop 대상을 갱신한다. 놓을 자리는 포인터가 놓인 표면의 tree에서 찾는다.
        void update_drag(const drag_location& at);
        // 새 tree를 받았다. 포인터가 멈춰 있어도 그 자리의 놓을 자리를 다시 찾는다.
        void relocate_drag();
        // 끌기를 놓는다. 수락하는 대상 위에서만 drop 액션이 나간다.
        // 받는 대상이 없고 불투명 표면이 가리지도 않은 자리면 끌기를 시작한 쪽의 `on_unclaimed_drop`을 부른다.
        [[nodiscard]] std::vector<input_action> finish_drag(const drag_location& at, modifier_keys modifiers, std::optional<screen_point> screen);
        // 내부 끌기를 액션 없이 거둔다 (취소). 쥐어 둔 알림 곳도 함께 놓는다.
        void abandon_drag() noexcept;
        [[nodiscard]] std::optional<text_input_target> text_target(ui_element_kind kind) const;
        [[nodiscard]] input_action text_edit_action(text_input_target target, text::text_edit_command command, bool extend = false) const;
        [[nodiscard]] std::vector<input_action> process_move(const pointer_moved_event& event);
        [[nodiscard]] std::vector<input_action> process_press(const pointer_pressed_event& event);
        [[nodiscard]] std::vector<input_action> process_release(const pointer_released_event& event);
        void process_file_drag_entered(const file_drag_entered_event& event);
        void process_file_drag_moved(const file_drag_moved_event& event);
        [[nodiscard]] std::vector<input_action> process_key(const key_pressed_event& event);
        // 보조 기술이 청한 초점이다 (UIA의 SetFocus).
        // 그 표면의 tree에서 요소를 찾아 **자리인 것만** 세운다 — Tab이 서지 않는
        // 곳에는 보조 기술도 서지 않는다.
        //  - 가둠(modal) 밖인지는 여기서 묻지 않는다. 그 판정은
        //    `update_focus`의 거둠 한 곳에 있고, 경로마다 흩어 두지 않는 것이
        //    그쪽의 계약이다 (modal-dialog-design.md). 청하는 쪽(provider)이
        //    닿을 수 없는 자리를 미리 거절한다 (accessibility-action-design.md).
        //  - 되살리기는 저절로 따라온다. `process`가 초점의 전후를 한 곳에서
        //    견줘 `on_focus_moved`를 부른다 (focus-reveal-design.md).
        [[nodiscard]] std::vector<input_action> process_access_focus(const access_focus_event& event);
        // 메뉴 container가 있는 표면과 그 tree다.
        // 메뉴가 닫혀 있으면 `tree`가 nullptr다.
        [[nodiscard]] const menu_element* hovered_menu() const noexcept;
        // `parent`가 `parent_surface`에서 연 하위 메뉴다. 그 tree가 아직(또는 더는) 없으면 nullptr다.
        [[nodiscard]] const menu_element* open_child_menu(const menu_element& parent, const std::u8string& parent_surface) const noexcept;
        [[nodiscard]] std::optional<std::chrono::steady_clock::time_point> submenu_deadline() const noexcept;
        // 머무름이 찰 시각이다. 재는 중이 아니면 없다.
        [[nodiscard]] std::optional<std::chrono::steady_clock::time_point> dwell_deadline() const noexcept;
        // 이벤트를 처리한 뒤 머무름의 임자·누름을 다시 본다. 끝·취소의 액션을 `actions`에 더한다.
        //  - `event`가 없으면 새 tree를 받은 뒤다 (덮개가 서서 hover가 옮았을 수 있다).
        void update_dwell(const raw_input_event* event, std::vector<input_action>& actions);
        // 이벤트를 처리한 뒤 포인터가 든 hover 영역을 다시 본다. 들어옴·나감의 액션을 `actions`에 더한다.
        void update_hover_regions(const raw_input_event& event, std::vector<input_action>& actions, bool report_move = true);
        void flush_hover_moves(std::chrono::steady_clock::time_point now, std::vector<input_action>& actions);
        // hover 시계가 이미 발화한 항목·표면·시각이다 (열었든 형제 자식을 닫았든). 같은 머묾에서 거듭 내지 않는다.
        ui_element_id opened_hover_ {};
        std::u8string opened_hover_surface_ {};
        std::optional<std::chrono::steady_clock::time_point> opened_hover_at_ {};
        struct menu_location
        {
            const ui_tree* tree { nullptr };
            // 비어 있으면 주 창이다 (표면 표식의 통상 규칙).
            std::u8string surface {};
            // 그 tree의 메뉴다. 찾을 때 이미 훑은 값이라 쓰는 쪽이 다시 훑지 않는다.
            const menu_element* menu { nullptr };
        };

        // 컨텍스트 메뉴가 열린 동안의 키 처리다.
        // ↑/↓는 활성 항목 사이를 오가고 Enter는 강조 항목의 클릭 액션을 실행하며 Esc는 닫는다.
        // 메뉴가 갖는 키(↑/↓/Enter/Esc)면 그 결과고, 아니면 nullopt라 호출자가
        // 메뉴 안의 텍스트 박스에게 넘긴다.
        //  - 강조를 세우면 그 메뉴가 사는 표면도 함께 세운다 (`menu_surface`).
        //  - `bar`는 이 메뉴를 연 메뉴 막대다 (열린 막대가 없으면 nullptr). 깊이 0에서 메뉴가 쓰지 않은 ←/→와 Esc가 막대로 간다.
        [[nodiscard]] std::optional<std::vector<input_action>> process_menu_key(const key_pressed_event& event, const menu_kinds& kinds, const menu_location& host, const menu_bar_element* bar);
        // 막대에서 연 메뉴 안의 접근 키다 (`menu_item_config::access_key`). 맞는 항목이 없거나 막대가 쉬면 nullopt다.
        [[nodiscard]] std::optional<std::vector<input_action>> process_menu_access_key(const key_pressed_event& event, const menu_kinds& kinds, const menu_location& host);
        // 키를 받을 메뉴 막대와 그 표면이다 (docs/menu-bar-design.md). 없으면 `bar`가 nullptr다.
        struct menu_bar_location
        {
            const menu_bar_element* bar { nullptr };
            std::u8string surface {};
        };
        // 키가 온 표면의 tree가 먼저이고 없으면 초점 표면의 tree다.
        [[nodiscard]] menu_bar_location key_menu_bar(const std::u8string& surface) const;
        // 활성 표면의 tree가 먼저이고 없으면 주 tree다. 키 없이 막대를 보는 자리(tree 교체·누름·창 비활성)가 쓴다.
        [[nodiscard]] menu_bar_location shown_menu_bar() const;
        // 메뉴 container가 있는 자리다.
        // 주 tree와 popup tree를 차례로 보고 없으면 tree가 nullptr다 (메뉴가 닫혀 있다).
        [[nodiscard]] menu_location find_menu(const menu_kinds& kinds) const;
        [[nodiscard]] std::vector<input_action> run_trigger(const ui_element& element, ui_trigger trigger, float x, float y, modifier_keys modifiers, action_origin origin = action_origin::pointer);
        // 누른 element가 펼쳐 있고 누를 수 있으면 그 표면의 tree다 (`pressed_open_tree_`). 아니면 비어 있다.
        //  - 누름이 popup을 닫았고(`pointer_pressed_event::closed_popup`) element가 지금 tree에서 접혀 있으면, 직전 tree
        //    (`prior_tree_`)에서 같은 element가 펼쳐 있고 누를 수 있을 때 그 tree다. 닫힌 frame이 누름보다 먼저 온 경우다.
        [[nodiscard]] std::shared_ptr<const ui_tree> open_press_tree(const pointer_pressed_event& event, const ui_element& hit) const;
        // 그 표면의 직전 tree다 (`prior_tree_`, `prior_surface_trees_`). 없으면 nullptr다.
        [[nodiscard]] std::shared_ptr<const ui_tree> prior_surface_tree(const std::u8string& surface) const;
        // 클릭이 선 뗌의 왼쪽 클릭이다. `pressed_tree`에 같은 id의 element가 있으면 그것의 액션이고, 없으면 `hit`의 것이다.
        [[nodiscard]] std::vector<input_action> run_left_click(const ui_element& hit, const ui_tree* pressed_tree, float x, float y, modifier_keys modifiers);
        // 칸으로 넘기는 창(`scroll_source::step`)의 휠이다. 그런 창이 아니면 nullopt다.
        [[nodiscard]] std::optional<std::vector<input_action>> step_wheel(const ui_tree& tree, const mouse_wheel_event& event);
        // 초점을 가진 텍스트 박스의 키 처리다.
        // 그 박스가 소비한 키만 값을 돌려주고, 아니면 nullopt라 기존 키 경로가 이어진다.
        [[nodiscard]] std::optional<std::vector<input_action>> process_text_input_key(const key_pressed_event& event);
        // 초점을 가진 박스의 선택을 클립보드로 넘기는 요청이다.
        // `erase`면 지우기까지 함께 낸다 (잘라내기).
        // 선택이 없으면 빈 목록이다.
        [[nodiscard]] std::vector<input_action> copy_focused_selection(text_input_target target, bool erase) const;
        // 초점을 가진 텍스트 박스의 글이다. 없으면 nullopt다.
        [[nodiscard]] std::optional<text_input_snapshot> focused_text_input() const;
        // 초점을 가진 활성 element의 키 잡기 역할이다 (`ui_element::set_key_capture`). 없으면 nullptr다.
        [[nodiscard]] const key_capture_target* focused_key_capture() const;
        // 초점을 가진 박스에서 낱말 하나를 지운다 (Ctrl+Backspace·Ctrl+Delete). 암호 칸은 그쪽 끝까지다.
        [[nodiscard]] std::vector<input_action> delete_word(text_input_target target, bool left) const;
        // 포인터 (x, y)를 그 텍스트 박스의 caret 자리로 옮기는 편집 동작이다.
        [[nodiscard]] std::vector<input_action> place_text_caret(const ui_element& element, float x, float y, bool extend, bool select_word) const;
        // 초점을 가진 텍스트 박스의 element다. 없으면 nullptr다.
        [[nodiscard]] const ui_element* focused_text_element() const;
        // 여러 줄 칸의 caret을 줄 단위로 옮긴다 (↑·↓·Page Up·Page Down·Home·End).
        //  - `rows`는 옮길 줄 수다 (위가 음수). 0이면 caret이 선 줄 안에서 `to_line_end`쪽 끝으로 간다.
        [[nodiscard]] std::vector<input_action> move_text_caret_by_lines(const text_input_snapshot& value, float rows, bool to_line_end, bool extend) const;
        // surface가 가리키는 tree다.
        // 비어 있으면 주 tree고, 모르는 표면 id면 nullptr다.
        [[nodiscard]] const ui_tree* surface_tree(const std::u8string& surface) const noexcept;
        // `moved`는 포인터가 실제로 움직였는가다. 거짓이면(tree 재판정) hover만 옮기고
        // tooltip 시계는 세우지 않는다.
        void update_hover(float x, float y, std::chrono::steady_clock::time_point time, bool moved);
        // hover 대상 위의 포인터 자리를 tooltip을 놓을 자리로 남긴다 (`interaction_snapshot::hover_point`).
        void record_hover_point(const ui_element* hit, float x, float y, std::chrono::steady_clock::time_point time, bool moved);
        [[nodiscard]] bool update_tooltip(float x, float y, std::chrono::steady_clock::time_point time, const std::u8string& surface, float scale);
        [[nodiscard]] std::optional<std::vector<input_action>> process_tooltip_event(const raw_input_event& event);
        void dismiss_tooltip() noexcept;
        // 지금 포인터 자리의 tooltip 임자다. 누름을 통과시키는 칸이 쥐었으면 그것, 아니면 hover다.
        [[nodiscard]] const ui_element_id& tooltip_owner_id() const noexcept;
        std::shared_ptr<const ui_tree> tooltip_pressed_content_ {};
        pointer_button tooltip_pressed_button_ { pointer_button::left };
        void clear_press() noexcept;
        // 사라진 표면에서 시작한 누름·끌기를 거둔다.
        // 표면 목록을 받은 **직후**에 부른다 — 그 표면에서 시작한 몸짓은 끝낼
        // 계기(뗌)가 그 표면 id로 오므로 아무도 거두지 못하고, 남은 끌기 대상이
        // 그 다음 포인터 이동을 통째로 삼킨다 (multi-window-design.md).
        void clear_gone_surface_gestures() noexcept;
        // 초점을 가진 컨트롤을 실행하는 키다 (Space·Enter).
        // 실행했으면 그 액션들이고, 아니면 nullopt라 기존 키 경로가 이어진다.
        //  - 초점이 텍스트 칸이면 Space는 빈 목록으로 **삼키고**(글자다) Enter는
        //    nullopt로 **흘려보낸다**(기본 버튼이 받아야 한다).
        [[nodiscard]] std::optional<std::vector<input_action>> process_activation_key(const key_pressed_event& event);
        // 지금 초점을 가진 element가 Tab을 자기 것으로 쓰는가.
        [[nodiscard]] bool focus_takes_tab() const;
        // 초점이 묶음 안일 때의 화살표다.
        // 방향이 맞으면 항목을 옮기고, 아니면 nullopt라 키가 앱 정책으로 흐른다.
        // 텍스트 박스가 초점을 갖지 않은 문자 입력이다.
        // 묶음 안이면 그 글자로 항목을 찾고, 아니면 아무 일도 하지 않는다.
        [[nodiscard]] std::vector<input_action> process_typeahead(const character_typed_event& event);
        [[nodiscard]] std::optional<std::vector<input_action>> process_group_key(const key_pressed_event& event);
        // 초점을 가진 element가 키로 **자기 값**을 바꾼다 (막대·스크롤 막대·손잡이).
        // 그 element가 가져간 키만 값이고, 아니면 nullopt라 묶음·앱 정책으로 이어진다.
        //  - 묶음보다 **앞**이다. 초점이 선 element 자신의 키 쓰임이 감싼 묶음보다
        //    앞선다 — 텍스트 박스를 묶음 앞에 둔 것과 같은 규칙이다. 뒤에 두면
        //    목록이나 선택 묶음 안에 놓인 막대가 Home/End를 통째로 빼앗긴다
        //    (묶음은 축이 서 있기만 하면 Home/End를 자기 것으로 본다).
        [[nodiscard]] std::optional<std::vector<input_action>> process_step_key(const key_pressed_event& event);
        // 더 안쪽이 소비하지 않은 키를 초점 element부터 root까지 차례로 묻는다 (`key_handler`).
        // 처음 답한 처리기의 결과고, 아무도 답하지 않으면 nullopt라 키가 계속 흐른다.
        [[nodiscard]] std::optional<std::vector<input_action>> process_handler_key(const key_pressed_event& event);
        // 가둠(modal)이 떠 있을 때의 Esc다.
        // 가둠의 dismiss 액션이 있으면 그 결과고, 없으면 nullopt라 키가 앱 정책으로 흐른다.
        [[nodiscard]] std::optional<std::vector<input_action>> process_dismiss_key(const key_pressed_event& event);
        // 초점이 받지 못한 Enter다.
        // 지금 범위의 기본 버튼이 있으면 그 클릭이고, 없으면 nullopt라 키가 앱 정책으로 흐른다.
        [[nodiscard]] std::optional<std::vector<input_action>> process_default_key(const key_pressed_event& event);
        // 앱 정책이 쓰지 않은 순서 바꾸기 키다 (`key_reorder_target`, keyboard-reorder-design.md).
        // 초점 요소가 옮길 수 없으면 nullopt다.
        [[nodiscard]] std::optional<std::vector<input_action>> process_reorder_key(const key_pressed_event& event);
        // 키보드로 옮긴 초점을 세운다 (테를 켠다).
        // 시각이 비면 caret 깜빡임의 기준이 없다는 뜻이다 — 이벤트가 아니라 tree가
        // 계기인 자리(가둠 진입)가 그렇다. 두 소비자(caret 그리기·`next_update`)가
        // 이미 빈 값을 옳게 다룬다 (focus-entry-design.md).
        void set_keyboard_focus(const std::u8string& surface, const ui_element_id& id, std::optional<std::chrono::steady_clock::time_point> time);
        // 초점을 한 칸 옮긴다 (Tab·Shift+Tab).
        // 옮길 자리가 없으면 거짓이라 키가 앱 정책으로 흐른다.
        //  - `key_surface`는 그 키를 나른 표면이다. 초점이 **없을 때만** 쓰는
        //    시작점이고, 초점이 있으면 그 초점의 표면에서 돈다
        //    (key-surface-routing-design.md).
        [[nodiscard]] bool move_focus(bool forward, const std::u8string& key_surface, std::chrono::steady_clock::time_point time);
        [[nodiscard]] bool move_focus_region(bool forward, const std::u8string& key_surface, std::chrono::steady_clock::time_point time);
        void clear_focus() noexcept;
        void update_focus();
        // 옛 초점(`before`, `before_surface`)이 떠난 가지들의 `focus_leave_action`이다 (안쪽부터).
        // 지금 초점이 그대로면 비어 있다. `process`의 전후 비교와, 그 비교가 세지 않는 두 자리(터치 길게 누름,
        // 토스트로 가는 명령을 받는 `settle_toast_focus`)에서만 부른다.
        [[nodiscard]] std::vector<input_action> focus_leave_actions(const ui_element_id& before, const std::u8string& before_surface, action_origin origin = action_origin::pointer) const;

        interaction_policy* policy_ { nullptr };
        interaction_config config_ {};
        std::shared_ptr<const ui_tree> tree_ {};
        surface_tree_list surface_trees_ {};
        // `set_tree`·`set_surface_trees`가 갈아 끼우기 전의 tree다 (menu-focus-fixes-design.md의 X-4, 결정 4).
        //  - 표면은 popup 밖 누름에서 닫자는 메시지를 앱에 먼저 내고 누름을 입력 thread에 넣는다. 앱이 닫힌 frame을 먼저
        //    게시하면 누름이 올 때 여는 element는 이미 접혀 있어, 그 누름이 닫았는지를 지금 tree로는 알 수 없다.
        //  - popup을 닫은 누름(`pointer_pressed_event::closed_popup`)만 이 tree를 본다. 다음 교체 때 바뀌므로 한 벌만 남는다.
        std::shared_ptr<const ui_tree> prior_tree_ {};
        surface_tree_list prior_surface_trees_ {};
        interaction_snapshot snapshot_ {};

        // 텍스트 박스를 누른 채 끄는 중이면 그 박스다.
        // 포인터 이동이 선택 범위를 늘린다.
        // 스크롤 막대의 끌기와 달리 element handler를 두지 않는다.
        //  - offset 계산에 측정 함수가 필요해 controller가 직접 다룬다.
        ui_element_id text_drag_id_ {};

        // 끄는 중인 내부 끌기가 놓을 자리 없이 끝나면 알릴 곳이다 (`drag_source::on_unclaimed_drop`).
        //  - 끌기가 시작될 때 쥐어 둔다. 출발 element가 새 tree에서 사라져도 값으로 담긴 factory라 그대로 산다.
        std::function<std::vector<input_action>(const drag_payload&, const drag_release&)> drag_unclaimed_ {};

        // 스크롤 막대처럼 누른 채 끄는 대상이다.
        // 값이 있으면 포인터 이동이 클릭· drag 대신 이 element로 간다.
        // 좌표는 마지막으로 보낸 위치다.
        ui_element_id pointer_drag_id_ {};
        // 끌기가 시작될 때 쥐어 둔 그 손잡이의 handler다. `clear_press`가 id와 함께 지운다.
        //  - 자동 스크롤을 켠 손잡이가 창 밖으로 흘러 tree에서 빠진 동안만 쓴다 (`live_drag_handler`). 콜백은 값으로
        //    담긴 factory라 element보다 오래 살아도 된다.
        std::optional<pointer_drag_target> pointer_drag_held_ {};
        // 마우스·펜 손잡이 끌기의 이동이다 (터치는 접촉이 들고 있다).
        motion_track pointer_drag_motion_ {};
        float pointer_drag_x_ { 0.0f };
        float pointer_drag_y_ { 0.0f };
        // 마지막으로 보낸 위치의 수식 키다. 다음 `on_move`의 앞 문맥과 취소의 `on_release`가 쓴다.
        modifier_keys pointer_drag_modifiers_ {};
        // 마우스·펜 손잡이 끌기가 누른 자리에서 두 번 누르기 거리(`double_click_distance`)를 넘어 움직였다. 넘지 않고 뗀
        // 누름 둘은 손잡이의 두 번 누르기(`ui_trigger::double_click`)다.
        bool pointer_drag_wandered_ { false };
        // 시작 거리를 둔 끌기 손잡이(`pointer_drag_target::start_distance`)를 마우스·펜으로 눌렀고 아직 그 거리를
        // 넘지 않았다. 대상은 `pressed_id_`다. 그 사이는 보통 누름이라 떼면 클릭이다. `clear_press`가 함께 지운다.
        bool pointer_drag_pending_ { false };
        // 누른 순간의 수식 키다. 시작 거리를 넘는 순간의 `on_press`가 이 값을 받는다.
        modifier_keys pressed_modifiers_ {};

        // 누름이 시작된 표면이다.
        // 잡은 대상을 tree가 다시 빌드된 뒤에도 같은 표면에서 찾는다.
        std::u8string pressed_surface_ {};

        // keyboard focus를 가진 창의 표면이다 (비어 있으면 주 창).
        // `surface_focus_gained_event`가 넣고 **상실은 건드리지 않는다** — 다른
        // 앱으로 넘어가면 우리 창이 전부 초점을 잃는데, 그때 "활성 표면 없음"으로
        // 떨어뜨리면 돌아왔을 때 진입이 어느 tree도 고르지 못한다. 마지막 값이
        // 곧 돌아갈 자리다 (active-surface-design.md).
        //  - 그 창이 닫히면 값은 낡지만 `surface_tree()`가 nullptr로 답해
        //    진입이 저절로 멈춘다.
        //  - **논리 초점이 사는 표면(`focused_surface`)과는 다른 질문의 답이다.**
        //    popup에 초점이 서면 그 값은 popup id이고 활성 표면은 앵커 창이다.
        std::u8string active_surface_ {};

        // 가둠이 사라지면 초점이 돌아갈 자리다 (비어 있으면 되돌리지 않는다).
        // 가둠이 살아 있는 동안 그 값을 들고 있다가 가둠이 없어진 판정 위에서 쓴다 —
        // 사라진 tree에는 그 이름이 더 이상 없기 때문이다
        // (focus-entry-design.md).
        //  - 사용자가 **지나간** 자리를 쌓는 이력이 아니라 앱이 **적어 준** 값의
        //    사본이라 낡지 않는다. tree가 올 때마다 다시 읽는다
        //    (focus-group-design.md이 거절한 "묶음별 기억"과 갈리는 지점이다).
        //  - 같은 성격의 선례가 `context_menu_open_`과 `ui_tree::trap_`이다.
        // `focus_return` 다음에 대체 자리(`focus_return_fallbacks`)가 차례로 선다.
        std::vector<ui_element_id> focus_return_ {};
        // 그 자리가 사는 표면이다. 되돌리기는 **적어 둔 표면이 지금 활성일 때만**
        // 발화한다 — 없으면 보조 창으로 넘어간 순간 "활성 표면에 가둠이 없다"가
        // 참이 되어, 아직 서 있는 주 창 가둠의 되돌리기가 터진다
        // (active-surface-design.md).
        std::u8string focus_return_surface_ {};

        // 클릭은 같은 대상 위의 누름과 뗌이다.
        // 비활성 element는 누름부터 무시한다.
        ui_element_id pressed_id_ {};
        pointer_button pressed_button_ { pointer_button::none };
        float pressed_x_ { 0.0f };
        float pressed_y_ { 0.0f };
        bool drag_candidate_ { false };
        // 누를 때 펼쳐 있던 element(`access_info::expanded`가 참)를 누른 표면의 tree다 (menu-focus-fixes-design.md의 X-4).
        //  - 그 누름의 왼쪽 클릭은 뗌 tree가 아니라 이 tree의 같은 element의 액션이다. 열린 tree가 지은 액션은
        //    `set_open(false)`라, 누르는 사이 닫힌 frame이 게시되어도 닫으려던 누름이 도로 열지 않는다.
        //  - 액션만 떼어 쥐지 않는다. element를 가리키는 람다(`[this]`)가 옛 tree와 함께 사라지기 때문이다.
        //    누르는 동안 tree 한 벌을 쥐는 것은 `tooltip_pressed_content_`와 같다.
        //  - 펼치지 않은 element의 누름에서는 비어 있고 클릭은 지금처럼 뗌 tree의 것이다. `clear_press`가 함께 지운다.
        std::shared_ptr<const ui_tree> pressed_open_tree_ {};
        // 누름 표시가 내부 끌기로 바뀌어도 시퀀스 소유권은 뗌·취소까지 남는다.
        // 다른 장치의 hover나 늦은 뗌이 잡은 조작을 움직이거나 끝내면 안 된다.
        struct pointer_contact
        {
            pointer_device device { pointer_device::mouse };
            std::uint32_t id { 0 };
            std::u8string surface {};
            pointer_button button { pointer_button::none };
        };
        std::optional<pointer_contact> pointer_contact_ {};
        // 가운데·뒤로·앞으로 버튼의 누름이다. 왼쪽·오른쪽 누름(`pressed_id_`)과 따로 둔다 — 이 버튼들은 선택·초점·끌기를
        // 바꾸지 않으므로, 같은 칸에 두면 그 상태들을 함께 거두거나 덮어쓴다.
        struct middle_press
        {
            pointer_button button { pointer_button::middle };
            ui_element_id id {};
            std::u8string surface {};
            pointer_device device { pointer_device::mouse };
            std::uint32_t pointer_id { 0 };
            float x { 0.0f };
            float y { 0.0f };
            // 누른 뒤 모달이 열렸다가 닫혀도 옛 페이지로 누름을 돌려보내지 않는다.
            std::optional<ui_element_id> trap {};
        };
        std::optional<middle_press> middle_press_ {};
        // 잉크 캔버스가 쥔 접촉이다 (`ink_source`, ink-design.md). 펜·마우스·손가락 모두 이 하나가 든다.
        //  - 역할은 이동마다 최신 tree에서 같은 id로 다시 찾는다. `held`는 마지막으로 찾은 역할이다. 캔버스가 사라졌을 때
        //    그 factory로 `cancel`을 낸다.
        struct ink_contact
        {
            ui_element_id id {};
            std::u8string surface {};
            pointer_device device { pointer_device::pen };
            std::uint32_t pointer_id { 0 };
            bool eraser { false };
            ink_source held {};
            ink_sample last {};
        };
        std::optional<ink_contact> ink_contact_ {};
        // 상태를 바꾸지 않고 삼키는 접촉이다 (ink-input-design.md의 지우개 삼킴과 끊긴 잉크 접촉의 나머지).
        //  - 뗌·취소에 지운다. 같은 포인터의 새 누름도 지운다. 다만 `next_press`면 그 누름(배럴 전환 뒤 다시 누름)까지 삼킨다.
        //  - 이동은 펜·손가락의 접촉 이동만 삼킨다. 마우스는 이동이 버튼을 싣지 않아 hover로 흘린다.
        struct swallowed_contact
        {
            pointer_device device { pointer_device::pen };
            std::uint32_t pointer_id { 0 };
            std::u8string surface {};
            bool next_press { false };
        };
        std::vector<swallowed_contact> swallowed_ {};
        // 이 이벤트가 삼킬 접촉의 것인가다. 누름이면 지우개 누름의 임자를 가려 일반 컨트롤 위면 삼킬 접촉으로 적는다.
        [[nodiscard]] bool swallow(const raw_input_event& event);
        // 이 누름을 잉크 접촉으로 받을 역할이다. 그 장치·지우개를 받지 않으면 nullptr다.
        [[nodiscard]] static const ink_source* ink_for(const ui_element& element, const pointer_pressed_event& event) noexcept;
        // 쥔 잉크 접촉의 캔버스를 최신 tree에서 찾는다. 사라졌거나 숨었거나 비활성이거나 그 장치를 받지 않게 됐으면 nullptr다.
        [[nodiscard]] const ui_element* live_ink(const ink_contact& contact) const;
        [[nodiscard]] std::vector<input_action> begin_ink(const ui_tree& tree, const ui_element& canvas, const ink_source& source, const pointer_pressed_event& event);
        [[nodiscard]] std::vector<input_action> move_ink(const pointer_moved_event& event);
        [[nodiscard]] std::vector<input_action> release_ink(const pointer_released_event& event);
        // 쥔 잉크 접촉을 닫는다. `cancel`이거나 받은 표본까지의 `end`+`interrupted`다.
        //  - `swallow_rest`면 그 접촉의 남은 이벤트를 삼킨다 (`next_press`면 바로 뒤의 다시 누름까지). 뗌으로 끝난 접촉은 남은 것이 없다.
        [[nodiscard]] std::vector<input_action> close_ink(ink_phase phase, bool swallow_rest, bool next_press = false);
        // 칸으로 넘기는 창(`scroll_source::step`)에 쌓인 휠이다 (120 = 한 칸, 부호는 흘림 방향).
        //  - 다른 창으로 옮겨 가거나 방향이 바뀌면 버린다 — 반대로 굴린 몫이 앞의 몫을 갚으면 첫 칸이 늦게 선다.
        struct wheel_steps
        {
            ui_element_id owner {};
            std::u8string surface {};
            float pending { 0.0f };
        };
        wheel_steps wheel_steps_ {};

        std::optional<touch_contact> touch_ {};
        // `set_touch_config`가 거둔 스크롤 접촉이다. 끝을 알릴 때까지만 든다 (`take_ended_touch`).
        std::optional<touch_contact> ended_touch_ {};
        std::optional<inertial_pan> inertia_ {};
        // 끄는 동안의 가장자리 자동 스크롤이다.
        //  - 흘릴 창은 매 흐름마다 최신 tree에서 다시 찾는다 (관성과 같은 규칙 — 콜백을 쥐지 않는다).
        struct auto_scroll_state
        {
            std::u8string surface {};
            // 흘릴 창을 찾는 기준 element다.
            //  - 손잡이면 그 손잡이를 감싼 가장 안쪽의 흘리는 창이다. 손잡이 자신은 내용과 함께 흘러 창 밖에서
            //    지어지지 않을 수 있지만 창은 남는다.
            //  - drag & drop이면 포인터 밑의 흘리는 창이다. 포인터가 직전 창을 벗어나 그 창을 감싼 바깥 창으로 갔거나
            //    창 밖이면 직전 값(처음에는 끌기의 출발)이 이어진다 — 목록 위로 끌고 나가도 그 목록이 흐른다.
            ui_element_id anchor {};
            // 끌기 손잡이의 흐름인가 (아니면 drag & drop이다).
            bool handle { false };
            // 손잡이 흐름의 그 손잡이다.
            ui_element_id handle_id {};
            float x { 0.0f };
            float y { 0.0f };
            // 지금 흘릴 창이 있다. 없으면 기다릴 시각도 없다.
            bool flowing { false };
            // 멈췄던 흐름이 새 tree로 다시 섰다. 다음 `advance`는 시계만 맞추고 흘리지 않는다 — 멈춰 있던 시간을
            // 흐른 시간으로 셈해 한 번에 뛰지 않게 한다.
            bool resuming { false };
            std::chrono::steady_clock::time_point updated_at {};
        };
        std::optional<auto_scroll_state> auto_scroll_ {};
        struct view_drag
        {
            ui_element_id id {};
            float start_x { 0.0f };
            float start_y { 0.0f };
            float x { 0.0f };
            float y { 0.0f };
            // 펜이 경계 쓸기를 알리는 보기를 끌면 그 기록이다. 마우스 끌기는 알리지 않는다.
            std::optional<view_edge_track> edge {};
        };
        std::optional<view_drag> view_drag_ {};
        // 확대 보기의 직전 탭이다 (두 번 탭 확대). 탭이 아닌 접촉·다른 장치의 누름·취소가 지운다.
        std::optional<view_tap> last_view_tap_ {};
        std::optional<followed_caret> followed_caret_ {};

        // 키로 순서 바꾸기를 낸 항목이다. 옮긴 결과가 실린 tree에서 초점을 따라 흘린다.
        struct moved_item
        {
            ui_element_id id {};
            std::u8string surface {};
            // 낼 때의 차례다 (형제 사이의 자리, 또는 `key_reorder_target::position`).
            std::size_t position { 0 };
            // 낸 뒤에 그 표면의 tree가 새로 왔는가다. 오기 전의 키는 삼킨다.
            bool published { false };
            // 초점 요소 안의 부품을 옮겼는가다. 그 부품은 요소가 스스로 들인다.
            bool part { false };
        };
        std::optional<moved_item> moved_item_ {};

        // 더블 클릭 판정: 직전 클릭의 대상·표면·시각·위치다.
        // `click_streak_`은 같은 자리를 연달아 누른 횟수로,
        // 텍스트 박스에서 2는 낱말·3 이상은 전체 선택이다.
        //  - **표면도 함께 본다.** 좌표는 표면마다 자기 client 기준이고 id는 tree
        //    안에서만 안정적이라, 표면을 빼면 A창을 누른 직후 B창의 같은 id를 같은
        //    자리에서 누르는 것이 연타가 된다 — 각 창은 한 번씩 눌렸는데
        //    더블 클릭이 돈다 (multi-window-design.md).
        //  - **장치도 함께 본다.** 마우스 클릭과 터치 탭, 펜 접촉은 서로 합쳐
        //    더블 클릭이 되지 않는다. 터치 포인터 id는 접촉마다 달라 보지 않는다.
        std::size_t click_streak_ { 0 };
        ui_element_id last_click_id_ {};
        pointer_device last_click_device_ { pointer_device::mouse };
        std::u8string last_click_surface_ {};
        std::chrono::steady_clock::time_point last_click_time_ {};
        float last_click_x_ { 0.0f };
        float last_click_y_ { 0.0f };

        // 묶음 안 글자 탐색의 누적 질의다.
        // 그려지지 않으므로 snapshot이 아니라 controller가 든다 —
        // snapshot에 있는 것(메뉴 강조)은 그리는 쪽이 보아야 하는 값이다.
        std::u8string typeahead_query_ {};
        std::chrono::steady_clock::time_point last_typeahead_time_ {};
        // 그 질의로 옮겨 온 자리다. 초점이 다른 길로 옮겨 가면 질의를 잊는다.
        ui_element_id typeahead_focus_ {};

        // 컨텍스트 메뉴의 열림 상태다.
        // 여닫는 edge에서 키보드 강조를 지운다.
        bool context_menu_open_ { false };
        // 지난번에 본 가장 깊은 메뉴의 깊이와, 그 메뉴를 연 부모 항목·부모 표면이다.
        //  - 깊이가 줄면 무엇이 닫았든(←, 플랫폼이 삼킨 Esc, 앵커 닫힘) 강조를 그 부모 항목으로 되돌린다.
        //    닫힌 메뉴의 설정은 tree와 함께 사라지므로 미리 적어 둔다.
        std::size_t menu_depth_ { 0 };
        std::u8string menu_anchor_ {};
        std::u8string menu_parent_surface_ {};
        // 키보드(→·Enter)가 하위 메뉴를 열었다. 그 메뉴가 서면 첫 활성 항목을 강조한다 — hover로 연 메뉴는
        // 강조 없이 선다 (Windows 메뉴의 갈래다).
        bool submenu_opened_by_key_ { false };
        // 지난번에 본 메뉴 막대의 깊이 0 메뉴의 owner(항목 키)다. 바뀌면(←/→·hover·Alt+글자) 새 메뉴라 강조를 다시 세운다.
        std::u8string menu_bar_menu_ {};
        // 강조한 항목이 사라져 기본 항목으로 옮긴 강조다. 그동안은 기본 항목이 바뀌면 강조도 따라간다. ↑↓·접근 키가
        // 강조를 다시 옮기면 거짓이 된다.
        bool menu_highlight_follows_default_ { false };

        // 마지막으로 본 포인터 위치·시각·표면이다.
        // 포인터가 머문 채 내용만 스크롤되면 (휠) 새
        // tree를 받을 때 이 자리로 hover를 다시 판정한다.
        // 창을 벗어나면 무효가 된다.
        bool pointer_inside_ { false };
        float last_pointer_x_ { 0.0f };
        float last_pointer_y_ { 0.0f };
        std::chrono::steady_clock::time_point last_pointer_time_ {};
        std::u8string last_pointer_surface_ {};

        // 머무름의 장부다 (`ui_element::set_hover_dwell` — hover-dwell-design.md).
        //  - 액션은 받은 때의 사본이다. 끝을 알릴 때 임자가 tree에서 이미 사라졌을 수 있다.
        struct dwell_state
        {
            ui_element_id owner {};
            std::u8string surface {};
            std::chrono::steady_clock::time_point started {};
            std::chrono::milliseconds delay { 0 };
            ui_action on_dwell {};
            ui_action on_end {};
            bool fired { false };
            // 누른 뒤다. 임자를 떠났다 돌아올 때까지 다시 재지 않는다.
            bool suppressed { false };
        };
        std::optional<dwell_state> dwell_ {};
        // 포인터가 든 hover 영역들이다 (`ui_element::set_hover_region`). 나감은 받은 때의 사본으로 알린다.
        struct hover_region_entry
        {
            ui_element_id id {};
            std::u8string surface {};
            std::function<input_action()> on_leave {};
            bool hold_while_captured { true };
            std::optional<std::chrono::steady_clock::time_point> last_move {};
            std::optional<std::chrono::steady_clock::time_point> due {};
            ui_action_context move {};
        };
        std::vector<hover_region_entry> hover_regions_ {};
        // 마지막 키를 누가 받았는가 (`last_key_handled`).
        bool key_handled_ { false };

        // 토스트 (info-bar-design.md의 토스트).
        // `ui_command::focus_toasts`를 `actions`에서 걷어 내고 초점을 옮긴다. 그 명령은 controller의 것이라 밖으로 내지 않는다.
        void take_toast_focus(std::vector<input_action>& actions, std::optional<std::chrono::steady_clock::time_point> time);
        // 액션을 돌려주기 전에 지나는 차례다. 토스트로 가는 명령을 받아 쓰고, 그 이동이 떠난 가지와 토스트의 알림을
        // `actions`에 잇는다. 이은 액션이 그 명령을 다시 돌려줘도 받는다. 밖으로는 내지 않는다.
        //  - `advance`와 새 tree 뒤의 셋(`follow_text_caret`·`follow_moved_item`·`refresh_hover_tracking`),
        //    `cancel_dropped_gestures`, 설정 변경이 거둔 접촉의 끝, 이벤트의 판정(`process_event`)이 지난다.
        //  - 이벤트의 판정은 이벤트가 바로 부른 액션의 명령을 먼저 받는다(`take_toast_focus`). 그 이동의 떠난 가지와
        //    되살리기는 이벤트가 옮긴 초점과 함께 한 번에 센다. 여기서는 그 뒤에 이은 액션의 명령을 받는다.
        //  - `origin`은 떠난 가지에 알릴 까닭이다. `reveal`이면 옮긴 초점의 되살리기(`interaction_policy::on_focus_moved`)도
        //    잇는다. 이벤트의 판정만 켠다.
        void settle_toast_focus(
            std::vector<input_action>& actions, std::optional<std::chrono::steady_clock::time_point> time, action_origin origin = action_origin::pointer, bool reveal = false);
        // 토스트에 들어오기 전 자리로 초점을 돌린다. 그 자리가 없으면 초점을 거둔다.
        void leave_toasts(std::optional<std::chrono::steady_clock::time_point> time);
        // 사용자가 다루는 중인 토스트를 다시 세고, 바뀐 것의 `toast_config::attention`을 `actions`에 더한다.
        void update_toast_attention(std::vector<input_action>& actions);
        // 시간이 차서 하는 판정이다 (`advance`의 몸).
        [[nodiscard]] std::vector<input_action> advance_timers(std::chrono::steady_clock::time_point now);
        // 명령으로 토스트에 들어와 있는 동안의 돌아갈 자리다. 없으면 명령으로 들어온 것이 아니다.
        //  - 그 동안의 Tab은 토스트 단추 사이를 돌고 Esc와 초점 단추의 사라짐은 이 자리로 돌려보낸다.
        struct toast_return
        {
            ui_element_id target {};
            std::u8string surface {};
        };
        std::optional<toast_return> toast_return_ {};
        // 지금 다루는 중이라고 알린 토스트들이다. 끝은 받은 때의 사본으로 알린다 (토스트가 먼저 사라질 수 있다).
        struct attended_toast
        {
            ui_element_id id {};
            std::u8string surface {};
            std::function<input_action(bool)> notify {};
        };
        std::vector<attended_toast> attended_toasts_ {};
    };

    // input thread의 소비 루프다.
    // raw input 채널이 닫히면 반환한다.
    // tree는 처리 직전에 최신 것으로 갱신하고, interaction snapshot은 바뀔 때만 게시한다.
    // 앱 메시지는 app inbox로 가고,
    // `ui_command`·`app_ui_command`·클립보드·화면 남기기 요청은 UI thread 전용이라 callback으로 넘긴다.
    // 햅틱은 `execute_haptic`으로 곧장 넘긴다 (플랫폼의 출력이 thread를 가린다).
    // `touch_slot`이 있으면 실행 중 바뀐 터치 설정을 다음 이벤트 처리 전에 적용한다.
    // `report_key`가 있으면 표(`key_pressed_event::report_ticket`)를 단 키를 처리한 뒤 그 표와 받았는가
    // (`interaction_controller::last_key_handled`)를 넘긴다. 표를 단 글자도 넘긴다. input thread에서 불리므로 thread-safe해야 한다.
    void run_ui_input_pump(messaging::channel<raw_input_event>& input_inbox, messaging::latest_slot<std::shared_ptr<const ui_tree>>& tree_slot,
        messaging::latest_slot<surface_tree_list>& surface_tree_slot, messaging::channel<app_message>& app_inbox, messaging::latest_slot<interaction_snapshot>& interaction_slot,
        const std::function<void(ui_command)>& execute_ui_command, interaction_policy* policy = nullptr, interaction_config config = {},
        const std::function<void(app_ui_command)>& execute_app_ui_command = {}, const std::function<void(clipboard_request)>& execute_clipboard = {},
        messaging::latest_slot<touch_gesture_config>* touch_slot = nullptr, const std::function<void(haptic_feedback)>& execute_haptic = {},
        const std::function<void(std::uint64_t ticket, bool handled)>& report_key = {}, const std::function<void(capture_command)>& execute_capture = {});
}

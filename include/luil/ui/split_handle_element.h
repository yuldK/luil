#pragma once

#include "luil/ui/ui_element.h"

#include <functional>
#include <optional>
#include <vector>

namespace luil {
    // 손잡이를 끄는 축이다. 커서도 여기서 나온다.
    enum class split_axis
    {
        // 세로로 선 손잡이를 좌우로 끈다.
        horizontal,
        // 가로로 누운 손잡이를 위아래로 끈다.
        vertical,
    };

    // 손잡이가 나르는 길이를 가진 판이 어느 쪽인지다.
    //  - 부호를 element가 맞추므로 앱은 언제나 "+ = 그 판이 넓어진다"만 안다.
    //    이 규약이 없으면 왼쪽 판과 오른쪽 판이 같은 메시지에 반대로 반응하고,
    //    부호를 맞추는 자리가 부르는 쪽마다 하나씩 늘어난다.
    enum class split_grows
    {
        // 앞(왼쪽·위) 판의 길이다. 손잡이를 끝쪽으로 끌면 넓어진다.
        toward_end,
        // 뒤(오른쪽·아래) 판의 길이다. 손잡이를 앞쪽으로 끌면 넓어진다.
        toward_start,
    };

    // 손잡이를 끈 만큼의 길이 변화를 앱 메시지로 바꾼다.
    // delta는 논리 픽셀이고 +가 넓어지는 쪽이다.
    using split_resize_message_factory = std::function<input_action(float delta)>;
    // 길이 바꾸기 한 번이 끝났다는 메시지다. 앱이 끝난 길이를 저장하는 자리다.
    using split_finish_message_factory = std::function<input_action()>;

    // 키 한 번이 옮기는 거리다 (논리 픽셀).
    // Home/End는 답하지 않고 키를 그대로 흘려보낸다 (value-step-design.md).
    inline constexpr float split_handle_key_step { 8.0f };
    inline constexpr float split_handle_key_page_step { 64.0f };

    // 손잡이가 바꾸는 판의 지금 길이와 범위다 (논리 픽셀). 보조 기술이 길이를 읽고 정하는 자리다.
    //  - 끌기와 키는 이것을 보지 않고 지금처럼 `resize`의 변화량만 낸다. 길이의 범위 다듬기도 지금처럼 앱의 몫이다.
    //  - 값 셋이 유한하지 않거나 `maximum < minimum`이면 없는 것으로 본다.
    //  - 지금 길이가 범위 밖이면(창이 줄어 상한이 좁아진 때) 알리는 범위를 지금 길이까지 넓힌다.
    struct split_handle_range
    {
        float value { 0.0f };
        float minimum { 0.0f };
        float maximum { 0.0f };
        // 길이를 `value`로 정하자는 메시지다. 보조 기술의 값 정하기만 부른다.
        //  - 변화량이 아니라 절대값이다. 다시 빌드되기 전의 tree에 같은 요청이 두 번 닿아도 두 번 옮겨지지 않는다.
        //  - 비어 있거나 `resize`가 없으면 읽기 전용이다. 낸 바로 뒤에 `finish`를 낸다.
        std::function<input_action(float value)> change_to {};
    };

    struct split_handle_config
    {
        split_axis axis { split_axis::horizontal };
        split_grows grows { split_grows::toward_end };
        // 없으면 끌기 대상도 커서 주인도 되지 않는다 — 없는 것은 두지 않는다.
        // 길이의 범위 다듬기는 그 길이를 가진 쪽의 몫이다.
        split_resize_message_factory resize {};
        // 길이 바꾸기가 끝났을 때 한 번 낸다. 비어 있으면 알리지 않는다.
        //  - 끌기는 포인터를 뗄 때다. 시스템이 접촉을 취소했거나 입력을 잃어 거둔 끌기도 끝이다 —
        //    그때까지 보낸 변화량이 그대로 남는다. 움직이지 않고 뗀 누름에도 낸다.
        //  - 끄는 도중 손잡이가 tree에서 사라졌거나 가려진 뒤의 뗌에는 내지 않는다 (`pointer_drag_target::on_release`).
        //  - 키는 한 번이 곧 한 번의 바꾸기라 그 키의 `resize` 바로 뒤에 낸다. 눌러 두어 되풀이되는 키도
        //    되풀이마다 낸다 — 길이를 저장하는 쪽이 잦은 호출을 견뎌야 한다.
        //  - `resize`가 없으면 끌 수도 키로 옮길 수도 없으므로 이것도 듣지 않는다.
        split_finish_message_factory finish {};
        // 쉬는 동안에도 가운데에 1 논리 px `divider` 선을 긋는다. 기본(거짓)은 지금처럼 hover·누름 동안만 그린다.
        //  - 두 판 사이를 다른 무엇(테두리·바탕 차이)도 가르지 않는 화면에서 쓴다. 이미 판의 테두리가 가르는
        //    자리에서 켜면 선이 두 겹이 된다.
        //  - hover·누름 동안의 강조(`accent` 2 px)는 그대로다.
        bool resting_divider { false };
        // 길이를 기본값으로 되돌리라는 메시지다 (사이드바·패널 크기 되돌리기, 내용에 맞추기). 비어 있으면 지금과 같다.
        //  - 손잡이를 움직이지 않고(두 번 누르기 거리 안에서) 두 번 누르면 낸다. 두 번 누르기 시간·거리는
        //    `interaction_config::double_click_time`·`double_click_distance`(OS 설정)를 따른다. `finish`는 지금처럼 각
        //    누름의 뗌에서 나가고, 둘째 뗌의 `finish` 뒤에 이것이 한 번 붙는다. 그 거리를 넘어 움직인 누름은 짝이 되지
        //    않는다.
        //  - 초점이 선 손잡이의 Enter·Space도 이것이다. Home·End는 지금처럼 흐른다 — "끝"이 아니라 "기본"이라서다.
        //  - `resize`가 없으면 듣지 않는다.
        split_finish_message_factory reset {};
        // 키 한 번(←·→ 또는 ↑·↓)과 Page 키가 옮기는 거리다 (논리 픽셀). 0 이하이거나 유한하지 않으면
        // `split_handle_key_step`·`split_handle_key_page_step`이다.
        float key_step { 0.0f };
        float key_page_step { 0.0f };
        // 지금 길이와 범위다. 비어 있으면 손잡이는 값을 알리지 않는다.
        //  - 주면 접근 정보에 범위가 선다 (UIA RangeValue, iOS Adjustable). 걸음은 키 거리다.
        //  - 배치한 뒤에야 길이를 아는 컨테이너는 비워 두고 `split_handle_element::set_range`로 넣는다.
        std::optional<split_handle_range> range {};
    };

    // 끌어서 옆 판의 길이를 바꾸는 손잡이다.
    //
    // **자기 자리를 정하지 않는다** — 담는 쪽이 준 slot을 그대로 쓴다. 그래서 같은
    // element가 판 **사이**의 한 칸으로도 서고 가장자리에 절반씩 걸친 띠로도 선다.
    // "자리가 바깥인가 사이인가"는 담는 쪽의 결정이지 이 element의 성질이 아니다.
    //  - 걸치기는 부모가 자식을 자르지 않을 때만 성립한다. 자르는 컨테이너
    //    (`strip_element`) 안에서는 바깥 절반이 hit test에서 조용히 빠지므로, 그런
    //    자리에서는 판 사이의 한 칸으로 담는다.
    //
    // **끌기와 키는 길이를 보지 않고 변화량만 나른다.**
    //  - 좌표 변화량은 지금 tree의 상태를 읽지 않으므로 tree가 frame마다 다시
    //    지어져도 끌기가 이어진다.
    //  - 지금 길이는 보조 기술에 알릴 때만 받는다. 앱이나 손잡이를 담은 컨테이너가 준다 (`split_handle_config::range`, `set_range`).
    //  - 길이의 하한·상한은 그 길이를 가진 쪽에 남는다. "길이는 담을 때 정한다"와
    //    "배치가 길이를 다시 흥정하지 않는다"가 그대로 성립한다.
    //
    // 평소에는 아무것도 그리지 않고(`resting_divider`면 얇은 구분선만) 포인터가 올라오거나 눌린 동안
    // 가운데에 강조 선을 긋는다. **잡는 두께와 보이는 두께가 다른 것**이 이 element의 요점이다 —
    // 잡기 좋으려면 두꺼워야 하고 보기 좋으려면 얇아야 한다.
    class split_handle_element final : public ui_element
    {
    public:
        // id는 담는 쪽이 준다.
        //  - 손잡이가 kind를 정해 버리면 같은 화면의 손잡이 둘을 owner로만 갈라야
        //    하고, 이미 자기 kind를 가진 사이드바가 그것을 지킬 수 없다.
        split_handle_element(ui_element_id id, split_handle_config config);

        // 알릴 길이와 범위를 바꾼다 (`split_handle_config::range`와 같은 값). 비우면 값을 알리지 않는다.
        //  - 배치한 뒤에야 길이를 아는 컨테이너가 자기 `arrange`에서 부른다 (`dock_element`의 분할). 게시한 tree의
        //    손잡이에는 부르지 않는다.
        //  - 끌기·키·그리기는 이 값을 보지 않는다.
        void set_range(std::optional<split_handle_range> range);
        void arrange(const arrange_context& context) override;
        void draw(draw_context& context, const interaction_snapshot& interaction) const override;
        [[nodiscard]] access_info accessibility() const override;
        // 값 정하기(`access_command::set_value`)는 `split_handle_range::change_to`로 낸다. 그 밖의 명령은 기본 구현이다.
        [[nodiscard]] std::optional<std::vector<input_action>> access_actions(const access_request& request) const override;

    private:
        // 알릴 수 있는 범위다. 없거나 값이 어긋나면 비어 있다.
        [[nodiscard]] std::optional<access_range> reported_range() const noexcept;

        split_handle_config config_ {};
        float scale_ { 1.0f };
    };
}

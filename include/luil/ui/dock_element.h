#pragma once

#include "luil/ui/split_handle_element.h"
#include "luil/ui/tab_bar_element.h"

namespace luil {
    // leaf는 탭 그룹, children 두 개가 있으면 분할이다. key는 layout 전체에서 유일하다.
    struct dock_node
    {
        std::u8string key {};
        std::vector<std::u8string> panels {};
        std::u8string selected {};
        split_axis axis { split_axis::horizontal };
        float ratio { 0.5f };
        std::vector<dock_node> children {};
    };

    struct floating_dock
    {
        dock_node group {};
        // dock 자리 안의 논리 픽셀이다. 같은 표면 위에 떠 있고 뒤 항목이 앞에 선다.
        rect_f bounds { 24.0f, 24.0f, 360.0f, 240.0f };
    };

    struct dock_layout
    {
        dock_node root { .key = u8"root" };
        std::vector<floating_dock> floating {};
        std::uint64_t next_key { 1 };
    };

    enum class dock_placement { center, left, right, top, bottom };
    // resize는 분할의 비율이고 resize_floating은 떠 있는 묶음의 크기다. 떠 있는 묶음 안을 다시 나눌 수 있어
    // 같은 key가 둘 다의 대상이 된다.
    // resize_to는 분할의 비율을 `dock_command::ratio`로 정한다. 변화량인 resize와 달리 다시 짓기 전의 tree에서 거듭 와도
    // 마지막 값이 남는다. 보조 기술이 분할 손잡이의 값을 정할 때 온다.
    enum class dock_operation { select, move, detach, resize, raise, reposition, resize_floating, resize_to };

    // 떠 있는 묶음의 크기를 바꿀 때의 한 변 하한(논리 픽셀)이다. `dock_command::minimum`이 0 이하일 때 쓴다.
    inline constexpr float dock_floating_minimum { 80.0f };

    struct dock_command
    {
        dock_operation operation { dock_operation::move };
        std::u8string panel {};
        std::u8string target {};
        dock_placement placement { dock_placement::center };
        // center에 넣을 때 이 탭 앞/뒤다. 비면 맨 뒤다.
        std::u8string relative_to {};
        drop_side side { drop_side::before };
        // resize는 비율 변화량, reposition은 bounds의 x/y 변화량이다.
        float delta { 0.0f };
        // resize_floating에서는 네 값이 모두 변화량이다. x·y는 왼쪽·위 가장자리가 움직인 값, width·height는 폭·높이의
        // 증감이다. x(y)가 0이 아니면 왼쪽(위) 가장자리를 끄는 것이라, 하한에 닿아도 반대쪽 가장자리가 제자리다.
        rect_f bounds {};
        // 앱이 별도 OS 창으로 떼어 낼 때 쓸 원본 좌표다. 기본 helper는 같은 표면에 띄운다.
        std::optional<drag_release> release {};
        // reposition·resize_floating이 읽는 dock 자리의 크기(논리 픽셀)다. 값이 0인 축은 다듬지 않는다.
        //  - 값이 있으면 지금 화면에 보이는 자리에서 셈해 그 안으로 다듬는다. 그래서 가장자리 너머로 끌어도 저장한
        //    자리가 보이는 자리와 갈라지지 않고, 되끌면 곧바로 따라온다.
        //  - `dock_floating_context`의 `move`·`resize`가 채운다.
        size_f area {};
        // resize_floating이 지키는 한 변의 하한(논리 픽셀)이다. 0 이하면 `dock_floating_minimum`이다.
        float minimum { 0.0f };
        // resize_to가 정하는 분할의 비율(앞 칸의 몫)이다. resize처럼 0.05~0.95로 묶는다.
        float ratio { 0.5f };
    };

    [[nodiscard]] bool valid_dock_layout(const dock_layout& layout);
    // 잘못된 명령은 false이고 원본은 그대로다. 빈 그룹·한쪽만 남은 분할은 정리한다.
    [[nodiscard]] bool apply_dock_command(dock_layout& layout, const dock_command& command);

    struct dock_panel
    {
        std::u8string key {};
        std::u8string label {};
        char32_t icon { 0 };
    };

    // `dock_config::floating_header`가 받는 것이다. 떠 있는 묶음 하나의 머리 요소를 지을 때 쓴다.
    struct dock_floating_context
    {
        // 그 묶음의 맨 위 node다. `key`가 raise·reposition·resize_floating의 target이다. 안을 다시 나눈 묶음이면
        // 분할 node다. factory를 부르는 동안만 유효하므로 쓸 값은 옮겨 담는다.
        const dock_node& group;
        // 끈 만큼을 이 묶음의 reposition·resize_floating 메시지로 만든다. 인자는 tree의 물리 픽셀(`ui_action_context`의
        // 좌표 차이)이고, 배율로 나누기와 dock의 크기 싣기는 dock이 한다. `dock_config::change`가 비면 비어 있다.
        //  - `resize`의 인자는 `dock_command::bounds`의 규약이다 (오른쪽 위 손잡이라면 `{ 0, dy, dx, -dy }`).
        std::function<input_action(float dx, float dy)> move {};
        std::function<input_action(const rect_f& delta)> resize {};
    };

    struct dock_config
    {
        std::u8string owner {};
        dock_layout layout {};
        std::vector<dock_panel> panels {};
        std::function<std::unique_ptr<ui_element>(const std::u8string& panel)> content {};
        std::function<input_action(dock_command)> change {};
        float tab_height { 32.0f };
        float handle_width { 6.0f };
        float minimum_pane { 80.0f };
        // 보조 기술이 읽는 탭 묶음과 분할 손잡이의 이름이다. 비면 기본 문구다.
        std::u8string group_name {};
        std::u8string divider_name {};
        // 떠 있는 묶음마다 그 위에 세우는 앱의 머리 요소(제목줄)다. 라이브러리는 제목줄·크기 손잡이·닫기를 그리지
        // 않고 자리만 낸다. 비거나 nullptr를 돌려주면 그 묶음은 머리 없이 선다.
        //  - 요소의 id는 `dock_floating_context::group.key`로 짓는다. 앞으로 올라와 차례가 바뀌고 tree가 다시 서도
        //    끌기가 이어지는 근거다.
        //  - 끌기 손잡이는 `pointer_drag_target::follows_pointer`를 켠다. 손잡이가 끄는 대로 자리를 옮긴다.
        //  - 닫기는 앱이 자기 배치 상태에서 `dock_layout::floating`의 항목을 지운다.
        //  - 이 factory를 준 dock에서 탭을 떼어 내면 `detach` 명령의 `bounds.y`는 머리 높이만큼 위에서 시작한다
        //    (머리 아래의 탭이 놓은 자리에 서게). 새 묶음은 그때까지 없어 factory에 물을 수 없으므로, 그 묶음에
        //    nullptr를 돌려주어도 올림은 같다.
        std::function<std::unique_ptr<ui_element>(const dock_floating_context& context)> floating_header {};
        // 머리의 높이(논리 픽셀)다. 0 이하면 스타일의 `controls.header_height`다.
        float floating_header_height { 0.0f };
    };

    class dock_element final : public ui_element
    {
    public:
        explicit dock_element(dock_config config);
        void arrange(const arrange_context& context) override;
        void draw(draw_context& context, const interaction_snapshot& interaction) const override;

    private:
        dock_config config_ {};
        struct geometry;
        std::shared_ptr<geometry> geometry_ {};
        std::unique_ptr<ui_element> make_node(const dock_node& node);
        std::unique_ptr<ui_element> make_floating(const dock_node& node);
        ui_element* root_ { nullptr };
        std::vector<ui_element*> floating_ {};
    };
}

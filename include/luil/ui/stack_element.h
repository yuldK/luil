#pragma once

#include "luil/ui/layout_metrics.h"
#include "luil/ui/ui_element.h"

#include <memory>
#include <optional>
#include <vector>

namespace luil {
    enum class stack_direction
    {
        // 위에서 아래로 쌓는다.
        column,
        // 왼쪽에서 오른쪽으로 쌓는다.
        row,
    };

    // 교차축(쌓는 방향과 직각)에서 자식을 어디에 둘지다.
    // 교차축 길이를 정하지 않은 자식은 남는 폭을 다 채우므로 정렬이 뜻을 갖지 않는다.
    enum class stack_alignment
    {
        start,
        center,
        end,
        stretch,
    };

    // 주축(쌓는 방향)에서 **남는 자리**를 어디에 둘지다.
    //  - 유연 항목이 있으면 남는 자리를 그 항목들이 가져가므로 정렬이 뜻을 갖지 않는다.
    //    유연 항목이 모두 상한(`maximum`)에 서서 자리가 남으면 그 나머지를 정렬대로 둔다.
    //    넘칠 때는 남는 자리가 0이라 셋이 모두 같다.
    //  - `stretch`에 해당하는 값은 두지 않는다. 주축에서 늘리는 일은 `weight`가
    //    이미 한다 — 같은 일에 이름이 둘이면 다음 사람이 다시 고를 수 있다.
    //  - `space_between`도 두지 않는다. 항목 **사이**에 자리를 만드는 것은
    //    `add_flexible_gap`이고, 정렬이 몰래 자리를 끼우면 그 자리를 만든 것이
    //    gap인지 정렬인지 코드에서 사라진다.
    enum class stack_main_alignment
    {
        start,
        center,
        end,
    };

    struct stack_config
    {
        stack_direction direction { stack_direction::column };
        // 자식 사이 간격이다 (논리 픽셀).
        float spacing { 0.0f };
        edge_insets padding {};
        stack_alignment cross_alignment { stack_alignment::stretch };
        // 남는 자리를 주축의 어디에 둘지다.
        // `main_alignment`은 남는 공간을 항목 앞·뒤에 둔다.
        // `add_flexible_gap()`은 항목 사이에 유연한 간격을 둔다.
        stack_main_alignment main_alignment { stack_main_alignment::start };
    };

    // 한 항목의 배치 설정이다 (길이는 전부 논리 픽셀).
    //
    // 항목 쪽 값을 여기 모으는 이유는 **이름 없는 float가 늘면 부르는 쪽에서 무슨
    // 값인지 읽을 수 없어서다.** 세 번째 인자였던 `cross_length`는 세로 stack의
    // 습관인 (높이, 폭) 순서로 가로 stack의 두 자리에 적혀 있었고, 그 버튼들이 줄
    // 밖으로 60px 넘게 삐져나간 채로 아무도 알아채지 못했다. 지정 초기화
    // `{ .length = 96.0f, .cross_length = 30.0f }`는 그 오류를 애초에 쓸 수 없게 한다.
    //
    // **없음은 언제나 0으로 말한다.** `std::optional`을 섞지 않는다 — 한 구조체
    // 안에서 없음을 말하는 법이 둘이 되면 안 된다.
    struct stack_item
    {
        // 주축 길이다. `weight`가 0보다 크면 쓰지 않는다.
        float length { 0.0f };
        // 0보다 크면 고정 길이를 뺀 나머지를 이 비율로 나눠 갖는다.
        float weight { 0.0f };
        // 0보다 크면 교차축 길이도 정하고, 아니면 남는 폭을 다 채운다.
        float cross_length { 0.0f };
        // 유연 항목이 **반드시 받는** 주축 길이다. 0이면 하한이 없다.
        // `weight`가 0보다 클 때와 줄어드는 맞춤 항목(`shrink`)일 때만 뜻을 갖는다 — 고정 항목은 `length`가 이미
        // 하한이자 상한이라, 배치가 그것을 다시 흥정하면 "길이는 담을 때 정한다"가
        // 거짓이 된다.
        //  - 하한에 걸려 늘어난 만큼은 **다른 유연 항목의 몫에서 나온다.** 하한에 걸린 항목은 하한에 서고 나머지
        //    유연 항목이 남은 자리를 비율대로 다시 나눈다.
        //  - 유연 하한들의 합이 남은 자리를 넘을 때만 컨테이너를 넘친다. 넘침을 자르는 것은 이 element의 일이 아니다.
        //  - 예전에는 다른 항목에서 빼지 않아 하나가 하한에 걸리면 늘 넘쳤다. 이 필드의 뜻(반드시 받는 길이)은 그대로다.
        float minimum { 0.0f };
        // 유연 항목이 넘지 않는 주축 길이다. 0이면 상한이 없다.
        //  - 상한에 걸린 항목이 남긴 자리는 **아직 걸리지 않은 유연 항목이** 비율대로 나눠 갖는다. 모두 걸렸으면
        //    남는 자리가 되어 `main_alignment`이 둔다 (stack-expressiveness-design.md).
        //  - 하한보다 작으면 하한이 이긴다.
        float maximum { 0.0f };
        // 주축 길이를 자식이 원하는 크기로 잰다 (`ui_element::preferred_size`). `length`와 `weight`는 쓰지 않는다.
        //  - 가로 stack은 자식의 원하는 폭을, 세로 stack은 이 stack의 교차 폭에서 원하는 높이를 쓴다.
        //  - 답하지 않는 자식은 0이다.
        //  - `cross_length`가 0이고 교차축 정렬이 `stretch`가 아니면 교차축 길이도 원하는 크기다.
        bool fit { false };
        // 맞춤 항목(`fit`)이 자리가 모자랄 때 `minimum`까지 줄어든다 (CSS의 flex-shrink, stack-expressiveness-design.md).
        //  - 모자란 만큼을 줄어드는 맞춤 항목들이 나눠 낸다. 각자 원하는 길이에서 `minimum`까지의 여유에 비례한다.
        //    유연 항목의 하한도 모자람에 센다. 다 줄어도 모자라면 지금처럼 넘친다.
        //  - 가로 stack은 줄어든 폭으로 자식에게 원하는 크기를 다시 묻고 더 작은 답을 쓴다 — 접는 막대는 접힌 폭에
        //    선다 (`breadcrumb_element`). 글자 단추처럼 다시 물어도 같은 답이면 줄어든 폭에 서서 글을 줄인다.
        //  - 거짓(기본)이면 지금처럼 원하는 길이 그대로다.
        bool shrink { false };
    };

    // 자식을 한 방향으로 쌓는 배치 컨테이너다.
    //
    // 길이는 담을 때 정한다.
    //  - 측정 단계를 두지 않으므로 element가 자기 크기를 알릴 필요가 없고,
    //    배치가 담는 쪽의 코드에 그대로 드러난다.
    //  - 맞춤 항목(`add_fit`)만 자식에게 원하는 크기를 묻는다. 고정·유연 항목만 담은 stack의 배치는 묻지 않으므로
    //    지금까지와 같다.
    // 남는 자리는 `add_flexible`이 비율대로 나눠 갖는다.
    class stack_element final : public ui_element
    {
    public:
        stack_element(ui_element_id id, stack_config config);

        // 항목 설정을 그대로 주고 담는다.
        // 새 표현력은 전부 이 자리로 들어온다.
        //  - **값을 다듬지 않는다.** 구조체가 말하는 대로 담고 `weight`가 0 이하면
        //    고정 항목이라 `length`를 쓴다. 유연 항목을 만드는 것은 `add_flexible`의
        //    계약이고 그쪽이 0 이하를 1.0으로 다듬는다 — 진입점 둘이 같은 값을 다르게
        //    다듬으면 어느 쪽이 정본인지 사라진다.
        //  - `child`가 nullptr이면 아무것도 담지 않는다 (grid·layer와 같다). 자리만
        //    비우려면 `add_gap`을 쓴다.
        void add(std::unique_ptr<ui_element> child, stack_item item);
        // 주축 길이만 정해 담는다 (논리 픽셀).
        //  - 위 함수의 얇은 편의 함수다. 담는 호출 대부분이 "길이 하나"뿐이라 그
        //    자리를 지정 초기화로 바꾸면 읽기만 나빠진다.
        //  - 교차축 길이는 `.cross_length =`로만 준다. 한 값을 말하는 법이 둘일 때
        //    나쁜 쪽이 실제로 두 번 틀렸다 (`stack_item` 주석).
        void add(std::unique_ptr<ui_element> child, float length);
        // 고정 길이를 뺀 나머지를 `weight` 비율로 나눠 갖는다.
        // `weight`가 0 이하면 1.0으로 본다.
        void add_flexible(std::unique_ptr<ui_element> child, float weight = 1.0f);
        // 주축 길이를 자식이 원하는 크기로 담는다 (`stack_item::fit`).
        //  - 버튼 글·라벨처럼 언어와 글꼴에 따라 길이가 바뀌는 자식을 손으로 어림하지 않고 담는다.
        void add_fit(std::unique_ptr<ui_element> child);
        // 자식 없이 자리만 비운다.
        // 빈 element를 tree에 넣지 않으므로 hit test와 그리기가 늘지 않는다.
        void add_gap(float length);
        void add_flexible_gap(float weight = 1.0f);

        void arrange(const arrange_context& context) override;
        void draw(draw_context& context, const interaction_snapshot& interaction) const override;
        // 자식들의 원하는 크기를 쌓은 크기다 (stack 안에 stack을 맞춤으로 담을 때).
        //  - 주축은 고정 길이·맞춤 길이·유연 항목의 하한·간격·여백의 합이다. 유연 항목은 하한만큼 원한다.
        //  - 교차축은 자식의 교차 길이(`cross_length`, 없으면 원하는 크기) 중 가장 긴 것과 여백이다.
        //  - 자식이 하나도 답하지 않고 맞춤 항목도 없으면 답하지 않는다.
        [[nodiscard]] std::optional<size_f> preferred_size(const measure_context& context, float available_width) const override;

    private:
        struct entry
        {
            // 자리만 비우는 항목은 nullptr다.
            ui_element* child { nullptr };
            stack_item item {};
        };

        // 맞춤 항목은 배치와 부모의 크기 질의에서 같은 폭으로 다시 잰다.
        [[nodiscard]] std::vector<size_f> fitted_sizes(const measure_context& context, float width, float height) const;

        stack_config config_ {};
        std::vector<entry> entries_ {};
    };
}

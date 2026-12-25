#pragma once

#include "luil/theme/ui_style.h"
#include "luil/ui/ui_element.h"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace luil {
    // 선택지를 그리는 방식이다.
    enum class choice_style
    {
        // 세로 목록의 라디오 행이다.
        radio,
        // 가로로 늘어선 선택 묶음이다 (segmented control). 한 판(트랙) 위에서 고른 칸에만 밝은 판이 뜬다.
        toggle,
    };

    // 선택 묶음(`choice_style::toggle`)이 받은 폭을 쓰는 방식이다.
    enum class choice_width
    {
        // 칸을 가장 긴 글에 맞춘 같은 폭으로 놓고 왼쪽에 붙는다. 남는 폭은 비운다.
        //  - 짧은 글의 칸이 멀리 떨어지지 않아 고른 칸이 한눈에 들어온다.
        //  - 받은 폭이 모자라면 칸을 같은 비율로 줄인다.
        fit,
        // 받은 폭을 칸들이 같은 크기로 나눠 갖는다. 설정 화면에서 여러 줄의 묶음을 같은 폭으로 맞출 때 쓴다.
        fill,
    };

    struct choice_item
    {
        // 선택지를 가리키는 앱 정의 값이다 (ui_element_id::owner 규약).
        std::u8string value {};
        std::u8string label {};
        // 거짓이면 이 칸은 고를 수 없다 (조건이 안 맞거나 아직 준비 중인 선택지).
        //  - 눌리지 않고, 방향키·글자 찾기·Tab 진입이 건너뛰며, 골라져 있어도 흐리게 그린다.
        //  - 보조 기술에는 비활성으로 읽힌다 (UIA IsEnabled 거짓 — 고르기도 거절된다).
        //  - 묶음 자체를 끄면(`set_enabled(false)`) 모든 칸이 이렇게 선다.
        bool enabled { true };
    };

    // 고른 값을 담은 메시지다.
    using choice_message_factory = std::function<input_action(const std::u8string& value)>;

    struct choice_group_config
    {
        // 그룹 root의 id(`choice_group`, owner)다. 같은 화면에 그룹이 여럿이면 다르게 준다.
        //  - 항목의 id는 `{ choice, value }`라 이 값을 담지 않는다. 그룹이 여럿이면 항목 값(`choice_item::value`)도
        //    겹치지 않게 짓는다 — 겹치면 초점·접근 tree에서 항목 id가 같아진다.
        std::u8string owner {};
        choice_style style { choice_style::radio };
        std::vector<choice_item> items {};
        // 선택된 값이다 (앱 상태).
        // element는 이 값을 받아 그리고 선택 메시지만 낸다.
        std::u8string selected {};
        // 없으면 선택지가 눌리지 않는다.
        choice_message_factory select {};
        // 묶음의 이름이다 (「테마」·「유형」·「난이도」).
        //
        // **항목만으로는 반쪽이다.** 화면 읽기가 「어두움, 선택됨」까지는 말해도
        // 무엇을 고르는 중인지는 묶음이 말한다 — 화면에 세운 머리글과 같은 말을
        // 적는다. 비면 이름 없는 선택 묶음으로 선다.
        std::u8string name {};
        // 선택 묶음이 받은 폭을 쓰는 방식이다. 라디오에는 뜻이 없다.
        choice_width width { choice_width::fit };
        // 선택 묶음 칸 안의 좌우 여백이다 (논리 픽셀). 음수거나 유한하지 않으면 `choice_segment_padding`(14)이다.
        //  - 맞춤 폭(`preferred_size`)과 그림이 같은 값을 쓴다. 좁은 칸 디자인(4~8)이나 칸 폭이 좁은 설정 화면에서 줄인다.
        //  - 라디오에는 뜻이 없다.
        float segment_padding { -1.0f };
        // 이 묶음만의 트랙 테다. 비면 앱 스타일(`ui_style::choice_group`)을 따른다. 라디오에는 뜻이 없다.
        //  - 그림만 바꾼다. 고대비는 어느 값에서도 테를 두른다 (`track_outline`).
        std::optional<track_outline> outline {};
        // 이 묶음만의 고른 칸 가장자리다. 비면 앱 스타일(`ui_style::choice_group`)을 따른다. 라디오에는 뜻이 없다.
        //  - 비활성 칸은 어느 값이든 같은 그림이다 (`segment_edge`).
        std::optional<segment_edge> selected_edge {};
    };

    // 라디오 행 하나와 선택 묶음 전체(트랙)의 데스크톱 기본 높이다 (논리 픽셀). 실제 높이와 고리의 지름은 스타일이
    // 정한다 (`ui_control_sizes`).
    inline constexpr float choice_radio_row_height { 24.0f };
    inline constexpr float choice_toggle_height { 26.0f };
    // 선택 묶음을 여러 줄 쌓을 때 줄 사이에 두는 간격이다 (논리 픽셀).
    inline constexpr float choice_toggle_gap { 4.0f };
    // 트랙의 안쪽 여백, 칸 사이 간격, 칸 안의 좌우 여백이다 (논리 픽셀).
    inline constexpr float choice_track_padding { 2.0f };
    inline constexpr float choice_segment_gap { 2.0f };
    inline constexpr float choice_segment_padding { 14.0f };
    // 라디오 행의 좌우 여백, 고리의 지름, 고리와 라벨 사이다 (논리 픽셀).
    inline constexpr float choice_radio_inset { 4.0f };
    inline constexpr float choice_radio_ring_size { 14.0f };
    inline constexpr float choice_radio_label_gap { 8.0f };

    // 서로 배타적인 선택을 묶는다.
    // 어느 값이 선택인지는 앱 상태고, element는 값 목록을 그리고 선택 메시지만 낸다.
    //
    // 선택 묶음의 트랙은 `input_background`의 옅은 채움이고, 기본은 `control_border`의 가는 테를 두른다.
    // 테 없는 모양은 앱 스타일의 `choice_group.outline`이나 config의 `outline`으로 고른다. 고대비에서는 그때도 테를 두른다.
    // 고른 칸의 판은 `thumb_background`의 채움에 옅은 구분선(`divider`)의 가장자리다. 가장자리의 색은 `selected_edge`로 고른다.
    class choice_group_element final : public ui_element
    {
    public:
        explicit choice_group_element(choice_group_config config);

        // 지금 설정의 전체 높이다 (논리 픽셀).
        // 담는 쪽이 배치(stack의 길이)에 같은 값을 쓴다.
        //  - `metrics`는 배치에 쓸 스타일의 치수다. 주지 않으면 내장 스타일의 것이다.
        [[nodiscard]] static float height_for(const choice_group_config& config) noexcept;
        [[nodiscard]] static float height_for(const choice_group_config& config, const ui_metrics& metrics) noexcept;

        void arrange(const arrange_context& context) override;
        void draw(draw_context& context, const interaction_snapshot& interaction) const override;
        // 두 스타일 다 선택 container(`radio_group`)로 선다 — 항목의
        // SelectionItem이 container를 물을 때 Selection 패턴이 있는 자리가 답이다.
        // 그리는 모양만 갈릴 뿐 하는 일이 같아, 선택 묶음의 칸도 라디오처럼 자기 선택을 말한다
        // (accessibility-design.md).
        [[nodiscard]] access_info accessibility() const override;
        // 선택 묶음은 `height_for` 높이와, `choice_width::fit`이면 트랙 폭, `fill`이면 받은 폭이다.
        // 라디오는 `height_for` 높이와 가장 긴 라벨에 고리·여백을 더한 폭이다 (`add_fit`으로 담아도 라벨이 잘리지 않는다).
        //  - 칸 글은 스타일의 본문 글자로 잰다 (`measure_context::style_metrics`). 그리기와 같은 글꼴이다.
        [[nodiscard]] std::optional<size_f> preferred_size(const measure_context& context, float available_width) const override;

    private:
        choice_group_config config_ {};
        // 배치가 정한 모양이다 (config의 칸이 있으면 그것, 없으면 앱 스타일).
        choice_group_style style_ {};
    };
}

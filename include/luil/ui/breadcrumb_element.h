#pragma once

#include "luil/ui/ui_element.h"

#include <functional>
#include <string>
#include <vector>

namespace luil {
    // 경로 조각 하나다 (`breadcrumb_config::segments`).
    struct breadcrumb_segment
    {
        // 앱이 조각을 가르는 키다 (자식 id의 owner에 들어간다).
        std::u8string key {};
        std::u8string label {};
        // 아래 단계가 있다. 참이면 조각 뒤에 그것을 여는 꺾쇠 단추가 선다.
        bool has_children { false };
        // 글 앞에 서는 글리프다 (codicon 코드포인트, 0이면 없음 — 집·드라이브·폴더). 폭·접힘·누르는 자리가 그만큼 넓다.
        //  - 글리프는 접근 이름에 넣지 않는다.
        char32_t glyph { 0 };
        // 보조 기술이 읽는 이름이다. 비면 `label`이다 — 글리프만 있고 라벨이 빈 조각("홈")은 이것을 준다.
        std::u8string access_name {};
    };

    // 경로 조각 막대다 (breadcrumb-design.md).
    struct breadcrumb_config
    {
        // 막대를 가르는 키다. 막대·조각·꺾쇠·접은 단추 id의 owner가 이것으로 시작한다.
        std::u8string owner {};
        // 맨 위에서 지금 자리까지다. 마지막이 지금 자리다.
        std::vector<breadcrumb_segment> segments {};
        // 조각을 눌렀다 (왼쪽 누름·Enter·Space). 지금 자리(마지막 조각)는 누를 것이 없다.
        std::function<input_action(const std::u8string& key)> navigate {};
        // 꺾쇠를 눌렀다. 앱이 그 조각의 아래 단계를 메뉴로 연다 — 자리는 문맥의 누른 점이고, 앵커가 필요하면
        // `breadcrumb_chevron_id`로 그 단추를 찾는다.
        std::function<input_action(const std::u8string& key, const ui_action_context& context)> open_children {};
        // 폭이 모자라 앞쪽 조각을 접었을 때 그 "…" 단추를 눌렀다. 접힌 조각의 키다 (앞에서부터).
        //  - 비어 있으면 단추를 세우지 않는다. 접은 자리에는 누를 수도 초점이 설 수도 없는 "…" 표시만 남는다.
        std::function<input_action(const std::vector<std::u8string>& keys, const ui_action_context& context)> open_collapsed {};
        // 조각을 가운데 버튼으로 눌렀다 (새 탭에서 열기). 비어 있으면 받지 않는다.
        std::function<input_action(const std::u8string& key)> middle_click {};
        // 조각을 오른쪽 버튼으로 눌렀다 (컨텍스트 메뉴). 비어 있으면 받지 않는다.
        std::function<input_action(const std::u8string& key, const ui_action_context& context)> context_menu {};
        float font_size { 12.0f };
        // 보조 기술이 읽는 이름이다 (앱의 언어 — "경로"). 막대는 navigation 랜드마크로 선다.
        std::u8string name {};
        // 지금 자리 조각의 이름 뒤에 붙는 상태다 ("현재 위치"). 비어 있으면 붙이지 않는다.
        std::u8string current_label {};
        // 꺾쇠 단추의 tooltip이자 이름의 뒤다 ("하위 항목" → "문서 · 하위 항목").
        std::u8string children_label {};
        // 접은 단추의 tooltip이자 이름이다 ("앞 경로"). 비어 있으면 tooltip이 없고, 접근 이름은 접힌 조각의 이름을
        // " › "로 이은 글이다.
        std::u8string collapsed_label {};
        // 앞에서 이만큼의 조각은 접지 않는다 (작업 공간·드라이브). 0이면 지금처럼 맨 앞부터 접는다.
        //  - 접기는 그 다음 조각부터이고 "…" 단추는 고정 조각 바로 뒤에 선다. 지금 자리는 고정하지 않아도 접지 않는다.
        //  - 고정 조각과 지금 자리마저 들지 않으면 지금처럼 끝 쪽 글을 줄인다.
        std::size_t pinned_leading { 0 };
        // 지금 자리(마지막 조각) 뒤에 늘 칠하는 바탕 칩의 색이다. 비면 바탕이 없다 (지금과 같다).
        //  - 모양은 지나온 조각의 hover 바탕과 같은 모서리다. 역할·이름·hover는 그대로다.
        //  - 팔레트를 받으므로 고대비 팔레트에서는 그 역할 색을 고른다.
        std::function<ui_color(const ui_color_palette& palette)> current_background {};
    };

    // 꺾쇠·접은 단추의 id다. 메뉴의 앵커로 그 자리를 찾을 때 쓴다.
    [[nodiscard]] ui_element_id breadcrumb_segment_id(std::u8string_view owner, std::u8string_view key);
    [[nodiscard]] ui_element_id breadcrumb_chevron_id(std::u8string_view owner, std::u8string_view key);
    [[nodiscard]] ui_element_id breadcrumb_collapsed_id(std::u8string_view owner);

    // 경로 조각과 조각 사이 꺾쇠를 한 줄에 늘어놓는 막대다 (파일 관리자의 주소 막대).
    //
    // **폭이 모자라면 앞부터 접는다.** 앞쪽 조각을 "…" 단추 하나로 접고, 그 단추가 접힌 조각을 메뉴로 열게 한다
    // (`open_collapsed`). 지금 자리는 끝까지 남는다 — 그마저 들어가지 않으면 그 글의 끝을 줄인다.
    //  - 접기는 배치에서 정한다. 같은 설정이라도 폭이 바뀌면 다시 접는다.
    //  - 막대는 Tab의 한 자리다(`focus_group` 가로). ←/→가 조각·꺾쇠 사이를 돈다.
    class breadcrumb_element final : public ui_element
    {
    public:
        explicit breadcrumb_element(breadcrumb_config config);

        // 한 줄의 높이다 (논리 픽셀).
        //  - `metrics`는 배치에 쓸 스타일의 치수다. 주지 않으면 내장 스타일의 것이다.
        [[nodiscard]] static float height_for(const breadcrumb_config& config) noexcept;
        [[nodiscard]] static float height_for(const breadcrumb_config& config, const ui_metrics& metrics) noexcept;
        // 폭 `available_width`(논리 픽셀)에서 앞에서부터 접을 조각의 수다. 배치와 같은 규칙이다.
        //  - 조각이 하나면 0이다. 지금 자리는 접지 않는다.
        //  - 고정 조각(`pinned_leading`)은 세지 않는다. 접히는 것은 그 뒤 조각부터다.
        [[nodiscard]] static std::size_t collapsed_count(const breadcrumb_config& config, const measure_context& context, float available_width);
        // 폭 `available_width`(논리 픽셀)에서 배치한 막대가 실제로 쓰는 폭이다 (접은 뒤의 폭, 논리 픽셀).
        //  - 다 접어도 넘치면 `available_width`다 (끝 글을 줄인다). 무한이면 접지 않은 폭이다.
        [[nodiscard]] static float width_for(const breadcrumb_config& config, const measure_context& context, float available_width);

        void arrange(const arrange_context& context) override;
        void draw(draw_context& context, const interaction_snapshot& interaction) const override;
        [[nodiscard]] access_info accessibility() const override;
        // 그 폭에서 접은 막대의 폭(`width_for`)과 한 줄 높이다. 폭 제한이 없으면 접지 않은 모든 조각의 폭이다.
        //  - 맞춤 항목이 줄어든 폭으로 다시 물을 때 접힌 폭을 답한다 (`stack_item::shrink`).
        [[nodiscard]] std::optional<size_f> preferred_size(const measure_context& context, float available_width) const override;

        // 지난 배치가 접은 조각의 수다.
        [[nodiscard]] std::size_t collapsed() const noexcept;

    private:
        [[nodiscard]] std::u8string collapsed_names() const;

        breadcrumb_config config_ {};
        // 조각마다의 글 element와 꺾쇠(없으면 nullptr)다 (설정 차례).
        std::vector<ui_element*> items_ {};
        std::vector<ui_element*> chevrons_ {};
        // 접은 단추다. 열 길이 없으면 nullptr이고 `overflow_box_`에 표시만 그린다.
        ui_element* overflow_ { nullptr };
        rect_f overflow_box_ {};
        std::size_t collapsed_ { 0 };
    };
}

#pragma once

#include "luil/theme/appearance.h"
#include "luil/theme/ui_theme.h"
#include "luil/ui/ui_element.h"

#include <vector>

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace luil {
    struct theme_picker_config
    {
        std::u8string owner {};
        theme_preference selected { theme_preference::system };
        // 묶음의 접근 이름이다. 비면 기본 문구("테마")다.
        std::u8string name {};
        // 밝게·시스템·어둡게 순서다. 표시 언어는 앱이 정한다. 칸마다 비면 기본 낱말이라 하나만 덮어도 된다.
        std::array<std::u8string, 3> labels {};
        std::function<input_action(theme_preference)> select {};
        // 미리 보기에 얹을 강조색이다. `style`의 목록에서 찾는다 (`accent_for`).
        std::u8string accent_id { default_accent_id };
        // 카드 한 장의 폭과 미리 보기 높이, 카드 사이 간격이다 (논리 픽셀).
        //  - 카드는 이 크기로 고정이다. 받은 폭이 넓어도 늘어나지 않고 왼쪽부터 놓인다 — 미리 보기의 비율이
        //    창 폭에 따라 일그러지지 않는다.
        //  - 세 장이 한 줄에 들지 않으면 다음 줄로 넘어간다. 한 장도 들지 않으면 받은 폭으로 줄인다.
        float card_width { 112.0f };
        float preview_height { 70.0f };
        float gap { 12.0f };
        // 미리 보기를 그릴 스타일이다. 카드의 색이 앱에 적용될 색과 같으려면 화면에 싣는 것과 같은 포인터를 준다.
        //  - 비면 배치 문맥의 스타일(`arrange_context::style`), 그것도 없으면 내장 스타일이다. `ui_frame::style`에만 실은
        //    스타일은 배치가 보지 못하므로 여기에 준다.
        std::shared_ptr<const ui_style> style {};
    };

    // 밝은 화면·시스템(대각선 분할)·어두운 화면을 카드로 고르는 배타 선택이다.
    // Tab에서는 한 자리이고 방향키로 카드를 오간다. 값은 앱이 소유한다.
    // 카드는 고정 크기이고 낮은 폭에서는 다음 줄로 넘어간다.
    // 잠글 때는 배치 전에 `set_enabled(false)`를 건다. 카드가 함께 꺼진다 (`accent_picker_element`도 같다).
    class theme_picker_element final : public ui_element
    {
    public:
        explicit theme_picker_element(theme_picker_config config);
        [[nodiscard]] static float height_for(const theme_picker_config& config, float width) noexcept;
        void arrange(const arrange_context& context) override;
        void draw(draw_context& context, const interaction_snapshot& interaction) const override;
        [[nodiscard]] access_info accessibility() const override;

    private:
        theme_picker_config config_ {};
    };
    struct accent_picker_config
    {
        std::u8string owner {};
        std::u8string selected { default_accent_id };
        // 묶음의 접근 이름이다. 비면 기본 문구("강조색")다.
        std::u8string name {};
        bool include_system { true };
        std::function<input_action(const std::u8string&)> select {};
        // 강조색 목록과 견본의 기본 크기를 읽을 스타일이다. 비면 목록은 내장 스타일의 것이고, 크기는 배치 문맥의 치수다.
        //  - 견본의 수를 배치 전에 알아야 높이와 초점이 서므로 목록은 문맥이 아니라 여기서 온다. 스타일의 강조색을 바꾼
        //    앱은 화면에 싣는 것과 같은 포인터를 준다.
        std::shared_ptr<const ui_style> style {};
        // 견본 한 칸의 한 변과 견본 사이다 (논리 픽셀). 비면 스타일의 `accent_swatch_size`와 `accent_swatch_gap`이다.
        std::optional<float> swatch_size {};
        std::optional<float> swatch_gap {};
    };

    // 스타일의 강조색 목록(`accents_of`)과 시스템 강조색을 고르는 색상 견본이다. 충분한 클릭 영역과 선택 표시를 제공한다.
    // 견본은 그리는 테마에 실제로 적용될 색이라 테마를 바꾸면 함께 바뀐다. 고대비에는 강조색이 적용되지 않으므로 창 바탕의
    // 명암에 맞는 쪽 색에 테를 두른다.
    // 고른 것으로 표시하는 견본은 `selected`가 이 스타일에서 뜻하는 색(`accent_for`)이다. 목록에 없는 id면 화면에 적용되는
    // 기본색이 고른 것으로 선다.
    // 받은 폭에 드는 만큼 한 줄에 놓되 줄마다 개수를 고르게 나눈다 — 마지막 줄에 한두 개만 남지 않는다.
    class accent_picker_element final : public ui_element
    {
    public:
        explicit accent_picker_element(accent_picker_config config);
        // 이 폭에서 견본이 차지하는 높이다 (논리 픽셀).
        //  - `metrics`는 배치에 쓸 스타일의 치수다. 주지 않으면 내장 스타일의 것이다. config의 `style`과 크기 칸이 이것보다
        //    앞선다.
        [[nodiscard]] static float height_for(const accent_picker_config& config, float width) noexcept;
        [[nodiscard]] static float height_for(const accent_picker_config& config, float width, const ui_metrics& metrics) noexcept;
        void arrange(const arrange_context& context) override;
        void draw(draw_context& context, const interaction_snapshot& interaction) const override;
        [[nodiscard]] access_info accessibility() const override;

    private:
        accent_picker_config config_ {};
    };
}

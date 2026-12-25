#pragma once

#include "luil/ui/ui_element.h"

#include <string>

namespace luil {
    // 배지가 말하는 뜻이다. 구체 색은 theme이 그리기 시점에 정한다.
    enum class badge_tone
    {
        // 뜻이 색에 있지 않은 이름표다 (개수·분류·상태 이름).
        neutral,
        // 눈에 띄어야 하는 이름표다 ("새것"·"베타").
        accent,
        // 심각도다. **색과 함께 글리프가 붙는다.**
        //  - 고대비는 경고색과 오류색을 같은 전경색으로 접으므로 색만으로는 둘을
        //    가를 수 없다. 글리프를 설정으로 두면 "글리프 없는 경고 배지"라는 조합이
        //    생기는데 그것은 고대비에서 뜻을 잃은 배지다 — 그래서 tone이 함께 정한다.
        warning,
        error,
    };

    struct badge_config
    {
        std::u8string text {};
        badge_tone tone { badge_tone::neutral };
        float font_size { 11.0f };
        // 범주 이름표(태그·분류)의 색이다. `neutral`일 때만 읽는다 — 테와 글자가 이 색이고 바탕은 중립이다.
        //  - 심각도가 아니므로 글리프는 붙지 않는다. 테는 늘 둘러 고대비에서도 배지가 남는다.
        //  - 팔레트를 받으므로 고대비에서는 그 역할 색(보통 글자색)을 고른다. 비면 지금의 중립 배지다.
        //  - 잡는 것 없는 함수(람다)다. `std::function`이 아니어야 설정이 literal로 남아 `height_for`가 상수식이다.
        ui_color (*tone_color)(const ui_color_palette& palette) { nullptr };
    };

    // 알약 모양의 작은 상태 표시다. 액션도 커서도 갖지 않는다.
    //
    // **폭은 담는 쪽이 준다.** 준 폭이 좁으면 글자가 잘린다(`draw_text_within`) — 배지가 옆 UI를 침범하지 않는다.
    //  - 글에 맞는 폭은 `preferred_size`가 답한다. 맞춤으로 담으면(`stack_element::add_fit`) 글이 잘리지 않는다.
    //
    // 어느 tone이든 **1px 테를 두른다.** 고대비는 바탕을 전부 창 배경으로 접으므로
    // 채우기만으로는 배지가 표면에서 사라진다. 테가 tone의 색을 나르고, 심각도는
    // 거기에 글리프까지 더해 색이 접혀도 뜻이 남는다.
    class badge_element final : public ui_element
    {
    public:
        badge_element(ui_element_id id, badge_config config);

        // 이 설정으로 시스템 글자 배율이 1일 때 배지가 차지할 높이다 (논리 픽셀).
        // 글자 크기 + 7이다. 라벨 한 줄의 기본 높이와 같은 식이라 같은 줄에 나란히 서면 높이가 맞는다.
        //  - 상수식이라 시스템 글자 크기를 읽지 못한다. 글자를 키운 화면의 높이는 `preferred_size`가 답한다. 이 높이로 고정해
        //    담으면 커진 글자의 위아래가 알약을 넘는다.
        [[nodiscard]] static constexpr float height_for(const badge_config& config) noexcept
        {
            return config.font_size + 7.0f;
        }

        // 이 tone이 글리프를 함께 그리는지다.
        // 심각도만 참이다 — test가 "색만으로 말하지 않는다"를 이 함수로 잠근다.
        [[nodiscard]] static constexpr bool shows_glyph(const badge_tone tone) noexcept
        {
            return tone == badge_tone::warning || tone == badge_tone::error;
        }

        void arrange(const arrange_context& context) override;
        // 글과 글리프를 담는 알약 폭(그리기와 같은 식)과 높이다. 높이는 `height_for`이고 시스템 글자를 키우면 글자가 커진
        // 비율로 높다.
        [[nodiscard]] std::optional<size_f> preferred_size(const measure_context& context, float available_width) const override;
        void draw(draw_context& context, const interaction_snapshot& interaction) const override;
        [[nodiscard]] access_info accessibility() const override;

    private:
        badge_config config_ {};
    };
}

#pragma once

#include "luil/theme/ui_style.h"
#include "luil/theme/ui_theme.h"
#include "luil/ui/severity.h"
#include "luil/ui/ui_element.h"

#include <optional>
#include <string>
#include <vector>

namespace luil {
    // 나눠 보이는 막대의 한 구간이다 (디스크의 사용·예약).
    struct progress_segment
    {
        // 이 구간이 차지하는 몫이다 (0..1). 음수·NaN은 0이다.
        float value { 0.0f };
        // 채움 색을 팔레트에서 고르는 함수다. 비면 막대의 채움 색(`tone`, 없으면 `accent`)이다.
        //  - 팔레트에서 고르므로 고대비에서 앱이 고대비 색을 돌려줄 수 있다.
        //  - `std::function`이 아니라 함수 포인터다 — 설정이 literal 형으로 남아 `height_for`가 상수식이다.
        ui_color (*color)(const ui_color_palette&) { nullptr };
        // 보조 기술이 읽는 구간 이름이다 ("Used"). 비면 그 구간은 설명에 들지 않는다.
        std::u8string label {};
    };

    struct progress_config
    {
        // 진행률이다 (0..1). 범위 밖 값은 element가 자른다.
        //  - 자르기가 여기 있어도 되는 이유는 **표시뿐이라서**다. 값을 나르는
        //    컨트롤이라면 다듬기가 값의 임자에게 남아야 하지만(끌기가 쌓이는 자리),
        //    이 element는 받은 값을 그릴 뿐이라 앱 값과 어긋날 여지가 없다.
        float value { 0.0f };
        // 막대 두께다 (논리 픽셀). 양 끝은 이 값의 절반으로 둥글다.
        float thickness { 4.0f };
        // 나눠 보이는 구간이다. 비면 지금처럼 `value` 하나다.
        //  - 있으면 `value`를 읽지 않는다. 앞 구간부터 이어 그리고, 합이 1을 넘으면 넘는 몫을 자른다.
        //  - 이웃한 구간 사이에는 트랙 색 틈(1px)을 남긴다 — 고대비에서 구간 색이 같게 접혀도 경계가 보인다.
        std::vector<progress_segment> segments {};
        // 채움의 심각도 색이다. 비거나 `info`면 `accent`이고, `success`·`warning`·`error`는 그 역할색이다
        // (임계값을 넘은 할당량). 색만으로 말하지 않도록 앱이 옆 글로 까닭을 함께 보이는 것이 좋다.
        std::optional<ui_severity> tone {};
        // 이 막대만의 트랙 테다. 비면 앱 스타일(`ui_style::progress`)을 따른다.
        //  - 그림만 바꾼다. 고대비는 어느 값에서도 테를 두른다 (`track_outline`).
        std::optional<track_outline> outline {};
    };

    // 진행률 막대다.
    //
    // 표시뿐이라 액션도 커서도 갖지 않는다 — 눌러서 자리를 옮기는 것은 slider의
    // 일이고, 둘을 한 element에 담으면 "누를 수 있는 진행률"이라는 불가능한 조합이
    // 생긴다.
    //
    // 트랙은 `input_background`에 `control_border`의 테, 채움은 `accent`다 (`tone`이 있으면 그 역할색, 구간이 있으면 구간 색).
    //  - 기본은 모든 테마에서 테를 두른다. 옅은 채움만으로는 빈 트랙이 바탕에 묻힌다. 테 없는 모양은 앱 스타일의
    //    `progress.outline`이나 config의 `outline`으로 고르고, 고대비에서는 그때도 테를 두른다.
    //  - 트랙에 `accent_soft`를 쓰지 않는다. 고대비에서 그 둘이 같은 색으로 접혀
    //    트랙과 채움의 경계가 사라진다.
    //
    // **값을 모르는 진행은 담지 않는다.** 그 자리는 도는 글리프
    // (`draw_spinning_glyph`)가 이미 갖고 있고, 막대가 그것을 흉내 내면 같은 것을
    // 말하는 법이 둘이 된다. 미끄러지는 토막으로 그리고 싶어지면 그때 설정 하나가
    // 붙는다 — 지금 소비자가 없다.
    class progress_element final : public ui_element
    {
    public:
        progress_element(ui_element_id id, progress_config config);

        // 이 설정으로 막대가 차지할 높이다 (논리 픽셀 — 다른 정적 사이저와 같은 단위).
        //  - `wrap_element`의 사이저들처럼 `constexpr`이라 test가 컴파일 타임에 잠근다.
        [[nodiscard]] static constexpr float height_for(const progress_config& config) noexcept
        {
            return config.thickness > 0.0f ? config.thickness : 0.0f;
        }
        // [0, 1]로 자른 값이다.
        // 그리기와 test가 같은 함수를 쓴다 — 자르는 식이 둘이면 언젠가 어긋난다.
        [[nodiscard]] static constexpr float clamp_value(const float value) noexcept
        {
            if (value < 0.0f)
                return 0.0f;
            return value > 1.0f ? 1.0f : value;
        }
        // 구간마다 그리는 몫이다 — 앞에서부터 더해 1을 넘는 몫을 자른 값이다. 구간이 없으면 빈 목록이다.
        [[nodiscard]] static std::vector<float> segment_extents(const progress_config& config);
        // 보조 기술의 값이다. 구간이 있으면 자른 몫의 합, 없으면 자른 `value`다.
        [[nodiscard]] static float total_value(const progress_config& config);

        void arrange(const arrange_context& context) override;
        void draw(draw_context& context, const interaction_snapshot& interaction) const override;
        [[nodiscard]] access_info accessibility() const override;

    private:
        progress_config config_ {};
        float scale_ { 1.0f };
        // 배치가 정한 트랙 테다 (config가 있으면 그것, 없으면 앱 스타일).
        track_outline outline_ { track_outline::control_border };
    };
}

#pragma once

#include "luil/ui/severity.h"
#include "luil/ui/ui_element.h"

#include <chrono>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace luil {
    // 옛 이름이다. 심각도는 정보 막대와 함께 쓰는 `ui_severity` 하나이고, 값 이름(`toast_severity::info`)이 그대로 통한다.
    using toast_severity = ui_severity;

    // 토스트 한 장의 설정이다.
    // 목록 관리와 만료 판정은 앱의 몫이다.
    //  - 라이브러리는 `now`와 표시 시각으로 남은 시간을 계산해 끝날 무렵 흐려지게만 한다.
    //    사라진 토스트를 목록에서 지우는 것은 앱이다.
    struct toast_config
    {
        // 같은 화면의 토스트를 구분하는 앱 정의 키다 (ui_element_id::owner 규약).
        std::u8string id {};
        std::u8string text {};
        toast_severity severity { toast_severity::info };
        // 라벨과 액션이 모두 있어야 버튼을 만든다.
        //  - 하나만 있으면 "버튼은 있는데 아무 일도 하지 않는" 조합이라 만들지 않는다.
        //  - duration이 있으면 그 시각이 지난 뒤의 누름은 액션을 부르지 않는다. 다 흐려져 보이지 않는 단추가 눌리지 않게 한다.
        //    견주는 시각은 누름을 처리하는 순간의 `std::chrono::steady_clock::now()`다 (누름에는 시각이 실리지 않는다).
        //    그리기 문맥의 `now`를 따로 흘리는 앱(멈춘 시계로 찍는 화면)도 `shown_at`만은 실제 시계의 값이어야 눌린다.
        //    시계를 멈춘(`paused`) 토스트의 누름은 시각을 보지 않고 받는다.
        //  - duration이 0이면 단추가 Tab 자리다. 만료가 있는 토스트의 단추는 Tab이 서지 않고 `ui_command::focus_toasts`로
        //    들어간다 (초점이 얹힌 채 토스트가 사라지면 그 초점이 갈 곳을 잃는다).
        //  - 만료가 있는 토스트의 단추는 포인터로 눌러도 초점을 옮기지 않는다. 입력 칸에 글을 치던 초점이 남는다.
        std::u8string action_label {};
        ui_action action {};
        // 표시를 시작한 시각과 보여 줄 시간이다.
        // duration이 0이면 흐려지지 않고 계속 남는다 (앱이 직접 지울 때까지).
        std::chrono::steady_clock::time_point shown_at {};
        std::chrono::milliseconds duration { 0 };
        // 동작 단추의 폭이다 (논리 픽셀). 0·음수·NaN이면 `toast_action_width`(64)다.
        //  - 라벨 폭에 맞춘 값은 `toast_element::action_width_for`로 묻는다 ("실행 취소"처럼 긴 라벨).
        //  - 배치와 글 폭 예약이 같은 값을 쓴다.
        float action_width { 0.0f };
        // 글의 최대 줄 수다. 1(기본)이면 지금처럼 `toast_height`의 한 줄이고 넘치는 글은 끝을 줄인다.
        //  - 2 이상이면 글 폭에서 줄을 바꾸고 높이가 줄 수만큼 늘어난다 (위아래 여백 10). 넘치는 마지막 줄은 끝을 줄인다.
        //  - 쌓는 배치(`toast_stack_element`)와 만료 흐림이 그 높이를 쓴다. 글리프와 동작 단추는 세로 가운데에 선다.
        //  - 큰 글자에서는 같은 폭에 드는 글이 적어 글 자리가 좁아진다. 시스템 글자 배율을 따르는 앱은 2 이상으로 둔다.
        std::size_t max_lines { 1 };
        // 동작 단추의 툴팁이다. 비면 없다. 보조 기술에는 도움말로 읽히고 이름은 그대로 `action_label`이다.
        std::u8string action_tooltip {};
        // 닫기 단추의 동작이다. 있으면 오른쪽 끝에 닫기 단추가 선다. 목록에서 지우는 것은 앱이다. Tab 자리 규칙은 동작 단추와 같다.
        ui_action dismiss {};
        // 닫기 단추의 툴팁이자 접근 이름이다. 비면 라이브러리의 닫기 글이다 (정보 막대의 닫기 단추와 같은 글).
        std::u8string close_tooltip {};
        // 사용자가 이 토스트를 읽거나 다루는 중인가가 바뀔 때 interaction_controller가 낸다. 참은 시작이고 거짓은 끝이다.
        //  - 마우스·펜 포인터가 토스트 위에 있거나, 토스트를 누르고 있거나, 초점이 그 단추에 있으면 "중"이다. 셋이 겹쳐도 한 번이다.
        //  - 만료의 주인은 앱이다. 앱은 참에서 `paused`를 세우고, 거짓에서 `shown_at`을 멈춘 만큼 뒤로 민 뒤 내린다.
        //  - "중"인 토스트가 tree에서 사라져도 거짓이 한 번 온다. 이미 지운 id의 것은 흘려보낸다.
        //  - 창이 뒤로 가 controller가 초점을 거두면 초점 쪽의 "중"도 끝난다.
        std::function<input_action(bool attended)> attention {};
        // 만료 시계를 멈췄다. 흐려지지 않고 다음 갱신을 예고하지 않는다. duration이 0인 토스트에는 뜻이 없다.
        bool paused { false };
    };

    // 토스트를 쌓을 모서리다.
    enum class toast_corner
    {
        top_left,
        top_right,
        bottom_left,
        bottom_right,
        // slot 가로 가운데다. `margin`은 위·아래 가장자리에만 쓴다.
        top_center,
        bottom_center,
    };

    struct toast_stack_config
    {
        // 같은 화면에 stack이 여럿일 때 구분하는 키다.
        std::u8string owner {};
        toast_corner corner { toast_corner::bottom_right };
        // 이 개수까지만 만든다.
        // 넘치는 설정은 element가 되지 않는다.
        std::size_t maximum_count { 3 };
        // 토스트 사이 간격과 slot 가장자리 여백, 토스트 한 장의 폭이다 (논리 픽셀).
        float spacing { 8.0f };
        float margin { 16.0f };
        float width { 320.0f };
    };

    // 토스트 한 장의 높이와 액션 버튼의 폭이다 (논리 픽셀).
    //  - 동작·닫기 단추의 높이는 스타일의 `controls.row_height`이고 시스템 글자 배율을 따른다. 닫기 단추의 폭은 배율을
    //    곱하지 않은 `controls.row_height`다. 글리프는 글자 배율을 따르지 않고, 폭까지 키우면 큰 글자에서 글 자리가 준다.
    //    둘 다 `toast_close_size`보다 작지 않다. 높이가 32보다 크면 단추가 있는 토스트는 그 위아래 4씩을 더한 높이다.
    inline constexpr float toast_height { 40.0f };
    inline constexpr float toast_action_width { 64.0f };
    // 닫기 단추의 폭과 두 단추의 높이의 하한이다.
    inline constexpr float toast_close_size { 24.0f };
    // 끝나기 전 흐려지는 데 쓰는 시간이다.
    inline constexpr std::chrono::milliseconds toast_fade { 300 };

    // 잠깐 나타났다 사라지는 알림 한 장이다.
    // 심각도는 팔레트의 역할색으로 그리고, 액션 버튼과 닫기 단추는 설정이 있을 때만 만든다.
    // duration이 있으면 next_update로 흐려지기 시작하는 시각을 예고해 그때까지는 다시 그리지 않는다.
    class toast_element final : public ui_element
    {
    public:
        explicit toast_element(toast_config config);

        // 라벨 `label`이 잘리지 않는 동작 단추 폭이다 (논리 픽셀). 글자 단추의 맞춤 폭과 같은 식이라 64보다 작지 않다.
        [[nodiscard]] static float action_width_for(const measure_context& context, std::u8string_view label);
        // 폭 `width`(논리 픽셀)에서 토스트 한 장의 높이다. `max_lines`가 1이면 `toast_height`이고, 스타일의 단추가 그 안에
        // 들지 않으면 단추에 맞춘 높이다.
        [[nodiscard]] static float height_for(const toast_config& config, const measure_context& context, float width);

        // `now` 시점의 불투명도다 [0, 1].
        // duration이 0이거나 멈췄으면(`paused`) 항상 1이고, 남은 시간이 toast_fade 아래로 내려가면 비례해 줄어든다.
        // 시각만의 함수라 어느 frame에 그려도 같은 값이 나온다 (spinner와 같은 규칙).
        [[nodiscard]] float opacity_at(std::chrono::steady_clock::time_point now) const noexcept;
        // 설정의 `attention`이다. interaction_controller가 바뀜을 알릴 때 쓴다.
        [[nodiscard]] const std::function<input_action(bool attended)>& attention() const noexcept;

        void arrange(const arrange_context& context) override;
        void draw(draw_context& context, const interaction_snapshot& interaction) const override;
        [[nodiscard]] std::optional<std::chrono::steady_clock::time_point> next_update(const update_context& context, const interaction_snapshot& interaction) const override;
        [[nodiscard]] access_info accessibility() const override;
        // 받은 폭 전체와 그 폭의 높이(`height_for`)다. 폭 제한이 없으면 글 한 줄과 양옆 부품이 차지하는 폭이다.
        [[nodiscard]] std::optional<size_f> preferred_size(const measure_context& context, float available_width) const override;

    private:
        toast_config config_ {};
        ui_element* action_ { nullptr };
        ui_element* close_ { nullptr };
        // 배치에서 정한 닫기 단추의 폭이다 (논리 픽셀). 그리기의 글 폭이 같은 값을 읽는다.
        float close_width_ { toast_close_size };
    };

    // 토스트 여러 장을 slot의 한 모서리에 쌓는 컨테이너다.
    // 목록과 순서는 앱이 정하고 여기는 자리만 잡는다.
    //  - 위 모서리는 첫 장이 가장 위에, 아래 모서리는 첫 장이 가장 아래(모서리 쪽)에 온다.
    class toast_stack_element final : public ui_element
    {
    public:
        toast_stack_element(toast_stack_config config, std::vector<toast_config> toasts);

        void arrange(const arrange_context& context) override;
        void draw(draw_context& context, const interaction_snapshot& interaction) const override;

    private:
        toast_stack_config config_ {};
        std::vector<toast_element*> toasts_ {};
    };
}

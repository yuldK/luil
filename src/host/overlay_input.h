#pragma once

#include "luil/messaging/latest_slot.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_events.h"
#include "luil/ui/ui_interaction.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace luil {
    // 주 표면 위에 겹친 popup 하나의 입력 자리다.
    struct overlay_area
    {
        // popup id다. 이 layer의 이벤트에 표면 id로 실린다.
        std::u8string id {};
        // 주 tree 좌표의 자리다 (물리 픽셀).
        rect_f bounds {};
        float scroll_y { 0.0f };
        float max_scroll_y { 0.0f };
        // 같은 frame의 tree다. 자리를 다시 넘길 때까지 호스트가 소유한다.
        const ui_tree* tree { nullptr };
        float scale { 1.0f };
        // 같은 frame의 `ui_frame::style`이다. tree에 스타일이 없을 때 그리기가 쓰는 값이라 휠 한 칸도 이것을 따른다.
        // 비면 내장 스타일이다. 자리가 함께 쥐므로, 자리를 다시 넘기기 전에 호스트가 frame을 놓아도 된다.
        std::shared_ptr<const ui_style> style {};
    };

    [[nodiscard]] float overlay_scroll_to_show(float offset, float maximum, float height, const rect_f& target) noexcept;

    struct overlay_scroll
    {
        std::u8string surface {};
        float offset { 0.0f };
    };

    // 이벤트 하나를 layer로 보낸 결과다.
    struct routed_input
    {
        std::vector<raw_input_event> events {};
        // 어느 popup도 아닌 곳을 눌렀다 (`popup_dismiss_reason::pointer_press_outside`).
        bool pressed_outside { false };
        // 어느 popup도 아닌 곳에서 휠을 굴렸다 (`popup_dismiss_reason::wheel_scrolled`).
        bool wheel_outside { false };
        // 다음 이벤트를 보내기 전에 호스트가 이 위치로 옮긴다.
        std::optional<overlay_scroll> scroll {};
    };

    // 창 하나에 popup을 겹쳐 그리는 플랫폼(모바일)이 포인터 입력을 layer로 보낸다.
    //
    // 데스크톱은 popup마다 창이 있어 OS가 이 일을 한다. 여기서는 같은 결과를 낸다: 이벤트에
    // popup의 표면 id와 popup 좌표를 싣고, controller가 `surface_tree_list`에서 그 tree를 찾는다
    // (popup-overlay-design.md).
    //  - 누름은 그 자리의 맨 위 layer로 간다. 그 접촉의 이동·뗌·취소는 밖으로 나가도 같은
    //    layer로 간다 (Win32의 암묵적 캡처와 같다).
    //  - 마우스·펜의 호버가 다른 layer로 옮겨 가면 앞 layer에 이탈을 낸다.
    //  - 키는 지나간다. 키는 논리 초점이 라우팅한다.
    //  - 창도 시계도 모른다. UI thread에서만 쓴다.
    class overlay_input_router
    {
    public:
        // 지금 frame의 popup 자리다. 뒤의 것이 위다.
        void set_areas(std::vector<overlay_area> areas);
        void set_touch_config(const touch_gesture_config& config) noexcept;
        // 입력에 건 설정(`app_host::touch_config_in_effect`)을 따라간다. 본 판이면 아무 일도 없다. 호스트가 `route` 앞에서
        // 부른다. 설정을 쓰는 곳이 `route`뿐이라, 새 frame 없이 바뀐 설정도 다음 이벤트부터 선다.
        void follow_touch_config(const messaging::versioned<touch_gesture_config>& config) noexcept;
        [[nodiscard]] routed_input route(raw_input_event event);

    private:
        struct pending_pan
        {
            // 판정 거리는 주 표면 좌표, 내부 요소의 임자는 누른 tree 좌표로 본다.
            point_f start {};
            point_f tree_start {};
            float distance { 0.0f };
            std::chrono::steady_clock::time_point deadline {};
        };

        struct capture
        {
            pointer_device device { pointer_device::mouse };
            std::uint32_t pointer_id { 0 };
            std::u8string surface {};
            float origin_x { 0.0f };
            float origin_y { 0.0f };
            // 같은 포인터로 눌린 버튼 수다 (마우스는 둘을 겹쳐 누를 수 있다).
            int buttons { 0 };
            std::optional<pending_pan> pan {};
            bool surface_scrolling { false };
            bool suppressed { false };
        };

        [[nodiscard]] const overlay_area* hit(float x, float y) const noexcept;
        [[nodiscard]] const overlay_area* area_for(const std::u8string& surface) const noexcept;
        [[nodiscard]] capture* find(pointer_device device, std::uint32_t pointer_id) noexcept;
        [[nodiscard]] bool take_touch_pan(capture& held, point_f to, std::chrono::steady_clock::time_point time, routed_input& result);
        // 호버를 이 표면으로 옮긴다. 다른 표면에서 오면 앞 표면에 이탈을 낸다.
        void hover(pointer_device device, const std::u8string& surface, std::vector<raw_input_event>& events);

        std::vector<overlay_area> areas_ {};
        std::vector<capture> captures_ {};
        touch_gesture_config touch_ {};
        // 마지막으로 따라간 설정의 판이다. 0이면 아직 없다.
        std::uint64_t touch_version_ { 0 };
        bool hovering_ { false };
        pointer_device hover_device_ { pointer_device::mouse };
        std::u8string hover_surface_ {};
    };
}

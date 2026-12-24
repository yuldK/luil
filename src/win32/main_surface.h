#pragma once

#include "win32/caption_surface.h"
#include "win32/layered_placement.h"

namespace luil::win32 {
    // 주 창의 표면이다.
    // caption chrome 위에 셋을 더한다: host가 없을 때의 대체 화면(smoke),
    // tree에 등록된 caption 버튼 액션, 시간 예고 걸기.
    class main_surface final : public caption_surface
    {
    public:
        explicit main_surface(surface_context& context) noexcept
            : caption_surface { context }
        {
        }

        // 레이어드 표시에서 미룬 배치를 묻는 자리다. 표준 표시는 비워 둔다.
        void set_placement_host(layered_placement_host* const host) noexcept
        {
            placement_host_ = host;
        }

    private:
        void begin_frame(frame_state& state, bool presenting) override;
        void placement_presented(const screen_bounds& bounds) override;
        void prepare_frame(frame_state& state) override;
        [[nodiscard]] bool execute_caption_button(WPARAM hit) override;

        layered_placement_host* placement_host_ { nullptr };
        // 미룬 배치를 낸 frame의 직전 창 사각형이다. 낸 뒤의 뒤처리가 무엇이 바뀌었는지 본다.
        screen_bounds presented_from_ {};
    };
}

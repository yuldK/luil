#pragma once

#include "host/surface_invalidate.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_tree.h"

#include <chrono>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace luil::win32 {
    // 표면들이 `next_update`로 예고한 시각을 모아 timer 하나의 지연을 정하고, **그때 깨울 표면을 기억한다**.
    // 그 기억이 이 형의 핵심이다 — 없으면 보조 창 하나의 회전 표시가
    // 모든 창을 같은 주기로 끌고 간다 (rendering.md).
    //  - 창도 timer도 모른다. 답대로 timer를 걸고 끄는 것은 부르는 쪽이라 창 없이 시험한다.
    class update_schedule
    {
    public:
        // 표면들에 물어 지금부터 몇 밀리초 뒤에 깨울지 답한다. 예고가 없으면 빈 값이다.
        //  - `caller`는 지금 그리는 표면의 id이고 `interaction`은 그 표면의 것이다. 부르는 표면이 없으면(되걸기) 둘 다 nullptr이고,
        //    그때는 모든 표면이 발행본을 자기 것으로 거른 값으로 답한다.
        //  - `visit(ask)`는 살아 있는 표면마다 `ask(tree, id)`를 부른다. `read_published()`는 거르기 전 발행본을 돌려준다.
        //  - `surface_count`는 자리를 미리 잡는 데만 쓴다.
        template<typename visit_type, typename read_type>
        [[nodiscard]] std::optional<unsigned int> collect(const update_context& context, const std::chrono::milliseconds repaint_interval, const std::u8string* const caller, const interaction_snapshot* const interaction, const std::size_t surface_count, visit_type&& visit, read_type&& read_published)
        {
            std::vector<surface_update_deadline> deadlines {};
            deadlines.reserve(surface_count);
            // 부르는 표면의 것은 이미 손에 있다 (거기에만 caption hover가 얹혀
            // 있어 caption tooltip의 지연 시각이 여기서 나온다). 나머지 표면에는
            // 거르기 전 발행본을 그 표면의 것으로 걸러 준다 — 부르는 표면의
            // 것을 그대로 주면 그 표면에서 난 초점·hover가 이미 지워져 있어
            // popup 안 caret이 깜빡일 시각을 아무도 예고하지 않는다
            // (multi-window-design.md).
            //  - 발행본은 **남의 표면이 실제로 있을 때만** 집는다. 이 함수는
            //    표면을 그릴 때마다 돌고 스냅샷 하나는 문자열 넷과 끌기 payload
            //    (파일 목록)를 실은 값이라, 창이 하나뿐인 앱에서 매 frame 한 벌을
            //    더 복사하게 둘 이유가 없다. `noexcept` 안의 할당도 그만큼 준다.
            //    되걸기(`caller`가 nullptr)에는 부르는 표면이 없어 첫 표면부터
            //    발행본을 집는다 — 그 길은 render마다가 아니라 tick마다다.
            std::optional<interaction_snapshot> published {};
            const auto ask = [&](const ui_tree* const tree, const std::u8string& id) {
                if (tree == nullptr)
                    return;
                if (caller != nullptr && id == *caller)
                {
                    deadlines.push_back(surface_update_deadline { id, tree->next_update(context, *interaction) });
                    return;
                }
                if (published.has_value() == false)
                    published = read_published();
                std::optional<std::chrono::steady_clock::time_point> next { tree->next_update(context, interaction_for_surface(*published, id)) };
                // 부르는 표면이 아닌 것에는 **그 표면만 아는 상태가 빠져 있다.**
                // caption hover는 비클라이언트 메시지로만 와 발행본에 실리지
                // 않으므로 여기서는 되살릴 수 없다. 그 표면이 스스로 답했던 시각을
                // 잊으면, 다른 표면이 애니메이션 중인 동안 그 표면은 다시 그려지지
                // 않아 예고를 다시 낼 기회조차 없다 — **caption tooltip이 영영 뜨지
                // 않는 길**이 그것이다. 아직 지나지 않은 이전 예고를 잇는다.
                //  - 틀려도 방향은 더 그리는 쪽이고, 그 표면이 그려지는 순간
                //    자기 상호작용으로 답한 값이 이것을 덮는다.
                for (const surface_update_deadline& remembered : remembered_)
                {
                    if (remembered.surface != id || remembered.next.has_value() == false || *remembered.next <= context.now)
                        continue;
                    if (next.has_value() == false || *remembered.next < *next)
                        next = remembered.next;
                }
                deadlines.push_back(surface_update_deadline { id, next });
            };
            visit(ask);

            update_timer_plan plan { plan_update_timer(deadlines, context.now, repaint_interval) };
            wake_ = std::move(plan.wake);
            // 다음 되걸기가 이을 수 있게 이번 답을 남긴다.
            // 사라진 표면의 것은 목록이 살아 있는 표면으로 다시 세워지며 빠진다.
            remembered_ = std::move(deadlines);
            if (plan.armed == false)
                return std::nullopt;
            return plan.delay_milliseconds;
        }

        // 정한 시각에 깨울 표면들이다. "그 시각을 답한 표면"을 timer와 함께 들고 있는 것이 표면별 다시 그리기의
        // 절반이다 — 나머지 절반은 frame 대조가 낸다 (rendering.md).
        [[nodiscard]] const std::vector<std::u8string>& wake() const noexcept
        {
            return wake_;
        }

    private:
        std::vector<std::u8string> wake_ {};
        // 표면마다 마지막으로 답한 예고다.
        // 되걸 때는 부르는 표면이 없어 caption hover 같은 UI thread만의 상태를
        // 되살릴 수 없으므로, 아직 지나지 않은 이전 답을 잇는 근거로 쓴다.
        std::vector<surface_update_deadline> remembered_ {};
    };
}

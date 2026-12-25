#pragma once

#include "host/app_call_guard.h"
#include "host/popup_dismiss.h"

#include <functional>
#include <optional>

namespace luil::android {
    // 닫힘 계기 하나를 popup 하나에 물은 답이다.
    struct popup_dismiss_answer
    {
        // 배분할 동작이다. 없으면 nullopt다.
        std::optional<input_action> action {};
        // popup이 이 계기를 썼다. 뒤로 가기와 Esc는 이것이 참이면 화면의 뒤로 가기로 넘기지 않는다.
        bool handled { false };
    };

    // 앱의 factory를 방벽 안에서 부른다. 던지면 `report`를 한 번 부르고 동작 없이 답한다.
    //  - 던진 뒤로 가기·Esc는 쓴 것으로 답한다. popup이 떠 있는 채로 화면을 떠나지 않게 한다. 빈 액션은 앱이 이 계기에는
    //    닫지 않기로 한 것이라 쓰지 않은 것이다.
    //  - 다른 계기는 던져도 쓰지 않은 것이다. popup이 닫히지 않았다.
    template<typename report_type>
    [[nodiscard]] popup_dismiss_answer ask_popup_dismiss(const std::function<input_action(popup_dismiss_reason)>& dismiss, bool& requested, const popup_dismiss_reason reason, report_type&& report) noexcept
    {
        bool threw { false };
        const auto ask = [&] { return take_popup_dismiss_action(dismiss, requested, reason); };
        const auto failed = [&] {
            threw = true;
            report();
        };
        popup_dismiss_answer answer { .action = guard_app_call(ask, failed) };
        answer.handled = answer.action.has_value() || (threw && reason == popup_dismiss_reason::escape_key);
        return answer;
    }
}

#pragma once

#include "host/app_call_guard.h"
#include "luil/app/app_delegate.h"
#include "luil/ui/app_message.h"

#include <optional>
#include <utility>

// 표면의 크기를 앱에 알린 기록이다 (`app_delegate::make_metrics_message`). OS를 모른다. Android와 iOS의 host가 주 표면에 쓰고,
// macOS host는 주 창·보조 창·도킹 표면마다 하나씩 든다.
//  - 같은 값이면 다시 묻지 않는다.
//  - 앱의 함수가 던지면 알리지 못한 것이다. 그 뒤의 `ask_again`이 기록을 잊어 다음 `take`가 값이 같아도 다시 묻는다. 빈 메시지를
//    돌려준 것은 답이라 잊지 않는다.
//  - 던진 자리에서 곧바로 잊지 않는 것은 배치마다 `take`를 부르는 길 때문이다. 계속 던지는 앱을 배치마다 부르고 진단이 쌓인다.
//    `ask_again`은 창·외양 알림에서만 부른다.
namespace luil {
    class window_metrics_report
    {
    public:
        // `metrics`가 알린 값과 다르면 `make(metrics)`의 메시지를 준다. 같으면 묻지 않고 빈 메시지다.
        //  - `make`가 던지면 `report`가 진단을 남기고 빈 메시지를 준다.
        template<typename make_type, typename report_type>
        [[nodiscard]] app_message take(const window_metrics& metrics, make_type&& make, report_type&& report) noexcept
        {
            if (reported_ == metrics)
                return {};
            reported_ = metrics;
            threw_ = false;
            return guard_app_call([&] { return make(metrics); }, [&] {
                threw_ = true;
                report();
            });
        }

        // 지난번 물음에 앱이 던졌으면 기록을 잊는다.
        void ask_again() noexcept
        {
            if (std::exchange(threw_, false))
                reported_.reset();
        }

        // 값 밖의 것(글자 크기 표)이 바뀌었다. 다음 `take`가 값이 같아도 묻는다.
        void forget() noexcept
        {
            reported_.reset();
        }

    private:
        std::optional<window_metrics> reported_ {};
        bool threw_ { false };
    };
}

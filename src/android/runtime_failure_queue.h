#pragma once

#include "luil/app/app_delegate.h"

#include <deque>
#include <functional>
#include <string>

// 실행 중 실패를 앱에 낼 차례다 (docs/concepts/threading-model.md의 "실행 중 실패").
// JNI도 NDK 헤더도 쓰지 않아 Windows의 core test에서도 돈다.
namespace luil::android {
    // 난 실패를 쌓아 두었다가 하나씩 낸다.
    //  - 실패는 그리기나 명령 처리 한가운데서 난다. 거기서 앱의 훅을 부르면 훅이 같은 자리로 다시 들어올 수 있어, host는 난
    //    자리에서 `push`만 하고 루프의 한 차례가 끝난 자리에서 `deliver`를 부른다.
    //  - 진단은 쌓을 때 남긴다. 앱이 받든, 버려져 앱에 가지 않든 실패마다 한 번 남는다.
    //  - UI thread에서만 쓴다.
    class runtime_failure_queue
    {
    public:
        using report_function = std::function<void(const std::u8string&)>;
        // 앱의 훅이다. 앱이 받았으면 참이다.
        using notify_function = std::function<bool(const runtime_failure&)>;
        // 앱이 받지 않은 끝내는 실패를 사용자에게 알린다.
        using tell_user_function = std::function<void(const runtime_failure&)>;

        explicit runtime_failure_queue(report_function report);

        void push(runtime_failure failure);
        // logic이나 input thread가 멈췄다. 처음 한 번만 쌓으므로 `app_host::faulted()`가 참인 동안 차례마다 불러도 된다.
        void push_worker_failure(std::u8string message);
        // 멈춘 worker를 이미 쌓았다.
        [[nodiscard]] bool worker_failure_seen() const noexcept;
        // 낼 것이 있다. 참이면 다음 이벤트를 기다리며 잠들지 않는다.
        [[nodiscard]] bool pending() const noexcept;
        // 먼저 난 것 하나를 낸다. 참이면 앱을 끝내야 한다.
        //  - 훅이 도는 동안 다시 부르면 아무것도 내지 않는다. 그동안 쌓인 것은 훅이 돌아온 뒤의 차례에 나온다.
        //  - 끝내는 실패(`fatal`)를 냈으면 훅의 답과 관계없이 참이다. 남은 것과 그 뒤에 쌓는 것은 진단만 남기고 버린다.
        //  - 훅이 던지면 받지 않은 것으로 본다.
        //  - `tell_user`는 끝내는 실패를 앱이 받지 않았을 때만, 훅이 돌아온 뒤 한 번 부른다. 던져도 끝내기는 이어진다.
        [[nodiscard]] bool deliver(const notify_function& notify, const tell_user_function& tell_user = {});

    private:
        report_function report_ {};
        std::deque<runtime_failure> failures_ {};
        bool worker_failure_seen_ { false };
        bool notifying_ { false };
        // 끝내는 실패를 냈다.
        bool closed_ { false };
    };
}

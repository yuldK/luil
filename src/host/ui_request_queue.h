#pragma once

#include <functional>
#include <mutex>
#include <utility>
#include <vector>

namespace luil {
    // 다른 thread가 넣고 UI thread가 신호를 받아 한꺼번에 꺼내는 요청 큐다. 창 메시지는 인자를 담지 못하므로 내용은
    // 여기로 나르고 신호는 깨우기만 한다.
    //  - 넣을 때마다 한 번 신호를 낸다. 신호를 잃어도 요청은 남아 다음 신호에서 함께 나간다.
    //  - **상한이 없고 버리지 않는다.** 앱이 낸 종료·닫기처럼 다시 내지 않는 요청을 싣는다. UI thread가 묶인 동안 거듭
    //    넣으면 그만큼 쌓인다.
    template<typename Request>
    class ui_request_queue
    {
    public:
        // UI thread를 깨우는 길을 단다. 다른 thread가 이 큐를 쓰기 전에 한 번 부른다.
        void connect(std::function<void()> wake)
        {
            wake_ = std::move(wake);
        }

        // 플랫폼이 길을 달지 않은 큐는 아무것도 받지 않는다.
        void push(Request request)
        {
            if (wake_ == nullptr)
                return;
            {
                const std::lock_guard<std::mutex> lock { mutex_ };
                requests_.push_back(std::move(request));
            }
            // 깨우기는 자물쇠 밖이다. 깨어난 쪽이 곧바로 꺼낸다.
            wake_();
        }

        // input thread에 건네는 넣기다. 길이 없으면 비어 있어, 받는 쪽이 길이 없는 것을 안다.
        [[nodiscard]] std::function<void(Request)> pusher()
        {
            if (wake_ == nullptr)
                return {};
            return [this](Request request) { push(std::move(request)); };
        }

        [[nodiscard]] std::vector<Request> take()
        {
            const std::lock_guard<std::mutex> lock { mutex_ };
            return std::exchange(requests_, {});
        }

    private:
        std::function<void()> wake_ {};
        std::mutex mutex_ {};
        std::vector<Request> requests_ {};
    };
}

#pragma once

#include "luil/messaging/channel.h"

#include <algorithm>
#include <cstddef>
#include <functional>
#include <mutex>
#include <utility>
#include <vector>

namespace luil {
    // UI thread가 꺼내지 않은 요청이 이만큼이면 상한을 지키는 요청은 받지 않는다. app inbox의 상한과 같다.
    inline constexpr std::size_t ui_request_queue_capacity { 1024 };

    // 요청마다 상한을 어떻게 지키는지다. 비워 두면 모든 요청이 상한을 지킨다.
    template<typename Request>
    struct ui_request_rules
    {
        // 참이면 줄이 상한에 닿았어도 받는다. 잃으면 다시 낼 쪽이 없거나 앱이 답을 기다리는 요청이다.
        bool (*always_accepted)(const Request& request) { nullptr };
        // 늘 받는 요청을 상한에 닿은 줄에 더하기 전에 묻는다. 참이면 이미 줄에 선 것이 새 요청을 대신한다.
        bool (*replaced_by)(const Request& queued, const Request& added) { nullptr };
    };

    // 다른 thread가 넣고 UI thread가 신호를 받아 한꺼번에 꺼내는 요청 큐다. 창 메시지는 인자를 담지 못하므로 내용은
    // 여기로 나르고 신호는 깨우기만 한다.
    //  - 넣을 때마다 한 번 신호를 낸다. 신호를 잃어도 요청은 남아 다음 신호에서 함께 나간다. 그래서 상한 때문에 받지 않을
    //    때도 신호는 낸다. 신호를 잃은 채 가득 찬 줄이 영영 막히지 않게 하려는 것이다.
    //  - **줄의 길이가 `ui_request_queue_capacity`에 닿으면 새 요청을 거절하고 센다.** UI thread가 묶인 동안 거듭 넣어도
    //    메모리가 끝없이 자라지 않는다. 이미 선 요청은 버리지 않는다.
    //  - `ui_request_rules`가 고른 요청은 상한 밖이다. 상한을 지키는 요청과 한 줄에 낸 차례대로 서고 길이에도 든다.
    //  - 통계의 `posted`는 받은 수(다른 요청이 대신한 것 포함), `rejected`는 상한이나 넣다가 난 예외로 받지 못한 수다.
    //    `dropped_oldest`는 늘 0이고, 길을 달지 않은 큐는 세지 않는다.
    template<typename Request>
    class ui_request_queue
    {
    public:
        ui_request_queue() = default;
        explicit ui_request_queue(const ui_request_rules<Request> rules)
            : rules_ { rules }
        {
        }

        // UI thread를 깨우는 길을 단다. 다른 thread가 이 큐를 쓰기 전에 한 번 부른다.
        void connect(std::function<void()> wake)
        {
            wake_ = std::move(wake);
        }

        // 받았으면 참이다. 플랫폼이 길을 달지 않은 큐는 아무것도 받지 않는다. 넣기와 깨우기의 예외는 부른 쪽으로 나간다.
        bool push(Request request)
        {
            if (wake_ == nullptr)
                return false;
            const bool accepted { insert(std::move(request)) };
            // 깨우기는 자물쇠 밖이다. 깨어난 쪽이 곧바로 꺼낸다.
            wake_();
            return accepted;
        }

        // `push`와 같고 예외를 내지 않는다. 넣다가 던지면 거짓이다. 넣은 뒤의 깨우기가 던지면 요청은 줄에 남아 다음 신호에서
        // 나가므로 참이다.
        bool try_push(Request&& request) noexcept
        {
            if (wake_ == nullptr)
                return false;
            bool accepted { false };
            try
            {
                accepted = insert(std::move(request));
            }
            catch (...)
            {
                return false;
            }
            try
            {
                wake_();
            }
            catch (...)
            {
            }
            return accepted;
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

        // 어느 thread에서 불러도 된다.
        [[nodiscard]] messaging::channel_statistics statistics() const
        {
            const std::lock_guard<std::mutex> lock { mutex_ };
            return statistics_;
        }

    private:
        [[nodiscard]] bool insert(Request&& request)
        {
            const std::lock_guard<std::mutex> lock { mutex_ };
            try
            {
                const bool full { requests_.size() >= ui_request_queue_capacity };
                if (full && (rules_.always_accepted == nullptr || rules_.always_accepted(request) == false))
                {
                    ++statistics_.rejected;
                    return false;
                }
                const auto replaces = [this, &request](const Request& queued) { return rules_.replaced_by(queued, request); };
                if (full == false || rules_.replaced_by == nullptr || std::any_of(requests_.begin(), requests_.end(), replaces) == false)
                    requests_.push_back(std::move(request));
            }
            catch (...)
            {
                ++statistics_.rejected;
                throw;
            }
            ++statistics_.posted;
            statistics_.peak_depth = std::max(statistics_.peak_depth, requests_.size());
            return true;
        }

        ui_request_rules<Request> rules_ {};
        std::function<void()> wake_ {};
        mutable std::mutex mutex_ {};
        std::vector<Request> requests_ {};
        messaging::channel_statistics statistics_ {};
    };
}

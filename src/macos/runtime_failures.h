#pragma once

#include "luil/app/app_delegate.h"

#include <algorithm>
#include <deque>
#include <optional>
#include <string>
#include <utility>

// 실행 중 실패를 앱에 알리는 차례다 (`app_delegate::on_runtime_failure`, docs/concepts/threading-model.md의 "실행 중 실패").
// macOS와 iOS host가 함께 쓴다. AppKit·UIKit을 모르는 층이라 core test로 돈다.
//  - 난 자리에서는 쌓기만 한다. 훅을 부르는 것은 host가 run loop의 한 차례를 따로 얻은 뒤다.
//  - UI thread에서만 쓴다.
namespace luil::macos {
    // 실패 하나를 짓는다. worker가 멈춘 것과 주 창을 그리지 못한 것이 치명적이다.
    //  - 진단은 비지 않는다 (`runtime_failure::message`의 약속). 까닭을 받지 못했으면 그렇다고 적는다.
    [[nodiscard]] inline runtime_failure make_runtime_failure(const runtime_failure_kind kind, std::u8string message, std::u8string surface = {}, std::u8string path = {})
    {
        runtime_failure failure { .kind = kind };
        failure.message = message.empty() ? std::u8string { u8"The operation failed without a description." } : std::move(message);
        failure.fatal = kind == runtime_failure_kind::worker_stopped
            || (kind == runtime_failure_kind::render_failed && surface.empty())
        ;
        failure.surface = std::move(surface);
        failure.path = std::move(path);
        return failure;
    }

    // 통지가 도는 동안 미룬 닫기다. 여럿이 오면 큰 값이 남는다.
    //  - 앱이 낸 닫기는 닫힘 훅의 빗장을 비켜 가고 끝내기는 훅을 거치지 않으므로, 사용자의 닫기에 묻히지 않게 한다.
    enum class deferred_close
    {
        none,
        user,
        app,
        exit,
    };

    class runtime_failure_queue
    {
    public:
        // 실패 하나를 쌓는다. 치명적인 실패를 이미 알렸으면 버린다. 앱은 끝나는 중이다.
        void push(runtime_failure failure)
        {
            if (finished_ == false)
                pending_.push_back(std::move(failure));
        }

        // worker가 멈춘 것을 처음 본 것인가다. 멈춤은 되돌아오지 않아 한 번만 참이다.
        [[nodiscard]] bool first_worker_stop() noexcept
        {
            return std::exchange(worker_stop_seen_, true) == false;
        }

        // 낼 것이 있고 도는 통지가 없는가다. 참이면 host가 다음 차례를 청한다.
        [[nodiscard]] bool ready() const noexcept
        {
            return delivering_ == false && pending_.empty() == false;
        }

        // 통지가 도는 중인가다.
        [[nodiscard]] bool delivering() const noexcept
        {
            return delivering_;
        }

        // 가장 먼저 쌓인 실패를 꺼내 통지를 시작한다. 낼 것이 없거나 이미 도는 중이면 비었다.
        [[nodiscard]] std::optional<runtime_failure> begin()
        {
            if (ready() == false)
                return std::nullopt;
            std::optional<runtime_failure> failure { std::move(pending_.front()) };
            pending_.pop_front();
            delivering_ = true;
            return failure;
        }

        // 통지가 끝났다. 도는 동안 미룬 닫기를 돌려준다.
        //  - 치명적인 실패였으면 남은 실패와 미룬 닫기를 버린다. 답과 관계없이 끝내므로 뒤이어 낼 것이 없다.
        [[nodiscard]] deferred_close end(const bool fatal) noexcept
        {
            delivering_ = false;
            const deferred_close close { std::exchange(close_, deferred_close::none) };
            if (fatal == false)
                return close;
            finished_ = true;
            pending_.clear();
            return deferred_close::none;
        }

        // 통지가 도는 중이면 닫기를 미루고 참이다. 아니면 부르는 쪽이 지금 닫는다.
        [[nodiscard]] bool defer(const deferred_close close) noexcept
        {
            if (delivering_ == false)
                return false;
            close_ = std::max(close_, close);
            return true;
        }

        // 앱을 거두었다. 남은 통지를 버리고 더 받지 않는다.
        void finish() noexcept
        {
            finished_ = true;
            pending_.clear();
        }

    private:
        std::deque<runtime_failure> pending_ {};
        deferred_close close_ { deferred_close::none };
        bool delivering_ { false };
        bool finished_ { false };
        bool worker_stop_seen_ { false };
    };
}

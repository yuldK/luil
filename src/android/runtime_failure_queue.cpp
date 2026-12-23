#include "android/runtime_failure_queue.h"

#include <utility>

namespace luil::android {
    runtime_failure_queue::runtime_failure_queue(report_function report)
        : report_ { std::move(report) }
    {
    }

    void runtime_failure_queue::push(runtime_failure failure)
    {
        // 앱에 가는 글은 비지 않는다 (`runtime_failure::message`).
        if (failure.message.empty())
            failure.message = u8"The failure has no description.";
        report_(failure.message);
        if (closed_ == false)
            failures_.push_back(std::move(failure));
    }

    void runtime_failure_queue::push_worker_failure(std::u8string message)
    {
        if (worker_failure_seen_)
            return;
        worker_failure_seen_ = true;
        push({ .kind = runtime_failure_kind::worker_stopped, .message = std::move(message), .fatal = true });
    }

    bool runtime_failure_queue::worker_failure_seen() const noexcept
    {
        return worker_failure_seen_;
    }

    bool runtime_failure_queue::pending() const noexcept
    {
        return failures_.empty() == false;
    }

    bool runtime_failure_queue::deliver(const notify_function& notify)
    {
        if (notifying_ || failures_.empty())
            return false;
        const runtime_failure failure { std::move(failures_.front()) };
        failures_.pop_front();
        notifying_ = true;
        try
        {
            // 답은 사용자에게 알릴지를 가른다. 이 플랫폼은 상자를 띄우지 않으므로 볼 것이 없다.
            static_cast<void>(notify(failure));
        }
        catch (...)
        {
            report_(u8"The runtime failure handler threw an exception.");
        }
        notifying_ = false;
        if (failure.fatal == false)
            return false;
        closed_ = true;
        failures_.clear();
        return true;
    }
}

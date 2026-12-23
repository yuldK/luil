#include "net/smb_name_lookup.h"

#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>

namespace luil::net {
    namespace {
        // 기다리는 쪽이 `give_up`을 보는 간격이다.
        constexpr std::chrono::milliseconds wait_slice { 100 };
    }

    struct smb_name_lookups::state
    {
        struct entry
        {
            bool done { false };
            smb_lookup_answer answer {};
        };

        smb_lookup_function lookup {};
        std::size_t max_pending { 0 };
        mutable std::mutex mutex {};
        std::condition_variable changed {};
        // 끝나지 않은 풀기다. 끝난 것은 바로 빼고, 기다리던 쪽은 제 shared_ptr로 답을 읽는다.
        std::map<std::string, std::shared_ptr<entry>> entries {};

        static void run(const std::shared_ptr<state> shared, const std::string host, const std::shared_ptr<entry> item)
        {
            smb_lookup_answer answer {};
            try
            {
                answer = shared->lookup(host);
            }
            catch (...)
            {
                answer.message = "The name lookup failed.";
            }
            const std::lock_guard lock { shared->mutex };
            item->answer = std::move(answer);
            item->done = true;
            shared->entries.erase(host);
            shared->changed.notify_all();
        }
    };

    smb_name_lookups::smb_name_lookups(smb_lookup_function lookup, const std::size_t max_pending)
        : state_ { std::make_shared<state>() }
    {
        state_->lookup = std::move(lookup);
        state_->max_pending = max_pending;
    }

    smb_lookup_outcome smb_name_lookups::resolve(const std::string& host, const std::function<bool()>& give_up, smb_lookup_answer& answer)
    {
        if (give_up())
            return smb_lookup_outcome::abandoned;
        std::unique_lock lock { state_->mutex };
        std::shared_ptr<state::entry> item {};
        if (const auto found { state_->entries.find(host) }; found != state_->entries.end())
            item = found->second;
        else
        {
            if (state_->entries.size() >= state_->max_pending)
                return smb_lookup_outcome::busy;
            item = std::make_shared<state::entry>();
            state_->entries.emplace(host, item);
            try
            {
                std::thread { &state::run, state_, host, item }.detach();
            }
            catch (const std::system_error&)
            {
                state_->entries.erase(host);
                return smb_lookup_outcome::failed;
            }
        }
        while (item->done == false)
        {
            if (give_up())
                return smb_lookup_outcome::abandoned;
            static_cast<void>(state_->changed.wait_for(lock, wait_slice));
        }
        answer = item->answer;
        return smb_lookup_outcome::answered;
    }

    std::size_t smb_name_lookups::pending() const
    {
        const std::lock_guard lock { state_->mutex };
        return state_->entries.size();
    }
}

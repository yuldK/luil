#pragma once

#include "luil/app/platform_services.h"

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <exception>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <system_error>
#include <utility>

namespace luil::detail {
    // 호출자는 자기 쓰기(또는 그 뒤를 이은 자동 저장)가 끝나야 돌아간다.
    // 큐의 맨 앞만 자물쇠를 놓고 디스크에 쓴다. 다른 문서는 서로 기다리지 않는다.
    class document_saves
    {
        struct entry
        {
            file_save_options options {};
            std::span<const std::uint8_t> bytes {};
            std::optional<platform_result> result {};
        };

    public:
        bool reset(const std::u8string_view path)
        {
            const auto key { key_of(path) };
            if (key.has_value() == false)
                return false;
            const std::lock_guard lock { mutex_ };
            if (queues_.contains(*key))
                return false;
            committed_.erase(*key);
            return true;
        }

        template<typename Writer>
        platform_result save(const std::u8string_view path, const std::span<const std::uint8_t> bytes, const file_save_options options, Writer write)
        {
            if (path.empty() || path.find(char8_t {}) != path.npos)
                return { platform_status::failed, u8"Invalid document path." };
            const auto resolved { key_of(path) };
            if (resolved.has_value() == false)
                return { platform_status::failed, u8"Cannot resolve document path." };
            const auto& key { *resolved };

            std::unique_lock lock { mutex_ };
            const auto published { committed_.find(key) };
            if (published != committed_.end() && (options.automatic || options.revision != 0) && published->second > options.revision)
                return { platform_status::failed, u8"A newer document revision has already been saved." };
            auto& queue { queues_[key] };
            const auto newer = [options](const auto& item) { return item->options.revision > options.revision; };
            if ((options.automatic || options.revision != 0) && std::any_of(queue.begin(), queue.end(), newer))
                return { platform_status::failed, u8"A newer document revision is already being saved." };

            // 쓰기 중인 버퍼와 수동 저장은 바꾸지 않는다. 덮어쓴 버퍼의 호출자도 완료 신호까지 살아 있다.
            if (options.automatic && queue.size() > 1 && queue.back()->options.automatic
                && (options.revision == 0) == (queue.back()->options.revision == 0))
            {
                const auto item { queue.back() };
                item->options = options;
                item->bytes = bytes;
                ready_.wait(lock, [&item] { return item->result.has_value(); });
                return *item->result;
            }

            const auto item { std::make_shared<entry>() };
            item->options = options;
            item->bytes = bytes;
            if (options.revision != 0)
                committed_.try_emplace(key, 0);
            queue.push_back(item);
            ready_.wait(lock, [&queue, &item] { return queue.front() == item; });
            lock.unlock();
            platform_result result {};
            try
            {
                result = write(path, item->bytes);
            }
            catch (...)
            {
                result.status = platform_status::failed;
            }
            lock.lock();
            if (result.ok() && item->options.revision != 0)
                committed_.at(key) = item->options.revision;
            item->result.emplace(std::move(result));
            queue.pop_front();
            if (queue.empty())
                queues_.erase(key);
            lock.unlock();
            ready_.notify_all();
            return *item->result;
        }

        [[nodiscard]] std::uint64_t latest_pending(const std::filesystem::path& key)
        {
            const std::lock_guard lock { mutex_ };
            const auto found { queues_.find(key) };
            return found != queues_.end() ? found->second.back()->options.revision : 0;
        }

    private:
        // 문서를 가리는 열쇠다. 경로를 풀지 못하면 비어 있다.
        //  - 잘못된 UTF-8은 `std::filesystem::path`의 생성자가 던진다(Windows의 UTF-16 변환). 저장을 부른 쪽은 실패를
        //    `platform_result`로 받으므로, 쓰는 함수의 검사에 닿기 전인 여기서 그 예외를 실패로 바꾼다.
        [[nodiscard]] static std::optional<std::filesystem::path> key_of(const std::u8string_view path)
        {
            if (path.empty() || path.find(char8_t {}) != path.npos)
                return std::nullopt;
            try
            {
                std::error_code error {};
                auto key { std::filesystem::weakly_canonical(std::filesystem::path { path }, error) };
                if (error)
                    return std::nullopt;
                return key;
            }
            catch (const std::exception&)
            {
                return std::nullopt;
            }
        }

        std::mutex mutex_ {};
        std::condition_variable ready_ {};
        std::map<std::filesystem::path, std::uint64_t> committed_ {};
        std::map<std::filesystem::path, std::deque<std::shared_ptr<entry>>> queues_ {};
    };

    inline document_saves& file_writes()
    {
        static document_saves saves {};
        return saves;
    }
}

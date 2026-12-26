#pragma once

#include "luil/app/platform_services.h"

#include <algorithm>
#include <cassert>
#include <condition_variable>
#include <deque>
#include <exception>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <system_error>
#include <utility>

namespace luil::detail {
    // 문서의 열쇠를 견주는 규칙이다. 앞서면 참이고, 서로 앞서지 않는 두 열쇠는 같은 문서다.
    // 파일 이름을 가리는 법은 파일 시스템마다 달라 플랫폼의 몸이 넘긴다. 비교마다 불리므로 상태가 없는 함수로 받는다.
    using document_key_less = bool (*)(const std::filesystem::path&, const std::filesystem::path&);

    // 푼 경로를 같은 문서가 함께 쓰는 꼴로 바꾸는 규칙이다. 열쇠를 지을 때 한 번 불린다.
    //  - 같은지가 파일이 놓이는 볼륨에 달린 플랫폼은 견주는 규칙 대신 이것을 쓴다. 볼륨이 붙고 떨어지면 답이 달라지므로
    //    담아 둔 열쇠를 견줄 때마다 물으면 차례가 흐트러진다. 답을 열쇠에 굳혀 둔다.
    using document_key_fold = std::filesystem::path (*)(const std::filesystem::path&);

    // 규칙이 없으면 경로의 글을 그대로 견준다.
    struct document_key_order
    {
        document_key_less less { nullptr };

        [[nodiscard]] bool operator()(const std::filesystem::path& left, const std::filesystem::path& right) const
        {
            return less != nullptr ? less(left, right) : left < right;
        }
    };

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
        // 경로의 끝이 심볼릭 링크면 링크의 글을, 아니면 빈 값을 답한다.
        using link_reader = std::function<std::optional<std::filesystem::path>(const std::filesystem::path&)>;

        // 이 플랫폼의 파일 시스템과 쓰기 규칙을 따른다. Windows의 쓰기는 링크 자체를 새 파일로 바꾸고, 나머지는 링크를
        // 따라가 끝의 파일을 바꾼다 (platform-services-design.md).
        document_saves() = default;
        // 같은 문서를 가리는 규칙을 받는다. 비어 있으면 경로의 글이 같아야 같은 문서다.
        explicit document_saves(const document_key_less less, const document_key_fold fold = nullptr)
            : fold_ { fold }
            , committed_(document_key_order { less })
            , queues_(document_key_order { less })
        {
        }
        // 링크를 읽는 길과 따라가는지를 고른다 (시험 전용).
        document_saves(link_reader read_link, const bool follows_links, const document_key_less less = nullptr)
            : read_link_ { std::move(read_link) }
            , follows_links_ { follows_links }
            , committed_(document_key_order { less })
            , queues_(document_key_order { less })
        {
        }

        [[nodiscard]] document_key_less key_less() const
        {
            return committed_.key_comp().less;
        }

        [[nodiscard]] document_key_fold key_fold() const
        {
            return fold_;
        }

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
        [[nodiscard]] static std::optional<std::filesystem::path> read_link_on_disk(const std::filesystem::path& path)
        {
            std::error_code error {};
            if (std::filesystem::is_symlink(path, error) == false)
                return std::nullopt;
            auto destination { std::filesystem::read_symlink(path, error) };
            if (error)
                return std::nullopt;
            return destination;
        }

        [[nodiscard]] std::filesystem::path folded(std::filesystem::path key) const
        {
            return fold_ != nullptr ? fold_(key) : key;
        }

        // 문서를 가리는 열쇠다. 경로를 풀지 못하면 비어 있다.
        //  - **쓰기가 바꾸는 파일을 가리키고, 그 파일이 생기기 전과 뒤가 같아야 한다.** 달라지면 그 사이의 저장이 서로
        //    다른 문서로 갈려 순서와 판본 비교가 끊긴다. 쓰기가 디스크의 이름을 달리 적는 플랫폼은 견주는 규칙이나 접는 규칙으로 덮는다.
        //  - `weakly_canonical`은 있는 앞부분만 푼다. 앞부분이 하나도 없는 상대 경로(폴더 없이 적은 새 문서)는 상대인 채
        //    남으므로 절대 경로로 만든 뒤에 푼다.
        //  - 끝이 링크면 `weakly_canonical`은 끝의 파일이 있을 때만 따라간다. 링크를 따라가는 쓰기는 끊긴 링크도 가리키는
        //    자리에 만들므로 여기서 먼저 따라간다. 링크 자체를 바꾸는 쓰기는 폴더만 풀고 이름을 그대로 둔다.
        //  - 잘못된 UTF-8은 `std::filesystem::path`의 생성자가 던진다(Windows의 UTF-16 변환). 저장을 부른 쪽은 실패를
        //    `platform_result`로 받으므로, 쓰는 함수의 검사에 닿기 전인 여기서 그 예외를 실패로 바꾼다.
        [[nodiscard]] std::optional<std::filesystem::path> key_of(const std::u8string_view path) const
        {
            if (path.empty() || path.find(char8_t {}) != path.npos)
                return std::nullopt;
            try
            {
                std::error_code error {};
                auto target { std::filesystem::absolute(std::filesystem::path { path }, error) };
                if (error)
                    return std::nullopt;
                auto destination { read_link_(target) };
                if (destination.has_value() && follows_links_ == false)
                {
                    const auto folder { std::filesystem::weakly_canonical(target.parent_path(), error) };
                    if (error)
                        return std::nullopt;
                    return folded(folder / target.filename());
                }
                // 고리는 끝이 없다. 쓰기도 실패하는 경로다.
                for (int hop { 0 }; destination.has_value(); ++hop)
                {
                    if (hop == 32)
                        return std::nullopt;
                    // 상대 링크는 링크가 든 폴더가 기준이다. 절대 경로면 `/`가 통째로 바꿔 놓는다.
                    target = target.parent_path() / *destination;
                    destination = read_link_(target);
                }
                auto key { std::filesystem::weakly_canonical(target, error) };
                if (error)
                    return std::nullopt;
                return folded(std::move(key));
            }
            catch (const std::exception&)
            {
                return std::nullopt;
            }
        }

        link_reader read_link_ { &read_link_on_disk };
#if defined(_WIN32)
        bool follows_links_ { false };
#else
        bool follows_links_ { true };
#endif
        document_key_fold fold_ { nullptr };
        std::mutex mutex_ {};
        std::condition_variable ready_ {};
        std::map<std::filesystem::path, std::uint64_t, document_key_order> committed_ {};
        std::map<std::filesystem::path, std::deque<std::shared_ptr<entry>>, document_key_order> queues_ {};
    };

    // 프로세스에 하나인 줄이다. 처음 부를 때의 규칙으로 지어지므로 한 플랫폼의 몸은 늘 같은 규칙으로 부른다.
    inline document_saves& file_writes(const document_key_less less = nullptr, const document_key_fold fold = nullptr)
    {
        static document_saves saves { less, fold };
        assert(saves.key_less() == less && saves.key_fold() == fold);
        return saves;
    }
}

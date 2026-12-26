#include "luil/app/file_watcher.h"

#if defined(_WIN32) || defined(__APPLE__)
#include "luil/app/platform_services.h"
#endif
#if defined(_WIN32)
#include "win32/file_watcher_win32.h"
#elif defined(__APPLE__)
#include "macos/file_watcher_hooks.h"
#endif

#include <catch2/catch_test_macros.hpp>

#if defined(_WIN32)
#include <windows.h>
#else
#include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <new>
#include <span>
#include <string>
#include <thread>
#include <vector>

// 파일 감시를 실제 폴더와 OS 알림으로 본다 (file-watch-design.md의 "확인").
// Windows는 luil_tests에서, Android는 luil_core_tests에 감시자 소스를 묶어 기기 셸에서, macOS는 luil_macos_platform_tests에서 돈다.
// iOS의 감시자(kqueue)는 Mac에서 luil_kqueue_watcher_tests가 그 소스를 묶어 돌린다.
// 한 파일이 여러 감시자를 맡으므로 OS 헤더는 폴더 이름과 test 손잡이에만 쓴다.

namespace {
    using namespace std::chrono_literals;
    using luil::file_change;
    using luil::file_change_batch;
    using luil::file_change_kind;

    [[nodiscard]] std::string narrow(const std::u8string_view text)
    {
        return { text.begin(), text.end() };
    }

    [[nodiscard]] std::u8string number(const std::size_t value)
    {
        const std::string text { std::to_string(value) };
        return { text.begin(), text.end() };
    }

    [[nodiscard]] unsigned long process_id() noexcept
    {
#if defined(_WIN32)
        return GetCurrentProcessId();
#else
        return static_cast<unsigned long>(::getpid());
#endif
    }

    // 기기 셸에는 쓸 수 있는 임시 폴더가 정해져 있지 않다. 실행 파일이 도는 자리(adb_run.cmake의 기기 폴더) 아래에 둔다.
    [[nodiscard]] std::filesystem::path scratch_base()
    {
#if defined(__ANDROID__)
        return std::filesystem::current_path();
#else
        return std::filesystem::temp_directory_path();
#endif
    }

    class scratch_folder
    {
    public:
        scratch_folder()
            : path_ { scratch_base() / ("luil-watch-" + std::to_string(process_id()) + "-" + std::to_string(++counter_)) }
        {
            std::filesystem::create_directories(path_);
        }
        scratch_folder(const scratch_folder&) = delete;
        scratch_folder& operator=(const scratch_folder&) = delete;
        ~scratch_folder()
        {
            std::error_code ignored {};
            std::filesystem::remove_all(path_, ignored);
        }

        [[nodiscard]] std::filesystem::path file(const std::u8string_view name) const
        {
            return path_ / std::filesystem::path { name };
        }

        [[nodiscard]] std::u8string text() const
        {
            return path_.u8string();
        }

        [[nodiscard]] const std::filesystem::path& path() const noexcept
        {
            return path_;
        }

    private:
        static inline int counter_ { 0 };
        std::filesystem::path path_ {};
    };

    void write_file(const std::filesystem::path& path, const std::string_view text)
    {
        std::ofstream file { path, std::ios::binary | std::ios::trunc };
        file.write(text.data(), static_cast<std::streamsize>(text.size()));
    }

    // 감시 thread가 준 묶음을 모은다. `accept`가 거짓이면 그 묶음을 거절한다.
    class recorder
    {
    public:
        [[nodiscard]] std::function<bool(file_change_batch)> deliver()
        {
            return [this](file_change_batch batch) {
                const std::lock_guard lock { mutex_ };
                ++calls_;
                if (accept_ == false)
                {
                    accept_ = true;
                    rejected_.push_back(std::move(batch));
                    changed_.notify_all();
                    return false;
                }
                batches_.push_back(std::move(batch));
                changed_.notify_all();
                return true;
            };
        }

        // 다음 묶음 하나를 거절한다.
        void reject_next()
        {
            const std::lock_guard lock { mutex_ };
            accept_ = false;
        }

        // 받은 묶음이 조건을 채울 때까지 기다린다.
        [[nodiscard]] bool wait(const std::function<bool(const std::vector<file_change_batch>&)>& done, const std::chrono::milliseconds timeout = 5s)
        {
            std::unique_lock lock { mutex_ };
            return changed_.wait_for(lock, timeout, [&] { return done(batches_); });
        }

        // 어느 묶음에서든 이 항목이 왔을 때까지 기다린다.
        [[nodiscard]] bool wait_change(const file_change& wanted, const std::chrono::milliseconds timeout = 5s)
        {
            const auto has = [&wanted](const file_change_batch& batch) { return std::find(batch.changes.begin(), batch.changes.end(), wanted) != batch.changes.end(); };
            const auto done = [&has](const std::vector<file_change_batch>& batches) { return std::any_of(batches.begin(), batches.end(), has); };
            return wait(done, timeout);
        }

        [[nodiscard]] bool wait_end(const luil::file_watch_end end, const std::chrono::milliseconds timeout = 5s)
        {
            const auto ended = [end](const file_change_batch& batch) { return batch.end == end; };
            const auto done = [&ended](const std::vector<file_change_batch>& batches) { return std::any_of(batches.begin(), batches.end(), ended); };
            return wait(done, timeout);
        }

        [[nodiscard]] std::vector<file_change_batch> batches() const
        {
            const std::lock_guard lock { mutex_ };
            return batches_;
        }

        [[nodiscard]] std::vector<file_change> changes() const
        {
            const std::lock_guard lock { mutex_ };
            std::vector<file_change> all {};
            for (const file_change_batch& batch : batches_)
                all.insert(all.end(), batch.changes.begin(), batch.changes.end());
            return all;
        }

        // 한 표의 묶음만이다.
        [[nodiscard]] std::vector<file_change_batch> batches_of(const luil::file_watch_ticket ticket) const
        {
            const std::lock_guard lock { mutex_ };
            std::vector<file_change_batch> found {};
            for (const file_change_batch& batch : batches_)
                if (batch.ticket == ticket)
                    found.push_back(batch);
            return found;
        }

        [[nodiscard]] std::vector<file_change> changes_of(const luil::file_watch_ticket ticket) const
        {
            std::vector<file_change> all {};
            for (const file_change_batch& batch : batches_of(ticket))
                all.insert(all.end(), batch.changes.begin(), batch.changes.end());
            return all;
        }

        [[nodiscard]] std::size_t calls() const
        {
            const std::lock_guard lock { mutex_ };
            return calls_;
        }

        [[nodiscard]] std::size_t rejected() const
        {
            const std::lock_guard lock { mutex_ };
            return rejected_.size();
        }

        [[nodiscard]] bool wait_rejected(const std::chrono::milliseconds timeout = 5s)
        {
            std::unique_lock lock { mutex_ };
            return changed_.wait_for(lock, timeout, [this] { return rejected_.empty() == false; });
        }

        void clear()
        {
            const std::lock_guard lock { mutex_ };
            batches_.clear();
        }

    private:
        mutable std::mutex mutex_ {};
        std::condition_variable changed_ {};
        std::vector<file_change_batch> batches_ {};
        std::vector<file_change_batch> rejected_ {};
        std::size_t calls_ { 0 };
        bool accept_ { true };
    };

    [[nodiscard]] luil::file_watcher_config test_config(recorder& sink)
    {
        luil::file_watcher_config config {};
        config.deliver = sink.deliver();
        // test가 기다리는 시간을 줄인다. 저장 하나는 이 안에 끝난다.
        config.settle = 50ms;
        config.max_delay = 500ms;
        return config;
    }

    [[nodiscard]] std::unique_ptr<luil::file_watcher> make_watcher(luil::file_watcher_config config)
    {
        std::u8string error {};
        std::unique_ptr<luil::file_watcher> watcher { luil::file_watcher::create(std::move(config), error) };
        INFO(narrow(error));
        REQUIRE(watcher != nullptr);
        return watcher;
    }

    [[nodiscard]] luil::file_watch_ticket add(luil::file_watcher& watcher, const std::u8string& path, const luil::file_watch_scope scope)
    {
        std::u8string error {};
        const luil::file_watch_ticket ticket { watcher.add(path, scope, error) };
        INFO(narrow(error));
        REQUIRE(ticket);
        return ticket;
    }

    [[nodiscard]] file_change change(const file_change_kind kind, std::u8string path, std::u8string old_path = {})
    {
        return { kind, std::move(path), std::move(old_path) };
    }

    // "더 나오는 묶음이 없다"를 보는 표식이다. 따로 둔 폴더를 같은 감시자에 걸어 두고, 거기 쓴 파일의 묶음을 기다린다.
    //  - 감시자는 OS 알림을 한 줄로 받아 조용해진 차례로 낸다. 표식의 묶음이 왔으면 그보다 앞선 일로 나올 묶음도 왔다.
    //    정해 둔 시간을 자고 보면 부하에서 늦게 오는 묶음을 놓친다.
    //  - `sink`에는 표식의 묶음도 담기므로 보려는 표의 것만 골라 본다 (`batches_of`·`changes_of`).
    class watch_marker
    {
    public:
        watch_marker(luil::file_watcher& watcher, recorder& sink)
            : sink_ { sink }
            , ticket_ { add(watcher, folder_.text(), luil::file_watch_scope::folder) }
        {
        }

        // 표식 파일을 쓰고 그 묶음이 올 때까지 기다린다.
        [[nodiscard]] bool arrive()
        {
            const std::u8string name { u8"mark-" + number(++count_) };
            write_file(folder_.file(name), "x");
            const auto marked = [this, &name](const file_change_batch& batch) {
                const auto named = [&name](const file_change& entry) { return entry.path == name; };
                return batch.ticket == ticket_ && std::any_of(batch.changes.begin(), batch.changes.end(), named);
            };
            const auto done = [&marked](const std::vector<file_change_batch>& batches) { return std::any_of(batches.begin(), batches.end(), marked); };
            return sink_.wait(done, 10s);
        }

    private:
        scratch_folder folder_ {};
        recorder& sink_;
        luil::file_watch_ticket ticket_ {};
        std::size_t count_ { 0 };
    };
}

TEST_CASE("A folder watch reports create, modify, rename and remove", "[file_watch][platform]")
{
    const scratch_folder folder {};
    recorder sink {};
    const auto watcher { make_watcher(test_config(sink)) };
    const luil::file_watch_ticket ticket { add(*watcher, folder.text(), luil::file_watch_scope::folder) };

    write_file(folder.file(u8"가.txt"), "one");
    REQUIRE(sink.wait_change(change(file_change_kind::created, u8"가.txt")));
    REQUIRE(sink.batches().front().ticket == ticket);
    sink.clear();

    write_file(folder.file(u8"가.txt"), "two, longer");
    REQUIRE(sink.wait_change(change(file_change_kind::modified, u8"가.txt")));
    sink.clear();

    std::filesystem::rename(folder.file(u8"가.txt"), folder.file(u8"나.txt"));
    REQUIRE(sink.wait_change(change(file_change_kind::renamed, u8"나.txt", u8"가.txt")));
    sink.clear();

    std::filesystem::remove(folder.file(u8"나.txt"));
    REQUIRE(sink.wait_change(change(file_change_kind::removed, u8"나.txt")));
    watcher->stop();
}

TEST_CASE("A missing folder is refused with an error", "[file_watch][platform]")
{
    const scratch_folder folder {};
    recorder sink {};
    const auto watcher { make_watcher(test_config(sink)) };
    std::u8string error {};
    REQUIRE_FALSE(watcher->add((folder.path() / "missing").u8string(), luil::file_watch_scope::folder, error));
    REQUIRE(error.empty() == false);
    error.clear();
    REQUIRE_FALSE(watcher->add((folder.path() / "missing" / "a.json").u8string(), luil::file_watch_scope::file, error));
    REQUIRE(error.empty() == false);
    // 파일 감시는 파일이 아직 없어도 걸린다.
    error.clear();
    REQUIRE(watcher->add(folder.file(u8"later.json").u8string(), luil::file_watch_scope::file, error));
}

TEST_CASE("A file watch matches its name the way the file system opens it", "[file_watch][platform]")
{
    const scratch_folder folder {};
    write_file(folder.file(u8"Settings.json"), "one");
    // 대소문자를 가리는 파일 시스템에서는 다른 이름이다.
    if (std::filesystem::exists(folder.file(u8"settings.json")) == false)
        SKIP("The file system tells names apart by case.");
    recorder sink {};
    const auto watcher { make_watcher(test_config(sink)) };
    static_cast<void>(add(*watcher, (folder.path() / "settings.json").u8string(), luil::file_watch_scope::file));

    // 감시 전에 만든 파일의 첫 고침은 created로 올 수 있어 이름만 본다. 이름은 디스크의 것이다.
    write_file(folder.file(u8"Settings.json"), "two, longer");
    const auto named = [](const std::vector<file_change_batch>& batches) {
        return std::any_of(batches.begin(), batches.end(), [](const file_change_batch& batch) {
            return std::any_of(batch.changes.begin(), batch.changes.end(), [](const file_change& entry) { return entry.path == u8"Settings.json"; });
        });
    };
    REQUIRE(sink.wait(named));
}

#if defined(__APPLE__)
TEST_CASE("A file watch matches a name written in the other Unicode form", "[file_watch][platform]")
{
    const scratch_folder folder {};
    // 디스크의 이름은 분해형(NFD), 거는 이름은 조합형(NFC)이다.
    write_file(folder.file(u8"\u1100\u1161.json"), "one");
    recorder sink {};
    const auto watcher { make_watcher(test_config(sink)) };
    static_cast<void>(add(*watcher, (folder.path() / std::filesystem::path { u8"\uAC00.json" }).u8string(), luil::file_watch_scope::file));

    write_file(folder.file(u8"\u1100\u1161.json"), "two, longer");
    const auto named = [](const std::vector<file_change_batch>& batches) {
        return std::any_of(batches.begin(), batches.end(), [](const file_change_batch& batch) { return batch.changes.empty() == false; });
    };
    REQUIRE(sink.wait(named));
}
#endif

TEST_CASE("A subtree watch sees nested files and files in new folders", "[file_watch][platform]")
{
    const scratch_folder folder {};
    std::filesystem::create_directories(folder.file(u8"sub/deep"));
    recorder sink {};
    const auto watcher { make_watcher(test_config(sink)) };
    static_cast<void>(add(*watcher, folder.text(), luil::file_watch_scope::subtree));

    write_file(folder.file(u8"sub/deep/a.txt"), "a");
    REQUIRE(sink.wait_change(change(file_change_kind::created, u8"sub/deep/a.txt")));

    // 새 폴더를 만들고 곧바로 그 안에 쓴다. inotify는 watch를 걸기 전의 파일을 훑어 잡는다.
    std::filesystem::create_directories(folder.file(u8"new/inner"));
    write_file(folder.file(u8"new/inner/b.txt"), "b");
    REQUIRE(sink.wait_change(change(file_change_kind::created, u8"new/inner/b.txt")));

    // 새 폴더 안의 다음 변경도 온다.
    sink.clear();
    write_file(folder.file(u8"new/inner/c.txt"), "c");
    REQUIRE(sink.wait_change(change(file_change_kind::created, u8"new/inner/c.txt")));
}

TEST_CASE("Folders moved out of a subtree watch at once are no longer seen", "[file_watch][platform]")
{
    const scratch_folder folder {};
    const scratch_folder outside {};
    std::filesystem::create_directories(folder.file(u8"a/deep"));
    std::filesystem::create_directories(folder.file(u8"b"));
    std::filesystem::create_directories(folder.file(u8"c"));
    recorder sink {};
    const auto watcher { make_watcher(test_config(sink)) };
    static_cast<void>(add(*watcher, folder.text(), luil::file_watch_scope::subtree));

    // 두 폴더를 곧바로 이어 밖으로 옮기고 안의 폴더 이름도 바꾼다. inotify는 셋을 한 번의 읽기에 실어 올 수 있다.
    // 나간 폴더를 하나만 기억하면 뒤의 것이 앞의 것을 덮어써 그 아래 watch가 남는다.
    std::filesystem::rename(folder.file(u8"a"), outside.file(u8"a"));
    std::filesystem::rename(folder.file(u8"b"), outside.file(u8"b"));
    std::filesystem::rename(folder.file(u8"c"), folder.file(u8"d"));
    REQUIRE(sink.wait_change(change(file_change_kind::renamed, u8"d", u8"c")));
    sink.clear();

    // 밖에서 쓴 것은 오지 않는다. 안의 폴더에 쓴 것이 오면 그보다 앞서 쓴 것은 이미 처리됐다.
    write_file(outside.file(u8"a/deep/x.txt"), "x");
    write_file(outside.file(u8"b/y.txt"), "y");
    write_file(folder.file(u8"d/z.txt"), "z");
    REQUIRE(sink.wait_change(change(file_change_kind::created, u8"d/z.txt")));
    for (const file_change& seen : sink.changes())
    {
        CAPTURE(narrow(seen.path));
        REQUIRE(seen.path.find(u8"x.txt") == std::u8string::npos);
        REQUIRE(seen.path.find(u8"y.txt") == std::u8string::npos);
    }
}

TEST_CASE("A folder watch does not see nested files", "[file_watch][platform]")
{
    const scratch_folder folder {};
    std::filesystem::create_directories(folder.file(u8"sub"));
    recorder sink {};
    const auto watcher { make_watcher(test_config(sink)) };
    static_cast<void>(add(*watcher, folder.text(), luil::file_watch_scope::folder));

    write_file(folder.file(u8"sub/hidden.txt"), "x");
    write_file(folder.file(u8"top.txt"), "y");
    REQUIRE(sink.wait_change(change(file_change_kind::created, u8"top.txt")));
    for (const file_change& seen : sink.changes())
        REQUIRE(seen.path != u8"sub/hidden.txt");
}

TEST_CASE("A file watch receives a temporary-file save as one change", "[file_watch][platform]")
{
    const scratch_folder folder {};
    recorder sink {};
    const auto watcher { make_watcher(test_config(sink)) };
    // 아직 없는 파일이다.
    const luil::file_watch_ticket ticket { add(*watcher, folder.file(u8"a.json").u8string(), luil::file_watch_scope::file) };
    watch_marker marker { *watcher, sink };

    write_file(folder.file(u8"other.txt"), "noise");
    write_file(folder.file(u8"a.json.tmp"), "{}");
    std::filesystem::rename(folder.file(u8"a.json.tmp"), folder.file(u8"a.json"));
    REQUIRE(sink.wait([](const std::vector<file_change_batch>& batches) { return batches.empty() == false; }));
    // 저장의 첫 묶음 뒤에 더 나오는 것이 있으면 표식보다 먼저 온다.
    REQUIRE(marker.arrive());

    const std::vector<file_change> seen { sink.changes_of(ticket) };
    REQUIRE(seen.size() == 1);
    REQUIRE(seen.front().path == u8"a.json");
    REQUIRE((seen.front().kind == file_change_kind::created || seen.front().kind == file_change_kind::renamed));

    // 이미 있는 파일을 다시 같은 길로 저장하면 그 파일의 항목 하나다.
    sink.clear();
    write_file(folder.file(u8"a.json.tmp"), "{\"b\":1}");
    std::filesystem::rename(folder.file(u8"a.json.tmp"), folder.file(u8"a.json"));
    REQUIRE(sink.wait([](const std::vector<file_change_batch>& batches) { return batches.empty() == false; }));
    REQUIRE(marker.arrive());
    const std::vector<file_change> again { sink.changes_of(ticket) };
    REQUIRE(again.size() == 1);
    REQUIRE(again.front().path == u8"a.json");
    REQUIRE(again.front().kind != file_change_kind::removed);
}

// `replace_file_atomically`는 플랫폼 층(luil)의 것이라 그것을 링크하는 Windows와 macOS에서만 본다.
#if defined(_WIN32) || (defined(__APPLE__) && !defined(LUIL_KQUEUE_WATCHER_TEST))
TEST_CASE("A file watch receives a replace_file_atomically save as one change", "[file_watch][platform]")
{
    const scratch_folder folder {};
    write_file(folder.file(u8"설정.json"), "old");
    recorder sink {};
    const auto watcher { make_watcher(test_config(sink)) };
    const luil::file_watch_ticket ticket { add(*watcher, folder.file(u8"설정.json").u8string(), luil::file_watch_scope::file) };
    watch_marker marker { *watcher, sink };

    const std::string contents { "new contents" };
    REQUIRE(luil::replace_file_atomically(folder.file(u8"설정.json").u8string(), std::span { reinterpret_cast<const std::uint8_t*>(contents.data()), contents.size() }).ok());
    REQUIRE(sink.wait([](const std::vector<file_change_batch>& batches) { return batches.empty() == false; }));
    // 저장의 첫 묶음 뒤에 더 나오는 것이 있으면 표식보다 먼저 온다.
    REQUIRE(marker.arrive());
    const std::vector<file_change> seen { sink.changes_of(ticket) };
    REQUIRE(seen.size() == 1);
    REQUIRE(seen.front().path == u8"설정.json");
    REQUIRE(seen.front().kind != file_change_kind::removed);
}
#endif

#if defined(__APPLE__)
// FSEvents는 같은 경로의 표지를 쌓는다. 만든 뒤의 고침에도 `ItemCreated`가, 이름을 바꿔 온 뒤의 고침에도 `ItemRenamed`가 남는다.
// 감시자가 본 이름으로 가려 고침을 고침으로 내는지 본다.
TEST_CASE("Changes after a create or a rename come as modified despite the flags FSEvents keeps", "[file_watch][platform]")
{
    const scratch_folder folder {};
    recorder sink {};
    const auto watcher { make_watcher(test_config(sink)) };
    const luil::file_watch_ticket ticket { add(*watcher, folder.text(), luil::file_watch_scope::folder) };
    watch_marker marker { *watcher, sink };

    write_file(folder.file(u8"a.txt"), "one");
    REQUIRE(sink.wait_change(change(file_change_kind::created, u8"a.txt")));
    sink.clear();
    write_file(folder.file(u8"a.txt"), "two");
    REQUIRE(sink.wait_change(change(file_change_kind::modified, u8"a.txt")));
    sink.clear();
    std::filesystem::rename(folder.file(u8"a.txt"), folder.file(u8"b.txt"));
    REQUIRE(sink.wait_change(change(file_change_kind::renamed, u8"b.txt", u8"a.txt")));
    sink.clear();
    write_file(folder.file(u8"b.txt"), "three");
    REQUIRE(sink.wait_change(change(file_change_kind::modified, u8"b.txt")));
    sink.clear();

    // 지우고 같은 이름으로 다시 만들면 고침이다 (합치기 표의 removed + created).
    std::filesystem::remove(folder.file(u8"b.txt"));
    write_file(folder.file(u8"b.txt"), "four");
    REQUIRE(sink.wait([](const std::vector<file_change_batch>& batches) { return batches.empty() == false; }));
    REQUIRE(marker.arrive());
    const std::vector<file_change> seen { sink.changes_of(ticket) };
    REQUIRE(seen.size() == 1);
    REQUIRE(seen.front() == change(file_change_kind::modified, u8"b.txt"));
}

// fseventsd가 바쁘면 `add` 앞에 만든 것의 만듦이 `add` 뒤에 온다. 그것이 남으면 뒤의 이름 바꿈이 created로 합쳐진다.
// 감시 전의 일은 버리고 이름 바꿈은 이름 바꿈으로 오는지 본다 (여러 test가 함께 돌 때 드러난다).
TEST_CASE("Items made just before the watch are renamed, not created", "[file_watch][platform]")
{
    const scratch_folder folder {};
    write_file(folder.file(u8"before.txt"), "x");
    std::filesystem::create_directories(folder.file(u8"folder-before"));
    recorder sink {};
    const auto watcher { make_watcher(test_config(sink)) };
    static_cast<void>(add(*watcher, folder.text(), luil::file_watch_scope::folder));

    std::filesystem::rename(folder.file(u8"before.txt"), folder.file(u8"after.txt"));
    std::filesystem::rename(folder.file(u8"folder-before"), folder.file(u8"folder-after"));
    REQUIRE(sink.wait_change(change(file_change_kind::renamed, u8"after.txt", u8"before.txt")));
    REQUIRE(sink.wait_change(change(file_change_kind::renamed, u8"folder-after", u8"folder-before")));
    for (const file_change& seen : sink.changes())
        REQUIRE(seen.kind == file_change_kind::renamed);
}
#endif

TEST_CASE("Removing the watched folder ends the watch as lost", "[file_watch][platform]")
{
    const scratch_folder parent {};
    const std::filesystem::path watched { parent.file(u8"watched") };
    std::filesystem::create_directories(watched);
    recorder sink {};
    const auto watcher { make_watcher(test_config(sink)) };
    const luil::file_watch_ticket ticket { add(*watcher, watched.u8string(), luil::file_watch_scope::folder) };

    std::filesystem::remove_all(watched);
    REQUIRE(sink.wait_end(luil::file_watch_end::lost));
    const std::vector<file_change_batch> batches { sink.batches() };
    const auto ends { std::count_if(batches.begin(), batches.end(), [](const file_change_batch& batch) { return batch.end != luil::file_watch_end::none; }) };
    REQUIRE(ends == 1);
    REQUIRE(batches.back().ticket == ticket);
    REQUIRE(batches.back().error.empty() == false);

    // 끝난 표의 remove는 아무 일도 하지 않는다.
    watch_marker marker { *watcher, sink };
    watcher->remove(ticket);
    REQUIRE(marker.arrive());
    REQUIRE(sink.batches_of(ticket).size() == batches.size());
}

TEST_CASE("Removing a watch sends one end batch with what was left", "[file_watch][platform]")
{
    const scratch_folder folder {};
    recorder sink {};
    luil::file_watcher_config config { test_config(sink) };
    // 남은 변경이 끝 묶음에 실리게 settle을 길게 둔다.
    config.settle = 2s;
    config.max_delay = 4s;
    const auto watcher { make_watcher(std::move(config)) };
    const luil::file_watch_ticket ticket { add(*watcher, folder.text(), luil::file_watch_scope::folder) };
    watch_marker marker { *watcher, sink };

    // OS가 알린 것을 다른 감시자로 본 뒤에 거둔다. 그 감시자의 settle만큼은 보려는 감시자에도 알림이 닿을 틈이 있다.
    recorder probe_sink {};
    luil::file_watcher_config probe_config { test_config(probe_sink) };
    probe_config.settle = 150ms;
    const auto probe { make_watcher(std::move(probe_config)) };
    static_cast<void>(add(*probe, folder.text(), luil::file_watch_scope::folder));
    write_file(folder.file(u8"left.txt"), "x");
    REQUIRE(probe_sink.wait_change(change(file_change_kind::created, u8"left.txt")));
    watcher->remove(ticket);
    REQUIRE(sink.wait_end(luil::file_watch_end::removed, 1500ms));
    const std::vector<file_change_batch> batches { sink.batches() };
    REQUIRE(batches.size() == 1);
    REQUIRE(batches.front().ticket == ticket);
    REQUIRE(std::find(batches.front().changes.begin(), batches.front().changes.end(), change(file_change_kind::created, u8"left.txt")) != batches.front().changes.end());

    // 그 뒤로 그 표에는 묶음이 없다. 두 번째 remove도 아무 일도 하지 않는다.
    watcher->remove(ticket);
    write_file(folder.file(u8"after.txt"), "y");
    REQUIRE(marker.arrive());
    REQUIRE(sink.batches_of(ticket).size() == 1);
}

TEST_CASE("Two watchers watch at the same time", "[file_watch][platform]")
{
    const scratch_folder folder {};
    recorder first_sink {};
    recorder second_sink {};
    const auto first { make_watcher(test_config(first_sink)) };
    const auto second { make_watcher(test_config(second_sink)) };
    static_cast<void>(add(*first, folder.text(), luil::file_watch_scope::folder));
    static_cast<void>(add(*second, folder.text(), luil::file_watch_scope::folder));
    // 한 감시자 안에서 같은 폴더를 두 번 걸어도 따로 온다.
    const luil::file_watch_ticket again { add(*second, folder.file(u8"both.txt").u8string(), luil::file_watch_scope::file) };

    write_file(folder.file(u8"both.txt"), "x");
    REQUIRE(first_sink.wait_change(change(file_change_kind::created, u8"both.txt")));
    const auto file_watch = [again](const file_change_batch& batch) { return batch.ticket == again && batch.changes.empty() == false; };
    const auto folder_watch = [again](const file_change_batch& batch) { return batch.ticket != again && batch.changes.empty() == false; };
    const auto both = [&](const std::vector<file_change_batch>& batches) {
        return std::any_of(batches.begin(), batches.end(), file_watch)
            && std::any_of(batches.begin(), batches.end(), folder_watch)
        ;
    };
    REQUIRE(second_sink.wait(both));

    // 하나를 내려도 다른 감시는 이어진다.
    second->remove(again);
    REQUIRE(second_sink.wait_end(luil::file_watch_end::removed));
    second_sink.clear();
    write_file(folder.file(u8"next.txt"), "y");
    REQUIRE(second_sink.wait_change(change(file_change_kind::created, u8"next.txt")));
}

TEST_CASE("A rejected batch comes again", "[file_watch][platform]")
{
    const scratch_folder folder {};
    recorder sink {};
    const auto watcher { make_watcher(test_config(sink)) };
    static_cast<void>(add(*watcher, folder.text(), luil::file_watch_scope::folder));

    sink.reject_next();
    write_file(folder.file(u8"retry.txt"), "x");
    // 새 변경 없이 settle 뒤에 다시 온다.
    REQUIRE(sink.wait_change(change(file_change_kind::created, u8"retry.txt")));
    REQUIRE(sink.rejected() == 1);
}

TEST_CASE("No batch is delivered after stop returns", "[file_watch][platform]")
{
    const scratch_folder folder {};
    recorder sink {};
    const auto watcher { make_watcher(test_config(sink)) };
    static_cast<void>(add(*watcher, folder.text(), luil::file_watch_scope::folder));
    write_file(folder.file(u8"a.txt"), "x");
    watcher->stop();
    const std::size_t calls { sink.calls() };
    // 멈춘 뒤의 변경이 OS에서 올라와 묶음이 될 만큼을 다른 감시자로 기다린다.
    recorder probe_sink {};
    luil::file_watcher_config probe_config { test_config(probe_sink) };
    probe_config.settle = 300ms;
    const auto probe { make_watcher(std::move(probe_config)) };
    static_cast<void>(add(*probe, folder.text(), luil::file_watch_scope::folder));
    write_file(folder.file(u8"b.txt"), "y");
    REQUIRE(probe_sink.wait_change(change(file_change_kind::created, u8"b.txt")));
    REQUIRE(sink.calls() == calls);

    // 멈춘 뒤의 add는 거절된다. 두 번째 stop은 아무 일도 하지 않는다.
    std::u8string error {};
    REQUIRE_FALSE(watcher->add(folder.text(), luil::file_watch_scope::folder, error));
    REQUIRE(error.empty() == false);
    watcher->stop();
}

TEST_CASE("Stop ends within the budget when idle and during a burst", "[file_watch][platform]")
{
    const scratch_folder folder {};
    recorder sink {};
    luil::file_watcher_config config { test_config(sink) };
    config.stop_budget = 1000ms;

    {
        const auto watcher { make_watcher(config) };
        static_cast<void>(add(*watcher, folder.text(), luil::file_watch_scope::subtree));
        const auto begin { std::chrono::steady_clock::now() };
        watcher->stop();
        // `stop`이 예산(`stop_budget` 1000ms)에 여유를 더한 시간 안에 돌아왔는지를 잰다.
        REQUIRE(std::chrono::steady_clock::now() - begin < 1500ms);
    }

    const auto watcher { make_watcher(config) };
    static_cast<void>(add(*watcher, folder.text(), luil::file_watch_scope::subtree));
    std::atomic<bool> writing { true };
    const auto burst = [&folder, &writing] {
        for (std::size_t index { 0 }; writing.load(); ++index)
            write_file(folder.file(u8"burst-" + number(index % 50) + u8".txt"), "burst");
    };
    const std::size_t idle_batches { sink.batches().size() };
    std::thread writer { burst };
    // 몰아 쓰기의 묶음이 나오기 시작한 뒤에 멈춘다. 쓰는 thread가 늦게 돌면 한가한 감시자를 멈추고 지나간다.
    const bool bursting { sink.wait([idle_batches](const std::vector<file_change_batch>& batches) { return batches.size() > idle_batches; }) };
    const auto begin { std::chrono::steady_clock::now() };
    watcher->stop();
    const auto took { std::chrono::steady_clock::now() - begin };
    writing.store(false);
    writer.join();
    REQUIRE(bursting);
    // `stop`이 예산(`stop_budget` 1000ms)에 여유를 더한 시간 안에 돌아왔는지를 잰다.
    REQUIRE(took < 1500ms);
}

#if defined(_WIN32)
namespace {
    // 다음 폴더 열기 하나를 막는다. 응답 없는 서버의 경로를 흉내 낸다.
    //  - `cancellable`이면 쓰는 이 없는 파이프를 읽어 OS가 끊을 수 있게 막는다. 아니면 `release`까지 막힌다.
    class blocked_open
    {
    public:
        explicit blocked_open(const bool cancellable)
            : state_ { std::make_shared<state>() }
        {
            REQUIRE(CreatePipe(&state_->read_end, &state_->write_end, nullptr, 0) != FALSE);
            state_->released = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            REQUIRE(state_->released != nullptr);
            luil::win32::set_file_watch_open_hook_for_tests([shared = state_, cancellable] {
                if (shared->armed.exchange(false) == false)
                    return;
                shared->entered.store(true);
                if (cancellable)
                {
                    char byte { 0 };
                    DWORD read { 0 };
                    if (ReadFile(shared->read_end, &byte, 1, &read, nullptr) == FALSE)
                        shared->error.store(GetLastError());
                }
                else
                    WaitForSingleObject(shared->released, INFINITE);
                shared->left.store(true);
            });
        }
        blocked_open(const blocked_open&) = delete;
        blocked_open& operator=(const blocked_open&) = delete;
        ~blocked_open()
        {
            luil::win32::set_file_watch_open_hook_for_tests({});
            release();
            // 파이프를 닫으면 남은 읽기도 끝난다.
            CloseHandle(state_->write_end);
            static_cast<void>(wait(state_->left));
            CloseHandle(state_->read_end);
            CloseHandle(state_->released);
        }

        void release() const
        {
            SetEvent(state_->released);
        }

        [[nodiscard]] bool wait_entered() const
        {
            return wait(state_->entered);
        }

        // 막힌 열기가 끝나기를 기다려 그 읽기의 오류를 답한다.
        [[nodiscard]] DWORD wait_left() const
        {
            return wait(state_->left) ? state_->error.load() : ERROR_TIMEOUT;
        }

        [[nodiscard]] bool left() const
        {
            return state_->left.load();
        }

    private:
        struct state
        {
            HANDLE read_end { nullptr };
            HANDLE write_end { nullptr };
            HANDLE released { nullptr };
            std::atomic<bool> armed { true };
            std::atomic<bool> entered { false };
            std::atomic<bool> left { false };
            std::atomic<DWORD> error { 0 };
        };

        [[nodiscard]] static bool wait(const std::atomic<bool>& flag)
        {
            const auto deadline { std::chrono::steady_clock::now() + 5s };
            while (flag.load() == false && std::chrono::steady_clock::now() < deadline)
                std::this_thread::sleep_for(1ms);
            return flag.load();
        }

        std::shared_ptr<state> state_ {};
    };

    // 다른 thread에서 건 `add`의 답이다.
    struct pending_add
    {
        luil::file_watch_ticket ticket {};
        std::u8string error {};
        std::atomic<bool> returned { false };
        std::thread thread {};

        pending_add(luil::file_watcher& watcher, const std::u8string& path)
        {
            const auto run = [this, &watcher, path] {
                ticket = watcher.add(path, luil::file_watch_scope::folder, error);
                returned.store(true);
            };
            thread = std::thread { run };
        }
        pending_add(const pending_add&) = delete;
        pending_add& operator=(const pending_add&) = delete;
        ~pending_add()
        {
            if (thread.joinable())
                thread.join();
        }
    };
}

TEST_CASE("A folder that does not answer holds back neither the other watches nor stop", "[file_watch][platform]")
{
    const scratch_folder live {};
    const scratch_folder silent {};
    const scratch_folder later {};
    recorder sink {};
    luil::file_watcher_config config { test_config(sink) };
    // 시한이 아니라 `stop`이 끊는지 본다.
    config.add_timeout = 60s;
    const auto watcher { make_watcher(std::move(config)) };
    static_cast<void>(add(*watcher, live.text(), luil::file_watch_scope::folder));

    const blocked_open blocked { true };
    pending_add waiting { *watcher, silent.text() };
    REQUIRE(blocked.wait_entered());

    write_file(live.file(u8"a.txt"), "one");
    REQUIRE(sink.wait_change(change(file_change_kind::created, u8"a.txt")));
    static_cast<void>(add(*watcher, later.text(), luil::file_watch_scope::folder));
    write_file(later.file(u8"b.txt"), "two");
    REQUIRE(sink.wait_change(change(file_change_kind::created, u8"b.txt")));
    REQUIRE_FALSE(waiting.returned.load());

    const auto begin { std::chrono::steady_clock::now() };
    watcher->stop();
    // `stop`이 예산(`stop_budget` 1000ms)에 여유를 더한 시간 안에 돌아왔는지를 잰다.
    REQUIRE(std::chrono::steady_clock::now() - begin < 1500ms);
    REQUIRE(blocked.wait_left() == ERROR_OPERATION_ABORTED);
    waiting.thread.join();
    REQUIRE_FALSE(waiting.ticket);
    REQUIRE(waiting.error == u8"The file watcher stopped.");
}

TEST_CASE("Adding a folder that does not answer fails at the timeout and can be tried again", "[file_watch][platform]")
{
    const scratch_folder folder {};
    recorder sink {};
    luil::file_watcher_config config { test_config(sink) };
    // 두 번째 `add`는 부하가 걸린 기기에서도 이 안에 걸린다.
    config.add_timeout = 1000ms;
    const auto watcher { make_watcher(std::move(config)) };

    const blocked_open blocked { true };
    std::u8string error {};
    const auto begin { std::chrono::steady_clock::now() };
    REQUIRE_FALSE(watcher->add(folder.text(), luil::file_watch_scope::folder, error));
    REQUIRE(std::chrono::steady_clock::now() - begin < 3s);
    REQUIRE(error.find(u8"too long") != std::u8string::npos);
    REQUIRE(blocked.wait_left() == ERROR_OPERATION_ABORTED);

    static_cast<void>(add(*watcher, folder.text(), luil::file_watch_scope::folder));
    write_file(folder.file(u8"a.txt"), "one");
    REQUIRE(sink.wait_change(change(file_change_kind::created, u8"a.txt")));
    watcher->stop();
}

TEST_CASE("Stop leaves behind an open that cannot be cancelled", "[file_watch][platform]")
{
    const scratch_folder folder {};
    recorder sink {};
    luil::file_watcher_config config { test_config(sink) };
    config.add_timeout = 60s;
    config.stop_budget = 200ms;
    auto watcher { make_watcher(std::move(config)) };

    const blocked_open blocked { false };
    pending_add waiting { *watcher, folder.text() };
    REQUIRE(blocked.wait_entered());
    const auto begin { std::chrono::steady_clock::now() };
    watcher->stop();
    // `stop`이 예산(`stop_budget` 200ms)에 여유를 더한 시간 안에 돌아왔는지를 잰다.
    REQUIRE(std::chrono::steady_clock::now() - begin < 1500ms);
    waiting.thread.join();
    REQUIRE_FALSE(waiting.ticket);
    REQUIRE_FALSE(blocked.left());

    // 감시자가 사라진 뒤에 돌아온 열기는 감시자를 만지지 않고 끝난다.
    watcher.reset();
    blocked.release();
    REQUIRE(blocked.wait_left() == 0);
}

#endif

#if defined(_WIN32) || defined(__APPLE__)
namespace {
    // 폴더를 거는 감시 thread가 메모리 부족으로 끝나게 한다.
    void fail_next_registrations(const bool fail)
    {
        std::function<void()> hook {};
        if (fail)
            hook = [] { throw std::bad_alloc {}; };
#if defined(_WIN32)
        luil::win32::set_file_watch_adopt_hook_for_tests(std::move(hook));
#else
        luil::macos::set_file_watch_register_hook_for_tests(std::move(hook));
#endif
    }
}

TEST_CASE("A watcher thread that fails answers the waiting add and ends the live watches as lost", "[file_watch][platform]")
{
    const scratch_folder first {};
    const scratch_folder second {};
    const auto sink { std::make_shared<recorder>() };
    const std::shared_ptr<luil::file_watcher> watcher { make_watcher(test_config(*sink)) };
    const luil::file_watch_ticket ticket { add(*watcher, first.text(), luil::file_watch_scope::folder) };

    fail_next_registrations(true);
    // 답이 오지 않는 회귀에서 test가 멈추지 않게 다른 thread에서 부른다. 멈춘 thread가 남아도 감시자와 묶음 받이는 살아 있다.
    auto refusal = [watcher, sink, path = second.text()] {
        std::u8string error {};
        const luil::file_watch_ticket accepted { watcher->add(path, luil::file_watch_scope::folder, error) };
        return accepted ? std::u8string {} : error;
    };
    std::packaged_task<std::u8string()> adding { std::move(refusal) };
    std::future<std::u8string> answer { adding.get_future() };
    std::thread { std::move(adding) }.detach();
    const bool answered { answer.wait_for(10s) == std::future_status::ready };
    fail_next_registrations(false);
    REQUIRE(answered);
    REQUIRE(answer.get().empty() == false);

    REQUIRE(sink->wait_end(luil::file_watch_end::lost));
    const std::vector<file_change_batch> batches { sink->batches() };
    REQUIRE(batches.size() == 1);
    REQUIRE(batches.front().ticket == ticket);
    REQUIRE(batches.front().error.empty() == false);

    // 끝난 감시자는 더 걸지 않는다.
    std::u8string error {};
    REQUIRE_FALSE(watcher->add(second.text(), luil::file_watch_scope::folder, error));
    REQUIRE(error.empty() == false);
    watcher->stop();
}

TEST_CASE("A removed watch whose end was refused still ends when the watcher thread fails", "[file_watch][platform]")
{
    const scratch_folder folder {};
    const auto sink { std::make_shared<recorder>() };
    luil::file_watcher_config config { test_config(*sink) };
    // 거절한 끝 묶음을 다시 낼 때가 test 안에 오지 않는다. 온 묶음은 thread가 끝나며 낸 것이다.
    config.settle = 60s;
    config.max_delay = 60s;
    config.add_timeout = 10s;
    const std::shared_ptr<luil::file_watcher> watcher { make_watcher(std::move(config)) };
    const luil::file_watch_ticket ticket { add(*watcher, folder.text(), luil::file_watch_scope::folder) };
    sink->reject_next();
    watcher->remove(ticket);
    REQUIRE(sink->wait_rejected());

    fail_next_registrations(true);
    std::u8string error {};
    const luil::file_watch_ticket refused { watcher->add(folder.text(), luil::file_watch_scope::folder, error) };
    fail_next_registrations(false);
    REQUIRE_FALSE(refused);

    REQUIRE(sink->wait_end(luil::file_watch_end::removed));
    const std::vector<file_change_batch> batches { sink->batches() };
    REQUIRE(batches.size() == 1);
    CHECK(batches.front().ticket == ticket);
    CHECK(batches.front().retried);
    watcher->stop();
    CHECK(sink->calls() == 2);
}
#endif

#if defined(_WIN32)
TEST_CASE("Adding from deliver opens the folder and stop still ends it", "[file_watch][platform]")
{
    const scratch_folder first {};
    const scratch_folder second {};
    recorder sink {};
    luil::file_watcher_config config { test_config(sink) };
    config.add_timeout = 60s;
    const auto inner { config.deliver };
    std::unique_ptr<luil::file_watcher> watcher {};
    std::atomic<bool> once { true };
    std::atomic<bool> refused { false };
    config.deliver = [&](file_change_batch batch) {
        if (once.exchange(false))
        {
            std::u8string error {};
            refused.store(static_cast<bool>(watcher->add(second.text(), luil::file_watch_scope::folder, error)) == false);
        }
        return inner(std::move(batch));
    };
    watcher = make_watcher(std::move(config));
    static_cast<void>(add(*watcher, first.text(), luil::file_watch_scope::folder));

    SECTION("the folder answers")
    {
        write_file(first.file(u8"a.txt"), "one");
        REQUIRE(sink.wait_change(change(file_change_kind::created, u8"a.txt")));
        write_file(second.file(u8"b.txt"), "two");
        REQUIRE(sink.wait_change(change(file_change_kind::created, u8"b.txt")));
        REQUIRE_FALSE(refused.load());
        watcher->stop();
    }
    SECTION("the folder does not answer")
    {
        const blocked_open blocked { true };
        write_file(first.file(u8"a.txt"), "one");
        REQUIRE(blocked.wait_entered());
        const auto begin { std::chrono::steady_clock::now() };
        watcher->stop();
        // `stop`이 예산(`stop_budget` 1000ms)에 여유를 더한 시간 안에 돌아왔는지를 잰다.
        REQUIRE(std::chrono::steady_clock::now() - begin < 1500ms);
        REQUIRE(refused.load());
    }
}
#endif

#if defined(__ANDROID__)
TEST_CASE("A subtree gains a watch when a new directory is renamed before delivery", "[file_watch][platform]")
{
    const scratch_folder folder {};
    recorder sink {};
    luil::file_watcher_config config { test_config(sink) };
    const auto deliver { config.deliver };
    std::atomic<bool> first { true };
    // 감시 thread의 콜백 안에서 두 작업을 모두 마쳐 CREATE 처리 시점에 tmp가 없게 한다.
    config.deliver = [&](file_change_batch batch) {
        if (first.exchange(false))
        {
            std::filesystem::create_directories(folder.file(u8"tmp/sub"));
            std::filesystem::rename(folder.file(u8"tmp"), folder.file(u8"final"));
            write_file(folder.file(u8"ready.txt"), "ready");
        }
        return deliver(std::move(batch));
    };
    const auto watcher { make_watcher(std::move(config)) };
    static_cast<void>(add(*watcher, folder.text(), luil::file_watch_scope::subtree));
    write_file(folder.file(u8"trigger.txt"), "trigger");
    REQUIRE(sink.wait_change(change(file_change_kind::created, u8"ready.txt")));
    write_file(folder.file(u8"final/sub/later.txt"), "later");
    REQUIRE(sink.wait_change(change(file_change_kind::created, u8"final/sub/later.txt")));
    watcher->stop();
}
#endif

// FSEvents는 이벤트를 버리게 할 손잡이가 없다. fseventsd가 사용자 공간에서 쌓아 두어 test 크기의 폭주로는 넘치지 않는다.
//  - macOS의 넘침(`MustScanSubDirs`·`UserDropped`·`KernelDropped`)은 rescan으로 옮기는 줄만 있고 사람이 확인한다.
#if defined(_WIN32) || defined(__ANDROID__)
TEST_CASE("An OS overflow becomes a rescan", "[file_watch][platform]")
{
    const scratch_folder folder {};
    recorder sink {};
    luil::file_watcher_config config { test_config(sink) };
#if defined(_WIN32)
    // 작은 버퍼로 OS 넘침을 일으킨다. 이름 몇 개면 넘친다.
    luil::win32::set_file_watch_buffer_bytes_for_tests(64);
    const auto watcher { make_watcher(std::move(config)) };
    static_cast<void>(add(*watcher, folder.text(), luil::file_watch_scope::folder));
    luil::win32::set_file_watch_buffer_bytes_for_tests(0);
    for (std::size_t index { 0 }; index < 50; ++index)
        write_file(folder.file(u8"overflow-with-a-long-name-" + number(index) + u8".txt"), "x");
#else
    // inotify의 큐를 넘긴다. 감시 thread를 `deliver` 안에 묶어 두는 동안 큐 상한보다 많은 파일을 만든다.
    std::size_t queue_limit { 16384 };
    if (std::ifstream limit { "/proc/sys/fs/inotify/max_queued_events" }; limit)
        limit >> queue_limit;
    std::mutex gate_mutex {};
    std::condition_variable gate {};
    bool open { false };
    bool held { false };
    const std::function<bool(file_change_batch)> inner { config.deliver };
    config.deliver = [&](file_change_batch batch) {
        {
            std::unique_lock lock { gate_mutex };
            held = true;
            gate.notify_all();
            gate.wait_for(lock, 60s, [&open] { return open; });
        }
        return inner(std::move(batch));
    };
    const auto watcher { make_watcher(std::move(config)) };
    static_cast<void>(add(*watcher, folder.text(), luil::file_watch_scope::subtree));
    write_file(folder.file(u8"first.txt"), "x");
    {
        std::unique_lock lock { gate_mutex };
        REQUIRE(gate.wait_for(lock, 5s, [&held] { return held; }));
    }
    // 파일 하나가 만들기·쓰기 닫기 두 이벤트다.
    for (std::size_t index { 0 }; index < queue_limit / 2 + 64; ++index)
        write_file(folder.file(u8"f" + number(index)), "");
    std::error_code creation_error {};
    std::filesystem::create_directories(folder.file(u8"missed/sub"), creation_error);
    {
        const std::lock_guard lock { gate_mutex };
        open = true;
    }
    gate.notify_all();
#endif
    const auto rescan = [](const std::vector<file_change_batch>& batches) {
        return std::any_of(batches.begin(), batches.end(), [](const file_change_batch& batch) { return batch.rescan; });
    };
    REQUIRE(sink.wait(rescan, 10s));
#if defined(__ANDROID__)
    REQUIRE_FALSE(creation_error);
    write_file(folder.file(u8"missed/sub/later.txt"), "later");
    REQUIRE(sink.wait_change(change(file_change_kind::created, u8"missed/sub/later.txt")));
#endif
    watcher->stop();
}
#endif

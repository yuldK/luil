#include "android/atomic_file_rules.h"

#include <catch2/catch_test_macros.hpp>

#include <cerrno>
#include <map>
#include <optional>
#include <string>

#if defined(__ANDROID__)
#include "luil/app/platform_services.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <string_view>

#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

// Android의 원자적 교체가 대상을 고르는 규칙은 어느 플랫폼에서나, 실제 파일의 권한과 링크는 기기에서 본다 (platform-services-design.md).
namespace {
    // 링크의 경로와 글만 든 파일 시스템 대역이다. 없는 경로는 링크가 아니다.
    [[nodiscard]] std::optional<std::string> resolve(const std::string& path, const std::map<std::string, std::string>& links)
    {
        return luil::android::follow_links(path, [&links](const std::string& at) -> std::optional<std::string> {
            const auto found { links.find(at) };
            if (found == links.end())
                return std::nullopt;
            return found->second;
        });
    }
}

TEST_CASE("Android atomic replace resolves the file at the end of the links", "[android][atomic-file]")
{
    CHECK(resolve("/data/settings.json", {}) == "/data/settings.json");
    CHECK(resolve("/data/a", { { "/data/a", "/store/b" } }) == "/store/b");
    CHECK(resolve("/a", { { "/a", "b" } }) == "/b");
    CHECK(resolve("a", { { "a", "store/b" } }) == "store/b");
    // 상대 링크는 저마다 자기가 든 폴더에서 푼다.
    CHECK(resolve("/data/a", { { "/data/a", "store/b" }, { "/data/store/b", "../c" } }) == "/data/store/../c");
}

TEST_CASE("Android atomic replace refuses links it cannot resolve", "[android][atomic-file]")
{
    errno = 0;
    CHECK_FALSE(resolve("/data/a", { { "/data/a", "b" }, { "/data/b", "a" } }).has_value());
    CHECK(errno == ELOOP);

    // 링크를 읽지 못한 까닭은 읽은 쪽이 남긴 그대로다.
    errno = 0;
    const auto unreadable = [](const std::string&) -> std::optional<std::string> {
        errno = EACCES;
        return std::string {};
    };
    CHECK_FALSE(luil::android::follow_links("/data/a", unreadable).has_value());
    CHECK(errno == EACCES);
}

TEST_CASE("Android atomic replace gives a different group no more than other users have", "[android][atomic-file]")
{
    using luil::android::permissions_without_group;
    CHECK(permissions_without_group(0640) == 0600);
    CHECK(permissions_without_group(0664) == 0644);
    CHECK(permissions_without_group(0755) == 0755);
    // 그룹에 없던 권한을 다른 사용자의 것으로 넓히지 않는다.
    CHECK(permissions_without_group(0604) == 0604);
}

#if defined(__ANDROID__)
namespace {
    // 기기 셸에는 쓸 수 있는 임시 폴더가 정해져 있지 않다. 실행 파일이 도는 자리(adb_run.cmake의 기기 폴더) 아래에 둔다.
    class scratch_folder
    {
    public:
        scratch_folder()
            : path_ { std::filesystem::current_path() / ("luil-atomic-" + std::to_string(::getpid()) + "-" + std::to_string(++counter_)) }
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

        [[nodiscard]] std::filesystem::path file(const std::string_view name) const
        {
            return path_ / name;
        }

        // 임시 파일이 남았는지 보려고 폴더에 든 이름을 센다.
        [[nodiscard]] std::ptrdiff_t entries() const
        {
            return std::distance(std::filesystem::directory_iterator { path_ }, std::filesystem::directory_iterator {});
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

    [[nodiscard]] std::string read_file(const std::filesystem::path& path)
    {
        std::ifstream file { path, std::ios::binary };
        return { std::istreambuf_iterator<char> { file }, std::istreambuf_iterator<char> {} };
    }

    [[nodiscard]] luil::platform_result replace(const std::filesystem::path& path, const std::string_view text)
    {
        const auto* const first { reinterpret_cast<const std::uint8_t*>(text.data()) };
        return luil::replace_file_atomically(path.u8string(), std::span<const std::uint8_t> { first, text.size() });
    }

    [[nodiscard]] mode_t permissions_of(const std::filesystem::path& path)
    {
        struct stat information {};
        REQUIRE(::stat(path.c_str(), &information) == 0);
        return static_cast<mode_t>(information.st_mode & 0777);
    }

    [[nodiscard]] bool is_link(const std::filesystem::path& path)
    {
        struct stat information {};
        return ::lstat(path.c_str(), &information) == 0 && S_ISLNK(information.st_mode);
    }
}

TEST_CASE("Android atomic replace keeps the permissions of the file", "[android][atomic-file]")
{
    const scratch_folder folder {};
    const std::filesystem::path path { folder.file("script.sh") };
    write_file(path, "old");
    for (const mode_t permissions : { mode_t { 0754 }, mode_t { 0640 }, mode_t { 0400 } })
    {
        REQUIRE(::chmod(path.c_str(), permissions) == 0);
        REQUIRE(replace(path, "new").ok());
        CHECK(read_file(path) == "new");
        CHECK(permissions_of(path) == permissions);
    }

    const std::filesystem::path created { folder.file("new.json") };
    REQUIRE(replace(created, "{}").ok());
    CHECK(permissions_of(created) == 0600);
    CHECK(folder.entries() == 2);
}

TEST_CASE("Android atomic replace follows a symbolic link to its destination", "[android][atomic-file]")
{
    const scratch_folder folder {};
    std::filesystem::create_directories(folder.file("store"));
    const std::filesystem::path real { folder.file("store/settings.json") };
    const std::filesystem::path link { folder.file("settings.json") };
    write_file(real, "old");
    REQUIRE(::chmod(real.c_str(), 0640) == 0);
    REQUIRE(::symlink("store/settings.json", link.c_str()) == 0);

    REQUIRE(replace(link, "new").ok());
    CHECK(is_link(link));
    CHECK_FALSE(is_link(real));
    CHECK(read_file(real) == "new");
    CHECK(permissions_of(real) == 0640);

    // 끊긴 링크는 가리키는 자리에 만든다.
    REQUIRE(std::filesystem::remove(real));
    REQUIRE(replace(link, "again").ok());
    CHECK(is_link(link));
    CHECK(read_file(real) == "again");

    // 고리는 실패이고 링크를 그대로 둔다.
    const std::filesystem::path loop { folder.file("loop") };
    REQUIRE(::symlink("loop", loop.c_str()) == 0);
    CHECK(replace(loop, "x").status == luil::platform_status::failed);
    CHECK(is_link(loop));
    CHECK(folder.entries() == 3);
}
#endif

#include "luil/app/platform_services.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <string>
#include <string_view>

#include <sys/stat.h>
#include <sys/types.h>
#include <sys/xattr.h>
#include <unistd.h>

// Apple의 원자적 교체가 대상의 권한·확장 속성·심볼릭 링크를 지키는지 실제 파일로 본다 (platform-services-design.md).
namespace {
    class scratch_folder
    {
    public:
        scratch_folder()
            : path_ { std::filesystem::temp_directory_path() / ("luil-atomic-" + std::to_string(::getpid()) + "-" + std::to_string(++counter_)) }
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

    [[nodiscard]] bool replace(const std::filesystem::path& path, const std::string_view text)
    {
        const auto* const first { reinterpret_cast<const std::uint8_t*>(text.data()) };
        return luil::replace_file_atomically(path.u8string(), std::span<const std::uint8_t> { first, text.size() }).ok();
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

TEST_CASE("Atomic replace keeps the permissions and extended attributes of the file", "[platform][atomic-file]")
{
    const scratch_folder folder {};
    const std::filesystem::path path { folder.file("script.sh") };
    write_file(path, "old");
    REQUIRE(::chmod(path.c_str(), 0754) == 0);
    REQUIRE(::setxattr(path.c_str(), "com.example.luil", "kept", 4, 0, 0) == 0);

    REQUIRE(replace(path, "new"));
    REQUIRE(read_file(path) == "new");
    REQUIRE(permissions_of(path) == 0754);
    char value[8] {};
    REQUIRE(::getxattr(path.c_str(), "com.example.luil", value, sizeof(value), 0, 0) == 4);
    REQUIRE(std::string_view { value, 4 } == "kept");
}

TEST_CASE("Atomic replace writes a new file with the umask permissions", "[platform][atomic-file]")
{
    const scratch_folder folder {};
    const mode_t mask { ::umask(0) };
    ::umask(mask);
    const std::filesystem::path path { folder.file("new.json") };

    REQUIRE(replace(path, "{}"));
    REQUIRE(permissions_of(path) == static_cast<mode_t>(0666 & ~mask));
}

TEST_CASE("Atomic replace follows a symbolic link to its destination", "[platform][atomic-file]")
{
    const scratch_folder folder {};
    std::filesystem::create_directories(folder.file("store"));
    const std::filesystem::path real { folder.file("store/settings.json") };
    const std::filesystem::path link { folder.file("settings.json") };
    write_file(real, "old");
    REQUIRE(::symlink("store/settings.json", link.c_str()) == 0);

    REQUIRE(replace(link, "new"));
    REQUIRE(is_link(link));
    REQUIRE(read_file(real) == "new");

    // 끊긴 링크는 가리키는 자리에 만든다.
    REQUIRE(std::filesystem::remove(real));
    REQUIRE(replace(link, "again"));
    REQUIRE(is_link(link));
    REQUIRE(read_file(real) == "again");
}

TEST_CASE("Atomic replace leaves no temporary file when the ACL forbids deletion", "[platform][atomic-file]")
{
    const scratch_folder folder {};
    const std::filesystem::path path { folder.file("locked.json") };
    write_file(path, "old");
    const std::string quoted { "'" + path.string() + "'" };
    REQUIRE(std::system(("/bin/chmod +a 'everyone deny delete' " + quoted).c_str()) == 0);

    // 삭제를 막은 파일은 이름 바꾸기로 덮을 수 없다. 옮긴 ACL이 임시 파일의 삭제까지 막지는 않는다.
    CHECK_FALSE(replace(path, "new"));
    CHECK(read_file(path) == "old");
    CHECK(std::distance(std::filesystem::directory_iterator { folder.file("") }, std::filesystem::directory_iterator {}) == 1);

    // 임시 폴더를 치울 수 있게 되돌린다.
    CHECK(std::system(("/bin/chmod -N " + quoted).c_str()) == 0);
}

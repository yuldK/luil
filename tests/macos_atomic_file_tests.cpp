#include "luil/app/platform_services.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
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

TEST_CASE("A late save under another spelling of the name does not replace the newer document", "[platform][atomic-file]")
{
    const scratch_folder folder {};
    struct spelling
    {
        std::u8string_view first {};
        std::u8string_view second {};
    };
    // 대소문자, 조합형과 분해형, 접으면 길이가 달라지는 글자, 볼륨과 상관없이 다른 이름이다.
    const std::array spellings {
        spelling { u8"Document.txt", u8"document.TXT" },
        spelling { u8"caf\u00e9.txt", u8"cafe\u0301.txt" },
        spelling { u8"stra\u00dfe.txt", u8"STRASSE.txt" },
        spelling { u8"one.txt", u8"two.txt" },
    };
    for (const auto& [first, second] : spellings)
    {
        const std::filesystem::path newer { folder.file("") / first };
        const std::filesystem::path older { folder.file("") / second };
        // 두 이름이 같은 파일인지는 이 볼륨에 묻는다.
        write_file(newer, "probe");
        const bool same { std::filesystem::exists(older) };
        REQUIRE(std::filesystem::remove(newer));

        const auto save = [](const std::filesystem::path& path, const std::uint8_t revision, const bool automatic) {
            return luil::replace_file_atomically(path.u8string(), { &revision, 1 }, { revision, automatic }).ok();
        };
        // 5를 쓰고 파일을 치운다. 디스크에 이름이 없으니 이름만으로 같은 문서를 알아야 한다.
        REQUIRE(save(newer, 5, false));
        REQUIRE(std::filesystem::remove(newer));
        CHECK(save(older, 3, true) == (same == false));
        // 기록을 지우는 이름도 같은 규칙으로 찾는다.
        REQUIRE(luil::reset_file_save_revision(older.u8string()));
        CHECK(save(newer, 3, true) == same);
        std::error_code ignored {};
        std::filesystem::remove(newer, ignored);
        std::filesystem::remove(older, ignored);
        static_cast<void>(luil::reset_file_save_revision(newer.u8string()));
    }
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

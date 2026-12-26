#include "host/document_saves.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>

namespace {
    // 폴더 없이 적은 문서 이름이 가리키는 자리가 되도록, 새 빈 폴더를 지금 폴더로 삼는다.
    // 시험이 끝나면 지금 폴더를 되돌리고 폴더를 지운다.
    class document_folder
    {
    public:
        document_folder()
            : previous_ { std::filesystem::current_path() }
            , path_ { previous_ / ("luil-document-saves-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())) }
        {
            std::filesystem::create_directories(path_);
            std::filesystem::current_path(path_);
        }
        document_folder(const document_folder&) = delete;
        document_folder& operator=(const document_folder&) = delete;
        ~document_folder()
        {
            std::error_code ignored {};
            std::filesystem::current_path(previous_, ignored);
            std::filesystem::remove_all(path_, ignored);
        }

    private:
        std::filesystem::path previous_ {};
        std::filesystem::path path_ {};
    };

    // 파일을 만들기만 하는 쓰기다. 저장 전에 없던 문서가 저장 뒤에는 있게 된다.
    const auto create_document = [](const std::u8string_view path, const std::span<const std::uint8_t> bytes) {
        std::ofstream file { std::filesystem::path { path }, std::ios::binary | std::ios::trunc };
        file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        return luil::platform_result { file.good() ? luil::platform_status::ok : luil::platform_status::failed };
    };

    [[nodiscard]] bool save(luil::detail::document_saves& saves, const std::u8string_view path, const std::uint8_t revision, const bool automatic)
    {
        return saves.save(path, { &revision, 1 }, { revision, automatic }, create_document).ok();
    }

    // ASCII 대소문자를 접어 견주는 규칙이다. 플랫폼의 규칙 대신 넣어 어느 파일 시스템에서나 같은 것을 본다.
    [[nodiscard]] bool folded_less(const std::filesystem::path& left, const std::filesystem::path& right)
    {
        const auto fold = [](const std::filesystem::path& path) {
            auto text { path.u8string() };
            for (char8_t& character : text)
            {
                if (character >= u8'A' && character <= u8'Z')
                    character = static_cast<char8_t>(character - u8'A' + u8'a');
            }
            return text;
        };
        return fold(left) < fold(right);
    }
}

TEST_CASE("A new document named without a folder keeps its revision once the file exists", "[document-saves]")
{
    const document_folder folder {};
    luil::detail::document_saves saves {};
    REQUIRE(save(saves, u8"document.txt", 5, false));
    REQUIRE_FALSE(save(saves, u8"document.txt", 3, true));
    // 기록을 지우면 낮은 판본이 다시 들어간다. 지우기도 같은 열쇠를 쓴다.
    REQUIRE(saves.reset(u8"document.txt"));
    REQUIRE(save(saves, u8"document.txt", 3, true));
}

TEST_CASE("Names the key rule holds equal are one document before the file exists", "[document-saves]")
{
    const document_folder folder {};
    luil::detail::document_saves saves { &folded_less };
    bool same_name_saved { true };
    bool other_case_saved { true };
    // 5를 쓰는 동안 낮은 판본이 온다. 문서는 아직 디스크에 없다.
    const auto overlapped = [&](const std::u8string_view path, const std::span<const std::uint8_t> bytes) {
        same_name_saved = save(saves, u8"Document.txt", 3, true);
        other_case_saved = save(saves, u8"document.TXT", 3, true);
        return create_document(path, bytes);
    };
    const std::uint8_t revision { 5 };
    REQUIRE(saves.save(u8"Document.txt", { &revision, 1 }, { revision, false }, overlapped).ok());
    REQUIRE_FALSE(same_name_saved);
    REQUIRE_FALSE(other_case_saved);
    REQUIRE_FALSE(save(saves, u8"document.TXT", 3, true));
    // 기록을 지우는 이름도 같은 규칙으로 찾는다. 대소문자가 다른 파일을 만들지 못하는 시뮬레이터가 있어 디스크의 이름으로 쓴다.
    REQUIRE(saves.reset(u8"DOCUMENT.txt"));
    REQUIRE(save(saves, u8"Document.txt", 3, true));
}

TEST_CASE("Names the key fold makes equal are one document before the file exists", "[document-saves]")
{
    const document_folder folder {};
    const auto fold = [](const std::filesystem::path& path) {
        auto name { path.filename().u8string() };
        for (char8_t& character : name)
        {
            if (character >= u8'A' && character <= u8'Z')
                character = static_cast<char8_t>(character - u8'A' + u8'a');
        }
        return path.parent_path() / name;
    };
    luil::detail::document_saves saves { nullptr, fold };
    bool other_case_saved { true };
    const auto overlapped = [&](const std::u8string_view path, const std::span<const std::uint8_t> bytes) {
        other_case_saved = save(saves, u8"document.TXT", 3, true);
        return create_document(path, bytes);
    };
    const std::uint8_t revision { 5 };
    REQUIRE(saves.save(u8"Document.txt", { &revision, 1 }, { revision, false }, overlapped).ok());
    REQUIRE_FALSE(other_case_saved);
    REQUIRE_FALSE(save(saves, u8"document.TXT", 3, true));
    // 접은 이름은 열쇠에만 쓴다. 쓰기는 부른 쪽이 적은 이름을 받는다.
    REQUIRE(std::filesystem::directory_iterator { std::filesystem::current_path() }->path().filename() == "Document.txt");
    REQUIRE(saves.reset(u8"DOCUMENT.txt"));
    REQUIRE(save(saves, u8"Document.txt", 3, true));
}

TEST_CASE("Names that differ only in case are separate documents without a key rule", "[document-saves]")
{
    const document_folder folder {};
    luil::detail::document_saves saves {};
    // 디스크에 쓰지 않는다. 대소문자를 가리지 않는 파일 시스템에서는 파일이 생기면 두 이름이 디스크의 이름 하나로 풀린다.
    const auto record = [&saves](const std::u8string_view path, const std::uint8_t revision, const bool automatic) {
        const auto write = [](const std::u8string_view, const std::span<const std::uint8_t>) {
            return luil::platform_result { luil::platform_status::ok };
        };
        return saves.save(path, { &revision, 1 }, { revision, automatic }, write).ok();
    };
    REQUIRE(record(u8"Document.txt", 5, false));
    REQUIRE(record(u8"document.TXT", 3, true));
    REQUIRE_FALSE(record(u8"Document.txt", 3, true));
}

// 링크는 대역으로 읽는다. 링크를 만들 권한 없이 어느 플랫폼에서나 두 규칙을 본다.
TEST_CASE("A save through a dangling link and a save to its target are one document where writes follow links", "[document-saves]")
{
    const document_folder folder {};
    const auto read_link = [](const std::filesystem::path& path) -> std::optional<std::filesystem::path> {
        if (path.filename() == "link.txt")
            return std::filesystem::path { "target.txt" };
        return std::nullopt;
    };

    luil::detail::document_saves follows { read_link, true };
    REQUIRE(save(follows, u8"link.txt", 5, false));
    REQUIRE_FALSE(save(follows, u8"target.txt", 3, true));
    REQUIRE_FALSE(save(follows, u8"link.txt", 3, true));

    // 링크 자체를 바꾸는 쓰기에서는 서로 다른 파일이다.
    luil::detail::document_saves replaces { read_link, false };
    REQUIRE(save(replaces, u8"link.txt", 5, false));
    REQUIRE(save(replaces, u8"target.txt", 3, true));
    REQUIRE_FALSE(save(replaces, u8"link.txt", 3, true));
}

TEST_CASE("Links that point at each other fail a save where writes follow links", "[document-saves]")
{
    const document_folder folder {};
    const auto read_link = [](const std::filesystem::path& path) -> std::optional<std::filesystem::path> {
        return std::filesystem::path { path.filename() == "first" ? "second" : "first" };
    };
    luil::detail::document_saves saves { read_link, true };
    REQUIRE_FALSE(save(saves, u8"first", 1, false));
}

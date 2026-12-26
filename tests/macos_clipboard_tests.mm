#include "luil/ui/ui_image.h"
#include "macos/macos_clipboard.h"
#include "sample_image_bytes.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#import <AppKit/AppKit.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

// 클립보드의 파일·글·HTML·그림을 쓰고 되읽는다 (src/macos/macos_clipboard.mm). 이름 붙인 붙여넣기 판을 클립보드로
// 갈아 끼우므로 사용자의 클립보드는 바뀌지 않는다.
namespace {
    // 사는 동안 이름 붙인 판이 클립보드다.
    struct private_clipboard
    {
        NSPasteboard* board { [NSPasteboard pasteboardWithUniqueName] };

        private_clipboard()
        {
            luil::macos::use_clipboard_board(board);
        }

        private_clipboard(const private_clipboard&) = delete;
        private_clipboard& operator=(const private_clipboard&) = delete;

        ~private_clipboard()
        {
            luil::macos::use_clipboard_board(nil);
            [board releaseGlobally];
        }
    };

    // 붙여넣기 판은 디스크에 있는 경로만 싣는다.
    struct temporary_files
    {
        std::filesystem::path folder {};
        std::vector<std::u8string> paths {};

        temporary_files()
        {
            folder = std::filesystem::temp_directory_path() / [[[NSUUID UUID] UUIDString] UTF8String];
            std::filesystem::create_directories(folder);
            for (const char8_t* const name : { u8"first.txt", u8"두 번째.txt" })
            {
                const std::filesystem::path file { folder / std::filesystem::path { name } };
                std::ofstream { file } << "x";
                paths.push_back(file.u8string());
            }
        }

        temporary_files(const temporary_files&) = delete;
        temporary_files& operator=(const temporary_files&) = delete;

        ~temporary_files()
        {
            std::error_code ignored {};
            std::filesystem::remove_all(folder, ignored);
        }
    };

    [[nodiscard]] std::vector<std::uint8_t> png_bytes()
    {
        return { luil::testing::sample_quadrant_png.begin(), luil::testing::sample_quadrant_png.end() };
    }

    [[nodiscard]] luil::ui_image quadrant_image()
    {
        constexpr std::array<std::uint8_t, 16> pixels { 255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255 };
        return luil::make_rgba_image(2, 2, pixels);
    }
}

TEST_CASE("macOS clipboard reads back the text, HTML and picture of one clip", "[macos][clipboard]")
{
    const private_clipboard clipboard {};
    const std::uint32_t before { luil::macos::clipboard_sequence() };
    luil::clipboard_data_copy_request request {};
    request.text = u8"글 and text";
    request.html = u8"<b>글</b>";
    request.image = quadrant_image();
    REQUIRE(request.image.valid());
    // 앱이 지은 PNG가 있으면 그대로 싣고, 없으면 픽셀에서 짓는다.
    const bool prebuilt { GENERATE(true, false) };
    CAPTURE(prebuilt);
    if (prebuilt)
        request.png = png_bytes();
    std::u8string error {};
    REQUIRE(luil::macos::write_clipboard_data(request, error));
    CHECK(error.empty());
    CHECK(luil::macos::clipboard_sequence() != before);
    CHECK(luil::macos::clipboard_has_image());
    CHECK_FALSE(luil::macos::clipboard_has_files());
    CHECK(([clipboard.board dataForType:NSPasteboardTypeTIFF] != nil));

    const luil::clipboard_data data { luil::macos::read_clipboard_data(7u, 1000u) };
    CHECK(data.tag == 7u);
    CHECK(data.sequence == luil::macos::clipboard_sequence());
    CHECK(data.text == request.text);
    CHECK(data.html == request.html);
    CHECK_FALSE(data.text_too_large);
    CHECK_FALSE(data.image_too_large);
    REQUIRE(data.image_format == luil::clipboard_image_format::encoded);
    REQUIRE(data.image != nullptr);
    if (prebuilt)
        CHECK(*data.image == request.png);
    NSData* const bytes { [NSData dataWithBytes:data.image->data() length:data.image->size()] };
    NSBitmapImageRep* const read { [NSBitmapImageRep imageRepWithData:bytes] };
    REQUIRE((read != nil));
    CHECK(read.pixelsWide == 2);
    CHECK(read.pixelsHigh == 2);
}

TEST_CASE("macOS clipboard does not take text over the asked length", "[macos][clipboard]")
{
    const private_clipboard clipboard {};
    luil::clipboard_data_copy_request request {};
    // UTF-16 코드 단위로 넷이다.
    request.text = u8"ab😀";
    request.html = u8"<i>ab</i>";
    std::u8string error {};
    REQUIRE(luil::macos::write_clipboard_data(request, error));

    const luil::clipboard_data over { luil::macos::read_clipboard_data(1u, 3u) };
    CHECK(over.text_too_large);
    CHECK(over.text_units == 4u);
    CHECK(over.text.empty());
    CHECK(over.html.empty());

    const luil::clipboard_data within { luil::macos::read_clipboard_data(1u, 4u) };
    CHECK_FALSE(within.text_too_large);
    CHECK(within.text == request.text);
    CHECK(within.html == request.html);
}

TEST_CASE("macOS clipboard reads back a file list with what it was copied for", "[macos][clipboard]")
{
    const private_clipboard clipboard {};
    const temporary_files files {};
    const luil::file_clipboard_intent intent { GENERATE(luil::file_clipboard_intent::copy, luil::file_clipboard_intent::cut) };
    const std::uint32_t before { luil::macos::clipboard_sequence() };
    REQUIRE(luil::macos::write_clipboard_files({ .paths = files.paths, .intent = intent }));
    CHECK(luil::macos::clipboard_sequence() != before);
    CHECK(luil::macos::clipboard_has_files());
    CHECK_FALSE(luil::macos::clipboard_has_image());

    const luil::file_clipboard_content content { luil::macos::read_clipboard_files(9u) };
    CHECK(content.tag == 9u);
    CHECK(content.sequence == luil::macos::clipboard_sequence());
    CHECK(content.intent == intent);
    REQUIRE(content.paths.size() == files.paths.size());
    for (std::size_t index { 0 }; index < content.paths.size(); ++index)
    {
        CAPTURE(index);
        CHECK(std::filesystem::equivalent(std::filesystem::path { content.paths[index] }, std::filesystem::path { files.paths[index] }));
    }
}

TEST_CASE("macOS clipboard leaves the old content when a write is refused", "[macos][clipboard]")
{
    const private_clipboard clipboard {};
    const temporary_files files {};
    REQUIRE(luil::macos::write_clipboard_files({ .paths = files.paths }));
    const std::uint32_t held { luil::macos::clipboard_sequence() };

    // 번호가 다르면 쓰지 않는다.
    CHECK_FALSE(luil::macos::write_clipboard_files({ .paths = {}, .expected_sequence = held - 1u }));
    // 절대 경로가 아닌 것이 있으면 쓰지 않는다.
    CHECK_FALSE(luil::macos::write_clipboard_files({ .paths = { u8"relative.txt" } }));
    std::u8string error {};
    CHECK_FALSE(luil::macos::write_clipboard_data({}, error));
    CHECK(luil::macos::clipboard_sequence() == held);
    CHECK(luil::macos::read_clipboard_files(0u).paths.size() == files.paths.size());

    // 번호가 같으면 쓴다. 빈 목록은 클립보드를 비운다.
    CHECK(luil::macos::write_clipboard_files({ .paths = {}, .expected_sequence = held }));
    CHECK(luil::macos::clipboard_sequence() != held);
    CHECK(luil::macos::read_clipboard_files(0u).paths.empty());
    CHECK_FALSE(luil::macos::clipboard_has_files());
}

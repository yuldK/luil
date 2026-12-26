#include "macos/surface_capture.h"

#include "luil/text/fonts.h"
#include "luil/ui/image_decode.h"
#include "ui/image_backing.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkImage.h"
#include "include/core/SkTypeface.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

// macOS의 화면 남기기와 녹화다 (src/macos/surface_capture.cpp). AppKit을 쓰지 않아 Windows에서도 돈다.
// tree가 없는 frame은 테마의 바탕만 칠하므로, 테마를 바꾸면 다른 그림이 된다.

namespace luil {
    // 아이콘 글꼴의 바이트는 플랫폼 층이 싣는다. 이 실행 파일은 그 층을 링크하지 않고 글리프도 그리지 않는다.
    sk_sp<SkTypeface> load_codicon_typeface()
    {
        return nullptr;
    }
}

namespace {
    [[nodiscard]] std::filesystem::path temporary_path()
    {
        const std::string stamp { std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) };
        return std::filesystem::temp_directory_path() / ("luil-capture-" + stamp + ".webp");
    }

    // 시험마다 새로 쓰는 임시 파일이다. 끝나면 지운다.
    class output_file
    {
    public:
        output_file() = default;

        output_file(const output_file&) = delete;
        output_file& operator=(const output_file&) = delete;

        ~output_file()
        {
            std::error_code code {};
            std::filesystem::remove(path_, code);
        }

        // `fopen`에 그대로 넘길 글이다.
        [[nodiscard]] std::u8string name() const
        {
            const std::string native { path_.string() };
            return { native.begin(), native.end() };
        }

        [[nodiscard]] bool exists() const
        {
            return std::filesystem::exists(path_);
        }

        [[nodiscard]] std::vector<std::uint8_t> bytes() const
        {
            std::ifstream file { path_, std::ios::binary };
            return { std::istreambuf_iterator<char> { file }, std::istreambuf_iterator<char> {} };
        }

    private:
        std::filesystem::path path_ { temporary_path() };
    };

    [[nodiscard]] luil::frame_state blank_frame(const int width, const int height, const luil::color_theme theme = luil::color_theme::dark)
    {
        luil::frame_state state {};
        state.width = width;
        state.height = height;
        state.theme = theme;
        return state;
    }

    // 그리다 던지는 앱의 요소다.
    class throwing_element final : public luil::ui_element
    {
    public:
        throwing_element()
            : ui_element { luil::ui_element_id { luil::application_element_kind(0), u8"throwing" } }
        {
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
            throw std::runtime_error { "draw" };
        }
    };
}

TEST_CASE("A macOS capture writes the drawn pixels without loss", "[macos][capture]")
{
    const output_file file {};
    const luil::frame_state state { blank_frame(24, 16, luil::color_theme::light) };
    std::u8string error {};
    REQUIRE(luil::macos::write_capture(state, file.name(), error));
    REQUIRE(error.empty());

    SkBitmap drawn {};
    REQUIRE(luil::macos::draw_to_bitmap(state, drawn, error));
    luil::image_decode_error decode_error {};
    const luil::ui_image read { luil::decode_image_bytes(file.bytes(), decode_error) };
    REQUIRE(decode_error.empty());
    REQUIRE(read.width() == 24);
    REQUIRE(read.height() == 16);
    SkBitmap stored {};
    REQUIRE(stored.tryAllocPixels(drawn.info()));
    REQUIRE(read.backing()->image->readPixels(nullptr, stored.pixmap(), 0, 0));
    for (int row { 0 }; row < drawn.height(); ++row)
        REQUIRE(std::memcmp(stored.getAddr(0, row), drawn.getAddr(0, row), drawn.info().minRowBytes()) == 0);
}

TEST_CASE("A macOS capture that cannot be made says why and leaves no file", "[macos][capture]")
{
    const output_file file {};
    std::u8string error {};
    REQUIRE(luil::macos::write_capture(blank_frame(0, 16), file.name(), error) == false);
    REQUIRE(error == u8"The surface has no area to draw.");
    REQUIRE(file.exists() == false);

    // 없는 폴더에는 쓰지 못한다.
    error.clear();
    REQUIRE(luil::macos::write_capture(blank_frame(8, 8), file.name() + u8".missing/a.webp", error) == false);
    REQUIRE(error == u8"Cannot open the output file.");
}

TEST_CASE("A macOS recording starts and stops once", "[macos][capture]")
{
    const output_file file {};
    luil::macos::frame_recorder recorder {};
    std::u8string error {};
    REQUIRE(recorder.recording() == false);
    REQUIRE(recorder.stop(error) == false);
    REQUIRE(error == u8"The surface is not recording.");

    // 시작하기 전에 그린 장은 담기지 않는다.
    recorder.collect(blank_frame(8, 8));
    REQUIRE(recorder.start(file.name(), error));
    REQUIRE(recorder.recording());
    REQUIRE(recorder.start(file.name(), error) == false);
    REQUIRE(error == u8"The surface is already recording.");
    REQUIRE(recorder.recording());

    REQUIRE(recorder.stop(error) == false);
    REQUIRE(error == u8"The recording has no frames.");
    REQUIRE(recorder.recording() == false);
    REQUIRE(file.exists() == false);
}

TEST_CASE("A macOS recording outlives a frame whose drawing throws", "[macos][capture]")
{
    auto root { std::make_unique<throwing_element>() };
    root->arrange({ { 0.0f, 0.0f, 24.0f, 16.0f }, 1.0f });
    const luil::ui_tree tree { std::move(root) };
    luil::frame_state failing { blank_frame(24, 16) };
    failing.tree = &tree;
    const output_file file {};
    luil::macos::frame_recorder recorder {};
    std::u8string error {};
    REQUIRE(recorder.start(file.name(), error));

    SECTION("the other frames are written and the loss is reported")
    {
        recorder.collect(blank_frame(24, 16));
        REQUIRE_NOTHROW(recorder.collect(failing));
        recorder.collect(blank_frame(24, 16, luil::color_theme::light));
        REQUIRE(recorder.recording());
        REQUIRE(recorder.stop(error) == false);
        REQUIRE(error == u8"The recording was written, but frames were dropped because drawing them threw an exception.");
        luil::image_decode_error decode_error {};
        REQUIRE(luil::decode_animated_image_bytes(file.bytes(), decode_error).frame_count() == 2);
        REQUIRE(decode_error.empty());
    }

    SECTION("a recording without any frame says why")
    {
        REQUIRE_NOTHROW(recorder.collect(failing));
        REQUIRE(recorder.stop(error) == false);
        REQUIRE(error == u8"The recording has no frames because drawing them threw an exception.");
        REQUIRE(file.exists() == false);
    }
}

TEST_CASE("A macOS recording keeps every frame of its first size", "[macos][capture]")
{
    const output_file file {};
    luil::macos::frame_recorder recorder {};
    std::u8string error {};
    REQUIRE(recorder.start(file.name(), error));
    recorder.collect(blank_frame(24, 16, luil::color_theme::dark));
    recorder.collect(blank_frame(24, 16, luil::color_theme::light));
    recorder.collect(blank_frame(24, 16, luil::color_theme::dark));

    SECTION("frames of one size are all written")
    {
        REQUIRE(recorder.stop(error));
        REQUIRE(error.empty());
    }

    SECTION("a frame of another size is dropped and reported")
    {
        recorder.collect(blank_frame(32, 16));
        REQUIRE(recorder.stop(error) == false);
        REQUIRE(error == u8"The recording was written, but frames were dropped because the window size changed.");
    }

    luil::image_decode_error decode_error {};
    const luil::ui_animated_image read { luil::decode_animated_image_bytes(file.bytes(), decode_error) };
    REQUIRE(decode_error.empty());
    REQUIRE(read.frame_count() == 3);
    REQUIRE(read.width() == 24);
    REQUIRE(read.height() == 16);

    // 멈춘 녹화기는 다시 쓴다. 앞 녹화의 크기와 장을 잇지 않는다.
    error.clear();
    REQUIRE(recorder.start(file.name(), error));
    recorder.collect(blank_frame(8, 8));
    REQUIRE(recorder.stop(error));
    decode_error = {};
    REQUIRE(luil::decode_animated_image_bytes(file.bytes(), decode_error).width() == 8);
    REQUIRE(decode_error.empty());
}

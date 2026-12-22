// 어느 진입점으로 들어와도 `SkGraphics::Init()`이 Skia의 첫 사용보다 앞서는지 본다 (docs/skia-build.md).
//
// Skia 160은 전역 컨텍스트를 처음 만든 호출이 `Init()`일 때만 CPU에 맞는 SIMD 경로를 켠다. 순서가 어긋나도 오류나
// 경고가 없고 그림도 맞아서, 래스터 파이프라인이 한 번에 다루는 픽셀 수를 직접 읽어야 드러난다.
//  - **진입점마다 새 프로세스다.** 한 프로세스에서는 처음 부른 진입점만 뜻이 있다. 그래서 Catch2 실행 파일에 넣지 않고
//    이름을 인자로 받아 CTest가 하나씩 띄운다.
//  - 새 진입점을 더하면 아래 표와 tests/CMakeLists.txt의 이름 목록에 함께 더한다. `--list`가 표의 이름을 낸다.
//
// `--frame-time`은 CPU로 그린 한 frame의 시간을 잰다. `--frame-time-late`는 캐시 함수를 먼저 불러 `Init()`이 듣지 않는
// 상태를 만들고 같은 그림을 잰다. 두 값의 차이가 SIMD 경로의 몫이다.

#include "luil/luil.h"

#include "include/core/SkFont.h"
#include "include/core/SkGraphics.h"
#include "include/core/SkTypeface.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

// Skia 내부 헤더(src/core/SkOpts.h)의 전역이다. 패키지에 그 헤더가 없어 직접 선언한다.
// 고른 SIMD 경로를 밖에서 알 수 있는 값은 이 둘뿐이다.
namespace SkOpts {
    extern std::size_t raster_pipeline_lowp_stride;
    extern std::size_t raster_pipeline_highp_stride;
}

namespace {
    constexpr int skipped_exit_code { 77 };
    // AVX2 경로가 한 번에 다루는 픽셀 수(고정밀)다. SSE2 기본 경로는 4다.
    constexpr std::size_t wide_stride { 8 };

    // 1×1 GIF다.
    constexpr std::array<std::uint8_t, 43> tiny_gif {
        0x47, 0x49, 0x46, 0x38, 0x39, 0x61, 0x01, 0x00, 0x01, 0x00, 0x80, 0x00, 0x00, 0x00, 0x00,
        0x00, 0xFF, 0xFF, 0xFF, 0x21, 0xF9, 0x04, 0x01, 0x00, 0x00, 0x00, 0x00, 0x2C, 0x00, 0x00,
        0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00, 0x02, 0x02, 0x44, 0x01, 0x00, 0x3B,
    };

    [[nodiscard]] std::span<const std::uint8_t> bytes_of(const std::string_view text)
    {
        return { reinterpret_cast<const std::uint8_t*>(text.data()), text.size() };
    }

    [[nodiscard]] bool decode_image()
    {
        luil::image_decode_error error {};
        return luil::decode_image_bytes(tiny_gif, error).valid();
    }

    [[nodiscard]] bool decode_image_on_worker()
    {
        bool decoded { false };
        std::thread worker { [&decoded] { decoded = decode_image(); } };
        worker.join();
        return decoded;
    }

    [[nodiscard]] bool load_image()
    {
        const std::filesystem::path path { std::filesystem::temp_directory_path() / ("luil_skia_init_" + std::to_string(GetCurrentProcessId()) + ".gif") };
        {
            std::ofstream file { path, std::ios::binary };
            file.write(reinterpret_cast<const char*>(tiny_gif.data()), static_cast<std::streamsize>(tiny_gif.size()));
        }
        luil::image_decode_error error {};
        const bool loaded { luil::load_image_file(path.u8string(), error).valid() };
        std::error_code ignored {};
        std::filesystem::remove(path, ignored);
        return loaded;
    }

    [[nodiscard]] bool decode_svg()
    {
        luil::image_decode_error error {};
        return luil::decode_svg_bytes(bytes_of(R"(<svg xmlns="http://www.w3.org/2000/svg" width="8" height="8"><rect width="8" height="8" fill="red"/></svg>)"), error).valid();
    }

    [[nodiscard]] bool decode_lottie()
    {
        luil::image_decode_error error {};
        return luil::decode_lottie_bytes(bytes_of(R"({"v":"5.5.7","fr":30,"ip":0,"op":30,"w":8,"h":8,"nm":"a","ddd":0,"assets":[],"layers":[]})"), error).valid();
    }

    [[nodiscard]] bool make_rgba()
    {
        constexpr std::array<std::uint8_t, 4> pixel { 10, 20, 30, 128 };
        return luil::make_rgba_image(1, 1, pixel).valid();
    }

    [[nodiscard]] bool make_bgrx()
    {
        constexpr std::array<std::uint8_t, 4> pixel { 10, 20, 30, 0 };
        return luil::make_bgrx_image(1, 1, 4, pixel).valid();
    }

    [[nodiscard]] bool render_ink()
    {
        const luil::ink_layer layer { luil::ink_layer {}.with(luil::make_ink_stroke(1, { { 1.0f, 1.0f, 1.0f }, { 6.0f, 6.0f, 1.0f } }, {})) };
        return luil::render_ink_image(layer, { 8.0f, 8.0f }, 1.0f, {}).valid();
    }

    [[nodiscard]] bool list_fonts()
    {
        return luil::installed_font_families().empty() == false;
    }

    [[nodiscard]] bool load_font_file()
    {
        std::array<wchar_t, MAX_PATH> directory {};
        if (GetWindowsDirectoryW(directory.data(), static_cast<UINT>(directory.size())) == 0)
            return false;
        return luil::load_typeface_file(std::filesystem::path { directory.data() } / L"Fonts" / L"segoeui.ttf") != nullptr;
    }

    [[nodiscard]] bool load_codicons()
    {
        return luil::load_codicon_typeface() != nullptr;
    }

    [[nodiscard]] bool measure_default_text()
    {
        return luil::default_text_measurer()(u8"luil", 14.0f) > 0.0f;
    }

    // 글꼴을 앱이 직접 세운 길이다. 글꼴 등록부를 지나지 않는다.
    [[nodiscard]] bool measure_with_own_font()
    {
        return luil::measure_text(u8"luil", SkFont { nullptr, 14.0f }) >= 0.0f;
    }

    [[nodiscard]] bool lay_out_text()
    {
        return luil::make_text_layout({ .text = u8"luil", .font_size = 14.0f }).valid();
    }

    [[nodiscard]] bool split_graphemes()
    {
        return luil::text::grapheme_boundaries(u8"e\u0301a").empty() == false;
    }

    [[nodiscard]] bool render_empty_frame()
    {
        return luil::render_frame({}, { .width = 8, .height = 8 }).valid();
    }

    // 앱 host를 거치는 길이다. 창을 보이지 않은 채 한 frame을 CPU로 그리고 끝난다.
    [[nodiscard]] bool run_window()
    {
        const luil::win32::com_sta_scope com {};
        luil::win32::window_config config {};
        config.class_name = L"Luil.SkiaInitCheck";
        config.caption.title = u8"skia init check";
        config.smoke_test = true;
        config.renderer = luil::renderer_mode::cpu;
        return luil::win32::run_application_window(config, {}) == 0;
    }

    struct entry_point
    {
        std::string_view name {};
        bool (*run)() { nullptr };
    };

    constexpr std::array entry_points {
        entry_point { "decode_image", decode_image },
        entry_point { "decode_image_on_worker", decode_image_on_worker },
        entry_point { "load_image", load_image },
        entry_point { "decode_svg", decode_svg },
        entry_point { "decode_lottie", decode_lottie },
        entry_point { "make_rgba", make_rgba },
        entry_point { "make_bgrx", make_bgrx },
        entry_point { "render_ink", render_ink },
        entry_point { "list_fonts", list_fonts },
        entry_point { "load_font_file", load_font_file },
        entry_point { "load_codicons", load_codicons },
        entry_point { "measure_default_text", measure_default_text },
        entry_point { "measure_with_own_font", measure_with_own_font },
        entry_point { "lay_out_text", lay_out_text },
        entry_point { "split_graphemes", split_graphemes },
        entry_point { "render_frame", render_empty_frame },
        entry_point { "run_window", run_window },
    };

    [[nodiscard]] int check_entry_point(const entry_point& entry)
    {
        // 전역 변수만 읽으므로 이 확인은 Skia를 건드리지 않는다.
        if (IsProcessorFeaturePresent(PF_AVX2_INSTRUCTIONS_AVAILABLE) == FALSE || SkOpts::raster_pipeline_highp_stride >= wide_stride)
        {
            std::puts("skipped: this CPU or Skia build has no separate AVX2 path");
            return skipped_exit_code;
        }
        if (entry.run() == false)
        {
            std::printf("%.*s: the entry point itself failed\n", static_cast<int>(entry.name.size()), entry.name.data());
            return 1;
        }
        std::printf("%.*s: stride %zu/%zu\n", static_cast<int>(entry.name.size()), entry.name.data(), SkOpts::raster_pipeline_highp_stride, SkOpts::raster_pipeline_lowp_stride);
        return SkOpts::raster_pipeline_highp_stride >= wide_stride ? 0 : 1;
    }

    // 사진 같은 그림이다. 이웃 픽셀이 모두 달라야 표본 추출이 실제 일을 한다.
    [[nodiscard]] luil::ui_image make_photo(const int width, const int height)
    {
        std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4);
        for (int y { 0 }; y < height; ++y)
        {
            for (int x { 0 }; x < width; ++x)
            {
                const std::size_t at { (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) * 4 };
                pixels[at] = static_cast<std::uint8_t>((x * 7 + y * 3) & 0xFF);
                pixels[at + 1] = static_cast<std::uint8_t>((x ^ y) & 0xFF);
                pixels[at + 2] = static_cast<std::uint8_t>((x * y) & 0xFF);
                pixels[at + 3] = static_cast<std::uint8_t>(160 + ((x + y) & 0x3F));
            }
        }
        return luil::make_rgba_image(width, height, pixels);
    }

    // 왼쪽은 글 서른 줄, 오른쪽은 줄여 그리는 반투명 사진 둘이다.
    [[nodiscard]] luil::ui_frame make_measured_frame(const int width, const int height, const float scale)
    {
        const auto id = [](const std::u8string& key) { return luil::ui_element_id { luil::application_element_kind(0), key }; };
        auto lines { std::make_unique<luil::stack_element>(id(u8"lines"), luil::stack_config { .spacing = 2.0f }) };
        for (int line { 0 }; line < 30; ++line)
        {
            const std::string number { std::to_string(line) };
            const std::u8string key { number.begin(), number.end() };
            lines->add(std::make_unique<luil::label_element>(id(u8"line" + key), luil::label_config { .text = u8"한 frame의 시간을 재는 글이다 — the quick brown fox " + key, .font_size = 14.0f }), 24.0f);
        }
        auto pictures { std::make_unique<luil::stack_element>(id(u8"pictures"), luil::stack_config { .spacing = 8.0f }) };
        const luil::ui_image photo { make_photo(1600, 1200) };
        pictures->add_flexible(std::make_unique<luil::image_element>(id(u8"photo1"), luil::image_config { .image = photo }));
        pictures->add_flexible(std::make_unique<luil::image_element>(id(u8"photo2"), luil::image_config { .image = photo }));
        auto root { std::make_unique<luil::stack_element>(id(u8"root"), luil::stack_config { .direction = luil::stack_direction::row, .spacing = 8.0f }) };
        root->add_flexible(std::move(lines));
        root->add_flexible(std::move(pictures));

        luil::ui_frame frame {};
        frame.tree = std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height) }, scale));
        return frame;
    }

    [[nodiscard]] int measure_frame_time(const bool late)
    {
        // 전역 컨텍스트를 `Init()` 없이 먼저 만든다. Skia 160에서는 이 뒤의 `Init()`이 아무 일도 하지 않는다.
        if (late)
            static_cast<void>(SkGraphics::GetFontCacheUsed());

        constexpr int width { 1920 };
        constexpr int height { 1080 };
        const luil::scoped_registry_font_fallback fallback {};
        const luil::ui_frame frame { make_measured_frame(width, height, 1.5f) };
        const luil::render_options options { .width = width, .height = height, .scale = 1.5f };

        // 처음 몇 장은 글리프와 글꼴 cache를 채우는 값이라 뺀다.
        for (int warm { 0 }; warm < 10; ++warm)
        {
            if (luil::render_frame(frame, options).valid() == false)
                return 1;
        }
        std::vector<double> samples {};
        for (int index { 0 }; index < 200; ++index)
        {
            const auto begin { std::chrono::steady_clock::now() };
            const luil::ui_image image { luil::render_frame(frame, options) };
            samples.push_back(std::chrono::duration<double, std::milli> { std::chrono::steady_clock::now() - begin }.count());
        }
        std::ranges::sort(samples);
        std::printf("stride %zu/%zu, %dx%d, %zu frames: median %.3f ms, p95 %.3f ms, min %.3f ms\n"
            , SkOpts::raster_pipeline_highp_stride, SkOpts::raster_pipeline_lowp_stride, width, height, samples.size()
            , samples[samples.size() / 2], samples[samples.size() * 95 / 100], samples.front()
        );
        return 0;
    }
}

int main(const int argument_count, const char* const* const arguments)
{
    const std::string_view name { argument_count > 1 ? arguments[1] : "" };
    if (name == "--frame-time" || name == "--frame-time-late")
        return measure_frame_time(name == "--frame-time-late");
    if (name == "--list")
    {
        for (const entry_point& entry : entry_points)
            std::printf("%.*s\n", static_cast<int>(entry.name.size()), entry.name.data());
        return 0;
    }
    const auto found { std::ranges::find(entry_points, name, &entry_point::name) };
    if (found == entry_points.end())
    {
        std::puts("usage: luil_skia_init_check <entry point>|--list|--frame-time|--frame-time-late");
        return 2;
    }
    return check_entry_point(*found);
}

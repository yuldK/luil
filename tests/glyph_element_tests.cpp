#include "luil/ui/glyph_element.h"

#include "luil/generated/codicons.h"
#include "luil/theme/ui_style.h"
#include "luil/ui/draw_primitives.h"
#include "luil/ui/font_scale.h"
#include "luil/ui/spinner_element.h"
#include "luil/ui/tab_bar_element.h"
#include "luil/ui/toast_element.h"
#include "luil/ui/ui_tree.h"
#include "win32/embedded_assets.h"
#include "win32/resource_ids.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkPaint.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <utility>
#include <vector>

namespace {
    constexpr luil::rect_f slot { 24.0f, 24.0f, 48.0f, 48.0f };
    constexpr auto ink { luil::make_ui_color(230, 100, 40) };

    [[nodiscard]] SkBitmap render(const luil::glyph_config& config, SkTypeface* const builtin = nullptr, const float scale = 1.0f)
    {
        SkBitmap bitmap {};
        bitmap.allocN32Pixels(96, 96);
        SkCanvas canvas { bitmap };
        canvas.clear(SK_ColorTRANSPARENT);
        auto palette { luil::color_palette_for(luil::color_theme::dark) };
        palette.primary_foreground = ink;
        luil::draw_context context { .canvas = canvas, .codicon_typeface = builtin, .palette = palette, .scale = scale };
        const int saved { canvas.getSaveCount() };
        luil::glyph_element element { {}, config };
        element.arrange({ .slot = slot, .scale = scale });
        element.draw(context, {});
        REQUIRE(canvas.getSaveCount() == saved);
        return bitmap;
    }

    [[nodiscard]] int ink_count(const SkBitmap& bitmap)
    {
        int count { 0 };
        for (int y = 0; y < bitmap.height(); ++y)
        {
            for (int x = 0; x < bitmap.width(); ++x)
            {
                if (bitmap.getColor(x, y) != SK_ColorTRANSPARENT)
                    ++count;
            }
        }
        return count;
    }
}

TEST_CASE("Public font loaders own bytes and read Unicode file paths", "[fonts][glyph]")
{
    const auto resource { luil::win32::find_embedded_resource(IDR_CODICONS_FONT) };
    REQUIRE(resource.data != nullptr);
    const auto* begin { static_cast<const std::uint8_t*>(resource.data) };
    std::vector<std::uint8_t> bytes { begin, begin + resource.size };
    const auto font { luil::load_typeface_bytes(bytes) };
    REQUIRE(font != nullptr);
    std::fill(bytes.begin(), bytes.end(), std::uint8_t { 0 });
    REQUIRE(font->unicharToGlyph(luil::codicons::icon_add) != 0);

    struct temporary_font
    {
        std::filesystem::path path;
        ~temporary_font()
        {
            std::error_code error {};
            std::filesystem::remove(path, error);
        }
    } file { std::filesystem::temp_directory_path() / (L"luil-글꼴-" + std::to_wstring(std::chrono::steady_clock::now().time_since_epoch().count()) + L".ttf") };
    {
        std::ofstream output { file.path, std::ios::binary };
        output.write(static_cast<const char*>(resource.data), static_cast<std::streamsize>(resource.size));
        REQUIRE(output.good());
    }
    const auto from_file { luil::load_typeface_file(file.path) };
    REQUIRE(from_file != nullptr);
    REQUIRE(std::filesystem::remove(file.path));
    REQUIRE(from_file->unicharToGlyph(luil::codicons::icon_add) != 0);
    REQUIRE(luil::load_typeface_file(file.path) == nullptr);
    REQUIRE(luil::load_typeface_file(std::filesystem::temp_directory_path()) == nullptr);
    REQUIRE(luil::load_typeface_bytes({}) == nullptr);
    REQUIRE(luil::load_typeface_bytes(bytes) == nullptr);
    REQUIRE(luil::load_typeface_bytes({ begin, resource.size }, -1) == nullptr);
    REQUIRE(luil::load_typeface_bytes({ begin, resource.size }, 999) == nullptr);
}

TEST_CASE("Glyph elements use Codicons by default and retain a custom font", "[ui][fonts][glyph]")
{
    auto font { luil::load_codicon_typeface() };
    REQUIRE(font != nullptr);
    const luil::glyph_config builtin { .glyph = luil::codicons::icon_add, .font_size = 24.0f };
    const SkBitmap expected { render(builtin, font.get()) };
    REQUIRE(ink_count(expected) > 0);
    int left { 96 };
    int right { 0 };
    int top { 96 };
    int bottom { 0 };
    for (int y = 0; y < expected.height(); ++y)
    {
        for (int x = 0; x < expected.width(); ++x)
        {
            if (expected.getColor(x, y) == SK_ColorTRANSPARENT)
                continue;
            left = std::min(left, x);
            right = std::max(right, x);
            top = std::min(top, y);
            bottom = std::max(bottom, y);
        }
    }
    REQUIRE(left + right >= 94);
    REQUIRE(left + right <= 96);
    REQUIRE(top + bottom >= 94);
    REQUIRE(top + bottom <= 96);
    luil::glyph_config custom { builtin };
    custom.typeface = font;
    font.reset();
    const SkBitmap actual { render(custom) };
    for (int y = 0; y < actual.height(); ++y)
    {
        for (int x = 0; x < actual.width(); ++x)
            REQUIRE(actual.getColor(x, y) == expected.getColor(x, y));
    }
    REQUIRE(ink_count(render(custom, nullptr, 1.5f)) > ink_count(actual));
    REQUIRE(ink_count(render(custom, nullptr, 2.0f)) > ink_count(render(custom, nullptr, 1.5f)));
    REQUIRE(ink_count(render(builtin)) == 0);

    // 같은 폰트를 일반 텍스트 API에서도 그대로 사용할 수 있다.
    const SkFont text_font { custom.typeface, 24.0f };
    REQUIRE(luil::measure_text(u8"\uEA60", text_font) > 0.0f);
}

TEST_CASE("The loading arc stays on one circle as the spinner turns", "[ui][glyph][spinner]")
{
    const auto face { luil::load_codicon_typeface() };
    REQUIRE(face != nullptr);
    const auto palette { luil::color_palette_for(luil::color_theme::dark) };
    constexpr luil::rect_f box { 2.25f, 3.5f, 36.0f, 32.0f };
    SkBitmap bitmap {};
    bitmap.allocN32Pixels(40, 40);
    SkCanvas canvas { bitmap };

    for (const auto& [size, scale] : { std::pair { 11.0f, 1.25f }, std::pair { 16.0f, 1.0f }, std::pair { 16.0f, 1.5f } })
    {
        luil::spinner_element spinner { {}, { .size = size } };
        spinner.arrange({ .slot = box, .scale = scale });
        const float unit { size * scale / 16.0f };
        for (int step = 0; step < 8; ++step)
        {
            CAPTURE(size, scale, step);
            canvas.clear(SK_ColorTRANSPARENT);
            const auto now { std::chrono::steady_clock::time_point {} + luil::spinner_period * step / 8 };
            luil::draw_context context { .canvas = canvas, .codicon_typeface = face.get(), .palette = palette, .scale = scale, .now = now };
            spinner.draw(context, {});

            // 반원은 돌면서 잉크의 무게중심이 바뀌므로 칸 가운데에서 획까지의 거리를 잰다.
            float inner { size * scale };
            float outer {};
            float vertical_sum {};
            for (int y = 0; y < bitmap.height(); ++y)
            {
                for (int x = 0; x < bitmap.width(); ++x)
                {
                    if (SkColorGetA(bitmap.getColor(x, y)) < 128)
                        continue;
                    const float dx { static_cast<float>(x) + 0.5f - (box.x + box.width / 2.0f) };
                    const float dy { static_cast<float>(y) + 0.5f - (box.y + box.height / 2.0f) };
                    const float radius { std::hypot(dx, dy) };
                    inner = std::min(inner, radius);
                    outer = std::max(outer, radius);
                    vertical_sum += dy;
                }
            }
            // Codicon의 16칸 중 5~6칸에 든 획에 래스터 오차를 반 픽셀 허용한다.
            REQUIRE(inner <= outer);
            REQUIRE(inner >= 5.0f * unit - 0.5f);
            REQUIRE(outer <= 6.0f * unit + 0.5f);
            if (step == 0)
                REQUIRE(vertical_sum < 0.0f);
            if (step == 4)
                REQUIRE(vertical_sum > 0.0f);
        }
    }
}

TEST_CASE("A preview paints a spinning badge as a stationary Codicon", "[ui][tab][preview][glyph]")
{
    const auto font { luil::load_codicon_typeface() };
    REQUIRE(font != nullptr);
    const auto palette { luil::color_palette_for(luil::color_theme::dark) };
    const auto render_tab = [&](const bool animated, const bool reduced, const int milliseconds) {
        luil::tab_bar_config config {};
        config.owner = u8"tabs";
        config.items.push_back({ .key = u8"one", .badge = luil::tab_badge { .glyph = luil::codicons::icon_arrow_right, .spinning = true } });
        config.preview = luil::tab_bar_preview { .animated = animated };
        const auto tree { luil::make_arranged_tree(std::make_unique<luil::tab_bar_element>(std::move(config)), { 0, 0, 300, 60 }, 1) };
        SkBitmap bitmap {};
        bitmap.allocN32Pixels(300, 60);
        SkCanvas canvas { bitmap };
        canvas.clear(SK_ColorTRANSPARENT);
        const auto now { std::chrono::steady_clock::time_point {} + std::chrono::milliseconds { milliseconds } };
        luil::draw_context context { .canvas = canvas, .codicon_typeface = font.get(), .palette = palette, .now = now, .reduce_motion = reduced };
        tree.draw(context, {});
        return bitmap;
    };
    const SkBitmap still { render_tab(false, false, 0) };
    const auto equals_still { [&](const SkBitmap& image) { return std::memcmp(still.getPixels(), image.getPixels(), still.computeByteSize()) == 0; } };
    REQUIRE(equals_still(render_tab(false, false, 177)));
    REQUIRE(equals_still(render_tab(true, true, 177)));
    REQUIRE_FALSE(equals_still(render_tab(true, false, 177)));
}

TEST_CASE("The close glyph of a toast stays inside its button in every shape and text size", "[ui][glyph][toast][font-scale][raster]")
{
    struct system_font_reset
    {
        ~system_font_reset()
        {
            static_cast<void>(luil::set_system_font_sizes({}));
        }
    } const reset {};
    const auto font { luil::load_codicon_typeface() };
    REQUIRE(font != nullptr);
    std::vector<luil::ui_metrics> shapes {};
    for (const luil::style_preset_info& shape : luil::shape_styles())
    {
        const auto style { luil::style_preset(u8"default", shape.id) };
        REQUIRE(style != nullptr);
        shapes.push_back(style->metrics);
    }
    REQUIRE_FALSE(shapes.empty());
    // 프리셋 폴더를 비우거나 바꾼 구성에서는 기본 모양 하나만 있을 수 있다. 저장소의 프리셋으로 지은 구성에서는 모양이 빠진 것을 잡는다.
    if constexpr (LUIL_TESTS_REPOSITORY_PRESETS != 0)
        REQUIRE(shapes.size() > 1);

    // 내장 모양이 플랫폼에 따라 고르는 두 크기를 어느 플랫폼에서나 본다.
    shapes.push_back(shapes.front());
    shapes.back().controls = luil::desktop_control_sizes();
    shapes.push_back(shapes.front());
    shapes.back().controls = luil::touch_control_sizes(44.0f);

    const auto palette { luil::color_palette_for(luil::color_theme::dark) };
    for (const float ratio : { 1.0f, 1.5f, 2.0f, 2.25f })
    {
        std::vector<float> sizes {};
        for (int size { 0 }; size <= 64; ++size)
            sizes.push_back(static_cast<float>(size) * ratio);
        REQUIRE(luil::set_system_font_sizes(std::move(sizes)));
        for (std::size_t index { 0 }; index < shapes.size(); ++index)
            for (const float scale : { 1.0f, 1.5f, 2.0f })
            {
                luil::toast_config config { .id = u8"saved", .text = u8"saved" };
                config.dismiss = [](const luil::ui_action_context&) -> std::vector<luil::input_action> { return {}; };
                const float height { luil::toast_element::height_for(config, { .scale = scale, .metrics = &shapes[index] }, 320.0f) };
                luil::toast_element toast { config };
                toast.arrange({ .slot = { 0.0f, 0.0f, 320.0f * scale, height * scale }, .scale = scale, .metrics = &shapes[index] });
                REQUIRE(toast.children().size() == 1);
                const luil::ui_element& close { *toast.children().front() };

                SkBitmap bitmap {};
                bitmap.allocN32Pixels(static_cast<int>(std::ceil(320.0f * scale)), static_cast<int>(std::ceil(height * scale)));
                SkCanvas canvas { bitmap };
                canvas.clear(SK_ColorTRANSPARENT);
                luil::draw_context context { .canvas = canvas, .codicon_typeface = font.get(), .palette = palette, .scale = scale };
                close.draw(context, {});
                int left { bitmap.width() };
                int right { 0 };
                for (int y { 0 }; y < bitmap.height(); ++y)
                    for (int x { 0 }; x < bitmap.width(); ++x)
                        if (bitmap.getColor(x, y) != SK_ColorTRANSPARENT)
                        {
                            left = std::min(left, x);
                            right = std::max(right, x + 1);
                        }
                CAPTURE(ratio, index, scale, left, right, close.bounds().x, close.bounds().width);
                REQUIRE(left < right);
                CHECK(static_cast<float>(left) >= close.bounds().x);
                CHECK(static_cast<float>(right) <= close.bounds().x + close.bounds().width);
            }
    }
}

TEST_CASE("Glyph drawing clips to its slot and applies the chosen color", "[ui][glyph]")
{
    const auto font { luil::load_codicon_typeface() };
    REQUIRE(font != nullptr);
    constexpr auto custom_color { luil::make_ui_color(40, 100, 230) };
    const SkBitmap bitmap { render({ .glyph = luil::codicons::icon_add, .font_size = 160.0f, .typeface = font, .color = custom_color }) };
    REQUIRE(ink_count(bitmap) > 0);
    bool solid_pixel { false };
    for (int y = 0; y < bitmap.height(); ++y)
    {
        for (int x = 0; x < bitmap.width(); ++x)
        {
            const auto color { bitmap.getColor(x, y) };
            if (x < 24 || y < 24 || x >= 72 || y >= 72)
                REQUIRE(color == SK_ColorTRANSPARENT);
            if (color == custom_color)
                solid_pixel = true;
        }
    }
    REQUIRE(solid_pixel);
}

TEST_CASE("Missing and invalid glyphs are blank and descriptions are accessible", "[ui][glyph]")
{
    const auto font { luil::load_codicon_typeface() };
    REQUIRE(font != nullptr);
    for (const char32_t codepoint : std::array { U'\0', U'한', char32_t { 0xD800 }, char32_t { 0x110000 } })
        REQUIRE(ink_count(render({ .glyph = codepoint, .typeface = font })) == 0);
    for (const float size : std::array { 0.0f, -1.0f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN() })
        REQUIRE(ink_count(render({ .glyph = luil::codicons::icon_add, .font_size = size, .typeface = font })) == 0);
    const luil::glyph_element decorative { {}, { .glyph = luil::codicons::icon_add } };
    REQUIRE(decorative.accessibility().role == luil::access_role::none);
    const luil::glyph_element described { {}, { .glyph = luil::codicons::icon_add, .description = u8"추가" } };
    REQUIRE(described.accessibility().role == luil::access_role::image);
    REQUIRE(described.accessibility().name == u8"추가");
}

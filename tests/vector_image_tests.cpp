#include "luil/ui/image_decode.h"

#include "luil/theme/ui_theme.h"
#include "luil/ui/image_element.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_tree.h"
#include "raster_probe.h"
#include "sample_image_bytes.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// SVG·Lottie 진입점이다 (docs/vector-image-design.md).
//
// 켠 구성은 실제 Skia 모듈로 읽어 그린 픽셀을 보고, 끈 구성은 "지원 안 함"으로 답하는지를 본다.
// 재생 시각·칸 맞추기는 장면을 무엇이 그리든 같은 계약이라 `image_animation_tests`가 Skottie
// 없이 잠그고, 여기는 **파일이 그 값이 되는가**만 본다.
namespace {
    using namespace std::chrono_literals;

    [[nodiscard]] std::span<const std::uint8_t> bytes_of(const std::string_view text) noexcept
    {
        return { reinterpret_cast<const std::uint8_t*>(text.data()), text.size() };
    }

    // 왼쪽 절반이 빨강, 오른쪽 절반이 파랑인 SVG다. 크기는 `viewBox`만 적었다 — 아이콘 SVG의
    // 흔한 모양이고, 고유 크기를 `viewBox`에서 채우는 갈래를 함께 본다.
    constexpr std::string_view split_svg {
        R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 2 2">)"
        R"(<rect width="1" height="2" fill="#ff0000"/>)"
        R"(<rect x="1" width="1" height="2" fill="#0000ff"/>)"
        R"(</svg>)",
    };

    // 1초짜리, 초당 10장, 4×4 Lottie다. 앞 절반(0–5장)은 빨강, 뒤 절반(5–10장)은 초록인
    // 단색 레이어 둘이 차례로 선다.
    constexpr std::string_view half_and_half_lottie {
        R"({"v":"5.7.0","fr":10,"ip":0,"op":10,"w":4,"h":4,"layers":[)"
        R"({"ty":1,"ind":1,"sc":"#ff0000","sw":4,"sh":4,"ip":0,"op":5,"st":0,)"
        R"("ks":{"o":{"a":0,"k":100},"p":{"a":0,"k":[0,0,0]},"a":{"a":0,"k":[0,0,0]},"s":{"a":0,"k":[100,100,100]},"r":{"a":0,"k":0}}},)"
        R"({"ty":1,"ind":2,"sc":"#00ff00","sw":4,"sh":4,"ip":5,"op":10,"st":0,)"
        R"("ks":{"o":{"a":0,"k":100},"p":{"a":0,"k":[0,0,0]},"a":{"a":0,"k":[0,0,0]},"s":{"a":0,"k":[100,100,100]},"r":{"a":0,"k":0}}})"
        R"(]})",
    };

#if LUIL_TESTS_SVG || LUIL_TESTS_LOTTIE
    // 아래 helper에는 한쪽 기능만 켠 구성에서 쓰이지 않는 것이 있다.
    [[maybe_unused]] [[nodiscard]] std::string base64_of(const std::span<const std::uint8_t> bytes)
    {
        constexpr std::string_view alphabet { "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/" };
        std::string text {};
        for (std::size_t index { 0 }; index < bytes.size(); index += 3)
        {
            const std::uint32_t first { bytes[index] };
            const std::uint32_t second { index + 1 < bytes.size() ? bytes[index + 1] : 0u };
            const std::uint32_t third { index + 2 < bytes.size() ? bytes[index + 2] : 0u };
            const std::uint32_t word { (first << 16) | (second << 8) | third };
            text.push_back(alphabet[(word >> 18) & 63u]);
            text.push_back(alphabet[(word >> 12) & 63u]);
            text.push_back(index + 1 < bytes.size() ? alphabet[(word >> 6) & 63u] : '=');
            text.push_back(index + 2 < bytes.size() ? alphabet[word & 63u] : '=');
        }
        return text;
    }

    [[maybe_unused]] [[nodiscard]] std::string png_uri(const std::span<const std::uint8_t> png)
    {
        return "data:image/png;base64," + base64_of(png);
    }

    void append_big_endian(std::vector<std::uint8_t>& bytes, const std::uint32_t value)
    {
        for (int shift { 24 }; shift >= 0; shift -= 8)
            bytes.push_back(static_cast<std::uint8_t>(value >> shift));
    }

    void append_png_chunk(std::vector<std::uint8_t>& png, const std::string_view type, const std::span<const std::uint8_t> body)
    {
        std::vector<std::uint8_t> checked { type.begin(), type.end() };
        checked.insert(checked.end(), body.begin(), body.end());
        std::uint32_t crc { 0xFFFFFFFFu };
        for (const std::uint8_t byte : checked)
        {
            crc ^= byte;
            for (int bit { 0 }; bit < 8; ++bit)
                crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
        append_big_endian(png, static_cast<std::uint32_t>(body.size()));
        png.insert(png.end(), checked.begin(), checked.end());
        append_big_endian(png, crc ^ 0xFFFFFFFFu);
    }

    // 머리만 온전한 png다. 크기는 적힌 대로이고 픽셀은 없다 — 상한이 펴기 전에 머리에서 거절하는지를
    // 큰 그림을 만들지 않고 본다.
    [[maybe_unused]] [[nodiscard]] std::vector<std::uint8_t> png_header_claiming(const std::uint32_t width, const std::uint32_t height)
    {
        std::vector<std::uint8_t> png { 0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A };
        std::vector<std::uint8_t> header {};
        append_big_endian(header, width);
        append_big_endian(header, height);
        header.insert(header.end(), { 8, 6, 0, 0, 0 });
        append_png_chunk(png, "IHDR", header);
        constexpr std::array<std::uint8_t, 8> empty_stream { 0x78, 0x9C, 0x03, 0x00, 0x00, 0x00, 0x00, 0x01 };
        append_png_chunk(png, "IDAT", empty_stream);
        append_png_chunk(png, "IEND", {});
        return png;
    }

    [[maybe_unused]] [[nodiscard]] std::string svg_with(const std::string_view content)
    {
        std::string text { R"(<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink" width="4" height="4">)" };
        text += content;
        text += "</svg>";
        return text;
    }

    [[maybe_unused]] [[nodiscard]] std::string svg_image(const std::string_view uri)
    {
        std::string text { R"(<image width="4" height="4" preserveAspectRatio="none" xlink:href=")" };
        text += uri;
        text += R"("/>)";
        return text;
    }

    // 이미지 레이어 하나가 `data:` 그림을 그리는 4×4 Lottie다.
    [[maybe_unused]] [[nodiscard]] std::string lottie_with_image(const std::string_view uri)
    {
        std::string text { R"({"v":"5.7.0","fr":10,"ip":0,"op":10,"w":4,"h":4,"assets":[{"id":"picture","w":4,"h":4,"u":"","e":1,"p":")" };
        text += uri;
        text += R"("}],"layers":[{"ty":2,"ind":1,"refId":"picture","ip":0,"op":10,"st":0,"ks":{}}]})";
        return text;
    }

    // 접힘 갈고리다. `after`번까지는 거짓이고 그다음부터 참이다. 물은 횟수를 `asked`에 센다.
    [[maybe_unused]] [[nodiscard]] std::function<bool()> cancel_after(const std::shared_ptr<int>& asked, const int after)
    {
        return [asked, after] { return ++*asked > after; };
    }

    [[maybe_unused]] constexpr luil::ui_color colour_red { 0xFFFF0000 };
    [[maybe_unused]] constexpr luil::ui_color colour_green { 0xFF00FF00 };
    [[maybe_unused]] constexpr luil::ui_color colour_blue { 0xFF0000FF };

    // 이미지 하나가 tree의 root다 (image_decode_tests와 같은 그리기).
    [[nodiscard]] luil::testing::raster_frame draw_config(const luil::image_config& config, const int size, const std::chrono::steady_clock::time_point now = {})
    {
        const luil::ui_color_palette palette { luil::color_palette_for(luil::color_theme::dark) };
        auto picture { std::make_unique<luil::image_element>(luil::ui_element_id { luil::ui_element_kind::root }, config) };
        picture->arrange({ { 0.0f, 0.0f, static_cast<float>(size), static_cast<float>(size) }, 1.0f });
        const luil::ui_tree tree { std::move(picture) };
        luil::testing::raster_frame frame { size, size, palette, 1.0f };
        frame.draw(tree, luil::interaction_snapshot {}, now);
        return frame;
    }
#endif
}

#if LUIL_TESTS_SVG
TEST_CASE("An svg decodes into a vector image drawn sharply at any size", "[ui][image][svg][raster]")
{
    luil::image_decode_error error {};
    const luil::ui_image image { luil::decode_svg_bytes(bytes_of(split_svg), error) };
    REQUIRE(image.valid());
    REQUIRE(error.empty());
    // `viewBox`의 크기다.
    REQUIRE(image.width() == 2);
    REQUIRE(image.height() == 2);

    // 2×2 그림을 32×32 칸에 채운다. 벡터라 경계(x = 16)가 섞이지 않는다.
    luil::image_config config {};
    config.image = image;
    config.fit = luil::image_fit::fill;
    const luil::testing::raster_frame frame { draw_config(config, 32) };
    REQUIRE(frame.count_color({ 0.0f, 0.0f, 16.0f, 32.0f }, colour_red) == 16 * 32);
    REQUIRE(frame.count_color({ 16.0f, 0.0f, 16.0f, 32.0f }, colour_blue) == 16 * 32);
}

#if LUIL_TESTS_AVIF
TEST_CASE("An svg decodes an embedded avif before any raster decode", "[ui][image][svg][avif][raster]")
{
    // image_decode_tests의 빨간 4×4 AVIF다. SVG만 읽는 앱도 선택 디코더를 먼저 등록해야 한다.
    constexpr std::string_view embedded {
        R"(<svg xmlns="http://www.w3.org/2000/svg" xmlns:xlink="http://www.w3.org/1999/xlink" width="4" height="4"><image width="4" height="4" xlink:href="data:image/avif;base64,)"
        "AAAAIGZ0eXBhdmlmAAAAAGF2aWZtaWYxbWlhZk1BMUEAAADrbWV0YQAAAAAAAAAhaGRscgAAAAAAAAAAcGljdAAAAAAAAAAAAAAAAAAAAAAOcGl0bQAAAAAAAQAAAB5pbG9jAAAAAEQAAAEAAQAAAAEAAAETAAAAIAAAAChpaW5mAAAAAAABAAAAGmluZm"
        "UCAAAAAAEAAGF2MDFDb2xvcgAAAABqaXBycAAAAEtpcGNvAAAAFGlzcGUAAAAAAAAABAAAAAQAAAAQcGl4aQAAAAADCAgIAAAADGF2MUOBIAAAAAAAE2NvbHJuY2x4AAEADQAGgAAAABdpcG1hAAAAAAAAAAEAAQQBAoMEAAAAKG1kYXQSAAoIOAR9hAQ0"
        "GkAyEhAAAAAP+kBFObHqTAw0p7NlCw=="
        R"("/></svg>)",
    };
    luil::image_decode_error error {};
    luil::image_config config {};
    config.image = luil::decode_svg_bytes(bytes_of(embedded), error);
    REQUIRE(config.image.valid());
    const auto frame { draw_config(config, 4) };
    const auto pixel { static_cast<std::uint32_t>(frame.pixel_at(2, 2)) };
    REQUIRE(((pixel >> 16) & 0xFFu) > 180u);
    REQUIRE(((pixel >> 8) & 0xFFu) < 90u);
    REQUIRE((pixel & 0xFFu) < 90u);
}
#endif

TEST_CASE("An svg takes its size from width and height before the viewBox", "[ui][image][svg]")
{
    luil::image_decode_error error {};
    constexpr std::string_view sized { R"(<svg xmlns="http://www.w3.org/2000/svg" width="40" height="20" viewBox="0 0 2 1"><rect width="2" height="1" fill="#00ff00"/></svg>)" };
    const luil::ui_image image { luil::decode_svg_bytes(bytes_of(sized), error) };
    REQUIRE(image.valid());
    REQUIRE(image.width() == 40);
    REQUIRE(image.height() == 20);

    // 한 변만 적으면 다른 변은 `viewBox`의 비율이다.
    constexpr std::string_view half_sized { R"(<svg xmlns="http://www.w3.org/2000/svg" width="30" viewBox="0 0 3 1"><rect width="3" height="1"/></svg>)" };
    const luil::ui_image derived { luil::decode_svg_bytes(bytes_of(half_sized), error) };
    REQUIRE(derived.valid());
    REQUIRE(derived.width() == 30);
    REQUIRE(derived.height() == 10);

    // 상한은 그 크기를 비율대로 줄인다 (그림 자신의 좌표계가 줄어든다).
    const luil::ui_image limited { luil::decode_svg_bytes(bytes_of(sized), { .max_width = 10 }, error) };
    REQUIRE(limited.valid());
    REQUIRE(limited.width() == 10);
    REQUIRE(limited.height() == 5);
}

TEST_CASE("An svg without a size or that is not svg fails by name", "[ui][image][svg]")
{
    luil::image_decode_error error {};
    constexpr std::string_view sizeless { R"(<svg xmlns="http://www.w3.org/2000/svg"><rect width="1" height="1"/></svg>)" };
    REQUIRE(luil::decode_svg_bytes(bytes_of(sizeless), error).valid() == false);
    REQUIRE(error.kind == luil::image_decode_error_kind::no_pixels);

    error = {};
    REQUIRE(luil::decode_svg_bytes(bytes_of("this is not xml"), error).valid() == false);
    REQUIRE(error.kind == luil::image_decode_error_kind::unsupported_format);

    // 접힌 디코딩은 빈 값과 `cancelled`다 (래스터 진입점과 같은 규칙이다).
    error = {};
    const luil::image_decode_options cancelled { .cancelled = [] { return true; } };
    REQUIRE(luil::decode_svg_bytes(bytes_of(split_svg), cancelled, error).valid() == false);
    REQUIRE(error.kind == luil::image_decode_error_kind::cancelled);
}
TEST_CASE("A picture embedded in an svg obeys the source pixel limit", "[ui][image][svg][raster]")
{
    // 64×32 단색 빨강 png다 (2048 픽셀).
    const std::string text { svg_with(svg_image(png_uri(luil::testing::sample_solid_png))) };
    luil::image_decode_error error {};
    REQUIRE(luil::decode_svg_bytes(bytes_of(text), { .max_source_pixels = 2047 }, error).valid() == false);
    REQUIRE(error.kind == luil::image_decode_error_kind::too_many_pixels);

    error = {};
    luil::image_config config {};
    config.image = luil::decode_svg_bytes(bytes_of(text), { .max_source_pixels = 2048 }, error);
    config.fit = luil::image_fit::fill;
    REQUIRE(config.image.valid());
    REQUIRE(error.empty());
    REQUIRE(draw_config(config, 16).count_color({ 0.0f, 0.0f, 16.0f, 16.0f }, colour_red) == 16 * 16);

    // 기본 상한(64 M)은 머리에 적힌 크기로 건다. `<use>`로 불러도 같다.
    const std::string huge { svg_with("<defs>" + svg_image(png_uri(png_header_claiming(30000, 30000))).insert(6, R"( id="p")") + R"(</defs><use xlink:href="#p"/>)") };
    error = {};
    REQUIRE(luil::decode_svg_bytes(bytes_of(huge), error).valid() == false);
    REQUIRE(error.kind == luil::image_decode_error_kind::too_many_pixels);
}

TEST_CASE("Pictures embedded in one svg share the limit, and a repeated one counts once", "[ui][image][svg]")
{
    // 2048 픽셀과 4 픽셀이다.
    const std::string solid { svg_image(png_uri(luil::testing::sample_solid_png)) };
    const std::string both { svg_with(solid + svg_image(png_uri(luil::testing::sample_quadrant_png))) };
    luil::image_decode_error error {};
    REQUIRE(luil::decode_svg_bytes(bytes_of(both), { .max_source_pixels = 2051 }, error).valid() == false);
    REQUIRE(error.kind == luil::image_decode_error_kind::too_many_pixels);
    error = {};
    REQUIRE(luil::decode_svg_bytes(bytes_of(both), { .max_source_pixels = 2052 }, error).valid());
    REQUIRE(error.empty());

    const std::string repeated { svg_with(solid + solid + solid) };
    REQUIRE(luil::decode_svg_bytes(bytes_of(repeated), { .max_source_pixels = 2048 }, error).valid());
    REQUIRE(error.empty());
}

TEST_CASE("A cancelled svg decode stops wherever it is asked", "[ui][image][svg][cancel]")
{
    const std::string plain { svg_with(R"(<rect width="4" height="4"/>)") };
    const std::string with_picture { svg_with(svg_image(png_uri(luil::testing::sample_solid_png))) };
    const auto asks = [](const std::string& text) {
        const auto asked { std::make_shared<int>(0) };
        luil::image_decode_error error {};
        REQUIRE(luil::decode_svg_bytes(bytes_of(text), { .cancelled = cancel_after(asked, 1000) }, error).valid());
        return *asked;
    };
    // 내장 그림을 펴기 전에도 한 번 묻는다.
    REQUIRE(asks(with_picture) > asks(plain));

    // 몇 번째 물음에서 접든 값은 비고 까닭은 `cancelled`다. 마지막 물음은 그린 뒤의 것이다.
    for (int after { 0 }; after < asks(with_picture); ++after)
    {
        CAPTURE(after);
        const auto asked { std::make_shared<int>(0) };
        luil::image_decode_error error {};
        REQUIRE(luil::decode_svg_bytes(bytes_of(with_picture), { .cancelled = cancel_after(asked, after) }, error).valid() == false);
        REQUIRE(error.kind == luil::image_decode_error_kind::cancelled);
    }
}

namespace {
    // `opening`을 `count`번 열고 사각형 하나를 둔 뒤 모두 닫는다.
    [[nodiscard]] std::string nested_svg(const int count)
    {
        std::string content {};
        for (int index { 0 }; index < count; ++index)
            content += "<g>";
        content += R"(<rect width="4" height="4" fill="#ff0000"/>)";
        for (int index { 0 }; index < count; ++index)
            content += "</g>";
        return svg_with(content);
    }

    // `<use>`가 앞의 것을 `times`번 부르는 사슬이다.
    [[nodiscard]] std::string use_chain_svg(const int length, const int times)
    {
        std::string content { R"(<defs><rect id="a0" width="4" height="4" fill="#ff0000"/>)" };
        for (int index { 1 }; index <= length; ++index)
        {
            content += "<g id=\"a" + std::to_string(index) + "\">";
            for (int time { 0 }; time < times; ++time)
                content += "<use xlink:href=\"#a" + std::to_string(index - 1) + "\"/>";
            content += "</g>";
        }
        content += "</defs><use xlink:href=\"#a" + std::to_string(length) + "\"/>";
        return svg_with(content);
    }

    // `clip-path`가 앞의 것을 거치는 사슬이다.
    [[nodiscard]] std::string clip_chain_svg(const int length)
    {
        std::string content { R"(<defs><clipPath id="a0"><rect width="4" height="4"/></clipPath>)" };
        for (int index { 1 }; index <= length; ++index)
            content += "<clipPath id=\"a" + std::to_string(index) + "\" clip-path=\"url(#a" + std::to_string(index - 1) + ")\"><rect width=\"4\" height=\"4\"/></clipPath>";
        content += "</defs><rect width=\"4\" height=\"4\" fill=\"#ff0000\" clip-path=\"url(#a" + std::to_string(length) + ")\"/>";
        return svg_with(content);
    }

    // `mask`가 앞의 것을 거치는 사슬이다.
    [[nodiscard]] std::string mask_chain_svg(const int length)
    {
        std::string content { R"(<defs><mask id="a0"><rect width="4" height="4" fill="#ffffff"/></mask>)" };
        for (int index { 1 }; index <= length; ++index)
            content += "<mask id=\"a" + std::to_string(index) + "\"><rect width=\"4\" height=\"4\" fill=\"#ffffff\" mask=\"url(#a" + std::to_string(index - 1) + ")\"/></mask>";
        content += "</defs><rect width=\"4\" height=\"4\" fill=\"#ff0000\" mask=\"url(#a" + std::to_string(length) + ")\"/>";
        return svg_with(content);
    }

    // pattern의 내용이 앞의 pattern으로 칠해지는 사슬이다. `fill`은 `<g>`에 적어 도형들이 이어받는다.
    [[nodiscard]] std::string pattern_chain_svg(const int length, const int shapes)
    {
        std::string content { R"(<defs><pattern id="a0" width="1" height="1"><rect width="4" height="4" fill="#ff0000"/></pattern>)" };
        for (int index { 1 }; index <= length; ++index)
        {
            content += "<pattern id=\"a" + std::to_string(index) + "\" width=\"1\" height=\"1\"><g fill=\"url(#a" + std::to_string(index - 1) + ")\">";
            for (int shape { 0 }; shape < shapes; ++shape)
                content += R"(<rect width="4" height="4"/>)";
            content += "</g></pattern>";
        }
        content += "</defs><rect width=\"4\" height=\"4\" fill=\"url(#a" + std::to_string(length) + ")\"/>";
        return svg_with(content);
    }

    // pattern마다 `<g fill>`로 앞 pattern을 고르고, 겹친 `<g>` 맨 안의 도형이 그 칠을 이어받는다.
    // 그리는 깊이는 단마다의 겹침을 모두 이은 것이다.
    [[nodiscard]] std::string inherited_pattern_svg(const int length, const int nesting)
    {
        std::string content { R"(<defs><pattern id="a0" width="1" height="1"><rect width="4" height="4" fill="#ff0000"/></pattern>)" };
        for (int index { 1 }; index <= length; ++index)
        {
            content += "<pattern id=\"a" + std::to_string(index) + "\" width=\"1\" height=\"1\"><g fill=\"url(#a" + std::to_string(index - 1) + ")\">";
            for (int depth { 0 }; depth < nesting; ++depth)
                content += "<g>";
            content += R"(<rect width="4" height="4"/>)";
            for (int depth { 0 }; depth < nesting; ++depth)
                content += "</g>";
            content += "</g></pattern>";
        }
        content += "</defs><rect width=\"4\" height=\"4\" fill=\"url(#a" + std::to_string(length) + ")\"/>";
        return svg_with(content);
    }

    [[nodiscard]] std::vector<std::uint8_t> utf16_of(const std::string_view text)
    {
        std::vector<std::uint8_t> bytes { 0xFF, 0xFE };
        for (const char character : text)
        {
            bytes.push_back(static_cast<std::uint8_t>(character));
            bytes.push_back(0);
        }
        return bytes;
    }

    void require_svg_refused(const std::span<const std::uint8_t> bytes)
    {
        luil::image_decode_error error {};
        REQUIRE(luil::decode_svg_bytes(bytes, error).valid() == false);
        REQUIRE(error.kind == luil::image_decode_error_kind::unsupported_format);
    }
}

TEST_CASE("An svg at the depth limit still decodes and draws", "[ui][image][svg][raster]")
{
    // 상한(256) 바로 아래의 문서다. 재귀가 가장 깊은 갈래들이 stack 안에서 끝나야 한다.
    const std::array<std::string, 4> documents { nested_svg(254), use_chain_svg(125, 1), clip_chain_svg(250), mask_chain_svg(120) };
    for (const std::string& text : documents)
    {
        CAPTURE(text.substr(0, 200));
        luil::image_decode_error error {};
        luil::image_config config {};
        config.image = luil::decode_svg_bytes(bytes_of(text), error);
        config.fit = luil::image_fit::fill;
        REQUIRE(error.empty());
        REQUIRE(config.image.valid());
        REQUIRE(draw_config(config, 8).count_color({ 0.0f, 0.0f, 8.0f, 8.0f }, colour_red) == 8 * 8);
    }
    luil::image_decode_error error {};
    REQUIRE(luil::decode_svg_bytes(bytes_of(pattern_chain_svg(60, 1)), error).valid());
    REQUIRE(error.empty());
}

TEST_CASE("An svg that nests or repeats beyond the limit is refused before it is read", "[ui][image][svg]")
{
    require_svg_refused(bytes_of(nested_svg(255)));
    require_svg_refused(bytes_of(nested_svg(100'000)));
    // 겹치지 않아도 참조를 따라가는 깊이는 같다.
    require_svg_refused(bytes_of(use_chain_svg(5'000, 1)));
    require_svg_refused(bytes_of(clip_chain_svg(5'000)));
    require_svg_refused(bytes_of(mask_chain_svg(5'000)));
    // 두 번씩 부르면 그리는 수가 단마다 두 배다. 이어받은 pattern도 같다.
    require_svg_refused(bytes_of(use_chain_svg(30, 2)));
    require_svg_refused(bytes_of(pattern_chain_svg(30, 2)));
    // 자기를 다시 거치는 참조.
    require_svg_refused(bytes_of(svg_with(R"(<g id="a"><use xlink:href="#a"/></g>)")));
    // 문자 참조로 적은 이름과 UTF-16 문서도 같은 상한이다.
    std::string escaped { use_chain_svg(30, 2) };
    for (std::size_t found { escaped.find("href=\"#") }; found != std::string::npos; found = escaped.find("href=\"#", found))
        escaped.replace(found, 7, "href=\"&#35;");
    require_svg_refused(bytes_of(escaped));
    require_svg_refused(utf16_of(nested_svg(1'000)));

    // 같은 `id`를 얕은 요소가 또 써도 깊은 쪽을 잰다. 앞에 적든 뒤에 적든 같다.
    const std::string deep { use_chain_svg(5000, 1) };
    std::string before { deep };
    before.insert(before.find("<defs>"), R"(<unknown id="a2500"/>)");
    require_svg_refused(bytes_of(before));
    std::string after { deep };
    after.insert(after.rfind("</svg>"), R"(<unknown id="a2500"/>)");
    require_svg_refused(bytes_of(after));

    // pattern 안의 도형이 바깥의 칠을 이어받으면 깊이가 이어진다.
    require_svg_refused(bytes_of(inherited_pattern_svg(10, 50)));

    // 요소 하나에 참조만 상한 넘게 적은 문서.
    std::string references {};
    for (int index { 0 }; index <= 1'000'000; ++index)
        references += "url(#a)";
    require_svg_refused(bytes_of(svg_with("<rect width=\"4\" height=\"4\" clip-path=\"" + references + "\"/>")));
}

TEST_CASE("The app moves the svg element limit", "[ui][image][svg]")
{
    const auto opens = [](const std::string& text, const std::uint64_t limit) {
        luil::image_decode_error error {};
        const bool valid { luil::decode_svg_bytes(bytes_of(text), { .max_document_elements = limit }, error).valid() };
        REQUIRE(error.kind == (valid ? luil::image_decode_error_kind::none : luil::image_decode_error_kind::unsupported_format));
        return valid;
    };
    // 평평한 문서: 뿌리와 사각형 아홉이다.
    std::string content {};
    for (int index { 0 }; index < 9; ++index)
        content += R"(<rect width="4" height="4"/>)";
    const std::string flat { svg_with(content) };
    REQUIRE(opens(flat, 10));
    REQUIRE(opens(flat, 9) == false);
    // 참조는 펼친 수로 센다. 적힌 요소는 뿌리, `defs`, `g`, 사각형 둘, `use` 둘로 일곱이고 부를 때마다 셋이 더 든다.
    const std::string repeated { svg_with(R"(<defs><g id="a"><rect width="4" height="4"/><rect width="4" height="4"/></g></defs><use xlink:href="#a"/><use xlink:href="#a"/>)") };
    REQUIRE(opens(repeated, 13));
    REQUIRE(opens(repeated, 12) == false);

    // 끝까지 올려도 셈이 넘치지 않는다. 단마다 두 배인 사슬은 그 상한에서도 거절되고, 깊이는 그대로다.
    constexpr std::uint64_t highest { std::numeric_limits<std::uint64_t>::max() };
    REQUIRE(opens(flat, highest));
    REQUIRE(opens(use_chain_svg(60, 2), highest) == false);
    REQUIRE(opens(nested_svg(300), highest) == false);
}

TEST_CASE("A feImage href names a picture, not an element to draw", "[ui][image][svg]")
{
    // 상한은 `feImage`의 `href`를 따라가지 않는다. 모듈이 그것을 요소가 아니라 그림 자원으로 읽기
    // 때문이다 — 요소로 읽게 되면 이 사슬이 stack을 넘친다.
    std::string content { R"(<defs><rect id="r0" width="4" height="4"/>)" };
    for (int index { 1 }; index <= 5000; ++index)
    {
        content += "<filter id=\"f" + std::to_string(index) + "\"><feImage xlink:href=\"#r" + std::to_string(index - 1) + "\"/></filter>";
        content += "<rect id=\"r" + std::to_string(index) + "\" width=\"4\" height=\"4\" filter=\"url(#f" + std::to_string(index) + ")\"/>";
    }
    content += "</defs><rect width=\"4\" height=\"4\" filter=\"url(#f5000)\"/>";
    luil::image_decode_error error {};
    REQUIRE(luil::decode_svg_bytes(bytes_of(svg_with(content)), error).valid());
    REQUIRE(error.empty());
}

TEST_CASE("The svg structure limit counts only elements that are read", "[ui][image][svg]")
{
    std::string content { "<!-- " };
    for (int index { 0 }; index < 1'000; ++index)
        content += "<g>";
    content += R"( --><style><![CDATA[<g><g>]]></style><a id="top" xlink:href="#top"><rect width="1" height="1"/></a>)";
    for (int index { 0 }; index < 10'000; ++index)
        content += R"(<rect width="1" height="1" data-note="a > b"/>)";
    const std::string text { "<?xml version=\"1.0\"?><!DOCTYPE svg [ <!-- ' [ <g> --> ]>" + svg_with(content) };
    luil::image_decode_error error {};
    REQUIRE(luil::decode_svg_bytes(bytes_of(text), error).valid());
    REQUIRE(error.empty());

    REQUIRE(luil::decode_svg_bytes(utf16_of(nested_svg(3)), error).valid());
    REQUIRE(error.empty());
}
#else
TEST_CASE("An svg is refused by name when the build leaves it out", "[ui][image][svg]")
{
    luil::image_decode_error error {};
    REQUIRE(luil::decode_svg_bytes(bytes_of(split_svg), error).valid() == false);
    REQUIRE(error.kind == luil::image_decode_error_kind::unsupported_format);
}
#endif

#if LUIL_TESTS_LOTTIE
TEST_CASE("A Lottie decodes into a scene that changes with the playback clock", "[ui][image][lottie][raster]")
{
    luil::image_decode_error error {};
    const luil::ui_lottie scene { luil::decode_lottie_bytes(bytes_of(half_and_half_lottie), error) };
    REQUIRE(scene.valid());
    REQUIRE(error.empty());
    REQUIRE(scene.width() == 4);
    REQUIRE(scene.height() == 4);
    REQUIRE(scene.duration() == 1s);
    REQUIRE(scene.frame_rate() == 10.0);

    luil::image_config config {};
    config.lottie = scene;
    config.fit = luil::image_fit::fill;
    config.playback.started = std::chrono::steady_clock::time_point {};
    const std::chrono::steady_clock::time_point origin {};
    // 앞 절반은 빨강 레이어, 뒤 절반은 초록 레이어다. 4×4 장면을 16×16 칸에 채운다.
    REQUIRE(draw_config(config, 16, origin + 100ms).count_color({ 0.0f, 0.0f, 16.0f, 16.0f }, colour_red) == 16 * 16);
    REQUIRE(draw_config(config, 16, origin + 700ms).count_color({ 0.0f, 0.0f, 16.0f, 16.0f }, colour_green) == 16 * 16);
}

TEST_CASE("Bytes that are not a Lottie fail by name", "[ui][image][lottie]")
{
    luil::image_decode_error error {};
    REQUIRE(luil::decode_lottie_bytes(bytes_of("{\"not\":\"lottie\"}"), error).valid() == false);
    REQUIRE(error.kind == luil::image_decode_error_kind::unsupported_format);
}

TEST_CASE("A Lottie duration must fit the playback clock", "[ui][image][lottie]")
{
    constexpr std::string_view too_long { R"({"v":"5.7.0","fr":1,"ip":0,"op":1e20,"w":4,"h":4,"layers":[]})" };
    luil::image_decode_error error {};
    REQUIRE(luil::decode_lottie_bytes(bytes_of(too_long), error).valid() == false);
    REQUIRE(error.kind == luil::image_decode_error_kind::no_pixels);
}

TEST_CASE("A picture embedded in a Lottie obeys the source pixel limit", "[ui][image][lottie][raster]")
{
    const std::string text { lottie_with_image(png_uri(luil::testing::sample_solid_png)) };
    luil::image_decode_error error {};
    REQUIRE(luil::decode_lottie_bytes(bytes_of(text), { .max_source_pixels = 2047 }, error).valid() == false);
    REQUIRE(error.kind == luil::image_decode_error_kind::too_many_pixels);

    error = {};
    luil::image_config config {};
    config.lottie = luil::decode_lottie_bytes(bytes_of(text), { .max_source_pixels = 2048 }, error);
    config.fit = luil::image_fit::fill;
    config.playback.started = std::chrono::steady_clock::time_point {};
    REQUIRE(config.lottie.valid());
    REQUIRE(error.empty());
    // 64×32 그림은 4×4 칸에 비율대로 놓여 가운데 줄을 채운다.
    REQUIRE(draw_config(config, 16, {}).count_color({ 0.0f, 6.0f, 16.0f, 4.0f }, colour_red) == 16 * 4);

    const std::string huge { lottie_with_image(png_uri(png_header_claiming(30000, 30000))) };
    error = {};
    REQUIRE(luil::decode_lottie_bytes(bytes_of(huge), error).valid() == false);
    REQUIRE(error.kind == luil::image_decode_error_kind::too_many_pixels);

    // 펴기 전에 접히면 `cancelled`다.
    for (int after { 0 }; after < 3; ++after)
    {
        CAPTURE(after);
        const auto asked { std::make_shared<int>(0) };
        luil::image_decode_error cancelled {};
        REQUIRE(luil::decode_lottie_bytes(bytes_of(text), { .cancelled = cancel_after(asked, after) }, cancelled).valid() == false);
        REQUIRE(cancelled.kind == luil::image_decode_error_kind::cancelled);
    }
}

namespace {
    constexpr std::string_view lottie_head { R"({"v":"5.7.0","fr":10,"ip":0,"op":10,"w":4,"h":4,)" };
    constexpr std::string_view lottie_solid { R"({"ty":1,"ind":1,"sc":"#ff0000","sw":4,"sh":4,"ip":0,"op":10,"st":0,"ks":{}})" };

    // 모양 그룹을 `count`번 겹친 문서다.
    [[nodiscard]] std::string grouped_lottie(const int count)
    {
        std::string text { lottie_head };
        text += R"("layers":[{"ty":4,"ind":1,"ip":0,"op":10,"st":0,"ks":{},"shapes":[)";
        for (int index { 0 }; index < count; ++index)
            text += R"({"ty":"gr","it":[)";
        text += R"({"ty":"rc","p":{"a":0,"k":[2,2]},"s":{"a":0,"k":[4,4]},"r":{"a":0,"k":0}},{"ty":"fl","c":{"a":0,"k":[1,0,0,1]},"o":{"a":0,"k":100}})";
        for (int index { 0 }; index < count; ++index)
            text += "]}";
        return text + "]}]}";
    }

    // 앞 precomp를 `times`번 부르는 사슬이다. `key`는 `refId`를 적는 글이다.
    [[nodiscard]] std::string precomp_lottie(const int length, const int times, const std::string_view key = "refId")
    {
        const auto reference = [key](const int target, const int ind) {
            return "{\"ty\":0,\"ind\":" + std::to_string(ind) + ",\"" + std::string { key } + "\":\"c" + std::to_string(target) + "\",\"ip\":0,\"op\":10,\"st\":0,\"w\":4,\"h\":4,\"ks\":{}}";
        };
        std::string text { lottie_head };
        text += R"("assets":[{"id":"c0","layers":[)";
        text += lottie_solid;
        text += "]}";
        for (int index { 1 }; index <= length; ++index)
        {
            text += ",{\"id\":\"c" + std::to_string(index) + "\",\"layers\":[";
            for (int time { 0 }; time < times; ++time)
                text += (time == 0 ? "" : ",") + reference(index - 1, time + 1);
            text += "]}";
        }
        return text + "],\"layers\":[" + reference(length, 1) + "]}";
    }

    void require_lottie_refused(const std::string& text)
    {
        luil::image_decode_error error {};
        REQUIRE(luil::decode_lottie_bytes(bytes_of(text), error).valid() == false);
        REQUIRE(error.kind == luil::image_decode_error_kind::unsupported_format);
    }
}

TEST_CASE("A Lottie at the depth limit still decodes and draws", "[ui][image][lottie][raster]")
{
    const std::array<std::string, 2> documents { grouped_lottie(124), precomp_lottie(83, 1) };
    for (const std::string& text : documents)
    {
        CAPTURE(text.substr(0, 200));
        luil::image_decode_error error {};
        luil::image_config config {};
        config.lottie = luil::decode_lottie_bytes(bytes_of(text), error);
        config.fit = luil::image_fit::fill;
        config.playback.started = std::chrono::steady_clock::time_point {};
        REQUIRE(error.empty());
        REQUIRE(config.lottie.valid());
        REQUIRE(draw_config(config, 8, {}).count_color({ 0.0f, 0.0f, 8.0f, 8.0f }, colour_red) == 8 * 8);
    }
}

TEST_CASE("A Lottie that nests or repeats beyond the limit is refused before it is built", "[ui][image][lottie]")
{
    require_lottie_refused(grouped_lottie(125));
    require_lottie_refused(grouped_lottie(100'000));
    require_lottie_refused(precomp_lottie(84, 1));
    require_lottie_refused(precomp_lottie(5'000, 1));
    require_lottie_refused(precomp_lottie(30, 2));
    // 이름을 escape로 적어도 따라간다.
    require_lottie_refused(precomp_lottie(30, 2, "ref\\u0049d"));

    // 같은 `id`의 얕은 asset이 또 있어도 깊은 쪽을 잰다. 앞에 적든 뒤에 적든, `assets`를 두 번 적든 같다.
    const std::string deep { precomp_lottie(5000, 1) };
    const std::string shallow { R"({"id":"c2500","layers":[]})" };
    std::string before { deep };
    before.insert(before.find(R"("assets":[)") + 10, shallow + ",");
    require_lottie_refused(before);
    std::string after { deep };
    after.insert(after.rfind(R"(],"layers":[)"), "," + shallow);
    require_lottie_refused(after);
    std::string twice { deep };
    twice.insert(twice.size() - 1, ",\"assets\":[" + shallow + "]");
    require_lottie_refused(twice);

    // 객체 하나에 `refId`만 상한 넘게 적은 문서.
    std::string repeated { lottie_head };
    repeated += R"("layers":[{)";
    for (int index { 0 }; index <= 1'000'000; ++index)
        repeated += R"("refId":"a",)";
    require_lottie_refused(repeated + R"("ty":0}]})");
}

TEST_CASE("The app moves the Lottie object limit", "[ui][image][lottie]")
{
    const auto opens = [](const std::string& text, const std::uint64_t limit) {
        luil::image_decode_error error {};
        const bool valid { luil::decode_lottie_bytes(bytes_of(text), { .max_document_elements = limit }, error).valid() };
        REQUIRE(error.kind == (valid ? luil::image_decode_error_kind::none : luil::image_decode_error_kind::unsupported_format));
        return valid;
    };
    // 뿌리, 레이어와 그 `ks`로 셋이고, 부르는 precomp마다 asset과 레이어, `ks`로 셋이 더 든다.
    const std::string chain { precomp_lottie(3, 1) };
    REQUIRE(opens(chain, 15));
    REQUIRE(opens(chain, 14) == false);

    constexpr std::uint64_t highest { std::numeric_limits<std::uint64_t>::max() };
    REQUIRE(opens(chain, highest));
    REQUIRE(opens(precomp_lottie(60, 2), highest) == false);
    REQUIRE(opens(grouped_lottie(200), highest) == false);
}
#else
TEST_CASE("A Lottie is refused by name when the build leaves it out", "[ui][image][lottie]")
{
    luil::image_decode_error error {};
    REQUIRE(luil::decode_lottie_bytes(bytes_of(half_and_half_lottie), error).valid() == false);
    REQUIRE(error.kind == luil::image_decode_error_kind::unsupported_format);
}
#endif

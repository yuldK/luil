#include "luil/ui/image_decode.h"

#include "luil/theme/ui_theme.h"
#include "luil/ui/image_element.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_tree.h"
#include "raster_probe.h"
#include "sample_image_bytes.h"
#include "ui/lottie_backend.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <chrono>
#include <cmath>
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

#if defined(_WIN32)
#include <windows.h>

#include <process.h>
#else
#include <pthread.h>
#endif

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

    // 문서를 여는 thread의 stack 계약이다.
    constexpr std::size_t promised_stack { 512u * 1024u };

    // sanitizer는 함수마다 드는 stack을 몇 배로 늘려 계약의 크기를 잴 수 없다. 그 구성은 여는 것을 건너뛰고
    // 거절만 본다.
#if defined(__SANITIZE_ADDRESS__)
    constexpr bool stack_is_inflated { true };
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
    constexpr bool stack_is_inflated { true };
#else
    constexpr bool stack_is_inflated { false };
#endif
#else
    constexpr bool stack_is_inflated { false };
#endif

    // `work`를 stack이 그만큼인 thread에서 끝까지 돌린다. `std::thread`는 stack 크기를 정하지 못한다.
    // stack이 넘치면 잡을 수 없이 프로세스가 끝나므로, 넘치지 않는 것이 곧 통과다.
    void run_on_promised_stack(std::function<void()> work)
    {
#if defined(_WIN32)
        const auto entry = [](void* const argument) -> unsigned {
            (*static_cast<std::function<void()>*>(argument))();
            return 0;
        };
        const auto thread { reinterpret_cast<HANDLE>(_beginthreadex(nullptr, static_cast<unsigned>(promised_stack), entry, &work, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr)) };
        REQUIRE(thread != nullptr);
        REQUIRE(WaitForSingleObject(thread, INFINITE) == WAIT_OBJECT_0);
        CloseHandle(thread);
#else
        const auto entry = [](void* const argument) -> void* {
            (*static_cast<std::function<void()>*>(argument))();
            return nullptr;
        };
        pthread_attr_t attributes {};
        REQUIRE(pthread_attr_init(&attributes) == 0);
        REQUIRE(pthread_attr_setstacksize(&attributes, promised_stack) == 0);
        pthread_t thread {};
        REQUIRE(pthread_create(&thread, &attributes, entry, &work) == 0);
        REQUIRE(pthread_join(thread, nullptr) == 0);
        pthread_attr_destroy(&attributes);
#endif
    }

    struct opened_document
    {
        luil::image_decode_error error {};
        bool valid { false };
        // 8×8 칸에 채워 그린 뒤의 빨간 픽셀 수다.
        std::size_t red { 0 };
    };

    // 문서 하나를 그 stack에서 풀고, 그리고, 놓는다. 셋 다 문서의 깊이만큼 재귀한다.
    template <typename Decode>
    [[nodiscard]] opened_document open_on_promised_stack(const Decode& decode)
    {
        opened_document opened {};
        run_on_promised_stack([&opened, &decode] {
            luil::image_config config {};
            config.fit = luil::image_fit::fill;
            config.playback.started = std::chrono::steady_clock::time_point {};
            decode(config, opened.error);
            opened.valid = config.image.valid() || config.lottie.valid();
            if (opened.valid)
                opened.red = static_cast<std::size_t>(draw_config(config, 8).count_color({ 0.0f, 0.0f, 8.0f, 8.0f }, colour_red));
        });
        return opened;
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

TEST_CASE("An svg that asks for a long embedded uri over and over is refused", "[ui][image][svg]")
{
    // 뒤에 덧붙인 빈칸은 base64가 건너뛴다. 그림은 같고 URI만 길어진다.
    const auto repeated = [](const std::size_t padding, const int users) {
        std::string text { "<defs>" + svg_image(png_uri(luil::testing::sample_solid_png) + std::string(padding, ' ')).insert(6, R"( id="p")") + "</defs>" };
        for (int index { 0 }; index < users; ++index)
            text += R"(<use xlink:href="#p"/>)";
        return svg_with(text);
    };
    constexpr std::size_t padding { std::size_t { 1 } << 21 };
    luil::image_decode_error error {};
    REQUIRE(luil::decode_svg_bytes(bytes_of(repeated(padding, 100)), error).valid());
    REQUIRE(luil::decode_svg_bytes(bytes_of(repeated(0, 1100)), error).valid());
    REQUIRE(error.empty());
    REQUIRE(luil::decode_svg_bytes(bytes_of(repeated(padding, 1100)), error).valid() == false);
    REQUIRE(error.kind == luil::image_decode_error_kind::unsupported_format);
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

    // `clipPath`의 선끼리 견주는 동안에도 묻는다. 나란한 대각선은 사각형이 모두 겹치지만 서로 만나지 않아 끝까지 견준다.
    const auto clipped = [](const std::string& path) {
        return svg_with("<clipPath id=\"c\"><path d=\"" + path + "\"/></clipPath><rect width=\"4\" height=\"4\" clip-path=\"url(#c)\"/>");
    };
    const auto diagonals = [&clipped](const int count) {
        std::string path {};
        for (int index { 0 }; index < count; ++index)
            path += "M0 " + std::to_string(index) + "L" + std::to_string(count) + " " + std::to_string(index + count);
        return clipped(path);
    };
    const std::string crowded { diagonals(3000) };
    const int asked_in_all { asks(crowded) };
    REQUIRE(asked_in_all > asks(plain) + 3);
    for (int after { 0 }; after < asked_in_all; ++after)
    {
        CAPTURE(after);
        const auto asked { std::make_shared<int>(0) };
        luil::image_decode_error error {};
        REQUIRE(luil::decode_svg_bytes(bytes_of(crowded), { .cancelled = cancel_after(asked, after) }, error).valid() == false);
        REQUIRE(error.kind == luil::image_decode_error_kind::cancelled);
        // 접은 뒤에는 남은 선도 견주지 않는다. 까닭을 가리려고 한 번 더 묻는다.
        REQUIRE(*asked <= after + 2);
    }

    // 점이나 만난 자리만으로 상한을 넘으면 끝까지 견주지 않고 거절한다. 견준 만큼 물으므로 물은 수로 본다.
    std::string star { "M" };
    for (int index { 0 }; index < 9001; ++index)
        star += (index == 0 ? "" : "L") + std::to_string(500.0 + 400.0 * std::cos(index * 3.1412436)) + " " + std::to_string(500.0 + 400.0 * std::sin(index * 3.1412436));
    for (const auto& [text, limit] : { std::pair { diagonals(9000), std::uint64_t { 10000 } }, std::pair { diagonals(19000), std::uint64_t { 0 } }, std::pair { clipped(star), std::uint64_t { 0 } } })
    {
        CAPTURE(limit);
        const auto asked { std::make_shared<int>(0) };
        luil::image_decode_error error {};
        REQUIRE(luil::decode_svg_bytes(bytes_of(text), { .cancelled = cancel_after(asked, 1000), .max_document_elements = limit }, error).valid() == false);
        REQUIRE(error.kind == luil::image_decode_error_kind::unsupported_format);
        REQUIRE(*asked <= asks(plain) + 1);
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

    // `first` 뒤에 `level`이 짓는 단을 `length`개 잇고 `last`로 그린다.
    [[nodiscard]] std::string chain_svg(const int length, const std::string_view first, const std::function<std::string(const std::string& own, const std::string& previous)>& level, const std::function<std::string(const std::string& name)>& last)
    {
        std::string content { "<defs>" };
        content += first;
        for (int index { 1 }; index <= length; ++index)
            content += level("a" + std::to_string(index), "a" + std::to_string(index - 1));
        return svg_with(content + "</defs>" + last("a" + std::to_string(length)));
    }

    // `clip-path`가 걸린 도형이 다음 `clipPath`의 내용인 사슬이다.
    [[nodiscard]] std::string clipped_clip_svg(const int length)
    {
        return chain_svg(length, R"(<clipPath id="a0"><rect width="4" height="4"/></clipPath>)", [](const std::string& own, const std::string& previous) {
            return "<clipPath id=\"" + own + "\"><rect width=\"4\" height=\"4\" clip-path=\"url(#" + previous + ")\"/></clipPath>";
        }, [](const std::string& name) {
            return "<rect width=\"4\" height=\"4\" fill=\"#ff0000\" clip-path=\"url(#" + name + ")\"/>";
        });
    }

    // `mask` 자신에 앞의 `mask`가 걸린 사슬이다.
    [[nodiscard]] std::string masked_mask_svg(const int length)
    {
        return chain_svg(length, R"(<mask id="a0"><rect width="4" height="4" fill="#ffffff"/></mask>)", [](const std::string& own, const std::string& previous) {
            return "<mask id=\"" + own + "\" mask=\"url(#" + previous + ")\"><rect width=\"4\" height=\"4\" fill=\"#ffffff\"/></mask>";
        }, [](const std::string& name) {
            return "<rect width=\"4\" height=\"4\" fill=\"#ff0000\" mask=\"url(#" + name + ")\"/>";
        });
    }

    // pattern의 도형이 앞의 pattern으로 바로 칠해지는 사슬이다.
    [[nodiscard]] std::string painted_pattern_svg(const int length)
    {
        return chain_svg(length, R"(<pattern id="a0" width="1" height="1"><rect width="4" height="4" fill="#ff0000"/></pattern>)", [](const std::string& own, const std::string& previous) {
            return "<pattern id=\"" + own + "\" width=\"1\" height=\"1\"><rect width=\"4\" height=\"4\" fill=\"url(#" + previous + ")\"/></pattern>";
        }, [](const std::string& name) {
            return "<rect width=\"4\" height=\"4\" fill=\"url(#" + name + ")\"/>";
        });
    }

    // filter 하나가 primitive를 `count`개 나란히 적은 문서다.
    [[nodiscard]] std::string filter_svg(const int count, const std::function<std::string(int index)>& primitive)
    {
        std::string content { R"(<defs><filter id="f">)" };
        for (int index { 0 }; index < count; ++index)
            content += primitive(index);
        return svg_with(content + "</filter></defs><rect width=\"4\" height=\"4\" fill=\"#ff0000\" filter=\"url(#f)\"/>");
    }

    // 입력을 적지 않아 앞의 결과를 받는 primitive다. 색 공간이 엇갈려 단마다 변환이 하나씩 더 선다.
    [[nodiscard]] std::string colour_primitive(const int index)
    {
        return index % 2 == 0 ? R"(<feColorMatrix type="saturate" values="0.5" color-interpolation-filters="sRGB"/>)" : R"(<feColorMatrix type="saturate" values="0.5"/>)";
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

    void require_svg_refused(const std::span<const std::uint8_t> bytes, const luil::image_decode_options& options = {})
    {
        luil::image_decode_error error {};
        REQUIRE(luil::decode_svg_bytes(bytes, options, error).valid() == false);
        REQUIRE(error.kind == luil::image_decode_error_kind::unsupported_format);
    }
}

TEST_CASE("An svg at the depth limit decodes and draws on the promised stack", "[ui][image][svg][raster]")
{
    // 상한이 통과시키는 가장 깊은 문서와, 한 단 더 이어 거절되는 문서다. 갈래마다 한 단에 드는 stack이 다르다.
    struct boundary
    {
        std::string deepest {};
        std::string beyond {};
        bool keeps_red { true };
    };
    const std::vector<boundary> documents {
        { nested_svg(254), nested_svg(255) },
        { use_chain_svg(126, 1), use_chain_svg(127, 1) },
        { clip_chain_svg(125), clip_chain_svg(126) },
        { clipped_clip_svg(83), clipped_clip_svg(84) },
        { mask_chain_svg(83), mask_chain_svg(84) },
        { masked_mask_svg(125), masked_mask_svg(126) },
        { pattern_chain_svg(17, 1), pattern_chain_svg(18, 1) },
        { painted_pattern_svg(18), painted_pattern_svg(19) },
        { filter_svg(31, colour_primitive), filter_svg(32, colour_primitive), false },
    };
    // 깊이만 본다. 겹친 `clip-path`는 단마다 윤곽을 다시 합쳐 요소 수의 상한에 먼저 닿으므로 그 상한은 끝까지 올린다.
    const luil::image_decode_options options { .max_document_elements = std::numeric_limits<std::uint64_t>::max() };
    for (const boundary& document : documents)
    {
        CAPTURE(document.deepest.substr(0, 200));
        require_svg_refused(bytes_of(document.beyond), options);
        if constexpr (stack_is_inflated == false)
        {
            const opened_document opened { open_on_promised_stack([&document, &options](luil::image_config& config, luil::image_decode_error& error) { config.image = luil::decode_svg_bytes(bytes_of(document.deepest), options, error); }) };
            REQUIRE(opened.error.empty());
            REQUIRE(opened.valid);
            if (document.keeps_red)
                REQUIRE(opened.red == 8 * 8);
        }
    }

    // 겹친 글도 한 단에 stack을 많이 쓴다. 이 시험 프로그램에는 글꼴이 없어 거절만 본다.
    std::string text { "<text>" };
    for (int index { 0 }; index < 127; ++index)
        text += "<tspan>";
    text += "a";
    for (int index { 0 }; index < 127; ++index)
        text += "</tspan>";
    require_svg_refused(bytes_of(svg_with(text + "</text>")));
}

TEST_CASE("The svg depth limit follows how filter primitives feed each other", "[ui][image][svg]")
{
    const auto opens = [](const std::string& text) {
        luil::image_decode_error error {};
        const bool valid { luil::decode_svg_bytes(bytes_of(text), error).valid() };
        REQUIRE(error.kind == (valid ? luil::image_decode_error_kind::none : luil::image_decode_error_kind::unsupported_format));
        return valid;
    };
    const auto numbered = [](const char* const name, const int index) { return name + std::to_string(index); };

    // 요소는 겹치지 않았지만 결과를 이어받아 재귀한다. 입력을 적지 않아도, 이름으로 적어도 같다.
    REQUIRE(opens(filter_svg(5'000, [](int) { return std::string { R"(<feOffset dx="0"/>)" }; })) == false);
    REQUIRE(opens(filter_svg(5'000, [&numbered](const int index) { return "<feOffset in=\"" + numbered("r", index - 1) + "\" result=\"" + numbered("r", index) + "\"/>"; })) == false);
    REQUIRE(opens(filter_svg(5'000, [](int) { return std::string { R"(<feMerge><feMergeNode in="SourceGraphic"/><feMergeNode/></feMerge>)" }; })) == false);
    // 둘째 입력을 빠뜨린 것도 앞의 결과를 받는다. 이름 둘레의 빈칸은 다른 이름을 만들지 못한다.
    REQUIRE(opens(filter_svg(5'000, [](int) { return std::string { R"(<feBlend in="SourceGraphic"/>)" }; })) == false);
    REQUIRE(opens(filter_svg(5'000, [&numbered](const int index) { return "<feOffset in=\" " + numbered("r", index - 1) + "\" result=\"" + numbered("r", index) + " \"/>"; })) == false);

    // 모두 원본에서 갈라지면 몇이든 이어지지 않는다.
    REQUIRE(opens(filter_svg(500, [](int) { return std::string { R"(<feOffset in="SourceAlpha" dx="0"/>)" }; })));
    // 그림자를 여럿 겹친 filter다. 그림자마다 primitive가 다섯이지만 이어지는 것은 겹치는 걸음 하나다.
    REQUIRE(opens(filter_svg(20, [&numbered](const int index) {
        return R"(<feColorMatrix in="SourceAlpha" type="saturate" values="1" result="alpha"/><feOffset dx="1"/><feGaussianBlur stdDeviation="1"/><feComposite in2="alpha" operator="out"/>)"
            "<feBlend in2=\"" + (index == 0 ? std::string { "SourceGraphic" } : numbered("shadow", index - 1)) + "\" result=\"" + numbered("shadow", index) + "\"/>";
    })));
}

TEST_CASE("An svg filter that gathers too many colour tables for one draw is refused", "[ui][image][svg]")
{
    // 색 표를 쓰는 primitive는 뒤로 미뤄져 그리기 하나에 모인다. 그 수가 GPU가 다루는 텍스처의 수를 넘으면
    // 프로세스가 끝나므로 문서를 거절한다. 상한 바로 아래를 GPU에 그리는 것은 gpu_image_tiling_tests.cpp에 있다.
    const auto opens = [](const std::string& text, const std::uint64_t limit = 0) {
        luil::image_decode_error error {};
        const bool valid { luil::decode_svg_bytes(bytes_of(text), { .max_document_elements = limit }, error).valid() };
        REQUIRE(error.kind == (valid ? luil::image_decode_error_kind::none : luil::image_decode_error_kind::unsupported_format));
        return valid;
    };
    const std::string transfer { R"(<feComponentTransfer><feFuncR type="gamma" exponent="0.5"/></feComponentTransfer>)" };
    const auto transfers = [&transfer](const int count, const std::string_view source, const std::string_view result) {
        std::string text { "<feOffset in=\"" };
        ((text += source) += "\" dx=\"0\"/>");
        for (int index { 0 }; index < count; ++index)
            text += transfer;
        return ((text += "<feOffset dx=\"0\" result=\"") += result) + "\"/>";
    };
    const auto one_filter = [](const std::string& primitives) {
        return filter_svg(1, [&primitives](int) { return primitives; });
    };

    REQUIRE(opens(filter_svg(5, [&transfer](int) { return transfer; })));
    REQUIRE(opens(filter_svg(6, [&transfer](int) { return transfer; })) == false);
    // 요소 상한을 올려도 열리지 않는다.
    REQUIRE(opens(filter_svg(6, [&transfer](int) { return transfer; }), std::numeric_limits<std::uint64_t>::max()) == false);
    // 사이에 낀 primitive는 표를 비운다고 보지 않는다.
    REQUIRE(opens(filter_svg(12, [&transfer](const int index) { return index % 2 == 0 ? transfer : std::string { R"(<feGaussianBlur stdDeviation="0"/>)" }; })) == false);
    REQUIRE(opens(filter_svg(6, [&transfer](int) { return "<feMerge><feMergeNode/></feMerge>" + transfer; })) == false);

    // 두 입력을 받는 primitive는 양쪽의 그림과 표를 그리기 하나에서 읽는다.
    for (const std::string_view primitive : { "feBlend", "feComposite", "feDisplacementMap" })
    {
        CAPTURE(primitive);
        const std::string both { "<" + std::string { primitive } + R"( in="a" in2="b"/>)" };
        REQUIRE(opens(one_filter(transfers(2, "SourceGraphic", "a") + transfers(2, "SourceGraphic", "b") + both)));
        REQUIRE(opens(one_filter(transfers(2, "SourceGraphic", "a") + transfers(3, "SourceGraphic", "b") + both)) == false);
    }

    // 나란한 갈래는 저마다 따로 그려져 몇이든 모이지 않는다. 그림자마다 표를 하나씩 쓰는 filter가 그렇다.
    std::string branches {};
    std::string nodes {};
    for (int index { 0 }; index < 50; ++index)
    {
        const std::string name { "r" + std::to_string(index) };
        branches += transfers(5, "SourceAlpha", name);
        nodes += "<feMergeNode in=\"" + name + "\"/>";
    }
    REQUIRE(opens(one_filter(branches + "<feMerge>" + nodes + "</feMerge>")));
    REQUIRE(opens(filter_svg(20, [&transfer](const int index) {
        return "<feGaussianBlur in=\"SourceAlpha\" stdDeviation=\"1\"/>" + transfer + "<feBlend in2=\"" + (index == 0 ? "SourceGraphic" : "s" + std::to_string(index - 1)) + "\" result=\"s" + std::to_string(index) + "\"/>";
    })));
}

TEST_CASE("What an svg style declares counts like the attribute of the same name", "[ui][image][svg]")
{
    // 모듈은 `style`의 선언을 속성과 똑같이 읽는다. filter의 입력을 거기에 적어 깊이를 숨기지 못한다.
    const auto chain = [](const std::string_view input_start, const std::string_view input_end) {
        return filter_svg(5'000, [input_start, input_end](const int index) {
            const std::string previous { index == 0 ? std::string { "SourceGraphic" } : "r" + std::to_string(index - 1) };
            return "<feOffset " + (std::string { input_start } += previous) + std::string { input_end } + "\" result=\"r" + std::to_string(index) + "\"/><feOffset in=\"SourceGraphic\"/>";
        });
    };
    require_svg_refused(bytes_of(chain("in=\"", "")));
    require_svg_refused(bytes_of(chain("style=\"in:", "")));
    require_svg_refused(bytes_of(chain("style=\"fill:red; in : ", " ;opacity:1")));
    require_svg_refused(bytes_of(chain("style=\"style:in:", "")));

    // 한 입력을 두 번 적어도 적지 않은 다른 입력은 바로 앞의 결과다.
    require_svg_refused(bytes_of(filter_svg(5'000, [](int) { return std::string { R"(<feBlend in="SourceGraphic" style="in:SourceGraphic"/>)" }; })));

    // `style` 안에 다시 `style`을 적으면 모듈이 그만큼 재귀로 읽는다.
    const auto nested = [](const int count) {
        std::string text { "<rect width=\"4\" height=\"4\" style=\"" };
        for (int index { 0 }; index < count; ++index)
            text += "style:";
        return svg_with(text + "fill:#ff0000\"/>");
    };
    luil::image_decode_error error {};
    REQUIRE(luil::decode_svg_bytes(bytes_of(nested(16)), error).valid());
    REQUIRE(error.empty());
    require_svg_refused(bytes_of(nested(17)));
    require_svg_refused(bytes_of(nested(100'000)));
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

TEST_CASE("An svg that Skia would read differently from the check is refused", "[ui][image][svg]")
{
    // 상한을 재는 쪽과 그리는 쪽이 같은 글을 다르게 읽으면 상한을 비켜 간다. 사슬은 상한을 조금만 넘겨, 놓쳐도 stack이 넘치지는 않는다.
    const auto opens = [](const std::span<const std::uint8_t> bytes) {
        luil::image_decode_error error {};
        const bool valid { luil::decode_svg_bytes(bytes, error).valid() };
        REQUIRE(error.kind == (valid ? luil::image_decode_error_kind::none : luil::image_decode_error_kind::unsupported_format));
        return valid;
    };
    const auto opens_text = [&opens](const std::string& text) { return opens(bytes_of(text)); };
    const auto replaced = [](std::string text, const std::string_view from, const std::string_view to) {
        for (std::size_t found { text.find(from) }; found != std::string::npos; found = text.find(from, found + to.size()))
            text.replace(found, from.size(), to);
        return text;
    };
    const std::string uses { use_chain_svg(130, 1) };
    const std::string clips { clip_chain_svg(130) };
    const auto chain = [](const std::string_view step) { return filter_svg(40, [step](int) { return std::string { step }; }); };

    SECTION("bytes and references no reader accepts")
    {
        std::string text { svg_with(R"(<rect id="a" width="4" height="4"/>)") };
        REQUIRE(opens_text(text));
        CHECK(opens_text(replaced(text, "\"a\"", "\"a&#0;\"")) == false);
        CHECK(opens_text(replaced(text, "\"a\"", "\"a\" id=\"b\"")) == false);
        text.insert(text.find("\"a\"") + 2, 1, '\0');
        CHECK(opens_text(text) == false);
    }

    SECTION("a reference is followed however it is written")
    {
        CHECK(opens_text(replaced(uses, "href=\"#", "href=\"&#0000000000000000035;")) == false);
        CHECK(opens_text(replaced(uses, "href=\"#", "href=\"&#x00000000000000000023;")) == false);
        CHECK(opens_text(replaced(uses, "\"/>", ")x\"/>")) == false);
        CHECK(opens_text(replaced(uses, "xlink:href", "href=\"#none\" xlink:href")) == false);
        CHECK(opens_text(replaced(clips, "url(", "url (")) == false);
        CHECK(opens_text(replaced(replaced(clips, "id=\"a", "id=\"a'"), "url(#a", "url(#a'")) == false);

        // 빈칸뿐인 이름도 이름이다.
        std::string opened {};
        std::string closed {};
        for (int index { 0 }; index < 150; ++index)
        {
            opened += "<g>";
            closed += "</g>";
        }
        const std::string blank { svg_with("<defs><g id=\" \">" + opened + "<rect width=\"4\" height=\"4\"/>" + closed + "</g></defs>" + opened + "<use xlink:href=\"# \"/>" + closed) };
        CHECK(opens_text(blank) == false);
    }

    SECTION("names are compared in one encoding")
    {
        const std::string latin { R"(<?xml version="1.0" encoding="ISO-8859-1"?>)" + replaced(replaced(uses, "id=\"a", "id=\"\xE9"), "#a", "#&#xE9;") };
        CHECK(opens_text(latin) == false);
        CHECK(opens_text(R"(<?xml version="1.0" encoding="ISO-8859-1"?>)" + svg_with("<g id=\"\xE9\"><rect width=\"4\" height=\"4\"/></g>")));

        // UTF-16의 대리 쌍은 글자 하나다. 이름의 'a'를 그 쌍으로 바꾼다.
        std::vector<std::uint8_t> wide {};
        const std::string escaped { replaced(uses, "#a", "#&#x1F600;") };
        const std::vector<std::uint8_t> narrow { utf16_of(escaped) };
        for (std::size_t index { 0 }; index < narrow.size(); index += 2)
        {
            if (narrow[index] == 'a' && narrow[index - 2] == '"' && narrow[index - 4] == '=')
                wide.insert(wide.end(), { 0x3D, 0xD8, 0x00, 0xDE });
            else
                wide.insert(wide.end(), { narrow[index], narrow[index + 1] });
        }
        CHECK(opens(wide) == false);
    }

    SECTION("a document type cannot add attributes")
    {
        const std::string text { svg_with(R"(<defs><filter id="f"/></defs><rect width="4" height="4"/>)") };
        CHECK(opens_text("<!DOCTYPE svg [<!ATTLIST rect filter CDATA \"url(#f)\">]>" + text) == false);
        CHECK(opens_text("<!DOCTYPE svg [<!ELEMENT rect ANY><!ATTLIST svg xmlns:x CDATA #IMPLIED filter CDATA 'url(#f)'>]>" + text) == false);
        // 옛 도구가 이름 공간만 적은 것과, 흔한 공용 식별자는 열린다.
        CHECK(opens_text("<!DOCTYPE svg PUBLIC \"-//W3C//DTD SVG 1.1//EN\" \"http://www.w3.org/Graphics/SVG/1.1/DTD/svg11.dtd\">" + text));
        CHECK(opens_text("<!DOCTYPE svg [ <!ATTLIST svg xmlns:xlink CDATA #FIXED \"http://www.w3.org/1999/xlink\"> ]>" + text));
        CHECK(opens_text("<!DOCTYPE svg [ <!-- <!ATTLIST rect filter CDATA \"url(#f)\"> --> ]>" + text));
    }

    SECTION("only a primitive Skia knows breaks a filter chain")
    {
        REQUIRE(opens_text(chain(R"(<feOffset in="SourceGraphic" dx="0"/>)")));
        // 모르는 요소는 세워지지 않아 앞의 결과가 그대로 이어진다.
        for (const std::string_view ignored : { "feTile", "feDropShadow", "x:feOffset", "feFuncR", "feMergeNode", "title" })
        {
            CAPTURE(ignored);
            CHECK(opens_text(chain(R"(<feOffset dx="0"/><)" + std::string { ignored } + R"( in="SourceGraphic"/>)")) == false);
        }
        // 약속된 이름에 다른 글을 이으면 읽히지 않아 입력을 적지 않은 것과 같다.
        CHECK(opens_text(filter_svg(40, [](const int index) { return std::string { index == 0 ? R"(<feOffset in="SourceGraphic" result="SourceGraphicX"/>)" : R"(<feOffset in="SourceGraphicX"/>)" }; })) == false);
        CHECK(opens_text(chain(R"(<feOffset in=" " result=" "/><feOffset in="SourceGraphic"/>)")) == false);
    }

    SECTION("a style cannot carry what only an attribute may")
    {
        CHECK(opens_text(chain(R"(<feOffset in="r" result="r" style=";result:x"/><feOffset in="SourceGraphic"/>)")) == false);
        CHECK(opens_text(chain(R"(<feOffset in="r" result="r" style="result: "/><feOffset in="SourceGraphic"/>)")) == false);
        // 이름 곁의 ASCII가 아닌 글자를 떼어 내는지는 플랫폼에 달렸다.
        CHECK(opens_text(svg_with("<rect width=\"4\" height=\"4\" style=\"\xC3\xA9opacity:1\"/>")) == false);
        CHECK(opens_text(svg_with("<rect width=\"4\" height=\"4\" style=\"opacity:1\xC3\xA9\"/>")) == false);
        CHECK(opens_text(svg_with("<rect width=\"4\" height=\"4\" style=\"font-family:맑은 고딕;-inkscape-font-specification:맑은 고딕;opacity:1\"/>")));

        // 읽히지 않는 선언은 앞에 적은 윤곽을 바꾸지 못한다.
        std::string data {};
        for (int index { 0 }; index < 3000; ++index)
            data += (index == 0 ? "M" : "L") + std::to_string(2.0 + 1.9 * std::cos(6.283185307 * index / 3000)) + " " + std::to_string(2.0 + 1.9 * std::sin(6.283185307 * index / 3000));
        const auto clipped = [&data](const std::string_view style) {
            const std::string shape { "<path d=\"" + data + "Z\" style=\"" + std::string { style } + "\"/>" };
            return svg_with("<defs><clipPath id=\"c\">" + shape + shape + "</clipPath></defs><rect width=\"4\" height=\"4\" clip-path=\"url(#c)\"/>");
        };
        REQUIRE(opens_text(clipped("")) == false);
        CHECK(opens_text(clipped(";d:M0 0")) == false);
        CHECK(opens_text(clipped("d:none")) == false);
    }

    SECTION("a style declaration without a name or a value is refused")
    {
        // 모듈의 Debug 판은 길이가 0인 이름이나 값에서 프로세스를 끝낸다.
        const auto styled = [](const std::string_view style) { return svg_with("<rect width=\"4\" height=\"4\" style=\"" + std::string { style } + "\"/>"); };
        for (const std::string_view style : { "fill:;", "fill:", ":x", " :", "opacity:1;fill:;", "style:fill: ;", "style:;", "style::x", "style:fill;fill:;" })
        {
            CAPTURE(style);
            CHECK(opens_text(styled(style)) == false);
        }
        CHECK(opens_text("<?xml version=\"1.0\"?><svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 4 4\" style=\"fill:;\"/>") == false);
        // 빈칸만 있는 값은 길이가 0이 아니고, 이름 없는 선언의 뒤는 읽히지 않는다.
        for (const std::string_view style : { "", ";", "fill: ;", "fill;fill:;", ";fill:;", " :x;fill:;", "style: ;", "style:fill;opacity:1" })
        {
            CAPTURE(style);
            CHECK(opens_text(styled(style)));
        }
        // 모듈이 세우지 않는 요소와 그 안의 것은 `style`도 읽히지 않는다.
        CHECK(opens_text(svg_with(R"(<foreignObject><div style="color:;"/><g style="fill:;"/></foreignObject><x:note style="fill:;"/><rect width="4" height="4"/>)")));
        CHECK(opens_text(svg_with(R"(<g><a><text style="fill:;"/></a></g>)")) == false);
        // 안쪽 `style`이 비어 멈춰도 바깥의 다음 선언은 읽힌다.
        for (const std::string_view inner : { "style: ;", "style:fill;" })
        {
            CAPTURE(inner);
            const std::string text { filter_svg(40, [](int) { return std::string { R"(<feOffset dx="0"/>)" }; }) };
            CHECK(opens_text(replaced(text, "filter=\"url(#f)\"", "style=\"" + std::string { inner } + "filter:url(#f)\"")) == false);
        }
    }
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

TEST_CASE("Svg content whose work outgrows what is written is refused by count", "[ui][image][svg]")
{
    // 모두 요소 몇 개만큼의 일인가로 바꿔 `max_document_elements`에 더한다. 시간이 아니라 수로 본다.
    const auto opens = [](const std::string& text, const std::uint64_t limit = 0) {
        luil::image_decode_error error {};
        const bool valid { luil::decode_svg_bytes(bytes_of(text), { .max_document_elements = limit }, error).valid() };
        REQUIRE(error.kind == (valid ? luil::image_decode_error_kind::none : luil::image_decode_error_kind::unsupported_format));
        return valid;
    };

    SECTION("a filter result read twice at every step doubles the drawing")
    {
        for (const std::string_view primitive : { "feBlend", "feComposite", "feDisplacementMap", "feMerge" })
        {
            CAPTURE(primitive);
            const auto doubled = [primitive](const int length, const int users) {
                const auto step = [primitive](const int index) {
                    const std::string input { index == 0 ? std::string { "SourceGraphic" } : "r" + std::to_string(index - 1) };
                    const std::string open { "<" + std::string { primitive } + " result=\"r" + std::to_string(index) + "\"" };
                    if (primitive == "feMerge")
                        return open + "><feMergeNode in=\"" + input + "\"/><feMergeNode in=\"" + input + "\"/></feMerge>";
                    return open + " in=\"" + input + "\" in2=\"" + input + "\"/>";
                };
                std::string text { filter_svg(length, step) };
                for (int index { 1 }; index < users; ++index)
                    text.insert(text.rfind("</svg>"), R"svg(<rect width="4" height="4" filter="url(#f)"/>)svg");
                return text;
            };
            REQUIRE(opens(doubled(14, 1)));
            REQUIRE(opens(doubled(15, 1)) == false);
            REQUIRE(opens(doubled(31, 1)) == false);
            // 쓰는 요소마다 다시 그린다.
            REQUIRE(opens(doubled(10, 30)));
            REQUIRE(opens(doubled(10, 31)) == false);
        }
        // 이어받은 흐림은 앞의 것을 넓어진 면에 다시 그린다. 이은 수의 세제곱으로, 쓰는 요소마다 센다.
        const auto blurred = [](const int length, const int users) {
            std::string text { filter_svg(length, [](int) { return std::string { R"(<feGaussianBlur stdDeviation="60"/>)" }; }) };
            for (int index { 1 }; index < users; ++index)
                text.insert(text.rfind("</svg>"), R"svg(<rect width="4" height="4" filter="url(#f)"/>)svg");
            return text;
        };
        REQUIRE(opens(blurred(1, 3000)));
        REQUIRE(opens(blurred(1, 4000)) == false);
        REQUIRE(opens(blurred(3, 100)));
        REQUIRE(opens(blurred(8, 1)));
        REQUIRE(opens(blurred(8, 100)) == false);
        REQUIRE(opens(blurred(16, 1)) == false);
        REQUIRE(opens(blurred(31, 10)) == false);
        // 사이에 다른 것이 끼어도 이어진 것이고, 원본에서 갈라진 것은 이어지지 않는다.
        REQUIRE(opens(filter_svg(30, [](const int index) { return std::string { index % 2 == 0 ? R"(<feGaussianBlur stdDeviation="60"/>)" : R"(<feOffset dx="1"/>)" }; })));
        REQUIRE(opens(filter_svg(31, [](const int index) { return std::string { index % 2 == 0 ? R"(<feGaussianBlur stdDeviation="60"/>)" : R"(<feOffset dx="1"/>)" }; })) == false);
        REQUIRE(opens(filter_svg(100, [](int) { return std::string { R"(<feGaussianBlur in="SourceAlpha" stdDeviation="60"/>)" }; })));

        // 그림자를 겹친 filter는 갈래마다 흐림이 하나라, 많은 요소가 써도 열린다.
        const auto shadow = [](const int index) {
            return "<feGaussianBlur in=\"SourceAlpha\" stdDeviation=\"1\" result=\"b\"/><feBlend in2=\"" + (index == 0 ? "SourceGraphic" : "s" + std::to_string(index - 1)) + "\" result=\"s" + std::to_string(index) + "\"/>";
        };
        std::string shadows { filter_svg(20, shadow) };
        std::string users {};
        for (int index { 0 }; index < 1000; ++index)
            users += R"svg(<rect width="4" height="4" filter="url(#f)"/>)svg";
        shadows.insert(shadows.rfind("</svg>"), users);
        REQUIRE(opens(shadows));
    }

    SECTION("a morphology weighs far more than a blur")
    {
        // 반지름은 그릴 때의 픽셀로 정해져 문서로는 알 수 없다. 크기를 보지 않고 수로만 센다.
        const std::string dilate { R"(<feMorphology operator="dilate" radius="60"/>)" };
        const std::string blur { R"(<feGaussianBlur stdDeviation="60"/>)" };
        const auto used = [](const std::string& primitives, const int users) {
            std::string text { filter_svg(1, [&primitives](int) { return primitives; }) };
            for (int index { 1 }; index < users; ++index)
                text.insert(text.rfind("</svg>"), R"svg(<rect width="4" height="4" filter="url(#f)"/>)svg");
            return text;
        };
        const auto chained = [](const std::string& primitive, const int count) {
            std::string text {};
            for (int index { 0 }; index < count; ++index)
                text += primitive;
            return text;
        };
        // 하나씩 쓰는 요소의 수와, 이은 수의 경계다. 이은 것은 앞의 것을 넓어진 면에 다시 그려 세제곱으로 센다.
        REQUIRE(opens(used(dilate, 122)));
        REQUIRE(opens(used(dilate, 123)) == false);
        REQUIRE(opens(used(chained(dilate, 4), 1)));
        REQUIRE(opens(used(chained(dilate, 5), 1)) == false);
        REQUIRE(opens(used(chained(dilate, 3), 4)));
        REQUIRE(opens(used(chained(dilate, 3), 5)) == false);
        REQUIRE(opens(used(chained(dilate, 5), 1), 2'000'000));

        // 반지름을 어떻게 적든 같다.
        for (const std::string_view radius : { R"(radius="0.001")", R"(radius="0 1")", R"(radius="1,0")", R"(operator="erode" radius="9")", R"(style="radius:60")", R"(style="style:radius:60")", R"(radius="0" style="radius:60")", R"(radius="60" style="radius:0")" })
        {
            CAPTURE(radius);
            const std::string primitive { "<feMorphology " + std::string { radius } + "/>" };
            REQUIRE(opens(used(chained(primitive, 4), 1)));
            REQUIRE(opens(used(chained(primitive, 5), 1)) == false);
        }
        std::string scaled { used(chained(R"(<feMorphology radius="0.6"/>)", 5), 1) };
        scaled.insert(scaled.find("width"), R"(viewBox="0 0 0.04 0.04" )");
        REQUIRE(opens(scaled) == false);
        std::string transformed { used(chained(R"(<feMorphology radius="0.6"/>)", 5), 1) };
        transformed.insert(transformed.rfind("filter="), R"svg(transform="scale(100)" )svg");
        REQUIRE(opens(transformed) == false);
        // 반지름이 없거나 0이면 넓히거나 깎지 않는다.
        for (const std::string_view radius : { "", R"(radius="0")", R"(radius="0, 0.0")", R"(style="radius:0 0")" })
        {
            CAPTURE(radius);
            REQUIRE(opens(used(chained("<feMorphology " + std::string { radius } + "/>", 30), 1)));
        }

        // 나란한 것은 더한다. 사이에 다른 것이 끼어도 이어진 것이다.
        const auto beside = [](const int count) {
            std::string text {};
            std::string nodes {};
            for (int index { 0 }; index < count; ++index)
            {
                text += "<feMorphology in=\"SourceGraphic\" radius=\"9\" result=\"m" + std::to_string(index) + "\"/>";
                nodes += "<feMergeNode in=\"m" + std::to_string(index) + "\"/>";
            }
            return text + "<feMerge>" + nodes + "</feMerge>";
        };
        REQUIRE(opens(used(beside(122), 1)));
        REQUIRE(opens(used(beside(123), 1)) == false);
        // 마지막 결과로 이어지지 않는 것은 그려지지 않아 세지 않는다.
        REQUIRE(opens(used(beside(123) + R"(<feOffset in="SourceGraphic" dx="1"/>)", 1)));
        REQUIRE(opens(used(beside(123) + R"(<feFlood flood-color="#000"/>)", 1)));
        REQUIRE(opens(used(chained(dilate + R"(<feOffset dx="1"/>)", 5), 1)) == false);

        // 결과를 두 번씩 받으면 그때마다 다시 돈다.
        const auto doubled = [&dilate](const int length) {
            std::string text { dilate + R"(<feOffset dx="0" result="r"/>)" };
            for (int index { 0 }; index < length; ++index)
                text += R"(<feOffset in="r" dx="1" result="o"/><feBlend in="r" in2="o" result="r"/>)";
            return text;
        };
        REQUIRE(opens(used(doubled(6), 1)));
        REQUIRE(opens(used(doubled(7), 1)) == false);
        // 한 primitive가 같은 결과를 두 입력으로 받는 것은 한 번이다. 이름으로 받든 바로 앞의 것을 받든 같다.
        for (const std::string_view blend : { "<feBlend/>", R"(<feBlend in="m" in2="m"/>)", R"(<feBlend in="m"/>)", R"(<feMerge><feMergeNode in="m"/><feMergeNode/><feMergeNode in="m"/></feMerge>)" })
        {
            CAPTURE(blend);
            const std::string once { R"(<feMorphology radius="60" result="m"/>)" + std::string { blend } };
            REQUIRE(opens(used(once, 120)));
            REQUIRE(opens(used(once, 123)) == false);
        }

        // 흐림과 섞어 이은 것은 한 사슬이다. 따로 세면 넷과 넷이 저마다 상한 아래다.
        REQUIRE(opens(used(chained(blur, 4), 1)));
        REQUIRE(opens(used(chained(dilate, 4) + chained(blur, 4), 1)) == false);
        REQUIRE(opens(used(chained(blur, 4) + chained(dilate, 4), 1)) == false);
        REQUIRE(opens(used(chained(dilate + blur, 3), 1)));
        REQUIRE(opens(used(chained(dilate + blur, 4), 1)) == false);

        // 윤곽을 두르는 흔한 문서다. 요소마다 하나씩 쓰거나 묶음 하나에 셋을 잇는다.
        const std::string outline { R"(<feMorphology in="SourceAlpha" operator="dilate" radius="2" result="m"/><feFlood flood-color="#fff"/><feComposite in2="m" operator="in"/><feMerge><feMergeNode/><feMergeNode in="SourceGraphic"/></feMerge>)" };
        REQUIRE(opens(used(outline, 30)));
        REQUIRE(opens(svg_with("<defs><filter id=\"f\">" + chained(R"(<feMorphology operator="dilate" radius="2"/>)", 3) + "</filter></defs><g filter=\"url(#f)\"><rect width=\"4\" height=\"4\"/><rect width=\"2\" height=\"2\"/></g>")));

        // 디자인 도구가 번진 그림자를 내보내는 꼴이다. 카드마다 filter가 하나이고, 그림자마다 깎고 밀고 흐려 앞의 것 위에
        // 얹는다. `BackgroundImageFix`는 읽히지 않는 이름이라 첫 그림자의 `feBlend`는 두 입력이 같은 결과다.
        const auto cards = [](const int count, const int layers) {
            std::string content {};
            for (int card { 0 }; card < count; ++card)
            {
                std::string text { R"(<feFlood flood-opacity="0" result="BackgroundImageFix"/>)" };
                std::string below { "BackgroundImageFix" };
                for (int layer { 0 }; layer < layers; ++layer)
                {
                    const std::string shadow { "shadow" + std::to_string(layer) };
                    text += R"(<feColorMatrix in="SourceAlpha" type="matrix" values="0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 127 0" result="hard"/>)";
                    text += "<feMorphology in=\"SourceAlpha\" operator=\"erode\" radius=\"2\" result=\"" + shadow + "\"/>";
                    text += R"(<feOffset dy="4"/><feGaussianBlur stdDeviation="3"/><feComposite in2="hard" operator="out"/>)";
                    text += R"(<feColorMatrix type="matrix" values="0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0.1 0"/>)";
                    text += "<feBlend in2=\"" + below + "\" result=\"" + shadow + "\"/>";
                    below = shadow;
                }
                const std::string name { "card" + std::to_string(card) };
                content += "<filter id=\"" + name + "\">" + text + "<feBlend in=\"SourceGraphic\" in2=\"" + below + "\"/></filter>";
                content += "<g filter=\"url(#" + name + ")\"><rect width=\"4\" height=\"4\"/></g>";
            }
            return svg_with(content);
        };
        REQUIRE(opens(cards(40, 1)));
        REQUIRE(opens(cards(25, 2)));
    }

    SECTION("a blur whose result is received again is drawn again")
    {
        // 밀어 다시 받으면 Skia가 앞에 그린 것을 쓰지 못한다. 흐림 `length`개를 이은 결과를 받는다.
        const auto blurred = [](const int length) {
            std::string text {};
            for (int index { 1 }; index < length; ++index)
                text += R"(<feGaussianBlur stdDeviation="9"/>)";
            return text + R"(<feGaussianBlur stdDeviation="9" result="r"/>)";
        };
        const auto used = [](const std::string& primitives, const int users) {
            std::string text { "<defs><filter id=\"f\">" + primitives + "</filter></defs>" };
            for (int index { 0 }; index < users; ++index)
                text += R"svg(<rect width="4" height="4" filter="url(#f)"/>)svg";
            return svg_with(text);
        };
        const auto moved = [](const std::string& result, const int count) {
            std::string text { result };
            std::string nodes {};
            for (int index { 0 }; index < count; ++index)
            {
                const std::string name { "o" + std::to_string(index) };
                text += "<feOffset in=\"r\" dx=\"" + std::to_string(index) + "\" result=\"" + name + "\"/>";
                nodes += "<feMergeNode in=\"" + name + "\"/>";
            }
            return text + "<feMerge>" + nodes + "</feMerge>";
        };
        REQUIRE(opens(used(moved(blurred(1), 3424), 1)));
        REQUIRE(opens(used(moved(blurred(1), 3425), 1)) == false);
        REQUIRE(opens(used(moved(blurred(2), 472), 1)));
        REQUIRE(opens(used(moved(blurred(2), 473), 1)) == false);
        REQUIRE(opens(used(moved(blurred(3), 142), 1)));
        REQUIRE(opens(used(moved(blurred(3), 143), 1)) == false);

        // 단마다 밀어 원본과 합치면 단마다 두 배다. 첫 입력을 적지 않아 바로 앞의 것을 받는 것도 같다.
        for (const std::string_view step : { R"(<feOffset in="r" dx="1" result="o"/><feBlend in="r" in2="o" result="r"/>)", R"(<feOffset dx="1" result="o"/><feBlend in2="r" result="r"/>)" })
        {
            CAPTURE(step);
            const auto doubled = [step](const std::string& result, const int length) {
                std::string text { result };
                for (int index { 0 }; index < length; ++index)
                    text += step;
                return text;
            };
            REQUIRE(opens(used(doubled(blurred(1), 11), 1)));
            REQUIRE(opens(used(doubled(blurred(1), 12), 1)) == false);
            REQUIRE(opens(used(doubled(blurred(2), 8), 1)));
            REQUIRE(opens(used(doubled(blurred(2), 9), 1)) == false);
            REQUIRE(opens(used(doubled(blurred(3), 7), 1)));
            REQUIRE(opens(used(doubled(blurred(3), 8), 1)) == false);
        }

        // 모듈은 빈칸만 다른 이름을 다른 이름으로 읽는다. 뒤에 그런 이름을 적어 앞의 흐림을 가려도 거듭 받는 것으로 센다.
        const std::string hidden { blurred(1) + R"(<feOffset in="SourceGraphic" result="r "/>)" };
        REQUIRE(opens(used(moved(hidden, 3400), 1)));
        REQUIRE(opens(used(moved(hidden, 3425), 1)) == false);

        // 한 번만 받는 것은 흐림 하나의 값 그대로다. primitive 하나가 같은 결과를 여럿 받는 것과, 입력을 받지 않는
        // primitive가 사이에 낀 것과, 그림자마다 같은 이름을 다시 쓰는 것도 그렇다.
        REQUIRE(opens(used(blurred(1) + R"(<feOffset dx="1"/><feBlend in2="SourceGraphic"/>)", 3831)));
        REQUIRE(opens(used(blurred(1) + R"(<feOffset dx="1"/><feBlend in2="SourceGraphic"/>)", 3832)) == false);
        REQUIRE(opens(used(blurred(3) + R"(<feOffset dx="1"/><feBlend in2="SourceGraphic"/>)", 144)));
        REQUIRE(opens(used(blurred(1) + R"(<feMerge><feMergeNode in="r"/><feMergeNode in="r"/><feMergeNode in="r"/><feMergeNode in="r"/></feMerge>)", 2700)));
        REQUIRE(opens(used(R"(<feGaussianBlur in="SourceAlpha" stdDeviation="3"/><feOffset dy="2" result="o"/><feFlood flood-color="#000"/><feComposite in2="o" operator="in"/><feMerge><feMergeNode/><feMergeNode in="SourceGraphic"/></feMerge>)", 3000)));
        std::string shadows {};
        for (int index { 0 }; index < 6; ++index)
            shadows += "<feGaussianBlur in=\"SourceAlpha\" stdDeviation=\"3\" result=\"b\"/><feOffset in=\"b\" dy=\"2\" result=\"o\"/><feBlend in=\"o\" in2=\"" + std::string { index == 0 ? "SourceGraphic" : "s" } + "\" result=\"s\"/>";
        REQUIRE(opens(used(shadows, 3600)));
    }

    SECTION("noise weighs by its octaves")
    {
        const auto used = [](const std::string& primitives, const int users) {
            std::string text { "<defs><filter id=\"f\">" + primitives + "</filter></defs>" };
            for (int index { 0 }; index < users; ++index)
                text += R"svg(<rect width="4" height="4" filter="url(#f)"/>)svg";
            return svg_with(text);
        };
        const auto noise = [](const std::string_view octaves) {
            return "<feTurbulence type=\"turbulence\" baseFrequency=\"0.05\" " + std::string { octaves } + "/>";
        };
        REQUIRE(opens(used(noise(R"(numOctaves="3")"), 30)));
        REQUIRE(opens(used(noise(R"(numOctaves="255")"), 100)) == false);
        REQUIRE(opens(used(noise(R"(numOctaves="255")"), 61)));
        REQUIRE(opens(used(noise(R"(numOctaves="255")"), 62)) == false);
        // 흔한 수는 요소가 아주 많아야 닿는다.
        REQUIRE(opens(used(noise(R"(numOctaves="5")"), 3095)));
        REQUIRE(opens(used(noise(R"(numOctaves="5")"), 3096)) == false);
        // 모듈이 255로 읽거나, 거듭 적어 그렇게 읽을 수 있는 것이다. Skia는 255가 넘는 것을 그리지 않는다.
        for (const std::string_view octaves : { R"(numOctaves=" +255")", R"(numOctaves="255.9")", R"(numOctaves="255 9")", R"(numOctaves="255px")", R"(numOctaves="&#50;55")", R"(style="numOctaves:255")", R"(style="style:numOctaves:255")", R"(numOctaves="1" style="numOctaves:255")", R"(numOctaves="255" style="numOctaves:1")", R"(numOctaves="4000")" })
        {
            CAPTURE(octaves);
            REQUIRE(opens(used(noise(octaves), 61)));
            REQUIRE(opens(used(noise(octaves), 62)) == false);
        }
        // 읽히지 않는 것은 적지 않은 것과 같은 하나다.
        for (const std::string_view octaves : { "", R"(numOctaves="")", R"(numOctaves="many")", R"(numOctaves="-255")", R"(numOctaves="++255")", R"(numOctaves="99999999999")", R"(numoctaves="255")" })
        {
            CAPTURE(octaves);
            REQUIRE(opens(used(noise(octaves), 10'000)));
        }
        // 밀어 다시 받으면 잡음도 다시 셈한다.
        const auto moved = [](const int count) {
            std::string text { "<feTurbulence baseFrequency=\"0.05\" numOctaves=\"255\" result=\"r\"/>" };
            for (int index { 0 }; index < count; ++index)
                text += "<feOffset in=\"r\" dx=\"1\" result=\"o\"/><feBlend in=\"r\" in2=\"o\" result=\"r\"/>";
            return text;
        };
        REQUIRE(opens(used(moved(5), 1)));
        REQUIRE(opens(used(moved(6), 1)) == false);
    }

    SECTION("a filter that reads the paint draws its pattern again every time")
    {
        // 도형 `shapes`개짜리 pattern으로 칠한 요소 여럿이 filter 하나를 쓴다.
        const auto painted = [](const std::string& primitives, const int shapes, const int users, const std::string_view paint = "fill", const std::string_view filter = {}) {
            const std::string with_pattern { std::string { paint } + "=\"url(#p)\"" };
            std::string text { "<defs><pattern id=\"p\" width=\"4\" height=\"4\">" };
            for (int index { 0 }; index < shapes; ++index)
                text += R"(<rect width="1" height="1"/>)";
            text += "</pattern><filter id=\"f\" " + std::string { filter } + ">" + primitives + "</filter></defs>";
            for (int index { 0 }; index < users; ++index)
                text += "<rect width=\"4\" height=\"4\" filter=\"url(#f)\" " + (filter.empty() && primitives.find("url(#p)") == std::string::npos ? with_pattern : std::string {}) + "/>";
            return svg_with(text);
        };
        // 한 번 받는 filter는 요소마다 pattern 한 벌이다. 칠을 받지 않는 filter와 같다.
        for (const std::string_view input : { "SourceGraphic", "FillPaint", "StrokePaint" })
        {
            CAPTURE(input);
            const std::string once { "<feOffset in=\"" + std::string { input } + "\"/>" };
            REQUIRE(opens(painted(once, 99, 96), 10'000));
            REQUIRE(opens(painted(once, 99, 97), 10'000) == false);
        }
        // 두 입력이 다 칠이거나, 칠과 요소 자신이면 두 벌이다.
        for (const std::string_view inputs : { "in=\"FillPaint\" in2=\"FillPaint\"", "in=\"StrokePaint\" in2=\"FillPaint\"", "in=\"FillPaint\" in2=\"SourceGraphic\"", "in2=\"FillPaint\"" })
        {
            CAPTURE(inputs);
            const std::string twice { "<feBlend " + std::string { inputs } + "/>" };
            REQUIRE(opens(painted(twice, 99, 48), 10'000));
            REQUIRE(opens(painted(twice, 99, 49), 10'000) == false);
            REQUIRE(opens(painted(twice, 99, 48, "stroke"), 10'000));
            REQUIRE(opens(painted(twice, 99, 49, "stroke"), 10'000) == false);
        }
        // 앞의 것을 두 번씩 받는 사슬은 칠도 단마다 두 배로 그린다. 칠을 요소가 정하든 filter나 primitive가 정하든 같다.
        const auto doubled = [](const int length, const std::string_view paint = {}) {
            std::string text { "<feOffset in=\"FillPaint\" result=\"r\" " + std::string { paint } + "/>" };
            for (int index { 0 }; index < length; ++index)
                text += R"(<feBlend in="r" in2="r" result="r"/>)";
            return text;
        };
        REQUIRE(opens(painted(doubled(6), 999, 1), 100'000));
        REQUIRE(opens(painted(doubled(7), 999, 1), 100'000) == false);
        REQUIRE(opens(painted(doubled(6, "fill=\"url(#p)\""), 999, 1), 100'000));
        REQUIRE(opens(painted(doubled(7, "fill=\"url(#p)\""), 999, 1), 100'000) == false);
        REQUIRE(opens(painted(doubled(6), 999, 1, "fill", "fill=\"url(#p)\""), 100'000));
        REQUIRE(opens(painted(doubled(7), 999, 1, "fill", "fill=\"url(#p)\""), 100'000) == false);
        REQUIRE(opens(painted(doubled(9), 999, 1)));
        REQUIRE(opens(painted(doubled(10), 999, 1)) == false);
        // 칠을 받으면 앞에서 이어지던 것이 끊긴다.
        std::string apart {};
        for (int index { 0 }; index < 100; ++index)
            apart += R"(<feBlend in="FillPaint" in2="FillPaint"/>)";
        REQUIRE(opens(painted(apart, 1, 1)));
    }

    SECTION("a gradient inherited from a group counts for every shape like one written on each")
    {
        // 정지점 `stops`개의 gradient를 도형 `rects`개에 칠한다. 묶음에 한 번 적으나 도형마다 적으나 같다.
        const auto painted = [](const std::string_view kind, const std::string_view paint, const int stops, const int rects, const bool grouped, const bool linked = false) {
            std::string text { "<" + std::string { kind } + " id=\"g\">" };
            for (int index { 0 }; index < stops; ++index)
                text += R"(<stop offset="0.5" stop-color="#ff0000"/>)";
            text += "</" + std::string { kind } + ">";
            if (linked)
                text += "<" + std::string { kind } + " id=\"h\" xlink:href=\"#g\"/>";
            const std::string written { " " + std::string { paint } + "=\"url(#" + (linked ? "h" : "g") + ")\"" };
            text += "<g" + (grouped ? written : std::string {}) + ">";
            for (int index { 0 }; index < rects; ++index)
                text += R"(<rect width="4" height="4")" + (grouped ? std::string {} : written) + "/>";
            return svg_with(text + "</g>");
        };
        for (const std::string_view kind : { "linearGradient", "radialGradient" })
        {
            for (const std::string_view paint : { "fill", "stroke" })
            {
                for (const bool grouped : { false, true })
                {
                    CAPTURE(kind, paint, grouped);
                    REQUIRE(opens(painted(kind, paint, 98, 98, grouped), 10'000));
                    REQUIRE(opens(painted(kind, paint, 98, 99, grouped), 10'000) == false);
                    REQUIRE(opens(painted(kind, paint, 97, 98, grouped, true), 10'000));
                    REQUIRE(opens(painted(kind, paint, 97, 99, grouped, true), 10'000) == false);
                }
            }
        }
    }

    SECTION("what a reference repeats counts by its size")
    {
        // 부르는 것도 `<defs>`에 두어 세기만 하고 그리지 않는다. 이 시험 프로그램에는 글꼴이 없어 글을 그리지 못한다.
        const auto used = [](const std::string& defined, const int users) {
            std::string text { "<defs>" + defined };
            for (int index { 0 }; index < users; ++index)
                text += R"(<use xlink:href="#t"/>)";
            return svg_with(text + "</defs>");
        };
        const auto repeated = [](const std::string_view part, const int count) {
            std::string text {};
            for (int index { 0 }; index < count; ++index)
                text += part;
            return text;
        };
        // 글자 99개와 좌표 792개는 저마다 요소 99개만큼이다. 붙여 적은 수도 하나씩 센다.
        const std::string cases[] {
            "<text id=\"t\">" + std::string(99, 'a') + "</text>",
            "<path id=\"t\" d=\"M0 0" + repeated("L1 1", 395) + "\"/>",
            "<path id=\"t\" d=\"M0 0" + repeated("l.5.5", 395) + "\"/>",
            "<path id=\"t\" d=\"M0 0" + repeated("l-1-1", 395) + "\"/>",
            "<path id=\"t\" style=\"d:M0 0" + repeated("L1 1", 395) + "\"/>",
            "<polyline id=\"t\" points=\"" + repeated("1 1 ", 396) + "\"/>",
        };
        for (const std::string& defined : cases)
        {
            CAPTURE(defined.substr(0, 32));
            REQUIRE(opens(used(defined, 98), 10'000));
            REQUIRE(opens(used(defined, 99), 10'000) == false);
        }
        // 작은 글은 글자만큼만 늘고, 작은 경로는 요소 하나 그대로다.
        REQUIRE(opens(used("<text id=\"t\">abc</text>", 1'900), 10'000));
        REQUIRE(opens(used("<path id=\"t\" d=\"M0 0L1 1L2 0\"/>", 4'000), 10'000));
    }

    SECTION("a dash list counts for every shape that inherits it")
    {
        // 획을 칠하는 도형마다 목록 전체를 다시 짓는다. 묶음에 적어 이어받는 것과 도형마다 적는 것의 판정이 같다.
        const auto listed = [](const int count, const std::string_view number = "3") {
            std::string text {};
            for (int index { 0 }; index < count; ++index)
                text += std::string { number } + " ";
            return text;
        };
        const auto rects = [](const std::string& attributes, const int count) {
            std::string text {};
            for (int index { 0 }; index < count; ++index)
                text += R"(<rect width="2" height="2")" + attributes + "/>";
            return text;
        };
        // 수 80개는 도형마다 요소 열 개만큼이다.
        const std::string values { listed(80) };
        const std::string lists[] {
            " stroke=\"#000\" stroke-dasharray=\"" + values + "\"",
            " stroke=\"#000\" style=\"stroke-dasharray:" + values + "\"",
            // 모듈은 숫자가 없는 이 낱말들도 수로 읽는다.
            " stroke=\"#000\" stroke-dasharray=\"" + listed(80, "nan") + "\"",
            " stroke=\"#000\" stroke-dasharray=\"" + listed(80, "Inf") + "\"",
            " stroke=\"#000\" stroke-dasharray=\"" + listed(80, "-INFINITY") + "\"",
        };
        for (const std::string& list : lists)
        {
            CAPTURE(list.substr(0, 40));
            const auto grouped = [&](const int count) { return svg_with("<g" + list + ">" + rects("", count) + "</g>"); };
            const auto each = [&](const int count) { return svg_with(rects(list, count)); };
            const auto reused = [&](const int count) {
                std::string text { "<defs><rect id=\"r\" width=\"2\" height=\"2\"/></defs><g" + list + ">" };
                for (int index { 0 }; index < count; ++index)
                    text += R"(<use xlink:href="#r"/>)";
                return svg_with(text + "</g>");
            };
            REQUIRE(opens(grouped(908), 10'000));
            REQUIRE(opens(grouped(910), 10'000) == false);
            REQUIRE(opens(each(908), 10'000));
            REQUIRE(opens(each(910), 10'000) == false);
            // `use`로 되풀이해도 곱한다.
            REQUIRE(opens(reused(820), 10'000));
            REQUIRE(opens(reused(840), 10'000) == false);
        }
        // 이어받는 속성을 바꾸는 묶음을 겹치면 단마다 목록을 따로 든다. 도형이 하나여도 겹친 만큼 센다.
        const auto nested = [&](const int depth) {
            std::string text { "<g stroke=\"#000\" stroke-dasharray=\"" + listed(800) + "\">" };
            for (int index { 0 }; index < depth; ++index)
                text += index % 2 == 0 ? R"(<g fill="#111">)" : R"(<g fill="#222">)";
            text += R"(<rect width="2" height="2"/>)";
            for (int index { 0 }; index < depth; ++index)
                text += "</g>";
            return svg_with(text + "</g>");
        };
        REQUIRE(opens(nested(40), 10'000));
        REQUIRE(opens(nested(120), 10'000) == false);
        // 짧은 목록과 `none`·`inherit`는 도형이 많아도 더하지 않는다.
        for (const std::string_view value : { "3 3", "4 2 1 2", "1,2,3,4,5,6,7", "nan nan inf", "none", "inherit" })
        {
            CAPTURE(value);
            REQUIRE(opens(svg_with("<g stroke=\"#000\" stroke-dasharray=\"" + std::string { value } + "\">" + rects("", 9'000) + "</g>"), 10'000));
        }
    }

    SECTION("preserved white space counts like letters")
    {
        // 부르는 것도 `<defs>`에 두어 글을 그리지 않는다.
        const auto used = [](const std::string& defined, const int users) {
            std::string text { "<defs>" + defined };
            for (int index { 0 }; index < users; ++index)
                text += R"(<use xlink:href="#t"/>)";
            return svg_with(text + "</defs>");
        };
        const std::string blank(99, ' ');
        const std::string preserve { R"( xml:space="preserve")" };
        std::string broken {};
        for (int index { 0 }; index < 33; ++index)
            broken += "\n\t ";
        for (const std::string& content : { blank, broken })
        {
            const std::string defined { "<text id=\"t\"" + preserve + ">" + content + "</text>" };
            REQUIRE(opens(used(defined, 98), 10'000));
            REQUIRE(opens(used(defined, 99), 10'000) == false);
        }
        for (const std::string& defined : {
                 "<text id=\"t\"" + preserve + "><![CDATA[" + blank + "]]></text>",
                 "<text id=\"t\"><tspan" + preserve + ">" + blank + "</tspan></text>",
             })
        {
            CAPTURE(defined.substr(0, 48));
            REQUIRE(opens(used(defined, 90), 10'000));
            REQUIRE(opens(used(defined, 110), 10'000) == false);
        }
        // 모듈은 글을 바로 품은 요소의 것만 본다. 조상에 적은 것은 빈칸을 접으므로 세지 않는다.
        for (const std::string& defined : {
                 "<text id=\"t\">" + blank + "</text>",
                 "<text id=\"t\"" + preserve + "><tspan>" + blank + "</tspan></text>",
                 "<g" + preserve + "><text id=\"t\">" + blank + "</text></g>",
             })
        {
            CAPTURE(defined.substr(0, 48));
            REQUIRE(opens(used(defined, 200), 10'000));
        }
        // 줄마다 들여 적은 글은 글자만큼이다.
        std::string indented { "<text id=\"t\">" };
        for (int index { 0 }; index < 50; ++index)
            indented += "\n                                        <tspan>a</tspan>";
        REQUIRE(opens(used(indented + "\n</text>", 90), 10'000));
        // 자르는 윤곽에는 빈칸이 들지 않는다.
        REQUIRE(opens(svg_with("<defs><clipPath id=\"c\"><text" + preserve + ">" + std::string(5'000, ' ') + "</text></clipPath></defs>"), 10'000));
    }

    SECTION("the position lists of a text count by their numbers")
    {
        // 부르는 것도 `<defs>`에 두어 글을 그리지 않는다.
        const auto used = [](const std::string& defined, const int users) {
            std::string text { "<defs>" + defined };
            for (int index { 0 }; index < users; ++index)
                text += R"(<use xlink:href="#t"/>)";
            return svg_with(text + "</defs>");
        };
        const auto listed = [](const int count) {
            std::string text {};
            for (int index { 0 }; index < count; ++index)
                text += "1 ";
            return text;
        };
        // 수 792개는 요소 99개만큼이다.
        const std::string values { listed(792) };
        // 모듈은 숫자가 없는 `nan`도 수로 읽는다.
        std::string named {};
        for (int index { 0 }; index < 792; ++index)
            named += "nan ";
        for (const std::string& defined : {
                 "<text id=\"t\" x=\"" + values + "\"/>",
                 "<text id=\"t\" y=\"" + values + "\"/>",
                 "<text id=\"t\" dx=\"" + values + "\"/>",
                 "<text id=\"t\" dy=\"" + values + "\"/>",
                 "<text id=\"t\" rotate=\"" + values + "\"/>",
                 "<text id=\"t\" style=\"x:" + values + "\"/>",
                 "<text id=\"t\" x=\"" + named + "\"/>",
                 "<text id=\"t\" rotate=\"" + named + "\"/>",
                 "<text id=\"t\" x=\"" + listed(200) + "\" y=\"" + listed(200) + "\" dx=\"" + listed(200) + "\" dy=\"" + listed(96) + "\" rotate=\"" + listed(96) + "\"/>",
             })
        {
            CAPTURE(defined.substr(0, 48));
            REQUIRE(opens(used(defined, 98), 10'000));
            REQUIRE(opens(used(defined, 99), 10'000) == false);
        }
        for (const std::string_view child : { "tspan", "textPath" })
        {
            CAPTURE(child);
            const std::string defined { "<text id=\"t\"><" + std::string { child } + " x=\"" + values + "\"/></text>" };
            REQUIRE(opens(used(defined, 90), 10'000));
            REQUIRE(opens(used(defined, 110), 10'000) == false);
        }
        // 짧은 목록은 더하지 않고, 글이 아닌 요소의 `x`는 세지 않는다.
        REQUIRE(opens(used(R"(<text id="t" x="1 2 3" y="4 5" dx="1" rotate="1">abc</text>)", 1'900), 10'000));
        REQUIRE(opens(used("<rect id=\"t\" width=\"2\" height=\"2\" x=\"" + values + "\"/>", 4'000), 10'000));
    }

    SECTION("a picture address that is not embedded counts by its length")
    {
        const auto used = [](const std::string& defined, const int users) {
            std::string text { "<defs>" + defined };
            for (int index { 0 }; index < users; ++index)
                text += R"(<use xlink:href="#t"/>)";
            return svg_with(text + "</defs>");
        };
        const auto picture = [](const std::string& address) {
            return "<image id=\"t\" width=\"2\" height=\"2\" xlink:href=\"" + address + "\"/>";
        };
        // 99 KiB의 주소는 요소 99개만큼이다. 경로를 가르는 글자가 플랫폼마다 달라 둘 다 본다. 표식은 `data:` 그대로만
        // 품은 것이다.
        const std::string padding(99 * 1024, 'x');
        for (const std::string& address : { padding + "/a", padding + "\\a", "https://host/" + padding, "DATA:" + padding })
        {
            CAPTURE(address.substr(0, 16));
            REQUIRE(opens(used(picture(address), 98), 10'000));
            REQUIRE(opens(used(picture(address), 99), 10'000) == false);
        }
        // `feImage`도 같은 길이다. 그 filter를 쓰는 도형마다 센다.
        const auto filtered = [](const std::string& address, const int users) {
            std::string text { "<filter id=\"f\"><feImage xlink:href=\"" + address + "\"/></filter>" };
            for (int index { 0 }; index < users; ++index)
                text += R"svg(<rect width="2" height="2" filter="url(#f)"/>)svg";
            return svg_with(text);
        };
        REQUIRE(opens(filtered(padding + "/a", 90), 10'000));
        REQUIRE(opens(filtered(padding + "/a", 110), 10'000) == false);
        // 짧은 주소, 품은 그림, 문서 안의 이름, 그림이 아닌 요소의 주소는 더하지 않는다.
        REQUIRE(opens(used(picture("pictures/photo.png"), 4'000), 10'000));
        for (const std::string& defined : {
                 picture("data:image/png;base64," + padding),
                 picture("  data:image/png;base64," + padding),
                 picture("#" + padding),
                 "<a id=\"t\" xlink:href=\"" + padding + "\"/>",
             })
        {
            CAPTURE(defined.substr(0, 48));
            REQUIRE(opens(used(defined, 200), 10'000));
        }
    }

    const auto clipped = [](const std::string& content, const int users = 1) {
        std::string text { "<defs><clipPath id=\"c\">" + content + "</clipPath></defs>" };
        for (int index { 0 }; index < users; ++index)
            text += R"svg(<rect width="4" height="4" clip-path="url(#c)"/>)svg";
        return svg_with(text);
    };
    const auto ring = [](const int points) {
        std::string data {};
        for (int index { 0 }; index < points; ++index)
        {
            const double angle { 6.283185307 * index / points };
            data += (index == 0 ? "M" : "L") + std::to_string(2.0 + 1.9 * std::cos(angle)) + " " + std::to_string(2.0 + 1.9 * std::sin(angle));
        }
        return data + "Z";
    };

    SECTION("clip outlines are joined one after another")
    {
        const auto tiles = [&clipped](const int count, const int users = 1) {
            std::string content {};
            for (int index { 0 }; index < count; ++index)
                content += "<rect x=\"" + std::to_string(index % 25 * 5) + "\" y=\"" + std::to_string(index / 25 * 5) + "\" width=\"4\" height=\"4\"/>";
            return clipped(content, users);
        };
        REQUIRE(opens(tiles(85), 10000));
        REQUIRE(opens(tiles(86), 10000) == false);
        REQUIRE(opens(tiles(1000)) == false);
        // 자르는 요소마다 다시 합친다.
        REQUIRE(opens(tiles(20, 60), 10000));
        REQUIRE(opens(tiles(20, 90), 10000) == false);

        // 부르거나 묶거나 `style`에 적어도 같은 윤곽이다.
        const std::string shape { "<path d=\"" + ring(1000) + "\"/>" };
        REQUIRE(opens(clipped(shape), 10000));
        REQUIRE(opens(clipped(shape + shape), 10000) == false);
        const std::string defined { "<defs>" + ("<path id=\"p\" style=\"fill:red;d:" + ring(1000)) + "\"/></defs>" };
        const auto with_definition = [&defined](std::string text) { return text.insert(text.find("<defs>"), defined); };
        REQUIRE(opens(with_definition(clipped(R"(<use xlink:href="#p"/>)")), 10000));
        REQUIRE(opens(with_definition(clipped(R"(<g><use xlink:href="#p"/></g><use xlink:href="#p"/>)")), 10000) == false);
    }

    SECTION("crossing outlines cost far more than the points alone")
    {
        // 가로로 오가는 선과 세로로 오가는 선이 한 경로에 있다. 점의 수는 같고 가로지르는 자리만 다르다.
        const auto comb = [](const int teeth, const bool crossed) {
            std::string data { "M0 0" };
            for (int index { 0 }; index < teeth; ++index)
                data += (index % 2 == 0 ? "H100V" : "H0V") + std::to_string(index + 1);
            data += "H0V0";
            for (int index { 0 }; index < teeth; ++index)
                data += (index % 2 == 0 ? (crossed ? "V1000H" : "V-900H") : "V0H") + std::to_string(index * 100.0 / teeth);
            return "<path d=\"" + data + "\"/>";
        };
        REQUIRE(opens(clipped(comb(600, false))));
        REQUIRE(opens(clipped(comb(600, true))) == false);

        // 글자는 놓인 자리를 재지 않아 모두 겹친 것으로 본다. 이 시험 프로그램에는 글꼴이 없어 거절만 본다.
        REQUIRE(opens(clipped("<text>" + std::string(2000, 'a') + "</text>")) == false);
        REQUIRE(opens(clipped("<text><tspan><![CDATA[" + std::string(2000, 'a') + "]]></tspan></text>")) == false);

        // 떨어져 놓인 것을 알면 서로 가로지르지 않는 것으로 본다. 모르면 모두 가로지르는 것으로 본다.
        const std::string data { ring(600) };
        const auto beside = [&data, &clipped](const std::string_view transform) {
            return clipped("<path d=\"" + data + "\"/><path transform=\"" + std::string { transform } + "\" d=\"" + data + "\"/>");
        };
        REQUIRE(opens(beside("translate(5 0)")));
        REQUIRE(opens(beside("matrix(1,0,0,1,0,5)")));
        REQUIRE(opens(beside("translate(1 0)")) == false);
        for (const std::string_view transform : { "rotate(0) translate(5 0)", "rotate(90 2 2) translate(5 0)", "translate(5 0),rotate(0)", " skewX( 0 )\tskewY(0) translate(5,0), ", "translate(2 0)scale(1)translate(3 0)" })
        {
            CAPTURE(transform);
            REQUIRE(opens(beside(transform)));
        }
        // 돌려도 겹쳐 있으면 겹친 것이다.
        REQUIRE(opens(beside("rotate(45 2 2)")) == false);
        // 읽지 못하는 변환이 하나라도 있으면 어디에 놓이는지 모르는 것이다. 빈칸 뒤의 쉼표는 모듈도 읽지 못한다.
        for (const std::string_view transform : { "turn(0) translate(5 0)", "translate(5 0) rotate(0 2)", "translate(5 0 0)", "matrix(1 0 0 1 5)", "skewX() translate(5 0)", "translate(5 0) rotate(0", "translate(5 0) deg", "translate(5 0) , rotate(0)" })
        {
            CAPTURE(transform);
            REQUIRE(opens(beside(transform)) == false);
        }
    }

    SECTION("letters turned one by one do not cross each other")
    {
        // 글자마다 따로 돌려 놓은 로고다. 글자는 바깥 윤곽과 구멍 하나다.
        const auto logo = [&clipped](const int letters, const int points, const std::string& step) {
            std::string content {};
            for (int letter { 0 }; letter < letters; ++letter)
            {
                std::string data {};
                for (int index { 0 }; index < points; ++index)
                {
                    const bool hole { index >= points * 3 / 4 };
                    const int count { hole ? points - points * 3 / 4 : points * 3 / 4 };
                    const int place { hole ? index - points * 3 / 4 : index };
                    const double angle { 6.283185307 * place / count };
                    const double radius { hole ? 2.0 : 7.0 + place % 2 };
                    data += (place == 0 ? (hole ? "ZM" : "M") : "L") + std::to_string(letter * 20.0 + radius * std::cos(angle)) + " " + std::to_string(radius * std::sin(angle));
                }
                content += "<path transform=\"" + step + "rotate(" + std::to_string(letter % 7 * 5 - 15) + " " + std::to_string(letter * 20) + " 0)\" d=\"" + data + "Z\"/>";
            }
            return clipped(content);
        };
        REQUIRE(opens(logo(22, 77, "")));
        REQUIRE(opens(logo(58, 38, "")));
        REQUIRE(opens(logo(58, 38, "turn(0) ")) == false);
    }

    SECTION("a clip walks again over what it crossed before")
    {
        // 톱니 둘이 엇갈린 뒤에 떨어진 작은 사각형들이 온다.
        const auto teeth = [](const int count, const bool upright) {
            std::string data {};
            for (int index { 0 }; index < count; ++index)
            {
                const double start { 280.0 * index / count };
                const double end { start + 126.0 / count };
                for (const auto& [along, across] : { std::pair { -2.0, start }, std::pair { 280.0, start }, std::pair { 280.0, end }, std::pair { -2.0, end } })
                    data += (data.empty() ? "M" : "L") + std::to_string(upright ? across : along) + " " + std::to_string(upright ? along : across);
            }
            return data + (upright ? "L280 -4L0 -4Z" : "L-4 280L-4 0Z");
        };
        const auto crossed = [&clipped, &teeth](const int count, const int boxes, const std::string_view group = "") {
            std::string content { "<path d=\"" + teeth(count, false) + "\"/><path d=\"" + teeth(count, true) + "\"/>" };
            if (group.empty() == false)
                content = "<g " + std::string { group } + ">" + content + "</g>";
            for (int index { 0 }; index < boxes; ++index)
                content += "<rect x=\"" + std::to_string(600 + index * 10) + "\" width=\"5\" height=\"5\"/>";
            return clipped(content);
        };
        REQUIRE(opens(crossed(60, 0)));
        REQUIRE(opens(crossed(60, 50)) == false);
        REQUIRE(opens(crossed(60, 50, "transform=\"rotate(3)\"")) == false);
        REQUIRE(opens(crossed(20, 20)));

        // 한 경로가 같은 윤곽을 거듭 지나면 변마다 모두 만난다. 저마다 한 요소면 하나씩 합쳐 줄어든다.
        const auto rounds = [](const int count) {
            std::string data {};
            for (int index { 0 }; index < count; ++index)
                data += "M1 1L4 2L3 4L0 3Z";
            return "<path d=\"" + data + "\"/>";
        };
        REQUIRE(opens(clipped(rounds(10))));
        REQUIRE(opens(clipped(rounds(60))) == false);
        REQUIRE(opens(clipped(rounds(1), 60)));
    }

    SECTION("ordinary clips open")
    {
        REQUIRE(opens(clipped(R"(<rect width="4" height="4"/>)", 10000)));
        REQUIRE(opens(clipped("<path d=\"" + ring(3000) + "\"/>")));
        std::string circles {};
        for (int index { 0 }; index < 40; ++index)
            circles += "<circle cx=\"" + std::to_string(index % 5) + "\" cy=\"" + std::to_string(index % 7) + "\" r=\"2\"/>";
        REQUIRE(opens(clipped(circles)));
    }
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

    // merge가 받는 선끼리 견주는 동안에도 묻는다.
    std::string shapes {};
    for (const int top : { 0, 5000 })
    {
        std::string points {};
        for (int index { 0 }; index < 3000; ++index)
            points += (index == 0 ? "[" : ",[") + std::to_string(index % 2 * 1000) + "," + std::to_string(top + index) + "]";
        shapes += R"({"ty":"sh","ks":{"a":0,"k":{"c":true,"v":[)" + points + R"(],"i":[],"o":[]}}},)";
    }
    const std::string crowded { R"({"v":"5.7.0","fr":10,"ip":0,"op":10,"w":4,"h":4,"layers":[{"ty":4,"ind":1,"ip":0,"op":10,"st":0,"ks":{},"shapes":[)" + shapes + R"({"ty":"mm","mm":2},{"ty":"fl","c":{"a":0,"k":[1,0,0,1]},"o":{"a":0,"k":100}}]}]})" };
    const auto all { std::make_shared<int>(0) };
    error = {};
    static_cast<void>(luil::decode_lottie_bytes(bytes_of(crowded), { .cancelled = cancel_after(all, 1000) }, error));
    REQUIRE(error.kind != luil::image_decode_error_kind::cancelled);
    REQUIRE(*all > 5);
    for (int after { 0 }; after < 5; ++after)
    {
        CAPTURE(after);
        const auto asked { std::make_shared<int>(0) };
        luil::image_decode_error cancelled {};
        REQUIRE(luil::decode_lottie_bytes(bytes_of(crowded), { .cancelled = cancel_after(asked, after) }, cancelled).valid() == false);
        REQUIRE(cancelled.kind == luil::image_decode_error_kind::cancelled);
        REQUIRE(*asked <= after + 2);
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

    // 레이어 `count`개가 나란한 문서다. `layer`는 번호를 받아 레이어의 끝에 더할 글을 짓는다.
    [[nodiscard]] std::string layered_lottie(const int count, const std::function<std::string(int index)>& layer)
    {
        std::string text { lottie_head };
        text += R"("layers":[)";
        for (int index { 1 }; index <= count; ++index)
            text += (index == 1 ? "{" : ",{") + ("\"ind\":" + std::to_string(index)) + layer(index) + R"(,"ty":1,"sc":"#ff0000","sw":4,"sh":4,"ip":0,"op":10,"st":0,"ks":{}})";
        return text + "]}";
    }

    // 레이어마다 다음 레이어를 부모로 삼은 사슬이다. 부모는 `count - 1`번 이어진다.
    [[nodiscard]] std::string parented_lottie(const int count)
    {
        return layered_lottie(count, [count](const int index) { return index < count ? ",\"parent\":" + std::to_string(index + 1) : std::string {}; });
    }

    // 사각형 하나 뒤에 `item`을 `count`번 나란히 적은 모양 레이어다.
    [[nodiscard]] std::string shaped_lottie(const int count, const std::string_view item)
    {
        std::string text { lottie_head };
        text += R"("layers":[{"ty":4,"ind":1,"ip":0,"op":10,"st":0,"ks":{},"shapes":[{"ty":"rc","p":{"a":0,"k":[2,2]},"s":{"a":0,"k":[4,4]},"r":{"a":0,"k":0}})";
        for (int index { 0 }; index < count; ++index)
            (text += ",") += item;
        return text + R"(,{"ty":"fl","c":{"a":0,"k":[1,0,0,1]},"o":{"a":0,"k":100}}]}]})";
    }

    // 단색 레이어 하나에 효과를 `count`개 나란히 건 문서다.
    [[nodiscard]] std::string affected_lottie(const int count, const std::string_view effect)
    {
        return layered_lottie(1, [count, effect](int) {
            std::string text { R"(,"ef":[)" };
            for (int index { 0 }; index < count; ++index)
                (text += index == 0 ? "" : ",") += effect;
            return text + "]";
        });
    }

    // 단색 레이어 하나에 그림자 스타일을 `count`개 나란히 건 문서다.
    [[nodiscard]] std::string styled_lottie(const int count)
    {
        return layered_lottie(1, [count](int) {
            std::string text { R"(,"sy":[)" };
            for (int index { 0 }; index < count; ++index)
            {
                text += index == 0 ? "" : ",";
                text += R"({"ty":1,"c":{"a":0,"k":[0,0,0,1]},"o":{"a":0,"k":50},"a":{"a":0,"k":120},"s":{"a":0,"k":1},"d":{"a":0,"k":1},"ch":{"a":0,"k":0},"bm":{"a":0,"k":1},"no":{"a":0,"k":0},"lc":{"a":0,"k":0}})";
            }
            return text + "]";
        });
    }

    // 레이어를 무늬로 깔아 다시 그리는 효과와, 표현식이 읽을 뿐 그리는 것이 없는 조절 값이다.
    constexpr std::string_view tile_effect {
        R"({"ty":5,"mn":"ADBE Tile","ef":[{"ty":3,"v":{"a":0,"k":[2,2]}},{"ty":0,"v":{"a":0,"k":50}},{"ty":0,"v":{"a":0,"k":50}},{"ty":0,"v":{"a":0,"k":100}},)"
        R"({"ty":0,"v":{"a":0,"k":100}},{"ty":7,"v":{"a":0,"k":0}},{"ty":0,"v":{"a":0,"k":0}},{"ty":7,"v":{"a":0,"k":0}}]})",
    };
    constexpr std::string_view slider_effect { R"({"ty":5,"mn":"ADBE Slider Control","ef":[{"ty":0,"v":{"a":0,"k":1}}]})" };

    // 번호가 `layer`인 레이어를 읽어 그림을 비트는 효과다.
    [[nodiscard]] std::string displacement_effect(const std::string_view layer)
    {
        return R"({"ty":5,"mn":"ADBE Displacement Map","ef":[{"ty":10,"v":{"a":0,"k":)" + std::string { layer } + R"(}},{"ty":7,"v":{"a":0,"k":1}},{"ty":0,"v":{"a":0,"k":0.1}},)"
            R"({"ty":7,"v":{"a":0,"k":2}},{"ty":0,"v":{"a":0,"k":0.1}},{"ty":7,"v":{"a":0,"k":2}}]})";
    }

    // 레이어마다 다음 레이어를 읽는 사슬이다.
    [[nodiscard]] std::string displaced_lottie(const int count, const std::string_view suffix = "")
    {
        return layered_lottie(count, [count, suffix](const int index) {
            return index < count ? ",\"ef\":[" + displacement_effect(std::to_string(index + 1) + std::string { suffix }) + "]" : std::string {};
        });
    }

    void require_lottie_refused(const std::string& text, const luil::image_decode_options& options = {})
    {
        luil::image_decode_error error {};
        REQUIRE(luil::decode_lottie_bytes(bytes_of(text), options, error).valid() == false);
        REQUIRE(error.kind == luil::image_decode_error_kind::unsupported_format);
    }
}

TEST_CASE("A Lottie at the depth limit decodes and draws on the promised stack", "[ui][image][lottie][raster]")
{
    // 상한이 통과시키는 가장 깊은 문서와, 한 단 더 이어 거절되는 문서다. 뒤의 넷은 나란히 적었지만 재귀로 이어진다.
    constexpr std::string_view merge { R"({"ty":"mm","mm":1})" };
    const std::vector<std::pair<std::string, std::string>> documents {
        { grouped_lottie(124), grouped_lottie(125) },
        { precomp_lottie(83, 1), precomp_lottie(84, 1) },
        { parented_lottie(254), parented_lottie(255) },
        { shaped_lottie(249, merge), shaped_lottie(250, merge) },
        { affected_lottie(30, tile_effect), affected_lottie(31, tile_effect) },
        { styled_lottie(31), styled_lottie(32) },
        { displaced_lottie(28), displaced_lottie(29) },
    };
    // 이어 건 그림자는 일의 상한에 먼저 걸린다. 깊이만 보도록 요소 상한을 끝까지 올린다.
    const luil::image_decode_options depth_only { .max_document_elements = std::numeric_limits<std::uint64_t>::max() };
    for (const auto& [deepest, beyond] : documents)
    {
        CAPTURE(deepest.substr(0, 200));
        require_lottie_refused(beyond, depth_only);
        if constexpr (stack_is_inflated == false)
        {
            const opened_document opened { open_on_promised_stack([&](luil::image_config& config, luil::image_decode_error& error) { config.lottie = luil::decode_lottie_bytes(bytes_of(deepest), depth_only, error); }) };
            REQUIRE(opened.error.empty());
            REQUIRE(opened.valid);
            REQUIRE(opened.red == 8 * 8);
        }
    }
}

TEST_CASE("The Lottie depth limit counts side by side items only where they wrap each other", "[ui][image][lottie]")
{
    const auto opens = [](const std::string& text) {
        luil::image_decode_error error {};
        const bool valid { luil::decode_lottie_bytes(bytes_of(text), error).valid() };
        REQUIRE(error.empty() == valid);
        return valid;
    };
    // 한 레이어를 부모로 둔 것, 그냥 나란한 모양, 조절 값은 몇이든 깊어지지 않는다.
    REQUIRE(opens(layered_lottie(1'000, [](const int index) { return index == 1 ? std::string {} : std::string { ",\"parent\":1" }; })));
    REQUIRE(opens(shaped_lottie(1'000, R"({"ty":"rc","p":{"a":0,"k":[2,2]},"s":{"a":0,"k":[4,4]},"r":{"a":0,"k":0}})")));
    REQUIRE(opens(affected_lottie(1'000, slider_effect)));

    require_lottie_refused(parented_lottie(5'000));
    require_lottie_refused(affected_lottie(1'000, tile_effect));
    // 번호가 겹치거나 정수가 아니면 어느 레이어인지 알 수 없어, 부모를 적은 레이어를 모두 잇는다. 순환도 같다.
    require_lottie_refused(layered_lottie(5'000, [](const int index) { return ",\"parent\":[" + std::to_string(index + 1) + ".0]"; }));
    require_lottie_refused(layered_lottie(5000, [](const int index) { return ",\"parent\":" + std::to_string(index % 5000 + 1); }));
    REQUIRE(opens(layered_lottie(3, [](const int index) { return ",\"parent\":" + std::to_string(index % 3 + 1); })));

    // displacement map은 번호로 부른 레이어를 자기 안에서 짓는다. 번호를 소수로 적어도 같은 레이어다.
    require_lottie_refused(displaced_lottie(5'000));
    require_lottie_refused(displaced_lottie(5'000, ".0"));
    require_lottie_refused(displaced_lottie(5'000, "e0"));
    // 여럿이 한 레이어를 읽거나 자기를 읽거나 없는 레이어를 읽는 것은 이어지지 않는다.
    REQUIRE(opens(layered_lottie(1'000, [](const int index) { return index == 1 ? std::string {} : ",\"ef\":[" + displacement_effect("1") + "]"; })));
    REQUIRE(opens(layered_lottie(1'000, [](const int index) { return ",\"ef\":[" + displacement_effect(std::to_string(index)) + "]"; })));
    REQUIRE(opens(layered_lottie(1'000, [](const int index) { return ",\"ef\":[" + displacement_effect(std::to_string(index + 5'000)) + "]"; })));
    require_lottie_refused(layered_lottie(2, [](const int index) { return ",\"ef\":[" + displacement_effect(std::to_string(3 - index)) + "]"; }));
    // 매트로 쓴 레이어의 매트까지는 이어지지 않는다.
    REQUIRE(opens(layered_lottie(1'000, [](const int index) { return index == 1 ? std::string {} : std::string { ",\"tt\":1" }; })));

    // 효과는 그 레이어가 부르는 precomp까지 감싼다.
    std::string wrapped { precomp_lottie(20, 1) };
    REQUIRE(opens(wrapped));
    std::string effects { ",\"ef\":[" };
    ((effects += tile_effect) += ",") += tile_effect;
    effects += "]";
    for (std::size_t found { wrapped.find(R"("ty":0)") }; found != std::string::npos; found = wrapped.find(R"("ty":0)", found + effects.size() + 6))
        wrapped.insert(found + 6, effects);
    require_lottie_refused(wrapped);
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

TEST_CASE("A Lottie that Skottie would read differently from the check is refused", "[ui][image][lottie]")
{
    // 상한을 재는 쪽과 그리는 쪽이 같은 글을 다르게 읽으면 상한을 비켜 간다. 모두 작은 문서라, 거절된 것은 크기 때문이 아니다.
    const auto opens = [](const std::string& text) {
        luil::image_decode_error error {};
        const bool valid { luil::decode_lottie_bytes(bytes_of(text), error).valid() };
        REQUIRE(error.kind == (valid ? luil::image_decode_error_kind::none : luil::image_decode_error_kind::unsupported_format));
        return valid;
    };
    const auto shapes = [](const std::string& items, const std::string& key = "shapes") {
        return std::string { lottie_head } + R"("layers":[{"ty":4,"ind":1,"ip":0,"op":10,"st":0,"ks":{},")" + key + "\":[" + items + "]}]}";
    };
    const std::string drawn { R"({"ty":"rc","p":{"a":0,"k":[2,2]},"s":{"a":0,"k":[4,4]},"r":{"a":0,"k":0}},{"ty":"fl","c":{"a":0,"k":[1,0,0,1]},"o":{"a":0,"k":100}})" };
    const auto layer = [](const std::string& properties) { return layered_lottie(1, [&properties](int) { return "," + properties; }); };
    const auto effect = [&layer](const std::string& properties, const std::string& key = "ef") { return layer("\"" + key + "\":[{" + properties + R"(,"ef":[]}])"); };

    SECTION("a nul ends a name for Skottie but not for the check")
    {
        REQUIRE(opens(shapes(drawn)));
        REQUIRE(opens(effect(R"("ty":5,"mn":"ADBE Tint")")));
        CHECK(opens(effect(R"("ty":5,"mn":"ADBE Tint")", R"(ef\u0000x)")) == false);
        CHECK(opens(shapes(drawn, R"(shapes\u0000x)")) == false);
        CHECK(opens(shapes(drawn + R"(,{"ty\u0000x":"tm"})")) == false);
        CHECK(opens(shapes(drawn + R"(,{"ty":"tm\u0000x"})")) == false);
        CHECK(opens(effect(R"("ty":5,"mn":"ADBE Tint\u0000x")")) == false);
        // 그리기와 상관없는 이름에 들어도 같다.
        CHECK(opens(layer(R"("nm":"a\u0000")")) == false);
        for (const std::string_view found : { "shapes", "\"rc", "4,4" })
        {
            CAPTURE(found);
            std::string text { shapes(drawn) };
            text.insert(text.find(found) + found.size(), 1, '\0');
            CHECK(opens(text) == false);
        }
    }

    SECTION("escapes are read the way Skottie reads them")
    {
        REQUIRE(opens(layer(R"("nm":"\"\\\/\b\f\n\r\t\u0041\uD83D\uDE00\uD83D 가")")));
        CHECK(opens(layer(R"("nm":"\x41")")) == false);
        CHECK(opens(layer(R"("nm":"\u00g1")")) == false);
        CHECK(opens(layer(R"("nm":"\u  41")")) == false);

        // "\tt"는 "tt"가 아니다. 앞에 적은 매트를 지우지 못하므로 단마다 세 배로 센다.
        const auto matted = [](const std::string_view suffix) {
            const auto reference = [](const int target, const int index) { return "{\"ty\":0,\"ind\":" + std::to_string(index) + ",\"refId\":\"c" + std::to_string(target) + R"(","ip":0,"op":10,"st":0,"w":4,"h":4,"ks":{})"; };
            std::string text { std::string { lottie_head } + R"("assets":[{"id":"c0","layers":[)" + std::string { lottie_solid } + "]}" };
            for (int index { 1 }; index <= 11; ++index)
                text += ",{\"id\":\"c" + std::to_string(index) + "\",\"layers\":[" + reference(index - 1, 1) + "}," + reference(index - 1, 2) + R"(,"tt":1)" + std::string { suffix } + "}]}";
            return text + "],\"layers\":[" + reference(11, 1) + "}]}";
        };
        REQUIRE(opens(matted(R"(,"tt":0)")));
        REQUIRE(opens(matted("")) == false);
        CHECK(opens(matted(R"(,"\tt":0)")) == false);
        CHECK(opens(matted(R"(,"TT":0)")) == false);
    }

    SECTION("a number is only what every platform reads alike")
    {
        const auto numbered = [&layer](const std::string& number) { return layer("\"x\":" + number); };
        for (const std::string& number : { "0", "-1", "1.5", "-.5", "5.", "1e3", "1E-3", "0.30000001192092896", "123456789012", "true", "null", "[1,[2]]" })
        {
            CAPTURE(number);
            CHECK(opens(numbered(number)));
        }
        for (const std::string& number : { "inf", "-inf", "infinity", "nan", "+1", "0x10", "1e39", "-", ".", "1e", "1.2.3", "True" })
        {
            CAPTURE(number);
            CHECK(opens(numbered(number)) == false);
        }
        CHECK(opens(numbered("1" + std::string(39, '0'))) == false);
        CHECK(opens(numbered("1." + std::string(39, '0'))) == false);
    }

    SECTION("a number that names a layer or a kind is never a guess")
    {
        // 실수로 적은 번호는 Skottie가 반올림해, 어느 레이어인지가 끝자리에 달린다.
        CHECK(opens(layered_lottie(2, [](const int index) { return index == 1 ? std::string {} : std::string { R"(,"parent":1.0)" }; })));
        CHECK(opens(layered_lottie(40, [](const int index) { return index < 40 ? ",\"ef\":[" + displacement_effect(std::to_string(index) + ".9999999") + "]" : std::string {}; })) == false);
        CHECK(opens(layer(R"("ind":16777217.000)")) == false);
        CHECK(opens(layer(R"("parent":1e0)")) == false);
        CHECK(opens(layer(R"("tt":0.123456789012)")) == false);
        CHECK(opens(effect(R"("ty":2.9e1)")) == false);
        CHECK(opens(shapes(drawn + R"(,{"ty":"mm","mm":1e0})")) == false);
        // 다른 효과의 값은 번호가 아니라 자릿수가 많아도 된다.
        REQUIRE(opens(affected_lottie(1, R"({"ty":5,"mn":"ADBE Tint","ef":[{"ty":2,"v":{"a":0,"k":0.30000001192092896}}]})")));

        // 배열로 싼 번호는 Skottie에게 번호가 아니다. 뒤에 적은 빈 레이어가 앞의 것을 가리지 못한다.
        std::string hidden { displaced_lottie(40) };
        std::string decoys {};
        for (int index { 1 }; index <= 40; ++index)
            decoys += ",{\"ind\":[" + std::to_string(index) + R"(],"ty":3,"ip":0,"op":10,"st":0,"ks":{}})";
        hidden.insert(hidden.size() - 2, decoys);
        CHECK(opens(hidden) == false);
    }

    SECTION("a key or a name written twice does not hide the heavier one")
    {
        std::string trims {};
        for (int index { 0 }; index < 300; ++index)
            trims += R"(,{"ty":"tm","s":{"a":0,"k":0},"e":{"a":0,"k":100},"o":{"a":0,"k":0}})";
        const std::string light { R"(],"shapes":[)" };
        CHECK(opens(shapes(drawn + trims + light)) == false);
        CHECK(opens(shapes(light + drawn + trims)) == false);
        CHECK(opens(shapes(drawn + trims, R"(sh\u0061pes)")) == false);
        // 열쇠의 대소문자는 Skottie도 가린다. 형을 글로 적은 수도 Skottie에게 그 형이 아니다.
        CHECK(opens(shapes(drawn + trims, "Shapes")));
        CHECK(opens(effect(R"("ty":"29")")));
    }
}

TEST_CASE("Lottie shapes whose work outgrows what is written are refused by count", "[ui][image][lottie]")
{
    // 모두 객체 몇 개만큼의 일인가로 바꿔 `max_document_elements`에 더한다. 시간이 아니라 수로 본다.
    const auto opens = [](const std::string& text, const std::uint64_t limit = 0) {
        luil::image_decode_error error {};
        const bool valid { luil::decode_lottie_bytes(bytes_of(text), { .max_document_elements = limit }, error).valid() };
        REQUIRE(error.kind == (valid ? luil::image_decode_error_kind::none : luil::image_decode_error_kind::unsupported_format));
        return valid;
    };
    const auto shapes = [](const std::string& items) {
        return std::string { lottie_head } + R"("layers":[{"ty":4,"ind":1,"ip":0,"op":10,"st":0,"ks":{},"shapes":[)" + items + "]}]}";
    };
    const auto repeated = [](const std::string_view item, const int count) {
        std::string text {};
        for (int index { 0 }; index < count; ++index)
            (text += index == 0 ? "" : ",") += item;
        return text;
    };
    const auto outline = [](const int points) {
        std::string vertices {};
        std::string tangents {};
        for (int index { 0 }; index < points; ++index)
        {
            const double angle { 6.283185307 * index / points };
            const std::string comma { index == 0 ? "" : "," };
            vertices += comma + "[" + std::to_string(2.0 + 1.9 * std::cos(angle)) + "," + std::to_string(2.0 + 1.9 * std::sin(angle)) + "]";
            tangents += comma + "[0,0]";
        }
        return R"({"c":true,"v":[)" + vertices + R"(],"i":[)" + tangents + R"(],"o":[)" + tangents + "]}";
    };
    const auto path = [&outline](const int points) { return R"({"ty":"sh","ks":{"a":0,"k":)" + outline(points) + "}}"; };
    // 자리를 알 수 없는 경로다.
    const auto moving_path = [&outline](const int points) { return R"({"ty":"sh","ks":{"a":1,"k":[{"t":0,"s":[)" + outline(points) + R"(]},{"t":9,"s":[)" + outline(points) + "]}]}}"; };
    // 꼭짓점을 곧은 선으로 이은, 움직이지 않는 경로다.
    const auto polygon = [](const std::vector<std::pair<double, double>>& points) {
        std::string vertices {};
        for (const auto& [x, y] : points)
            vertices += (vertices.empty() ? "[" : ",[") + std::to_string(x) + "," + std::to_string(y) + "]";
        return R"({"ty":"sh","ks":{"a":0,"k":{"c":true,"v":[)" + vertices + "]}}}";
    };
    const auto square = [&polygon](const double x, const double y, const double size) {
        return polygon({ { x, y }, { x + size, y }, { x + size, y + size }, { x, y + size } });
    };
    // 가로나 세로로 난 톱니다.
    const auto comb_path = [&polygon](const int teeth, const bool upright) {
        std::vector<std::pair<double, double>> points {};
        const auto add = [&points, upright](const double along, const double across) { points.push_back(upright ? std::pair { across, along } : std::pair { along, across }); };
        for (int index { 0 }; index < teeth; ++index)
        {
            const double tooth { 280.0 * index / teeth };
            add(-2.0, tooth);
            add(280.0, tooth);
            add(280.0, tooth + 126.0 / teeth);
            add(-2.0, tooth + 126.0 / teeth);
        }
        add(-4.0, 280.0);
        add(-4.0, 0.0);
        return polygon(points);
    };
    const std::string rectangle { R"({"ty":"rc","p":{"a":0,"k":[2,2]},"s":{"a":0,"k":[4,4]},"r":{"a":0,"k":0}})" };
    const std::string fill { R"({"ty":"fl","c":{"a":0,"k":[1,0,0,1]},"o":{"a":0,"k":100}})" };

    SECTION("a repeater multiplies what is drawn before it")
    {
        const auto copies = [](const std::string& count) {
            return R"({"ty":"rp","c":)" + count + R"(,"o":{"a":0,"k":0},"m":1,"tr":{"ty":"tr","p":{"a":0,"k":[0.1,0]},"a":{"a":0,"k":[0,0]},"s":{"a":0,"k":[100,100]},"r":{"a":0,"k":0},"so":{"a":0,"k":100},"eo":{"a":0,"k":100}}})";
        };
        const auto constant = [&copies](const int count) { return copies(R"({"a":0,"k":)" + std::to_string(count) + "}"); };
        const std::string drawn { rectangle + "," + fill + "," };
        REQUIRE(opens(shapes(drawn + constant(1000000000))));
        REQUIRE(opens(shapes(drawn + constant(1024) + "," + constant(325))));
        REQUIRE(opens(shapes(drawn + constant(1024) + "," + constant(326))) == false);
        // 겹친 묶음도, 키프레임의 가장 큰 값도, 문서의 다른 자리에서 가져온 값도 같다.
        REQUIRE(opens(shapes(R"({"ty":"gr","it":[)" + drawn + constant(1024) + "]}," + constant(1024))) == false);
        REQUIRE(opens(shapes(drawn + constant(1024) + "," + copies(R"({"a":1,"k":[{"t":0,"s":[1]},{"t":5,"s":[1024]},{"t":9,"s":[1]}]})"))) == false);
        REQUIRE(opens(shapes(drawn + constant(1024) + "," + copies(R"({"a":1,"k":[{"t":0,"s":[1],"i":{"x":[0.5],"y":[9]},"o":{"x":[0.5],"y":[0]}},{"t":9,"s":[2]}]})"))) == false);
        REQUIRE(opens(shapes(drawn + constant(1024) + "," + copies(R"({"sid":"many"})"))) == false);
        // 뒤에 적은 칠은 곱하지 않는다.
        REQUIRE(opens(shapes(rectangle + "," + constant(1024) + "," + constant(1024) + "," + fill)));
    }

    SECTION("a pucker doubles the points it adds")
    {
        const std::string pucker { R"({"ty":"pb","a":{"a":0,"k":20}})" };
        REQUIRE(opens(shaped_lottie(10, pucker)));
        REQUIRE(opens(shaped_lottie(30, pucker)) == false);
        REQUIRE(opens(shaped_lottie(200, pucker), std::numeric_limits<std::uint64_t>::max()) == false);
        REQUIRE(opens(shapes(rectangle + "," + fill + "," + repeated(pucker, 30))) == false);
    }

    SECTION("an offset joins each outline with its own edge")
    {
        const std::string offset { R"({"ty":"op","a":{"a":0,"k":0.1},"lj":1,"ml":{"a":0,"k":4}})" };
        REQUIRE(opens(shapes(moving_path(225) + "," + offset + "," + fill), 10000));
        REQUIRE(opens(shapes(moving_path(226) + "," + offset + "," + fill), 10000) == false);
        REQUIRE(opens(shapes(moving_path(3000) + "," + offset + "," + fill)) == false);
        REQUIRE(opens(shapes(moving_path(3000) + "," + fill)));
        // 앞에 적은 칠마다 따로 걸리고, 바깥 묶음의 항목은 안쪽 칠에도 걸린다.
        REQUIRE(opens(shapes(moving_path(100) + "," + offset + "," + repeated(fill, 40)), 10000));
        REQUIRE(opens(shapes(moving_path(100) + "," + repeated(fill, 40) + "," + offset), 10000) == false);
        REQUIRE(opens(shapes(R"({"ty":"gr","it":[)" + moving_path(100) + "," + repeated(fill, 40) + "]}," + offset), 10000) == false);
        // 한 객체에 같은 키를 거듭 적어도 숨지 않는다.
        const std::string heavy { moving_path(1000) + "," + offset + "," + fill };
        REQUIRE(opens(shapes(R"({"ty":"gr","it":[)" + heavy + R"(],"it":[]})")) == false);
        REQUIRE(opens(shapes(R"({"ty":"gr","it":[],"it":[)" + heavy + "]}")) == false);
        // 별은 꼭짓점의 수로, 다른 자리에서 가져온 경로는 문서가 담을 수 있는 만큼으로 센다.
        const std::string star { R"({"ty":"sr","sy":1,"d":1,"p":{"a":0,"k":[2,2]},"r":{"a":0,"k":0},"pt":{"a":0,"k":1000},"or":{"a":0,"k":2},"ir":{"a":0,"k":1},"os":{"a":0,"k":0},"is":{"a":0,"k":0}})" };
        REQUIRE(opens(shapes(star + "," + fill)));
        REQUIRE(opens(shapes(star + "," + offset + "," + fill)) == false);
    }

    SECTION("an offset counts the edge it really draws when the outline stands still")
    {
        const auto offset = [](const std::string& amount) { return R"({"ty":"op","a":)" + amount + R"(,"lj":1,"ml":{"a":0,"k":4}},)"; };
        const auto by = [&offset](const int amount) { return offset(R"({"a":0,"k":)" + std::to_string(amount) + "}"); };
        const auto widened = [&](const std::string& path, const std::string& modifier) { return shapes(path + "," + modifier + fill); };
        // 손으로 그은 듯한 고리는 점이 많아도 제 가장자리와 거의 얽히지 않는다.
        std::vector<std::pair<double, double>> points {};
        for (int index { 0 }; index < 730; ++index)
        {
            const double angle { 6.283185307 * index / 730 };
            const double radius { 120.0 * (1.0 + 0.02 * std::sin(index * 1.7)) };
            points.emplace_back(150.0 + radius * std::cos(angle), 150.0 + radius * std::sin(angle));
        }
        const std::string ring { polygon(points) };
        REQUIRE(opens(widened(ring, by(5))));
        // 톱니의 틈보다 넓게 두르면 두른 변들이 한 직선에 포개진다. 점은 고리보다 적다.
        const std::string teeth { comb_path(100, false) };
        REQUIRE(opens(widened(teeth, by(30))) == false);
        REQUIRE(opens(widened(teeth, by(-30))) == false);
        REQUIRE(opens(widened(comb_path(20, false), by(30))));
        // 크기가 움직이면 가장 큰 것으로 센다. 앞에서 모양을 바꾸거나 칠에 먼저 걸려도 숨지 않는다.
        REQUIRE(opens(widened(teeth, offset(R"({"a":1,"k":[{"t":0,"s":[0]},{"t":5,"s":[30]},{"t":9,"s":[0]}]})"))) == false);
        REQUIRE(opens(widened(teeth, R"({"ty":"rd","r":{"a":0,"k":0}},)" + by(30))) == false);
        REQUIRE(opens(shapes(comb_path(50, false) + "," + fill + "," + fill + "," + fill + "," + by(30) + fill)) == false);
        REQUIRE(opens(shapes(R"({"ty":"gr","it":[)" + teeth + R"(,{"ty":"tr","p":{"a":0,"k":[9,9]}}]},)" + by(30) + fill)) == false);
        // 같은 선을 오가는 경로는 점이 몇 개 안 되어도 두른 변이 모두 포개진다.
        const auto retraced = [&polygon](const int count) {
            std::vector<std::pair<double, double>> ends {};
            for (int index { 0 }; index < count; ++index)
                ends.emplace_back(index % 2 == 0 ? 10.0 : 200.0, index % 2 == 0 ? 10.0 : 117.0);
            return polygon(ends);
        };
        REQUIRE(opens(widened(retraced(40), by(3))) == false);
        REQUIRE(opens(widened(retraced(8), by(3))));
        // 이어 붙인 것은 한 경로로 두른다.
        const std::string glue { R"({"ty":"mm","mm":1},)" };
        REQUIRE(opens(widened(repeated(square(10, 10, 100), 60), glue + by(3))) == false);
        REQUIRE(opens(widened(repeated(square(10, 10, 100), 60), by(3))));
    }

    SECTION("a merge joins every outline at once")
    {
        const auto merge = [](const int mode) { return R"({"ty":"mm","mm":)" + std::to_string(mode) + "}"; };
        // 똑같은 사각형을 더하면 한꺼번에 합쳐 변마다 모두 만난다. 다른 방식은 하나씩 합쳐 그만큼 무겁지 않다.
        REQUIRE(opens(shapes(repeated(rectangle, 17) + "," + merge(2) + "," + fill), 10000));
        REQUIRE(opens(shapes(repeated(rectangle, 18) + "," + merge(2) + "," + fill), 10000) == false);
        REQUIRE(opens(shapes(repeated(rectangle, 28) + "," + merge(5) + "," + fill), 10000));
        REQUIRE(opens(shapes(repeated(rectangle, 29) + "," + merge(5) + "," + fill), 10000) == false);
        for (const int mode : { 0, 2, 3, 4, 5, 9 })
        {
            CAPTURE(mode);
            REQUIRE(opens(shapes(repeated(rectangle, 100) + "," + merge(mode) + "," + fill)) == false);
        }
        // 이어 붙이기만 하는 것과 합칠 것이 하나뿐인 것은 센 만큼이다.
        REQUIRE(opens(shapes(repeated(rectangle, 1000) + "," + merge(1) + "," + fill)));
        REQUIRE(opens(shapes(path(3000) + "," + fill + "," + fill + "," + merge(2) + "," + fill)));
    }

    SECTION("edges stacked on one line cost more than their points say")
    {
        const auto merge = [](const int mode, const std::string& more = "") { return R"(,{"ty":"mm","mm":)" + std::to_string(mode) + more + "},"; };
        const auto stacked = [&](const std::string& item, const int count, const std::string& modifier) { return shapes(repeated(item, count) + modifier + fill); };
        const std::string own { square(10, 10, 100) };
        const std::string round { R"({"ty":"rc","p":{"a":0,"k":[60,60]},"s":{"a":0,"k":[100,100]},"r":{"a":0,"k":10}})" };
        const std::string circle { R"({"ty":"el","p":{"a":0,"k":[60,60]},"s":{"a":0,"k":[100,100]}})" };
        for (const std::string& item : { own, rectangle, round, circle, moving_path(4), std::string { R"({"ty":"rc","p":{"a":1,"k":[{"t":0,"s":[2,2]},{"t":9,"s":[3,3]}]},"s":{"a":0,"k":[4,4]},"r":{"a":0,"k":0}})" } })
        {
            CAPTURE(item);
            REQUIRE(opens(stacked(item, 10, merge(2))));
            REQUIRE(opens(stacked(item, 60, merge(2))) == false);
        }
        // 한 변만 포개져도 같다. 떨어져 놓이거나 변을 나눠 가진 것은 열린다.
        std::string slid {};
        std::string apart {};
        std::string grid {};
        std::string boxes {};
        std::string nudged {};
        for (int index { 0 }; index < 100; ++index)
        {
            const std::string comma { index == 0 ? "" : "," };
            slid += comma + square(10.0 + index * 0.3, 10.0, 100.0);
            nudged += comma + square(10.0 + index * 0.00002, 10.0 + index * 0.00002, 100.0);
            apart += comma + square(index % 20 * 9.0, index / 20 * 9.0, 5.0);
            grid += comma + square(index % 20 * 5.0, index / 20 * 5.0, 5.0);
            boxes += comma + R"({"ty":"rc","p":{"a":0,"k":[)" + std::to_string(index % 20 * 9) + "," + std::to_string(index / 20 * 9) + R"(]},"s":{"a":0,"k":[5,5]},"r":{"a":0,"k":1}})";
        }
        REQUIRE(opens(shapes(slid + merge(2) + fill)) == false);
        REQUIRE(opens(shapes(nudged + merge(2) + fill)) == false);
        // 꼭 겹치지 않고 거의 겹친 짝은 둘로 센다. 하나로 세면 마흔 개가 넘어야 거절된다.
        const auto almost = [&](const int count) {
            std::string items {};
            for (int index { 0 }; index < count; ++index)
                items += (index == 0 ? "" : ",") + square(10.0 + index * 0.00004, 10.0 + index * 0.00004, 100.0);
            return shapes(items + merge(2) + fill);
        };
        REQUIRE(opens(almost(34)));
        REQUIRE(opens(almost(35)) == false);
        REQUIRE(opens(shapes(apart + merge(2) + fill)));
        REQUIRE(opens(shapes(grid + merge(2) + fill)));
        REQUIRE(opens(shapes(boxes + merge(2) + fill)));
        // 하나씩 합치면 포개진 변이 걸음마다 하나로 준다. 볼록하지 않은 것끼리 겹쳐도 하나씩 합친다.
        REQUIRE(opens(stacked(own, 60, merge(5))));
        const std::string arrow { polygon({ { 0, 0 }, { 9, 3 }, { 0, 6 }, { 3, 3 } }) };
        REQUIRE(opens(stacked(arrow, 60, merge(2))));
        // 먼저 이어 붙이면 한 경로 안에 포개져 어떻게 합쳐도 무겁다.
        REQUIRE(opens(stacked(own, 60, merge(1) + square(300, 10, 5) + merge(5))) == false);
        // 앞에서 이미 합친 것끼리는 포개진 변이 없다.
        REQUIRE(opens(stacked(own, 12, merge(2) + square(300, 10, 5) + merge(2))));

        // 숨긴 merge는 합치지 않는다. 뒤의 진짜 merge가 처음으로 합친다.
        REQUIRE(opens(stacked(own, 60, merge(2, R"(,"hd":true)") + R"({"ty":"mm","mm":2},)")) == false);
        REQUIRE(opens(stacked(own, 60, merge(1, R"(,"hd":true)") + R"({"ty":"mm","mm":2},)")) == false);
        REQUIRE(opens(stacked(own, 10, merge(1, R"(,"hd":false)") + R"({"ty":"mm","mm":2},)")));
    }

    SECTION("outlines that move meet only where their ways overlap")
    {
        const auto numbers = [](const double x, const double y) { return "[" + std::to_string(x) + "," + std::to_string(y) + "]"; };
        // 키프레임 둘 사이를 가는 값이다. `more`는 첫 키프레임에 더 적는 것이다.
        const auto between = [](const std::string& from, const std::string& to, const std::string& more = R"(,"i":{"x":[0.8],"y":[1]},"o":{"x":[0.2],"y":[0]})") {
            return R"({"a":1,"k":[{"t":0,"s":)" + from + more + R"(},{"t":9,"s":)" + to + "}]}";
        };
        const std::string merge { R"({"ty":"mm","mm":2},)" };
        const auto circles = [&](const int count, const std::function<std::string(int index)>& place, const std::string& more = "") {
            std::string text {};
            for (int index { 0 }; index < count; ++index)
                text += R"({"ty":"el","s":{"a":0,"k":[8,8]},"p":)" + place(index) + more + "},";
            return shapes(text + merge + fill);
        };
        const auto column = [](const int index) { return index % 10 * 20.0; };
        const auto row = [](const int index) { return index / 10 * 20.0; };
        const auto apart = [&](const int index) { return between(numbers(column(index), row(index)), numbers(column(index) + 9.0, row(index) + 9.0)); };
        REQUIRE(opens(circles(89, apart)));
        REQUIRE(opens(circles(90, apart)) == false);
        // 옛 표기는 끝값을 `e`에 적고 마지막 키프레임에는 시각만 적는다.
        const auto legacy = [&](const int index) { return R"({"a":1,"k":[{"t":0,"s":)" + numbers(column(index), row(index)) + R"(,"e":)" + numbers(column(index) + 9.0, row(index)) + R"(,"ti":[0,0,0],"to":[0,0,0]},{"t":9}]})"; };
        REQUIRE(opens(circles(60, legacy)));

        // 키프레임의 자리는 저마다 달라도 가는 길에 한자리를 지난다.
        const auto through = [&](const int index) {
            const double angle { 3.14159265 * index / 60.0 };
            return between(numbers(100.0 + 90.0 * std::cos(angle), 100.0 + 90.0 * std::sin(angle)), numbers(100.0 - 90.0 * std::cos(angle), 100.0 - 90.0 * std::sin(angle)));
        };
        REQUIRE(opens(circles(31, through)));
        REQUIRE(opens(circles(32, through)) == false);
        REQUIRE(opens(circles(60, through)) == false);
        // 자라면서 겹치는 것도 같다.
        std::string growing {};
        for (int index { 0 }; index < 60; ++index)
            growing += R"({"ty":"rc","p":{"a":0,"k":)" + numbers(column(index), row(index)) + R"(},"s":)" + between("[4,4]", "[400,400]") + R"(,"r":{"a":0,"k":0}},)";
        REQUIRE(opens(shapes(growing + merge + fill)) == false);

        // 지나는 자리를 키프레임의 값으로 묶을 수 없으면 모두 포개진 것으로 본다.
        const std::function<std::string(int)> loose[] {
            // 표현식과 `slots`에서 가져온 값이다.
            [&](const int index) { return R"({"x":"value",)" + apart(index).substr(1); },
            [&](const int index) { return R"({"sid":"p",)" + apart(index).substr(1); },
            // 휘어 가는 길이다.
            [&](const int index) { return between(numbers(column(index), row(index)), numbers(column(index) + 9.0, row(index)), R"(,"to":[0,300,0],"ti":[0,0,0])"); },
            [&](const int index) { return between(numbers(column(index), row(index)), numbers(column(index) + 9.0, row(index)), R"(,"to":[0,0,0],"ti":[0,300,0])"); },
            // 양 끝을 넘어서는 곡선이다.
            [&](const int index) { return between(numbers(column(index), row(index)), numbers(column(index) + 9.0, row(index)), R"(,"i":{"x":0.5,"y":40},"o":{"x":0.2,"y":0})"); },
            [&](const int index) { return between(numbers(column(index), row(index)), numbers(column(index) + 9.0, row(index)), R"(,"i":{"x":[0.5],"y":[1]},"o":{"x":[0.2],"y":[-40]})"); },
            // Skottie가 읽지 못해 모두 0에 놓는 값이다. 시각이 뒤로 가거나, 값이 빠졌거나, 키프레임이 아니다.
            [&](const int index) { return R"({"a":1,"k":[{"t":9,"s":)" + numbers(column(index), row(index)) + R"(},{"t":0,"s":)" + numbers(column(index), row(index)) + "}]}"; },
            [&](const int index) { return R"({"a":1,"k":[{"t":0,"s":)" + numbers(column(index), row(index)) + R"(},{"t":5},{"t":9,"s":)" + numbers(column(index), row(index)) + "}]}"; },
            [&](const int index) { return R"({"a":1,"k":[{"t":0,"s":)" + numbers(column(index), row(index)) + R"(},{"t":9}]})"; },
            [&](const int index) { return R"({"a":1,"k":[{"s":)" + numbers(column(index), row(index)) + "}]}"; },
            [&](const int index) { return R"({"a":1,"k":[{"t":0,"s":[)" + std::to_string(column(index)) + "]}]}"; },
            [&](const int index) { return R"({"a":1,"k":)" + numbers(column(index), row(index)) + "}"; },
            [](int) { return std::string { R"({"a":1,"k":[]})" }; },
            // 거듭 적은 값이다.
            [&](const int index) { return between(numbers(column(index), row(index)), numbers(column(index), row(index)), R"(,"s":[100,100])"); },
            [&](const int index) { return apart(index) + R"(,"p":{"a":0,"k":[100,100]})"; },
        };
        for (std::size_t index { 0 }; index < std::size(loose); ++index)
        {
            CAPTURE(index);
            REQUIRE(opens(circles(30, loose[index])));
            REQUIRE(opens(circles(60, loose[index])) == false);
        }
        // 묶음의 변환이 움직이면 어디를 지나는지 모른다. 움직이지 않으면 그 자리로 옮긴다.
        const auto grouped = [&](const std::string& transform) {
            std::string text {};
            for (int index { 0 }; index < 60; ++index)
                text += R"({"ty":"gr","it":[{"ty":"el","s":{"a":0,"k":[8,8]},"p":)" + apart(index) + R"(},{"ty":"tr","p":)" + transform + "}]},";
            return shapes(text + merge + fill);
        };
        REQUIRE(opens(grouped(R"({"a":0,"k":[30,40]})")));
        REQUIRE(opens(grouped(between("[0,0]", "[9,9]"))) == false);
        // 앞에서 모양을 바꾸면 적힌 자리를 벗어날 수 있다.
        std::string widened {};
        for (int index { 0 }; index < 60; ++index)
            widened += R"({"ty":"el","s":{"a":0,"k":[8,8]},"p":)" + apart(index) + "},";
        REQUIRE(opens(shapes(widened + merge + fill)));
        REQUIRE(opens(shapes(widened + R"({"ty":"rd","r":{"a":0,"k":0}},)" + merge + fill)) == false);

        // 움직이는 경로도 같다. 블라인드처럼 열리는 마스크는 옆의 것과 변만 맞닿는다.
        const auto strip = [](const double left, const double right) {
            return "[{\"c\":true,\"v\":[[" + std::to_string(left) + ",0],[" + std::to_string(right) + ",0],[" + std::to_string(right) + ",90],[" + std::to_string(left) + ",90]]}]";
        };
        const auto masked = [&](const int count, const std::function<std::string(int index)>& path, const std::string& more = R"("mode":"a","o":{"a":0,"k":100})", const std::string& first = "") {
            std::string masks { first };
            for (int index { 0 }; index < count; ++index)
                masks += (index == 0 ? "{" : ",{") + more + ",\"pt\":" + path(index) + "}";
            return layered_lottie(1, [&masks](int) { return ",\"masksProperties\":[" + masks + "]"; });
        };
        const auto blind = [&](const int index) { return between(strip(index * 9.0, index * 9.0 + 1.0), strip(index * 9.0, index * 9.0 + 9.0)); };
        const auto fallen = [&](int) { return between(strip(0.0, 1.0), strip(0.0, 9.0)); };
        REQUIRE(opens(masked(80, blind)));
        REQUIRE(opens(masked(178, blind)));
        REQUIRE(opens(masked(179, blind)) == false);
        REQUIRE(opens(masked(41, fallen)));
        REQUIRE(opens(masked(42, fallen)) == false);

        // 가장자리를 흐리거나 비치는 마스크가 하나라도 있으면 Skottie는 합치지 않고 하나씩 그린다.
        const std::string solid { R"("mode":"a","o":{"a":0,"k":100})" };
        for (const std::string& soft : {
                 std::string { R"("mode":"a","o":{"a":0,"k":100},"f":{"a":0,"k":[0,4]})" },
                 std::string { R"("mode":"s","o":{"a":0,"k":50})" },
                 std::string { R"("mode":"i","f":)" + between("[0,0]", "[4,4]") },
                 std::string { R"("mode":"f","o":)" + between("[100]", "[0]") },
                 std::string { R"("mode":"a","o":)" + between("100", "50") },
             })
        {
            CAPTURE(soft);
            REQUIRE(opens(masked(60, fallen, soft)));
            REQUIRE(opens(masked(60, fallen, solid, "{" + soft + ",\"pt\":" + fallen(0) + "},")));
        }
        // 그리지 않는 마스크에 적었거나, 다르지 않은 값이거나, 어떻게 읽힐지 틀림없지 않으면 합치는 것으로 센다.
        for (const std::string_view hard : {
                 R"("mode":"n","f":{"a":0,"k":[4,4]})",
                 R"("mode":"add","f":{"a":0,"k":[4,4]})",
                 R"("f":{"a":0,"k":[4,4]})",
                 R"("mode":"a","mode":"n","f":{"a":0,"k":[4,4]})",
                 R"("mode":"a","\u006dode":"n","f":{"a":0,"k":[4,4]})",
                 R"("mode":"a","f":{"a":0,"k":[4,4]},"f":{"a":0,"k":[0,0]})",
                 R"("mode":"a","f":{"a":0,"k":[0,0]})",
                 R"("mode":"a","f":{"a":0,"k":4})",
                 R"("mode":"a","f":{"a":1,"k":[{"t":9,"s":[4,4]},{"t":0,"s":[4,4]}]})",
                 R"("mode":"a","o":{"a":0,"k":100})",
             })
        {
            CAPTURE(hard);
            REQUIRE(opens(masked(60, fallen, solid, "{" + std::string { hard } + ",\"pt\":" + fallen(0) + "},")) == false);
        }
    }

    SECTION("what an earlier step crossed is walked again by every later one")
    {
        const auto merge = [](const int mode) { return R"(,{"ty":"mm","mm":)" + std::to_string(mode) + "},"; };
        const auto after = [&](const std::string& one, const std::string& other, const int count, const int mode) {
            std::string text { one + "," + other };
            for (int index { 0 }; index < count; ++index)
                text += "," + square(600.0 + index * 10.0, 10.0, 5.0);
            return shapes(text + merge(mode) + fill);
        };
        for (const int mode : { 2, 3, 5 })
        {
            CAPTURE(mode);
            REQUIRE(opens(after(comb_path(60, false), comb_path(60, true), 50, mode)) == false);
            REQUIRE(opens(after(comb_path(20, false), comb_path(20, true), 10, mode)));
            // 얽히지 않은 둘 뒤에는 얼마든지 온다.
            REQUIRE(opens(after(comb_path(60, false), square(400, 10, 5), 50, mode)));
        }
        REQUIRE(opens(after(moving_path(240), moving_path(240), 50, 2)) == false);
    }

    SECTION("masks on one layer are joined the same way")
    {
        const auto masked = [&outline](const int points, const int count) {
            std::string masks {};
            for (int index { 0 }; index < count; ++index)
                masks += (index == 0 ? "" : ",") + (R"({"mode":"a","inv":false,"o":{"a":0,"k":100},"pt":{"a":0,"k":)" + outline(points)) + "}}";
            return layered_lottie(1, [&masks](int) { return ",\"masksProperties\":[" + masks + "]"; });
        };
        // 움직이지 않는 마스크는 실제로 만나는 자리만 센다. 같은 자리에 겹친 선은 그보다 무겁다.
        REQUIRE(opens(masked(380, 2), 10000));
        REQUIRE(opens(masked(392, 2), 10000) == false);
        REQUIRE(opens(masked(400, 2)));
        REQUIRE(opens(masked(200, 4)));
        REQUIRE(opens(masked(3000, 1)));
        REQUIRE(opens(masked(6000, 2)) == false);
    }

    SECTION("outlines that stand still count only where they really cross")
    {
        const auto still = [](const std::string& value) { return R"({"a":0,"k":)" + value + "}"; };
        const auto moving = [](const std::string& value) { return R"({"a":1,"k":[{"t":0,"s":[)" + value + R"(]},{"t":9,"s":[)" + value + "]}]}"; };
        const auto drawn = [](const std::string& value) { return R"({"ty":"sh","ks":)" + value + "}"; };
        const std::string joined { R"(,{"ty":"mm","mm":2},)" + fill };
        // 글자 하나의 바깥 윤곽이다. 가운데가 `x`이고 `step`마다 다음 글자다.
        const auto letter = [](const int points, const double x) {
            std::string vertices {};
            for (int index { 0 }; index < points; ++index)
            {
                const double angle { 6.283185307 * index / points };
                const double radius { 7.0 + index % 2 };
                vertices += (index == 0 ? "[" : ",[") + std::to_string(x + radius * std::cos(angle)) + "," + std::to_string(radius * std::sin(angle)) + "]";
            }
            return R"({"c":true,"v":[)" + vertices + R"(],"i":[],"o":[]})";
        };
        const auto word = [&letter, &drawn](const int letters, const int points, const std::function<std::string(const std::string&)>& value) {
            std::string text {};
            for (int index { 0 }; index < letters; ++index)
                text += (index == 0 ? "" : ",") + drawn(value(letter(points, index * 20.0)));
            return text;
        };
        const auto group = [](const std::string& items, const std::string& transform) { return R"({"ty":"gr","it":[)" + items + "," + transform + "]}"; };

        // 글자를 merge 하나로 합친 레이어다.
        REQUIRE(opens(shapes(word(58, 38, still) + joined)));
        REQUIRE(opens(shapes(word(22, 77, still) + joined)));
        // 움직이거나, 읽지 못하는 꼴이거나, 앞에서 모양을 바꾸면 모두 가로지르는 것으로 본다.
        REQUIRE(opens(shapes(word(58, 38, moving) + joined)) == false);
        REQUIRE(opens(shapes(word(58, 38, [](const std::string& value) { return R"({"a":0,"x":"value","k":)" + value + "}"; }) + joined)) == false);
        REQUIRE(opens(shapes(word(58, 38, [](const std::string& value) { return R"({"a":0,"k":[],"k":)" + value + "}"; }) + joined)) == false);
        REQUIRE(opens(shapes(word(58, 38, still) + R"(,{"ty":"rd","r":{"a":0,"k":1}})" + joined)) == false);
        REQUIRE(opens(shapes(word(58, 38, still) + "," + fill + joined)));

        // 묶음의 변환이 움직이지 않으면 그 자리로 옮겨 견준다.
        const std::string word_group { word(29, 38, still) };
        const std::string away { R"({"ty":"tr","p":{"a":0,"k":[0,100]},"a":{"a":0,"k":[0,0]},"s":{"a":0,"k":[100,100]},"r":{"a":0,"k":3},"o":{"a":0,"k":100},"sk":{"a":0,"k":0},"sa":{"a":0,"k":0}})" };
        REQUIRE(opens(shapes(group(word_group, away) + "," + word_group + joined)));
        REQUIRE(opens(shapes(group(word_group, R"({"ty":"tr","p":{"a":1,"k":[{"t":0,"s":[0,0]},{"t":9,"s":[0,9]}]}})") + "," + word_group + joined)) == false);
        REQUIRE(opens(shapes(group(word_group, away + "," + away) + "," + word_group + joined)) == false);

        // 톱니가 가로로 난 것과 세로로 난 것을 겹치면 정말로 모두 가로지른다.
        const auto comb = [](const int teeth, const bool upright, const double x) {
            std::string vertices {};
            const auto add = [&vertices, upright, x](const double along, const double across) {
                vertices += (vertices.empty() ? "[" : ",[") + std::to_string((upright ? across : along) + x) + "," + std::to_string(upright ? along : across) + "]";
            };
            for (int index { 0 }; index < teeth; ++index)
            {
                const double tooth { 280.0 * index / teeth };
                add(-2.0, tooth);
                add(280.0, tooth);
                add(280.0, tooth + 126.0 / teeth);
                add(-2.0, tooth + 126.0 / teeth);
            }
            add(-4.0, 280.0);
            add(-4.0, 0.0);
            return R"({"c":true,"v":[)" + vertices + R"(],"i":[],"o":[]})";
        };
        const auto masks = [](const std::string& one, const std::string& other) {
            const std::string head { R"({"mode":"a","inv":false,"o":{"a":0,"k":100},"pt":{"a":0,"k":)" };
            return layered_lottie(1, [&](int) { return ",\"masksProperties\":[" + head + one + "}}," + head + other + "}}]"; });
        };
        REQUIRE(opens(masks(comb(300, false, 0.0), comb(300, true, 0.0))) == false);
        REQUIRE(opens(masks(comb(300, false, 0.0), comb(300, true, 400.0))));
        REQUIRE(opens(shapes(drawn(still(comb(300, false, 0.0))) + "," + drawn(still(comb(300, true, 0.0))) + joined)) == false);
        // 같은 자리에 여러 번 놓인 변은 만나는 자리가 적어도 무겁다.
        REQUIRE(opens(shapes(repeated(R"({"ty":"sh","ks":{"a":0,"k":{"c":true,"v":[[0,0],[9,0],[9,9],[0,9]]}}})", 200) + joined)) == false);
    }
}

TEST_CASE("Lottie modifiers that walk every paint stop at the depth limit and ask to cancel", "[ui][image][lottie][cancel]")
{
    // 윤곽 없는 칠 여럿 뒤의 offset은 저마다 앞의 칠을 모두 돈다.
    const auto walked = [](const int paints, const int offsets) {
        std::string items {};
        for (int index { 0 }; index < paints; ++index)
            items += R"({"ty":"fl"},)";
        for (int index { 0 }; index < offsets; ++index)
            items += R"({"ty":"op"},)";
        items.pop_back();
        return std::string { lottie_head } + R"("layers":[{"ty":4,"ind":1,"ip":0,"op":10,"st":0,"ks":{},"shapes":[)" + items + "]}]}";
    };
    const auto asked_while_opening = [](const std::string& text) {
        const std::shared_ptr<int> asked { std::make_shared<int>(0) };
        luil::image_decode_error error {};
        REQUIRE(luil::decode_lottie_bytes(bytes_of(text), { .cancelled = cancel_after(asked, std::numeric_limits<int>::max()) }, error).valid());
        return *asked;
    };

    luil::image_decode_error error {};
    REQUIRE(luil::decode_lottie_bytes(bytes_of(walked(5'000, 200)), error).valid());
    REQUIRE(luil::decode_lottie_bytes(bytes_of(walked(5'000, 5'000)), error).valid() == false);
    REQUIRE(error.kind == luil::image_decode_error_kind::unsupported_format);

    // 글이 짧아 바이트 수로는 묻지 않는 문서도 도는 동안에는 묻는다.
    REQUIRE(asked_while_opening(walked(5'000, 250)) > asked_while_opening(walked(5'000, 1)));
}

TEST_CASE("Lottie text and unpainted paths repeated through a precomp count by their size", "[ui][image][lottie]")
{
    const auto opens = [](const std::string& text) {
        luil::image_decode_error error {};
        const bool valid { luil::decode_lottie_bytes(bytes_of(text), { .max_document_elements = 10'000 }, error).valid() };
        REQUIRE(error.kind == (valid ? luil::image_decode_error_kind::none : luil::image_decode_error_kind::unsupported_format));
        return valid;
    };
    // `layer`를 품은 precomp를 `uses`번 부른다.
    const auto used = [](const std::string& layer, const int uses) {
        std::string instances {};
        for (int index { 1 }; index <= uses; ++index)
            instances += (index == 1 ? "" : ",") + std::string { R"({"ty":0,"refId":"c","ip":0,"op":10,"st":0,"w":4,"h":4,"ks":{},"ind":)" } + std::to_string(index) + "}";
        return std::string { lottie_head } + R"("assets":[{"id":"c","layers":[)" + layer + R"(]}],"layers":[)" + instances + "]}";
    };
    const auto worded = [](const std::size_t letters) {
        return R"({"ty":5,"ind":1,"ip":0,"op":10,"st":0,"ks":{},"t":{"d":{"k":[{"t":0,"s":{"s":2,"f":"F","t":")" + std::string(letters, 'a') + R"(","j":0,"lh":2,"fc":[1,0,0]}}]},"a":[],"m":{"g":1},"p":{}}})";
    };
    const auto shaped = [](const std::string& items) {
        return R"({"ty":4,"ind":1,"ip":0,"op":10,"st":0,"ks":{},"shapes":[)" + items + "]}";
    };
    std::string vertices { "[0,0]" };
    for (int index { 1 }; index < 4'000; ++index)
        vertices += ",[" + std::to_string(index % 7) + "," + std::to_string(index % 5) + "]";
    const std::string path { R"({"ty":"sh","ks":{"a":0,"k":{"c":true,"v":[)" + vertices + R"(],"i":[],"o":[]}}})" };
    const std::string fill { R"({"ty":"fl","c":{"a":0,"k":[1,0,0,1]},"o":{"a":0,"k":100}})" };
    const std::string group { R"({"ty":"gr","it":[)" + path + "]}" };

    // 글자 4000개와 점 4000개는 저마다 객체 1000개만큼이다. 칠을 받지 않는 경로도, 바깥 칠을 받는 묶음의 경로도 한 번만
    // 센다.
    for (const std::string& layer : { worded(4'000), shaped(path), shaped(fill + "," + path), shaped(group), shaped(path + "," + fill), shaped(group + "," + fill) })
    {
        CAPTURE(layer.substr(0, 96));
        REQUIRE(opens(used(layer, 9)));
        REQUIRE(opens(used(layer, 10)) == false);
    }
    REQUIRE(opens(used(worded(4), 200)));
}

TEST_CASE("Outlines compared after the budget is spent are taken as stacked on each other", "[ui][image][svg][lottie]")
{
    // 견주는 상한(2의 28제곱 짝)을 다 쓰는 윤곽을 먼저 둔다. 아무도 부르지 않아 그 일은 세지 않고, 뒤의 윤곽은 견주지
    // 못한다.
    const auto opens_svg = [](const std::string& content) {
        luil::image_decode_error error {};
        const bool valid { luil::decode_svg_bytes(bytes_of(svg_with(content)), error).valid() };
        REQUIRE(error.kind == (valid ? luil::image_decode_error_kind::none : luil::image_decode_error_kind::unsupported_format));
        return valid;
    };
    // 닿지 않는 가로선 17000개다.
    std::string decoy { R"(<clipPath id="d"><path d=")" };
    for (int line { 1 }; line <= 17'000; ++line)
        decoy += "M0 " + std::to_string(line) + "H1";
    decoy += R"("/></clipPath>)";
    const auto clipped = [](const std::string& data) {
        return R"(<clipPath id="real"><path d=")" + data + R"x("/></clipPath><rect width="4" height="4" clip-path="url(#real)"/>)x";
    };
    // 한 직선을 600번 오간다.
    std::string stacked { "M0 0" };
    for (int time { 0 }; time < 300; ++time)
        stacked += "H100H0";
    REQUIRE(opens_svg(clipped(stacked)) == false);
    REQUIRE(opens_svg(clipped(stacked) + decoy) == false);
    REQUIRE(opens_svg(clipped("M0 0H4V4H0Z") + decoy));

    // Lottie는 부르지 않는 asset의 merge가 상한을 다 쓴다.
    const auto merged = [](const std::string& vertices, const int mode) {
        return R"({"ty":4,"ind":1,"ip":0,"op":10,"st":0,"ks":{},"shapes":[{"ty":"sh","ks":{"a":0,"k":{"c":true,"v":[)" + vertices + R"(],"i":[],"o":[]}}},{"ty":"rc","p":{"a":0,"k":[2,2]},"s":{"a":0,"k":[4,4]},"r":{"a":0,"k":0}},{"ty":"mm","mm":)" + std::to_string(mode) + "}]}";
    };
    std::string zigzag { "[0,0]" };
    for (int index { 1 }; index < 24'000; ++index)
        zigzag += ",[" + std::to_string(index % 2 * 1000) + "," + std::to_string(index) + "]";
    std::string retraced { "[0,0]" };
    for (int index { 1 }; index < 300; ++index)
        retraced += ",[" + std::to_string(index % 2 * 100) + ",0]";
    const auto opens_lottie = [&merged](const std::string& vertices, const std::string& unused) {
        std::string text { lottie_head };
        if (unused.empty() == false)
            text += R"("assets":[{"id":"c","layers":[)" + merged(unused, 2) + "]}],";
        text += R"("layers":[)" + merged(vertices, 3) + "]}";
        luil::image_decode_error error {};
        const bool valid { luil::decode_lottie_bytes(bytes_of(text), error).valid() };
        REQUIRE(error.kind == (valid ? luil::image_decode_error_kind::none : luil::image_decode_error_kind::unsupported_format));
        return valid;
    };
    REQUIRE(opens_lottie(retraced, "") == false);
    REQUIRE(opens_lottie(retraced, zigzag) == false);
    REQUIRE(opens_lottie("[0,0],[4,0],[4,4]", zigzag));
}

TEST_CASE("Blurs and shadows chained on one Lottie layer count by the cube of their number", "[ui][image][lottie]")
{
    // 하나마다 앞의 것을 넓어진 면에 다시 그린다. 시간이 아니라 수로 본다.
    const auto opens = [](const std::string& text, const std::uint64_t limit = 0) {
        luil::image_decode_error error {};
        const bool valid { luil::decode_lottie_bytes(bytes_of(text), { .max_document_elements = limit }, error).valid() };
        REQUIRE(error.kind == (valid ? luil::image_decode_error_kind::none : luil::image_decode_error_kind::unsupported_format));
        return valid;
    };
    const auto listed = [](const std::string_view key, const std::string& item, const int count) {
        std::string text { ",\"" + std::string { key } + "\":[" };
        for (int index { 0 }; index < count; ++index)
            (text += index == 0 ? "" : ",") += item;
        return text + "]";
    };
    const auto chained = [&listed](const std::string_view key, const std::string& item, const int count, const int layers = 1) {
        return layered_lottie(layers, [&](int) { return listed(key, item, count); });
    };
    const auto style = [](const int type) {
        return R"({"ty":)" + std::to_string(type) + R"(,"c":{"a":0,"k":[0,0,0,1]},"o":{"a":0,"k":50},"a":{"a":0,"k":120},"s":{"a":0,"k":200},"d":{"a":0,"k":1},"ch":{"a":0,"k":0}})";
    };
    const std::string blur { R"({"ty":29,"mn":"ADBE Gaussian Blur 2","ef":[{"ty":0,"v":{"a":0,"k":60}},{"ty":7,"v":{"a":0,"k":1}},{"ty":7,"v":{"a":0,"k":0}}]})" };

    // 놓일 자리를 밖으로 넓히는 것마다 같다. 형이나 이름 하나로만 적어도, Skottie가 모르는 이름에 형을 적어도 센다.
    for (const auto& [key, item] : std::vector<std::pair<std::string_view, std::string>> {
             { "ef", blur },
             { "ef", R"({"ty":29,"ef":[]})" },
             { "ef", R"({"ty":25,"mn":"Shadow","ef":[]})" },
             { "ef", R"({"ty":5,"mn":"ADBE Drop Shadow","ef":[]})" },
             { "ef", R"({"ty":5,"mn":"ADBE Motion Blur","ef":[]})" },
             { "sy", style(1) },
             { "sy", style(3) },
         })
    {
        CAPTURE(item);
        REQUIRE(opens(chained(key, item, 1, 2000)));
        REQUIRE(opens(chained(key, item, 3, 100)));
        REQUIRE(opens(chained(key, item, 8)));
        REQUIRE(opens(chained(key, item, 15)));
        REQUIRE(opens(chained(key, item, 16)) == false);
        REQUIRE(opens(chained(key, item, 30)) == false);
        REQUIRE(opens(chained(key, item, 8, 100)) == false);
        // 앱이 올린 상한만큼 열린다.
        REQUIRE(opens(chained(key, item, 16), 2'000'000));
    }

    // 한 레이어의 효과와 스타일은 하나로 이어진다.
    const auto mixed = [&](const int effects, const int styles) {
        return layered_lottie(1, [&](int) { return listed("ef", blur, effects) + listed("sy", style(1), styles); });
    };
    REQUIRE(opens(mixed(8, 7)));
    REQUIRE(opens(mixed(8, 8)) == false);

    // 레이어의 모양을 벗어나지 않는 것과 색만 바꾸는 것은 세지 않는다.
    REQUIRE(opens(chained("sy", style(2), 30)));
    REQUIRE(opens(chained("sy", style(4), 30)));
    REQUIRE(opens(chained("ef", R"({"ty":21,"mn":"ADBE Fill","ef":[]})", 30)));
    REQUIRE(opens(chained("ef", std::string { slider_effect }, 1000)));

    // 마스크의 가장자리를 흐리는 것(`f`)은 마스크마다 흐림 하나다. 이어지지 않아 수에 비례한다.
    const auto mask = [](const std::string& more) { return R"({"mode":"a","o":{"a":0,"k":100},"pt":{"a":0,"k":{"c":true,"v":[[0,0],[4,0],[4,4]]}})" + more + "}"; };
    const std::string feather { mask(R"(,"f":{"a":0,"k":[0,300]})") };
    REQUIRE(opens(chained("masksProperties", feather, 1, 100)));
    REQUIRE(opens(chained("masksProperties", feather, 1, 5000)) == false);
    REQUIRE(opens(chained("masksProperties", feather, 30, 100)));
    REQUIRE(opens(chained("masksProperties", feather, 50, 100)) == false);
    REQUIRE(opens(chained("masksProperties", mask(R"(,"f":{"a":1,"k":[{"t":0,"s":[0,0]},{"t":9,"s":[9,9]}]})"), 1, 5000)) == false);
    REQUIRE(opens(chained("masksProperties", mask(R"(,"f":{"sid":"soft"})"), 1, 5000)) == false);
    for (const std::string_view sharp : { "", R"(,"f":{"a":0,"k":[0,0]})", R"(,"f":{"a":0,"k":0})", R"(,"f":{"a":1,"k":[{"t":0,"s":[0,0]},{"t":9,"s":[0,0]}]})" })
    {
        CAPTURE(sharp);
        REQUIRE(opens(chained("masksProperties", mask(std::string { sharp }), 1, 5000)));
    }

    // 글 애니메이터의 흐림(`bl`)은 글자마다 하나다. 키프레임마다 글이 다르면 가장 긴 것이다.
    const auto worded = [](const std::vector<std::string>& words, const std::vector<std::string>& blurs) {
        std::string documents {};
        for (const std::string& word : words)
            documents += (documents.empty() ? "" : ",") + (R"({"t":)" + std::to_string(documents.size())) + R"(,"s":{"s":4,"f":"none","lh":4,"t":")" + word + "\"}}";
        std::string animators {};
        for (const std::string& amount : blurs)
            animators += (animators.empty() ? "" : ",") + (R"({"s":{"t":0},"a":{"o":{"a":0,"k":50},"bl":)" + amount) + "}}";
        return std::string { lottie_head } + R"("layers":[{"ty":5,"ind":1,"ip":0,"op":10,"st":0,"ks":{},"t":{"d":{"k":[)" + documents + R"(]},"p":{},"m":{"g":1},"a":[)" + animators + "]}}]}";
    };
    const std::string soft { R"({"a":0,"k":[0,400]})" };
    const std::string still { R"({"a":0,"k":[0,0]})" };
    const auto letters = [](const int count) { return std::string(static_cast<std::size_t>(count), 'H'); };
    REQUIRE(opens(worded({ letters(300) }, { soft })));
    REQUIRE(opens(worded({ letters(31000) }, { soft })));
    REQUIRE(opens(worded({ letters(32000) }, { soft })) == false);
    REQUIRE(opens(worded({ letters(100000) }, { soft })) == false);
    REQUIRE(opens(worded({ letters(100000) }, { still })));
    REQUIRE(opens(worded({ letters(100000) }, {})));
    REQUIRE(opens(worded({ letters(32000) }, { still, R"({"a":1,"k":[{"t":0,"s":[0,0]},{"t":9,"s":[9,9]}]})" })) == false);
    REQUIRE(opens(worded({ letters(3), letters(32000), letters(3) }, { soft })) == false);
    // 애니메이터 여럿의 흐림은 더해져 글자마다 하나로 걸린다. 글은 바이트가 아니라 글자로 센다.
    REQUIRE(opens(worded({ letters(20000), letters(20000) }, { soft, soft })));
    std::string syllables {};
    for (int index { 0 }; index < 20000; ++index)
        syllables += "\xea\xb0\x80";
    REQUIRE(opens(worded({ syllables }, { soft })));

    // 부르는 자리마다 다시 그린다.
    const auto called = [&](const int users) {
        std::string text { R"({"v":"5.7.0","fr":10,"ip":0,"op":10,"w":8,"h":8,"assets":[{"id":"a","layers":[{"ty":1,"sc":"#ff0000","sw":8,"sh":8,"ind":1,"ip":0,"op":10,"st":0,"ks":{})" };
        text += listed("ef", blur, 8) + "}]}],\"layers\":[";
        for (int index { 0 }; index < users; ++index)
            text += (index == 0 ? "" : ",") + std::string { R"({"ty":0,"refId":"a","w":8,"h":8,"ind":)" } + std::to_string(index + 1) + R"(,"ip":0,"op":10,"st":0,"ks":{}})";
        return text + "]}";
    };
    REQUIRE(opens(called(7)));
    REQUIRE(opens(called(8)) == false);
}

TEST_CASE("Each GPU backend decides how many colour tables of a Lottie it draws directly", "[ui][image][lottie]")
{
    // Direct3D는 넘으면 프로세스가 끝나고, Metal과 Vulkan은 그 그리기를 버린다. 모르는 백엔드는 가장 좁은 한도로 본다.
    struct expectation
    {
        luil::lottie_backend backend { luil::lottie_backend::unknown };
        std::size_t tables { 0 };
        bool on_cpu { false };
    };
    constexpr expectation expectations[] {
        { luil::lottie_backend::direct3d, 0, false },
        { luil::lottie_backend::direct3d, 1, false },
        { luil::lottie_backend::direct3d, 2, true },
        { luil::lottie_backend::metal, 0, false },
        { luil::lottie_backend::metal, 2, false },
        { luil::lottie_backend::metal, 9, false },
        { luil::lottie_backend::metal, 10, true },
        { luil::lottie_backend::vulkan, 0, false },
        { luil::lottie_backend::vulkan, 2, false },
        { luil::lottie_backend::vulkan, 9, false },
        { luil::lottie_backend::vulkan, 10, true },
        { luil::lottie_backend::unknown, 0, false },
        { luil::lottie_backend::unknown, 1, false },
        { luil::lottie_backend::unknown, 2, true },
    };
    for (const expectation& expected : expectations)
    {
        CAPTURE(static_cast<int>(expected.backend), expected.tables);
        REQUIRE(luil::draws_lottie_on_cpu(expected.backend, expected.tables, false) == expected.on_cpu);
        // 읽는 것이 많은 셰이더는 백엔드를 가리지 않는다.
        REQUIRE(luil::draws_lottie_on_cpu(expected.backend, expected.tables, true));
    }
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

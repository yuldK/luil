#include "luil/theme/ui_theme.h"
#include "luil/ui/image_decode.h"
#include "luil/ui/image_element.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_tree.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/d3d/GrD3DBackendContext.h"
#include "include/gpu/ganesh/d3d/GrD3DDirectContext.h"

#include <catch2/catch_test_macros.hpp>

#include <d3d12.h>
#include <dxgi1_4.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// GPU 렌더러에서 최대 텍스처보다 큰 그림이 비지 않는지를 픽셀로 본다 (image-frames-scaling-design.md).
// 창 없이 Direct3D 12 문맥 하나를 세워 그 위 render target에 `image_element`를 그린다. 하드웨어 어댑터가 없는
// 기계(가상 머신)에서는 건너뛴다 — 그것을 실패로 적으면 GPU가 없는 기계마다 test가 붉다.

namespace {
    struct headless_direct3d
    {
        gr_cp<IDXGIFactory4> factory {};
        gr_cp<IDXGIAdapter1> adapter {};
        gr_cp<ID3D12Device> device {};
        gr_cp<ID3D12CommandQueue> queue {};
        sk_sp<GrDirectContext> context {};

        // 렌더러(`direct3d_skia_renderer.cpp`)와 같은 차례다: 하드웨어 어댑터 → 장치 → 명령 큐 → Skia 문맥.
        [[nodiscard]] bool start()
        {
            if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory))))
                return false;
            for (UINT index { 0 };; ++index)
            {
                IDXGIAdapter1* raw { nullptr };
                if (factory->EnumAdapters1(index, &raw) == DXGI_ERROR_NOT_FOUND)
                    break;
                gr_cp<IDXGIAdapter1> candidate { raw };
                DXGI_ADAPTER_DESC1 description {};
                if (FAILED(candidate->GetDesc1(&description)) || (description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0)
                    continue;
                if (SUCCEEDED(D3D12CreateDevice(candidate.get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device))))
                {
                    adapter = std::move(candidate);
                    break;
                }
            }
            if (!adapter)
                return false;
            D3D12_COMMAND_QUEUE_DESC queue_description {};
            queue_description.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
            if (FAILED(device->CreateCommandQueue(&queue_description, IID_PPV_ARGS(&queue))))
                return false;
            GrD3DBackendContext backend {};
            backend.fAdapter = adapter;
            backend.fDevice = device;
            backend.fQueue = queue;
            context = GrDirectContexts::MakeD3D(backend);
            return context != nullptr;
        }

        ~headless_direct3d()
        {
            if (context != nullptr)
                context->releaseResourcesAndAbandonContext();
        }

        headless_direct3d() = default;
        headless_direct3d(const headless_direct3d&) = delete;
        headless_direct3d(headless_direct3d&&) = delete;
        headless_direct3d& operator=(const headless_direct3d&) = delete;
        headless_direct3d& operator=(headless_direct3d&&) = delete;
    };

    // 한 픽셀 세로 줄무늬 띠다 (짝수 열 빨강, 홀수 열 파랑). 줄인 그림이나 흐린 텍스처로는 같은 무늬가 나오지 않는다.
    [[nodiscard]] luil::ui_image make_strip(const int width, const int height)
    {
        std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u, 0u);
        for (std::size_t index { 0 }; index < pixels.size(); index += 4u)
        {
            const bool even { (index / 4u) % static_cast<std::size_t>(width) % 2u == 0u };
            pixels[index + (even ? 0u : 2u)] = 255u;
            pixels[index + 3u] = 255u;
        }
        return luil::make_rgba_image(width, height, pixels);
    }

    // 띠의 **오른쪽 끝** `width`열을 1:1로, 섞지 않는 표본으로 그리는 tree다. 한 장 텍스처의 한도 밖 열이 그 자리에 든다.
    [[nodiscard]] luil::ui_tree make_picture_tree(const luil::ui_image& image, const int width, const int height)
    {
        luil::image_config config {};
        config.image = image;
        config.fit = luil::image_fit::fill;
        config.source = { static_cast<float>(image.width() - width), 0.0f, static_cast<float>(width), static_cast<float>(height) };
        config.sampling = luil::image_sampling::sharp;
        auto picture { std::make_unique<luil::image_element>(luil::ui_element_id { luil::ui_element_kind::root }, std::move(config)) };
        picture->arrange({ { 0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height) }, 1.0f });
        return luil::ui_tree { std::move(picture) };
    }

    // 표면에 그림 tree를 그리고 한 줄을 읽어 온다 (RGBA, straight).
    [[nodiscard]] std::vector<std::uint8_t> draw_and_read(SkSurface& surface, GrDirectContext* context, const luil::ui_tree& tree, const int width, const int row)
    {
        SkCanvas& canvas { *surface.getCanvas() };
        canvas.clear(SK_ColorBLACK);
        const luil::ui_color_palette palette { luil::color_palette_for(luil::color_theme::dark) };
        luil::draw_context draw {
            .canvas = canvas,
            .palette = palette,
            .scale = 1.0f,
        };
        tree.draw(draw, luil::interaction_snapshot {});
        if (context != nullptr)
            context->flushAndSubmit(GrSyncCpu::kYes);
        std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width) * 4u, 0u);
        const SkImageInfo info { SkImageInfo::Make(width, 1, kRGBA_8888_SkColorType, kUnpremul_SkAlphaType) };
        REQUIRE(surface.readPixels(info, pixels.data(), static_cast<std::size_t>(width) * 4u, 0, row));
        return pixels;
    }

    // 읽은 줄이 띠의 무늬 그대로인가. `first`는 그린 첫 열이 띠에서 몇 번째 열인지다.
    [[nodiscard]] bool matches_stripes(const std::vector<std::uint8_t>& row, const int first)
    {
        for (std::size_t x { 0 }; x * 4u < row.size(); ++x)
        {
            const bool even { (static_cast<std::size_t>(first) + x) % 2u == 0u };
            const std::uint8_t* const pixel { row.data() + x * 4u };
            if (pixel[0] != (even ? 255u : 0u) || pixel[1] != 0u || pixel[2] != (even ? 0u : 255u) || pixel[3] != 255u)
                return false;
        }
        return true;
    }

#if LUIL_TESTS_SVG || LUIL_TESTS_LOTTIE
    [[nodiscard]] std::span<const std::uint8_t> bytes_of(const std::string_view text) noexcept
    {
        return { reinterpret_cast<const std::uint8_t*>(text.data()), text.size() };
    }

    constexpr int vector_surface { 64 };

    // 벡터 그림을 표면의 가장자리에서 떨어뜨려, 픽셀에 걸치는 자리에 놓은 tree다.
    [[nodiscard]] luil::ui_tree make_vector_tree(luil::image_config config)
    {
        config.fit = luil::image_fit::fill;
        config.playback.started = std::chrono::steady_clock::time_point {};
        auto picture { std::make_unique<luil::image_element>(luil::ui_element_id { luil::ui_element_kind::root }, std::move(config)) };
        picture->arrange({ { 8.5f, 7.25f, 48.0f, 48.0f }, 1.0f });
        return luil::ui_tree { std::move(picture) };
    }

    // 같은 그림을 GPU와 CPU 표면에 그려 가운데 줄을 견준다. 빈 그림끼리 같은 것은 같다고 보지 않는다.
    void require_same_on_gpu(GrDirectContext& context, const luil::image_config& config)
    {
        const SkImageInfo info { SkImageInfo::MakeN32Premul(vector_surface, vector_surface, SkColorSpace::MakeSRGB()) };
        const sk_sp<SkSurface> gpu_surface { SkSurfaces::RenderTarget(&context, skgpu::Budgeted::kNo, info) };
        const sk_sp<SkSurface> cpu_surface { SkSurfaces::Raster(info) };
        REQUIRE(gpu_surface != nullptr);
        REQUIRE(cpu_surface != nullptr);
        const luil::ui_tree tree { make_vector_tree(config) };
        const std::vector<std::uint8_t> on_gpu { draw_and_read(*gpu_surface, &context, tree, vector_surface, vector_surface / 2) };
        const std::vector<std::uint8_t> on_cpu { draw_and_read(*cpu_surface, nullptr, tree, vector_surface, vector_surface / 2) };
        int drawn { 0 };
        int different { 0 };
        for (std::size_t x { 0 }; x * 4u < on_cpu.size(); ++x)
        {
            int distance { 0 };
            for (std::size_t channel { 0 }; channel < 3u; ++channel)
                distance = std::max(distance, std::abs(on_gpu[x * 4u + channel] - on_cpu[x * 4u + channel]));
            drawn += on_cpu[x * 4u] + on_cpu[x * 4u + 1u] + on_cpu[x * 4u + 2u] > 24 ? 1 : 0;
            different += distance > 6 ? 1 : 0;
        }
        REQUIRE(drawn > vector_surface / 4);
        // 비스듬한 가장자리의 픽셀은 두 그리기가 조금 다르게 섞는다.
        REQUIRE(different <= 6);
    }
#endif
}

TEST_CASE("An image wider than the GPU texture limit still reaches a Direct3D surface", "[gpu][image][tiling]")
{
    headless_direct3d gpu {};
    if (gpu.start() == false)
        SKIP("There is no hardware Direct3D 12 adapter.");
    // 한도를 손으로 적지 않는다 — 장치마다 다르다. 한도보다 한 픽셀 넓은 그림이면 한 장으로는 올리지 못한다.
    const int limit { gpu.context->maxTextureSize() };
    const luil::ui_image strip { make_strip(limit + 1, 8) };
    REQUIRE(strip.valid());

    constexpr int width { 256 };
    constexpr int height { 8 };
    const SkImageInfo info { SkImageInfo::MakeN32Premul(width, height, SkColorSpace::MakeSRGB()) };
    const sk_sp<SkSurface> surface { SkSurfaces::RenderTarget(gpu.context.get(), skgpu::Budgeted::kNo, info) };
    REQUIRE(surface != nullptr);

    const luil::ui_tree tree { make_picture_tree(strip, width, height) };
    const std::vector<std::uint8_t> row { draw_and_read(*surface, gpu.context.get(), tree, width, height / 2) };
    // 비어 보이면(검정 바탕) 그림이 GPU에 닿지 못한 것이고, 무늬가 흐리면 줄인 텍스처로 대신 그린 것이다.
    REQUIRE(matches_stripes(row, limit + 1 - width));
}

TEST_CASE("The same oversized image draws the same colours on the CPU", "[gpu][image][tiling]")
{
    // CPU에는 텍스처 한도가 없다. 타일 그리기가 CPU 경로를 바꾸지 않았는지 같은 띠로 본다.
    const luil::ui_image strip { make_strip(16385, 8) };
    REQUIRE(strip.valid());
    constexpr int width { 256 };
    constexpr int height { 8 };
    const sk_sp<SkSurface> surface { SkSurfaces::Raster(SkImageInfo::MakeN32Premul(width, height, SkColorSpace::MakeSRGB())) };
    REQUIRE(surface != nullptr);
    const luil::ui_tree tree { make_picture_tree(strip, width, height) };
    const std::vector<std::uint8_t> row { draw_and_read(*surface, nullptr, tree, width, height / 2) };
    REQUIRE(matches_stripes(row, 16385 - width));
}

#if LUIL_TESTS_SVG
TEST_CASE("Text clips an svg until its letters outgrow the element limit", "[ui][image][svg][raster]")
{
    // 글자의 윤곽도 하나씩 합친다. 글자 수로만 세므로 경계는 글꼴에 달리지 않는다. 합쳐서 그리는 것까지 보려면 플랫폼의
    // 글꼴이 있어야 해서 이 실행 파일에 둔다.
    const auto clipped = [](const int letters) {
        return R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 256 16"><defs><clipPath id="c"><text x="0" y="14" font-size="16">)" + std::string(static_cast<std::size_t>(letters), 'H')
            + R"svg(</text></clipPath></defs><rect width="256" height="16" fill="#ff0000" clip-path="url(#c)"/></svg>)svg";
    };
    luil::image_decode_error error {};
    const luil::ui_image image { luil::decode_svg_bytes(bytes_of(clipped(200)), error) };
    REQUIRE(error.empty());
    REQUIRE(image.valid());

    constexpr int width { 256 };
    constexpr int height { 16 };
    const sk_sp<SkSurface> surface { SkSurfaces::Raster(SkImageInfo::MakeN32Premul(width, height, SkColorSpace::MakeSRGB())) };
    REQUIRE(surface != nullptr);
    const std::vector<std::uint8_t> row { draw_and_read(*surface, nullptr, make_picture_tree(image, width, height), width, 11) };
    int painted { 0 };
    int bare { 0 };
    for (std::size_t x { 0 }; x < static_cast<std::size_t>(width); ++x)
    {
        painted += row[x * 4u] > 200u ? 1 : 0;
        bare += row[x * 4u] < 50u ? 1 : 0;
    }
    // 획은 칠해지고 글자 사이는 잘려 바탕이 남는다.
    REQUIRE(painted > 0);
    REQUIRE(bare > 0);

    REQUIRE(luil::decode_svg_bytes(bytes_of(clipped(250)), error).valid() == false);
    REQUIRE(error.kind == luil::image_decode_error_kind::unsupported_format);
}

TEST_CASE("An svg filter at the colour table limit draws on a Direct3D surface", "[gpu][image][svg]")
{
    // 상한이 통과시키는 가장 무거운 filter다. 그리기 하나에 색 표가 이만큼 모여도 프로세스가 끝나지 않아야 한다.
    // 넘는 문서는 여기서 그리지 않는다. 거절은 vector_image_tests.cpp에 있다.
    headless_direct3d gpu {};
    if (gpu.start() == false)
        SKIP("There is no hardware Direct3D 12 adapter.");
    const std::string transfer { R"(<feComponentTransfer><feFuncR type="gamma" exponent="0.9"/><feFuncG type="gamma" exponent="0.8"/></feComponentTransfer>)" };
    const std::string named { R"(<feComponentTransfer result="a"><feFuncR type="gamma" exponent="0.9"/></feComponentTransfer>)" };
    const std::string from_source { R"(<feComponentTransfer in="SourceGraphic"><feFuncG type="gamma" exponent="0.9"/></feComponentTransfer>)" };
    const std::string chained { transfer + transfer + transfer + transfer + transfer };
    for (const std::string& primitives : { chained, transfer + named + from_source + transfer + R"(<feBlend mode="multiply" in2="a"/>)" })
    {
        CAPTURE(primitives);
        // 결과를 놓는 그리기에 가위의 mask까지 더 든다.
        const std::string text {
            R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 4 4"><defs><clipPath id="c"><path d="M0 0L4 0L3 2L4 4L0 4L1 2Z"/><circle cx="2" cy="2" r="1.5"/></clipPath><filter id="f">)" + primitives
                + R"svg(</filter></defs><g clip-path="url(#c)" opacity="0.8"><rect width="4" height="4" fill="#c08040" filter="url(#f)"/></g></svg>)svg"
        };
        luil::image_decode_error error {};
        const luil::ui_image image { luil::decode_svg_bytes(bytes_of(text), error) };
        REQUIRE(error.empty());
        require_same_on_gpu(*gpu.context, { .image = image });
    }
}
#endif

#if LUIL_TESTS_LOTTIE
TEST_CASE("A Lottie with more colour tables than one draw can hold draws the same on a Direct3D surface", "[gpu][image][lottie]")
{
    // 색 효과를 여럿 건 문서는 거절하지 않고 CPU 표면에 그려 얹는다. GPU에 바로 그리면 프로세스가 끝나는 수다.
    // 단언이 없는 Release 패키지는 아홉이나 열이 넘어도 끝나지 않고 그려 내기도 한다. 그 패키지에서도 우회가 꺼진 것이
    // 드러나도록, sampler가 모자라 셰이더를 짓지 못하는 스무 개를 함께 본다.
    headless_direct3d gpu {};
    if (gpu.start() == false)
        SKIP("There is no hardware Direct3D 12 adapter.");
    const auto document = [](const std::string& effects, const std::string& assets, const std::string& layer) {
        return R"({"v":"5.7.0","fr":10,"ip":0,"op":10,"w":4,"h":4,)" + assets + R"("layers":[{)" + layer + R"("ind":1,"ip":0,"op":10,"st":0,"ks":{},"ef":[)" + effects + "]}]}";
    };
    const auto repeated = [](const std::string& effect, const int count) {
        std::string text {};
        for (int index { 0 }; index < count; ++index)
            (text += index == 0 ? "" : ",") += effect;
        return text;
    };
    // 정지점이 많은 gradient는 그것만으로 텍스처 하나를 쓴다.
    std::string stops {};
    for (int index { 0 }; index < 16; ++index)
        stops += (index == 0 ? "" : ",") + std::to_string(index / 15.0) + "," + std::to_string(index % 2 * 0.5 + 0.3) + "," + std::to_string(index % 3 * 0.3 + 0.2) + "," + std::to_string(index % 5 * 0.2);
    const std::string shape {
        R"("ty":4,"shapes":[{"ty":"sr","sy":1,"d":1,"p":{"a":0,"k":[2,2]},"r":{"a":0,"k":0},"pt":{"a":0,"k":5},"or":{"a":0,"k":2},"ir":{"a":0,"k":1.4},"os":{"a":0,"k":0},"is":{"a":0,"k":0}},)"
        R"({"ty":"gf","t":1,"o":{"a":0,"k":100},"s":{"a":0,"k":[0,0]},"e":{"a":0,"k":[4,4]},"g":{"p":16,"k":{"a":0,"k":[)" + stops + "]}}}],"
    };
    const std::string solid { R"("ty":1,"sc":"#c08040","sw":4,"sh":4,)" };
    const std::string levels { R"({"ty":5,"mn":"ADBE Easy Levels2","ef":[{"ty":7,"v":{"a":0,"k":1}},{},{"ty":0,"v":{"a":0,"k":0.02}},{"ty":0,"v":{"a":0,"k":0.98}},{"ty":0,"v":{"a":0,"k":1.05}},{"ty":0,"v":{"a":0,"k":0}},{"ty":0,"v":{"a":0,"k":1}}]})" };
    const std::string precomp { R"("ty":0,"refId":"a","w":4,"h":4,)" };
    const std::string asset { R"("assets":[{"id":"a","layers":[{)" + shape + R"("ind":1,"ip":0,"op":10,"st":0,"ks":{},"ef":[)" + repeated(levels, 5) + "]}]}]," };

    // 셰이더 효과 하나가 레이어를 여러 이름으로 읽는다.
    std::string uniforms {};
    std::string sum {};
    std::string children {};
    for (int index { 0 }; index < 12; ++index)
    {
        const std::string name { "c" + std::to_string(index) };
        uniforms += "uniform shader " + name + ";";
        sum += (index == 0 ? "" : "+") + name + ".eval(p)";
        children += R"(,{"ty":99,"nm":")" + name + "\"}";
    }
    const std::string shader { R"({"ty":5,"mn":"SkSL Shader","ef":[{"sh":")" + uniforms + "half4 main(float2 p){return (" + sum + ")/12;}\"}" + children + "]}" };

    // 이름을 다르게 읽어 표를 세지 못할 문서는 거절되어 그려지지 않는다. 열리면 그리지 않고 실패한다.
    std::string hidden { repeated(levels, 9) };
    for (std::size_t found { hidden.find("Levels2") }; found != std::string::npos; found = hidden.find("Levels2", found + 7))
        hidden.insert(found + 7, "\\u0000x");
    luil::image_decode_error refusal {};
    REQUIRE(luil::decode_lottie_bytes(bytes_of(document(hidden, "", shape)), refusal).valid() == false);
    REQUIRE(refusal.kind == luil::image_decode_error_kind::unsupported_format);

    for (const std::string& text : { document(levels, "", shape), document(repeated(levels, 10), "", shape), document(repeated(levels, 20), "", shape), document(repeated(levels, 5), asset, precomp), document(shader, "", solid) })
    {
        CAPTURE(text);
        luil::image_decode_error error {};
        const luil::ui_lottie scene { luil::decode_lottie_bytes(bytes_of(text), error) };
        REQUIRE(error.empty());
        require_same_on_gpu(*gpu.context, { .lottie = scene });
    }
}
#endif

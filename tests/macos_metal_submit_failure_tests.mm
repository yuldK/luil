#include "host/skia_renderer.h"
#include "macos/cpu_skia_renderer.h"
#include "macos/metal_skia_renderer.h"

#include <catch2/catch_test_macros.hpp>

#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>

#include <CoreGraphics/CoreGraphics.h>

#include <memory>
#include <string>
#include <utility>

// 제출하지 못한 frame을 Metal 렌더러가 스스로 알아채는지를 실제 장치로 본다 (docs/concepts/rendering.md).
//  - 렌더러 안에서 Skia 컨텍스트만 버린다. 장치와 drawable은 멀쩡하므로, 제출 결과를 보지 않으면 빈 화면이 오류 없이 나간다.
//  - 창 없이 layer에 바로 그린다. Metal 장치가 없는 기계(가상 머신·CI)에서는 건너뛴다.
//  - 컨텍스트는 살아 있는데 제출만 실패하는 경우는 이 주입으로 만들지 못한다.
namespace {
    constexpr int width { 96 };
    constexpr int height { 64 };

    [[nodiscard]] bool metal_works()
    {
        return MTLCreateSystemDefaultDevice() != nil;
    }

    [[nodiscard]] CALayer* make_layer()
    {
        CALayer* const layer { [CALayer layer] };
        layer.bounds = CGRectMake(0, 0, width, height);
        return layer;
    }

    [[nodiscard]] luil::frame_state light_frame()
    {
        luil::frame_state state {};
        state.width = width;
        state.height = height;
        state.theme = luil::color_theme::light;
        return state;
    }

    [[nodiscard]] std::unique_ptr<luil::renderer_host> make_host(
        CALayer* const layer, const luil::renderer_mode mode, const luil::renderer_fault_injection fault, std::u8string& error)
    {
        luil::renderer_factories factories {};
        factories.gpu_name = u8"Metal";
        factories.create_gpu = [layer] { return luil::macos::create_metal_skia_renderer((__bridge void*)layer); };
        factories.create_cpu = [layer] { return luil::macos::create_cpu_skia_renderer((__bridge void*)layer); };
        std::unique_ptr<luil::renderer_host> host { luil::renderer_host::create(mode, fault, std::move(factories), error) };
        if (host != nullptr && host->resize(width, height, error) == false)
            return nullptr;
        return host;
    }

    // drawable은 autorelease된다. frame마다 풀을 비우지 않으면 layer의 drawable이 돌아오지 않아 `nextDrawable`이 nil을 주고,
    // 렌더러는 그 frame을 건너뛴 채 참을 답한다 (주입도 다음 frame으로 밀린다).
    [[nodiscard]] bool render(luil::renderer_host& host, const luil::frame_state& state, std::u8string& error)
    {
        @autoreleasepool
        {
            return host.render(state, error);
        }
    }

    [[nodiscard]] bool has_metal_layer(CALayer* const layer)
    {
        for (CALayer* const child in layer.sublayers)
            if ([child isKindOfClass:[CAMetalLayer class]])
                return true;
        return false;
    }

    // CPU 렌더러가 부모 layer에 낸 그림의 크기다. 그림이 없으면 0×0이다.
    [[nodiscard]] CGSize contents_size(CALayer* const layer)
    {
        id const contents { layer.contents };
        if (contents == nil || CFGetTypeID((__bridge CFTypeRef)contents) != CGImageGetTypeID())
            return CGSizeZero;
        CGImageRef const image { (__bridge CGImageRef)contents };
        return CGSizeMake(static_cast<CGFloat>(CGImageGetWidth(image)), static_cast<CGFloat>(CGImageGetHeight(image)));
    }
}

TEST_CASE("A Metal frame that Skia could not submit is an error", "[macos][renderer][metal]")
{
    if (metal_works() == false)
        SKIP("There is no Metal device.");

    CALayer* const layer { make_layer() };
    std::u8string error {};
    std::unique_ptr<luil::renderer_host> host { make_host(layer, luil::renderer_mode::gpu, { .abandon_context_after_frames = 2 }, error) };
    REQUIRE(host != nullptr);
    REQUIRE(render(*host, light_frame(), error));
    REQUIRE(render(*host, light_frame(), error));
    REQUIRE(error.empty());

    REQUIRE_FALSE(render(*host, light_frame(), error));
    REQUIRE(error == u8"Skia failed to submit the Metal frame.");

    // 버려진 컨텍스트를 든 렌더러는 이후의 frame에서도 성공했다고 답하지 않는다. GPU를 요구했으므로 물러서지도 않는다.
    REQUIRE_FALSE(render(*host, light_frame(), error));
    REQUIRE(error == u8"The Skia Metal context was abandoned.");
    REQUIRE(host->backend() == luil::renderer_backend::metal);
    REQUIRE_FALSE(host->used_fallback());
    REQUIRE(contents_size(layer).width == 0);

    // 버려진 컨텍스트로 GPU를 기다리지 않고 사라지고, 달았던 layer도 뗀다.
    host.reset();
    REQUIRE_FALSE(has_metal_layer(layer));
}

TEST_CASE("A Metal frame that Skia could not submit is drawn by the CPU in the same call", "[macos][renderer][metal]")
{
    if (metal_works() == false)
        SKIP("There is no Metal device.");

    CALayer* const layer { make_layer() };
    std::u8string error {};
    const std::unique_ptr<luil::renderer_host> host { make_host(layer, luil::renderer_mode::automatic, { .abandon_context_after_frames = 1 }, error) };
    REQUIRE(host != nullptr);
    REQUIRE(render(*host, light_frame(), error));
    REQUIRE(error.empty());
    REQUIRE(host->backend() == luil::renderer_backend::metal);
    REQUIRE(has_metal_layer(layer));
    REQUIRE(contents_size(layer).width == 0);

    REQUIRE(render(*host, light_frame(), error));
    REQUIRE(error == u8"Skia failed to submit the Metal frame.");
    REQUIRE(host->backend() == luil::renderer_backend::cpu);
    REQUIRE(host->used_fallback());
    // Metal layer가 남으면 CPU의 그림을 덮는다.
    REQUIRE_FALSE(has_metal_layer(layer));
    REQUIRE(contents_size(layer).width == width);
    REQUIRE(contents_size(layer).height == height);

    REQUIRE(render(*host, light_frame(), error));
    REQUIRE(host->backend() == luil::renderer_backend::cpu);
}

TEST_CASE("Only the surface whose Metal frame failed falls back", "[macos][renderer][metal]")
{
    if (metal_works() == false)
        SKIP("There is no Metal device.");

    CALayer* const failed_layer { make_layer() };
    CALayer* const healthy_layer { make_layer() };
    std::u8string error {};
    const auto failed { make_host(failed_layer, luil::renderer_mode::automatic, { .abandon_context_after_frames = 1 }, error) };
    const auto healthy { make_host(healthy_layer, luil::renderer_mode::automatic, {}, error) };
    REQUIRE(failed != nullptr);
    REQUIRE(healthy != nullptr);
    REQUIRE(render(*failed, light_frame(), error));
    REQUIRE(render(*healthy, light_frame(), error));
    REQUIRE(error.empty());

    REQUIRE(render(*failed, light_frame(), error));
    REQUIRE(failed->backend() == luil::renderer_backend::cpu);
    REQUIRE(failed->used_fallback());
    REQUIRE_FALSE(has_metal_layer(failed_layer));

    error.clear();
    for (int frame { 0 }; frame < 4; ++frame)
        REQUIRE(render(*healthy, light_frame(), error));
    REQUIRE(error.empty());
    REQUIRE(healthy->backend() == luil::renderer_backend::metal);
    REQUIRE_FALSE(healthy->used_fallback());
    REQUIRE(has_metal_layer(healthy_layer));
}

TEST_CASE("A healthy Metal surface keeps drawing with the GPU through resizes", "[macos][renderer][metal]")
{
    if (metal_works() == false)
        SKIP("There is no Metal device.");

    // 멀쩡한 frame을 실패로 읽으면 창을 끌 때마다 CPU로 물러서고 돌아오지 않는다.
    CALayer* const layer { make_layer() };
    std::u8string error {};
    const auto host { make_host(layer, luil::renderer_mode::automatic, {}, error) };
    REQUIRE(host != nullptr);
    REQUIRE(render(*host, light_frame(), error));

    luil::frame_state state { light_frame() };
    for (const int extra : { 8, 40, 0, 200, 1 })
    {
        state.width = width + extra;
        state.height = height + extra;
        layer.bounds = CGRectMake(0, 0, state.width, state.height);
        REQUIRE(host->resize(state.width, state.height, error));
        // 그리지 않고 잇달아 바꾸는 길도 같다.
        REQUIRE(host->resize(state.width + 1, state.height, error));
        REQUIRE(host->resize(state.width, state.height, error));
        REQUIRE(render(*host, state, error));
        REQUIRE(render(*host, state, error));
    }
    REQUIRE(error.empty());
    REQUIRE(host->backend() == luil::renderer_backend::metal);
    REQUIRE_FALSE(host->used_fallback());
    REQUIRE(has_metal_layer(layer));
}

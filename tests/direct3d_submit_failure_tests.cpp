#include "win32/composition_device.h"
#include "win32/skia_renderer.h"

#include <catch2/catch_test_macros.hpp>

#include <windows.h>

#include <array>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

// 제출하지 못한 frame을 Direct3D 렌더러가 스스로 알아채는지를 실제 장치로 본다 (docs/concepts/rendering.md).
// 렌더러 안에서 Skia 컨텍스트만 버린다. 장치는 멀쩡하므로 `Present`는 성공하고, 제출 결과를 보지 않으면 빈 화면이
// 오류 없이 나간다. 백버퍼를 표면으로 감싸지 못한 뒤에 다시 만드는 길도 여기서 본다.
// 하드웨어 어댑터가 없는 기계(가상 머신)에서는 건너뛴다.

namespace {
    constexpr int width { 96 };
    constexpr int height { 64 };

    // 활성화하지 않고 띄우는 작은 창이다. 보이지 않는 창의 DC에는 픽셀이 없어 CPU로 그린 결과를 읽지 못한다.
    class test_window
    {
    public:
        test_window()
            : handle_ { CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"", WS_POPUP, 0, 0, width, height, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr) }
        {
            if (handle_ != nullptr)
                ShowWindow(handle_, SW_SHOWNOACTIVATE);
        }

        ~test_window()
        {
            if (handle_ != nullptr)
                DestroyWindow(handle_);
        }

        test_window(const test_window&) = delete;
        test_window(test_window&&) = delete;
        test_window& operator=(const test_window&) = delete;
        test_window& operator=(test_window&&) = delete;

        [[nodiscard]] HWND handle() const noexcept
        {
            return handle_;
        }

        // 창의 GDI 표면에 놓인 픽셀이다. Direct3D로 제시한 그림은 합성에만 있어 여기에 나타나지 않는다.
        [[nodiscard]] COLORREF gdi_pixel() const
        {
            const HDC device_context { GetDC(handle_) };
            const COLORREF color { GetPixel(device_context, width / 2, height / 2) };
            ReleaseDC(handle_, device_context);
            return color;
        }

    private:
        HWND handle_ { nullptr };
    };

    [[nodiscard]] luil::frame_state light_frame()
    {
        luil::frame_state state {};
        state.width = width;
        state.height = height;
        state.theme = luil::color_theme::light;
        return state;
    }

    [[nodiscard]] std::unique_ptr<luil::renderer_host> make_host(
        const test_window& window, const luil::renderer_mode mode, const luil::renderer_fault_injection fault, luil::win32::composition_host& composition, std::u8string& error)
    {
        IDCompositionDevice* const device { mode == luil::renderer_mode::cpu ? nullptr : composition.acquire(error) };
        return luil::win32::create_renderer_host(window.handle(), mode, fault, device, {}, error);
    }

    [[nodiscard]] std::optional<unsigned int> present_count(luil::renderer_host& host)
    {
        const luil::win32::composition_renderer* const renderer { luil::win32::renderer_composition(host) };
        return renderer != nullptr ? renderer->present_count() : std::nullopt;
    }

    struct surface_setup_failure
    {
        luil::win32::surface_setup_fault fault { luil::win32::surface_setup_fault::none };
        std::u8string_view message {};
    };

    // 백버퍼를 표면으로 감싸다 실패하는 두 자리와, 렌더러가 답해야 하는 오류 글의 첫머리다.
    constexpr std::array surface_setup_failures {
        surface_setup_failure { luil::win32::surface_setup_fault::back_buffer, u8"Failed to retrieve a Direct3D back buffer" },
        surface_setup_failure { luil::win32::surface_setup_fault::wrap, u8"Skia failed to wrap a Direct3D back buffer as a surface." },
    };

    [[nodiscard]] bool hardware_direct3d_works()
    {
        const test_window window {};
        luil::win32::composition_host composition {};
        std::u8string error {};
        return make_host(window, luil::renderer_mode::direct3d, {}, composition, error) != nullptr;
    }
}

TEST_CASE("A Direct3D frame that Skia could not submit is an error and is not presented", "[win32][renderer][direct3d][desktop]")
{
    if (hardware_direct3d_works() == false)
        SKIP("There is no hardware Direct3D 12 adapter.");

    const test_window window {};
    luil::win32::composition_host composition {};
    std::u8string error {};
    const auto host { make_host(window, luil::renderer_mode::direct3d, { .abandon_context_after_frames = 2 }, composition, error) };
    REQUIRE(host != nullptr);
    REQUIRE(host->render(light_frame(), error));
    REQUIRE(host->render(light_frame(), error));
    REQUIRE(error.empty());
    const std::optional<unsigned int> presented { present_count(*host) };
    REQUIRE(presented.has_value());
    REQUIRE(*presented > 0);

    // 장치는 멀쩡하므로 장치 상실 사유(HRESULT)가 붙지 않는다.
    REQUIRE_FALSE(host->render(light_frame(), error));
    REQUIRE(error == u8"Skia failed to submit the Direct3D frame.");
    REQUIRE(present_count(*host) == presented);

    // 버려진 컨텍스트를 든 렌더러는 이후의 frame·픽셀 배치 변경·크기 변경에서도 성공했다고 답하지 않는다.
    REQUIRE_FALSE(host->render(light_frame(), error));
    REQUIRE(error == u8"Skia failed to submit the Direct3D frame.");
    luil::frame_state holed { light_frame() };
    const std::array holes { luil::pixel_rect { 0, 0, 8, 8 } };
    holed.holes = holes;
    REQUIRE_FALSE(host->render(holed, error));
    REQUIRE(error == u8"Skia failed to submit pending work before changing the text pixel geometry.");
    REQUIRE_FALSE(host->resize(width + 8, height, error));
    REQUIRE(error == u8"Skia failed to submit pending work before resizing Direct3D resources.");
    REQUIRE(present_count(*host) == presented);
    REQUIRE(host->backend() == luil::renderer_backend::direct3d);
    REQUIRE_FALSE(host->used_fallback());
}

TEST_CASE("A healthy Direct3D surface keeps presenting through resizes and text pixel geometry changes", "[win32][renderer][direct3d][desktop]")
{
    if (hardware_direct3d_works() == false)
        SKIP("There is no hardware Direct3D 12 adapter.");

    // 크기와 픽셀 배치를 바꾸기 앞의 제출은 낼 일이 없을 때가 많다. 그것을 실패로 읽으면 창을 끌 때마다 CPU로 물러선다.
    const test_window window {};
    luil::win32::composition_host composition {};
    std::u8string error {};
    const auto host { make_host(window, luil::renderer_mode::automatic, {}, composition, error) };
    REQUIRE(host != nullptr);
    REQUIRE(host->render(light_frame(), error));

    luil::frame_state state { light_frame() };
    const std::array holes { luil::pixel_rect { 0, 0, 8, 8 } };
    for (const int extra : { 8, 40, 0 })
    {
        state.width = width + extra;
        state.height = height + extra;
        REQUIRE(host->resize(state.width, state.height, error));
        // 그리지 않고 잇달아 바꾸는 길도 같다.
        REQUIRE(host->resize(state.width + 1, state.height, error));
        REQUIRE(host->resize(state.width, state.height, error));
        for (const bool holed : { true, false })
        {
            state.holes = holed ? std::span<const luil::pixel_rect> { holes } : std::span<const luil::pixel_rect> {};
            const std::optional<unsigned int> before { present_count(*host) };
            REQUIRE(before.has_value());
            REQUIRE(host->render(state, error));
            REQUIRE(present_count(*host) == *before + 1);
        }
    }
    REQUIRE(error.empty());
    REQUIRE(host->backend() == luil::renderer_backend::direct3d);
    REQUIRE_FALSE(host->used_fallback());
}

TEST_CASE("A Direct3D surface that failed to resize reports errors until it is rebuilt", "[win32][renderer][direct3d][resize-failure][desktop]")
{
    if (hardware_direct3d_works() == false)
        SKIP("There is no hardware Direct3D 12 adapter.");

    // GPU를 요구한 표면은 CPU로 물러서지 않는다. 표면을 잃은 렌더러가 다음 그리기에서 스스로 답해야 한다.
    const test_window window {};
    luil::win32::composition_host composition {};
    std::u8string error {};
    const auto host { make_host(window, luil::renderer_mode::direct3d, {}, composition, error) };
    REQUIRE(host != nullptr);
    REQUIRE(host->resize(width, height, error));
    REQUIRE(host->render(light_frame(), error));
    const std::optional<unsigned int> presented { present_count(*host) };
    REQUIRE(presented.has_value());

    // Direct3D 12 텍스처 한 변의 상한(16384)을 넘는 크기는 스왑체인이 받지 않는다. 옛 표면은 그 전에 이미 놓였다.
    constexpr int refused_width { 65536 };
    REQUIRE_FALSE(host->resize(refused_width, height, error));
    REQUIRE(error.starts_with(u8"Failed to resize the Direct3D swapchain"));
    error.clear();
    REQUIRE_FALSE(host->render(light_frame(), error));
    REQUIRE_FALSE(error.empty());
    // 글자 픽셀 배치를 바꾸는 frame도 같은 답이다.
    luil::frame_state holed { light_frame() };
    const std::array holes { luil::pixel_rect { 0, 0, 8, 8 } };
    holed.holes = holes;
    error.clear();
    REQUIRE_FALSE(host->render(holed, error));
    REQUIRE_FALSE(error.empty());
    REQUIRE(present_count(*host) == presented);

    // 옛 크기로 돌아와도 표면을 다시 만든다.
    error.clear();
    REQUIRE(host->resize(width, height, error));
    REQUIRE(host->render(light_frame(), error));
    REQUIRE(host->render(holed, error));
    REQUIRE(error.empty());
    REQUIRE(present_count(*host) == *presented + 2);
    REQUIRE(host->backend() == luil::renderer_backend::direct3d);
}

TEST_CASE("A Direct3D surface whose back buffers could not be wrapped is rebuilt by the next frame or resize", "[win32][renderer][direct3d][resize-failure][desktop]")
{
    if (hardware_direct3d_works() == false)
        SKIP("There is no hardware Direct3D 12 adapter.");

    // 앞의 백버퍼는 감싸고 마지막에서 실패한다. 반만 남은 표면을 온전한 것으로 여기면 다음 그리기가 없는 표면에 그린다.
    for (const auto& [fault, message] : surface_setup_failures)
    {
        CAPTURE(static_cast<int>(fault));
        const test_window window {};
        luil::win32::composition_host composition {};
        std::u8string error {};
        const auto host { make_host(window, luil::renderer_mode::direct3d, {}, composition, error) };
        REQUIRE(host != nullptr);
        REQUIRE(host->resize(width, height, error));
        REQUIRE(host->render(light_frame(), error));
        const std::optional<unsigned int> presented { present_count(*host) };
        REQUIRE(presented.has_value());
        luil::win32::composition_renderer* const renderer { luil::win32::renderer_composition(*host) };
        REQUIRE(renderer != nullptr);

        // 여러 frame을 그려 모든 백버퍼를 한 번 넘게 쓴다.
        const auto renders_every_back_buffer = [&](const luil::frame_state& state) {
            error.clear();
            const std::optional<unsigned int> before { present_count(*host) };
            REQUIRE(before.has_value());
            for (int frame { 0 }; frame < 3; ++frame)
                REQUIRE(host->render(state, error));
            REQUIRE(error.empty());
            REQUIRE(present_count(*host) == *before + 3);
            REQUIRE(host->backend() == luil::renderer_backend::direct3d);
            REQUIRE_FALSE(host->used_fallback());
        };

        // 크기 변경 도중의 실패다.
        renderer->fail_next_surface_setup(fault);
        REQUIRE_FALSE(host->resize(width + 8, height, error));
        REQUIRE(error.starts_with(message));
        // 다음 그리기가 표면을 다시 만들다 또 실패하면 그 오류가 답이다.
        luil::frame_state state { light_frame() };
        state.width = width + 8;
        error.clear();
        renderer->fail_next_surface_setup(fault);
        REQUIRE_FALSE(host->render(state, error));
        REQUIRE(error.starts_with(message));
        REQUIRE(present_count(*host) == presented);
        renders_every_back_buffer(state);

        // 글자 픽셀 배치를 바꾸는 frame 도중의 실패다.
        const std::array holes { luil::pixel_rect { 0, 0, 8, 8 } };
        state.holes = holes;
        const std::optional<unsigned int> before_holes { present_count(*host) };
        renderer->fail_next_surface_setup(fault);
        REQUIRE_FALSE(host->render(state, error));
        REQUIRE(error.starts_with(message));
        REQUIRE(present_count(*host) == before_holes);
        renders_every_back_buffer(state);

        // 실패한 크기를 다시 요청해도 크기가 같다고 넘기지 않고 표면을 만든다. 넘기면 두 번째 고장을 만나지 않아 성공으로 답한다.
        renderer->fail_next_surface_setup(fault);
        REQUIRE_FALSE(host->resize(width, height, error));
        REQUIRE(error.starts_with(message));
        renderer->fail_next_surface_setup(fault);
        error.clear();
        REQUIRE_FALSE(host->resize(width, height, error));
        REQUIRE(error.starts_with(message));
        error.clear();
        REQUIRE(host->resize(width, height, error));
        REQUIRE(error.empty());
        state.width = width;
        renders_every_back_buffer(state);
    }
}

TEST_CASE("An automatic surface whose back buffers could not be wrapped falls back within the same call", "[win32][renderer][direct3d][resize-failure][desktop]")
{
    if (hardware_direct3d_works() == false)
        SKIP("There is no hardware Direct3D 12 adapter.");

    const test_window reference_window {};
    luil::win32::composition_host composition {};
    std::u8string error {};
    const auto reference { make_host(reference_window, luil::renderer_mode::cpu, {}, composition, error) };
    REQUIRE(reference != nullptr);
    REQUIRE(reference->resize(width, height, error));
    REQUIRE(reference->render(light_frame(), error));
    const COLORREF expected { reference_window.gdi_pixel() };
    REQUIRE(expected != CLR_INVALID);

    const std::array holes { luil::pixel_rect { 0, 0, 8, 8 } };
    for (const auto& [fault, message] : surface_setup_failures)
    {
        for (const bool during_resize : { true, false })
        {
            CAPTURE(static_cast<int>(fault), during_resize);
            const test_window window {};
            const auto host { make_host(window, luil::renderer_mode::automatic, {}, composition, error) };
            REQUIRE(host != nullptr);
            REQUIRE(host->resize(width, height, error));
            REQUIRE(host->render(light_frame(), error));
            REQUIRE(host->backend() == luil::renderer_backend::direct3d);
            REQUIRE(window.gdi_pixel() != expected);
            luil::win32::composition_renderer* const renderer { luil::win32::renderer_composition(*host) };
            REQUIRE(renderer != nullptr);

            luil::frame_state state { light_frame() };
            error.clear();
            renderer->fail_next_surface_setup(fault);
            if (during_resize)
            {
                state.width = width + 8;
                REQUIRE(host->resize(state.width, state.height, error));
            }
            else
            {
                state.holes = holes;
                REQUIRE(host->render(state, error));
                REQUIRE(window.gdi_pixel() == expected);
            }
            REQUIRE(error.starts_with(message));
            REQUIRE(host->backend() == luil::renderer_backend::cpu);
            REQUIRE(host->used_fallback());
            REQUIRE(luil::win32::renderer_composition(*host) == nullptr);

            // 실패가 한 번뿐이었어도 GPU로 돌아가지 않는다.
            error.clear();
            REQUIRE(host->render(state, error));
            REQUIRE(error.empty());
            REQUIRE(window.gdi_pixel() == expected);
            REQUIRE(host->backend() == luil::renderer_backend::cpu);
        }
    }
}

TEST_CASE("Only the surface whose Direct3D frame failed falls back and shows the CPU frame", "[win32][renderer][direct3d][desktop]")
{
    if (hardware_direct3d_works() == false)
        SKIP("There is no hardware Direct3D 12 adapter.");

    const test_window reference_window {};
    const test_window failed_window {};
    const test_window healthy_window {};
    luil::win32::composition_host composition {};
    std::u8string error {};
    const auto reference { make_host(reference_window, luil::renderer_mode::cpu, {}, composition, error) };
    REQUIRE(reference != nullptr);
    REQUIRE(reference->resize(width, height, error));
    REQUIRE(reference->render(light_frame(), error));
    const COLORREF expected { reference_window.gdi_pixel() };
    REQUIRE(expected != CLR_INVALID);

    const auto failed { make_host(failed_window, luil::renderer_mode::automatic, { .abandon_context_after_frames = 1 }, composition, error) };
    const auto healthy { make_host(healthy_window, luil::renderer_mode::automatic, {}, composition, error) };
    REQUIRE(failed != nullptr);
    REQUIRE(healthy != nullptr);
    REQUIRE(failed->resize(width, height, error));
    REQUIRE(healthy->resize(width, height, error));
    REQUIRE(failed->render(light_frame(), error));
    REQUIRE(healthy->render(light_frame(), error));
    REQUIRE(failed->backend() == luil::renderer_backend::direct3d);
    REQUIRE(failed_window.gdi_pixel() != expected);
    const std::optional<unsigned int> healthy_presented { present_count(*healthy) };
    REQUIRE(healthy_presented.has_value());

    // 같은 호출 안에서 CPU로 물러서고, 그 frame이 창의 GDI 표면까지 나온다.
    REQUIRE(failed->render(light_frame(), error));
    REQUIRE(error == u8"Skia failed to submit the Direct3D frame.");
    REQUIRE(failed->backend() == luil::renderer_backend::cpu);
    REQUIRE(failed->used_fallback());
    REQUIRE(failed_window.gdi_pixel() == expected);

    // 같은 DirectComposition device를 쓰는 다른 표면은 GPU로 계속 그린다.
    error.clear();
    REQUIRE(healthy->render(light_frame(), error));
    REQUIRE(error.empty());
    REQUIRE(healthy->backend() == luil::renderer_backend::direct3d);
    REQUIRE_FALSE(healthy->used_fallback());
    REQUIRE(present_count(*healthy) == *healthy_presented + 1);
}

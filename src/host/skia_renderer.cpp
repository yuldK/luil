#include "host/skia_renderer.h"

#include "text/skia_setup.h"

#include <algorithm>
#include <utility>

namespace luil {
    namespace {
        [[nodiscard]] renderer_factory_result create_with(const std::function<renderer_factory_result()>& factory, const std::u8string& name)
        {
            if (factory == nullptr)
                return { nullptr, name + u8" is not available on this platform." };
            return factory();
        }
    }

    std::unique_ptr<renderer_host> renderer_host::create(const renderer_mode mode, const renderer_fault_injection fault, renderer_factories factories, std::u8string& error)
    {
        // 어느 플랫폼의 어느 백엔드든 렌더러가 Skia를 처음 부르기 전에 세운다.
        prepare_skia();
        if (mode == renderer_mode::cpu)
        {
            renderer_factory_result cpu_result { create_with(factories.create_cpu, u8"CPU rendering") };
            if (cpu_result.renderer == nullptr)
            {
                error = std::move(cpu_result.error);
                return nullptr;
            }

            return std::unique_ptr<renderer_host>(new renderer_host { mode, std::move(factories), std::move(cpu_result.renderer), false, {} });
        }

        renderer_factory_result gpu_result { create_with(factories.create_gpu, factories.gpu_name) };
        if (gpu_result.renderer != nullptr)
            return std::unique_ptr<renderer_host>(new renderer_host { mode, std::move(factories), std::move(gpu_result.renderer), false, fault });
        if (renderer_mode_requires_gpu(mode))
        {
            error = std::move(gpu_result.error);
            return nullptr;
        }

        renderer_factory_result cpu_result { create_with(factories.create_cpu, u8"CPU rendering") };
        if (cpu_result.renderer == nullptr)
        {
            error = u8"Both " + factories.gpu_name + u8" and CPU renderer initialization failed. ";
            error += cpu_result.error;
            return nullptr;
        }

        return std::unique_ptr<renderer_host>(new renderer_host { mode, std::move(factories), std::move(cpu_result.renderer), true, {} });
    }

    renderer_host::renderer_host(const renderer_mode mode, renderer_factories factories, std::unique_ptr<skia_renderer> renderer, const bool used_fallback, const renderer_fault_injection fault) noexcept
        : mode_ { mode }
        , factories_ { std::move(factories) }
        , renderer_ { std::move(renderer) }
        , used_fallback_ { used_fallback }
        , fault_ { fault }
    {
    }

    bool renderer_host::injected_loss_due() noexcept
    {
        if (renderer_->backend() == renderer_backend::cpu)
            return false;
        if (fault_.after_frames > 0 && frames_drawn_ >= fault_.after_frames)
            return true;
        if (fault_.abandon_context_after_frames > 0 && frames_drawn_ == fault_.abandon_context_after_frames)
            renderer_->abandon_context_in_next_frame();
        // 주입할 자리를 지나면 더 세지 않는다. 오래 켜 둔 창에서 값이 넘치지 않게 한다.
        if (frames_drawn_ <= std::max(fault_.after_frames, fault_.abandon_context_after_frames))
            ++frames_drawn_;
        return false;
    }

    skia_renderer& renderer_host::current() noexcept
    {
        return *renderer_;
    }

    renderer_backend renderer_host::backend() const noexcept
    {
        return renderer_->backend();
    }

    bool renderer_host::used_fallback() const noexcept
    {
        return used_fallback_;
    }

    bool renderer_host::resize(const int width, const int height, std::u8string& error)
    {
        width_ = width;
        height_ = height;
        if (renderer_->resize(width, height, error))
            return true;
        if (mode_ != renderer_mode::automatic || renderer_->backend() == renderer_backend::cpu)
            return false;
        if (switch_to_cpu(error) == false)
            return false;
        return renderer_->resize(width, height, error);
    }

    bool renderer_host::render(frame_state state, std::u8string& error)
    {
        state.backend = renderer_->backend();
        state.used_fallback = used_fallback_;

        // 주입된 손실은 실제 렌더를 부르지 않고 실패로 친다 — device lost가
        // **그리는 도중에** 나는 자리를 재현하는 것이 이 주입점의 전부다.
        if (injected_loss_due())
            error = u8"The smoke test injected a " + factories_.gpu_name + u8" device loss.";
        else if (renderer_->render(state, error))
            return true;

        if (mode_ != renderer_mode::automatic || renderer_->backend() == renderer_backend::cpu)
            return false;

        if (switch_to_cpu(error) == false)
            return false;

        state.backend = renderer_->backend();
        state.used_fallback = true;
        return renderer_->render(state, error);
    }

    bool renderer_host::switch_to_cpu(std::u8string& error)
    {
        renderer_factory_result cpu_result { create_with(factories_.create_cpu, u8"CPU rendering") };
        if (cpu_result.renderer == nullptr)
        {
            error += u8" CPU fallback initialization also failed: ";
            error += cpu_result.error;
            return false;
        }

        // **옛 렌더러를 먼저 놓는다.** Win32의 CPU 렌더러는 `GetDC` + `StretchDIBits`로
        // 그리는데, 창이 합성 대상으로 남아 있는 동안 그 픽셀은 visual tree
        // 아래에 깔려 화면에 닿지 못한다. Direct3D 렌더러의 소멸자가 창의
        // `IDCompositionTarget`을 놓아 주어야 GDI가 드러난다
        // (webview-composition-design.md). 다른 플랫폼도 표면 하나에 제시 경로가 둘
        // 붙지 않도록 같은 순서를 쓴다.
        //  - 대입 한 줄로도 같은 순서지만(`unique_ptr`은 새 것을 담은 뒤 옛 것을
        //    지우고, 어느 쪽이든 다음 `render`보다 앞이다), 그 순서가 화면의
        //    **정확성**이라 한 줄을 따로 세워 읽는 사람이 지우지 못하게 한다.
        renderer_.reset();
        renderer_ = std::move(cpu_result.renderer);
        used_fallback_ = true;
        return true;
    }
}

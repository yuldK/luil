#pragma once

#include "host/skia_renderer.h"
#include "luil/app/webview.h"
#include "win32/layered_placement.h"

#include <windows.h>

#include <memory>
#include <optional>
#include <string>

struct IDCompositionDevice;
struct IDCompositionVisual;

namespace luil::win32 {
    // CPU 렌더러가 frame을 창에 내는 방식이다.
    struct cpu_presentation
    {
        // 레이어드 창에 `UpdateLayeredWindow`로 낸다. 거짓이면 창 DC에 복사한다.
        bool layered { false };
        // 레이어드 창에서 알파 0 픽셀을 그대로 둔다 (마우스가 뒤 창으로 지나간다).
        // 거짓이면 바탕 알파가 0인 frame에서 알파 0 픽셀을 1로 올린다.
        bool click_through { false };
    };

    // 백버퍼를 표면으로 감싸다 실패하는 자리다 (시험 전용).
    enum class surface_setup_fault
    {
        none,
        // 스왑체인이 백버퍼를 주지 않는다.
        back_buffer,
        // Skia가 백버퍼를 감싸지 못한다.
        wrap,
    };

    // DirectComposition에 제시하는 렌더러다 (Direct3D).
    // 렌더러 interface(host/skia_renderer.h)는 플랫폼을 모르므로 합성 자리는 이 확장이 낸다.
    class composition_renderer : public skia_renderer
    {
    public:
        // 이 표면에서 웹뷰가 선택한 층의 부모 visual이다.
        [[nodiscard]] virtual IDCompositionVisual* webview_parent(webview_layer layer) noexcept = 0;
        // 스왑체인이 지금까지 받은 표시 횟수다. 읽지 못하면 nullopt다 (시험 전용).
        // 제출하지 못한 frame이 화면에 닿지 않았음을 밖에서 볼 길이 이것뿐이다.
        [[nodiscard]] virtual std::optional<unsigned int> present_count() const noexcept = 0;
        // 다음에 표면을 감쌀 때 이 자리에서 한 번만 실패한다 (시험 전용).
        // 앞의 백버퍼는 이미 감싼 뒤인 마지막 백버퍼에서 실패해, 감싼 것까지 놓는지가 드러난다.
        virtual void fail_next_surface_setup(surface_setup_fault fault) noexcept = 0;
    };

    // 레이어드 창에 `UpdateLayeredWindow`로 내는 렌더러다 (CPU).
    // 그 호출은 그림과 함께 창의 위치·크기를 받으므로, 미룬 배치를 frame과 같은 합성에 낸다
    // (layered-presentation-design.md).
    class layered_renderer : public skia_renderer
    {
    public:
        // 다음 `render`가 창을 이 사각형으로 옮기며 낸다. 비우면 지금 자리에 낸다.
        //  - 크기는 그 frame의 크기와 같아야 한다 — 표면이 frame을 이 크기로 세운다.
        virtual void place_next_frame(std::optional<screen_bounds> bounds) noexcept = 0;
    };

    // 지금 렌더러가 레이어드 창에 내는가다. 아니면 nullptr다.
    [[nodiscard]] layered_renderer* renderer_layered(renderer_host& host) noexcept;

    // 지금 렌더러가 내주는 웹뷰 자리다.
    //
    // 없으면 nullptr다 — CPU 렌더러가 그렇다. 그 백엔드에는 합성이 없어
    // 웹뷰가 설 자리도 없고, 자리표의 placeholder가 그 사실을 화면에 남긴다
    // (webview-composition-design.md).
    //  - CPU로 물러선 창은 여기서 nullptr가 되고, 그 순간 웹뷰는 설 자리를 잃는다.
    [[nodiscard]] composition_renderer* renderer_composition(renderer_host& host) noexcept;

    // 창 하나의 렌더러를 세운다.
    // `composition`은 Direct3D 제시가 붙을 DirectComposition device다
    // (프로세스에 하나 — composition_device.h). nullptr이면 Direct3D를
    // 만들지 않는다: 합성 스왑체인은 device 없이 화면에 닿지 못하므로
    // 그것이 곧 "Direct3D를 쓸 수 없다"이고, automatic 모드는 CPU로 물러선다.
    //  - `layered`면 CPU 렌더러가 레이어드 창에 낸다. 창은 `WS_EX_LAYERED`로 만들어져 있어야 하고, mode는
    //    표면이 이미 CPU로 정해 넘긴다 (레이어드 창에는 합성 스왑체인이 붙지 않는다).
    [[nodiscard]] std::unique_ptr<renderer_host> create_renderer_host(
        HWND window, renderer_mode mode, renderer_fault_injection fault, IDCompositionDevice* composition, const cpu_presentation& presentation, std::u8string& error);

    [[nodiscard]] renderer_factory_result create_cpu_skia_renderer(HWND window, const cpu_presentation& presentation);
    // 이 빌드에 Direct3D 렌더러가 들어 있는가 (LUIL_ENABLE_DIRECT3D).
    // 없으면 표면은 DirectComposition device도 묻지 않는다 — 쓸 곳이 없는데
    // 물으면 그 때문에 프로세스에 device가 생긴다.
    [[nodiscard]] bool direct3d_renderer_built() noexcept;
    // 합성 스왑체인을 만들어 `composition`이 만든 visual에 얹는다.
    // 창의 `IDCompositionTarget`도 이 렌더러가 소유한다 — HWND당 하나뿐인 자원이라
    // 렌더러가 살아 있는 동안만 창이 합성 대상이고, 놓으면 GDI가 다시 드러난다
    // (webview-composition-design.md).
    [[nodiscard]] renderer_factory_result create_direct3d_skia_renderer(HWND window, IDCompositionDevice* composition);
}

#pragma once

#include <cstddef>

namespace luil {
    // Lottie 장면을 그릴 canvas의 GPU 백엔드다. CPU 표면으로 돌아갈지를 가리는 데 쓴다.
    enum class lottie_backend
    {
        // context가 없거나(명령만 적는 canvas) 한도를 정하지 않은 백엔드다. 가장 좁은 한도로 본다.
        unknown,
        direct3d,
        metal,
        vulkan,
    };

    // 표가 없는 그리기도 텍스처를 일곱까지 쓴다: 작은 도형이나 글리프의 atlas 네 쪽, gradient, 가위의 mask, 섞을 때
    // 읽는 바탕. 백엔드가 그리기 하나에 다루는 수에서 이것을 뺀 만큼만 색 표에 내준다.
    inline constexpr std::size_t lottie_reserved_textures { 7 };
    // Skia의 Direct3D 12 백엔드가 그리기 하나에 다루는 텍스처의 수다. 넘으면 배열 밖을 읽는다 — 잡을 수 있는 실패가
    // 아니다.
    inline constexpr std::size_t direct3d_draw_textures { 8 };
    // Metal의 한도이고 Vulkan이 보장하는 가장 작은 한도다. 넘으면 Skia가 그 그리기를 버린다.
    inline constexpr std::size_t sampled_draw_textures { 16 };

    // GPU에 바로 그리지 않고 CPU 표면에 그려 얹어야 하는가.
    //  - `tables`는 그리기 하나에 모일 수 있는 색 표의 수다. Skottie는 레이어의 색 효과를 바로 그리지 않고 자손의
    //    그리기까지 내려 합치며, 그 가운데 levels·tritone·toner는 하나마다 색 표를 텍스처로 더한다.
    //  - `crowded_shader`는 문서가 품은 셰이더 하나가 읽는 것이 많은가다. 수를 세지 않으므로 백엔드를 가리지 않는다.
    //  - 색 효과를 여럿 건 문서는 흔하므로 거절하지 않는다. CPU 그리기에는 이 한도가 없다.
    [[nodiscard]] constexpr bool draws_lottie_on_cpu(const lottie_backend backend, const std::size_t tables, const bool crowded_shader) noexcept
    {
        if (crowded_shader)
            return true;
        const bool sampled { backend == lottie_backend::metal || backend == lottie_backend::vulkan };
        return tables > (sampled ? sampled_draw_textures : direct3d_draw_textures) - lottie_reserved_textures;
    }
}

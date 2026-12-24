#include "fuzz_support.h"

#include "luil/ui/image_decode.h"

#include <cstddef>
#include <cstdint>
#include <span>

// 받은 그림 파일이다. 형식은 바이트가 정하므로 같은 입력을 모든 문에 넣는다.
//  - Skia의 코덱·SVG·Lottie는 계측하지 않은 패키지다. 새 길을 찾는 신호는 luil의 코드에서만 온다.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* const data, const std::size_t size)
{
    const std::span<const std::uint8_t> bytes { data, size };
    // 상한을 낮춰 머리만 큰 입력이 메모리와 시간을 다 쓰지 않게 한다.
    luil::image_decode_options options {};
    options.max_source_pixels = 1u << 20;

    luil::image_decode_error still_error {};
    luil_fuzz::require(luil::decode_image_bytes(bytes, options, still_error).valid() == still_error.empty());
    luil::image_decode_error animated_error {};
    luil_fuzz::require(luil::decode_animated_image_bytes(bytes, options, animated_error).valid() == animated_error.empty());
    luil::image_decode_error table_error {};
    static_cast<void>(luil::read_image_frames_bytes(bytes, options, table_error));
    luil::image_decode_error svg_error {};
    luil_fuzz::require(luil::decode_svg_bytes(bytes, options, svg_error).valid() == svg_error.empty());
    luil::image_decode_error lottie_error {};
    luil_fuzz::require(luil::decode_lottie_bytes(bytes, options, lottie_error).valid() == lottie_error.empty());
    return 0;
}

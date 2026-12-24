#include "fuzz_support.h"

#include "luil/ui/clipboard_image.h"
#include "luil/ui/image_decode.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

// 다른 앱이 클립보드에 올린 DIB다. 머리의 크기·마스크·팔레트 수를 믿을 수 없다.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* const data, const std::size_t size)
{
    luil::clipboard_data clipboard {};
    clipboard.image_format = luil::clipboard_image_format::dib;
    clipboard.image = std::make_shared<const std::vector<std::uint8_t>>(data, data + size);

    // 상한을 낮춰 머리만 큰 입력이 메모리와 시간을 다 쓰지 않게 한다.
    luil::image_decode_options options {};
    options.max_source_pixels = 1u << 20;
    luil::image_decode_error error {};
    const luil::ui_image image { luil::decode_clipboard_image(clipboard, options, error) };
    luil_fuzz::require(image.valid() == error.empty());
    return 0;
}

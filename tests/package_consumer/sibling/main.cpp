#include "luil/ui/image_encode.h"

#include <array>
#include <cstdint>
#include <string>

// Skia가 링크되지 않으면 여기서 링크가 멈춘다.
int main()
{
    constexpr std::array<std::uint8_t, 4> red { 255, 0, 0, 255 };
    std::u8string error {};
    return luil::encode_png(luil::make_rgba_image(1, 1, red), error).empty() ? 1 : 0;
}

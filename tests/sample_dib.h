#pragma once

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <vector>

// Windows DIB 블록(파일 머리가 없는 클립보드 그림)을 바이트로 짓는다. Windows 헤더를 쓰지 않아 어느 플랫폼에서나 돈다.
// 시험(clipboard_image_tests.cpp)과 퍼징의 씨앗(fuzz/seeds.cpp)이 함께 쓴다.
namespace luil::testing {
    struct rgba
    {
        std::uint8_t red { 0 };
        std::uint8_t green { 0 };
        std::uint8_t blue { 0 };
        std::uint8_t alpha { 255 };

        [[nodiscard]] bool operator==(const rgba&) const noexcept = default;
    };

    inline constexpr std::uint32_t bi_rgb { 0 };
    inline constexpr std::uint32_t bi_bitfields { 3 };

    // 짓는 DIB의 모양이다. 마스크는 R·G·B·A 순이다.
    struct dib_spec
    {
        std::uint32_t header_size { 40 };
        int width { 0 };
        // 양수면 아래에서 위로 쌓는다.
        int height { 0 };
        std::uint16_t bit_count { 32 };
        std::uint32_t compression { bi_rgb };
        std::array<std::uint32_t, 4> masks {};
        // 8비트 팔레트 그림의 색이다 (그때 `pixels`의 빨강 칸이 색 번호다).
        std::vector<rgba> palette {};
    };

    inline void put_u16(std::vector<std::uint8_t>& bytes, const std::size_t offset, const std::uint16_t value)
    {
        bytes[offset] = static_cast<std::uint8_t>(value & 0xFFu);
        bytes[offset + 1] = static_cast<std::uint8_t>(value >> 8);
    }

    inline void put_u32(std::vector<std::uint8_t>& bytes, const std::size_t offset, const std::uint32_t value)
    {
        for (std::size_t index = 0; index < 4; ++index)
            bytes[offset + index] = static_cast<std::uint8_t>((value >> (index * 8)) & 0xFFu);
    }

    [[nodiscard]] inline std::uint32_t place(const std::uint8_t value, const std::uint32_t mask)
    {
        return mask == 0 ? 0u : (static_cast<std::uint32_t>(value) << std::countr_zero(mask)) & mask;
    }

    // 위에서 아래로 적은 픽셀로 DIB 블록을 짓는다. 행은 4바이트로 맞추고, 높이가 양수면 아래 행부터 적는다.
    [[nodiscard]] inline std::vector<std::uint8_t> make_dib(const dib_spec& spec, const std::vector<rgba>& pixels)
    {
        const bool trailing { spec.compression == bi_bitfields && spec.header_size == 40 };
        const std::size_t masks_bytes { trailing ? 12u : 0u };
        const std::size_t palette_bytes { spec.palette.size() * 4u };
        const std::size_t rows { static_cast<std::size_t>(std::abs(spec.height)) };
        const std::size_t width { static_cast<std::size_t>(spec.width) };
        const std::size_t stride { ((width * spec.bit_count + 31u) / 32u) * 4u };
        const std::size_t offset { spec.header_size + masks_bytes + palette_bytes };
        std::vector<std::uint8_t> bytes(offset + stride * rows, 0u);

        put_u32(bytes, 0, spec.header_size);
        put_u32(bytes, 4, static_cast<std::uint32_t>(spec.width));
        put_u32(bytes, 8, static_cast<std::uint32_t>(spec.height));
        put_u16(bytes, 12, 1);
        put_u16(bytes, 14, spec.bit_count);
        put_u32(bytes, 16, spec.compression);
        put_u32(bytes, 20, static_cast<std::uint32_t>(stride * rows));
        put_u32(bytes, 32, static_cast<std::uint32_t>(spec.palette.size()));
        const std::size_t mask_origin { trailing ? spec.header_size : 40u };
        if (spec.compression == bi_bitfields || spec.header_size >= 56)
            for (std::size_t index = 0; index < (spec.header_size >= 56 ? 4u : 3u); ++index)
                put_u32(bytes, mask_origin + index * 4u, spec.masks[index]);
        for (std::size_t index = 0; index < spec.palette.size(); ++index)
        {
            const std::size_t at { spec.header_size + masks_bytes + index * 4u };
            bytes[at] = spec.palette[index].blue;
            bytes[at + 1] = spec.palette[index].green;
            bytes[at + 2] = spec.palette[index].red;
        }

        for (std::size_t row = 0; row < rows; ++row)
        {
            const std::size_t stored_row { spec.height > 0 ? rows - 1u - row : row };
            for (std::size_t column = 0; column < width; ++column)
            {
                const rgba& pixel { pixels[row * width + column] };
                const std::size_t at { offset + stored_row * stride + column * spec.bit_count / 8u };
                if (spec.bit_count == 8)
                    bytes[at] = pixel.red;
                else if (spec.bit_count == 24)
                {
                    bytes[at] = pixel.blue;
                    bytes[at + 1] = pixel.green;
                    bytes[at + 2] = pixel.red;
                }
                else if (spec.compression == bi_rgb)
                {
                    bytes[at] = pixel.blue;
                    bytes[at + 1] = pixel.green;
                    bytes[at + 2] = pixel.red;
                    bytes[at + 3] = pixel.alpha;
                }
                else
                    put_u32(bytes, at,
                        place(pixel.red, spec.masks[0]) | place(pixel.green, spec.masks[1]) | place(pixel.blue, spec.masks[2]) | place(pixel.alpha, spec.masks[3]));
            }
        }
        return bytes;
    }
}

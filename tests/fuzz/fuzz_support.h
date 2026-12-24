#pragma once

#include <cstdint>
#include <cstdlib>
#include <span>
#include <string_view>

// 퍼징 진입점이 함께 쓰는 것이다. 진입점마다 파일 하나와 `LLVMFuzzerTestOneInput` 하나를 둔다 (libFuzzer가 정한 이름이다).
namespace luil_fuzz {
    // 분석기의 계약이 깨졌다. 멈추면 libFuzzer가 그 입력을 파일로 남긴다.
    inline void require(const bool condition) noexcept
    {
        if (condition == false)
            std::abort();
    }

    // 받은 바이트를 글로 본다. 올바른 UTF-8이라는 보장은 없다.
    [[nodiscard]] inline std::u8string_view text_of(const std::span<const std::uint8_t> bytes) noexcept
    {
        return { reinterpret_cast<const char8_t*>(bytes.data()), bytes.size() };
    }
}

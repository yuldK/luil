#include "fuzz_support.h"

#include "macos/instance_message.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>

// macOS의 둘째 인스턴스가 Unix 소켓으로 보내는 글이다. 받는 쪽처럼 머리를 읽고, 머리가 말한 만큼만 몸으로 읽는다.
// 읽은 글을 다시 지으면 받은 바이트가 그대로 나와야 한다.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* const data, const std::size_t size)
{
    const std::span<const std::byte> bytes { std::as_bytes(std::span { data, size }) };
    const auto header { luil::macos::decode_instance_header(bytes.first(std::min(size, luil::macos::instance_header_bytes))) };
    if (header.ok() == false || header.body_bytes > size - luil::macos::instance_header_bytes)
        return 0;

    const std::span<const std::byte> message { bytes.first(luil::macos::instance_header_bytes + header.body_bytes) };
    const auto decoded { luil::macos::decode_instance_body(message.subspan(luil::macos::instance_header_bytes)) };
    if (decoded.ok() == false)
        return 0;

    const auto encoded { luil::macos::encode_instance_message(decoded.value.arguments, decoded.value.working_directory, decoded.activate) };
    luil_fuzz::require(encoded.ok());
    luil_fuzz::require(std::ranges::equal(encoded.bytes, message));
    return 0;
}

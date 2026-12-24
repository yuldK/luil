#include "fuzz_support.h"

#include "win32/instance_message.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>

// 같은 데스크톱의 아무 프로세스나 보낼 수 있는 WM_COPYDATA다. 읽은 글을 다시 지으면 받은 바이트가 그대로 나와야 한다.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* const data, const std::size_t size)
{
    const std::span<const std::byte> bytes { std::as_bytes(std::span { data, size }) };
    const auto decoded { luil::win32::decode_instance_message(luil::win32::instance_message_tag, bytes) };
    if (decoded.ok() == false)
        return 0;

    const auto encoded { luil::win32::encode_instance_message(decoded.value.arguments, decoded.value.working_directory, decoded.activate) };
    luil_fuzz::require(encoded.ok());
    luil_fuzz::require(std::ranges::equal(std::as_bytes(std::span { encoded.units }), bytes));
    return 0;
}

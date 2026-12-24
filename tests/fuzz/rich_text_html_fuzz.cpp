#include "fuzz_support.h"

#include "luil/ui/rich_text.h"

#include <cstddef>
#include <cstdint>

// 다른 앱이 클립보드에 올린 HTML이다. 읽은 조각은 다시 내고 읽어도 같아야 한다 (rich_text.h의 계약).
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* const data, const std::size_t size)
{
    const luil::rich_text_fragment fragment { luil::rich_text_from_html(luil_fuzz::text_of({ data, size })) };
    luil_fuzz::require(luil::rich_text_from_html(luil::rich_text_to_html(fragment.text, fragment.format)) == fragment);
    return 0;
}

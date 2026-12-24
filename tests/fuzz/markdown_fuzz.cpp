#include "fuzz_support.h"

#include "luil/ui/markdown_element.h"

#include <cstddef>
#include <cstdint>

// 남이 쓴 마크다운이다. 구간은 블록의 글 안에 차례로 서야 한다. 그리는 쪽이 그 자리로 글을 자른다.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* const data, const std::size_t size)
{
    for (const luil::markdown_block& block : luil::parse_markdown(luil_fuzz::text_of({ data, size })))
    {
        std::size_t previous { 0 };
        for (const luil::markdown_span& span : block.spans)
        {
            luil_fuzz::require(previous <= span.begin);
            luil_fuzz::require(span.begin <= span.end);
            luil_fuzz::require(span.end <= block.text.size());
            previous = span.end;
        }
    }
    return 0;
}

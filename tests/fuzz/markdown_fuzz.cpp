#include "fuzz_support.h"

#include "luil/ui/markdown_element.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>

// 남이 쓴 마크다운이다. 구간은 블록의 글 안에 차례로 서야 한다. 그리는 쪽이 그 자리로 글을 자른다.
// 링크 하나의 구간은 모두 한 블록에 있어야 한다. markdown_element가 블록마다 링크 자식을 세운다.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* const data, const std::size_t size)
{
    std::size_t last_link { 0 };
    for (const luil::markdown_block& block : luil::parse_markdown(luil_fuzz::text_of({ data, size })))
    {
        const std::size_t earlier_links { last_link };
        std::size_t previous { 0 };
        for (const luil::markdown_span& span : block.spans)
        {
            luil_fuzz::require(previous <= span.begin);
            luil_fuzz::require(span.begin <= span.end);
            luil_fuzz::require(span.end <= block.text.size());
            previous = span.end;
            luil_fuzz::require(span.link.empty() || span.link_id > earlier_links);
            last_link = std::max(last_link, span.link_id);
        }
    }
    return 0;
}

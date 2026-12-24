#include "macos/paste_text.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

// macOS와 iOS의 붙여넣기가 재는 첫 줄의 길이다 (src/macos/paste_text.h). Foundation을 모르는 순수 층이라 core test에서 돈다.
namespace {
    // `NSString`의 `getCharacters:range:`를 흉내 낸다. 읽은 구간의 끝도 적는다.
    [[nodiscard]] std::size_t first_line_units(const std::u16string_view text, std::size_t* const read_end = nullptr)
    {
        return luil::macos::single_line_paste_units<char16_t>(text.size(), [text, read_end](char16_t* const buffer, const std::size_t begin, const std::size_t count) {
            REQUIRE(count > 0);
            REQUIRE(begin + count <= text.size());
            text.copy(buffer, count, begin);
            if (read_end != nullptr)
                *read_end = begin + count;
        });
    }
}

TEST_CASE("macOS and iOS measure only the first line for a single-line paste", "[macos][ios][paste]")
{
    CHECK(first_line_units(u"") == 0);
    CHECK(first_line_units(u"secret") == 6);
    CHECK(first_line_units(u"secret\n") == 6);
    CHECK(first_line_units(u"a\r\nb") == 1);
    CHECK(first_line_units(u"a\tb") == 1);
    CHECK(first_line_units(u"\nfoo") == 0);
    // 길이는 UTF-16 단위다. U+1F600은 둘이다.
    CHECK(first_line_units(u"가\U0001F600\n나") == 3);
}

TEST_CASE("macOS and iOS find the first line across read boundaries and stop there", "[macos][ios][paste]")
{
    for (const std::size_t length : std::vector<std::size_t> { 4095, 4096, 4097, 9000 })
    {
        const std::u16string line(length, u'x');
        CHECK(first_line_units(line) == length);
        std::size_t read_end { 0 };
        CHECK(first_line_units(line + u'\n' + std::u16string(100'000, u'y'), &read_end) == length);
        // 첫 줄 뒤의 긴 글은 읽지 않는다.
        CHECK(read_end <= length + 4096);
    }
}

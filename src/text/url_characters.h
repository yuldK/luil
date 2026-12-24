#pragma once

#include <cstddef>
#include <string_view>

namespace luil {
    // 주소에 URI에 올 수 없는 글자(빈칸·`"`·`<`·`>`·백틱)나 제어 문자가 섞였는가다.
    //  - 처리기의 명령 줄은 보통 `"%1"` 꼴이고 셸은 주소를 그대로 끼우므로, 따옴표가 그 인용을 닫으면 뒤의 글이 처리기의
    //    다른 인자가 된다. OS나 브라우저가 공백·제어 문자를 걸러 읽으면 본 scheme과 열리는 scheme이 달라진다.
    //  - 여는 검사(`url_scheme_allowed`)와 링크를 세우는 자리(markdown, HTML 읽기)가 이 판정 하나를 쓴다. 열 수 없는
    //    주소는 링크로 세우지 않는다.
    [[nodiscard]] constexpr bool url_has_unopenable_character(const std::u8string_view url) noexcept
    {
        constexpr std::u8string_view excluded { u8" \"<>`" };
        if (url.find_first_of(excluded) != std::u8string_view::npos)
            return true;
        for (std::size_t index { 0 }; index < url.size(); ++index)
        {
            const char8_t byte { url[index] };
            if (byte < 0x20 || byte == 0x7F)
                return true;
            // C1 제어 문자(U+0080~U+009F)는 UTF-8로 C2 80~C2 9F다.
            if (byte == 0xC2 && index + 1 < url.size() && url[index + 1] >= 0x80 && url[index + 1] <= 0x9F)
                return true;
        }
        return false;
    }
}

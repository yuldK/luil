#pragma once

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

// 끌기의 형식 이름 규칙이다 (os-dragdrop-design.md). AppKit을 모르는 값 규칙이라 다른 플랫폼에서도 시험한다.
//  - macOS의 형식 이름은 붙여넣기 판의 UTI다. `drag_payload::has_format`은 글자 그대로 견주므로, 같은 뜻의 Win32 이름을
//    함께 실어야 앱의 판정 하나가 두 플랫폼에서 돈다. 대응표는 여기 하나이고 원시 데이터를 읽는 도우미도 이것을 본다.
namespace luil::macos {
    struct drag_format_pair
    {
        std::u8string_view win32 {};
        std::u8string_view uti {};
        // 끌기의 형식 목록에 이 Win32 이름을 함께 싣는가. 아니면 원시 데이터를 읽을 때만 받는다.
        bool listed { false };
    };

    inline constexpr drag_format_pair drag_format_pairs[] {
        { u8"CF_UNICODETEXT", u8"public.utf8-plain-text", true },
        { u8"UniformResourceLocatorW", u8"public.url", true },
        { u8"HTML Format", u8"public.html", true },
        { u8"PNG", u8"public.png", true },
        { u8"CF_TEXT", u8"public.utf8-plain-text", false },
        { u8"CF_OEMTEXT", u8"public.utf8-plain-text", false },
        { u8"UniformResourceLocator", u8"public.url", false },
    };

    // Win32 이름이면 같은 뜻의 UTI, 아니면 받은 이름 그대로다.
    [[nodiscard]] inline std::u8string_view pasteboard_type_of(const std::u8string_view format) noexcept
    {
        for (const drag_format_pair& pair : drag_format_pairs)
            if (pair.win32 == format)
                return pair.uti;
        return format;
    }

    // 끌기에 실을 형식 이름들이다. 판이 알린 순서를 지키고, 대응하는 Win32 이름은 그 UTI 바로 뒤에 선다. 파일 끌기면
    // `CF_HDROP`도 든다 (Win32와 같다). 같은 이름은 한 번만 싣는다.
    [[nodiscard]] inline std::vector<std::u8string> drag_formats_of(const std::vector<std::u8string>& types, const bool has_files)
    {
        std::vector<std::u8string> formats {};
        const auto add = [&formats](const std::u8string_view name) {
            if (std::ranges::find(formats, name) == formats.end())
                formats.emplace_back(name);
        };
        for (const std::u8string& type : types)
        {
            add(type);
            for (const drag_format_pair& pair : drag_format_pairs)
                if (pair.listed && pair.uti == type)
                    add(pair.win32);
        }
        if (has_files)
            add(u8"CF_HDROP");
        return formats;
    }
}

#pragma once

#include "host/font_registry.h"
#include "luil/ui/draw_primitives.h"
#include "luil/ui/ui_element.h"

#include "include/core/SkRefCnt.h"
#include "include/core/SkTypeface.h"

#include <string_view>

namespace luil {
    // 가족 이름 → typeface(글꼴 미리 보기)와 글자 → 대체 typeface를 함께 맡는다.
    //  - 둘 다 글꼴 registry(host/font_registry.h)의 같은 cache를 보므로 나눌 이유가 없다. 플랫폼 형식을 쓰지 않아 host가 함께 쓴다.
    //  - Win32·macOS host가 이 헤더를 쓴다. iOS·Android host는 아직 같은 모양의 지역 사본을 둔다.
    struct registry_font_resolver final : font_resolver, font_fallback
    {
        [[nodiscard]] SkTypeface* family(const std::u8string_view name) const override
        {
            return family_typeface(name).get();
        }

        [[nodiscard]] sk_sp<SkTypeface> for_codepoint(const char32_t codepoint) const override
        {
            return fallback_typeface(codepoint);
        }

        [[nodiscard]] sk_sp<SkTypeface> for_styled_codepoint(const char32_t codepoint, const font_style style) const override
        {
            return fallback_typeface(codepoint, style);
        }
    };
}

#include "luil/text/fonts.h"

#include "host/registry_font_resolver.h"
#include "luil/ui/draw_primitives.h"

namespace luil {
    namespace {
        // 상태가 없는 해석기라 모든 범위가 하나를 함께 쓴다. 등록부의 cache가 실제 상태다.
        const registry_font_resolver shared_registry_resolver {};
    }

    scoped_registry_font_fallback::scoped_registry_font_fallback() noexcept
        : previous_ { installed_font_fallback() }
    {
        set_font_fallback(&shared_registry_resolver);
    }

    scoped_registry_font_fallback::~scoped_registry_font_fallback()
    {
        set_font_fallback(previous_);
    }

    const font_fallback& scoped_registry_font_fallback::resolver() noexcept
    {
        return shared_registry_resolver;
    }
}

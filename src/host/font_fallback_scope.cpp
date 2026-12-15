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
        // 이 범위가 사는 동안 창이 제 해석기를 세웠으면 그것이 지금 주인이다. 앞의 것으로 덮으면 산 창의 글자 대체가 꺼진다.
        if (installed_font_fallback() == &shared_registry_resolver)
            set_font_fallback(previous_);
    }

    const font_fallback& scoped_registry_font_fallback::resolver() noexcept
    {
        return shared_registry_resolver;
    }
}

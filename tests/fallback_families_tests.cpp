#include "host/font_registry.h"
#include "luil/text/fonts.h"

#include "include/core/SkFontMetrics.h"
#include "include/core/SkFontStyle.h"
#include "include/core/SkPath.h"
#include "include/utils/SkCustomTypeface.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <string>
#include <thread>
#include <vector>

// 앱이 정한 대체 가족(`set_ui_fallback_families`)이 시스템의 대체 고르기보다 앞선다.
namespace {
    // ASCII(0~127)만 담은 메모리 글꼴이다 — 어느 OS에도 설치되어 있지 않고 글꼴 파일 없이 짓는다.
    // 사용자 typeface는 글자 값이 곧 글리프 번호라, 글리프 128개면 그 아래 글자를 담는다.
    [[nodiscard]] sk_sp<SkTypeface> ascii_face(const SkFontStyle style)
    {
        SkCustomTypefaceBuilder builder {};
        SkFontMetrics metrics {};
        metrics.fAscent = -0.8f;
        metrics.fDescent = 0.2f;
        builder.setMetrics(metrics);
        builder.setFontStyle(style);
        for (SkGlyphID glyph { 0 }; glyph < 128; ++glyph)
            builder.setGlyph(glyph, 0.5f, SkPath {});
        return builder.detach();
    }

    struct family_guard
    {
        ~family_guard()
        {
            luil::set_ui_fallback_families({});
            luil::unregister_font_family(u8"luil-test-ascii");
            luil::unregister_font_family(u8"luil-test-second");
        }
    };
}

TEST_CASE("Fallback families answer before the system", "[text][fonts][fallback-families]")
{
    const sk_sp<SkTypeface> regular { ascii_face(SkFontStyle::Normal()) };
    const sk_sp<SkTypeface> bold { ascii_face(SkFontStyle::Bold()) };
    REQUIRE(regular->unicharToGlyph('A') != 0);
    REQUIRE(regular->unicharToGlyph(0xAC00) == 0);
    const family_guard guard {};
    luil::register_font_family(u8"luil-test-ascii", { regular, bold });

    // 정하지 않으면 시스템이 고른다 — 이 가족은 시스템에 없다.
    luil::set_ui_fallback_families({});
    const sk_sp<SkTypeface> system { luil::fallback_typeface(U'A') };
    REQUIRE(system.get() != regular.get());
    REQUIRE(system.get() != bold.get());

    // 목록의 첫 가족이 그 글자를 담으면 그것이 답이다. 없는 이름·빈 이름은 건너뛴다.
    // 바꾸면 cache가 비어 다음 조회가 새 순서로 답한다.
    REQUIRE(luil::fallback_cache_size() > 0u);
    luil::set_ui_fallback_families({ u8"", u8"luil-no-such-family", u8"luil-test-ascii" });
    REQUIRE(luil::fallback_cache_size() == 0u);
    REQUIRE(luil::fallback_typeface(U'A').get() == regular.get());
    // 굵기를 청하면 같은 가족의 가장 가까운 face다 — 굵은 글 속 대체 글자도 굵다.
    REQUIRE(luil::fallback_typeface(U'A', { .weight = luil::font_weight::bold }).get() == bold.get());
    REQUIRE(luil::fallback_typeface(U'A', { .weight = luil::font_weight::light }).get() == regular.get());
    // 그 글자가 없으면 다음 가족, 그다음 시스템으로 간다.
    const sk_sp<SkTypeface> hangul { luil::fallback_typeface(U'가') };
    REQUIRE(hangul.get() != regular.get());
    REQUIRE(hangul.get() != bold.get());

    // 같은 목록은 아무 일도 하지 않는다 (cache를 비우지 않는다).
    const std::size_t cached { luil::fallback_cache_size() };
    REQUIRE(cached > 0u);
    luil::set_ui_fallback_families({ u8"luil-no-such-family", u8"luil-test-ascii" });
    REQUIRE(luil::fallback_cache_size() == cached);

    // 비우면 지금과 같다.
    luil::set_ui_fallback_families({});
    REQUIRE(luil::fallback_typeface(U'A').get() != regular.get());
}

namespace {
    // 사라질 때까지 다른 thread에서 대체 글꼴을 묻는다. NDK의 libc++에는 `std::jthread`가 없어 멈춤과 join을 직접 한다.
    class fallback_reader
    {
    public:
        fallback_reader() = default;
        fallback_reader(const fallback_reader&) = delete;
        fallback_reader& operator=(const fallback_reader&) = delete;
        ~fallback_reader()
        {
            stop_.store(true);
            thread_.join();
        }

    private:
        std::atomic<bool> stop_ { false };
        std::thread thread_ { [this] {
            while (stop_.load() == false)
                static_cast<void>(luil::fallback_typeface(U'A'));
        }
        };
    };
} // namespace

TEST_CASE("Parallel fallback queries cannot restore a superseded family", "[text][fonts][fallback-families]")
{
    const family_guard guard {};
    const auto first { ascii_face(SkFontStyle::Normal()) };
    const auto second { ascii_face(SkFontStyle::Normal()) };
    luil::register_font_family(u8"luil-test-ascii", { first });
    luil::register_font_family(u8"luil-test-second", { second });
    luil::set_ui_fallback_families({ u8"luil-test-ascii" });
    const fallback_reader reader {};
    for (int index { 0 }; index < 100; ++index)
    {
        luil::set_ui_fallback_families({ u8"luil-test-second" });
        REQUIRE(luil::fallback_typeface(U'A').get() == second.get());
        luil::set_ui_fallback_families({ u8"luil-test-ascii" });
        REQUIRE(luil::fallback_typeface(U'A').get() == first.get());
    }
}

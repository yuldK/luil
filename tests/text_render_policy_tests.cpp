#include "luil/ui/draw_primitives.h"

#include "ui/text_layout_skia.h"

#include "include/core/SkFont.h"

#include <catch2/catch_test_macros.hpp>

namespace {
    // 정책과 platform 값은 프로세스에 하나다. test가 끝나면 처음 값으로 되돌린다.
    struct restore_quality
    {
        luil::text_render_policy policy { luil::text_render_policy_mode() };
        ~restore_quality()
        {
            luil::set_text_render_policy(policy);
            luil::set_text_render_quality(luil::text_render_quality::grayscale);
        }
    };
}

TEST_CASE("The text render policy defaults to following the system", "[ui][text-render-policy]")
{
    const restore_quality restore {};
    luil::set_text_render_policy(luil::text_render_policy::follow_system);
    luil::set_text_render_quality(luil::text_render_quality::subpixel_lcd);
    REQUIRE(luil::effective_text_render_quality() == luil::text_render_quality::subpixel_lcd);
    luil::set_text_render_quality(luil::text_render_quality::grayscale);
    REQUIRE(luil::effective_text_render_quality() == luil::text_render_quality::grayscale);
}

TEST_CASE("An app text render policy outlives the platform rereading the system setting", "[ui][text-render-policy]")
{
    const restore_quality restore {};
    // 창이 만들어질 때 OS가 ClearType이었다.
    luil::set_text_render_quality(luil::text_render_quality::subpixel_lcd);
    luil::set_text_render_policy(luil::text_render_policy::grayscale);
    REQUIRE(luil::text_render_policy_mode() == luil::text_render_policy::grayscale);
    REQUIRE(luil::effective_text_render_quality() == luil::text_render_quality::grayscale);
    // WM_SETTINGCHANGE가 OS 설정을 다시 읽어 넣어도 정책이 남는다.
    luil::set_text_render_quality(luil::text_render_quality::subpixel_lcd);
    REQUIRE(luil::effective_text_render_quality() == luil::text_render_quality::grayscale);

    // LCD 정책은 OS가 표준 다듬기여도 LCD를 청한다.
    luil::set_text_render_policy(luil::text_render_policy::subpixel_lcd);
    luil::set_text_render_quality(luil::text_render_quality::grayscale);
    REQUIRE(luil::effective_text_render_quality() == luil::text_render_quality::subpixel_lcd);

    // follow_system으로 되돌리면 마지막으로 읽은 OS 값이 선다.
    luil::set_text_render_policy(luil::text_render_policy::follow_system);
    REQUIRE(luil::effective_text_render_quality() == luil::text_render_quality::grayscale);
}

TEST_CASE("The text render policy picks the font edging but never the subpixel placement", "[ui][text-render-policy]")
{
    const restore_quality restore {};
    luil::set_text_render_quality(luil::text_render_quality::subpixel_lcd);
    // 그리기와 측정이 함께 쓰는 관문이 정책의 품질을 건다.
    luil::set_text_render_policy(luil::text_render_policy::grayscale);
    const SkFont gray { luil::text_layout_font(SkFont {}) };
    REQUIRE(gray.getEdging() == SkFont::Edging::kAntiAlias);
    luil::set_text_render_policy(luil::text_render_policy::follow_system);
    const SkFont lcd { luil::text_layout_font(SkFont {}) };
    REQUIRE(lcd.getEdging() == SkFont::Edging::kSubpixelAntiAlias);
    // 글리프는 어느 쪽이든 소수 자리에 놓인다 — 자간과 caret 자리가 정책과 무관하다.
    REQUIRE(gray.isSubpixel());
    REQUIRE(lcd.isSubpixel());
}

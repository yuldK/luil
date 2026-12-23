#include "desktop_controls.h"

#include "luil/ui/tab_bar_element.h"

#include "luil/theme/ui_theme.h"
#include "luil/ui/app_message.h"
#include "luil/ui/ui_element.h"
#include "ui/badge_paint.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
    using luil_test::desktop_metrics;

    // 글 한 바이트가 글자 크기의 절반 폭이다 (12px에서 6, 10px에서 5).
    const luil::text_measurer half_width { [](const std::u8string_view text, const float pixel_size) { return static_cast<float>(text.size()) * pixel_size * 0.5f; } };

    struct close_intent
    {
        std::u8string key {};
    };

    struct scroll_intent
    {
        float delta { 0.0f };
    };

    // "A"·"Inbox"·"Long name"은 이름 폭이 6·30·54이고, 아이콘·배지·닫기가 없으면 탭 폭은 여백 10 + 이름 + 여백 10이다.
    [[nodiscard]] luil::tab_bar_config fitted()
    {
        luil::tab_bar_config config {};
        config.owner = u8"docs";
        for (const auto& [key, label] : { std::pair { u8"a", u8"A" }, std::pair { u8"inbox", u8"Inbox" }, std::pair { u8"long", u8"Long name" } })
            config.items.push_back({ .key = key, .label = label });
        config.selected = u8"inbox";
        config.width_mode = luil::tab_width_mode::fit_content;
        return config;
    }

    [[nodiscard]] const luil::ui_element& tab_at(const luil::tab_bar_element& bar, const std::size_t index)
    {
        return *bar.children()[0]->children()[0]->children()[index];
    }

    void arrange(luil::tab_bar_element& bar, const float width, const float scale = 1.0f)
    {
        bar.arrange({ .slot = { 0.0f, 0.0f, width * scale, 36.0f * scale }, .scale = scale, .measurer = &half_width, .metrics = &desktop_metrics() });
    }

    [[nodiscard]] std::vector<float> widths_of(const luil::tab_bar_element& bar)
    {
        std::vector<float> widths {};
        for (std::size_t index { 0 }; index < 3; ++index)
            widths.push_back(tab_at(bar, index).bounds().width);
        return widths;
    }
}

TEST_CASE("A fit-content tab bar sizes every tab to its content", "[ui][tab][tab-fit]")
{
    luil::tab_bar_element bar { fitted() };
    arrange(bar, 800.0f);
    REQUIRE(widths_of(bar) == std::vector<float> { 26.0f, 50.0f, 74.0f });
    REQUIRE(tab_at(bar, 1).bounds().x == 26.0f);
    REQUIRE(tab_at(bar, 2).bounds().x == 76.0f);
    REQUIRE(bar.overflowing() == false);
    REQUIRE(bar.tab_width() == 74.0f);

    // 배율 2에서는 물리 픽셀로 두 배다.
    luil::tab_bar_element doubled { fitted() };
    arrange(doubled, 800.0f, 2.0f);
    REQUIRE(widths_of(doubled) == std::vector<float> { 52.0f, 100.0f, 148.0f });

    // 고정 폭(기본)은 그대로 모든 탭이 같은 폭이다.
    luil::tab_bar_config fixed { fitted() };
    fixed.width_mode = luil::tab_width_mode::fixed;
    luil::tab_bar_element same { fixed };
    arrange(same, 800.0f);
    REQUIRE(widths_of(same) == std::vector<float> { 160.0f, 160.0f, 160.0f });
}

TEST_CASE("A fit-content tab counts the icon, the badge and the close slot", "[ui][tab][tab-fit]")
{
    luil::tab_bar_config config { fitted() };
    config.close = [](const std::u8string& key) { return luil::input_action { luil::app_message { close_intent { key } } }; };
    config.items[1].icon = 0xEA60;
    config.items[1].closable = true;
    config.items[1].badge = luil::tab_badge {};
    config.items[2].badge = luil::tab_badge { .text = u8"12" };
    luil::tab_bar_element bar { config };
    arrange(bar, 800.0f);
    // 아이콘 칸 22, 이름 30, 점 7 + 간격 6, 닫기 자리 28: 10 + 22 + 30 + 7 + 6 + 28.
    REQUIRE(tab_at(bar, 1).bounds().width == 103.0f);
    // 글 "12"(10px에서 10)를 담은 알약과 간격 6.
    const float pill { luil::badge_pill_width_for(10.0f, true, luil::badge_tone::accent, 10.0f) };
    REQUIRE(tab_at(bar, 2).bounds().width == Catch::Approx(10.0f + 54.0f + pill + 6.0f + 10.0f));
}

TEST_CASE("A fit-content tab bar keeps tabs between the limits and shrinks toward the minimum", "[ui][tab][tab-fit]")
{
    luil::tab_bar_config config { fitted() };
    config.min_tab_width = 40.0f;
    config.max_tab_width = 60.0f;
    luil::tab_bar_element roomy { config };
    arrange(roomy, 800.0f);
    REQUIRE(widths_of(roomy) == std::vector<float> { 40.0f, 50.0f, 60.0f });

    // 135면 15가 모자라다. 최소 폭까지의 여유(0·10·20)에 비례해 반씩 준다.
    luil::tab_bar_element tight { config };
    arrange(tight, 135.0f);
    REQUIRE(tight.overflowing() == false);
    REQUIRE(widths_of(tight) == std::vector<float> { 40.0f, 45.0f, 50.0f });

    // 최소 폭으로도 넘치면 넘침이다. 탭은 최소 폭이다.
    luil::tab_bar_element overflowing { config };
    arrange(overflowing, 110.0f);
    REQUIRE(overflowing.overflowing());
    REQUIRE(widths_of(overflowing) == std::vector<float> { 40.0f, 40.0f, 40.0f });
    REQUIRE(overflowing.maximum_scroll() == 10.0f);

    // 상한이 없으면 `tab_width`(160)가 상한이다.
    luil::tab_bar_config long_label { fitted() };
    long_label.items[2].label = std::u8string(40, u8'x');
    luil::tab_bar_element capped { long_label };
    arrange(capped, 800.0f);
    REQUIRE(tab_at(capped, 2).bounds().width == 160.0f);
}

TEST_CASE("A fit-content tab bar without a minimum overflows and steps by tab edges", "[ui][tab][tab-fit]")
{
    // 최소 폭이 없으면 줄지 않고 넘친다. 탭 경계는 26·76·150이다.
    luil::tab_bar_config config { fitted() };
    config.scroll = [](const float delta) { return luil::input_action { luil::app_message { scroll_intent { delta } } }; };
    luil::tab_bar_element bar { config };
    arrange(bar, 60.0f);
    REQUIRE(bar.overflowing());
    REQUIRE(widths_of(bar) == std::vector<float> { 26.0f, 50.0f, 74.0f });
    REQUIRE(bar.maximum_scroll() == 90.0f);
    // 앞으로 한 칸: 띠 끝(60)에 걸친 둘째 탭의 오른쪽 경계 76이 끝에 온다.
    REQUIRE(bar.step_delta(1) == 16.0f);
    REQUIRE(bar.step_delta(2) == 90.0f);

    // 끝에서 뒤로 한 칸: 왼쪽 끝(90)에 걸친 셋째 탭의 왼쪽 경계 76이 처음에 온다.
    config.scroll_offset = 90.0f;
    luil::tab_bar_element scrolled { config };
    arrange(scrolled, 60.0f);
    REQUIRE(scrolled.scroll_offset() == 90.0f);
    REQUIRE(scrolled.step_delta(-1) == -14.0f);
    REQUIRE(scrolled.step_delta(-3) == -90.0f);
}

TEST_CASE("A badge placed after the label sits right behind the name instead of at the tab end", "[ui][tab][tab-fit][raster]")
{
    const auto badge_left = [](const luil::tab_badge_placement placement) {
        luil::tab_bar_config config {};
        config.items.push_back({ .key = u8"inbox", .label = u8"Inbox", .badge = luil::tab_badge {} });
        config.selected = u8"other";
        config.badge_placement = placement;
        luil::tab_bar_element bar { config };
        bar.arrange({ .slot = { 0.0f, 0.0f, 300.0f, 36.0f }, .scale = 1.0f });
        SkBitmap bitmap {};
        bitmap.allocN32Pixels(300, 36);
        SkCanvas canvas { bitmap };
        canvas.clear(SK_ColorWHITE);
        luil::ui_color_palette palette { luil::color_palette_for(luil::color_theme::light) };
        palette.accent = luil::make_ui_color(255, 0, 0);
        luil::draw_context context { .canvas = canvas, .palette = palette, .scale = 1.0f };
        bar.draw(context, {});
        int left { 1000 };
        for (int y { 0 }; y < 36; ++y)
            for (int x { 0 }; x < 300; ++x)
            {
                const SkColor color { bitmap.getColor(x, y) };
                if (SkColorGetR(color) > 200 && SkColorGetG(color) < 120 && SkColorGetB(color) < 120)
                    left = std::min(left, x);
            }
        return left;
    };
    // 끝에 붙이면 탭(160)의 오른쪽 여백 10 앞이다.
    const int at_end { badge_left(luil::tab_badge_placement::end) };
    REQUIRE(at_end >= 160 - 10 - 8);
    // 이름 뒤에 붙이면 이름 끝 + 6 뒤다. 이름 폭은 그린 글꼴의 것이라 탭 앞쪽 절반 안에 선다.
    const int after_label { badge_left(luil::tab_badge_placement::after_label) };
    REQUIRE(after_label >= 10 + 6 - 1);
    REQUIRE(after_label < at_end);
    REQUIRE(after_label < 80);
}

TEST_CASE("A fit-content tab bar reads the same names", "[ui][tab][tab-fit][access]")
{
    luil::tab_bar_config config { fitted() };
    config.items[2].badge = luil::tab_badge { .text = u8"12", .description = u8"읽지 않음 12개" };
    luil::tab_bar_config fixed { config };
    fixed.width_mode = luil::tab_width_mode::fixed;
    luil::tab_bar_element fit_bar { config };
    luil::tab_bar_element fixed_bar { fixed };
    arrange(fit_bar, 800.0f);
    arrange(fixed_bar, 800.0f);
    for (std::size_t index { 0 }; index < 3; ++index)
        REQUIRE(tab_at(fit_bar, index).accessibility().name == tab_at(fixed_bar, index).accessibility().name);
}

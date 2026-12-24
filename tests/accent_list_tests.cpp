#include "luil/theme/ui_style.h"

#include "host/frame_state.h"
#include "text_languages_guard.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
    // 실행 시점 항목이 시험 밖으로 새지 않게 끝나면 거둔다.
    struct system_accent_scope
    {
        explicit system_accent_scope(const luil::ui_color key)
        {
            luil::set_system_accent(key);
        }

        ~system_accent_scope()
        {
            luil::set_system_accent(std::nullopt);
        }
    };

    // 규칙을 라이브러리의 검사와 따로 잰다. 검사와 보정이 같은 표를 보므로 표가 틀리면 둘이 함께 지나간다.
    [[nodiscard]] luil::ui_color over(const luil::ui_color top, const luil::ui_color bottom) noexcept
    {
        const std::uint32_t alpha { top >> 24U };
        const auto mix = [&](const std::uint32_t shift) {
            return static_cast<std::uint8_t>((((top >> shift) & 0xFFU) * alpha + ((bottom >> shift) & 0xFFU) * (255U - alpha) + 127U) / 255U);
        };
        return luil::make_ui_color(mix(16U), mix(8U), mix(0U));
    }

    [[nodiscard]] float ratio(const luil::ui_color first, const luil::ui_color second) noexcept
    {
        const float a { luil::relative_luminance(first) };
        const float b { luil::relative_luminance(second) };
        return (std::max(a, b) + 0.05f) / (std::min(a, b) + 0.05f);
    }

    [[nodiscard]] bool readable(const luil::ui_color_palette& palette)
    {
        const luil::ui_color window { palette.window_background };
        const luil::ui_color surface { over(palette.surface_background, window) };
        for (const luil::ui_color background : { window, surface, over(palette.raised_background, window) })
        {
            if (ratio(palette.link_foreground, background) < 4.5f || ratio(palette.focus_ring, background) < 3.0f)
                return false;
        }
        for (const luil::ui_color background : { window, surface })
        {
            for (const luil::ui_color fill : { palette.soft_button_background, palette.soft_button_hover_background, palette.active_toggle_background })
            {
                if (ratio(palette.accent_emphasis_foreground, over(fill, background)) < 4.5f)
                    return false;
            }
            const luil::ui_color selected { over(palette.selection_background, over(palette.input_background, background)) };
            if (ratio(over(palette.selection_foreground, selected), selected) < 4.5f)
                return false;
        }
        return ratio(palette.accent_foreground, palette.accent) >= 4.5f;
    }

    [[nodiscard]] bool lists(const luil::ui_style& style, const std::u8string_view id)
    {
        return std::ranges::any_of(luil::accents_of(style), [id](const luil::accent_definition& accent) { return accent.id == id; });
    }

    // 창이 그리는 팔레트다. 색을 직접 합성하면 표시 계층이 목록을 보지 않아도 시험이 지나간다.
    [[nodiscard]] luil::ui_color_palette shown_palette(const luil::ui_style& style, const std::u8string_view id, const luil::color_theme theme)
    {
        luil::frame_state state {};
        state.style = &style;
        state.accent_id = id;
        state.theme = theme;
        return luil::frame_palette(state);
    }

    // 카탈로그보다 밝고 선명한 자리에 세우는 사다리다.
    [[nodiscard]] luil::accent_ramp vivid_ramp()
    {
        return {
            .dark = {
                .accent = { 0.74, 0.17 },
                .hover = { 0.80, 0.17 },
                .soft = { 0.87, 0.10 },
                .emphasis_foreground = { 0.93, 0.06 },
            },
            .light = {
                .accent = { 0.42, 0.18 },
                .hover = { 0.36, 0.18 },
                .soft = { 0.33, 0.18 },
                .emphasis_foreground = { 0.33, 0.18 },
            },
        };
    }

    constexpr std::array both_themes { luil::color_theme::dark, luil::color_theme::light };
    constexpr luil::ui_color brand_key { luil::make_ui_color(200, 69, 44) };
}

TEST_CASE("A style without its own accents follows the catalog", "[theme][accent][accent-list]")
{
    const luil::ui_style& style { luil::default_ui_style() };
    REQUIRE(std::ranges::equal(luil::accents_of(style), luil::accent_catalog()));
    REQUIRE(luil::accents_of(luil::color_scheme_of(style)).data() == luil::accent_catalog().data());
    for (const luil::accent_definition& accent : luil::accent_catalog())
        REQUIRE(luil::accent_for(style, accent.id) == luil::accent_for(accent.id));
    REQUIRE(luil::accent_for(style, u8"").id == luil::default_accent_id);
    REQUIRE(luil::accent_for(style, u8"없는색").id == luil::default_accent_id);
    REQUIRE(luil::accent_for(style, luil::system_accent_id).id == luil::default_accent_id);

    const system_accent_scope scope { luil::make_ui_color(0, 120, 212) };
    REQUIRE(luil::accent_for(style, luil::system_accent_id) == luil::accent_for(luil::system_accent_id));
    // 이어받기만 한 목록은 카탈로그와 같은 값이다.
    REQUIRE(luil::make_accent_list({}) == luil::accent_list {});
}

TEST_CASE("The built-in colors keep every color rule", "[theme][accent][accent-list][color-rules]")
{
    for (const luil::color_scheme_issue& issue : luil::color_scheme_issues(luil::color_scheme_of(luil::default_ui_style())))
    {
        const std::string name { issue.accent_id.begin(), issue.accent_id.end() };
        UNSCOPED_INFO("rule " << static_cast<int>(issue.rule) << " surface " << static_cast<int>(issue.surface) << " theme " << static_cast<int>(issue.theme) << " " << name << " " << issue.contrast);
    }
    REQUIRE(luil::color_scheme_issues(luil::color_scheme_of(luil::default_ui_style())).empty());
}

TEST_CASE("An accent added at run time is listed and painted, and a removed one falls back", "[theme][accent][accent-list]")
{
    luil::ui_style style { luil::default_ui_style() };
    const luil::ui_style untouched { style };
    const std::size_t count { luil::accent_catalog().size() };
    {
        // 앱의 문자열은 더한 뒤에 사라져도 된다.
        const luil::accent_key brand { u8"brand-with-a-long-name", u8"긴 이름을 가진 브랜드 색", brand_key };
        REQUIRE(luil::add_accent(style, brand));
    }
    constexpr std::u8string_view id { u8"brand-with-a-long-name" };
    REQUIRE(luil::accents_of(style).size() == count + 1u);
    REQUIRE(luil::accents_of(style).back().id == id);
    REQUIRE(luil::accent_label(luil::accents_of(style).back()) == u8"긴 이름을 가진 브랜드 색");
    // 사본을 고쳤으므로 앞의 스타일은 그대로다.
    REQUIRE(untouched == luil::default_ui_style());
    REQUIRE(style != untouched);

    const luil::accent_definition added { luil::accent_for(style, id) };
    for (const luil::color_theme theme : both_themes)
    {
        const luil::ui_color_palette palette { shown_palette(style, id, theme) };
        CHECK(palette.accent == added.for_theme(theme).accent);
        CHECK(palette.accent != shown_palette(untouched, id, theme).accent);
        CHECK(readable(palette));
    }

    // 뺀 뒤에도 앱에 저장된 id는 그대로이고, 화면은 기본색으로 물러선다.
    REQUIRE(luil::remove_accent(style, id));
    REQUIRE(lists(style, id) == false);
    REQUIRE(luil::accents_of(style).size() == count);
    REQUIRE(luil::accent_for(style, id).id == luil::default_accent_id);
    for (const luil::color_theme theme : both_themes)
        CHECK(shown_palette(style, id, theme) == shown_palette(untouched, luil::default_accent_id, theme));
    REQUIRE(luil::remove_accent(style, id) == false);
    // 다 되돌린 목록은 카탈로그를 따르는 목록과 같다.
    REQUIRE(style == untouched);

    // 정적 수명이라 목록이 사라져도 글이 남는다.
    REQUIRE(added.id == id);
    REQUIRE(added.label == u8"긴 이름을 가진 브랜드 색");
}

TEST_CASE("Catalog accents can be replaced in place and removed, and reserved ids are refused", "[theme][accent][accent-list][i18n]")
{
    const luil_test::text_languages_guard guard {};
    luil::ui_style style { luil::default_ui_style() };
    REQUIRE(luil::add_accent(style, luil::accent_key { u8"", u8"빈 id", brand_key }) == false);
    REQUIRE(luil::add_accent(style, luil::accent_key { std::u8string { luil::system_accent_id }, u8"시스템", brand_key }) == false);
    REQUIRE(style == luil::default_ui_style());

    const auto position = [&style](const std::u8string_view id) {
        const auto accents { luil::accents_of(style) };
        return std::ranges::find(accents, id, &luil::accent_definition::id) - accents.begin();
    };
    const auto before { position(u8"blue") };
    REQUIRE(luil::add_accent(style, luil::accent_key { u8"blue", u8"우리 파랑", brand_key }));
    REQUIRE(luil::accents_of(style).size() == luil::accent_catalog().size());
    REQUIRE(position(u8"blue") == before);
    REQUIRE(luil::accent_for(style, u8"blue") != luil::accent_for(u8"blue"));
    // 앱이 지은 이름은 카탈로그의 언어별 이름에 덮이지 않는다.
    guard.use(u8"en");
    REQUIRE(luil::accent_label(luil::accent_for(style, u8"blue")) == u8"우리 파랑");
    REQUIRE(luil::accent_label(luil::accent_for(u8"blue")) == u8"Blue");

    // 라이브러리 기본색까지 빼도 답은 비지 않는다.
    REQUIRE(luil::remove_accent(style, luil::default_accent_id));
    REQUIRE(lists(style, luil::default_accent_id) == false);
    REQUIRE(luil::accent_for(style, u8"없는색") == luil::accent_for(luil::default_accent_id));

    // 모두 뺀 목록은 고를 색이 없다는 뜻이고, 카탈로그를 따르는 빈 값과 다르다.
    while (luil::accents_of(style).empty() == false)
        REQUIRE(luil::remove_accent(style, luil::accents_of(style).front().id));
    REQUIRE(style.accents != luil::accent_list {});
    REQUIRE(luil::accent_for(style, u8"blue").id == luil::default_accent_id);
}

TEST_CASE("The same accent id is built for each color theme's own ramp and stays readable in both", "[theme][accent][accent-list][color-rules]")
{
    luil::ui_color_scheme plain { luil::color_scheme_of(luil::default_ui_style()) };
    luil::ui_color_scheme vivid { plain };
    vivid.dark.window_background = luil::make_ui_color(13, 17, 38);
    vivid.dark.surface_background = luil::make_ui_color(22, 28, 56);
    vivid.dark.raised_background = luil::make_ui_color(33, 41, 76);
    vivid.accents = luil::make_accent_list({ .ramp = vivid_ramp() });

    const std::vector<luil::accent_key> own { { u8"brand", u8"브랜드", brand_key }, { u8"sun", u8"해", luil::make_ui_color(255, 200, 0) } };
    // 앱은 테마를 바꿀 때 자기 색을 한 번에 다시 싣는다.
    const luil::ui_shape_style shape {};
    const std::shared_ptr<const luil::ui_style> plain_style { luil::with_accents(luil::compose_style(plain, shape), own) };
    const std::shared_ptr<const luil::ui_style> vivid_style { luil::with_accents(luil::compose_style(vivid, shape), own) };
    REQUIRE(plain_style->accents.ramp() == std::nullopt);
    REQUIRE(vivid_style->accents.ramp() == vivid_ramp());

    for (const std::u8string_view id : { std::u8string_view { u8"brand" }, std::u8string_view { u8"sun" }, std::u8string_view { u8"blue" } })
    {
        for (const luil::color_theme theme : both_themes)
        {
            INFO(std::string(id.begin(), id.end()) << " theme " << static_cast<int>(theme));
            const luil::ui_color_palette first { shown_palette(*plain_style, id, theme) };
            const luil::ui_color_palette second { shown_palette(*vivid_style, id, theme) };
            CHECK(first.accent != second.accent);
            CHECK(readable(first));
            CHECK(readable(second));
        }
    }

    // 이어받은 색도 사다리를 따르고, 시스템 강조색도 같다.
    const system_accent_scope scope { luil::make_ui_color(0, 120, 212) };
    CHECK(luil::accent_for(*vivid_style, luil::system_accent_id) == luil::make_system_accent(luil::make_ui_color(0, 120, 212), vivid_ramp()));
    CHECK(luil::accent_for(*vivid_style, luil::system_accent_id) != luil::accent_for(*plain_style, luil::system_accent_id));
}

TEST_CASE("An accent list is built from the catalog, a ramp, removals and the app's items", "[theme][accent][accent-list]")
{
    const luil::accent_spec hand {
        .id = u8"hand",
        .label = u8"손",
        .dark = luil::accent_for(u8"rose").dark,
        .light = luil::accent_for(u8"rose").light,
    };
    const luil::accent_list_config config {
        .default_id = u8"brand",
        .ramp = vivid_ramp(),
        .remove = { u8"blue", u8"없는색" },
        .items = { hand, luil::accent_key { u8"brand", u8"브랜드", brand_key }, luil::accent_key { u8"", u8"", brand_key }, luil::accent_key { u8"slate", u8"돌", brand_key } },
    };
    const luil::accent_list list { luil::make_accent_list(config) };
    const auto items { list.items() };
    REQUIRE(items.size() == luil::accent_catalog().size() + 1u);
    REQUIRE(std::ranges::find(items, std::u8string_view { u8"blue" }, &luil::accent_definition::id) == items.end());
    REQUIRE(items[items.size() - 2u].id == u8"hand");
    REQUIRE(items.back().id == u8"brand");
    // 손으로 맞춘 색은 사다리를 거치지 않는다.
    REQUIRE(items[items.size() - 2u].dark == hand.dark);
    REQUIRE(items[items.size() - 2u].swatch == hand.dark.soft);

    luil::ui_style style { luil::default_ui_style() };
    style.accents = list;
    REQUIRE(luil::accent_for(style, u8"").id == u8"brand");
    REQUIRE(luil::accent_for(style, u8"blue").id == u8"brand");
    REQUIRE(luil::accent_for(style, u8"slate").label == u8"돌");
    // 더하고 빼도 기본색과 사다리가 남는다.
    REQUIRE(luil::remove_accent(style, u8"hand"));
    REQUIRE(style.accents.default_id() == u8"brand");
    REQUIRE(style.accents.ramp() == vivid_ramp());

    const luil::accent_list only { luil::make_accent_list({ .inherit = false, .items = { hand } }) };
    REQUIRE(only.items().size() == 1u);
    REQUIRE(luil::make_accent_list({ .inherit = false }).items().empty());
    // 비교는 내용으로 한다.
    REQUIRE(only == luil::make_accent_list({ .inherit = false, .items = { hand } }));
    REQUIRE(only != luil::make_accent_list({ .default_id = u8"hand", .inherit = false, .items = { hand } }));
}

TEST_CASE("The built-in ramp puts a catalog accent back where the catalog has it", "[theme][accent][accent-list]")
{
    const luil::accent_list list { luil::make_accent_list({ .ramp = luil::accent_ramp {} }) };
    REQUIRE(list.items().size() == luil::accent_catalog().size());
    const auto near = [](const luil::ui_color left, const luil::ui_color right) {
        for (const std::uint32_t shift : { 16U, 8U, 0U })
        {
            const int difference { static_cast<int>((left >> shift) & 0xFFU) - static_cast<int>((right >> shift) & 0xFFU) };
            if (difference > 12 || difference < -12)
                return false;
        }
        return true;
    };
    const luil::accent_definition blue { luil::accent_for(u8"blue") };
    const auto found { std::ranges::find(list.items(), std::u8string_view { u8"blue" }, &luil::accent_definition::id) };
    REQUIRE(found != list.items().end());
    CHECK(near(found->dark.accent, blue.dark.accent));
    CHECK(near(found->dark.emphasis_foreground, blue.dark.emphasis_foreground));
    CHECK(near(found->light.accent, blue.light.accent));
    CHECK(near(found->light.soft, blue.light.soft));
    CHECK(found->label == blue.label);
}

TEST_CASE("Adding an accent moves only the unreadable text roles", "[theme][accent][accent-list][color-rules]")
{
    luil::ui_style style { luil::default_ui_style() };

    SECTION("지킨 색은 바이트까지 그대로다")
    {
        const luil::accent_definition blue { luil::accent_for(u8"blue") };
        REQUIRE(luil::add_accent(style, luil::accent_spec { .id = u8"copy", .label = u8"사본", .dark = blue.dark, .light = blue.light }));
        CHECK(luil::accent_for(style, u8"copy").dark == blue.dark);
        CHECK(luil::accent_for(style, u8"copy").light == blue.light);
    }

    SECTION("어긴 글자색만 밝기를 옮기고 채움은 둔다")
    {
        // 어두운 바탕에 어두운 글자, 밝은 바탕에 밝은 글자를 준다.
        const luil::accent_color_set dark { .accent = luil::make_ui_color(60, 20, 90), .hover = luil::make_ui_color(80, 30, 110), .soft = luil::make_ui_color(250, 240, 255), .emphasis_foreground = luil::make_ui_color(70, 20, 100) };
        const luil::accent_color_set light { .accent = luil::make_ui_color(230, 210, 60), .hover = luil::make_ui_color(220, 200, 50), .soft = luil::make_ui_color(40, 30, 0), .emphasis_foreground = luil::make_ui_color(240, 230, 120) };
        // 알파는 보지 않는다.
        luil::accent_color_set faded { dark };
        faded.accent = luil::with_alpha(dark.accent, 0.25f);
        REQUIRE(luil::add_accent(style, luil::accent_spec { .id = u8"odd", .label = u8"어긴 색", .dark = faded, .light = light }));
        const luil::accent_definition added { luil::accent_for(style, u8"odd") };
        CHECK(added.dark.accent == dark.accent);
        CHECK(added.dark.hover == dark.hover);
        CHECK(added.light.accent == light.accent);
        CHECK(added.light.hover == light.hover);
        CHECK(luil::relative_luminance(added.dark.emphasis_foreground) > luil::relative_luminance(dark.emphasis_foreground));
        CHECK(luil::relative_luminance(added.light.emphasis_foreground) < luil::relative_luminance(light.emphasis_foreground));
        // 색상은 남는다. 보라는 초록 채널이 가장 낮고, 노랑은 파랑 채널이 가장 낮다.
        CHECK(((added.dark.emphasis_foreground >> 8U) & 0xFFU) < (added.dark.emphasis_foreground & 0xFFU));
        CHECK((added.light.emphasis_foreground & 0xFFU) < ((added.light.emphasis_foreground >> 8U) & 0xFFU));
        for (const luil::color_theme theme : both_themes)
            CHECK(readable(shown_palette(style, u8"odd", theme)));
    }

    SECTION("어떤 색을 주어도 두 테마에서 읽힌다")
    {
        for (const std::uint32_t red : { 0U, 128U, 255U })
        {
            for (const std::uint32_t green : { 0U, 128U, 255U })
            {
                for (const std::uint32_t blue : { 0U, 128U, 255U })
                {
                    const luil::ui_color key { luil::make_ui_color(static_cast<std::uint8_t>(red), static_cast<std::uint8_t>(green), static_cast<std::uint8_t>(blue)) };
                    INFO("key " << red << "," << green << "," << blue);
                    REQUIRE(luil::add_accent(style, luil::accent_key { u8"key", u8"키", key }));
                    REQUIRE(luil::add_accent(style, luil::accent_spec { .id = u8"flat", .label = u8"한 색", .dark = { key, key, key, key }, .light = { key, key, key, key } }));
                    for (const luil::color_theme theme : both_themes)
                    {
                        CHECK(readable(shown_palette(style, u8"key", theme)));
                        CHECK(readable(shown_palette(style, u8"flat", theme)));
                    }
                }
            }
        }
        // 같은 id로 색만 바꾸면 목록이 늘지 않는다.
        CHECK(luil::accents_of(style).size() == luil::accent_catalog().size() + 2u);
    }

    SECTION("어두운 쪽에 밝은 바탕을 둔 스타일에서도 바탕을 보고 옮긴다")
    {
        std::swap(style.dark, style.light);
        REQUIRE(luil::add_accent(style, luil::accent_key { u8"brand", u8"브랜드", brand_key }));
        for (const luil::color_theme theme : both_themes)
            CHECK(readable(shown_palette(style, u8"brand", theme)));
    }
}

TEST_CASE("Color issues name the rule, the surface and the measured contrast", "[theme][accent][accent-list][color-rules]")
{
    luil::ui_color_scheme scheme { luil::color_scheme_of(luil::default_ui_style()) };
    scheme.accents = luil::make_accent_list({ .default_id = u8"plain", .inherit = false, .items = { luil::accent_key { u8"plain", u8"바탕", luil::make_ui_color(0, 120, 212) } } });
    REQUIRE(luil::color_scheme_issues(scheme).empty());

    SECTION("중립 색의 규칙은 강조색 없이 적힌다")
    {
        scheme.light.error_accent = luil::make_ui_color(255, 160, 160);
        const std::vector<luil::color_scheme_issue> issues { luil::color_scheme_issues(scheme) };
        REQUIRE(issues.size() == 3u);
        constexpr std::array surfaces { luil::color_rule_surface::window, luil::color_rule_surface::surface, luil::color_rule_surface::raised };
        for (std::size_t index { 0 }; index < issues.size(); ++index)
        {
            CHECK(issues[index].rule == luil::color_rule::error_text);
            CHECK(issues[index].surface == surfaces[index]);
            CHECK(issues[index].theme == luil::color_theme::light);
            CHECK(issues[index].accent_id.empty());
            CHECK(issues[index].minimum == 4.5f);
        }
        CHECK(issues.front().foreground == scheme.light.error_accent);
        CHECK(issues.front().background == scheme.light.window_background);
        CHECK(issues.front().contrast == ratio(scheme.light.error_accent, scheme.light.window_background));
    }

    SECTION("캡션의 글은 캡션 바탕에서 한 번만 잰다")
    {
        const luil::ui_color_scheme readable { scheme };
        scheme.dark.caption.inactive_foreground = luil::make_ui_color(70, 70, 70);
        std::vector<luil::color_scheme_issue> issues { luil::color_scheme_issues(scheme) };
        REQUIRE(issues.size() == 1u);
        CHECK(issues.front().rule == luil::color_rule::inactive_caption_text);
        CHECK(issues.front().surface == luil::color_rule_surface::caption);
        CHECK(issues.front().theme == luil::color_theme::dark);
        CHECK(issues.front().accent_id.empty());
        CHECK(issues.front().foreground == scheme.dark.caption.inactive_foreground);
        CHECK(issues.front().background == scheme.dark.caption.background);
        CHECK(issues.front().minimum == 3.0f);

        // 활성 글자가 모자라면 그것만 적힌다. 합성이 고른 비활성 글자는 3:1을 지킨다.
        scheme = readable;
        scheme.light.caption.foreground = luil::make_ui_color(120, 120, 120);
        issues = luil::color_scheme_issues(scheme);
        REQUIRE(issues.size() == 1u);
        CHECK(issues.front().rule == luil::color_rule::caption_text);
        CHECK(issues.front().surface == luil::color_rule_surface::caption);
        CHECK(issues.front().theme == luil::color_theme::light);
        CHECK(issues.front().minimum == 4.5f);
    }

    SECTION("강조색이 어긴 규칙은 그 색의 id를 든다")
    {
        const luil::accent_color_set dim { luil::make_ui_color(40, 40, 60), luil::make_ui_color(45, 45, 65), luil::make_ui_color(40, 40, 60), luil::make_ui_color(50, 50, 70) };
        scheme.accents = luil::make_accent_list({ .default_id = u8"plain", .inherit = false, .items = { luil::accent_key { u8"plain", u8"바탕", luil::make_ui_color(0, 120, 212) }, luil::accent_spec { .id = u8"dim", .label = u8"어두움", .dark = dim, .light = luil::accent_for(u8"blue").light } } });
        const std::vector<luil::color_scheme_issue> issues { luil::color_scheme_issues(scheme) };
        REQUIRE(issues.empty() == false);
        for (const luil::color_scheme_issue& issue : issues)
        {
            CHECK(issue.accent_id == u8"dim");
            CHECK(issue.theme == luil::color_theme::dark);
            CHECK(issue.contrast < issue.minimum);
        }
        const auto reports = [&issues](const luil::color_rule rule) {
            return std::ranges::any_of(issues, [rule](const luil::color_scheme_issue& issue) { return issue.rule == rule; });
        };
        CHECK(reports(luil::color_rule::link_text));
        CHECK(reports(luil::color_rule::focus_ring));
        CHECK(reports(luil::color_rule::soft_button_text));
        CHECK(reports(luil::color_rule::active_toggle_text));
        CHECK(reports(luil::color_rule::selection_text) == false);
    }

    SECTION("목록 밖으로 물러서는 색도 잰다")
    {
        scheme.accents = luil::make_accent_list({ .inherit = false });
        REQUIRE(luil::color_scheme_issues(scheme).empty());
        scheme.dark.window_background = scheme.dark.surface_background = scheme.dark.raised_background = luil::make_ui_color(150, 150, 150);
        const std::vector<luil::color_scheme_issue> issues { luil::color_scheme_issues(scheme) };
        CHECK(std::ranges::any_of(issues, [](const luil::color_scheme_issue& issue) { return issue.accent_id == luil::default_accent_id; }));
    }
}

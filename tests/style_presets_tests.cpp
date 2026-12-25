#include "luil/theme/ui_style.h"

#include "text_languages_guard.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {
    // 저장소의 프리셋(assets/styles)으로 지은 구성인가다. 프리셋 폴더를 비우거나 바꾼 구성에서는 그 파일들의 약속
    // (설명과 두 언어의 이름, `touch`)을 보지 않는다. 실행 중에 프리셋이 있는지로 가리면 저장소 구성에서 프리셋이
    // 빠져도 조용히 지나가므로 빌드가 알려 준다.
    constexpr bool repository_presets { LUIL_TESTS_REPOSITORY_PRESETS != 0 };

    [[nodiscard]] std::string narrow(const std::u8string_view text)
    {
        return { text.begin(), text.end() };
    }

    [[nodiscard]] std::vector<std::u8string> ids_of(const std::vector<luil::style_preset_info>& infos)
    {
        std::vector<std::u8string> ids {};
        for (const luil::style_preset_info& info : infos)
            ids.push_back(info.id);
        return ids;
    }

    // 등록부는 프로세스에 하나다. 시험이 더한 것이 다른 시험의 목록에 서지 않게 끝나면 거둔다.
    struct registration_scope
    {
        ~registration_scope()
        {
            for (const luil::style_preset_info& info : luil::color_schemes())
                luil::unregister_color_scheme(info.id);
            for (const luil::style_preset_info& info : luil::shape_styles())
                luil::unregister_shape_style(info.id);
        }
    };

    // 규칙 하나를 사람이 읽을 글로 적는다. 프리셋을 더한 사람이 어느 색을 옮길지 이 글만 보고 안다.
    [[nodiscard]] std::string describe(const luil::color_scheme_issue& issue)
    {
        return std::string { issue.theme == luil::color_theme::dark ? "dark" : "light" }
            + " accent '" + narrow(issue.accent_id)
            + "' rule " + std::to_string(static_cast<int>(issue.rule))
            + " surface " + std::to_string(static_cast<int>(issue.surface))
            + " contrast " + std::to_string(issue.contrast)
            + " below " + std::to_string(issue.minimum);
    }
}

TEST_CASE("The preset lists start with the default and continue in id order", "[theme][presets]")
{
    for (const std::vector<luil::style_preset_info>& infos : { luil::color_schemes(), luil::shape_styles() })
    {
        const std::vector<std::u8string> ids { ids_of(infos) };
        REQUIRE(ids.empty() == false);
        CHECK(ids.front() == u8"default");
        CHECK(std::is_sorted(ids.begin() + 1, ids.end()));
        CHECK(std::set<std::u8string>(ids.begin(), ids.end()).size() == ids.size());
        for (const luil::style_preset_info& info : infos)
        {
            CAPTURE(narrow(info.id));
            CHECK(info.built_in);
            CHECK(info.label.empty() == false);
            // 설명은 프리셋 파일의 선택 키다. 기본 프리셋은 늘 적는다.
            if (info.id == u8"default")
                CHECK(info.description.empty() == false);
        }
    }
}

TEST_CASE("Every listed preset is found and composed into one style", "[theme][presets]")
{
    const std::vector<std::u8string> color_ids { ids_of(luil::color_schemes()) };
    const std::vector<std::u8string> shape_ids { ids_of(luil::shape_styles()) };
    std::set<std::u8string> ids { color_ids.begin(), color_ids.end() };
    ids.insert(shape_ids.begin(), shape_ids.end());

    const std::shared_ptr<const luil::ui_color_scheme> default_colors { luil::find_color_scheme(u8"default") };
    const std::shared_ptr<const luil::ui_shape_style> default_shape { luil::find_shape_style(u8"default") };
    REQUIRE(default_colors != nullptr);
    REQUIRE(default_shape != nullptr);
    CHECK(luil::compose_style(*default_colors, *default_shape) == luil::default_ui_style());

    for (const std::u8string& id : ids)
    {
        CAPTURE(narrow(id));
        const std::shared_ptr<const luil::ui_color_scheme> colors { luil::find_color_scheme(id) };
        const std::shared_ptr<const luil::ui_shape_style> shape { luil::find_shape_style(id) };
        CHECK((colors != nullptr) == (std::ranges::find(color_ids, id) != color_ids.end()));
        CHECK((shape != nullptr) == (std::ranges::find(shape_ids, id) != shape_ids.end()));

        // 한쪽만 있는 프리셋은 다른 쪽이 `default`다.
        const std::shared_ptr<const luil::ui_style> style { luil::style_preset(id) };
        REQUIRE(style != nullptr);
        CHECK(luil::color_scheme_of(*style) == (colors != nullptr ? *colors : *default_colors));
        CHECK(luil::shape_style_of(*style) == (shape != nullptr ? *shape : *default_shape));
        CHECK(luil::compose_style(luil::color_scheme_of(*style), luil::shape_style_of(*style)) == *style);

        // 내장 값은 한 번 짓고 함께 쓴다.
        CHECK(luil::find_color_scheme(id) == colors);
        CHECK(luil::find_shape_style(id) == shape);
    }

    const std::shared_ptr<const luil::ui_style> mixed { luil::style_preset(color_ids.back(), shape_ids.back()) };
    REQUIRE(mixed != nullptr);
    CHECK(luil::color_scheme_of(*mixed) == *luil::find_color_scheme(color_ids.back()));
    CHECK(luil::shape_style_of(*mixed) == *luil::find_shape_style(shape_ids.back()));
}

TEST_CASE("An unknown preset id answers with nothing instead of the default", "[theme][presets]")
{
    for (const std::u8string_view id : { u8"", u8"no-such-preset", u8"Default", u8"default " })
    {
        CAPTURE(narrow(id));
        CHECK(luil::find_color_scheme(id) == nullptr);
        CHECK(luil::find_shape_style(id) == nullptr);
        CHECK(luil::style_preset(id) == nullptr);
        CHECK(luil::style_preset(id, u8"default") == nullptr);
        CHECK(luil::style_preset(u8"default", id) == nullptr);
    }
}

TEST_CASE("Every built-in color scheme keeps every color rule in both themes and every accent", "[theme][presets][color-rules]")
{
    for (const luil::style_preset_info& info : luil::color_schemes())
    {
        CAPTURE(narrow(info.id));
        const std::shared_ptr<const luil::ui_color_scheme> scheme { luil::find_color_scheme(info.id) };
        REQUIRE(scheme != nullptr);
        for (const luil::color_scheme_issue& issue : luil::color_scheme_issues(*scheme))
        {
            INFO(describe(issue));
            CHECK(issue.contrast >= issue.minimum);
        }
        CHECK(luil::color_scheme_issues(*scheme).empty());

        // 시스템 강조색은 테마의 사다리로 지어 목록 밖에 선다. OS가 줄 수 있는 색으로 같은 규칙을 잰다.
        luil::ui_color_scheme with_system { *scheme };
        luil::accent_list_config config { .default_id = u8"key-i", .inherit = false };
        std::size_t index { 0 };
        for (const luil::ui_color key : { 0xFF0078D4u, 0xFFE81123u, 0xFFFFB900u, 0xFF107C10u, 0xFF808080u, 0xFF8000FFu, 0xFF00FF00u, 0xFFFFFF00u })
        {
            const luil::accent_definition built { luil::make_system_accent(key, scheme->accents.ramp().value_or(luil::accent_ramp {})) };
            config.items.push_back(luil::accent_spec { u8"key-" + std::u8string(++index, u8'i'), u8"key", built.dark, built.light });
        }
        with_system.accents = luil::make_accent_list(config);
        for (const luil::color_scheme_issue& issue : luil::color_scheme_issues(with_system))
        {
            INFO(describe(issue));
            CHECK(issue.contrast >= issue.minimum);
        }
    }
}

TEST_CASE("Every color scheme starts with an accent of its own list", "[theme][presets][accent]")
{
    for (const luil::style_preset_info& info : luil::color_schemes())
    {
        CAPTURE(narrow(info.id));
        const std::shared_ptr<const luil::ui_style> style { luil::style_preset(info.id) };
        REQUIRE(style != nullptr);
        const std::u8string_view default_id { style->accents.default_id().empty() ? luil::default_accent_id : style->accents.default_id() };
        const auto accents { luil::accents_of(*style) };
        CHECK(std::ranges::find(accents, default_id, &luil::accent_definition::id) != accents.end());
        CHECK(luil::accent_for(*style, u8"").id == default_id);
    }
}

namespace {
    // 프리셋의 이름과 설명이 두 언어에서 다르고, 강조색의 이름도 지금 언어의 것인지 본다. `ids`에 든 프리셋만 본다.
    void check_translated_names(const luil_test::text_languages_guard& guard, const std::set<std::u8string>& ids)
    {
        guard.use(u8"ko");
        const std::vector<luil::style_preset_info> korean_colors { luil::color_schemes() };
        const std::vector<luil::style_preset_info> korean_shapes { luil::shape_styles() };
        guard.use(u8"en-GB");
        const std::vector<luil::style_preset_info> english_colors { luil::color_schemes() };
        const std::vector<luil::style_preset_info> english_shapes { luil::shape_styles() };

        for (const auto& [korean, english] : { std::pair { korean_colors, english_colors }, std::pair { korean_shapes, english_shapes } })
        {
            REQUIRE(ids_of(korean) == ids_of(english));
            for (std::size_t index { 0 }; index < korean.size(); ++index)
            {
                if (ids.contains(korean[index].id) == false)
                    continue;
                CAPTURE(narrow(korean[index].id));
                CHECK(korean[index].label != english[index].label);
                CHECK(korean[index].description != english[index].description);
            }
        }

        // 카탈로그 밖의 강조색 이름도 프리셋의 표에서 찾는다.
        for (const luil::style_preset_info& info : english_colors)
        {
            if (ids.contains(info.id) == false)
                continue;
            const std::shared_ptr<const luil::ui_color_scheme> scheme { luil::find_color_scheme(info.id) };
            for (const luil::accent_definition& accent : luil::accents_of(*scheme))
            {
                CAPTURE(narrow(info.id), narrow(accent.id));
                CHECK(luil::accent_label(accent).empty() == false);
                CHECK(luil::accent_label(accent) != accent.label);
            }
        }
    }
}

TEST_CASE("Preset and accent names follow the library language", "[theme][presets][i18n]")
{
    const luil_test::text_languages_guard guard {};
    check_translated_names(guard, { u8"default" });

    guard.use(u8"ko");
    CHECK(luil::color_schemes().front().label == u8"기본");
    guard.use(u8"en-GB");
    CHECK(luil::color_schemes().front().label == u8"Default");
}

// 다른 폴더의 프리셋은 설명을 적지 않거나 이름을 한 언어로만 적어도 된다.
TEST_CASE("Every repository preset has a description and names in both languages", "[theme][presets][i18n]")
{
    if (repository_presets == false)
        SKIP("The presets come from another folder.");
    std::set<std::u8string> ids {};
    for (const std::vector<luil::style_preset_info>& infos : { luil::color_schemes(), luil::shape_styles() })
    {
        for (const luil::style_preset_info& info : infos)
        {
            CAPTURE(narrow(info.id));
            CHECK(info.description.empty() == false);
            ids.insert(info.id);
        }
    }
    const luil_test::text_languages_guard guard {};
    check_translated_names(guard, ids);
}

TEST_CASE("The touch shape uses the finger sizes and only resizes the default look", "[theme][presets][control-sizes]")
{
    if (repository_presets == false)
        SKIP("The touch shape is one of the repository presets.");
    const std::shared_ptr<const luil::ui_shape_style> touch { luil::find_shape_style(u8"touch") };
    REQUIRE(touch != nullptr);
    CHECK(luil::find_color_scheme(u8"touch") == nullptr);
    CHECK(touch->metrics.controls == luil::touch_control_sizes());

    luil::ui_shape_style resized { luil::shape_style_of(luil::default_ui_style()) };
    resized.metrics.controls = touch->metrics.controls;
    CHECK(*touch == resized);

    // 줄의 높이는 모바일에서 플랫폼의 최소 누름 자리이고, 데스크톱에서는 누름 자리와 함께 44다.
    using luil::control_platform;
    STATIC_REQUIRE(luil::touch_control_sizes(control_platform::ios) == luil::touch_control_sizes(44.0f));
    STATIC_REQUIRE(luil::touch_control_sizes(control_platform::android) == luil::touch_control_sizes(48.0f));
    STATIC_REQUIRE(luil::touch_control_sizes(control_platform::desktop).control_height == 44.0f);
    STATIC_REQUIRE(luil::min_hit_size_of(luil::touch_control_sizes(control_platform::desktop), control_platform::desktop) == 44.0f);
}

TEST_CASE("A preset draws the control sizes its file writes over the base it names", "[theme][presets][control-sizes]")
{
    if (repository_presets == false)
        SKIP("The compact and comfortable shapes are repository presets.");
    const std::shared_ptr<const luil::ui_shape_style> dense { luil::find_shape_style(u8"dense") };
    REQUIRE(dense != nullptr);
    CHECK(dense->metrics.controls.control_height == 24.0f);
    CHECK(dense->metrics.controls.row_height == 22.0f);
    CHECK(dense->metrics.controls.tab_close_size == luil::default_control_sizes().tab_close_size);

    // 손가락 크기를 바탕으로 한 프리셋도 적은 칸은 그 숫자이고, 적지 않은 칸만 바탕의 것이다.
    const std::shared_ptr<const luil::ui_shape_style> comfort { luil::find_shape_style(u8"comfort") };
    REQUIRE(comfort != nullptr);
    CHECK(comfort->metrics.controls.control_height == 40.0f);
    CHECK(comfort->metrics.controls.header_height == 40.0f);
    CHECK(comfort->metrics.controls.knob_size == luil::touch_control_sizes().knob_size);
}

TEST_CASE("An app's presets are listed after the built-in ones and replaced in place", "[theme][presets]")
{
    const registration_scope scope {};
    const std::size_t built_in_colors { luil::color_schemes().size() };
    const std::size_t built_in_shapes { luil::shape_styles().size() };

    luil::ui_color_scheme scheme { *luil::find_color_scheme(u8"default") };
    scheme.dark.window_background = luil::make_ui_color(1, 2, 3);
    // `built_in`은 앱이 정하지 못한다.
    REQUIRE(luil::register_color_scheme({ .id = u8"z-brand", .label = u8"브랜드", .description = u8"앱의 색", .built_in = true }, scheme));
    REQUIRE(luil::register_color_scheme({ .id = u8"a-brand", .label = u8"Other" }, scheme));
    luil::ui_shape_style shape { *luil::find_shape_style(u8"default") };
    shape.metrics.body_font_size = 21.0f;
    REQUIRE(luil::register_shape_style({ .id = u8"z-brand", .label = u8"큰 글자" }, shape));

    std::vector<luil::style_preset_info> colors { luil::color_schemes() };
    REQUIRE(colors.size() == built_in_colors + 2);
    CHECK(colors[built_in_colors] == luil::style_preset_info { u8"z-brand", u8"브랜드", u8"앱의 색", false });
    CHECK(colors[built_in_colors + 1].id == u8"a-brand");
    REQUIRE(luil::shape_styles().size() == built_in_shapes + 1);

    const std::shared_ptr<const luil::ui_style> style { luil::style_preset(u8"z-brand") };
    REQUIRE(style != nullptr);
    CHECK(style->dark.window_background == luil::make_ui_color(1, 2, 3));
    CHECK(style->metrics.body_font_size == 21.0f);
    CHECK(luil::style_preset(u8"a-brand")->metrics == luil::default_ui_style().metrics);

    // 같은 id는 제자리에서 바뀌고, 먼저 찾은 쪽은 옛 값을 그대로 쥔다.
    const std::shared_ptr<const luil::ui_color_scheme> before { luil::find_color_scheme(u8"z-brand") };
    scheme.dark.window_background = luil::make_ui_color(4, 5, 6);
    REQUIRE(luil::register_color_scheme({ .id = u8"z-brand", .label = u8"새 이름" }, scheme));
    colors = luil::color_schemes();
    REQUIRE(colors.size() == built_in_colors + 2);
    CHECK(colors[built_in_colors].label == u8"새 이름");
    CHECK(before->dark.window_background == luil::make_ui_color(1, 2, 3));
    CHECK(luil::find_color_scheme(u8"z-brand")->dark.window_background == luil::make_ui_color(4, 5, 6));

    // 한쪽을 거두어도 다른 쪽은 남는다.
    CHECK(luil::unregister_color_scheme(u8"z-brand"));
    CHECK(luil::unregister_color_scheme(u8"z-brand") == false);
    CHECK(luil::find_color_scheme(u8"z-brand") == nullptr);
    CHECK(luil::find_shape_style(u8"z-brand") != nullptr);
    CHECK(before->dark.window_background == luil::make_ui_color(1, 2, 3));
    CHECK(luil::unregister_shape_style(u8"z-brand"));
}

TEST_CASE("Built-in ids and malformed ids cannot be registered or removed", "[theme][presets]")
{
    const registration_scope scope {};
    const luil::ui_color_scheme scheme { *luil::find_color_scheme(u8"default") };
    const luil::ui_shape_style shape { *luil::find_shape_style(u8"default") };

    // 모양 세트만 있는 내장 id는 색 테마로도 쓸 수 없다. 같은 이름이 서로 다른 것을 가리키게 된다.
    std::vector<std::u8string> refused { u8"", u8"Upper", u8"with space", u8"under_score", u8"한글" };
    for (const std::vector<luil::style_preset_info>& infos : { luil::color_schemes(), luil::shape_styles() })
        std::ranges::copy(ids_of(infos), std::back_inserter(refused));
    for (const std::u8string& id : refused)
    {
        CAPTURE(narrow(id));
        CHECK(luil::register_color_scheme({ .id = id, .label = u8"x" }, scheme) == false);
        CHECK(luil::register_shape_style({ .id = id, .label = u8"x" }, shape) == false);
        CHECK(luil::unregister_color_scheme(id) == false);
        CHECK(luil::unregister_shape_style(id) == false);
    }
    CHECK(luil::find_color_scheme(u8"default") != nullptr);
}

TEST_CASE("Registering a color scheme moves only the unreadable accents", "[theme][presets][color-rules]")
{
    const registration_scope scope {};
    luil::ui_color_scheme scheme { *luil::find_color_scheme(u8"default") };
    const luil::accent_definition mint { luil::accent_for(luil::default_accent_id) };
    luil::accent_color_set unreadable { mint.dark };
    unreadable.emphasis_foreground = luil::make_ui_color(40, 44, 48);
    scheme.accents = luil::make_accent_list({
        .default_id = u8"murky",
        .inherit = false,
        .items = {
            luil::accent_spec { u8"fine", u8"Fine", mint.dark, mint.light },
            luil::accent_spec { u8"murky", u8"Murky", unreadable, mint.light },
        },
    });
    REQUIRE(luil::color_scheme_issues(scheme).empty() == false);
    // 프리셋 폴더를 바꾼 구성의 내장 id와 겹치지 않는 이름이다. 내장 id로는 등록하지 못한다.
    REQUIRE(luil::register_color_scheme({ .id = u8"test-brand", .label = u8"Brand" }, scheme));

    const std::shared_ptr<const luil::ui_color_scheme> kept { luil::find_color_scheme(u8"test-brand") };
    REQUIRE(kept != nullptr);
    CHECK(luil::color_scheme_issues(*kept).empty());
    CHECK(kept->accents.default_id() == u8"murky");
    const auto items { luil::accents_of(*kept) };
    REQUIRE(items.size() == 2u);
    CHECK(items[0] == scheme.accents.items()[0]);
    CHECK(items[1].dark.accent == unreadable.accent);
    CHECK(items[1].dark.emphasis_foreground != unreadable.emphasis_foreground);
    // 중립 색은 앱의 것이라 옮기지 않는다.
    CHECK(kept->dark == scheme.dark);

    // 카탈로그를 따르는 색 테마는 등록한 뒤에도 카탈로그를 따른다.
    scheme.accents = {};
    REQUIRE(luil::register_color_scheme({ .id = u8"test-brand", .label = u8"Brand" }, scheme));
    CHECK(luil::find_color_scheme(u8"test-brand")->accents == luil::accent_list {});
}

TEST_CASE("The preset registry serves several threads at once", "[theme][presets]")
{
    const registration_scope scope {};
    const luil::ui_color_scheme scheme { *luil::find_color_scheme(u8"default") };
    std::vector<std::thread> threads {};
    std::vector<int> failures(4, 0);
    for (std::size_t index { 0 }; index < failures.size(); ++index)
    {
        threads.emplace_back([&scheme, &failures, index] {
            const std::u8string id { u8"thread-" + std::u8string(index + 1, u8'x') };
            for (int round { 0 }; round < 50; ++round)
            {
                if (luil::register_color_scheme({ .id = id, .label = id }, scheme) == false)
                    ++failures[index];
                for (const luil::style_preset_info& info : luil::color_schemes())
                {
                    if (info.built_in && luil::style_preset(info.id) == nullptr)
                        ++failures[index];
                }
                if (luil::unregister_color_scheme(id) == false)
                    ++failures[index];
            }
        });
    }
    for (std::thread& thread : threads)
        thread.join();
    CHECK(failures == std::vector<int>(4, 0));
}

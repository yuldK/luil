#include "luil/app/menu_popup.h"
#include "luil/theme/ui_style.h"
#include "luil/ui/accessibility.h"
#include "luil/ui/theme_picker_element.h"
#include "luil/ui/ui_tree.h"

#include "desktop_controls.h"
#include "raster_probe.h"
#include "text_languages_guard.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace {
    using luil_test::desktop_metrics;
    using luil_test::desktop_slot;

    struct selected_theme
    {
        luil::theme_preference value {};
    };

    [[nodiscard]] luil::theme_picker_config themes()
    {
        luil::theme_picker_config config {};
        config.owner = u8"appearance";
        config.selected = luil::theme_preference::dark;
        config.select = [](const luil::theme_preference value) { return luil::make_app_action(selected_theme { value }); };
        return config;
    }
}

TEST_CASE("Theme preview cards expose a named selection group and keep state controlled", "[ui][theme-picker]")
{
    auto config { themes() };
    const luil::ui_tree tree { luil::make_arranged_tree(std::make_unique<luil::theme_picker_element>(config), { 0.0f, 0.0f, 700.0f, 200.0f }, 1.0f) };
    REQUIRE(tree.root()->accessibility().role == luil::access_role::radio_group);
    REQUIRE(tree.root()->accessibility().name == u8"테마");
    const luil::ui_element_id light { luil::ui_element_kind::choice, u8"appearance/light" };
    const luil::ui_element_id dark { luil::ui_element_kind::choice, u8"appearance/dark" };
    REQUIRE(tree.focus_order() == std::vector<luil::ui_element_id> { dark });
    REQUIRE(tree.find(dark)->accessibility().selected == true);
    REQUIRE(tree.find(light)->accessibility().selected == false);
    REQUIRE(tree.access_parent_of(light) == tree.root());
    const auto actions { luil::plan_access_request(*tree.find(light), { .command = luil::access_command::select }) };
    REQUIRE(actions.has_value());
    REQUIRE(actions->size() == 1);
    REQUIRE(std::get<luil::app_message>(actions->front()).get<selected_theme>()->value == luil::theme_preference::light);
    REQUIRE(tree.find(dark)->accessibility().selected == true);
}

TEST_CASE("Theme cards share measured height with horizontal and stacked layouts at each DPI", "[ui][theme-picker]")
{
    const auto config { themes() };
    for (const float width : { 240.0f, 700.0f })
        for (const float scale : { 1.0f, 1.5f, 2.0f })
        {
            const float height { luil::theme_picker_element::height_for(config, width) };
            const luil::ui_tree tree { luil::make_arranged_tree(std::make_unique<luil::theme_picker_element>(config), { 0.0f, 0.0f, width * scale, height * scale }, scale) };
            REQUIRE(tree.root()->bounds().height == height * scale);
            for (const auto& child : tree.root()->children())
            {
                REQUIRE(child->bounds().x >= 0.0f);
                REQUIRE(child->bounds().y >= 0.0f);
                REQUIRE(child->bounds().x + child->bounds().width <= width * scale + 0.01f);
                REQUIRE(child->bounds().y + child->bounds().height <= height * scale + 0.01f);
            }
        }
    REQUIRE(luil::theme_picker_element::height_for(config, 240.0f) > luil::theme_picker_element::height_for(config, 700.0f));
}

TEST_CASE("Theme cards keep their size on wide slots and wrap on narrow ones", "[ui][theme-picker]")
{
    const auto config { themes() };
    const float card_height { config.preview_height + 26.0f };
    // 넓은 폭: 카드는 늘어나지 않고 왼쪽부터 한 줄로 선다.
    for (const float width : { 700.0f, 1600.0f })
    {
        const float height { luil::theme_picker_element::height_for(config, width) };
        REQUIRE(height == card_height);
        const luil::ui_tree tree { luil::make_arranged_tree(std::make_unique<luil::theme_picker_element>(config), { 0.0f, 0.0f, width, height }, 1.0f) };
        for (std::size_t index = 0; index < tree.root()->children().size(); ++index)
        {
            const luil::rect_f card { tree.root()->children()[index]->bounds() };
            REQUIRE(card.width == config.card_width);
            REQUIRE(card.x == static_cast<float>(index) * (config.card_width + config.gap));
            REQUIRE(card.y == 0.0f);
        }
    }
    // 세 장이 들지 않는 폭: 두 장 뒤에 셋째가 다음 줄로 넘어간다. 카드 크기는 그대로다.
    const float narrow { config.card_width * 2.0f + config.gap + 10.0f };
    const float height { luil::theme_picker_element::height_for(config, narrow) };
    REQUIRE(height == card_height * 2.0f + config.gap);
    const luil::ui_tree tree { luil::make_arranged_tree(std::make_unique<luil::theme_picker_element>(config), { 0.0f, 0.0f, narrow, height }, 1.0f) };
    const luil::rect_f third { tree.root()->children()[2]->bounds() };
    REQUIRE(third.x == 0.0f);
    REQUIRE(third.y == card_height + config.gap);
    REQUIRE(third.width == config.card_width);
}

TEST_CASE("Accent swatches split evenly across the rows they need", "[ui][theme-picker]")
{
    luil::accent_picker_config config {};
    config.owner = u8"accent";
    config.include_system = false;
    // 32px 견본 17개가 드는 폭이다. 카탈로그를 두 줄에 고르게 나누면 둘째 줄이 한두 개로 남지 않는다.
    const float width { 17.0f * 40.0f - 8.0f };
    const float height { luil::accent_picker_element::height_for(config, width, desktop_metrics()) };
    REQUIRE(height == 2.0f * 40.0f - 8.0f);
    const luil::ui_tree tree { luil::make_arranged_tree(std::make_unique<luil::accent_picker_element>(config), { 0.0f, 0.0f, width, height }, 1.0f, {}, &desktop_metrics()) };
    std::size_t first_row { 0 };
    for (const auto& child : tree.root()->children())
        if (child->bounds().y == 0.0f)
            ++first_row;
    const std::size_t count { luil::accent_catalog().size() };
    REQUIRE(first_row == (count + 1u) / 2u);
}

TEST_CASE("Read-only theme cards do not offer keyboard activation", "[ui][theme-picker]")
{
    auto config { themes() };
    config.select = {};
    const luil::ui_tree tree { luil::make_arranged_tree(std::make_unique<luil::theme_picker_element>(config), { 0.0f, 0.0f, 700.0f, 200.0f }, 1.0f) };
    REQUIRE(tree.focus_order().empty());
    for (const auto& child : tree.root()->children())
        REQUIRE(child->action(luil::ui_trigger::left_click) == nullptr);
}

TEST_CASE("A disabled accent picker draws its swatches dimmed", "[ui][theme-picker]")
{
    const luil::accent_definition& accent { luil::accent_catalog().front() };
    luil::accent_picker_config config {};
    config.owner = u8"accent";
    for (const bool enabled : { true, false })
    {
        auto picker { std::make_unique<luil::accent_picker_element>(config) };
        picker->set_enabled(enabled);
        const luil::ui_tree tree { luil::make_arranged_tree(std::move(picker), { 0.0f, 0.0f, 400.0f, 80.0f }, 2.0f) };
        luil::testing::raster_frame frame { 400, 80, luil::color_palette_for(luil::color_theme::dark, accent) };
        frame.draw(tree, {});
        const luil::ui_element* const swatch { tree.find({ luil::ui_element_kind::choice, u8"accent/" + std::u8string { accent.id } }) };
        REQUIRE(swatch != nullptr);
        CHECK(frame.contains_color(swatch->bounds(), accent.for_theme(luil::color_theme::dark).accent) == enabled);
    }
}

TEST_CASE("A disabled swatch dims only its color and keeps its outlines in a palette color", "[ui][theme-picker][raster][high-contrast]")
{
    luil::accent_picker_config config {};
    config.owner = u8"accent";
    config.include_system = false;
    config.selected = u8"blue";
    config.swatch_size = 40.0f;
    const float height { luil::accent_picker_element::height_for(config, 600.0f) };
    luil::high_contrast_colors colors {};
    colors.window_background = luil::make_ui_color(255, 255, 255);
    colors.window_foreground = luil::make_ui_color(0, 0, 0);
    colors.disabled_foreground = luil::make_ui_color(96, 96, 96);

    for (const luil::color_theme theme : { luil::color_theme::high_contrast, luil::color_theme::dark, luil::color_theme::light })
    {
        CAPTURE(static_cast<int>(theme));
        const bool contrast { theme == luil::color_theme::high_contrast };
        luil::ui_color_palette palette { contrast ? luil::high_contrast_palette_for(colors) : luil::color_palette_for(theme) };
        palette.primary_foreground = luil::make_ui_color(0, 0, 1);
        palette.control_border = luil::make_ui_color(0, 1, 0);
        palette.disabled_foreground = colors.disabled_foreground;
        for (const bool enabled : { true, false })
        {
            CAPTURE(enabled);
            auto picker { std::make_unique<luil::accent_picker_element>(config) };
            picker->set_enabled(enabled);
            const luil::ui_tree tree { luil::make_arranged_tree(std::move(picker), { 0.0f, 0.0f, 1200.0f, height * 2.0f }, 2.0f) };
            luil::testing::raster_frame frame { 1200, static_cast<int>(height * 2.0f) + 1, palette };
            frame.set_theme(theme);
            frame.draw(tree, {});
            const auto bounds_of = [&tree](const std::u8string& id) { return tree.find({ luil::ui_element_kind::choice, u8"accent/" + id })->bounds(); };
            const luil::rect_f selected { bounds_of(u8"blue") };
            const luil::rect_f other { bounds_of(u8"rose") };
            // 고름 고리는 견본의 색과 떨어져 있다. 왼쪽 끝에서 고리까지만 본다.
            const luil::rect_f ring { selected.x, selected.y + selected.height / 2.0f - 6.0f, 9.0f, 12.0f };
            CHECK(frame.contains_color(ring, enabled ? palette.primary_foreground : palette.disabled_foreground));
            CHECK(frame.contains_color(selected, palette.primary_foreground) == enabled);
            // 고대비의 테는 모든 견본에 서고 다른 테마에는 없다.
            CHECK(frame.contains_color(other, palette.control_border) == (contrast && enabled));
            CHECK(frame.contains_color(other, palette.disabled_foreground) == (contrast && enabled == false));
        }
    }
}

TEST_CASE("A disabled picker disables its choices and offers no Tab stop", "[ui][theme-picker]")
{
    luil::accent_picker_config accents {};
    accents.owner = u8"accent";
    accents.select = [](const std::u8string&) { return luil::input_action {}; };
    for (const bool enabled : { false, true })
    {
        auto theme_picker { std::make_unique<luil::theme_picker_element>(themes()) };
        theme_picker->set_enabled(enabled);
        auto accent_picker { std::make_unique<luil::accent_picker_element>(accents) };
        accent_picker->set_enabled(enabled);
        const std::array<std::unique_ptr<luil::ui_element>, 2> pickers { std::move(theme_picker), std::move(accent_picker) };
        for (const auto& picker : pickers)
        {
            picker->arrange({ { 0.0f, 0.0f, 700.0f, 200.0f }, 1.0f });
            REQUIRE(picker->children().empty() == false);
            for (const auto& child : picker->children())
            {
                CHECK(child->enabled() == enabled);
                CHECK(child->focusable() == enabled);
            }
        }
    }
}

TEST_CASE("Accent swatches wrap without losing selection or their accessible container", "[ui][theme-picker]")
{
    luil::accent_picker_config config {};
    config.owner = u8"accent";
    config.include_system = false;
    config.select = [](const std::u8string&) { return luil::input_action {}; };
    const float height { luil::accent_picker_element::height_for(config, 100.0f) };
    const luil::ui_tree tree { luil::make_arranged_tree(std::make_unique<luil::accent_picker_element>(config), { 0.0f, 0.0f, 150.0f, height * 1.5f }, 1.5f) };
    REQUIRE(tree.root()->children().size() == luil::accent_catalog().size());
    const luil::ui_element_id selected { luil::ui_element_kind::choice, u8"accent/" + config.selected };
    REQUIRE(tree.find(selected) != nullptr);
    REQUIRE(tree.find(selected)->accessibility().selected == true);
    REQUIRE(tree.access_parent_of(selected) == tree.root());
    REQUIRE(tree.focus_order() == std::vector<luil::ui_element_id> { selected });
    for (const auto& child : tree.root()->children())
    {
        REQUIRE(child->bounds().x + child->bounds().width <= 150.01f);
        REQUIRE(child->bounds().y + child->bounds().height <= height * 1.5f + 0.01f);
    }
}

TEST_CASE("Menu popup composition preserves anchor actions and logical size across DPI", "[ui][menu-popup]")
{
    luil::menu_config menu {};
    menu.owner = u8"document";
    menu.items = { { .key = u8"open", .label = u8"열기", .shortcut_text = u8"Ctrl+O" }, { .key = u8"pin", .label = u8"고정", .kind = luil::menu_item_kind::check, .checked = true } };
    menu.select = [](const std::u8string&) { return luil::make_app_action(selected_theme {}); };
    const float height { luil::menu_element::height_for(menu) };
    luil::menu_popup_config config {};
    config.id = u8"document-menu";
    config.anchor = u8"second-window";
    config.x = 30.0f;
    config.y = 40.0f;
    config.scale = 1.5f;
    config.dismiss = [](const luil::popup_dismiss_reason) { return luil::make_app_action(selected_theme {}); };
    const auto popup { luil::make_menu_popup(menu, config) };
    REQUIRE(popup.id == config.id);
    REQUIRE(popup.anchor == config.anchor);
    REQUIRE(popup.x == 30.0f);
    REQUIRE(popup.y == 40.0f);
    REQUIRE(popup.width > 0.0f);
    REQUIRE(popup.height == height);
    REQUIRE(popup.tree->root()->bounds().width == popup.width * 1.5f);
    REQUIRE(popup.tree->root()->bounds().height == height * 1.5f);
    REQUIRE(popup.tree->find({ luil::ui_element_kind::menu_item, u8"pin" })->accessibility().checked == true);
    REQUIRE(std::holds_alternative<luil::app_message>(popup.dismiss(luil::popup_dismiss_reason::escape_key)));
    config.scale = std::numeric_limits<float>::quiet_NaN();
    config.width = 240.0f;
    const auto fallback { luil::make_menu_popup(std::move(menu), config) };
    REQUIRE(fallback.width == 240.0f);
    REQUIRE(fallback.tree->root()->bounds().height == height);
}

TEST_CASE("The picker configs hold no default text and the elements fill the empty fields in Korean", "[ui][theme-picker][default-text]")
{
    // 공개 헤더에는 한국어 기본값이 없다.
    const luil::theme_picker_config blank_themes {};
    REQUIRE(blank_themes.name.empty());
    for (const std::u8string& label : blank_themes.labels)
        REQUIRE(label.empty());
    const luil::accent_picker_config blank_accents {};
    REQUIRE(blank_accents.name.empty());

    const luil::ui_tree tree { luil::make_arranged_tree(std::make_unique<luil::theme_picker_element>(themes()), { 0.0f, 0.0f, 700.0f, 200.0f }, 1.0f) };
    REQUIRE(tree.root()->accessibility().name == u8"테마");
    const std::vector<std::u8string> card_names { u8"밝게", u8"시스템", u8"어둡게" };
    REQUIRE(tree.root()->children().size() == card_names.size());
    for (std::size_t index = 0; index < card_names.size(); ++index)
        REQUIRE(tree.root()->children()[index]->accessibility().name == card_names[index]);

    luil::accent_picker_config accents {};
    accents.owner = u8"accent";
    const luil::ui_tree accent_tree { luil::make_arranged_tree(std::make_unique<luil::accent_picker_element>(accents), { 0.0f, 0.0f, 400.0f, 200.0f }, 1.0f) };
    REQUIRE(accent_tree.root()->accessibility().name == u8"강조색");
}

TEST_CASE("The picker words and the accent names follow the library language", "[ui][theme-picker][i18n]")
{
    const luil_test::text_languages_guard guard {};
    // 시스템 항목도 세운다. 전역이라 끝에서 내려 다른 test에 새지 않게 한다.
    struct system_accent_scope
    {
        system_accent_scope()
        {
            luil::set_system_accent(luil::make_ui_color(0, 120, 212));
        }

        ~system_accent_scope()
        {
            luil::set_system_accent(std::nullopt);
        }
    };
    const system_accent_scope scope {};

    luil::accent_picker_config accents {};
    accents.owner = u8"accent";
    accents.include_system = true;
    const auto swatch = [](const luil::ui_tree& tree, const std::u8string_view id) -> const luil::ui_element&
    {
        const luil::ui_element* const found { tree.find({ luil::ui_element_kind::choice, u8"accent/" + std::u8string { id } }) };
        REQUIRE(found != nullptr);
        return *found;
    };
    const auto check_language = [&](const std::u8string_view picker, const std::u8string_view accent_picker, const std::array<std::u8string_view, 3> cards, const std::u8string_view blue, const std::u8string_view system)
    {
        const luil::ui_tree themes_tree { luil::make_arranged_tree(std::make_unique<luil::theme_picker_element>(themes()), { 0.0f, 0.0f, 700.0f, 200.0f }, 1.0f) };
        CHECK(themes_tree.root()->accessibility().name == picker);
        REQUIRE(themes_tree.root()->children().size() == cards.size());
        for (std::size_t index = 0; index < cards.size(); ++index)
            CHECK(themes_tree.root()->children()[index]->accessibility().name == cards[index]);

        const luil::ui_tree accent_tree { luil::make_arranged_tree(std::make_unique<luil::accent_picker_element>(accents), { 0.0f, 0.0f, 400.0f, 200.0f }, 1.0f) };
        CHECK(accent_tree.root()->accessibility().name == accent_picker);
        // 툴팁과 접근 이름이 같은 글이다.
        CHECK(swatch(accent_tree, u8"blue").accessibility().name == blue);
        CHECK(swatch(accent_tree, u8"blue").tooltip() == blue);
        CHECK(swatch(accent_tree, luil::system_accent_id).accessibility().name == system);
    };

    check_language(u8"테마", u8"강조색", { u8"밝게", u8"시스템", u8"어둡게" }, u8"블루", u8"시스템");
    guard.use(u8"en");
    check_language(u8"Theme", u8"Accent color", { u8"Light", u8"System", u8"Dark" }, u8"Blue", u8"System");
    guard.use(u8"ko");
    check_language(u8"테마", u8"강조색", { u8"밝게", u8"시스템", u8"어둡게" }, u8"블루", u8"시스템");
}

TEST_CASE("The picker fields the app fills are used as given and the others stay default", "[ui][theme-picker][default-text]")
{
    auto config { themes() };
    config.name = u8"Theme";
    // 칸마다 따로 판정한다. 가운데 하나만 덮어도 나머지는 기본 낱말이다.
    config.labels[1] = u8"Auto";
    const luil::ui_tree tree { luil::make_arranged_tree(std::make_unique<luil::theme_picker_element>(config), { 0.0f, 0.0f, 700.0f, 200.0f }, 1.0f) };
    REQUIRE(tree.root()->accessibility().name == u8"Theme");
    REQUIRE(tree.find({ luil::ui_element_kind::choice, u8"appearance/light" })->accessibility().name == u8"밝게");
    REQUIRE(tree.find({ luil::ui_element_kind::choice, u8"appearance/system" })->accessibility().name == u8"Auto");
    REQUIRE(tree.find({ luil::ui_element_kind::choice, u8"appearance/dark" })->accessibility().name == u8"어둡게");

    // 공백만 있는 글은 앱이 준 글이다. 기본 낱말로 바꾸지 않는다.
    config.labels[0] = u8" ";
    const luil::ui_tree spaced { luil::make_arranged_tree(std::make_unique<luil::theme_picker_element>(config), { 0.0f, 0.0f, 700.0f, 200.0f }, 1.0f) };
    REQUIRE(spaced.find({ luil::ui_element_kind::choice, u8"appearance/light" })->accessibility().name == u8" ");

    luil::accent_picker_config accents {};
    accents.owner = u8"accent";
    accents.name = u8"Accent color";
    const luil::ui_tree accent_tree { luil::make_arranged_tree(std::make_unique<luil::accent_picker_element>(accents), { 0.0f, 0.0f, 400.0f, 200.0f }, 1.0f) };
    REQUIRE(accent_tree.root()->accessibility().name == u8"Accent color");
}

TEST_CASE("Accents added to a style get a swatch and removed ones give the selection to the default", "[ui][theme-picker][accent-list]")
{
    auto style { std::make_shared<luil::ui_style>(luil::default_ui_style()) };
    REQUIRE(luil::add_accent(*style, luil::accent_key { u8"brand", u8"브랜드", luil::make_ui_color(200, 69, 44) }));

    luil::accent_picker_config config {};
    config.owner = u8"accent";
    config.include_system = false;
    config.selected = u8"brand";
    config.select = [](const std::u8string&) { return luil::input_action {}; };
    config.style = style;
    const luil::ui_element_id brand { luil::ui_element_kind::choice, u8"accent/brand" };
    const luil::ui_element_id fallback { luil::ui_element_kind::choice, u8"accent/" + std::u8string { luil::default_accent_id } };
    // 견본 한 줄에 카탈로그만 꼭 드는 폭이라, 하나가 늘면 줄도 는다.
    const float width { static_cast<float>(luil::accent_catalog().size()) * 40.0f - 8.0f };
    config.swatch_size = 32.0f;
    config.swatch_gap = 8.0f;
    const auto arranged = [&config, width] {
        const float height { luil::accent_picker_element::height_for(config, width) };
        return luil::make_arranged_tree(std::make_unique<luil::accent_picker_element>(config), { 0.0f, 0.0f, width, height }, 1.0f);
    };
    {
        const luil::ui_tree tree { arranged() };
        REQUIRE(tree.root()->children().size() == luil::accent_catalog().size() + 1u);
        REQUIRE(tree.root()->bounds().height == 72.0f);
        REQUIRE(tree.find(brand)->accessibility().name == u8"브랜드");
        REQUIRE(tree.find(brand)->accessibility().selected == true);
        REQUIRE(tree.focus_order() == std::vector<luil::ui_element_id> { brand });
    }

    auto without { std::make_shared<luil::ui_style>(*style) };
    REQUIRE(luil::remove_accent(*without, u8"brand"));
    config.style = without;
    const luil::ui_tree tree { arranged() };
    REQUIRE(tree.root()->children().size() == luil::accent_catalog().size());
    REQUIRE(tree.root()->bounds().height == 32.0f);
    REQUIRE(tree.find(brand) == nullptr);
    // 화면에 적용되는 색이 고른 것으로 선다.
    REQUIRE(tree.find(fallback)->accessibility().selected == true);
    REQUIRE(tree.focus_order() == std::vector<luil::ui_element_id> { fallback });
}

TEST_CASE("Swatch sizes come from the config, then its style, then the arranged style", "[ui][theme-picker][accent-list]")
{
    luil::accent_picker_config config {};
    config.include_system = false;
    luil::ui_metrics tree_metrics {};
    tree_metrics.controls.accent_swatch_size = 20.0f;
    tree_metrics.controls.accent_swatch_gap = 4.0f;
    const auto first_row = [&config, &tree_metrics](const float width) {
        const float height { luil::accent_picker_element::height_for(config, width, tree_metrics) };
        const luil::ui_tree tree { luil::make_arranged_tree(std::make_unique<luil::accent_picker_element>(config), { 0.0f, 0.0f, width, height }, 1.0f, {}, &tree_metrics) };
        REQUIRE(tree.root()->bounds().height == height);
        const auto& children { tree.root()->children() };
        return std::pair { children[0]->bounds().width, children[1]->bounds().x - children[0]->bounds().width };
    };
    REQUIRE(first_row(400.0f) == std::pair { 20.0f, 4.0f });

    auto style { std::make_shared<luil::ui_style>(luil::default_ui_style()) };
    style->metrics.controls.accent_swatch_size = 28.0f;
    style->metrics.controls.accent_swatch_gap = 6.0f;
    config.style = style;
    REQUIRE(first_row(400.0f) == std::pair { 28.0f, 6.0f });

    config.swatch_size = 48.0f;
    REQUIRE(first_row(400.0f) == std::pair { 48.0f, 6.0f });
    config.swatch_gap = 0.0f;
    REQUIRE(first_row(400.0f) == std::pair { 48.0f, 0.0f });
    // 0이나 음수는 줄 수를 셀 수 없다.
    config.swatch_size = -3.0f;
    config.swatch_gap = -5.0f;
    REQUIRE(first_row(400.0f) == std::pair { 1.0f, 0.0f });
}

TEST_CASE("A swatch is painted with the accent the drawn theme applies", "[ui][theme-picker][accent-list][raster]")
{
    luil::accent_picker_config config {};
    config.owner = u8"accent";
    config.include_system = false;
    config.selected = u8"blue";
    config.swatch_size = 40.0f;
    const float height { luil::accent_picker_element::height_for(config, 600.0f) };
    const luil::ui_tree tree { luil::make_arranged_tree(std::make_unique<luil::accent_picker_element>(config), { 0.0f, 0.0f, 1200.0f, height * 2.0f }, 2.0f) };
    const luil::ui_element* const swatch { tree.find({ luil::ui_element_kind::choice, u8"accent/rose" }) };
    REQUIRE(swatch != nullptr);
    const luil::rect_f box { swatch->bounds() };
    const int center_x { static_cast<int>(box.x + box.width / 2.0f) };
    const int center_y { static_cast<int>(box.y + box.height / 2.0f) };
    const luil::accent_definition rose { luil::accent_for(u8"rose") };
    REQUIRE(rose.dark.accent != rose.light.accent);

    const auto painted = [&](const luil::ui_color_palette& palette, const luil::color_theme theme) {
        luil::testing::raster_frame frame { 1200, static_cast<int>(height * 2.0f) + 1, palette };
        frame.set_theme(theme);
        frame.draw(tree, {});
        return std::pair { frame.pixel_at(center_x, center_y), frame.contains_color(box, palette.control_border) };
    };
    CHECK(painted(luil::color_palette_for(luil::color_theme::dark), luil::color_theme::dark).first == rose.dark.accent);
    CHECK(painted(luil::color_palette_for(luil::color_theme::light), luil::color_theme::light).first == rose.light.accent);

    // 고대비에는 테마의 밝고 어두움이 없다. 창 바탕을 보고 쪽을 고르고, 테가 바탕과 가른다.
    luil::high_contrast_colors colors {};
    colors.window_background = luil::make_ui_color(0, 0, 0);
    colors.window_foreground = luil::make_ui_color(255, 255, 255);
    const luil::ui_color_palette dark_contrast { luil::high_contrast_palette_for(colors) };
    CHECK(painted(dark_contrast, luil::color_theme::high_contrast) == std::pair { rose.dark.accent, true });
    std::swap(colors.window_background, colors.window_foreground);
    const luil::ui_color_palette light_contrast { luil::high_contrast_palette_for(colors) };
    CHECK(painted(light_contrast, luil::color_theme::high_contrast) == std::pair { rose.light.accent, true });
}

TEST_CASE("Theme cards preview the style and accent the app applies", "[ui][theme-picker][accent-list][raster]")
{
    auto style { std::make_shared<luil::ui_style>(luil::default_ui_style()) };
    style->dark.window_background = luil::make_ui_color(20, 0, 40);
    style->light.window_background = luil::make_ui_color(255, 250, 220);
    REQUIRE(luil::add_accent(*style, luil::accent_key { u8"brand", u8"브랜드", luil::make_ui_color(200, 69, 44) }));
    const luil::accent_definition brand { luil::accent_for(*style, u8"brand") };

    auto config { themes() };
    config.accent_id = u8"brand";
    const float height { luil::theme_picker_element::height_for(config, 700.0f) };
    const auto check_cards = [&](const std::shared_ptr<const luil::ui_style>& arranged_style) {
        const luil::ui_tree tree { luil::make_arranged_tree(std::make_unique<luil::theme_picker_element>(config), { 0.0f, 0.0f, 1400.0f, height * 2.0f }, 2.0f, {}, arranged_style) };
        luil::testing::raster_frame frame { 1400, static_cast<int>(height * 2.0f) + 1, luil::color_palette_for(luil::color_theme::dark) };
        frame.draw(tree, {});
        const luil::rect_f light { tree.find({ luil::ui_element_kind::choice, u8"appearance/light" })->bounds() };
        const luil::rect_f dark { tree.find({ luil::ui_element_kind::choice, u8"appearance/dark" })->bounds() };
        CHECK(frame.contains_color(light, style->light.window_background));
        CHECK(frame.contains_color(light, brand.light.accent));
        CHECK(frame.contains_color(dark, style->dark.window_background));
        CHECK(frame.contains_color(dark, brand.dark.accent));
    };
    // 문맥의 스타일을 따르고, config에 적은 스타일이 앞선다.
    check_cards(style);
    config.style = style;
    check_cards(nullptr);
    check_cards(std::make_shared<const luil::ui_style>(luil::default_ui_style()));
}

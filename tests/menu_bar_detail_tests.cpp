#include "luil/app/menu_popup.h"
#include "luil/theme/ui_theme.h"
#include "luil/ui/app_message.h"
#include "luil/ui/menu_bar_element.h"
#include "luil/ui/menu_element.h"
#include "luil/ui/ui_tree.h"

#include "raster_probe.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// 메뉴 막대·하위 메뉴: 접근 키 밑줄을 연 방법으로 가르기, 항목 바탕의 위아래 여백, 하위 메뉴 popup 놓기
// (docs/menu-bar-design.md).
namespace {
    struct bar_intent
    {
        luil::menu_bar_state state {};
    };

    struct pick_intent
    {
        std::u8string key {};
    };

    [[nodiscard]] luil::menu_bar_config bar_config(const luil::menu_bar_state state, const float inset = 0.0f)
    {
        luil::menu_bar_config config {};
        config.owner = u8"main";
        config.items = { { .key = u8"file", .label = u8"File", .access_key = U'f' }, { .key = u8"edit", .label = u8"Edit", .access_key = U'e' } };
        config.state = state;
        config.set_state = [](const luil::menu_bar_state& next) { return luil::make_app_action(bar_intent { next }); };
        config.item_inset = inset;
        return config;
    }

    [[nodiscard]] std::shared_ptr<const luil::ui_tree> bar_tree(luil::menu_bar_config config, const float scale = 1.0f)
    {
        return std::make_shared<const luil::ui_tree>(
            luil::make_arranged_tree(std::make_unique<luil::menu_bar_element>(std::move(config)), { 0.0f, 0.0f, 300.0f * scale, luil::menu_bar_height * scale }, scale));
    }

    [[nodiscard]] const luil::menu_bar_element& bar_in(const luil::ui_tree& tree)
    {
        return static_cast<const luil::menu_bar_element&>(*tree.root());
    }

    [[nodiscard]] const luil::menu_config& menu_config_of(const luil::ui_popup& popup)
    {
        return static_cast<const luil::menu_element&>(*popup.tree->root()).config();
    }

    [[nodiscard]] luil::menu_config file_menu()
    {
        luil::menu_config menu {};
        menu.items.push_back({ .key = u8"open", .label = u8"Open" });
        luil::menu_item_config recent { .key = u8"recent", .label = u8"Recent", .separator_above = true };
        recent.description = u8"최근에 연 파일";
        recent.children = { { .key = u8"a", .label = u8"a.txt" }, { .key = u8"b", .label = u8"b.txt" } };
        menu.items.push_back(std::move(recent));
        luil::menu_item_config export_item { .key = u8"export", .label = u8"Export", .separator_above = true };
        for (int index = 0; index < 60; ++index)
            export_item.children.push_back({ .key = u8"x" + std::u8string(1, static_cast<char8_t>(u8'0' + index % 10)) + std::u8string(1, static_cast<char8_t>(u8'a' + index / 10)),
                .label = u8"형식"
            });
        menu.items.push_back(std::move(export_item));
        menu.select = [](const std::u8string& key) { return luil::make_app_action(pick_intent { key }); };
        menu.open_submenu = [](const std::u8string& key) { return luil::make_app_action(pick_intent { key }); };
        return menu;
    }
} // namespace

TEST_CASE("A menu bar menu underlines access keys only when the bar was opened from the keyboard", "[ui][menu-bar][menu-bar-detail]")
{
    for (const bool keyboard : { false, true })
    {
        CAPTURE(keyboard);
        const auto tree { bar_tree(bar_config({ u8"file", true, keyboard })) };
        luil::menu_config menu { file_menu() };
        menu.items.front().access_key = U'o';
        const luil::ui_popup popup { luil::make_menu_bar_popup(bar_in(*tree), std::move(menu), { .id = u8"menu", .width = 160.0f }, { 0.0f, 0.0f, 800.0f, 600.0f }) };
        REQUIRE(menu_config_of(popup).show_access_underline == keyboard);
        // 하위 메뉴가 비워 두면 같은 값을 물려받는다.
        const luil::ui_popup child { luil::make_submenu_popup(popup, u8"recent", {}, { .id = u8"recent" }, { 0.0f, 0.0f, 800.0f, 600.0f }) };
        REQUIRE(menu_config_of(child).show_access_underline == keyboard);
    }

    // 앱이 정한 값은 그대로다. 폭은 밑줄과 무관하게 "(N)"을 넣어 잰다.
    const auto tree { bar_tree(bar_config({ u8"file", true, false })) };
    luil::menu_config forced { file_menu() };
    forced.show_access_underline = true;
    const luil::ui_popup popup { luil::make_menu_bar_popup(bar_in(*tree), forced, { .id = u8"menu" }, { 0.0f, 0.0f, 800.0f, 600.0f }) };
    REQUIRE(menu_config_of(popup).show_access_underline == true);
    luil::menu_config hidden { forced };
    hidden.show_access_underline = false;
    REQUIRE(luil::menu_element::width_for(hidden) == luil::menu_element::width_for(forced));
    // 막대 밖의 메뉴는 지금처럼 비어 있다 (`menu_keys`를 따른다).
    REQUIRE_FALSE(menu_config_of(luil::make_menu_popup(file_menu(), { .id = u8"context" })).show_access_underline.has_value());
}

TEST_CASE("A menu bar item inset shrinks only the painted background", "[ui][menu-bar][menu-bar-detail][raster]")
{
    for (const float scale : { 1.0f, 1.5f, 2.0f })
    {
        CAPTURE(scale);
        const auto paint = [scale](const float inset) {
            // 열린 항목이라 눌림 바탕이 선다.
            const auto tree { bar_tree(bar_config({ u8"file", true, false }, inset), scale) };
            const luil::ui_element* const item { tree->find({ luil::ui_element_kind::menu_bar_item, u8"file" }) };
            REQUIRE(item != nullptr);
            // 눌리는 자리와 접근성 bounds는 줄 전체다.
            REQUIRE(item->bounds().y == 0.0f);
            REQUIRE(item->bounds().height == Catch::Approx(luil::menu_bar_height * scale));
            luil::testing::raster_frame frame { static_cast<int>(300.0f * scale), static_cast<int>(std::ceil(luil::menu_bar_height * scale)),
                luil::color_palette_for(luil::color_theme::dark), scale
            };
            frame.draw(*tree, {});
            const int x { static_cast<int>(item->bounds().x + item->bounds().width / 2.0f) };
            const luil::ui_color outside { frame.pixel_at(static_cast<int>(290.0f * scale), static_cast<int>(item->bounds().height / 2.0f)) };
            std::vector<bool> filled {};
            for (int y = 0; y < static_cast<int>(item->bounds().height); ++y)
                filled.push_back(frame.pixel_at(x, y) != outside);
            return filled;
        };
        // 기본은 줄 끝까지 칠한다.
        const std::vector<bool> full { paint(0.0f) };
        REQUIRE(full[1]);
        REQUIRE(full[full.size() - 2u]);
        // 여백 4면 위아래 4픽셀(배율만큼)은 바탕이 없고 가운데는 칠해진다.
        const std::vector<bool> inset { paint(4.0f) };
        const int edge { static_cast<int>(std::floor(4.0f * scale)) };
        for (int y = 0; y < edge - 1; ++y)
        {
            REQUIRE_FALSE(inset[static_cast<std::size_t>(y)]);
            REQUIRE_FALSE(inset[inset.size() - 1u - static_cast<std::size_t>(y)]);
        }
        REQUIRE(inset[inset.size() / 2u]);
    }
}

TEST_CASE("item_top matches the arranged item including separators, descriptions and scrolling", "[ui][menu][menu-bar-detail]")
{
    for (const float scale : { 1.0f, 1.5f, 2.0f })
    {
        CAPTURE(scale);
        luil::menu_config config { file_menu() };
        const luil::ui_popup popup { luil::make_menu_popup(config, { .id = u8"menu", .width = 160.0f, .scale = scale }) };
        for (const std::u8string key : { u8"open", u8"recent", u8"export" })
            REQUIRE(*luil::menu_element::item_top(config, key) * scale == Catch::Approx(popup.tree->find({ luil::ui_element_kind::menu_item, key })->bounds().y));
        REQUIRE_FALSE(luil::menu_element::item_top(config, u8"none").has_value());
    }
    // 흘린 메뉴는 흘린 만큼 위다 (다듬은 값).
    luil::menu_config scrolled { file_menu() };
    scrolled.maximum_height = 40.0f;
    scrolled.scroll_offset = 1000.0f;
    const float maximum { luil::menu_element::maximum_scroll_for(scrolled) };
    REQUIRE(maximum > 0.0f);
    luil::menu_config plain { file_menu() };
    REQUIRE(*luil::menu_element::item_top(scrolled, u8"export") == Catch::Approx(*luil::menu_element::item_top(plain, u8"export") - maximum));
}

TEST_CASE("A submenu popup lines its first item up with the parent item and flips at the right edge", "[ui][menu][menu-bar-detail][popup]")
{
    for (const float scale : { 1.0f, 1.5f, 2.0f })
    {
        CAPTURE(scale);
        const luil::rect_f limit { 0.0f, 0.0f, 1000.0f * scale, 700.0f * scale };
        const auto parent_at = [&](const float x, const float y) {
            return luil::make_menu_popup(file_menu(), { .id = u8"file", .x = x, .y = y, .width = 160.0f, .scale = scale });
        };

        // 오른쪽에 들면 부모 오른쪽에 붙고, 첫 항목 위 끝이 부모 항목 위 끝이다 (구분선·설명 줄 뒤의 항목).
        const luil::ui_popup parent { parent_at(100.0f, 50.0f) };
        const luil::ui_popup child { luil::make_submenu_popup(parent, u8"recent", {}, { .id = u8"recent", .scale = scale }, limit) };
        REQUIRE(child.anchor == parent.id);
        REQUIRE(child.x == Catch::Approx(parent.width));
        const float parent_top { parent.tree->find({ luil::ui_element_kind::menu_item, u8"recent" })->bounds().y };
        const float child_top { child.tree->find({ luil::ui_element_kind::menu_item, u8"a" })->bounds().y };
        REQUIRE(child.y * scale + child_top == Catch::Approx(parent_top).margin(0.01));
        // 부모를 따라 채운 칸이다.
        const luil::menu_config& config { menu_config_of(child) };
        REQUIRE(config.depth == 1u);
        REQUIRE(config.parent_surface == u8"file");
        REQUIRE(config.anchor_key == u8"recent");
        REQUIRE(config.owner == u8"recent");
        REQUIRE(config.items.size() == 2u);

        // 화면 오른쪽 끝이면 왼쪽으로 뒤집힌다.
        const luil::ui_popup edge { parent_at(1000.0f - 170.0f, 50.0f) };
        const luil::ui_popup flipped { luil::make_submenu_popup(edge, u8"recent", {}, { .id = u8"recent", .scale = scale }, limit) };
        REQUIRE(flipped.x == Catch::Approx(-flipped.width));
        REQUIRE(flipped.y * scale + flipped.tree->find({ luil::ui_element_kind::menu_item, u8"a" })->bounds().y
            == Catch::Approx(edge.tree->find({ luil::ui_element_kind::menu_item, u8"recent" })->bounds().y).margin(0.01));

        // 화면 아래 끝이면 위로 밀려 limit 안에 선다.
        const luil::ui_popup low { parent_at(100.0f, 640.0f) };
        const luil::ui_popup pushed { luil::make_submenu_popup(low, u8"recent", {}, { .id = u8"recent", .scale = scale }, limit) };
        REQUIRE((low.y + pushed.y + pushed.height) * scale <= limit.height + 0.01f);

        // 긴 하위 메뉴는 `fit_to_limit`이면 limit 높이에 상한을 두고 안쪽이 흐른다.
        luil::menu_popup_config fit { .id = u8"export", .scale = scale };
        fit.fit_to_limit = true;
        const luil::ui_popup tall { luil::make_submenu_popup(parent, u8"export", {}, std::move(fit), { 0.0f, 0.0f, 1000.0f * scale, 400.0f * scale }) };
        REQUIRE(tall.height * scale <= 400.0f * scale + 0.01f);
        REQUIRE((parent.y + tall.y) * scale >= -0.01f);
        REQUIRE((parent.y + tall.y + tall.height) * scale <= 400.0f * scale + 0.01f);
        REQUIRE(static_cast<const luil::menu_element&>(*tall.tree->root()).maximum_scroll() > 0.0f);
    }
}

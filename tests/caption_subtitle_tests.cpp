#include "luil/ui/caption_element.h"
#include "luil/ui/caption_metrics.h"
#include "luil/ui/ui_tree.h"

#include <catch2/catch_test_macros.hpp>

#include <vector>

namespace {
    [[nodiscard]] luil::caption_app_button make_app_button(const char8_t* key)
    {
        return luil::caption_app_button {
            .key = key,
            .glyph = 0xEB51,
            .tooltip = key,
            .action = [](const luil::ui_action_context&) -> std::vector<luil::input_action> { return {}; },
        };
    }

    [[nodiscard]] const luil::ui_element& find(const luil::ui_tree& tree, const luil::ui_element_id& id)
    {
        const luil::ui_element* const element { tree.find(id) };
        REQUIRE(element != nullptr);
        return *element;
    }
}

TEST_CASE("Caption app buttons take their own width and leave the window buttons alone", "[caption][caption-subtitle]")
{
    for (const float scale : { 1.0f, 1.5f })
    {
        luil::caption_config config {};
        config.metrics.app_button_width = 30;
        config.app_buttons = { make_app_button(u8"search"), make_app_button(u8"settings") };
        const float width { 1000.0f * scale };
        const auto tree { luil::make_caption_tree(width, scale, config) };

        const luil::ui_element& minimize { find(tree, { luil::ui_element_kind::caption_minimize }) };
        const luil::ui_element& settings { find(tree, { luil::ui_element_kind::caption_app_button, u8"settings" }) };
        const luil::ui_element& search { find(tree, { luil::ui_element_kind::caption_app_button, u8"search" }) };
        // 창 버튼은 42 그대로다.
        REQUIRE(minimize.bounds().width == 42.0f * scale);
        REQUIRE(minimize.bounds().x == width - 3.0f * 42.0f * scale);
        REQUIRE(settings.bounds().width == 30.0f * scale);
        REQUIRE(settings.bounds().x == minimize.bounds().x - 30.0f * scale);
        REQUIRE(search.bounds().x == minimize.bounds().x - 60.0f * scale);
    }

    // 0이면 창 버튼 폭이다.
    luil::caption_config plain {};
    plain.app_buttons = { make_app_button(u8"settings") };
    const auto tree { luil::make_caption_tree(1000.0f, 1.0f, plain) };
    REQUIRE(find(tree, { luil::ui_element_kind::caption_app_button, u8"settings" }).bounds().width == 42.0f);
}

TEST_CASE("A caption reads its title and subtitle as one name", "[caption][caption-subtitle]")
{
    luil::caption_config config {};
    config.title = u8"luil demo";
    REQUIRE(luil::caption_element { config }.accessibility().name == u8"luil demo");
    config.subtitle = u8"notes.txt";
    REQUIRE(luil::caption_element { config }.accessibility().name == u8"luil demo notes.txt");
    // 구분을 글에 넣은 보조 글은 공백을 하나 더하지 않는다.
    config.subtitle = u8" — notes.txt";
    REQUIRE(luil::caption_element { config }.accessibility().name == u8"luil demo — notes.txt");
    REQUIRE(luil::caption_element { config }.accessibility().role == luil::access_role::title_bar);
}

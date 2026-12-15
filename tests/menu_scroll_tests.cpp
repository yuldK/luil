#include "luil/app/menu_popup.h"
#include "luil/theme/ui_theme.h"
#include "luil/ui/accessibility.h"
#include "luil/ui/app_message.h"
#include "luil/ui/menu_element.h"
#include "luil/ui/ui_interaction.h"
#include "luil/ui/ui_tree.h"

#include "raster_probe.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// 긴 메뉴: 높이 상한, 안쪽 흘리기, 강조 따라가기, 화면 안에 놓기 (docs/menu-scroll-design.md).
namespace {
    struct scroll_intent
    {
        float delta { 0.0f };
    };

    struct percent_intent
    {
        float percent { 0.0f };
    };

    struct select_intent
    {
        std::u8string key {};
    };

    // 항목 `count`개(i0, i1, ...)의 메뉴다. 상한이 있으면 흘리는 메시지도 함께 준다.
    [[nodiscard]] luil::menu_config make_config(const std::size_t count, const float maximum_height = 0.0f, const float offset = 0.0f)
    {
        luil::menu_config config {};
        config.owner = u8"long";
        for (std::size_t index = 0; index < count; ++index)
        {
            const std::u8string key { u8"i" + std::u8string { reinterpret_cast<const char8_t*>(std::to_string(index).c_str()) } };
            config.items.push_back({ .key = key, .label = key, .separator_above = index == 3u });
        }
        config.select = [](const std::u8string& key) { return luil::input_action { luil::app_message { select_intent { key } } }; };
        config.maximum_height = maximum_height;
        config.scroll_offset = offset;
        config.scroll = [](const float delta) { return luil::input_action { luil::app_message { scroll_intent { delta } } }; };
        config.scroll_to_percent = [](const float percent) { return luil::input_action { luil::app_message { percent_intent { percent } } }; };
        return config;
    }

    [[nodiscard]] std::shared_ptr<const luil::ui_tree> make_tree(luil::menu_config config, const float scale = 1.0f)
    {
        const float height { luil::menu_element::height_for(config) };
        return std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::make_unique<luil::menu_element>(std::move(config)), { 0.0f, 0.0f, 220.0f * scale, height * scale }, scale));
    }

    [[nodiscard]] const luil::menu_element& menu_of(const luil::ui_tree& tree)
    {
        return static_cast<const luil::menu_element&>(*tree.root());
    }

    [[nodiscard]] luil::ui_element_id item(const std::size_t index)
    {
        return { luil::ui_element_kind::menu_item, u8"i" + std::u8string { reinterpret_cast<const char8_t*>(std::to_string(index).c_str()) } };
    }

    class menu_policy final : public luil::interaction_policy
    {
    public:
        [[nodiscard]] std::optional<luil::menu_kinds> menu() const override
        {
            return luil::menu_kinds { luil::ui_element_kind::menu, luil::ui_element_kind::menu_item };
        }
    };

    [[nodiscard]] std::vector<luil::input_action> key(luil::interaction_controller& controller, const luil::key_code code, const int ms)
    {
        luil::key_pressed_event event { code };
        event.time = std::chrono::steady_clock::time_point {} + std::chrono::milliseconds { ms };
        return controller.process(event);
    }

    [[nodiscard]] std::optional<float> scrolled(const std::vector<luil::input_action>& actions)
    {
        for (const luil::input_action& action : actions)
            if (const auto* const message { std::get_if<luil::app_message>(&action) }; message != nullptr)
                if (const auto* const intent { message->get<scroll_intent>() }; intent != nullptr)
                    return intent->delta;
        return std::nullopt;
    }
} // namespace

TEST_CASE("A menu height limit caps height_for and leaves the content height", "[ui][menu][menu-scroll]")
{
    const float row { luil::menu_row_height() };
    const float content { 2.0f * luil::menu_padding + 100.0f * row + luil::menu_separator_height };

    // 상한이 없으면 지금과 같다.
    REQUIRE(luil::menu_element::height_for(make_config(100)) == Catch::Approx(content));
    REQUIRE(luil::menu_element::content_height_for(make_config(100)) == Catch::Approx(content));
    REQUIRE(luil::menu_element::maximum_scroll_for(make_config(100)) == 0.0f);

    REQUIRE(luil::menu_element::height_for(make_config(100, 200.0f)) == 200.0f);
    REQUIRE(luil::menu_element::content_height_for(make_config(100, 200.0f)) == Catch::Approx(content));
    REQUIRE(luil::menu_element::maximum_scroll_for(make_config(100, 200.0f)) == Catch::Approx(content - 200.0f));
    // 상한보다 짧은 메뉴는 제 높이다.
    REQUIRE(luil::menu_element::height_for(make_config(3, 200.0f)) == Catch::Approx(2.0f * luil::menu_padding + 3.0f * row));
    REQUIRE(luil::menu_element::maximum_scroll_for(make_config(3, 200.0f)) == 0.0f);
}

TEST_CASE("A menu that exactly fits its popup never overflows at a fractional scale", "[ui][menu][menu-scroll]")
{
    // popup은 `height_for × 배율`로 서고 메뉴는 그 높이를 배율로 나눠 넘침을 본다. 나눈 값이 float 오차로 한 끗 작아도
    // (배율 1.2에서 항목 둘의 높이 60) 넘치는 메뉴가 되어서는 안 된다.
    for (const float scale : { 1.1f, 1.2f, 1.25f, 1.5f, 1.75f, 2.25f })
    {
        for (std::size_t count = 1; count <= 40u; ++count)
        {
            CAPTURE(scale, count);
            const auto tree { make_tree(make_config(count), scale) };
            const luil::menu_element& menu { menu_of(*tree) };
            REQUIRE(menu.maximum_scroll() == 0.0f);
            REQUIRE_FALSE(menu.clip_children());
            REQUIRE(menu.scroll() == nullptr);
        }
    }

    // 한 픽셀이 넘게 모자라면 그만큼 흐른다.
    const float scale { 1.2f };
    luil::menu_config config { make_config(2) };
    const float content { luil::menu_element::content_height_for(config) };
    const auto tree { std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::make_unique<luil::menu_element>(std::move(config)), { 0.0f, 0.0f, 220.0f * scale, (content - 10.0f) * scale }, scale)) };
    REQUIRE(menu_of(*tree).maximum_scroll() == Catch::Approx(10.0f));
    REQUIRE(menu_of(*tree).clip_children());
}

TEST_CASE("An overflowing menu lays its items under the scroll offset and clips them", "[ui][menu][menu-scroll]")
{
    const float row { luil::menu_row_height() };
    for (const float scale : { 1.0f, 1.5f, 2.0f })
    {
        CAPTURE(scale);
        // 두 줄(구분선 뒤라 그만큼 더) 흘렸다. i4가 맨 위 여백 바로 아래에 선다.
        const float offset { 4.0f * row + luil::menu_separator_height };
        const auto tree { make_tree(make_config(100, 200.0f, offset), scale) };
        const luil::menu_element& menu { menu_of(*tree) };
        REQUIRE(menu.scroll_offset() == Catch::Approx(offset));
        REQUIRE(menu.clip_children());
        REQUIRE(tree->find(item(4))->bounds().y == Catch::Approx(luil::menu_padding * scale));
        REQUIRE(tree->find(item(3))->bounds().y < 0.0f);
        // 처음도 끝도 아니다.
        const luil::scroll_source* const source { menu.scroll() };
        REQUIRE(source != nullptr);
        REQUIRE(source->scale == scale);
        REQUIRE_FALSE(source->at_start);
        REQUIRE_FALSE(source->at_end);
        // 창 밖의 항목은 누를 수 없다. 자르는 메뉴는 제 자리 밖의 점을 자식에게 묻지 않는다 (`ui_element::hit_test`).
        //  - i2는 위로 다 흘러 나갔고, i3은 위 끝에 걸쳐 가운데가 창 밖이다. i20은 아래로 넘쳤다.
        for (const std::size_t index : { 2u, 3u, 20u })
        {
            CAPTURE(index);
            const luil::rect_f gone { tree->find(item(index))->bounds() };
            const float center { gone.y + gone.height / 2.0f };
            REQUIRE((center < 0.0f || center >= 200.0f * scale));
            REQUIRE(tree->hit_test(gone.x + gone.width / 2.0f, center) == nullptr);
        }
        // 창 안쪽 아래 끝의 점은 그 점을 품은 항목이 받는다. 그 항목이 창 아래로 걸쳐 있어도 창 끝부터는 받지 않는다.
        const float edge_x { 110.0f * scale };
        const float edge_y { 200.0f * scale - 1.0f };
        const luil::ui_element* const hit { tree->hit_test(edge_x, edge_y) };
        REQUIRE(hit != nullptr);
        REQUIRE(hit->id().kind == luil::ui_element_kind::menu_item);
        REQUIRE(hit->bounds().contains(edge_x, edge_y));
        REQUIRE(tree->hit_test(edge_x, 200.0f * scale) == nullptr);

        // 범위 밖 값은 끝으로 다듬는다. 마지막 항목의 아래 여백까지 창 안이다.
        const auto end { make_tree(make_config(100, 200.0f, 1.0e6f), scale) };
        REQUIRE(menu_of(*end).scroll_offset() == Catch::Approx(luil::menu_element::maximum_scroll_for(make_config(100, 200.0f))));
        REQUIRE(menu_of(*end).scroll()->at_end);
        const luil::rect_f last { end->find(item(99))->bounds() };
        REQUIRE(last.y + last.height == Catch::Approx((200.0f - luil::menu_padding) * scale).margin(0.01));
    }

    // 넘치지 않는 메뉴는 자르지도 흘리지도 않는다 (지금과 같다).
    const auto plain { make_tree(make_config(3, 200.0f, 30.0f)) };
    REQUIRE_FALSE(menu_of(*plain).clip_children());
    REQUIRE(menu_of(*plain).scroll() == nullptr);
    REQUIRE(menu_of(*plain).scroll_offset() == 0.0f);
    REQUIRE(plain->find(item(0))->bounds().y == luil::menu_padding);
}

TEST_CASE("Arrow keys bring the highlighted item of an overflowing menu into view", "[ui][menu][menu-scroll][interaction]")
{
    const float row { luil::menu_row_height() };
    menu_policy policy {};
    luil::interaction_controller controller { &policy };
    controller.set_tree(make_tree(make_config(100, 200.0f)));

    // 창(둘레 여백 안 192) 안의 항목으로 옮기는 동안은 흐르지 않는다.
    int ms { 0 };
    std::size_t index { 0 };
    for (; index < 100u; ++index)
    {
        const float bottom { luil::menu_padding + static_cast<float>(index + 1u) * row + (index >= 3u ? luil::menu_separator_height : 0.0f) };
        if (bottom > 200.0f - luil::menu_padding)
            break;
        REQUIRE(key(controller, luil::key_code::arrow_down, ms += 10).empty());
        REQUIRE(controller.snapshot().menu_highlight == item(index));
    }
    // 창 아래로 넘는 첫 항목이면 그 아래 끝을 창 끝에 맞추는 만큼 흐른다.
    const float bottom { luil::menu_padding + static_cast<float>(index + 1u) * row + luil::menu_separator_height };
    const std::optional<float> delta { scrolled(key(controller, luil::key_code::arrow_down, ms += 10)) };
    REQUIRE(controller.snapshot().menu_highlight == item(index));
    REQUIRE(delta.has_value());
    REQUIRE(*delta == Catch::Approx(bottom - (200.0f - luil::menu_padding)));

    // 강조가 없을 때 ↑는 마지막 항목이다. 처음에 선 메뉴는 끝까지 흐른다.
    luil::interaction_controller fresh { &policy };
    fresh.set_tree(make_tree(make_config(100, 200.0f), 2.0f));
    const std::optional<float> to_end { scrolled(key(fresh, luil::key_code::arrow_up, 0)) };
    REQUIRE(fresh.snapshot().menu_highlight == item(99));
    REQUIRE(to_end.has_value());
    REQUIRE(*to_end == Catch::Approx(luil::menu_element::maximum_scroll_for(make_config(100, 200.0f))).margin(0.01));

    // 끝까지 흘린 메뉴에서 강조 없는 ↓는 첫 항목이라 처음까지 거슬러 흐른다 (음수).
    luil::interaction_controller scrolled_down { &policy };
    scrolled_down.set_tree(make_tree(make_config(100, 200.0f, 1.0e6f), 2.0f));
    const std::optional<float> back { scrolled(key(scrolled_down, luil::key_code::arrow_down, 0)) };
    REQUIRE(scrolled_down.snapshot().menu_highlight == item(0));
    REQUIRE(back.has_value());
    REQUIRE(*back == Catch::Approx(-luil::menu_element::maximum_scroll_for(make_config(100, 200.0f))).margin(0.01));

    // 흐르지 않는 메뉴는 강조를 옮겨도 메시지가 없다.
    luil::interaction_controller short_menu { &policy };
    short_menu.set_tree(make_tree(make_config(3, 200.0f)));
    REQUIRE(key(short_menu, luil::key_code::arrow_up, 0).empty());
    REQUIRE(short_menu.snapshot().menu_highlight == item(2));
}

TEST_CASE("The wheel scrolls an overflowing menu without an app wheel table", "[ui][menu][menu-scroll][interaction]")
{
    luil::interaction_controller controller {};
    controller.set_tree(make_tree(make_config(100, 200.0f)));
    luil::mouse_wheel_event wheel { .x = 100.0f, .y = 100.0f, .delta = -120.0f };
    const std::optional<float> delta { scrolled(controller.process(wheel)) };
    REQUIRE(delta.has_value());
    REQUIRE(*delta == luil::input_wheel_scroll_step);

    // 넘치지 않는 메뉴는 휠을 받지 않는다.
    luil::interaction_controller plain {};
    plain.set_tree(make_tree(make_config(3, 200.0f)));
    REQUIRE_FALSE(scrolled(plain.process(wheel)).has_value());
}

TEST_CASE("A popup that fits to its limit stays inside it and off its anchor", "[ui][menu][menu-scroll][popup]")
{
    const float content { luil::menu_element::content_height_for(make_config(100)) };
    for (const float scale : { 1.0f, 1.5f, 2.0f })
    {
        CAPTURE(scale);
        const luil::rect_f limit { 0.0f, 0.0f, 800.0f * scale, 600.0f * scale };
        const auto popup_at = [&](const float field_y, const bool fit) {
            luil::menu_popup_config popup { .id = u8"menu", .width = 200.0f, .scale = scale };
            popup.below = luil::field_popup_anchor { .field = { 10.0f * scale, field_y * scale, 100.0f * scale, 24.0f * scale }, .limit = limit };
            popup.fit_to_limit = fit;
            return luil::make_menu_popup(make_config(100), std::move(popup));
        };

        // 앵커가 위에 있으면 아래 자리(44~600)에 꼭 맞게 선다.
        const luil::ui_popup top { popup_at(20.0f, true) };
        REQUIRE(top.y * scale >= 44.0f * scale - 0.01f);
        REQUIRE((top.y + top.height) * scale <= limit.height + 0.01f);
        REQUIRE(top.height < content);
        REQUIRE(menu_of(*top.tree).maximum_scroll() > 0.0f);

        // 앵커가 아래에 있으면 위로 뒤집혀 앵커 위 끝(500)을 넘지 않는다.
        const luil::ui_popup bottom { popup_at(500.0f, true) };
        REQUIRE(bottom.y >= 0.0f);
        REQUIRE((bottom.y + bottom.height) * scale <= 500.0f * scale + 0.01f);

        // 끄면 지금과 같다 — 제 높이 그대로 아래에 두어 host가 민다.
        const luil::ui_popup unfitted { popup_at(20.0f, false) };
        REQUIRE(unfitted.height == Catch::Approx(content));
        REQUIRE(menu_of(*unfitted.tree).maximum_scroll() == 0.0f);
    }

    // 다 드는 메뉴에는 상한을 두지 않는다.
    luil::menu_popup_config popup { .id = u8"menu", .width = 200.0f };
    popup.below = luil::field_popup_anchor { .field = { 10.0f, 20.0f, 100.0f, 24.0f }, .limit = { 0.0f, 0.0f, 800.0f, 600.0f } };
    popup.fit_to_limit = true;
    const luil::ui_popup fits { luil::make_menu_popup(make_config(5), std::move(popup)) };
    REQUIRE(fits.height == Catch::Approx(luil::menu_element::content_height_for(make_config(5))));
    REQUIRE(menu_of(*fits.tree).config().maximum_height == 0.0f);
}

TEST_CASE("An overflowing menu reports and takes its scroll position for assistive technology", "[ui][menu][menu-scroll][accessibility]")
{
    const float maximum { luil::menu_element::maximum_scroll_for(make_config(100, 200.0f)) };
    const auto tree { make_tree(make_config(100, 200.0f, maximum / 2.0f)) };
    const luil::access_info info { tree->root()->accessibility() };
    REQUIRE(info.role == luil::access_role::menu);
    REQUIRE(info.scroll.has_value());
    REQUIRE(info.scroll->vertical_percent == Catch::Approx(50.0f));
    REQUIRE(info.scroll->vertical_view_size == Catch::Approx(200.0f / luil::menu_element::content_height_for(make_config(100)) * 100.0f));

    luil::access_request request { .command = luil::access_command::set_scroll_percent };
    request.vertical_percent = 30.0f;
    const std::optional<std::vector<luil::input_action>> actions { tree->root()->access_actions(request) };
    REQUIRE(actions.has_value());
    REQUIRE(actions->size() == 1u);
    REQUIRE(std::get<luil::app_message>(actions->front()).get<percent_intent>()->percent == 30.0f);

    // 자리를 정할 길이 없으면 지금처럼 흘리지 않는 메뉴다.
    luil::menu_config plain { make_config(100, 200.0f) };
    plain.scroll_to_percent = nullptr;
    REQUIRE_FALSE(make_tree(std::move(plain))->root()->accessibility().scroll.has_value());
    // 넘치지 않으면 세로로 흘리지 않는 창이다.
    REQUIRE(make_tree(make_config(3, 200.0f))->root()->accessibility().scroll->vertical_percent < 0.0f);
}

TEST_CASE("An overflowing menu draws a thin position bar and clips separators", "[ui][menu][menu-scroll][raster]")
{
    for (const float scale : { 1.0f, 2.0f })
    {
        CAPTURE(scale);
        const auto tree { make_tree(make_config(100, 200.0f), scale) };
        luil::testing::raster_frame frame { static_cast<int>(220.0f * scale), static_cast<int>(200.0f * scale), luil::color_palette_for(luil::color_theme::dark), scale };
        frame.draw(*tree, {});
        // 막대는 오른쪽 둘레 여백 안, 맨 위(처음)에 선다. 그 아래 끝 너머 같은 열은 바탕이다.
        const int x { static_cast<int>(220.0f * scale - 2.5f * scale) };
        const luil::ui_color background { frame.pixel_at(x, static_cast<int>(199.0f * scale) - 2) };
        REQUIRE(frame.pixel_at(x, static_cast<int>(10.0f * scale)) != background);

        // 막대가 없는 메뉴의 같은 자리는 바탕이다.
        const auto plain { make_tree(make_config(5), scale) };
        luil::testing::raster_frame plain_frame { static_cast<int>(220.0f * scale), static_cast<int>(luil::menu_element::height_for(make_config(5)) * scale),
            luil::color_palette_for(luil::color_theme::dark), scale
        };
        plain_frame.draw(*plain, {});
        REQUIRE(plain_frame.pixel_at(x, static_cast<int>(10.0f * scale)) == plain_frame.pixel_at(x, static_cast<int>(30.0f * scale)));

        // 구분선은 자식이 아니라 메뉴가 긋는 선이라 메뉴가 따로 자른다. 메뉴를 그림 영역의 위 끝에서 띄워 세워 메뉴 밖을 본다.
        //  - 둘레 선은 끈다. 선이 메뉴 끝에서 반 굵기만큼 밖으로 번져, 켜 두면 메뉴 밖에 닿는 것이 구분선만이 아니다.
        const float top { 40.0f * scale };
        const int column { static_cast<int>(110.0f * scale) };
        const auto shifted = [&](const float offset) {
            luil::menu_config config { make_config(100, 200.0f, offset) };
            config.border = false;
            return std::make_shared<const luil::ui_tree>(
                luil::make_arranged_tree(std::make_unique<luil::menu_element>(std::move(config)), { 0.0f, top, 220.0f * scale, 200.0f * scale }, scale));
        };
        // `from` 줄의 바탕과 다른 픽셀 줄의 수다 (`from` 이상 `to` 미만).
        const auto painted_rows = [&](const luil::ui_tree& shown, const int from, const int to) {
            luil::testing::raster_frame shifted_frame { static_cast<int>(220.0f * scale), static_cast<int>(top + 200.0f * scale),
                luil::color_palette_for(luil::color_theme::dark), scale
            };
            shifted_frame.draw(shown, {});
            int rows { 0 };
            for (int y = from; y < to; ++y)
                if (shifted_frame.pixel_at(column, y) != shifted_frame.pixel_at(column, from))
                    ++rows;
            return rows;
        };
        // 창 안에 선 구분선은 제 줄(i3 위의 여백)에서 제 굵기로 보인다 — 이 보기가 선을 볼 수 있다.
        const float gap { luil::menu_separator_height * scale };
        const auto inside { shifted(0.0f) };
        const float inside_top { inside->find(item(3))->bounds().y };
        REQUIRE(inside_top - gap >= top);
        REQUIRE(painted_rows(*inside, static_cast<int>(std::round(inside_top - gap)), static_cast<int>(std::round(inside_top)))
            == static_cast<int>(std::max(1.0f, std::round(scale))));
        // i3의 위 끝이 창의 위 끝에 오게 흘리면 구분선 줄은 통째로 메뉴 위다. 선은 메뉴 밖에 그려지지 않는다.
        const auto outside { shifted(luil::menu_padding + 3.0f * luil::menu_row_height() + luil::menu_separator_height) };
        REQUIRE(menu_of(*outside).maximum_scroll() > 0.0f);
        REQUIRE(outside->find(item(3))->bounds().y == Catch::Approx(top));
        REQUIRE(painted_rows(*outside, 0, static_cast<int>(top)) == 0);
    }
}

TEST_CASE("Menu keyboard support does not swallow ordinary wheel scrolling", "[ui][menu][menu-scroll][wheel]")
{
    menu_policy policy {};
    luil::interaction_controller controller { &policy };
    controller.set_tree(make_tree(make_config(100, 200.0f)));
    const luil::mouse_wheel_event wheel { .x = 100.0f, .y = 100.0f, .delta = -120.0f };
    CHECK(scrolled(controller.process(wheel)).has_value());

    class consuming_policy final : public luil::interaction_policy
    {
    public:
        [[nodiscard]] std::vector<luil::input_action> on_wheel(const luil::ui_tree&, const luil::mouse_wheel_event&, float) override
        {
            return {};
        }
    };

    consuming_policy consuming {};
    luil::interaction_controller custom { &consuming };
    custom.set_tree(make_tree(make_config(100, 200.0f)));
    CHECK(custom.process(wheel).empty());
}

TEST_CASE("Enter does not dispatch a scrolled out command", "[ui][menu][menu-scroll][keyboard]")
{
    menu_policy policy {};
    luil::interaction_controller controller { &policy };
    controller.set_tree(make_tree(make_config(100, 200.0f)));
    static_cast<void>(key(controller, luil::key_code::arrow_down, 10));
    REQUIRE(controller.snapshot().menu_highlight == item(0));
    const auto tree { make_tree(make_config(100, 200.0f, 300.0f)) };
    controller.set_tree(tree);
    const auto bounds { tree->find(item(0))->bounds() };
    CAPTURE(bounds.y, bounds.height);
    REQUIRE(bounds.y + bounds.height <= 0.0f);
    const auto reveal { key(controller, luil::key_code::enter, 30) };
    REQUIRE(reveal.size() == 1u);
    REQUIRE(scrolled(reveal).has_value());
    CHECK(*scrolled(reveal) == Catch::Approx(-300.0f));
    controller.set_tree(make_tree(make_config(100, 200.0f)));
    const auto selected { key(controller, luil::key_code::enter, 50) };
    REQUIRE(selected.size() == 1u);
    const auto* const message { std::get_if<luil::app_message>(&selected.front()) };
    REQUIRE(message != nullptr);
    REQUIRE(message->get<select_intent>() != nullptr);
    CHECK(message->get<select_intent>()->key == u8"i0");
}

TEST_CASE("Default and submenu commands must be revealed before activation", "[ui][menu][menu-scroll][keyboard]")
{
    menu_policy policy {};
    luil::interaction_controller controller { &policy };
    auto config { make_config(100, 200.0f, 300.0f) };
    config.default_key = u8"i0";
    SECTION("A default command is outside the viewport")
    {
        controller.set_tree(make_tree(config));
        const auto actions { key(controller, luil::key_code::enter, 10) };
        REQUIRE(actions.size() == 1u);
        CHECK(scrolled(actions).has_value());
    }
    SECTION("A submenu anchor is outside the viewport")
    {
        config.items.front().children.push_back({ .key = u8"child", .label = u8"Child" });
        config.open_submenu = config.select;
        controller.set_tree(make_tree(config));
        static_cast<void>(key(controller, luil::key_code::arrow_down, 10));
        REQUIRE(controller.snapshot().menu_highlight == item(0));
        for (const auto code : { luil::key_code::arrow_right, luil::key_code::enter })
        {
            const auto actions { key(controller, code, 20) };
            REQUIRE(actions.size() == 1u);
            CHECK(scrolled(actions).has_value());
        }
    }
    SECTION("Without a scroll action the invisible command remains unavailable")
    {
        config.scroll = {};
        controller.set_tree(make_tree(config));
        CHECK(key(controller, luil::key_code::enter, 10).empty());
    }
}

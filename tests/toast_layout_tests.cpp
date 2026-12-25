#include "luil/ui/toast_element.h"
#include "desktop_controls.h"

#include "luil/ui/font_scale.h"
#include "luil/ui/stack_element.h"
#include "luil/ui/text_block.h"
#include "luil/ui/ui_element.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
    // 글 한 바이트가 글자 크기의 절반 폭이다 (12px에서 6).
    const luil::text_measurer half_width { [](const std::u8string_view text, const float pixel_size) { return static_cast<float>(text.size()) * pixel_size * 0.5f; } };

    [[nodiscard]] luil::toast_config make_toast(std::u8string id, std::u8string text = u8"saved")
    {
        luil::toast_config config {};
        config.id = std::move(id);
        config.text = std::move(text);
        return config;
    }

    [[nodiscard]] luil::toast_config with_action(luil::toast_config config)
    {
        config.action_label = u8"Undo";
        config.action = [](const luil::ui_action_context&) -> std::vector<luil::input_action> { return {}; };
        return config;
    }

    // 8바이트 낱말 열두 개다 — 폭 276에 46바이트씩 들어가 세 줄이 된다.
    const std::u8string long_text { u8"abcdefg abcdefg abcdefg abcdefg abcdefg abcdefg abcdefg abcdefg abcdefg abcdefg abcdefg abcdefg" };
}

TEST_CASE("A toast stack can sit at the top or bottom center of its slot", "[ui][toast][toast-layout]")
{
    for (const float scale : { 1.0f, 1.5f })
    {
        luil::toast_stack_element bottom { { .corner = luil::toast_corner::bottom_center }, { make_toast(u8"a"), make_toast(u8"b"), make_toast(u8"c"), make_toast(u8"d") } };
        bottom.arrange({ .slot = { 10.0f, 20.0f, 800.0f * scale, 600.0f * scale }, .scale = scale, .metrics = &luil_test::desktop_metrics() });
        // 최대 개수 규약은 같다.
        REQUIRE(bottom.children().size() == 3);
        const luil::rect_f first { bottom.children()[0]->bounds() };
        const luil::rect_f second { bottom.children()[1]->bounds() };
        REQUIRE(first.x == 10.0f + (800.0f - 320.0f) * scale / 2.0f);
        REQUIRE(first.width == 320.0f * scale);
        // 첫 장이 아래 가장자리에서 margin만큼, 다음 장이 그 위로 간격만큼이다.
        REQUIRE(first.y == 20.0f + (600.0f - 16.0f - 40.0f) * scale);
        REQUIRE(second.y == first.y - 48.0f * scale);
        REQUIRE(second.x == first.x);

        luil::toast_stack_element top { { .corner = luil::toast_corner::top_center, .margin = 4.0f }, { make_toast(u8"a"), make_toast(u8"b") } };
        top.arrange({ .slot = { 10.0f, 20.0f, 800.0f * scale, 600.0f * scale }, .scale = scale, .metrics = &luil_test::desktop_metrics() });
        REQUIRE(top.children()[0]->bounds().y == 20.0f + 4.0f * scale);
        REQUIRE(top.children()[1]->bounds().y == 20.0f + (4.0f + 48.0f) * scale);
        // 가운데 모서리의 margin은 위·아래에만 쓴다.
        REQUIRE(top.children()[0]->bounds().x == first.x);
    }
}

TEST_CASE("A toast action button takes its configured width", "[ui][toast][toast-layout]")
{
    luil::toast_element standard { with_action(make_toast(u8"standard")) };
    standard.arrange({ .slot = { 0.0f, 0.0f, 320.0f, 40.0f }, .scale = 1.0f, .metrics = &luil_test::desktop_metrics() });
    REQUIRE(standard.children()[0]->bounds().width == 64.0f);
    REQUIRE(standard.children()[0]->bounds().x == 320.0f - 8.0f - 64.0f);

    luil::toast_config wide_config { with_action(make_toast(u8"wide")) };
    wide_config.action_width = 100.0f;
    luil::toast_element wide { std::move(wide_config) };
    wide.arrange({ .slot = { 0.0f, 0.0f, 480.0f, 60.0f }, .scale = 1.5f, .metrics = &luil_test::desktop_metrics() });
    REQUIRE(wide.children()[0]->bounds().width == 150.0f);
    REQUIRE(wide.children()[0]->bounds().x == 480.0f - 12.0f - 150.0f);

    // 음수·NaN은 기본이다.
    luil::toast_config odd { with_action(make_toast(u8"odd")) };
    odd.action_width = -5.0f;
    luil::toast_element fallback { std::move(odd) };
    fallback.arrange({ .slot = { 0.0f, 0.0f, 320.0f, 40.0f }, .scale = 1.0f, .metrics = &luil_test::desktop_metrics() });
    REQUIRE(fallback.children()[0]->bounds().width == 64.0f);

    // 라벨 폭에 맞춘 값: "Undo changes"(72) + 여백 24. 짧은 라벨은 64 밑으로 가지 않는다.
    const luil::measure_context context { .scale = 1.0f, .measurer = &half_width, .metrics = &luil_test::desktop_metrics() };
    REQUIRE(luil::toast_element::action_width_for(context, u8"Undo changes") == 96.0f);
    REQUIRE(luil::toast_element::action_width_for(context, u8"OK") == 64.0f);
}

TEST_CASE("A toast close button grows only in height with the system text size", "[ui][toast][toast-layout][font-scale]")
{
    struct system_font_reset
    {
        ~system_font_reset()
        {
            static_cast<void>(luil::set_system_font_sizes({}));
        }
    } const reset {};
    std::vector<float> sizes {};
    for (int size { 0 }; size <= 64; ++size)
        sizes.push_back(static_cast<float>(size) * 2.0f);
    REQUIRE(luil::set_system_font_sizes(std::move(sizes)));

    luil::ui_metrics touch { luil_test::desktop_metrics() };
    touch.controls = luil::touch_control_sizes(44.0f);
    luil::ui_metrics dense { luil_test::desktop_metrics() };
    dense.controls.row_height = 18.0f;
    struct expected
    {
        const luil::ui_metrics* metrics { nullptr };
        float width { 0.0f };
        float height { 0.0f };
    };
    // 빽빽한 스타일의 폭은 하한 24에 멈춘다.
    for (const expected& item : { expected { &luil_test::desktop_metrics(), 24.0f, 48.0f }, expected { &touch, 44.0f, 88.0f }, expected { &dense, luil::toast_close_size, 36.0f } })
        for (const float scale : { 1.0f, 2.0f })
        {
            CAPTURE(item.width, scale);
            luil::toast_config config { with_action(make_toast(u8"large", u8"status")) };
            config.dismiss = [](const luil::ui_action_context&) -> std::vector<luil::input_action> { return {}; };
            const luil::measure_context context { .scale = scale, .measurer = &half_width, .metrics = item.metrics };
            const float toast_height { luil::toast_element::height_for(config, context, 320.0f) };
            CHECK(toast_height == item.height + 8.0f);

            luil::toast_element toast { config };
            toast.arrange({ .slot = { 0.0f, 0.0f, 320.0f * scale, toast_height * scale }, .scale = scale, .measurer = &half_width, .metrics = item.metrics });
            const luil::rect_f action { toast.children()[0]->bounds() };
            const luil::rect_f close { toast.children()[1]->bounds() };
            CHECK(close.width == item.width * scale);
            CHECK(close.height == item.height * scale);
            CHECK(close.x + close.width == (320.0f - 8.0f) * scale);
            CHECK(action.x + action.width == close.x - 4.0f * scale);
            CHECK(action.height == item.height * scale);

            // 양옆 부품이 차지하는 폭이다: 앞 34, 동작 64, 틈 4, 닫기, 글과의 사이 16.
            const float reserved { 34.0f + 64.0f + 4.0f + item.width + 16.0f };
            // 여섯 바이트의 글은 글자 크기 24에서 72다.
            CHECK(toast.preferred_size(context, std::numeric_limits<float>::infinity())->width == 72.0f + reserved);
            // 여러 줄 글도 같은 폭에서 접는다.
            config.text = long_text;
            config.max_lines = 20;
            const luil::text_block_style style { .font = { .size = item.metrics->body_font_size, .weight = item.metrics->font_weights.body_text }, .wrap = true, .max_lines = 20 };
            const auto block { luil::measure_text_block(context, config.text, style, 320.0f - reserved) };
            CHECK(luil::toast_element::height_for(config, context, 320.0f) == std::ceil(block.height) + 20.0f);
        }
}

TEST_CASE("A toast with more lines grows with its wrapped text", "[ui][toast][toast-layout]")
{
    const luil::measure_context context { .scale = 1.0f, .measurer = &half_width, .metrics = &luil_test::desktop_metrics() };
    luil::toast_config config { make_toast(u8"long", long_text) };
    // 기본 한 줄은 지금처럼 40이다.
    REQUIRE(luil::toast_element::height_for(config, context, 320.0f) == luil::toast_height);

    config.max_lines = 2;
    const float two { luil::toast_element::height_for(config, context, 320.0f) };
    config.max_lines = 3;
    const float three { luil::toast_element::height_for(config, context, 320.0f) };
    config.max_lines = 8;
    // 세 줄이면 다 들어가 더 늘지 않는다.
    REQUIRE(luil::toast_element::height_for(config, context, 320.0f) == three);
    REQUIRE(two > luil::toast_height);
    REQUIRE(three > two);
    // 줄 높이의 배수에 위아래 여백 10씩이다.
    const float line { luil::text_block_line_height({ .font = { .size = 12.0f } }) };
    REQUIRE(two == std::ceil(2.0f * line) + 20.0f);
    REQUIRE(three == std::ceil(3.0f * line) + 20.0f);

    // 짧은 글은 줄을 늘려도 40이다.
    luil::toast_config short_config { make_toast(u8"short") };
    short_config.max_lines = 3;
    REQUIRE(luil::toast_element::height_for(short_config, context, 320.0f) == luil::toast_height);

    // 동작 단추 폭만큼 글 폭이 줄어 줄이 늘 수 있다.
    luil::toast_config narrow { with_action(make_toast(u8"narrow", long_text)) };
    narrow.max_lines = 8;
    narrow.action_width = 120.0f;
    REQUIRE(luil::toast_element::height_for(narrow, context, 320.0f) > three);
}

TEST_CASE("A toast stack lays out taller toasts and centers their action buttons", "[ui][toast][toast-layout]")
{
    const luil::measure_context context { .scale = 1.0f, .measurer = &half_width, .metrics = &luil_test::desktop_metrics() };
    luil::toast_config tall { with_action(make_toast(u8"tall", long_text)) };
    tall.max_lines = 2;
    const float tall_height { luil::toast_element::height_for(tall, context, 320.0f) };
    REQUIRE(tall_height > luil::toast_height);

    for (const float scale : { 1.0f, 2.0f })
    {
        luil::toast_stack_element stack { {}, { tall, make_toast(u8"short") } };
        stack.arrange({ .slot = { 0.0f, 0.0f, 800.0f * scale, 600.0f * scale }, .scale = scale, .measurer = &half_width, .metrics = &luil_test::desktop_metrics() });
        const luil::rect_f first { stack.children()[0]->bounds() };
        const luil::rect_f second { stack.children()[1]->bounds() };
        REQUIRE(first.height == tall_height * scale);
        REQUIRE(first.y == (600.0f - 16.0f) * scale - first.height);
        // 다음 장은 높은 장의 위로 간격 8만큼이다.
        REQUIRE(second.height == 40.0f * scale);
        REQUIRE(second.y == first.y - 8.0f * scale - second.height);

        const luil::rect_f button { stack.children()[0]->children()[0]->bounds() };
        REQUIRE(button.y + button.height / 2.0f == first.y + first.height / 2.0f);
    }
}

TEST_CASE("A toast measured without a width fits its text and controls", "[ui][toast][toast-layout]")
{
    const float unlimited { std::numeric_limits<float>::infinity() };
    for (const float scale : { 1.0f, 1.5f, 2.0f })
    {
        const luil::measure_context context { .scale = scale, .measurer = &half_width, .metrics = &luil_test::desktop_metrics() };
        const luil::toast_element toast { make_toast(u8"status") };
        const luil::toast_element action { with_action(make_toast(u8"action")) };
        // 본문 30에 앞 여백·글리프·간격 34, 뒤 여백 10 또는 단추와 간격 80이다.
        REQUIRE(toast.preferred_size(context, unlimited) == luil::size_f { 74.0f, luil::toast_height });
        REQUIRE(action.preferred_size(context, unlimited) == luil::size_f { 144.0f, luil::toast_height });
    }
}

TEST_CASE("A shrinking row measures and arranges a wrapped toast at its new height", "[ui][toast][toast-layout][stack]")
{
    luil::toast_config config { make_toast(u8"message", long_text) };
    config.max_lines = 3;
    for (const float scale : { 1.0f, 1.5f, 2.0f })
    {
        const luil::measure_context context { .scale = scale, .measurer = &half_width, .metrics = &luil_test::desktop_metrics() };
        const float height { luil::toast_element::height_for(config, context, 320.0f) };
        REQUIRE(height > luil::toast_height);
        const luil::stack_config options { .direction = luil::stack_direction::row, .cross_alignment = luil::stack_alignment::center };
        luil::stack_element row { { luil::ui_element_kind::root }, options };
        row.add(std::make_unique<luil::toast_element>(config), luil::stack_item { .fit = true, .shrink = true });
        row.add(std::make_unique<luil::toast_element>(make_toast(u8"tail")), 48.0f);
        // 부모가 물은 높이와 실제 배치가 같아야 다음 줄을 덮지 않는다.
        const auto wanted { row.preferred_size(context, 368.0f) };
        REQUIRE(wanted.has_value());
        REQUIRE(wanted->width == Catch::Approx(368.0f));
        REQUIRE(wanted->height == height);

        row.arrange({ .slot = { 0.0f, 0.0f, 368.0f * scale, 128.0f * scale }, .scale = scale, .measurer = &half_width, .metrics = &luil_test::desktop_metrics() });
        const auto first { row.children()[0]->bounds() };
        REQUIRE(first.width == Catch::Approx(320.0f * scale));
        REQUIRE(first.height == height * scale);
        REQUIRE(first.y == (128.0f - height) * scale / 2.0f);
        REQUIRE(row.children()[1]->bounds().x == first.width);
    }
}

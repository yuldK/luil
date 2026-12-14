#include "luil/ui/ui_element.h"
#include "luil/ui/ui_interaction.h"
#include "luil/ui/ui_tree.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// 요소 하나 안의 칸(`ui_element::set_regions`·`region_at`)이다. 칸마다 자식 요소를 짓는 방식과 hover·tooltip이 같아야 한다.
namespace {
    constexpr luil::ui_element_kind kind_grid { luil::application_element_kind(0) };
    constexpr luil::ui_element_kind kind_cell { luil::application_element_kind(1) };
    constexpr luil::ui_element_kind kind_root { luil::application_element_kind(2) };

    // 40열 × 25행, 칸 하나가 10 × 8(논리)인 격자다 — 칸 1,000개.
    constexpr int columns { 40 };
    constexpr int rows { 25 };
    constexpr float cell_width { 10.0f };
    constexpr float cell_height { 8.0f };

    [[nodiscard]] std::u8string cell_key(const int row, const int column)
    {
        const std::string text { std::to_string(row) + "," + std::to_string(column) };
        return std::u8string { text.begin(), text.end() };
    }

    [[nodiscard]] std::u8string cell_tooltip(const int row, const int column)
    {
        // 맨 왼쪽 열은 설명이 없다 — 설명 없는 칸이 섞인 격자다.
        return column == 0 ? std::u8string {} : u8"cell " + cell_key(row, column);
    }

    class plain final : public luil::ui_element
    {
    public:
        using ui_element::ui_element;

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }
    };

    // 칸을 답하는 격자 요소 하나다.
    class region_grid final : public luil::ui_element
    {
    public:
        region_grid()
            : ui_element { luil::ui_element_id { kind_grid, u8"grid" } }
        {
            set_regions(true);
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
            scale_ = context.scale > 0.0f ? context.scale : 1.0f;
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }

        [[nodiscard]] std::optional<luil::ui_region> region_at(const float x, const float y) const override
        {
            const luil::rect_f box { bounds() };
            const int column { static_cast<int>(std::floor((x - box.x) / (cell_width * scale_))) };
            const int row { static_cast<int>(std::floor((y - box.y) / (cell_height * scale_))) };
            if (column < 0 || column >= columns || row < 0 || row >= rows)
                return std::nullopt;
            return luil::ui_region { .key = cell_key(row, column),
                .bounds = { box.x + static_cast<float>(column) * cell_width * scale_, box.y + static_cast<float>(row) * cell_height * scale_, cell_width * scale_, cell_height * scale_ },
                .tooltip = cell_tooltip(row, column)
            };
        }

    private:
        float scale_ { 1.0f };
    };

    // 칸마다 자식 요소를 짓는 지금의 방식이다. 설명 없는 칸은 hover만 받도록 커서를 둔다.
    class child_grid final : public luil::ui_element
    {
    public:
        child_grid()
            : ui_element { luil::ui_element_id { kind_grid, u8"grid" } }
        {
            for (int row = 0; row < rows; ++row)
                for (int column = 0; column < columns; ++column)
                {
                    auto cell { std::make_unique<plain>(luil::ui_element_id { kind_cell, cell_key(row, column) }) };
                    if (const std::u8string tooltip { cell_tooltip(row, column) }; tooltip.empty() == false)
                        cell->set_tooltip(tooltip);
                    else
                        cell->set_cursor(luil::ui_cursor::arrow);
                    add_child(std::move(cell));
                }
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
            const float scale { context.scale > 0.0f ? context.scale : 1.0f };
            for (int row = 0; row < rows; ++row)
                for (int column = 0; column < columns; ++column)
                    children()[static_cast<std::size_t>(row * columns + column)]->arrange(context.for_child({ context.slot.x + static_cast<float>(column) * cell_width * scale,
                        context.slot.y + static_cast<float>(row) * cell_height * scale, cell_width * scale, cell_height * scale
                    }));
        }

        void draw(luil::draw_context& context, const luil::interaction_snapshot& interaction) const override
        {
            draw_children(context, interaction);
        }
    };

    // 격자를 (20, 10)에 두는 바탕이다. 격자 밖 자리는 아무것도 아니다.
    class root_group final : public luil::ui_element
    {
    public:
        explicit root_group(std::unique_ptr<luil::ui_element> grid)
            : ui_element { luil::ui_element_id { kind_root, u8"root" } }
        {
            add_child(std::move(grid));
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
            const float scale { context.scale > 0.0f ? context.scale : 1.0f };
            children().front()->arrange(context.for_child({ 20.0f * scale, 10.0f * scale, columns * cell_width * scale, rows * cell_height * scale }));
        }

        void draw(luil::draw_context& context, const luil::interaction_snapshot& interaction) const override
        {
            draw_children(context, interaction);
        }
    };

    [[nodiscard]] std::shared_ptr<const luil::ui_tree> make_tree(std::unique_ptr<luil::ui_element> grid, const float scale)
    {
        return std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::make_unique<root_group>(std::move(grid)), { 0.0f, 0.0f, 500.0f * scale, 300.0f * scale }, scale));
    }

    [[nodiscard]] std::chrono::steady_clock::time_point at(const int milliseconds)
    {
        return std::chrono::steady_clock::time_point {} + std::chrono::milliseconds { milliseconds };
    }

    // 한 걸음 뒤에 보이는 것이다. 칸 키는 격자 방식이면 `hovered_region`, 자식 방식이면 hover된 자식의 키다.
    struct seen
    {
        std::optional<std::u8string> cell {};
        std::optional<std::u8string> tooltip {};
        std::optional<std::chrono::steady_clock::time_point> hover_started_at {};
        std::optional<luil::point_f> hover_point {};
        std::optional<std::chrono::steady_clock::time_point> next_update {};

        [[nodiscard]] bool operator==(const seen&) const = default;
    };

    [[nodiscard]] seen look(const luil::ui_tree& tree, const luil::interaction_snapshot& snapshot, const int now)
    {
        seen result {};
        if (snapshot.hovered_region.has_value())
            result.cell = snapshot.hovered_region->key;
        else if (snapshot.hovered.kind == kind_cell)
            result.cell = snapshot.hovered.owner;
        if (const luil::ui_element* const target { tree.tooltip_target(snapshot) }; target != nullptr)
            result.tooltip = snapshot.hovered_region.has_value() ? snapshot.hovered_region->tooltip : target->tooltip();
        result.hover_started_at = snapshot.hover_started_at;
        result.hover_point = snapshot.hover_point;
        result.next_update = tree.next_update({ at(now) }, snapshot);
        return result;
    }

    struct step
    {
        float x { 0.0f };
        float y { 0.0f };
        int time { 0 };
    };
}

TEST_CASE("A region element shows per-cell hover and tooltips like one child per cell", "[ui][region-hover]")
{
    // 같은 칸 안의 이동, 옆 칸, 설명 없는 칸(맨 왼쪽 열), 지연 뒤의 머무름, 격자 밖, 다시 안.
    const std::vector<step> steps {
        { 45.0f, 14.0f, 0 },
        { 48.0f, 15.0f, 100 },
        { 52.0f, 15.0f, 200 },
        { 52.0f, 16.0f, 1500 },
        { 22.0f, 30.0f, 1600 },
        { 395.0f, 205.0f, 1700 },
        { 450.0f, 250.0f, 1800 },
        { 101.0f, 99.0f, 1900 },
        { 101.0f, 100.0f, 3000 },
    };
    for (const float scale : { 1.0f, 2.0f })
    {
        const std::shared_ptr<const luil::ui_tree> regions { make_tree(std::make_unique<region_grid>(), scale) };
        const std::shared_ptr<const luil::ui_tree> children { make_tree(std::make_unique<child_grid>(), scale) };
        REQUIRE(children->root()->children().front()->children().size() == 1000u);
        luil::interaction_controller by_region {};
        by_region.set_tree(regions);
        luil::interaction_controller by_child {};
        by_child.set_tree(children);
        for (const step& value : steps)
        {
            const luil::pointer_moved_event moved { .x = value.x * scale, .y = value.y * scale, .time = at(value.time) };
            static_cast<void>(by_region.process(moved));
            static_cast<void>(by_child.process(moved));
            const seen region { look(*regions, by_region.snapshot(), value.time) };
            const seen child { look(*children, by_child.snapshot(), value.time) };
            REQUIRE(region == child);
        }
    }

    // 칸이 바뀌면 hover가 새로 시작하고 tooltip은 칸의 글이다.
    const std::shared_ptr<const luil::ui_tree> tree { make_tree(std::make_unique<region_grid>(), 1.0f) };
    luil::interaction_controller controller {};
    controller.set_tree(tree);
    static_cast<void>(controller.process(luil::pointer_moved_event { .x = 45.0f, .y = 14.0f, .time = at(0) }));
    REQUIRE(controller.snapshot().hovered == luil::ui_element_id { kind_grid, u8"grid" });
    REQUIRE(controller.snapshot().hovered_region.has_value());
    REQUIRE(controller.snapshot().hovered_region->key == u8"0,2");
    REQUIRE(controller.snapshot().hovered_region->tooltip == u8"cell 0,2");
    REQUIRE(controller.snapshot().hovered_region->bounds == luil::rect_f { 40.0f, 10.0f, 10.0f, 8.0f });
    static_cast<void>(controller.process(luil::pointer_moved_event { .x = 55.0f, .y = 14.0f, .time = at(900) }));
    REQUIRE(controller.snapshot().hovered_region->key == u8"0,3");
    REQUIRE(controller.snapshot().hover_started_at == at(900));
    REQUIRE(tree->next_update({ at(900) }, controller.snapshot()) == at(900) + luil::tooltip_delay);

    // 격자를 떠나면 칸도 비운다.
    static_cast<void>(controller.process(luil::pointer_moved_event { .x = 480.0f, .y = 280.0f, .time = at(1000) }));
    REQUIRE(controller.snapshot().hovered_region.has_value() == false);
}

TEST_CASE("Elements that do not answer regions keep their hover as before", "[ui][region-hover]")
{
    // 칸을 켜지 않은 격자는 region_at이 있어도 묻지 않는다.
    class silent_grid final : public luil::ui_element
    {
    public:
        silent_grid()
            : ui_element { luil::ui_element_id { kind_grid, u8"grid" } }
        {
            set_tooltip(u8"whole grid");
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }

        [[nodiscard]] std::optional<luil::ui_region> region_at(float, float) const override
        {
            return luil::ui_region { .key = u8"never" };
        }
    };
    const std::shared_ptr<const luil::ui_tree> tree { make_tree(std::make_unique<silent_grid>(), 1.0f) };
    luil::interaction_controller controller {};
    controller.set_tree(tree);
    static_cast<void>(controller.process(luil::pointer_moved_event { .x = 45.0f, .y = 14.0f, .time = at(0) }));
    static_cast<void>(controller.process(luil::pointer_moved_event { .x = 95.0f, .y = 54.0f, .time = at(100) }));
    REQUIRE(controller.snapshot().hovered_region.has_value() == false);
    REQUIRE(controller.snapshot().hover_started_at == at(0));
    REQUIRE(tree->tooltip_target(controller.snapshot()) != nullptr);
}

TEST_CASE("Region tooltip text suppresses the element tooltip button", "[ui][region-hover][tooltip]")
{
    int calls { 0 };
    auto button { std::make_unique<plain>(luil::ui_element_id { kind_cell, u8"custom" }) };
    button->set_action(luil::ui_trigger::left_click, [&calls](const luil::ui_action_context&) -> std::vector<luil::input_action> {
        ++calls;
        return {};
    });
    auto grid { std::make_unique<region_grid>() };
    const auto content { std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(button), { 0.0f, 0.0f, 80.0f, 40.0f }, 1.0f)) };
    grid->set_tooltip_content({ .content = content, .delay = std::chrono::milliseconds { 200 } });
    const auto tree { make_tree(std::move(grid), 1.0f) };
    luil::interaction_controller controller {};
    controller.set_tree(tree);
    static_cast<void>(controller.process(luil::pointer_moved_event { 45.0f, 14.0f, at(0) }));
    const auto view { controller.snapshot() };
    REQUIRE(view.hovered_region.has_value());
    REQUIRE(view.hovered_region->tooltip == u8"cell 0,2");
    const auto placement { tree->place_tooltip(view.hovered, 1.0f, view.hover_point) };
    REQUIRE(placement.has_value());
    const float x { placement->content.x + 40.0f };
    const float y { placement->content.y + 20.0f };
    SECTION("The invisible box cannot intercept a click")
    {
        static_cast<void>(controller.process(luil::pointer_moved_event { x, y, at(900) }));
        static_cast<void>(controller.process(luil::pointer_pressed_event { x, y, luil::pointer_button::left, at(910) }));
        static_cast<void>(controller.process(luil::pointer_released_event { x, y, luil::pointer_button::left, at(920) }));
        CHECK(calls == 0);
    }
    SECTION("Moving to a neighbor restarts the tooltip clock even after the delay")
    {
        static_cast<void>(controller.process(luil::pointer_moved_event { 55.0f, 14.0f, at(900) }));
        REQUIRE(controller.snapshot().hovered_region.has_value());
        CHECK(controller.snapshot().hovered_region->tooltip == u8"cell 0,3");
        CHECK(controller.snapshot().hover_started_at == at(900));
        CHECK_FALSE(controller.snapshot().tooltip.has_value());
    }
    SECTION("An empty cell keeps the custom tooltip until the next cell")
    {
        static_cast<void>(controller.process(luil::pointer_moved_event { 25.0f, 14.0f, at(100) }));
        static_cast<void>(controller.process(luil::pointer_moved_event { 25.0f, 14.0f, at(400) }));
        REQUIRE(controller.snapshot().tooltip.has_value());
        static_cast<void>(controller.process(luil::pointer_moved_event { 45.0f, 14.0f, at(410) }));
        REQUIRE(controller.snapshot().hovered_region.has_value());
        CHECK(controller.snapshot().hovered_region->tooltip == u8"cell 0,2");
        CHECK_FALSE(controller.snapshot().tooltip.has_value());
    }
}

TEST_CASE("A different surface has no hovered cell", "[ui][region-hover][multi-window]")
{
    luil::interaction_controller controller {};
    controller.set_tree(make_tree(std::make_unique<region_grid>(), 1.0f));
    static_cast<void>(controller.process(luil::pointer_moved_event { 45.0f, 14.0f, at(0) }));
    REQUIRE(controller.snapshot().hovered_region.has_value());
    const auto current { luil::interaction_for_surface(controller.snapshot(), {}) };
    CHECK(current.hovered_region == controller.snapshot().hovered_region);
    const auto other { luil::interaction_for_surface(controller.snapshot(), u8"secondary") };
    REQUIRE(other.hovered == luil::ui_element_id {});
    CHECK_FALSE(other.hovered_region.has_value());
}

#include "luil/ui/accessibility.h"
#include "luil/ui/app_message.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_interaction.h"
#include "luil/ui/ui_tree.h"
#include "luil/ui/virtual_list_element.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

// 누름을 통과시키는 tooltip 칸(`ui_element::set_tooltip_passthrough`)과 가상 목록 행의 tooltip(`virtual_list_item::tooltip`)이다.
namespace {
    constexpr luil::ui_element_kind kind_cells { luil::application_element_kind(0) };
    constexpr luil::ui_element_kind kind_badge { luil::application_element_kind(1) };
    constexpr luil::ui_element_kind kind_button { luil::application_element_kind(2) };

    struct row_message
    {
        std::u8string what {};
        std::u8string key {};
    };

    // 행의 내용이다. 왼쪽 20px에 상태 칸(badge)을 두고, `button`이면 그 칸 위에 누를 수 있는 단추를 겹친다.
    class cells final : public luil::ui_element
    {
    public:
        cells(const std::u8string& key, const bool tooltip, const bool button)
            : ui_element { luil::ui_element_id { kind_cells, key } }
        {
            auto badge { std::make_unique<plain>(luil::ui_element_id { kind_badge, key }) };
            if (tooltip)
                badge->set_tooltip(u8"badge " + key);
            badge->set_tooltip_passthrough(true);
            add_child(std::move(badge));
            if (button)
            {
                auto press { std::make_unique<plain>(luil::ui_element_id { kind_button, key }) };
                press->set_action(luil::ui_trigger::left_click, [key](const luil::ui_action_context&) -> std::vector<luil::input_action> {
                    return { luil::make_app_action(row_message { u8"button", key }) };
                });
                add_child(std::move(press));
            }
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
            for (const std::unique_ptr<ui_element>& child : children())
                child->arrange(context.for_child({ context.slot.x, context.slot.y, 20.0f, context.slot.height }));
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }

    private:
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
    };

    [[nodiscard]] std::optional<row_message> row_of(const std::vector<luil::input_action>& actions)
    {
        for (const luil::input_action& action : actions)
        {
            const auto* const message { std::get_if<luil::app_message>(&action) };
            if (message == nullptr)
                continue;
            if (const row_message* const value { message->get<row_message>() }; value != nullptr)
                return *value;
        }
        return std::nullopt;
    }

    [[nodiscard]] std::chrono::steady_clock::time_point at(const int milliseconds)
    {
        return std::chrono::steady_clock::time_point {} + std::chrono::milliseconds { milliseconds };
    }

    // 행 높이 20: a(0–20, 행 tooltip), b(20–40, 행 tooltip 없음), c(40–60, 흐림, 행 tooltip), d(60–80, 상태 칸 위에 단추).
    [[nodiscard]] std::shared_ptr<const luil::ui_tree> make_tree()
    {
        luil::virtual_list_config config {};
        config.owner = u8"files";
        config.row_height = 20.0f;
        config.items = {
            { .key = u8"a", .label = u8"a", .tooltip = u8"row a" },
            { .key = u8"b", .label = u8"b" },
            { .key = u8"c", .label = u8"c", .enabled = false, .tooltip = u8"locked" },
            { .key = u8"d", .label = u8"d" },
        };
        config.build_row = [](const luil::virtual_list_item& item, std::size_t, bool) -> std::unique_ptr<luil::ui_element> {
            return std::make_unique<cells>(item.key, true, item.key == u8"d");
        };
        config.select = [](const std::u8string& key) { return luil::make_app_action(row_message { u8"select", key }); };
        config.double_click = [](const std::u8string& key) { return luil::make_app_action(row_message { u8"double", key }); };
        config.context_menu = [](const std::u8string& key, const luil::ui_action_context&) { return luil::make_app_action(row_message { u8"menu", key }); };
        return std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::make_unique<luil::virtual_list_element>(std::move(config)), { 0.0f, 0.0f, 200.0f, 200.0f }, 1.0f));
    }

    [[nodiscard]] std::vector<luil::input_action> press_release(luil::interaction_controller& controller, const float x, const float y, const int time,
        const luil::pointer_button button = luil::pointer_button::left)
    {
        static_cast<void>(controller.process(luil::pointer_pressed_event { x, y, button, at(time) }));
        return controller.process(luil::pointer_released_event { x, y, button, at(time + 10) });
    }

    void move(luil::interaction_controller& controller, const float x, const float y, const int time)
    {
        static_cast<void>(controller.process(luil::pointer_moved_event { .x = x, .y = y, .time = at(time) }));
    }

    [[nodiscard]] luil::ui_element_id row(const std::u8string& key)
    {
        return luil::virtual_list_row_id(u8"files", key);
    }

    [[nodiscard]] luil::ui_element_id badge(const std::u8string& key)
    {
        return { kind_badge, key };
    }
} // namespace

TEST_CASE("A tooltip passthrough cell is not a hit and its presses reach the row", "[ui][interaction][tooltip][tooltip-passthrough]")
{
    luil::interaction_controller controller {};
    const auto tree { make_tree() };
    controller.set_tree(tree);

    REQUIRE(tree->hit_test(10.0f, 30.0f)->id() == row(u8"b"));
    REQUIRE(tree->tooltip_passthrough_at(10.0f, 30.0f)->id() == badge(u8"b"));
    // 칸 밖은 칸의 것이 아니다.
    REQUIRE(tree->tooltip_passthrough_at(100.0f, 30.0f) == nullptr);

    const auto selected { row_of(press_release(controller, 10.0f, 30.0f, 0)) };
    REQUIRE(selected.has_value());
    REQUIRE(selected->what == u8"select");
    REQUIRE(selected->key == u8"b");

    static_cast<void>(press_release(controller, 10.0f, 30.0f, 1000));
    const auto doubled { row_of(press_release(controller, 10.0f, 30.0f, 1100)) };
    REQUIRE(doubled.has_value());
    REQUIRE(doubled->what == u8"double");
    REQUIRE(doubled->key == u8"b");

    const auto menu { row_of(press_release(controller, 10.0f, 30.0f, 3000, luil::pointer_button::right)) };
    REQUIRE(menu.has_value());
    REQUIRE(menu->what == u8"menu");
    REQUIRE(menu->key == u8"b");

    // 터치로 길게 누르기도 행의 우클릭이다.
    luil::pointer_pressed_event touch { 10.0f, 30.0f, luil::pointer_button::left, at(5000) };
    touch.device = luil::pointer_device::touch;
    static_cast<void>(controller.process(touch));
    const auto held { row_of(controller.advance(at(5700))) };
    REQUIRE(held.has_value());
    REQUIRE(held->what == u8"menu");
    REQUIRE(held->key == u8"b");
    luil::pointer_released_event lift { 10.0f, 30.0f, luil::pointer_button::left, at(5800) };
    lift.device = luil::pointer_device::touch;
    static_cast<void>(controller.process(lift));
}

TEST_CASE("Hovering a tooltip passthrough cell shows its tooltip while the row stays hovered", "[ui][interaction][tooltip][tooltip-passthrough]")
{
    luil::interaction_controller controller {};
    const auto tree { make_tree() };
    controller.set_tree(tree);

    move(controller, 10.0f, 30.0f, 0);
    REQUIRE(controller.snapshot().hovered == row(u8"b"));
    REQUIRE(controller.snapshot().tooltip_owner == badge(u8"b"));
    REQUIRE(controller.snapshot().hover_point.has_value());
    const luil::ui_element* const shown { tree->tooltip_target(controller.snapshot()) };
    REQUIRE(shown != nullptr);
    REQUIRE(shown->id() == badge(u8"b"));
    REQUIRE(shown->tooltip() == u8"badge b");

    // 같은 행 안에서 칸을 벗어나면 행 자신의 것이다. b 행은 tooltip이 없다.
    move(controller, 100.0f, 30.0f, 100);
    REQUIRE(controller.snapshot().hovered == row(u8"b"));
    REQUIRE(controller.snapshot().tooltip_owner == luil::ui_element_id {});
    REQUIRE(tree->tooltip_target(controller.snapshot()) == nullptr);

    // 행의 tooltip이 있어도 칸 위에서는 더 좁은 칸의 것이 이긴다.
    move(controller, 10.0f, 10.0f, 200);
    REQUIRE(controller.snapshot().hovered == row(u8"a"));
    REQUIRE(tree->tooltip_target(controller.snapshot())->id() == badge(u8"a"));
    move(controller, 100.0f, 10.0f, 300);
    REQUIRE(controller.snapshot().tooltip_owner == luil::ui_element_id {});
    REQUIRE(tree->tooltip_target(controller.snapshot())->id() == row(u8"a"));

    // 포인터가 나가면 칸의 tooltip도 함께 잊는다.
    move(controller, 10.0f, 30.0f, 400);
    REQUIRE(controller.snapshot().tooltip_owner == badge(u8"b"));
    static_cast<void>(controller.process(luil::pointer_left_event {}));
    REQUIRE(controller.snapshot().tooltip_owner == luil::ui_element_id {});
    REQUIRE(tree->tooltip_target(controller.snapshot()) == nullptr);
}

TEST_CASE("A pressable element above a tooltip passthrough cell keeps the press and hides the cell's tooltip", "[ui][interaction][tooltip][tooltip-passthrough]")
{
    luil::interaction_controller controller {};
    const auto tree { make_tree() };
    controller.set_tree(tree);

    REQUIRE(tree->hit_test(10.0f, 70.0f)->id() == luil::ui_element_id { kind_button, u8"d" });
    REQUIRE(tree->tooltip_passthrough_at(10.0f, 70.0f) == nullptr);
    move(controller, 10.0f, 70.0f, 0);
    REQUIRE(controller.snapshot().tooltip_owner == luil::ui_element_id {});
    const auto pressed { row_of(press_release(controller, 10.0f, 70.0f, 100)) };
    REQUIRE(pressed.has_value());
    REQUIRE(pressed->what == u8"button");
}

TEST_CASE("A virtual list row tooltip shows even on a disabled row and becomes its help text", "[ui][tooltip][virtual-list][tooltip-passthrough]")
{
    luil::interaction_controller controller {};
    const auto tree { make_tree() };
    controller.set_tree(tree);

    // 흐린 행은 고를 수 없지만 tooltip으로 까닭을 말한다.
    REQUIRE_FALSE(row_of(press_release(controller, 100.0f, 50.0f, 0)).has_value());
    move(controller, 100.0f, 50.0f, 1000);
    REQUIRE(controller.snapshot().hovered == row(u8"c"));
    const luil::ui_element* const shown { tree->tooltip_target(controller.snapshot()) };
    REQUIRE(shown != nullptr);
    REQUIRE(shown->tooltip() == u8"locked");

    const luil::ui_element* const locked { tree->find(row(u8"c")) };
    REQUIRE(locked != nullptr);
    REQUIRE(luil::access_info_of(*locked).help == u8"locked");
    REQUIRE(luil::access_info_of(*locked).enabled == false);
    REQUIRE(luil::access_info_of(*tree->find(row(u8"b"))).help.empty());
}

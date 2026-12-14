#include "luil/ui/modal_host_element.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_interaction.h"
#include "luil/ui/ui_tree.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// 대화상자가 닫힐 때 되돌아갈 자리의 대체 목록(`focus_return_fallbacks`)과
// 초점을 쥔 요소가 사라질 때 가까운 자리로 옮기는 선택(`interaction_config::focus_on_removal`)이다.
namespace {
    constexpr luil::ui_element_kind kind_button { luil::application_element_kind(0) };
    constexpr luil::ui_element_kind kind_card { luil::application_element_kind(4) };

    class test_panel final : public luil::ui_element
    {
    public:
        using ui_element::ui_element;

        void add(std::unique_ptr<ui_element> child)
        {
            add_child(std::move(child));
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }
    };

    [[nodiscard]] std::chrono::steady_clock::time_point at(const int milliseconds)
    {
        return std::chrono::steady_clock::time_point {} + std::chrono::milliseconds { milliseconds };
    }

    [[nodiscard]] luil::ui_element_id stop_id(const std::u8string_view name)
    {
        return luil::ui_element_id { kind_button, std::u8string { name } };
    }

    [[nodiscard]] std::unique_ptr<test_panel> make_stop(const std::u8string_view name, const luil::rect_f& slot, const bool enabled = true)
    {
        auto stop { std::make_unique<test_panel>(stop_id(name)) };
        stop->set_action(luil::ui_trigger::left_click, [](const luil::ui_action_context&) -> std::vector<luil::input_action> { return {}; });
        stop->set_enabled(enabled);
        stop->arrange({ slot, 1.0f });
        return stop;
    }

    [[nodiscard]] std::unique_ptr<test_panel> make_group(const std::u8string_view name, const luil::rect_f& slot)
    {
        auto group { std::make_unique<test_panel>(luil::ui_element_id { kind_card, std::u8string { name } }) };
        group->arrange({ slot, 1.0f });
        return group;
    }

    void press_tab(luil::interaction_controller& controller, const int time)
    {
        static_cast<void>(controller.process(luil::key_pressed_event { .key = luil::key_code::tab, .time = at(time) }));
    }
}

TEST_CASE("A closing modal falls back down its return list", "[ui][interaction][focus][focus-fallback]")
{
    // 툴바의 "열기"가 대화상자를 열었다. 닫히는 사이에 "열기"가 꺼지면 "목록", 그것도 없으면 "검색"으로 간다.
    struct state
    {
        bool modal { false };
        bool open_enabled { true };
        bool keep_list { true };
        std::vector<luil::ui_element_id> fallbacks {};
    };
    const auto build = [](const state& s) {
        auto root { std::make_unique<test_panel>(luil::ui_element_id { luil::ui_element_kind::root }) };
        root->arrange({ { 0.0f, 0.0f, 300.0f, 200.0f }, 1.0f });
        root->add(make_stop(u8"search", { 0.0f, 0.0f, 90.0f, 20.0f }));
        root->add(make_stop(u8"open", { 100.0f, 0.0f, 90.0f, 20.0f }, s.open_enabled));
        if (s.keep_list)
            root->add(make_stop(u8"list", { 200.0f, 0.0f, 90.0f, 20.0f }));
        if (s.modal)
        {
            auto trap { make_group(u8"modal", { 0.0f, 40.0f, 300.0f, 160.0f }) };
            trap->set_focus_trap(true);
            trap->set_focus_entry(stop_id(u8"cancel"));
            trap->set_focus_return(stop_id(u8"open"));
            trap->set_focus_return_fallbacks(s.fallbacks);
            trap->add(make_stop(u8"cancel", { 0.0f, 40.0f, 100.0f, 20.0f }));
            root->add(std::move(trap));
        }
        return std::make_shared<const luil::ui_tree>(std::move(root));
    };
    luil::interaction_controller controller {};
    const auto focused = [&controller] { return controller.snapshot().focused; };
    const std::vector<luil::ui_element_id> fallbacks { stop_id(u8"list"), stop_id(u8"search") };

    SECTION("첫 자리를 쓸 수 있으면 대체 목록은 보지 않는다")
    {
        controller.set_tree(build({ true, true, true, fallbacks }));
        REQUIRE(focused() == stop_id(u8"cancel"));
        controller.set_tree(build({ false, true, true, {} }));
        REQUIRE(focused() == stop_id(u8"open"));
        REQUIRE(controller.snapshot().focus_visible);
    }

    SECTION("첫 자리가 꺼졌으면 대체 목록의 첫 자리로 간다")
    {
        controller.set_tree(build({ true, true, true, fallbacks }));
        controller.set_tree(build({ false, false, true, {} }));
        REQUIRE(focused() == stop_id(u8"list"));
        REQUIRE(controller.snapshot().focus_visible);
    }

    SECTION("대체 자리도 사라졌으면 그다음으로 간다")
    {
        controller.set_tree(build({ true, true, true, fallbacks }));
        controller.set_tree(build({ false, false, false, {} }));
        REQUIRE(focused() == stop_id(u8"search"));
    }

    SECTION("모두 쓸 수 없으면 초점 없음이다")
    {
        controller.set_tree(build({ true, true, true, { stop_id(u8"list") } }));
        controller.set_tree(build({ false, false, false, {} }));
        REQUIRE(focused() == luil::ui_element_id {});
        REQUIRE(controller.snapshot().focus_visible == false);
    }

    SECTION("대체 목록이 없으면 지금과 같다")
    {
        controller.set_tree(build({ true, true, true, {} }));
        controller.set_tree(build({ false, false, true, {} }));
        REQUIRE(focused() == luil::ui_element_id {});
    }
}

TEST_CASE("Modal host config carries the return fallbacks to its trap", "[ui][modal][focus-fallback]")
{
    luil::modal_host_config config {};
    config.focus_return = stop_id(u8"open");
    config.focus_return_fallbacks = { stop_id(u8"list"), stop_id(u8"search") };
    const auto host { std::make_unique<luil::modal_host_element>(config) };
    REQUIRE(host->focus_return() == config.focus_return);
    REQUIRE(host->focus_return_fallbacks() == config.focus_return_fallbacks);
}

TEST_CASE("Nearest focus removal moves to the closest remaining stop", "[ui][interaction][focus][focus-removal]")
{
    // 위 줄: [a][b]. 가운데 바: [x][y][z] (바 자체도 묶음). 아래 줄: [c].
    struct state
    {
        bool bar { true };
        bool y { true };
        bool y_enabled { true };
        bool y_visible { true };
        bool x { true };
        bool z { true };
        bool modal { false };
    };
    const auto build = [](const state& s) {
        auto root { std::make_unique<test_panel>(luil::ui_element_id { luil::ui_element_kind::root }) };
        root->arrange({ { 0.0f, 0.0f, 300.0f, 200.0f }, 1.0f });
        root->add(make_stop(u8"a", { 0.0f, 0.0f, 90.0f, 20.0f }));
        root->add(make_stop(u8"b", { 100.0f, 0.0f, 90.0f, 20.0f }));
        if (s.bar)
        {
            auto bar { make_group(u8"bar", { 0.0f, 40.0f, 300.0f, 20.0f }) };
            if (s.x)
                bar->add(make_stop(u8"x", { 0.0f, 40.0f, 90.0f, 20.0f }));
            if (s.y)
            {
                auto y { make_stop(u8"y", { 100.0f, 40.0f, 90.0f, 20.0f }, s.y_enabled) };
                y->set_visible(s.y_visible);
                bar->add(std::move(y));
            }
            if (s.z)
                bar->add(make_stop(u8"z", { 200.0f, 40.0f, 90.0f, 20.0f }));
            root->add(std::move(bar));
        }
        root->add(make_stop(u8"c", { 0.0f, 80.0f, 90.0f, 20.0f }));
        if (s.modal)
        {
            auto trap { make_group(u8"modal", { 0.0f, 120.0f, 300.0f, 80.0f }) };
            trap->set_focus_trap(true);
            trap->add(make_stop(u8"ok", { 0.0f, 120.0f, 100.0f, 20.0f }));
            root->add(std::move(trap));
        }
        return std::make_shared<const luil::ui_tree>(std::move(root));
    };
    const auto focus_on = [&](luil::interaction_controller& controller, const std::u8string_view name) {
        controller.set_tree(build({}));
        for (int step { 0 }; step < 8 && controller.snapshot().focused != stop_id(name); ++step)
            press_tab(controller, step + 1);
        REQUIRE(controller.snapshot().focused == stop_id(name));
        REQUIRE(controller.snapshot().focus_visible);
    };

    luil::interaction_config config {};
    config.focus_on_removal = luil::focus_removal::nearest;
    luil::interaction_controller controller { nullptr, config };
    const auto focused = [&controller] { return controller.snapshot().focused; };

    SECTION("사라진 단추의 앞 형제로 간다")
    {
        focus_on(controller, u8"y");
        controller.set_tree(build({ .y = false }));
        REQUIRE(focused() == stop_id(u8"x"));
        // 테는 직전 그대로다 (Tab으로 왔으니 그린다).
        REQUIRE(controller.snapshot().focus_visible);
    }

    SECTION("앞 형제가 없으면 뒤 형제로 간다")
    {
        focus_on(controller, u8"y");
        controller.set_tree(build({ .y = false, .x = false }));
        REQUIRE(focused() == stop_id(u8"z"));
    }

    SECTION("꺼지거나 숨은 단추도 같은 규칙이다")
    {
        focus_on(controller, u8"y");
        controller.set_tree(build({ .y_enabled = false }));
        REQUIRE(focused() == stop_id(u8"x"));

        focus_on(controller, u8"y");
        controller.set_tree(build({ .y_visible = false }));
        REQUIRE(focused() == stop_id(u8"x"));
    }

    SECTION("묶음이 통째로 사라지면 한 층 올라가 앞 형제 가지의 마지막 자리로 간다")
    {
        focus_on(controller, u8"y");
        controller.set_tree(build({ .bar = false }));
        REQUIRE(focused() == stop_id(u8"b"));
    }

    SECTION("가둠이 서서 밖이 된 초점은 옮기지 않고 거둔다")
    {
        focus_on(controller, u8"y");
        controller.set_tree(build({ .modal = true }));
        // 진입 자리가 없는 가둠이라 초점 없음이다 — 가까운 자리(x)가 scrim 뒤에서 잡히지 않는다.
        REQUIRE(focused() == luil::ui_element_id {});
    }

    SECTION("누름으로 잡은 초점은 옮겨도 테가 없다")
    {
        controller.set_tree(build({}));
        static_cast<void>(controller.process(luil::pointer_pressed_event { 150.0f, 50.0f, luil::pointer_button::left, at(1) }));
        static_cast<void>(controller.process(luil::pointer_released_event { 150.0f, 50.0f, luil::pointer_button::left, at(2) }));
        REQUIRE(focused() == stop_id(u8"y"));
        REQUIRE(controller.snapshot().focus_visible == false);
        controller.set_tree(build({ .y = false }));
        REQUIRE(focused() == stop_id(u8"x"));
        REQUIRE(controller.snapshot().focus_visible == false);
    }
}

TEST_CASE("Clear focus removal keeps the old behavior", "[ui][interaction][focus][focus-removal]")
{
    const auto build = [](const bool keep) {
        auto root { std::make_unique<test_panel>(luil::ui_element_id { luil::ui_element_kind::root }) };
        root->arrange({ { 0.0f, 0.0f, 300.0f, 200.0f }, 1.0f });
        root->add(make_stop(u8"a", { 0.0f, 0.0f, 90.0f, 20.0f }));
        if (keep)
            root->add(make_stop(u8"b", { 100.0f, 0.0f, 90.0f, 20.0f }));
        return std::make_shared<const luil::ui_tree>(std::move(root));
    };
    luil::interaction_controller controller {};
    REQUIRE(luil::interaction_config {}.focus_on_removal == luil::focus_removal::clear);
    controller.set_tree(build(true));
    press_tab(controller, 1);
    press_tab(controller, 2);
    REQUIRE(controller.snapshot().focused == stop_id(u8"b"));
    controller.set_tree(build(false));
    REQUIRE(controller.snapshot().focused == luil::ui_element_id {});
}

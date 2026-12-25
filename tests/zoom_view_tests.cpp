#include "luil/ui/zoom_view_element.h"

#include "luil/ui/app_message.h"
#include "luil/ui/font_scale.h"
#include "luil/ui/ui_interaction.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <clocale>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
    struct request
    {
        float factor { 1.0f };
        luil::zoom_point anchor {};
        luil::zoom_point delta {};
        float value { 0.0f };
        float degrees { 0.0f };
    };

    const request& read(const luil::input_action& action)
    {
        return *std::get<luil::app_message>(action).get<request>();
    }

    luil::zoom_view_config config()
    {
        return {
            .owner = u8"view",
            .zoom_by = [](const float factor, const luil::zoom_point anchor) { return luil::make_app_action(request { .factor = factor, .anchor = anchor }); },
            .pan_by = [](const luil::zoom_point delta) { return luil::make_app_action(request { .delta = delta }); },
            .zoom_to = [](const float value) { return luil::make_app_action(request { .value = value }); },
        };
    }

    class content final : public luil::ui_element
    {
    public:
        explicit content(std::u8string owner = u8"content")
            : ui_element { { luil::application_element_kind(0), std::move(owner) } }
        {
        }
        void add(std::unique_ptr<ui_element> child)
        {
            add_child(std::move(child));
        }
        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
            scale = context.scale;
            ++arranges;
            for (const auto& child : children())
                child->arrange(context.for_child({ context.slot.x, context.slot.y, 40.0f * context.scale, 40.0f * context.scale }));
        }
        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }
        float scale { 1.0f };
        int arranges { 0 };
    };

    std::shared_ptr<const luil::ui_tree> tree(const luil::zoom_wheel_mode wheel = luil::zoom_wheel_mode::zoom, const bool clickable = false, const bool handle = false, const bool scroll = false)
    {
        auto settings { config() };
        settings.wheel = wheel;
        auto view { std::make_unique<luil::zoom_view_element>(settings) };
        if (clickable || handle || scroll)
        {
            auto item { std::make_unique<content>() };
            if (clickable)
                item->set_action(luil::ui_trigger::left_click, [](const luil::ui_action_context&) { return std::vector<luil::input_action> { luil::make_app_action(request { .value = 7.0f }) }; });
            if (handle)
                item->set_pointer_drag_target(luil::pointer_drag_target {
                    .on_move = [](const luil::ui_action_context&, const luil::ui_action_context&) { return std::vector<luil::input_action> { luil::make_app_action(request { .value = 9.0f }) }; },
                });
            if (scroll)
                item->set_scroll_source(luil::scroll_source { .scroll = [](const float delta) { return luil::make_app_action(request { .value = delta }); } });
            view->set_content(std::move(item));
        }
        view->arrange({ { 0.0f, 0.0f, 400.0f, 400.0f }, 1.0f });
        return std::make_shared<const luil::ui_tree>(std::move(view));
    }

    luil::pointer_pressed_event press(const std::uint32_t id, const float x, const float y = 100.0f, const luil::pointer_device device = luil::pointer_device::touch)
    {
        return { .x = x, .y = y, .device = device, .pointer_id = id };
    }

    luil::pointer_moved_event move(const std::uint32_t id, const float x, const float y = 100.0f, const luil::pointer_device device = luil::pointer_device::touch)
    {
        return { .x = x, .y = y, .device = device, .pointer_id = id, .in_contact = true };
    }

    luil::pointer_released_event release(const std::uint32_t id, const float x, const float y = 100.0f)
    {
        return { .x = x, .y = y, .device = luil::pointer_device::touch, .pointer_id = id };
    }
}

TEST_CASE("Zoom preserves its anchor using the actual bounded ratio", "[zoom]")
{
    auto settings { config() };
    settings.origin = { 10.0f, -20.0f };
    settings.maximum_zoom = 2.0f;
    const auto value { luil::zoom_about(settings, { 400.0f, 400.0f }, 3.0f, { 50.0f, 80.0f }) };
    REQUIRE(value.zoom == 2.0f);
    REQUIRE(value.origin == luil::zoom_point { -30.0f, -120.0f });
    settings.zoom = value.zoom;
    settings.origin = value.origin;
    REQUIRE(luil::zoom_about(settings, { 400.0f, 400.0f }, 2.0f, { 99.0f, 70.0f }).origin == value.origin);
    REQUIRE(luil::zoom_about(settings, {}, 2.0f, { 1.0e20f, -1.0e20f }).origin == value.origin);
    REQUIRE(luil::zoom_about(settings, {}, std::numeric_limits<float>::quiet_NaN(), {}).zoom == 2.0f);
    settings.zoom = settings.minimum_zoom;
    REQUIRE(luil::zoom_about(settings, {}, 0.1f, { 10.0f, 10.0f }).origin == settings.origin);
}

TEST_CASE("Zoom fit centers bounds respects margin and caps scale", "[zoom]")
{
    auto settings { config() };
    settings.content_bounds = luil::rect_f { -100.0f, 0.0f, 400.0f, 200.0f };
    const auto value { luil::zoom_to_fit(settings, { 240.0f, 240.0f }, 20.0f) };
    REQUIRE(value.zoom == 0.5f);
    REQUIRE(value.origin == luil::zoom_point { -50.0f, -50.0f });
    REQUIRE(luil::zoom_to_fit(settings, { 1000.0f, 1000.0f }).zoom == 1.0f);
    REQUIRE(luil::zoom_to_fit(settings, { 1000.0f, 1000.0f }, 0.0f, 2.0f).zoom == 2.0f);
    const auto moved { luil::pan_by(settings, { 240.0f, 240.0f }, { 10000.0f, -10000.0f }) };
    REQUIRE(moved.origin.x < 220.0f);
    REQUIRE(moved.origin.y > -320.0f);
    REQUIRE(luil::zoom_to_fit(settings, { 20.0f, 20.0f }, 16.0f).zoom == settings.zoom);
}

TEST_CASE("Zoom arranges scaled children once and clips their hit tests", "[zoom]")
{
    auto settings { config() };
    settings.zoom = 2.0f;
    settings.content_bounds = luil::rect_f { 0.0f, 0.0f, 100.0f, 100.0f };
    auto view { std::make_unique<luil::zoom_view_element>(settings) };
    auto item { std::make_unique<content>() };
    auto child { std::make_unique<content>() };
    const auto child_id { child->id() };
    child->set_action(luil::ui_trigger::left_click, [](const luil::ui_action_context&) { return std::vector<luil::input_action> {}; });
    item->add(std::move(child));
    const auto* const observed { item.get() };
    view->set_content(std::move(item));
    view->arrange({ { 20.0f, 30.0f, 400.0f, 400.0f }, 2.0f });
    REQUIRE(observed->scale == 4.0f);
    REQUIRE(observed->arranges == 1);
    REQUIRE(view->hit_test(240.0f, 250.0f)->id() == child_id);
    REQUIRE(view->hit_test(430.0f, 250.0f) == nullptr);
    REQUIRE_THROWS(view->set_content(std::make_unique<content>()));
}

TEST_CASE("Zoom wheel modes and nested scroll own only one request", "[zoom]")
{
    luil::interaction_controller controller {};
    controller.set_tree(tree());
    auto actions { controller.process(luil::mouse_wheel_event { .x = 100.0f, .y = 100.0f, .delta = 120.0f }) };
    REQUIRE(actions.size() == 1);
    REQUIRE(read(actions[0]).factor == Catch::Approx(1.2f));
    REQUIRE(read(actions[0]).anchor == luil::zoom_point { -100.0f, -100.0f });
    controller.set_tree(tree(luil::zoom_wheel_mode::pan));
    actions = controller.process(luil::mouse_wheel_event { .x = 100.0f, .y = 100.0f, .delta = 120.0f, .shift = true });
    REQUIRE(read(actions[0]).delta.x > 0.0f);
    actions = controller.process(luil::mouse_wheel_event { .x = 100.0f, .y = 100.0f, .delta = 120.0f, .horizontal = true });
    REQUIRE(read(actions[0]).delta.x < 0.0f);
    actions = controller.process(luil::mouse_wheel_event { .x = 100.0f, .y = 100.0f, .delta = -120.0f, .control = true });
    REQUIRE(read(actions[0]).factor < 1.0f);
    controller.set_tree(tree(luil::zoom_wheel_mode::zoom, false, false, true));
    actions = controller.process(luil::mouse_wheel_event { .x = 240.0f, .y = 240.0f, .delta = 120.0f, .control = true });
    REQUIRE(actions.size() == 1);
    REQUIRE(read(actions[0]).value < 0.0f);
    luil::interaction_policy text_only_policy {};
    luil::interaction_controller with_policy { &text_only_policy };
    with_policy.set_tree(tree(luil::zoom_wheel_mode::zoom, false, false, true));
    const auto routed { with_policy.process(luil::mouse_wheel_event { .x = 240.0f, .y = 240.0f, .delta = 120.0f }) };
    REQUIRE(routed.size() == 1);
    REQUIRE(read(routed[0]).value < 0.0f);
}

TEST_CASE("Zoom empty drag is immediate for touch mouse and pen", "[zoom]")
{
    for (const auto device : { luil::pointer_device::touch, luil::pointer_device::mouse, luil::pointer_device::pen })
    {
        luil::interaction_controller controller {};
        controller.set_tree(tree());
        REQUIRE(controller.process(press(1, 100.0f, 100.0f, device)).empty());
        const auto actions { controller.process(move(1, 101.0f, 100.0f, device)) };
        REQUIRE(actions.size() == 1);
        REQUIRE(read(actions[0]).delta.x == 1.0f);
        static_cast<void>(controller.cancel_dropped_gestures());
        REQUIRE(controller.process(move(1, 150.0f, 100.0f, device)).empty());
    }
}

TEST_CASE("Touch converts a click to view pan without a time window and keeps handles", "[zoom]")
{
    luil::interaction_controller controller {};
    controller.set_tree(tree(luil::zoom_wheel_mode::zoom, true));
    static_cast<void>(controller.process(press(1, 240.0f, 240.0f)));
    luil::touch_gesture_config direct_pan {};
    direct_pan.pan_enabled = false;
    REQUIRE(controller.set_touch_config(direct_pan));
    auto event { move(1, 270.0f, 240.0f) };
    event.time = std::chrono::steady_clock::time_point {} + std::chrono::seconds { 3 };
    const auto actions { controller.process(event) };
    REQUIRE(actions.size() == 1);
    REQUIRE(read(actions[0]).delta.x == 30.0f);
    REQUIRE(controller.process(release(1, 270.0f, 240.0f)).empty());
    controller.set_tree(tree(luil::zoom_wheel_mode::zoom, true, true));
    static_cast<void>(controller.process(press(1, 240.0f, 240.0f)));
    static_cast<void>(controller.process(press(2, 100.0f)));
    const auto handled { controller.process(move(1, 250.0f, 240.0f)) };
    REQUIRE(handled.size() == 1);
    REQUIRE(read(handled[0]).value == 9.0f);
}

TEST_CASE("Pinch sends midpoint pan then anchored ratio and resumes either finger", "[zoom][pinch]")
{
    for (const bool first_up : { false, true })
    {
        luil::interaction_controller controller {};
        controller.set_tree(tree());
        static_cast<void>(controller.process(press(1, 100.0f)));
        static_cast<void>(controller.process(press(2, 200.0f)));
        static_cast<void>(controller.process(press(3, 300.0f)));
        REQUIRE(controller.process(move(3, 350.0f)).empty());
        const auto actions { controller.process(move(2, 250.0f)) };
        REQUIRE(actions.size() == 2);
        REQUIRE(read(actions[0]).delta.x == 25.0f);
        REQUIRE(read(actions[1]).factor == 1.5f);
        REQUIRE(read(actions[1]).anchor == luil::zoom_point { -25.0f, -100.0f });
        REQUIRE(controller.process(release(first_up ? 1 : 2, first_up ? 100.0f : 250.0f)).empty());
        const auto resumed { controller.process(move(first_up ? 2 : 1, first_up ? 260.0f : 110.0f)) };
        REQUIRE(resumed.size() == 1);
        REQUIRE(read(resumed[0]).delta.x == 10.0f);
        REQUIRE(controller.process(release(first_up ? 2 : 1, first_up ? 260.0f : 110.0f)).empty());
        REQUIRE(controller.process(move(3, 360.0f)).empty());
    }
}

TEST_CASE("Pinch ignores close contacts different owners and cancels both", "[zoom][pinch]")
{
    luil::interaction_controller controller {};
    controller.set_tree(tree());
    static_cast<void>(controller.process(press(1, 100.0f)));
    static_cast<void>(controller.process(press(2, 110.0f)));
    auto actions { controller.process(move(2, 112.0f)) };
    REQUIRE(actions.size() == 1);
    REQUIRE(read(actions[0]).delta.x == 1.0f);
    static_cast<void>(controller.process(luil::pointer_cancelled_event { .device = luil::pointer_device::touch, .pointer_id = 2 }));
    REQUIRE(controller.process(move(1, 120.0f)).empty());
    REQUIRE(controller.process(release(2, 112.0f)).empty());
    static_cast<void>(controller.process(press(1, 100.0f)));
    static_cast<void>(controller.process(press(2, 500.0f)));
    REQUIRE(controller.process(move(2, 200.0f)).empty());
    actions = controller.process(move(1, 110.0f));
    REQUIRE(actions.size() == 1);
    REQUIRE(read(actions[0]).delta.x == 10.0f);
    static_cast<void>(controller.cancel_dropped_gestures());
    static_cast<void>(controller.process(press(1, 100.0f)));
    static_cast<void>(controller.process(press(2, 200.0f)));
    luil::touch_gesture_config touch {};
    touch.pinch_enabled = false;
    REQUIRE(controller.set_touch_config(touch));
    REQUIRE(controller.process(move(1, 120.0f)).empty());
    touch.minimum_pinch_distance = 0.0f;
    REQUIRE(luil::valid_touch_gesture_config(touch) == false);
}

TEST_CASE("Zoom keyboard and absolute accessibility use current view factories", "[zoom]")
{
    luil::interaction_controller controller {};
    const auto view { tree() };
    controller.set_tree(view);
    static_cast<void>(controller.process(luil::access_focus_event { .target = { luil::ui_element_kind::zoom_view, u8"view" } }));
    auto actions { controller.process(luil::character_typed_event { .character = U'+' }) };
    REQUIRE(actions.size() == 1);
    REQUIRE(read(actions[0]).factor == Catch::Approx(1.2f));
    actions = controller.process(luil::key_pressed_event { .key = luil::key_code::arrow_left });
    REQUIRE(read(actions[0]).delta.x == 32.0f);
    actions = controller.process(luil::key_pressed_event { .key = luil::key_code::page_down });
    REQUIRE(read(actions[0]).delta.y == -360.0f);
    REQUIRE(controller.process(luil::key_pressed_event { .key = luil::key_code::arrow_left, .control = true }).empty());
    const auto info { view->root()->accessibility() };
    REQUIRE(info.role == luil::access_role::pane);
    REQUIRE(info.range == luil::access_range { 0.1f, 10.0f, 1.0f });
    const auto planned { luil::plan_access_request(*view->root(), { luil::access_command::set_value, 5.0f }) };
    REQUIRE(planned.has_value());
    REQUIRE(read((*planned)[0]).value == 5.0f);
}

TEST_CASE("Zoom routing obeys nested views visibility and opaque barriers", "[zoom]")
{
    auto outer { std::make_unique<luil::zoom_view_element>(config()) };
    auto inner_settings { config() };
    inner_settings.owner = u8"inner";
    inner_settings.zoom_by = [](const float factor, const luil::zoom_point anchor) { return luil::make_app_action(request { .factor = factor, .anchor = anchor, .value = 2.0f }); };
    auto inner { std::make_unique<luil::zoom_view_element>(inner_settings) };
    auto* const observed { inner.get() };
    outer->set_content(std::move(inner));
    outer->arrange({ { 0.0f, 0.0f, 400.0f, 400.0f }, 1.0f });
    luil::ui_tree nested { std::move(outer) };
    const luil::mouse_wheel_event wheel { .x = 250.0f, .y = 250.0f, .delta = 120.0f };
    REQUIRE(read(luil::route_wheel(nested, wheel, -40.0f)[0]).value == 2.0f);
    observed->set_visible(false);
    REQUIRE(read(luil::route_wheel(nested, wheel, -40.0f)[0]).value == 0.0f);
    observed->set_visible(true);
    observed->set_enabled(false);
    REQUIRE(read(luil::route_wheel(nested, wheel, -40.0f)[0]).value == 0.0f);
    auto parent { std::make_unique<content>() };
    auto view { std::make_unique<luil::zoom_view_element>(config()) };
    parent->add(std::move(view));
    auto scrim { std::make_unique<content>(u8"scrim") };
    scrim->set_hit_opaque(true);
    parent->add(std::move(scrim));
    parent->arrange({ { 0.0f, 0.0f, 400.0f, 400.0f }, 1.0f });
    luil::ui_tree blocked { std::move(parent) };
    REQUIRE(luil::route_wheel(blocked, luil::mouse_wheel_event { .x = 10.0f, .y = 10.0f, .delta = 120.0f }, -40.0f).empty());
}

TEST_CASE("A second touch on a different view cannot join the pinch", "[zoom][pinch]")
{
    auto root { std::make_unique<content>() };
    root->arrange({ { 0.0f, 0.0f, 400.0f, 200.0f }, 1.0f });
    auto first { std::make_unique<luil::zoom_view_element>(config()) };
    first->arrange({ { 0.0f, 0.0f, 200.0f, 200.0f }, 1.0f });
    root->add(std::move(first));
    auto settings { config() };
    settings.owner = u8"second";
    auto second { std::make_unique<luil::zoom_view_element>(settings) };
    second->arrange({ { 200.0f, 0.0f, 200.0f, 200.0f }, 1.0f });
    root->add(std::move(second));
    luil::interaction_controller controller {};
    controller.set_tree(std::make_shared<const luil::ui_tree>(std::move(root)));
    static_cast<void>(controller.process(press(1, 100.0f)));
    static_cast<void>(controller.process(press(2, 250.0f)));
    REQUIRE(controller.process(move(2, 270.0f)).empty());
    const auto actions { controller.process(move(1, 120.0f)) };
    REQUIRE(actions.size() == 1);
    REQUIRE(read(actions[0]).delta.x == 20.0f);
}

TEST_CASE("Pinch cancellation covers queue loss surface removal and other devices", "[zoom][pinch]")
{
    for (int cause { 0 }; cause < 4; ++cause)
    {
        luil::interaction_controller controller {};
        controller.set_tree(tree());
        static_cast<void>(controller.process(press(1, 100.0f)));
        static_cast<void>(controller.process(press(2, 200.0f)));
        if (cause == 0)
            static_cast<void>(controller.cancel_dropped_gestures());
        else if (cause == 1)
        {
            controller.set_tree(nullptr);
            controller.set_tree(tree());
        }
        else
            static_cast<void>(controller.process(press(4, 50.0f, 50.0f, cause == 2 ? luil::pointer_device::mouse : luil::pointer_device::pen)));
        REQUIRE(controller.process(move(1, 110.0f)).empty());
        REQUIRE(controller.process(move(2, 220.0f)).empty());
        REQUIRE(controller.process(release(1, 110.0f)).empty());
        REQUIRE(controller.process(release(2, 220.0f)).empty());
    }
}

TEST_CASE("Moving content cannot hand an owned zoom drag to a child scroller", "[zoom]")
{
    luil::interaction_controller controller {};
    controller.set_tree(tree());
    static_cast<void>(controller.process(press(1, 100.0f)));
    auto settings { config() };
    settings.origin = { -200.0f, -200.0f };
    auto view { std::make_unique<luil::zoom_view_element>(settings) };
    auto child { std::make_unique<content>() };
    child->set_scroll_source(luil::scroll_source { .scroll = [](const float delta) { return luil::make_app_action(request { .value = delta }); } });
    view->set_content(std::move(child));
    view->arrange({ { 0.0f, 0.0f, 400.0f, 400.0f }, 1.0f });
    controller.set_tree(std::make_shared<const luil::ui_tree>(std::move(view)));
    const auto actions { controller.process(move(1, 120.0f)) };
    REQUIRE(actions.size() == 1);
    REQUIRE(read(actions[0]).delta.x == 20.0f);
}

TEST_CASE("Touch item drag has priority and mouse click never becomes view pan", "[zoom]")
{
    luil::interaction_controller controller {};
    controller.set_tree(tree(luil::zoom_wheel_mode::zoom, true));
    static_cast<void>(controller.process(press(0, 240.0f, 240.0f, luil::pointer_device::mouse)));
    REQUIRE(controller.process(move(0, 275.0f, 240.0f, luil::pointer_device::mouse)).empty());
    static_cast<void>(controller.cancel_dropped_gestures());
    auto view { std::make_unique<luil::zoom_view_element>(config()) };
    auto item { std::make_unique<content>() };
    item->set_drag_source(luil::drag_source { .make_payload = [](const luil::ui_action_context&) { return luil::drag_payload {}; } });
    view->set_content(std::move(item));
    view->arrange({ { 0.0f, 0.0f, 400.0f, 400.0f }, 1.0f });
    controller.set_tree(std::make_shared<const luil::ui_tree>(std::move(view)));
    static_cast<void>(controller.process(press(1, 240.0f, 240.0f)));
    static_cast<void>(controller.process(press(2, 100.0f)));
    REQUIRE(controller.process(move(1, 270.0f, 240.0f)).empty());
    REQUIRE(controller.snapshot().drag.has_value());
    REQUIRE(controller.process(move(2, 150.0f)).empty());
}

TEST_CASE("Zoom controls fit and keyboard zero send ordered current-state requests", "[zoom]")
{
    auto settings { config() };
    settings.zoom = 2.0f;
    settings.origin = { 10.0f, 20.0f };
    settings.content_bounds = luil::rect_f { 0.0f, 0.0f, 400.0f, 200.0f };
    luil::zoom_controls_element controls { { .view = settings, .viewport = { 240.0f, 240.0f }, .fit_margin = 20.0f } };
    controls.arrange({ { 0.0f, 0.0f, 400.0f, 32.0f }, 1.0f });
    REQUIRE(controls.children().size() == 4);
    REQUIRE(controls.children().back()->bounds().x + controls.children().back()->bounds().width < 400.0f);
    const auto* const fit { controls.children().back().get() };
    const auto actions { luil::plan_access_request(*fit, { luil::access_command::invoke }) };
    REQUIRE(actions.has_value());
    REQUIRE(actions->size() == 2);
    settings.origin = luil::zoom_about(settings, { 240.0f, 240.0f }, read((*actions)[0]).factor, read((*actions)[0]).anchor).origin;
    settings.zoom *= read((*actions)[0]).factor;
    const auto value { luil::pan_by(settings, { 240.0f, 240.0f }, read((*actions)[1]).delta) };
    REQUIRE(value.zoom == 0.5f);
    REQUIRE(value.origin == luil::zoom_point { -100.0f, -50.0f });
    settings.content_bounds.reset();
    luil::zoom_controls_element unbounded { { .view = settings } };
    REQUIRE(unbounded.children().size() == 3);
    auto view { std::make_unique<luil::zoom_view_element>(settings) };
    view->arrange({ { 0.0f, 0.0f, 240.0f, 240.0f }, 1.0f });
    luil::interaction_controller controller {};
    controller.set_tree(std::make_shared<const luil::ui_tree>(std::move(view)));
    static_cast<void>(controller.process(luil::access_focus_event { .target = { luil::ui_element_kind::zoom_view, u8"view" } }));
    const auto reset { controller.process(luil::character_typed_event { .character = U'0' }) };
    REQUIRE(reset.size() == 1);
    REQUIRE(read(reset[0]).factor == 2.0f);
    controls.arrange({ { 0.0f, 0.0f, 30.0f, 32.0f }, 2.0f });
    REQUIRE(controls.children().back()->bounds().x + controls.children().back()->bounds().width <= Catch::Approx(30.0f));
}

namespace {
    // 경계 쓸기를 알리는 쪽 보기다: 100×100 쪽이 400×400 창의 가운데에 맞춰 있다.
    luil::zoom_view_config page_config(const float zoom = 1.0f, const luil::zoom_point origin = {})
    {
        auto settings { config() };
        settings.zoom = zoom;
        settings.origin = origin;
        settings.content_bounds = luil::rect_f { -50.0f, -50.0f, 100.0f, 100.0f };
        settings.bounds = luil::zoom_bounds::contain;
        settings.edge_swipe = [](const luil::zoom_edge_swipe& swipe) { return luil::make_app_action(swipe); };
        return settings;
    }

    std::shared_ptr<const luil::ui_tree> page_tree(const luil::zoom_view_config& settings)
    {
        auto view { std::make_unique<luil::zoom_view_element>(settings) };
        view->arrange({ { 0.0f, 0.0f, 400.0f, 400.0f }, 1.0f });
        return std::make_shared<const luil::ui_tree>(std::move(view));
    }

    std::chrono::steady_clock::time_point at(const int milliseconds)
    {
        return std::chrono::steady_clock::time_point {} + std::chrono::milliseconds { milliseconds };
    }

    // 손가락 하나로 (x0, 200)에서 (x1, 200)까지 고르게 쓸고 마지막 자리에서 뗀다. 처음부터 끝까지 `duration`이다.
    std::vector<luil::input_action> swipe(
        luil::interaction_controller& controller, const float from, const float to, const int duration, const luil::pointer_device device = luil::pointer_device::touch, const int pause = 0)
    {
        std::vector<luil::input_action> actions {};
        const auto keep = [&actions](std::vector<luil::input_action> more) {
            for (luil::input_action& action : more)
                actions.push_back(std::move(action));
        };
        luil::pointer_pressed_event down { .x = from, .y = 200.0f, .time = at(0), .device = device, .pointer_id = 1 };
        keep(controller.process(down));
        for (int step { 1 }; step <= 4; ++step)
        {
            const float x { from + (to - from) * static_cast<float>(step) / 4.0f };
            keep(controller.process(luil::pointer_moved_event { .x = x, .y = 200.0f, .time = at(duration * step / 4), .device = device, .pointer_id = 1, .in_contact = true }));
        }
        keep(controller.process(luil::pointer_released_event { .x = to, .y = 200.0f, .time = at(duration + pause), .device = device, .pointer_id = 1 }));
        return actions;
    }

    std::vector<luil::zoom_edge_swipe> swipes_in(const std::vector<luil::input_action>& actions)
    {
        std::vector<luil::zoom_edge_swipe> found {};
        for (const luil::input_action& action : actions)
            if (const auto* const message { std::get_if<luil::app_message>(&action) }; message != nullptr)
                if (const auto* const value { message->get<luil::zoom_edge_swipe>() }; value != nullptr)
                    found.push_back(*value);
        return found;
    }
}

TEST_CASE("Losing the pointer ends a view drag where it was", "[zoom][edge]")
{
    // 포인터를 잃은 뗌의 좌표는 화면 밖의 지어낸 값이다. 이동으로 읽으면 보기가 그리로 튄다.
    for (const auto device : { luil::pointer_device::mouse, luil::pointer_device::pen })
    {
        CAPTURE(device);
        luil::interaction_controller controller {};
        controller.set_tree(page_tree(page_config()));
        static_cast<void>(controller.process(luil::pointer_pressed_event { .x = 260.0f, .y = 200.0f, .time = at(0), .device = device, .pointer_id = 1 }));
        REQUIRE(controller.process(luil::pointer_moved_event { .x = 240.0f, .y = 200.0f, .time = at(20), .device = device, .pointer_id = 1, .in_contact = true }).size() == 1u);
        REQUIRE(controller.process(luil::pointer_released_event { .x = -10000.0f, .y = -10000.0f, .time = at(40), .device = device, .pointer_id = 1, .cancelled = true }).empty());
        // 끌기는 끝났다.
        REQUIRE(controller.process(luil::pointer_moved_event { .x = 200.0f, .y = 200.0f, .time = at(60), .device = device, .pointer_id = 1 }).empty());
    }
}

TEST_CASE("Contain bounds center a small page and hide empty space around a large one", "[zoom][edge]")
{
    const luil::zoom_point viewport { 400.0f, 400.0f };
    // 창보다 작은 쪽은 어디로 끌어도 가운데에 있다. 끈 만큼이 전부 막힌다.
    REQUIRE(luil::pan_by(page_config(), viewport, { 80.0f, -30.0f }).origin == luil::zoom_point {});
    REQUIRE(luil::pan_blocked(page_config(), viewport, { 80.0f, -30.0f }) == luil::zoom_point { 80.0f, -30.0f });
    // 여덟 배로 키우면 800×800이다. 빈 곳이 보이지 않는 데까지만 옮긴다.
    REQUIRE(luil::pan_by(page_config(8.0f), viewport, { 900.0f, -900.0f }).origin == luil::zoom_point { 200.0f, -200.0f });
    // 맞춤도 가운데다. 겹침 방식의 기존 다듬기는 그대로다.
    REQUIRE(luil::zoom_to_fit(page_config(), viewport).origin == luil::zoom_point {});
    auto overlap { page_config() };
    overlap.bounds = luil::zoom_bounds::overlap;
    REQUIRE(luil::pan_blocked(overlap, viewport, { 80.0f, -30.0f }) == luil::zoom_point {});
}

TEST_CASE("Only the movement past an edge is blocked and each axis is apart", "[zoom][edge]")
{
    const luil::zoom_point viewport { 400.0f, 400.0f };
    // 여덟 배로 키워 오른쪽 끝을 보고 있다 (쪽의 오른쪽 끝이 창의 오른쪽 끝이다).
    const auto right_edge { page_config(8.0f, { -200.0f, 0.0f }) };
    // 왼쪽으로 더 밀면 전부 막히고, 오른쪽으로는 전부 옮겨진다.
    REQUIRE(luil::pan_blocked(right_edge, viewport, { -50.0f, 0.0f }) == luil::zoom_point { -50.0f, 0.0f });
    REQUIRE(luil::pan_blocked(right_edge, viewport, { 30.0f, 0.0f }) == luil::zoom_point {});
    // 끝까지 20 남았으면 넘친 몫만 막힌다.
    REQUIRE(luil::pan_blocked(page_config(8.0f, { -180.0f, 0.0f }), viewport, { -50.0f, 0.0f }) == luil::zoom_point { -30.0f, 0.0f });

    // 가로로 긴 쪽은 가로로 흐르고 세로는 가운데에 묶인다. 막힌 것은 세로뿐이다.
    auto wide { page_config() };
    wide.content_bounds = luil::rect_f { -500.0f, -50.0f, 1000.0f, 100.0f };
    REQUIRE(luil::pan_blocked(wide, viewport, { -40.0f, 25.0f }) == luil::zoom_point { 0.0f, 25.0f });
}

TEST_CASE("An edge swipe needs distance, an axis that stayed put and speed", "[zoom][edge]")
{
    const luil::zoom_edge_swipe_config rule {};
    REQUIRE(rule.minimum_distance == 32.0f);
    REQUIRE(rule.minimum_velocity == 300.0f);
    // 왼쪽으로 빠르게 쓸어 오른쪽 끝에 막혔다.
    const auto left { luil::judge_edge_swipe(rule, {}, { -120.0f, 3.0f }, { -900.0f, 10.0f }) };
    REQUIRE(left.horizontal == -1);
    REQUIRE(left.vertical == 0);
    REQUIRE(left.blocked == luil::zoom_point { -120.0f, 3.0f });
    // 아래로 쓸어 위 끝에 막혔다 — 세로만이다.
    REQUIRE(luil::judge_edge_swipe(rule, {}, { 0.0f, 80.0f }, { 0.0f, 600.0f }).vertical == 1);
    // 덜 막혔다, 그 축이 이미 많이 옮겨졌다(끝까지 끈 접촉), 느렸다, 반대쪽으로 튕겼다.
    REQUIRE(luil::judge_edge_swipe(rule, {}, { -20.0f, 0.0f }, { -900.0f, 0.0f }).horizontal == 0);
    REQUIRE(luil::judge_edge_swipe(rule, { -150.0f, 0.0f }, { -120.0f, 0.0f }, { -900.0f, 0.0f }).horizontal == 0);
    REQUIRE(luil::judge_edge_swipe(rule, {}, { -120.0f, 0.0f }, { -100.0f, 0.0f }).horizontal == 0);
    REQUIRE(luil::judge_edge_swipe(rule, {}, { -120.0f, 0.0f }, { 900.0f, 0.0f }).horizontal == 0);
    // 조금 옮겨진 뒤 막힌 것은 끝에 거의 닿아 있던 것이라 쓸기다.
    REQUIRE(luil::judge_edge_swipe(rule, { -10.0f, 0.0f }, { -120.0f, 0.0f }, { -900.0f, 0.0f }).horizontal == -1);
}

TEST_CASE("A fitted page reports a quick touch swipe against its edge once", "[zoom][edge]")
{
    luil::interaction_controller controller {};
    controller.set_tree(page_tree(page_config()));
    // 왼쪽으로 120을 0.1초에 쓴다. 가운데에 묶인 쪽이라 전부 막힌다. 이동 메시지는 그대로 나가고 앱이 다듬는다.
    const auto actions { swipe(controller, 260.0f, 140.0f, 100) };
    const auto found { swipes_in(actions) };
    REQUIRE(found.size() == 1u);
    REQUIRE(found[0].horizontal == -1);
    REQUIRE(found[0].vertical == 0);
    REQUIRE(found[0].blocked.x == Catch::Approx(-120.0f));
    REQUIRE(found[0].velocity.x == Catch::Approx(-1200.0f));
    // 끌다 멈춘 뒤 뗀 것은 쓸기가 아니다 (마지막 0.1초에 움직임이 없다).
    REQUIRE(swipes_in(swipe(controller, 260.0f, 140.0f, 100, luil::pointer_device::touch, 300)).empty());
    // 펜도 같다. 마우스 끌기는 알리지 않는다.
    REQUIRE(swipes_in(swipe(controller, 260.0f, 140.0f, 100, luil::pointer_device::pen)).size() == 1u);
    REQUIRE(swipes_in(swipe(controller, 260.0f, 140.0f, 100, luil::pointer_device::mouse)).empty());
}

TEST_CASE("A zoomed page reports only the swipe that starts at its edge", "[zoom][edge]")
{
    luil::interaction_controller controller {};
    // 여덟 배로 키워 가운데를 보고 있다. 왼쪽으로 300을 쓸면 200은 옮겨지고 100이 막힌다 — 끝에 닿은 쓸기는
    // 쪽을 넘기지 않는다.
    controller.set_tree(page_tree(page_config(8.0f)));
    REQUIRE(swipes_in(swipe(controller, 350.0f, 50.0f, 100)).empty());
    // 앱이 다듬어 오른쪽 끝에 선 상태에서 한 번 더 쓸면 알린다.
    controller.set_tree(page_tree(page_config(8.0f, { -200.0f, 0.0f })));
    const auto found { swipes_in(swipe(controller, 300.0f, 200.0f, 100)) };
    REQUIRE(found.size() == 1u);
    REQUIRE(found[0].horizontal == -1);
    // 반대쪽으로는 옮겨지므로 알리지 않는다.
    REQUIRE(swipes_in(swipe(controller, 200.0f, 300.0f, 100)).empty());
}

TEST_CASE("A contact that pinched never reports an edge swipe", "[zoom][edge][pinch]")
{
    luil::interaction_controller controller {};
    controller.set_tree(page_tree(page_config()));
    static_cast<void>(controller.process(luil::pointer_pressed_event { .x = 260.0f, .y = 200.0f, .time = at(0), .device = luil::pointer_device::touch, .pointer_id = 1 }));
    static_cast<void>(controller.process(luil::pointer_pressed_event { .x = 100.0f, .y = 200.0f, .time = at(10), .device = luil::pointer_device::touch, .pointer_id = 2 }));
    static_cast<void>(controller.process(luil::pointer_moved_event { .x = 200.0f, .y = 200.0f, .time = at(40), .device = luil::pointer_device::touch, .pointer_id = 1, .in_contact = true }));
    REQUIRE(swipes_in(controller.process(luil::pointer_released_event { .x = 100.0f, .y = 200.0f, .time = at(50), .device = luil::pointer_device::touch, .pointer_id = 2 })).empty());
    // 남은 손가락이 빠르게 쓸고 떼어도 핀치가 섞인 접촉이다.
    static_cast<void>(controller.process(luil::pointer_moved_event { .x = 120.0f, .y = 200.0f, .time = at(80), .device = luil::pointer_device::touch, .pointer_id = 1, .in_contact = true }));
    REQUIRE(swipes_in(controller.process(luil::pointer_released_event { .x = 60.0f, .y = 200.0f, .time = at(100), .device = luil::pointer_device::touch, .pointer_id = 1 })).empty());
}

TEST_CASE("A view without an edge swipe message measures nothing", "[zoom][edge]")
{
    auto settings { page_config() };
    settings.edge_swipe = {};
    luil::interaction_controller controller {};
    controller.set_tree(page_tree(settings));
    const auto actions { swipe(controller, 260.0f, 140.0f, 100) };
    REQUIRE(swipes_in(actions).empty());
    // 이동 메시지는 지금과 같다.
    REQUIRE(actions.size() == 4u);
    REQUIRE(controller.next_deadline().has_value() == false);
}

namespace {
    // 두 번 탭 확대를 켠 쪽 보기다. 100×100 쪽은 맞춤 상한 1에서 100%가 맞춤이다.
    luil::zoom_view_config tap_config(const float zoom = 1.0f)
    {
        auto settings { page_config(zoom) };
        settings.edge_swipe = {};
        settings.bounds = luil::zoom_bounds::overlap;
        settings.double_tap.enabled = true;
        return settings;
    }

    // 쪽 안에 클릭(값 7)이나 클릭·더블 클릭(값 7·8)이 있는 내용을 담는다.
    std::shared_ptr<const luil::ui_tree> tap_tree(const luil::zoom_view_config& settings, const bool clickable = false, const bool double_click = false)
    {
        auto view { std::make_unique<luil::zoom_view_element>(settings) };
        if (clickable)
        {
            auto item { std::make_unique<content>() };
            item->set_action(luil::ui_trigger::left_click, [](const luil::ui_action_context&) { return std::vector<luil::input_action> { luil::make_app_action(request { .value = 7.0f }) }; });
            if (double_click)
                item->set_action(luil::ui_trigger::double_click, [](const luil::ui_action_context&) { return std::vector<luil::input_action> { luil::make_app_action(request { .value = 8.0f }) }; });
            view->set_content(std::move(item));
        }
        view->arrange({ { 0.0f, 0.0f, 400.0f, 400.0f }, 1.0f });
        return std::make_shared<const luil::ui_tree>(std::move(view));
    }

    // (x, y)를 `start`에 눌러 30ms 뒤 뗀다.
    std::vector<luil::input_action> tap(
        luil::interaction_controller& controller, const float x, const float y, const int start, const std::uint32_t id = 1, const luil::pointer_device device = luil::pointer_device::touch)
    {
        std::vector<luil::input_action> actions { controller.process(luil::pointer_pressed_event { .x = x, .y = y, .time = at(start), .device = device, .pointer_id = id }) };
        for (luil::input_action& action : controller.process(luil::pointer_released_event { .x = x, .y = y, .time = at(start + 30), .device = device, .pointer_id = id }))
            actions.push_back(std::move(action));
        return actions;
    }

    std::vector<request> requests_in(const std::vector<luil::input_action>& actions)
    {
        std::vector<request> found {};
        for (const luil::input_action& action : actions)
            if (const auto* const message { std::get_if<luil::app_message>(&action) }; message != nullptr)
                if (const auto* const value { message->get<request>() }; value != nullptr)
                    found.push_back(*value);
        return found;
    }
}

TEST_CASE("Double tap zoom stays off unless the view asks for it", "[zoom][double_tap]")
{
    auto settings { tap_config() };
    settings.double_tap.enabled = false;
    luil::interaction_controller controller {};
    controller.set_tree(tap_tree(settings));
    REQUIRE(tap(controller, 250.0f, 220.0f, 0).empty());
    REQUIRE(tap(controller, 250.0f, 220.0f, 100).empty());
}

TEST_CASE("Two taps zoom about the tapped point and two more go back to fit", "[zoom][double_tap]")
{
    luil::interaction_controller controller {};
    controller.set_tree(tap_tree(tap_config()));
    // 첫 탭은 아무것도 내지 않는다. 둘째 탭이 탭한 자리를 기준으로 두 배로 키운다.
    REQUIRE(tap(controller, 250.0f, 220.0f, 0).empty());
    const auto zoomed { requests_in(tap(controller, 252.0f, 221.0f, 150)) };
    REQUIRE(zoomed.size() == 1u);
    REQUIRE(zoomed[0].factor == 2.0f);
    REQUIRE(zoomed[0].anchor == luil::zoom_point { 52.0f, 21.0f });

    // 확대 상태에서 두 번 탭하면 맞춤으로 돌아간다 (가운데 기준 비율 뒤 위치 이동 — 맞춤 단추와 같은 메시지).
    controller.set_tree(tap_tree(tap_config(2.0f)));
    REQUIRE(tap(controller, 100.0f, 100.0f, 1000).empty());
    const auto fitted { requests_in(tap(controller, 100.0f, 100.0f, 1100)) };
    REQUIRE(fitted.empty() == false);
    REQUIRE(fitted[0].factor == 0.5f);
    // 셋째 탭은 새 짝의 첫 탭이다.
    REQUIRE(tap(controller, 100.0f, 100.0f, 1200).empty());
}

TEST_CASE("The second tap must land near the first and soon after it", "[zoom][double_tap]")
{
    luil::interaction_controller controller {};
    controller.set_tree(tap_tree(tap_config()));
    // 허용치(12)보다 멀다. 둘째 탭이 새 첫 탭이 되고, 그 곁의 셋째 탭이 짝이다.
    REQUIRE(tap(controller, 200.0f, 200.0f, 0).empty());
    REQUIRE(tap(controller, 220.0f, 200.0f, 100).empty());
    REQUIRE(requests_in(tap(controller, 230.0f, 200.0f, 200)).size() == 1u);

    // 앞 탭을 뗀 뒤 더블 클릭 시간(500ms)을 넘겨 눌렀다.
    REQUIRE(tap(controller, 200.0f, 200.0f, 1000).empty());
    REQUIRE(tap(controller, 200.0f, 200.0f, 1531).empty());
    // 시간 안이면 짝이다.
    REQUIRE(requests_in(tap(controller, 200.0f, 200.0f, 2000)).size() == 1u);
}

TEST_CASE("A pinch or a moving contact is not the first tap", "[zoom][double_tap][pinch]")
{
    luil::interaction_controller controller {};
    controller.set_tree(tap_tree(tap_config()));
    // 두 손가락이 닿았다 떨어졌다 (움직이지 않은 핀치). 그 뒤의 탭은 첫 탭이다.
    static_cast<void>(controller.process(luil::pointer_pressed_event { .x = 150.0f, .y = 200.0f, .time = at(0), .device = luil::pointer_device::touch, .pointer_id = 1 }));
    static_cast<void>(controller.process(luil::pointer_pressed_event { .x = 250.0f, .y = 200.0f, .time = at(10), .device = luil::pointer_device::touch, .pointer_id = 2 }));
    static_cast<void>(controller.process(luil::pointer_released_event { .x = 250.0f, .y = 200.0f, .time = at(40), .device = luil::pointer_device::touch, .pointer_id = 2 }));
    REQUIRE(requests_in(controller.process(luil::pointer_released_event { .x = 150.0f, .y = 200.0f, .time = at(50), .device = luil::pointer_device::touch, .pointer_id = 1 })).empty());
    REQUIRE(tap(controller, 150.0f, 200.0f, 100).empty());
    REQUIRE(requests_in(tap(controller, 150.0f, 200.0f, 200)).size() == 1u);

    // 탭과 탭 사이에 핀치가 들면 짝이 끊긴다.
    REQUIRE(tap(controller, 150.0f, 200.0f, 1000).empty());
    static_cast<void>(controller.process(luil::pointer_pressed_event { .x = 150.0f, .y = 200.0f, .time = at(1100), .device = luil::pointer_device::touch, .pointer_id = 3 }));
    static_cast<void>(controller.process(luil::pointer_pressed_event { .x = 250.0f, .y = 200.0f, .time = at(1110), .device = luil::pointer_device::touch, .pointer_id = 4 }));
    static_cast<void>(controller.process(luil::pointer_released_event { .x = 250.0f, .y = 200.0f, .time = at(1140), .device = luil::pointer_device::touch, .pointer_id = 4 }));
    static_cast<void>(controller.process(luil::pointer_released_event { .x = 150.0f, .y = 200.0f, .time = at(1150), .device = luil::pointer_device::touch, .pointer_id = 3 }));
    REQUIRE(tap(controller, 150.0f, 200.0f, 1200).empty());

    // 끈 접촉(허용치를 넘겨 옮긴 것)도 첫 탭이 아니다.
    REQUIRE(tap(controller, 150.0f, 200.0f, 3000).empty());
    static_cast<void>(controller.process(luil::pointer_pressed_event { .x = 150.0f, .y = 200.0f, .time = at(3100), .device = luil::pointer_device::touch, .pointer_id = 5 }));
    static_cast<void>(controller.process(luil::pointer_moved_event { .x = 190.0f, .y = 200.0f, .time = at(3120), .device = luil::pointer_device::touch, .pointer_id = 5, .in_contact = true }));
    static_cast<void>(controller.process(luil::pointer_released_event { .x = 190.0f, .y = 200.0f, .time = at(3130), .device = luil::pointer_device::touch, .pointer_id = 5 }));
    REQUIRE(tap(controller, 150.0f, 200.0f, 3200).empty());
}

TEST_CASE("A contact that was taken away breaks the pair of taps", "[zoom][double_tap]")
{
    luil::interaction_controller controller {};
    controller.set_tree(tap_tree(tap_config(), true));
    REQUIRE(requests_in(tap(controller, 210.0f, 210.0f, 0)).size() == 1u);
    static_cast<void>(controller.process(luil::pointer_pressed_event { .x = 210.0f, .y = 210.0f, .time = at(60), .device = luil::pointer_device::touch, .pointer_id = 2 }));

    SECTION("시스템 취소")
    {
        static_cast<void>(controller.process(luil::pointer_cancelled_event { .device = luil::pointer_device::touch, .pointer_id = 2 }));
    }

    SECTION("길게 누르기를 끈 설정")
    {
        luil::touch_gesture_config touch {};
        touch.long_press_enabled = false;
        REQUIRE(controller.set_touch_config(touch));
    }

    // 끊긴 접촉 앞의 탭과 뒤의 탭은 짝이 아니다. 뒤의 탭은 내용의 클릭이다.
    const auto after { requests_in(tap(controller, 210.0f, 210.0f, 120, 3)) };
    REQUIRE(after.size() == 1u);
    REQUIRE(after[0].value == 7.0f);
}

TEST_CASE("The first tap still clicks content and its double click comes first", "[zoom][double_tap]")
{
    luil::interaction_controller controller {};
    // 내용(쪽 자리 150~250)의 클릭은 늦추지 않는다. 둘째 탭은 클릭이 아니라 확대다.
    controller.set_tree(tap_tree(tap_config(), true));
    const auto first { requests_in(tap(controller, 200.0f, 200.0f, 0)) };
    REQUIRE(first.size() == 1u);
    REQUIRE(first[0].value == 7.0f);
    const auto second { requests_in(tap(controller, 200.0f, 200.0f, 100)) };
    REQUIRE(second.size() == 1u);
    REQUIRE(second[0].factor == 2.0f);

    // 내용에 더블 클릭이 있으면 그것이 이긴다.
    controller.set_tree(tap_tree(tap_config(), true, true));
    REQUIRE(requests_in(tap(controller, 200.0f, 200.0f, 1000))[0].value == 7.0f);
    const auto double_clicked { requests_in(tap(controller, 200.0f, 200.0f, 1100)) };
    REQUIRE(double_clicked.size() == 1u);
    REQUIRE(double_clicked[0].value == 8.0f);
}

TEST_CASE("A pen keeps its double click and does not zoom", "[zoom][double_tap][pen]")
{
    luil::interaction_controller controller {};
    controller.set_tree(tap_tree(tap_config()));
    REQUIRE(tap(controller, 200.0f, 200.0f, 0, 9, luil::pointer_device::pen).empty());
    REQUIRE(tap(controller, 200.0f, 200.0f, 100, 9, luil::pointer_device::pen).empty());
    // 펜 사이에 낀 터치 탭도 짝을 잇지 않는다.
    REQUIRE(tap(controller, 200.0f, 200.0f, 1000).empty());
    REQUIRE(tap(controller, 200.0f, 200.0f, 1100, 9, luil::pointer_device::pen).empty());
    REQUIRE(tap(controller, 200.0f, 200.0f, 1200).empty());
}

TEST_CASE("Double tap helper zooms from the base and returns to it", "[zoom][double_tap]")
{
    const luil::zoom_point viewport { 400.0f, 400.0f };
    auto settings { tap_config() };
    settings.double_tap.factor = 3.0f;
    settings.maximum_zoom = 2.5f;
    // 기준(맞춤 100%)에서 세 배를 청해도 상한 2.5에서 멈춘다.
    const auto up { requests_in(luil::double_tap_zoom(settings, viewport, { 10.0f, 20.0f })) };
    REQUIRE(up.size() == 1u);
    REQUIRE(up[0].factor == 2.5f);
    REQUIRE(up[0].anchor == luil::zoom_point { 10.0f, 20.0f });
    // 내용 경계가 없으면 기준은 100%다. 다른 배율에서는 100%로 돌아간다.
    settings.content_bounds.reset();
    settings.zoom = 2.0f;
    const auto back { requests_in(luil::double_tap_zoom(settings, viewport, { 10.0f, 20.0f })) };
    REQUIRE(back.size() == 1u);
    REQUIRE(back[0].factor == 0.5f);
    // 잘못된 배수는 보기가 받지 않는다.
    settings.double_tap.factor = 0.0f;
    REQUIRE_THROWS_AS(luil::zoom_view_element { settings }, std::invalid_argument);
}

TEST_CASE("Fitting the width or the height keeps the reading place on the other axis", "[zoom][fit]")
{
    // 폭 100 × 높이 400의 긴 쪽이다. 창 240 정사각, 여백 20이면 폭 맞춤 2배, 높이 맞춤 0.5배다.
    // 지금은 1배이고 내용 (50, 50)이 창 가운데에 있다 (원점은 창 가운데 기준).
    auto settings { config() };
    settings.content_bounds = luil::rect_f { 0.0f, 0.0f, 100.0f, 400.0f };
    settings.origin = { -50.0f, -50.0f };
    const luil::zoom_point viewport { 240.0f, 240.0f };

    SECTION("overlap")
    {
        const auto width { luil::zoom_to_fit(settings, viewport, 20.0f, 4.0f, luil::zoom_fit::width) };
        REQUIRE(width.zoom == 2.0f);
        // 가로는 가운데로, 세로는 읽던 자리(내용 y 50)가 그대로 창 가운데다.
        REQUIRE(width.origin == luil::zoom_point { -100.0f, -100.0f });
        const auto height { luil::zoom_to_fit(settings, viewport, 20.0f, 4.0f, luil::zoom_fit::height) };
        REQUIRE(height.zoom == 0.5f);
        REQUIRE(height.origin == luil::zoom_point { -25.0f, -100.0f });
        // 전체 맞춤은 지금까지와 같다.
        const auto whole { luil::zoom_to_fit(settings, viewport, 20.0f, 4.0f) };
        REQUIRE(whole.zoom == 0.5f);
        REQUIRE(whole.origin == luil::zoom_point { -25.0f, -100.0f });
        // 맞춘 축도 상한으로 자른다.
        REQUIRE(luil::zoom_to_fit(settings, viewport, 20.0f, 1.5f, luil::zoom_fit::width).zoom == 1.5f);
    }

    SECTION("contain")
    {
        // contain은 지금 상태부터 다듬는다. 1배의 세로 400은 창보다 길어 위쪽 끝에 붙고(원점 y -120), 창 가운데의
        // 내용은 y 120이다. 폭 맞춤은 그 자리를 지켜 -240이고, 그것이 다시 빈 곳 없는 범위 안이다.
        settings.bounds = luil::zoom_bounds::contain;
        const auto width { luil::zoom_to_fit(settings, viewport, 20.0f, 4.0f, luil::zoom_fit::width) };
        REQUIRE(width.zoom == 2.0f);
        REQUIRE(width.origin == luil::zoom_point { -100.0f, -240.0f });
        const auto height { luil::zoom_to_fit(settings, viewport, 20.0f, 4.0f, luil::zoom_fit::height) };
        REQUIRE(height.origin == luil::zoom_point { -25.0f, -100.0f });
    }

    SECTION("a low window still fits the width")
    {
        // 높이가 여백 두 배보다 낮아도 폭은 맞춘다. 전체 맞춤은 서지 않는다.
        const luil::zoom_point low { 240.0f, 30.0f };
        REQUIRE(luil::zoom_to_fit(settings, low, 20.0f, 4.0f, luil::zoom_fit::width).zoom == 2.0f);
        REQUIRE(luil::zoom_to_fit(settings, low, 20.0f, 4.0f).zoom == settings.zoom);
        REQUIRE(luil::zoom_to_fit(settings, low, 20.0f, 4.0f, luil::zoom_fit::height).zoom == settings.zoom);
    }
}

TEST_CASE("Fit actions reach the fitted state through zoom then pan", "[zoom][fit]")
{
    auto settings { config() };
    settings.content_bounds = luil::rect_f { 0.0f, 0.0f, 100.0f, 400.0f };
    // 가로가 가운데에서 벗어나 있다. 가운데 기준 확대가 원점을 (-60, -100)으로 옮긴 뒤, 남은 가로 -40만큼 민다.
    settings.origin = { -30.0f, -50.0f };
    const luil::zoom_point viewport { 240.0f, 240.0f };
    const auto actions { luil::zoom_fit_actions(settings, viewport, 20.0f, 4.0f, luil::zoom_fit::width) };
    REQUIRE(actions.size() == 2u);
    REQUIRE(read(actions[0]).factor == 2.0f);
    REQUIRE(read(actions[1]).delta == luil::zoom_point { -40.0f, 0.0f });
    const auto zoomed { luil::zoom_about(settings, viewport, read(actions[0]).factor, read(actions[0]).anchor) };
    settings.zoom = zoomed.zoom;
    settings.origin = zoomed.origin;
    const auto moved { luil::pan_by(settings, viewport, read(actions[1]).delta) };
    REQUIRE(moved.zoom == 2.0f);
    REQUIRE(moved.origin == luil::zoom_point { -100.0f, -100.0f });

    // 이미 그 상태면 할 일이 없다. 경계나 메시지가 없어도 그렇다.
    settings.origin = moved.origin;
    REQUIRE(luil::zoom_fit_actions(settings, viewport, 20.0f, 4.0f, luil::zoom_fit::width).empty());
    settings.pan_by = {};
    REQUIRE(luil::zoom_fit_actions(settings, viewport, 20.0f, 4.0f, luil::zoom_fit::height).empty());
}

namespace {
    // 회전 메시지를 켠 보기다. 나머지는 `config()`와 같다.
    luil::zoom_view_config rotating_config(const float rotation = 0.0f)
    {
        auto settings { config() };
        settings.rotate_by = [](const float degrees, const luil::zoom_point anchor) { return luil::make_app_action(request { .anchor = anchor, .degrees = degrees }); };
        settings.rotation = rotation;
        return settings;
    }

    std::shared_ptr<const luil::ui_tree> rotating_tree(const luil::zoom_view_config& settings)
    {
        auto view { std::make_unique<luil::zoom_view_element>(settings) };
        view->arrange({ { 0.0f, 0.0f, 400.0f, 400.0f }, 1.0f });
        return std::make_shared<const luil::ui_tree>(std::move(view));
    }

    // 두 손가락이 (100, 100)과 (200, 100)에 내려 있는 보기다.
    void press_pair(luil::interaction_controller& controller)
    {
        static_cast<void>(controller.process(press(1, 100.0f)));
        static_cast<void>(controller.process(press(2, 200.0f)));
    }

    void focus_view(luil::interaction_controller& controller)
    {
        static_cast<void>(controller.process(luil::access_focus_event { .target = { luil::ui_element_kind::zoom_view, u8"view" } }));
    }

    // 화면의 점 아래에 있는 내용 좌표다 (`origin + zoom × R(rotation) p`의 역).
    luil::zoom_point content_under(const luil::zoom_view_state& state, const luil::zoom_point screen)
    {
        return luil::rotate_point({ (screen.x - state.origin.x) / state.zoom, (screen.y - state.origin.y) / state.zoom }, -state.rotation);
    }

    int rotations_in(const std::vector<luil::input_action>& actions)
    {
        int count { 0 };
        for (const luil::input_action& action : actions)
            if (read(action).degrees != 0.0f)
                ++count;
        return count;
    }
}

TEST_CASE("Rotating about an anchor keeps the content under it in place", "[zoom][rotate]")
{
    const luil::zoom_point viewport { 400.0f, 400.0f };
    const luil::zoom_point anchors[] { { 0.0f, 0.0f }, { 80.0f, -30.0f }, { -150.0f, 120.0f } };
    for (const float zoom : { 0.5f, 1.0f, 2.5f })
        for (const float rotation : { 0.0f, 30.0f, -120.0f, 170.0f })
            for (const float degrees : { 7.0f, -45.0f, 200.0f, 90.0f })
                for (const luil::zoom_point anchor : anchors)
                {
                    auto settings { config() };
                    settings.zoom = zoom;
                    settings.origin = { 25.0f, -40.0f };
                    settings.rotation = rotation;
                    const luil::zoom_view_state before { luil::zoom_about(settings, viewport, 1.0f, {}) };
                    const luil::zoom_view_state after { luil::rotate_about(settings, viewport, degrees, anchor) };
                    const luil::zoom_point under_before { content_under(before, anchor) };
                    const luil::zoom_point under_after { content_under(after, anchor) };
                    REQUIRE(under_after.x == Catch::Approx(under_before.x).margin(1.0e-2));
                    REQUIRE(under_after.y == Catch::Approx(under_before.y).margin(1.0e-2));
                    REQUIRE(after.zoom == before.zoom);
                    REQUIRE(after.rotation > -180.0f);
                    REQUIRE(after.rotation <= 180.0f);
                }
}

TEST_CASE("Rotation is clockwise and folds into (-180, 180]", "[zoom][rotate]")
{
    const luil::zoom_point viewport { 400.0f, 400.0f };
    auto settings { rotating_config(170.0f) };
    REQUIRE(luil::rotate_about(settings, viewport, 20.0f, {}).rotation == Catch::Approx(-170.0f));
    // 170 - 350 = -180은 180으로 접는다.
    REQUIRE(luil::rotate_about(settings, viewport, -350.0f, {}).rotation == 180.0f);
    settings.rotation = 0.0f;
    REQUIRE(luil::rotate_about(settings, viewport, 180.0f, {}).rotation == 180.0f);
    REQUIRE(luil::rotate_about(settings, viewport, -180.0f, {}).rotation == 180.0f);
    REQUIRE(luil::rotate_about(settings, viewport, 90.0f, {}).rotation == 90.0f);
    REQUIRE(luil::rotate_about(settings, viewport, -90.0f, {}).rotation == -90.0f);
    // 시계 방향이다: 기준점 왼쪽 100에 있던 원점이 기준점 위쪽 100으로 간다.
    const luil::zoom_view_state turned { luil::rotate_about(settings, viewport, 90.0f, { 100.0f, 0.0f }) };
    REQUIRE(turned.origin == luil::zoom_point { 100.0f, -100.0f });
}

TEST_CASE("A turn that is not one leaves the state as it is", "[zoom][rotate]")
{
    const luil::zoom_point viewport { 400.0f, 400.0f };
    auto settings { config() };
    settings.zoom = 2.0f;
    settings.origin = { 10.0f, -20.0f };
    settings.rotation = 33.0f;
    const luil::zoom_view_state current { luil::zoom_about(settings, viewport, 1.0f, {}) };
    const float nan { std::numeric_limits<float>::quiet_NaN() };
    const float infinity { std::numeric_limits<float>::infinity() };
    for (const float degrees : { 0.0f, 360.0f, -720.0f, nan, infinity, -infinity })
    {
        const luil::zoom_view_state same { luil::rotate_about(settings, viewport, degrees, { 5.0f, 5.0f }) };
        REQUIRE(same.zoom == current.zoom);
        REQUIRE(same.origin == current.origin);
        REQUIRE(same.rotation == current.rotation);
    }
    REQUIRE(luil::rotate_about(settings, viewport, 15.0f, { nan, 0.0f }).origin == current.origin);
    REQUIRE(luil::rotate_about(settings, viewport, 15.0f, { 0.0f, infinity }).rotation == current.rotation);
}

TEST_CASE("Rotate point turns about the origin and its inverse comes back", "[zoom][rotate]")
{
    REQUIRE(luil::rotate_point({ 1.0f, 0.0f }, 90.0f) == luil::zoom_point { 0.0f, 1.0f });
    REQUIRE(luil::rotate_point({ 0.0f, 1.0f }, 90.0f) == luil::zoom_point { -1.0f, 0.0f });
    REQUIRE(luil::rotate_point({ 3.0f, -4.0f }, 180.0f) == luil::zoom_point { -3.0f, 4.0f });
    REQUIRE(luil::rotate_point({ 3.0f, -4.0f }, 0.0f) == luil::zoom_point { 3.0f, -4.0f });
    REQUIRE(luil::rotate_point({ 3.0f, -4.0f }, std::numeric_limits<float>::quiet_NaN()) == luil::zoom_point { 3.0f, -4.0f });
    for (const float degrees : { 15.0f, -37.5f, 123.0f, 179.0f })
    {
        const luil::zoom_point back { luil::rotate_point(luil::rotate_point({ 12.0f, -7.0f }, degrees), -degrees) };
        REQUIRE(back.x == Catch::Approx(12.0f).margin(1.0e-4));
        REQUIRE(back.y == Catch::Approx(-7.0f).margin(1.0e-4));
    }
}

TEST_CASE("Rotated bounds enclose the four turned corners", "[zoom][rotate]")
{
    const luil::rect_f page { -50.0f, -25.0f, 100.0f, 50.0f };
    REQUIRE(luil::rotated_bounds(page, 0.0f).x == page.x);
    REQUIRE(luil::rotated_bounds(page, 0.0f).width == page.width);
    REQUIRE(luil::rotated_bounds(page, 360.0f).height == page.height);
    REQUIRE(luil::rotated_bounds(page, std::numeric_limits<float>::infinity()).width == page.width);
    const luil::rect_f quarter { luil::rotated_bounds(page, 90.0f) };
    REQUIRE(quarter.x == -25.0f);
    REQUIRE(quarter.y == -50.0f);
    REQUIRE(quarter.width == 50.0f);
    REQUIRE(quarter.height == 100.0f);
    const luil::rect_f half { luil::rotated_bounds(page, 180.0f) };
    REQUIRE(half.x == -50.0f);
    REQUIRE(half.width == 100.0f);
    const luil::rect_f diagonal { luil::rotated_bounds({ -50.0f, -50.0f, 100.0f, 100.0f }, 45.0f) };
    REQUIRE(diagonal.width == Catch::Approx(141.421f).margin(1.0e-2));
    REQUIRE(diagonal.height == Catch::Approx(141.421f).margin(1.0e-2));
    REQUIRE(diagonal.x == Catch::Approx(-70.711f).margin(1.0e-2));
}

TEST_CASE("The existing helpers keep the rotation and the element reports it folded", "[zoom][rotate]")
{
    auto settings { config() };
    settings.rotation = 45.0f;
    settings.content_bounds = luil::rect_f { -100.0f, -100.0f, 200.0f, 200.0f };
    const luil::zoom_point viewport { 240.0f, 240.0f };
    REQUIRE(luil::zoom_about(settings, viewport, 2.0f, { 10.0f, 10.0f }).rotation == 45.0f);
    REQUIRE(luil::pan_by(settings, viewport, { 5.0f, 5.0f }).rotation == 45.0f);
    REQUIRE(luil::zoom_to_fit(settings, viewport).rotation == 45.0f);
    // 접지 않은 각도는 접어서 돌려준다.
    settings.rotation = 540.0f;
    REQUIRE(luil::zoom_about(settings, viewport, 1.0f, {}).rotation == 180.0f);
    settings.rotation = -90.0f;
    auto view { std::make_unique<luil::zoom_view_element>(settings) };
    view->arrange({ { 0.0f, 0.0f, 240.0f, 240.0f }, 1.0f });
    REQUIRE(view->state().rotation == -90.0f);
    // 접근성이 읽는 값은 각도가 아니라 배율 그대로다.
    REQUIRE(view->accessibility().range == luil::access_range { 0.1f, 10.0f, view->state().zoom });
    // 앞 두 필드만 채운 기존 초기화는 0도다.
    REQUIRE(luil::zoom_view_state { 1.0f, {} }.rotation == 0.0f);
}

TEST_CASE("A zoom view refuses a rotation that is not a number or a step out of range", "[zoom][rotate]")
{
    const float nan { std::numeric_limits<float>::quiet_NaN() };
    const float infinity { std::numeric_limits<float>::infinity() };
    auto settings { config() };
    settings.rotation = nan;
    REQUIRE_THROWS_AS(luil::zoom_view_element { settings }, std::invalid_argument);
    settings.rotation = infinity;
    REQUIRE_THROWS_AS(luil::zoom_view_element { settings }, std::invalid_argument);
    for (const float step : { 0.0f, -15.0f, 180.5f, nan, infinity })
    {
        settings = config();
        settings.rotation_step = step;
        REQUIRE_THROWS_AS(luil::zoom_view_element { settings }, std::invalid_argument);
    }
    settings = config();
    settings.rotation_step = 180.0f;
    REQUIRE_NOTHROW(luil::zoom_view_element { settings });
    settings.rotation = 720.0f;
    REQUIRE_NOTHROW(luil::zoom_view_element { settings });
}

TEST_CASE("A zoom view places its content by the bounds the app gives it", "[zoom][rotate]")
{
    // 돌리지 않은 경계는 {-100, -50, 200, 100}이다. 앱이 90도로 돌린 상자를 주면 내용은 그 상자의 slot을 받는다.
    auto settings { config() };
    settings.rotation = 90.0f;
    settings.content_bounds = luil::rotated_bounds({ -100.0f, -50.0f, 200.0f, 100.0f }, 90.0f);
    auto view { std::make_unique<luil::zoom_view_element>(settings) };
    auto item { std::make_unique<content>() };
    const auto* const observed { item.get() };
    view->set_content(std::move(item));
    view->arrange({ { 0.0f, 0.0f, 400.0f, 400.0f }, 1.0f });
    REQUIRE(observed->bounds().x == 150.0f);
    REQUIRE(observed->bounds().y == 100.0f);
    REQUIRE(observed->bounds().width == 100.0f);
    REQUIRE(observed->bounds().height == 200.0f);
    // 내용 원점의 화면 자리는 slot에서 돌린 경계의 왼쪽 위를 뺀 곳이다: 창 가운데다.
    REQUIRE(observed->bounds().x - settings.content_bounds->x == 200.0f);
    REQUIRE(observed->bounds().y - settings.content_bounds->y == 200.0f);
}

TEST_CASE("A pinch sends pan then zoom then rotation about the same midpoint", "[zoom][pinch][rotate]")
{
    luil::interaction_controller controller {};
    controller.set_tree(rotating_tree(rotating_config()));
    press_pair(controller);
    // 둘째가 (200, 100)에서 (200, 120)으로 가면 선이 atan(0.2) = 11.31도 시계 방향으로 돈다.
    const auto actions { controller.process(move(2, 200.0f, 120.0f)) };
    REQUIRE(actions.size() == 3);
    REQUIRE(read(actions[0]).delta == luil::zoom_point { 0.0f, 10.0f });
    REQUIRE(read(actions[1]).factor == Catch::Approx(1.0198f).margin(1.0e-3));
    REQUIRE(read(actions[2]).degrees == Catch::Approx(11.3099f).margin(1.0e-3));
    REQUIRE(read(actions[2]).anchor == read(actions[1]).anchor);
    REQUIRE(read(actions[2]).anchor == luil::zoom_point { -50.0f, -90.0f });
}

TEST_CASE("Rotation stands only after the angle adds up to the threshold and then sends it whole", "[zoom][pinch][rotate]")
{
    luil::interaction_controller controller {};
    controller.set_tree(rotating_tree(rotating_config()));
    press_pair(controller);
    // 5.71도는 문턱(6도) 밑이다. 확대와 이동은 그대로 나간다.
    auto actions { controller.process(move(2, 200.0f, 110.0f)) };
    REQUIRE(actions.size() == 2);
    REQUIRE(rotations_in(actions) == 0);
    // 쌓은 합이 6.28도가 되는 이벤트가 합 전체를 한 번에 보낸다.
    actions = controller.process(move(2, 200.0f, 111.0f));
    REQUIRE(rotations_in(actions) == 1);
    REQUIRE(read(actions.back()).degrees == Catch::Approx(6.2773f).margin(1.0e-3));
    // 선 뒤에는 이벤트마다 그 이벤트의 각도만 보낸다. atan(0.21) - atan(0.11) = 5.58도다.
    actions = controller.process(move(2, 200.0f, 121.0f));
    REQUIRE(rotations_in(actions) == 1);
    REQUIRE(read(actions.back()).degrees == Catch::Approx(5.5825f).margin(1.0e-3));
    // 반대로 돌면 음수다. 서 있는 동안은 작은 각도도 문턱 없이 나간다.
    actions = controller.process(move(2, 200.0f, 120.0f));
    REQUIRE(read(actions.back()).degrees < 0.0f);
}

TEST_CASE("Angles that cancel before the threshold never send a rotation", "[zoom][pinch][rotate]")
{
    luil::interaction_controller controller {};
    controller.set_tree(rotating_tree(rotating_config()));
    press_pair(controller);
    REQUIRE(rotations_in(controller.process(move(2, 200.0f, 110.0f))) == 0);
    // 반대로 흔들어 합이 0으로 돌아온다. 절댓값을 쌓지 않는다.
    REQUIRE(rotations_in(controller.process(move(2, 200.0f, 100.0f))) == 0);
    // 새로 6.28도를 쌓아야 선다. 앞의 5.71도가 남아 있었다면 12도가 나갔을 것이다.
    const auto actions { controller.process(move(2, 200.0f, 111.0f)) };
    REQUIRE(rotations_in(actions) == 1);
    REQUIRE(read(actions.back()).degrees == Catch::Approx(6.2773f).margin(1.0e-3));
}

TEST_CASE("A line crossing the leftward direction turns by a small angle", "[zoom][pinch][rotate]")
{
    luil::touch_gesture_config touch {};
    touch.minimum_rotation_angle = 1.0f;
    luil::interaction_controller controller {};
    REQUIRE(controller.set_touch_config(touch));
    controller.set_tree(rotating_tree(rotating_config()));
    static_cast<void>(controller.process(press(1, 200.0f)));
    static_cast<void>(controller.process(press(2, 100.0f, 99.0f)));
    // (-100, -1)에서 (-100, 1)로 넘어간다. 358.9도가 아니라 -1.15도다.
    const auto actions { controller.process(move(2, 100.0f, 101.0f)) };
    REQUIRE(rotations_in(actions) == 1);
    REQUIRE(read(actions.back()).degrees == Catch::Approx(-1.1459f).margin(1.0e-3));
}

TEST_CASE("Touches closer than the pinch distance do not add up an angle", "[zoom][pinch][rotate]")
{
    luil::interaction_controller controller {};
    controller.set_tree(rotating_tree(rotating_config()));
    static_cast<void>(controller.process(press(1, 100.0f)));
    static_cast<void>(controller.process(press(2, 110.0f)));
    // 10 논리 픽셀 간격에서 선이 50도 돌아도 쌓지 않는다.
    REQUIRE(rotations_in(controller.process(move(2, 110.0f, 112.0f))) == 0);
    // 간격이 24를 넘은 첫 이동은 이전 간격이 가까워서 새 기준만 선다.
    REQUIRE(rotations_in(controller.process(move(2, 200.0f, 100.0f))) == 0);
    // 이제 둘 다 떨어졌다. 50도가 섞이지 않은 11.31도만 나간다.
    const auto actions { controller.process(move(2, 200.0f, 120.0f)) };
    REQUIRE(rotations_in(actions) == 1);
    REQUIRE(read(actions.back()).degrees == Catch::Approx(11.3099f).margin(1.0e-3));
}

TEST_CASE("Lifting one finger clears the angle and a new second finger starts from zero", "[zoom][pinch][rotate]")
{
    luil::interaction_controller controller {};
    controller.set_tree(rotating_tree(rotating_config()));
    press_pair(controller);
    REQUIRE(rotations_in(controller.process(move(2, 200.0f, 110.0f))) == 0);
    REQUIRE(controller.process(release(1, 100.0f)).empty());
    // 남은 손가락은 이동만 잇는다.
    const auto alone { controller.process(move(2, 210.0f, 110.0f)) };
    REQUIRE(alone.size() == 1);
    REQUIRE(rotations_in(alone) == 0);
    // 새 둘째가 합류한다. 앞의 +5.71도가 남아 있었다면 -6.28도와 합쳐 문턱을 넘지 못했을 것이다.
    static_cast<void>(controller.process(press(3, 110.0f, 110.0f)));
    const auto actions { controller.process(move(3, 110.0f, 121.0f)) };
    REQUIRE(rotations_in(actions) == 1);
    REQUIRE(read(actions.back()).degrees == Catch::Approx(-6.2773f).margin(1.0e-3));
}

TEST_CASE("A view without a rotation message only pinches", "[zoom][pinch][rotate]")
{
    luil::interaction_controller controller {};
    controller.set_tree(rotating_tree(config()));
    press_pair(controller);
    const auto actions { controller.process(move(2, 200.0f, 140.0f)) };
    REQUIRE(actions.size() == 2);
    REQUIRE(rotations_in(actions) == 0);
}

TEST_CASE("Losing the rotation message in the middle of a pinch stops only the rotation", "[zoom][pinch][rotate]")
{
    luil::interaction_controller controller {};
    controller.set_tree(rotating_tree(rotating_config()));
    press_pair(controller);
    REQUIRE(rotations_in(controller.process(move(2, 200.0f, 120.0f))) == 1);
    controller.set_tree(rotating_tree(config()));
    const auto actions { controller.process(move(2, 200.0f, 140.0f)) };
    REQUIRE(actions.size() == 2);
    REQUIRE(rotations_in(actions) == 0);
    // 접촉은 취소되지 않았다.
    REQUIRE(controller.process(move(2, 200.0f, 150.0f)).size() == 2);
}

TEST_CASE("Turning rotation off stops the rotation of the pair in progress and the pinch goes on", "[zoom][pinch][rotate]")
{
    luil::interaction_controller controller {};
    controller.set_tree(rotating_tree(rotating_config()));
    press_pair(controller);
    REQUIRE(rotations_in(controller.process(move(2, 200.0f, 120.0f))) == 1);
    luil::touch_gesture_config touch {};
    touch.rotate_enabled = false;
    REQUIRE(controller.set_touch_config(touch));
    auto actions { controller.process(move(2, 200.0f, 140.0f)) };
    REQUIRE(actions.size() == 2);
    REQUIRE(rotations_in(actions) == 0);
    // 다시 켜도 그 쌍은 되살아나지 않는다.
    REQUIRE(controller.set_touch_config({}));
    actions = controller.process(move(2, 200.0f, 160.0f));
    REQUIRE(actions.size() == 2);
    REQUIRE(rotations_in(actions) == 0);
    // 꺼 둔 채 시작한 쌍도 회전하지 않는다. 핀치는 선다.
    static_cast<void>(controller.cancel_dropped_gestures());
    REQUIRE(controller.set_touch_config(touch));
    press_pair(controller);
    actions = controller.process(move(2, 200.0f, 140.0f));
    REQUIRE(actions.size() == 2);
    REQUIRE(rotations_in(actions) == 0);
    // 핀치를 끄면 지금처럼 두 접촉을 함께 취소한다.
    touch.pinch_enabled = false;
    REQUIRE(controller.set_touch_config(touch));
    REQUIRE(controller.process(move(2, 200.0f, 160.0f)).empty());
}

TEST_CASE("A rejected rotation threshold keeps the settings it found", "[zoom][pinch][rotate]")
{
    luil::touch_gesture_config touch {};
    touch.minimum_rotation_angle = 20.0f;
    luil::interaction_controller controller {};
    REQUIRE(controller.set_touch_config(touch));
    touch.minimum_rotation_angle = 0.0f;
    REQUIRE(controller.set_touch_config(touch) == false);
    touch.minimum_rotation_angle = std::numeric_limits<float>::quiet_NaN();
    REQUIRE(controller.set_touch_config(touch) == false);
    controller.set_tree(rotating_tree(rotating_config()));
    press_pair(controller);
    // 11.31도는 20도 문턱 밑이다.
    REQUIRE(rotations_in(controller.process(move(2, 200.0f, 120.0f))) == 0);
    // 그 위로 돌리면 선다. 쌓은 합은 atan(0.4) = 21.8도다.
    const auto actions { controller.process(move(2, 200.0f, 140.0f)) };
    REQUIRE(rotations_in(actions) == 1);
    REQUIRE(read(actions.back()).degrees == Catch::Approx(21.8014f).margin(1.0e-3));
}

TEST_CASE("Cancellation and a dropped queue take both rotating touches", "[zoom][pinch][rotate]")
{
    for (int cause { 0 }; cause < 2; ++cause)
    {
        luil::interaction_controller controller {};
        controller.set_tree(rotating_tree(rotating_config()));
        press_pair(controller);
        REQUIRE(rotations_in(controller.process(move(2, 200.0f, 120.0f))) == 1);
        if (cause == 0)
            static_cast<void>(controller.cancel_dropped_gestures());
        else
            static_cast<void>(controller.process(luil::pointer_cancelled_event { .device = luil::pointer_device::touch, .pointer_id = 2 }));
        REQUIRE(controller.process(move(2, 200.0f, 140.0f)).empty());
        REQUIRE(controller.process(move(1, 110.0f)).empty());
    }
}

TEST_CASE("Shift with a left or right arrow turns by the step and Shift Home returns to zero", "[zoom][rotate]")
{
    auto settings { rotating_config(40.0f) };
    luil::interaction_controller controller {};
    controller.set_tree(rotating_tree(settings));
    focus_view(controller);
    auto actions { controller.process(luil::key_pressed_event { .key = luil::key_code::arrow_left, .shift = true }) };
    REQUIRE(actions.size() == 1);
    REQUIRE(read(actions[0]).degrees == -15.0f);
    REQUIRE(read(actions[0]).anchor == luil::zoom_point {});
    actions = controller.process(luil::key_pressed_event { .key = luil::key_code::arrow_right, .shift = true });
    REQUIRE(read(actions[0]).degrees == 15.0f);
    actions = controller.process(luil::key_pressed_event { .key = luil::key_code::home, .shift = true });
    REQUIRE(actions.size() == 1);
    REQUIRE(read(actions[0]).degrees == -40.0f);
    // 걸음은 보기가 정한다.
    settings.rotation_step = 30.0f;
    controller.set_tree(rotating_tree(settings));
    focus_view(controller);
    actions = controller.process(luil::key_pressed_event { .key = luil::key_code::arrow_right, .shift = true });
    REQUIRE(read(actions[0]).degrees == 30.0f);
    // 다른 키는 그대로다. Shift 없는 화살표는 이동이고, Shift+위도 이동으로 남는다.
    actions = controller.process(luil::key_pressed_event { .key = luil::key_code::arrow_left });
    REQUIRE(read(actions[0]).delta.x == 32.0f);
    actions = controller.process(luil::key_pressed_event { .key = luil::key_code::arrow_up, .shift = true });
    REQUIRE(read(actions[0]).delta.y == 32.0f);
    // Ctrl이 든 키는 앱 단축키로 남는다.
    REQUIRE(controller.process(luil::key_pressed_event { .key = luil::key_code::arrow_left, .control = true, .shift = true }).empty());
    REQUIRE(controller.process(luil::key_pressed_event { .key = luil::key_code::home, .control = true, .shift = true }).empty());
}

TEST_CASE("Shift Home at zero degrees is taken by the view and sends nothing", "[zoom][rotate]")
{
    const auto view { rotating_tree(rotating_config()) };
    const luil::zoom_source* const source { view->root()->zoom() };
    REQUIRE(source != nullptr);
    REQUIRE(source->rotate_by != nullptr);
    const auto handled { source->on_key(luil::key_pressed_event { .key = luil::key_code::home, .shift = true }) };
    REQUIRE(handled.has_value());
    REQUIRE(handled->empty());
    // Shift 없는 Home은 보기의 것이 아니다.
    REQUIRE(source->on_key(luil::key_pressed_event { .key = luil::key_code::home }).has_value() == false);
}

TEST_CASE("Without a rotation message Shift with an arrow still pans", "[zoom][rotate]")
{
    luil::interaction_controller controller {};
    controller.set_tree(rotating_tree(config()));
    focus_view(controller);
    auto actions { controller.process(luil::key_pressed_event { .key = luil::key_code::arrow_left, .shift = true }) };
    REQUIRE(actions.size() == 1);
    REQUIRE(read(actions[0]).delta.x == 32.0f);
    REQUIRE(read(actions[0]).degrees == 0.0f);
    REQUIRE(controller.process(luil::key_pressed_event { .key = luil::key_code::home, .shift = true }).empty());
}

TEST_CASE("Zoom control buttons are named in the default language and the app can name each of them", "[zoom][default-text]")
{
    auto settings { config() };
    settings.content_bounds = luil::rect_f { 0.0f, 0.0f, 400.0f, 200.0f };
    // 단추의 글이 곧 접근 이름이다. 자식 순서는 축소, 배율 label, 확대, 맞춤이다.
    const auto button_names = [](const luil::zoom_controls_config& controls) {
        const luil::zoom_controls_element element { controls };
        REQUIRE(element.children().size() == 4);
        REQUIRE(element.children()[0]->id().kind == luil::ui_element_kind::zoom_decrease);
        REQUIRE(element.children()[1]->id().kind == luil::ui_element_kind::zoom_label);
        REQUIRE(element.children()[2]->id().kind == luil::ui_element_kind::zoom_increase);
        REQUIRE(element.children()[3]->id().kind == luil::ui_element_kind::zoom_fit);
        return std::vector<std::u8string> { element.children()[0]->accessibility().name, element.children()[2]->accessibility().name, element.children()[3]->accessibility().name };
    };

    luil::zoom_controls_config controls { .view = settings, .viewport = { 240.0f, 240.0f } };
    REQUIRE(button_names(controls) == std::vector<std::u8string> { u8"축소", u8"확대", u8"맞춤" });

    // 영어 앱은 세 칸을 채운다.
    controls.decrease_label = u8"Zoom out";
    controls.increase_label = u8"Zoom in";
    controls.fit_label = u8"Fit";
    REQUIRE(button_names(controls) == std::vector<std::u8string> { u8"Zoom out", u8"Zoom in", u8"Fit" });

    // 칸마다 따로 판정한다. 하나만 덮으면 나머지는 기본이다.
    controls.decrease_label.clear();
    controls.fit_label.clear();
    REQUIRE(button_names(controls) == std::vector<std::u8string> { u8"축소", u8"Zoom in", u8"맞춤" });
    controls.increase_label.clear();
    controls.fit_label = u8"Fit";
    REQUIRE(button_names(controls) == std::vector<std::u8string> { u8"축소", u8"확대", u8"Fit" });
}

TEST_CASE("Zoom controls keep their usual widths at the default text size and widen with the text", "[zoom][font-scale]")
{
    // 시스템 글자 크기 표는 전역이다. test가 중간에 그만두어도 비운다.
    struct font_scale_reset
    {
        ~font_scale_reset()
        {
            static_cast<void>(luil::set_system_font_sizes({}));
        }
    };

    const font_scale_reset reset {};
    // '1'만 글자 크기의 1/4 폭이고 나머지는 절반이다. 숫자마다 폭이 다른 글꼴이다.
    const luil::text_measurer measurer = [](const std::u8string_view text, const float size) {
        float width { 0.0f };
        for (const char8_t letter : text)
            width += letter == u8'1' ? size * 0.25f : size * 0.5f;
        return width;
    };
    auto settings { config() };
    settings.maximum_zoom = 111.0f;
    settings.content_bounds = luil::rect_f { 0.0f, 0.0f, 400.0f, 200.0f };
    const luil::measure_context measure { .scale = 1.0f, .measurer = &measurer };
    const auto widths = [&](const float zoom, const float slot, const float scale = 1.0f) {
        settings.zoom = zoom;
        luil::zoom_controls_element controls { { .view = settings, .decrease_label = u8"Zoom out", .increase_label = u8"In", .fit_label = u8"Fit" } };
        controls.arrange({ .slot = { 0.0f, 0.0f, slot, 32.0f }, .scale = scale, .measurer = &measurer });
        std::vector<float> result {};
        for (const auto& child : controls.children())
            result.push_back(child->bounds().width);
        return result;
    };
    const auto wanted = [&] {
        const luil::zoom_controls_element controls { { .view = settings, .decrease_label = u8"Zoom out", .increase_label = u8"In", .fit_label = u8"Fit" } };
        return controls.preferred_size(measure, 1000.0f).value_or(luil::size_f {});
    };

    REQUIRE(widths(1.0f, 400.0f) == std::vector<float> { 56.0f, 64.0f, 56.0f, 56.0f });
    REQUIRE(widths(1.0f, 800.0f, 2.0f) == std::vector<float> { 112.0f, 128.0f, 112.0f, 112.0f });
    REQUIRE(widths(1.0f, 122.0f) == std::vector<float> { 28.0f, 32.0f, 28.0f, 28.0f });
    REQUIRE(wanted().width == 244.0f);

    // 글자가 두 배면 가장 긴 값(다섯 자리와 %)은 글자 24의 절반이 여섯, 72다. 값이 바뀌어도 폭이 같다.
    //  - 짧은 글의 단추는 단추가 바라는 폭(64)이고, 긴 글의 단추도 글자가 커진 비율(112)을 넘지 않는다.
    REQUIRE(luil::set_system_font_sizes({ 0.0f, 2.0f }));
    const std::vector<float> large { widths(1.0f, 400.0f) };
    REQUIRE(large[1] == 72.0f);
    REQUIRE(large[0] == 112.0f);
    REQUIRE(large[2] >= 56.0f);
    REQUIRE(large[2] < 112.0f);
    REQUIRE(widths(111.0f, 400.0f) == large);
    REQUIRE(wanted().width == Catch::Approx(large[0] + large[1] + large[2] + large[3] + 12.0f));

    // 1배의 폭만 받으면 값의 폭을 지키고 단추가 남은 자리를 나눈다.
    const std::vector<float> tight { widths(1.0f, 244.0f) };
    REQUIRE(tight[1] == 72.0f);
    REQUIRE(tight[0] + tight[1] + tight[2] + tight[3] + 12.0f == Catch::Approx(244.0f));
}

TEST_CASE("Zoom controls write the percent without a decimal point in a comma decimal locale", "[zoom]")
{
    // C 로캘은 process 전체의 것이라 끝나면 되돌린다.
    struct numeric_locale
    {
        std::string previous { std::setlocale(LC_NUMERIC, nullptr) };

        ~numeric_locale()
        {
            static_cast<void>(std::setlocale(LC_NUMERIC, previous.c_str()));
        }
    };

    const numeric_locale restore {};
    if (std::setlocale(LC_NUMERIC, "de-DE") == nullptr && std::setlocale(LC_NUMERIC, "de_DE.UTF-8") == nullptr)
        SKIP("No comma decimal locale");
    if (std::to_string(1.5).find(',') == std::string::npos)
        SKIP("The locale does not change the decimal point");

    auto settings { config() };
    settings.zoom = 1.256f;
    const luil::zoom_controls_element element { { .view = settings } };
    REQUIRE(element.children()[1]->accessibility().name == u8"126%");
}

TEST_CASE("Zoom controls without content bounds leave the fit label unused and keep the other buttons named", "[zoom][default-text]")
{
    auto settings { config() };
    luil::zoom_controls_config controls { .view = settings, .decrease_label = u8"Zoom out", .increase_label = u8"Zoom in" };
    const luil::zoom_controls_element element { controls };
    // 맞춤은 내용 경계를 받은 때만 선다. 칸을 채워도 단추가 늘지 않는다.
    REQUIRE(element.children().size() == 3);
    REQUIRE(element.children()[0]->accessibility().name == u8"Zoom out");
    REQUIRE(element.children()[2]->accessibility().name == u8"Zoom in");
    REQUIRE(element.children()[0]->accessibility().role == luil::access_role::button);
}

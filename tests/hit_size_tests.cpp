#include "luil/theme/ui_style.h"
#include "luil/app/menu_popup.h"
#include "luil/ui/accessibility.h"
#include "luil/ui/app_message.h"
#include "luil/ui/dialog_elements.h"
#include "luil/ui/menu_element.h"
#include "luil/ui/root_element.h"
#include "luil/ui/scrollbar_element.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_interaction.h"
#include "luil/ui/ui_tree.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace {
    using namespace std::chrono_literals;

    constexpr luil::ui_element_kind part_kind { luil::application_element_kind(40) };

    // 자리를 손으로 준 요소다. 배치 사슬 없이 겹침과 자르기를 짓는다.
    class part final : public luil::ui_element
    {
    public:
        part(std::u8string owner, const luil::rect_f& box)
            : ui_element { luil::ui_element_id { part_kind, std::move(owner) } }
        {
            set_bounds(box);
        }

        part& put(std::unique_ptr<part> child)
        {
            part& placed { *child };
            add_child(std::move(child));
            return placed;
        }

        part& put(std::u8string owner, const luil::rect_f& box)
        {
            return put(std::make_unique<part>(std::move(owner), box));
        }

        part& press()
        {
            set_action(luil::ui_trigger::left_click, [](const luil::ui_action_context&) { return std::vector<luil::input_action> {}; });
            return *this;
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }

        [[nodiscard]] luil::access_info accessibility() const override
        {
            return { .role = action(luil::ui_trigger::left_click) != nullptr ? luil::access_role::button : luil::access_role::none, .name = id().owner };
        }
    };

    [[nodiscard]] luil::ui_metrics metrics_of(const float minimum)
    {
        luil::ui_metrics metrics {};
        metrics.controls.min_hit_size = minimum;
        return metrics;
    }

    [[nodiscard]] luil::ui_tree tree_of(std::unique_ptr<part> root, const float minimum = 44.0f, const float scale = 1.0f)
    {
        const luil::ui_metrics metrics { metrics_of(minimum) };
        return luil::ui_tree { std::move(root), {}, scale, &metrics };
    }

    [[nodiscard]] std::u8string owner_at(const luil::ui_tree& tree, const float x, const float y)
    {
        const luil::ui_element* const hit { tree.hit_test(x, y) };
        return hit != nullptr ? hit->id().owner : std::u8string {};
    }

    [[nodiscard]] std::unique_ptr<part> page()
    {
        return std::make_unique<part>(u8"page", luil::rect_f { 0.0f, 0.0f, 400.0f, 300.0f });
    }
}

TEST_CASE("A small target answers up to the minimum size on its short axes only", "[ui][hit-size]")
{
    auto root { page() };
    root->put(u8"dot", { 100.0f, 100.0f, 20.0f, 20.0f }).press();
    root->put(u8"bar", { 200.0f, 100.0f, 100.0f, 20.0f }).press();
    root->put(u8"label", { 100.0f, 200.0f, 20.0f, 20.0f });
    const luil::ui_tree tree { tree_of(std::move(root)) };

    // 20은 양쪽으로 12씩 넓어져 44다.
    REQUIRE(owner_at(tree, 88.0f, 88.0f) == u8"dot");
    REQUIRE(owner_at(tree, 131.0f, 131.0f) == u8"dot");
    REQUIRE(owner_at(tree, 87.0f, 110.0f).empty());
    REQUIRE(owner_at(tree, 110.0f, 132.0f).empty());
    REQUIRE(owner_at(tree, 250.0f, 89.0f) == u8"bar");
    REQUIRE(owner_at(tree, 199.0f, 110.0f).empty());
    REQUIRE(owner_at(tree, 110.0f, 210.0f).empty());
}

TEST_CASE("Zero keeps the drawn areas", "[ui][hit-size]")
{
    auto root { page() };
    root->put(u8"dot", { 100.0f, 100.0f, 20.0f, 20.0f }).press();
    const luil::ui_tree tree { tree_of(std::move(root), 0.0f) };
    REQUIRE(owner_at(tree, 100.0f, 100.0f) == u8"dot");
    REQUIRE(owner_at(tree, 99.0f, 100.0f).empty());
}

TEST_CASE("The nearest drawn area wins between widened neighbors", "[ui][hit-size]")
{
    auto root { page() };
    root->put(u8"left", { 100.0f, 100.0f, 20.0f, 20.0f }).press();
    root->put(u8"right", { 130.0f, 100.0f, 20.0f, 20.0f }).press();
    root->put(u8"under", { 200.0f, 100.0f, 20.0f, 20.0f }).press();
    root->put(u8"over", { 200.0f, 100.0f, 20.0f, 20.0f }).press();
    const luil::ui_tree tree { tree_of(std::move(root)) };

    REQUIRE(owner_at(tree, 124.0f, 110.0f) == u8"left");
    REQUIRE(owner_at(tree, 126.0f, 110.0f) == u8"right");
    // 같은 거리면 위에 그려진 쪽이다.
    REQUIRE(owner_at(tree, 125.0f, 110.0f) == u8"right");
    REQUIRE(owner_at(tree, 195.0f, 110.0f) == u8"over");
    // 그려진 자리는 이웃이 넓어져도 빼앗기지 않는다.
    REQUIRE(owner_at(tree, 119.0f, 110.0f) == u8"left");
    REQUIRE(owner_at(tree, 130.0f, 110.0f) == u8"right");
}

TEST_CASE("A part inside a pressable row widens over the row but not over other surfaces", "[ui][hit-size]")
{
    auto root { page() };
    part& row { root->put(u8"row", { 0.0f, 100.0f, 400.0f, 60.0f }).press() };
    row.put(u8"close", { 370.0f, 120.0f, 20.0f, 20.0f }).press();
    root->put(u8"next", { 0.0f, 160.0f, 400.0f, 60.0f }).press();
    // 위에 뜬 판이 행의 오른쪽 끝을 덮는다.
    root->put(u8"panel", { 392.0f, 0.0f, 8.0f, 300.0f }).set_hit_opaque(true);
    const luil::ui_tree tree { tree_of(std::move(root)) };

    REQUIRE(owner_at(tree, 360.0f, 130.0f) == u8"close");
    REQUIRE(owner_at(tree, 350.0f, 130.0f) == u8"row");
    REQUIRE(owner_at(tree, 393.0f, 130.0f) == u8"panel");
    REQUIRE(owner_at(tree, 380.0f, 161.0f) == u8"next");
}

TEST_CASE("Widened areas stay inside the clip and the surface", "[ui][hit-size]")
{
    auto root { std::make_unique<part>(u8"page", luil::rect_f { 50.0f, 50.0f, 300.0f, 200.0f }) };
    root->put(u8"edge", { 50.0f, 60.0f, 20.0f, 20.0f }).press();
    part& view { root->put(u8"view", { 100.0f, 100.0f, 100.0f, 100.0f }) };
    view.set_clip_children(true);
    view.put(u8"half", { 110.0f, 190.0f, 20.0f, 20.0f }).press();
    view.put(u8"gone", { 160.0f, 205.0f, 20.0f, 20.0f }).press();
    view.put(u8"empty", { 150.0f, 120.0f, 0.0f, 20.0f }).press();
    const luil::ui_tree tree { tree_of(std::move(root)) };

    REQUIRE(owner_at(tree, 50.0f, 82.0f) == u8"edge");
    REQUIRE(owner_at(tree, 49.0f, 70.0f).empty());
    REQUIRE(owner_at(tree, 120.0f, 180.0f) == u8"half");
    REQUIRE(owner_at(tree, 120.0f, 201.0f).empty());
    // 완전히 잘린 것과 크기가 없는 것은 눌리지 않는다.
    REQUIRE(owner_at(tree, 170.0f, 199.0f).empty());
    REQUIRE(owner_at(tree, 151.0f, 130.0f).empty());
}

TEST_CASE("A button drawn at the built-in size answers over the platform press area", "[ui][hit-size][control-sizes]")
{
    constexpr float drawn { luil::default_control_sizes().control_height };
    for (const auto& [platform, side] : { std::pair { luil::control_platform::ios, 44.0f }, std::pair { luil::control_platform::android, 48.0f } })
    {
        CAPTURE(side);
        auto root { page() };
        root->put(u8"button", { 100.0f, 100.0f, 120.0f, drawn }).press();
        const luil::ui_tree tree { tree_of(std::move(root), luil::min_hit_size_of(luil::default_control_sizes(), platform)) };

        // 그림은 그대로이고, 모자란 높이를 위아래로 반씩 넓힌다.
        const float grown { (side - drawn) / 2.0f };
        REQUIRE(tree.find(luil::ui_element_id { part_kind, u8"button" })->bounds().height == drawn);
        REQUIRE(owner_at(tree, 160.0f, 100.0f - grown) == u8"button");
        REQUIRE(owner_at(tree, 160.0f, 100.0f + drawn + grown - 0.5f) == u8"button");
        REQUIRE(owner_at(tree, 160.0f, 99.5f - grown).empty());
        REQUIRE(owner_at(tree, 160.0f, 100.0f + drawn + grown + 0.5f).empty());
        // 이미 넓은 가로는 넓히지 않는다.
        REQUIRE(owner_at(tree, 99.0f, 110.0f).empty());
    }

    auto root { page() };
    root->put(u8"button", { 100.0f, 100.0f, 120.0f, drawn }).press();
    const luil::ui_tree tree { tree_of(std::move(root), luil::min_hit_size_of(luil::default_control_sizes(), luil::control_platform::desktop)) };
    REQUIRE(owner_at(tree, 160.0f, 99.0f).empty());
}

TEST_CASE("Stacked rows keep the presses on their own drawn area and only the ends widen outward", "[ui][hit-size][control-sizes]")
{
    constexpr float top { 100.0f };
    const std::vector<std::u8string> owners { u8"first", u8"second", u8"third", u8"last" };
    for (const float row : { luil::default_control_sizes().row_height, luil::default_control_sizes().menu_item_height })
        for (const bool clipped : { false, true })
        {
            CAPTURE(row, clipped);
            auto root { page() };
            const float bottom { top + row * static_cast<float>(owners.size()) };
            part& list { root->put(u8"list", { 0.0f, top, 400.0f, bottom - top }) };
            list.set_clip_children(clipped);
            for (std::size_t index { 0 }; index < owners.size(); ++index)
                list.put(owners[index], { 0.0f, top + row * static_cast<float>(index), 400.0f, row }).press();
            const luil::ui_tree tree { tree_of(std::move(root), luil::min_hit_size_of(luil::default_control_sizes(), luil::control_platform::android)) };

            // 위 끝, 가운데, 아래 끝의 어디를 눌러도 이웃이 빼앗지 않는다.
            for (std::size_t index { 0 }; index < owners.size(); ++index)
            {
                const float row_top { top + row * static_cast<float>(index) };
                for (const float inside : { 0.0f, 0.5f, row / 2.0f, row - 0.5f })
                {
                    CAPTURE(index, inside);
                    CHECK(owner_at(tree, 200.0f, row_top + inside) == owners[index]);
                }
            }

            // 바깥은 맨 위와 맨 아래 줄의 것이다. 잘라 그리는 부모는 제 상자 밖의 누름을 받지 않는다.
            const float grown { (48.0f - row) / 2.0f };
            CHECK(owner_at(tree, 200.0f, top - grown + 0.5f) == (clipped ? std::u8string {} : owners.front()));
            CHECK(owner_at(tree, 200.0f, bottom + grown - 0.5f) == (clipped ? std::u8string {} : owners.back()));
            CHECK(owner_at(tree, 200.0f, top - grown - 0.5f).empty());
            CHECK(owner_at(tree, 200.0f, bottom + grown + 0.5f).empty());
        }
}

TEST_CASE("Hidden, disabled and opted-out elements are not widened", "[ui][hit-size]")
{
    auto root { page() };
    root->put(u8"hidden", { 20.0f, 100.0f, 20.0f, 20.0f }).press().set_visible(false);
    root->put(u8"disabled", { 100.0f, 100.0f, 20.0f, 20.0f }).press().set_enabled(false);
    root->put(u8"exact", { 200.0f, 100.0f, 20.0f, 20.0f }).press().set_hit_expandable(false);
    root->put(u8"tip", { 300.0f, 100.0f, 20.0f, 20.0f }).set_tooltip(u8"tip");
    const luil::ui_tree tree { tree_of(std::move(root)) };

    REQUIRE(owner_at(tree, 15.0f, 110.0f).empty());
    REQUIRE(owner_at(tree, 95.0f, 110.0f).empty());
    REQUIRE(owner_at(tree, 105.0f, 110.0f) == u8"disabled");
    REQUIRE(owner_at(tree, 195.0f, 110.0f).empty());
    REQUIRE(owner_at(tree, 205.0f, 110.0f) == u8"exact");
    REQUIRE(owner_at(tree, 295.0f, 110.0f).empty());
}

TEST_CASE("A press on a disabled row does not reach its widened neighbor", "[ui][hit-size]")
{
    auto root { page() };
    root->put(u8"first", { 0.0f, 100.0f, 400.0f, 20.0f }).press();
    // 꺼지면서 액션까지 비운 행이다.
    root->put(u8"disabled", { 0.0f, 120.0f, 400.0f, 20.0f }).set_enabled(false);
    const luil::ui_tree tree { tree_of(std::move(root)) };

    REQUIRE(owner_at(tree, 50.0f, 95.0f) == u8"first");
    REQUIRE(owner_at(tree, 50.0f, 125.0f).empty());
}

TEST_CASE("A disabled element does not narrow what is drawn over it", "[ui][hit-size]")
{
    for (const bool trapped : { false, true })
    {
        CAPTURE(trapped);
        auto root { page() };
        // 액션까지 비운 꺼진 바탕과, 액션을 든 채 꺼진 행이다.
        root->put(u8"field", { 0.0f, 0.0f, 400.0f, 125.0f }).set_enabled(false);
        root->put(u8"row", { 0.0f, 125.0f, 400.0f, 175.0f }).press().set_enabled(false);
        part& panel { root->put(u8"panel", { 100.0f, 80.0f, 200.0f, 100.0f }) };
        panel.set_hit_opaque(true);
        panel.set_focus_trap(trapped);
        panel.put(u8"close", { 250.0f, 120.0f, 20.0f, 20.0f }).press();
        // 판 안의 꺼진 자리는 판 안의 이웃을 그대로 막는다.
        panel.put(u8"off", { 270.0f, 120.0f, 20.0f, 20.0f }).set_enabled(false);
        const luil::ui_tree tree { tree_of(std::move(root)) };

        REQUIRE(owner_at(tree, 245.0f, 122.0f) == u8"close");
        REQUIRE(owner_at(tree, 245.0f, 130.0f) == u8"close");
        REQUIRE(owner_at(tree, 275.0f, 130.0f) == u8"panel");
        REQUIRE(owner_at(tree, 150.0f, 130.0f) == u8"panel");
        REQUIRE(owner_at(tree, 50.0f, 130.0f) == u8"row");
    }
}

TEST_CASE("A disabled row beside a trap that covers nothing keeps its own area", "[ui][hit-size]")
{
    auto root { page() };
    root->put(u8"disabled", { 0.0f, 120.0f, 400.0f, 20.0f }).set_enabled(false);
    // 표의 칸 편집기처럼 초점만 가두고 뒤를 덮지 않는다.
    part& editor { root->put(u8"editor", { 100.0f, 100.0f, 100.0f, 20.0f }) };
    editor.set_focus_trap(true);
    editor.put(u8"clear", { 180.0f, 100.0f, 20.0f, 20.0f }).press();
    const luil::ui_tree tree { tree_of(std::move(root)) };

    REQUIRE(owner_at(tree, 190.0f, 95.0f) == u8"clear");
    REQUIRE(owner_at(tree, 190.0f, 125.0f).empty());
}

TEST_CASE("Only the trapped surface widens while a modal is up", "[ui][hit-size]")
{
    auto root { page() };
    root->put(u8"outside", { 100.0f, 100.0f, 20.0f, 20.0f }).press();
    part& dialog { root->put(u8"dialog", { 200.0f, 80.0f, 150.0f, 100.0f }) };
    dialog.set_focus_trap(true);
    dialog.put(u8"inside", { 250.0f, 120.0f, 20.0f, 20.0f }).press();
    const luil::ui_tree tree { tree_of(std::move(root)) };

    REQUIRE(owner_at(tree, 95.0f, 110.0f).empty());
    REQUIRE(owner_at(tree, 105.0f, 110.0f) == u8"outside");
    REQUIRE(owner_at(tree, 245.0f, 130.0f) == u8"inside");
}

TEST_CASE("The minimum follows the scale and the style of the arrangement", "[ui][hit-size]")
{
    const auto style_of = [](const float minimum) {
        auto style { std::make_shared<luil::ui_style>(luil::default_ui_style()) };
        style->metrics.controls.min_hit_size = minimum;
        return style;
    };
    const auto build = [] {
        auto root { page() };
        root->put(u8"dot", { 100.0f, 100.0f, 40.0f, 40.0f }).press();
        return root;
    };
    // 배율 2에서 40 물리 픽셀은 논리 20이다. 24씩 넓어져 물리 88이 된다.
    REQUIRE(owner_at(tree_of(build(), 44.0f, 2.0f), 77.0f, 120.0f) == u8"dot");
    REQUIRE(owner_at(tree_of(build(), 44.0f, 2.0f), 75.0f, 120.0f).empty());

    // tree를 짓는 함수는 배율과 스타일을 넘긴다. 치수만 준 배치도 같다.
    const luil::rect_f slot { 0.0f, 0.0f, 400.0f, 300.0f };
    const luil::ui_metrics metrics { metrics_of(44.0f) };
    REQUIRE(owner_at(luil::make_arranged_tree(build(), slot, 2.0f, {}, style_of(44.0f)), 77.0f, 120.0f) == u8"dot");
    REQUIRE(owner_at(luil::make_arranged_tree(build(), slot, 2.0f, {}, &metrics), 77.0f, 120.0f) == u8"dot");
    REQUIRE(owner_at(luil::make_arranged_tree(build(), slot, 2.0f, {}, style_of(0.0f)), 99.0f, 120.0f).empty());

    // 뿌리를 손으로 배치한 앱은 아무것도 더 넘기지 않아도 같은 배율과 치수를 받는다.
    const auto by_hand = [&](const std::shared_ptr<const luil::ui_style>& arranged, const std::shared_ptr<const luil::ui_style>& carried) {
        auto root { std::make_unique<luil::root_element>() };
        root->arrange({ .slot = slot, .scale = 2.0f, .style = arranged.get() });
        root->add(build());
        return luil::ui_tree { std::move(root), carried };
    };
    REQUIRE(owner_at(by_hand(style_of(44.0f), {}), 77.0f, 120.0f) == u8"dot");
    REQUIRE(owner_at(by_hand(style_of(0.0f), {}), 99.0f, 120.0f).empty());
    // tree에 실은 스타일이 앞선다.
    REQUIRE(owner_at(by_hand(style_of(0.0f), style_of(44.0f)), 77.0f, 120.0f) == u8"dot");

    // 아무것도 주지 않으면 이 플랫폼의 기본이다.
    const bool widened { luil::min_hit_size_of(luil::default_ui_style().metrics.controls) > 0.0f };
    REQUIRE((owner_at(by_hand({}, {}), 98.0f, 120.0f) == u8"dot") == widened);
    REQUIRE((owner_at(luil::ui_tree { build() }, 98.0f, 120.0f) == u8"dot") == widened);
}

TEST_CASE("Input buttons are pressed over the field and scrollbars keep their own width", "[ui][hit-size][text-input]")
{
    const luil::ui_metrics metrics { metrics_of(44.0f) };
    const auto factory = [](float) { return luil::input_action { luil::app_message { 0 } }; };
    luil::text_input_config config {};
    config.clear = [](const luil::ui_action_context&) { return std::vector<luil::input_action> {}; };
    auto root { std::make_unique<luil::root_element>() };
    root->arrange({ .slot = { 0.0f, 0.0f, 400.0f, 300.0f }, .metrics = &metrics });
    auto input { std::make_unique<luil::text_input_element>(luil::ui_element_id { part_kind, u8"input" }, luil::text_input_view {}, config) };
    input->arrange({ .slot = { 0.0f, 0.0f, 200.0f, 28.0f }, .metrics = &metrics });
    const luil::rect_f clear { input->children()[0]->bounds() };
    root->add(std::move(input));
    auto bar { std::make_unique<luil::scrollbar_element>(luil::ui_element_id { part_kind, u8"bar" }, luil::scrollbar_config { .scroll = factory, .content_height = 400.0f, .viewport_height = 100.0f }) };
    bar->arrange({ .slot = { 380.0f, 0.0f, 14.0f, 300.0f }, .metrics = &metrics });
    root->add(std::move(bar));
    const luil::ui_tree tree { std::move(root) };

    const luil::ui_element* const input_hit { tree.hit_test(clear.x - 5.0f, 14.0f) };
    REQUIRE(input_hit != nullptr);
    REQUIRE(input_hit->bounds() == clear);
    REQUIRE(owner_at(tree, 20.0f, 14.0f) == u8"input");
    // 막대 옆에서 시작한 손가락 밀기는 내용의 것이다.
    REQUIRE(owner_at(tree, 385.0f, 100.0f) == u8"bar");
    REQUIRE(tree.hit_test(375.0f, 100.0f) == nullptr);
}

TEST_CASE("A widened area carries the press through to the action for a mouse and a finger", "[ui][interaction][hit-size]")
{
    struct pressed_part
    {
        std::u8string owner {};
    };
    const auto start { std::chrono::steady_clock::time_point {} + 1s };
    const auto reports = [](part& target) {
        target.set_action(luil::ui_trigger::left_click, [owner = target.id().owner](const luil::ui_action_context&) {
            return std::vector<luil::input_action> { luil::input_action { luil::app_message { pressed_part { owner } } } };
        });
    };
    const auto click = [&](const luil::pointer_device device, const float x, const float y) {
        auto root { page() };
        reports(root->put(u8"dot", { 100.0f, 100.0f, 20.0f, 20.0f }));
        reports(root->put(u8"near", { 130.0f, 100.0f, 20.0f, 20.0f }));
        part& row { root->put(u8"row", { 0.0f, 200.0f, 400.0f, 60.0f }) };
        reports(row);
        reports(row.put(u8"close", { 300.0f, 220.0f, 20.0f, 20.0f }));
        luil::interaction_controller controller {};
        controller.set_tree(std::make_shared<const luil::ui_tree>(tree_of(std::move(root))));

        luil::pointer_pressed_event press { x, y, luil::pointer_button::left, start };
        press.device = device;
        luil::pointer_released_event release { x, y, luil::pointer_button::left, start + 50ms };
        release.device = device;
        std::vector<luil::input_action> actions { controller.process(press) };
        for (luil::input_action& action : controller.process(release))
            actions.push_back(std::move(action));

        std::u8string owners {};
        for (const luil::input_action& action : actions)
            if (const auto* const message { std::get_if<luil::app_message>(&action) }; message != nullptr)
                if (const auto* const sent { message->get<pressed_part>() }; sent != nullptr)
                    owners += sent->owner + u8";";
        return owners;
    };
    for (const luil::pointer_device device : { luil::pointer_device::mouse, luil::pointer_device::touch })
    {
        CAPTURE(device);
        REQUIRE(click(device, 90.0f, 90.0f) == u8"dot;");
        // 겹친 곳은 그려진 자리가 가까운 쪽이다.
        REQUIRE(click(device, 124.0f, 110.0f) == u8"dot;");
        REQUIRE(click(device, 126.0f, 110.0f) == u8"near;");
        // 행 안의 부품은 행보다 앞서고, 넓힌 자리 밖은 행의 것이다.
        REQUIRE(click(device, 290.0f, 230.0f) == u8"close;");
        REQUIRE(click(device, 280.0f, 230.0f) == u8"row;");
        REQUIRE(click(device, 60.0f, 60.0f).empty());
    }
}

TEST_CASE("A popup tree widens by its own display scale", "[ui][hit-size][menu]")
{
    auto style { std::make_shared<luil::ui_style>(luil::default_ui_style()) };
    style->metrics.controls = luil::desktop_control_sizes();
    style->metrics.controls.min_hit_size = 44.0f;
    luil::menu_config menu {};
    menu.owner = u8"menu";
    menu.items.push_back({ .key = u8"first", .label = u8"First" });
    menu.select = [](const std::u8string&) { return luil::input_action { luil::app_message { 0 } }; };
    luil::menu_popup_config config {};
    config.id = u8"popup";
    config.width = 200.0f;
    config.scale = 2.0f;
    config.style = style;
    const luil::ui_popup popup { luil::make_menu_popup(std::move(menu), config) };
    // 항목은 물리 52라 배율을 모르면 넓히지 않는다. 배율 2에서는 88까지 넓어져 위 여백(물리 8)도 항목의 것이다.
    const luil::ui_element* const hit { popup.tree->hit_test(200.0f, 2.0f) };
    REQUIRE(hit != nullptr);
    REQUIRE(hit->id().kind == luil::ui_element_kind::menu_item);
}

TEST_CASE("Widening leaves cursor hiding and covered access alone", "[ui][hit-size][accessibility]")
{
    const auto build = [](const float minimum) {
        auto root { page() };
        part& canvas { root->put(u8"canvas", { 0.0f, 0.0f, 200.0f, 200.0f }).press() };
        canvas.set_cursor_idle_hide(500ms);
        root->put(u8"tool", { 201.0f, 100.0f, 20.0f, 20.0f }).press();
        root->put(u8"covered", { 300.0f, 20.0f, 20.0f, 20.0f }).press();
        part& modal { root->put(u8"modal", { 280.0f, 0.0f, 120.0f, 100.0f }) };
        modal.set_hit_opaque(true);
        modal.set_focus_trap(true);
        return tree_of(std::move(root), minimum);
    };
    for (const float minimum : { 0.0f, 44.0f })
    {
        const luil::ui_tree tree { build(minimum) };
        CAPTURE(minimum);
        // 캔버스의 그려진 자리는 이웃한 도구가 넓어져도 캔버스의 것이다.
        REQUIRE(tree.cursor_idle_hide_at(199.0f, 110.0f) == 500ms);
        REQUIRE(luil::access_reachable(tree, { part_kind, u8"tool" }));
        REQUIRE_FALSE(luil::access_reachable(tree, { part_kind, u8"covered" }));
    }
}

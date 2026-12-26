#include "macos/accessibility_macos.h"

#include "luil/ui/accessibility.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_tree.h"
#include "macos/macos_text.h"
#include "text_languages_guard.h"

#include <catch2/catch_test_macros.hpp>

#import <AppKit/AppKit.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

// VoiceOver가 묻는 요소를 창 없이 만들어 되읽는다 (src/macos/accessibility_macos.mm). 역할 표와 값 번역은
// macos_accessibility_tests.cpp가 본다. 여기서는 요소 객체의 정체, 자리, 실행이 가는 길만 본다.
//  - view는 뒤집지 않은 100×50 점이고 배율은 2다. tree는 물리 픽셀 200×100이다.
//  - 창에 붙이지 않은 view라 요소의 자리는 view 좌표로 온다.
namespace {
    constexpr luil::ui_element_kind kind_panel { luil::application_element_kind(0) };
    constexpr luil::ui_element_kind kind_button { luil::application_element_kind(1) };

    struct pressed_intent
    {
        std::u8string name {};
    };

    [[nodiscard]] luil::ui_element_id button_id(const std::u8string& name)
    {
        return { kind_button, name };
    }

    class plain_element final : public luil::ui_element
    {
    public:
        using ui_element::ui_element;

        plain_element& add_button(const std::u8string& name, const luil::rect_f& bounds, const bool enabled = true)
        {
            auto button { std::make_unique<plain_element>(button_id(name)) };
            button->place_ = bounds;
            button->set_access_name(name);
            button->set_action(luil::ui_trigger::left_click, luil::make_message_action(pressed_intent { name }));
            button->set_enabled(enabled);
            plain_element& added { *button };
            add_child(std::move(button));
            return added;
        }

        // 펼치면 메시지를 내는 접힌 요소로 바꾼다.
        void make_expandable()
        {
            expandable_ = true;
            set_access_handler([name = id().owner](const luil::access_request& request) -> std::optional<std::vector<luil::input_action>> {
                if (request.command != luil::access_command::expand)
                    return std::nullopt;
                return std::vector<luil::input_action> { luil::make_app_action(pressed_intent { name + u8" expanded" }) };
            });
        }

        // 받은 옮기기 명령을 메시지로 내는 항목으로 바꾼다.
        void make_movable(const luil::access_move& move)
        {
            move_ = move;
            set_access_handler([name = id().owner](const luil::access_request& request) -> std::optional<std::vector<luil::input_action>> {
                if (request.command != luil::access_command::move_previous && request.command != luil::access_command::move_next)
                    return std::nullopt;
                const std::u8string way { request.command == luil::access_command::move_next ? u8" next" : u8" previous" };
                return std::vector<luil::input_action> { luil::make_app_action(pressed_intent { name + way }) };
            });
        }

        [[nodiscard]] luil::access_info accessibility() const override
        {
            luil::access_info info { ui_element::accessibility() };
            if (expandable_)
                info.expanded = false;
            info.move = move_;
            return info;
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(place_.width > 0.0f ? place_ : context.slot);
            for (const std::unique_ptr<ui_element>& child : children())
                child->arrange(context);
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }

    private:
        luil::rect_f place_ {};
        bool expandable_ { false };
        std::optional<luil::access_move> move_ {};
    };

    [[nodiscard]] std::shared_ptr<const luil::ui_tree> arranged(std::unique_ptr<plain_element> root, const float width, const float height)
    {
        return std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, width, height }, 2.0f));
    }

    // 단추 "open"은 view의 왼쪽 위에서 (10, 10)부터 40×20점이다. 꺼진 단추 "off"는 오른쪽 위다.
    [[nodiscard]] std::shared_ptr<const luil::ui_tree> main_tree(const bool with_off)
    {
        auto root { std::make_unique<plain_element>(luil::ui_element_id { kind_panel, u8"root" }) };
        root->add_button(u8"open", { 20.0f, 20.0f, 80.0f, 40.0f });
        if (with_off)
            root->add_button(u8"off", { 120.0f, 0.0f, 60.0f, 20.0f }, false);
        return arranged(std::move(root), 200.0f, 100.0f);
    }

    // 접힌 요소 하나뿐인 tree다.
    [[nodiscard]] std::shared_ptr<const luil::ui_tree> expandable_tree()
    {
        auto root { std::make_unique<plain_element>(luil::ui_element_id { kind_panel, u8"root" }) };
        root->add_button(u8"more", { 20.0f, 20.0f, 80.0f, 40.0f }).make_expandable();
        return arranged(std::move(root), 200.0f, 100.0f);
    }

    // 옮길 수 있는 항목 하나와 옮기지 못하는 항목 하나다.
    [[nodiscard]] std::shared_ptr<const luil::ui_tree> movable_tree(const luil::access_move& move)
    {
        auto root { std::make_unique<plain_element>(luil::ui_element_id { kind_panel, u8"root" }) };
        root->add_button(u8"row", { 20.0f, 20.0f, 80.0f, 40.0f }).make_movable(move);
        root->add_button(u8"fixed", { 120.0f, 20.0f, 60.0f, 40.0f });
        return arranged(std::move(root), 200.0f, 100.0f);
    }

    [[nodiscard]] std::shared_ptr<const luil::ui_tree> popup_tree()
    {
        auto root { std::make_unique<plain_element>(luil::ui_element_id { kind_panel, u8"popup" }) };
        root->add_button(u8"item", { 0.0f, 0.0f, 60.0f, 40.0f });
        return arranged(std::move(root), 60.0f, 40.0f);
    }

    [[nodiscard]] std::u8string message_of(const std::vector<luil::input_action>& actions)
    {
        if (actions.size() != 1)
            return {};
        const auto* const message { std::get_if<luil::app_message>(&actions.front()) };
        const pressed_intent* const intent { message != nullptr ? message->get<pressed_intent>() : nullptr };
        return intent != nullptr ? intent->name : std::u8string {};
    }

    // 다리와 그것이 낸 실행의 기록이다.
    struct bridge_fixture
    {
        NSView* view { [[NSView alloc] initWithFrame:NSMakeRect(0.0, 0.0, 100.0, 50.0)] };
        std::vector<luil::raw_input_event> events {};
        std::vector<std::u8string> dispatched {};
        luil::macos::accessibility_bridge bridge { view,
            luil::macos::accessibility_callbacks {
                .post_input = [this](luil::raw_input_event event) { events.push_back(std::move(event)); },
                .dispatch = [this](std::vector<luil::input_action> actions) { dispatched.push_back(message_of(actions)); },
            }
        };

        void show(std::shared_ptr<const luil::ui_tree> tree, std::vector<luil::macos::accessibility_overlay> overlays = {}, luil::interaction_snapshot interaction = {})
        {
            bridge.update(luil::macos::accessibility_update {
                .tree = std::move(tree),
                .overlays = std::move(overlays),
                .interaction = std::move(interaction),
                .scale = 2.0f,
            });
        }

        [[nodiscard]] NSAccessibilityElement* child(const NSUInteger index)
        {
            NSArray* const children { bridge.children() };
            return index < children.count ? static_cast<NSAccessibilityElement*>(children[index]) : nil;
        }
    };
}

TEST_CASE("macOS accessibility elements keep their identity while their id lives", "[macos][accessibility]")
{
    bridge_fixture fixture {};
    CHECK(fixture.bridge.children().count == 0);

    fixture.show(main_tree(true));
    REQUIRE(fixture.bridge.children().count == 2);
    NSAccessibilityElement* const open { fixture.child(0) };
    NSAccessibilityElement* const off { fixture.child(1) };
    CHECK([open.accessibilityRole isEqualToString:NSAccessibilityButtonRole]);
    CHECK(luil::macos::from_ns_string(open.accessibilityLabel) == u8"open");
    CHECK(open.isAccessibilityEnabled);
    CHECK(off.isAccessibilityEnabled == NO);

    // 다시 지은 tree에서도 같은 id는 같은 객체다. 사라진 요소의 객체는 빈 답을 한다.
    fixture.show(main_tree(false));
    REQUIRE(fixture.bridge.children().count == 1);
    CHECK((fixture.child(0) == open));
    CHECK((off.accessibilityLabel == nil));
    CHECK([off accessibilityPerformPress] == NO);

    // 떼어 낸 다리는 아무것도 답하지 않는다. VoiceOver가 쥔 객체도 안전하다.
    fixture.bridge.detach();
    CHECK(fixture.bridge.children().count == 0);
    CHECK((fixture.bridge.focused_element() == nil));
    CHECK((open.accessibilityLabel == nil));
    CHECK([open accessibilityPerformPress] == NO);
    CHECK(fixture.events.empty());
}

TEST_CASE("macOS accessibility elements sit where the view draws them", "[macos][accessibility]")
{
    bridge_fixture fixture {};
    fixture.show(main_tree(true));
    NSAccessibilityElement* const open { fixture.child(0) };
    REQUIRE((open != nil));
    // 뒤집지 않은 view라 아래에서 잰다: 50 - 10 - 20.
    CHECK(NSEqualRects(open.accessibilityFrame, NSMakeRect(10.0, 20.0, 40.0, 20.0)));
    CHECK((fixture.bridge.element_at(NSMakePoint(30.0, 30.0)) == open));
    CHECK((fixture.bridge.element_at(NSMakePoint(30.0, 5.0)) == nil));
}

TEST_CASE("macOS accessibility actions take the same way as input", "[macos][accessibility]")
{
    bridge_fixture fixture {};
    fixture.show(main_tree(true));
    NSAccessibilityElement* const open { fixture.child(0) };
    NSAccessibilityElement* const off { fixture.child(1) };
    REQUIRE((open != nil));
    REQUIRE((off != nil));

    // 누름은 input thread로 갈 사건 하나다.
    REQUIRE([open accessibilityPerformPress]);
    REQUIRE(fixture.events.size() == 1);
    const auto* const click { std::get_if<luil::access_click_event>(&fixture.events.front()) };
    REQUIRE(click != nullptr);
    CHECK(click->target == button_id(u8"open"));
    CHECK(click->surface.empty());
    CHECK(message_of(click->actions) == u8"open");

    // 초점도 사건으로 청한다.
    open.accessibilityFocused = YES;
    REQUIRE(fixture.events.size() == 2);
    const auto* const focus { std::get_if<luil::access_focus_event>(&fixture.events.back()) };
    REQUIRE(focus != nullptr);
    CHECK(focus->target == button_id(u8"open"));

    // 꺼진 단추는 누르지도 초점을 받지도 않는다.
    CHECK([off accessibilityPerformPress] == NO);
    off.accessibilityFocused = YES;
    CHECK(fixture.events.size() == 2);
    CHECK(fixture.dispatched.empty());
}

TEST_CASE("macOS accessibility defers planned actions to the next run loop turn", "[macos][accessibility]")
{
    // 펼침처럼 앱을 부르는 액션은 보조 기술의 호출 안에서 부르지 않는다.
    bridge_fixture fixture {};
    fixture.show(expandable_tree());
    NSAccessibilityElement* const more { fixture.child(0) };
    REQUIRE((more != nil));
    REQUIRE([more accessibilityPerformShowMenu]);
    CHECK(fixture.dispatched.empty());
    for (int round { 0 }; round < 100 && fixture.dispatched.empty(); ++round)
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, true);
    CHECK(fixture.dispatched == std::vector<std::u8string> { u8"more expanded" });
    CHECK(fixture.events.empty());
}

TEST_CASE("macOS accessibility offers the moves an item can make as custom actions", "[macos][accessibility]")
{
    const luil_test::text_languages_guard guard {};
    guard.use(u8"en");
    bridge_fixture fixture {};
    fixture.show(movable_tree({ .horizontal = false, .previous = true, .next = true }));
    NSAccessibilityElement* const row { fixture.child(0) };
    NSAccessibilityElement* const fixed { fixture.child(1) };
    REQUIRE((row != nil));
    REQUIRE((fixed != nil));
    CHECK([fixed isAccessibilitySelectorAllowed:@selector(accessibilityCustomActions)] == NO);
    CHECK(fixed.accessibilityCustomActions.count == 0);

    REQUIRE([row isAccessibilitySelectorAllowed:@selector(accessibilityCustomActions)]);
    NSArray<NSAccessibilityCustomAction*>* const actions { row.accessibilityCustomActions };
    REQUIRE(actions.count == 2);
    CHECK(luil::macos::from_ns_string(actions[0].name) == u8"Move up");
    CHECK(luil::macos::from_ns_string(actions[1].name) == u8"Move down");
    const auto move_down { actions[1].handler };
    REQUIRE((move_down != nil));
    REQUIRE(move_down());
    CHECK(fixture.dispatched.empty());
    for (int round { 0 }; round < 100 && fixture.dispatched.empty(); ++round)
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, true);
    CHECK(fixture.dispatched == std::vector<std::u8string> { u8"row next" });

    // 끝에 닿은 쪽의 동작은 사라지고, 쥐고 있던 동작도 거절된다. 가로로 늘어선 항목은 왼쪽·오른쪽이다.
    fixture.show(movable_tree({ .horizontal = true, .previous = true, .next = false }));
    NSArray<NSAccessibilityCustomAction*>* const last { row.accessibilityCustomActions };
    REQUIRE(last.count == 1);
    CHECK(luil::macos::from_ns_string(last[0].name) == u8"Move left");
    CHECK(move_down() == NO);
}

TEST_CASE("macOS accessibility reports the focused element of the surface", "[macos][accessibility]")
{
    bridge_fixture fixture {};
    fixture.show(main_tree(true));
    CHECK((fixture.bridge.focused_element() == nil));

    luil::interaction_snapshot interaction {};
    interaction.focused = button_id(u8"open");
    fixture.show(main_tree(true), {}, interaction);
    CHECK((fixture.bridge.focused_element() == fixture.child(0)));
    CHECK(fixture.child(0).isAccessibilityFocused);
}

TEST_CASE("macOS accessibility puts popups above the window content", "[macos][accessibility]")
{
    bridge_fixture fixture {};
    // 판은 view의 (50, 20)부터 30×20점이다.
    fixture.show(main_tree(false), { luil::macos::accessibility_overlay { .surface = u8"menu", .tree = popup_tree(), .bounds = { 100.0f, 40.0f, 60.0f, 40.0f } } });
    REQUIRE(fixture.bridge.children().count == 2);
    NSAccessibilityElement* const item { fixture.child(1) };
    CHECK(luil::macos::from_ns_string(item.accessibilityLabel) == u8"item");
    CHECK(luil::macos::from_ns_string(item.accessibilityIdentifier).starts_with(u8"menu/"));
    CHECK((fixture.bridge.element_at(NSMakePoint(65.0, 20.0)) == item));

    REQUIRE([item accessibilityPerformPress]);
    REQUIRE(fixture.events.size() == 1);
    const auto* const click { std::get_if<luil::access_click_event>(&fixture.events.front()) };
    REQUIRE(click != nullptr);
    CHECK(click->surface == u8"menu");

    // popup이 닫히면 그 요소도 사라진다.
    fixture.show(main_tree(false));
    CHECK(fixture.bridge.children().count == 1);
    CHECK([item accessibilityPerformPress] == NO);
    CHECK((fixture.bridge.element_at(NSMakePoint(65.0, 20.0)) == nil));
}

#include "luil/ui/check_element.h"

#include "luil/theme/ui_theme.h"
#include "luil/ui/app_message.h"
#include "luil/ui/dialog_elements.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_tree.h"
#include "desktop_controls.h"
#include "raster_probe.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace {
    using luil_test::desktop_metrics;
    using luil_test::desktop_slot;

    struct toggle_intent
    {
        std::u8string owner {};
    };

    [[nodiscard]] luil::ui_action make_toggle(std::u8string owner)
    {
        return [owner = std::move(owner)](const luil::ui_action_context&) -> std::vector<luil::input_action> { return { luil::make_app_action(toggle_intent { owner }) }; };
    }
}

TEST_CASE("A check control fills the slot width and its configured row height", "[ui][check]")
{
    luil::check_config config {};
    config.owner = u8"wrap";
    config.label = u8"줄 바꿈";
    config.toggle = make_toggle(u8"wrap");
    REQUIRE(luil::check_element::height_for(config, desktop_metrics()) == luil::check_row_height);

    luil::check_element control { config };
    control.arrange(desktop_slot({ 10.0f, 20.0f, 200.0f, 101.0f }, 2.0f));

    // 높이는 설정이 정하고 폭은 slot을 다 쓴다 — 라벨까지 줄 전체가 눌린다.
    // 남는 높이는 위아래로 나눈다. 높은 행에 이웃한 글·단추와 가운데가 맞고, 홀수 픽셀은 아래에 남는다.
    REQUIRE(control.bounds().x == 10.0f);
    REQUIRE(control.bounds().y == 46.0f);
    REQUIRE(control.bounds().width == 200.0f);
    REQUIRE(control.bounds().height == luil::check_row_height * 2.0f);
}

TEST_CASE("A check control in a slot no taller than its row keeps the top edge", "[ui][check]")
{
    luil::check_element control { luil::check_config {} };
    for (const float height : { 0.0f, 10.0f, luil::check_row_height, luil::check_row_height + 1.0f })
    {
        control.arrange(desktop_slot({ 0.0f, 20.0f, 200.0f, height }, 1.0f));
        CAPTURE(height);
        REQUIRE(control.bounds() == luil::rect_f { 0.0f, 20.0f, 200.0f, luil::check_row_height });
    }
}

TEST_CASE("A check control without a toggle action is not interactive", "[ui][check]")
{
    // "없는 것은 두지 않는다": 바꿀 수 없는 자리에 바꾸는 시늉을 두지 않는다.
    luil::check_config plain {};
    plain.owner = u8"readonly";
    plain.label = u8"읽기 전용";
    plain.tooltip = u8"바꿀 수 없다";
    const luil::check_element quiet { plain };
    REQUIRE(quiet.interactive() == false);
    REQUIRE(quiet.cursor() == luil::ui_cursor::inherit);
    REQUIRE(quiet.tooltip().empty());

    luil::check_config live { plain };
    live.toggle = make_toggle(u8"readonly");
    const luil::check_element active { live };
    REQUIRE(active.interactive());
    REQUIRE(active.cursor() == luil::ui_cursor::hand);
    REQUIRE(active.tooltip() == u8"바꿀 수 없다");
}

TEST_CASE("A check control emits the app action when clicked", "[ui][check]")
{
    luil::check_config config {};
    config.owner = u8"wrap";
    config.checked = true;
    config.toggle = make_toggle(u8"wrap");

    auto control { std::make_unique<luil::check_element>(config) };
    const luil::ui_tree tree { luil::make_arranged_tree(std::move(control), { 0.0f, 0.0f, 200.0f, 24.0f }, 1.0f) };

    // 상태는 앱이 갖고 element는 바꾸자는 메시지만 낸다 — 스스로 뒤집지 않는다.
    const luil::ui_element* const hit { tree.hit_test(100.0f, 12.0f) };
    REQUIRE(hit != nullptr);
    REQUIRE(hit->id() == luil::ui_element_id { luil::ui_element_kind::check, u8"wrap" });
    const luil::ui_action* const action { hit->action(luil::ui_trigger::left_click) };
    REQUIRE(action != nullptr);
    const std::vector<luil::input_action> actions { (*action)(luil::ui_action_context {}) };
    REQUIRE(actions.size() == 1u);
    const auto* const message { std::get_if<luil::app_message>(&actions[0]) };
    REQUIRE(message != nullptr);
    REQUIRE(message->get<toggle_intent>() != nullptr);
    REQUIRE(message->get<toggle_intent>()->owner == u8"wrap");
}

TEST_CASE("The indicator width follows the style", "[ui][check]")
{
    // 라벨 없이 여럿을 줄 맞춰 놓을 때 담는 쪽이 이 값을 쓴다.
    luil::check_config box {};
    REQUIRE(luil::check_element::indicator_width_for(box, desktop_metrics()) == luil::check_box_size);

    luil::check_config radio {};
    radio.style = luil::check_style::radio;
    REQUIRE(luil::check_element::indicator_width_for(radio, desktop_metrics()) == luil::check_box_size);

    luil::check_config knob {};
    knob.style = luil::check_style::toggle_switch;
    REQUIRE(luil::check_element::indicator_width_for(knob, desktop_metrics()) == luil::check_switch_width);
}

TEST_CASE("A mixed checkbox reads as partly checked and other styles ignore it", "[ui][check]")
{
    luil::check_config box {};
    box.owner = u8"folder";
    box.label = u8"src";
    box.checked = false;
    box.mixed = true;
    const luil::access_info info { luil::check_element { box }.accessibility() };
    REQUIRE(info.role == luil::access_role::check_box);
    REQUIRE(info.mixed);
    REQUIRE(info.checked == false);

    // 라디오와 스위치에는 가운데 상태가 없다.
    luil::check_config radio { box };
    radio.style = luil::check_style::radio;
    REQUIRE(luil::check_element { radio }.accessibility().mixed == false);
    luil::check_config knob { box };
    knob.style = luil::check_style::toggle_switch;
    REQUIRE(luil::check_element { knob }.accessibility().mixed == false);

    // 일부 상태여도 누름은 지금처럼 toggle 하나다. 다음 상태는 앱이 정한다.
    box.toggle = make_toggle(u8"folder");
    luil::check_element interactive { box };
    REQUIRE(interactive.action(luil::ui_trigger::left_click) != nullptr);
}

TEST_CASE("A parent check aggregates its children", "[ui][check]")
{
    using luil::check_state;
    REQUIRE(luil::aggregate_check({}) == check_state::unchecked);
    const std::vector<check_state> all_on { check_state::checked, check_state::checked };
    REQUIRE(luil::aggregate_check(all_on) == check_state::checked);
    const std::vector<check_state> all_off { check_state::unchecked, check_state::unchecked };
    REQUIRE(luil::aggregate_check(all_off) == check_state::unchecked);
    const std::vector<check_state> some { check_state::checked, check_state::unchecked };
    REQUIRE(luil::aggregate_check(some) == check_state::mixed);
    // 일부 상태인 자식이 하나라도 있으면 부모도 일부다 (손주가 섞였다).
    const std::vector<check_state> nested { check_state::checked, check_state::mixed };
    REQUIRE(luil::aggregate_check(nested) == check_state::mixed);
    const std::vector<check_state> lone_mixed { check_state::mixed };
    REQUIRE(luil::aggregate_check(lone_mixed) == check_state::mixed);
    // 상자가 없는 자식은 세지 않는다. 모두 없으면 자식이 없는 것과 같다.
    const std::vector<check_state> with_none { check_state::none, check_state::checked, check_state::none, check_state::checked };
    REQUIRE(luil::aggregate_check(with_none) == check_state::checked);
    const std::vector<check_state> none_then_mixed { check_state::none, check_state::checked, check_state::unchecked };
    REQUIRE(luil::aggregate_check(none_then_mixed) == check_state::mixed);
    const std::vector<check_state> only_none { check_state::none, check_state::none };
    REQUIRE(luil::aggregate_check(only_none) == check_state::unchecked);
}

TEST_CASE("Independent toggle buttons expose Toggle state and keep button sizing", "[ui][check]")
{
    luil::check_config config {};
    config.owner = u8"pin";
    config.label = u8"상단 고정";
    config.style = luil::check_style::toggle_button;
    config.checked = true;
    config.mixed = true;
    config.toggle = make_toggle(u8"pin");
    luil::check_element control { config };
    const auto info { control.accessibility() };
    REQUIRE(info.role == luil::access_role::button);
    REQUIRE(info.checked == true);
    REQUIRE(info.selected.has_value() == false);
    REQUIRE(info.mixed == false);
    REQUIRE(luil::check_element::height_for(config, desktop_metrics()) == 28.0f);
    const auto actions { (*control.action(luil::ui_trigger::left_click))({}) };
    REQUIRE(std::get<luil::app_message>(actions.front()).get<toggle_intent>()->owner == u8"pin");
    REQUIRE(control.accessibility().checked == true);
    control.set_enabled(false);
    REQUIRE(control.focusable() == false);
}

TEST_CASE("A toggle chip keeps button sizing and draws its accent edge only when on", "[ui][check]")
{
    luil::check_config config {};
    config.owner = u8"bold";
    config.label = u8"굵게";
    config.style = luil::check_style::toggle_chip;
    config.mixed = true;
    config.toggle = make_toggle(u8"bold");
    REQUIRE(luil::check_element::height_for(config, desktop_metrics()) == luil::text_button_height);
    REQUIRE(luil::check_element::indicator_width_for(config, desktop_metrics()) == 0.0f);

    // 칩도 독립 토글 버튼과 같은 계약이다 — 눌린 상태를 Toggle로 알리고 일부 상태는 없다.
    config.checked = true;
    const luil::check_element pressed { config };
    REQUIRE(pressed.accessibility().role == luil::access_role::button);
    REQUIRE(pressed.accessibility().checked == true);
    REQUIRE(pressed.accessibility().mixed == false);

    // 자리는 물리 픽셀이다 (raster_probe.h의 규약). 테는 위 가장자리 가운데에서 본다.
    const luil::ui_color_palette palette { luil::color_palette_for(luil::color_theme::dark) };
    const auto draw = [&palette](luil::check_config chip) {
        const luil::ui_tree tree { luil::make_arranged_tree(std::make_unique<luil::check_element>(std::move(chip)), { 0.0f, 0.0f, 200.0f, 56.0f }, 2.0f, {}, &desktop_metrics()) };
        luil::testing::raster_frame frame { 200, 56, palette };
        frame.draw(tree, luil::interaction_snapshot {});
        return frame;
    };
    const luil::rect_f top_edge { 60.0f, 0.0f, 80.0f, 2.0f };
    REQUIRE(draw(config).count_color(top_edge, palette.accent) == 160);
    config.checked = false;
    REQUIRE(draw(config).contains_color({ 0.0f, 0.0f, 200.0f, 56.0f }, palette.accent) == false);
}

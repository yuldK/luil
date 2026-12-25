#include "demo/gallery_page.h"
#include "demo/groups_page.h"
#include "demo/images_page.h"
#include "demo/ink_page.h"
#include "demo/inspector_page.h"
#include "demo/line_break_sample.h"
#include "demo/lists_page.h"
#include "demo/palette.h"
#include "demo/popups_page.h"
#include "demo/readonly_undo_keys.h"
#include "demo/rich_text_page.h"
#include "demo/shell_menu.h"
#include "demo/tabs_page.h"
#include "demo/text_targets.h"
#include "demo/theme_page.h"
#include "demo/toasts_page.h"
#include "demo/workbench_page.h"
#include "demo/zoom_page.h"
#include "demo_control_sizes.h"

#include "luil/app/app_host.h"
#include "luil/app/frame_render.h"
#include "luil/text/string_table.h"
#include "luil/theme/ui_style.h"
#include "luil/ui/accessibility.h"
#include "luil/ui/app_message.h"
#include "luil/ui/calendar_element.h"
#include "luil/ui/color_picker_element.h"
#include "luil/ui/font_scale.h"
#include "luil/ui/image_encode.h"
#include "luil/ui/menu_bar_element.h"
#include "luil/ui/menu_element.h"
#include "luil/ui/root_element.h"
#include "luil/ui/tab_bar_element.h"
#include "luil/ui/table_element.h"
#include "luil/ui/teaching_tip_element.h"
#include "luil/ui/text_area_element.h"
#include "luil/ui/ui_image.h"
#include "luil/ui/ui_inspect.h"
#include "luil/ui/ui_interaction.h"
#include "luil/ui/ui_tree.h"

#include "ui/image_backing.h"

#include "include/core/SkImage.h"
#include "include/core/SkImageInfo.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>

// 시험 실행 파일에 실은 assets/style.json이다 (tests/CMakeLists.txt).
#include <vector>

namespace {
    [[nodiscard]] luil::ui_tree arranged(std::unique_ptr<luil::ui_element> root, const float width = 800.0f, const float height = 600.0f)
    {
        return luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, width, height }, 1.0f);
    }

    template<typename Page, typename Intent>
    void send(Page& page, Intent intent)
    {
        REQUIRE(page.handle(luil::app_message { std::move(intent) }));
    }

    [[nodiscard]] std::vector<luil::ui_element_id> tabs(demo::tabs_page& page)
    {
        return arranged(page.build(800.0f, 600.0f, 1.0f)).ids_of_kind(luil::ui_element_kind::tab);
    }

    // 앵커 창의 client 사각형이다 (물리 픽셀).
    constexpr luil::rect_f window_surface { 0.0f, 0.0f, 800.0f, 600.0f };

    const luil::ui_element_id split_id { luil::ui_element_kind::split_button, u8"save" };
    const luil::ui_element_id split_arrow_id { luil::ui_element_kind::split_button_arrow, u8"save" };
    const luil::ui_element_id split_body_id { luil::ui_element_kind::split_button_body, u8"save" };
    const luil::ui_element_id send_arrow_id { luil::ui_element_kind::split_button_arrow, u8"send" };

    // label이 그린 글이다. 화면에 그려지고 보조 기술이 읽는 말이 같다.
    [[nodiscard]] std::u8string label_text(const luil::ui_tree& tree, const std::u8string& owner)
    {
        const luil::ui_element* const label { tree.find({ demo::kind_text, owner }) };
        REQUIRE(label != nullptr);
        return label->accessibility().name;
    }

    [[nodiscard]] luil::input_action first_action(const std::vector<luil::input_action>& actions)
    {
        REQUIRE(actions.size() == 1u);
        return actions.front();
    }

    [[nodiscard]] bool arrow_open(const luil::ui_tree& tree, const luil::ui_element_id& arrow)
    {
        const luil::ui_element* const element { tree.find(arrow) };
        REQUIRE(element != nullptr);
        REQUIRE(element->accessibility().expanded.has_value());
        return *element->accessibility().expanded;
    }

    [[nodiscard]] bool selected(demo::tabs_page& page, const std::u8string& key)
    {
        const auto tree { arranged(page.build(800.0f, 600.0f, 1.0f)) };
        const auto* const tab { tree.find({ luil::ui_element_kind::tab, key }) };
        return tab != nullptr && tab->accessibility().selected == true;
    }

    // 누름이 popup을 닫은 뒤의 클릭이 싣는 목표다. 닫힌 frame은 누름의 앞이나 누름과 뗌 사이에 온다 (menu-focus-fixes-design.md의 X-4).
    [[nodiscard]] std::optional<bool> repress_target(const std::shared_ptr<const luil::ui_tree>& before, const std::shared_ptr<const luil::ui_tree>& after, const luil::ui_element_id& button, const bool closed_popup, const bool published_first)
    {
        const luil::ui_element* const element { before->find(button) };
        REQUIRE(element != nullptr);
        const luil::rect_f box { element->bounds() };
        const float x { box.x + box.width / 2.0f };
        const float y { box.y + box.height / 2.0f };
        const std::chrono::steady_clock::time_point start {};
        luil::interaction_controller controller {};
        controller.set_tree(before);
        if (published_first)
            controller.set_tree(after);
        luil::pointer_pressed_event press { x, y, luil::pointer_button::left, start };
        press.closed_popup = closed_popup;
        static_cast<void>(controller.process(press));
        controller.set_tree(after);
        for (const luil::input_action& action : controller.process(luil::pointer_released_event { x, y, luil::pointer_button::left, start + std::chrono::milliseconds { 50 } }))
            if (const auto* const message { std::get_if<luil::app_message>(&action) }; message != nullptr)
                if (const auto* const toggle { message->get<demo::sample_menu_toggle_intent>() }; toggle != nullptr)
                    return toggle->open;
        return std::nullopt;
    }
}

TEST_CASE("Gallery toggles retain independent state and reset to usable defaults", "[demo][gallery]")
{
    demo::gallery_page page {};
    send(page, demo::gallery_toggle_intent { u8"bold" });
    send(page, demo::gallery_toggle_intent { u8"autosave" });
    auto tree { arranged(page.build_controls()) };
    REQUIRE(tree.find({ luil::ui_element_kind::check, u8"gallery/bold" })->accessibility().checked == true);
    REQUIRE(tree.find({ luil::ui_element_kind::check, u8"gallery/italic" })->accessibility().checked == false);
    REQUIRE(tree.find({ luil::ui_element_kind::check, u8"gallery/autosave" })->accessibility().checked == false);
    send(page, demo::gallery_reset_intent {});
    tree = arranged(page.build_controls());
    REQUIRE(tree.find({ luil::ui_element_kind::check, u8"gallery/bold" })->accessibility().checked == false);
    REQUIRE(tree.find({ luil::ui_element_kind::check, u8"gallery/autosave" })->accessibility().checked == true);
    REQUIRE(tree.find({ demo::kind_layout, u8"gallery/hover" })->tooltip_content() != nullptr);
}

TEST_CASE("Theme demo uses shared visual pickers and publishes the selected appearance", "[demo][gallery]")
{
    demo::theme_page page {};
    send(page, demo::theme_intent { luil::theme_preference::light });
    const auto tree { arranged(page.build(800.0f, 600.0f, 1.0f)) };
    REQUIRE(page.appearance().theme == luil::theme_preference::light);
    REQUIRE(tree.find({ luil::ui_element_kind::choice, u8"theme/light" })->accessibility().selected == true);
    REQUIRE(tree.find({ luil::ui_element_kind::choice_group, u8"accent" })->accessibility().role == luil::access_role::radio_group);
}

TEST_CASE("The theme settings come back from the text the theme page saved", "[demo][gallery][settings]")
{
    demo::theme_page saved {};
    send(saved, demo::theme_intent { luil::theme_preference::dark });
    send(saved, demo::app_accent_intent { true });
    send(saved, demo::accent_intent { std::u8string { demo::app_accent_id } });
    const std::u8string text { saved.settings_text() };

    demo::theme_page restored {};
    restored.restore_settings(text);
    REQUIRE(restored.appearance() == saved.appearance());
    REQUIRE(restored.settings_text() == text);
    // 앱 강조색까지 스타일에 다시 실린다.
    const std::span<const luil::accent_definition> accents { luil::accents_of(*restored.style()) };
    REQUIRE(std::ranges::any_of(accents, [](const luil::accent_definition& accent) { return accent.id == demo::app_accent_id; }));
}

TEST_CASE("A broken settings file leaves the theme page at its current values", "[demo][gallery][settings]")
{
    demo::theme_page page {};
    const std::u8string before { page.settings_text() };

    page.restore_settings(u8"");
    page.restore_settings(u8"\x01\x02 garbage without a separator");
    page.restore_settings(u8"theme=dar\ncolor_scheme=no-such-scheme\nshape_style=\napp_accent=yes\nunknown=1\n");
    REQUIRE(page.settings_text() == before);

    // 망가진 줄 옆의 온전한 줄은 읽는다. CRLF로 저장한 파일도 같다.
    page.restore_settings(u8"theme=light\r\n??\r\ncolor_scheme=no-such-scheme\r\n");
    REQUIRE(page.appearance().theme == luil::theme_preference::light);
}

TEST_CASE("Re-pressing the sample menu button of the theme page leaves the menu closed", "[demo][gallery][reopen]")
{
    demo::theme_page page {};
    // 카드가 모두 보이도록 넉넉히 잡는다. 누름은 보이는 자리에만 닿는다.
    const auto build = [&page] { return std::make_shared<const luil::ui_tree>(arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f)); };
    const luil::ui_element_id button { luil::ui_element_kind::split_button_arrow, u8"backdrop-menu" };
    const auto closed { build() };
    REQUIRE(arrow_open(*closed, button) == false);
    REQUIRE(page.make_popups(1.0f).empty());
    send(page, demo::sample_menu_toggle_intent { true });
    const auto opened { build() };
    REQUIRE(arrow_open(*opened, button));
    REQUIRE(page.make_popups(1.0f).size() == 1u);

    REQUIRE(repress_target(opened, closed, button, true, false) == false);
    REQUIRE(repress_target(opened, closed, button, true, true) == false);
    // 닫힌 단추의 누름은 그대로 연다.
    REQUIRE(repress_target(closed, closed, button, false, false) == true);
}

TEST_CASE("Tab moves insert before or after targets and stale selections cannot select a closed tab", "[demo][tabs]")
{
    demo::tabs_page page {};
    send(page, demo::tab_reorder_intent { u8"tab-1", u8"tab-3", luil::drop_side::after });
    auto order { tabs(page) };
    REQUIRE(order[0].owner == u8"tab-2");
    REQUIRE(order[1].owner == u8"tab-3");
    REQUIRE(order[2].owner == u8"tab-1");
    // 대상이 없는 옮기기(그 사이 닫힌 탭)는 순서를 바꾸지 않는다. 옮길 탭이 목록 끝으로 끼지 않는다.
    send(page, demo::tab_reorder_intent { u8"tab-2", u8"tab-99", luil::drop_side::after });
    order = tabs(page);
    REQUIRE(order[0].owner == u8"tab-2");
    REQUIRE(order[1].owner == u8"tab-3");
    REQUIRE(order[2].owner == u8"tab-1");
    send(page, demo::tab_close_intent { u8"tab-1" });
    send(page, demo::tab_select_intent { u8"tab-1" });
    REQUIRE(selected(page, u8"tab-4"));
    send(page, demo::tab_menu_command_intent { u8"reopen" });
    REQUIRE(selected(page, u8"tab-1"));
}

TEST_CASE("Tab keyboard commands wrap selection and preserve usable empty and reopened states", "[demo][tabs]")
{
    demo::tabs_page page {};
    send(page, demo::tab_menu_command_intent { u8"previous" });
    REQUIRE(selected(page, u8"tab-8"));
    send(page, demo::tab_menu_command_intent { u8"next" });
    REQUIRE(selected(page, u8"tab-1"));
    send(page, demo::tab_menu_command_intent { u8"close-all" });
    REQUIRE(tabs(page).empty());
    send(page, demo::tab_menu_command_intent { u8"reopen" });
    REQUIRE(tabs(page).size() == 1u);
    send(page, demo::tab_menu_command_intent { u8"new" });
    REQUIRE(tabs(page).size() == 2u);
    REQUIRE(selected(page, u8"tab-9"));
}

TEST_CASE("Tab selection reveals an offscreen tab while wheel scrolling remains under user control", "[demo][tabs]")
{
    demo::tabs_page page {};
    static_cast<void>(tabs(page));
    send(page, demo::tab_select_intent { u8"tab-8" });
    auto tree { arranged(page.build(800.0f, 600.0f, 1.0f)) };
    const auto* bar { dynamic_cast<const luil::tab_bar_element*>(tree.find({ luil::ui_element_kind::tab_bar, u8"demo-tabs" })) };
    REQUIRE(bar != nullptr);
    REQUIRE(bar->scroll_offset() > 0.0f);
    send(page, demo::tab_scroll_intent { -10000.0f });
    tree = arranged(page.build(800.0f, 600.0f, 1.0f));
    bar = dynamic_cast<const luil::tab_bar_element*>(tree.find({ luil::ui_element_kind::tab_bar, u8"demo-tabs" }));
    REQUIRE(bar->scroll_offset() == 0.0f);
}

TEST_CASE("A demo tab dropped outside anchors its new window at the grabbed logical point at any scale", "[demo][tabs]")
{
    // 잡은 점은 tree의 물리 픽셀이고 닻의 client 점은 논리 점이다. 배율 2에서 20×10 물리 픽셀을 잡으면 10×5 논리 점이다.
    for (const float scale : { 1.0f, 2.0f })
    {
        demo::tabs_page page {};
        const luil::ui_tree tree { luil::make_arranged_tree(page.build(800.0f, 600.0f, scale), { 0.0f, 0.0f, 800.0f * scale, 600.0f * scale }, scale) };
        const luil::ui_element* const tab { tree.find({ luil::ui_element_kind::tab, u8"tab-3" }) };
        REQUIRE(tab != nullptr);
        REQUIRE(tab->drag() != nullptr);
        REQUIRE(tab->drag()->on_unclaimed_drop != nullptr);
        luil::ui_action_context grab {};
        grab.element = tab->id();
        grab.x = tab->bounds().x + 10.0f * scale;
        grab.y = tab->bounds().y + 5.0f * scale;
        const luil::drag_payload payload { tab->drag()->make_payload(grab) };
        luil::drag_release release {};
        release.outside = true;
        release.screen = luil::screen_point { 600, 300 };
        const luil::input_action action { first_action(tab->drag()->on_unclaimed_drop(payload, release)) };
        const auto* const message { std::get_if<luil::app_message>(&action) };
        REQUIRE(message != nullptr);
        const auto* const detach { message->get<demo::tab_detach_intent>() };
        REQUIRE(detach != nullptr);
        REQUIRE(detach->key == u8"tab-3");
        REQUIRE(detach->anchor.has_value());
        REQUIRE(detach->anchor->client_x == Catch::Approx(24.0f + 10.0f));
        REQUIRE(detach->anchor->client_y == Catch::Approx(34.0f + 5.0f));
    }
}

TEST_CASE("Detached demo tabs publish separate windows and rejoin at the requested gap", "[demo][tabs]")
{
    demo::tabs_page page {};
    send(page, demo::tab_detach_intent { u8"tab-2", luil::window_screen_anchor { { 600, 300 }, 40.0f, 20.0f } });
    REQUIRE(tabs(page).size() == 7u);
    const auto windows { page.make_windows() };
    REQUIRE(windows.size() == 1u);
    REQUIRE(windows.front().independent);
    REQUIRE(windows.front().screen_anchor.has_value());
    REQUIRE(windows.front().tree->find({ luil::ui_element_kind::tab, u8"tab-2" }) != nullptr);
    send(page, demo::tab_attach_intent { u8"tab-2", u8"tab-4", luil::drop_side::after });
    REQUIRE(page.make_windows().empty());
    const auto order { tabs(page) };
    REQUIRE(order[2].owner == u8"tab-4");
    REQUIRE(order[3].owner == u8"tab-2");
    REQUIRE(selected(page, u8"tab-2"));
}

TEST_CASE("Document context menu exposes check state and guards deletion until unlocked", "[demo][popups]")
{
    demo::popups_page page {};
    send(page, demo::card_menu_intent { 50.0f, 60.0f });
    auto popups { page.make_popups(1.5f, window_surface) };
    REQUIRE(popups.size() == 1u);
    const luil::ui_element_id remove { luil::ui_element_kind::menu_item, u8"지우기" };
    REQUIRE(popups.front().tree->find(remove)->enabled() == false);
    send(page, demo::card_menu_select_intent { u8"지우기" });
    auto tree { arranged(page.build(800.0f, 600.0f, 1.0f)) };
    REQUIRE(tree.find({ demo::kind_card }) != nullptr);
    send(page, demo::card_menu_select_intent { u8"편집 잠금" });
    send(page, demo::card_menu_select_intent { u8"즐겨찾기" });
    send(page, demo::card_menu_intent { 50.0f, 60.0f });
    popups = page.make_popups(1.5f, window_surface);
    REQUIRE(popups.front().tree->find(remove)->enabled());
    REQUIRE(popups.front().tree->find({ luil::ui_element_kind::menu_item, u8"즐겨찾기" })->accessibility().checked == true);
    send(page, demo::card_menu_select_intent { u8"지우기" });
    tree = arranged(page.build(800.0f, 600.0f, 1.0f));
    REQUIRE(tree.find({ demo::kind_card }) == nullptr);
    send(page, demo::card_menu_select_intent { u8"복원" });
    tree = arranged(page.build(800.0f, 600.0f, 1.0f));
    REQUIRE(tree.find({ demo::kind_card }) != nullptr);
}

TEST_CASE("The popups page lists the split button and the dropdown button with their state labels", "[demo][popups][split-button]")
{
    demo::popups_page page {};
    const auto tree { arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f) };
    REQUIRE(label_text(tree, u8"split-state-save") == u8"저장 메뉴 열림: 닫힘");
    REQUIRE(label_text(tree, u8"split-state-send") == u8"보내기 메뉴 열림: 닫힘");
    REQUIRE(label_text(tree, u8"split-last-action") == u8"마지막 동작: 없음");

    // 분할 버튼은 단추 둘로, 드롭다운 단추는 한 노드로 읽힌다.
    REQUIRE(tree.find(split_id) != nullptr);
    REQUIRE(tree.find(split_body_id)->accessibility().name == u8"저장");
    REQUIRE(tree.find(split_arrow_id)->accessibility().name == u8"저장 옵션");
    REQUIRE(arrow_open(tree, split_arrow_id) == false);
    REQUIRE(tree.find({ luil::ui_element_kind::split_button_body, u8"send" }) == nullptr);
    REQUIRE(tree.find(send_arrow_id)->accessibility().name == u8"보내기");
    REQUIRE(arrow_open(tree, send_arrow_id) == false);
}

TEST_CASE("Pressing the body acts and pressing the arrow asks for the opposite open state", "[demo][popups][split-button]")
{
    demo::popups_page page {};
    auto tree { arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f) };

    // 본체는 동작을 내고 마지막 동작에 적힌다.
    const luil::input_action invoked { first_action((*tree.find(split_body_id)->action(luil::ui_trigger::left_click))({ split_body_id, 0.0f, 0.0f })) };
    REQUIRE(page.handle(std::get<luil::app_message>(invoked)));
    tree = arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f);
    REQUIRE(label_text(tree, u8"split-last-action") == u8"마지막 동작: 저장");

    // 화살표는 열림의 반대를 담은 절대 메시지를 낸다.
    const luil::input_action opened { first_action((*tree.find(split_arrow_id)->action(luil::ui_trigger::left_click))({ split_arrow_id, 0.0f, 0.0f })) };
    REQUIRE(std::get<luil::app_message>(opened).get<demo::field_menu_intent>()->open);
    REQUIRE(page.handle(std::get<luil::app_message>(opened)));
    tree = arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f);
    REQUIRE(arrow_open(tree, split_arrow_id));
    REQUIRE(label_text(tree, u8"split-state-save") == u8"저장 메뉴 열림: 열림");
    const luil::input_action closed { first_action((*tree.find(split_arrow_id)->action(luil::ui_trigger::left_click))({ split_arrow_id, 0.0f, 0.0f })) };
    REQUIRE(std::get<luil::app_message>(closed).get<demo::field_menu_intent>()->open == false);

    // 드롭다운 단추는 버튼 전체가 메뉴를 연다.
    const luil::input_action send_opened { first_action((*tree.find(send_arrow_id)->action(luil::ui_trigger::left_click))({ send_arrow_id, 0.0f, 0.0f })) };
    REQUIRE(std::get<luil::app_message>(send_opened).get<demo::field_menu_intent>()->owner == u8"send");
}

TEST_CASE("Only one popup stays open and a late close does not close another field's popup", "[demo][popups][split-button]")
{
    demo::popups_page page {};
    send(page, demo::field_menu_intent { u8"save", true });
    auto tree { arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f) };
    REQUIRE(page.make_popups(1.0f, { 0.0f, 0.0f, 800.0f, 2000.0f }).size() == 1u);
    REQUIRE(page.make_popups(1.0f, { 0.0f, 0.0f, 800.0f, 2000.0f }).front().id == u8"save-menu");

    // 다른 필드를 열면 앞의 것이 닫힌다.
    send(page, demo::field_menu_intent { u8"send", true });
    tree = arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f);
    REQUIRE(label_text(tree, u8"split-state-save") == u8"저장 메뉴 열림: 닫힘");
    REQUIRE(label_text(tree, u8"split-state-send") == u8"보내기 메뉴 열림: 열림");
    auto popups { page.make_popups(1.0f, { 0.0f, 0.0f, 800.0f, 2000.0f }) };
    REQUIRE(popups.size() == 1u);
    REQUIRE(popups.front().id == u8"send-menu");

    // 이미 닫힌 필드의 늦은 닫기는 지금 떠 있는 popup을 건드리지 않는다.
    send(page, demo::field_menu_intent { u8"save", false });
    REQUIRE(page.make_popups(1.0f, { 0.0f, 0.0f, 800.0f, 2000.0f }).size() == 1u);

    // 드롭다운과 컨텍스트 메뉴도 같은 한 자리를 쓴다.
    send(page, demo::dropdown_toggle_intent { true });
    tree = arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f);
    REQUIRE(label_text(tree, u8"split-state-send") == u8"보내기 메뉴 열림: 닫힘");
    popups = page.make_popups(1.0f, { 0.0f, 0.0f, 800.0f, 2000.0f });
    REQUIRE(popups.size() == 1u);
    REQUIRE(popups.front().id == u8"dropdown");
    send(page, demo::field_menu_intent { u8"save", true });
    REQUIRE(page.make_popups(1.0f, { 0.0f, 0.0f, 800.0f, 2000.0f }).front().id == u8"save-menu");
    send(page, demo::card_menu_intent { 50.0f, 60.0f });
    popups = page.make_popups(1.0f, { 0.0f, 0.0f, 800.0f, 2000.0f });
    REQUIRE(popups.size() == 1u);
    REQUIRE(popups.front().id == u8"card-menu");

    page.close_popups();
    REQUIRE(page.make_popups(1.0f, { 0.0f, 0.0f, 800.0f, 2000.0f }).empty());
}

TEST_CASE("A field menu sits under its button and flips above when the window has no room below", "[demo][popups][split-button]")
{
    demo::popups_page page {};
    send(page, demo::field_menu_intent { u8"save", true });
    const auto tree { arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f) };
    const luil::rect_f field { tree.find(split_id)->bounds() };

    // 아래에 간격 2를 두고 필드 왼쪽에 맞춘다.
    const auto below { page.make_popups(1.0f, { 0.0f, 0.0f, 800.0f, 2000.0f }) };
    REQUIRE(below.size() == 1u);
    REQUIRE(below.front().x == field.x);
    REQUIRE(below.front().y == field.y + field.height + 2.0f);

    // 창이 필드 바로 아래에서 끝나면 위로 뒤집힌다.
    const auto above { page.make_popups(1.0f, { 0.0f, 0.0f, 800.0f, field.y + field.height + 10.0f }) };
    REQUIRE(above.size() == 1u);
    REQUIRE(above.front().y + above.front().height + 2.0f == Catch::Approx(field.y));

    // 배율 1.5에서는 필드(물리 픽셀)를 논리 좌표로 나눠 놓는다.
    const auto scaled { page.make_popups(1.5f, { 0.0f, 0.0f, 800.0f, 2000.0f }) };
    REQUIRE(scaled.front().x == Catch::Approx(field.x / 1.5f));
    REQUIRE(scaled.front().y == Catch::Approx((field.y + field.height) / 1.5f + 2.0f));
}

TEST_CASE("Choosing a field menu item records it, runs the select message and closes the menu", "[demo][popups][split-button]")
{
    demo::popups_page page {};
    send(page, demo::field_menu_intent { u8"save", true });
    auto tree { arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f) };
    const auto popups { page.make_popups(1.0f, { 0.0f, 0.0f, 800.0f, 2000.0f }) };
    REQUIRE(popups.size() == 1u);
    const auto& menu { static_cast<const luil::menu_element*>(popups.front().tree->root())->config() };
    REQUIRE(menu.items.size() == 2u);
    REQUIRE(menu.items[1].key == u8"save-as");

    // 항목을 고르면 select 메시지가 나가고, 이어서 닫기가 나간다. 바깥 누름 닫기와 같은 절대 메시지다.
    const luil::input_action selected_action { menu.select(u8"save-as") };
    REQUIRE(page.handle(std::get<luil::app_message>(selected_action)));
    const luil::input_action after { first_action(menu.after_select(luil::ui_action_context { {}, 0.0f, 0.0f })) };
    REQUIRE(std::get<luil::app_message>(after).get<demo::field_menu_intent>()->open == false);
    REQUIRE(page.handle(std::get<luil::app_message>(after)));
    const luil::input_action dismissed { popups.front().dismiss(luil::popup_dismiss_reason::pointer_press_outside) };
    REQUIRE(std::get<luil::app_message>(dismissed).get<demo::field_menu_intent>()->open == false);

    tree = arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f);
    REQUIRE(label_text(tree, u8"split-last-action") == u8"마지막 동작: 다른 이름으로 저장");
    REQUIRE(label_text(tree, u8"split-state-save") == u8"저장 메뉴 열림: 닫힘");
    REQUIRE(page.make_popups(1.0f, { 0.0f, 0.0f, 800.0f, 2000.0f }).empty());
}

namespace {
    struct bar_names
    {
        std::u8string_view owner {};
        std::u8string_view word {};
    };

    constexpr bar_names bar_list[] { { u8"info", u8"정보" }, { u8"success", u8"성공" }, { u8"warning", u8"경고" }, { u8"error", u8"오류" } };

    [[nodiscard]] luil::ui_tree toasts_tree(demo::toasts_page& page, const float width = 800.0f)
    {
        return arranged(page.build(width, 2000.0f, 1.0f), width, 2000.0f);
    }

    [[nodiscard]] luil::ui_element_id bar_part(const luil::ui_element_kind kind, const std::u8string_view owner)
    {
        return { kind, std::u8string { owner } };
    }

    // 정보 막대의 단추를 눌러 나온 메시지를 페이지에 넘긴다. 누름은 tree에 있던 그 액션이다.
    void press(demo::toasts_page& page, const luil::ui_tree& tree, const luil::ui_element_id& id)
    {
        const luil::ui_element* const button { tree.find(id) };
        REQUIRE(button != nullptr);
        const luil::ui_action* const action { button->action(luil::ui_trigger::left_click) };
        REQUIRE(action != nullptr);
        const luil::input_action pressed { first_action((*action)(luil::ui_action_context { id, 0.0f, 0.0f })) };
        REQUIRE(page.handle(std::get<luil::app_message>(pressed)));
    }

    [[nodiscard]] float center_y(const luil::rect_f& box)
    {
        return box.y + box.height / 2.0f;
    }
}

TEST_CASE("The toasts page lists four info bars with their state labels", "[demo][toasts][info-bar]")
{
    demo::toasts_page page {};
    const auto tree { toasts_tree(page) };
    for (const bar_names& bar : bar_list)
    {
        CAPTURE(bar.owner);
        const luil::ui_element* const element { tree.find(bar_part(luil::ui_element_kind::info_bar, bar.owner)) };
        REQUIRE(element != nullptr);
        // 보조 기술은 막대를 alert로 읽고, 이름은 심각도 낱말로 시작한다.
        const luil::access_info info { element->accessibility() };
        REQUIRE(info.role == luil::access_role::alert);
        REQUIRE(info.name.starts_with(std::u8string { bar.word } + u8" "));
        REQUIRE(tree.find(bar_part(luil::ui_element_kind::info_bar_action, bar.owner)) != nullptr);
        REQUIRE(tree.find(bar_part(luil::ui_element_kind::info_bar_close, bar.owner)) != nullptr);
        REQUIRE(label_text(tree, u8"info-bar-state-" + std::u8string { bar.owner }) == std::u8string { bar.word } + u8" 막대: 열림");
    }
    REQUIRE(label_text(tree, u8"info-bar-last-action") == u8"마지막 동작: 없음");
    // 닫은 막대가 없으면 다시 여는 단추도 없다.
    REQUIRE(tree.find({ demo::kind_toast_trigger, u8"info-bar-reopen" }) == nullptr);
}

TEST_CASE("Pressing a bar action records it and closing a bar removes it until it is reopened", "[demo][toasts][info-bar]")
{
    demo::toasts_page page {};
    auto tree { toasts_tree(page) };

    press(page, tree, bar_part(luil::ui_element_kind::info_bar_action, u8"error"));
    tree = toasts_tree(page);
    REQUIRE(label_text(tree, u8"info-bar-last-action") == u8"마지막 동작: 오류 막대 다시 시도");
    // 동작은 막대를 닫지 않는다.
    REQUIRE(tree.find(bar_part(luil::ui_element_kind::info_bar, u8"error")) != nullptr);

    // 닫는 것은 앱이다. 다음 frame에 그 막대를 짓지 않고, 다른 막대는 그대로다. 다시 여는 단추가 선다.
    press(page, tree, bar_part(luil::ui_element_kind::info_bar_close, u8"warning"));
    tree = toasts_tree(page);
    REQUIRE(tree.find(bar_part(luil::ui_element_kind::info_bar, u8"warning")) == nullptr);
    REQUIRE(tree.find(bar_part(luil::ui_element_kind::info_bar_close, u8"warning")) == nullptr);
    REQUIRE(tree.find(bar_part(luil::ui_element_kind::info_bar, u8"info")) != nullptr);
    REQUIRE(label_text(tree, u8"info-bar-state-warning") == u8"경고 막대: 닫힘");
    REQUIRE(label_text(tree, u8"info-bar-state-error") == u8"오류 막대: 열림");
    REQUIRE(label_text(tree, u8"info-bar-last-action") == u8"마지막 동작: 경고 막대 닫기");

    press(page, tree, bar_part(luil::ui_element_kind::info_bar_close, u8"info"));
    tree = toasts_tree(page);
    REQUIRE(label_text(tree, u8"info-bar-state-info") == u8"정보 막대: 닫힘");

    // 다시 열면 닫았던 막대가 모두 돌아오고 단추는 사라진다.
    press(page, tree, { demo::kind_toast_trigger, u8"info-bar-reopen" });
    tree = toasts_tree(page);
    for (const bar_names& bar : bar_list)
        REQUIRE(tree.find(bar_part(luil::ui_element_kind::info_bar, bar.owner)) != nullptr);
    REQUIRE(label_text(tree, u8"info-bar-state-warning") == u8"경고 막대: 열림");
    REQUIRE(label_text(tree, u8"info-bar-last-action") == u8"마지막 동작: 막대 다시 열기");
    REQUIRE(tree.find({ demo::kind_toast_trigger, u8"info-bar-reopen" }) == nullptr);
}

TEST_CASE("The action button of an info bar moves under the text when the page narrows", "[demo][toasts][info-bar]")
{
    demo::toasts_page page {};
    const luil::ui_element_id bar_id { bar_part(luil::ui_element_kind::info_bar, u8"error") };
    const luil::ui_element_id action_id { bar_part(luil::ui_element_kind::info_bar_action, u8"error") };
    const luil::ui_element_id close_id { bar_part(luil::ui_element_kind::info_bar_close, u8"error") };

    // 넓은 페이지에서는 동작 단추가 닫기 옆 첫 줄에 서서 막대가 낮다.
    const auto wide { toasts_tree(page, 800.0f) };
    const luil::rect_f wide_bar { wide.find(bar_id)->bounds() };
    const luil::rect_f wide_action { wide.find(action_id)->bounds() };
    REQUIRE(center_y(wide_action) == Catch::Approx(center_y(wide.find(close_id)->bounds())));

    // 좁은 페이지에서는 글 폭이 모자라 글 아래 줄로 내려가고, 단추는 막대 안에 머문다.
    const auto narrow { toasts_tree(page, 400.0f) };
    const luil::rect_f narrow_bar { narrow.find(bar_id)->bounds() };
    const luil::rect_f narrow_action { narrow.find(action_id)->bounds() };
    const luil::rect_f narrow_close { narrow.find(close_id)->bounds() };
    REQUIRE(narrow_action.y >= narrow_close.y + narrow_close.height);
    REQUIRE(narrow_action.y + narrow_action.height <= narrow_bar.y + narrow_bar.height + 0.5f);
    REQUIRE(narrow_bar.height > wide_bar.height);
}

namespace {
    // 막대는 영역이 세우는 부품이라 앱이 이름을 줄 수 없고 영역의 이름을 물려받는다. 영역에 이름이 없으면 막대가 이름 없이 읽힌다.
    void require_body_name(const luil::ui_tree& tree, const std::u8string& owner, const std::u8string& name)
    {
        CAPTURE(owner);
        const luil::ui_element* const area { tree.find({ luil::ui_element_kind::scroll_area, owner }) };
        REQUIRE(area != nullptr);
        REQUIRE(area->access_name() == name);
        const luil::ui_element* const bar { tree.find({ luil::ui_element_kind::scroll_area_bar, owner }) };
        REQUIRE(bar != nullptr);
        REQUIRE(bar->accessibility().name == name);
    }

    [[nodiscard]] luil::input_action scroll_gallery(const float delta)
    {
        return luil::make_app_action(demo::gallery_scroll_intent { false, delta });
    }
}

// 색인과 팔레트가 사이드바와 따로 목록을 가지면 새 페이지가 한쪽에만 오르고 이름이 갈린다.
TEST_CASE("The feature index has one card per sidebar page, in the same order and under the same name", "[demo][gallery]")
{
    demo::gallery_page gallery {};
    const luil::ui_tree tree { arranged(gallery.build_overview(800.0f)) };
    std::optional<luil::rect_f> previous {};
    for (const demo::navigation_page& page : demo::navigation_pages)
    {
        if (page.key == demo::page_overview)
            continue;

        const std::u8string key { page.key };
        CAPTURE(key);
        const luil::ui_element* const card { tree.find({ demo::kind_layout, u8"feature/" + key }) };
        REQUIRE(card != nullptr);
        REQUIRE(card->access_name() == page.label);
        REQUIRE(label_text(tree, key + u8"/title") == page.label);
        REQUIRE(label_text(tree, key + u8"/description").empty() == false);

        const luil::rect_f box { card->bounds() };
        if (previous.has_value())
            REQUIRE((box.y > previous->y || (box.y == previous->y && box.x > previous->x)));
        previous = box;
    }
    REQUIRE(tree.find({ demo::kind_layout, u8"feature/" + std::u8string { demo::page_overview } }) == nullptr);
}

TEST_CASE("The palette offers every sidebar page under the same name", "[demo][gallery]")
{
    const std::vector<luil::app_command> commands { demo::palette_commands() };
    REQUIRE(commands.size() >= std::size(demo::navigation_pages));
    for (std::size_t index = 0; index < std::size(demo::navigation_pages); ++index)
    {
        const demo::navigation_page& page { demo::navigation_pages[index] };
        CAPTURE(index);
        REQUIRE(commands[index].id == u8"page:" + std::u8string { page.key });
        REQUIRE(commands[index].label == u8"페이지 열기: " + std::u8string { page.label });
    }
}

TEST_CASE("Pages that share the window and pages that scroll put the title at the same place", "[demo][layout]")
{
    const auto require_title = [](const luil::ui_tree& tree, const std::u8string_view page) {
        const std::u8string key { page };
        CAPTURE(key);
        const luil::ui_element* const title { tree.find({ demo::kind_text, key + u8"/heading/0" }) };
        REQUIRE(title != nullptr);
        REQUIRE(title->accessibility().name == demo::navigation_label(page));
        REQUIRE(title->accessibility().role == luil::access_role::heading);
        REQUIRE(title->accessibility().heading_level == 1);
        REQUIRE(title->bounds().x == demo::page_padding.left);
        REQUIRE(title->bounds().y == demo::page_padding.top);
        REQUIRE(title->bounds().height == demo::page_title_height);
    };

    demo::gallery_page gallery {};
    require_title(arranged(gallery.build_controls()), demo::page_controls);
    demo::lists_page lists {};
    require_title(arranged(lists.build(800.0f, 600.0f, 1.0f)), demo::page_lists);
    demo::tabs_page tabs {};
    require_title(arranged(tabs.build(800.0f, 600.0f, 1.0f)), demo::page_tabs);
    demo::zoom_page zoom {};
    require_title(arranged(zoom.build(800.0f, 600.0f, 1.0f)), demo::page_zoom);
    demo::inspector_page inspector {};
    require_title(arranged(inspector.build(800.0f, 600.0f, 1.0f)), demo::page_inspector);

    demo::workbench_page workbench {};
    const luil::ui_tree tree { arranged(workbench.build(800.0f, 700.0f, 1.0f), 800.0f, 700.0f) };
    const luil::ui_element* const title { tree.find({ demo::kind_workbench, u8"title" }) };
    REQUIRE(title != nullptr);
    REQUIRE(title->bounds().x == demo::page_padding.left);
    REQUIRE(title->accessibility().name == demo::navigation_label(demo::page_workbench));
    REQUIRE(title->accessibility().role == luil::access_role::heading);
    REQUIRE(title->accessibility().heading_level == 1);
}

TEST_CASE("The section titles of a demo page are headings under the page title", "[demo][accessibility]")
{
    const auto level_of = [](const luil::ui_tree& tree, const std::u8string& owner) {
        const luil::ui_element* const label { tree.find({ demo::kind_text, owner }) };
        REQUIRE(label != nullptr);
        return luil::access_heading_level(label->accessibility());
    };

    // 카드의 제목과, 카드 없이 이어지는 페이지의 구역 제목이다. 설명 글은 제목이 아니다.
    demo::toasts_page toasts {};
    const luil::ui_tree cards { arranged(toasts.build(800.0f, 600.0f, 1.0f)) };
    CHECK(level_of(cards, u8"toasts/heading/0") == 1);
    CHECK(level_of(cards, u8"toasts/heading/0/description") == 0);
    CHECK(level_of(cards, u8"toasts/card/0/title") == 2);
    CHECK(level_of(cards, u8"toasts/card/0/description") == 0);
    demo::popups_page popups {};
    CHECK(level_of(arranged(popups.build(800.0f, 600.0f, 1.0f)), u8"split-title") == 2);
    demo::gallery_page gallery {};
    CHECK(level_of(arranged(gallery.build_controls()), u8"gallery/shortcut-title") == 2);
}

TEST_CASE("Each page body and its scroll bar read the first heading of the page", "[demo][scroll]")
{
    demo::gallery_page gallery {};
    require_body_name(arranged(gallery.build_overview(800.0f)), u8"overview", u8"luil UI 갤러리");
    require_body_name(arranged(gallery.build_controls()), u8"controls", u8"단추와 컨트롤");
    demo::popups_page popups {};
    require_body_name(arranged(popups.build(800.0f, 600.0f, 1.0f)), u8"popups", u8"메뉴·팝업");
    demo::rich_text_page rich_text {};
    require_body_name(arranged(rich_text.build(800.0f, 600.0f, 1.0f)), u8"rich-text", u8"서식 있는 글");
    demo::theme_page theme {};
    require_body_name(arranged(theme.build(800.0f, 600.0f, 1.0f)), u8"theme", u8"모양과 색");
    demo::toasts_page toasts {};
    require_body_name(arranged(toasts.build(800.0f, 600.0f, 1.0f)), u8"toasts", u8"토스트");
}

TEST_CASE("The lists of the lists page, their scroll bars and the split handle have names", "[demo][scroll]")
{
    demo::lists_page page {};
    const luil::ui_tree tree { arranged(page.build(800.0f, 600.0f, 1.0f)) };
    const auto require_named = [&tree](const luil::ui_element_kind kind, const luil::ui_element_kind bar_kind, const std::u8string& owner, const std::u8string& name) {
        CAPTURE(owner);
        const luil::ui_element* const list { tree.find({ kind, owner }) };
        REQUIRE(list != nullptr);
        REQUIRE(list->accessibility().name == name);
        const luil::ui_element* const bar { tree.find({ bar_kind, owner }) };
        REQUIRE(bar != nullptr);
        REQUIRE(bar->accessibility().name == name);
    };
    require_named(luil::ui_element_kind::list, luil::ui_element_kind::list_scrollbar, u8"items", u8"순서를 바꾸는 목록");
    require_named(luil::ui_element_kind::list, luil::ui_element_kind::list_scrollbar, u8"tree", u8"접는 트리");
    require_named(luil::ui_element_kind::virtual_list, luil::ui_element_kind::scroll_area_bar, u8"log", u8"가상 목록");
    // 묶은 목록은 막대를 자기 안에 세우지 않고 데모의 스크롤 뷰에 든다. 목록 자신의 이름만 본다.
    const luil::ui_element* const grouped { tree.find({ luil::ui_element_kind::grouped_list, u8"history" }) };
    REQUIRE(grouped != nullptr);
    REQUIRE(grouped->accessibility().name == u8"그룹 머리행 목록");
    const luil::ui_element* const handle { tree.find({ demo::kind_list_split }) };
    REQUIRE(handle != nullptr);
    REQUIRE(handle->accessibility().name == u8"그룹 목록 높이 손잡이");
}

TEST_CASE("A row dropped on another on the lists page takes that row's place, down to the last row", "[demo][lists]")
{
    // 목록은 자기 자신만 빼고 모든 행을 놓을 자리로 받는다 (`accepts_reorder_drop`). 받은 놓기는 늘 순서를 바꾼다.
    demo::lists_page page {};
    const auto top_of = [&page](const int number) {
        const luil::ui_tree tree { arranged(page.build(800.0f, 600.0f, 1.0f)) };
        const luil::ui_element* const row { tree.find({ luil::ui_element_kind::list_row, u8"항목 " + demo::to_u8(number) }) };
        REQUIRE(row != nullptr);
        return row->bounds().y;
    };
    // 바로 아래 이웃에 놓으면 둘이 자리를 바꾼다. 대상의 앞에 끼우던 때는 제자리였다.
    send(page, demo::reorder_intent { u8"항목 1", u8"항목 2" });
    REQUIRE(top_of(2) < top_of(1));
    REQUIRE(top_of(1) < top_of(3));
    // 마지막 행에 놓으면 맨 끝이 된다. 전에는 맨 끝으로 옮길 길이 없었다.
    send(page, demo::reorder_intent { u8"항목 1", u8"항목 24" });
    REQUIRE(top_of(23) < top_of(24));
    REQUIRE(top_of(24) < top_of(1));
    // 위로 옮기면 대상의 앞이다.
    send(page, demo::reorder_intent { u8"항목 1", u8"항목 3" });
    REQUIRE(top_of(2) < top_of(1));
    REQUIRE(top_of(1) < top_of(3));
}

namespace {
    [[nodiscard]] const luil::table_config& changes_table(const luil::ui_tree& tree)
    {
        const auto* const table { dynamic_cast<const luil::table_element*>(tree.find({ luil::ui_element_kind::table, u8"workbench-changes" })) };
        REQUIRE(table != nullptr);
        return table->config();
    }

    [[nodiscard]] const luil::table_column& changes_column(const luil::table_config& config, const std::u8string_view key)
    {
        const auto column { std::ranges::find(config.columns, key, &luil::table_column::key) };
        REQUIRE(column != config.columns.end());
        return *column;
    }

    // 작업대 페이지를 controller에 싣고, 낸 메시지를 페이지에 돌려준 뒤 새 tree를 다시 싣는다.
    class workbench_driver
    {
    public:
        workbench_driver()
        {
            publish();
        }

        void key(const luil::key_code code, const bool control = false, const bool shift = false, const bool alt = false)
        {
            apply(controller_.process(luil::key_pressed_event { code, control, shift, alt, false, {} }));
        }

        void click(const luil::ui_element_id& id)
        {
            const luil::ui_element* const element { tree_->find(id) };
            REQUIRE(element != nullptr);
            const luil::rect_f box { element->bounds() };
            const float x { box.x + box.width / 2.0f };
            const float y { box.y + box.height / 2.0f };
            apply(controller_.process(luil::pointer_pressed_event { x, y, luil::pointer_button::left, {} }));
            apply(controller_.process(luil::pointer_released_event { x, y, luil::pointer_button::left, {} }));
        }

        template<typename Intent>
        void post(Intent intent)
        {
            send(page, std::move(intent));
            publish();
        }

        [[nodiscard]] const luil::table_config& table() const
        {
            return changes_table(*tree_);
        }

        demo::workbench_page page {};

    private:
        void apply(const std::vector<luil::input_action>& actions)
        {
            for (const luil::input_action& action : actions)
                if (const auto* const message { std::get_if<luil::app_message>(&action) }; message != nullptr)
                    static_cast<void>(page.handle(*message));
            publish();
        }

        void publish()
        {
            tree_ = std::make_shared<const luil::ui_tree>(arranged(page.build(1000.0f, 700.0f, 1.0f), 1000.0f, 700.0f));
            controller_.set_tree(tree_);
        }

        luil::interaction_controller controller_ {};
        std::shared_ptr<const luil::ui_tree> tree_ {};
    };
}

TEST_CASE("The workbench table header takes the keys for sorting, widths, order and the column menu", "[demo][workbench][table-header-keys]")
{
    workbench_driver driver {};
    // 경로 오름차순의 첫 행이다.
    driver.click(luil::virtual_list_row_id(u8"workbench-changes", u8"trunk/CMakeLists.txt"));
    REQUIRE(driver.table().header_column.empty());

    // 첫 행의 ↑가 머리글로 올라가고 ←·→가 열을 옮긴다.
    driver.key(luil::key_code::arrow_up);
    REQUIRE(driver.table().header_column == u8"path");
    driver.key(luil::key_code::arrow_right);
    REQUIRE(driver.table().header_column == u8"status");

    driver.key(luil::key_code::enter);
    REQUIRE(changes_column(driver.table(), u8"status").sort == luil::sort_direction::ascending);
    REQUIRE(driver.table().header_column == u8"status");

    const float width { changes_column(driver.table(), u8"status").width };
    driver.key(luil::key_code::arrow_right, false, false, true);
    REQUIRE(changes_column(driver.table(), u8"status").width == width + luil::table_key_resize_step);
    REQUIRE(driver.page.undo_state().can_undo);

    driver.key(luil::key_code::arrow_right, true, true);
    REQUIRE(driver.table().columns[2].key == u8"status");
    REQUIRE(driver.table().header_column == u8"status");

    // Shift+F10은 그 열의 메뉴를 연다. 정렬할 수 있는 열은 항목이 셋이다.
    driver.key(luil::key_code::f10, false, true);
    const auto column_menu { driver.page.make_popups(1.0f) };
    REQUIRE(column_menu.size() == 1u);
    REQUIRE(column_menu.front().id == u8"workbench-column-menu");
    REQUIRE(column_menu.front().tree->ids_of_kind(luil::ui_element_kind::menu_item).size() == 3u);
    driver.post(demo::workbench_menu_select_intent { u8"column-default-width" });
    REQUIRE(driver.page.make_popups(1.0f).empty());
    REQUIRE(changes_column(driver.table(), u8"status").width == width);
    driver.post(demo::workbench_undo_intent {});
    REQUIRE(changes_column(driver.table(), u8"status").width == width + luil::table_key_resize_step);

    driver.post(demo::workbench_column_menu_intent { u8"size", 10.0f, 10.0f });
    driver.post(demo::workbench_menu_select_intent { u8"column-descending" });
    REQUIRE(changes_column(driver.table(), u8"size").sort == luil::sort_direction::descending);
    // 정렬할 수 없는 열의 메뉴에는 폭 항목만 있다.
    driver.post(demo::workbench_column_menu_intent { u8"folder", 10.0f, 10.0f });
    REQUIRE(driver.page.make_popups(1.0f).front().tree->ids_of_kind(luil::ui_element_kind::menu_item).size() == 1u);
    driver.post(demo::workbench_menu_close_intent {});

    driver.key(luil::key_code::arrow_down);
    REQUIRE(driver.table().header_column.empty());
}

TEST_CASE("The workbench clears the header cursor when the app picks or moves rows", "[demo][workbench][table-header-keys]")
{
    workbench_driver driver {};
    const std::u8string row { u8"trunk/CMakeLists.txt" };
    const auto require_cleared {
        [&](auto intent) {
            driver.post(demo::workbench_header_column_intent { u8"size" });
            REQUIRE(driver.table().header_column == u8"size");
            driver.post(std::move(intent));
            REQUIRE(driver.table().header_column.empty());
        }
    };
    require_cleared(demo::workbench_change_pick_intent { row });
    require_cleared(demo::workbench_change_move_intent { row });
    require_cleared(demo::workbench_change_toggle_intent { row });
    require_cleared(demo::workbench_change_selection_intent { row, true });
    require_cleared(demo::workbench_change_select_all_intent {});
    require_cleared(demo::workbench_menu_intent { row, 10.0f, 10.0f });
    // 커서가 선 행이 사라지면 행 커서가 옮겨 간다.
    driver.post(demo::workbench_change_pick_intent { row });
    require_cleared(demo::workbench_remove_intent { { row } });

    // 정렬과 열 순서는 행 커서를 옮기지 않으므로 머리글 커서가 남는다.
    driver.post(demo::workbench_header_column_intent { u8"size" });
    driver.post(demo::workbench_sort_intent { u8"size" });
    driver.post(demo::workbench_reorder_column_intent { u8"size", u8"status" });
    REQUIRE(driver.table().header_column == u8"size");

    // 절대 폭은 한 번이 한 걸음이다. 같은 값이 다시 와도 걸음이 늘지 않는다.
    const float width { changes_column(driver.table(), u8"path").width };
    driver.post(demo::workbench_resize_to_intent { u8"path", width + 60.0f });
    driver.post(demo::workbench_resize_to_intent { u8"path", width + 60.0f });
    REQUIRE(changes_column(driver.table(), u8"path").width == width + 60.0f);
    driver.post(demo::workbench_undo_intent {});
    REQUIRE(changes_column(driver.table(), u8"path").width == width);
}

TEST_CASE("Finding text in the workbench diff leaves three lines above it at any system text size", "[demo][workbench][font-scale]")
{
    struct system_font_reset
    {
        ~system_font_reset()
        {
            static_cast<void>(luil::set_system_font_sizes({}));
        }
    } const reset {};
    for (const float ratio : { 1.0f, 2.25f })
    {
        CAPTURE(ratio);
        std::vector<float> sizes {};
        for (int size { 0 }; size <= 64; ++size)
            sizes.push_back(static_cast<float>(size) * ratio);
        REQUIRE(luil::set_system_font_sizes(std::move(sizes)));

        demo::workbench_page page {};
        send(page, demo::workbench_change_pick_intent { u8"trunk/CMakeLists.txt" });
        const std::u8string wanted { u8"constexpr int row_height" };
        send(page, demo::edit_intent { { .target = demo::target_workbench_find, .text = wanted } });
        const luil::ui_tree tree { arranged(page.build(1000.0f, 700.0f, 1.0f), 1000.0f, 700.0f) };
        const auto* const diff { dynamic_cast<const luil::text_area_element*>(tree.find({ demo::kind_workbench_diff })) };
        REQUIRE(diff != nullptr);
        const std::u8string_view text { diff->text_input()->text };
        const std::size_t match { text.find(wanted) };
        REQUIRE(match != std::u8string_view::npos);
        const auto line { std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(match), u8'\n') };
        REQUIRE(line > 3);
        CHECK(diff->config().scroll_offset == static_cast<float>(line - 3) * diff->line_rect(static_cast<std::size_t>(line))->height);
    }
}

TEST_CASE("A page layout names its body after the first heading and leaves it nameless without one", "[demo][scroll]")
{
    // 기본 페이지는 앱 빌드에만 들어 여기서 짓지 않는다. 같은 `page_layout`을 쓰므로 이 사례가 그 자리를 덮는다.
    demo::page_layout titled { u8"titled" };
    titled.heading(u8"첫 제목", u8"설명");
    titled.heading(u8"둘째 제목", u8"설명");
    require_body_name(arranged(titled.finish(0.0f, scroll_gallery)), u8"titled", u8"첫 제목");

    demo::page_layout plain { u8"plain" };
    plain.add(demo::make_label({ demo::kind_text, u8"plain/line" }, u8"제목 없는 본문", 12.0f, luil::label_color_role::dim), 20.0f);
    require_body_name(arranged(plain.finish(0.0f, scroll_gallery)), u8"plain", u8"");
}

TEST_CASE("Every editable field of the demo has a text target", "[demo][text-input]")
{
    // 편집 대상이 없는 칸은 키 입력이 닿지 않고 UIA Value가 읽기 전용으로 답한다. 칸을 더하면 이 표에도 더한다.
    struct field
    {
        luil::ui_element_kind kind {};
        luil::text_input_target target {};
    };
    const field fields[] {
        { demo::kind_number_input, demo::target_number },
        { demo::kind_note_input, demo::target_note },
        { demo::kind_memo_input, demo::target_memo },
        { demo::kind_link_view_input, demo::target_link_view },
        { demo::kind_code_input, demo::target_code },
        { demo::kind_line_break_input, demo::target_line_break },
        { demo::kind_rich_editor_input, demo::target_rich_editor },
        { demo::kind_tool_note_input, demo::target_tool_note },
        { demo::kind_dropdown_search_input, demo::target_dropdown_search },
        { demo::kind_tool_menu_search_input, demo::target_tool_menu_search },
        { demo::kind_network_url_input, demo::target_network_url },
        { demo::kind_workbench_summary_input, demo::target_workbench_summary },
        { demo::kind_workbench_author_input, demo::target_workbench_author },
        { demo::kind_workbench_diff, demo::target_workbench_diff },
        { demo::kind_workbench_find_input, demo::target_workbench_find },
        { luil::ui_element_kind::command_palette_search, demo::target_palette },
        { demo::kind_gallery_color_hex_input, demo::target_gallery_color_hex },
        { demo::kind_popups_color_hex_input, demo::target_popups_color_hex },
    };
    for (const field& each : fields)
    {
        const std::optional<luil::text_input_target> target { demo::text_target_of_kind(each.kind) };
        REQUIRE(target.has_value());
        REQUIRE(*target == each.target);
    }
    // 글이 아닌 element는 편집 대상이 없다.
    REQUIRE(demo::text_target_of_kind(demo::kind_text).has_value() == false);
}

namespace {
    [[nodiscard]] luil::ui_tree zoom_tree(demo::zoom_page& page)
    {
        return arranged(page.build(800.0f, 600.0f, 1.0f));
    }

    // UIA가 되읽는 줌 단추의 이름이다. 단추의 글이 곧 접근 이름이다.
    [[nodiscard]] std::u8string zoom_button_name(const luil::ui_tree& tree, const luil::ui_element_kind kind)
    {
        const luil::ui_element* const button { tree.find({ kind, u8"diagram" }) };
        REQUIRE(button != nullptr);
        return button->accessibility().name;
    }

    // 줌 단추 글을 바꾸는 단추를 눌러 나온 메시지를 페이지에 넘긴다. 누름은 tree에 있던 그 액션이다.
    void press_zoom_labels(demo::zoom_page& page, const luil::ui_tree& tree)
    {
        const luil::ui_element_id id { demo::kind_layout, u8"zoom-label-toggle" };
        const luil::ui_element* const button { tree.find(id) };
        REQUIRE(button != nullptr);
        const luil::ui_action* const action { button->action(luil::ui_trigger::left_click) };
        REQUIRE(action != nullptr);
        const luil::input_action pressed { first_action((*action)(luil::ui_action_context { id, 0.0f, 0.0f })) };
        REQUIRE(page.handle(std::get<luil::app_message>(pressed)));
    }
}

TEST_CASE("The desktop zoom page switches its button names between the default language and English", "[demo][zoom][default-text]")
{
    demo::zoom_page page {};
    auto tree { zoom_tree(page) };
    REQUIRE(zoom_button_name(tree, luil::ui_element_kind::zoom_decrease) == u8"축소");
    REQUIRE(zoom_button_name(tree, luil::ui_element_kind::zoom_increase) == u8"확대");
    REQUIRE(zoom_button_name(tree, luil::ui_element_kind::zoom_fit) == u8"맞춤");
    REQUIRE(label_text(tree, u8"zoom-label-language") == u8"줌 단추 글: 기본");

    // 바꾸는 단추는 반대 언어를 절대 값으로 보낸다.
    press_zoom_labels(page, tree);
    tree = zoom_tree(page);
    REQUIRE(zoom_button_name(tree, luil::ui_element_kind::zoom_decrease) == u8"Out");
    REQUIRE(zoom_button_name(tree, luil::ui_element_kind::zoom_increase) == u8"In");
    REQUIRE(zoom_button_name(tree, luil::ui_element_kind::zoom_fit) == u8"Fit");
    REQUIRE(label_text(tree, u8"zoom-label-language") == u8"줌 단추 글: English");

    // 같은 메시지가 거듭 와도 결과가 같다.
    send(page, demo::zoom_labels_intent { true });
    REQUIRE(zoom_button_name(zoom_tree(page), luil::ui_element_kind::zoom_fit) == u8"Fit");

    press_zoom_labels(page, tree);
    tree = zoom_tree(page);
    REQUIRE(zoom_button_name(tree, luil::ui_element_kind::zoom_decrease) == u8"축소");
    REQUIRE(label_text(tree, u8"zoom-label-language") == u8"줌 단추 글: 기본");
}

TEST_CASE("The rotation dial of the desktop zoom page is a slider that keys and assistive tools turn", "[demo][zoom][accessibility]")
{
    demo::zoom_page page {};
    send(page, demo::rotate_intent { 30.0f, {} });
    const auto tree { zoom_tree(page) };
    const luil::ui_element_id id { demo::kind_layout, u8"zoom-rotation-dial" };
    const luil::ui_element* const dial { tree.find(id) };
    REQUIRE(dial != nullptr);
    REQUIRE(dial->focusable());

    const luil::access_info info { luil::access_info_of(*dial) };
    REQUIRE(info.role == luil::access_role::slider);
    REQUIRE(info.name == u8"회전 다이얼");
    REQUIRE(info.value == u8"30°");
    REQUIRE(info.range.has_value());
    REQUIRE(info.range->value == Catch::Approx(30.0f));
    REQUIRE(info.range->step == Catch::Approx(15.0f));

    // 값 정하기는 절대 각도 메시지가 되어 페이지의 각도가 그 값이 된다. 범위 밖은 끝으로 자른다.
    const auto set_value = [&dial](const float value) {
        luil::access_request request { .command = luil::access_command::set_value };
        request.value = value;
        return dial->access_actions(request);
    };
    const std::optional<std::vector<luil::input_action>> turned { set_value(-45.0f) };
    REQUIRE(turned.has_value());
    REQUIRE(turned->size() == 1u);
    REQUIRE(page.handle(std::get<luil::app_message>(turned->front())));
    REQUIRE(luil::access_info_of(*zoom_tree(page).find(id)).range->value == Catch::Approx(-45.0f));
    REQUIRE(set_value(30.0f)->empty());

    // 키는 controller를 거쳐 온다. Tab으로 다이얼에 가서 오른쪽·위는 15도 더하고 Home은 0도다.
    demo::zoom_page keyed {};
    luil::interaction_controller controller {};
    std::shared_ptr<const luil::ui_tree> current {};
    const auto publish = [&] {
        current = std::make_shared<const luil::ui_tree>(zoom_tree(keyed));
        controller.set_tree(current);
    };
    const auto press = [&](const luil::key_code code) {
        for (const luil::input_action& action : controller.process(luil::key_pressed_event { code }))
            if (const auto* const message { std::get_if<luil::app_message>(&action) }; message != nullptr)
                static_cast<void>(keyed.handle(*message));
        publish();
    };
    const auto degrees = [&] { return luil::access_info_of(*current->find(id)).range->value; };
    publish();
    for (int count { 0 }; count < 40 && controller.snapshot().focused != id; ++count)
        press(luil::key_code::tab);
    REQUIRE(controller.snapshot().focused == id);

    press(luil::key_code::arrow_right);
    REQUIRE(degrees() == Catch::Approx(15.0f));
    press(luil::key_code::arrow_up);
    REQUIRE(degrees() == Catch::Approx(30.0f));
    press(luil::key_code::arrow_left);
    REQUIRE(degrees() == Catch::Approx(15.0f));
    press(luil::key_code::page_up);
    REQUIRE(degrees() == Catch::Approx(60.0f));
    press(luil::key_code::home);
    REQUIRE(degrees() == Catch::Approx(0.0f));
    press(luil::key_code::end);
    REQUIRE(degrees() == Catch::Approx(180.0f));
}

TEST_CASE("Repeating an absolute turn of the zoom page dial lands on one angle while repeated arrow steps add up", "[demo][zoom][accessibility]")
{
    // 다음 frame이 서기 전에 겹친 요청이다. tree를 다시 짓지 않고 메시지만 페이지에 넘긴다.
    const luil::ui_element_id id { demo::kind_layout, u8"zoom-rotation-dial" };
    const auto deliver = [](demo::zoom_page& page, const std::vector<luil::input_action>& actions) {
        for (const luil::input_action& action : actions)
            if (const auto* const message { std::get_if<luil::app_message>(&action) }; message != nullptr)
                static_cast<void>(page.handle(*message));
    };
    const auto degrees = [&id](demo::zoom_page& page) { return luil::access_info_of(*zoom_tree(page).find(id)).range->value; };

    demo::zoom_page spoken {};
    send(spoken, demo::rotate_intent { 10.0f, {} });
    const auto published { zoom_tree(spoken) };
    luil::access_request request { .command = luil::access_command::set_value };
    request.value = 30.0f;
    for (int count { 0 }; count < 2; ++count)
    {
        const auto actions { published.find(id)->access_actions(request) };
        REQUIRE(actions.has_value());
        deliver(spoken, *actions);
    }
    CHECK(degrees(spoken) == Catch::Approx(30.0f));

    const auto press_twice = [&](const luil::key_code code) {
        demo::zoom_page page {};
        send(page, demo::rotate_intent { 10.0f, {} });
        luil::interaction_controller controller {};
        controller.set_tree(std::make_shared<const luil::ui_tree>(zoom_tree(page)));
        for (int count { 0 }; count < 40 && controller.snapshot().focused != id; ++count)
            static_cast<void>(controller.process(luil::key_pressed_event { luil::key_code::tab }));
        REQUIRE(controller.snapshot().focused == id);
        for (int count { 0 }; count < 2; ++count)
            deliver(page, controller.process(luil::key_pressed_event { code }));
        return degrees(page);
    };
    CHECK(press_twice(luil::key_code::home) == Catch::Approx(0.0f).margin(0.001f));
    CHECK(press_twice(luil::key_code::end) == Catch::Approx(180.0f));
    // 화살표와 Page는 변화량이라 두 번이 두 걸음이다.
    CHECK(press_twice(luil::key_code::arrow_right) == Catch::Approx(40.0f));
    CHECK(press_twice(luil::key_code::page_up) == Catch::Approx(100.0f));
}

TEST_CASE("The desktop zoom page puts the language switch after the fit buttons in the same row", "[demo][zoom][default-text]")
{
    demo::zoom_page page {};
    const auto tree { zoom_tree(page) };
    const luil::ui_element* const controls { tree.find({ luil::ui_element_kind::zoom_controls, u8"diagram" }) };
    const luil::ui_element* const fit_height { tree.find({ demo::kind_layout, u8"zoom-fit-height" }) };
    const luil::ui_element* const toggle { tree.find({ demo::kind_layout, u8"zoom-label-toggle" }) };
    const luil::ui_element* const language { tree.find({ demo::kind_text, u8"zoom-label-language" }) };
    REQUIRE(controls != nullptr);
    REQUIRE(fit_height != nullptr);
    REQUIRE(toggle != nullptr);
    REQUIRE(language != nullptr);
    // 한 줄에 놓이고 800 폭 창 안에 든다.
    REQUIRE(toggle->bounds().x >= fit_height->bounds().x + fit_height->bounds().width);
    REQUIRE(language->bounds().x >= toggle->bounds().x + toggle->bounds().width);
    REQUIRE(language->bounds().x + language->bounds().width <= 800.0f);
    REQUIRE(toggle->bounds().y == Catch::Approx(controls->bounds().y));
}

namespace {
    // 글꼴이 넓은 쪽을 본뜬 측정기다: 로마자는 글자 크기의 0.6배, 그 밖(한글)은 1배. 이 폭이면 56dp 단추에 글꼴 배율 1.1에서
    // 일곱 글자쯤 들어, 여덟 글자인 "Zoom out"이 들지 않는다. 설치 글꼴에 기대지 않아 어느 기기에서나 같다.
    [[nodiscard]] float wide_sans_width(const std::u8string_view text, const float pixel_size)
    {
        float em { 0.0f };
        for (const char8_t byte : text)
        {
            if ((byte & 0xC0u) == 0x80u)
                continue;
            em += byte < 0x80u ? 0.6f : 1.0f;
        }
        return em * pixel_size;
    }

    const luil::text_measurer wide_sans_measurer { wide_sans_width };
}

TEST_CASE("The English zoom button names of the desktop page fit their buttons at a 1.1 font scale", "[demo][zoom][default-text]")
{
    // 줌 단추의 폭은 라이브러리가 정한다(56dp). 영어 글이 길면 "Zoom o…"로 잘리므로 데모는 짧은 글을 쓴다.
    demo::zoom_page page {};
    send(page, demo::zoom_labels_intent { true });
    const auto tree { zoom_tree(page) };
    const luil::measure_context measure { .scale = 1.0f, .measurer = &wide_sans_measurer };
    for (const luil::ui_element_kind kind : { luil::ui_element_kind::zoom_decrease, luil::ui_element_kind::zoom_increase, luil::ui_element_kind::zoom_fit })
    {
        const luil::ui_element* const button { tree.find({ kind, u8"diagram" }) };
        REQUIRE(button != nullptr);
        const float text_width { measure.text_width(button->accessibility().name, measure.style_metrics().body_font_size) };
        REQUIRE(text_width * 1.1f <= button->bounds().width);
    }
}

namespace {
    // 별점 줄의 label이 그린 글이다. 줄마다 "이름: 3 / 5" 꼴이고 화면과 보조 기술이 같은 말을 한다.
    [[nodiscard]] std::u8string rating_label(const luil::ui_tree& tree, const std::u8string& line)
    {
        return label_text(tree, u8"gallery/rating-" + line + u8"-value");
    }

    [[nodiscard]] const luil::ui_element& rating_of(const luil::ui_tree& tree, const std::u8string& line)
    {
        const luil::ui_element* const rating { tree.find({ luil::ui_element_kind::rating, u8"gallery/rating-" + line }) };
        REQUIRE(rating != nullptr);
        return *rating;
    }

    // 낸 메시지에서 별점 intent를 꺼낸다.
    [[nodiscard]] demo::gallery_rating_intent rating_intent_of(const luil::input_action& action)
    {
        const auto* const message { std::get_if<luil::app_message>(&action) };
        REQUIRE(message != nullptr);
        const auto* const intent { message->get<demo::gallery_rating_intent>() };
        REQUIRE(intent != nullptr);
        return *intent;
    }
}

TEST_CASE("The gallery rating card draws whole, half and average lines and reads each value back", "[demo][gallery][rating]")
{
    demo::gallery_page page {};
    const auto tree { arranged(page.build_controls()) };

    // 줄마다 label이 값을 그린다. UIA가 이름으로 되읽는 말이다.
    REQUIRE(rating_label(tree, u8"whole") == u8"별점: 3 / 5");
    REQUIRE(rating_label(tree, u8"half") == u8"반 별: 3.5 / 5");
    REQUIRE(rating_label(tree, u8"average") == u8"평균: 4.3 / 5");

    // 별점 요소의 접근 값도 같은 글이다. 이름은 줄마다 다르다.
    const luil::access_info whole { rating_of(tree, u8"whole").accessibility() };
    REQUIRE(whole.role == luil::access_role::slider);
    REQUIRE(whole.name == u8"별점");
    REQUIRE(whole.value == u8"3 / 5");
    REQUIRE(whole.range == luil::access_range { 0.0f, 5.0f, 3.0f, 1.0f, 1.0f });
    const luil::access_info half { rating_of(tree, u8"half").accessibility() };
    REQUIRE(half.name == u8"반 별 점수");
    REQUIRE(half.value == u8"3.5 / 5");
    REQUIRE(half.range == luil::access_range { 0.0f, 5.0f, 3.5f, 0.5f, 1.0f });
    const luil::access_info average { rating_of(tree, u8"average").accessibility() };
    REQUIRE(average.name == u8"평균 점수");
    REQUIRE(average.value == u8"4.3 / 5");

    // 정수 별은 칸이 다섯, 반 별은 열이고, 평균은 표시 전용이라 칸이 없다.
    REQUIRE(rating_of(tree, u8"whole").children().size() == 5u);
    REQUIRE(rating_of(tree, u8"half").children().size() == 10u);
    REQUIRE(rating_of(tree, u8"average").children().empty());
    REQUIRE(luil::plan_access_request(rating_of(tree, u8"average"), { luil::access_command::set_value, 4.0f }).has_value() == false);
}

TEST_CASE("A star click, a value set from assistive technology and the reset button change the rating lines", "[demo][gallery][rating]")
{
    demo::gallery_page page {};
    auto tree { arranged(page.build_controls()) };

    // 별 3은 지금 값이라 다시 누르면 지운다. 별 4는 4를 매긴다.
    const luil::ui_element& whole { rating_of(tree, u8"whole") };
    const luil::ui_action* const clear { whole.children()[2]->action(luil::ui_trigger::left_click) };
    REQUIRE(clear != nullptr);
    const demo::gallery_rating_intent cleared { rating_intent_of(first_action((*clear)({ whole.children()[2]->id() }))) };
    REQUIRE(cleared.key == u8"whole");
    REQUIRE(cleared.value == 0.0f);
    const luil::ui_action* const fourth { whole.children()[3]->action(luil::ui_trigger::left_click) };
    REQUIRE(fourth != nullptr);
    const demo::gallery_rating_intent chosen { rating_intent_of(first_action((*fourth)({ whole.children()[3]->id() }))) };
    REQUIRE(chosen.value == 4.0f);
    send(page, chosen);
    tree = arranged(page.build_controls());
    REQUIRE(rating_label(tree, u8"whole") == u8"별점: 4 / 5");
    REQUIRE(rating_label(tree, u8"half") == u8"반 별: 3.5 / 5");

    // 보조 기술의 값 정하기는 가장 가까운 별로 반올림해 같은 메시지를 낸다. 반 별 줄은 반 별이 걸음이다.
    const luil::ui_element& half { rating_of(tree, u8"half") };
    const auto plan { luil::plan_access_request(half, { luil::access_command::set_value, 1.3f }) };
    REQUIRE(plan.has_value());
    const demo::gallery_rating_intent set { rating_intent_of(first_action(*plan)) };
    REQUIRE(set.key == u8"half");
    REQUIRE(set.value == 1.5f);
    send(page, set);
    tree = arranged(page.build_controls());
    REQUIRE(rating_label(tree, u8"half") == u8"반 별: 1.5 / 5");

    // 범위 밖 값은 앱이 자른다.
    send(page, demo::gallery_rating_intent { u8"whole", 9.0f });
    tree = arranged(page.build_controls());
    REQUIRE(rating_label(tree, u8"whole") == u8"별점: 5 / 5");

    // 초기화 단추는 두 줄을 아직 매기지 않음으로 되돌리고 평균은 그대로다.
    const luil::ui_element* const reset { tree.find({ demo::kind_layout, u8"gallery/rating-reset" }) };
    REQUIRE(reset != nullptr);
    const luil::ui_action* const pressed { reset->action(luil::ui_trigger::left_click) };
    REQUIRE(pressed != nullptr);
    send(page, rating_intent_of(first_action((*pressed)({ reset->id() }))));
    tree = arranged(page.build_controls());
    REQUIRE(rating_label(tree, u8"whole") == u8"별점: 0 / 5");
    REQUIRE(rating_label(tree, u8"half") == u8"반 별: 0 / 5");
    REQUIRE(rating_label(tree, u8"average") == u8"평균: 4.3 / 5");

    // 상태 초기화는 처음 값으로 돌린다.
    send(page, demo::gallery_reset_intent {});
    tree = arranged(page.build_controls());
    REQUIRE(rating_label(tree, u8"whole") == u8"별점: 3 / 5");
    REQUIRE(rating_label(tree, u8"half") == u8"반 별: 3.5 / 5");
}

namespace {
    [[nodiscard]] std::u8string color_part(const std::u8string_view owner, const std::u8string_view part)
    {
        std::u8string text { owner };
        text += u8'\u001f';
        text += part;
        return text;
    }

    // 초안 전체를 이 글로 바꾸는 편집 메시지다. 앱 정책이 칸의 kind를 이 대상으로 옮긴다.
    [[nodiscard]] demo::edit_intent replace_draft(const luil::text_input_target target, const std::u8string_view text)
    {
        luil::text_edit_request request {};
        request.target = target;
        request.command = luil::text::text_edit_command::replace_all;
        request.text = std::u8string { text };
        request.offset = request.text.size();
        return demo::edit_intent { request };
    }

    // 액션 하나를 페이지에 그대로 전한다.
    template<typename Page>
    void deliver_action(Page& page, const luil::input_action& action)
    {
        const auto* const message { std::get_if<luil::app_message>(&action) };
        REQUIRE(message != nullptr);
        REQUIRE(page.handle(*message));
    }
}

TEST_CASE("The gallery color card shows the picker, the presets and the hex field and reads the color back", "[demo][gallery][color-picker]")
{
    demo::gallery_page page {};
    auto tree { arranged(page.build_controls()) };
    REQUIRE(label_text(tree, u8"gallery/color-value") == u8"색: #3366FF80 · 색상 225° · 채도 80% · 명도 100% · 알파 50%");
    const luil::ui_element* const picker { tree.find({ luil::ui_element_kind::color_picker, u8"gallery/color" }) };
    REQUIRE(picker != nullptr);
    REQUIRE(picker->accessibility().value == u8"#3366FF80");
    const luil::ui_element* const hex { tree.find({ demo::kind_gallery_color_hex_input, u8"gallery/color-hex" }) };
    REQUIRE(hex != nullptr);
    REQUIRE(hex->accessibility().value == u8"#3366FF80");
    // 견본 넷이고 첫 견본이 처음 색이다. 알파 막대가 선다.
    for (const std::u8string_view number : { u8"1", u8"2", u8"3", u8"4" })
        REQUIRE(tree.find({ luil::ui_element_kind::color_picker_preset, color_part(u8"gallery/color", number) }) != nullptr);
    REQUIRE(tree.find({ luil::ui_element_kind::color_picker_preset, color_part(u8"gallery/color", u8"1") })->accessibility().name == u8"처음 색");
    REQUIRE(tree.find({ luil::ui_element_kind::color_picker_bar, color_part(u8"gallery/color", u8"alpha") }) != nullptr);

    // 보조 기술이 색상 막대를 120도로 정하면 label과 16진 칸이 함께 바뀐다.
    const luil::ui_element* const hue { tree.find({ luil::ui_element_kind::color_picker_bar, color_part(u8"gallery/color", u8"hue") }) };
    REQUIRE(hue != nullptr);
    const auto plan { luil::plan_access_request(*hue, { luil::access_command::set_value, 120.0f }) };
    REQUIRE(plan.has_value());
    deliver_action(page, first_action(*plan));
    tree = arranged(page.build_controls());
    REQUIRE(label_text(tree, u8"gallery/color-value") == u8"색: #33FF3380 · 색상 120° · 채도 80% · 명도 100% · 알파 50%");
    REQUIRE(tree.find({ demo::kind_gallery_color_hex_input, u8"gallery/color-hex" })->accessibility().value == u8"#33FF3380");

    // 회색 견본은 지금 색상을 지킨다.
    const luil::ui_element* const gray { tree.find({ luil::ui_element_kind::color_picker_preset, color_part(u8"gallery/color", u8"3") }) };
    REQUIRE(gray != nullptr);
    deliver_action(page, first_action((*gray->action(luil::ui_trigger::left_click))({ gray->id() })));
    tree = arranged(page.build_controls());
    REQUIRE(label_text(tree, u8"gallery/color-value") == u8"색: #808080FF · 색상 120° · 채도 0% · 명도 50% · 알파 100%");

    // 초기화는 처음 색으로 돌린다.
    send(page, demo::gallery_reset_intent {});
    tree = arranged(page.build_controls());
    REQUIRE(label_text(tree, u8"gallery/color-value") == u8"색: #3366FF80 · 색상 225° · 채도 80% · 명도 100% · 알파 50%");
}

TEST_CASE("A typed hex color is filtered, committed when the field is left and marks a bad draft", "[demo][gallery][color-picker]")
{
    demo::gallery_page page {};
    // 넣는 글은 16진 글자만 남는다. 칸을 떠나는 훅이 확정 메시지를 낸다.
    send(page, replace_draft(demo::target_gallery_color_hex, u8"색 #00 80 00"));
    auto tree { arranged(page.build_controls()) };
    const luil::ui_element* const hex { tree.find({ demo::kind_gallery_color_hex_input, u8"gallery/color-hex" }) };
    REQUIRE(hex != nullptr);
    REQUIRE(hex->accessibility().value == u8"#008000");
    REQUIRE(hex->focus_leave_action() != nullptr);
    deliver_action(page, first_action((*hex->focus_leave_action())({ hex->id() })));
    tree = arranged(page.build_controls());
    REQUIRE(label_text(tree, u8"gallery/color-value") == u8"색: #008000FF · 색상 120° · 채도 100% · 명도 50% · 알파 100%");
    REQUIRE(tree.find({ demo::kind_gallery_color_hex_input, u8"gallery/color-hex" })->accessibility().value == u8"#008000FF");

    // 읽히지 않는 초안은 칸을 붉게 두고 색은 그대로다.
    send(page, replace_draft(demo::target_gallery_color_hex, u8"#12"));
    send(page, demo::gallery_color_commit_intent {});
    tree = arranged(page.build_controls());
    REQUIRE(tree.find({ demo::kind_gallery_color_hex_input, u8"gallery/color-hex" })->accessibility().invalid);
    REQUIRE(label_text(tree, u8"gallery/color-value") == u8"색: #008000FF · 색상 120° · 채도 100% · 명도 50% · 알파 100%");
    // 다른 페이지의 칸 편집은 받지 않는다.
    REQUIRE(page.handle(luil::app_message { replace_draft(demo::target_popups_color_hex, u8"#000") }) == false);
}

namespace {
    const luil::ui_element_id color_field_id { luil::ui_element_kind::color_field, u8"popups/color-field" };

    [[nodiscard]] std::optional<luil::ui_popup> color_popup_of(const demo::popups_page& page)
    {
        for (luil::ui_popup& popup : page.make_popups(1.0f, { 0.0f, 0.0f, 800.0f, 2000.0f }))
            if (popup.id == u8"color-popup")
                return std::move(popup);
        return std::nullopt;
    }
}

TEST_CASE("The color field opens a picker popup under it and asks to focus the plane", "[demo][popups][color-picker]")
{
    demo::popups_page page {};
    auto tree { arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f) };
    REQUIRE(label_text(tree, u8"popups/color-state") == u8"색 칸: 닫힘 · #3366FF");
    REQUIRE(page.make_focus_request().has_value() == false);
    const luil::ui_element* const field { tree.find(color_field_id) };
    REQUIRE(field != nullptr);
    REQUIRE(field->accessibility().name == u8"글자 색");
    REQUIRE(field->accessibility().value == u8"#3366FF");

    // 누르면 여는 메시지이고, 열면 popup 표면의 판으로 초점을 옮기는 요청이 실린다.
    deliver_action(page, first_action((*field->action(luil::ui_trigger::left_click))({ field->id() })));
    const std::optional<luil::focus_request> focus { page.make_focus_request() };
    REQUIRE(focus.has_value());
    REQUIRE(focus->surface == u8"color-popup");
    REQUIRE(focus->target == luil::color_picker_element::plane_id(u8"popups/color"));
    tree = arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f);
    REQUIRE(label_text(tree, u8"popups/color-state") == u8"색 칸: 열림 · #3366FF");
    REQUIRE(tree.find(color_field_id)->accessibility().expanded == true);
    const luil::rect_f bounds { tree.find(color_field_id)->bounds() };
    const std::optional<luil::ui_popup> popup { color_popup_of(page) };
    REQUIRE(popup.has_value());
    REQUIRE(popup->x == bounds.x);
    REQUIRE(popup->y == bounds.y + bounds.height + 2.0f);
    REQUIRE(popup->tree->find(luil::color_picker_element::plane_id(u8"popups/color")) != nullptr);
    REQUIRE(popup->tree->find({ demo::kind_popups_color_hex_input, u8"popups/color-hex" }) != nullptr);
    // 한 번에 하나만 뜬다.
    REQUIRE(page.make_popups(1.0f, { 0.0f, 0.0f, 800.0f, 2000.0f }).size() == 1u);

    // 창 이동·활성 전환에는 남는다. 글을 치는 popup이다.
    REQUIRE(std::holds_alternative<std::monostate>(popup->dismiss(luil::popup_dismiss_reason::surface_moved)));
    REQUIRE(std::holds_alternative<std::monostate>(popup->dismiss(luil::popup_dismiss_reason::activation_changed)));
    // Esc로 닫으면 칸으로 돌아오는 초점 요청을 한 번 더 싣는다.
    deliver_action(page, popup->dismiss(luil::popup_dismiss_reason::escape_key));
    const std::optional<luil::focus_request> back { page.make_focus_request() };
    REQUIRE(back.has_value());
    REQUIRE(back->id == focus->id + 1u);
    REQUIRE(back->surface.empty());
    REQUIRE(back->target == color_field_id);
    REQUIRE(color_popup_of(page).has_value() == false);
    tree = arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f);
    REQUIRE(label_text(tree, u8"popups/color-state") == u8"색 칸: 닫힘 · #3366FF");
}

TEST_CASE("Closing the color popup commits the hex draft typed in it and keeps the hue of a gray", "[demo][popups][color-picker]")
{
    demo::popups_page page {};
    send(page, demo::color_field_intent { true });
    send(page, replace_draft(demo::target_popups_color_hex, u8"#808080"));
    auto tree { arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f) };
    std::optional<luil::ui_popup> popup { color_popup_of(page) };
    REQUIRE(popup.has_value());
    REQUIRE(popup->tree->find({ demo::kind_popups_color_hex_input, u8"popups/color-hex" })->accessibility().value == u8"#808080");

    // 바깥을 눌러 닫으면 popup의 tree가 사라져 떠남 훅이 없다. 닫는 메시지가 초안을 확정하고, 초점은 옮기지 않는다.
    const std::uint64_t opened { page.make_focus_request()->id };
    deliver_action(page, popup->dismiss(luil::popup_dismiss_reason::pointer_press_outside));
    REQUIRE(page.make_focus_request()->id == opened);
    tree = arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f);
    REQUIRE(label_text(tree, u8"popups/color-state") == u8"색 칸: 닫힘 · #808080");

    // 다시 열면 회색에서도 색상은 225도 그대로다.
    send(page, demo::color_field_intent { true });
    tree = arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f);
    popup = color_popup_of(page);
    REQUIRE(popup.has_value());
    const luil::ui_element* const hue { popup->tree->find({ luil::ui_element_kind::color_picker_bar, color_part(u8"popups/color", u8"hue") }) };
    REQUIRE(hue != nullptr);
    REQUIRE(hue->accessibility().range->value == 225.0f);
    REQUIRE(popup->tree->find({ demo::kind_popups_color_hex_input, u8"popups/color-hex" })->accessibility().value == u8"#808080");

    // 칸을 다시 누르는 닫기와 페이지를 떠나는 닫기도 초안을 확정한다.
    send(page, replace_draft(demo::target_popups_color_hex, u8"#f00"));
    send(page, demo::color_field_intent { false });
    tree = arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f);
    REQUIRE(label_text(tree, u8"popups/color-state") == u8"색 칸: 닫힘 · #FF0000");
    send(page, demo::color_field_intent { true });
    send(page, replace_draft(demo::target_popups_color_hex, u8"#00f"));
    page.close_popups();
    tree = arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f);
    REQUIRE(label_text(tree, u8"popups/color-state") == u8"색 칸: 닫힘 · #0000FF");
}

TEST_CASE("Opening another field popup over the open color popup commits the hex draft", "[demo][popups][color-picker]")
{
    demo::popups_page page {};
    send(page, demo::color_field_intent { true });
    send(page, replace_draft(demo::target_popups_color_hex, u8"#808080"));

    // 다른 칸을 누르면 그 칸의 열기 메시지가 바깥 누름 닫기보다 먼저 와 임자를 바꾼다. 늦게 온 닫기는 색 칸이 이미 닫혀 있어 초안을
    // 확정할 길이 없으니, 임자가 바뀌는 자리가 확정해야 한다.
    send(page, demo::field_menu_intent { u8"save", true });
    auto tree { arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f) };
    REQUIRE(label_text(tree, u8"popups/color-state") == u8"색 칸: 닫힘 · #808080");
    REQUIRE(label_text(tree, u8"split-state-save") == u8"저장 메뉴 열림: 열림");
    send(page, demo::color_field_dismiss_intent { luil::popup_dismiss_reason::pointer_press_outside });
    tree = arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f);
    REQUIRE(label_text(tree, u8"popups/color-state") == u8"색 칸: 닫힘 · #808080");
    REQUIRE(label_text(tree, u8"split-state-save") == u8"저장 메뉴 열림: 열림");

    // 읽히지 않는 초안은 색을 바꾸지 않고, 다시 열면 지금 색의 글로 돌아간다.
    send(page, demo::color_field_intent { true });
    send(page, replace_draft(demo::target_popups_color_hex, u8"#12"));
    send(page, demo::field_menu_intent { u8"send", true });
    tree = arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f);
    REQUIRE(label_text(tree, u8"popups/color-state") == u8"색 칸: 닫힘 · #808080");
    REQUIRE(label_text(tree, u8"split-state-send") == u8"보내기 메뉴 열림: 열림");
    send(page, demo::color_field_intent { true });
    tree = arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f);
    const std::optional<luil::ui_popup> popup { color_popup_of(page) };
    REQUIRE(popup.has_value());
    REQUIRE(popup->tree->find({ demo::kind_popups_color_hex_input, u8"popups/color-hex" })->accessibility().value == u8"#808080");
}



namespace {
    // 1000x700 창의 콘텐츠 영역에서 조립해 배치한 검사기 페이지다 (배율 1).
    [[nodiscard]] luil::ui_tree inspector_tree(demo::inspector_page& page)
    {
        return arranged(page.build(1000.0f, 700.0f, 1.0f), 1000.0f, 700.0f);
    }

    [[nodiscard]] std::u8string inspector_button(demo::inspector_page& page, const std::u8string& owner)
    {
        const luil::ui_tree tree { inspector_tree(page) };
        const luil::ui_element* const button { tree.find({ demo::kind_layout, owner }) };
        REQUIRE(button != nullptr);
        return button->accessibility().name;
    }

    [[nodiscard]] std::u8string inspector_number(const std::size_t value)
    {
        const std::string digits { std::to_string(value) };
        return std::u8string { digits.begin(), digits.end() };
    }

    // 단추의 left_click 액션을 실행해 낸 앱 메시지를 페이지에 돌려준다 (UIA Invoke가 타는 길과 같다).
    int press_inspector_button(demo::inspector_page& page, const std::u8string& owner)
    {
        const luil::ui_tree tree { inspector_tree(page) };
        const luil::ui_element* const button { tree.find({ demo::kind_layout, owner }) };
        REQUIRE(button != nullptr);
        const luil::ui_action* const action { button->action(luil::ui_trigger::left_click) };
        REQUIRE(action != nullptr);
        int delivered { 0 };
        for (const luil::input_action& each : (*action)(luil::ui_action_context { .element = button->id() }))
        {
            if (const auto* const message { std::get_if<luil::app_message>(&each) }; message != nullptr)
            {
                REQUIRE(page.handle(*message));
                ++delivered;
            }
        }
        return delivered;
    }
}

TEST_CASE("The inspector page starts off and counts the elements of its own tree", "[demo][inspector]")
{
    demo::inspector_page page {};
    const luil::ui_tree tree { inspector_tree(page) };
    REQUIRE(label_text(tree, u8"inspector-state") == u8"검사기: 끔");
    REQUIRE(label_text(tree, u8"inspector-pick") == u8"대상: 포인터");
    REQUIRE(label_text(tree, u8"inspector-levels") == u8"조상 단계: 0");
    REQUIRE(label_text(tree, u8"inspector-selected") == u8"선택: 없음");
    const std::size_t elements { luil::inspect_nodes(tree).size() };
    REQUIRE(elements > 20);
    REQUIRE(label_text(tree, u8"inspector-count") == u8"요소 " + inspector_number(elements) + u8"개");
    REQUIRE(page.config().enabled == false);
}

TEST_CASE("The inspector shortcut is Ctrl+Shift+I", "[demo][inspector]")
{
    REQUIRE(demo::inspector_shortcut.key == luil::key_code::key_i);
    REQUIRE(demo::inspector_shortcut.control);
    REQUIRE(demo::inspector_shortcut.shift);
    REQUIRE(demo::inspector_shortcut.alt == false);
    // 명령 팔레트의 Ctrl+Shift+P와 겹치지 않는다.
    REQUIRE(demo::inspector_shortcut != luil::key_chord { luil::key_code::key_p, true, true });
    // 단축키가 내는 메시지를 페이지가 받는다.
    demo::inspector_page page {};
    send(page, demo::inspector_command_intent { demo::inspector_command::toggle });
    REQUIRE(page.config().enabled);
}

TEST_CASE("The inspector buttons run the same actions a UIA invoke would", "[demo][inspector]")
{
    demo::inspector_page page {};
    REQUIRE(press_inspector_button(page, u8"inspector-toggle") == 1);
    REQUIRE(label_text(inspector_tree(page), u8"inspector-state") == u8"검사기: 켬");
    REQUIRE(page.config().enabled);
    REQUIRE(page.config().pick == luil::inspector_pick::hovered);

    REQUIRE(press_inspector_button(page, u8"inspector-up") == 1);
    REQUIRE(press_inspector_button(page, u8"inspector-up") == 1);
    REQUIRE(press_inspector_button(page, u8"inspector-up") == 1);
    REQUIRE(label_text(inspector_tree(page), u8"inspector-levels") == u8"조상 단계: 3");
    REQUIRE(page.config().ancestor_levels == 3);
    REQUIRE(press_inspector_button(page, u8"inspector-down") == 1);
    REQUIRE(label_text(inspector_tree(page), u8"inspector-levels") == u8"조상 단계: 2");

    REQUIRE(inspector_button(page, u8"inspector-outline") == u8"모든 윤곽: 끔");
    REQUIRE(press_inspector_button(page, u8"inspector-outline") == 1);
    REQUIRE(inspector_button(page, u8"inspector-outline") == u8"모든 윤곽: 켬");
    REQUIRE(page.config().outline_all);
    REQUIRE(inspector_button(page, u8"inspector-palette") == u8"팔레트 견본: 끔");
    REQUIRE(press_inspector_button(page, u8"inspector-palette") == 1);
    REQUIRE(inspector_button(page, u8"inspector-palette") == u8"팔레트 견본: 켬");
    REQUIRE(page.config().show_palette);

    // 끄고 다시 켜면 조상 단계도 처음 모습인 0이다.
    REQUIRE(press_inspector_button(page, u8"inspector-toggle") == 1);
    REQUIRE(press_inspector_button(page, u8"inspector-toggle") == 1);
    REQUIRE(label_text(inspector_tree(page), u8"inspector-levels") == u8"조상 단계: 0");
    REQUIRE(page.config().ancestor_levels == 0);
}

TEST_CASE("The inspector selection buttons walk the page tree in drawing order", "[demo][inspector]")
{
    demo::inspector_page page {};
    // 페이지의 뿌리는 흘리는 창이고 그 안의 흘리는 자리 아래에 줄을 쌓는 `inspector-page`가 있다.
    REQUIRE(press_inspector_button(page, u8"inspector-next") == 1);
    REQUIRE(label_text(inspector_tree(page), u8"inspector-selected") == u8"선택: scroll_area:inspector-page");
    REQUIRE(label_text(inspector_tree(page), u8"inspector-pick") == u8"대상: 선택");
    REQUIRE(page.config().pick == luil::inspector_pick::selected);
    REQUIRE(page.config().selected == luil::ui_element_id { luil::ui_element_kind::scroll_area, u8"inspector-page" });

    REQUIRE(press_inspector_button(page, u8"inspector-child") == 1);
    REQUIRE(label_text(inspector_tree(page), u8"inspector-selected") == u8"선택: scroll_area_view:inspector-page");
    REQUIRE(press_inspector_button(page, u8"inspector-child") == 1);
    REQUIRE(label_text(inspector_tree(page), u8"inspector-selected") == u8"선택: layout:inspector-page");
    REQUIRE(press_inspector_button(page, u8"inspector-child") == 1);
    REQUIRE(label_text(inspector_tree(page), u8"inspector-selected") == u8"선택: layout:inspector/header");
    REQUIRE(press_inspector_button(page, u8"inspector-child") == 1);
    REQUIRE(label_text(inspector_tree(page), u8"inspector-selected") == u8"선택: text:inspector/heading/0");
    REQUIRE(press_inspector_button(page, u8"inspector-next") == 1);
    REQUIRE(label_text(inspector_tree(page), u8"inspector-selected") == u8"선택: text:inspector-help");
    REQUIRE(press_inspector_button(page, u8"inspector-next") == 1);
    REQUIRE(label_text(inspector_tree(page), u8"inspector-selected") == u8"선택: layout:inspector-status");
    REQUIRE(press_inspector_button(page, u8"inspector-child") == 1);
    REQUIRE(label_text(inspector_tree(page), u8"inspector-selected") == u8"선택: text:inspector-state");
    REQUIRE(press_inspector_button(page, u8"inspector-prev") == 1);
    REQUIRE(label_text(inspector_tree(page), u8"inspector-selected") == u8"선택: layout:inspector-status");
    REQUIRE(press_inspector_button(page, u8"inspector-parent") == 1);
    REQUIRE(label_text(inspector_tree(page), u8"inspector-selected") == u8"선택: layout:inspector-page");
    REQUIRE(press_inspector_button(page, u8"inspector-parent") == 1);
    REQUIRE(press_inspector_button(page, u8"inspector-parent") == 1);
    REQUIRE(label_text(inspector_tree(page), u8"inspector-selected") == u8"선택: scroll_area:inspector-page");
    // 뿌리 위로는 갈 곳이 없어 선택이 그대로다.
    REQUIRE(press_inspector_button(page, u8"inspector-parent") == 1);
    REQUIRE(label_text(inspector_tree(page), u8"inspector-selected") == u8"선택: scroll_area:inspector-page");

    // 끄고 다시 켜면 처음 모습이다.
    REQUIRE(press_inspector_button(page, u8"inspector-toggle") == 1);
    REQUIRE(press_inspector_button(page, u8"inspector-toggle") == 1);
    REQUIRE(label_text(inspector_tree(page), u8"inspector-selected") == u8"선택: 없음");
    REQUIRE(label_text(inspector_tree(page), u8"inspector-pick") == u8"대상: 포인터");
}

TEST_CASE("The inspector page scrolls so that the shell status lines are reachable in a low window", "[demo][inspector]")
{
    demo::inspector_page page {};
    const luil::ui_element_id last { demo::kind_text, u8"page-transition-state" };
    // 높은 창에서는 내용이 처음부터 다 보인다. 마지막 줄 아래에는 바깥 여백 32가 남는다.
    {
        const auto tree { arranged(page.build(1000.0f, 700.0f, 1.0f), 1000.0f, 700.0f) };
        const luil::rect_f line { tree.find(last)->bounds() };
        REQUIRE(line.y + line.height == Catch::Approx(440.0f));
    }

    const auto low { arranged(page.build(1000.0f, 200.0f, 1.0f), 1000.0f, 200.0f) };
    REQUIRE(low.find(last)->bounds().y >= 200.0f);
    REQUIRE(low.find({ luil::ui_element_kind::scroll_area, u8"inspector-page" }) != nullptr);
    // 휠은 흘리는 창의 콜백을 거쳐 페이지의 메시지가 된다.
    const std::vector<luil::input_action> wheel { luil::route_wheel(low, 500.0f, 100.0f, 48.0f) };
    REQUIRE(wheel.size() == 1u);
    const luil::app_message& turned { std::get<luil::app_message>(wheel.front()) };
    REQUIRE(turned.get<demo::inspector_scroll_intent>() != nullptr);
    REQUIRE(page.handle(turned));
    const auto nudged { arranged(page.build(1000.0f, 200.0f, 1.0f), 1000.0f, 200.0f) };
    REQUIRE(nudged.find(last)->bounds().y < low.find(last)->bounds().y);
    // 끝보다 더 흘려도 끝에 선다. 그래서 되감는 첫 걸음이 곧바로 움직인다.
    send(page, demo::inspector_scroll_intent { 10000.0f });
    const auto scrolled { arranged(page.build(1000.0f, 200.0f, 1.0f), 1000.0f, 200.0f) };
    const luil::rect_f line { scrolled.find(last)->bounds() };
    REQUIRE(line.y >= 0.0f);
    REQUIRE(line.y + line.height == Catch::Approx(168.0f));
    send(page, demo::inspector_scroll_intent { -10.0f });
    const auto back { arranged(page.build(1000.0f, 200.0f, 1.0f), 1000.0f, 200.0f) };
    REQUIRE(back.find(last)->bounds().y == Catch::Approx(line.y + 10.0f));
}

TEST_CASE("The inspector names the demo kinds and reads the sample's inner padding", "[demo][inspector]")
{
    demo::inspector_page page {};
    const luil::inspector_config config { page.config() };
    REQUIRE(luil::kind_display_name(demo::kind_layout, config) == u8"layout");
    REQUIRE(luil::kind_display_name(demo::kind_text, config) == u8"text");
    REQUIRE(luil::kind_display_name(luil::application_element_kind(900), config) == u8"kind#1924");

    const luil::ui_tree tree { inspector_tree(page) };
    const luil::ui_element* const stack { tree.find({ demo::kind_layout, u8"inspector-sample-stack" }) };
    REQUIRE(stack != nullptr);
    const std::u8string text { luil::describe_element(tree, *stack, 1.0f, config) };
    REQUIRE(text.starts_with(u8"layout:inspector-sample-stack  "));
    // 견본 stack의 안쪽 여백 위 8, 오른쪽 12, 아래 8, 왼쪽 12다 (설계 문서의 정보 상자 예시와 같은 수다).
    REQUIRE(text.find(u8"  inset 8 12 8 12\n") != std::u8string::npos);
    REQUIRE(text.find(u8"children 3  ") != std::u8string::npos);

    // 조상 한 단계를 올리면 견본 stack에서 그것을 감싼 panel이 집힌다.
    luil::inspector_config picking { config };
    picking.enabled = true;
    picking.pick = luil::inspector_pick::selected;
    picking.selected = stack->id();
    picking.ancestor_levels = 1;
    const luil::interaction_snapshot interaction {};
    const luil::ui_element* const picked { luil::pick_inspected(tree, interaction, picking) };
    REQUIRE(picked != nullptr);
    REQUIRE(picked->id() == luil::ui_element_id { demo::kind_layout, u8"inspector-sample" });
}

namespace {
    // 데모 앱이 on_key에서 하는 일과 같은 정책이다. 읽기 전용 안내 칸에 초점이 있는 채 닿은 되돌리기 키를 메시지로 바꾼다.
    class undo_key_policy final : public luil::interaction_policy
    {
    public:
        [[nodiscard]] std::optional<luil::text_input_target> text_target_of(const luil::ui_element_kind kind) const override
        {
            return demo::text_target_of_kind(kind);
        }

        [[nodiscard]] std::vector<luil::input_action> on_key(const luil::ui_tree*, const luil::key_pressed_event& event, const luil::interaction_snapshot& snapshot) override
        {
            if (const auto undo { demo::readonly_undo_key_of(event, snapshot, demo::kind_link_view_input) }; undo.has_value())
                return { luil::make_app_action(*undo) };
            return {};
        }
    };

    [[nodiscard]] luil::key_pressed_event undo_chord(const luil::key_code code, const bool control, const bool shift = false)
    {
        luil::key_pressed_event event { code };
        event.control = control;
        event.shift = shift;
        return event;
    }

    // 안내 칸 하나를 든 tree에서 칸을 눌러 초점을 주고 되돌리기 키와 그 밖의 키를 보낸 뒤, 앱이 센 값이다.
    [[nodiscard]] demo::readonly_undo_keys press_undo_keys(const bool read_only)
    {
        undo_key_policy policy {};
        luil::interaction_controller controller { &policy };
        luil::text_input_view view {};
        view.text = u8"읽기 전용 안내";
        luil::text_area_config config {};
        config.read_only = read_only;
        auto area { std::make_unique<luil::text_area_element>(luil::ui_element_id { demo::kind_link_view_input }, std::move(view), std::move(config)) };
        controller.set_tree(std::make_shared<const luil::ui_tree>(arranged(std::move(area), 200.0f, 100.0f)));
        static_cast<void>(controller.process(luil::pointer_pressed_event { 20.0f, 12.0f, luil::pointer_button::left, std::chrono::steady_clock::time_point {} }));
        static_cast<void>(controller.process(luil::pointer_released_event { 20.0f, 12.0f, luil::pointer_button::left, std::chrono::steady_clock::time_point {} + std::chrono::milliseconds { 5 } }));
        REQUIRE(controller.snapshot().focused_input.kind == demo::kind_link_view_input);

        demo::readonly_undo_keys counts {};
        const luil::key_pressed_event keys[] {
            undo_chord(luil::key_code::key_z, true),
            undo_chord(luil::key_code::key_y, true),
            undo_chord(luil::key_code::key_z, true, true),
            // 수식 키 없는 z와 다른 Ctrl 키는 되돌리기가 아니다.
            undo_chord(luil::key_code::key_z, false),
            undo_chord(luil::key_code::key_x, true),
        };
        for (const luil::key_pressed_event& event : keys)
        {
            for (const luil::input_action& action : controller.process(event))
            {
                if (const auto* const message { std::get_if<luil::app_message>(&action) }; message != nullptr)
                    static_cast<void>(counts.handle(*message));
            }
        }
        return counts;
    }
}

TEST_CASE("A read-only demo field hands Ctrl+Z and Ctrl+Y to the app and the label counts them", "[demo][read-only]")
{
    // Ctrl+Z 하나, Ctrl+Y 하나, Ctrl+Shift+Z 하나(다시 실행)가 앱 on_key에 닿는다.
    const demo::readonly_undo_keys passed { press_undo_keys(true) };
    REQUIRE(passed.undo_count() == 1);
    REQUIRE(passed.redo_count() == 2);
    REQUIRE(passed.text() == u8"읽기 전용 칸에서 앱이 받은 Ctrl+Z 1회 · Ctrl+Y 2회");

    // 같은 칸이 편집 칸이면 칸이 되돌리기를 가져가 앱까지 오지 않는다.
    const demo::readonly_undo_keys kept { press_undo_keys(false) };
    REQUIRE(kept.undo_count() == 0);
    REQUIRE(kept.redo_count() == 0);
    REQUIRE(kept.text() == u8"읽기 전용 칸에서 앱이 받은 Ctrl+Z 0회 · Ctrl+Y 0회");
}

TEST_CASE("The OS notification card reads the state, the result and the event the shell hands it", "[demo][toasts][notification]")
{
    demo::toasts_page page {};
    auto tree { toasts_tree(page) };
    REQUIRE(label_text(tree, u8"os-notification-status") == u8"OS 알림 상태: 확인 전");
    REQUIRE(label_text(tree, u8"os-notification-result") == u8"OS 알림 결과: 없음");
    REQUIRE(label_text(tree, u8"os-notification-event") == u8"OS 알림 사건: 없음");
    REQUIRE(label_text(tree, u8"os-notification-hint").empty() == false);

    send(page, demo::os_notification_status_intent { luil::notification_availability::available });
    send(page, demo::os_notification_result_intent { luil::platform_result { luil::platform_status::ok, {}, std::nullopt } });
    luil::notification_event pressed { luil::notification_event_kind::activated, u8"demo-1" };
    pressed.launched = true;
    send(page, demo::os_notification_event_intent { pressed });
    tree = toasts_tree(page);
    REQUIRE(label_text(tree, u8"os-notification-status") == u8"OS 알림 상태: 사용 가능");
    REQUIRE(label_text(tree, u8"os-notification-result") == u8"OS 알림 결과: ok");
    REQUIRE(label_text(tree, u8"os-notification-event") == u8"OS 알림 사건: 눌림 demo-1 · 꺼진 앱에서");

    // 꺼진 알림과 실패, 사용자가 닫은 사건과 앞서 버린 수다.
    send(page, demo::os_notification_status_intent { luil::notification_availability::blocked });
    send(page, demo::os_notification_result_intent { luil::platform_result { luil::platform_status::failed, u8"turned off", std::nullopt } });
    luil::notification_event dismissed { luil::notification_event_kind::dismissed, u8"demo-1" };
    dismissed.lost_before = 2;
    send(page, demo::os_notification_event_intent { dismissed });
    tree = toasts_tree(page);
    REQUIRE(label_text(tree, u8"os-notification-status") == u8"OS 알림 상태: 꺼짐");
    REQUIRE(label_text(tree, u8"os-notification-result") == u8"OS 알림 결과: failed · turned off");
    REQUIRE(label_text(tree, u8"os-notification-event") == u8"OS 알림 사건: 닫음 demo-1 · 앞서 버린 사건 2개");
}

TEST_CASE("The OS notification buttons ask the shell to send, replace and close the same notification", "[demo][toasts][notification]")
{
    demo::toasts_page page {};
    const auto tree { toasts_tree(page) };
    const std::pair<std::u8string_view, demo::os_notification_action> buttons[] {
        { u8"os-notification-send", demo::os_notification_action::send },
        { u8"os-notification-replace", demo::os_notification_action::replace },
        { u8"os-notification-close", demo::os_notification_action::close },
    };
    for (const auto& [owner, action] : buttons)
    {
        const luil::ui_element_id id { demo::kind_toast_trigger, std::u8string { owner } };
        const luil::ui_element* const button { tree.find(id) };
        REQUIRE(button != nullptr);
        REQUIRE(button->accessibility().name.starts_with(u8"OS 알림 "));
        const luil::ui_action* const pressed { button->action(luil::ui_trigger::left_click) };
        REQUIRE(pressed != nullptr);
        const luil::input_action result { first_action((*pressed)(luil::ui_action_context { id, 0.0f, 0.0f })) };
        const auto* const request { std::get<luil::app_message>(result).get<demo::os_notification_request_intent>() };
        REQUIRE(request != nullptr);
        REQUIRE(request->action == action);
        // 요청은 셸의 몫이라 페이지가 받지 않는다.
        REQUIRE(page.handle(std::get<luil::app_message>(result)) == false);
    }
}

namespace {
    // 상태 글을 좁은 글로 옮긴다. 실패하면 Catch가 글을 그대로 보인다.
    [[nodiscard]] std::string narrow(const std::u8string_view text)
    {
        return { text.begin(), text.end() };
    }

    [[nodiscard]] std::string rich_state(demo::rich_text_page& page)
    {
        return narrow(label_text(arranged(page.build(800.0f, 600.0f, 1.0f)), u8"rich-state"));
    }

    // 토글을 눌러 나온 메시지를 페이지에 넘긴다. 누름은 tree에 있던 그 액션이다.
    void press_rich_toggle(demo::rich_text_page& page, const std::u8string& owner)
    {
        const luil::ui_tree tree { arranged(page.build(800.0f, 600.0f, 1.0f)) };
        const luil::ui_element_id id { luil::ui_element_kind::check, owner };
        const luil::ui_element* const toggle { tree.find(id) };
        REQUIRE(toggle != nullptr);
        REQUIRE(toggle->preserves_pointer_focus());
        const luil::ui_action* const action { toggle->action(luil::ui_trigger::left_click) };
        REQUIRE(action != nullptr);
        const luil::input_action pressed { first_action((*action)(luil::ui_action_context { id, 0.0f, 0.0f })) };
        REQUIRE(page.handle(std::get<luil::app_message>(pressed)));
    }

    void send_rich_edit(demo::rich_text_page& page, const luil::text::text_edit_command command)
    {
        luil::text_edit_request request {};
        request.target = demo::target_rich_editor;
        request.command = command;
        send(page, demo::edit_intent { request });
    }
}

TEST_CASE("The rich text page draws its state and the toggles change the typing marks or the selection", "[demo][rich-text]")
{
    // 견본 글의 caret은 처음이라 다음 글자 서식은 뒤 글자("굵게")의 굵게다.
    demo::rich_text_page page {};
    REQUIRE(rich_state(page) == narrow(u8"굵게 켜짐 · 기울임 꺼짐 · 밑줄 꺼짐 · 코드 꺼짐 · 링크 꺼짐 · 구간 4 · 링크 1 · 되돌리기 0"));
    {
        const luil::ui_tree tree { arranged(page.build(800.0f, 600.0f, 1.0f)) };
        REQUIRE(tree.find({ luil::ui_element_kind::check, u8"rich-bold" })->accessibility().checked == true);
        REQUIRE(tree.find({ demo::kind_rich_editor_input, u8"rich-editor" }) != nullptr);
    }

    // 고른 곳 없이 누르면 다음 글자의 서식만 바뀐다. 걸음이 아니다.
    press_rich_toggle(page, u8"rich-bold");
    REQUIRE(rich_state(page) == narrow(u8"굵게 꺼짐 · 기울임 꺼짐 · 밑줄 꺼짐 · 코드 꺼짐 · 링크 꺼짐 · 구간 4 · 링크 1 · 되돌리기 0"));

    // 모두 골라 굵게를 누르면 한 걸음이다. Ctrl+Z가 서식을 되돌린다.
    send_rich_edit(page, luil::text::text_edit_command::select_all);
    press_rich_toggle(page, u8"rich-bold");
    REQUIRE(rich_state(page) == narrow(u8"굵게 켜짐 · 기울임 꺼짐 · 밑줄 꺼짐 · 코드 꺼짐 · 링크 꺼짐 · 구간 7 · 링크 1 · 되돌리기 1"));
    // 되돌리면 고른 범위도 그때로 돌아온다. 모두 고른 글은 다 굵지 않아 굵게가 꺼져 보인다.
    send_rich_edit(page, luil::text::text_edit_command::undo);
    REQUIRE(rich_state(page) == narrow(u8"굵게 꺼짐 · 기울임 꺼짐 · 밑줄 꺼짐 · 코드 꺼짐 · 링크 꺼짐 · 구간 4 · 링크 1 · 되돌리기 0"));

    // 링크 토글은 고정 주소를 걸고, 켜진 곳에서 누르면 걷는다.
    send_rich_edit(page, luil::text::text_edit_command::select_all);
    press_rich_toggle(page, u8"rich-link");
    REQUIRE(rich_state(page).ends_with(narrow(u8"링크 켜짐 · 구간 4 · 링크 1 · 되돌리기 1")));
    press_rich_toggle(page, u8"rich-link");
    REQUIRE(rich_state(page).ends_with(narrow(u8"링크 꺼짐 · 구간 4 · 링크 0 · 되돌리기 2")));
}

TEST_CASE("Ctrl+B on the rich text editor reaches the page as the bold command", "[demo][rich-text]")
{
    demo::rich_text_page page {};
    const luil::ui_tree tree { arranged(page.build(800.0f, 600.0f, 1.0f)) };
    const luil::ui_element* const editor { tree.find({ demo::kind_rich_editor_input, u8"rich-editor" }) };
    REQUIRE(editor != nullptr);
    const luil::key_handler* const handler { editor->key_handler_of() };
    REQUIRE(handler != nullptr);
    luil::key_pressed_event bold { luil::key_code::key_b };
    bold.control = true;
    const auto actions { (*handler)(bold) };
    REQUIRE(actions.has_value());
    REQUIRE(page.handle(std::get<luil::app_message>(first_action(*actions))));
    REQUIRE(rich_state(page).starts_with(narrow(u8"굵게 꺼짐")));
    // 칸 밖의 키는 소비하지 않는다.
    REQUIRE((*handler)(luil::key_pressed_event { luil::key_code::key_b }).has_value() == false);
}

namespace {
    [[nodiscard]] std::string rich_clipboard(demo::rich_text_page& page)
    {
        return narrow(label_text(arranged(page.build(800.0f, 600.0f, 1.0f)), u8"rich-clipboard"));
    }

    // 서식 복사·붙여넣기 단추를 눌러 나온 메시지를 페이지에 넘긴다.
    void press_rich_button(demo::rich_text_page& page, const std::u8string& owner, const std::u8string_view name)
    {
        const luil::ui_tree tree { arranged(page.build(800.0f, 600.0f, 1.0f)) };
        const luil::ui_element_id id { demo::kind_layout, owner };
        const luil::ui_element* const button { tree.find(id) };
        REQUIRE(button != nullptr);
        REQUIRE(button->accessibility().name == name);
        REQUIRE(button->preserves_pointer_focus());
        const luil::ui_action* const action { button->action(luil::ui_trigger::left_click) };
        REQUIRE(action != nullptr);
        const luil::input_action pressed { first_action((*action)(luil::ui_action_context { id, 0.0f, 0.0f })) };
        REQUIRE(page.handle(std::get<luil::app_message>(pressed)));
    }

    // 셸처럼 페이지가 쥔 클립보드 요청을 넣는다. 넣은 요청을 돌려주고, 쥔 것이 없으면 비어 있다. `accepted`는 host의 답이다.
    [[nodiscard]] std::optional<luil::clipboard_request> posted_request(demo::rich_text_page& page, const bool accepted = true)
    {
        std::optional<luil::clipboard_request> posted {};
        page.post_clipboard_request([&posted, accepted](luil::clipboard_request request) {
            posted = std::move(request);
            return accepted;
        });
        return posted;
    }

    [[nodiscard]] std::string number_text(const std::size_t value)
    {
        return std::to_string(value);
    }
}

TEST_CASE("The rich text page copies and pastes formatted text through clipboard requests", "[demo][rich-text][clipboard]")
{
    demo::rich_text_page page {};
    REQUIRE(rich_clipboard(page) == narrow(u8"복사·붙여넣기 전"));
    {
        // 서식 칸은 복사·붙여넣기 키를 키 처리기로 넘긴다.
        const luil::ui_tree tree { arranged(page.build(800.0f, 600.0f, 1.0f)) };
        const luil::ui_element* const editor { tree.find({ demo::kind_rich_editor_input, u8"rich-editor" }) };
        REQUIRE(editor != nullptr);
        REQUIRE(editor->text_input()->clipboard_keys_to_parent);
    }

    // 고른 곳이 없으면 넣을 것이 없다.
    press_rich_button(page, u8"rich-copy", u8"서식 복사");
    REQUIRE(posted_request(page).has_value() == false);
    REQUIRE(rich_clipboard(page) == narrow(u8"복사할 글 없음"));

    // 모두 골라 복사하면 글과 HTML을 한 클립에 넣는 요청이 한 번 나온다. 견본의 굵게 구간은 하나, 링크도 하나다.
    send_rich_edit(page, luil::text::text_edit_command::select_all);
    press_rich_button(page, u8"rich-copy", u8"서식 복사");
    std::optional<luil::clipboard_request> request { posted_request(page) };
    REQUIRE(request.has_value());
    REQUIRE(posted_request(page).has_value() == false);
    REQUIRE(std::holds_alternative<luil::clipboard_data_copy_request>(*request));
    // 아래에서 요청 칸을 다시 쓰므로 값으로 옮겨 둔다.
    const luil::clipboard_data_copy_request copied { std::get<luil::clipboard_data_copy_request>(*request) };
    const luil::clipboard_data_copy_request* const copy { &copied };
    const luil::text::text_edit_state& state { page.sample().state() };
    REQUIRE(copy->text == state.text);
    REQUIRE(copy->html == luil::rich_text_to_html(state.text, *state.format));
    const std::size_t html_bytes { copy->html.size() };
    REQUIRE(rich_clipboard(page) == narrow(u8"복사 · HTML ") + number_text(html_bytes) + narrow(u8"바이트 · 굵게 1 · 링크 1"));

    // 끝에 붙여넣는다. 요청은 표식을 단 읽기이고, 답은 표식으로 갈라 온다.
    send_rich_edit(page, luil::text::text_edit_command::move_right);
    press_rich_button(page, u8"rich-paste", u8"서식 붙여넣기");
    request = posted_request(page);
    REQUIRE(request.has_value());
    const auto* const paste { std::get_if<luil::clipboard_data_paste_request>(&*request) };
    REQUIRE(paste != nullptr);
    REQUIRE(paste->tag == demo::rich_text_clipboard_tag);
    luil::clipboard_data answer {};
    answer.tag = paste->tag;
    answer.text = copy->text;
    answer.html = copy->html;
    send(page, demo::rich_text_clipboard_intent { answer });
    REQUIRE(rich_clipboard(page) == narrow(u8"붙여넣기 · HTML ") + number_text(html_bytes) + narrow(u8"바이트 · 굵게 1 · 링크 1"));
    REQUIRE(rich_state(page).ends_with(narrow(u8"구간 8 · 링크 2 · 되돌리기 1")));
    // 붙인 조각은 한 걸음으로 되돌아간다.
    send_rich_edit(page, luil::text::text_edit_command::undo);
    REQUIRE(rich_state(page).ends_with(narrow(u8"구간 4 · 링크 1 · 되돌리기 0")));

    // HTML이 없는 답은 글로 물러선다.
    luil::clipboard_data plain {};
    plain.tag = demo::rich_text_clipboard_tag;
    plain.text = u8"글";
    send(page, demo::rich_text_clipboard_intent { plain });
    REQUIRE(rich_clipboard(page) == narrow(u8"붙여넣기 · 글만"));
    send(page, demo::rich_text_clipboard_intent { luil::clipboard_data {} });
    REQUIRE(rich_clipboard(page) == narrow(u8"붙여넣을 글 없음"));
}

TEST_CASE("Cutting in the rich text page erases the text only when the clipboard request is accepted", "[demo][rich-text][clipboard]")
{
    demo::rich_text_page page {};
    const luil::text::text_edit_state& state { page.sample().state() };
    const std::u8string before { state.text };
    const auto command = [&page](const luil::rich_text_command value) {
        send(page, demo::rich_text_command_intent { value });
    };
    const auto cut_all = [&page, &command] {
        send_rich_edit(page, luil::text::text_edit_command::select_all);
        command(luil::rich_text_command::cut);
    };

    // 거절된 요청은 클립보드에 닿지 않는다. 글과 고른 곳이 그대로이고 상태 글이 그것을 말한다.
    cut_all();
    REQUIRE(state.text == before);
    REQUIRE(posted_request(page, false).has_value());
    REQUIRE(state.text == before);
    REQUIRE(std::min(state.caret, state.anchor) == 0);
    REQUIRE(std::max(state.caret, state.anchor) == before.size());
    REQUIRE(state.undo.empty());
    REQUIRE(rich_clipboard(page) == narrow(u8"잘라내지 못함 · 글은 그대로 있음"));
    // 거절된 뒤에는 기다리는 것이 없다.
    REQUIRE(posted_request(page).has_value() == false);
    REQUIRE(state.text == before);
    command(luil::rich_text_command::copy);
    REQUIRE(posted_request(page, false).has_value());
    REQUIRE(rich_clipboard(page).starts_with(narrow(u8"복사하지 못함")));

    // 요청을 넣기 전에 다른 명령이 오면 앞의 잘라내기는 없던 일이다.
    cut_all();
    command(luil::rich_text_command::copy);
    REQUIRE(posted_request(page).has_value());
    REQUIRE(state.text == before);
    REQUIRE(rich_clipboard(page).starts_with(narrow(u8"복사 · HTML ")));
    cut_all();
    send_rich_edit(page, luil::text::text_edit_command::move_right);
    command(luil::rich_text_command::copy);
    REQUIRE(posted_request(page).has_value() == false);
    REQUIRE(state.text == before);
    REQUIRE(rich_clipboard(page) == narrow(u8"복사할 글 없음"));

    // 요청을 지은 뒤 고른 곳이 바뀌었으면 엉뚱한 글을 지우지 않는다.
    cut_all();
    send_rich_edit(page, luil::text::text_edit_command::move_right);
    REQUIRE(posted_request(page).has_value());
    REQUIRE(state.text == before);
    REQUIRE(rich_clipboard(page).starts_with(narrow(u8"복사 · HTML ")));

    // 받아들인 요청은 고른 글을 한 걸음으로 지운다.
    cut_all();
    const std::optional<luil::clipboard_request> accepted { posted_request(page) };
    REQUIRE(accepted.has_value());
    REQUIRE(std::get<luil::clipboard_data_copy_request>(*accepted).text == before);
    REQUIRE(state.text.empty());
    REQUIRE(rich_clipboard(page).starts_with(narrow(u8"잘라내기 · HTML ")));
    send_rich_edit(page, luil::text::text_edit_command::undo);
    REQUIRE(state.text == before);
}

TEST_CASE("A refused paste in the rich text page keeps how the earlier paste goes in", "[demo][rich-text][clipboard]")
{
    demo::rich_text_page page {};
    send(page, demo::rich_text_command_intent { luil::rich_text_command::paste });
    REQUIRE(posted_request(page).has_value());
    send(page, demo::rich_text_command_intent { luil::rich_text_command::paste_plain });
    REQUIRE(posted_request(page, false).has_value());
    REQUIRE(rich_clipboard(page).starts_with(narrow(u8"붙여넣지 못함")));

    // 답은 받아들인 앞의 붙여넣기의 것이다. 서식째 들어간다.
    luil::clipboard_data answer {};
    answer.tag = demo::rich_text_clipboard_tag;
    answer.text = u8"굵게";
    answer.html = u8"<b>굵게</b>";
    send(page, demo::rich_text_clipboard_intent { answer });
    REQUIRE(rich_clipboard(page).starts_with(narrow(u8"붙여넣기 · HTML ")));
}

TEST_CASE("Ctrl+C and Ctrl+Shift+V on the rich text editor reach the page as clipboard commands", "[demo][rich-text][clipboard]")
{
    demo::rich_text_page page {};
    send_rich_edit(page, luil::text::text_edit_command::select_all);
    const luil::ui_tree tree { arranged(page.build(800.0f, 600.0f, 1.0f)) };
    const luil::key_handler* const handler { tree.find({ demo::kind_rich_editor_input, u8"rich-editor" })->key_handler_of() };
    REQUIRE(handler != nullptr);
    luil::key_pressed_event copy { luil::key_code::key_c };
    copy.control = true;
    REQUIRE(page.handle(std::get<luil::app_message>(first_action(*(*handler)(copy)))));
    REQUIRE(posted_request(page).has_value());
    luil::key_pressed_event plain { luil::key_code::key_v };
    plain.control = true;
    plain.shift = true;
    REQUIRE(page.handle(std::get<luil::app_message>(first_action(*(*handler)(plain)))));
    REQUIRE(std::holds_alternative<luil::clipboard_data_paste_request>(*posted_request(page)));
    // 서식 없이 붙이면 HTML이 있어도 글을 넣는다.
    luil::clipboard_data answer {};
    answer.tag = demo::rich_text_clipboard_tag;
    answer.text = u8"평문";
    answer.html = u8"<b>굵게</b>";
    send(page, demo::rich_text_clipboard_intent { answer });
    REQUIRE(rich_clipboard(page) == narrow(u8"붙여넣기 · 글만"));
    REQUIRE(page.sample().state().text.starts_with(u8"평문"));
}

namespace {
    [[nodiscard]] std::optional<luil::menu_bar_state> shell_bar_state(const std::vector<luil::input_action>& actions)
    {
        for (const luil::input_action& action : actions)
            if (const auto* const message { std::get_if<luil::app_message>(&action) }; message != nullptr)
                if (const auto* const intent { message->get<demo::shell_menu_state_intent>() }; intent != nullptr)
                    return intent->state;
        return std::nullopt;
    }

    // 막대를 (0, 32)에 세운 tree다. 데모 셸처럼 caption 아래 줄이다.
    [[nodiscard]] luil::ui_tree shell_bar_tree(const demo::shell_menu& menu)
    {
        auto root { std::make_unique<luil::root_element>() };
        auto bar { menu.make_bar() };
        bar->arrange({ .slot = { 0.0f, 32.0f, 500.0f, luil::menu_bar_height }, .scale = 1.0f });
        root->add(std::move(bar));
        return luil::ui_tree { std::move(root) };
    }

    // 데모 셸처럼 막대의 지금 글을 실은 검사기 페이지의 tree다. 사이드바와 전환의 글은 셸이 짓는 값이라 견본을 싣는다.
    [[nodiscard]] luil::ui_tree shell_status_tree(const demo::shell_menu& menu)
    {
        demo::inspector_page page {};
        page.set_shell_status({
            .menu_state = menu.state_text(),
            .menu_last = menu.last_command_text(),
            .sidebar_motion = u8"사이드바 200 · 멈춤",
            .page_transition = u8"페이지 전환: 밀기 · 멈춤",
        });
        return inspector_tree(page);
    }
}

TEST_CASE("The demo shell menu bar has File, Edit and View with access keys", "[demo][menu-bar]")
{
    demo::shell_menu menu {};
    const luil::ui_tree tree { shell_bar_tree(menu) };
    const auto* const bar { luil::active_menu_bar(tree) };
    REQUIRE(bar != nullptr);
    REQUIRE(bar->accessibility().role == luil::access_role::menu_bar);
    REQUIRE(bar->accessibility().name == u8"메뉴 막대");
    struct expected_item
    {
        std::u8string key {};
        std::u8string name {};
        std::u8string access_key {};
    };
    for (const expected_item& item : { expected_item { u8"file", u8"파일", u8"Alt+F" }, expected_item { u8"edit", u8"편집", u8"Alt+E" }, expected_item { u8"view", u8"보기", u8"Alt+V" } })
    {
        const luil::ui_element* const found { tree.find({ luil::ui_element_kind::menu_bar_item, item.key }) };
        REQUIRE(found != nullptr);
        REQUIRE(found->accessibility().name == item.name);
        REQUIRE(found->accessibility().access_key == item.access_key);
        REQUIRE(found->accessibility().expanded == false);
    }
}

TEST_CASE("The inspector page shows the demo shell's status labels under their own owners", "[demo][inspector][menu-bar]")
{
    demo::shell_menu menu {};
    const luil::ui_tree tree { shell_status_tree(menu) };
    REQUIRE(label_text(tree, u8"shell-menu-state") == u8"메뉴 막대: 쉼");
    REQUIRE(label_text(tree, u8"shell-menu-last") == u8"마지막 메뉴 명령: 없음");
    REQUIRE(label_text(tree, u8"sidebar-motion") == u8"사이드바 200 · 멈춤");
    REQUIRE(label_text(tree, u8"page-transition-state") == u8"페이지 전환: 밀기 · 멈춤");

    // 셸이 아직 글을 넘기지 않아도 label은 선다. 요소 수가 글에 따라 달라지지 않는다.
    demo::inspector_page empty {};
    const luil::ui_tree blank { inspector_tree(empty) };
    REQUIRE(label_text(blank, u8"shell-menu-state").empty());
    REQUIRE(luil::inspect_nodes(blank).size() == luil::inspect_nodes(tree).size());
    REQUIRE(label_text(blank, u8"inspector-count") == label_text(tree, u8"inspector-count"));
}

TEST_CASE("The demo shell menu labels follow the bar state from the keyboard and the pointer", "[demo][menu-bar]")
{
    demo::shell_menu menu {};
    luil::interaction_controller controller {};
    controller.set_tree(std::make_shared<const luil::ui_tree>(shell_bar_tree(menu)));
    const std::optional<luil::menu_bar_state> raised { shell_bar_state(controller.process(luil::key_pressed_event { luil::key_code::alt_tap })) };
    REQUIRE(raised == luil::menu_bar_state { u8"file", false, true });
    REQUIRE(menu.handle(luil::app_message { demo::shell_menu_state_intent { *raised } }));
    REQUIRE(menu.state_text() == u8"파일 · 키보드");

    REQUIRE(menu.handle(luil::app_message { demo::shell_menu_state_intent { { u8"edit", true, false } } }));
    REQUIRE(menu.state_text() == u8"편집 열림 · 포인터");
    const luil::ui_tree open { shell_bar_tree(menu) };
    REQUIRE(label_text(shell_status_tree(menu), u8"shell-menu-state") == u8"편집 열림 · 포인터");
    REQUIRE(open.find({ luil::ui_element_kind::menu_bar_item, u8"edit" })->accessibility().expanded == true);

    REQUIRE(menu.handle(luil::app_message { demo::shell_menu_state_intent {} }));
    REQUIRE(menu.state_text() == u8"메뉴 막대: 쉼");
}

TEST_CASE("A demo shell menu opens under its item, records the command and hands shell commands over", "[demo][menu-bar]")
{
    demo::shell_menu menu {};
    REQUIRE(menu.handle(luil::app_message { demo::shell_menu_state_intent { { u8"edit", true, true } } }));
    {
        const luil::ui_tree tree { shell_bar_tree(menu) };
        const std::vector<luil::ui_popup> popups { menu.make_popups(*luil::active_menu_bar(tree), 1.0f, { 0.0f, 0.0f, 1000.0f, 700.0f }, true, luil::theme_preference::system) };
        REQUIRE(popups.size() == 1u);
        const luil::rect_f edit { *luil::active_menu_bar(tree)->item_bounds(u8"edit") };
        REQUIRE(popups[0].x == edit.x);
        REQUIRE(popups[0].y == edit.y + edit.height);
        // 편집 메뉴는 접근 키가 붙은 다섯 명령이다.
        const auto* const undo { popups[0].tree->find({ luil::ui_element_kind::menu_item, u8"edit.undo" }) };
        REQUIRE(undo != nullptr);
        REQUIRE(undo->accessibility().access_key == u8"U");
        REQUIRE(popups[0].tree->ids_of_kind(luil::ui_element_kind::menu_item).size() == 5u);
        // Esc는 메뉴만 닫고 막대는 선 채 남는다.
        REQUIRE(shell_bar_state({ popups[0].dismiss(luil::popup_dismiss_reason::escape_key) }) == luil::menu_bar_state { u8"edit", false, true });
        // 고르면 명령이 실리고 막대가 쉰다.
        const std::vector<luil::input_action> chosen { (*undo->action(luil::ui_trigger::left_click))({ undo->id() }) };
        for (const luil::input_action& action : chosen)
            if (const auto* const message { std::get_if<luil::app_message>(&action) }; message != nullptr)
                REQUIRE(menu.handle(*message));
    }
    REQUIRE(menu.last_command_text() == u8"마지막 메뉴 명령: 실행 취소");
    REQUIRE(menu.state_text() == u8"메뉴 막대: 쉼");
    REQUIRE(menu.take_command().has_value() == false);

    // 보기 메뉴의 사이드바는 셸 명령이고, 테마 하위 메뉴는 부모 popup 기준 자리에 선다.
    REQUIRE(menu.handle(luil::app_message { demo::shell_menu_state_intent { { u8"view", true, true } } }));
    REQUIRE(menu.handle(luil::app_message { demo::shell_menu_submenu_intent { u8"view.theme" } }));
    const luil::ui_tree tree { shell_bar_tree(menu) };
    const std::vector<luil::ui_popup> popups { menu.make_popups(*luil::active_menu_bar(tree), 1.0f, { 0.0f, 0.0f, 1000.0f, 700.0f }, false, luil::theme_preference::dark) };
    REQUIRE(popups.size() == 2u);
    const auto* const sidebar { popups[0].tree->find({ luil::ui_element_kind::menu_item, u8"view.sidebar" }) };
    REQUIRE(sidebar->accessibility().checked == false);
    REQUIRE(popups[1].anchor == popups[0].id);
    REQUIRE(popups[1].x == popups[0].width);
    const auto* const dark { popups[1].tree->find({ luil::ui_element_kind::menu_item, u8"theme.dark" }) };
    REQUIRE(dark->accessibility().selected == true);
    REQUIRE(menu.handle(luil::app_message { demo::shell_menu_select_intent { u8"view.sidebar" } }));
    REQUIRE(menu.take_command() == std::u8string { u8"view.sidebar" });
    REQUIRE(menu.take_command().has_value() == false);
    REQUIRE(menu.last_command_text() == u8"마지막 메뉴 명령: 사이드바");
    // 페이지 전환 하위 메뉴도 부모 popup 기준 자리에 서고, 고른 전환이 라디오로 선다. 고르면 셸 명령이다.
    REQUIRE(menu.handle(luil::app_message { demo::shell_menu_submenu_intent { u8"view.page-transition" } }));
    {
        const luil::ui_tree again { shell_bar_tree(menu) };
        const std::vector<luil::ui_popup> transitions {
            menu.make_popups(*luil::active_menu_bar(again), 1.0f, { 0.0f, 0.0f, 1000.0f, 700.0f }, true, luil::theme_preference::dark, demo::shell_menu_page_transition_fade)
        };
        REQUIRE(transitions.size() == 2u);
        REQUIRE(transitions[1].id == u8"shell-menu-page-transition");
        REQUIRE(transitions[1].anchor == transitions[0].id);
        REQUIRE(transitions[1].y > popups[1].y);
        REQUIRE(transitions[1].tree->ids_of_kind(luil::ui_element_kind::menu_item).size() == 5u);
        for (const std::u8string_view key : { demo::shell_menu_page_transition_none, demo::shell_menu_page_transition_slide, demo::shell_menu_page_transition_zoom, demo::shell_menu_page_transition_spring })
            REQUIRE(transitions[1].tree->find({ luil::ui_element_kind::menu_item, std::u8string { key } })->accessibility().selected == false);
        REQUIRE(transitions[1].tree->find({ luil::ui_element_kind::menu_item, std::u8string { demo::shell_menu_page_transition_fade } })->accessibility().selected == true);
    }
    REQUIRE(menu.handle(luil::app_message { demo::shell_menu_select_intent { std::u8string { demo::shell_menu_page_transition_zoom } } }));
    REQUIRE(menu.take_command() == std::u8string { demo::shell_menu_page_transition_zoom });
    REQUIRE(menu.last_command_text() == u8"마지막 메뉴 명령: 확대");
    // 다른 메뉴로 옮기면 열린 하위 메뉴가 닫힌다.
    REQUIRE(menu.handle(luil::app_message { demo::shell_menu_state_intent { { u8"file", true, true } } }));
    const luil::ui_tree moved { shell_bar_tree(menu) };
    REQUIRE(menu.make_popups(*luil::active_menu_bar(moved), 1.0f, { 0.0f, 0.0f, 1000.0f, 700.0f }, false, luil::theme_preference::dark).size() == 1u);
}

namespace {
    // 서식 칸에 초점을 주는 정책이다. 칸이 넘긴 키는 칸에 단 처리기가 받는다.
    class rich_key_policy final : public luil::interaction_policy
    {
    public:
        [[nodiscard]] std::optional<luil::text_input_target> text_target_of(const luil::ui_element_kind kind) const override
        {
            return demo::text_target_of_kind(kind);
        }
    };

    // 컨트롤러가 낸 앱 메시지를 페이지에 넘긴다. 평문 복사·붙여넣기 요청이 섞였으면 참이다.
    [[nodiscard]] bool deliver_rich_keys(demo::rich_text_page& page, const std::vector<luil::input_action>& actions)
    {
        bool plain { false };
        for (const luil::input_action& action : actions)
        {
            if (const auto* const message { std::get_if<luil::app_message>(&action) }; message != nullptr)
                static_cast<void>(page.handle(*message));
            else if (std::holds_alternative<luil::clipboard_copy_request>(action) || std::holds_alternative<luil::clipboard_paste_request>(action))
                plain = true;
        }
        return plain;
    }

    [[nodiscard]] luil::key_pressed_event rich_chord(const luil::key_code code, const bool control, const bool shift)
    {
        luil::key_pressed_event event { code };
        event.control = control;
        event.shift = shift;
        return event;
    }
}

TEST_CASE("Clipboard keys in the focused rich text editor copy and paste with the formatting", "[demo][rich-text][clipboard]")
{
    demo::rich_text_page page {};
    send_rich_edit(page, luil::text::text_edit_command::select_all);
    auto tree { std::make_shared<const luil::ui_tree>(arranged(page.build(800.0f, 600.0f, 1.0f))) };
    const luil::ui_element* const editor { tree->find({ demo::kind_rich_editor_input, u8"rich-editor" }) };
    REQUIRE(editor != nullptr);
    const luil::rect_f box { editor->bounds() };
    rich_key_policy policy {};
    luil::interaction_controller controller { &policy };
    controller.set_tree(tree);
    const float x { box.x + box.width * 0.5f };
    const float y { box.y + box.height * 0.5f };
    static_cast<void>(controller.process(luil::pointer_pressed_event { x, y, luil::pointer_button::left, std::chrono::steady_clock::time_point {} }));
    static_cast<void>(controller.process(luil::pointer_released_event { x, y, luil::pointer_button::left, std::chrono::steady_clock::time_point {} + std::chrono::milliseconds { 5 } }));
    REQUIRE(controller.snapshot().focused_input.kind == demo::kind_rich_editor_input);

    // 칸이 키를 쓰지 않고 처리기로 넘겨 복사는 글과 HTML을 한 클립에 넣는 요청이다. 누름이 낸 caret 이동은 페이지에 주지 않아 모두 고른 채다.
    REQUIRE(deliver_rich_keys(page, controller.process(rich_chord(luil::key_code::key_c, true, false))) == false);
    std::optional<luil::clipboard_request> request { posted_request(page) };
    REQUIRE(request.has_value());
    const auto* const copy { std::get_if<luil::clipboard_data_copy_request>(&*request) };
    REQUIRE(copy != nullptr);
    REQUIRE(copy->html.empty() == false);

    // Ctrl+Insert도 같은 서식 복사이고, Ctrl+V와 Shift+Insert는 표식을 단 읽기다.
    REQUIRE(deliver_rich_keys(page, controller.process(rich_chord(luil::key_code::insert, true, false))) == false);
    request = posted_request(page);
    REQUIRE(request.has_value());
    REQUIRE(std::holds_alternative<luil::clipboard_data_copy_request>(*request));
    // Shift가 함께 서도 칸이 넘기는 키이고 처리기가 같은 복사로 받는다. 버리면 이 키가 어디에도 닿지 않는다.
    REQUIRE(deliver_rich_keys(page, controller.process(rich_chord(luil::key_code::insert, true, true))) == false);
    request = posted_request(page);
    REQUIRE(request.has_value());
    REQUIRE(std::holds_alternative<luil::clipboard_data_copy_request>(*request));
    for (const luil::key_pressed_event& paste : { rich_chord(luil::key_code::key_v, true, false), rich_chord(luil::key_code::insert, false, true) })
    {
        REQUIRE(deliver_rich_keys(page, controller.process(paste)) == false);
        request = posted_request(page);
        REQUIRE(request.has_value());
        const auto* const read { std::get_if<luil::clipboard_data_paste_request>(&*request) };
        REQUIRE(read != nullptr);
        REQUIRE(read->tag == demo::rich_text_clipboard_tag);
    }
}

namespace {
    const luil::ui_element_id date_field_id { luil::ui_element_kind::date_field, u8"popups/date-field" };

    [[nodiscard]] std::chrono::year_month_day demo_date(const int year, const unsigned month, const unsigned day)
    {
        return { std::chrono::year { year }, std::chrono::month { month }, std::chrono::day { day } };
    }

    [[nodiscard]] std::optional<luil::ui_popup> date_popup_of(const demo::popups_page& page)
    {
        for (luil::ui_popup& popup : page.make_popups(1.0f, { 0.0f, 0.0f, 800.0f, 2000.0f }))
            if (popup.id == u8"date-popup")
                return std::move(popup);
        return std::nullopt;
    }

    // 액션 여럿을 차례로 페이지에 전한다 (커서가 아닌 날의 클릭은 커서 다음 고르기다).
    template<typename Page>
    void deliver_all(Page& page, const std::vector<luil::input_action>& actions)
    {
        for (const luil::input_action& action : actions)
            deliver_action(page, action);
    }

    [[nodiscard]] std::vector<luil::input_action> click_of(const luil::ui_element& element)
    {
        REQUIRE(element.action(luil::ui_trigger::left_click) != nullptr);
        return (*element.action(luil::ui_trigger::left_click))({ element.id() });
    }

    [[nodiscard]] std::vector<luil::input_action> grid_key(const luil::ui_tree& tree, const std::u8string& owner, const luil::key_code code)
    {
        const luil::ui_element* const grid { tree.find({ luil::ui_element_kind::calendar_grid, owner }) };
        REQUIRE(grid != nullptr);
        REQUIRE(grid->key_handler_of() != nullptr);
        luil::key_pressed_event event {};
        event.key = code;
        const std::optional<std::vector<luil::input_action>> actions { (*grid->key_handler_of())(event) };
        REQUIRE(actions.has_value());
        return *actions;
    }
}

TEST_CASE("The date field opens a calendar popup under it and asks to focus the cursor day", "[demo][popups][date-picker]")
{
    demo::popups_page page {};
    auto tree { arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f) };
    REQUIRE(label_text(tree, u8"popups/date-state") == u8"날짜 칸: 닫힘 · 2026년 11월 3일");
    const luil::ui_element* const field { tree.find(date_field_id) };
    REQUIRE(field != nullptr);
    REQUIRE(field->accessibility().name == u8"마감 날짜");
    REQUIRE(field->accessibility().value == u8"2026년 11월 3일");
    REQUIRE(field->accessibility().expanded == false);

    // 누르면 여는 메시지이고, 열면 popup 표면의 커서 날(고른 날)로 초점을 옮기는 요청이 실린다.
    deliver_action(page, first_action((*field->action(luil::ui_trigger::left_click))({ field->id() })));
    const std::optional<luil::focus_request> focus { page.make_focus_request() };
    REQUIRE(focus.has_value());
    REQUIRE(focus->surface == u8"date-popup");
    REQUIRE(focus->target == luil::calendar_element::day_id(u8"popups/date", demo_date(2026, 11, 3)));
    tree = arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f);
    REQUIRE(label_text(tree, u8"popups/date-state") == u8"날짜 칸: 열림 · 2026년 11월 3일");
    REQUIRE(tree.find(date_field_id)->accessibility().expanded == true);
    const luil::rect_f bounds { tree.find(date_field_id)->bounds() };
    const std::optional<luil::ui_popup> popup { date_popup_of(page) };
    REQUIRE(popup.has_value());
    REQUIRE(popup->x == bounds.x);
    REQUIRE(popup->y == bounds.y + bounds.height + 2.0f);
    const luil::ui_element* const cursor { popup->tree->find(focus->target) };
    REQUIRE(cursor != nullptr);
    REQUIRE(cursor->focusable());
    REQUIRE(cursor->accessibility().selected == true);
    // 한 번에 하나만 뜬다.
    REQUIRE(page.make_popups(1.0f, { 0.0f, 0.0f, 800.0f, 2000.0f }).size() == 1u);

    // 글 칸이 없어 창 이동에도 닫는다. 초점은 옮기지 않는다.
    deliver_action(page, popup->dismiss(luil::popup_dismiss_reason::surface_moved));
    REQUIRE(date_popup_of(page).has_value() == false);
    REQUIRE(page.make_focus_request()->id == focus->id);

    // 다시 열고 Esc로 닫으면 칸으로 돌아오는 초점 요청을 한 번 더 싣는다. 값은 그대로다.
    send(page, demo::date_field_intent { true });
    tree = arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f);
    const std::uint64_t reopened { page.make_focus_request()->id };
    REQUIRE(reopened == focus->id + 1u);
    deliver_action(page, date_popup_of(page)->dismiss(luil::popup_dismiss_reason::escape_key));
    const std::optional<luil::focus_request> back { page.make_focus_request() };
    REQUIRE(back->id == reopened + 1u);
    REQUIRE(back->surface.empty());
    REQUIRE(back->target == date_field_id);
    tree = arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f);
    REQUIRE(label_text(tree, u8"popups/date-state") == u8"날짜 칸: 닫힘 · 2026년 11월 3일");
}

TEST_CASE("The popup cursor moves with the focus, the month buttons keep it and choosing a day closes it", "[demo][popups][date-picker]")
{
    demo::popups_page page {};
    send(page, demo::date_field_intent { true });
    auto tree { arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f) };
    std::optional<luil::ui_popup> popup { date_popup_of(page) };
    REQUIRE(popup.has_value());

    // 화살표는 커서를 옮기고 그 날로 초점 요청을 싣는다. 새 popup에서 그 날이 Tab 자리다.
    const std::uint64_t opened { page.make_focus_request()->id };
    deliver_all(page, grid_key(*popup->tree, u8"popups/date", luil::key_code::arrow_right));
    std::optional<luil::focus_request> focus { page.make_focus_request() };
    REQUIRE(focus->id == opened + 1u);
    REQUIRE(focus->surface == u8"date-popup");
    REQUIRE(focus->target == luil::calendar_element::day_id(u8"popups/date", demo_date(2026, 11, 4)));
    tree = arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f);
    popup = date_popup_of(page);
    REQUIRE(popup->tree->find(focus->target)->tab_stop());

    // 다음 달 단추는 커서만 옮긴다. 초점 요청이 없어 초점이 단추에 남는다.
    const luil::ui_element* const next { popup->tree->find({ luil::ui_element_kind::calendar_nav, color_part(u8"popups/date", u8"next") }) };
    REQUIRE(next != nullptr);
    deliver_all(page, click_of(*next));
    REQUIRE(page.make_focus_request()->id == focus->id);
    tree = arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f);
    popup = date_popup_of(page);
    REQUIRE(popup->tree->find({ luil::ui_element_kind::calendar_grid, u8"popups/date" })->accessibility().name == u8"2026년 12월");

    // 커서가 아닌 날을 누르면 커서를 옮긴 뒤 고른다. 고르면 값이 바뀌고 닫히고 칸으로 초점이 돌아온다.
    const luil::ui_element* const day { popup->tree->find(luil::calendar_element::day_id(u8"popups/date", demo_date(2026, 12, 18))) };
    REQUIRE(day != nullptr);
    deliver_all(page, click_of(*day));
    focus = page.make_focus_request();
    REQUIRE(focus->surface.empty());
    REQUIRE(focus->target == date_field_id);
    REQUIRE(date_popup_of(page).has_value() == false);
    tree = arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f);
    REQUIRE(label_text(tree, u8"popups/date-state") == u8"날짜 칸: 닫힘 · 2026년 12월 18일");
    REQUIRE(tree.find(date_field_id)->accessibility().value == u8"2026년 12월 18일");

    // 다시 열면 커서가 고른 날에서 시작한다. 다른 칸을 열면 날짜 칸 popup은 닫힌다.
    send(page, demo::date_field_intent { true });
    REQUIRE(page.make_focus_request()->target == luil::calendar_element::day_id(u8"popups/date", demo_date(2026, 12, 18)));
    send(page, demo::field_menu_intent { u8"save", true });
    tree = arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f);
    REQUIRE(label_text(tree, u8"popups/date-state") == u8"날짜 칸: 닫힘 · 2026년 12월 18일");
    REQUIRE(date_popup_of(page).has_value() == false);
}

TEST_CASE("The OS first day is the shell's value and only the check puts it in the calendars", "[demo][popups][date-picker][i18n]")
{
    demo::popups_page page {};
    const auto first_cell = [](const luil::ui_tree& tree, const std::u8string& owner) {
        const luil::ui_element* const grid { tree.find({ luil::ui_element_kind::calendar_grid, owner }) };
        REQUIRE(grid != nullptr);
        return grid->children().front()->accessibility().name;
    };
    const luil::ui_element_id check { luil::ui_element_kind::check, u8"date-os-first-day" };

    // 기본은 꺼져 일요일이다. 셸이 값을 넣어도 체크를 켜기 전에는 그대로다.
    auto tree { arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f) };
    REQUIRE(label_text(tree, u8"date-first-day") == u8"주 첫 요일: 일요일 · 기본");
    REQUIRE(tree.find(check)->accessibility().name == u8"OS 첫 요일");
    REQUIRE(first_cell(tree, u8"popups/calendar").find(u8"일요일") != std::u8string::npos);
    send(page, demo::date_os_first_day_intent { std::chrono::Monday });
    tree = arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f);
    REQUIRE(label_text(tree, u8"date-first-day") == u8"주 첫 요일: 일요일 · 기본");
    REQUIRE(first_cell(tree, u8"popups/calendar").find(u8"일요일") != std::u8string::npos);

    // 켜면 두 달력의 첫 칸이 그 요일이다.
    deliver_all(page, click_of(*tree.find(check)));
    tree = arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f);
    REQUIRE(label_text(tree, u8"date-first-day") == u8"주 첫 요일: 월요일 · OS");
    REQUIRE(first_cell(tree, u8"popups/calendar").find(u8"월요일") != std::u8string::npos);
    send(page, demo::date_field_intent { true });
    tree = arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f);
    const std::optional<luil::ui_popup> popup { date_popup_of(page) };
    REQUIRE(popup.has_value());
    REQUIRE(first_cell(*popup->tree, u8"popups/date").find(u8"월요일") != std::u8string::npos);
    send(page, demo::date_field_intent { false });

    // OS가 답하지 않으면 일요일로 서고 그 사실을 적는다.
    send(page, demo::date_os_first_day_intent {});
    tree = arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f);
    REQUIRE(label_text(tree, u8"date-first-day") == u8"주 첫 요일: 일요일 · OS가 답하지 않음");
    REQUIRE(first_cell(tree, u8"popups/calendar").find(u8"일요일") != std::u8string::npos);
}

TEST_CASE("Clearing the date field empties its value so the placeholder can show", "[demo][popups][date-picker][i18n]")
{
    demo::popups_page page {};
    auto tree { arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f) };
    REQUIRE(tree.find(date_field_id)->accessibility().value == u8"2026년 11월 3일");
    REQUIRE(tree.find({ demo::kind_layout, u8"popups/date-clear" }) != nullptr);
    send(page, demo::date_clear_intent {});
    tree = arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f);
    REQUIRE(tree.find(date_field_id)->accessibility().value.empty());
    REQUIRE(label_text(tree, u8"popups/date-state") == u8"날짜 칸: 닫힘 · 없음");
}

TEST_CASE("The gallery gives every element its own id", "[demo][gallery][i18n]")
{
    // 선택 항목은 값이 곧 id다. 언어 묶음의 값(system·ko·en)이 다른 묶음과 겹치면 뒤에 등록한 칸이 눌리지 않는다.
    demo::gallery_page page {};
    const luil::ui_tree tree { arranged(page.build_controls()) };
    REQUIRE(tree.duplicate_ids().empty());
}

TEST_CASE("The gallery draws the library language it did not set itself", "[demo][gallery][i18n]")
{
    // 페이지는 전역 언어를 건드리지 않는다. 언어 칸을 골라도 라이브러리 언어를 잇는 일은 셸의 몫이다.
    const std::optional<std::vector<std::u8string>> before { luil::text_languages() };
    demo::gallery_page page {};
    const luil::ui_tree tree { arranged(page.build_controls()) };
    REQUIRE(label_text(tree, u8"gallery/language-state").starts_with(u8"기본 문구 선호: "));
    REQUIRE(page.handle(luil::app_message { demo::gallery_choice_intent { u8"en", u8"language" } }));
    REQUIRE(luil::text_languages() == before);
}

TEST_CASE("The inline calendar reads its chosen day and cursor back and blocks the weekend", "[demo][popups][date-picker]")
{
    demo::popups_page page {};
    auto tree { arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f) };
    REQUIRE(label_text(tree, u8"popups/calendar-state") == u8"고른 날: 2026-11-03 · 커서: 2026-11-10");
    const luil::ui_element* const calendar { tree.find({ luil::ui_element_kind::calendar, u8"popups/calendar" }) };
    REQUIRE(calendar != nullptr);
    REQUIRE(calendar->accessibility().name == u8"달력");
    const auto inline_day = [&tree](const unsigned month, const unsigned day) {
        const luil::ui_element* const found { tree.find(luil::calendar_element::day_id(u8"popups/calendar", demo_date(2026, month, day))) };
        REQUIRE(found != nullptr);
        return found;
    };
    REQUIRE(inline_day(11, 3)->accessibility().name == u8"2026년 11월 3일 화요일, 오늘");
    REQUIRE(inline_day(11, 7)->accessibility().name == u8"2026년 11월 7일 토요일, 고를 수 없음");
    REQUIRE(inline_day(11, 7)->action(luil::ui_trigger::left_click) == nullptr);
    REQUIRE(inline_day(11, 10)->tab_stop());

    // 키는 인라인 달력의 커서를 옮기고 주 창의 그 날로 초점을 옮긴다.
    deliver_all(page, grid_key(tree, u8"popups/calendar", luil::key_code::arrow_down));
    const std::optional<luil::focus_request> focus { page.make_focus_request() };
    REQUIRE(focus.has_value());
    REQUIRE(focus->surface.empty());
    REQUIRE(focus->target == luil::calendar_element::day_id(u8"popups/calendar", demo_date(2026, 11, 17)));
    tree = arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f);
    REQUIRE(label_text(tree, u8"popups/calendar-state") == u8"고른 날: 2026-11-03 · 커서: 2026-11-17");

    // 평일을 누르면 커서와 고른 날이 그 날이다. 범위(오늘 뒤 60일) 끝에서는 멈춘다.
    deliver_all(page, click_of(*inline_day(11, 12)));
    tree = arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f);
    REQUIRE(label_text(tree, u8"popups/calendar-state") == u8"고른 날: 2026-11-12 · 커서: 2026-11-12");
    REQUIRE(inline_day(11, 12)->accessibility().selected == true);
    send(page, demo::date_move_intent { u8"popups/calendar", demo_date(2027, 1, 2) });
    tree = arranged(page.build(800.0f, 2000.0f, 1.0f), 800.0f, 2000.0f);
    REQUIRE(grid_key(tree, u8"popups/calendar", luil::key_code::arrow_right).empty());
}

namespace {
    const luil::ui_element_id tip_root_id { luil::ui_element_kind::teaching_tip, u8"toasts/tip" };
    const luil::ui_element_id tip_open_modal_id { demo::kind_toast_trigger, u8"toasts/tip-open-modal" };
    const luil::ui_element_id tip_open_modeless_id { demo::kind_toast_trigger, u8"toasts/tip-open-modeless" };

    // 이번 build의 가지를 살려 둔 채 오버레이를 짓고 창 전체로 배치한 tree다. 풍선이 없으면 빈 root다.
    [[nodiscard]] luil::ui_tree tip_overlay(demo::toasts_page& page, const float height = 2000.0f)
    {
        auto overlay { page.make_overlay() };
        if (overlay == nullptr)
            overlay = std::make_unique<luil::root_element>();
        return luil::make_arranged_tree(std::move(overlay), { 0.0f, 0.0f, 800.0f, height }, 1.0f);
    }

    // 풍선 tree에 선 단추나 root의 액션 메시지를 페이지에 넘긴다.
    void run(demo::toasts_page& page, const luil::ui_action* const action, const luil::ui_element_id& id)
    {
        REQUIRE(action != nullptr);
        const luil::input_action pressed { first_action((*action)(luil::ui_action_context { id, 0.0f, 0.0f })) };
        REQUIRE(page.handle(std::get<luil::app_message>(pressed)));
    }

    [[nodiscard]] std::u8string tip_state(const luil::ui_tree& tree)
    {
        return label_text(tree, u8"toasts/tip-state");
    }
}

TEST_CASE("The toasts page opens a modal teaching tip under the new feature button and reads its state", "[demo][toasts][teaching-tip]")
{
    demo::toasts_page page {};
    auto tree { toasts_tree(page) };
    REQUIRE(tip_state(tree) == u8"안내 풍선: 닫힘 · 방향: 없음 · 마지막 닫힘: 없음");
    REQUIRE(tree.find(demo::tip_target_id()) != nullptr);
    REQUIRE(page.make_overlay() == nullptr);

    press(page, tree, tip_open_modal_id);
    REQUIRE(page.tip_open());
    tree = toasts_tree(page);
    {
        const luil::ui_tree overlay { tip_overlay(page) };
        const luil::ui_element* const tip { overlay.find(tip_root_id) };
        REQUIRE(tip != nullptr);
        REQUIRE(tip->accessibility().role == luil::access_role::dialog);
        REQUIRE(tip->focus_return() == tip_open_modal_id);
        REQUIRE(overlay.focus_trap() == tip);
        // 풍선은 대상 아래에 선다.
        const luil::rect_f target { tree.find(demo::tip_target_id())->bounds() };
        const luil::rect_f body { overlay.find({ luil::ui_element_kind::teaching_tip_body, u8"toasts/tip" })->bounds() };
        REQUIRE(body.y >= target.y + target.height);
        // 처음 지은 label은 대상을 찾기 전의 것이라 한 frame을 더 청한다.
        REQUIRE(page.next_expiry().has_value());
    }
    tree = toasts_tree(page);
    REQUIRE(tip_state(tree) == u8"안내 풍선: 열림(덮개) · 방향: 아래 · 마지막 닫힘: 없음");
    {
        const luil::ui_tree overlay { tip_overlay(page) };
        REQUIRE(page.next_expiry().has_value() == false);
        // 덮개는 초점 요청을 내지 않는다. 가둠의 진입과 복귀가 옮긴다.
        REQUIRE(page.make_focus_request().has_value() == false);
        // Esc는 가둠의 dismiss다.
        run(page, overlay.find(tip_root_id)->dismiss_action(), tip_root_id);
    }
    tree = toasts_tree(page);
    REQUIRE(page.tip_open() == false);
    REQUIRE(tip_state(tree) == u8"안내 풍선: 닫힘 · 방향: 없음 · 마지막 닫힘: Esc");
    REQUIRE(page.make_overlay() == nullptr);

    // 덮개 누름과 행동 단추도 닫는다. 늦게 온 닫기는 기록을 덮지 않는다.
    press(page, tree, tip_open_modal_id);
    tree = toasts_tree(page);
    {
        const luil::ui_tree overlay { tip_overlay(page) };
        const luil::ui_element_id scrim { luil::ui_element_kind::teaching_tip_scrim, u8"toasts/tip" };
        run(page, overlay.find(scrim)->action(luil::ui_trigger::left_click), scrim);
        tree = toasts_tree(page);
        REQUIRE(tip_state(tree) == u8"안내 풍선: 닫힘 · 방향: 없음 · 마지막 닫힘: 바깥 누름");
        const luil::ui_element_id primary { luil::teaching_tip_element::primary_id(demo::tip_owner) };
        run(page, overlay.find(primary)->action(luil::ui_trigger::left_click), primary);
    }
    tree = toasts_tree(page);
    REQUIRE(tip_state(tree) == u8"안내 풍선: 닫힘 · 방향: 없음 · 마지막 닫힘: 바깥 누름");
}

TEST_CASE("A modeless teaching tip on the toasts page moves the focus to primary and back to its opener", "[demo][toasts][teaching-tip]")
{
    demo::toasts_page page {};
    auto tree { toasts_tree(page) };
    press(page, tree, tip_open_modeless_id);
    const std::optional<luil::focus_request> opened { page.make_focus_request() };
    REQUIRE(opened.has_value());
    REQUIRE(opened->target == luil::teaching_tip_element::primary_id(demo::tip_owner));
    tree = toasts_tree(page);
    {
        const luil::ui_tree overlay { tip_overlay(page) };
        const luil::ui_element* const tip { overlay.find(tip_root_id) };
        REQUIRE(tip->accessibility().role == luil::access_role::pane);
        REQUIRE(overlay.focus_trap() == nullptr);
        REQUIRE(tip->dismiss_action() == nullptr);
        REQUIRE(overlay.find({ luil::ui_element_kind::teaching_tip_scrim, u8"toasts/tip" }) == nullptr);
        const luil::ui_element_id close { luil::teaching_tip_element::close_id(demo::tip_owner) };
        run(page, overlay.find(close)->action(luil::ui_trigger::left_click), close);
    }
    // 닫으면 연 단추로 돌아간다. 새 번호의 요청이다.
    const std::optional<luil::focus_request> closed { page.make_focus_request() };
    REQUIRE(closed.has_value());
    REQUIRE(closed->id > opened->id);
    REQUIRE(closed->target == tip_open_modeless_id);
    tree = toasts_tree(page);
    REQUIRE(tip_state(tree) == u8"안내 풍선: 닫힘 · 방향: 없음 · 마지막 닫힘: 닫기 단추");
}

TEST_CASE("Scrolling the new feature button away leaves the teaching tip without a target", "[demo][toasts][teaching-tip]")
{
    demo::toasts_page page {};
    const auto short_tree = [&page] { return arranged(page.build(800.0f, 400.0f, 1.0f), 800.0f, 400.0f); };
    auto tree { short_tree() };
    press(page, tree, tip_open_modal_id);
    tree = short_tree();
    static_cast<void>(tip_overlay(page, 400.0f));
    tree = short_tree();
    REQUIRE(tip_state(tree) == u8"안내 풍선: 열림(덮개) · 방향: 아래 · 마지막 닫힘: 없음");
    static_cast<void>(tip_overlay(page, 400.0f));

    // 흘려 대상을 창 밖으로 내보내면 그 frame의 풍선은 꼬리 없이 가운데에 서고, 다음 frame의 label이 그것을 적는다.
    send(page, demo::toasts_scroll_intent { 1000.0f });
    tree = short_tree();
    {
        const luil::ui_tree overlay { tip_overlay(page, 400.0f) };
        REQUIRE(page.next_expiry().has_value());
        const luil::rect_f body { overlay.find({ luil::ui_element_kind::teaching_tip_body, u8"toasts/tip" })->bounds() };
        REQUIRE(body.x + body.width / 2.0f == Catch::Approx(400.0f));
    }
    tree = short_tree();
    REQUIRE(tip_state(tree) == u8"안내 풍선: 열림(덮개) · 방향: 대상 없음 · 마지막 닫힘: 없음");

    // 페이지를 떠나며 셸이 닫으면 풍선은 서지 않는다.
    page.close_tip();
    REQUIRE(page.make_overlay() == nullptr);
}

TEST_CASE("Leaving the toasts page closes the teaching tip before the departing screen is built", "[demo][toasts][teaching-tip]")
{
    // 셸의 차례다 (demo_main.cpp `navigate_intent`). 풍선을 닫고, 화면 전환의 떠나는 화면을 짓고, 다음 frame은 다른 페이지다.
    demo::toasts_page page {};
    auto tree { toasts_tree(page) };
    press(page, tree, tip_open_modeless_id);
    const std::optional<luil::focus_request> opened { page.make_focus_request() };
    REQUIRE(opened.has_value());
    tree = toasts_tree(page);
    static_cast<void>(tip_overlay(page));

    page.close_tip();
    const luil::ui_tree departing { toasts_tree(page) };
    REQUIRE(tip_state(departing) == u8"안내 풍선: 닫힘 · 방향: 없음 · 마지막 닫힘: 없음");
    // 떠나는 화면을 지은 가지는 다음 frame의 오버레이가 쓰지 않고 잊는다. 연 단추로 돌아가는 초점 요청도 새로 내지 않는다.
    REQUIRE(page.make_overlay() == nullptr);
    REQUIRE(page.next_expiry().has_value() == false);
    REQUIRE(page.make_focus_request()->id == opened->id);
}

TEST_CASE("The toasts page stops a toast's clock while it is attended and removes it on close", "[demo][toasts]")
{
    demo::toasts_page page {};
    const auto page_tree { toasts_tree(page) };
    press(page, page_tree, { demo::kind_toast_trigger, u8"expiring" });
    REQUIRE(page.next_expiry().has_value());

    // 다루는 동안에는 만료를 예고하지 않고, 토스트는 멈춘 모양으로 선다.
    REQUIRE(page.handle(luil::app_message { demo::toast_attention_intent { u8"toast-1", true } }));
    REQUIRE(page.next_expiry().has_value() == false);
    REQUIRE(tip_overlay(page).find({ luil::ui_element_kind::toast_action, u8"toast-1" }) != nullptr);
    REQUIRE(page.handle(luil::app_message { demo::toast_attention_intent { u8"toast-1", false } }));
    REQUIRE(page.next_expiry().has_value());

    const luil::ui_element_id close { luil::ui_element_kind::toast_close, u8"toast-1" };
    const luil::ui_tree shown { tip_overlay(page) };
    const luil::ui_element* const button { shown.find(close) };
    REQUIRE(button != nullptr);
    run(page, button->action(luil::ui_trigger::left_click), close);
    REQUIRE(page.make_overlay() == nullptr);
    // 지운 토스트의 늦은 알림은 흘려보낸다.
    REQUIRE(page.handle(luil::app_message { demo::toast_attention_intent { u8"toast-1", false } }));
}

TEST_CASE("A toast of the desktop demo let go near its end keeps a second to be read", "[demo][toasts]")
{
    demo::toasts_page page {};
    REQUIRE(page.handle(luil::app_message { demo::toast_request_intent { u8"저장했다.", luil::toast_severity::success, std::chrono::milliseconds { 1010 } } }));
    // 남은 시간이 바닥보다 짧아진 뒤에 다룬다.
    std::this_thread::sleep_for(std::chrono::milliseconds { 60 });
    REQUIRE(page.handle(luil::app_message { demo::toast_attention_intent { u8"toast-1", true } }));
    const auto let_go { std::chrono::steady_clock::now() };
    REQUIRE(page.handle(luil::app_message { demo::toast_attention_intent { u8"toast-1", false } }));
    const auto due { page.next_expiry() };
    REQUIRE(due.has_value());
    CHECK(*due >= let_go + std::chrono::milliseconds { 1000 });
}

namespace {
    // 크기가 눈에 띄게 다른 모양 세트를 잠깐 등록한다. 내장 프리셋이 없는 빌드에서도 크기 비교가 선다.
    class scoped_large_shape
    {
    public:
        scoped_large_shape()
        {
            luil::ui_shape_style shape { *luil::find_shape_style(u8"default") };
            shape.metrics.controls.menu_item_height = 40.0f;
            shape.metrics.controls.control_height = 40.0f;
            shape.metrics.controls.choice_height = 38.0f;
            shape.metrics.controls.row_height = 36.0f;
            shape.metrics.body_font_size = 18.0f;
            REQUIRE(luil::register_shape_style({ .id = u8"demo-test-large", .label = u8"시험용 큰 모양" }, std::move(shape)));
        }

        ~scoped_large_shape()
        {
            luil::unregister_shape_style(u8"demo-test-large");
        }

        scoped_large_shape(const scoped_large_shape&) = delete;
        scoped_large_shape& operator=(const scoped_large_shape&) = delete;
    };

    [[nodiscard]] bool has_accent(const luil::ui_style& style, const std::u8string_view id)
    {
        for (const luil::accent_definition& accent : luil::accents_of(style))
            if (accent.id == id)
                return true;
        return false;
    }

    [[nodiscard]] luil::ui_color pixel_of(const luil::ui_image& image, const int x, const int y)
    {
        std::uint8_t rgba[4] {};
        const SkImageInfo info { SkImageInfo::Make(1, 1, kRGBA_8888_SkColorType, kUnpremul_SkAlphaType) };
        REQUIRE(image.backing()->image->readPixels(info, rgba, 4, x, y));
        return luil::make_ui_color(rgba[0], rgba[1], rgba[2], rgba[3]);
    }

    [[nodiscard]] luil::ui_tree styled(std::unique_ptr<luil::ui_element> root, const std::shared_ptr<const luil::ui_style>& style, const float width = 900.0f, const float height = 700.0f)
    {
        return luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, width, height }, 1.0f, {}, style);
    }
}

TEST_CASE("The theme page composes the chosen color scheme, shape set and app accent into one style", "[demo][theme][theme-switcher]")
{
    const scoped_large_shape large {};
    demo::theme_page page {};
    REQUIRE(page.style() != nullptr);
    REQUIRE(*page.style() == *luil::style_preset(u8"default"));

    // 목록에 있는 것은 모두 고를 수 있고, 색과 모양은 서로를 바꾸지 않는다.
    for (const luil::style_preset_info& scheme : luil::color_schemes())
    {
        INFO("color scheme " << std::string(reinterpret_cast<const char*>(scheme.id.c_str())));
        send(page, demo::color_scheme_intent { scheme.id });
        REQUIRE(page.style()->dark == luil::find_color_scheme(scheme.id)->dark);
        REQUIRE(page.style()->light == luil::find_color_scheme(scheme.id)->light);
        REQUIRE(page.style()->metrics == luil::find_shape_style(u8"default")->metrics);
    }
    send(page, demo::color_scheme_intent { u8"default" });
    for (const luil::style_preset_info& shape : luil::shape_styles())
    {
        INFO("shape style " << std::string(reinterpret_cast<const char*>(shape.id.c_str())));
        send(page, demo::shape_style_intent { shape.id });
        REQUIRE(page.style()->metrics == luil::find_shape_style(shape.id)->metrics);
        REQUIRE(page.style()->dark == luil::find_color_scheme(u8"default")->dark);
    }

    // 모르는 id는 지금 것을 둔다.
    const std::shared_ptr<const luil::ui_style> kept { page.style() };
    send(page, demo::color_scheme_intent { u8"no-such-scheme" });
    send(page, demo::shape_style_intent { u8"no-such-shape" });
    REQUIRE(page.style() == kept);

    // 화면의 선택지는 라이브러리 목록 그대로다.
    const luil::ui_tree tree { styled(page.build(900.0f, 700.0f, 1.0f), page.style()) };
    for (const luil::style_preset_info& scheme : luil::color_schemes())
        REQUIRE(tree.find({ luil::ui_element_kind::choice, u8"color-" + scheme.id }) != nullptr);
    for (const luil::style_preset_info& shape : luil::shape_styles())
        REQUIRE(tree.find({ luil::ui_element_kind::choice, u8"shape-" + shape.id }) != nullptr);
}

TEST_CASE("The theme page adds and removes an app accent while running", "[demo][theme][theme-switcher]")
{
    demo::theme_page page {};
    REQUIRE(has_accent(*page.style(), demo::app_accent_id) == false);

    send(page, demo::app_accent_intent { true });
    REQUIRE(has_accent(*page.style(), demo::app_accent_id));
    send(page, demo::accent_intent { std::u8string { demo::app_accent_id } });
    // 색 테마를 바꿔도 앱의 색은 남고 고른 채다.
    for (const luil::style_preset_info& scheme : luil::color_schemes())
    {
        send(page, demo::color_scheme_intent { scheme.id });
        REQUIRE(has_accent(*page.style(), demo::app_accent_id));
        REQUIRE(luil::accent_for(*page.style(), page.appearance().accent_id).id == demo::app_accent_id);
    }

    // 빼면 화면에는 다른 색이 서고, 고른 id는 남아 다시 더하면 돌아온다.
    send(page, demo::app_accent_intent { false });
    REQUIRE(has_accent(*page.style(), demo::app_accent_id) == false);
    REQUIRE(page.appearance().accent_id == demo::app_accent_id);
    REQUIRE(luil::accent_for(*page.style(), page.appearance().accent_id).id != demo::app_accent_id);
    send(page, demo::app_accent_intent { true });
    REQUIRE(luil::accent_for(*page.style(), page.appearance().accent_id).id == demo::app_accent_id);
}

TEST_CASE("The demo popups, menus and secondary windows carry the chosen style", "[demo][theme][theme-switcher]")
{
    const scoped_large_shape large {};
    demo::theme_page theme {};
    send(theme, demo::shape_style_intent { u8"demo-test-large" });
    send(theme, demo::app_accent_intent { true });
    const std::shared_ptr<const luil::ui_style> style { theme.style() };

    // 테마 페이지의 견본 창과 견본 메뉴다.
    send(theme, demo::sample_window_toggle_intent { true });
    send(theme, demo::sample_menu_toggle_intent { true });
    const auto theme_tree { styled(theme.build(900.0f, 700.0f, 1.0f), style) };
    const auto sample_windows { theme.make_windows() };
    REQUIRE(sample_windows.size() == 1u);
    REQUIRE(sample_windows.front().tree->style() == style);
    const auto sample_menu { theme.make_popups(1.0f) };
    REQUIRE(sample_menu.size() == 1u);
    REQUIRE(sample_menu.front().tree->style() == style);

    // popups 페이지의 popup 여섯이다. 한 번에 하나만 떠 있다.
    demo::popups_page popups {};
    const auto popups_tree { styled(popups.build(900.0f, 2000.0f, 1.0f), style, 900.0f, 2000.0f) };
    const luil::rect_f surface { 0.0f, 0.0f, 900.0f, 2000.0f };
    const auto require_styled {
        [&](const std::u8string_view id) {
            const auto open { popups.make_popups(1.0f, surface, style) };
            REQUIRE(open.size() == 1u);
            REQUIRE(open.front().id == id);
            REQUIRE(open.front().tree->style() == style);
        }
    };
    send(popups, demo::field_menu_intent { u8"save", true });
    require_styled(u8"save-menu");
    send(popups, demo::field_menu_intent { u8"send", true });
    require_styled(u8"send-menu");
    send(popups, demo::dropdown_toggle_intent { true });
    require_styled(u8"dropdown");
    send(popups, demo::color_field_intent { true });
    require_styled(u8"color-popup");
    send(popups, demo::date_field_intent { true });
    require_styled(u8"date-popup");

    // 문서 작업 메뉴의 높이는 고른 모양의 줄 높이로 선다.
    send(popups, demo::card_menu_intent { 50.0f, 60.0f });
    require_styled(u8"card-menu");
    REQUIRE(popups.make_popups(1.0f, surface, style).front().height > popups.make_popups(1.0f, surface).front().height);

    // 탭 메뉴, 분리된 탭 창, 탭 페이지의 막대다.
    demo::tabs_page tab_page {};
    tab_page.set_app_style(style);
    send(tab_page, demo::tab_setting_intent { u8"variant", u8"flat" });
    send(tab_page, demo::tab_menu_intent { u8"tab-1", 10.0f, 10.0f });
    const auto tab_menu { tab_page.make_popups(1.0f) };
    REQUIRE(tab_menu.size() == 1u);
    REQUIRE(tab_menu.front().tree->style() == style);
    send(tab_page, demo::tab_detach_intent { u8"tab-2", luil::window_screen_anchor { { 600, 300 }, 40.0f, 20.0f } });
    const auto tab_windows { tab_page.make_windows() };
    REQUIRE(tab_windows.size() == 1u);
    // 분리된 창은 앱 스타일에 이 페이지에서 고른 막대 모양을 얹은 사본을 싣는다.
    REQUIRE(tab_windows.front().tree->style()->metrics == style->metrics);
    REQUIRE(tab_windows.front().tree->style()->dark == style->dark);
    REQUIRE(tab_windows.front().tree->style()->tab_bar.variant == luil::tab_bar_variant::flat);

    // 컨트롤 화면의 마크다운 tooltip이다. 내용 tree를 주인보다 먼저 지으므로 페이지가 스타일을 넘긴다.
    demo::gallery_page gallery {};
    gallery.set_app_style(style);
    const auto gallery_tree { styled(gallery.build_controls(), style) };
    const luil::ui_element* const hover { gallery_tree.find({ demo::kind_layout, u8"gallery/hover" }) };
    REQUIRE(hover != nullptr);
    REQUIRE(hover->tooltip_content() != nullptr);
    REQUIRE(hover->tooltip_content()->content->style() == style);

    // 변경 작업대의 행 메뉴와 하위 메뉴다.
    demo::workbench_page workbench {};
    const auto workbench_tree { styled(workbench.build(900.0f, 700.0f, 1.0f), style) };
    send(workbench, demo::workbench_menu_intent { u8"src/main.cpp", 100.0f, 100.0f });
    send(workbench, demo::workbench_submenu_intent { u8"sort" });
    const auto row_menu { workbench.make_popups(1.0f, style) };
    REQUIRE(row_menu.size() == 2u);
    REQUIRE(row_menu.front().tree->style() == style);
    REQUIRE(row_menu.back().tree->style() == style);
    REQUIRE(row_menu.back().y > workbench.make_popups(1.0f).back().y);

    // 메뉴 막대의 메뉴다.
    demo::shell_menu menu {};
    REQUIRE(menu.handle(luil::app_message { demo::shell_menu_state_intent { { u8"edit", true, true } } }));
    const luil::ui_tree bar { styled(menu.make_bar(), style, 900.0f, 40.0f) };
    const auto bar_menu { menu.make_popups(*luil::active_menu_bar(bar), 1.0f, { 0.0f, 0.0f, 900.0f, 700.0f }, true, luil::theme_preference::dark, {}, style) };
    REQUIRE(bar_menu.size() == 1u);
    REQUIRE(bar_menu.front().tree->style() == style);
}

namespace {
    // 창의 자리를 나눠 갖는 페이지의 머리다. 보조 기술이 읽는 제목이 사이드바의 이름과 같다.
    void require_page_heading(const luil::ui_tree& tree, const std::u8string_view page)
    {
        const luil::ui_element* const title { tree.find({ demo::kind_text, std::u8string { page } + u8"/heading/0" }) };
        REQUIRE(title != nullptr);
        REQUIRE(title->accessibility().role == luil::access_role::heading);
        REQUIRE(title->accessibility().heading_level == 1);
        REQUIRE(title->accessibility().name == demo::navigation_label(page));
    }
}

TEST_CASE("The groups page drops the content of a collapsed section and moves both choices", "[demo][groups]")
{
    demo::groups_page page {};
    const auto selected_choice = [](const luil::ui_tree& tree, const std::u8string& value) {
        const luil::ui_element* const choice { tree.find({ luil::ui_element_kind::choice, value }) };
        REQUIRE(choice != nullptr);
        return choice->accessibility().selected == true;
    };

    const luil::ui_tree first { arranged(page.build(800.0f, 600.0f, 1.0f)) };
    require_page_heading(first, demo::page_groups);
    CHECK(selected_choice(first, u8"mocha"));
    CHECK(selected_choice(first, u8"grid"));

    // 고른 값은 메시지로 바뀌고 묶음마다 하나만 선다.
    send(page, demo::coffee_intent { u8"drip" });
    send(page, demo::view_intent { u8"detail" });
    const luil::ui_tree picked { arranged(page.build(800.0f, 600.0f, 1.0f)) };
    CHECK(selected_choice(picked, u8"drip"));
    CHECK(selected_choice(picked, u8"mocha") == false);
    CHECK(selected_choice(picked, u8"detail"));
    CHECK(selected_choice(picked, u8"grid") == false);

    // 접으면 안의 라디오가 사라지고 아래의 선택 묶음이 올라온다. 펴면 고른 값이 그대로다.
    send(page, demo::group_collapse_intent { true });
    const luil::ui_tree collapsed { arranged(page.build(800.0f, 600.0f, 1.0f)) };
    const luil::ui_element* const hidden { collapsed.find({ luil::ui_element_kind::choice, u8"drip" }) };
    CHECK((hidden == nullptr || hidden->visible() == false));
    CHECK(selected_choice(collapsed, u8"detail"));
    CHECK(collapsed.find({ luil::ui_element_kind::choice, u8"detail" })->bounds().y < picked.find({ luil::ui_element_kind::choice, u8"detail" })->bounds().y);
    send(page, demo::group_collapse_intent { false });
    CHECK(selected_choice(arranged(page.build(800.0f, 600.0f, 1.0f)), u8"drip"));
}

TEST_CASE("The images page takes the listed extensions and says why a picture did not open", "[demo][images]")
{
    // 안내 줄과 드롭 수락, 파일 대화가 이 목록 하나를 쓴다. 대소문자는 가리지 않고 디렉터리 이름의 점은 보지 않는다.
    for (const std::u8string_view extension : demo::image_extensions)
    {
        const std::string extension_name { extension.begin(), extension.end() };
        CAPTURE(extension_name);
        CHECK(demo::is_supported_image(u8"pictures/sample." + std::u8string { extension }));
    }
    CHECK(demo::is_supported_image(u8"pictures/SAMPLE.PNG"));
    CHECK(demo::is_supported_image(u8"pictures/sample.tiff") == false);
    CHECK(demo::is_supported_image(u8"pictures/sample") == false);
    CHECK(demo::is_supported_image(u8"pictures.png/sample") == false);

    demo::images_page page {};
    const auto text_of = [&page](const std::u8string& owner) { return label_text(arranged(page.build(800.0f, 600.0f, 1.0f)), owner); };
    require_page_heading(arranged(page.build(800.0f, 600.0f, 1.0f)), demo::page_images);
    CHECK(text_of(u8"images-status") == u8"아직 고른 그림이 없다.");
    CHECK(text_of(u8"images-extensions-1") == u8"지원 형식: apng · png · jpg · jpeg");

    // 읽지 못한 파일은 이름과 까닭을 적는다. 넣을 그림이 없으므로 복사할 것도 없다.
    send(page, demo::image_open_intent { u8"pictures/no-such-picture.png" });
    CHECK(text_of(u8"images-status").starts_with(u8"그림을 읽지 못했다 — no-such-picture.png: "));
    CHECK(page.make_copy_request().has_value() == false);
}

TEST_CASE("The images page names each answer to a pasted picture", "[demo][images]")
{
    // 답은 셸이 메시지로 넘긴다. OS 클립보드는 열지 않는다.
    demo::images_page page {};
    const auto text_of = [&page](const std::u8string& owner) { return label_text(arranged(page.build(800.0f, 600.0f, 1.0f)), owner); };
    CHECK(text_of(u8"images-clipboard-has") == u8"클립보드 그림: 알림 전");
    page.set_clipboard_has_image(true);
    CHECK(text_of(u8"images-clipboard-has") == u8"클립보드 그림: 있음");

    send(page, demo::image_clipboard_data_intent {});
    CHECK(text_of(u8"images-clipboard-result") == u8"붙여넣기 결과: 그림 없음");
    send(page, demo::image_clipboard_data_intent { { .image_too_large = true } });
    CHECK(text_of(u8"images-clipboard-result") == u8"붙여넣기 결과: 너무 큼");
    const auto encoded = [](std::vector<std::uint8_t> bytes) {
        luil::clipboard_data data {};
        data.image_format = luil::clipboard_image_format::encoded;
        data.image = std::make_shared<const std::vector<std::uint8_t>>(std::move(bytes));
        return demo::image_clipboard_data_intent { std::move(data) };
    };
    send(page, encoded({ 1u, 2u, 3u }));
    CHECK(text_of(u8"images-clipboard-result").starts_with(u8"붙여넣기 결과: 풀지 못함 ("));
    CHECK(text_of(u8"images-status") == u8"아직 고른 그림이 없다.");

    // 붙인 그림은 연 그림처럼 미리 보기에 서고, 다시 복사할 수 있다.
    const std::vector<std::uint8_t> pixels(3u * 2u * 4u, 0xFFu);
    std::u8string error {};
    send(page, encoded(luil::encode_png(luil::make_rgba_image(3, 2, pixels), error)));
    CHECK(text_of(u8"images-clipboard-result") == u8"붙여넣기 결과: 3×2 PNG");
    CHECK(text_of(u8"images-status").starts_with(u8"클립보드 그림 — 3×2 픽셀, 1"));
    const std::optional<luil::clipboard_data_copy_request> copy { page.make_copy_request() };
    REQUIRE(copy.has_value());
    CHECK(copy->text == u8"클립보드 그림");
    CHECK(copy->png.empty() == false);
    CHECK(text_of(u8"images-clipboard-copy").starts_with(u8"그림 복사: 보냈다 (3×2, PNG "));
}

TEST_CASE("The ink page of the desktop demo counts strokes, says their pressure and erases them", "[demo][ink]")
{
    demo::ink_page page {};
    const auto build = [&page] { return std::make_shared<const luil::ui_tree>(arranged(page.build(800.0f, 600.0f, 1.0f))); };
    const auto text_of = [&build](const std::u8string& owner) { return label_text(*build(), owner); };
    // 앱처럼 낸 메시지를 페이지에 돌려준다. 돌려준 수를 답한다.
    const auto deliver = [&page](const std::vector<luil::input_action>& actions) {
        int delivered { 0 };
        for (const luil::input_action& action : actions)
            if (const auto* const message { std::get_if<luil::app_message>(&action) }; message != nullptr)
            {
                REQUIRE(page.handle(*message));
                ++delivered;
            }
        return delivered;
    };
    const auto press = [&](const std::u8string& owner) {
        const auto tree { build() };
        const luil::ui_element* const button { tree->find({ demo::kind_layout, owner }) };
        REQUIRE(button != nullptr);
        const luil::ui_action* const action { button->action(luil::ui_trigger::left_click) };
        REQUIRE(action != nullptr);
        return deliver((*action)({ button->id() }));
    };
    // 한 접촉을 실제 입력 경로로 긋는다. 표본마다 tree를 다시 짓는다.
    const auto stroke = [&](const std::vector<luil::point_f>& points, const bool eraser) {
        const std::chrono::steady_clock::time_point start {};
        const std::optional<luil::pen_sample> pen { luil::pen_sample { 0.6f, 0.0f, 0.0f, eraser } };
        luil::interaction_controller controller {};
        controller.set_tree(build());
        luil::pointer_pressed_event pressed { points.front().x, points.front().y, luil::pointer_button::left, start };
        pressed.device = luil::pointer_device::pen;
        pressed.pointer_id = 4;
        pressed.pen = pen;
        static_cast<void>(deliver(controller.process(pressed)));
        for (std::size_t index { 1 }; index < points.size(); ++index)
        {
            controller.set_tree(build());
            luil::pointer_moved_event moved { points[index].x, points[index].y, start + std::chrono::milliseconds { index * 8 } };
            moved.device = luil::pointer_device::pen;
            moved.pointer_id = 4;
            moved.in_contact = true;
            moved.pen = pen;
            static_cast<void>(deliver(controller.process(moved)));
        }
        luil::pointer_released_event released { points.back().x, points.back().y, luil::pointer_button::left, start + std::chrono::milliseconds { 200 } };
        released.device = luil::pointer_device::pen;
        released.pointer_id = 4;
        released.pen = pen;
        static_cast<void>(deliver(controller.process(released)));
    };

    require_page_heading(*build(), demo::page_ink);
    CHECK(text_of(u8"ink-count") == u8"획 0개");
    CHECK(text_of(u8"ink-tool") == u8"도구: 펜");
    CHECK(text_of(u8"ink-last") == u8"마지막 획: 없음");
    const auto tree { build() };
    const luil::ui_element* const canvas { tree->find({ luil::ui_element_kind::ink_canvas, u8"ink-canvas" }) };
    REQUIRE(canvas != nullptr);
    const luil::rect_f box { canvas->bounds() };
    const float y { box.y + 60.0f };
    stroke({ { box.x + 20.0f, y }, { box.x + 60.0f, y + 5.0f }, { box.x + 100.0f, y } }, false);
    CHECK(text_of(u8"ink-count") == u8"획 1개");
    CHECK(text_of(u8"ink-last") == u8"마지막 획: 펜, 압력 있음");
    // 지우개 끝이 가로지른 획만 사라진다.
    stroke({ { box.x + 60.0f, y - 40.0f }, { box.x + 60.0f, y + 40.0f } }, true);
    CHECK(text_of(u8"ink-count") == u8"획 0개");
    CHECK(text_of(u8"ink-last") == u8"지운 획 1");

    CHECK(press(u8"ink-sample") > 2);
    CHECK(press(u8"ink-sample") > 2);
    CHECK(text_of(u8"ink-count") == u8"획 2개");
    CHECK(press(u8"ink-clear") == 1);
    CHECK(text_of(u8"ink-count") == u8"획 0개");
    CHECK(press(u8"ink-tool-toggle") == 1);
    CHECK(text_of(u8"ink-tool") == u8"도구: 지우개");
}

TEST_CASE("Every demo page arranges and draws with each color scheme and shape set", "[demo][theme][theme-switcher]")
{
    demo::theme_page theme {};
    demo::gallery_page gallery {};
    demo::inspector_page inspector {};
    demo::lists_page lists {};
    demo::tabs_page tab_page {};
    demo::popups_page popups {};
    demo::rich_text_page rich_text {};
    demo::toasts_page toasts {};
    demo::zoom_page zoom {};
    demo::workbench_page workbench {};
    demo::groups_page groups {};
    demo::images_page images {};
    demo::ink_page ink {};

    const auto draw_all {
        [&] {
            const std::shared_ptr<const luil::ui_style> style { theme.style() };
            tab_page.set_app_style(style);
            inspector.set_style(style);
            gallery.set_app_style(style);
            groups.set_app_style(style);
            images.set_app_style(style);
            ink.set_app_style(style);
            std::vector<std::unique_ptr<luil::ui_element>> pages {};
            pages.push_back(theme.build(900.0f, 700.0f, 1.0f));
            pages.push_back(gallery.build_overview(900.0f));
            pages.push_back(gallery.build_controls());
            pages.push_back(inspector.build(900.0f, 700.0f, 1.0f));
            pages.push_back(lists.build(900.0f, 700.0f, 1.0f));
            pages.push_back(tab_page.build(900.0f, 700.0f, 1.0f));
            pages.push_back(popups.build(900.0f, 700.0f, 1.0f));
            pages.push_back(rich_text.build(900.0f, 700.0f, 1.0f));
            pages.push_back(toasts.build(900.0f, 700.0f, 1.0f));
            pages.push_back(zoom.build(900.0f, 700.0f, 1.0f));
            pages.push_back(workbench.build(900.0f, 700.0f, 1.0f));
            pages.push_back(groups.build(900.0f, 700.0f, 1.0f));
            pages.push_back(images.build(900.0f, 700.0f, 1.0f));
            pages.push_back(ink.build(900.0f, 700.0f, 1.0f));
            const luil::ui_color_palette palette { luil::color_palette_for(*style, luil::color_theme::dark, luil::accent_for(*style, theme.appearance().accent_id)) };
            for (std::size_t index = 0; index < pages.size(); ++index)
            {
                INFO("page " << index);
                luil::ui_frame frame {};
                frame.tree = std::make_shared<const luil::ui_tree>(styled(std::move(pages[index]), style));
                frame.appearance = theme.appearance();
                luil::render_options options {};
                options.width = 900;
                options.height = 700;
                options.theme = luil::color_theme::dark;
                const luil::ui_image image { luil::render_frame(frame, options) };
                REQUIRE(image.valid());
                // 페이지 가장자리의 빈 자리는 고른 색 테마의 창 바탕이다.
                REQUIRE((pixel_of(image, 2, 2) & 0x00FFFFFFU) == (palette.window_background & 0x00FFFFFFU));
            }
        }
    };

    for (const luil::style_preset_info& scheme : luil::color_schemes())
    {
        INFO("color scheme " << std::string(reinterpret_cast<const char*>(scheme.id.c_str())));
        send(theme, demo::color_scheme_intent { scheme.id });
        draw_all();
    }
    send(theme, demo::color_scheme_intent { u8"default" });
    for (const luil::style_preset_info& shape : luil::shape_styles())
    {
        INFO("shape style " << std::string(reinterpret_cast<const char*>(shape.id.c_str())));
        send(theme, demo::shape_style_intent { shape.id });
        draw_all();
    }
}

TEST_CASE("The desktop demo pages give every control the height of a large control style", "[demo][layout]")
{
    for (const std::shared_ptr<const luil::ui_style>& style : demo_tests::raised_control_styles())
    {
        const auto require_fits = [&style](const std::u8string_view name, std::unique_ptr<luil::ui_element> page) {
            const std::string page_name { name.begin(), name.end() };
            CAPTURE(page_name, style->metrics.controls.control_height);
            CHECK(demo_tests::short_controls(std::move(page), style) == std::vector<std::string> {});
        };

        demo::gallery_page gallery {};
        gallery.set_app_style(style);
        require_fits(u8"overview", gallery.build_overview(1200.0f));
        require_fits(u8"controls", gallery.build_controls());
        demo::toasts_page toasts {};
        toasts.set_app_style(style);
        require_fits(u8"toasts", toasts.build(1200.0f, 900.0f, 1.0f));
        demo::popups_page popups {};
        popups.set_app_style(style);
        require_fits(u8"popups", popups.build(1200.0f, 900.0f, 1.0f));
        demo::rich_text_page rich_text {};
        rich_text.set_app_style(style);
        require_fits(u8"rich text", rich_text.build(1200.0f, 900.0f, 1.0f));
        demo::tabs_page tabs {};
        tabs.set_app_style(style);
        require_fits(u8"tabs", tabs.build(1200.0f, 900.0f, 1.0f));
        demo::zoom_page zoom {};
        zoom.set_app_style(style);
        require_fits(u8"zoom", zoom.build(1200.0f, 900.0f, 1.0f));
        demo::inspector_page inspector {};
        inspector.set_style(style);
        require_fits(u8"inspector", inspector.build(1200.0f, 900.0f, 1.0f));
        demo::lists_page lists {};
        lists.set_app_style(style);
        require_fits(u8"lists", lists.build(1200.0f, 900.0f, 1.0f));
        demo::workbench_page workbench {};
        workbench.set_app_style(style);
        require_fits(u8"workbench", workbench.build(1200.0f, 900.0f, 1.0f));
        demo::groups_page groups {};
        groups.set_app_style(style);
        require_fits(u8"groups", groups.build(1200.0f, 900.0f, 1.0f));
        demo::images_page images {};
        images.set_app_style(style);
        require_fits(u8"images", images.build(1200.0f, 900.0f, 1.0f));
        demo::ink_page ink {};
        ink.set_app_style(style);
        require_fits(u8"ink", ink.build(1200.0f, 900.0f, 1.0f));
    }
}

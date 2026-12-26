#include "macos/accessibility_mapping.h"

#include "luil/ui/accessibility.h"
#include "luil/ui/menu_bar_element.h"
#include "luil/ui/menu_element.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_tree.h"
#include "luil/ui/virtual_list_element.h"
#include "text_languages_guard.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// VoiceOver 다리의 AppKit을 모르는 층이다 — 역할 표, 값·상태·실행의 번역, 좌표, UTF-16 offset, 발행본 대조의 알림이다.
namespace {
    using luil::access_command;
    using luil::access_info;
    using luil::access_role;
    using luil::macos::ax_action;
    using luil::macos::ax_notification;
    using luil::macos::ax_notification_kind;
    using luil::macos::ax_priority;
    using luil::macos::ax_value_kind;

    constexpr luil::ui_element_kind kind_item { luil::application_element_kind(0) };

    [[nodiscard]] luil::ui_element_id item(const std::u8string_view owner)
    {
        return { kind_item, std::u8string { owner } };
    }

    [[nodiscard]] access_info info_of(const access_role role, std::u8string name = {})
    {
        access_info info {};
        info.role = role;
        info.name = std::move(name);
        return info;
    }

    // 정해진 정보를 답하는 최소 element다. 자식을 품고 자기 slot을 그대로 준다.
    class probe_element final : public luil::ui_element
    {
    public:
        probe_element(luil::ui_element_id id, access_info info)
            : ui_element { std::move(id) }
            , info_ { std::move(info) }
        {
        }

        void add(std::unique_ptr<ui_element> child)
        {
            add_child(std::move(child));
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
            for (const std::unique_ptr<ui_element>& child : children())
                child->arrange(context);
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }

        [[nodiscard]] access_info accessibility() const override
        {
            return info_;
        }

    private:
        access_info info_ {};
    };

    [[nodiscard]] luil::access_snapshot_entry entry(const std::u8string_view id, const std::u8string_view parent, access_info info)
    {
        return { item(id), parent.empty() ? luil::ui_element_id {} : item(parent), std::move(info) };
    }
}

TEST_CASE("macOS accessibility maps every role to an AX role")
{
    for (int role { static_cast<int>(access_role::none) }; role <= static_cast<int>(access_role::heading); ++role)
    {
        const luil::macos::ax_role_names names { luil::macos::ax_role_of(info_of(static_cast<access_role>(role))) };
        CAPTURE(role);
        REQUIRE(names.role.starts_with("AX"));
        REQUIRE((names.subrole.empty() || names.subrole.starts_with("AX")));
    }
    // 구조는 묶음으로 물러선다 (접근 tree에는 서지 않는다).
    REQUIRE(luil::macos::ax_role_of(info_of(access_role::none)).role == "AXGroup");
}

TEST_CASE("macOS accessibility roles follow AppKit controls")
{
    using names = luil::macos::ax_role_names;
    REQUIRE(luil::macos::ax_role_of(info_of(access_role::button)) == names { "AXButton" });
    REQUIRE(luil::macos::ax_role_of(info_of(access_role::toggle_switch)) == names { "AXCheckBox", "AXSwitch" });
    REQUIRE(luil::macos::ax_role_of(info_of(access_role::tab)) == names { "AXRadioButton", "AXTabButton" });
    REQUIRE(luil::macos::ax_role_of(info_of(access_role::tab_list)) == names { "AXTabGroup" });
    REQUIRE(luil::macos::ax_role_of(info_of(access_role::radio_group)) == names { "AXRadioGroup" });
    REQUIRE(luil::macos::ax_role_of(info_of(access_role::tree_item)) == names { "AXRow", "AXOutlineRow" });
    REQUIRE(luil::macos::ax_role_of(info_of(access_role::data_item)) == names { "AXRow", "AXTableRow" });
    // 목록은 한 열짜리 표이고 항목은 그 행이다 (NSTableView 사이드바와 같다).
    REQUIRE(luil::macos::ax_role_of(info_of(access_role::list)) == names { "AXTable" });
    REQUIRE(luil::macos::ax_role_of(info_of(access_role::list_item)) == names { "AXRow", "AXTableRow" });
    REQUIRE(luil::macos::ax_row_role(access_role::list_item));
    REQUIRE(luil::macos::ax_row_container_role(access_role::list));
    REQUIRE(luil::macos::ax_role_of(info_of(access_role::progress)) == names { "AXProgressIndicator" });
    REQUIRE(luil::macos::ax_role_of(info_of(access_role::dialog)) == names { "AXGroup", "AXApplicationDialog" });

    SECTION("a button that stays pressed is a toggle")
    {
        access_info toggle { info_of(access_role::button) };
        toggle.checked = false;
        REQUIRE(luil::macos::ax_role_of(toggle) == names { "AXCheckBox", "AXToggle" });
        // 메뉴 항목은 체크가 있어도 메뉴 항목이다.
        access_info entry_info { info_of(access_role::menu_item) };
        entry_info.checked = true;
        REQUIRE(luil::macos::ax_role_of(entry_info) == names { "AXMenuItem" });
    }

    SECTION("text fields split by secrecy and line count")
    {
        access_info edit { info_of(access_role::edit) };
        REQUIRE(luil::macos::ax_role_of(edit, { .text_input = true }) == names { "AXTextField" });
        REQUIRE(luil::macos::ax_role_of(edit, { .text_input = true, .multiline = true }) == names { "AXTextArea" });
        edit.secret = true;
        REQUIRE(luil::macos::ax_role_of(edit, { .text_input = true }) == names { "AXTextField", "AXSecureTextField" });
    }

    SECTION("a combo box that takes text is a combo box, otherwise a pop-up button")
    {
        REQUIRE(luil::macos::ax_role_of(info_of(access_role::combo_box), { .text_input = true }).role == "AXComboBox");
        REQUIRE(luil::macos::ax_role_of(info_of(access_role::combo_box)).role == "AXPopUpButton");
    }

    SECTION("menu items inside a menu bar are menu bar items")
    {
        REQUIRE(luil::macos::ax_role_of(info_of(access_role::menu_item), { .parent = access_role::menu_bar }).role == "AXMenuBarItem");
        REQUIRE(luil::macos::ax_role_of(info_of(access_role::menu_item), { .parent = access_role::menu }).role == "AXMenuItem");
    }

    SECTION("a scrolling pane is a scroll area")
    {
        access_info pane { info_of(access_role::pane) };
        REQUIRE(luil::macos::ax_role_of(pane).role == "AXGroup");
        pane.scroll = luil::access_scroll_state { -1.0f, 40.0f, 100.0f, 25.0f };
        REQUIRE(luil::macos::ax_role_of(pane).role == "AXScrollArea");
    }
}

TEST_CASE("macOS accessibility values follow the AppKit conventions")
{
    SECTION("check boxes read 0, 1, or 2 for mixed")
    {
        access_info check { info_of(access_role::check_box, u8"Bold") };
        check.checked = false;
        REQUIRE(luil::macos::ax_value_of(check).number == 0.0);
        check.checked = true;
        REQUIRE(luil::macos::ax_value_of(check).number == 1.0);
        check.mixed = true;
        REQUIRE(luil::macos::ax_value_of(check) == luil::macos::ax_value { ax_value_kind::number, 2.0 });
        REQUIRE(luil::macos::ax_label_of(check) == u8"Bold");
    }

    SECTION("toggle buttons and check menu items read on, off, and mixed")
    {
        for (const access_role role : { access_role::button, access_role::menu_item })
        {
            CAPTURE(static_cast<int>(role));
            access_info toggle { info_of(role, u8"Bold") };
            // 상태가 없는 단추와 항목은 값이 없다.
            REQUIRE(luil::macos::ax_value_of(toggle).kind == ax_value_kind::none);
            toggle.checked = false;
            REQUIRE(luil::macos::ax_value_of(toggle) == luil::macos::ax_value { ax_value_kind::number, 0.0 });
            toggle.checked = true;
            REQUIRE(luil::macos::ax_value_of(toggle) == luil::macos::ax_value { ax_value_kind::number, 1.0 });
            toggle.mixed = true;
            REQUIRE(luil::macos::ax_value_of(toggle) == luil::macos::ax_value { ax_value_kind::number, 2.0 });
            REQUIRE(luil::macos::ax_label_of(toggle) == u8"Bold");
        }
    }

    SECTION("radio menu items read their selection")
    {
        access_info radio { info_of(access_role::menu_item, u8"By name") };
        radio.selected = false;
        REQUIRE(luil::macos::ax_value_of(radio) == luil::macos::ax_value { ax_value_kind::number, 0.0 });
        radio.selected = true;
        REQUIRE(luil::macos::ax_value_of(radio) == luil::macos::ax_value { ax_value_kind::number, 1.0 });
    }

    SECTION("radio items and tabs read their selection")
    {
        access_info radio { info_of(access_role::radio_button) };
        radio.selected = true;
        REQUIRE(luil::macos::ax_value_of(radio).number == 1.0);
        access_info tab { info_of(access_role::tab) };
        tab.selected = false;
        REQUIRE(luil::macos::ax_value_of(tab) == luil::macos::ax_value { ax_value_kind::number, 0.0 });
    }

    SECTION("ranges read the current value")
    {
        access_info slider { info_of(access_role::slider, u8"Volume") };
        slider.range = luil::access_range { 0.0f, 10.0f, 2.5f };
        REQUIRE(luil::macos::ax_value_of(slider) == luil::macos::ax_value { ax_value_kind::number, 2.5 });
    }

    SECTION("static text reads its name as the value, not the label")
    {
        const access_info text { info_of(access_role::static_text, u8"Saved") };
        REQUIRE(luil::macos::ax_value_of(text) == luil::macos::ax_value { ax_value_kind::text, 0.0, u8"Saved" });
        REQUIRE(luil::macos::ax_label_of(text).empty());
        // 목록 항목은 행이라 이름이 label이다.
        const access_info row { info_of(access_role::list_item, u8"Inbox") };
        REQUIRE(luil::macos::ax_label_of(row) == u8"Inbox");
        REQUIRE(luil::macos::ax_value_of(row).kind == ax_value_kind::none);
    }

    SECTION("a heading reads its level as the value and its text as the label")
    {
        access_info heading { info_of(access_role::heading, u8"Setup") };
        heading.heading_level = 2;
        REQUIRE(luil::macos::ax_role_of(heading) == luil::macos::ax_role_names { "AXHeading" });
        REQUIRE(luil::macos::ax_value_of(heading) == luil::macos::ax_value { ax_value_kind::number, 2.0 });
        REQUIRE(luil::macos::ax_label_of(heading) == u8"Setup");
        // 누를 것이 없는 글이다.
        REQUIRE(luil::macos::ax_action_request(heading, luil::macos::ax_action::press).has_value() == false);
    }

    SECTION("an empty text field still has a text value")
    {
        REQUIRE(luil::macos::ax_value_of(info_of(access_role::edit, u8"Search")).kind == ax_value_kind::text);
        REQUIRE(luil::macos::ax_value_of(info_of(access_role::button, u8"OK")).kind == ax_value_kind::none);
    }

    SECTION("help reads the error first")
    {
        access_info field { info_of(access_role::edit) };
        field.help = u8"Enter a port";
        REQUIRE(luil::macos::ax_help_of(field) == u8"Enter a port");
        field.error = u8"Out of range";
        REQUIRE(luil::macos::ax_help_of(field) == u8"Out of range");
    }
}

TEST_CASE("A movable item offers its move actions only where it can go", "[macos][access][reorder]")
{
    access_info row { info_of(access_role::list_item) };
    REQUIRE(luil::macos::ax_move_request(row, true).has_value() == false);
    row.move = luil::access_move { .previous = false, .next = true };
    REQUIRE(luil::macos::ax_move_request(row, false).has_value() == false);
    REQUIRE(luil::macos::ax_move_request(row, true)->command == access_command::move_next);
    row.move = luil::access_move { .previous = true, .next = false };
    REQUIRE(luil::macos::ax_move_request(row, false)->command == access_command::move_previous);
    row.enabled = false;
    REQUIRE(luil::macos::ax_move_request(row, false).has_value() == false);
}

TEST_CASE("A move action is named after the way the item goes", "[macos][access][reorder]")
{
    const luil_test::text_languages_guard guard {};
    const luil::access_move row { .horizontal = false, .previous = true, .next = true };
    const luil::access_move tab { .horizontal = true, .previous = true, .next = true };

    SECTION("in Korean")
    {
        guard.use(u8"ko");
        CHECK(luil::macos::ax_move_name(row, false) == u8"위로 옮기기");
        CHECK(luil::macos::ax_move_name(row, true) == u8"아래로 옮기기");
        CHECK(luil::macos::ax_move_name(tab, false) == u8"왼쪽으로 옮기기");
        CHECK(luil::macos::ax_move_name(tab, true) == u8"오른쪽으로 옮기기");
    }

    SECTION("in English")
    {
        guard.use(u8"en");
        CHECK(luil::macos::ax_move_name(row, false) == u8"Move up");
        CHECK(luil::macos::ax_move_name(row, true) == u8"Move down");
        CHECK(luil::macos::ax_move_name(tab, false) == u8"Move left");
        CHECK(luil::macos::ax_move_name(tab, true) == u8"Move right");
    }
}

TEST_CASE("a heading that the system does not describe is described in the library strings")
{
    const luil_test::text_languages_guard guard {};
    guard.use(u8"ko");
    CHECK(luil::macos::ax_role_description("AXHeading", u8"") == u8"제목");
    CHECK(luil::macos::ax_role_description("AXHeading", u8"AXHeading") == u8"제목");
    guard.use(u8"en");
    CHECK(luil::macos::ax_role_description("AXHeading", u8"AXHeading") == u8"heading");
    // 시스템이 아는 설명은 그대로 쓴다.
    CHECK(luil::macos::ax_role_description("AXHeading", u8"머리말") == u8"머리말");
    // 제목이 아닌 역할은 시스템의 답을 바꾸지 않는다.
    CHECK(luil::macos::ax_role_description("AXButton", u8"button") == u8"button");
    CHECK(luil::macos::ax_role_description("AXButton", u8"").empty());
}

TEST_CASE("macOS accessibility actions become the same commands as UI Automation")
{
    SECTION("press follows the state the element carries")
    {
        access_info check { info_of(access_role::check_box) };
        check.checked = false;
        REQUIRE(luil::macos::ax_action_request(check, ax_action::press)->command == access_command::toggle);

        access_info row { info_of(access_role::list_item) };
        row.selected = false;
        const std::optional<luil::access_request> select { luil::macos::ax_action_request(row, ax_action::press, true) };
        REQUIRE(select->command == access_command::select);
        REQUIRE(select->multiple_selection);

        access_info combo { info_of(access_role::combo_box) };
        combo.expanded = true;
        REQUIRE(luil::macos::ax_action_request(combo, ax_action::press)->command == access_command::collapse);
        combo.expanded = false;
        REQUIRE(luil::macos::ax_action_request(combo, ax_action::press)->command == access_command::expand);

        REQUIRE(luil::macos::ax_action_request(info_of(access_role::button), ax_action::press)->command == access_command::invoke);
        REQUIRE(luil::macos::ax_action_request(info_of(access_role::header_item), ax_action::press)->command == access_command::invoke);
        // 텍스트 칸은 hit를 흡수하려고 빈 클릭을 들고 있어도 누르는 자리가 아니다.
        REQUIRE_FALSE(luil::macos::ax_action_request(info_of(access_role::edit), ax_action::press).has_value());
        REQUIRE_FALSE(luil::macos::ax_action_request(info_of(access_role::static_text), ax_action::press).has_value());
    }

    SECTION("increment and decrement step within the range")
    {
        access_info slider { info_of(access_role::slider) };
        slider.range = luil::access_range { 0.0f, 100.0f, 50.0f };
        // 걸음을 알리지 않으면 범위의 20분의 1이다.
        REQUIRE(luil::macos::ax_action_request(slider, ax_action::increment)->value == 55.0f);
        REQUIRE(luil::macos::ax_action_request(slider, ax_action::decrement)->value == 45.0f);
        slider.range->step = 1.0f;
        REQUIRE(luil::macos::ax_action_request(slider, ax_action::increment)->value == 51.0f);
        slider.range->value = 100.0f;
        // 끝을 넘지 않는다.
        const std::optional<luil::access_request> top { luil::macos::ax_action_request(slider, ax_action::increment) };
        REQUIRE(top->command == access_command::set_value);
        REQUIRE(top->value == 100.0f);
        REQUIRE_FALSE(luil::macos::ax_action_request(info_of(access_role::button), ax_action::increment).has_value());
    }

    SECTION("show menu expands and cancel collapses")
    {
        access_info popup { info_of(access_role::combo_box) };
        popup.expanded = false;
        REQUIRE(luil::macos::ax_action_request(popup, ax_action::show_menu)->command == access_command::expand);
        REQUIRE_FALSE(luil::macos::ax_action_request(popup, ax_action::cancel).has_value());
        popup.expanded = true;
        REQUIRE(luil::macos::ax_action_request(popup, ax_action::cancel)->command == access_command::collapse);
        REQUIRE_FALSE(luil::macos::ax_action_request(info_of(access_role::button), ax_action::show_menu).has_value());
    }

    SECTION("confirm on a single-line field is the Enter key")
    {
        const access_info field { info_of(access_role::edit) };
        REQUIRE_FALSE(luil::macos::ax_action_request(field, ax_action::confirm).has_value());
        REQUIRE(luil::macos::ax_confirms_with_enter(field, { .text_input = true }));
        REQUIRE_FALSE(luil::macos::ax_confirms_with_enter(field, { .text_input = true, .multiline = true }));
        REQUIRE_FALSE(luil::macos::ax_confirms_with_enter(info_of(access_role::button), { .text_input = true }));
    }

    SECTION("setting a range value clamps to the bounds")
    {
        access_info slider { info_of(access_role::slider) };
        slider.range = luil::access_range { 0.0f, 10.0f, 2.0f };
        REQUIRE(luil::macos::ax_range_request(slider, 7.5)->value == 7.5f);
        REQUIRE(luil::macos::ax_range_request(slider, 12.0)->value == 10.0f);
        REQUIRE_FALSE(luil::macos::ax_range_request(info_of(access_role::button), 1.0).has_value());
    }

    SECTION("selection and disclosure writes")
    {
        access_info row { info_of(access_role::tree_item) };
        row.selected = true;
        row.expanded = false;
        REQUIRE(luil::macos::ax_disclosure_request(row, true)->command == access_command::expand);
        REQUIRE(luil::macos::ax_disclosure_request(row, false)->command == access_command::collapse);
        REQUIRE(luil::macos::ax_selection_request(row, false, true)->command == access_command::remove_from_selection);
        REQUIRE(luil::macos::ax_selection_request(row, true, true)->command == access_command::add_to_selection);
        REQUIRE(luil::macos::ax_selection_request(row, true, false)->command == access_command::select);
        // 단일 선택은 고른 것을 따로 풀 길이 없다.
        REQUIRE_FALSE(luil::macos::ax_selection_request(row, false, false).has_value());
        REQUIRE_FALSE(luil::macos::ax_disclosure_request(info_of(access_role::button), true).has_value());
    }
}

TEST_CASE("VoiceOver on iOS reads mixed and disclosure states as value text")
{
    const luil::macos::ax_state_words words { u8"mixed", u8"expanded", u8"collapsed" };

    SECTION("an element without those states keeps its value")
    {
        access_info combo { info_of(access_role::button) };
        REQUIRE(luil::macos::ax_spoken_value(u8"Seoul", combo, words) == u8"Seoul");
        REQUIRE(luil::macos::ax_spoken_value({}, combo, words).empty());
        // 켜짐과 꺼짐은 trait가 말한다. 일부만 덧붙인다.
        combo.checked = true;
        REQUIRE(luil::macos::ax_spoken_value({}, combo, words).empty());
        combo.checked = false;
        REQUIRE(luil::macos::ax_spoken_value({}, combo, words).empty());
    }

    SECTION("a mixed check is told apart from an unchecked one")
    {
        access_info check { info_of(access_role::check_box) };
        check.checked = false;
        check.mixed = true;
        REQUIRE(luil::macos::ax_spoken_value({}, check, words) == u8"mixed");
        // `checked`가 없는 요소의 `mixed`는 뜻이 없다.
        check.checked.reset();
        REQUIRE(luil::macos::ax_spoken_value({}, check, words).empty());
    }

    SECTION("the disclosure state follows the value")
    {
        access_info combo { info_of(access_role::combo_box) };
        combo.expanded = false;
        REQUIRE(luil::macos::ax_spoken_value(u8"Seoul", combo, words) == u8"Seoul, collapsed");
        combo.expanded = true;
        REQUIRE(luil::macos::ax_spoken_value({}, combo, words) == u8"expanded");
    }

    SECTION("rows offer the opposite disclosure as a separate action")
    {
        for (const access_role role : { access_role::list_item, access_role::tree_item, access_role::data_item })
        {
            CAPTURE(static_cast<int>(role));
            access_info row { info_of(role) };
            REQUIRE_FALSE(luil::macos::ax_row_disclosure(row).has_value());
            row.selected = true;
            row.expanded = false;
            REQUIRE(luil::macos::ax_row_disclosure(row) == true);
            row.expanded = true;
            REQUIRE(luil::macos::ax_row_disclosure(row) == false);
            row.enabled = false;
            REQUIRE_FALSE(luil::macos::ax_row_disclosure(row).has_value());
        }
        // 행이 아닌 것의 펼침은 누름이 맡는다.
        access_info combo { info_of(access_role::combo_box) };
        combo.expanded = false;
        REQUIRE_FALSE(luil::macos::ax_row_disclosure(combo).has_value());
    }
}

TEST_CASE("macOS accessibility places tree rectangles in view points")
{
    SECTION("the main tree divides physical pixels by the backing scale")
    {
        const luil::macos::ax_placement main { 0.0f, 0.0f, std::nullopt, 2.0f };
        REQUIRE(luil::macos::ax_view_rect({ 20.0f, 40.0f, 100.0f, 50.0f }, main) == luil::rect_f { 10.0f, 20.0f, 50.0f, 25.0f });
        REQUIRE(luil::macos::ax_tree_point({ 10.0f, 20.0f }, main) == luil::point_f { 20.0f, 40.0f });
    }

    SECTION("a popup sits at its panel and is clipped by it")
    {
        // 판은 (100, 200)에서 300×400이고 안을 50 흘렸다.
        const luil::macos::ax_placement popup { luil::macos::ax_overlay_placement({ 100.0f, 200.0f, 300.0f, 400.0f }, 50.0f, 2.0f) };
        REQUIRE(popup.origin_y == 150.0f);
        REQUIRE(luil::macos::ax_view_rect({ 0.0f, 60.0f, 20.0f, 10.0f }, popup) == luil::rect_f { 50.0f, 105.0f, 10.0f, 5.0f });
        // 판 위로 흘러 나간 몫은 잘린다.
        REQUIRE(luil::macos::ax_view_rect({ 0.0f, 40.0f, 20.0f, 20.0f }, popup) == luil::rect_f { 50.0f, 100.0f, 10.0f, 5.0f });
        // 판 밖으로 다 흘러 나간 행은 자리가 없다.
        REQUIRE_FALSE(luil::macos::ax_view_rect({ 0.0f, 0.0f, 20.0f, 20.0f }, popup).has_value());
        // view 점이 판 안이면 popup tree 점으로, 밖이면 아무것도 아니다.
        REQUIRE(luil::macos::ax_tree_point({ 60.0f, 110.0f }, popup) == luil::point_f { 20.0f, 70.0f });
        REQUIRE_FALSE(luil::macos::ax_tree_point({ 10.0f, 10.0f }, popup).has_value());
    }
}

TEST_CASE("macOS accessibility converts UTF-8 offsets to UTF-16 indices")
{
    // a(1 byte) 한(3 byte) 😀(4 byte, surrogate 짝) b(1 byte)
    const std::u8string text { u8"a한\U0001F600b" };
    REQUIRE(luil::macos::ax_utf16_length(text) == 5u);
    REQUIRE(luil::macos::ax_utf16_offset(text, 0u) == 0u);
    REQUIRE(luil::macos::ax_utf16_offset(text, 1u) == 1u);
    REQUIRE(luil::macos::ax_utf16_offset(text, 4u) == 2u);
    REQUIRE(luil::macos::ax_utf16_offset(text, 8u) == 4u);
    REQUIRE(luil::macos::ax_utf16_offset(text, 9u) == 5u);
    // 문자 가운데는 그 문자의 앞이다.
    REQUIRE(luil::macos::ax_utf16_offset(text, 2u) == 1u);
    REQUIRE(luil::macos::ax_utf16_offset(text, 100u) == 5u);

    REQUIRE(luil::macos::ax_utf8_offset(text, 0u) == 0u);
    REQUIRE(luil::macos::ax_utf8_offset(text, 2u) == 4u);
    REQUIRE(luil::macos::ax_utf8_offset(text, 4u) == 8u);
    // surrogate 짝 사이는 그 문자의 앞이다.
    REQUIRE(luil::macos::ax_utf8_offset(text, 3u) == 4u);
    REQUIRE(luil::macos::ax_utf8_offset(text, 100u) == 9u);

    const std::vector<std::size_t> starts { 0u, 6u, 12u };
    REQUIRE(luil::macos::ax_line_of({}, 40u) == 0u);
    REQUIRE(luil::macos::ax_line_of(starts, 0u) == 0u);
    REQUIRE(luil::macos::ax_line_of(starts, 5u) == 0u);
    REQUIRE(luil::macos::ax_line_of(starts, 6u) == 1u);
    REQUIRE(luil::macos::ax_line_of(starts, 30u) == 2u);
}

TEST_CASE("macOS accessibility announces the logical focus of the tree")
{
    auto root { std::make_unique<probe_element>(item(u8"root"), info_of(access_role::group)) };
    root->add(std::make_unique<probe_element>(item(u8"ok"), info_of(access_role::button, u8"OK")));
    const luil::ui_tree tree { luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 100.0f, 40.0f }, 1.0f) };

    luil::interaction_snapshot interaction {};
    REQUIRE(luil::macos::ax_focus_of(tree, interaction) == luil::ui_element_id {});
    interaction.focused = item(u8"ok");
    REQUIRE(luil::macos::ax_focus_of(tree, interaction) == item(u8"ok"));
    // 지금 tree에 없는 초점은 알릴 자리가 없다.
    interaction.focused = item(u8"gone");
    REQUIRE(luil::macos::ax_focus_of(tree, interaction) == luil::ui_element_id {});
}

TEST_CASE("macOS accessibility announces the open menu highlight and returns to the focus when it clears", "[menu]")
{
    const luil::ui_element_id field { item(u8"field") };
    const luil::ui_element_id opened { luil::ui_element_kind::menu_item, u8"open" };
    const luil::ui_element_id bar_item { luil::ui_element_kind::menu_bar_item, u8"file" };
    const auto make_tree = [](const bool keyboard_bar) {
        luil::menu_bar_config bar {};
        bar.owner = u8"main";
        bar.items = { { .key = u8"file", .label = u8"File" } };
        bar.state.current = u8"file";
        bar.state.keyboard = keyboard_bar;
        bar.set_state = [](const luil::menu_bar_state&) { return luil::input_action {}; };
        luil::menu_config menu {};
        menu.items = { { .key = u8"new", .label = u8"New" }, { .key = u8"open", .label = u8"Open" } };
        auto root { std::make_unique<probe_element>(item(u8"root"), info_of(access_role::group)) };
        root->add(std::make_unique<luil::menu_bar_element>(std::move(bar)));
        root->add(std::make_unique<luil::menu_element>(std::move(menu)));
        root->add(std::make_unique<probe_element>(item(u8"field"), info_of(access_role::edit, u8"Search")));
        return luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f);
    };
    const luil::ui_tree resting { make_tree(false) };
    const luil::ui_tree raised { make_tree(true) };

    luil::interaction_snapshot interaction {};
    interaction.focused = field;
    REQUIRE(luil::macos::ax_focus_of(resting, interaction) == field);
    REQUIRE(luil::macos::ax_focus_of(raised, interaction) == bar_item);
    interaction.menu_highlight = opened;
    REQUIRE(luil::macos::ax_focus_of(resting, interaction) == opened);
    REQUIRE(luil::macos::ax_focus_of(raised, interaction) == opened);
    // 이 tree에 없는 강조는 알릴 자리가 아니다.
    interaction.menu_highlight = { luil::ui_element_kind::menu_item, u8"gone" };
    REQUIRE(luil::macos::ax_focus_of(resting, interaction) == field);
    REQUIRE(luil::macos::ax_focus_of(raised, interaction) == bar_item);
    interaction.menu_highlight = {};
    REQUIRE(luil::macos::ax_focus_of(resting, interaction) == field);
    REQUIRE(luil::macos::ax_focus_of(raised, interaction) == bar_item);
}

TEST_CASE("The menu highlight outranks the focus of other surfaces of one VoiceOver bridge", "[menu]")
{
    using luil::macos::ax_focus_layer;
    using luil::macos::ax_focus_target;

    const auto field_tree = [](const std::u8string_view owner) {
        auto root { std::make_unique<probe_element>(item(u8"root"), info_of(access_role::group)) };
        root->add(std::make_unique<probe_element>(item(owner), info_of(access_role::edit, u8"Field")));
        return luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f);
    };
    luil::menu_config config {};
    config.items = { { .key = u8"new", .label = u8"New" }, { .key = u8"open", .label = u8"Open" } };
    const luil::ui_tree main { field_tree(u8"field") };
    const luil::ui_tree menu { luil::make_arranged_tree(std::make_unique<luil::menu_element>(std::move(config)), { 0.0f, 0.0f, 160.0f, 80.0f }, 1.0f) };
    const luil::ui_tree card { field_tree(u8"note") };
    const luil::ui_element_id opened { luil::ui_element_kind::menu_item, u8"open" };
    const std::array<ax_focus_layer, 3> layers { ax_focus_layer { u8"", &main }, ax_focus_layer { u8"menu", &menu }, ax_focus_layer { u8"card", &card } };

    luil::interaction_snapshot interaction {};
    REQUIRE(luil::macos::ax_focus_among(layers, interaction) == std::nullopt);
    interaction.focused = item(u8"field");
    REQUIRE(luil::macos::ax_focus_among(layers, interaction) == ax_focus_target { 0u, item(u8"field") });
    // 위에 뜬 popup에 초점이 있어도 메뉴의 강조가 먼저다.
    interaction.focused = item(u8"note");
    interaction.focused_surface = u8"card";
    REQUIRE(luil::macos::ax_focus_among(layers, interaction) == ax_focus_target { 2u, item(u8"note") });
    interaction.menu_highlight = opened;
    interaction.menu_surface = u8"menu";
    REQUIRE(luil::macos::ax_focus_among(layers, interaction) == ax_focus_target { 1u, opened });
    // 강조가 아직 서지 않은 겹이나 다른 겹의 같은 id는 답이 아니다.
    const std::array<ax_focus_layer, 3> waiting { ax_focus_layer { u8"", &menu }, ax_focus_layer { u8"menu", nullptr }, ax_focus_layer { u8"card", &card } };
    REQUIRE(luil::macos::ax_focus_among(waiting, interaction) == ax_focus_target { 2u, item(u8"note") });
}

TEST_CASE("A VoiceOver bridge announces its focus again after a menu highlight elsewhere", "[menu]")
{
    using luil::macos::ax_focus_layer;

    const luil::ui_tree tree { luil::make_arranged_tree(std::make_unique<probe_element>(item(u8"field"), info_of(access_role::edit, u8"Field")), { 0.0f, 0.0f, 100.0f, 40.0f }, 1.0f) };
    const std::array<ax_focus_layer, 1> window { ax_focus_layer { u8"", &tree } };
    // popup 판의 다리는 앵커 표면의 표식을 tree 없이 앞에 세운다.
    const std::array<ax_focus_layer, 2> panel { ax_focus_layer { u8"", nullptr }, ax_focus_layer { u8"menu", &tree } };

    luil::interaction_snapshot interaction {};
    REQUIRE_FALSE(luil::macos::ax_focus_lent(window, interaction));
    REQUIRE_FALSE(luil::macos::ax_focus_lent(panel, interaction));
    interaction.menu_highlight = { luil::ui_element_kind::menu_item, u8"open" };
    interaction.menu_surface = u8"menu";
    REQUIRE(luil::macos::ax_focus_lent(window, interaction));
    REQUIRE_FALSE(luil::macos::ax_focus_lent(panel, interaction));
    interaction.menu_surface.clear();
    REQUIRE_FALSE(luil::macos::ax_focus_lent(window, interaction));
    REQUIRE(luil::macos::ax_focus_lent(panel, interaction));

    std::u8string announced {};
    REQUIRE(luil::macos::ax_take_focus(announced, u8"field", false));
    REQUIRE_FALSE(luil::macos::ax_take_focus(announced, u8"field", false));
    // 강조가 다른 판에 있는 동안은 조용하고, 걷히면 같은 자리도 다시 알린다.
    REQUIRE_FALSE(luil::macos::ax_take_focus(announced, u8"field", true));
    REQUIRE_FALSE(luil::macos::ax_take_focus(announced, u8"field", true));
    REQUIRE(luil::macos::ax_take_focus(announced, u8"field", false));
    // 알릴 요소가 없어진 것은 알림이 아니다.
    REQUIRE_FALSE(luil::macos::ax_take_focus(announced, u8"", false));
    REQUIRE(luil::macos::ax_take_focus(announced, u8"field", false));
}

TEST_CASE("macOS accessibility reads the disclosure level of hierarchy rows")
{
    SECTION("rows of a model container use the model depth")
    {
        // src/ ⊃ ui/, main.cpp — docs/ — README.md. 행은 목록의 평평한 자식이라 감싼 계층 항목이 없다.
        const auto node = [](std::u8string key, const int depth) {
            luil::virtual_list_item row {};
            row.key = std::move(key);
            row.label = row.key;
            row.depth = depth;
            return row;
        };
        luil::virtual_list_config config {};
        config.owner = u8"files";
        config.row_height = 20.0f;
        config.role = access_role::tree;
        config.row_role = access_role::tree_item;
        config.items = { node(u8"src", 0), node(u8"src/ui", 1), node(u8"src/main.cpp", 1), node(u8"docs", 0), node(u8"README.md", 0) };
        const luil::ui_tree tree { luil::make_arranged_tree(std::make_unique<luil::virtual_list_element>(std::move(config)), { 0.0f, 0.0f, 200.0f, 200.0f }, 1.0f) };
        const auto level = [&tree](const std::u8string_view key) {
            const luil::ui_element_id row { luil::virtual_list_row_id(u8"files", key) };
            REQUIRE(tree.find(row) != nullptr);
            return luil::macos::ax_disclosure_level(tree, row);
        };
        REQUIRE(level(u8"src") == 0);
        REQUIRE(level(u8"src/ui") == 1);
        REQUIRE(level(u8"src/main.cpp") == 1);
        REQUIRE(level(u8"docs") == 0);
        REQUIRE(level(u8"README.md") == 0);
    }

    SECTION("nested items without a model count the wrapping items")
    {
        auto root { std::make_unique<probe_element>(item(u8"outline"), info_of(access_role::tree)) };
        auto branch { std::make_unique<probe_element>(item(u8"branch"), info_of(access_role::tree_item, u8"Branch")) };
        branch->add(std::make_unique<probe_element>(item(u8"leaf"), info_of(access_role::tree_item, u8"Leaf")));
        root->add(std::move(branch));
        const luil::ui_tree tree { luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, 100.0f, 40.0f }, 1.0f) };
        REQUIRE(luil::macos::ax_disclosure_level(tree, item(u8"branch")) == 0);
        REQUIRE(luil::macos::ax_disclosure_level(tree, item(u8"leaf")) == 1);
    }
}

TEST_CASE("macOS accessibility turns snapshot changes into notifications")
{
    SECTION("names and values")
    {
        luil::access_snapshot before { { entry(u8"title", {}, info_of(access_role::button, u8"Save")), entry(u8"status", {}, info_of(access_role::static_text, u8"Idle")) } };
        luil::access_snapshot after { before };
        after.entries[0].info.name = u8"Save all";
        after.entries[1].info.name = u8"Busy";
        const std::vector<ax_notification> notifications { luil::macos::ax_notifications(before, after) };
        // 글은 이름을 값으로 읽으므로 값 변화다.
        REQUIRE(notifications
            == std::vector<ax_notification> { { ax_notification_kind::title_changed, item(u8"title") }, { ax_notification_kind::value_changed, item(u8"status") } });
    }

    SECTION("a new single selection is announced once by its container")
    {
        access_info list { info_of(access_role::list) };
        access_info first { info_of(access_role::list_item, u8"A") };
        first.selected = true;
        access_info second { info_of(access_role::list_item, u8"B") };
        second.selected = false;
        const luil::access_snapshot before { { entry(u8"list", {}, list), entry(u8"a", u8"list", first), entry(u8"b", u8"list", second) } };
        luil::access_snapshot after { before };
        after.entries[1].info.selected = false;
        after.entries[2].info.selected = true;
        REQUIRE(luil::macos::ax_notifications(before, after) == std::vector<ax_notification> { { ax_notification_kind::selected_rows_changed, item(u8"list") } });
    }

    SECTION("tree rows announce expansion and the tree announces selected rows")
    {
        access_info row { info_of(access_role::tree_item, u8"src") };
        row.expanded = false;
        row.selected = false;
        const luil::access_snapshot before { { entry(u8"tree", {}, info_of(access_role::tree)), entry(u8"src", u8"tree", row) } };
        luil::access_snapshot after { before };
        after.entries[1].info.expanded = true;
        after.entries[1].info.selected = true;
        const std::vector<ax_notification> notifications { luil::macos::ax_notifications(before, after) };
        REQUIRE(notifications.size() == 2u);
        REQUIRE(std::ranges::find(notifications, ax_notification { ax_notification_kind::row_expanded, item(u8"src") }) != notifications.end());
        REQUIRE(std::ranges::find(notifications, ax_notification { ax_notification_kind::selected_rows_changed, item(u8"tree") }) != notifications.end());
    }

    SECTION("structure changes are layout changes of the parent")
    {
        const luil::access_snapshot before { { entry(u8"panel", {}, info_of(access_role::group)) } };
        luil::access_snapshot after { before };
        after.entries.push_back(entry(u8"child", u8"panel", info_of(access_role::button, u8"New")));
        after.entries.push_back(entry(u8"top", {}, info_of(access_role::button, u8"Top")));
        const std::vector<ax_notification> notifications { luil::macos::ax_notifications(before, after) };
        REQUIRE(std::ranges::find(notifications, ax_notification { ax_notification_kind::layout_changed, item(u8"panel") }) != notifications.end());
        // 빈 id는 표면 root(view)다.
        REQUIRE(std::ranges::find(notifications, ax_notification { ax_notification_kind::layout_changed, luil::ui_element_id {} }) != notifications.end());
    }

    SECTION("a new error is announced with high priority")
    {
        const luil::access_snapshot before { { entry(u8"port", {}, info_of(access_role::edit, u8"Port")) } };
        luil::access_snapshot after { before };
        after.entries[0].info.invalid = true;
        after.entries[0].info.error = u8"Out of range";
        const std::vector<ax_notification> notifications { luil::macos::ax_notifications(before, after) };
        REQUIRE(notifications == std::vector<ax_notification> { { ax_notification_kind::announcement, item(u8"port"), u8"Out of range", ax_priority::high } });
    }

    SECTION("a combo error is announced only by its input")
    {
        const luil::access_snapshot before { { entry(u8"author", {}, info_of(access_role::combo_box)), entry(u8"input", u8"author", info_of(access_role::edit)) } };
        auto after { before };
        for (auto& node : after.entries)
        {
            node.info.invalid = true;
            node.info.error = u8"Check author";
        }
        after.entries.front().info.mirrors_error = true;
        const auto notices { luil::macos::ax_notifications(before, after) };
        REQUIRE(notices == std::vector<ax_notification> { { ax_notification_kind::announcement, item(u8"input"), u8"Check author", ax_priority::high } });
    }

    SECTION("a live region reads its text")
    {
        access_info region { info_of(access_role::status_bar) };
        region.live = luil::access_live::polite;
        const luil::access_snapshot before { { entry(u8"bar", {}, region), entry(u8"count", u8"bar", info_of(access_role::static_text, u8"3 items")) } };
        luil::access_snapshot after { before };
        after.entries[1].info.name = u8"4 items";
        const std::vector<ax_notification> notifications { luil::macos::ax_notifications(before, after) };
        REQUIRE(std::ranges::find(notifications, ax_notification { ax_notification_kind::announcement, item(u8"bar"), u8"4 items", ax_priority::medium }) != notifications.end());
        REQUIRE(luil::macos::ax_live_text(after, item(u8"bar")) == u8"4 items");
    }

    SECTION("a live region does not repeat a link its paragraph already reads")
    {
        access_info region { info_of(access_role::group) };
        region.live = luil::access_live::polite;
        access_info link { info_of(access_role::link, u8"docs") };
        link.value = u8"app:docs";
        link.mirrors_text = true;
        const luil::access_snapshot snapshot {
            {
                entry(u8"region", {}, region),
                entry(u8"paragraph", u8"region", info_of(access_role::static_text, u8"see docs")),
                entry(u8"link", u8"region", link),
                entry(u8"next", u8"region", info_of(access_role::static_text, u8"done")),
            }
        };
        REQUIRE(luil::macos::ax_live_text(snapshot, item(u8"region")) == u8"see docs done");
        // 읽힐 요소 자신이면 그 글이 읽을 것의 전부다.
        REQUIRE(luil::macos::ax_live_text(snapshot, item(u8"link")) == u8"docs app:docs");
    }

    SECTION("no change, no notification")
    {
        const luil::access_snapshot same { { entry(u8"ok", {}, info_of(access_role::button, u8"OK")) } };
        REQUIRE(luil::macos::ax_notifications(same, same).empty());
    }
}

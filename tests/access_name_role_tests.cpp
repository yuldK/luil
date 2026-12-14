#include "luil/ui/accessibility.h"
#include "luil/ui/check_element.h"
#include "luil/ui/dialog_elements.h"
#include "luil/ui/dropdown_element.h"
#include "luil/ui/info_bar_element.h"
#include "luil/ui/sidebar_element.h"
#include "luil/ui/stack_element.h"
#include "luil/ui/ui_element.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>
#include <utility>
#include <vector>

// 보이는 글보다 앞서는 접근 이름(`set_access_name`·`close_access_name`)과 구조 요소의 역할(`set_access_role`)이다.
namespace {
    constexpr luil::ui_element_kind kind_button { luil::application_element_kind(0) };
    constexpr luil::ui_element_kind kind_area { luil::application_element_kind(1) };

    [[nodiscard]] luil::ui_action nothing()
    {
        return [](const luil::ui_action_context&) -> std::vector<luil::input_action> { return {}; };
    }

    [[nodiscard]] std::unique_ptr<luil::text_button_element> text_button(const std::u8string& owner, const std::u8string& text)
    {
        auto button { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_button, owner }, luil::text_button_config { .text = text }) };
        button->set_action(luil::ui_trigger::left_click, nothing());
        return button;
    }

    [[nodiscard]] const luil::ui_element* child_of_kind(const luil::ui_element& parent, const luil::ui_element_kind kind)
    {
        for (const std::unique_ptr<luil::ui_element>& child : parent.children())
            if (child->id().kind == kind)
                return child.get();
        return nullptr;
    }
} // namespace

TEST_CASE("An access name given by the app wins over the visible text of text buttons and checks", "[ui][access][access-name]")
{
    auto plain { text_button(u8"close", u8"닫기") };
    REQUIRE(plain->accessibility().name == u8"닫기");
    plain->set_access_name(u8"패널 닫기");
    REQUIRE(plain->accessibility().name == u8"패널 닫기");
    REQUIRE(plain->accessibility().role == luil::access_role::button);

    // 고른 값을 싣는 글자 단추(라디오 항목)와 링크도 같다.
    auto choice { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_button, u8"mode" }, luil::text_button_config { .text = u8"목록", .selected = true }) };
    choice->set_access_name(u8"목록으로 보기");
    REQUIRE(choice->accessibility().role == luil::access_role::radio_button);
    REQUIRE(choice->accessibility().name == u8"목록으로 보기");

    // 물러서는 이름(tooltip·글자 탐색 글)은 보이는 글보다 앞서지 않는다.
    auto hinted { text_button(u8"open", u8"열기") };
    hinted->set_tooltip(u8"파일 열기 (Ctrl+O)");
    hinted->set_search_label(u8"open");
    REQUIRE(hinted->accessibility().name == u8"열기");
    REQUIRE(luil::access_info_of(*hinted).help == u8"파일 열기 (Ctrl+O)");

    luil::check_element check { { .owner = u8"file-3", .label = u8"체크" } };
    REQUIRE(check.accessibility().name == u8"체크");
    check.set_access_name(u8"파일 3 선택");
    REQUIRE(check.accessibility().name == u8"파일 3 선택");
    REQUIRE(check.accessibility().role == luil::access_role::check_box);
    REQUIRE(check.accessibility().checked == false);
}

TEST_CASE("A dropdown with an access name keeps its placeholder as help, not as its name", "[ui][access][access-name]")
{
    luil::dropdown_element dropdown { { .owner = u8"format", .text = u8"ZIP", .placeholder = u8"형식을 고르세요" } };
    REQUIRE(dropdown.accessibility().name == u8"형식을 고르세요");
    REQUIRE(luil::access_info_of(dropdown).help.empty());

    dropdown.set_access_name(u8"출력 형식");
    REQUIRE(dropdown.accessibility().name == u8"출력 형식");
    REQUIRE(dropdown.accessibility().value == u8"ZIP");
    REQUIRE(luil::access_info_of(dropdown).help == u8"형식을 고르세요");

    // tooltip이 있으면 그것이 도움말이다.
    dropdown.set_tooltip(u8"내보낼 파일의 형식");
    REQUIRE(luil::access_info_of(dropdown).help == u8"내보낼 파일의 형식");
}

TEST_CASE("Composite close buttons take an access name apart from their tooltip", "[ui][access][access-name]")
{
    luil::dialog_caption_config caption_config { .owner = u8"settings", .title = u8"설정", .close = nothing(), .close_tooltip = u8"닫기 (Esc)" };
    const luil::dialog_caption_element unnamed { caption_config };
    const luil::ui_element* close { child_of_kind(unnamed, luil::ui_element_kind::dialog_caption_close) };
    REQUIRE(close != nullptr);
    REQUIRE(close->accessibility().name == u8"닫기 (Esc)");

    caption_config.close_access_name = u8"설정 닫기";
    const luil::dialog_caption_element named { caption_config };
    close = child_of_kind(named, luil::ui_element_kind::dialog_caption_close);
    REQUIRE(close->accessibility().name == u8"설정 닫기");
    REQUIRE(close->tooltip() == u8"닫기 (Esc)");

    luil::info_bar_config bar_config { .owner = u8"sync", .title = u8"동기화", .close = nothing(), .close_tooltip = u8"닫기 (Esc)" };
    const luil::info_bar_element plain_bar { bar_config };
    REQUIRE(child_of_kind(plain_bar, luil::ui_element_kind::info_bar_close)->accessibility().name == u8"닫기 (Esc)");
    bar_config.close_access_name = u8"동기화 알림 닫기";
    const luil::info_bar_element named_bar { bar_config };
    const luil::ui_element* bar_close { child_of_kind(named_bar, luil::ui_element_kind::info_bar_close) };
    REQUIRE(bar_close->accessibility().name == u8"동기화 알림 닫기");
    REQUIRE(bar_close->tooltip() == u8"닫기 (Esc)");
}

TEST_CASE("A layout container given a structural role stands in the access tree above its children", "[ui][access][access-role]")
{
    luil::stack_element page { { kind_area, u8"page" }, {} };
    auto navigation { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_area, u8"nav" }, luil::stack_config {}) };
    navigation->add(text_button(u8"home", u8"홈"), 30.0f);
    navigation->add(text_button(u8"files", u8"파일"), 30.0f);
    luil::stack_element* const nav { navigation.get() };
    page.add_flexible(std::move(navigation));
    page.add(text_button(u8"help", u8"도움말"), 30.0f);

    // 정하지 않은 컨테이너는 구조라 접근 tree에서 접히고 자식이 바로 선다 (지금과 같다).
    nav->set_access_name(u8"탐색");
    REQUIRE(nav->accessibility().role == luil::access_role::none);
    REQUIRE(luil::access_children(page).size() == 3u);

    nav->set_access_role(luil::access_role::navigation);
    REQUIRE(nav->accessibility().role == luil::access_role::navigation);
    REQUIRE(nav->accessibility().name == u8"탐색");
    const std::vector<const luil::ui_element*> top { luil::access_children(page) };
    REQUIRE(top.size() == 2u);
    REQUIRE(top[0] == nav);
    const std::vector<const luil::ui_element*> inside { luil::access_children(*nav) };
    REQUIRE(inside.size() == 2u);
    REQUIRE(inside[0]->accessibility().name == u8"홈");
    REQUIRE(inside[1]->accessibility().name == u8"파일");

    for (const luil::access_role role : { luil::access_role::pane, luil::access_role::group, luil::access_role::tool_bar, luil::access_role::list, luil::access_role::status_bar })
    {
        nav->set_access_role(role);
        REQUIRE(nav->structural_access_role() == role);
        REQUIRE(nav->accessibility().role == role);
    }

    // 상태와 동작이 있는 역할은 받지 않는다. 구조로 돌아간다.
    nav->set_access_role(luil::access_role::button);
    REQUIRE(nav->structural_access_role() == luil::access_role::none);
    REQUIRE(nav->accessibility().role == luil::access_role::none);
    nav->set_access_role(luil::access_role::check_box);
    REQUIRE(nav->accessibility().role == luil::access_role::none);
}

TEST_CASE("A structural role wins over the pressable default and a sidebar takes one the same way", "[ui][access][access-role]")
{
    // 누를 수 있고 이름이 있으면 기본은 단추다. 앱이 구조로 세웠으면 그것이 앞선다.
    luil::stack_element card { { kind_area, u8"card" }, {} };
    card.set_action(luil::ui_trigger::left_click, nothing());
    card.set_access_name(u8"카드");
    REQUIRE(card.accessibility().role == luil::access_role::button);
    card.set_access_role(luil::access_role::group);
    REQUIRE(card.accessibility().role == luil::access_role::group);
    REQUIRE(card.accessibility().name == u8"카드");

    luil::sidebar_element sidebar { { .owner = u8"side" }, text_button(u8"inside", u8"항목") };
    REQUIRE(sidebar.accessibility().role == luil::access_role::none);
    sidebar.set_access_role(luil::access_role::pane);
    sidebar.set_access_name(u8"탐색 판");
    REQUIRE(sidebar.accessibility().role == luil::access_role::pane);
    REQUIRE(sidebar.accessibility().name == u8"탐색 판");
}

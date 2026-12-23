#include "luil/ui/list_element.h"

#include "luil/ui/app_message.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_interaction.h"
#include "luil/ui/ui_tree.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>
#include <variant>
#include <vector>

namespace {
    struct select_intent
    {
        std::u8string key {};
    };

    struct toggle_intent
    {
        std::u8string key {};
    };

    struct reorder_intent
    {
        std::u8string moved {};
        std::u8string target {};
    };

    struct scroll_intent
    {
        float delta { 0.0f };
    };

    struct menu_intent
    {
        std::u8string key {};
        float x { 0.0f };
        float y { 0.0f };
    };

    [[nodiscard]] luil::list_config make_config(const std::size_t count)
    {
        luil::list_config config {};
        config.row_height = 20.0f;
        for (std::size_t index = 0; index < count; ++index)
        {
            luil::list_item item {};
            item.key = u8"item-" + std::u8string { static_cast<char8_t>(u8'a' + index) };
            item.label = item.key;
            config.items.push_back(std::move(item));
        }
        return config;
    }

    [[nodiscard]] luil::ui_element_id row_id(const std::u8string_view key)
    {
        return luil::ui_element_id { luil::ui_element_kind::list_row, std::u8string { key } };
    }

    // 행은 목록의 직접 자식이 아니라 **창 안의 레인**에 담긴다.
    // 조립이 바뀌어도 test가 짚는 자리는 이 두 도우미 안에서만 바뀐다.
    [[nodiscard]] const luil::ui_element& list_lane(const luil::list_element& list)
    {
        return *list.children()[0]->children()[0];
    }

    [[nodiscard]] const luil::ui_element& row_at(const luil::list_element& list, const std::size_t index)
    {
        return *list_lane(list).children()[index];
    }

    // 첫 input_action에서 앱 메시지 T를 꺼낸다.
    template<typename T>
    [[nodiscard]] const T* single_message(std::vector<luil::input_action>& actions)
    {
        if (actions.size() != 1)
            return nullptr;
        auto* const message { std::get_if<luil::app_message>(&actions[0]) };
        return message != nullptr ? message->get<T>() : nullptr;
    }
}

TEST_CASE("A list builds a row per item and a scrollbar only where it can scroll", "[ui][list]")
{
    const luil::list_element quiet { make_config(3) };
    // 스크롤 메시지를 만들 수 없으면 막대를 만들지 않는다.
    REQUIRE(quiet.children().size() == 1);
    REQUIRE(quiet.children()[0]->id().kind == luil::ui_element_kind::list_scroll);
    REQUIRE(list_lane(quiet).id().kind == luil::ui_element_kind::list_lane);
    REQUIRE(list_lane(quiet).children().size() == 3);
    REQUIRE(row_at(quiet, 0).id() == row_id(u8"item-a"));
    REQUIRE(quiet.content_height() == 60.0f);

    luil::list_config config { make_config(3) };
    config.scroll = [](const float delta) { return luil::input_action { luil::app_message { scroll_intent { delta } } }; };
    const luil::list_element list { std::move(config) };
    REQUIRE(list.children().size() == 2);
    REQUIRE(list.children()[1]->id().kind == luil::ui_element_kind::list_scrollbar);
    // 목록 안의 막대는 **Tab의 자리가 아니다.** 목록 자신이 ↑/↓·Home/End를 가진
    // 묶음이라, 막대까지 자리가 되면 같은 목록에 자리가 둘 선다.
    //  - 홀로 서는 막대는 자기 자리를 자처한다. 거절은 담는 쪽의 몫이다.
    REQUIRE(list.children()[1]->tab_stop() == false);
}

TEST_CASE("A list row click asks for the selection and a disabled row does not", "[ui][list]")
{
    luil::list_config config { make_config(3) };
    config.items[2].enabled = false;
    config.select = [](const std::u8string& key) { return luil::input_action { luil::app_message { select_intent { key } } }; };
    const luil::list_element list { std::move(config) };

    const luil::ui_element* const second { &row_at(list, 1) };
    const luil::ui_action* const select { second->action(luil::ui_trigger::left_click) };
    REQUIRE(select != nullptr);
    auto selected { (*select)({ second->id(), 0.0f, 0.0f }) };
    const auto* const message { single_message<select_intent>(selected) };
    REQUIRE(message != nullptr);
    REQUIRE(message->key == u8"item-b");

    // 비활성 행도 액션은 갖지만 실행되지 않는다 (자리 판정이 `enabled`를 본다).
    REQUIRE(row_at(list, 2).enabled() == false);
}

TEST_CASE("A list row right click asks for its context menu at the pointer", "[ui][list]")
{
    luil::list_config config { make_config(3) };
    config.items[0].expansion = luil::list_expansion::collapsed;
    config.items[2].enabled = false;
    config.toggle = [](const std::u8string& key) { return luil::input_action { luil::app_message { toggle_intent { key } } }; };
    config.context_menu = [](const std::u8string& key, const luil::ui_action_context& context) { return luil::input_action { luil::app_message { menu_intent { key, context.x, context.y } } }; };
    const luil::list_element list { std::move(config) };

    // `select`가 없는 목록에도 선다. 그래도 Tab 자리가 되지는 않는다 — 자리는 좌클릭이 정한다.
    const luil::ui_element& second { row_at(list, 1) };
    const luil::ui_action* const menu { second.action(luil::ui_trigger::right_click) };
    REQUIRE(menu != nullptr);
    REQUIRE(second.tab_stop() == false);
    auto opened { (*menu)({ second.id(), 40.0f, 30.0f }) };
    const auto* const message { single_message<menu_intent>(opened) };
    REQUIRE(message != nullptr);
    REQUIRE(message->key == u8"item-b");
    REQUIRE(message->x == 40.0f);
    REQUIRE(message->y == 30.0f);

    // 삼각형 위의 우클릭도 그 행의 메뉴다 — 우클릭은 부모로 올라가지 않는다.
    const luil::ui_element* const expander { row_at(list, 0).children()[0].get() };
    const luil::ui_action* const expander_menu { expander->action(luil::ui_trigger::right_click) };
    REQUIRE(expander_menu != nullptr);
    auto from_expander { (*expander_menu)({ expander->id(), 4.0f, 10.0f }) };
    const auto* const expander_message { single_message<menu_intent>(from_expander) };
    REQUIRE(expander_message != nullptr);
    REQUIRE(expander_message->key == u8"item-a");

    // 비활성 행은 클릭처럼 우클릭도 내지 않는다.
    REQUIRE(row_at(list, 2).action(luil::ui_trigger::right_click) == nullptr);
}

TEST_CASE("A list without a context menu factory registers no right click", "[ui][list]")
{
    luil::list_config config { make_config(1) };
    config.items[0].expansion = luil::list_expansion::collapsed;
    config.toggle = [](const std::u8string& key) { return luil::input_action { luil::app_message { toggle_intent { key } } }; };
    const luil::list_element list { std::move(config) };

    REQUIRE(row_at(list, 0).action(luil::ui_trigger::right_click) == nullptr);
    REQUIRE(row_at(list, 0).children()[0]->action(luil::ui_trigger::right_click) == nullptr);
}

TEST_CASE("A list is one Tab stop that enters at the selected row", "[ui][list]")
{
    luil::list_config config { make_config(4) };
    config.selected = u8"item-c";
    config.select = [](const std::u8string& key) { return luil::input_action { luil::app_message { select_intent { key } } }; };
    auto list { std::make_unique<luil::list_element>(std::move(config)) };
    const luil::list_element* const view { list.get() };
    REQUIRE(view->focus_group() == luil::focus_axis::vertical);
    REQUIRE(view->focus_entry() == row_id(u8"item-c"));

    list->arrange({ { 0.0f, 0.0f, 200.0f, 40.0f }, 1.0f });
    const luil::ui_tree tree { std::move(list) };

    // 목록은 Tab에서 한 자리이고 그 자리가 고른 행이다.
    const std::vector<luil::ui_element_id> order { tree.focus_order() };
    REQUIRE(order.size() == 1u);
    REQUIRE(order[0] == row_id(u8"item-c"));

    // 그 안은 화살표가 돈다 — 축과 항목이 묶음에서 나온다.
    const luil::focus_group_scope scope { tree.focus_group_of(row_id(u8"item-c")) };
    REQUIRE(scope.axis == luil::focus_axis::vertical);
    REQUIRE(scope.members.size() == 4u);
    REQUIRE(scope.members.front() == row_id(u8"item-a"));
    REQUIRE(scope.members.back() == row_id(u8"item-d"));
}

TEST_CASE("Every list item stays in the tree even where the viewport cannot show it", "[ui][list]")
{
    luil::list_config config { make_config(12) };
    config.select = [](const std::u8string& key) { return luil::input_action { luil::app_message { select_intent { key } } }; };
    auto list { std::make_unique<luil::list_element>(std::move(config)) };
    // 창은 두 줄만 보여 준다 (12줄 × 20 = 240 중 40).
    list->arrange({ { 0.0f, 0.0f, 200.0f, 40.0f }, 1.0f });
    const luil::ui_tree tree { std::move(list) };

    // 가상화하지 않는다 — 창 밖의 행도 묶음의 항목이다.
    // 이것이 아니면 ↓가 목록의 처음으로 돌고 End가 마지막으로 **보이는** 행으로
    // 간다 (list-view-design.md).
    const luil::focus_group_scope scope { tree.focus_group_of(row_id(u8"item-a")) };
    REQUIRE(scope.members.size() == 12u);
    REQUIRE(scope.members.back() == row_id(u8"item-l"));
    REQUIRE(tree.find(row_id(u8"item-l")) != nullptr);
}

TEST_CASE("A list without a select factory is not a keyboard destination", "[ui][list]")
{
    auto list { std::make_unique<luil::list_element>(make_config(3)) };
    list->arrange({ { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f });
    const luil::ui_tree tree { std::move(list) };

    // 누르는 액션이 없으면 자리가 아니다 (`tab_stop`의 기본값).
    // 파생마다 키보드를 켜고 끄는 규칙을 따로 두지 않는다는 확인이다.
    REQUIRE(tree.focus_order().empty());
    REQUIRE(tree.focus_group_of(row_id(u8"item-a")).members.empty());
}

TEST_CASE("A list clamps the scroll offset it was given and reports the maximum", "[ui][list]")
{
    luil::list_config config { make_config(10) };
    config.scroll_offset = 500.0f;
    config.scroll = [](const float delta) { return luil::input_action { luil::app_message { scroll_intent { delta } } }; };
    luil::list_element list { std::move(config) };
    // 내용 200, 창 80이라 최대 120이다.
    list.arrange({ { 0.0f, 0.0f, 200.0f, 80.0f }, 1.0f });
    REQUIRE(list.content_height() == 200.0f);
    REQUIRE(list.maximum_scroll() == 120.0f);
    REQUIRE(list.scroll_offset() == 120.0f);

    // 내용이 창보다 짧으면 흘릴 것이 없다.
    luil::list_config short_config { make_config(2) };
    short_config.scroll_offset = 30.0f;
    luil::list_element short_list { std::move(short_config) };
    short_list.arrange({ { 0.0f, 0.0f, 200.0f, 200.0f }, 1.0f });
    REQUIRE(short_list.maximum_scroll() == 0.0f);
    REQUIRE(short_list.scroll_offset() == 0.0f);
}

TEST_CASE("A tree row carries an expander only where the branch and the factory meet", "[ui][list]")
{
    luil::list_config config { make_config(3) };
    config.items[0].expansion = luil::list_expansion::expanded;
    config.items[1].depth = 1;
    config.items[1].expansion = luil::list_expansion::collapsed;
    // items[2]는 잎이다.
    config.toggle = [](const std::u8string& key) { return luil::input_action { luil::app_message { toggle_intent { key } } }; };
    const luil::list_element tree { std::move(config) };

    REQUIRE(row_at(tree, 0).children().size() == 1);
    REQUIRE(row_at(tree, 0).children()[0]->id() == luil::ui_element_id { luil::ui_element_kind::list_expander, u8"item-a" });
    REQUIRE(row_at(tree, 1).children().size() == 1);
    // 잎에는 삼각형이 없다 (자리만 비운다).
    REQUIRE(row_at(tree, 2).children().empty());

    // factory가 없으면 가지여도 삼각형을 만들지 않는다.
    luil::list_config silent { make_config(1) };
    silent.items[0].expansion = luil::list_expansion::collapsed;
    const luil::list_element quiet { std::move(silent) };
    REQUIRE(row_at(quiet, 0).children().empty());
}

TEST_CASE("An expander asks for the toggle and is not a Tab stop", "[ui][list]")
{
    luil::list_config config { make_config(2) };
    config.items[0].expansion = luil::list_expansion::collapsed;
    config.select = [](const std::u8string& key) { return luil::input_action { luil::app_message { select_intent { key } } }; };
    config.toggle = [](const std::u8string& key) { return luil::input_action { luil::app_message { toggle_intent { key } } }; };
    auto list { std::make_unique<luil::list_element>(std::move(config)) };
    list->arrange({ { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f });

    const luil::ui_element* const expander { row_at(*list, 0).children()[0].get() };
    const luil::ui_action* const action { expander->action(luil::ui_trigger::left_click) };
    REQUIRE(action != nullptr);
    auto toggled { (*action)({ expander->id(), 0.0f, 0.0f }) };
    const auto* const message { single_message<toggle_intent>(toggled) };
    REQUIRE(message != nullptr);
    REQUIRE(message->key == u8"item-a");

    // 항목에 딸린 보조 버튼이라 ↑↓가 행과 삼각형을 번갈아 지나지 않는다.
    REQUIRE(expander->tab_stop() == false);
    const luil::ui_tree tree { std::move(list) };
    const luil::focus_group_scope scope { tree.focus_group_of(row_id(u8"item-a")) };
    REQUIRE(scope.members.size() == 2u);
}

TEST_CASE("Depth moves the expander and the label by the same step", "[ui][list]")
{
    luil::list_config config { make_config(3) };
    config.items[0].expansion = luil::list_expansion::expanded;
    config.items[1].depth = 1;
    config.items[1].expansion = luil::list_expansion::expanded;
    config.items[2].depth = 2;
    config.items[2].expansion = luil::list_expansion::collapsed;
    config.toggle = [](const std::u8string& key) { return luil::input_action { luil::app_message { toggle_intent { key } } }; };
    luil::list_element tree { std::move(config) };
    tree.arrange({ { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f });

    // 깊이가 미는 것은 삼각형 자리 하나이고 글은 그 뒤를 따른다.
    const float base { row_at(tree, 0).children()[0]->bounds().x };
    REQUIRE(row_at(tree, 1).children()[0]->bounds().x == base + luil::list_indent_step);
    REQUIRE(row_at(tree, 2).children()[0]->bounds().x == base + 2.0f * luil::list_indent_step);
    // 배율은 arrange가 곱한다 (설정 값은 논리 픽셀이다).
    luil::list_config scaled_config { make_config(2) };
    scaled_config.items[1].depth = 1;
    scaled_config.items[1].expansion = luil::list_expansion::collapsed;
    scaled_config.items[0].expansion = luil::list_expansion::collapsed;
    scaled_config.toggle = [](const std::u8string& key) { return luil::input_action { luil::app_message { toggle_intent { key } } }; };
    luil::list_element scaled { std::move(scaled_config) };
    scaled.arrange({ { 0.0f, 0.0f, 400.0f, 200.0f }, 2.0f });
    const float step { row_at(scaled, 1).children()[0]->bounds().x - row_at(scaled, 0).children()[0]->bounds().x };
    REQUIRE(step == 2.0f * luil::list_indent_step);
}

TEST_CASE("A list row drag carries its key and dropping on another row asks for a reorder", "[ui][list]")
{
    luil::list_config config { make_config(3) };
    config.reorder = [](const std::u8string& moved, const std::u8string& target) { return luil::input_action { luil::app_message { reorder_intent { moved, target } } }; };
    luil::list_element list { std::move(config) };
    list.arrange({ { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f });

    const luil::ui_element* const first { &row_at(list, 0) };
    const luil::ui_element* const second { &row_at(list, 1) };
    REQUIRE(first->drag() != nullptr);
    const luil::drag_payload payload { first->drag()->make_payload({ first->id(), 12.0f, 4.0f }) };
    REQUIRE(payload.dragged_owner == u8"item-a");
    // 잡은 지점과 행 원점의 차이가 실려 ghost가 그 자리를 따라온다.
    REQUIRE(payload.grab_offset_x == 12.0f);

    REQUIRE(second->drop() != nullptr);
    REQUIRE(second->drop()->accepts(payload));
    auto foreign { payload };
    foreign.container.owner = u8"another-list";
    REQUIRE(second->drop()->accepts(foreign) == false);
    foreign = payload;
    foreign.source.kind = luil::ui_element_kind::tab;
    REQUIRE(second->drop()->accepts(foreign) == false);
    auto dropped { second->drop()->on_drop(payload, { second->id(), 0.0f, 0.0f }) };
    const auto* const message { single_message<reorder_intent>(dropped) };
    REQUIRE(message != nullptr);
    REQUIRE(message->moved == u8"item-a");
    REQUIRE(message->target == u8"item-b");

    // 자기 자리에 놓는 것은 이동이 아니다.
    REQUIRE(first->drop()->accepts(payload) == false);
}

TEST_CASE("A list row rejects file drags", "[ui][list]")
{
    // 재정렬의 수락은 dragged_owner를 요구한다 — 밖에서 온 파일 끌기(경로만
    // 실리고 owner가 비어 있다)는 저절로 거절된다 (os-dragdrop-design.md).
    luil::list_config config { make_config(2) };
    config.reorder = [](const std::u8string& moved, const std::u8string& target) { return luil::input_action { luil::app_message { reorder_intent { moved, target } } }; };
    luil::list_element list { std::move(config) };
    list.arrange({ { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f });

    luil::drag_payload files {};
    files.custom_visual = true;
    files.files = { u8"C:\\a.txt" };
    REQUIRE(row_at(list, 0).drop()->accepts(files) == false);
}

TEST_CASE("Without a reorder factory a list row has no handle and no drag", "[ui][list]")
{
    luil::list_config config { make_config(2) };
    config.select = [](const std::u8string& key) { return luil::input_action { luil::app_message { select_intent { key } } }; };
    luil::list_element plain { std::move(config) };
    plain.arrange({ { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f });
    REQUIRE(row_at(plain, 0).drag() == nullptr);
    REQUIRE(row_at(plain, 0).drop() == nullptr);

    // 손잡이는 깊이 밖의 칸이라, factory가 있으면 삼각형 자리가 그만큼 밀린다.
    luil::list_config dragging { make_config(2) };
    dragging.items[0].expansion = luil::list_expansion::collapsed;
    dragging.toggle = [](const std::u8string& key) { return luil::input_action { luil::app_message { toggle_intent { key } } }; };
    luil::list_config both { dragging };
    both.reorder = [](const std::u8string& moved, const std::u8string& target) { return luil::input_action { luil::app_message { reorder_intent { moved, target } } }; };

    luil::list_element without { std::move(dragging) };
    without.arrange({ { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f });
    luil::list_element with { std::move(both) };
    with.arrange({ { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f });
    const float shift { row_at(with, 0).children()[0]->bounds().x - row_at(without, 0).children()[0]->bounds().x };
    REQUIRE(shift == luil::list_handle_width);
}

TEST_CASE("A list scrollbar takes the right edge and the rows keep the rest", "[ui][list]")
{
    luil::list_config config { make_config(10) };
    config.scroll = [](const float delta) { return luil::input_action { luil::app_message { scroll_intent { delta } } }; };
    luil::list_element list { std::move(config) };
    list.arrange({ { 10.0f, 20.0f, 200.0f, 80.0f }, 1.0f });

    const luil::ui_element& scroll { *list.children()[0] };
    const luil::ui_element& bar { *list.children()[1] };
    REQUIRE(bar.bounds().x == 10.0f + 200.0f - luil::list_scrollbar_width);
    REQUIRE(bar.bounds().width == luil::list_scrollbar_width);
    // 창이 실제로 좁아지므로 행의 글이 막대 밑을 지나지 않는다.
    REQUIRE(scroll.bounds().width == 200.0f - luil::list_scrollbar_width);
    REQUIRE(row_at(list, 0).bounds().width == 200.0f - luil::list_scrollbar_width);
}

TEST_CASE("A list hides its scrollbar and keeps the full width when nothing overflows", "[ui][list]")
{
    const auto arranged = [](const std::size_t count, const luil::scrollbar_visibility bar) {
        luil::list_config config { make_config(count) };
        config.scroll = [](const float delta) { return luil::input_action { luil::app_message { scroll_intent { delta } } }; };
        config.bar = bar;
        auto list { std::make_unique<luil::list_element>(std::move(config)) };
        list->arrange({ { 0.0f, 0.0f, 200.0f, 200.0f }, 1.0f });
        return list;
    };
    const float narrow { 200.0f - luil::list_scrollbar_width };

    // 두 줄(40)은 창(200)을 넘지 않는다.
    const auto short_list { arranged(2, luil::scrollbar_visibility::automatic) };
    REQUIRE(short_list->children()[1]->visible() == false);
    REQUIRE(row_at(*short_list, 0).bounds().width == 200.0f);

    // 딱 맞는 것(열 줄, 200)도 흘릴 것이 없다.
    const auto exact { arranged(10, luil::scrollbar_visibility::automatic) };
    REQUIRE(exact->children()[1]->visible() == false);
    REQUIRE(row_at(*exact, 0).bounds().width == 200.0f);

    const auto long_list { arranged(11, luil::scrollbar_visibility::automatic) };
    REQUIRE(long_list->children()[1]->visible());
    REQUIRE(row_at(*long_list, 0).bounds().width == narrow);

    const auto always { arranged(2, luil::scrollbar_visibility::always) };
    REQUIRE(always->children()[1]->visible());
    REQUIRE(row_at(*always, 0).bounds().width == narrow);

    const auto never { arranged(11, luil::scrollbar_visibility::never) };
    REQUIRE(never->children()[1]->visible() == false);
    REQUIRE(row_at(*never, 0).bounds().width == 200.0f);
    // 막대를 숨겨도 흘릴 것이 있으면 목록이 그 창이다.
    REQUIRE(never->scroll() != nullptr);
}

namespace {
    struct expand_intent
    {
        std::u8string key {};
        bool expanded { false };
    };

    // item-a(폄) 아래 item-b(접힘)·item-c(잎)가 있고 item-d는 뿌리의 잎이다.
    [[nodiscard]] luil::list_config make_tree_config(const std::u8string& selected)
    {
        luil::list_config config { make_config(4) };
        config.items[0].expansion = luil::list_expansion::expanded;
        config.items[1].depth = 1;
        config.items[1].expansion = luil::list_expansion::collapsed;
        config.items[2].depth = 1;
        config.selected = selected;
        config.select = [](const std::u8string& key) { return luil::input_action { luil::app_message { select_intent { key } } }; };
        config.set_expanded = [](const std::u8string& key, const bool expanded) { return luil::input_action { luil::app_message { expand_intent { key, expanded } } }; };
        return config;
    }

    // 목록을 세우고 Tab으로 고른 행에 초점을 둔다.
    void focus_list(luil::interaction_controller& controller, luil::list_config config, const float height = 200.0f)
    {
        controller.set_tree(std::make_shared<luil::ui_tree>(luil::make_arranged_tree(std::make_unique<luil::list_element>(std::move(config)), { 0.0f, 0.0f, 200.0f, height }, 1.0f)));
        static_cast<void>(controller.process(luil::key_pressed_event { luil::key_code::tab }));
    }
}

TEST_CASE("The arrows beside a tree list open, close and walk its branches", "[ui][list][tree][keyboard]")
{
    const auto press = [](luil::interaction_controller& controller, const luil::key_code key) {
        return controller.process(luil::key_pressed_event { key });
    };

    luil::interaction_controller controller {};
    focus_list(controller, make_tree_config(u8"item-a"));
    REQUIRE(controller.snapshot().focused == row_id(u8"item-a"));

    // 편 가지의 →는 첫 자식이다.
    CHECK(press(controller, luil::key_code::arrow_right).empty());
    CHECK(controller.snapshot().focused == row_id(u8"item-b"));
    // 접힌 가지의 →는 편다.
    auto opened { press(controller, luil::key_code::arrow_right) };
    const auto* open_message { single_message<expand_intent>(opened) };
    REQUIRE(open_message != nullptr);
    CHECK(open_message->key == u8"item-b");
    CHECK(open_message->expanded);
    CHECK(controller.snapshot().focused == row_id(u8"item-b"));
    // 접힌 가지의 ←는 부모다.
    CHECK(press(controller, luil::key_code::arrow_left).empty());
    CHECK(controller.snapshot().focused == row_id(u8"item-a"));
    // 편 가지의 ←는 접는다.
    auto closed { press(controller, luil::key_code::arrow_left) };
    const auto* close_message { single_message<expand_intent>(closed) };
    REQUIRE(close_message != nullptr);
    CHECK(close_message->key == u8"item-a");
    CHECK(close_message->expanded == false);
    CHECK(controller.snapshot().focused == row_id(u8"item-a"));

    // 잎의 →는 이 목록의 것이 아니고, ←는 부모다.
    focus_list(controller, make_tree_config(u8"item-c"));
    REQUIRE(controller.snapshot().focused == row_id(u8"item-c"));
    CHECK(press(controller, luil::key_code::arrow_right).empty());
    CHECK(controller.last_key_handled() == false);
    CHECK(controller.snapshot().focused == row_id(u8"item-c"));
    CHECK(press(controller, luil::key_code::arrow_left).empty());
    CHECK(controller.snapshot().focused == row_id(u8"item-a"));

    // 뿌리의 잎은 갈 부모가 없다.
    focus_list(controller, make_tree_config(u8"item-d"));
    REQUIRE(controller.snapshot().focused == row_id(u8"item-d"));
    CHECK(press(controller, luil::key_code::arrow_left).empty());
    CHECK(controller.last_key_handled() == false);
    CHECK(controller.snapshot().focused == row_id(u8"item-d"));
}

TEST_CASE("The arrows of a tree list skip disabled rows", "[ui][list][tree][keyboard]")
{
    const auto press = [](luil::interaction_controller& controller, const luil::key_code key) {
        return controller.process(luil::key_pressed_event { key });
    };

    // 흐린 첫 자식은 건너뛴다.
    luil::list_config skipped { make_tree_config(u8"item-a") };
    skipped.items[1].enabled = false;
    luil::interaction_controller controller {};
    focus_list(controller, std::move(skipped));
    CHECK(press(controller, luil::key_code::arrow_right).empty());
    CHECK(controller.snapshot().focused == row_id(u8"item-c"));

    // 설 자식이 없는 편 가지는 →를 삼키기만 한다.
    luil::list_config empty_branch { make_tree_config(u8"item-a") };
    empty_branch.items[1].enabled = false;
    empty_branch.items[2].enabled = false;
    focus_list(controller, std::move(empty_branch));
    CHECK(press(controller, luil::key_code::arrow_right).empty());
    CHECK(controller.last_key_handled());
    CHECK(controller.snapshot().focused == row_id(u8"item-a"));

    // 흐린 부모로는 가지 않는다.
    luil::list_config dim_parent { make_tree_config(u8"item-c") };
    dim_parent.items[0].enabled = false;
    focus_list(controller, std::move(dim_parent));
    REQUIRE(controller.snapshot().focused == row_id(u8"item-c"));
    CHECK(press(controller, luil::key_code::arrow_left).empty());
    CHECK(controller.last_key_handled() == false);
    CHECK(controller.snapshot().focused == row_id(u8"item-c"));
}

TEST_CASE("A tree list brings the parent row into view when the arrow moves to it", "[ui][list][tree][keyboard]")
{
    // 초점이 옮겨 가면 그 자리를 들이는 policy다 (focus-reveal-design.md).
    class reveal_policy final : public luil::interaction_policy
    {
    public:
        [[nodiscard]] std::vector<luil::input_action> on_focus_moved(const luil::ui_tree& tree, const luil::ui_element_id& focused) override
        {
            return luil::route_reveal(tree, focused);
        }
    };

    luil::list_config config { make_tree_config(u8"item-c") };
    config.scroll = [](const float delta) { return luil::input_action { luil::app_message { scroll_intent { delta } } }; };
    config.scroll_offset = 40.0f;
    reveal_policy policy {};
    luil::interaction_controller controller { &policy };
    // 두 줄만 보이는 창이라 item-a는 위로 밀려 있다.
    focus_list(controller, std::move(config), 40.0f);
    REQUIRE(controller.snapshot().focused == row_id(u8"item-c"));

    auto revealed { controller.process(luil::key_pressed_event { luil::key_code::arrow_left }) };
    CHECK(controller.snapshot().focused == row_id(u8"item-a"));
    const auto* const message { single_message<scroll_intent>(revealed) };
    REQUIRE(message != nullptr);
    CHECK(message->delta == -40.0f);
}

TEST_CASE("A list without the absolute expand message leaves the side arrows alone", "[ui][list][tree][keyboard]")
{
    luil::list_config config { make_tree_config(u8"item-a") };
    config.set_expanded = {};
    config.toggle = [](const std::u8string& key) { return luil::input_action { luil::app_message { toggle_intent { key } } }; };
    luil::interaction_controller controller {};
    focus_list(controller, std::move(config));
    REQUIRE(controller.snapshot().focused == row_id(u8"item-a"));

    for (const luil::key_code key : { luil::key_code::arrow_left, luil::key_code::arrow_right })
    {
        CHECK(controller.process(luil::key_pressed_event { key }).empty());
        CHECK(controller.last_key_handled() == false);
        CHECK(controller.snapshot().focused == row_id(u8"item-a"));
    }
}

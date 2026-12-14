#include "luil/ui/accessibility.h"

#include "luil/ui/app_message.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_tree.h"
#include "luil/ui/virtual_list_element.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

// 여러 항목을 함께 고르는 선택 container다 (`access_info::multiple_selection`).
// platform을 모르는 층의 몫 — 명령의 계획, 발행본 대조의 선택 알림, 가상 목록의 다중 선택 — 을 본다.
namespace {
    struct pick_intent
    {
        std::u8string key {};
        bool control { false };
        bool shift { false };
    };

    struct add_intent
    {
        std::u8string key {};
    };

    struct remove_intent
    {
        std::u8string key {};
    };

    [[nodiscard]] std::vector<luil::virtual_list_item> items(const std::size_t count)
    {
        std::vector<luil::virtual_list_item> result {};
        for (std::size_t index = 0; index < count; ++index)
        {
            const std::u8string key { static_cast<char8_t>(u8'a' + index) };
            result.push_back({ key, key });
        }
        return result;
    }

    // 다섯 줄짜리 다중 선택 가상 목록이다.
    [[nodiscard]] luil::ui_tree make_tree(std::vector<std::u8string> selection, const bool multiple = true, const std::size_t count = 5u)
    {
        luil::virtual_list_config config {};
        config.owner = u8"files";
        config.row_height = 20.0f;
        config.items = items(count);
        config.multiple_selection = multiple;
        config.selection = std::move(selection);
        config.pick = [](const std::u8string& key, const luil::ui_action_context& context) { return luil::make_app_action(pick_intent { key, context.control, context.shift }); };
        config.add_to_selection = [](const std::u8string& key) { return luil::make_app_action(add_intent { key }); };
        config.remove_from_selection = [](const std::u8string& key) { return luil::make_app_action(remove_intent { key }); };
        return luil::make_arranged_tree(std::make_unique<luil::virtual_list_element>(std::move(config)), { 0.0f, 0.0f, 200.0f, 400.0f }, 1.0f);
    }

    [[nodiscard]] const luil::ui_element& row(const luil::ui_tree& tree, const std::u8string& key)
    {
        const luil::ui_element* const found { tree.find(luil::virtual_list_row_id(u8"files", key)) };
        REQUIRE(found != nullptr);
        return *found;
    }

    // 계획 하나의 앱 메시지를 **값으로** 꺼낸다. 메시지 몸은 계획이 쥐고 있어서, 임시 계획에서 포인터를 받으면
    // 그 문장이 끝나는 순간 해제된 자리를 가리킨다.
    template<typename intent_type>
    [[nodiscard]] std::optional<intent_type> intent_of(const std::optional<std::vector<luil::input_action>>& actions)
    {
        REQUIRE(actions.has_value());
        REQUIRE(actions->size() == 1u);
        const auto* const message { std::get_if<luil::app_message>(&actions->front()) };
        REQUIRE(message != nullptr);
        const intent_type* const intent { message->get<intent_type>() };
        return intent != nullptr ? std::optional<intent_type> { *intent } : std::nullopt;
    }

    // 내 것이지만 할 일이 없다 (빈 계획).
    [[nodiscard]] bool nothing_to_do(const std::optional<std::vector<luil::input_action>>& actions)
    {
        return actions.has_value() && actions->empty();
    }

    [[nodiscard]] luil::access_request request(const luil::access_command command, const bool multiple = true)
    {
        luil::access_request value { command };
        value.multiple_selection = multiple;
        return value;
    }

    [[nodiscard]] std::vector<luil::access_change> diff(const std::vector<std::u8string>& before, const std::vector<std::u8string>& after, const std::size_t count = 5u)
    {
        return luil::diff_access_snapshots(luil::make_access_snapshot(make_tree(before, true, count)), luil::make_access_snapshot(make_tree(after, true, count)));
    }
}

TEST_CASE("A multiple selection list announces itself and selects every chosen row", "[ui][accessibility][multi-select]")
{
    const luil::ui_tree tree { make_tree({ u8"a", u8"c", u8"d" }) };
    const luil::ui_element& list { *tree.find({ luil::ui_element_kind::virtual_list, u8"files" }) };
    REQUIRE(list.accessibility().multiple_selection);
    REQUIRE(luil::access_multiple_selection(tree, row(tree, u8"b").id()));

    const std::vector<const luil::ui_element*> selected { luil::access_selected_items(list) };
    REQUIRE(selected.size() == 3u);
    REQUIRE(selected[0]->id() == luil::virtual_list_row_id(u8"files", u8"a"));
    REQUIRE(selected[1]->id() == luil::virtual_list_row_id(u8"files", u8"c"));
    REQUIRE(selected[2]->id() == luil::virtual_list_row_id(u8"files", u8"d"));
    REQUIRE(row(tree, u8"b").accessibility().selected == false);

    // 꺼진 목록은 지금까지의 단일 선택이다 — `selection`을 읽지 않는다.
    const luil::ui_tree single { make_tree({ u8"a", u8"c" }, false) };
    REQUIRE(single.find({ luil::ui_element_kind::virtual_list, u8"files" })->accessibility().multiple_selection == false);
    REQUIRE(luil::access_multiple_selection(single, luil::virtual_list_row_id(u8"files", u8"a")) == false);
    REQUIRE(luil::access_selected_items(*single.find({ luil::ui_element_kind::virtual_list, u8"files" })).empty());
}

TEST_CASE("Adding and removing a row reach the app as its own commands", "[ui][accessibility][multi-select]")
{
    const luil::ui_tree tree { make_tree({ u8"a" }) };

    // 고르지 않은 행의 더하기는 앱의 더하기다. 이미 골라진 행의 더하기는 할 일이 없다.
    const auto added { intent_of<add_intent>(luil::plan_access_request(row(tree, u8"b"), request(luil::access_command::add_to_selection))) };
    REQUIRE(added.has_value());
    REQUIRE(added->key == u8"b");
    REQUIRE(nothing_to_do(luil::plan_access_request(row(tree, u8"a"), request(luil::access_command::add_to_selection))));

    const auto removed { intent_of<remove_intent>(luil::plan_access_request(row(tree, u8"a"), request(luil::access_command::remove_from_selection))) };
    REQUIRE(removed.has_value());
    REQUIRE(removed->key == u8"a");
    REQUIRE(nothing_to_do(luil::plan_access_request(row(tree, u8"b"), request(luil::access_command::remove_from_selection))));

    // 다중 선택의 고르기는 "이것 하나만"이라 이미 골라진 행도 앱에 간다 (행의 누름, 수식 키 없음).
    const auto picked { intent_of<pick_intent>(luil::plan_access_request(row(tree, u8"a"), request(luil::access_command::select))) };
    REQUIRE(picked.has_value());
    REQUIRE(picked->key == u8"a");
    REQUIRE(picked->control == false);
    // 단일 선택으로 물으면 이미 골라진 것은 할 일이 없다.
    REQUIRE(nothing_to_do(luil::plan_access_request(row(tree, u8"a"), request(luil::access_command::select, false))));
}

TEST_CASE("Without add or remove messages a row adds and removes through a Ctrl pick", "[ui][accessibility][multi-select]")
{
    // 더하기·빼기 메시지를 주지 않은 목록은 포인터 사용자의 Ctrl+누름과 같은 길로 받는다. 그냥 누름(이것 하나만)이
    // 아니다.
    luil::virtual_list_config config {};
    config.owner = u8"files";
    config.row_height = 20.0f;
    config.items = items(3u);
    config.multiple_selection = true;
    config.selection = { u8"a" };
    config.pick = [](const std::u8string& key, const luil::ui_action_context& context) { return luil::make_app_action(pick_intent { key, context.control, context.shift }); };
    const luil::ui_tree tree { luil::make_arranged_tree(std::make_unique<luil::virtual_list_element>(std::move(config)), { 0.0f, 0.0f, 200.0f, 200.0f }, 1.0f) };

    const auto added { intent_of<pick_intent>(luil::plan_access_request(row(tree, u8"b"), request(luil::access_command::add_to_selection))) };
    REQUIRE(added.has_value());
    REQUIRE(added->key == u8"b");
    REQUIRE(added->control);
    REQUIRE(added->shift == false);
    const auto removed { intent_of<pick_intent>(luil::plan_access_request(row(tree, u8"a"), request(luil::access_command::remove_from_selection))) };
    REQUIRE(removed.has_value());
    REQUIRE(removed->key == u8"a");
    REQUIRE(removed->control);
    // 이미 그 상태면 뒤집기가 끼어들 틈 없이 할 일이 없다.
    REQUIRE(nothing_to_do(luil::plan_access_request(row(tree, u8"a"), request(luil::access_command::add_to_selection))));
    REQUIRE(nothing_to_do(luil::plan_access_request(row(tree, u8"b"), request(luil::access_command::remove_from_selection))));
}

TEST_CASE("Rows without app handlers cannot be added or removed", "[ui][accessibility][multi-select]")
{
    // 받는 앱이 없으면 클릭(뒤집기)으로 대신하지 않는다 — 할 수 없는 일이다.
    class item final : public luil::ui_element
    {
    public:
        explicit item(const bool selected)
            : ui_element { luil::ui_element_id { luil::application_element_kind(0), u8"item" } }
            , selected_ { selected }
        {
            set_action(luil::ui_trigger::left_click, [](const luil::ui_action_context&) -> std::vector<luil::input_action> { return { luil::make_app_action(add_intent {}) }; });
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
            return { .role = luil::access_role::list_item, .name = u8"item", .selected = selected_ };
        }

    private:
        bool selected_ { false };
    };

    const item unselected { false };
    REQUIRE(luil::plan_access_request(unselected, request(luil::access_command::add_to_selection)).has_value() == false);
    const item selected { true };
    REQUIRE(luil::plan_access_request(selected, request(luil::access_command::remove_from_selection)).has_value() == false);

    // 앱이 받겠다고 하면 그것이 답한다.
    item handled { false };
    handled.set_access_handler([](const luil::access_request& value) -> std::optional<std::vector<luil::input_action>> {
        if (value.command == luil::access_command::add_to_selection)
            return std::vector<luil::input_action> { luil::make_app_action(add_intent { u8"handled" }) };
        return std::nullopt;
    });
    REQUIRE(intent_of<add_intent>(luil::plan_access_request(handled, request(luil::access_command::add_to_selection)))->key == u8"handled");
    // 답하지 않은 명령은 지금까지의 기본(클릭)으로 물러선다.
    REQUIRE(intent_of<add_intent>(luil::plan_access_request(handled, request(luil::access_command::invoke)))->key.empty());
}

TEST_CASE("A pressed row hands its modifiers to the pick factory", "[ui][accessibility][multi-select]")
{
    const luil::ui_tree tree { make_tree({}) };
    const luil::ui_action* const click { row(tree, u8"c").action(luil::ui_trigger::left_click) };
    REQUIRE(click != nullptr);
    luil::ui_action_context context { row(tree, u8"c").id(), 10.0f, 50.0f };
    context.control = true;
    const std::vector<luil::input_action> actions { (*click)(context) };
    REQUIRE(actions.size() == 1u);
    const auto* const picked { std::get<luil::app_message>(actions.front()).get<pick_intent>() };
    REQUIRE(picked != nullptr);
    REQUIRE(picked->key == u8"c");
    REQUIRE(picked->control);
}

TEST_CASE("Selected rows outside the viewport stay readable by assistive technology", "[ui][accessibility][multi-select]")
{
    // 200줄(20px) 목록의 창은 100px이다. 창 밖의 고른 행도 지어져 선택 읽기에 남는다.
    const auto make = [](std::vector<std::u8string> selection, const float scroll) {
        luil::virtual_list_config config {};
        config.owner = u8"files";
        config.row_height = 20.0f;
        for (int index = 0; index < 200; ++index)
        {
            const std::string digits { std::to_string(index) };
            const std::u8string key { u8"k" + std::u8string { digits.begin(), digits.end() } };
            config.items.push_back({ key, key });
        }
        config.multiple_selection = true;
        config.selection = std::move(selection);
        config.scroll_offset = scroll;
        config.scroll = [](const float) { return luil::input_action {}; };
        config.pick = [](const std::u8string& key, const luil::ui_action_context&) { return luil::make_app_action(pick_intent { key }); };
        return luil::make_arranged_tree(std::make_unique<luil::virtual_list_element>(std::move(config)), { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f);
    };
    const auto selected_keys = [](const luil::ui_tree& tree) {
        std::vector<std::u8string> keys {};
        // 행 자리표의 owner는 `목록 owner + U+001F + 키`다 (`virtual_list_row_id`). 키만 견준다.
        for (const luil::ui_element* const item : luil::access_selected_items(*tree.find({ luil::ui_element_kind::virtual_list, u8"files" })))
            keys.push_back(item->id().owner.substr(item->id().owner.find(u8'\u001f') + 1u));
        return keys;
    };

    // 맨 위에서는 k1이 창 안이고 k50·k199는 창 밖이다. 모델 차례로 읽힌다.
    const luil::ui_tree top { make({ u8"k199", u8"k1", u8"k50" }, 0.0f) };
    REQUIRE(selected_keys(top) == std::vector<std::u8string> { u8"k1", u8"k50", u8"k199" });
    REQUIRE(top.duplicate_ids().empty());

    // 끝으로 흘리면 k1·k50이 창 밖이다. 그래도 셋이다.
    const luil::ui_tree bottom { make({ u8"k199", u8"k1", u8"k50" }, 4000.0f) };
    REQUIRE(selected_keys(bottom) == std::vector<std::u8string> { u8"k1", u8"k50", u8"k199" });

    // 흘리기만 하면 선택 알림이 없다 — 골라진 것이 그대로다.
    for (const luil::access_change& change : luil::diff_access_snapshots(luil::make_access_snapshot(top), luil::make_access_snapshot(bottom)))
    {
        REQUIRE(change.kind != luil::access_change_kind::added_to_selection);
        REQUIRE(change.kind != luil::access_change_kind::removed_from_selection);
        REQUIRE(change.kind != luil::access_change_kind::selected);
        REQUIRE(change.kind != luil::access_change_kind::selection_invalidated);
    }

    // 모두 고르면 창 밖은 창에 가까운 것부터 상한까지만 짓는다.
    std::vector<std::u8string> everything {};
    for (int index = 0; index < 200; ++index)
    {
        const std::string digits { std::to_string(index) };
        everything.push_back(u8"k" + std::u8string { digits.begin(), digits.end() });
    }
    const luil::ui_tree all { make(everything, 0.0f) };
    const std::vector<std::u8string> read { selected_keys(all) };
    REQUIRE(read.size() > luil::virtual_list_offscreen_selection_limit);
    REQUIRE(read.size() <= luil::virtual_list_offscreen_selection_limit + 10u);
    REQUIRE(read.front() == u8"k0");
    REQUIRE(std::find(read.begin(), read.end(), u8"k199") == read.end());
}

TEST_CASE("Selection changes in a multiple selection list are announced per item", "[ui][accessibility][multi-select]")
{
    // 셋을 더하면 항목마다 더해짐이다.
    std::vector<luil::access_change> changes { diff({}, { u8"a", u8"b", u8"c" }) };
    REQUIRE(changes.size() == 3u);
    for (const luil::access_change& change : changes)
        REQUIRE(change.kind == luil::access_change_kind::added_to_selection);
    REQUIRE(changes[0].id == luil::virtual_list_row_id(u8"files", u8"a"));
    REQUIRE(changes[2].id == luil::virtual_list_row_id(u8"files", u8"c"));

    // 하나를 빼면 빠짐 하나다.
    changes = diff({ u8"a", u8"b", u8"c" }, { u8"a", u8"c" });
    REQUIRE(changes.size() == 1u);
    REQUIRE(changes[0].kind == luil::access_change_kind::removed_from_selection);
    REQUIRE(changes[0].id == luil::virtual_list_row_id(u8"files", u8"b"));

    // 이미 골라진 것이 있는데 하나를 더하면 더해짐이다.
    changes = diff({ u8"a" }, { u8"a", u8"d" });
    REQUIRE(changes.size() == 1u);
    REQUIRE(changes[0].kind == luil::access_change_kind::added_to_selection);

    // 클릭으로 하나만 고른 것은 그 항목의 골라짐 하나다 (나머지가 풀린 것을 함께 말한다).
    changes = diff({ u8"a", u8"c" }, { u8"e" });
    REQUIRE(changes.size() == 1u);
    REQUIRE(changes[0].kind == luil::access_change_kind::selected);
    REQUIRE(changes[0].id == luil::virtual_list_row_id(u8"files", u8"e"));

    // 골라져 있던 하나만 남기고 나머지를 풀어도 그 하나의 골라짐이다.
    changes = diff({ u8"b", u8"e" }, { u8"e" });
    REQUIRE(changes.size() == 1u);
    REQUIRE(changes[0].kind == luil::access_change_kind::selected);
    REQUIRE(changes[0].id == luil::virtual_list_row_id(u8"files", u8"e"));
}

TEST_CASE("Many selection changes at once invalidate the selection", "[ui][accessibility][multi-select]")
{
    std::vector<std::u8string> everything {};
    for (const luil::virtual_list_item& item : items(22u))
        everything.push_back(item.key);
    const std::vector<luil::access_change> changes { diff({}, everything, 22u) };
    REQUIRE(changes.size() == 1u);
    REQUIRE(changes[0].kind == luil::access_change_kind::selection_invalidated);
    REQUIRE(changes[0].id == luil::ui_element_id { luil::ui_element_kind::virtual_list, u8"files" });
}

TEST_CASE("Selecting all of a large list through a selection view costs about the same as selecting nothing", "[ui][accessibility][multi-select][large-selection]")
{
    // 10만 줄(20px) 목록의 창은 400px(20줄)이다.
    constexpr std::size_t total { 100000 };
    auto model { std::make_shared<std::vector<luil::virtual_list_item>>() };
    model->reserve(total);
    for (std::size_t index = 0; index < total; ++index)
    {
        const std::string digits { std::to_string(index) };
        const std::u8string key { u8"k" + std::u8string { digits.begin(), digits.end() } };
        model->push_back({ key, key });
    }
    const std::shared_ptr<const std::vector<luil::virtual_list_item>> shared { model };
    const auto key_of = [](const std::size_t index) {
        const std::string digits { std::to_string(index) };
        return u8"k" + std::u8string { digits.begin(), digits.end() };
    };
    // 묻는 횟수를 세는 view다.
    const auto counted = [](luil::virtual_list_selection_view view, const std::shared_ptr<std::size_t>& calls) {
        view.contains = [inner = std::move(view.contains), calls](const std::u8string& key) {
            ++*calls;
            return inner(key);
        };
        return view;
    };
    const auto make = [&shared](std::optional<luil::virtual_list_selection_view> view, const float scroll) {
        luil::virtual_list_config config {};
        config.owner = u8"files";
        config.row_height = 20.0f;
        config.shared_items = shared;
        config.multiple_selection = true;
        config.selection_view = std::move(view);
        config.scroll_offset = scroll;
        config.scroll = [](const float) { return luil::input_action {}; };
        config.pick = [](const std::u8string& key, const luil::ui_action_context&) { return luil::make_app_action(pick_intent { key }); };
        return luil::make_arranged_tree(std::make_unique<luil::virtual_list_element>(std::move(config)), { 0.0f, 0.0f, 200.0f, 400.0f }, 1.0f);
    };
    const auto list_of = [](const luil::ui_tree& tree) -> const luil::virtual_list_element& {
        return static_cast<const luil::virtual_list_element&>(*tree.find({ luil::ui_element_kind::virtual_list, u8"files" }));
    };

    SECTION("모두 고름은 창 곁에서 상한을 채우고 멈춘다")
    {
        // k50010만 뺀 모두 고름이다. 가운데로 흘려 위아래 모두 창 밖이 있다.
        auto excluded { std::make_shared<std::unordered_set<std::u8string>>() };
        excluded->insert(key_of(50010));
        const auto calls { std::make_shared<std::size_t>(0u) };
        const luil::ui_tree tree { make(counted(luil::virtual_list_selection_all_except(excluded, total), calls), 50000.0f * 20.0f) };
        // 창의 20여 줄과 창 밖 상한(64)만큼 묻는다. 모델 크기(10만)와 무관하다.
        REQUIRE(*calls <= 3u * (25u + luil::virtual_list_offscreen_selection_limit));

        // 선택 읽기는 창(과 앞뒤 여유 줄) 안의 고른 행과 창 밖의 가까운 64줄이다. 뺀 키는 골라지지 않았다.
        std::vector<std::u8string> keys {};
        for (const luil::ui_element* const item : luil::access_selected_items(list_of(tree)))
            keys.push_back(item->id().owner.substr(item->id().owner.find(u8'\u001f') + 1u));
        REQUIRE(keys.size() >= 20u + luil::virtual_list_offscreen_selection_limit - 2u);
        REQUIRE(keys.size() <= 30u + luil::virtual_list_offscreen_selection_limit);
        REQUIRE(std::find(keys.begin(), keys.end(), key_of(50010)) == keys.end());
        REQUIRE(std::find(keys.begin(), keys.end(), key_of(49999)) != keys.end());
        REQUIRE(std::find(keys.begin(), keys.end(), key_of(50030)) != keys.end());

        // 모델이 답하는 선택 읽기(UIA GetSelection)는 고른 것 전부다. 질의마다 한 번 묻는다.
        *calls = 0u;
        const std::vector<std::size_t> indices { list_of(tree).access_selected_indices() };
        REQUIRE(indices.size() == total - 1u);
        REQUIRE(*calls == total);
        // 항목 물음도 그 키 하나만 묻는다 (선택 크기를 훑지 않는다).
        *calls = 0u;
        REQUIRE(list_of(tree).access_item_probe(99999u)->accessibility().selected == true);
        REQUIRE(list_of(tree).access_item_probe(50010u)->accessibility().selected == false);
        REQUIRE(*calls <= 2u);
    }

    SECTION("고른 것이 없으면 묻지 않는다")
    {
        const auto calls { std::make_shared<std::size_t>(0u) };
        const luil::ui_tree tree { make(counted(luil::virtual_list_selection_of(std::make_shared<std::unordered_set<std::u8string>>()), calls), 0.0f) };
        REQUIRE(*calls == 0u);
        REQUIRE(luil::access_selected_items(list_of(tree)).empty());
        REQUIRE(list_of(tree).access_selected_indices().empty());
    }

    SECTION("멀리 하나만 고른 선택도 창 밖 행으로 지어진다")
    {
        auto keys { std::make_shared<std::unordered_set<std::u8string>>() };
        keys->insert(key_of(99990));
        const luil::ui_tree tree { make(luil::virtual_list_selection_of(keys), 0.0f) };
        const std::vector<const luil::ui_element*> read { luil::access_selected_items(list_of(tree)) };
        REQUIRE(read.size() == 1u);
        REQUIRE(read.front()->id() == luil::virtual_list_row_id(u8"files", key_of(99990)));
    }
}

TEST_CASE("The Ctrl pick fallback preserves assistive origin and focus", "[ui][accessibility][multi-select][action-origin]")
{
    luil::virtual_list_config config {};
    config.owner = u8"files";
    config.row_height = 20.0f;
    config.items = items(3u);
    config.multiple_selection = true;
    config.selection = { u8"a" };
    config.pick = [](const std::u8string&, const luil::ui_action_context& context) {
        return luil::make_app_action(luil::ui_action_context { context });
    };
    const auto tree { luil::make_arranged_tree(std::make_unique<luil::virtual_list_element>(std::move(config)), { 0.0f, 0.0f, 200.0f, 200.0f }, 1.0f) };
    const auto check_pick = [&tree](const std::u8string& key, const luil::access_command command) {
        auto change { request(command) };
        change.focused = { luil::ui_element_kind::virtual_list, u8"files" };
        const auto picked { intent_of<luil::ui_action_context>(luil::plan_access_request(row(tree, key), change)) };
        REQUIRE(picked.has_value());
        REQUIRE(picked->control);
        CHECK(picked->origin == luil::action_origin::assistive_technology);
        CHECK(picked->focused == change.focused);
        CHECK(picked->element == luil::virtual_list_row_id(u8"files", key));
    };
    check_pick(u8"b", luil::access_command::add_to_selection);
    check_pick(u8"a", luil::access_command::remove_from_selection);
}

TEST_CASE("An overlapping visible selection avoids a full model scan", "[ui][accessibility][multi-select][large-selection]")
{
    luil::virtual_list_config config {};
    config.owner = u8"files";
    config.row_height = 20.0f;
    auto model { std::make_shared<std::vector<luil::virtual_list_item>>() };
    model->reserve(100000u);
    for (int index = 0; index < 100000; ++index)
    {
        const auto digits { std::to_string(index) };
        const std::u8string key { digits.begin(), digits.end() };
        model->push_back({ key, key });
    }
    config.shared_items = model;
    config.multiple_selection = true;
    std::size_t calls { 0u };
    config.selection_view = luil::virtual_list_selection_view {
        [&calls](const std::u8string& key) {
            ++calls;
            return key == u8"0";
        }
        , 1u
    };
    const auto read = [&config, &calls](const std::u8string& selected) {
        calls = 0u;
        config.selected = selected;
        const auto tree { luil::make_arranged_tree(std::make_unique<luil::virtual_list_element>(config), { 0.0f, 0.0f, 200.0f, 400.0f }, 1.0f) };
        REQUIRE(tree.root() != nullptr);
        CHECK(calls < 300u);
        return luil::access_selected_items(*tree.root()).size();
    };
    CHECK(read(u8"0") == 1u);
    CHECK(read(u8"gone") == 1u);
    // 겹치지 않는 단일 키는 실제로 창 밖에 있어도 함께 읽힌다.
    config.cursor = u8"0";
    CHECK(read(u8"60") == 2u);
}

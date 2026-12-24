#include "luil/ui/combo_box_element.h"
#include "luil/ui/ui_interaction.h"
#include "luil/ui/ui_tree.h"
#include "luil/ui/virtual_list_element.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {
    // 콤보와 그 뒤의 자리를 담는 뿌리이자, 누를 수 있는 자리(Tab의 자리)다. 배치는 시험이 직접 한다.
    class focus_box final : public luil::ui_element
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

    [[nodiscard]] std::unique_ptr<focus_box> make_stop(std::u8string owner, const float y)
    {
        auto stop { std::make_unique<focus_box>(luil::ui_element_id { luil::application_element_kind(1), std::move(owner) }) };
        stop->arrange({ { 0.0f, y, 200.0f, 24.0f }, 1.0f });
        stop->set_action(luil::ui_trigger::left_click, [](const luil::ui_action_context&) { return std::vector<luil::input_action> {}; });
        return stop;
    }

    // 열림을 닫는 메시지(`set_open(false)`)의 수다.
    [[nodiscard]] int close_count(const std::vector<luil::input_action>& actions)
    {
        int count { 0 };
        for (const luil::input_action& action : actions)
            if (const auto* const message { std::get_if<luil::app_message>(&action) }; message != nullptr && message->get<bool>() != nullptr && *message->get<bool>() == false)
                ++count;
        return count;
    }

    // 콤보 하나와, 있으면 그 아래 자리 하나를 담은 tree다.
    [[nodiscard]] std::shared_ptr<const luil::ui_tree> combo_tree(const bool open, const bool with_next)
    {
        luil::combo_box_config config {};
        config.open = open;
        config.set_open = [](const bool value) { return luil::input_action { luil::app_message { value } }; };
        auto root { std::make_unique<focus_box>(luil::ui_element_id { luil::ui_element_kind::root }) };
        root->arrange({ { 0.0f, 0.0f, 200.0f, 200.0f }, 1.0f });
        auto combo { std::make_unique<luil::combo_box_element>(luil::ui_element_id { luil::application_element_kind(0), u8"repo" }, luil::text_input_view {}, config) };
        combo->arrange({ { 0.0f, 0.0f, 200.0f, 24.0f }, 1.0f });
        root->add(std::move(combo));
        if (with_next)
            root->add(make_stop(u8"next", 40.0f));
        return std::make_shared<const luil::ui_tree>(std::move(root));
    }
}

TEST_CASE("Focus leaving an open combo closes its suggestions once", "[ui][combo][focus]")
{
    luil::interaction_controller controller {};
    controller.set_tree(combo_tree(true, true));
    // 첫 Tab은 콤보의 입력 칸에 선다. 들어오는 것은 떠남이 아니다.
    REQUIRE(close_count(controller.process(luil::key_pressed_event { luil::key_code::tab })) == 0);
    REQUIRE(controller.snapshot().focused == luil::ui_element_id { luil::application_element_kind(0), u8"repo:input" });
    // 입력 칸에서 다음 자리로 나가면 콤보 root의 훅이 한 번 닫는다.
    REQUIRE(close_count(controller.process(luil::key_pressed_event { luil::key_code::tab })) == 1);
    REQUIRE(controller.snapshot().focused == luil::ui_element_id { luil::application_element_kind(1), u8"next" });

    // 창의 비활성화가 거둔 초점은 떠남이 아니다 — Alt+Tab으로 후보가 닫히지 않는다.
    controller.set_tree(combo_tree(true, true));
    static_cast<void>(controller.process(luil::access_focus_event { luil::ui_element_id { luil::application_element_kind(0), u8"repo:input" } }));
    REQUIRE(close_count(controller.process(luil::surface_focus_lost_event {})) == 0);
    REQUIRE(controller.snapshot().focused == luil::ui_element_id {});
}

TEST_CASE("Focus that stays in the combo or a closed combo closes nothing", "[ui][combo][focus]")
{
    // 자리가 입력 칸 하나뿐이면 Tab은 제자리로 돈다. 가지 안에 남은 초점은 떠난 것이 아니다.
    luil::interaction_controller alone {};
    alone.set_tree(combo_tree(true, false));
    REQUIRE(close_count(alone.process(luil::key_pressed_event { luil::key_code::tab })) == 0);
    REQUIRE(close_count(alone.process(luil::key_pressed_event { luil::key_code::tab })) == 0);
    REQUIRE(alone.snapshot().focused == luil::ui_element_id { luil::application_element_kind(0), u8"repo:input" });

    // 닫힌 콤보는 훅을 달지 않는다.
    luil::interaction_controller closed {};
    closed.set_tree(combo_tree(false, true));
    REQUIRE(close_count(closed.process(luil::key_pressed_event { luil::key_code::tab })) == 0);
    REQUIRE(close_count(closed.process(luil::key_pressed_event { luil::key_code::tab })) == 0);
    REQUIRE(closed.snapshot().focused == luil::ui_element_id { luil::application_element_kind(1), u8"next" });
}

TEST_CASE("A combo without a placeholder is named by the name the app gives it", "[ui][combo][accessibility]")
{
    luil::combo_box_element combo { { luil::application_element_kind(0), u8"repo" }, {}, luil::combo_box_config {} };
    combo.set_access_name(u8"저장소");
    REQUIRE(combo.accessibility().role == luil::access_role::combo_box);
    REQUIRE(combo.accessibility().name == u8"저장소");
}

TEST_CASE("Combo navigation and Escape use the candidate and editing state", "[ui][combo]")
{
    luil::combo_box_config config {};
    config.open = true;
    config.suggestions.items = std::make_shared<const std::vector<luil::combo_suggestion>>(
        std::vector<luil::combo_suggestion> { { u8"a", u8"Alpha" }, { u8"b", u8"Beta" } });
    config.move = [](const std::u8string& key) { return luil::input_action { luil::app_message { key } }; };
    config.set_open = [](const bool open) { return luil::input_action { luil::app_message { open } }; };
    luil::combo_box_element combo { { luil::application_element_kind(0), u8"repo" }, {}, config };
    // Home·End는 글 칸의 caret 몫이라 콤보가 받지 않는다. 처음·끝은 Page로 간다.
    REQUIRE(combo.on_key({ luil::key_code::home }).has_value() == false);
    REQUIRE(combo.on_key({ luil::key_code::end }).has_value() == false);
    const auto first { combo.on_key({ luil::key_code::page_up }) };
    const auto last { combo.on_key({ luil::key_code::page_down }) };
    REQUIRE(first->size() == 1u);
    REQUIRE(last->size() == 1u);
    REQUIRE(*std::get<luil::app_message>(first->front()).get<std::u8string>() == u8"a");
    REQUIRE(*std::get<luil::app_message>(last->front()).get<std::u8string>() == u8"b");
    config.suggestions.items = std::make_shared<const std::vector<luil::combo_suggestion>>(
        std::vector<luil::combo_suggestion> { { u8"a", u8"Alpha" }, { u8"b", u8"Beta" }, { u8"c", u8"Disabled", false } });
    luil::combo_box_element paged { { luil::application_element_kind(0), u8"paged" }, {}, config };
    const auto page { paged.on_key({ luil::key_code::page_down }) };
    REQUIRE(*std::get<luil::app_message>(page->front()).get<std::u8string>() == u8"b");
    const auto close { combo.on_key({ luil::key_code::escape }) };
    REQUIRE(*std::get<luil::app_message>(close->front()).get<bool>() == false);
    luil::text_input_view composing {};
    composing.composing = true;
    composing.composition_text = u8"베";
    std::u8string query {};
    config.request_suggestions = [&query](std::uint64_t, const std::u8string& text) { query = text; return luil::input_action {}; };
    luil::combo_box_element ime { { luil::application_element_kind(0), u8"ime" }, composing, config };
    REQUIRE(ime.on_key({ luil::key_code::escape }).has_value() == false);
    static_cast<void>(ime.suggestion_request(1));
    REQUIRE(query == u8"베");
}

TEST_CASE("Combo trusts the answered query and filters only stale candidates", "[ui][combo][async]")
{
    luil::combo_box_config config {};
    config.open = true;
    config.suggestions.query = u8"ab";
    config.suggestions.items = std::make_shared<const std::vector<luil::combo_suggestion>>(
        std::vector<luil::combo_suggestion> { { u8"ab", u8"ab" }, { u8"about", u8"About" } });
    config.move = [](const std::u8string& key) { return luil::input_action { luil::app_message { key } }; };
    luil::text_input_view value {};
    value.text = u8"ab";
    // 원천이 "ab"에 "About"을 돌려줬으면 대소문자가 달라도 그대로 보인다.
    luil::combo_box_element answered { { luil::application_element_kind(0), u8"answered" }, value, config };
    const auto last { answered.on_key({ luil::key_code::page_down }) };
    REQUIRE(*std::get<luil::app_message>(last->front()).get<std::u8string>() == u8"about");
    // 받는 중이면 후보가 앞 질의의 것이라 칸의 글로 다시 거른다.
    config.suggestions.loading = true;
    luil::combo_box_element stale { { luil::application_element_kind(0), u8"stale" }, value, config };
    const auto filtered { stale.on_key({ luil::key_code::page_down }) };
    REQUIRE(*std::get<luil::app_message>(filtered->front()).get<std::u8string>() == u8"ab");
}

TEST_CASE("Combo requests suggestions with the query stored for the token", "[ui][combo][async]")
{
    luil::combo_box_config config {};
    config.suggestions.token = 5;
    config.suggestions.query = u8"ab";
    std::u8string query {};
    config.request_suggestions = [&query](std::uint64_t, const std::u8string& text) { query = text; return luil::input_action {}; };
    luil::text_input_view value {};
    value.text = u8"abc";
    luil::combo_box_element combo { { luil::application_element_kind(0), u8"request" }, value, config };
    static_cast<void>(combo.suggestion_request(5));
    REQUIRE(query == u8"ab");
    static_cast<void>(combo.suggestion_request(6));
    REQUIRE(query == u8"abc");
}

TEST_CASE("Combo reports validation on the input and mirrors it without a second announcement", "[ui][combo][accessibility]")
{
    luil::combo_box_config config {};
    config.validation_message = u8"작성자를 확인하세요";
    config.set_open = [](const bool value) { return luil::input_action { luil::app_message { value } }; };
    luil::combo_box_element combo { { luil::application_element_kind(0), u8"author" }, {}, config };
    const auto& input { *combo.children().front() };
    REQUIRE(input.accessibility().invalid);
    REQUIRE(input.accessibility().error == config.validation_message);
    REQUIRE_FALSE(input.accessibility().mirrors_error);
    REQUIRE(combo.accessibility().invalid);
    REQUIRE(combo.accessibility().error == config.validation_message);
    REQUIRE(combo.accessibility().mirrors_error);
    combo.set_enabled(false);
    combo.arrange({ { 0.0f, 0.0f, 180.0f, 50.0f }, 1.0f });
    REQUIRE_FALSE(input.enabled());
    REQUIRE_FALSE(input.children().front()->enabled());
    combo.set_enabled(true);
    combo.arrange({ { 0.0f, 0.0f, 180.0f, 50.0f }, 1.0f });
    REQUIRE(input.enabled());
    REQUIRE(input.children().front()->enabled());
}

TEST_CASE("Only a manual move in the current query accepts a partial match while loading", "[ui][combo][async]")
{
    luil::combo_box_config config {};
    config.open = true;
    config.allow_custom = false;
    config.highlighted = u8"abc";
    config.suggestions.items = std::make_shared<const std::vector<luil::combo_suggestion>>(std::vector<luil::combo_suggestion> { { u8"abc", u8"abc" } });
    config.select = [](const std::u8string& key) { return luil::input_action { luil::app_message { key } }; };
    config.invalid = [](const std::u8string&) { return luil::input_action { luil::app_message { false } }; };
    luil::text_input_view value {};
    value.text = u8"ab";
    const auto enter = [&]() {
        luil::combo_box_element combo { { luil::application_element_kind(0), u8"pending" }, value, config };
        return combo.on_key({ luil::key_code::enter });
    };
    // 이동을 적지 않는 앱의 강조는 가릴 수 없어 받는 중에도 강조된 후보를 확정한다.
    auto token { luil::begin_combo_query(config.suggestions, value.text) };
    REQUIRE(enter()->size() == 1u);
    // 이동을 적는 앱은 자동 강조를 확정하지 않는다.
    config.suggestions.records_moves = true;
    REQUIRE(enter()->empty());
    REQUIRE(luil::record_combo_move(config.suggestions, token, config.highlighted));
    REQUIRE(enter()->size() == 1u);
    static_cast<void>(luil::begin_combo_query(config.suggestions, value.text));
    REQUIRE_FALSE(luil::record_combo_move(config.suggestions, token, config.highlighted));
    REQUIRE(enter()->empty());
}

TEST_CASE("Combo keeps previous candidates for Enter while suggestions load", "[ui][combo][async]")
{
    luil::combo_box_config config {};
    config.allow_custom = false;
    const auto first { luil::begin_combo_query(config.suggestions, u8"a") };
    REQUIRE(luil::accept_combo_suggestions(config.suggestions, first,
        std::make_shared<const std::vector<luil::combo_suggestion>>(std::vector<luil::combo_suggestion> { { u8"ab", u8"ab" } })));
    static_cast<void>(luil::begin_combo_query(config.suggestions, u8"ab"));
    config.select = [](const std::u8string& key) { return luil::input_action { luil::app_message { key } }; };
    bool invalid { false };
    config.invalid = [&invalid](const std::u8string&) { invalid = true; return luil::input_action {}; };
    luil::text_input_view value {};
    value.text = u8"ab";
    luil::combo_box_element exact { { luil::application_element_kind(0), u8"exact" }, value, config };
    const auto chosen { exact.on_key({ luil::key_code::enter }) };
    REQUIRE(invalid == false);
    REQUIRE(chosen->size() == 1u);
    REQUIRE(*std::get<luil::app_message>(chosen->front()).get<std::u8string>() == u8"ab");
    // 앞 후보에 없는 글도 받는 중에는 틀렸다고 보내지 않는다.
    value.text = u8"zz";
    luil::combo_box_element pending { { luil::application_element_kind(0), u8"pending" }, value, config };
    const auto swallowed { pending.on_key({ luil::key_code::enter }) };
    REQUIRE(swallowed.has_value());
    REQUIRE(swallowed->empty());
    REQUIRE(invalid == false);
}

TEST_CASE("The suggestion popup is as tall as its rows and says when there are none", "[ui][combo]")
{
    const auto suggestions = [](const std::size_t count) {
        std::vector<luil::combo_suggestion> items {};
        for (std::size_t index { 0 }; index < count; ++index)
            items.push_back({ std::u8string(index + 1u, u8'a'), std::u8string(index + 1u, u8'a') });
        return std::make_shared<const std::vector<luil::combo_suggestion>>(std::move(items));
    };
    const auto popup_of = [](const luil::combo_box_config& config) {
        luil::combo_box_element combo { { luil::application_element_kind(0), u8"repo" }, {}, config };
        combo.arrange({ { 0.0f, 0.0f, 200.0f, 24.0f }, 1.0f });
        return combo.suggestion_popup();
    };
    const luil::ui_element_id empty_row { luil::virtual_list_row_id(u8"repo:suggestions", u8"repo:suggestions:empty") };

    luil::combo_box_config config {};
    config.open = true;
    config.popup_height = 100.0f;
    config.suggestions.items = suggestions(1);
    REQUIRE(popup_of(config).height == 24.0f);
    config.suggestions.items = suggestions(3);
    REQUIRE(popup_of(config).height == 72.0f);
    // 상한을 넘는 후보는 흘린다.
    config.suggestions.items = suggestions(10);
    REQUIRE(popup_of(config).height == 100.0f);

    // 다 받았는데 없으면 고를 수 없는 줄이 그것을 알린다. 글을 주지 않았으면 기본 문구다.
    config.suggestions.items = suggestions(0);
    const auto require_row = [&popup_of, &empty_row](const luil::combo_box_config& shown, const std::u8string_view name) {
        const luil::ui_popup popup { popup_of(shown) };
        REQUIRE(popup.height == 24.0f);
        REQUIRE(popup.tree != nullptr);
        const luil::ui_element* const row { popup.tree->find(empty_row) };
        REQUIRE(row != nullptr);
        REQUIRE(row->enabled() == false);
        REQUIRE(row->accessibility().name == name);
    };
    require_row(config, u8"결과 없음");
    config.empty_label = u8"저장소 없음";
    require_row(config, u8"저장소 없음");

    // 줄을 끄면 popup이 서지 않는다.
    config.show_empty_row = false;
    REQUIRE(popup_of(config).height == 0.0f);
    REQUIRE(popup_of(config).tree == nullptr);
    config.show_empty_row = true;

    // 후보를 한 번도 받지 않았으면 기본 문구로 없다고 말하지 않는다. 앱이 준 글은 선다.
    config.suggestions.items = nullptr;
    require_row(config, u8"저장소 없음");
    config.empty_label.clear();
    REQUIRE(popup_of(config).height == 0.0f);
    config.suggestions.items = suggestions(0);

    // 받는 중에는 진행 표시만 서고 없다고 말하지 않는다.
    config.suggestions.loading = true;
    const luil::ui_popup loading { popup_of(config) };
    REQUIRE(loading.height == 24.0f);
    REQUIRE(loading.tree != nullptr);
    REQUIRE(loading.tree->find(empty_row) == nullptr);
}

TEST_CASE("The loading indicator of the suggestions is named in the default language unless the app names it", "[ui][combo][default-text]")
{
    // 받는 중 표시가 popup tree에 선 자리의 접근 이름을 읽는다. 없으면 빈 글이 아니라 표시 자체가 없는 것이다.
    const auto loading_name = [](const luil::combo_box_config& config) -> std::optional<std::u8string> {
        luil::combo_box_element combo { { luil::application_element_kind(0), u8"repo" }, {}, config };
        combo.arrange({ { 0.0f, 0.0f, 200.0f, 24.0f }, 1.0f });
        const luil::ui_popup popup { combo.suggestion_popup() };
        // 닫혀 있으면 popup에 tree가 없다.
        if (popup.tree == nullptr)
            return std::nullopt;
        const luil::ui_element* const loading { popup.tree->find({ luil::ui_element_kind::none, u8"repo:suggestions:loading" }) };
        if (loading == nullptr)
            return std::nullopt;
        REQUIRE(loading->accessibility().role == luil::access_role::progress);
        return loading->accessibility().name;
    };

    luil::combo_box_config config {};
    config.open = true;
    config.suggestions.loading = true;
    REQUIRE(loading_name(config) == std::u8string { u8"추천 항목을 불러오는 중" });

    // 영어 앱은 칸을 채운다.
    config.loading_name = u8"Loading suggestions";
    REQUIRE(loading_name(config) == std::u8string { u8"Loading suggestions" });

    // 다 받았거나 닫혀 있으면 표시가 서지 않는다. 칸을 채워도 마찬가지다.
    config.suggestions.loading = false;
    REQUIRE(loading_name(config).has_value() == false);
    config.suggestions.loading = true;
    config.open = false;
    REQUIRE(loading_name(config).has_value() == false);
}

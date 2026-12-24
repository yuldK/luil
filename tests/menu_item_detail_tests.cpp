#include "luil/ui/accessibility.h"
#include "luil/ui/app_message.h"
#include "luil/ui/menu_bar_element.h"
#include "luil/ui/menu_element.h"
#include "luil/ui/ui_interaction.h"
#include "luil/ui/ui_tree.h"

#include "desktop_controls.h"
#include "raster_probe.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

// 메뉴 항목의 표현력이다: 표식과 아이콘을 함께 두는 칸, 일부 켜짐, 설명 줄, 묶음 제목, 오른쪽 글의 뜻.
namespace {
    using luil_test::desktop_metrics;
    using luil_test::desktop_slot;

    struct select_intent
    {
        std::u8string key {};
    };

    // 하위 메뉴를 연 메시지와 막대가 낸 상태 메시지다. 고른 항목(`select_intent`)과 섞이지 않게 따로 둔다.
    struct submenu_intent
    {
        std::u8string key {};
    };

    struct bar_intent
    {
        luil::menu_bar_state state {};
    };

    [[nodiscard]] luil::menu_item_config header(std::u8string key, std::u8string label, const bool separator_above = false)
    {
        luil::menu_item_config item { .key = std::move(key), .label = std::move(label), .separator_above = separator_above };
        item.kind = luil::menu_item_kind::header;
        return item;
    }

    // 제목 "최근 항목" 아래 둘, 구분선 뒤 제목 "보기" 아래 체크 둘(하나는 일부 켜짐, 하나는 꺼짐과 설명)이다.
    [[nodiscard]] luil::menu_config make_config()
    {
        luil::menu_config config {};
        config.owner = u8"menu";
        config.items.push_back(header(u8"recent", u8"최근 항목"));
        config.items.push_back({ .key = u8"a", .label = u8"a.txt", .access_key = U'A' });
        config.items.push_back({ .key = u8"b", .label = u8"b.txt", .shortcut_text = u8"12개 · 1.2 GB", .trailing_kind = luil::menu_trailing_kind::detail });
        config.items.push_back(header(u8"view", u8"보기", true));
        luil::menu_item_config all { .key = u8"all", .label = u8"모두 선택", .icon = 0xEA60, .kind = luil::menu_item_kind::check, .shortcut_text = u8"Ctrl+A", .mixed = true };
        config.items.push_back(std::move(all));
        luil::menu_item_config locked { .key = u8"locked", .label = u8"잠긴 열", .enabled = false, .kind = luil::menu_item_kind::check, .checked = true };
        locked.description = u8"먼저 폴더를 열어야 합니다";
        config.items.push_back(std::move(locked));
        config.select = [](const std::u8string& key) { return luil::input_action { luil::app_message { select_intent { key } } }; };
        return config;
    }

    [[nodiscard]] std::shared_ptr<const luil::ui_tree> make_tree(luil::menu_config config, const float scale = 1.0f)
    {
        const float height { luil::menu_element::height_for(config, desktop_metrics()) };
        return std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::make_unique<luil::menu_element>(std::move(config)), { 0.0f, 0.0f, 220.0f * scale, height * scale }, scale, {}, &desktop_metrics()));
    }

    class menu_policy final : public luil::interaction_policy
    {
    public:
        [[nodiscard]] std::optional<luil::menu_kinds> menu() const override
        {
            return luil::menu_kinds { luil::ui_element_kind::menu, luil::ui_element_kind::menu_item };
        }
    };

    [[nodiscard]] luil::ui_element_id item(std::u8string key)
    {
        return { luil::ui_element_kind::menu_item, std::move(key) };
    }

    [[nodiscard]] std::vector<luil::input_action> key(luil::interaction_controller& controller, const luil::key_code code, const int ms)
    {
        luil::key_pressed_event event { code };
        event.time = std::chrono::steady_clock::time_point {} + std::chrono::milliseconds { ms };
        return controller.process(event);
    }

    // 액션 목록에서 고른 항목의 키다. 고른 것이 없으면 nullopt다.
    [[nodiscard]] std::optional<std::u8string> picked(const std::vector<luil::input_action>& actions)
    {
        for (const luil::input_action& action : actions)
            if (const auto* const message { std::get_if<luil::app_message>(&action) }; message != nullptr)
                if (const auto* const intent { message->get<select_intent>() }; intent != nullptr)
                    return intent->key;
        return std::nullopt;
    }
} // namespace

TEST_CASE("A menu header is a plain caption that keyboard navigation skips", "[ui][menu][menu-detail]")
{
    const auto tree { make_tree(make_config()) };
    const luil::ui_element* const caption { tree->find({ luil::ui_element_kind::menu_header, u8"recent" }) };
    REQUIRE(caption != nullptr);
    REQUIRE(tree->find(item(u8"recent")) == nullptr);
    // 누르지 않는 글이다. 흐리지 않고(꺼진 것이 아니다) 보조 기술에는 이름만 있는 글이다.
    REQUIRE(caption->action(luil::ui_trigger::left_click) == nullptr);
    REQUIRE(caption->enabled());
    REQUIRE(caption->accessibility().role == luil::access_role::static_text);
    REQUIRE(caption->accessibility().name == u8"최근 항목");
    REQUIRE(tree->hit_test(30.0f, caption->bounds().y + 5.0f)->id().kind == luil::ui_element_kind::menu);

    // ↓는 첫 고를 수 있는 항목에 서고, 제목을 건너뛴다. 위로 올라가도 제목에 서지 않는다.
    menu_policy policy {};
    luil::interaction_controller controller { &policy };
    controller.set_tree(tree);
    static_cast<void>(key(controller, luil::key_code::arrow_down, 0));
    REQUIRE(controller.snapshot().menu_highlight == item(u8"a"));
    static_cast<void>(key(controller, luil::key_code::arrow_up, 10));
    REQUIRE(controller.snapshot().menu_highlight == item(u8"a"));
    static_cast<void>(key(controller, luil::key_code::arrow_down, 20));
    static_cast<void>(key(controller, luil::key_code::arrow_down, 30));
    REQUIRE(controller.snapshot().menu_highlight == item(u8"all"));
    // 꺼진 항목도 지금처럼 건너뛴다. 끝에서는 제자리다.
    static_cast<void>(key(controller, luil::key_code::arrow_down, 40));
    REQUIRE(controller.snapshot().menu_highlight == item(u8"all"));

    REQUIRE(luil::menu_item_selectable(header(u8"x", u8"x")) == false);
}

TEST_CASE("A mixed check reads as partly on and the trailing text tells a shortcut from a detail", "[ui][menu][menu-detail][accessibility]")
{
    const auto tree { make_tree(make_config()) };
    const luil::access_info all { luil::access_info_of(*tree->find(item(u8"all"))) };
    REQUIRE(all.checked == false);
    REQUIRE(all.mixed);
    REQUIRE(all.accelerator_key == u8"Ctrl+A");
    REQUIRE(all.help.empty());

    // 부가 정보는 단축키가 아니라 도움말이다.
    const luil::access_info b { luil::access_info_of(*tree->find(item(u8"b"))) };
    REQUIRE(b.accelerator_key.empty());
    REQUIRE(b.help == u8"12개 · 1.2 GB");

    // 설명 줄은 꺼진 항목에서도 도움말이다.
    const luil::access_info locked { luil::access_info_of(*tree->find(item(u8"locked"))) };
    REQUIRE(locked.enabled == false);
    REQUIRE(locked.help == u8"먼저 폴더를 열어야 합니다");
    REQUIRE(locked.checked == true);
    REQUIRE_FALSE(locked.mixed);

    // 단축키도 부가 정보도 없으면 둘 다 비어 있다.
    const luil::access_info a { luil::access_info_of(*tree->find(item(u8"a"))) };
    REQUIRE(a.accelerator_key.empty());
    REQUIRE(a.help.empty());
}

TEST_CASE("A description line raises its row and the menu height, layout and width agree", "[ui][menu][menu-detail]")
{
    const luil::menu_config config { make_config() };
    const float row { luil::menu_item_height };
    const float described { row + luil::menu_description_height };
    REQUIRE(luil::menu_item_height_for(config.items[5], desktop_metrics()) == described);
    REQUIRE(luil::menu_item_height_for(config.items[1], desktop_metrics()) == row);
    // 제목에 설명을 달아도 줄은 늘지 않는다 (제목에는 설명이 없다).
    luil::menu_item_config titled { header(u8"t", u8"t") };
    titled.description = u8"쓰지 않는다";
    REQUIRE(luil::menu_item_height_for(titled, desktop_metrics()) == row);
    REQUIRE(luil::menu_element::height_for(config, desktop_metrics()) == 2.0f * luil::menu_padding + 5.0f * row + described + luil::menu_separator_height);

    for (const float scale : { 1.0f, 1.5f, 2.0f })
    {
        const auto tree { make_tree(make_config(), scale) };
        const luil::ui_element* const locked { tree->find(item(u8"locked")) };
        REQUIRE(locked->bounds().height == described * scale);
        // 마지막 항목의 끝이 메뉴의 아래 여백에 닿는다 — 높이와 배치가 같은 값을 쓴다.
        REQUIRE(std::abs(locked->bounds().y + locked->bounds().height - (luil::menu_element::height_for(config, desktop_metrics()) - luil::menu_padding) * scale) < 0.01f);
    }

    // 폭은 설명 줄도 담는다. 한 글자 10 폭의 측정기에서 가장 긴 것은 설명이다.
    const luil::text_measurer measure { [](const std::u8string_view text, float) { return static_cast<float>(text.size()) * 10.0f; } };
    const float description { static_cast<float>(std::u8string_view { u8"먼저 폴더를 열어야 합니다" }.size()) * 10.0f };
    REQUIRE(luil::menu_element::width_for(config, measure) == description + 2.0f * luil::menu_padding + 16.0f + luil::menu_mark_column);
}

TEST_CASE("A separate mark column widens the menu by one column and keeps every text start aligned", "[ui][menu][menu-detail]")
{
    luil::menu_config config {};
    config.items.push_back({ .key = u8"open", .label = u8"Open", .icon = 0xEA60 });
    config.items.push_back({ .key = u8"grid", .label = u8"Grid", .icon = 0xEA61, .kind = luil::menu_item_kind::radio, .checked = true });
    const luil::text_measurer measure { [](const std::u8string_view text, float) { return static_cast<float>(text.size()) * 10.0f; } };
    const float single { luil::menu_element::width_for(config, measure) };
    config.separate_mark_column = true;
    REQUIRE(luil::menu_element::width_for(config, measure) == single + luil::menu_mark_column);

    // 라디오의 점은 두 구성 모두 첫 칸에 선다 (배율 2의 물리 픽셀). 칸을 따로 두어도 표식 자리는 그대로다.
    for (const bool separate : { false, true })
    {
        config.separate_mark_column = separate;
        const luil::ui_color_palette palette { luil::color_palette_for(luil::color_theme::dark) };
        luil::testing::raster_frame frame { 480, 160, palette };
        const auto tree { std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::make_unique<luil::menu_element>(config), { 0.0f, 0.0f, 480.0f, 160.0f }, 2.0f)) };
        frame.draw(*tree, {});
        const luil::rect_f radio { tree->find(item(u8"grid"))->bounds() };
        // 점의 가운데: 항목 왼쪽 + 여백 8 + 8 (논리), 줄 가운데.
        const int x { static_cast<int>(radio.x + 16.0f * 2.0f) };
        const int y { static_cast<int>(radio.y + radio.height / 2.0f) };
        REQUIRE(frame.pixel_at(x, y) == palette.primary_foreground);
        // 다음 칸(아이콘 칸)의 가운데에는 점이 없다.
        REQUIRE(frame.pixel_at(x + static_cast<int>(luil::menu_mark_column * 2.0f), y) != palette.primary_foreground);
    }
}

TEST_CASE("Access keys and the default key never pick a menu header", "[ui][menu][menu-detail]")
{
    // 제목 "최근 항목"에 그 아래 항목 a와 같은 접근 키 A를 주고 기본 항목으로도 세운다. 하위 메뉴까지 달아, 제목이 고를 수
    // 있는 항목으로 세어지면 어느 길에서든 드러나게 한다.
    luil::menu_config config { make_config() };
    config.items[0].access_key = U'A';
    config.items[0].children.push_back({ .key = u8"child", .label = u8"child.txt" });
    config.open_submenu = [](const std::u8string& key) { return luil::input_action { luil::app_message { submenu_intent { key } } }; };
    config.default_key = u8"recent";
    const auto tree { make_tree(config) };
    const luil::menu_element* const menu { static_cast<const luil::menu_element*>(tree->find({ luil::ui_element_kind::menu, u8"menu" })) };
    REQUIRE(menu != nullptr);
    // 자식을 달고 여는 메시지가 있어도 제목은 하위 메뉴를 열지 않는다.
    REQUIRE_FALSE(menu->has_submenu(u8"recent"));

    // 기본 항목이 제목이면 강조 없는 Enter는 아무것도 고르지 않는다. 제목은 메뉴 항목 kind가 아니라 Enter가 찾지 못한다.
    menu_policy policy {};
    luil::interaction_controller controller { &policy };
    controller.set_tree(tree);
    REQUIRE(key(controller, luil::key_code::enter, 0).empty());
    REQUIRE(controller.snapshot().menu_highlight == luil::ui_element_id {});
    // 같은 Enter가 고를 수 있는 기본 항목은 고른다 — 위의 빈 답은 Enter가 닿지 않아서가 아니다.
    luil::menu_config plain { config };
    plain.default_key = u8"a";
    luil::interaction_controller defaulted { &policy };
    defaulted.set_tree(make_tree(std::move(plain)));
    const std::vector<luil::input_action> entered { key(defaulted, luil::key_code::enter, 0) };
    REQUIRE(entered.size() == 1u);
    REQUIRE(picked(entered) == u8"a");

    // 접근 키는 메뉴 막대가 선 동안(`menu_keys`)만 받는다. 막대를 주 tree에, 메뉴를 그 막대 항목의 popup 표면에 세운다.
    //  - 포인터로 연 막대다. 키보드로 연 막대는 첫 항목을 미리 강조해, 아래의 강조 단언이 접근 키의 것인지 가릴 수 없다.
    luil::menu_bar_config bar {};
    bar.owner = u8"bar";
    bar.items = { { .key = u8"menu", .label = u8"Menu" } };
    bar.state = { u8"menu", true, false };
    bar.set_state = [](const luil::menu_bar_state& next) { return luil::input_action { luil::app_message { bar_intent { next } } }; };
    luil::interaction_controller barred { &policy };
    barred.set_tree(std::make_shared<const luil::ui_tree>(
        luil::make_arranged_tree(std::make_unique<luil::menu_bar_element>(std::move(bar)), { 0.0f, 0.0f, 300.0f, luil::menu_bar_height }, 1.0f)));
    barred.set_surface_trees({ { u8"popup", tree } });
    REQUIRE(barred.snapshot().menu_keys);
    REQUIRE(barred.snapshot().menu_highlight == luil::ui_element_id {});
    // A를 누르면 a 하나만 맞아 바로 실행한다. 제목까지 세면 맞는 것이 둘이라 실행하지 않고 강조만 제목으로 옮긴다.
    const std::vector<luil::input_action> pressed { key(barred, luil::key_code::key_a, 0) };
    REQUIRE(pressed.size() == 1u);
    REQUIRE(picked(pressed) == u8"a");
    REQUIRE(barred.snapshot().menu_highlight == item(u8"a"));
}

TEST_CASE("A highlight whose item leaves the menu points at what Enter runs", "[ui][menu][menu-detail][highlight]")
{
    // 질의로 거르는 명령 팔레트의 모양이다. 논리 초점은 주 표면에 남고 메뉴는 popup 표면에 선다.
    //  - 기본 항목은 거른 결과의 첫 항목이다.
    const auto filtered = [](const std::vector<std::u8string>& keys, const bool with_default = true) {
        luil::menu_config config {};
        config.owner = u8"menu";
        for (const std::u8string& value : keys)
            config.items.push_back({ .key = value, .label = value });
        if (with_default)
            config.default_key = keys.front();
        config.select = [](const std::u8string& picked_key) { return luil::input_action { luil::app_message { select_intent { picked_key } } }; };
        return make_tree(std::move(config));
    };
    menu_policy policy {};
    luil::interaction_controller controller { &policy };
    std::shared_ptr<const luil::ui_tree> popup {};
    const auto publish = [&](std::shared_ptr<const luil::ui_tree> tree) {
        popup = std::move(tree);
        controller.set_surface_trees({ { u8"popup", popup } });
    };
    // 화면 읽기가 읽을 자리다.
    const auto announced = [&] { return luil::access_announced_focus(*popup, controller.snapshot()); };

    publish(filtered({ u8"a", u8"b", u8"c" }));
    static_cast<void>(key(controller, luil::key_code::arrow_down, 0));
    static_cast<void>(key(controller, luil::key_code::arrow_down, 1));
    REQUIRE(controller.snapshot().menu_highlight == item(u8"b"));

    // 강조한 항목이 걸러졌다. 화면이 강조처럼 그리는 기본 항목을 읽는다.
    publish(filtered({ u8"a", u8"c" }));
    REQUIRE(controller.snapshot().menu_highlight == item(u8"a"));
    REQUIRE(announced() == item(u8"a"));

    // 옮긴 강조는 기본 항목을 따라간다. 좁혔다 넓혀도 Enter가 고를 것이 같다.
    publish(filtered({ u8"c" }));
    REQUIRE(announced() == item(u8"c"));
    publish(filtered({ u8"a", u8"c" }));
    REQUIRE(announced() == item(u8"a"));
    REQUIRE(picked(key(controller, luil::key_code::enter, 2)) == u8"a");

    // 사람이 다시 옮긴 강조는 기본 항목을 따라가지 않는다.
    static_cast<void>(key(controller, luil::key_code::arrow_down, 3));
    REQUIRE(controller.snapshot().menu_highlight == item(u8"c"));
    publish(filtered({ u8"a", u8"b", u8"c" }));
    REQUIRE(controller.snapshot().menu_highlight == item(u8"c"));
    REQUIRE(picked(key(controller, luil::key_code::enter, 4)) == u8"c");

    // 기본 항목이 없는 메뉴는 강조를 지운다. Enter는 아무것도 고르지 않는다.
    publish(filtered({ u8"a", u8"b" }, false));
    REQUIRE(controller.snapshot().menu_highlight == luil::ui_element_id {});
    REQUIRE(announced() == luil::ui_element_id {});
    REQUIRE_FALSE(picked(key(controller, luil::key_code::enter, 5)).has_value());
}

TEST_CASE("A menu separator covers whole physical rows at every scale", "[ui][menu][raster][menu-separator]")
{
    for (const float scale : { 1.0f, 1.25f, 1.5f, 2.0f })
    {
        CAPTURE(scale);
        luil::menu_config config {};
        config.owner = u8"menu";
        config.items.push_back({ .key = u8"a", .label = u8"" });
        config.items.push_back({ .key = u8"b", .label = u8"", .separator_above = true });
        const auto tree { make_tree(std::move(config), scale) };
        const luil::ui_element* const b { tree->find({ luil::ui_element_kind::menu_item, u8"b" }) };
        REQUIRE(b != nullptr);
        luil::testing::raster_frame frame { static_cast<int>(std::ceil(220.0f * scale)), static_cast<int>(std::ceil(b->bounds().y + b->bounds().height)) + 2,
            luil::color_palette_for(luil::color_theme::dark), scale
        };
        frame.draw(*tree, {});
        // 구분선 줄(논리 9)의 위 끝은 바탕이다. 그 줄 안에서 바탕과 다른 픽셀 줄을 센다.
        const int x { static_cast<int>(110.0f * scale) };
        const int top { static_cast<int>(std::ceil(b->bounds().y - luil::menu_separator_height * scale)) };
        const luil::ui_color background { frame.pixel_at(x, top) };
        std::vector<luil::ui_color> rows {};
        for (int y = top; y < static_cast<int>(b->bounds().y); ++y)
            if (frame.pixel_at(x, y) != background)
                rows.push_back(frame.pixel_at(x, y));
        REQUIRE(rows.size() == static_cast<std::size_t>(std::max(1.0f, std::round(scale))));
        // 반쯤 덮인 줄이 없다 — 모든 줄이 같은 색이다.
        for (const luil::ui_color color : rows)
            REQUIRE(color == rows.front());
    }
}

TEST_CASE("Existing positional initializers keep their distance and shortcut", "[ui][menu][compatibility]")
{
    const luil::interaction_config config { std::chrono::milliseconds { 520 }, 3.0f, 7.0f };
    REQUIRE(config.drag_start_distance == 7.0f);
    REQUIRE(config.double_click_with_modifiers);
    const luil::menu_item_config item { u8"open", u8"Open", 0, true, false, luil::menu_item_kind::action, false, u8"Ctrl+O", {}, U'O' };
    REQUIRE(item.shortcut_text == u8"Ctrl+O");
    REQUIRE(item.access_key == U'O');
    REQUIRE_FALSE(item.mixed);
}

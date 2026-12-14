#include "host/key_mapping.h"

#include "luil/ui/accessibility.h"
#include "luil/ui/app_message.h"
#include "luil/ui/button_element.h"
#include "luil/ui/commands.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_interaction.h"
#include "luil/ui/ui_tree.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

// 아이콘 토글의 켜짐 상태와, 보조 기술·메뉴 키로 여는 컨텍스트 메뉴다.
namespace {
    constexpr luil::ui_element_kind kind_panel { luil::application_element_kind(0) };
    constexpr luil::ui_element_kind kind_row { luil::application_element_kind(1) };
    constexpr luil::ui_element_kind kind_part { luil::application_element_kind(2) };

    struct opened
    {
        std::u8string name {};
        float x { 0.0f };
        float y { 0.0f };
    };

    class panel final : public luil::ui_element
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

    [[nodiscard]] luil::ui_action message(std::u8string name)
    {
        return [name = std::move(name)](const luil::ui_action_context& context) -> std::vector<luil::input_action> {
            return { luil::make_app_action(opened { name, context.x, context.y }) };
        };
    }

    [[nodiscard]] const opened* opened_of(const std::optional<std::vector<luil::input_action>>& actions)
    {
        if (actions.has_value() == false || actions->size() != 1u)
            return nullptr;
        const auto* const value { std::get_if<luil::app_message>(&actions->front()) };
        return value != nullptr ? value->get<opened>() : nullptr;
    }

    // 행 (0,0)–(200,40) 안에 초점을 받는 부품 단추가 있다. 행만 컨텍스트 메뉴를 든다.
    [[nodiscard]] std::shared_ptr<const luil::ui_tree> make_tree()
    {
        auto root { std::make_unique<panel>(luil::ui_element_id { kind_panel }) };
        root->arrange({ { 0.0f, 0.0f, 400.0f, 400.0f }, 1.0f });
        auto row { std::make_unique<panel>(luil::ui_element_id { kind_row, u8"row" }) };
        row->arrange({ { 0.0f, 0.0f, 200.0f, 40.0f }, 1.0f });
        row->set_action(luil::ui_trigger::left_click, message(u8"click"));
        row->set_action(luil::ui_trigger::right_click, message(u8"menu"));
        auto part { std::make_unique<panel>(luil::ui_element_id { kind_part, u8"part" }) };
        part->arrange({ { 150.0f, 10.0f, 20.0f, 20.0f }, 1.0f });
        part->set_action(luil::ui_trigger::left_click, message(u8"part"));
        row->add(std::move(part));
        root->add(std::move(row));
        return std::make_shared<const luil::ui_tree>(std::move(root));
    }

    [[nodiscard]] std::chrono::steady_clock::time_point at(const int milliseconds)
    {
        return std::chrono::steady_clock::time_point {} + std::chrono::milliseconds { milliseconds };
    }
} // namespace

TEST_CASE("An icon toggle reports its on and off state only when marked as a toggle", "[ui][accessibility][context-menu]")
{
    const auto make = [](const bool toggle, const bool active) {
        luil::button_config config {};
        config.glyph = 0xEA60;
        config.toggle = toggle;
        config.active = active;
        auto button { std::make_unique<luil::button_element>(luil::ui_element_id { kind_part, u8"bold" }, std::move(config)) };
        button->set_tooltip(u8"굵게");
        button->set_action(luil::ui_trigger::left_click, message(u8"bold"));
        return button;
    };

    const auto on { make(true, true) };
    luil::access_info info { on->accessibility() };
    REQUIRE(info.role == luil::access_role::button);
    REQUIRE(info.name == u8"굵게");
    REQUIRE(info.checked == true);
    REQUIRE(make(true, false)->accessibility().checked == false);
    // 켬끔은 클릭 액션이다.
    REQUIRE(opened_of(luil::plan_access_request(*on, luil::access_request { luil::access_command::toggle }))->name == u8"bold");

    // 거짓(기본)이면 active는 모양뿐이라 지금처럼 상태 없는 단추다.
    const auto plain { make(false, true) };
    REQUIRE(plain->accessibility().checked.has_value() == false);
    REQUIRE(luil::plan_access_request(*plain, luil::access_request { luil::access_command::toggle }).has_value() == false);
}

TEST_CASE("Show context menu runs the element's right click at its center", "[ui][accessibility][context-menu]")
{
    const std::shared_ptr<const luil::ui_tree> tree { make_tree() };
    const luil::ui_element& row { *tree->find({ kind_row, u8"row" }) };
    const opened* const menu { opened_of(luil::plan_access_request(row, luil::access_request { luil::access_command::show_context_menu })) };
    REQUIRE(menu != nullptr);
    REQUIRE(menu->name == u8"menu");
    REQUIRE(menu->x == 100.0f);
    REQUIRE(menu->y == 20.0f);

    // 오른쪽 클릭이 없으면 할 수 없는 일이다 — 왼쪽 클릭으로 대신하지 않는다.
    const luil::ui_element& part { *tree->find({ kind_part, u8"part" }) };
    REQUIRE(luil::plan_access_request(part, luil::access_request { luil::access_command::show_context_menu }).has_value() == false);

    // 앱이 받겠다고 하면 그것이 먼저다.
    panel handled { luil::ui_element_id { kind_part, u8"handled" } };
    handled.set_access_handler([](const luil::access_request& request) -> std::optional<std::vector<luil::input_action>> {
        if (request.command == luil::access_command::show_context_menu)
            return std::vector<luil::input_action> { luil::make_app_action(opened { u8"handler" }) };
        return std::nullopt;
    });
    REQUIRE(opened_of(luil::plan_access_request(handled, luil::access_request { luil::access_command::show_context_menu }))->name == u8"handler");
}

TEST_CASE("The context menu key opens the nearest menu like Shift+F10", "[ui][interaction][context-menu]")
{
    luil::interaction_controller controller {};
    controller.set_tree(make_tree());
    // 부품 단추를 눌러 초점을 세운다.
    static_cast<void>(controller.process(luil::pointer_pressed_event { 160.0f, 20.0f, luil::pointer_button::left, at(0) }));
    static_cast<void>(controller.process(luil::pointer_released_event { 160.0f, 20.0f, luil::pointer_button::left, at(10) }));
    REQUIRE(controller.snapshot().focused == luil::ui_element_id { kind_part, u8"part" });

    const auto opened_by = [&controller](luil::key_pressed_event event) {
        event.time = at(100);
        const std::vector<luil::input_action> actions { controller.process(event) };
        return opened_of(std::optional<std::vector<luil::input_action>> { actions });
    };
    const opened* const by_key { opened_by(luil::key_pressed_event { luil::key_code::context_menu }) };
    REQUIRE(by_key != nullptr);
    REQUIRE(by_key->name == u8"menu");
    REQUIRE(by_key->x == 100.0f);
    const opened* const by_shift_f10 { opened_by(luil::key_pressed_event { luil::key_code::f10, false, true }) };
    REQUIRE(by_shift_f10 != nullptr);
    REQUIRE(by_shift_f10->name == u8"menu");
    // Ctrl과 함께면 앱 단축키다.
    REQUIRE(opened_by(luil::key_pressed_event { luil::key_code::context_menu, true }) == nullptr);
}

TEST_CASE("The context menu key maps from Win32 and Android and has a label", "[ui][keys][context-menu]")
{
    REQUIRE(luil::named_key_from_win32_virtual(0x5D) == luil::key_code::context_menu);
    REQUIRE(luil::win32_virtual_from_key(luil::key_code::context_menu) == 0x5Du);
    REQUIRE(luil::named_key_from_android(82) == luil::key_code::context_menu);
    const luil::key_chord chord { luil::key_code::context_menu };
    REQUIRE(luil::shortcut_label(chord) == u8"Menu");
    REQUIRE(luil::parse_shortcut(u8"Menu") == chord);
}

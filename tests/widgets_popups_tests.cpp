// widgets 예제의 popup 섹션이다. 예제의 logic driver가 지은 frame을 그대로 읽는다.

#include "widgets/app.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>
#include <utility>
#include <variant>

namespace {
    [[nodiscard]] std::shared_ptr<const luil::win32::ui_frame> frame_of(widgets::widgets_driver& driver)
    {
        driver.handle(luil::app_message { widgets::metrics_intent { 900.0f, 1600.0f, 1.0f } });
        return driver.make_frame();
    }

    // 요소의 액션이 낸 앱 메시지를 driver에 돌려준다. 실제 입력이 거치는 길과 같다.
    void run(widgets::widgets_driver& driver, const std::vector<luil::input_action>& actions)
    {
        for (const luil::input_action& action : actions)
            if (const auto* const message { std::get_if<luil::app_message>(&action) }; message != nullptr)
                driver.handle(*message);
    }
}

TEST_CASE("The fixed rows of the widgets example grow with the system text size", "[widgets][layout]")
{
    // 글자 배율 표를 세웠다가 되돌린다. 두 배다.
    struct scale_guard
    {
        scale_guard()
        {
            std::vector<float> sizes {};
            for (int size = 0; size <= 64; ++size)
                sizes.push_back(static_cast<float>(size) * 2.0f);
            REQUIRE(luil::set_system_font_sizes(std::move(sizes)));
        }

        ~scale_guard()
        {
            static_cast<void>(luil::set_system_font_sizes({}));
        }
    };

    const scale_guard guard {};
    widgets::widgets_driver driver {};
    const auto frame { frame_of(driver) };
    const float control { luil::scaled_control_height(luil::default_ui_style().metrics.controls.control_height) };
    REQUIRE(control > luil::default_ui_style().metrics.controls.control_height);
    const luil::ui_element* const sort { frame->tree->find({ luil::ui_element_kind::dropdown, u8"sort" }) };
    const luil::ui_element* const note { frame->tree->find({ widgets::kind_note_input }) };
    const luil::ui_element* const wrap { frame->tree->find({ luil::ui_element_kind::check, u8"wrap" }) };
    REQUIRE(sort != nullptr);
    REQUIRE(note != nullptr);
    REQUIRE(wrap != nullptr);
    CHECK(sort->bounds().height == control);
    CHECK(note->bounds().height == control);
    CHECK(wrap->bounds().height == luil::check_element::height_for(luil::check_config {}));
    const luil::ui_element* const trigger { frame->tree->find({ widgets::kind_toast_button, u8"info" }) };
    REQUIRE(trigger != nullptr);
    CHECK(trigger->bounds().height == control);

    // 섹션이 알린 높이에 단추 줄이 마저 든다. 그 아래 섹션이 이 값으로 선다.
    widgets::section toasts { widgets::build_toasts_section(widgets::app_state {}) };
    const float section_height { toasts.height };
    const luil::ui_tree tree { luil::make_arranged_tree(std::move(toasts.element), { 0.0f, 0.0f, 900.0f, section_height }, 1.0f) };
    const luil::ui_element* const row_button { tree.find({ widgets::kind_toast_button, u8"info" }) };
    REQUIRE(row_button != nullptr);
    CHECK(row_button->bounds().y + row_button->bounds().height == section_height);
}

TEST_CASE("The popups of the widgets example stay inside the window near its bottom edge", "[widgets][popups]")
{
    constexpr float height { 400.0f };
    const auto frame_at = [](widgets::widgets_driver& driver) {
        driver.handle(luil::app_message { widgets::metrics_intent { 900.0f, height, 1.0f } });
        return driver.make_frame();
    };
    widgets::widgets_driver driver {};
    const luil::ui_element_id sort { luil::ui_element_kind::dropdown, u8"sort" };
    // 요소는 frame의 tree가 쥔다. 읽는 동안 frame을 들고 있는다.
    const auto initial { frame_at(driver) };
    const luil::ui_element* const dropdown { initial->tree->find(sort) };
    REQUIRE(dropdown != nullptr);
    // 드롭다운 칸이 창 아래 끝에 닿게 흘린다. 그 아래에는 목록이 들 자리가 없다.
    driver.handle(luil::app_message { widgets::shell_scroll_intent { dropdown->bounds().y + dropdown->bounds().height - (height - 10.0f) } });
    driver.handle(luil::app_message { widgets::sort_open_intent { true } });
    const auto sorted { frame_at(driver) };
    const luil::rect_f field { sorted->tree->find(sort)->bounds() };
    REQUIRE(sorted->popups.size() == 1u);
    const luil::ui_popup& menu { sorted->popups.front() };
    CHECK(menu.y + menu.height <= field.y);
    CHECK(menu.y >= 0.0f);

    // 창 오른쪽 아래 구석에서 연 카드 메뉴는 누른 자리의 위와 왼쪽으로 선다.
    driver.handle(luil::app_message { widgets::card_menu_intent { 895.0f, height - 5.0f } });
    const auto carded { frame_at(driver) };
    REQUIRE(carded->popups.size() == 1u);
    const luil::ui_popup& card { carded->popups.front() };
    CHECK(card.x + card.width <= 900.0f);
    CHECK(card.y + card.height <= height - 5.0f);
}

TEST_CASE("The card menu of the widgets example opens from the keyboard and assistive technology", "[widgets][popups][accessibility]")
{
    widgets::widgets_driver driver {};
    const auto frame { frame_of(driver) };
    const luil::ui_element* const card { frame->tree->find({ widgets::kind_card }) };
    REQUIRE(card != nullptr);
    REQUIRE(card->tab_stop());
    REQUIRE(card->accessibility().role == luil::access_role::button);
    REQUIRE(card->accessibility().name == u8"보고서.md");

    for (const luil::access_command command : { luil::access_command::invoke, luil::access_command::show_context_menu })
    {
        const auto actions { card->access_actions(luil::access_request { command }) };
        REQUIRE(actions.has_value());
        widgets::widgets_driver opened {};
        run(opened, *actions);
        const auto shown { frame_of(opened) };
        REQUIRE(shown->popups.size() == 1u);
        REQUIRE(shown->popups.front().id == u8"card-menu");
    }

    luil::interaction_controller controller {};
    controller.set_tree(frame->tree);
    for (int count { 0 }; count < 60 && controller.snapshot().focused != card->id(); ++count)
        static_cast<void>(controller.process(luil::key_pressed_event { luil::key_code::tab }));
    REQUIRE(controller.snapshot().focused == card->id());
    run(driver, controller.process(luil::key_pressed_event { luil::key_code::f10, false, true }));
    const auto by_key { frame_of(driver) };
    REQUIRE(by_key->popups.size() == 1u);
    REQUIRE(by_key->popups.front().id == u8"card-menu");
}

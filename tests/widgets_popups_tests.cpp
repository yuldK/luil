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

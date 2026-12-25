// widgets 예제의 토스트다. 예제의 logic driver가 지은 frame에 controller로 누름을 넣어 그 답을 읽는다.

#include "widgets/app.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <variant>
#include <vector>

namespace {
    [[nodiscard]] std::shared_ptr<const luil::win32::ui_frame> frame_of(widgets::widgets_driver& driver)
    {
        driver.handle(luil::app_message { widgets::metrics_intent { 900.0f, 640.0f, 1.0f } });
        return driver.make_frame();
    }

    // 요소의 가운데를 손가락으로 누르거나 뗀다. 나온 앱 메시지는 driver에 돌려주고 그 수를 답한다.
    int touch(widgets::widgets_driver& driver, luil::interaction_controller& controller, const luil::rect_f& box, const bool down)
    {
        const float x { box.x + box.width / 2.0f };
        const float y { box.y + box.height / 2.0f };
        std::vector<luil::input_action> actions {};
        if (down)
        {
            luil::pointer_pressed_event pressed { x, y, luil::pointer_button::left, {} };
            pressed.device = luil::pointer_device::touch;
            actions = controller.process(pressed);
        }
        else
        {
            luil::pointer_released_event released { x, y, luil::pointer_button::left, {} };
            released.device = luil::pointer_device::touch;
            actions = controller.process(released);
        }

        int delivered { 0 };
        for (const luil::input_action& action : actions)
            if (const auto* const message { std::get_if<luil::app_message>(&action) }; message != nullptr)
            {
                driver.handle(*message);
                ++delivered;
            }
        return delivered;
    }
}

TEST_CASE("Holding a toast of the widgets example stops its clock until it is let go", "[widgets][toast]")
{
    widgets::widgets_driver driver {};
    driver.handle(luil::app_message { widgets::toast_intent { u8"저장했다.", luil::toast_severity::success } });
    const auto due { driver.next_tick() };
    REQUIRE(due.has_value());
    const auto frame { frame_of(driver) };
    const luil::ui_element* const toast { frame->tree->find({ luil::ui_element_kind::toast, u8"toast-1" }) };
    REQUIRE(toast != nullptr);
    // 닫기 단추를 비켜 글 위를 누른다.
    const luil::rect_f box { toast->bounds() };
    const luil::rect_f body { box.x, box.y, box.width / 2.0f, box.height };

    luil::interaction_controller controller {};
    controller.set_tree(frame->tree);
    REQUIRE(touch(driver, controller, body, true) == 1);
    // 멈춘 토스트는 다음 만료를 예고하지 않고, 보여 줄 시간이 지나도 지우지 않고 흐려지지 않는다.
    CHECK(driver.next_tick().has_value() == false);
    driver.tick(*due + std::chrono::hours { 1 });
    const auto held { frame_of(driver) };
    const luil::ui_element* const stopped { held->tree->find({ luil::ui_element_kind::toast, u8"toast-1" }) };
    REQUIRE(stopped != nullptr);
    CHECK(static_cast<const luil::toast_element*>(stopped)->opacity_at(*due + std::chrono::seconds { 1 }) == 1.0f);

    REQUIRE(touch(driver, controller, body, false) == 1);
    const auto resumed { driver.next_tick() };
    REQUIRE(resumed.has_value());
    CHECK(*resumed >= *due);
    driver.tick(*resumed);
    const auto gone { frame_of(driver) };
    CHECK(gone->tree->find({ luil::ui_element_kind::toast, u8"toast-1" }) == nullptr);
}

TEST_CASE("A toast of the widgets example let go near its end keeps a second to be read", "[widgets][toast]")
{
    widgets::widgets_driver driver {};
    driver.handle(luil::app_message { widgets::toast_intent { u8"저장했다.", luil::toast_severity::success } });
    // 남은 시간이 바닥보다 짧아진 뒤에 다룬다.
    std::this_thread::sleep_for(widgets::toast_duration - std::chrono::milliseconds { 950 });
    driver.handle(luil::app_message { widgets::toast_attention_intent { u8"toast-1", true } });
    const auto let_go { std::chrono::steady_clock::now() };
    driver.handle(luil::app_message { widgets::toast_attention_intent { u8"toast-1", false } });
    const auto due { driver.next_tick() };
    REQUIRE(due.has_value());
    CHECK(*due >= let_go + std::chrono::milliseconds { 1000 });
}

TEST_CASE("The close button of a widgets toast removes it", "[widgets][toast]")
{
    widgets::widgets_driver driver {};
    driver.handle(luil::app_message { widgets::toast_intent { u8"저장했다.", luil::toast_severity::success } });
    const auto frame { frame_of(driver) };
    const luil::ui_element* const close { frame->tree->find({ luil::ui_element_kind::toast_close, u8"toast-1" }) };
    REQUIRE(close != nullptr);
    luil::interaction_controller controller {};
    controller.set_tree(frame->tree);
    static_cast<void>(touch(driver, controller, close->bounds(), true));
    static_cast<void>(touch(driver, controller, close->bounds(), false));
    CHECK(driver.next_tick().has_value() == false);
    const auto rest { frame_of(driver) };
    CHECK(rest->tree->find({ luil::ui_element_kind::toast, u8"toast-1" }) == nullptr);
    // 사라진 토스트의 "끝"은 늦게 와도 아무 일도 하지 않는다.
    driver.handle(luil::app_message { widgets::toast_attention_intent { u8"toast-1", false } });
    CHECK(driver.next_tick().has_value() == false);
}

TEST_CASE("The severity buttons and the caption buttons of the widgets example have Korean names", "[widgets][toast][accessibility]")
{
    widgets::widgets_driver driver {};
    const auto frame { frame_of(driver) };
    const auto name_of = [&frame](const luil::ui_element_id& id) {
        const luil::ui_element* const element { frame->tree->find(id) };
        REQUIRE(element != nullptr);
        return element->accessibility().name;
    };
    CHECK(name_of({ widgets::kind_toast_button, u8"info" }) == u8"정보");
    CHECK(name_of({ widgets::kind_toast_button, u8"success" }) == u8"성공");
    CHECK(name_of({ widgets::kind_toast_button, u8"warning" }) == u8"경고");
    CHECK(name_of({ widgets::kind_toast_button, u8"error" }) == u8"오류");
    CHECK(name_of({ luil::ui_element_kind::caption_minimize }) == u8"최소화");
    CHECK(name_of({ luil::ui_element_kind::caption_maximize }) == u8"최대화 / 복원");
    CHECK(name_of({ luil::ui_element_kind::caption_close }) == u8"닫기");
}

TEST_CASE("F8 enters the close button of an expiring widgets toast and Enter closes it", "[widgets][toast]")
{
    widgets::widgets_driver driver {};
    driver.handle(luil::app_message { widgets::toast_intent { u8"저장했다.", luil::toast_severity::success } });
    widgets::widgets_policy policy {};
    luil::interaction_controller controller { &policy };
    controller.set_tree(frame_of(driver)->tree);
    const auto press = [&](const luil::key_code code) {
        for (const luil::input_action& action : controller.process(luil::key_pressed_event { code }))
            if (const auto* const message { std::get_if<luil::app_message>(&action) }; message != nullptr)
                driver.handle(*message);
        controller.set_tree(frame_of(driver)->tree);
    };

    press(luil::key_code::f8);
    REQUIRE(controller.snapshot().focused == luil::ui_element_id { luil::ui_element_kind::toast_close, u8"toast-1" });
    // 초점이 있는 동안에는 만료를 예고하지 않는다.
    CHECK(driver.next_tick().has_value() == false);

    press(luil::key_code::enter);
    CHECK(frame_of(driver)->tree->find({ luil::ui_element_kind::toast, u8"toast-1" }) == nullptr);
}

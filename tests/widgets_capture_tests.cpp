// widgets 예제의 남기기·녹화 단추다. 예제의 logic driver가 지은 frame을 그대로 읽는다.

#include "widgets/app.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>
#include <variant>

namespace {
    // 능력 칸을 바꿔 본 뒤 되돌린다.
    struct platform_guard
    {
        luil::ui_platform saved { luil::current_ui_platform() };

        ~platform_guard()
        {
            luil::set_ui_platform(saved);
        }
    };

    [[nodiscard]] std::shared_ptr<const luil::win32::ui_frame> frame_of(widgets::widgets_driver& driver)
    {
        driver.handle(luil::app_message { widgets::metrics_intent { 900.0f, 1600.0f, 1.0f } });
        return driver.make_frame();
    }

    [[nodiscard]] std::u8string record_button_name(widgets::widgets_driver& driver)
    {
        const auto frame { frame_of(driver) };
        const luil::ui_element* const button { frame->tree->find({ widgets::kind_record_button }) };
        REQUIRE(button != nullptr);
        return button->accessibility().name;
    }
}

TEST_CASE("The widgets example hides capture and record where the platform does neither", "[widgets][platform]")
{
    const platform_guard guard {};
    widgets::widgets_driver driver {};

    luil::ui_platform platform { guard.saved };
    platform.capabilities.screen_capture = true;
    luil::set_ui_platform(platform);
    const auto shown { frame_of(driver) };
    CHECK(shown->tree->find({ widgets::kind_capture_button }) != nullptr);
    CHECK(shown->tree->find({ widgets::kind_record_button }) != nullptr);

    platform.capabilities.screen_capture = false;
    luil::set_ui_platform(platform);
    const auto hidden { frame_of(driver) };
    CHECK(hidden->tree->find({ widgets::kind_capture_button }) == nullptr);
    CHECK(hidden->tree->find({ widgets::kind_record_button }) == nullptr);
}

TEST_CASE("The widgets example takes its recording state back when recording fails", "[widgets][platform]")
{
    const platform_guard guard {};
    luil::set_ui_platform({});
    widgets::widgets_driver driver {};
    REQUIRE(record_button_name(driver) == u8"녹화 시작");

    // 앱 메시지가 요청보다 앞에 선다. 요청이 낸 실패 알림은 늘 상태를 뒤집은 뒤에 닿는다.
    const auto frame { frame_of(driver) };
    const auto actions { frame->tree->find({ widgets::kind_record_button })->access_actions(luil::access_request { luil::access_command::invoke }) };
    REQUIRE(actions.has_value());
    REQUIRE(actions->size() == 2u);
    const auto* const toggle { std::get_if<luil::app_message>(&actions->front()) };
    const auto* const start { std::get_if<luil::record_request>(&actions->back()) };
    REQUIRE(toggle != nullptr);
    REQUIRE(start != nullptr);
    CHECK(start->command == luil::record_command::start);
    CHECK(start->path == widgets::record_path);
    driver.handle(*toggle);
    REQUIRE(record_button_name(driver) == u8"녹화 멈춤");

    // 다른 파일을 남기지 못한 것은 녹화를 건드리지 않는다.
    driver.handle(widgets::capture_failure_message({ .kind = luil::runtime_failure_kind::capture_failed, .path = u8"widgets-capture.webp" }));
    CHECK(record_button_name(driver) == u8"녹화 멈춤");

    driver.handle(widgets::capture_failure_message({ .kind = luil::runtime_failure_kind::capture_failed, .path = std::u8string { widgets::record_path } }));
    CHECK(record_button_name(driver) == u8"녹화 시작");

    // 남기기와 상관없는 실패는 앱 메시지가 없다.
    CHECK(widgets::capture_failure_message({ .kind = luil::runtime_failure_kind::render_failed }).empty());
}

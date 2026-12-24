// 데스크톱 창 API의 옛 이름(`luil::win32`)이 새 이름(`luil`)과 같은 것을 가리키는지다. 옛 이름으로 쓴 앱은 고치지 않고 빌드되고,
// 새 이름으로 지은 delegate는 옛 이름으로 찾는 host에도 보여야 한다.
//  - 새 헤더를 맨 앞에 둔다. 그 헤더가 Win32 헤더 없이 서는지를 함께 본다.
#include "luil/app/window_delegate.h"

#include "luil/win32/win32_window.h"

#include <catch2/catch_test_macros.hpp>

#include <type_traits>

static_assert(std::is_same_v<luil::win32::window_delegate, luil::window_delegate>);
static_assert(std::is_same_v<luil::win32::window_position, luil::window_position>);
static_assert(std::is_same_v<luil::win32::window_presentation, luil::window_presentation>);
static_assert(std::is_same_v<luil::win32::backdrop_status, luil::backdrop_status>);
static_assert(std::is_same_v<luil::win32::backdrop_report, luil::backdrop_report>);
static_assert(std::is_same_v<luil::win32::taskbar_status, luil::taskbar_status>);
static_assert(std::is_same_v<luil::win32::taskbar_report, luil::taskbar_report>);
static_assert(std::is_same_v<luil::win32::jump_list_status, luil::jump_list_status>);
static_assert(std::is_same_v<luil::win32::jump_list_report, luil::jump_list_report>);
static_assert(std::is_same_v<luil::win32::tray_status, luil::tray_status>);
static_assert(std::is_same_v<luil::win32::tray_report, luil::tray_report>);
static_assert(std::is_same_v<luil::win32::hotkey_status, luil::hotkey_status>);
static_assert(std::is_same_v<luil::win32::hotkey_report, luil::hotkey_report>);

namespace {
    // 옛 이름만으로 쓴 앱 delegate다. 훅의 매개변수 형이 하나라도 달라지면 `override`가 컴파일되지 않는다.
    class old_name_delegate final : public luil::win32::window_delegate
    {
    public:
        void on_native_window_created(luil::win32::app_host&, void*) override
        {
        }

        void on_native_frame(luil::win32::app_host&, const luil::win32::ui_frame&) override
        {
        }

        void on_native_window_destroying(luil::win32::app_host&) override
        {
        }

        [[nodiscard]] luil::app_message make_window_placement_message(const luil::win32::window_placement&) override
        {
            return {};
        }

        void on_window_moving(luil::win32::app_host&, luil::screen_rect&) override
        {
        }

        [[nodiscard]] luil::app_message make_backdrop_message(const luil::win32::backdrop_report& report) override
        {
            return luil::app_message { report.status };
        }

        [[nodiscard]] luil::app_message make_taskbar_message(const luil::win32::taskbar_report&) override
        {
            return {};
        }

        [[nodiscard]] luil::app_message make_jump_list_message(const luil::win32::jump_list_report&) override
        {
            return {};
        }

        [[nodiscard]] bool on_file_dropped(luil::win32::app_host&, const std::u8string&) override
        {
            return false;
        }

        [[nodiscard]] bool on_instance_arguments(luil::win32::app_host&, const luil::instance_arguments&) override
        {
            return false;
        }

        [[nodiscard]] luil::app_message make_tray_message(const luil::win32::tray_report&) override
        {
            return {};
        }

        [[nodiscard]] luil::app_message make_hotkey_message(const luil::win32::hotkey_report&) override
        {
            return {};
        }
    };

    class new_name_delegate final : public luil::window_delegate
    {
    public:
        [[nodiscard]] luil::app_message make_tray_message(const luil::tray_report& report) override
        {
            return luil::app_message { report.status };
        }
    };

    // 옛 이름의 enum은 `using enum`으로도 펼 수 있다.
    [[nodiscard]] constexpr bool old_enumerators_resolve() noexcept
    {
        using enum luil::win32::hotkey_status;
        return registered != conflict;
    }

    static_assert(old_enumerators_resolve());
}

TEST_CASE("A delegate written with the old window names still overrides the hooks", "[window][names]")
{
    old_name_delegate delegate {};
    luil::window_delegate& hooks { delegate };

    const luil::backdrop_report report { luil::window_backdrop::acrylic, luil::backdrop_status::applied };
    const luil::app_message message { hooks.make_backdrop_message(report) };
    REQUIRE(message.get<luil::win32::backdrop_status>() != nullptr);
    REQUIRE(*message.get<luil::win32::backdrop_status>() == luil::win32::backdrop_status::applied);
}

// macOS host는 받은 `app_delegate`에서 창 훅을 `dynamic_cast`로 찾는다. 어느 이름으로 지었든 같은 형이어야 한다.
TEST_CASE("A delegate written with the new window names is found through the old name", "[window][names]")
{
    new_name_delegate delegate {};
    luil::app_delegate* const base { &delegate };

    luil::win32::window_delegate* const hooks { dynamic_cast<luil::win32::window_delegate*>(base) };
    REQUIRE(hooks != nullptr);

    const luil::win32::tray_report report { .status = luil::win32::tray_status::shown };
    const luil::app_message message { hooks->make_tray_message(report) };
    REQUIRE(message.get<luil::tray_status>() != nullptr);
    REQUIRE(*message.get<luil::tray_status>() == luil::tray_status::shown);
}

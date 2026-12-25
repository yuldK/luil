// `LUIL_KEEP_OLD_NAMES`를 정의하지 않은 소비자의 모습이다. 이 폴더의 정의를 여기서만 걷어 옛 이름의 지울 판 표시를 켠다.
//  - 새 이름만 쓰는 소스는 luil의 헤더 때문에도 경고를 받지 않아야 한다. 시험은 경고를 오류로 보므로 컴파일되는 것이 곧 확인이다.
//  - 옛 이름을 쓰면 경고가 난다는 것은 설치본 소비자(package_consumer)가 본다.
#undef LUIL_KEEP_OLD_NAMES

#include "luil/luil.h"

#include <catch2/catch_test_macros.hpp>

#include <optional>
#include <type_traits>

// 표시를 단 별칭도 새 타입 그 자체다. 이 줄들만 옛 이름을 일부러 쓰므로 경고를 여기서만 끈다.
#if defined(__clang__)
    #pragma clang diagnostic push
    #pragma clang diagnostic ignored "-Wdeprecated-declarations"
#elif defined(_MSC_VER)
    #pragma warning(push)
    #pragma warning(disable : 4996)
#endif
static_assert(std::is_same_v<luil::win32::app_host, luil::app_host>);
static_assert(std::is_same_v<luil::win32::logic_driver, luil::logic_driver>);
static_assert(std::is_same_v<luil::win32::popup_dismiss_reason, luil::popup_dismiss_reason>);
static_assert(std::is_same_v<luil::win32::ui_frame, luil::ui_frame>);
static_assert(std::is_same_v<luil::win32::ui_popup, luil::ui_popup>);
static_assert(std::is_same_v<luil::win32::ui_window, luil::ui_window>);
static_assert(std::is_same_v<luil::win32::window_placement, luil::window_placement>);
static_assert(std::is_same_v<luil::win32::ui_webview, luil::ui_webview>);
static_assert(std::is_same_v<luil::win32::webview_creation_failure, luil::webview_creation_failure>);
static_assert(std::is_same_v<luil::win32::webview_event, luil::webview_event>);
static_assert(std::is_same_v<luil::win32::webview_event_kind, luil::webview_event_kind>);
static_assert(std::is_same_v<luil::win32::webview_layer, luil::webview_layer>);
static_assert(std::is_same_v<luil::win32::webview_policy, luil::webview_policy>);
static_assert(std::is_same_v<luil::win32::backdrop_report, luil::backdrop_report>);
static_assert(std::is_same_v<luil::win32::backdrop_status, luil::backdrop_status>);
static_assert(std::is_same_v<luil::win32::hotkey_report, luil::hotkey_report>);
static_assert(std::is_same_v<luil::win32::hotkey_status, luil::hotkey_status>);
static_assert(std::is_same_v<luil::win32::jump_list_report, luil::jump_list_report>);
static_assert(std::is_same_v<luil::win32::jump_list_status, luil::jump_list_status>);
static_assert(std::is_same_v<luil::win32::taskbar_report, luil::taskbar_report>);
static_assert(std::is_same_v<luil::win32::taskbar_status, luil::taskbar_status>);
static_assert(std::is_same_v<luil::win32::tray_report, luil::tray_report>);
static_assert(std::is_same_v<luil::win32::tray_status, luil::tray_status>);
static_assert(std::is_same_v<luil::win32::window_delegate, luil::window_delegate>);
static_assert(std::is_same_v<luil::win32::window_position, luil::window_position>);
static_assert(std::is_same_v<luil::win32::window_presentation, luil::window_presentation>);
#if defined(__clang__)
    #pragma clang diagnostic pop
#elif defined(_MSC_VER)
    #pragma warning(pop)
#endif

namespace {
    class new_name_delegate final : public luil::window_delegate
    {
    };
}

TEST_CASE("Window settings are written with the new names alone", "[window][names]")
{
    new_name_delegate delegate {};
    const luil::win32::window_environment environment { .delegate = &delegate };
    luil::window_delegate* const hooks { environment.delegate };
    REQUIRE(hooks == &delegate);

    luil::win32::window_config config {};
    config.initial_position = luil::window_position { 12, 34 };
    config.initial_placement = luil::window_placement {};
    config.presentation = luil::window_presentation::layered;

    const std::optional<luil::window_position> position { config.initial_position };
    REQUIRE(position.has_value());
    REQUIRE(position->x == 12);
    REQUIRE(position->y == 34);
    REQUIRE(config.presentation == luil::window_presentation::layered);
}

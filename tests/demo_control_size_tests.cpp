// Windows 전용 test에서 읽는 데스크톱 데모 페이지가 컨트롤이 큰 스타일에서 자리를 내는지 본다.

#include "demo/basics_page.h"
#include "demo/files_page.h"
#include "demo/network_page.h"
#include "demo/webview_page.h"
#include "demo/windows_page.h"
#include "demo_control_sizes.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

TEST_CASE("The Windows pages of the desktop demo give every control the height of a large control style", "[demo][layout]")
{
    for (const std::shared_ptr<const luil::ui_style>& style : demo_tests::raised_control_styles())
    {
        const auto require_fits = [&style](const std::u8string_view name, std::unique_ptr<luil::ui_element> page) {
            const std::string page_name { name.begin(), name.end() };
            CAPTURE(page_name, style->metrics.controls.control_height);
            CHECK(demo_tests::short_controls(std::move(page), style) == std::vector<std::string> {});
        };

        demo::basics_page basics {};
        basics.set_app_style(style);
        require_fits(u8"basics", basics.build(1200.0f, 900.0f, 1.0f));
        demo::files_page files {};
        files.set_app_style(style);
        require_fits(u8"files", files.build(1200.0f, 900.0f, 1.0f));
        demo::network_page network {};
        network.set_app_style(style);
        require_fits(u8"network", network.build(1200.0f, 900.0f, 1.0f));
        demo::webview_page webview {};
        webview.set_app_style(style);
        webview.set_base_url(u8"http://127.0.0.1:8123");
        require_fits(u8"webview", webview.build(1200.0f, 900.0f, 1.0f));
        demo::windows_page windows {};
        windows.set_app_style(style);
        require_fits(u8"windows", windows.build(1200.0f, 900.0f, 1.0f));
    }
}

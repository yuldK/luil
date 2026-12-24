#include "macos/dock_macos.h"

#include "luil/ui/image_element.h"
#include "macos/macos_text.h"

#include <catch2/catch_test_macros.hpp>

#import <AppKit/AppKit.h>

#include <cstdint>
#include <string>
#include <vector>

// 앱의 Dock 타일과 Dock 메뉴에 요청을 옮기고 되읽는다 (src/macos/dock_macos.mm).
//  - 화면에 보이는 모양은 보지 않는다. 타일에 건 view와 메뉴 항목의 칸, 보고만 본다.
//  - 메뉴 항목을 고르지 않는다. 고르면 이 실행 파일이 새로 뜬다.
namespace {
    [[nodiscard]] luil::ui_image make_square()
    {
        const std::vector<std::uint8_t> pixels(4u * 8u * 8u, 255);
        return luil::make_rgba_image(8, 8, pixels);
    }

    [[nodiscard]] luil::taskbar_jump_list make_list()
    {
        return { .tasks = {
                     luil::taskbar_jump_task { .title = u8"새 창", .arguments = { u8"--new-window" }, .description = u8"빈 창을 연다" },
                     luil::taskbar_jump_task { .title = u8"Open", .arguments = { u8"--open", u8"a b.txt" } },
                 } };
    }
}

TEST_CASE("macOS Dock tile shows progress and overlay only while they are requested", "[macos][dock]")
{
    [NSApplication sharedApplication];
    NSDockTile* const tile { NSApp.dockTile };
    if (tile == nil)
        SKIP("No Dock tile in this session.");

    std::vector<luil::win32::taskbar_report> reports {};
    luil::macos::dock_host host {};
    host.set_report([&reports](const luil::win32::taskbar_report& report) { reports.push_back(report); });

    // 기본 요청은 타일을 건드리지 않고 알리지도 않는다.
    luil::taskbar_request request {};
    host.update(request);
    CHECK(reports.empty());
    CHECK((tile.contentView == nil));

    request.progress = { .state = luil::taskbar_progress_state::normal, .value = 0.5f };
    host.update(request);
    REQUIRE(reports.size() == 1);
    CHECK(reports.back().status == luil::win32::taskbar_status::applied);
    NSView* const view { tile.contentView };
    REQUIRE((view != nil));

    // 오버레이 설명은 같은 view의 접근성 이름이다. 걸린 상태가 이어지므로 다시 알리지 않는다.
    request.overlay.icon = make_square();
    request.overlay.description = u8"알림 3개";
    host.update(request);
    CHECK((tile.contentView == view));
    CHECK(luil::macos::from_ns_string(view.accessibilityLabel) == u8"알림 3개");
    CHECK(reports.size() == 1);

    // 기본값으로 돌아오면 view를 떼어 평소 아이콘이다.
    host.update({});
    CHECK((tile.contentView == nil));
    REQUIRE(reports.size() == 2);
    CHECK(reports.back().status == luil::win32::taskbar_status::off);
}

TEST_CASE("macOS Dock tile is restored when its host goes away", "[macos][dock]")
{
    [NSApplication sharedApplication];
    NSDockTile* const tile { NSApp.dockTile };
    if (tile == nil)
        SKIP("No Dock tile in this session.");
    {
        luil::macos::dock_host host {};
        luil::taskbar_request request {};
        request.progress.state = luil::taskbar_progress_state::indeterminate;
        host.update(request);
        REQUIRE((tile.contentView != nil));
    }
    CHECK((tile.contentView == nil));
}

TEST_CASE("macOS Dock menu carries the jump list tasks", "[macos][dock]")
{
    [NSApplication sharedApplication];
    std::vector<luil::win32::jump_list_report> reports {};
    luil::macos::dock_host host {};
    host.set_jump_list_report([&reports](const luil::win32::jump_list_report& report) { reports.push_back(report); });

    luil::taskbar_request request {};
    host.update(request);
    CHECK((host.dock_menu() == nil));
    CHECK(reports.empty());

    request.jump_list = make_list();
    host.update(request);
    REQUIRE(reports.size() == 1);
    CHECK(reports.back().status == luil::win32::jump_list_status::applied);
    CHECK(reports.back().tasks == 2);
    NSMenu* const menu { host.dock_menu() };
    REQUIRE((menu != nil));
    REQUIRE(menu.numberOfItems == 2);
    NSMenuItem* const first { [menu itemAtIndex:0] };
    NSMenuItem* const second { [menu itemAtIndex:1] };
    CHECK(luil::macos::from_ns_string(first.title) == u8"새 창");
    CHECK(luil::macos::from_ns_string(first.toolTip) == u8"빈 창을 연다");
    CHECK([first.representedObject isEqual:@[ @"--new-window" ]]);
    CHECK(luil::macos::from_ns_string(second.title) == u8"Open");
    CHECK((second.toolTip == nil));
    CHECK([second.representedObject isEqual:@[ @"--open", @"a b.txt" ]]);
    // 누를 수 있는 항목이다.
    CHECK([first.target respondsToSelector:first.action]);

    // 같은 목록과 빈 요청은 메뉴를 다시 짓지 않는다.
    host.update(request);
    host.update({});
    CHECK((host.dock_menu() == menu));
    CHECK(reports.size() == 1);

    // 규칙 밖의 목록은 실패로 알리고 앞 메뉴를 남긴다.
    luil::taskbar_jump_list broken { make_list() };
    broken.tasks[1].title = std::u8string { u8"ok" } + static_cast<char8_t>(0xff);
    request.jump_list = broken;
    host.update(request);
    REQUIRE(reports.size() == 2);
    CHECK(reports.back().status == luil::win32::jump_list_status::failed);
    CHECK(reports.back().error.empty() == false);
    CHECK((host.dock_menu() == menu));

    // 빈 목록은 메뉴를 거둔다.
    request.jump_list = luil::taskbar_jump_list {};
    host.update(request);
    REQUIRE(reports.size() == 3);
    CHECK(reports.back().status == luil::win32::jump_list_status::removed);
    CHECK((host.dock_menu() == nil));
}

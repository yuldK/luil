#include "macos/tray_icon_macos.h"

#include "luil/ui/image_element.h"

#include <catch2/catch_test_macros.hpp>

#import <AppKit/AppKit.h>

#include <cstdint>
#include <string>
#include <variant>
#include <vector>

// 실제 메뉴 막대의 상태 항목(NSStatusItem)에 글을 걸고 되읽는다 (src/macos/tray_icon_macos.mm).
//  - 같은 항목이 그대로 쓰이는지는 `native_item()` 포인터로 본다. 글을 바꾸거나 같은 값을 다시 실어도 항목을 다시 만들지 않는다.
//  - 메뉴 막대가 없는 세션(창 서버 없음)이면 항목이 서지 않아 건너뛴다.
namespace {
    struct tray_message
    {
        int value { 0 };
    };

    [[nodiscard]] luil::ui_image make_square()
    {
        std::vector<std::uint8_t> pixels(4u * 8u * 8u, 255);
        return luil::make_rgba_image(8, 8, pixels);
    }

    [[nodiscard]] NSStatusItem* status_item(const luil::macos::tray_icon_host& host)
    {
        return (__bridge NSStatusItem*)host.native_item();
    }

    [[nodiscard]] std::u8string read(NSString* const text)
    {
        if (text == nil)
            return {};
        const char* const bytes { [text UTF8String] };
        std::u8string out {};
        for (const char* at { bytes }; at != nullptr && *at != '\0'; ++at)
            out.push_back(static_cast<char8_t>(*at));
        return out;
    }
}

TEST_CASE("macOS tray text is shown on the same status item", "[macos][tray][text]")
{
    [NSApplication sharedApplication];
    luil::macos::tray_icon_host host {};
    std::vector<int> delivered {};
    host.set_dispatch([&delivered](luil::input_action action) {
        if (const auto* const message { std::get_if<luil::app_message>(&action) }; message != nullptr)
            if (const tray_message* const value { message->get<tray_message>() }; value != nullptr)
                delivered.push_back(value->value);
    });
    int reports { 0 };
    host.set_report([&reports](const luil::win32::tray_report&) { ++reports; });

    const luil::ui_image square { make_square() };
    luil::tray_icon icon {};
    icon.icon = square;
    icon.tooltip = u8"luil tray tooltip";
    icon.activate = [](const luil::tray_icon_event& event) -> luil::input_action {
        return luil::make_app_action(tray_message { event.keyboard ? 1 : 2 });
    };

    // 글이 없으면 글이 없던 때의 정사각형 그림 단추다.
    host.update(icon, false);
    NSStatusItem* const item { status_item(host) };
    if (item == nil)
        SKIP("No menu bar in this session.");
    REQUIRE(host.report().status == luil::win32::tray_status::shown);
    CHECK(item.length == NSSquareStatusItemLength);
    CHECK(item.button.imagePosition == NSImageOnly);
    CHECK(item.button.title.length == 0);
    CHECK(read(item.button.toolTip) == u8"luil tray tooltip");
    CHECK(read(item.button.accessibilityLabel) == u8"luil tray tooltip");
    CHECK(item.button.image != nil);
    const int first_reports { reports };

    // 글을 그림 옆에 둔다. 너비는 글에 맞추고 글꼴은 메뉴 막대의 것이다.
    icon.text = u8"CPU 4%";
    host.update(icon, false);
    REQUIRE(status_item(host) == item);
    CHECK(item.length == NSVariableStatusItemLength);
    CHECK(item.button.imagePosition == NSImageLeading);
    CHECK(read(item.button.title) == u8"CPU 4%");
    CHECK([item.button.font.fontName isEqualToString:[NSFont menuBarFontOfSize:0.0].fontName]);
    CHECK(item.button.font.pointSize == [NSFont menuBarFontOfSize:0.0].pointSize);
    const CGFloat short_width { item.button.intrinsicContentSize.width };

    // 더 긴 다국어 글로 바꾸면 같은 항목이 넓어진다.
    icon.text = u8"메모리 1.2 GB · 日本語 · العربية · 🚀";
    host.update(icon, false);
    REQUIRE(status_item(host) == item);
    CHECK(read(item.button.title) == u8"메모리 1.2 GB · 日本語 · العربية · 🚀");
    CHECK(item.button.intrinsicContentSize.width > short_width);

    // 툴팁·글·보조 기술 이름은 따로 선다. 이름이 비면 툴팁이다.
    CHECK(read(item.button.toolTip) == u8"luil tray tooltip");
    CHECK(read(item.button.accessibilityLabel) == u8"luil tray tooltip");
    icon.accessibility_name = u8"메모리 사용량 1.2기가바이트";
    host.update(icon, false);
    REQUIRE(status_item(host) == item);
    CHECK(read(item.button.accessibilityLabel) == u8"메모리 사용량 1.2기가바이트");
    CHECK(read(item.button.toolTip) == u8"luil tray tooltip");
    CHECK(read(item.button.title) == u8"메모리 1.2 GB · 日本語 · العربية · 🚀");

    // 툴팁도 이름도 비면 글을 읽는다.
    icon.tooltip.clear();
    icon.accessibility_name.clear();
    host.update(icon, false);
    CHECK(read(item.button.accessibilityLabel) == u8"메모리 1.2 GB · 日本語 · العربية · 🚀");

    // 글만 둔다.
    icon.text = u8"42";
    icon.text_layout = luil::tray_text_layout::text_only;
    host.update(icon, false);
    REQUIRE(status_item(host) == item);
    CHECK(item.length == NSVariableStatusItemLength);
    CHECK(item.button.imagePosition == NSNoImage);
    CHECK(read(item.button.title) == u8"42");

    // 같은 값을 다시 실어도 항목도 보고도 그대로다.
    const NSStatusBarButton* const button { item.button };
    for (int round { 0 }; round < 3; ++round)
    {
        luil::tray_icon again { icon };
        again.text = std::u8string { u8"42" };
        host.update(again, false);
        REQUIRE(status_item(host) == item);
        REQUIRE(item.button == button);
    }
    CHECK(reports == first_reports);
    CHECK(host.report().status == luil::win32::tray_status::shown);

    // 글을 바꾼 뒤에도 고름 사건이 닿는다 (VoiceOver의 누름처럼 마우스 없는 누름은 키보드 고름이다).
    [item.button performClick:nil];
    REQUIRE(delivered == std::vector<int> { 1 });

    // 빈 글로 돌아오면 글이 없던 때의 크기와 꼴이다.
    icon.text.clear();
    host.update(icon, false);
    REQUIRE(status_item(host) == item);
    CHECK(item.length == NSSquareStatusItemLength);
    CHECK(item.button.imagePosition == NSImageOnly);
    CHECK(item.button.title.length == 0);
    CHECK(item.button.image != nil);
    [item.button performClick:nil];
    CHECK(delivered == std::vector<int> { 1, 1 });

    // 올바르지 않은 UTF-8 글은 그림만 보이고 실패로 알린다. 항목은 그대로다.
    icon.text = std::u8string { u8"ok" } + static_cast<char8_t>(0xff);
    host.update(icon, false);
    REQUIRE(status_item(host) == item);
    CHECK(item.button.imagePosition == NSImageOnly);
    CHECK(host.report().status == luil::win32::tray_status::failed);
    CHECK(host.report().error.empty() == false);

    host.update(std::nullopt, false);
    CHECK(host.native_item() == nullptr);
    CHECK(host.report().status == luil::win32::tray_status::off);
}

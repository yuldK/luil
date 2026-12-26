#include "macos/webview_host.h"

#include "luil/app/webview.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#import <AppKit/AppKit.h>
#import <WebKit/WebKit.h>

// 새 창 요청이 macOS host에서 알림이 되는지 실제 WKWebView로 본다 (webview-composition-design.md).
//  - `window.open`과 `target="_blank"` 링크는 WebKit의 서로 다른 콜백으로 와 판정 함수만으로는 가려지지 않는다.
//  - 진짜 웹뷰는 사용자 폴더에 자료를 남겨 숨긴 시험이다 (`[.webview-live]`). 이 시험이 만든 저장소는 끝에 지운다.

namespace {
    void pump(const double seconds)
    {
        NSDate* const until { [NSDate dateWithTimeIntervalSinceNow:seconds] };
        while (until.timeIntervalSinceNow > 0)
            [[NSRunLoop currentRunLoop] runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
    }

    template<typename Predicate>
    bool pump_until(const Predicate& done)
    {
        for (int turn { 0 }; turn < 500 && done() == false; ++turn)
            pump(0.02);
        return done();
    }

    [[nodiscard]] NSArray<NSUUID*>* data_stores() API_AVAILABLE(macos(14.0))
    {
        __block NSArray<NSUUID*>* found { nil };
        [WKWebsiteDataStore fetchAllDataStoreIdentifiers:^(NSArray<NSUUID*>* identifiers) {
          found = identifiers;
        }];
        for (int turn { 0 }; turn < 500 && found == nil; ++turn)
            pump(0.02);
        return found != nil ? found : @[];
    }

    struct webview_fixture
    {
        std::filesystem::path folder { std::filesystem::temp_directory_path() / "luil-webview-host-test" };
        NSView* container { nil };
        NSView* skia { nil };
        std::vector<luil::webview_event> events {};
        luil::ui_webview wanted {};

        webview_fixture()
        {
            [NSApplication sharedApplication];
            container = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 400, 300)];
            skia = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 400, 300)];
            [container addSubview:skia];
            std::filesystem::create_directories(folder);
            std::ofstream { folder / "page.html" } << "<!doctype html><body>"
                "<button id=\"button\" onclick=\"window.open('https://example.invalid/button')\">button</button>"
                "<a id=\"link\" href=\"https://example.invalid/link\" target=\"_blank\">link</a>";
            wanted.id = u8"page";
            wanted.user_data_folder = (folder / "profile").u8string();
            wanted.policy.allowed_schemes = { u8"file", u8"https" };
            wanted.navigate_revision = 1;
            wanted.navigate_url = u8"file://" + (folder / "page.html").u8string();
            wanted.on_event = [this](luil::webview_event event) {
                events.push_back(std::move(event));
                return luil::app_message {};
            };
        }

        ~webview_fixture()
        {
            std::filesystem::remove_all(folder);
        }

        [[nodiscard]] WKWebView* page() const
        {
            for (NSView* view in container.subviews)
                if ([view isKindOfClass:[WKWebView class]])
                    return (WKWebView*)view;
            return nil;
        }

        [[nodiscard]] bool saw(const luil::webview_event_kind kind) const
        {
            for (const luil::webview_event& event : events)
                if (event.kind == kind)
                    return true;
            return false;
        }

        // script를 돌리고 그것이 낸 "막았다"는 알림의 까닭을 모은다.
        [[nodiscard]] std::vector<std::string> blocked_by(NSString* const script)
        {
            events.clear();
            __block bool done { false };
            [page() evaluateJavaScript:script
                     completionHandler:^(id, NSError*) {
                       done = true;
                     }];
            for (int turn { 0 }; turn < 500 && (done == false || saw(luil::webview_event_kind::navigation_blocked) == false); ++turn)
                pump(0.02);
            // 한 요청이 두 콜백을 지나 알림이 둘이 되지 않는지 본다.
            pump(0.3);
            std::vector<std::string> reasons {};
            for (const luil::webview_event& event : events)
                if (event.kind == luil::webview_event_kind::navigation_blocked)
                    reasons.emplace_back(event.error.begin(), event.error.end());
            return reasons;
        }
    };
}

TEST_CASE("Live: macOS webview reports every new window it does not open", "[.webview-live]")
{
    @autoreleasepool
    {
        [NSApplication sharedApplication];
        // 저장소 목록을 묻기 전에 WebKit을 깨운다. 저장소를 하나도 세우지 않은 process에서 물으면 WebKit이 죽는다.
        static_cast<void>([WKWebsiteDataStore nonPersistentDataStore]);
        NSArray<NSUUID*>* before { @[] };
        if (@available(macOS 14.0, *))
            before = data_stores();
        // 저장소는 웹뷰가 사라진 뒤에 지울 수 있어 따로 pool을 둔다.
        @autoreleasepool
        {
            webview_fixture fixture {};
            luil::macos::webview_host host { fixture.container, fixture.skia };
            host.set_deliver([](luil::app_message) {});
            const auto synchronize = [&] { host.synchronize(std::vector<luil::ui_webview> { fixture.wanted }); };
            synchronize();
            REQUIRE(pump_until([&] { return fixture.saw(luil::webview_event_kind::navigation_completed); }));

            const std::vector<std::string> closed { "new windows are not opened" };
            CHECK(fixture.blocked_by(@"window.open('https://example.invalid/script'); 1") == closed);
            CHECK(fixture.blocked_by(@"document.getElementById('button').click(); 1") == closed);
            CHECK(fixture.blocked_by(@"document.getElementById('link').click(); 1") == closed);

            // 켠 웹뷰도 링크 누름만 연다. `window.open`은 단추의 처리기가 불러도 손짓으로 보지 않는다.
            fixture.wanted.policy.open_new_windows_here = true;
            synchronize();
            const std::vector<std::string> gesture { "new windows are opened only from the main document's user gesture" };
            CHECK(fixture.blocked_by(@"window.open('https://example.invalid/script'); 1") == gesture);
            CHECK(fixture.blocked_by(@"document.getElementById('button').click(); 1") == gesture);
            host.shutdown();
        }
        if (@available(macOS 14.0, *))
        {
            pump(0.5);
            for (NSUUID* identifier in data_stores())
                if ([before containsObject:identifier] == NO)
                {
                    __block bool answered { false };
                    __block bool removed { false };
                    [WKWebsiteDataStore removeDataStoreForIdentifier:identifier
                                                   completionHandler:^(NSError* error) {
                                                     removed = error == nil;
                                                     answered = true;
                                                   }];
                    for (int turn { 0 }; turn < 500 && answered == false; ++turn)
                        pump(0.02);
                    CHECK(removed);
                }
        }
    }
}

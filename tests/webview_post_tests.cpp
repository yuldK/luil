#include "loopback_http_server.h"
#include "win32/webview_host.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <objbase.h>

#include <catch2/catch_test_macros.hpp>

// 만들기를 곧바로 실패시켜 실제 런타임 없이 사건을 낸다. 웹뷰를 끈 구성도 같은 사건을 낸다.
TEST_CASE("An app event handler that throws loses only that webview event", "[win32][webview][exception-barrier]")
{
    luil::win32::webview_host host {};
    host.set_environment_factory([](const wchar_t*, luil::win32::webview_host::environment_completion) -> HRESULT { return E_ACCESSDENIED; });
    int delivered { 0 };
    int reported { 0 };
    host.set_deliver([&delivered](luil::app_message) { ++delivered; });
    int expected_reports { 1 };
    SECTION("a host that reports the failure")
    {
        host.set_event_failure_reporter([&reported] { ++reported; });
    }
    SECTION("a host without a reporter")
    {
        expected_reports = 0;
    }
    int asked { 0 };
    luil::ui_webview view {};
    view.id = u8"view";
    view.user_data_folder = u8"profile-a";
    view.on_event = [&asked](luil::webview_event event) {
        if (++asked == 1)
            throw std::runtime_error { "on_event" };
        return luil::app_message { std::move(event) };
    };
    const luil::win32::webview_target target { &view, GetDesktopWindow() };

    REQUIRE_NOTHROW(host.synchronize({ &target, 1 }, nullptr));
    CHECK(asked == 1);
    CHECK(delivered == 0);
    CHECK(reported == expected_reports);

    // 만드는 값을 바꾸면 다시 시도하고 사건도 다시 난다.
    view.user_data_folder = u8"profile-b";
    REQUIRE_NOTHROW(host.synchronize({ &target, 1 }, nullptr));
    CHECK(asked == 2);
    CHECK(delivered == 1);
    CHECK(reported == expected_reports);
    host.shutdown();
}

// 실제 WebView2 런타임에서 `post_message`가 받을 출처의 문서에만 닿는지 본다 (webview.h의 `post_origin`).
//  - `luil_tests "[.webview-post-origin]"`로 따로 올린다. 판정 규칙만 보는 시험은 core test에 있다 (webview_origin_tests.cpp).
#if LUIL_TESTS_WEBVIEW
namespace {
    using luil::webview_event;
    using luil::webview_event_kind;

    // 받은 글을 그대로 돌려 보낸다. `go`를 받으면 스스로 그 주소로 옮겨 간다. 서버와 로컬 파일이 같은 페이지를 낸다.
    constexpr std::string_view page_html {
        R"html(<!doctype html><meta charset="utf-8"><body>page<script>
chrome.webview.addEventListener('message',e=>{
const d=e.data;
if(d&&d.go){location.href=d.go;return;}
if(d&&d.push){history.pushState(null,'',d.push);return;}
if(d&&d.back){history.back();return;}
chrome.webview.postMessage({got:d});});
chrome.webview.postMessage('ready');
</script>)html"
    };

    [[nodiscard]] luil::testing::loopback_response respond(const luil::testing::loopback_request& request)
    {
        luil::testing::loopback_response response {};
        if (request.target == "/empty")
        {
            response.status = 204;
            return response;
        }
        if (request.target == "/file")
        {
            response.headers.emplace_back("Content-Disposition", "attachment; filename=\"file.txt\"");
            response.body = luil::testing::loopback_bytes("file");
            return response;
        }
        if (request.target.starts_with("/slow"))
            response.delay_before_headers = std::chrono::milliseconds { 1500 };
        response.headers.emplace_back("Content-Type", "text/html; charset=utf-8");
        response.body = luil::testing::loopback_bytes(page_html);
        return response;
    }

    [[nodiscard]] std::u8string number(const int value)
    {
        const std::string text { std::to_string(value) };
        return { text.begin(), text.end() };
    }

    [[nodiscard]] std::string narrow(const std::u8string& text)
    {
        return { text.begin(), text.end() };
    }

    class session
    {
    public:
        session()
        {
            window_ = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 100, 100, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
            view_.id = u8"post";
            view_.user_data_folder = (std::filesystem::temp_directory_path() / L"luil-webview-post-test").u8string();
            view_.policy.allowed_schemes = { u8"http" };
            view_.on_event = [](webview_event event) { return luil::app_message { std::move(event) }; };
            host_.set_deliver([this](luil::app_message message) {
                if (const auto* event { message.get<webview_event>() }; event != nullptr)
                    events_.push_back(*event);
            });
        }
        session(const session&) = delete;
        session(session&&) = delete;
        session& operator=(const session&) = delete;
        session& operator=(session&&) = delete;
        ~session()
        {
            host_.shutdown();
            if (window_ != nullptr)
                DestroyWindow(window_);
        }

        void publish()
        {
            const luil::win32::webview_target target { &view_, window_ };
            host_.synchronize({ &target, 1 }, nullptr);
        }

        void navigate(std::u8string url)
        {
            view_.navigate_url = std::move(url);
            ++view_.navigate_revision;
        }

        void post(std::u8string origin, std::u8string json)
        {
            view_.post_origin = std::move(origin);
            view_.post_message = std::move(json);
            ++view_.post_revision;
        }

        void allow_local_files()
        {
            view_.policy.allowed_schemes.push_back(u8"file");
        }

        void quiet_events()
        {
            view_.policy.maximum_events_per_second = 0;
        }

        // frame을 되풀이해 게시하며 `done`을 기다린다.
        template <typename predicate_type>
        [[nodiscard]] bool wait(const predicate_type done, const std::chrono::milliseconds limit = std::chrono::seconds { 20 })
        {
            const auto deadline { std::chrono::steady_clock::now() + limit };
            while (done() == false)
            {
                if (std::chrono::steady_clock::now() >= deadline)
                    return false;
                MSG message {};
                while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
                {
                    TranslateMessage(&message);
                    DispatchMessageW(&message);
                }
                publish();
                MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
            }
            return true;
        }

        void settle()
        {
            static_cast<void>(wait([] { return false; }, std::chrono::milliseconds { 400 }));
        }

        // `from` 뒤에 온 사건 가운데 그 갈래의 것들이다.
        [[nodiscard]] std::vector<webview_event> since(const std::size_t from, const webview_event_kind kind) const
        {
            std::vector<webview_event> found {};
            for (std::size_t index { from }; index < events_.size(); ++index)
                if (events_[index].kind == kind)
                    found.push_back(events_[index]);
            return found;
        }

        [[nodiscard]] std::size_t mark() const
        {
            return events_.size();
        }

        // 페이지가 돌려 보낸 글과 그 문서다.
        [[nodiscard]] bool echoed(const int value, const std::u8string& origin) const
        {
            const std::u8string expected { u8"{\"got\":" + number(value) + u8"}" };
            return std::any_of(events_.begin(), events_.end(), [&](const webview_event& event) {
                return event.kind == webview_event_kind::web_message_received && event.message == expected && event.url.starts_with(origin + u8"/");
            });
        }

        [[nodiscard]] bool wait_ready(const std::size_t from, const std::u8string& url)
        {
            return wait([&] {
                const auto messages { since(from, webview_event_kind::web_message_received) };
                return std::any_of(messages.begin(), messages.end(), [&url](const webview_event& event) { return event.message == u8"\"ready\"" && event.url == url; });
            });
        }

        // 보내고 곧바로 버려지는지 본다. 같은 frame을 다시 게시해도 알림은 하나다.
        void require_drop(const std::u8string& reason)
        {
            const std::size_t from { mark() };
            publish();
            settle();
            const auto drops { since(from, webview_event_kind::post_message_dropped) };
            REQUIRE(drops.size() == 1);
            INFO("document at the time of the drop: " << narrow(drops.front().url));
            REQUIRE(drops.front().error == reason);
        }

        // 항해가 끝나 보낼 수 있게 될 때까지 다시 보낸다. 닿은 값을 돌려준다.
        [[nodiscard]] bool deliver_eventually(int& value, const std::u8string& origin)
        {
            const auto deadline { std::chrono::steady_clock::now() + std::chrono::seconds { 10 } };
            while (std::chrono::steady_clock::now() < deadline)
            {
                post(origin, number(++value));
                if (wait([&] { return echoed(value, origin); }, std::chrono::milliseconds { 500 }))
                    return true;
            }
            return false;
        }

    private:
        HWND window_ { nullptr };
        std::vector<webview_event> events_ {};
        luil::ui_webview view_ {};
        luil::win32::webview_host host_ {};
    };
}

TEST_CASE("A posted message reaches only a document of the named origin", "[win32][webview][.webview-post-origin]")
{
    REQUIRE(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
    struct apartment
    {
        ~apartment()
        {
            CoUninitialize();
        }
    };
    const apartment cleanup {};

    luil::testing::loopback_http_server first {};
    luil::testing::loopback_http_server second {};
    REQUIRE(first.port() != 0);
    REQUIRE(second.port() != 0);
    first.set_handler(&respond);
    second.set_handler(&respond);
    const std::u8string a { first.url("") };
    const std::u8string b { second.url("") };
    session page {};
    int value { 0 };

    // 여는 것과 글을 한 frame에 함께 적으면 버린다.
    std::size_t from { page.mark() };
    page.navigate(a + u8"/a");
    page.post(a, number(++value));
    page.publish();
    REQUIRE(page.wait_ready(from, a + u8"/a"));
    REQUIRE(page.since(from, webview_event_kind::post_message_dropped).size() == 1);
    REQUIRE(page.since(from, webview_event_kind::post_message_dropped).front().error == u8"post message: navigation in progress");
    REQUIRE_FALSE(page.echoed(value, a));

    // 페이지의 message를 받은 뒤에는 항해가 끝났다는 사건을 기다리지 않고 답할 수 있다.
    page.post(a, number(++value));
    REQUIRE(page.wait([&] { return page.echoed(value, a); }));

    page.post(u8"", number(++value));
    page.require_drop(u8"post message: no target origin");
    REQUIRE_FALSE(page.echoed(value, a));
    page.post(b, number(++value));
    page.require_drop(u8"post message: origin mismatch");
    REQUIRE_FALSE(page.echoed(value, a));
    page.post(a + u8"/a", number(++value));
    page.require_drop(u8"post message: invalid target origin");
    REQUIRE_FALSE(page.echoed(value, a));

    // JSON이 아닌 글은 보내지 않고 알린다. 글 속의 NUL 뒤를 잘라 앞만 보내지도 않는다.
    for (const std::u8string& text : {
             std::u8string {}, std::u8string { u8"hello" }, std::u8string { u8"{got:1}" }, std::u8string { u8"[1" }, std::u8string { u8"1 2" },
             std::u8string { u8'"', static_cast<char8_t>(0xFF), u8'"' }, std::u8string { u8"91\0", 3 }, std::u8string { u8"91\0{}", 5 },
         })
    {
        CAPTURE(narrow(text));
        page.post(a, text);
        page.require_drop(u8"post message: invalid JSON");
    }
    REQUIRE_FALSE(page.echoed(91, a));
    // 받을 출처가 틀렸으면 그 까닭이 먼저다.
    page.post(b, u8"hello");
    page.require_drop(u8"post message: origin mismatch");
    // JSON이면 문자열과 null도 간다. 버린 뒤에도 다음 글은 그대로 간다.
    for (const std::u8string& text : { std::u8string { u8"\"글\"" }, std::u8string { u8"null" }, std::u8string { u8" [1, 2.5] " } })
    {
        CAPTURE(narrow(text));
        from = page.mark();
        page.post(a, text);
        page.publish();
        REQUIRE(page.deliver_eventually(value, a));
        CHECK(page.since(from, webview_event_kind::post_message_dropped).empty());
    }

    // 앱이 옮기는 중에는 앞 문서의 출처를 적어도, 갈 곳의 출처를 적어도 보내지 않는다.
    for (const std::u8string& origin : { b, a })
    {
        from = page.mark();
        page.navigate(b + u8"/slow-" + number(++value));
        page.post(origin, number(value));
        page.require_drop(u8"post message: navigation in progress");
        REQUIRE(page.wait_ready(from, b + u8"/slow-" + number(value)));
        REQUIRE_FALSE(page.echoed(value, a));
        REQUIRE_FALSE(page.echoed(value, b));
        // 다음 갈래를 위해 처음 문서로 돌아간다.
        from = page.mark();
        page.navigate(a + u8"/a-" + number(value));
        page.publish();
        REQUIRE(page.wait_ready(from, a + u8"/a-" + number(value)));
    }

    // 페이지가 스스로 옮겨 가는 중이다. 갈 곳의 출처를 적은 글이 앞 문서에 닿지 않는다.
    from = page.mark();
    page.post(a, u8"{\"go\":\"" + b + u8"/slow-page\"}");
    page.publish();
    REQUIRE(page.wait([&] { return page.since(from, webview_event_kind::navigation_started).empty() == false; }));
    for (const std::u8string& origin : { b, a })
    {
        page.post(origin, number(++value));
        page.require_drop(u8"post message: navigation in progress");
    }
    REQUIRE(page.wait_ready(from, b + u8"/slow-page"));
    REQUIRE_FALSE(page.echoed(value, a));
    REQUIRE_FALSE(page.echoed(value, b));
    page.post(a, number(++value));
    page.require_drop(u8"post message: origin mismatch");
    REQUIRE(page.deliver_eventually(value, b));

    // 문서를 바꾸지 않고 끝나는 항해 뒤에도 보낼 수 있다 (조각, 같은 조각, 204, 내려받기).
    for (const std::u8string_view target : { u8"/slow-page#part", u8"/slow-page#part", u8"/slow-page#other", u8"/empty", u8"/file" })
    {
        CAPTURE(std::string(target.begin(), target.end()));
        page.navigate(b + std::u8string { target });
        page.publish();
        page.settle();
        REQUIRE(page.deliver_eventually(value, b));
    }

    // 페이지가 문서를 둔 채 주소를 바꾸어도 마찬가지다.
    for (const std::u8string_view command : { u8"{\"push\":\"/pushed\"}", u8"{\"back\":true}", u8"{\"go\":\"#jump\"}", u8"{\"go\":\"#jump\"}", u8"{\"back\":true}" })
    {
        CAPTURE(std::string(command.begin(), command.end()));
        page.post(b, std::u8string { command });
        page.publish();
        page.settle();
        REQUIRE(page.deliver_eventually(value, b));
    }

    // 로컬 파일이다. scheme을 허락하지 않은 웹뷰는 그 문서로 가지 않고, 지금 문서는 `file://`의 상대가 아니다.
    struct local_page
    {
        std::filesystem::path path { std::filesystem::temp_directory_path() / (L"luil-webview-post-" + std::to_wstring(GetCurrentProcessId()) + L".html") };

        local_page()
        {
            std::ofstream { path, std::ios::binary } << page_html;
        }
        ~local_page()
        {
            std::error_code ignored {};
            std::filesystem::remove(path, ignored);
        }
    };
    const local_page local {};
    const std::u8string local_url { u8"file:///" + local.path.generic_u8string() };
    from = page.mark();
    page.navigate(local_url);
    page.publish();
    page.settle();
    REQUIRE(page.since(from, webview_event_kind::navigation_blocked).size() == 1);
    page.post(u8"file://", number(++value));
    page.require_drop(u8"post message: origin mismatch");
    REQUIRE(page.deliver_eventually(value, b));

    page.allow_local_files();
    from = page.mark();
    page.navigate(local_url);
    page.post(u8"file://", number(++value));
    page.require_drop(u8"post message: navigation in progress");
    // 주소의 글자는 브라우저가 고쳐 적을 수 있어 파일 이름만 본다.
    REQUIRE(page.wait([&] {
        const auto messages { page.since(from, webview_event_kind::web_message_received) };
        return std::any_of(messages.begin(), messages.end(), [&local](const webview_event& event) {
            return event.message == u8"\"ready\"" && event.url.starts_with(u8"file:///") && event.url.ends_with(local.path.filename().u8string());
        });
    }));
    REQUIRE_FALSE(page.echoed(value, u8"file://"));
    page.post(u8"file://", number(++value));
    REQUIRE(page.wait([&] { return page.echoed(value, u8"file://"); }));
    page.post(b, number(++value));
    page.require_drop(u8"post message: origin mismatch");
    page.post(local_url, number(++value));
    page.require_drop(u8"post message: invalid target origin");
    REQUIRE_FALSE(page.echoed(value, u8"file://"));

    // 알림은 페이지 사건의 상한을 지나지 않는다.
    page.quiet_events();
    page.post(a, number(++value));
    page.require_drop(u8"post message: origin mismatch");
}
#endif

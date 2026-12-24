#include "loopback_http_server.h"
#include "win32/webview_host.h"
#include "win32/win32_drop.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include <dcomp.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <catch2/catch_test_macros.hpp>

// 실제 WebView2 런타임에서 표면의 OS 끌기가 페이지에 닿는지 본다 (webview-composition-design.md).
//  - `luil_tests "[.webview-drop]"`로 따로 올린다. 자리의 임자를 고르는 규칙만 보는 시험은 win32_drop_tests.cpp에 있다.
#if LUIL_TESTS_WEBVIEW
namespace {
    using Microsoft::WRL::ComPtr;
    using luil::webview_event;
    using luil::webview_event_kind;

    [[nodiscard]] luil::testing::loopback_response respond(const luil::testing::loopback_request& request)
    {
        luil::testing::loopback_response response {};
        response.headers.emplace_back("Content-Type", "text/html; charset=utf-8");
        // 놓기를 다루지 않는 페이지다.
        if (request.target == "/plain")
        {
            response.body = luil::testing::loopback_bytes(R"html(<!doctype html><meta charset="utf-8"><body style="margin:0;height:100vh">plain<script>chrome.webview.postMessage('plain');</script>)html");
            return response;
        }
        response.body = luil::testing::loopback_bytes(R"html(<!doctype html><meta charset="utf-8"><body style="margin:0;height:100vh"><script>
const post=m=>chrome.webview.postMessage(m);
addEventListener('dragenter',e=>{e.preventDefault();post('enter '+Math.round(e.clientX*devicePixelRatio)+','+Math.round(e.clientY*devicePixelRatio));});
addEventListener('dragover',e=>{e.preventDefault();e.dataTransfer.dropEffect='copy';});
addEventListener('dragleave',e=>{if(!e.relatedTarget)post('leave');});
addEventListener('drop',async e=>{e.preventDefault();const f=e.dataTransfer.files[0];post(f?'file '+f.name+' '+await f.text():'text '+e.dataTransfer.getData('text/plain'));});
post('ready');
</script>)html");
        return response;
    }

    // 셸의 빈 데이터 객체에 그 형식의 UTF-16 글을 싣는다. 파일 목록이 없는 글·주소 끌기다.
    [[nodiscard]] bool put_text(IDataObject* const data, const CLIPFORMAT format, const std::wstring& text)
    {
        const std::size_t size { (text.size() + 1) * sizeof(wchar_t) };
        const HGLOBAL storage { GlobalAlloc(GMEM_MOVEABLE, size) };
        if (storage == nullptr)
            return false;
        std::memcpy(GlobalLock(storage), text.c_str(), size);
        GlobalUnlock(storage);
        FORMATETC description { format, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
        STGMEDIUM medium {};
        medium.tymed = TYMED_HGLOBAL;
        medium.hGlobal = storage;
        // 성공하면 객체가 블록의 임자다.
        if (SUCCEEDED(data->SetData(&description, &medium, TRUE)))
            return true;
        GlobalFree(storage);
        return false;
    }

    // 표면 대신 선다. 페이지의 자리는 웹뷰 host에 묻고, tree의 호출은 센다.
    class page_host final : public luil::win32::drop_target_host
    {
    public:
        explicit page_host(luil::win32::webview_host& webviews)
            : webviews_ { webviews }
        {
        }

        bool file_drag_entered(float, float, luil::win32::os_drag_data) override
        {
            ++tree_entered;
            return true;
        }

        bool file_drag_moved(float, float) override
        {
            return true;
        }

        void file_drag_left() override
        {
            ++tree_left;
        }

        bool file_drag_dropped(float, float, const luil::win32::os_drag_data&, IDataObject*, DWORD) override
        {
            ++tree_dropped;
            return true;
        }

        std::u8string drop_page_at(const float x, const float y) override
        {
            return webviews_.drop_page_at(u8"", static_cast<int>(x), static_cast<int>(y));
        }

        luil::win32::page_drop_receiver* page_receiver() noexcept override
        {
            return &webviews_;
        }

        int tree_entered { 0 };
        int tree_left { 0 };
        int tree_dropped { 0 };

    private:
        luil::win32::webview_host& webviews_;
    };
}

TEST_CASE("A file dragged over a webview reaches the page", "[win32][webview][.webview-drop]")
{
    REQUIRE(SUCCEEDED(OleInitialize(nullptr)));
    struct apartment
    {
        ~apartment()
        {
            OleUninitialize();
        }
    };
    const apartment cleanup {};

    const std::filesystem::path folder { std::filesystem::temp_directory_path() / L"luil-webview-drop-test" };
    std::filesystem::create_directories(folder);
    const std::filesystem::path file { folder / L"dropped.txt" };
    {
        std::ofstream stream { file, std::ios::binary };
        stream << "dropped-content";
    }

    luil::testing::loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler(&respond);

    // 자리와 끌기의 좌표가 물리 픽셀이 되게 창을 띄우는 동안 배율 인식을 켠다. 라이브러리의 창은 늘 그렇다.
    struct dpi_awareness
    {
        DPI_AWARENESS_CONTEXT before { SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2) };
        ~dpi_awareness()
        {
            static_cast<void>(SetThreadDpiAwarenessContext(before));
        }
    };
    const dpi_awareness awareness {};

    // 화면 좌표가 곧 client 좌표가 되게 원점에 둔다. 창은 보이지 않는다.
    const HWND window { CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 400, 300, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr) };
    REQUIRE(window != nullptr);
    ComPtr<IDCompositionDevice> composition {};
    ComPtr<IDCompositionTarget> composition_target {};
    ComPtr<IDCompositionVisual> root {};
    REQUIRE(SUCCEEDED(DCompositionCreateDevice(nullptr, IID_PPV_ARGS(&composition))));
    REQUIRE(SUCCEEDED(composition->CreateTargetForHwnd(window, TRUE, &composition_target)));
    REQUIRE(SUCCEEDED(composition->CreateVisual(&root)));
    REQUIRE(SUCCEEDED(composition_target->SetRoot(root.Get())));
    REQUIRE(SUCCEEDED(composition->Commit()));

    std::vector<std::u8string> messages {};
    std::vector<webview_event> events {};
    luil::ui_webview view {};
    view.id = u8"page";
    view.user_data_folder = folder.u8string();
    view.policy.allowed_schemes = { u8"http" };
    view.on_event = [](webview_event event) { return luil::app_message { std::move(event) }; };
    view.navigate_url = server.url("/page");
    view.navigate_revision = 1;

    {
        luil::win32::webview_host webviews {};
        webviews.set_deliver([&messages, &events](luil::app_message message) {
            const auto* event { message.get<webview_event>() };
            if (event == nullptr)
                return;
            events.push_back(*event);
            if (event->kind == webview_event_kind::web_message_received)
                messages.push_back(event->message);
        });
        // 배율이 1이 아닌 자리로 잰다. 끌기의 좌표는 포인터처럼 물리 픽셀이라야 한다.
        const luil::webview_layout layout { .x = 10, .y = 20, .width = 300, .height = 200, .uncovered = true, .scale = 2.0f };

        const auto wait = [&](const auto& done) {
            const auto deadline { std::chrono::steady_clock::now() + std::chrono::seconds { 20 } };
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
                const luil::win32::webview_target target { &view, window };
                webviews.synchronize({ &target, 1 }, composition.Get());
                webviews.apply_layout(view.id, layout, root.Get());
                MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
            }
            return true;
        };
        // 바꾼 정책이 웹뷰에 닿게 frame 몇 개를 게시한다.
        const auto settle = [&] {
            const auto until { std::chrono::steady_clock::now() + std::chrono::milliseconds { 400 } };
            static_cast<void>(wait([until] { return std::chrono::steady_clock::now() >= until; }));
        };
        const auto heard = [&](const std::u8string_view text) {
            return std::find(messages.begin(), messages.end(), u8"\"" + std::u8string { text } + u8"\"") != messages.end();
        };
        REQUIRE(wait([&] { return heard(u8"ready"); }));

        ComPtr<IShellItem> item {};
        ComPtr<IDataObject> data {};
        REQUIRE(SUCCEEDED(SHCreateItemFromParsingName(file.c_str(), nullptr, IID_PPV_ARGS(&item))));
        REQUIRE(SUCCEEDED(item->BindToHandler(nullptr, BHID_DataObject, IID_PPV_ARGS(&data))));

        page_host host { webviews };
        auto* const target { new luil::win32::surface_drop_target { window, host } };
        constexpr DWORD source { DROPEFFECT_COPY | DROPEFFECT_MOVE | DROPEFFECT_LINK };
        DWORD effect { source };
        REQUIRE(target->DragEnter(data.Get(), MK_LBUTTON, POINTL { 50, 60 }, &effect) == S_OK);
        // 페이지의 답은 렌더러 프로세스를 다녀와 뒤이은 이동에서 온다.
        const auto copy_over = [&] {
            effect = source;
            return target->DragOver(MK_LBUTTON, POINTL { 50, 60 }, &effect) == S_OK && effect == DROPEFFECT_COPY;
        };
        REQUIRE(wait(copy_over));
        // 페이지가 받은 자리는 웹뷰 왼쪽 위 기준이다.
        static_cast<void>(wait([&] { return heard(u8"enter 40,40"); }));
        for (const std::u8string& message : messages)
            UNSCOPED_INFO(std::string(message.begin(), message.end()));
        REQUIRE(heard(u8"enter 40,40"));

        // 웹뷰 밖으로 나가면 페이지는 떠남을 받고 tree가 진입을 받는다.
        effect = source;
        REQUIRE(target->DragOver(MK_LBUTTON, POINTL { 5, 5 }, &effect) == S_OK);
        REQUIRE(effect == DROPEFFECT_COPY);
        REQUIRE(host.tree_entered == 1);
        REQUIRE(wait([&] { return heard(u8"leave"); }));

        REQUIRE(wait(copy_over));
        REQUIRE(host.tree_left == 1);
        effect = source;
        REQUIRE(target->Drop(data.Get(), 0, POINTL { 50, 60 }, &effect) == S_OK);
        CHECK(effect == DROPEFFECT_COPY);
        REQUIRE(wait([&] { return heard(u8"file dropped.txt dropped-content"); }));
        CHECK(host.tree_dropped == 0);

        // 파일이 아닌 글 끌기도 페이지의 것이다.
        ComPtr<IDataObject> text_data {};
        REQUIRE(SUCCEEDED(SHCreateDataObject(nullptr, 0, nullptr, nullptr, IID_PPV_ARGS(&text_data))));
        REQUIRE(put_text(text_data.Get(), CF_UNICODETEXT, L"dropped-text"));
        const auto taken = [&] {
            effect = source;
            return target->DragOver(MK_LBUTTON, POINTL { 50, 60 }, &effect) == S_OK && effect != DROPEFFECT_NONE;
        };
        effect = source;
        REQUIRE(target->DragEnter(text_data.Get(), MK_LBUTTON, POINTL { 50, 60 }, &effect) == S_OK);
        REQUIRE(wait(taken));
        effect = source;
        REQUIRE(target->Drop(text_data.Get(), 0, POINTL { 50, 60 }, &effect) == S_OK);
        REQUIRE(wait([&] { return heard(u8"text dropped-text"); }));
        CHECK(host.tree_dropped == 0);

        // 놓기를 다루지 않는 페이지에 파일을 놓으면 runtime이 그 파일을 새 창으로 열려 한다. 기본 정책이 막아야 한다.
        view.navigate_url = server.url("/plain");
        ++view.navigate_revision;
        REQUIRE(wait([&] { return heard(u8"plain"); }));
        const std::size_t before { events.size() };
        effect = source;
        REQUIRE(target->DragEnter(data.Get(), MK_LBUTTON, POINTL { 50, 60 }, &effect) == S_OK);
        REQUIRE(wait(copy_over));
        effect = source;
        REQUIRE(target->Drop(data.Get(), 0, POINTL { 50, 60 }, &effect) == S_OK);
        const auto blocked = [&] {
            return std::any_of(events.begin() + static_cast<std::ptrdiff_t>(before), events.end(), [](const webview_event& event) {
                return event.kind == webview_event_kind::navigation_blocked && event.url.starts_with(u8"file:");
            });
        };
        REQUIRE(wait(blocked));

        // 주소도 새 창 요청이다. 새 창을 이 웹뷰에서 여는 정책을 켜야 그 주소로 옮겨 간다.
        const std::u8string address { server.url("/plain?dropped") };
        const std::wstring wide_address(address.begin(), address.end());
        ComPtr<IDataObject> address_data {};
        REQUIRE(SUCCEEDED(SHCreateDataObject(nullptr, 0, nullptr, nullptr, IID_PPV_ARGS(&address_data))));
        REQUIRE(put_text(address_data.Get(), static_cast<CLIPFORMAT>(RegisterClipboardFormatW(CFSTR_INETURLW)), wide_address));
        REQUIRE(put_text(address_data.Get(), CF_UNICODETEXT, wide_address));
        const auto drop_address = [&] {
            effect = source;
            REQUIRE(target->DragEnter(address_data.Get(), MK_LBUTTON, POINTL { 50, 60 }, &effect) == S_OK);
            REQUIRE(wait(taken));
            effect = source;
            REQUIRE(target->Drop(address_data.Get(), 0, POINTL { 50, 60 }, &effect) == S_OK);
        };
        const auto reported = [&](const webview_event_kind kind) {
            return std::any_of(events.begin() + static_cast<std::ptrdiff_t>(before), events.end(),
                [&address, kind](const webview_event& event) { return event.kind == kind && event.url == address; });
        };
        drop_address();
        REQUIRE(wait([&] { return reported(webview_event_kind::navigation_blocked); }));
        view.policy.open_new_windows_here = true;
        settle();
        drop_address();
        REQUIRE(wait([&] { return reported(webview_event_kind::navigation_completed); }));
        target->Release();
        webviews.shutdown();
    }
    DestroyWindow(window);
    CHECK(std::filesystem::exists(file));
}
#endif

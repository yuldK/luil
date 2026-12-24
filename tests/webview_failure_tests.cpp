#include "win32/webview_failure.h"
#include "win32/composition_device.h"
#include "win32/webview_host.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <wrl/client.h>

#include <catch2/catch_test_macros.hpp>

namespace {
    using luil::webview_creation_failure;
    using luil::win32::minimum_webview_runtime_build;
    using luil::win32::webview_environment_failure_for;
    using luil::win32::webview_runtime_build_number;
    using luil::win32::webview_runtime_too_old_message;

    void pump_messages()
    {
        MSG message {};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
}

#if LUIL_TESTS_WEBVIEW
// 실제 WebView2 런타임을 띄운다. 창은 보이지 않고 빈 문서만 연다. 런타임이 없거나 낮은 자리에서는 건너뛴다.
TEST_CASE("A ready webview reports surface transitions even with a zero page event budget", "[win32][webview][webview-presentation][desktop]")
{
    REQUIRE(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
    // 건너뛰거나 중간에 실패해도 뒤의 시험에 창과 COM 상태를 남기지 않는다.
    struct apartment
    {
        ~apartment()
        {
            CoUninitialize();
        }
    };
    const apartment cleanup {};
    struct hidden_window
    {
        HWND handle { CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 100, 100, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr) };

        ~hidden_window()
        {
            if (handle != nullptr)
                DestroyWindow(handle);
        }
    };
    const hidden_window window {};
    REQUIRE(window.handle != nullptr);

    luil::win32::composition_host composition {};
    std::u8string error {};
    auto* const device { composition.acquire(error) };
    REQUIRE(device != nullptr);
    // host는 부서지면서도 아래 콜백을 부를 수 있어 콜백이 만지는 것을 먼저 세운다.
    std::vector<bool> reports {};
    std::vector<HWND> children {};
    luil::webview_event not_created {};
    luil::win32::webview_host host {};
    host.set_structure_reporter([&](const std::u8string& anchor, const std::u8string& id) { children.push_back(host.automation_window(anchor, id)); });
    host.set_deliver([&](luil::app_message message) {
        const auto* const event { message.get<luil::webview_event>() };
        if (event == nullptr)
            return;
        if (event->kind == luil::webview_event_kind::presentation_changed)
            reports.push_back(event->presentation_available);
        else if (event->kind == luil::webview_event_kind::creation_failed)
            not_created = *event;
    });
    luil::ui_webview view {};
    view.id = u8"preview";
    view.user_data_folder = (std::filesystem::temp_directory_path() / L"luil-webview-presentation-test").u8string();
    view.policy.maximum_events_per_second = 0;
    view.policy.allowed_schemes = { u8"about" };
    view.navigate_url = u8"about:blank";
    view.navigate_revision = 1;
    view.on_event = [](luil::webview_event event) { return luil::app_message { std::move(event) }; };
    view.report_presentation = true;
    luil::win32::webview_target target { &view, window.handle };
    host.synchronize({ &target, 1 }, device);
    const auto timeout { std::chrono::steady_clock::now() + std::chrono::seconds { 15 } };
    while (reports.empty() && not_created.failure == webview_creation_failure::none && std::chrono::steady_clock::now() < timeout)
    {
        pump_messages();
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
    }
    const std::string reason { not_created.error.begin(), not_created.error.end() };
    if (not_created.failure == webview_creation_failure::runtime_missing || not_created.failure == webview_creation_failure::runtime_too_old)
        SKIP("WebView2 runtime is not usable here: " << reason);
    INFO(reason);
    REQUIRE(not_created.failure == webview_creation_failure::none);
    REQUIRE(reports == std::vector<bool> { false });
    target.has_layer = true;
    host.synchronize({ &target, 1 }, device);
    host.synchronize({ &target, 1 }, device);
    host.apply_layout(view.id, {}, nullptr);
    host.apply_layout(view.id, { .width = 80, .height = 80 }, nullptr);
    REQUIRE(reports == std::vector<bool> { false, true, false });
    Microsoft::WRL::ComPtr<IDCompositionVisual> underlay {};
    REQUIRE(SUCCEEDED(device->CreateVisual(&underlay)));
    const luil::webview_layout visible { .width = 80, .height = 80, .uncovered = true };
    const auto navigation_deadline { std::chrono::steady_clock::now() + std::chrono::seconds { 10 } };
    while (children.empty() && std::chrono::steady_clock::now() < navigation_deadline)
    {
        pump_messages();
        host.apply_layout(view.id, visible, underlay.Get());
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
    }
    REQUIRE(children.size() == 1);
    REQUIRE(children.front() != nullptr);
    REQUIRE(host.opens_hole(view.id));
    Microsoft::WRL::ComPtr<IDCompositionVisual> overlay {};
    REQUIRE(SUCCEEDED(device->CreateVisual(&overlay)));
    view.layer = luil::webview_layer::overlay;
    host.synchronize({ &target, 1 }, device);
    auto above { visible };
    above.layer = view.layer;
    host.apply_layout(view.id, above, overlay.Get());
    REQUIRE(host.standing(view.id));
    REQUIRE_FALSE(host.opens_hole(view.id));
    REQUIRE(host.automation_window({}, view.id) == children.front());
    above.uncovered = false;
    host.apply_layout(view.id, above, overlay.Get());
    REQUIRE_FALSE(host.standing(view.id));
    host.apply_layout(view.id, {}, underlay.Get());
    host.apply_layout(view.id, {}, underlay.Get());
    REQUIRE(children.size() == 2);
    REQUIRE(children.back() == nullptr);
    host.shutdown();
}
#endif

namespace {
    void verify_failures(const bool runtime)
    {
        // 실행 파일 아래에는 프로필을 만들 수 없다. 실제 런타임도 환경 생성에서 멈춘다.
        wchar_t executable[MAX_PATH] {};
        REQUIRE(GetModuleFileNameW(nullptr, executable, MAX_PATH) > 0);
        luil::ui_webview first {};
        first.id = u8"first";
        first.user_data_folder = (std::filesystem::path { executable } / L"profile").u8string();
        first.policy.maximum_events_per_second = 0;
        first.on_event = [](luil::webview_event event) { return luil::app_message { std::move(event) }; };
        luil::ui_webview second { first };
        second.id = u8"second";
        const luil::win32::webview_target views[] { { &first, GetDesktopWindow() }, { &second, GetDesktopWindow() } };
        std::vector<std::u8string> failed {};
        luil::win32::webview_host host {};
        using host_type = luil::win32::webview_host;
        struct startup
        {
            int attempts { 0 };
            int finished { 0 };
            HRESULT result { E_PENDING };
        };
        // 시간 초과 뒤에 도착하는 콜백도 관측 값을 안전하게 쓸 수 있어야 한다.
        const auto status { std::make_shared<startup>() };
        host.set_environment_factory([status, runtime](const wchar_t* folder, host_type::environment_completion complete) -> HRESULT {
            ++status->attempts;
            if (runtime == false)
                return E_ACCESSDENIED;
            const auto observed = [status, complete = std::move(complete)](const HRESULT result, ICoreWebView2Environment* environment) {
                ++status->finished;
                status->result = result;
                complete(result, environment);
            };
            const HRESULT begun { host_type::start_environment(folder, observed) };
            if (FAILED(begun))
            {
                ++status->finished;
                status->result = begun;
            }
            return begun;
        });
        host.set_deliver([&](luil::app_message message) {
            if (const auto* event { message.get<luil::webview_event>() }; event != nullptr && event->kind == luil::webview_event_kind::creation_failed)
                failed.push_back(event->id);
        });
        const auto check_requests = [&] {
            host.synchronize(views, nullptr);
            // 어떤 런타임은 환경을 만든 뒤 컨트롤러 생성 시점에 프로필 오류를 돌려준다.
            // 이때 두 번째 요청은 이미 성공한 환경을 재사용한다.
            const auto deadline { std::chrono::steady_clock::now() + std::chrono::seconds { 10 } };
            while (runtime && failed.size() < 2 && std::chrono::steady_clock::now() < deadline)
            {
                pump_messages();
                host.synchronize(views, nullptr);
                MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
            }
            host.synchronize(views, nullptr);
            host.synchronize(views, nullptr);
            CAPTURE(status->attempts, status->finished, status->result);
#if LUIL_TESTS_WEBVIEW
            REQUIRE(status->attempts > 0);
#endif
            if (runtime)
            {
                INFO("WebView2 environment startup timed out before the controller stage");
                REQUIRE(status->finished == status->attempts);
            }
            INFO("Expected exactly one creation_failed notification per requested ID");
            std::sort(failed.begin(), failed.end());
            REQUIRE(failed == std::vector<std::u8string> { u8"first", u8"second" });
        };
        check_requests();
        host.synchronize({}, nullptr);
        failed.clear();
        check_requests();
        host.shutdown();
    }
}

TEST_CASE("Immediate creation failure notifies each requested webview once", "[win32][webview][webview-failure-once][desktop]")
{
    verify_failures(false);
}

#if LUIL_TESTS_WEBVIEW
// 실제 WebView2 런타임을 띄운다. 프로필이 틀려 실패하면서 화면에 Edge 오류 창이 뜨므로 기본 실행에서 뺀다.
//  - `luil_tests "[.webview-runtime-failure]"`로 따로 올린다. 대역으로 보는 같은 흐름은 위의 시험이 늘 돈다.
TEST_CASE("WebView2 startup with an invalid profile notifies both requested IDs", "[win32][webview][.webview-runtime-failure]")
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
    verify_failures(true);
}
#endif

#if LUIL_TESTS_WEBVIEW
TEST_CASE("A webview whose user-data folder changed is rebuilt on the new folder", "[win32][webview]")
{
    std::vector<std::wstring> folders {};
    luil::win32::webview_host host {};
    // 환경 생성을 끝내지 않는 대역이라 런타임 없이 어느 자리를 부탁했는지만 본다.
    host.set_environment_factory([&folders](const wchar_t* folder, luil::win32::webview_host::environment_completion) -> HRESULT {
        folders.emplace_back(folder);
        return S_OK;
    });
    luil::ui_webview view {};
    view.id = u8"view";
    view.user_data_folder = u8"profile-a";
    const luil::win32::webview_target target { &view, GetDesktopWindow() };
    host.synchronize({ &target, 1 }, nullptr);
    host.synchronize({ &target, 1 }, nullptr);
    view.user_data_folder = u8"profile-b";
    host.synchronize({ &target, 1 }, nullptr);
    host.synchronize({ &target, 1 }, nullptr);
    host.shutdown();
    REQUIRE(folders == std::vector<std::wstring> { L"profile-a", L"profile-b" });
}
#endif

TEST_CASE("A failed webview is tried again when its anchor or user-data folder changes", "[win32][webview]")
{
    std::vector<std::wstring> folders {};
    std::size_t failures { 0 };
    luil::win32::webview_host host {};
    // 만들기를 곧바로 실패시키는 대역이라 런타임 없이 돈다.
    host.set_environment_factory([&folders](const wchar_t* folder, luil::win32::webview_host::environment_completion) -> HRESULT {
        folders.emplace_back(folder);
        return E_ACCESSDENIED;
    });
    host.set_deliver([&failures](luil::app_message message) {
        if (const auto* event { message.get<luil::webview_event>() }; event != nullptr && event->kind == luil::webview_event_kind::creation_failed)
            ++failures;
    });
    luil::ui_webview view {};
    view.id = u8"view";
    view.user_data_folder = u8"profile-a";
    view.on_event = [](luil::webview_event event) { return luil::app_message { std::move(event) }; };
    const luil::win32::webview_target target { &view, GetDesktopWindow() };
    // 같은 값을 다시 실은 게시는 다시 만들지 않는다.
    const auto publish = [&host, &target] {
        host.synchronize({ &target, 1 }, nullptr);
        host.synchronize({ &target, 1 }, nullptr);
    };
    publish();
    REQUIRE(failures == 1);
    view.user_data_folder = u8"profile-b";
    publish();
    REQUIRE(failures == 2);
    view.anchor = u8"side";
    publish();
    REQUIRE(failures == 3);
    host.shutdown();
#if LUIL_TESTS_WEBVIEW
    REQUIRE(folders == std::vector<std::wstring> { L"profile-a", L"profile-b", L"profile-b" });
#endif
}

TEST_CASE("The loader's file-not-found result means the WebView2 runtime is missing", "[win32][webview]")
{
    REQUIRE(webview_environment_failure_for(HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)) == webview_creation_failure::runtime_missing);
}

TEST_CASE("Other environment results are environment failures", "[win32][webview]")
{
    // 프로필 자리에 쓸 수 없거나, 같은 자리를 다른 설정의 환경이 쓰고 있는 것이 흔한 까닭이다.
    REQUIRE(webview_environment_failure_for(E_ACCESSDENIED) == webview_creation_failure::environment_failed);
    REQUIRE(webview_environment_failure_for(HRESULT_FROM_WIN32(ERROR_INVALID_STATE)) == webview_creation_failure::environment_failed);
    REQUIRE(webview_environment_failure_for(E_UNEXPECTED) == webview_creation_failure::environment_failed);
}

TEST_CASE("The runtime build number is the third component of the browser version", "[win32][webview]")
{
    REQUIRE(webview_runtime_build_number(L"152.0.4191.62") == 4191);
    REQUIRE(webview_runtime_build_number(L"120.0.2210.55") == 2210);
    REQUIRE(webview_runtime_build_number(L"119.0.2151.97") < minimum_webview_runtime_build);
    // 세 번째 수로 끝나도 읽는다.
    REQUIRE(webview_runtime_build_number(L"120.0.2210") == 2210);
}

TEST_CASE("An unreadable runtime version reads as build zero", "[win32][webview]")
{
    REQUIRE(webview_runtime_build_number(nullptr) == 0);
    REQUIRE(webview_runtime_build_number(L"") == 0);
    REQUIRE(webview_runtime_build_number(L"120.0") == 0);
    REQUIRE(webview_runtime_build_number(L"120-0.2210.55") == 0);
}

TEST_CASE("The environment failure message says when the runtime is missing", "[win32][webview]")
{
    const std::u8string missing { luil::win32::webview_environment_failure_message(HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND)) };
    REQUIRE(missing.find(u8"not installed") != std::u8string::npos);
    REQUIRE(missing.find(u8"80070002") != std::u8string::npos);

    const std::u8string denied { luil::win32::webview_environment_failure_message(E_ACCESSDENIED) };
    REQUIRE(denied.find(u8"not installed") == std::u8string::npos);
    REQUIRE(denied.find(u8"80070005") != std::u8string::npos);
}

TEST_CASE("The too-old message names the found and required builds", "[win32][webview]")
{
    const std::u8string message { webview_runtime_too_old_message(L"119.0.2151.97") };
    REQUIRE(message.find(u8"119.0.2151.97") != std::u8string::npos);
    REQUIRE(message.find(u8"2210") != std::u8string::npos);

    const std::u8string unknown { webview_runtime_too_old_message(nullptr) };
    REQUIRE(unknown.find(u8"unknown version") != std::u8string::npos);
}

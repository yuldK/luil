#include "luil/ui/ui_tree.h"
#include "luil/win32/win32_window.h"
#include "win32/error_box.h"
#include "win32/window_messages.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/reporters/catch_reporter_event_listener.hpp>
#include <catch2/reporters/catch_reporter_registrars.hpp>

#include <objbase.h>
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <exception>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace {
    // 어떤 시험도 실제 오류 상자를 띄우지 않는다. 상자는 사람이 누를 때까지 돌아오지 않아 시험 전체가 멈춘다.
    //  - 상자를 기다리는 시험은 그 안에서 자기 것을 다시 건다.
    class error_box_guard final : public Catch::EventListenerBase
    {
    public:
        using EventListenerBase::EventListenerBase;

        void testCaseStarting(const Catch::TestCaseInfo&) override
        {
            const auto refuse = [](HWND, const std::wstring&, const std::wstring&) { FAIL_CHECK("An error box appeared in a test that did not expect one"); };
            box_.emplace(refuse);
        }

        void testCaseEnded(const Catch::TestCaseStats&) override
        {
            box_.reset();
        }

    private:
        std::optional<luil::win32::scoped_error_box> box_ {};
    };
    CATCH_REGISTER_LISTENER(error_box_guard)

    constexpr const wchar_t* failure_class_name { L"Luil.Test.RuntimeFailure" };

    // logic thread를 던져 멈추게 하는 메시지다.
    struct stop_logic
    {
        std::string what {};

        [[nodiscard]] bool operator==(const stop_logic&) const noexcept = default;
    };

    struct close_intent
    {
        [[nodiscard]] bool operator==(const close_intent&) const noexcept = default;
    };

    class failure_driver final : public luil::logic_driver
    {
    public:
        explicit failure_driver(std::shared_ptr<luil::ui_frame> frame)
            : frame_ { std::move(frame) }
        {
        }

        void handle(luil::app_message message) override
        {
            if (const auto* const stop { message.get<stop_logic>() }; stop != nullptr)
                throw std::runtime_error { stop->what };
            if (message.get<close_intent>() != nullptr)
                closed_.store(true);
        }

        [[nodiscard]] std::shared_ptr<const luil::ui_frame> make_frame() override
        {
            return frame_;
        }

        [[nodiscard]] luil::app_message make_close_message() override
        {
            return luil::app_message { close_intent {} };
        }

        [[nodiscard]] bool shutdown_completed() const override
        {
            return closed_.load();
        }

    private:
        std::shared_ptr<luil::ui_frame> frame_ {};
        std::atomic<bool> closed_ { false };
    };

    // F5에서 던져 input thread를 멈추게 하는 정책이다.
    class throwing_policy final : public luil::interaction_policy
    {
    public:
        [[nodiscard]] std::vector<luil::input_action> on_key(const luil::ui_tree*, const luil::key_pressed_event&, const luil::interaction_snapshot&) override
        {
            throw std::runtime_error { "on_key" };
        }
    };

    // 창 하나를 띄우고 첫 frame에서 `exercise`를 한 번 부른다. 통지와 창 수명의 순서를 적는다.
    class failure_probe final : public luil::win32::window_delegate
    {
    public:
        HWND window { nullptr };
        std::function<void(luil::app_host&)> exercise {};
        std::function<void(luil::app_host&)> on_start {};
        // 시작 훅이 던진다. `run`을 부른 쪽까지 나가야 하므로 `guarded`로 붙들지 않는다.
        bool start_throws { false };
        // 시작 훅이 주 창을 부순다. `start_throws`와 함께면 부순 뒤에 던진다.
        bool start_destroys { false };
        std::function<void(luil::app_host&, const luil::app_ui_command&)> on_command {};
        // 통지마다 부른다. 답이 `on_runtime_failure`의 답이다.
        std::function<bool(luil::app_host&, const luil::runtime_failure&)> on_failure {};
        std::shared_ptr<luil::ui_frame> frame { std::make_shared<luil::ui_frame>() };
        luil::interaction_policy* policy { nullptr };
        std::vector<luil::runtime_failure> failures {};
        // 일어난 일의 순서다: `failure`, `box`, `placement`(통지 뒤의 배치 보고만), `destroying`.
        std::vector<std::string> order {};
        std::wstring box_text {};
        HWND box_owner { nullptr };
        bool quit_pending_at_box { false };
        int close_calls { 0 };
        bool wrong_thread { false };
        std::exception_ptr error {};

        void on_native_window_created(luil::app_host&, void* const handle) override
        {
            window = static_cast<HWND>(handle);
        }

        void on_started(luil::app_host& host) override
        {
            if (start_destroys)
                DestroyWindow(window);
            if (start_throws)
                throw std::runtime_error { "start" };
            if (on_start != nullptr)
                guarded([&] { on_start(host); });
        }

        void execute_app_ui_command(luil::app_host& host, const luil::app_ui_command& command) override
        {
            if (on_command != nullptr)
                guarded([&] { on_command(host, command); });
        }

        void on_native_window_destroying(luil::app_host&) override
        {
            order.emplace_back("destroying");
        }

        void on_native_frame(luil::app_host& host, const luil::ui_frame&) override
        {
            if (exercised_ || IsWindowVisible(window) == FALSE)
                return;
            exercised_ = true;
            guarded([&] { exercise(host); });
        }

        [[nodiscard]] bool on_runtime_failure(luil::app_host& host, const luil::runtime_failure& failure) override
        {
            failures.push_back(failure);
            order.emplace_back("failure");
            wrong_thread = wrong_thread || GetCurrentThreadId() != GetWindowThreadProcessId(window, nullptr);
            return on_failure != nullptr && on_failure(host, failure);
        }

        [[nodiscard]] luil::app_message make_window_placement_message(const luil::window_placement&) override
        {
            if (failures.empty() == false)
                order.emplace_back("placement");
            return {};
        }

        [[nodiscard]] int run(const std::function<void(luil::win32::window_config&)>& adjust = {})
        {
            const luil::win32::com_sta_scope com {};
            const auto show = [this](const HWND owner, const std::wstring& text, const std::wstring&) {
                order.emplace_back("box");
                box_text = text;
                box_owner = owner;
                MSG message {};
                quit_pending_at_box = PeekMessageW(&message, nullptr, WM_QUIT, WM_QUIT, PM_NOREMOVE) != FALSE;
            };
            const luil::win32::scoped_error_box box { show };
            frame->close = [this] {
                ++close_calls;
                return luil::input_action { luil::ui_command::application_exit };
            };
            failure_driver driver { frame };
            luil::win32::window_config config {};
            config.class_name = failure_class_name;
            config.caption.title = u8"runtime failure";
            config.renderer = luil::renderer_mode::cpu;
            if (adjust != nullptr)
                adjust(config);
            const int code { luil::win32::run_application_window(config, { &driver, policy, this }) };
            MSG message {};
            static_cast<void>(PeekMessageW(&message, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE));
            if (error != nullptr)
                std::rethrow_exception(error);
            return code;
        }

        // 창 콜백 안의 REQUIRE 실패가 창 프로시저의 방벽에 삼켜지지 않게 붙들어 둔다.
        void guarded(const std::function<void()>& body)
        {
            try
            {
                body();
            }
            catch (...)
            {
                error = std::current_exception();
                PostMessageW(window, luil::win32::app_close_message, 0, 0);
            }
        }

        // 이 창에 쌓인 메시지를 조건이 설 때까지 돌린다. 대화상자의 모달 루프를 흉내 낸다.
        [[nodiscard]] bool pump_until(const std::function<bool()>& done) const
        {
            const auto deadline { std::chrono::steady_clock::now() + std::chrono::seconds { 3 } };
            while (done() == false)
            {
                if (std::chrono::steady_clock::now() >= deadline)
                    return false;
                MSG message {};
                while (PeekMessageW(&message, window, WM_APP, 0xBFFF, PM_REMOVE))
                    DispatchMessageW(&message);
                std::this_thread::sleep_for(std::chrono::milliseconds { 1 });
            }
            return true;
        }

    private:
        bool exercised_ { false };
    };

    // 열린 메뉴를 닫는 한 번짜리 timer다.
    void CALLBACK close_menu(HWND, UINT, const UINT_PTR timer, DWORD)
    {
        KillTimer(nullptr, timer);
        EndMenu();
    }

    // 없는 폴더 안의 경로다. 저장은 늘 실패한다.
    [[nodiscard]] std::u8string unwritable_path(const std::u8string& name)
    {
        return (std::filesystem::temp_directory_path() / L"luil-missing-folder" / name).u8string();
    }

    void capture(luil::app_host& host, const std::u8string& path, const std::u8string& surface = {})
    {
        host.post_capture_command(luil::capture_request { path, surface });
    }
}

TEST_CASE("A stopped logic thread reaches the app before the window closes by itself", "[win32][window][runtime-failure][desktop]")
{
    failure_probe probe {};
    probe.on_failure = [](luil::app_host& host, const luil::runtime_failure&) { return host.faulted(); };
    probe.exercise = [](luil::app_host& host) { host.post_app_message(luil::app_message { stop_logic { "the app broke" } }); };

    // 아무도 닫기를 누르지 않는다. 돌아온 것이 곧 창이 스스로 닫혔다는 뜻이다.
    REQUIRE(probe.run() == 1);
    REQUIRE(probe.failures.size() == 1);
    REQUIRE(probe.failures[0].kind == luil::runtime_failure_kind::worker_stopped);
    REQUIRE(probe.failures[0].fatal);
    REQUIRE(probe.failures[0].message == u8"The logic thread stopped on an exception: the app broke");
    REQUIRE_FALSE(probe.wrong_thread);
    // 앱이 받았으면 상자를 띄우지 않는다. 마지막 배치 보고와 창 정리 알림은 통지 뒤에 온다.
    REQUIRE(probe.order == std::vector<std::string> { "failure", "placement", "destroying" });
    // 닫힘 훅이 낼 동작은 받을 logic이 없다.
    REQUIRE(probe.close_calls == 0);
}

TEST_CASE("A stopped input thread is reported the same way", "[win32][window][runtime-failure][desktop]")
{
    throwing_policy policy {};
    failure_probe probe {};
    probe.policy = &policy;
    probe.on_failure = [](luil::app_host&, const luil::runtime_failure&) { return true; };
    probe.exercise = [](luil::app_host& host) { host.post_raw_input(luil::key_pressed_event { luil::key_code::f5 }); };

    REQUIRE(probe.run() == 1);
    REQUIRE(probe.failures.size() == 1);
    REQUIRE(probe.failures[0].kind == luil::runtime_failure_kind::worker_stopped);
    REQUIRE(probe.failures[0].message == u8"The input thread stopped on an exception: on_key");
}

TEST_CASE("A fatal failure that the app does not take is shown to the user once", "[win32][window][runtime-failure][desktop]")
{
    failure_probe probe {};
    SECTION("the hook answers no")
    {
        probe.on_failure = [](luil::app_host&, const luil::runtime_failure&) { return false; };
    }
    SECTION("the hook throws")
    {
        probe.on_failure = [](luil::app_host&, const luil::runtime_failure&) -> bool { throw std::runtime_error { "hook" }; };
    }
    probe.exercise = [](luil::app_host& host) { host.post_app_message(luil::app_message { stop_logic { "the app broke" } }); };

    REQUIRE(probe.run() == 1);
    REQUIRE(probe.order == std::vector<std::string> { "failure", "box", "placement", "destroying" });
    REQUIRE(probe.box_owner == probe.window);
    REQUIRE(probe.box_text.find(L"the app broke") != std::wstring::npos);
    // 종료 신호가 먼저 가면 실제 상자는 뜨자마자 닫힌다.
    REQUIRE_FALSE(probe.quit_pending_at_box);
}

TEST_CASE("Closing a window whose logic thread stopped still tells the app first", "[win32][window][runtime-failure][desktop]")
{
    luil::ui_command command { luil::ui_command::window_close };
    SECTION("the user closes it")
    {
    }
    SECTION("the app asked to exit")
    {
        command = luil::ui_command::application_exit;
    }
    failure_probe probe {};
    probe.on_failure = [](luil::app_host&, const luil::runtime_failure&) { return true; };
    probe.exercise = [&probe, command](luil::app_host& host) {
        host.post_app_message(luil::app_message { stop_logic { "the app broke" } });
        const auto deadline { std::chrono::steady_clock::now() + std::chrono::seconds { 3 } };
        while (host.faulted() == false && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds { 1 });
        REQUIRE(host.faulted());
        host.post_ui_command(command);
        SendMessageW(probe.window, luil::win32::ui_command_request_message, 0, 0);
        SendMessageW(probe.window, WM_CLOSE, 0, 0);
        REQUIRE(IsWindow(probe.window) != FALSE);
    };

    REQUIRE(probe.run() == 1);
    REQUIRE(probe.failures.size() == 1);
    REQUIRE(probe.close_calls == 0);
}

TEST_CASE("A modal dialog over the window holds the failure back until it closes", "[win32][window][runtime-failure][desktop]")
{
    failure_probe probe {};
    probe.on_failure = [](luil::app_host&, const luil::runtime_failure&) { return true; };
    probe.exercise = [&probe](luil::app_host& host) {
        // 모달 대화상자는 주인 창을 막고 자기 루프를 돈다.
        EnableWindow(probe.window, FALSE);
        host.post_app_message(luil::app_message { stop_logic { "the app broke" } });
        REQUIRE(probe.pump_until([&] { return host.faulted(); }));
        const auto settled { std::chrono::steady_clock::now() + std::chrono::milliseconds { 100 } };
        REQUIRE(probe.pump_until([&] { return std::chrono::steady_clock::now() >= settled; }));
        REQUIRE(probe.failures.empty());
        REQUIRE(IsWindow(probe.window) != FALSE);
        EnableWindow(probe.window, TRUE);
    };

    REQUIRE(probe.run() == 1);
    REQUIRE(probe.failures.size() == 1);
}

namespace {
    // 파일 대화상자의 루프 안에서 도는 timer가 보는 것이다. `TIMERPROC`에는 인자를 실을 자리가 없다.
    struct file_dialog_watch
    {
        failure_probe* probe { nullptr };
        luil::app_host* host { nullptr };
        std::chrono::steady_clock::time_point started {};
        std::optional<std::chrono::steady_clock::time_point> faulted {};
        HWND dialog { nullptr };
        UINT_PTR timer { 0 };
        bool owned_by_secondary { false };
        bool held_back { false };
    };

    file_dialog_watch dialog_watch {};

    BOOL CALLBACK find_dialog(const HWND window, const LPARAM parameter)
    {
        wchar_t name[16] {};
        if (GetClassNameW(window, name, 16) == 0 || std::wstring_view { name } != L"#32770" || GetWindow(window, GW_OWNER) == nullptr || IsWindowVisible(window) == FALSE)
            return TRUE;
        *reinterpret_cast<HWND*>(parameter) = window;
        return FALSE;
    }

    void CALLBACK watch_file_dialog(HWND, UINT, const UINT_PTR timer, DWORD)
    {
        const auto now { std::chrono::steady_clock::now() };
        const bool late { now - dialog_watch.started > std::chrono::seconds { 15 } };
        if (dialog_watch.dialog == nullptr)
        {
            EnumThreadWindows(GetCurrentThreadId(), &find_dialog, reinterpret_cast<LPARAM>(&dialog_watch.dialog));
            if (dialog_watch.dialog != nullptr)
            {
                dialog_watch.owned_by_secondary = GetWindow(dialog_watch.dialog, GW_OWNER) != dialog_watch.probe->window && IsWindowEnabled(dialog_watch.probe->window) != FALSE;
                dialog_watch.host->post_app_message(luil::app_message { stop_logic { "the app broke" } });
            }
            else if (late)
            {
                // 대화상자가 서지 않는 환경이다.
                KillTimer(nullptr, timer);
                PostMessageW(dialog_watch.probe->window, luil::win32::app_close_message, 0, 0);
            }
            return;
        }
        // 대화상자가 떠 있는데 통지가 왔다. 창이 닫히며 host가 사라졌을 수 있어 더 보지 않는다.
        if (dialog_watch.probe->failures.empty() == false)
        {
            KillTimer(nullptr, timer);
            PostMessageW(dialog_watch.dialog, WM_CLOSE, 0, 0);
            return;
        }
        if (dialog_watch.faulted.has_value() == false && dialog_watch.host->faulted())
            dialog_watch.faulted = now;
        // 멈춘 뒤 통지가 올 시간을 주고 닫는다.
        if ((dialog_watch.faulted.has_value() && now - *dialog_watch.faulted > std::chrono::milliseconds { 500 }) || late)
        {
            KillTimer(nullptr, timer);
            dialog_watch.held_back = dialog_watch.faulted.has_value() && dialog_watch.probe->failures.empty() && IsWindow(dialog_watch.probe->window) != FALSE;
            PostMessageW(dialog_watch.dialog, WM_CLOSE, 0, 0);
        }
    }
}

// 주인이 보조 창인 파일 대화상자는 주 창을 막지 않는다. 실제 셸 대화상자를 띄우므로 기본 실행에서 뺀다.
//  - `luil_tests "[.file-dialog-runtime]"`로 따로 올린다.
TEST_CASE("A file dialog owned by a secondary window holds the failure back until it closes", "[win32][window][runtime-failure][.file-dialog-runtime]")
{
    failure_probe probe {};
    probe.on_failure = [](luil::app_host&, const luil::runtime_failure&) { return true; };
    luil::ui_window side { .id = u8"side", .width = 400, .height = 280 };
    probe.frame->windows.push_back(std::move(side));
    probe.frame->file_dialog = luil::file_dialog_request { .id = 1, .owner_surface = u8"side" };
    dialog_watch = { .probe = &probe };
    probe.exercise = [](luil::app_host& host) {
        dialog_watch.host = &host;
        dialog_watch.started = std::chrono::steady_clock::now();
        // 이 호출이 돌아간 뒤에 대화상자가 열리고, 그 루프가 timer를 돌린다.
        dialog_watch.timer = SetTimer(nullptr, 0, 20, &watch_file_dialog);
        REQUIRE(dialog_watch.timer != 0);
    };

    const int code { probe.run() };
    // 창이 대화상자보다 먼저 닫혔으면 timer가 남아 있을 수 있다.
    KillTimer(nullptr, dialog_watch.timer);
    if (dialog_watch.dialog == nullptr)
        SKIP("The file dialog could not open here");
    REQUIRE(dialog_watch.owned_by_secondary);
    REQUIRE(dialog_watch.held_back);
    REQUIRE(code == 1);
    REQUIRE(probe.failures.size() == 1);
}

TEST_CASE("An open menu holds the failure back until it closes", "[win32][window][runtime-failure][desktop]")
{
    failure_probe probe {};
    probe.on_failure = [](luil::app_host&, const luil::runtime_failure&) { return true; };
    bool menu_ran { false };
    probe.exercise = [&](luil::app_host& host) {
        host.post_app_message(luil::app_message { stop_logic { "the app broke" } });
        const std::unique_ptr<std::remove_pointer_t<HMENU>, decltype(&DestroyMenu)> menu { CreatePopupMenu(), &DestroyMenu };
        REQUIRE(AppendMenuW(menu.get(), MF_STRING, 1, L"item") != FALSE);
        // 메뉴의 루프가 이 timer를 돌린다. 통지가 올 시간을 준 뒤에 메뉴를 닫는다.
        REQUIRE(SetTimer(nullptr, 0, 400, &close_menu) != 0);
        const auto opened { std::chrono::steady_clock::now() };
        static_cast<void>(TrackPopupMenu(menu.get(), TPM_RETURNCMD, 0, 0, 0, probe.window, nullptr));
        // 메뉴가 서지 못한 환경에서는 곧바로 돌아온다. 그때는 이 시험이 물을 것이 없다.
        menu_ran = std::chrono::steady_clock::now() - opened >= std::chrono::milliseconds { 300 };
        REQUIRE(host.faulted());
        REQUIRE(IsWindow(probe.window) != FALSE);
        REQUIRE(probe.failures.empty());
    };

    REQUIRE(probe.run() == 1);
    REQUIRE(probe.failures.size() == 1);
    if (menu_ran == false)
        SKIP("The menu could not open here");
}

TEST_CASE("A capture that cannot be written tells the app which request failed", "[win32][window][runtime-failure][capture][desktop]")
{
    const std::u8string first { unwritable_path(u8"첫째.webp") };
    const std::u8string second { unwritable_path(u8"second.webp") };
    failure_probe probe {};
    probe.exercise = [&](luil::app_host& host) {
        capture(host, first);
        capture(host, second, u8"ghost");
        // 바로 부르지 않는다. 창의 자기 차례에 하나씩 온다.
        SendMessageW(probe.window, luil::win32::capture_request_message, 0, 0);
        REQUIRE(probe.failures.empty());
        REQUIRE(probe.pump_until([&] { return probe.failures.size() == 2; }));
        // 화면을 남기지 못했다고 앱이 끝나지는 않는다.
        REQUIRE(IsWindow(probe.window) != FALSE);
        host.post_ui_command(luil::ui_command::application_exit);
    };

    REQUIRE(probe.run() == 0);
    REQUIRE(probe.failures.size() == 2);
    REQUIRE(probe.failures[0].kind == luil::runtime_failure_kind::capture_failed);
    REQUIRE_FALSE(probe.failures[0].fatal);
    REQUIRE(probe.failures[0].path == first);
    REQUIRE(probe.failures[0].surface.empty());
    REQUIRE_FALSE(probe.failures[0].message.empty());
    REQUIRE(probe.failures[1].path == second);
    REQUIRE(probe.failures[1].surface == u8"ghost");
    // 앱이 받지 않아도 계속할 수 있는 실패는 상자를 띄우지 않는다.
    REQUIRE(std::find(probe.order.begin(), probe.order.end(), "box") == probe.order.end());
}

TEST_CASE("A recording that cannot be written carries the path it was started with", "[win32][window][runtime-failure][capture][desktop]")
{
    const std::u8string path { unwritable_path(u8"recording.webp") };
    failure_probe probe {};
    probe.exercise = [&](luil::app_host& host) {
        host.post_capture_command(luil::record_request { luil::record_command::start, path, {} });
        SendMessageW(probe.window, luil::win32::capture_request_message, 0, 0);
        InvalidateRect(probe.window, nullptr, FALSE);
        UpdateWindow(probe.window);
        // 멈추는 요청에는 경로가 없다.
        host.post_capture_command(luil::record_request { luil::record_command::stop, {}, {} });
        REQUIRE(probe.pump_until([&] { return probe.failures.size() == 1; }));
        host.post_capture_command(luil::record_request { luil::record_command::stop, {}, {} });
        REQUIRE(probe.pump_until([&] { return probe.failures.size() == 2; }));
        host.post_ui_command(luil::ui_command::application_exit);
    };

    REQUIRE(probe.run() == 0);
    REQUIRE(probe.failures[0].kind == luil::runtime_failure_kind::capture_failed);
    REQUIRE(probe.failures[0].path == path);
    // 시작한 적 없는 녹화를 멈췄다.
    REQUIRE(probe.failures[1].path.empty());
}

TEST_CASE("A failure hook that runs its own message loop is not entered again", "[win32][window][runtime-failure][desktop]")
{
    failure_probe probe {};
    int depth { 0 };
    int deepest { 0 };
    probe.on_failure = [&](luil::app_host& host, const luil::runtime_failure&) {
        ++depth;
        deepest = std::max(deepest, depth);
        if (probe.failures.size() == 1)
            probe.guarded([&] {
                // 앱이 띄운 대화상자의 루프에서 다른 실패가 나고 사용자가 창을 닫는다.
                capture(host, unwritable_path(u8"nested.webp"));
                const auto settled { std::chrono::steady_clock::now() + std::chrono::milliseconds { 100 } };
                REQUIRE(probe.pump_until([&] { return std::chrono::steady_clock::now() >= settled; }));
                REQUIRE(probe.failures.size() == 1);
                SendMessageW(probe.window, WM_CLOSE, 0, 0);
                REQUIRE(IsWindow(probe.window) != FALSE);
                REQUIRE(probe.close_calls == 0);
            });
        --depth;
        return true;
    };
    probe.exercise = [](luil::app_host& host) { capture(host, unwritable_path(u8"outer.webp")); };

    // 미룬 닫기가 훅 뒤에 다시 와서 앱의 닫힘 훅을 거쳐 창이 닫힌다. 치명 실패가 아니라 종료 코드는 0이다.
    REQUIRE(probe.run() == 0);
    REQUIRE(deepest == 1);
    REQUIRE(probe.failures.size() == 2);
    REQUIRE(probe.close_calls == 1);
}

TEST_CASE("The host stays usable for the hook when the session or the window ends under it", "[win32][window][runtime-failure][desktop]")
{
    failure_probe probe {};
    bool session { false };
    SECTION("the session ends")
    {
        session = true;
    }
    SECTION("the window is destroyed")
    {
    }
    probe.on_failure = [&](luil::app_host& host, const luil::runtime_failure&) {
        probe.guarded([&] {
            if (session)
                SendMessageW(probe.window, WM_ENDSESSION, TRUE, 0);
            else
                DestroyWindow(probe.window);
            // 훅이 쥔 host는 훅이 돌아올 때까지 살아 있다.
            host.post_app_message(luil::app_message { close_intent {} });
            REQUIRE(host.faulted());
        });
        return false;
    };
    probe.exercise = [](luil::app_host& host) { host.post_app_message(luil::app_message { stop_logic { "the app broke" } }); };

    REQUIRE(probe.run() == 1);
    REQUIRE(probe.failures.size() == 1);
    // 띄울 자리가 없어졌으므로 상자는 없다.
    REQUIRE(std::find(probe.order.begin(), probe.order.end(), "box") == probe.order.end());
}

TEST_CASE("The host stays usable for an app command when the window or the session ends under it", "[win32][window][runtime-failure][desktop]")
{
    enum class ending
    {
        close,
        destroy,
        session,
    };
    ending way { ending::close };
    SECTION("the app exits")
    {
    }
    SECTION("the window is destroyed")
    {
        way = ending::destroy;
    }
    SECTION("the session ends")
    {
        way = ending::session;
    }
    failure_probe probe {};
    std::vector<std::uint32_t> commands {};
    bool usable { false };
    probe.on_command = [&](luil::app_host& host, const luil::app_ui_command& command) {
        commands.push_back(command.command);
        if (way == ending::close)
        {
            host.post_ui_command(luil::ui_command::application_exit);
            // 앱이 띄운 모달의 루프가 끝내기 요청과 그것이 낸 닫기를 처리한다.
            SendMessageW(probe.window, luil::win32::ui_command_request_message, 0, 0);
            MSG message {};
            REQUIRE(PeekMessageW(&message, probe.window, WM_CLOSE, WM_CLOSE, PM_REMOVE) != FALSE);
            DispatchMessageW(&message);
            REQUIRE(IsWindow(probe.window) == FALSE);
        }
        else if (way == ending::destroy)
            DestroyWindow(probe.window);
        else
            SendMessageW(probe.window, WM_ENDSESSION, TRUE, 0);
        host.post_app_message(luil::app_message { close_intent {} });
        host.post_ui_command(luil::ui_command::window_minimize);
        REQUIRE_FALSE(host.faulted());
        REQUIRE(host.acquire_frame() != nullptr);
        usable = true;
        // 세션 종료는 창을 남긴다. 실제로는 OS가 프로세스를 거둔다.
        if (way == ending::session)
            PostMessageW(probe.window, WM_CLOSE, 0, 0);
    };
    probe.exercise = [&](luil::app_host& host) {
        host.post_app_ui_command(luil::app_ui_command { 1 });
        host.post_app_ui_command(luil::app_ui_command { 2 });
    };

    REQUIRE(probe.run() == 0);
    REQUIRE(usable);
    // 밀려 있던 둘째 명령은 멈춘 host로 부르지 않는다.
    REQUIRE(commands == std::vector<std::uint32_t> { 1 });
    REQUIRE(std::count(probe.order.begin(), probe.order.end(), "destroying") == 1);
}

TEST_CASE("A modal loop runs the rest of the app command batch before newer commands", "[win32][window][app-command]")
{
    failure_probe probe {};
    std::vector<std::uint32_t> commands {};
    const auto deliver = [&probe] {
        constexpr UINT signal { luil::win32::app_ui_command_request_message };
        MSG message {};
        while (PeekMessageW(&message, probe.window, signal, signal, PM_REMOVE))
            DispatchMessageW(&message);
    };
    probe.on_command = [&](luil::app_host& host, const luil::app_ui_command& command) {
        commands.push_back(command.command);
        if (command.command > 2)
            return;
        const bool first { command.command == 1 };
        REQUIRE(host.post_app_ui_command(luil::app_ui_command { command.command + 2 }));
        // 첫째와 둘째 명령에서 모달을 잇달아 연다. 안쪽에서 묶음을 다 비워도 바깥 호출의 인자는 살아 있다.
        deliver();
        CHECK(commands == std::vector<std::uint32_t> { 1, 2, 3, 4 });
        CHECK(command.argument == (first ? u8"first" : u8"second"));
    };
    probe.on_start = [&](luil::app_host& host) {
        REQUIRE(IsWindowVisible(probe.window) == FALSE);
        REQUIRE(host.post_app_ui_command(luil::app_ui_command { 1, u8"first" }));
        REQUIRE(host.post_app_ui_command(luil::app_ui_command { 2, u8"second" }));
        deliver();
        REQUIRE(DestroyWindow(probe.window));
    };

    REQUIRE(probe.run() == 0);
    CHECK(commands == std::vector<std::uint32_t> { 1, 2, 3, 4 });
}

TEST_CASE("A window that ends inside the start hook still ends the app", "[win32][window][runtime-failure]")
{
    failure_probe probe {};
    probe.exercise = [](luil::app_host&) {};
    probe.on_start = [&probe](luil::app_host& host) {
        DestroyWindow(probe.window);
        host.post_app_message(luil::app_message { close_intent {} });
        REQUIRE_FALSE(host.faulted());
    };

    REQUIRE(probe.run() == 0);
}

TEST_CASE("A start hook that throws reaches the caller of the run and leaves nothing behind", "[win32][window][runtime-failure][exception-barrier][desktop]")
{
    // 이 thread가 자기 apartment를 쥐고 있는가. 창이 세운 겹까지 거뒀으면 부르기 전과 답이 같다.
    // 프로세스의 다른 곳이 올린 암묵 MTA는 이 thread의 것이 아니라 세지 않는다.
    const auto apartment = [] {
        APTTYPE type {};
        APTTYPEQUALIFIER qualifier {};
        const HRESULT answer { CoGetApartmentType(&type, &qualifier) };
        return SUCCEEDED(answer) && qualifier != APTTYPEQUALIFIER_IMPLICIT_MTA;
    };
    const bool before { apartment() };
    // 던지기 전에 훅이 창을 부쉈어도 같다. 창의 파괴가 종료 신호를 남긴다.
    const bool destroys { GENERATE(false, true) };
    CAPTURE(destroys);
    failure_probe probe {};
    probe.start_throws = true;
    probe.start_destroys = destroys;
    probe.exercise = [](luil::app_host& host) { host.post_ui_command(luil::ui_command::application_exit); };

    std::string caught {};
    try
    {
        static_cast<void>(probe.run());
    }
    catch (const std::runtime_error& error)
    {
        caught = error.what();
    }
    CHECK(caught == "start");
    CHECK(IsWindow(probe.window) == FALSE);
    CHECK(probe.order == std::vector<std::string> { "destroying" });
    CHECK(apartment() == before);
    // 남은 종료 신호는 이 thread에서 다시 띄운 창을 곧바로 끝낸다. `run`이 던지면 probe의 청소를 지나지 않는다.
    MSG message {};
    CHECK(PeekMessageW(&message, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE) == FALSE);

    failure_probe again {};
    bool exercised { false };
    again.exercise = [&exercised](luil::app_host& host) {
        exercised = true;
        host.post_ui_command(luil::ui_command::application_exit);
    };
    CHECK(again.run() == 0);
    CHECK(exercised);
}

TEST_CASE("An app command that runs its own message loop holds the failure back until it returns", "[win32][window][runtime-failure][desktop]")
{
    failure_probe probe {};
    bool held_back { false };
    probe.on_failure = [](luil::app_host&, const luil::runtime_failure&) { return true; };
    // 앱이 띄운 모달이 주 창을 막지 않는다 (주인이 없거나 보조 창이다).
    probe.on_command = [&](luil::app_host& host, const luil::app_ui_command&) {
        host.post_app_message(luil::app_message { stop_logic { "the app broke" } });
        REQUIRE(probe.pump_until([&] { return host.faulted(); }));
        const auto settled { std::chrono::steady_clock::now() + std::chrono::milliseconds { 100 } };
        REQUIRE(probe.pump_until([&] { return std::chrono::steady_clock::now() >= settled; }));
        held_back = probe.failures.empty() && IsWindow(probe.window) != FALSE;
    };
    probe.exercise = [](luil::app_host& host) { host.post_app_ui_command(luil::app_ui_command { 1 }); };

    REQUIRE(probe.run() == 1);
    REQUIRE(held_back);
    REQUIRE(probe.failures.size() == 1);
}

#if LUIL_TESTS_WEBVIEW
// 실제 WebView2 런타임을 띄우므로 기본 실행에서 뺀다. `luil_tests "[.webview-session-end]"`로 따로 올린다.
TEST_CASE("A webview that keeps talking after the session ended reaches no stopped host", "[win32][window][webview][.webview-session-end]")
{
    failure_probe probe {};
    int before { 0 };
    int after { 0 };
    bool ended { false };
    luil::ui_webview view {};
    view.id = u8"page";
    view.user_data_folder = (std::filesystem::temp_directory_path() / L"luil-webview-session-end-test").u8string();
    view.policy.allowed_schemes = { u8"data" };
    view.navigate_url = u8"data:text/html,<script>setInterval(()=>chrome.webview.postMessage('tick'),20)</script>";
    view.navigate_revision = 1;
    view.on_event = [&](luil::webview_event event) {
        if (event.kind != luil::webview_event_kind::web_message_received)
            return luil::app_message {};
        ++(ended ? after : before);
        // 앱이 사건을 옮기는 도중에 세션이 끝난다. 이 사건과 뒤의 사건은 멈춘 host로 간다.
        if (ended == false && before == 3)
        {
            ended = true;
            SendMessageW(probe.window, WM_ENDSESSION, TRUE, 0);
        }
        if (after == 3)
            PostMessageW(probe.window, WM_CLOSE, 0, 0);
        return luil::app_message { close_intent {} };
    };
    probe.frame->webviews.push_back(std::move(view));
    // 런타임이 없거나 페이지가 서지 않으면 창을 닫아 시험을 끝낸다.
    UINT_PTR timer { 0 };
    const auto give_up = [](const HWND window, UINT, const UINT_PTR id, DWORD) {
        KillTimer(window, id);
        PostMessageW(window, WM_CLOSE, 0, 0);
    };
    probe.exercise = [&](luil::app_host&) { timer = SetTimer(probe.window, 0x7E57, 20000, give_up); };

    static_cast<void>(probe.run());
    REQUIRE(timer != 0);
    REQUIRE(before == 3);
    REQUIRE(after >= 3);
}
#endif

TEST_CASE("Losing a required GPU while running tells the app before the window closes", "[win32][window][runtime-failure][direct3d][desktop]")
{
    // GPU를 세울 수 없는 환경에서는 창이 뜨기 전에 실패한다. 그때는 이 시험이 물을 것이 없다.
    luil::win32::window_config probe_config {};
    probe_config.class_name = failure_class_name;
    probe_config.smoke_test = true;
    probe_config.renderer = luil::renderer_mode::direct3d;
    {
        const luil::win32::com_sta_scope com {};
        const int code { luil::win32::run_application_window(probe_config, {}) };
        MSG message {};
        static_cast<void>(PeekMessageW(&message, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE));
        if (code != 0)
            SKIP("Direct3D is not available here");
    }

    failure_probe probe {};
    bool accepted { false };
    SECTION("the app takes it")
    {
        accepted = true;
    }
    SECTION("the app does not take it")
    {
    }
    probe.on_failure = [&](luil::app_host&, const luil::runtime_failure&) {
        // 훅이 도는 동안의 그리기는 같은 실패를 되풀이하지 않는다.
        InvalidateRect(probe.window, nullptr, FALSE);
        UpdateWindow(probe.window);
        return accepted;
    };
    probe.exercise = [&probe](luil::app_host&) {
        for (int frame = 0; frame < 4; ++frame)
        {
            InvalidateRect(probe.window, nullptr, FALSE);
            UpdateWindow(probe.window);
        }
        REQUIRE(probe.failures.empty());
    };
    const auto lose_gpu = [](luil::win32::window_config& config) {
        config.renderer = luil::renderer_mode::direct3d;
        config.simulate_direct3d_loss_after_frames = 2;
    };

    REQUIRE(probe.run(lose_gpu) == 1);
    REQUIRE(probe.failures.size() == 1);
    REQUIRE(probe.failures[0].kind == luil::runtime_failure_kind::render_failed);
    REQUIRE(probe.failures[0].fatal);
    REQUIRE(probe.failures[0].surface.empty());
    REQUIRE_FALSE(probe.failures[0].message.empty());
    const std::vector<std::string> expected { accepted ? std::vector<std::string> { "failure", "placement", "destroying" } : std::vector<std::string> { "failure", "box", "placement", "destroying" } };
    REQUIRE(probe.order == expected);
    REQUIRE_FALSE(probe.quit_pending_at_box);
}

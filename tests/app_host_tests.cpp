#include "luil/win32/app_host.h"

#include "host/system_appearance_observer.h"
#include "host/tick_wait.h"
#include "host/ui_request_queue.h"

#include "luil/app/menu_popup.h"
#include "luil/ui/app_message.h"
#include "luil/ui/ui_interaction.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

namespace {
    using namespace std::chrono_literals;

    struct ping_intent
    {
        std::u8string name {};
    };

    struct close_intent
    {
    };

    // 처리 횟수를 세고 그 수를 frame에 싣는 최소 driver다.
    // 기본은 tree 없는 frame이고, 입력을 볼 때만 표면을 채운다.
    class counting_driver final : public luil::win32::logic_driver
    {
    public:
        void start() override
        {
            started.store(true);
        }

        void handle(luil::app_message message) override
        {
            if (message.get<close_intent>() != nullptr)
            {
                closed.store(true);
                return;
            }
            if (message.get<ping_intent>() != nullptr)
            {
                handled_on.store(std::this_thread::get_id());
                pings.fetch_add(1);
            }
        }

        [[nodiscard]] std::shared_ptr<const luil::win32::ui_frame> make_frame() override
        {
            int unset { -1 };
            first_frame_pings.compare_exchange_strong(unset, pings.load());
            auto frame { std::make_shared<luil::win32::ui_frame>() };
            frame->window_placement_revision = static_cast<std::uint64_t>(pings.load());
            if (fill_frame)
                fill_frame(*frame);
            return frame;
        }

        [[nodiscard]] luil::app_message make_close_message() override
        {
            return luil::app_message { close_intent {} };
        }

        [[nodiscard]] bool shutdown_completed() const override
        {
            return closed.load();
        }

        void stop_workers() override
        {
            workers_stopped.store(true);
            if (on_stop_workers)
                on_stop_workers();
        }

        std::function<void(luil::ui_frame&)> fill_frame {};
        // host를 세우기 전에 넣는다. `stop_workers` 안에서 돈다.
        std::function<void()> on_stop_workers {};
        std::atomic<std::thread::id> handled_on {};
        std::atomic<bool> started { false };
        std::atomic<bool> closed { false };
        std::atomic<bool> workers_stopped { false };
        std::atomic<int> pings { 0 };
        std::atomic<int> first_frame_pings { -1 };
    };

    // f5를 앱 메시지로 바꾸는 정책이다.
    // input pump → app inbox 배선을 검증한다.
    class key_policy final : public luil::interaction_policy
    {
    public:
        [[nodiscard]] std::vector<luil::input_action> on_key(const luil::ui_tree*, const luil::key_pressed_event&, const luil::interaction_snapshot&) override
        {
            return { luil::input_action { luil::app_message { ping_intent { u8"key" } } } };
        }
    };

    template<typename condition_type>
    [[nodiscard]] bool wait_until(const condition_type& condition)
    {
        const auto deadline { std::chrono::steady_clock::now() + 3s };
        while (std::chrono::steady_clock::now() < deadline)
        {
            if (condition())
                return true;
            std::this_thread::sleep_for(1ms);
        }
        return condition();
    }
}

TEST_CASE("Appearance publishes one initial message and only effective changes", "[win32][host][appearance]")
{
    class appearance_delegate final : public luil::app_delegate
    {
    public:
        luil::app_message make_system_appearance_message(const luil::system_appearance& value) override
        {
            REQUIRE(value == luil::current_system_appearance());
            return luil::app_message { ping_intent { u8"appearance" } };
        }
    };

    const auto original { luil::current_system_appearance() };
    luil::system_appearance value {};
    luil::app_delegate silent {};
    luil::system_appearance_observer observer {};
    REQUIRE(observer.observe(value, &silent).empty());
    appearance_delegate delegate {};
    luil::system_appearance_observer restart {};
    luil::app_host::config config {};
    config.initial_messages.push_back(restart.observe(value, &delegate));
    REQUIRE(restart.observe(value, &delegate).empty());
    counting_driver driver {};
    luil::app_host host { std::move(config), driver, nullptr };
    REQUIRE(wait_until([&] { return driver.first_frame_pings.load() >= 0; }));
    REQUIRE(driver.first_frame_pings.load() == 1);
    value.contrast_colors.emphasis = 0xff123456;
    REQUIRE(restart.observe(value, &delegate).empty());
    value.high_contrast = true;
    REQUIRE_FALSE(restart.observe(value, &delegate).empty());
    value.contrast_colors.emphasis = 0xff654321;
    REQUIRE_FALSE(restart.observe(value, &delegate).empty());
    value.prefers_light = true;
    REQUIRE_FALSE(restart.observe(value, &delegate).empty());
    value.accent = 0xff345678;
    REQUIRE_FALSE(restart.observe(value, &delegate).empty());
    value.reduce_motion = true;
    REQUIRE_FALSE(restart.observe(value, &delegate).empty());
    value.transparency = false;
    REQUIRE_FALSE(restart.observe(value, &delegate).empty());
    REQUIRE(restart.observe(value, &delegate).empty());
    for (const bool high_contrast : { false, true })
    {
        for (const bool light : { false, true })
        {
            value.high_contrast = high_contrast;
            value.prefers_light = light;
            static_cast<void>(restart.observe(value, nullptr));
            const auto published { luil::current_system_appearance() };
            for (const auto preference : { luil::theme_preference::system, luil::theme_preference::dark, luil::theme_preference::light })
                REQUIRE(luil::resolve_color_theme(preference, published.high_contrast, published.prefers_light) == luil::resolve_color_theme(preference, high_contrast, light));
        }
    }
    REQUIRE(restart.observe(original, nullptr).empty());
}

TEST_CASE("Initial app messages are handled before the first frame", "[win32][host]")
{
    counting_driver driver {};
    luil::app_host::config config {};
    config.initial_messages.push_back(luil::app_message { ping_intent { u8"first" } });
    config.initial_messages.push_back({});
    config.initial_messages.push_back(luil::app_message { ping_intent { u8"second" } });
    {
        luil::app_host host { std::move(config), driver, nullptr };
        REQUIRE(wait_until([&] { return driver.first_frame_pings.load() >= 0; }));
        REQUIRE(driver.first_frame_pings.load() == 2);
    }
    REQUIRE(driver.closed.load());
}

TEST_CASE("Only placeable popup menus receive keys and a restored anchor enables its children again", "[host][popup][menu]")
{
    class menu_policy final : public luil::interaction_policy
    {
    public:
        [[nodiscard]] std::optional<luil::menu_kinds> menu() const override
        {
            return luil::menu_kinds { luil::ui_element_kind::menu, luil::ui_element_kind::menu_item };
        }

        [[nodiscard]] std::vector<luil::input_action> on_key(const luil::ui_tree*, const luil::key_pressed_event& event, const luil::interaction_snapshot&) override
        {
            if (event.key == luil::key_code::enter)
                return { luil::app_message { ping_intent { u8"app" } } };
            return {};
        }
    };

    std::atomic<int> selected {};
    luil::menu_config menu {};
    menu.depth = 1;
    menu.parent_surface = u8"panel";
    menu.items.push_back({ .key = u8"run", .label = u8"Run" });
    menu.default_key = u8"run";
    menu.select = [&](const std::u8string&) {
        ++selected;
        return luil::input_action { luil::app_message { ping_intent { u8"menu" } } };
    };
    const luil::ui_popup child { luil::make_menu_popup(std::move(menu), { .id = u8"child", .anchor = u8"panel", .width = 160.0f }) };
    const luil::ui_popup parent { .id = u8"panel", .width = 100.0f, .height = 100.0f, .tree = std::make_shared<const luil::ui_tree>(nullptr) };
    auto hidden { child };
    hidden.width = 0.0f;
    auto system { parent };
    system.system_anchor = luil::popup_system_anchor {};
    auto empty { parent };
    empty.height = 0.0f;

    // Enter가 앱이나 메뉴에서 처리될 때마다 다음 frame이 선다. 부모는 자식보다 뒤에 선언한다.
    const std::vector<std::vector<luil::ui_popup>> frames {
        { child }, { child, parent }, { hidden, parent }, { child, system }, { child, empty }, { child, parent },
    };
    counting_driver driver {};
    driver.fill_frame = [&](luil::ui_frame& frame) {
        if (frame.window_placement_revision < frames.size())
            frame.popups = frames[frame.window_placement_revision];
    };
    menu_policy policy {};
    luil::app_host host { {}, driver, &policy };
    REQUIRE(wait_until([&] { return host.acquire_frame() != nullptr; }));
    std::size_t step { 0 };
    for (const int expected : { 0, 1, 1, 1, 1, 2 })
    {
        CAPTURE(step);
        if (step % 2 == 1)
            host.post_raw_input(luil::key_pressed_event { luil::key_code::arrow_down });
        host.post_raw_input(luil::key_pressed_event { luil::key_code::enter });
        ++step;
        REQUIRE(wait_until([&] { return host.acquire_frame()->window_placement_revision == step; }));
        CHECK(selected.load() == expected);
    }
}

TEST_CASE("The app host runs the driver on the logic thread and publishes frames", "[win32][host]")
{
    counting_driver driver {};
    key_policy policy {};
    {
        luil::win32::app_host host { luil::win32::app_host::config {}, driver, &policy };
        REQUIRE(wait_until([&] { return driver.started.load(); }));

        // 직접 게시한 앱 메시지가 driver에 닿는다.
        host.post_app_message(luil::app_message { ping_intent { u8"direct" } });
        REQUIRE(wait_until([&] { return driver.pings.load() >= 1; }));

        // raw input은 input thread의 pump가 정책을 거쳐 app inbox로 나른다.
        host.post_raw_input(luil::key_pressed_event { luil::key_code::f5 });
        REQUIRE(wait_until([&] { return driver.pings.load() >= 2; }));

        // frame은 처리 후 게시된다.
        // 최신 frame이 처리 횟수를 반영할 때까지 기다린다.
        REQUIRE(wait_until([&] {
            const std::shared_ptr<const luil::win32::ui_frame> frame { host.acquire_frame() };
            return frame != nullptr && frame->window_placement_revision >= 2u;
        }));

        host.shutdown();
        REQUIRE(driver.closed.load());
        REQUIRE(driver.workers_stopped.load());
    }
    // 소멸자는 shutdown 뒤에도 멱등으로 안전하다.
    REQUIRE(driver.pings.load() >= 2);
}

namespace {
    // 메시지 없이 시간만으로 상태가 바뀌는 driver다.
    // next_tick 예고 → tick 호출 → frame 재게시의 경로를 검증한다.
    class ticking_driver final : public luil::win32::logic_driver
    {
    public:
        void handle(luil::app_message message) override
        {
            if (message.get<close_intent>() != nullptr)
                closed.store(true);
            else
                handled.fetch_add(1);
        }

        [[nodiscard]] std::shared_ptr<const luil::win32::ui_frame> make_frame() override
        {
            auto frame { std::make_shared<luil::win32::ui_frame>() };
            frame->window_placement_revision = static_cast<std::uint64_t>(ticks.load());
            return frame;
        }

        [[nodiscard]] luil::app_message make_close_message() override
        {
            return luil::app_message { close_intent {} };
        }

        [[nodiscard]] bool shutdown_completed() const override
        {
            return closed.load();
        }

        [[nodiscard]] std::optional<std::chrono::steady_clock::time_point> next_tick() override
        {
            handled_at_ask.store(handled.load());
            // 세 번까지만 예고한다.
            // 그 뒤에는 시간 경로가 완전히 잠잔다.
            if (ticks.load() >= 3)
                return std::nullopt;
            return std::chrono::steady_clock::now() + 5ms;
        }

        void tick(std::chrono::steady_clock::time_point) override
        {
            ticks.fetch_add(1);
        }

        std::atomic<bool> closed { false };
        std::atomic<int> ticks { 0 };
        std::atomic<int> handled { 0 };
        // 마지막으로 다음 예고를 물을 때까지 처리한 메시지 수다.
        std::atomic<int> handled_at_ask { 0 };
    };
}

TEST_CASE("The logic thread ticks on schedule without any messages", "[win32][host][tick]")
{
    ticking_driver driver {};
    {
        luil::win32::app_host host { luil::win32::app_host::config {}, driver, nullptr };

        // 메시지를 하나도 보내지 않아도 예고한 시각마다 tick이 돌고
        // 새 frame이 게시된다.
        REQUIRE(wait_until([&] { return driver.ticks.load() >= 3; }));
        REQUIRE(wait_until([&] {
            const std::shared_ptr<const luil::win32::ui_frame> frame { host.acquire_frame() };
            return frame != nullptr && frame->window_placement_revision >= 3u;
        }));
        // 예고가 끝나면 더 돌지 않는다. logic 고리는 메시지를 처리하고 tick을 판정한 뒤에 다음 예고를 묻는다.
        // 표식 메시지까지 처리한 예고 물음이 왔으면 지난 시각을 다시 볼 바퀴가 한 번 지났다.
        host.post_app_message(luil::app_message { ping_intent { u8"marker" } });
        REQUIRE(wait_until([&] { return driver.handled_at_ask.load() >= 1; }));
        REQUIRE(driver.ticks.load() == 3);
    }
}

TEST_CASE("Waiting for a tick rounds the remaining time up so the logic thread does not spin", "[host][tick]")
{
    const std::chrono::steady_clock::time_point now { 10s };
    // 1ms에 못 미치는 나머지는 0이 아니다. 0은 곧바로 돌아오는 대기라 tick 시각까지 헛돌게 된다.
    REQUIRE(luil::tick_receive_wait(now + 1ns, now) == 1ms);
    REQUIRE(luil::tick_receive_wait(now + 900us, now) == 1ms);
    REQUIRE(luil::tick_receive_wait(now + 1ms, now) == 1ms);
    REQUIRE(luil::tick_receive_wait(now + 1001us, now) == 2ms);
    // 때가 됐거나 지난 tick은 기다리지 않는다.
    REQUIRE(luil::tick_receive_wait(now, now) == 0ms);
    REQUIRE(luil::tick_receive_wait(now - 5ms, now) == 0ms);
    // 예고가 없거나 멀면 종료 신호를 확인하는 주기다.
    REQUIRE(luil::tick_receive_wait(std::nullopt, now) == luil::idle_receive_wait);
    REQUIRE(luil::tick_receive_wait(now + 1h, now) == luil::idle_receive_wait);
}

TEST_CASE("Shutting down the host follows the close-first order", "[win32][host]")
{
    counting_driver driver {};
    {
        luil::win32::app_host host { luil::win32::app_host::config {}, driver, nullptr };
        REQUIRE(wait_until([&] { return driver.started.load(); }));
        // shutdown은 소멸자가 부른다.
    }
    REQUIRE(driver.closed.load());
    REQUIRE(driver.workers_stopped.load());
}

TEST_CASE("Workers are stopped on the shutting down thread while the logic thread still handles messages", "[win32][host][shutdown]")
{
    counting_driver driver {};
    luil::win32::app_host host { luil::win32::app_host::config {}, driver, nullptr };
    REQUIRE(wait_until([&] { return driver.started.load(); }));

    std::thread::id stopped_on {};
    bool handled_during_stop { false };
    driver.on_stop_workers = [&] {
        stopped_on = std::this_thread::get_id();
        const int before { driver.pings.load() };
        host.post_app_message(luil::app_message { ping_intent { u8"late" } });
        // 여기서 기다리는 동안 처리되면 `handle`이 `stop_workers`와 겹쳐 돈 것이다.
        handled_during_stop = wait_until([&] { return driver.pings.load() > before; });
    };
    host.shutdown();

    CHECK(stopped_on == std::this_thread::get_id());
    CHECK(handled_during_stop);
    CHECK(driver.handled_on.load() != std::this_thread::get_id());
}

namespace {
    // gate가 열릴 때까지 메시지 하나를 붙잡아 app inbox를 포화 상태로 두는 driver다.
    // 종료 신호만은 gate와 무관하게 즉시 처리한다 — 이 test가 묻는 것은
    // "close가 도착하기만 하면 종료 저장이 도는가"라서 도착 여부만 남겨야 한다.
    class blocking_driver final : public luil::win32::logic_driver
    {
    public:
        void handle(luil::app_message message) override
        {
            if (message.get<close_intent>() != nullptr)
            {
                closed.store(true);
                return;
            }
            holding.store(true);
            while (gate.load() == false)
                std::this_thread::sleep_for(1ms);
            if (const auto* result { message.get<luil::file_dialog_result>() }; result != nullptr)
            {
                dialog_results.push_back(*result);
                dialogs.fetch_add(1);
            }
            if (message.empty())
                ++empty_messages;
            handled.fetch_add(1);
        }

        [[nodiscard]] std::shared_ptr<const luil::win32::ui_frame> make_frame() override
        {
            return std::make_shared<luil::win32::ui_frame>();
        }

        [[nodiscard]] luil::app_message make_close_message() override
        {
            return luil::app_message { close_intent {} };
        }

        [[nodiscard]] bool shutdown_completed() const override
        {
            return closed.load();
        }

        std::atomic<bool> gate { false };
        // gate 앞에서 메시지를 붙잡았다.
        std::atomic<bool> holding { false };
        std::atomic<bool> closed { false };
        std::atomic<int> handled { 0 };
        std::atomic<int> dialogs { 0 };
        int empty_messages { 0 };
        std::vector<luil::file_dialog_result> dialog_results {};
    };

    // 소비를 첫 메시지에 붙잡은 뒤에 app inbox 용량(1024)의 두 배까지 밀어 넣는다.
    // 붙잡기 전에 모두 밀어 넣으면 logic thread가 늦게 첫 메시지를 꺼낸 만큼 자리가 하나 남는다.
    // 첫 메시지를 붙잡았으면 참이다.
    [[nodiscard]] bool saturate(luil::app_host& host, const blocking_driver& driver)
    {
        host.post_app_message(luil::app_message { ping_intent { u8"flood" } });
        const bool held { wait_until([&driver] { return driver.holding.load(); }) };
        for (int index { 1 }; index < 2048; ++index)
            host.post_app_message(luil::app_message { ping_intent { u8"flood" } });
        return held;
    }
}

TEST_CASE("The close message survives a saturated app inbox", "[win32][host][shutdown]")
{
    blocking_driver driver {};
    {
        luil::win32::app_host host { luil::win32::app_host::config {}, driver, nullptr };

        // gate를 닫은 채 app inbox 용량(1024)의 두 배를 밀어 넣는다.
        // 넘친 것은 reject_newest가 버린다 — 여기서 중요한 것은 넘친 쪽이 아니라
        // 이 상태에서 종료 신호가 들어갈 자리가 남아 있지 않다는 사실이다.
        REQUIRE(saturate(host, driver));

        // 넘친 게시는 조용히 버려진다 (reject_newest의 의도된 한계).
        // 유실이 있었다는 사실은 통계로만 관찰된다.
        const auto rejected { host.app_inbox_statistics().rejected };
        REQUIRE(rejected > 0);

        const std::chrono::steady_clock::time_point started { std::chrono::steady_clock::now() };
        std::thread closer { [&host] { host.shutdown(); } };
        // 종료 신호의 게시가 거절될 때마다 이 값이 오른다. 올랐으면 closer가 포화를 만나 다시 넣는 중이다.
        // 그것을 본 뒤에 소비를 풀어 자리를 낸다. 단언은 closer를 거둔 뒤에 한다.
        const bool retried { wait_until([&] { return host.app_inbox_statistics().rejected > rejected; }) };
        driver.gate.store(true);
        closer.join();
        const std::chrono::milliseconds elapsed { std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started) };

        REQUIRE(retried);
        // 종료 신호가 포화에 삼켜지면 이 둘이 함께 무너진다:
        // 종료 저장이 돌지 않고, 대기 상한 3초를 통째로 헛태운다.
        REQUIRE(driver.closed.load());
        // 종료가 `shutdown_limit`(3000ms)을 통째로 태우지 않고 끝났는지를 잰다.
        REQUIRE(elapsed < 2500ms);
        // gate가 열린 뒤 막혀 있던 소비가 실제로 풀렸다는 확인이다.
        REQUIRE(driver.handled.load() > 0);
    }
}

TEST_CASE("File dialog messages reach the app in order after a saturated inbox drains", "[host][file_dialog]")
{
    blocking_driver driver {};
    luil::app_host host { luil::app_host::config {}, driver, nullptr };
    REQUIRE(saturate(host, driver));

    const auto rejected { host.app_inbox_statistics().rejected };
    CHECK(rejected > 0);
    const luil::file_dialog_result chosen { 7, luil::file_dialog_status::chosen, { u8"C:/자료/선택.png" } };
    const luil::file_dialog_result unsupported { 8, luil::file_dialog_status::unsupported };
    host.post_file_dialog_message(luil::app_message { chosen });
    host.post_file_dialog_message({});
    host.post_file_dialog_message(luil::app_message { unsupported });
    CHECK(host.app_inbox_statistics().rejected > rejected);

    // 새 UI wake나 게시 없이 소비 스레드가 자리를 만들기만 하면 두 결과가 도착한다.
    driver.gate.store(true);
    REQUIRE(wait_until([&] { return driver.dialogs.load() >= 2; }));
    host.shutdown();
    const auto posted { host.app_inbox_statistics().posted };
    host.post_file_dialog_message(luil::app_message { unsupported });
    CHECK(host.app_inbox_statistics().posted == posted);
    CHECK(driver.empty_messages == 0);
    REQUIRE(driver.dialog_results.size() == 2);
    CHECK(driver.dialog_results[0].id == chosen.id);
    CHECK(driver.dialog_results[0].status == chosen.status);
    CHECK(driver.dialog_results[0].paths == chosen.paths);
    CHECK(driver.dialog_results[1].id == unsupported.id);
    CHECK(driver.dialog_results[1].status == unsupported.status);
}

// net·미디어 client의 `deliver` 예시가 쓰는 길이다. 답을 가려 볼 수 있게 번호가 있는 메시지를 답으로 삼는다.
TEST_CASE("Worker answers posted holding an empty grant survive a saturated app inbox in order", "[host][net]")
{
    blocking_driver driver {};
    luil::app_host host { luil::app_host::config {}, driver, nullptr };
    REQUIRE(saturate(host, driver));

    const auto rejected { host.app_inbox_statistics().rejected };
    CHECK(rejected > 0);
    // 같은 때에 `post_app_message`로 보낸 것은 버려진다. 아래 답들과 견준다.
    host.post_app_message(luil::app_message { luil::file_dialog_result { 100, luil::file_dialog_status::unsupported } });
    CHECK(host.app_inbox_statistics().rejected > rejected);
    const auto answer = [&host] {
        for (std::uint64_t id { 1 }; id <= 3; ++id)
            host.post_app_message_holding(luil::app_message { luil::file_dialog_result { id, luil::file_dialog_status::unsupported } }, {});
    };
    std::thread worker { answer };
    worker.join();

    driver.gate.store(true);
    REQUIRE(wait_until([&] { return driver.dialogs.load() >= 3; }));
    host.shutdown();
    REQUIRE(driver.dialog_results.size() == 3u);
    CHECK(driver.dialog_results[0].id == 1u);
    CHECK(driver.dialog_results[1].id == 2u);
    CHECK(driver.dialog_results[2].id == 3u);
}

namespace {
    // 지정한 콜백 하나에서 던지는 driver다.
    // 스레드 최상단 가드가 예외를 faulted로 바꾸는지 검증한다.
    class throwing_driver final : public luil::win32::logic_driver
    {
    public:
        enum class throw_point
        {
            start,
            handle,
            make_frame,
            tick,
        };

        explicit throwing_driver(const throw_point point)
            : point_ { point }
        {
        }

        void start() override
        {
            if (point_ == throw_point::start)
                throw std::runtime_error { "start" };
        }

        void handle(luil::app_message message) override
        {
            if (message.get<close_intent>() != nullptr)
            {
                closed.store(true);
                return;
            }
            if (point_ == throw_point::handle)
                throw std::runtime_error { "handle" };
        }

        [[nodiscard]] std::shared_ptr<const luil::win32::ui_frame> make_frame() override
        {
            if (point_ == throw_point::make_frame)
                throw std::runtime_error { "make_frame" };
            return std::make_shared<luil::win32::ui_frame>();
        }

        [[nodiscard]] luil::app_message make_close_message() override
        {
            return luil::app_message { close_intent {} };
        }

        [[nodiscard]] bool shutdown_completed() const override
        {
            return closed.load();
        }

        [[nodiscard]] std::optional<std::chrono::steady_clock::time_point> next_tick() override
        {
            // tick 지점 검증에서만 한 번 예고한다.
            if (point_ != throw_point::tick || ticked.load())
                return std::nullopt;
            return std::chrono::steady_clock::now() + 1ms;
        }

        void tick(std::chrono::steady_clock::time_point) override
        {
            ticked.store(true);
            throw std::runtime_error { "tick" };
        }

        std::atomic<bool> closed { false };
        std::atomic<bool> ticked { false };

    private:
        throw_point point_ {};
    };

    // 키 입력에서 던지는 정책이다.
    // input thread의 최상단 가드를 검증한다.
    class throwing_policy final : public luil::interaction_policy
    {
    public:
        [[nodiscard]] std::vector<luil::input_action> on_key(const luil::ui_tree*, const luil::key_pressed_event&, const luil::interaction_snapshot&) override
        {
            throw std::runtime_error { "on_key" };
        }
    };
}

TEST_CASE("A driver exception faults the host instead of terminating the process", "[win32][host][fault]")
{
    const auto verify_fault = [](const throwing_driver::throw_point point, const std::u8string& what, const bool needs_ping) {
        throwing_driver driver { point };
        {
            luil::win32::app_host host { luil::win32::app_host::config {}, driver, nullptr };
            if (needs_ping)
                host.post_app_message(luil::app_message { ping_intent { u8"boom" } });
            REQUIRE(wait_until([&] { return host.faulted(); }));
            // 어느 thread가 무엇으로 멈췄는지가 남는다.
            REQUIRE(host.fault_message() == u8"The logic thread stopped on an exception: " + what);
        }
        // 파괴(=shutdown)가 terminate·hang 없이 여기까지 온 것 자체가 검증이다.
    };

    SECTION("start")
    {
        verify_fault(throwing_driver::throw_point::start, u8"start", false);
    }
    SECTION("make_frame")
    {
        verify_fault(throwing_driver::throw_point::make_frame, u8"make_frame", false);
    }
    SECTION("handle")
    {
        verify_fault(throwing_driver::throw_point::handle, u8"handle", true);
    }
    SECTION("tick")
    {
        verify_fault(throwing_driver::throw_point::tick, u8"tick", false);
    }
}

TEST_CASE("A policy exception faults the host instead of terminating the process", "[win32][host][fault]")
{
    counting_driver driver {};
    throwing_policy policy {};
    {
        luil::win32::app_host host { luil::win32::app_host::config {}, driver, &policy };
        REQUIRE(wait_until([&] { return driver.started.load(); }));
        // pump가 정책을 부르다 던지면 input thread의 가드가 받는다.
        REQUIRE(host.fault_message().empty());
        host.post_raw_input(luil::key_pressed_event { luil::key_code::f5 });
        REQUIRE(wait_until([&] { return host.faulted(); }));
        REQUIRE(host.fault_message() == u8"The input thread stopped on an exception: on_key");
    }
}

namespace {
    // 던지는 것을 시험이 고르는 driver다.
    class chosen_throw_driver final : public luil::win32::logic_driver
    {
    public:
        explicit chosen_throw_driver(std::function<void()> raise)
            : raise_ { std::move(raise) }
        {
        }

        void handle(luil::app_message) override
        {
            raise_();
        }

        [[nodiscard]] std::shared_ptr<const luil::win32::ui_frame> make_frame() override
        {
            return std::make_shared<luil::win32::ui_frame>();
        }

        [[nodiscard]] luil::app_message make_close_message() override
        {
            return {};
        }

        [[nodiscard]] bool shutdown_completed() const override
        {
            return true;
        }

    private:
        std::function<void()> raise_ {};
    };
}

TEST_CASE("A stopped worker wakes the UI thread after the fault is visible", "[win32][host][fault]")
{
    // 멈춘 thread는 더 게시하지 않는다. 이 깨우기가 없으면 UI thread는 다음 이벤트가 올 때까지 모른다.
    std::atomic<int> fault_wakes { 0 };
    std::atomic<int> refusals { 0 };
    std::atomic<luil::win32::app_host*> watched { nullptr };
    luil::win32::app_host::config config {};
    config.wake.snapshot = [&] {
        const luil::win32::app_host* const host { watched.load() };
        if (host == nullptr || host->faulted() == false)
            return true;
        // 메시지 큐가 가득 찬 것처럼 두 번 거절한다. 다시 보내지 않으면 신호는 영영 오지 않는다.
        if (refusals.fetch_add(1) < 2)
            return false;
        // 신호가 왔을 때 내용도 이미 읽을 수 있어야 한다.
        if (host->fault_message().empty() == false)
            fault_wakes.fetch_add(1);
        return true;
    };
    SECTION("logic thread")
    {
        chosen_throw_driver driver { [] { throw std::runtime_error { "handle" }; } };
        luil::win32::app_host host { std::move(config), driver, nullptr };
        watched.store(&host);
        host.post_app_message(luil::app_message { ping_intent { u8"boom" } });
        REQUIRE(wait_until([&] { return fault_wakes.load() > 0; }));
        host.shutdown();
    }
    SECTION("input thread")
    {
        counting_driver driver {};
        throwing_policy policy {};
        luil::win32::app_host host { std::move(config), driver, &policy };
        watched.store(&host);
        host.post_raw_input(luil::key_pressed_event { luil::key_code::f5 });
        REQUIRE(wait_until([&] { return fault_wakes.load() > 0; }));
        host.shutdown();
    }
}

TEST_CASE("The fault message survives text that is not UTF-8 and exceptions without text", "[win32][host][fault]")
{
    const auto message_of = [](std::function<void()> raise) {
        chosen_throw_driver driver { std::move(raise) };
        luil::win32::app_host host { luil::win32::app_host::config {}, driver, nullptr };
        host.post_app_message(luil::app_message { ping_intent { u8"boom" } });
        REQUIRE(wait_until([&] { return host.faulted(); }));
        return host.fault_message();
    };
    REQUIRE(message_of([] { throw std::runtime_error { "bad \xFF byte" }; }) == u8"The logic thread stopped on an exception: bad \uFFFD byte");
    REQUIRE(message_of([] { throw 7; }) == u8"The logic thread stopped on an exception of an unknown type.");
}

namespace {
    // 종료 콜백에서 던지는 driver다.
    // 예외가 채널 close와 join을 건너뛰게 하지 않는지 검증한다.
    class throwing_shutdown_driver final : public luil::win32::logic_driver
    {
    public:
        enum class throw_point
        {
            close_message,
            stop_workers,
        };

        explicit throwing_shutdown_driver(const throw_point point)
            : point_ { point }
        {
        }

        void handle(luil::app_message message) override
        {
            if (message.get<close_intent>() != nullptr)
                closed.store(true);
        }

        [[nodiscard]] std::shared_ptr<const luil::win32::ui_frame> make_frame() override
        {
            return std::make_shared<luil::win32::ui_frame>();
        }

        [[nodiscard]] luil::app_message make_close_message() override
        {
            if (point_ == throw_point::close_message)
                throw std::runtime_error { "make_close_message" };
            return luil::app_message { close_intent {} };
        }

        [[nodiscard]] bool shutdown_completed() const override
        {
            return closed.load();
        }

        void stop_workers() override
        {
            if (point_ == throw_point::stop_workers)
                throw std::runtime_error { "stop_workers" };
        }

        std::atomic<bool> closed { false };

    private:
        throw_point point_ {};
    };

    // cancel이 올 때까지 handle 하나가 돌아오지 않는 driver다.
    // 협력 취소가 종료 예산 안에 logic thread를 꺼내는지 검증한다.
    class stalling_driver final : public luil::win32::logic_driver
    {
    public:
        void handle(luil::app_message message) override
        {
            if (message.get<close_intent>() != nullptr)
            {
                closed.store(true);
                return;
            }
            stalled.store(true);
            // gate도 시한도 없다 — cancel만이 이 대기를 끝낸다.
            while (cancelled.load() == false)
                std::this_thread::sleep_for(1ms);
        }

        void cancel() noexcept override
        {
            cancelled.store(true);
        }

        [[nodiscard]] std::shared_ptr<const luil::win32::ui_frame> make_frame() override
        {
            return std::make_shared<luil::win32::ui_frame>();
        }

        [[nodiscard]] luil::app_message make_close_message() override
        {
            return luil::app_message { close_intent {} };
        }

        [[nodiscard]] bool shutdown_completed() const override
        {
            return closed.load();
        }

        std::atomic<bool> stalled { false };
        std::atomic<bool> cancelled { false };
        std::atomic<bool> closed { false };
    };
}

TEST_CASE("Shutdown finishes cleanup even when driver callbacks throw", "[win32][host][shutdown]")
{
    const auto verify_cleanup = [](const throwing_shutdown_driver::throw_point point) {
        throwing_shutdown_driver driver { point };
        const std::chrono::steady_clock::time_point started { std::chrono::steady_clock::now() };
        {
            luil::win32::app_host host { luil::win32::app_host::config {}, driver, nullptr };
        }
        const std::chrono::milliseconds elapsed { std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started) };
        // 콜백이 던져도 close와 join은 실행되어야 파괴가 제때 끝난다.
        // 종료가 `shutdown_limit`(3000ms)을 통째로 태우지 않고 끝났는지를 잰다.
        REQUIRE(elapsed < 2500ms);
    };

    SECTION("make_close_message")
    {
        verify_cleanup(throwing_shutdown_driver::throw_point::close_message);
    }
    SECTION("stop_workers")
    {
        verify_cleanup(throwing_shutdown_driver::throw_point::stop_workers);
    }
}

TEST_CASE("Cancel frees a stalled driver within the shutdown budget", "[win32][host][shutdown]")
{
    stalling_driver driver {};
    std::chrono::steady_clock::time_point started {};
    {
        luil::win32::app_host host { luil::win32::app_host::config {}, driver, nullptr };
        host.post_app_message(luil::app_message { ping_intent { u8"stall" } });
        REQUIRE(wait_until([&] { return driver.stalled.load(); }));
        started = std::chrono::steady_clock::now();
        // 소멸자의 shutdown이 cancel → 종료 신호 → close 순으로 꺼낸다.
    }
    const std::chrono::milliseconds elapsed { std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started) };
    REQUIRE(driver.cancelled.load());
    REQUIRE(driver.closed.load());
    // 종료가 `shutdown_limit`(3000ms)을 통째로 태우지 않고 끝났는지를 잰다.
    REQUIRE(elapsed < 2500ms);
}

namespace {
    // 키 하나에 햅틱을 돌려주는 정책이다. element 액션이 햅틱을 나르는 길을 대신한다.
    class haptic_key_policy final : public luil::interaction_policy
    {
    public:
        [[nodiscard]] std::vector<luil::input_action> on_key(const luil::ui_tree*, const luil::key_pressed_event&, const luil::interaction_snapshot&) override
        {
            return { luil::input_action { luil::haptic_request { luil::haptic_feedback::confirm } } };
        }
    };
}

TEST_CASE("Haptics reach the platform output from any thread and from input actions", "[win32][host][haptic]")
{
    counting_driver driver {};
    haptic_key_policy policy {};
    std::mutex mutex {};
    std::vector<luil::haptic_feedback> played {};
    luil::win32::app_host::config config {};
    config.haptic = [&](const luil::haptic_feedback feedback) {
        const std::lock_guard lock { mutex };
        played.push_back(feedback);
    };
    const auto played_count = [&] {
        const std::lock_guard lock { mutex };
        return played.size();
    };
    {
        luil::win32::app_host host { std::move(config), driver, &policy };
        // logic이 아닌 아무 thread에서나 부른다.
        std::thread stranger { [&host] { host.perform_haptic(luil::haptic_feedback::tick); } };
        stranger.join();
        REQUIRE(played_count() == 1u);
        // input thread가 정책의 햅틱 액션을 앱 inbox가 아니라 출력으로 넘긴다.
        host.post_raw_input(luil::key_pressed_event { luil::key_code::f5 });
        REQUIRE(wait_until([&] { return played_count() >= 2u; }));
    }
    REQUIRE(played == std::vector<luil::haptic_feedback> { luil::haptic_feedback::tick, luil::haptic_feedback::confirm });
    REQUIRE(driver.pings.load() == 0);

    // 출력이 없는 플랫폼에서는 아무 일도 없다.
    counting_driver quiet {};
    luil::win32::app_host host { luil::win32::app_host::config {}, quiet, nullptr };
    host.perform_haptic(luil::haptic_feedback::reject);
}

TEST_CASE("An app message posted from a foreign thread reaches the driver", "[win32][host]")
{
    counting_driver driver {};
    {
        luil::win32::app_host host { luil::win32::app_host::config {}, driver, nullptr };
        REQUIRE(wait_until([&] { return driver.started.load(); }));

        // `post_app_message`가 UI thread 전용이 아니라는 주석을 코드로 잠근다.
        // app inbox는 MPSC라 낯선 thread가 넣어도 되고, net 계층의 client가 자기
        // pump thread에서 답을 정확히 이 문으로 넘긴다.
        std::thread stranger { [&host] { host.post_app_message(luil::app_message { ping_intent { u8"stranger" } }); } };
        stranger.join();

        REQUIRE(wait_until([&] { return driver.pings.load() >= 1; }));
    }
    REQUIRE(driver.closed.load());
}

TEST_CASE("Permissions pass through to the platform and default to not required", "[win32][host][permission]")
{
    // 묻는 길이 없는 플랫폼(Windows)은 늘 필요 없음이고 묻지 않는다.
    {
        counting_driver driver {};
        luil::win32::app_host host { luil::win32::app_host::config {}, driver, nullptr };
        REQUIRE(host.permission(luil::app_permission::local_network) == luil::permission_state::not_required);
        REQUIRE(host.request_permission(luil::app_permission::local_network) == false);
    }
    // 플랫폼의 조회와 묻기를 아무 thread에서 그대로 부른다.
    counting_driver driver {};
    std::atomic<int> asked { 0 };
    luil::win32::app_host::config config {};
    config.permission = [](const luil::app_permission) { return luil::permission_state::denied; };
    config.request_permission = [&asked](const luil::app_permission) {
        ++asked;
        return true;
    };
    {
        luil::win32::app_host host { std::move(config), driver, nullptr };
        bool requested { false };
        luil::permission_state state { luil::permission_state::not_required };
        const auto from_another_thread = [&] {
            state = host.permission(luil::app_permission::local_network);
            requested = host.request_permission(luil::app_permission::local_network);
        };
        std::thread stranger { from_another_thread };
        stranger.join();
        REQUIRE(state == luil::permission_state::denied);
        REQUIRE(requested);
        REQUIRE(asked.load() == 1);
    }
    // 플랫폼의 예외는 "받지 못함"과 "묻지 않음"으로 끝난다. 받았다고 잘못 답하지 않는다.
    counting_driver throwing_driver {};
    luil::win32::app_host::config throwing {};
    throwing.permission = [](const luil::app_permission) -> luil::permission_state { throw std::runtime_error { "platform" }; };
    throwing.request_permission = [](const luil::app_permission) -> bool { throw std::runtime_error { "platform" }; };
    luil::win32::app_host host { std::move(throwing), throwing_driver, nullptr };
    REQUIRE(host.permission(luil::app_permission::local_network) == luil::permission_state::denied);
    REQUIRE(host.request_permission(luil::app_permission::local_network) == false);
}

namespace {
    // F6에 파일을 잘라내고 F7에 붙여 넣기를 청하는 정책이다.
    class file_clipboard_policy final : public luil::interaction_policy
    {
    public:
        [[nodiscard]] std::vector<luil::input_action> on_key(const luil::ui_tree*, const luil::key_pressed_event& event, const luil::interaction_snapshot&) override
        {
            if (event.key == luil::key_code::f6)
                return { luil::input_action { luil::clipboard_files_copy_request { { u8"C:\\work\\a.txt" }, luil::file_clipboard_intent::cut } } };
            if (event.key == luil::key_code::f7)
                return { luil::input_action { luil::clipboard_files_paste_request { 7u } } };
            return {};
        }
    };
}

namespace {
    // 줄에 옮겨 담을 때 던질 수 있는 요청이다. 메모리가 모자란 넣기를 대신한다.
    struct fragile_request
    {
        explicit fragile_request(const bool fails)
            : fails { fails }
        {
        }
        fragile_request(fragile_request&& other)
            : fails { other.fails }
        {
            if (fails)
                throw std::runtime_error { "store" };
        }
        bool fails { false };
    };
}

namespace {
    // 시스템의 길게 누르기 시간을 덮는다. 스크롤 시간 창은 그보다 짧게 줄이기만 한다.
    [[nodiscard]] std::function<luil::touch_gesture_config(const luil::touch_gesture_config&)> long_press_overlay(const std::chrono::milliseconds time)
    {
        return [time](const luil::touch_gesture_config& app) {
            luil::touch_gesture_config covered { app };
            covered.long_press_time = time;
            covered.pan_start_time = std::min(app.pan_start_time, time - 1ms);
            return covered;
        };
    }
}

TEST_CASE("A system touch overlay is computed from what the app gave and never from an earlier result", "[host][touch]")
{
    counting_driver driver {};
    luil::app_host::config config {};
    config.interaction.touch.pan_start_time = 800ms;
    config.interaction.touch.long_press_time = 1000ms;
    luil::app_host host { std::move(config), driver, nullptr };
    REQUIRE(host.touch_config_in_effect().version == 1);
    REQUIRE(host.touch_config_in_effect().value.pan_start_time == 800ms);

    host.set_touch_config_overlay(long_press_overlay(400ms));
    REQUIRE(host.touch_config_in_effect().version == 2);
    REQUIRE(host.touch_config_in_effect().value.pan_start_time == 399ms);
    // 시스템 시간이 다시 길어지면 앱의 값이 돌아온다.
    host.set_touch_config_overlay(long_press_overlay(1500ms));
    REQUIRE(host.touch_config_in_effect().version == 3);
    REQUIRE(host.touch_config_in_effect().value.pan_start_time == 800ms);
    REQUIRE(host.touch_config_in_effect().value.long_press_time == 1500ms);
    // 결과가 같으면 판이 그대로다.
    host.set_touch_config_overlay(long_press_overlay(1500ms));
    REQUIRE(host.touch_config_in_effect().version == 3);
    // 덮기를 거두면 앱이 준 값이다.
    host.set_touch_config_overlay({});
    REQUIRE(host.touch_config_in_effect().value.long_press_time == 1000ms);
}

TEST_CASE("A gesture the app turned off stays off when the system touch settings change", "[host][touch]")
{
    counting_driver driver {};
    luil::app_host host { luil::app_host::config {}, driver, nullptr };
    host.set_touch_config_overlay(long_press_overlay(300ms));

    luil::touch_gesture_config off {};
    off.pan_enabled = false;
    REQUIRE(host.set_touch_gesture_config(off));
    // 앱의 변경에도 시스템 값이 곧바로 덮인다.
    REQUIRE(host.touch_config_in_effect().value.pan_enabled == false);
    REQUIRE(host.touch_config_in_effect().value.long_press_time == 300ms);
    host.set_touch_config_overlay(long_press_overlay(500ms));
    REQUIRE(host.touch_config_in_effect().value.pan_enabled == false);
    REQUIRE(host.touch_config_in_effect().value.long_press_time == 500ms);

    // 잘못된 값은 거절하고 직전 설정이 남는다.
    const auto before { host.touch_config_in_effect() };
    luil::touch_gesture_config invalid {};
    invalid.pan_start_distance = 0.0f;
    REQUIRE(host.set_touch_gesture_config(invalid) == false);
    REQUIRE(host.touch_config_in_effect().version == before.version);
    REQUIRE(host.touch_config_in_effect().value == before.value);
}

TEST_CASE("A system touch overlay that throws or gives an invalid value leaves what the app gave", "[host][touch]")
{
    counting_driver driver {};
    luil::app_host host { luil::app_host::config {}, driver, nullptr };
    SECTION("invalid")
    {
        host.set_touch_config_overlay(long_press_overlay(1ms));
    }
    SECTION("throws")
    {
        host.set_touch_config_overlay([](const luil::touch_gesture_config&) -> luil::touch_gesture_config { throw std::runtime_error { "overlay" }; });
    }
    luil::touch_gesture_config off {};
    off.pan_enabled = false;
    REQUIRE(host.set_touch_gesture_config(off));
    REQUIRE(host.touch_config_in_effect().value == off);
}

TEST_CASE("App touch changes and system overlays from different threads do not erase each other", "[host][touch]")
{
    counting_driver driver {};
    luil::app_host host { luil::app_host::config {}, driver, nullptr };
    const auto change_system = [&host] {
        for (int index { 0 }; index < 500; ++index)
            host.set_touch_config_overlay(long_press_overlay(std::chrono::milliseconds { 500 + index }));
    };
    std::thread platform { change_system };
    luil::touch_gesture_config config {};
    for (int index { 0 }; index < 501; ++index)
    {
        config.pan_enabled = index % 2 != 0;
        static_cast<void>(host.set_touch_gesture_config(config));
    }
    platform.join();
    REQUIRE(host.touch_config_in_effect().value.pan_enabled == false);
    REQUIRE(host.touch_config_in_effect().value.long_press_time == 999ms);
}

TEST_CASE("File clipboard requests reach the UI thread from input actions and from any thread", "[win32][host][clipboard]")
{
    counting_driver driver {};
    file_clipboard_policy policy {};
    std::atomic<int> wakes { 0 };
    luil::win32::app_host::config config {};
    config.wake.clipboard = [&wakes] { wakes.fetch_add(1); };
    {
        luil::win32::app_host host { std::move(config), driver, &policy };
        // input thread가 정책의 요청을 앱 inbox가 아니라 클립보드 큐로 넘긴다.
        host.post_raw_input(luil::key_pressed_event { luil::key_code::f6 });
        host.post_raw_input(luil::key_pressed_event { luil::key_code::f7 });
        REQUIRE(wait_until([&] { return wakes.load() >= 2; }));
        // logic이 아닌 아무 thread에서나 넣는다 (골라 둔 파일의 복사를 logic이 정한 순간).
        std::thread stranger { [&host] { host.post_clipboard_request(luil::clipboard_files_copy_request { { u8"D:\\b" }, luil::file_clipboard_intent::copy }); } };
        stranger.join();
        REQUIRE(wakes.load() == 3);

        const std::vector<luil::clipboard_request> requests { host.take_clipboard_requests() };
        REQUIRE(requests.size() == 3u);
        const auto* const cut { std::get_if<luil::clipboard_files_copy_request>(&requests[0]) };
        REQUIRE(cut != nullptr);
        REQUIRE(cut->intent == luil::file_clipboard_intent::cut);
        REQUIRE(cut->paths == std::vector<std::u8string> { u8"C:\\work\\a.txt" });
        const auto* const paste { std::get_if<luil::clipboard_files_paste_request>(&requests[1]) };
        REQUIRE(paste != nullptr);
        REQUIRE(paste->tag == 7u);
        REQUIRE(std::get<luil::clipboard_files_copy_request>(requests[2]).intent == luil::file_clipboard_intent::copy);
    }
    REQUIRE(driver.pings.load() == 0);

    // 클립보드 길이 없는 플랫폼에서는 아무 일도 없다.
    counting_driver quiet {};
    luil::win32::app_host host { luil::win32::app_host::config {}, quiet, nullptr };
    host.post_clipboard_request(luil::clipboard_files_paste_request {});
    REQUIRE(host.take_clipboard_requests().empty());
}

TEST_CASE("Clipboard data requests reach the UI thread from any thread", "[win32][host][clipboard]")
{
    counting_driver driver {};
    std::atomic<int> wakes { 0 };
    luil::win32::app_host::config config {};
    config.wake.clipboard = [&wakes] { wakes.fetch_add(1); };
    luil::win32::app_host host { std::move(config), driver, nullptr };

    // 그림은 앱 상태라 logic thread가 넣는다 (image-clipboard-design.md 결정 6). 그림은 같은 값으로 나온다.
    const std::vector<std::uint8_t> pixel { 1, 2, 3, 255 };
    const luil::ui_image image { luil::make_rgba_image(1, 1, pixel) };
    const auto post_from_logic = [&host, &image]() {
        host.post_clipboard_request(luil::clipboard_data_copy_request { u8"name", image, { 0x89u, 0x50u } });
        host.post_clipboard_request(luil::clipboard_data_paste_request { 9u });
    };
    std::thread logic { post_from_logic };
    logic.join();
    REQUIRE(wakes.load() == 2);

    const std::vector<luil::clipboard_request> requests { host.take_clipboard_requests() };
    REQUIRE(requests.size() == 2u);
    const auto* const copy { std::get_if<luil::clipboard_data_copy_request>(&requests[0]) };
    REQUIRE(copy != nullptr);
    REQUIRE(*copy == luil::clipboard_data_copy_request { u8"name", image, { 0x89u, 0x50u } });
    REQUIRE(copy->image.backing() == image.backing());
    const auto* const paste { std::get_if<luil::clipboard_data_paste_request>(&requests[1]) };
    REQUIRE(paste != nullptr);
    REQUIRE(paste->tag == 9u);
    REQUIRE(driver.pings.load() == 0);
}

TEST_CASE("Window commands reach the UI thread from any thread", "[win32][host][command]")
{
    counting_driver driver {};
    std::atomic<int> wakes { 0 };
    luil::win32::app_host::config config {};
    config.wake.ui_command = [&wakes] { wakes.fetch_add(1); };
    {
        luil::win32::app_host host { std::move(config), driver, nullptr };
        // 기다리던 작업이 끝난 logic이 앱을 끝내는 길이다 — 닫힘 훅을 거치지 않는 명령을 고른다.
        std::thread logic { [&host] { host.post_ui_command(luil::ui_command::application_exit); } };
        logic.join();
        REQUIRE(wakes.load() == 1);
        REQUIRE(host.take_ui_commands() == std::vector<luil::ui_command> { luil::ui_command::application_exit });
    }

    // 창 명령의 길이 없는 플랫폼에서는 아무 일도 없다.
    counting_driver quiet {};
    luil::win32::app_host host { luil::win32::app_host::config {}, quiet, nullptr };
    host.post_ui_command(luil::ui_command::window_close);
    REQUIRE(host.take_ui_commands().empty());
}

TEST_CASE("Each queued window command retains whether the app posted it", "[win32][host][command]")
{
    counting_driver driver {};
    luil::win32::app_host::config config {};
    config.wake.ui_command = [] {};
    luil::win32::app_host host { std::move(config), driver, nullptr };
    // 여러 닫기를 한 표식으로 뭉치지 않는다. 입력 액션의 닫기와도 구분한다.
    host.post_ui_command(luil::ui_command::window_close);
    host.post_ui_command(luil::ui_command::window_close);
    luil::access_click_event click {};
    click.actions.push_back(luil::ui_command::window_close);
    host.post_raw_input(std::move(click));
    std::vector<luil::app_host::ui_command_request> requests {};
    REQUIRE(wait_until([&] {
        for (const auto& request : host.take_ui_command_requests())
            requests.push_back(request);
        return requests.size() == 3u;
    }));
    REQUIRE(requests == std::vector<luil::app_host::ui_command_request> {
        { luil::ui_command::window_close, true },
        { luil::ui_command::window_close, true },
        { luil::ui_command::window_close, false },
    });
    REQUIRE(host.take_ui_command_requests().empty());
}

TEST_CASE("Accessibility capture and recording actions reach the UI thread queue", "[win32][host][capture]")
{
    counting_driver driver {};
    std::atomic<int> wakes { 0 };
    luil::app_host::config config {};
    config.wake.capture = [&] { ++wakes; };
    luil::app_host host { std::move(config), driver, nullptr };
    luil::access_click_event click {};
    click.actions = {
        luil::capture_request { u8"shot.webp", u8"popup" },
        luil::record_request { luil::record_command::start, u8"record.webp", u8"tool" },
        luil::record_request { luil::record_command::stop, {}, u8"tool" },
    };
    host.post_raw_input(std::move(click));
    REQUIRE(wait_until([&] { return wakes.load() == 3; }));
    REQUIRE(host.take_capture_requests() == std::vector<luil::capture_command> {
        luil::capture_request { u8"shot.webp", u8"popup" },
        luil::record_request { luil::record_command::start, u8"record.webp", u8"tool" },
        luil::record_request { luil::record_command::stop, {}, u8"tool" },
    });
    REQUIRE(host.take_capture_requests().empty());
}

TEST_CASE("App UI commands and capture requests posted from the logic thread share the action queues in order", "[win32][host][capture][app-ui-command]")
{
    counting_driver driver {};
    std::atomic<int> command_wakes { 0 };
    std::atomic<int> capture_wakes { 0 };
    luil::app_host::config config {};
    config.wake.app_ui_command = [&] { ++command_wakes; };
    config.wake.capture = [&] { ++capture_wakes; };
    {
        luil::app_host host { std::move(config), driver, nullptr };
        // 요소 액션이 낸 것이 먼저 오고, 그다음 logic thread가 게시한 것이 같은 큐에 붙는다.
        luil::access_click_event click {};
        click.actions = { luil::app_ui_command { 4u, u8"from-element" }, luil::capture_request { u8"element.webp" } };
        host.post_raw_input(std::move(click));
        REQUIRE(wait_until([&] { return command_wakes.load() == 1 && capture_wakes.load() == 1; }));
        std::thread logic { [&host] {
            host.post_app_ui_command(luil::app_ui_command { 9u, u8"C:\\out\\build.log" });
            host.post_capture_command(luil::capture_request { u8"done.webp", u8"tool" });
            host.post_capture_command(luil::record_request { luil::record_command::stop, {}, u8"tool" });
        }
    };
        logic.join();
        REQUIRE(command_wakes.load() == 2);
        REQUIRE(capture_wakes.load() == 3);
        REQUIRE(host.take_app_ui_commands() == std::vector<luil::app_ui_command> { { 4u, u8"from-element" }, { 9u, u8"C:\\out\\build.log" } });
        REQUIRE(host.take_capture_requests() == std::vector<luil::capture_command> {
                    luil::capture_request { u8"element.webp" },
                    luil::capture_request { u8"done.webp", u8"tool" },
                    luil::record_request { luil::record_command::stop, {}, u8"tool" },
                });
    }
    REQUIRE(driver.pings.load() == 0);

    // 길이 없는 플랫폼에서는 아무 일도 없다.
    counting_driver quiet {};
    luil::app_host host { luil::app_host::config {}, quiet, nullptr };
    host.post_app_ui_command(luil::app_ui_command { 1u });
    host.post_capture_command(luil::capture_request { u8"x.webp" });
    REQUIRE(host.take_app_ui_commands().empty());
    REQUIRE(host.take_capture_requests().empty());
}

TEST_CASE("A full UI request queue refuses new requests and counts them", "[host][ui-request]")
{
    counting_driver driver {};
    luil::app_host::config config {};
    config.wake.app_ui_command = [] {};
    luil::app_host host { std::move(config), driver, nullptr };
    for (std::uint32_t index { 0 }; index < 1024u; ++index)
        REQUIRE(host.post_app_ui_command(luil::app_ui_command { index }));
    for (std::uint32_t index { 0 }; index < 10u; ++index)
        REQUIRE_FALSE(host.post_app_ui_command(luil::app_ui_command { 5000u }));

    const auto statistics { host.ui_request_queue_statistics() };
    CHECK(statistics.app_ui_commands.posted == 1024u);
    CHECK(statistics.app_ui_commands.rejected == 10u);
    CHECK(statistics.app_ui_commands.peak_depth == 1024u);
    CHECK(statistics.app_ui_commands.dropped_oldest == 0u);
    CHECK(statistics.ui_commands.rejected == 0u);

    // 이미 선 것은 그대로다. 꺼내고 나면 다시 받는다.
    const auto commands { host.take_app_ui_commands() };
    REQUIRE(commands.size() == 1024u);
    CHECK(commands.front() == luil::app_ui_command { 0u });
    CHECK(commands.back() == luil::app_ui_command { 1023u });
    REQUIRE(host.post_app_ui_command(luil::app_ui_command { 1u }));
}

TEST_CASE("Exit and an app close reach a full window command queue once while other commands are refused", "[host][ui-request]")
{
    using request = luil::app_host::ui_command_request;
    counting_driver driver {};
    luil::app_host::config config {};
    config.wake.ui_command = [] {};
    luil::app_host host { std::move(config), driver, nullptr };

    // 상한 아래에서는 같은 명령도 낸 만큼 선다.
    REQUIRE(host.post_ui_command(luil::ui_command::application_exit));
    REQUIRE(host.post_ui_command(luil::ui_command::application_exit));
    REQUIRE(host.take_ui_command_requests() == std::vector<request>(2u, { luil::ui_command::application_exit, true }));

    // 사용자의 닫기는 앱이 낸 닫기를 대신하지 못한다.
    luil::access_click_event click {};
    click.actions.push_back(luil::ui_command::window_close);
    host.post_raw_input(click);
    REQUIRE(wait_until([&] { return host.ui_request_queue_statistics().ui_commands.posted == 3u; }));
    for (int index { 0 }; index < 1023; ++index)
        REQUIRE(host.post_ui_command(luil::ui_command::window_minimize));

    for (const auto command : { luil::ui_command::window_minimize, luil::ui_command::window_toggle_maximize, luil::ui_command::window_toggle_fullscreen, luil::ui_command::text_edit_menu })
        REQUIRE_FALSE(host.post_ui_command(command));
    // 입력이 낸 닫기는 사용자가 다시 누를 수 있어 상한을 지킨다.
    host.post_raw_input(click);
    REQUIRE(wait_until([&] { return host.ui_request_queue_statistics().ui_commands.rejected == 5u; }));

    int refused { 0 };
    refused += host.post_ui_command(luil::ui_command::window_close) ? 0 : 1;
    for (int index { 0 }; index < 10000; ++index)
        refused += host.post_ui_command(luil::ui_command::application_exit) ? 0 : 1;
    refused += host.post_ui_command(luil::ui_command::window_close) ? 0 : 1;
    REQUIRE(refused == 0);
    CHECK(host.ui_request_queue_statistics().ui_commands.rejected == 5u);

    std::vector<request> expected(1024u, { luil::ui_command::window_minimize, true });
    expected.front() = { luil::ui_command::window_close, false };
    expected.push_back({ luil::ui_command::window_close, true });
    expected.push_back({ luil::ui_command::application_exit, true });
    REQUIRE(host.take_ui_command_requests() == expected);
}

TEST_CASE("Requests an app waits on reach a full queue in the order they were posted", "[host][ui-request]")
{
    counting_driver driver {};
    luil::app_host::config config {};
    config.wake.clipboard = [] {};
    config.wake.capture = [] {};
    luil::app_host host { std::move(config), driver, nullptr };

    for (int index { 0 }; index < 1024; ++index)
        REQUIRE(host.post_clipboard_request(luil::clipboard_copy_request { u8"text" }));
    REQUIRE(host.post_clipboard_request(luil::clipboard_files_paste_request { 7u }));
    REQUIRE_FALSE(host.post_clipboard_request(luil::clipboard_copy_request { u8"late" }));
    REQUIRE_FALSE(host.post_clipboard_request(luil::clipboard_paste_request {}));
    REQUIRE_FALSE(host.post_clipboard_request(luil::clipboard_files_copy_request {}));
    REQUIRE_FALSE(host.post_clipboard_request(luil::clipboard_data_copy_request {}));
    REQUIRE(host.post_clipboard_request(luil::clipboard_data_paste_request { 9u }));
    CHECK(host.ui_request_queue_statistics().clipboard_requests.rejected == 4u);
    const auto requests { host.take_clipboard_requests() };
    REQUIRE(requests.size() == 1026u);
    REQUIRE(std::holds_alternative<luil::clipboard_files_paste_request>(requests[1024]));
    CHECK(std::get<luil::clipboard_files_paste_request>(requests[1024]).tag == 7u);
    REQUIRE(std::holds_alternative<luil::clipboard_data_paste_request>(requests[1025]));
    CHECK(std::get<luil::clipboard_data_paste_request>(requests[1025]).tag == 9u);

    for (int index { 0 }; index < 1024; ++index)
        REQUIRE(host.post_capture_command(luil::capture_request { u8"shot.webp" }));
    const luil::record_request start { luil::record_command::start, u8"record.webp", {} };
    const luil::record_request stop { luil::record_command::stop, {}, {} };
    REQUIRE(host.post_capture_command(start));
    REQUIRE(host.post_capture_command(luil::capture_request { u8"last.webp" }));
    REQUIRE(host.post_capture_command(stop));
    CHECK(host.ui_request_queue_statistics().capture_requests.rejected == 0u);
    const auto captures { host.take_capture_requests() };
    REQUIRE(captures.size() == 1027u);
    CHECK(captures[1024] == luil::capture_command { start });
    CHECK(captures[1025] == luil::capture_command { luil::capture_request { u8"last.webp" } });
    CHECK(captures[1026] == luil::capture_command { stop });
}

TEST_CASE("A platform without the queues refuses every UI request and counts none", "[host][ui-request]")
{
    counting_driver driver {};
    luil::app_host host { luil::app_host::config {}, driver, nullptr };
    REQUIRE_FALSE(host.post_ui_command(luil::ui_command::application_exit));
    REQUIRE_FALSE(host.post_app_ui_command(luil::app_ui_command { 1u }));
    REQUIRE_FALSE(host.post_clipboard_request(luil::clipboard_files_paste_request {}));
    REQUIRE_FALSE(host.post_capture_command(luil::capture_request { u8"x.webp" }));
    REQUIRE(host.take_ui_commands().empty());
    const auto statistics { host.ui_request_queue_statistics() };
    CHECK(statistics.ui_commands.rejected + statistics.app_ui_commands.rejected + statistics.clipboard_requests.rejected + statistics.capture_requests.rejected == 0u);
    CHECK(statistics.ui_commands.posted + statistics.app_ui_commands.posted + statistics.clipboard_requests.posted + statistics.capture_requests.posted == 0u);
}

TEST_CASE("A UI request that cannot be stored counts as refused and one whose wake fails stays queued", "[host][ui-request]")
{
    luil::ui_request_queue<fragile_request> queue {};
    int wakes { 0 };
    bool wake_fails { false };
    queue.connect([&] {
        ++wakes;
        if (wake_fails)
            throw std::runtime_error { "wake" };
    });
    // 줄에 옮겨 담는 일이 던진다.
    REQUIRE_FALSE(queue.try_push(fragile_request { true }));
    CHECK(queue.statistics().rejected == 1u);
    CHECK(queue.statistics().posted == 0u);
    CHECK(wakes == 0);
    // input thread의 넣기는 같은 것을 세고 예외를 그대로 낸다. 그 thread의 실패로 드러나야 한다.
    REQUIRE_THROWS_AS(queue.push(fragile_request { true }), std::runtime_error);
    CHECK(queue.statistics().rejected == 2u);

    wake_fails = true;
    REQUIRE(queue.try_push(fragile_request { false }));
    CHECK(wakes == 1);
    CHECK(queue.statistics().posted == 1u);
    CHECK(queue.statistics().rejected == 2u);
    REQUIRE(queue.take().size() == 1u);
}

TEST_CASE("A full UI request queue still wakes the UI thread when it refuses", "[host][ui-request]")
{
    luil::ui_request_queue<int> queue {};
    int wakes { 0 };
    queue.connect([&] { ++wakes; });
    for (int index { 0 }; index < 1024; ++index)
        REQUIRE(queue.push(index));
    // 앞의 신호를 모두 잃었어도 이 신호로 줄이 비워진다.
    REQUIRE_FALSE(queue.try_push(1024));
    CHECK(wakes == 1025);
    REQUIRE(queue.take().size() == 1024u);
    REQUIRE(queue.push(0));
}

TEST_CASE("A key carrying a report ticket comes back with whether anyone took it", "[win32][host][key]")
{
    counting_driver driver {};
    std::mutex mutex {};
    std::vector<std::pair<std::uint64_t, bool>> reports {};
    luil::win32::app_host::config config {};
    config.wake.key_report = [&](const std::uint64_t ticket, const bool handled) {
        const std::lock_guard<std::mutex> lock { mutex };
        reports.emplace_back(ticket, handled);
    };
    luil::win32::app_host host { std::move(config), driver, nullptr };
    // 정책이 없으니 아무도 받지 않는다. 표가 없는 키는 답하지 않는다.
    luil::key_pressed_event plain { luil::key_code::key_1 };
    plain.alt = true;
    host.post_raw_input(plain);
    luil::key_pressed_event chord { plain };
    chord.report_ticket = 7u;
    host.post_raw_input(chord);
    REQUIRE(wait_until([&] {
        const std::lock_guard<std::mutex> lock { mutex };
        return reports.empty() == false;
    }));
    const std::lock_guard<std::mutex> lock { mutex };
    REQUIRE(reports == std::vector<std::pair<std::uint64_t, bool>> { { 7u, false } });
}

// 입력기는 이 차례로 글자의 답을 안다. 알림이 온 때까지 접수된 표를 처리한 tree에는 그 글자의 결과가 실려 있다.
TEST_CASE("A character carrying a report ticket comes back after its messages are posted", "[win32][host][key]")
{
    counting_driver driver {};
    std::mutex mutex {};
    std::vector<std::pair<std::uint64_t, bool>> reports {};
    luil::win32::app_host::config config {};
    config.wake.key_report = [&](const std::uint64_t ticket, const bool handled) {
        const std::lock_guard<std::mutex> lock { mutex };
        reports.emplace_back(ticket, handled);
    };
    luil::win32::app_host host { std::move(config), driver, nullptr };
    host.post_raw_input(luil::character_typed_event { U'a' });
    host.post_raw_input(luil::character_typed_event { .character = U'b', .report_ticket = 3u });
    REQUIRE(wait_until([&] {
        const std::lock_guard<std::mutex> lock { mutex };
        return reports.empty() == false;
    }));
    const std::lock_guard<std::mutex> lock { mutex };
    REQUIRE(reports == std::vector<std::pair<std::uint64_t, bool>> { { 3u, true } });
}

TEST_CASE("The posted ticket is reached by a frame built after the message", "[win32][host][inbox]")
{
    counting_driver driver {};
    luil::win32::app_host host { luil::win32::app_host::config {}, driver, nullptr };
    const std::uint64_t before { host.posted_app_message_ticket() };
    const std::uint64_t ticket { host.post_app_message_ticketed(luil::app_message { ping_intent {} }) };
    REQUIRE(ticket == before + 1);
    REQUIRE(host.posted_app_message_ticket() == ticket);
    REQUIRE(wait_until([&] {
        static_cast<void>(host.acquire_frame());
        return host.acquired_frame_ticket() >= ticket;
    }));
    REQUIRE(driver.pings.load() == 1);
}

namespace {
    struct slow_intent
    {
    };

    // 배경 작업 시간을 센다. 놓으면 그때까지 driver가 처리한 수를 적는다.
    struct counting_grant_state
    {
        std::atomic<int> releases { 0 };
        std::atomic<int> handled_at_release { -1 };
        std::atomic<bool> expired { false };
    };

    class counting_grant final : public luil::background_work::grant
    {
    public:
        counting_grant(std::shared_ptr<counting_grant_state> state, std::function<int()> handled)
            : state_ { std::move(state) }
            , handled_ { std::move(handled) }
        {
        }

        void release() noexcept override
        {
            if (released_.exchange(true))
                return;
            state_->handled_at_release.store(handled_ != nullptr ? handled_() : -1);
            state_->releases.fetch_add(1);
        }

        [[nodiscard]] bool expired() const noexcept override
        {
            return state_->expired.load();
        }

    private:
        std::shared_ptr<counting_grant_state> state_ {};
        std::function<int()> handled_ {};
        std::atomic<bool> released_ { false };
    };

    // 느린 메시지를 받으면 gate가 열릴 때까지 붙잡는 driver다 (뒤로 갈 때의 저장 자리).
    class slow_driver final : public luil::logic_driver
    {
    public:
        void handle(luil::app_message message) override
        {
            if (message.get<close_intent>() != nullptr)
            {
                closed.store(true);
                return;
            }
            if (message.get<slow_intent>() != nullptr)
            {
                holding.store(true);
                while (gate.load() == false)
                    std::this_thread::sleep_for(1ms);
            }
            handled.fetch_add(1);
        }

        [[nodiscard]] std::shared_ptr<const luil::ui_frame> make_frame() override
        {
            return std::make_shared<luil::ui_frame>();
        }

        [[nodiscard]] luil::app_message make_close_message() override
        {
            return luil::app_message { close_intent {} };
        }

        [[nodiscard]] bool shutdown_completed() const override
        {
            return closed.load();
        }

        std::atomic<bool> gate { false };
        std::atomic<bool> holding { false };
        std::atomic<int> handled { 0 };
        std::atomic<bool> closed { false };
    };
}

TEST_CASE("Background work is a no-op handle where the platform grants no time", "[host][background]")
{
    // 시간을 주지 않는 플랫폼(Windows·Android·macOS)은 빈 값이고, 놓기와 함께 게시해도 그냥 게시다.
    slow_driver driver {};
    luil::app_host host { luil::app_host::config {}, driver, nullptr };
    luil::background_work work { host.hold_background_work() };
    REQUIRE(work.held() == false);
    REQUIRE(work.expired() == false);
    work.release();
    host.post_app_message_holding(luil::app_message { ping_intent {} }, host.hold_background_work());
    REQUIRE(wait_until([&] { return driver.handled.load() == 1; }));
}

TEST_CASE("A background work handle releases once on release, destruction and reassignment", "[host][background]")
{
    const auto state { std::make_shared<counting_grant_state>() };
    {
        luil::background_work work { std::make_unique<counting_grant>(state, nullptr) };
        REQUIRE(work.held());
        work.release();
        work.release();
        REQUIRE(work.held() == false);
        REQUIRE(state->releases.load() == 1);
    }
    REQUIRE(state->releases.load() == 1);

    const auto first { std::make_shared<counting_grant_state>() };
    const auto second { std::make_shared<counting_grant_state>() };
    {
        luil::background_work work { std::make_unique<counting_grant>(first, nullptr) };
        // 다른 값을 대입하면 쥐고 있던 시간을 먼저 놓는다.
        work = luil::background_work { std::make_unique<counting_grant>(second, nullptr) };
        REQUIRE(first->releases.load() == 1);
        REQUIRE(second->releases.load() == 0);
        luil::background_work moved { std::move(work) };
        REQUIRE(second->releases.load() == 0);
        // 만료는 OS가 시간을 거두었다는 뜻이라 쥔 것으로 보지 않는다.
        second->expired.store(true);
        REQUIRE(moved.held() == false);
        REQUIRE(moved.expired());
    }
    REQUIRE(second->releases.load() == 1);
}

TEST_CASE("A message posted holding background work keeps it until the driver has handled it", "[host][background]")
{
    slow_driver driver {};
    const auto state { std::make_shared<counting_grant_state>() };
    std::atomic<int> grants { 0 };
    luil::app_host::config config {};
    config.hold_background = [&]() {
        grants.fetch_add(1);
        return luil::background_work { std::make_unique<counting_grant>(state, [&driver] { return driver.handled.load(); }) };
    };
    luil::app_host host { std::move(config), driver, nullptr };
    luil::background_work work { host.hold_background_work() };
    REQUIRE(work.held());
    REQUIRE(grants.load() == 1);

    // 저장이 오래 걸리는 메시지다. 처리가 끝나기 전에는 놓지 않고, 끝나면 곧바로 놓는다 (다음 메시지를 기다리지 않는다).
    host.post_app_message(luil::app_message { ping_intent {} });
    host.post_app_message_holding(luil::app_message { slow_intent {} }, std::move(work));
    // driver가 처리 안에 있는 동안 놓은 수를 읽고, gate를 연 뒤에 단언한다.
    const bool holding { wait_until([&] { return driver.holding.load(); }) };
    const int released_while_handling { state->releases.load() };
    driver.gate.store(true);
    REQUIRE(holding);
    REQUIRE(released_while_handling == 0);
    REQUIRE(wait_until([&] { return state->releases.load() == 1; }));
    REQUIRE(state->handled_at_release.load() == 2);

    // 빈 메시지는 게시하지 않으므로 시간도 곧바로 놓는다.
    const auto empty { std::make_shared<counting_grant_state>() };
    host.post_app_message_holding(luil::app_message {}, luil::background_work { std::make_unique<counting_grant>(empty, nullptr) });
    REQUIRE(empty->releases.load() == 1);
}

TEST_CASE("Background work posted from many threads is released after each message is handled", "[host][background]")
{
    slow_driver driver {};
    luil::app_host host { luil::app_host::config {}, driver, nullptr };
    constexpr int posters { 4 };
    constexpr int per_poster { 50 };
    std::vector<std::shared_ptr<counting_grant_state>> states {};
    for (int index { 0 }; index < posters * per_poster; ++index)
        states.push_back(std::make_shared<counting_grant_state>());
    std::vector<std::thread> threads {};
    for (int poster { 0 }; poster < posters; ++poster)
        threads.emplace_back([&, poster] {
            for (int index { 0 }; index < per_poster; ++index)
            {
                const auto& state { states[static_cast<std::size_t>(poster * per_poster + index)] };
                host.post_app_message_holding(luil::app_message { ping_intent {} }, luil::background_work { std::make_unique<counting_grant>(state, nullptr) });
            }
        });
    for (std::thread& thread : threads)
        thread.join();
    // 마지막 메시지 뒤에 다른 메시지가 오지 않아도 모두 놓인다.
    REQUIRE(wait_until([&] {
        return std::all_of(states.begin(), states.end(), [](const auto& state) { return state->releases.load() == 1; });
    }));
    REQUIRE(driver.handled.load() == posters * per_poster);
}

TEST_CASE("Lifecycle grants survive saturation in order through expiry and shutdown", "[host][background]")
{
    blocking_driver driver {};
    luil::app_host host { luil::app_host::config {}, driver, nullptr };
    REQUIRE(saturate(host, driver));

    const auto first { std::make_shared<counting_grant_state>() };
    const auto second { std::make_shared<counting_grant_state>() };
    const auto handled { [&driver] { return driver.handled.load(); } };
    host.post_app_message_holding(luil::app_message { ping_intent { u8"save" } }, luil::background_work { std::make_unique<counting_grant>(first, handled) });
    first->expired.store(true);
    host.post_app_message_holding(luil::app_message { ping_intent { u8"resume" } }, luil::background_work { std::make_unique<counting_grant>(second, handled) });
    CHECK(first->releases.load() == 0);
    CHECK(second->releases.load() == 0);
    driver.gate.store(true);
    host.shutdown();
    REQUIRE(first->releases.load() == 1);
    REQUIRE(second->releases.load() == 1);
    REQUIRE(first->handled_at_release.load() >= 1025);
    REQUIRE(second->handled_at_release.load() == first->handled_at_release.load() + 1);
    REQUIRE(driver.closed.load());
}

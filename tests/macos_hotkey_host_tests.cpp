#include "macos/hotkey_macos.h"

#include "luil/ui/ui_events.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

// 전역 단축키를 실제로 걸고 결과 보고를 본다 (src/macos/hotkey_macos.mm).
//  - 거는 조합은 Command+Option+Shift+F13~F15다. 시험이 도는 동안만 걸리고 끝나면 풀린다.
//  - 걸렸는지는 같은 조합을 거는 둘째 객체가 충돌하는지로 읽는다. 눌림은 사람의 키가 있어야 와서 여기서 보지 않는다.
//  - 단축키를 걸 수 없는 세션(창 서버 없음)이면 건너뛴다.
namespace {
    using luil::macos::hotkey_host;
    using luil::win32::hotkey_status;

    constexpr std::uint32_t virtual_f13 { 0x7C };
    constexpr std::uint32_t virtual_f21 { 0x84 };

    [[nodiscard]] luil::global_hotkey rare_hotkey(std::u8string id, const std::uint32_t virtual_key)
    {
        luil::global_hotkey hotkey {};
        hotkey.id = std::move(id);
        hotkey.chord = luil::key_chord { .key = luil::platform_key_code(virtual_key), .control = true, .shift = true, .alt = true };
        return hotkey;
    }

    // 받은 보고다. 항목마다 마지막 결과와 모두 몇 번 왔는지를 든다.
    struct report_log
    {
        std::map<std::u8string, hotkey_status> last {};
        int count { 0 };

        void watch(hotkey_host& host)
        {
            host.set_report([this](const luil::win32::hotkey_report& report) {
                last[report.id] = report.status;
                ++count;
            });
        }
    };
}

TEST_CASE("macOS global hotkeys report each entry once", "[macos][hotkey]")
{
    report_log log {};
    hotkey_host host {};
    log.watch(host);

    luil::global_hotkey bare {};
    bare.id = u8"bare";
    bare.chord = luil::key_chord { .key = luil::key_code::key_a };
    const std::vector<luil::global_hotkey> wanted {
        rare_hotkey(u8"first", virtual_f13),
        rare_hotkey(u8"repeated", virtual_f13),
        // Carbon에 F21의 자리가 없다.
        rare_hotkey(u8"unmapped", virtual_f21),
        bare,
    };
    host.update(wanted);
    if (log.last.at(u8"first") == hotkey_status::failed)
        SKIP("This session cannot register global hotkeys.");
    CHECK(log.last.at(u8"first") == hotkey_status::registered);
    CHECK(log.last.at(u8"repeated") == hotkey_status::conflict);
    CHECK(log.last.at(u8"unmapped") == hotkey_status::invalid_key);
    CHECK(log.last.at(u8"bare") == hotkey_status::needs_modifier);
    CHECK(log.count == 4);

    // 같은 목록은 다시 알리지 않는다.
    host.update(wanted);
    CHECK(log.count == 4);

    // 다른 앱의 눌림(서명이 다르다)은 받지 않는다.
    CHECK(host.handle_pressed(0, 1) == false);
}

TEST_CASE("macOS global hotkeys held by another host conflict until they are released", "[macos][hotkey]")
{
    const std::vector<luil::global_hotkey> wanted { rare_hotkey(u8"key", virtual_f13 + 1) };
    report_log second_log {};
    hotkey_host second {};
    second_log.watch(second);
    {
        report_log first_log {};
        hotkey_host first {};
        first_log.watch(first);
        first.update(wanted);
        if (first_log.last.at(u8"key") == hotkey_status::failed)
            SKIP("This session cannot register global hotkeys.");
        REQUIRE(first_log.last.at(u8"key") == hotkey_status::registered);

        second.update(wanted);
        CHECK(second_log.last.at(u8"key") == hotkey_status::conflict);
    }

    // 첫째가 사라지며 풀었다. 앱이 활성화되면 못 건 항목을 다시 건다.
    second.reactivated();
    second.update(wanted);
    CHECK(second_log.last.at(u8"key") == hotkey_status::registered);
}

TEST_CASE("macOS global hotkeys are free while a key is being captured", "[macos][hotkey]")
{
    const std::vector<luil::global_hotkey> wanted { rare_hotkey(u8"key", virtual_f13 + 2) };
    report_log log {};
    hotkey_host host {};
    log.watch(host);
    host.update(wanted);
    if (log.last.at(u8"key") == hotkey_status::failed)
        SKIP("This session cannot register global hotkeys.");
    REQUIRE(log.last.at(u8"key") == hotkey_status::registered);

    const auto probe = [&wanted] {
        report_log probe_log {};
        hotkey_host other {};
        probe_log.watch(other);
        other.update(wanted);
        return probe_log.last.at(u8"key");
    };
    CHECK(probe() == hotkey_status::conflict);
    host.update(wanted, true);
    CHECK(probe() == hotkey_status::registered);
    host.update(wanted, false);
    CHECK(probe() == hotkey_status::conflict);
    host.release_all();
    CHECK(probe() == hotkey_status::registered);
}

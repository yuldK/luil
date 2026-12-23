#include "net/smb_name_lookup.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {
    using namespace std::chrono_literals;
    using luil::net::smb_lookup_answer;
    using luil::net::smb_lookup_outcome;
    using luil::net::smb_name_lookups;

    // 풀어 주기 전까지 막혀 있는 가짜 이름 풀기다. 버려진 thread가 test보다 오래 살 수 있어 상태를 나눠 든다.
    struct blocked_lookup
    {
        std::promise<void> release {};
        std::shared_future<void> released { release.get_future().share() };
        std::atomic<int> calls { 0 };

        [[nodiscard]] static luil::net::smb_lookup_function function(const std::shared_ptr<blocked_lookup>& shared)
        {
            return [shared](const std::string& host) {
                ++shared->calls;
                shared->released.wait();
                return smb_lookup_answer { { "192.0.2.1" }, host };
            };
        }
    };

    [[nodiscard]] bool never()
    {
        return false;
    }

    // 끝나지 않은 풀기가 `count`개가 될 때까지 기다린다.
    [[nodiscard]] bool settles(const smb_name_lookups& lookups, const std::size_t count)
    {
        const auto deadline { std::chrono::steady_clock::now() + 5s };
        while (lookups.pending() != count && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(1ms);
        return lookups.pending() == count;
    }
}

TEST_CASE("A name lookup hands back the addresses", "[net][smb][lookup]")
{
    smb_name_lookups lookups { [](const std::string& host) { return smb_lookup_answer { { "192.0.2.7", "2001:db8::7" }, host }; }, 4 };
    smb_lookup_answer answer {};
    REQUIRE(lookups.resolve("nas.example", never, answer) == smb_lookup_outcome::answered);
    CHECK(answer.addresses == std::vector<std::string> { "192.0.2.7", "2001:db8::7" });
    CHECK(answer.message == "nas.example");
    CHECK(lookups.pending() == 0u);
}

TEST_CASE("Waiting for a blocked lookup stops at the deadline", "[net][smb][lookup]")
{
    const auto blocked { std::make_shared<blocked_lookup>() };
    smb_name_lookups lookups { blocked_lookup::function(blocked), 4 };
    const auto started { std::chrono::steady_clock::now() };
    smb_lookup_answer answer {};
    CHECK(lookups.resolve("nas.example", [started] { return std::chrono::steady_clock::now() - started >= 300ms; }, answer) == smb_lookup_outcome::abandoned);
    CHECK(std::chrono::steady_clock::now() - started < 3s);
    CHECK(answer.addresses.empty());
    // 풀기는 아직 돈다. 끝나면 장부에서 빠진다.
    CHECK(lookups.pending() == 1u);
    blocked->release.set_value();
    CHECK(settles(lookups, 0));
}

TEST_CASE("A request cancelled before the lookup starts none", "[net][smb][lookup]")
{
    const auto blocked { std::make_shared<blocked_lookup>() };
    smb_name_lookups lookups { blocked_lookup::function(blocked), 4 };
    smb_lookup_answer answer {};
    CHECK(lookups.resolve("nas.example", [] { return true; }, answer) == smb_lookup_outcome::abandoned);
    CHECK(lookups.pending() == 0u);
    CHECK(blocked->calls == 0);
}

TEST_CASE("The same name shares one lookup and too many names are refused", "[net][smb][lookup]")
{
    const auto blocked { std::make_shared<blocked_lookup>() };
    smb_name_lookups lookups { blocked_lookup::function(blocked), 1 };
    smb_lookup_answer abandoned {};
    REQUIRE(lookups.resolve("nas.example", [&blocked] { return blocked->calls > 0; }, abandoned) == smb_lookup_outcome::abandoned);
    // 버린 풀기가 자리를 쥐고 있어 다른 이름은 거절한다.
    CHECK(lookups.resolve("other.example", never, abandoned) == smb_lookup_outcome::busy);
    smb_lookup_answer joined {};
    smb_lookup_outcome outcome { smb_lookup_outcome::failed };
    std::atomic<bool> waiting { false };
    const auto join_lookup = [&lookups, &joined, &outcome, &waiting] {
        const auto note_wait = [&waiting] {
            waiting = true;
            return false;
        };
        outcome = lookups.resolve("nas.example", note_wait, joined);
    };
    std::thread second { join_lookup };
    const auto deadline { std::chrono::steady_clock::now() + 5s };
    while (waiting == false && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(1ms);
    std::this_thread::sleep_for(50ms);
    blocked->release.set_value();
    second.join();
    CHECK(outcome == smb_lookup_outcome::answered);
    CHECK(joined.addresses == std::vector<std::string> { "192.0.2.1" });
    CHECK(blocked->calls == 1);
    CHECK(settles(lookups, 0));
}

TEST_CASE("A lookup may finish after its owner is gone", "[net][smb][lookup]")
{
    const auto blocked { std::make_shared<blocked_lookup>() };
    {
        smb_name_lookups lookups { blocked_lookup::function(blocked), 4 };
        smb_lookup_answer answer {};
        CHECK(lookups.resolve("nas.example", [&blocked] { return blocked->calls > 0; }, answer) == smb_lookup_outcome::abandoned);
    }
    blocked->release.set_value();
    // 남은 thread가 공유 상태를 놓으면 가짜 풀기의 마지막 주인은 이 test다.
    const auto deadline { std::chrono::steady_clock::now() + 5s };
    while (blocked.use_count() > 1 && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(1ms);
    CHECK(blocked.use_count() == 1);
}

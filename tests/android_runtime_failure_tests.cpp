#include "android/runtime_failure_queue.h"

#include <catch2/catch_test_macros.hpp>

#include <stdexcept>
#include <string>
#include <vector>

namespace {
    // 남긴 진단과 훅이 받은 실패를 모은다.
    struct recorder
    {
        std::vector<std::u8string> reports {};
        std::vector<luil::runtime_failure> notified {};
        luil::android::runtime_failure_queue queue { [this](const std::u8string& message) { reports.push_back(message); } };

        [[nodiscard]] bool deliver(const bool accepted = false)
        {
            return queue.deliver([this, accepted](const luil::runtime_failure& failure) {
                notified.push_back(failure);
                return accepted;
            });
        }
    };

    [[nodiscard]] luil::runtime_failure capture_failure(const std::u8string& path)
    {
        return { .kind = luil::runtime_failure_kind::capture_failed, .message = u8"capture", .path = path };
    }
}

TEST_CASE("A stopped worker reaches the app once and closes it", "[android][runtime_failure]")
{
    for (const bool accepted : { false, true })
    {
        recorder record {};
        CHECK_FALSE(record.queue.pending());
        CHECK_FALSE(record.queue.worker_failure_seen());

        // host는 멈춘 것을 보는 차례마다 부른다.
        record.queue.push_worker_failure(u8"The logic thread stopped.");
        record.queue.push_worker_failure(u8"The logic thread stopped.");
        CHECK(record.queue.worker_failure_seen());
        CHECK(record.notified.empty());
        REQUIRE(record.queue.pending());

        CHECK(record.deliver(accepted));
        const luil::runtime_failure expected { .kind = luil::runtime_failure_kind::worker_stopped, .message = u8"The logic thread stopped.", .fatal = true };
        REQUIRE(record.notified.size() == 1);
        CHECK(record.notified.front() == expected);
        CHECK(record.reports == std::vector<std::u8string> { u8"The logic thread stopped." });

        record.queue.push_worker_failure(u8"The logic thread stopped.");
        CHECK_FALSE(record.queue.pending());
        CHECK_FALSE(record.deliver());
        CHECK(record.notified.size() == 1);
    }
}

TEST_CASE("Failures that do not end the app are delivered one at a time in order", "[android][runtime_failure]")
{
    recorder record {};
    record.queue.push(capture_failure(u8"first"));
    record.queue.push(capture_failure(u8"second"));

    CHECK_FALSE(record.deliver());
    REQUIRE(record.notified.size() == 1);
    CHECK(record.notified.back().path == u8"first");
    CHECK(record.queue.pending());

    CHECK_FALSE(record.deliver());
    REQUIRE(record.notified.size() == 2);
    CHECK(record.notified.back().path == u8"second");
    CHECK_FALSE(record.queue.pending());
}

TEST_CASE("A fatal failure drops the ones behind it but keeps their diagnostics", "[android][runtime_failure]")
{
    recorder record {};
    record.queue.push({ .kind = luil::runtime_failure_kind::render_failed, .message = u8"render", .fatal = true });
    record.queue.push(capture_failure(u8"late"));

    CHECK(record.deliver(true));
    CHECK_FALSE(record.queue.pending());
    record.queue.push_worker_failure(u8"worker");
    CHECK_FALSE(record.queue.pending());
    CHECK(record.notified.size() == 1);
    CHECK(record.reports == std::vector<std::u8string> { u8"render", u8"capture", u8"worker" });
}

TEST_CASE("A failure raised inside the handler waits until the handler returns", "[android][runtime_failure]")
{
    recorder record {};
    record.queue.push(capture_failure(u8"first"));
    bool nested { true };
    int calls { 0 };
    const auto raise = [&](const luil::runtime_failure&) {
        ++calls;
        record.queue.push(capture_failure(u8"second"));
        nested = record.deliver();
        return true;
    };
    CHECK_FALSE(record.queue.deliver(raise));
    CHECK_FALSE(nested);
    CHECK(calls == 1);
    CHECK(record.notified.empty());

    CHECK_FALSE(record.deliver());
    REQUIRE(record.notified.size() == 1);
    CHECK(record.notified.front().path == u8"second");
}

TEST_CASE("A handler that throws still lets a fatal failure close the app", "[android][runtime_failure]")
{
    recorder record {};
    record.queue.push(capture_failure(u8"first"));
    record.queue.push({ .kind = luil::runtime_failure_kind::render_failed, .message = u8"render", .fatal = true });
    const auto refuse = [](const luil::runtime_failure&) -> bool { throw std::runtime_error { "handler" }; };

    CHECK_FALSE(record.queue.deliver(refuse));
    CHECK(record.queue.deliver(refuse));
    CHECK(record.reports.size() == 4);
}

TEST_CASE("The user is told only about a fatal failure the app did not accept", "[android][runtime_failure]")
{
    recorder record {};
    std::vector<luil::runtime_failure> told {};
    const auto tell = [&](const luil::runtime_failure& failure) {
        // 앱의 훅이 먼저다.
        CHECK(record.notified.size() == 1);
        told.push_back(failure);
    };
    const auto answer = [&record](const bool accepted) {
        return [&record, accepted](const luil::runtime_failure& failure) {
            record.notified.push_back(failure);
            return accepted;
        };
    };

    SECTION("a fatal failure the app did not accept")
    {
        record.queue.push({ .kind = luil::runtime_failure_kind::render_failed, .message = u8"render", .fatal = true });
        CHECK(record.queue.deliver(answer(false), tell));
        REQUIRE(told.size() == 1);
        CHECK(told.front().message == u8"render");
    }
    SECTION("a fatal failure the app accepted")
    {
        record.queue.push({ .kind = luil::runtime_failure_kind::render_failed, .message = u8"render", .fatal = true });
        CHECK(record.queue.deliver(answer(true), tell));
        CHECK(told.empty());
    }
    SECTION("a failure that does not end the app")
    {
        record.queue.push(capture_failure(u8"first"));
        CHECK_FALSE(record.queue.deliver(answer(false), tell));
        CHECK(told.empty());
    }
    SECTION("a handler that throws did not accept it")
    {
        record.queue.push_worker_failure(u8"worker");
        const auto refuse = [&record](const luil::runtime_failure& failure) -> bool {
            record.notified.push_back(failure);
            throw std::runtime_error { "handler" };
        };
        CHECK(record.queue.deliver(refuse, tell));
        CHECK(told.size() == 1);
    }
    SECTION("telling the user fails")
    {
        record.queue.push_worker_failure(u8"worker");
        CHECK(record.queue.deliver(answer(false), [](const luil::runtime_failure&) { throw std::runtime_error { "tell" }; }));
        CHECK_FALSE(record.queue.pending());
    }
}

TEST_CASE("A failure without a description still carries a message", "[android][runtime_failure]")
{
    recorder record {};
    record.queue.push({ .kind = luil::runtime_failure_kind::render_failed, .fatal = true });
    CHECK(record.deliver());
    REQUIRE(record.notified.size() == 1);
    CHECK_FALSE(record.notified.front().message.empty());
}

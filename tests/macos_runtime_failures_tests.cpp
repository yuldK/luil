#include "macos/runtime_failures.h"

#include <catch2/catch_test_macros.hpp>

#include <optional>
#include <string>

// 실행 중 실패를 쌓고 내는 차례다 (src/macos/runtime_failures.h). macOS와 iOS host가 함께 쓴다.
namespace {
    using luil::runtime_failure;
    using luil::runtime_failure_kind;
    using luil::macos::deferred_close;
    using luil::macos::make_runtime_failure;
    using luil::macos::runtime_failure_queue;

    [[nodiscard]] runtime_failure capture_failure(std::u8string path)
    {
        return make_runtime_failure(runtime_failure_kind::capture_failed, u8"Cannot open the output file.", {}, std::move(path));
    }
}

TEST_CASE("only a stopped worker and the main surface make a failure fatal", "[macos][runtime-failure]")
{
    REQUIRE(make_runtime_failure(runtime_failure_kind::worker_stopped, u8"logic").fatal);
    REQUIRE(make_runtime_failure(runtime_failure_kind::render_failed, u8"lost").fatal);
    REQUIRE_FALSE(make_runtime_failure(runtime_failure_kind::render_failed, u8"lost", u8"palette").fatal);
    REQUIRE_FALSE(make_runtime_failure(runtime_failure_kind::capture_failed, u8"disk", {}, u8"/shots/a.webp").fatal);

    const runtime_failure failure { make_runtime_failure(runtime_failure_kind::capture_failed, u8"disk", u8"palette", u8"/shots/a.webp") };
    REQUIRE(failure.kind == runtime_failure_kind::capture_failed);
    REQUIRE(failure.message == u8"disk");
    REQUIRE(failure.surface == u8"palette");
    REQUIRE(failure.path == u8"/shots/a.webp");
}

TEST_CASE("a failure without a description still carries one", "[macos][runtime-failure]")
{
    REQUIRE_FALSE(make_runtime_failure(runtime_failure_kind::render_failed, {}).message.empty());
}

TEST_CASE("failures are delivered one at a time in the order they happened", "[macos][runtime-failure]")
{
    runtime_failure_queue queue {};
    REQUIRE_FALSE(queue.ready());
    REQUIRE_FALSE(queue.begin().has_value());

    queue.push(capture_failure(u8"/shots/first.webp"));
    queue.push(capture_failure(u8"/shots/second.webp"));
    REQUIRE(queue.ready());

    const std::optional<runtime_failure> first { queue.begin() };
    REQUIRE(first.has_value());
    REQUIRE(first->path == u8"/shots/first.webp");
    REQUIRE(queue.delivering());

    // 훅이 도는 동안 난 실패는 쌓이기만 한다. 훅 안의 중첩 루프가 다시 물어도 겹쳐 내지 않는다.
    queue.push(capture_failure(u8"/shots/third.webp"));
    REQUIRE_FALSE(queue.ready());
    REQUIRE_FALSE(queue.begin().has_value());

    REQUIRE(queue.end(false) == deferred_close::none);
    REQUIRE_FALSE(queue.delivering());
    REQUIRE(queue.begin()->path == u8"/shots/second.webp");
    REQUIRE(queue.end(false) == deferred_close::none);
    REQUIRE(queue.begin()->path == u8"/shots/third.webp");
    REQUIRE(queue.end(false) == deferred_close::none);
    REQUIRE_FALSE(queue.ready());
}

TEST_CASE("a worker stop is seen once", "[macos][runtime-failure]")
{
    runtime_failure_queue queue {};
    REQUIRE(queue.first_worker_stop());
    REQUIRE_FALSE(queue.first_worker_stop());
}

TEST_CASE("a close during a notification waits and the strongest one is returned", "[macos][runtime-failure]")
{
    runtime_failure_queue queue {};
    // 도는 통지가 없으면 미루지 않는다.
    REQUIRE_FALSE(queue.defer(deferred_close::user));

    queue.push(capture_failure(u8"/shots/a.webp"));
    REQUIRE(queue.begin().has_value());
    REQUIRE(queue.defer(deferred_close::user));
    REQUIRE(queue.defer(deferred_close::app));
    REQUIRE(queue.defer(deferred_close::user));
    REQUIRE(queue.end(false) == deferred_close::app);

    // 한 번 돌려준 닫기는 다음 통지에 남지 않는다.
    queue.push(capture_failure(u8"/shots/b.webp"));
    REQUIRE(queue.begin().has_value());
    REQUIRE(queue.end(false) == deferred_close::none);

    queue.push(capture_failure(u8"/shots/c.webp"));
    REQUIRE(queue.begin().has_value());
    REQUIRE(queue.defer(deferred_close::exit));
    REQUIRE(queue.defer(deferred_close::app));
    REQUIRE(queue.end(false) == deferred_close::exit);
}

TEST_CASE("nothing follows a fatal failure", "[macos][runtime-failure]")
{
    runtime_failure_queue queue {};
    queue.push(make_runtime_failure(runtime_failure_kind::worker_stopped, u8"logic"));
    queue.push(capture_failure(u8"/shots/a.webp"));
    REQUIRE(queue.begin()->fatal);
    REQUIRE(queue.defer(deferred_close::user));
    REQUIRE(queue.end(true) == deferred_close::none);
    REQUIRE_FALSE(queue.ready());

    queue.push(capture_failure(u8"/shots/b.webp"));
    REQUIRE_FALSE(queue.ready());
}

TEST_CASE("an application that has ended drops what is left", "[macos][runtime-failure]")
{
    runtime_failure_queue queue {};
    queue.push(capture_failure(u8"/shots/a.webp"));
    queue.push(capture_failure(u8"/shots/b.webp"));
    REQUIRE(queue.begin().has_value());

    // 훅이 도는 동안 세션이 끝났다.
    queue.finish();
    REQUIRE(queue.end(false) == deferred_close::none);
    REQUIRE_FALSE(queue.ready());
    queue.push(capture_failure(u8"/shots/c.webp"));
    REQUIRE_FALSE(queue.ready());
}

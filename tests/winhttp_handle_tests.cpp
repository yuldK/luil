#include "net/winhttp/winhttp_handle.h"
#include "net/winhttp/winhttp_session.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

// 손잡이를 빌려 쓰는 동안 닫히지 않고, 닫기를 청한 뒤에는 새로 빌리지 못하는지 진짜 WinHTTP 손잡이로 본다.
// 닫힘은 WinHTTP가 보내는 `HANDLE_CLOSING`으로 안다.
namespace {
    using luil::net::winhttp_handle;

    struct closing_log
    {
        std::mutex mutex {};
        std::condition_variable changed {};
        std::size_t count { 0 };
        // 닫힘 알림 안에서 다시 부를 손잡이다. 비면 부르지 않는다.
        winhttp_handle* reentered { nullptr };
        bool borrowed_while_closing { false };

        [[nodiscard]] std::size_t closings()
        {
            const std::scoped_lock lock { mutex };
            return count;
        }

        [[nodiscard]] bool wait_closing()
        {
            std::unique_lock lock { mutex };
            return changed.wait_for(lock, std::chrono::seconds { 10 }, [this] { return count != 0; });
        }
    };

    void CALLBACK record_closing(HINTERNET, const DWORD_PTR context, const DWORD status, LPVOID, DWORD)
    {
        if (context == 0 || status != WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING)
            return;

        auto& log { *reinterpret_cast<closing_log*>(context) };
        const bool borrowed { log.reentered != nullptr && log.reentered->borrow().get() != nullptr };
        if (log.reentered != nullptr)
            log.reentered->close();

        const std::scoped_lock lock { log.mutex };
        ++log.count;
        log.borrowed_while_closing = borrowed;
        log.changed.notify_all();
    }

    // 선을 타지 않는 연결 손잡이 하나를 연다. 닫힘은 `log`에 적힌다.
    class connection_source
    {
    public:
        connection_source()
            : session_ { WinHttpOpen(L"luil test", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC) }
        {
            if (session_ != nullptr)
                static_cast<void>(WinHttpSetStatusCallback(session_, record_closing, WINHTTP_CALLBACK_FLAG_HANDLES, 0));
        }

        connection_source(const connection_source&) = delete;
        connection_source& operator=(const connection_source&) = delete;

        ~connection_source()
        {
            if (session_ != nullptr)
                static_cast<void>(WinHttpCloseHandle(session_));
        }

        [[nodiscard]] HINTERNET open(closing_log& log) const
        {
            const HINTERNET opened { WinHttpConnect(session_, L"127.0.0.1", 80, 0) };
            DWORD_PTR context { reinterpret_cast<DWORD_PTR>(&log) };
            if (opened != nullptr)
                static_cast<void>(WinHttpSetOption(opened, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof(context)));
            return opened;
        }

    private:
        HINTERNET session_ { nullptr };
    };

    [[nodiscard]] bool usable(const HINTERNET handle)
    {
        DWORD type { 0 };
        DWORD size { sizeof(type) };
        return WinHttpQueryOption(handle, WINHTTP_OPTION_HANDLE_TYPE, &type, &size) != FALSE && type == WINHTTP_HANDLE_TYPE_CONNECT;
    }

    // 손잡이 하나와 그것이 기대는 것이다. 막힌 thread가 test보다 오래 남을 수 있어 함께 쥔다 (`finishes`).
    struct handle_fixture
    {
        closing_log log {};
        connection_source source {};
        winhttp_handle handle {};
        HINTERNET opened { source.open(log) };
    };

    // 닫기와 반환이 막히는 잘못은 단언이 아니라 멈춤으로 드러난다. 다른 thread에서 돌려 기한까지만 기다리고, 넘기면 거짓이다.
    //  - 막힌 thread는 거둘 수 없어 떼어 둔다. `body`는 test의 지역 객체를 참조로 잡지 않고 `handle_fixture`를 함께 쥔다.
    //  - Catch2의 단언은 이 test thread에서만 부른다. `body`는 본 것을 적기만 한다.
    [[nodiscard]] bool finishes(std::function<void()> body)
    {
        const auto done { std::make_shared<std::promise<void>>() };
        const std::future<void> finished { done->get_future() };
        const auto run = [body = std::move(body), done] {
            body();
            done->set_value();
        };
        std::thread worker { run };
        if (finished.wait_for(std::chrono::seconds { 10 }) == std::future_status::ready)
        {
            worker.join();
            return true;
        }
        worker.detach();
        return false;
    }
}

TEST_CASE("a WinHTTP handle closed from another thread stays open until every user gives it back", "[net][winhttp]")
{
    const auto shared { std::make_shared<handle_fixture>() };
    winhttp_handle& handle { shared->handle };
    closing_log& log { shared->log };
    REQUIRE(shared->opened != nullptr);

    struct observed
    {
        HINTERNET first { nullptr };
        HINTERNET second { nullptr };
        bool close_requested { false };
        std::size_t closings_with_two { 1 };
        bool usable_with_two { false };
        HINTERNET borrowed_late { nullptr };
        std::size_t closings_with_one { 1 };
        bool usable_with_one { false };
    };
    const auto seen { std::make_shared<observed>() };
    const auto body = [shared, seen] {
        winhttp_handle& lent { shared->handle };
        const winhttp_handle::use first { lent.attach(shared->opened) };
        seen->first = first.get();
        {
            const winhttp_handle::use second { lent.borrow() };
            seen->second = second.get();
            std::thread { [&lent] { lent.close(); } }.join();
            seen->close_requested = lent.close_requested();
            seen->closings_with_two = shared->log.closings();
            seen->usable_with_two = usable(second.get());
            seen->borrowed_late = lent.borrow().get();
        }
        seen->closings_with_one = shared->log.closings();
        seen->usable_with_one = usable(first.get());
    };
    REQUIRE(finishes(body));
    CHECK(seen->first == shared->opened);
    CHECK(seen->second == shared->opened);
    CHECK(seen->close_requested);
    CHECK(seen->closings_with_two == 0);
    CHECK(seen->usable_with_two);
    CHECK(seen->borrowed_late == nullptr);
    CHECK(seen->closings_with_one == 0);
    CHECK(seen->usable_with_one);
    REQUIRE(log.wait_closing());

    handle.close();
    CHECK(handle.borrow().get() == nullptr);
    CHECK(log.closings() == 1);
}

// `WinHttpCloseHandle`은 부른 thread에서 곧바로 닫힘 알림을 부를 수 있다. 잠금을 쥔 채로 닫으면 알림이 같은 잠금에서 막힌다.
TEST_CASE("the closing notification may use the same WinHTTP handle object again", "[net][winhttp]")
{
    const auto shared { std::make_shared<handle_fixture>() };
    closing_log& log { shared->log };
    log.reentered = &shared->handle;
    REQUIRE(shared->opened != nullptr);

    std::function<void()> body {};
    SECTION("closed by the request")
    {
        body = [shared] {
            static_cast<void>(shared->handle.attach(shared->opened));
            shared->handle.close();
        };
    }
    SECTION("closed by the last user")
    {
        body = [shared] {
            const winhttp_handle::use held { shared->handle.attach(shared->opened) };
            shared->handle.close();
        };
    }
    if (finishes(std::move(body)) == false)
        FAIL("닫힘 알림 안의 재진입이 끝나지 않았다 (교착)");
    REQUIRE(log.wait_closing());
    CHECK(log.closings() == 1);
    const std::scoped_lock lock { log.mutex };
    CHECK_FALSE(log.borrowed_while_closing);
}

// 닫는 호출이 아니라 닫힘 알림을 센다. 이미 닫힌 값을 다시 닫는 호출은 알림을 내지 않으므로, 같은 값을 두 번 닫는 잘못은
// 여기서 드러나지 않는다.
TEST_CASE("a borrowed WinHTTP handle asked to close more than once closes once", "[net][winhttp]")
{
    const auto shared { std::make_shared<handle_fixture>() };
    closing_log& log { shared->log };
    REQUIRE(shared->opened != nullptr);

    struct observed
    {
        std::size_t closings { 1 };
        bool open { false };
    };
    const auto seen { std::make_shared<observed>() };
    const auto body = [shared, seen] {
        winhttp_handle& handle { shared->handle };
        const winhttp_handle::use held { handle.attach(shared->opened) };
        handle.close();
        std::thread { [&handle] { handle.close(); } }.join();
        seen->closings = shared->log.closings();
        seen->open = usable(held.get());
    };
    REQUIRE(finishes(body));
    CHECK(seen->closings == 0);
    CHECK(seen->open);
    REQUIRE(log.wait_closing());
    shared->handle.close();
    CHECK(log.closings() == 1);
}

TEST_CASE("a WinHTTP handle closes when its last user gives it back on another thread", "[net][winhttp]")
{
    const auto shared { std::make_shared<handle_fixture>() };
    closing_log& log { shared->log };
    REQUIRE(shared->opened != nullptr);

    struct observed
    {
        HINTERNET lent { nullptr };
        std::size_t early { 1 };
        bool open { false };
    };
    const auto seen { std::make_shared<observed>() };
    const auto body = [shared, seen] {
        winhttp_handle& handle { shared->handle };
        static_cast<void>(handle.attach(shared->opened));

        std::promise<HINTERNET> borrowed {};
        std::promise<void> release {};
        const auto borrow_until_released = [&handle, &borrowed, &release] {
            const winhttp_handle::use held { handle.borrow() };
            borrowed.set_value(held.get());
            release.get_future().wait();
        };
        std::thread user { borrow_until_released };
        seen->lent = borrowed.get_future().get();
        handle.close();
        seen->early = shared->log.closings();
        seen->open = usable(shared->opened);
        release.set_value();
        user.join();
    };
    REQUIRE(finishes(body));

    CHECK(seen->lent == shared->opened);
    CHECK(seen->early == 0);
    CHECK(seen->open);
    CHECK(log.wait_closing());
    CHECK(log.closings() == 1);
}

TEST_CASE("a WinHTTP handle nobody uses closes at once, and one attached after the close request closes when given back", "[net][winhttp]")
{
    closing_log log {};
    const connection_source source {};
    winhttp_handle handle {};
    const HINTERNET opened { source.open(log) };
    REQUIRE(opened != nullptr);

    SECTION("no user")
    {
        static_cast<void>(handle.attach(opened));
        CHECK(log.closings() == 0);
        handle.close();
        CHECK(log.wait_closing());
    }
    SECTION("closed before the handle was opened")
    {
        handle.close();
        {
            const winhttp_handle::use late { handle.attach(opened) };
            CHECK(late.get() == opened);
            CHECK(usable(late.get()));
            CHECK(handle.borrow().get() == nullptr);
            CHECK(log.closings() == 0);
        }
        CHECK(log.wait_closing());
    }
}

namespace {
    // 요청 손잡이에 적힌 proxy 접근 방식이다. 읽지 못하면 빈 값이다.
    [[nodiscard]] std::optional<DWORD> proxy_access(const HINTERNET request)
    {
        WINHTTP_PROXY_INFO info {};
        DWORD size { sizeof(info) };
        if (WinHttpQueryOption(request, WINHTTP_OPTION_PROXY, &info, &size) == FALSE)
            return std::nullopt;
        if (info.lpszProxy != nullptr)
            GlobalFree(info.lpszProxy);
        if (info.lpszProxyBypass != nullptr)
            GlobalFree(info.lpszProxyBypass);
        return info.dwAccessType;
    }
}

// 요청에 적은 직접 연결은 proxy 해석을 건너뛰게 해 보낸 직후의 닫기를 지킨다. 되돌이 서버에는 이것 없이도 이어져 왕복으로는
// 드러나지 않으므로 손잡이의 값을 본다. 자동 proxy 세션의 요청은 부르기 전에도 같은 값으로 읽혀 갈리지 않으므로 proxy를 적은 세션을 연다.
// 함수만 잠근다: HTTP와 WebSocket의 요청이 이것을 부르는지는 요청 손잡이를 볼 길이 없어 보지 못한다.
TEST_CASE("a WinHTTP request connected directly overrides the proxy setting of its session", "[net][winhttp]")
{
    struct closer
    {
        void operator()(void* const handle) const noexcept
        {
            static_cast<void>(WinHttpCloseHandle(handle));
        }
    };
    using owned_handle = std::unique_ptr<void, closer>;

    // 요청을 보내지 않으므로 이 주소로는 아무것도 나가지 않는다.
    const owned_handle session {
        WinHttpOpen(L"luil test", WINHTTP_ACCESS_TYPE_NAMED_PROXY, L"127.0.0.1:9", WINHTTP_NO_PROXY_BYPASS, WINHTTP_FLAG_ASYNC),
    };
    REQUIRE(session != nullptr);
    const owned_handle connection { WinHttpConnect(session.get(), L"127.0.0.1", 80, 0) };
    REQUIRE(connection != nullptr);
    const owned_handle request { WinHttpOpenRequest(connection.get(), L"GET", L"/", nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0) };
    REQUIRE(request != nullptr);
    REQUIRE(proxy_access(request.get()).value_or(0) == WINHTTP_ACCESS_TYPE_NAMED_PROXY);

    luil::net::connect_winhttp_request_directly(request.get());
    CHECK(proxy_access(request.get()).value_or(0) == WINHTTP_ACCESS_TYPE_NO_PROXY);
}

#include "net/winhttp/winhttp_handle.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <future>
#include <mutex>
#include <thread>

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
}

TEST_CASE("a WinHTTP handle closed from another thread stays open until every user gives it back", "[net][winhttp]")
{
    closing_log log {};
    const connection_source source {};
    winhttp_handle handle {};
    const HINTERNET opened { source.open(log) };
    REQUIRE(opened != nullptr);
    {
        const winhttp_handle::use first { handle.attach(opened) };
        REQUIRE(first.get() == opened);
        {
            const winhttp_handle::use second { handle.borrow() };
            REQUIRE(second.get() == opened);

            std::thread { [&handle] { handle.close(); } }.join();
            CHECK(handle.close_requested());
            CHECK(log.closings() == 0);
            CHECK(usable(second.get()));
            CHECK(handle.borrow().get() == nullptr);
        }
        CHECK(log.closings() == 0);
        CHECK(usable(first.get()));
    }
    REQUIRE(log.wait_closing());

    handle.close();
    CHECK(handle.borrow().get() == nullptr);
    CHECK(log.closings() == 1);
}

// `WinHttpCloseHandle`은 부른 thread에서 곧바로 닫힘 알림을 부를 수 있다. 잠금을 쥔 채로 닫으면 이 시험이 막혀 끝나지 않는다.
TEST_CASE("the closing notification may use the same WinHTTP handle object again", "[net][winhttp]")
{
    closing_log log {};
    const connection_source source {};
    winhttp_handle handle {};
    log.reentered = &handle;
    const HINTERNET opened { source.open(log) };
    REQUIRE(opened != nullptr);

    SECTION("closed by the request")
    {
        static_cast<void>(handle.attach(opened));
        handle.close();
    }
    SECTION("closed by the last user")
    {
        const winhttp_handle::use held { handle.attach(opened) };
        handle.close();
    }
    REQUIRE(log.wait_closing());
    CHECK(log.closings() == 1);
    const std::scoped_lock lock { log.mutex };
    CHECK_FALSE(log.borrowed_while_closing);
}

// 닫는 호출이 아니라 닫힘 알림을 센다. 이미 닫힌 값을 다시 닫는 호출은 알림을 내지 않으므로, 같은 값을 두 번 닫는 잘못은
// 여기서 드러나지 않는다.
TEST_CASE("a borrowed WinHTTP handle asked to close more than once closes once", "[net][winhttp]")
{
    closing_log log {};
    const connection_source source {};
    winhttp_handle handle {};
    const HINTERNET opened { source.open(log) };
    REQUIRE(opened != nullptr);
    {
        const winhttp_handle::use held { handle.attach(opened) };
        handle.close();
        std::thread { [&handle] { handle.close(); } }.join();
        CHECK(log.closings() == 0);
        CHECK(usable(held.get()));
    }
    REQUIRE(log.wait_closing());
    handle.close();
    CHECK(log.closings() == 1);
}

TEST_CASE("a WinHTTP handle closes when its last user gives it back on another thread", "[net][winhttp]")
{
    closing_log log {};
    const connection_source source {};
    winhttp_handle handle {};
    const HINTERNET opened { source.open(log) };
    REQUIRE(opened != nullptr);
    static_cast<void>(handle.attach(opened));

    std::promise<HINTERNET> borrowed {};
    std::promise<void> release {};
    const auto borrow_until_released = [&handle, &borrowed, &release] {
        const winhttp_handle::use held { handle.borrow() };
        borrowed.set_value(held.get());
        release.get_future().wait();
    };
    std::thread user { borrow_until_released };
    const HINTERNET lent { borrowed.get_future().get() };
    handle.close();
    const std::size_t early { log.closings() };
    const bool open { usable(opened) };
    release.set_value();
    user.join();

    CHECK(lent == opened);
    CHECK(early == 0);
    CHECK(open);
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

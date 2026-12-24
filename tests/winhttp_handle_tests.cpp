#include "net/winhttp/winhttp_handle.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <condition_variable>
#include <cstddef>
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
        const std::scoped_lock lock { log.mutex };
        ++log.count;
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

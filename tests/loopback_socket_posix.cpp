#include "loopback_socket.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <limits>

namespace luil::testing::loopback_socket {
    namespace {
        [[nodiscard]] int native(const std::uintptr_t socket) noexcept
        {
            return static_cast<int>(socket);
        }

        // 실행 중 띄운 프로세스가 물려받지 않는 TCP 소켓이다. Linux는 만들 때 한 번에, macOS는 만든 뒤 표식을 단다
        // (`SOCK_CLOEXEC`·`accept4`가 없다).
        [[nodiscard]] int open_stream() noexcept
        {
#if defined(SOCK_CLOEXEC)
            return socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, IPPROTO_TCP);
#else
            const int opened { socket(AF_INET, SOCK_STREAM, IPPROTO_TCP) };
            if (opened >= 0)
                static_cast<void>(fcntl(opened, F_SETFD, FD_CLOEXEC));
            return opened;
#endif
        }

        [[nodiscard]] int accept_stream(const int listener) noexcept
        {
#if defined(SOCK_CLOEXEC)
            return accept4(listener, nullptr, nullptr, SOCK_CLOEXEC);
#else
            const int client { ::accept(listener, nullptr, nullptr) };
            if (client >= 0)
                static_cast<void>(fcntl(client, F_SETFD, FD_CLOEXEC));
            return client;
#endif
        }

        [[nodiscard]] bool loopback_address(const std::uint16_t port, sockaddr_in& address) noexcept
        {
            address = {};
            address.sin_family = AF_INET;
            address.sin_port = htons(port);
            return inet_pton(AF_INET, "127.0.0.1", &address.sin_addr) == 1;
        }

#if defined(__APPLE__)
        // macOS는 묶기만 하고 듣지 않는 포트로 온 SYN을 RST 없이 버린다 (연결이 시한까지 걸린다). 그 소켓을 잠깐
        // 세운 듣는 소켓에 이어 두면 포트는 그대로 쥐고, 들어오는 연결은 맞는 자리가 없어 RST로 거절된다.
        //  - 받은 쪽은 곧 닫는다. 쥔 소켓은 CLOSE_WAIT로 남아 상대 주소를 잃지 않는다.
        [[nodiscard]] bool hold_refusing(const int held) noexcept
        {
            const int listener { open_stream() };
            if (listener < 0)
                return false;
            sockaddr_in address {};
            socklen_t address_size { sizeof(address) };
            const bool listening { loopback_address(0, address) && bind(listener, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0 && ::listen(listener, 1) == 0 };
            bool connected { listening && getsockname(listener, reinterpret_cast<sockaddr*>(&address), &address_size) == 0 && connect(held, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0 };
            if (connected)
            {
                const int accepted { accept_stream(listener) };
                connected = accepted >= 0;
                if (connected)
                    ::close(accepted);
            }
            ::close(listener);
            return connected;
        }
#endif
    }

    bool startup() noexcept
    {
        return true;
    }

    void cleanup() noexcept
    {
    }

    std::uintptr_t bind_loopback(const bool listen, std::uint16_t& port) noexcept
    {
        // SO_REUSEADDR를 두지 않는다. POSIX에서는 뜻이 Windows와 달라, 묶기만 하고 듣지 않는
        // 죽은 포트의 거절 보장이 흐려진다.
        const int opened { open_stream() };
        if (opened < 0)
            return loopback_no_socket;

        sockaddr_in address {};
        if (loopback_address(0, address) == false || bind(opened, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0 || (listen && ::listen(opened, SOMAXCONN) != 0))
        {
            ::close(opened);
            return loopback_no_socket;
        }

        sockaddr_in bound {};
        socklen_t bound_size { sizeof(bound) };
        if (getsockname(opened, reinterpret_cast<sockaddr*>(&bound), &bound_size) != 0)
        {
            ::close(opened);
            return loopback_no_socket;
        }
        port = ntohs(bound.sin_port);
#if defined(__APPLE__)
        if (listen == false && hold_refusing(opened) == false)
        {
            ::close(opened);
            return loopback_no_socket;
        }
#endif
        return static_cast<std::uintptr_t>(opened);
    }

    std::uintptr_t connect_loopback(const std::uint16_t port) noexcept
    {
        const int opened { open_stream() };
        if (opened < 0)
            return loopback_no_socket;

        sockaddr_in address {};
        if (loopback_address(port, address) == false || connect(opened, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0)
        {
            ::close(opened);
            return loopback_no_socket;
        }
        return static_cast<std::uintptr_t>(opened);
    }

    bool wait_readable(const std::uintptr_t socket, const std::chrono::microseconds limit, bool& failed) noexcept
    {
        pollfd entry {};
        entry.fd = native(socket);
        entry.events = POLLIN;
        const int ready { poll(&entry, 1, static_cast<int>(limit.count() / 1000)) };
        failed = ready < 0 && errno != EINTR;
        return ready > 0;
    }

    std::uintptr_t accept(const std::uintptr_t socket, bool& transient) noexcept
    {
        const int client { accept_stream(native(socket)) };
        if (client >= 0)
        {
            transient = false;
            return static_cast<std::uintptr_t>(client);
        }
        transient = errno == EAGAIN || errno == EWOULDBLOCK || errno == ECONNABORTED || errno == EINTR;
        return loopback_no_socket;
    }

    void set_receive_timeout(const std::uintptr_t socket, const std::chrono::milliseconds limit) noexcept
    {
        timeval timeout {};
        timeout.tv_sec = static_cast<time_t>(limit.count() / 1000);
        timeout.tv_usec = static_cast<suseconds_t>((limit.count() % 1000) * 1000);
        setsockopt(native(socket), SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
    }

#if defined(__ANDROID__)
    void set_receive_buffer(const std::uintptr_t socket, const int bytes) noexcept
    {
        setsockopt(native(socket), SOL_SOCKET, SO_RCVBUF, &bytes, sizeof(bytes));
    }
#endif

    receive_result receive(const std::uintptr_t socket, void* data, const std::size_t size) noexcept
    {
        const ssize_t received { recv(native(socket), data, size, 0) };
        if (received > 0)
            return receive_result { receive_status::data, static_cast<std::size_t>(received) };
        if (received == 0)
            return receive_result { receive_status::closed, 0 };
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
            return receive_result { receive_status::timed_out, 0 };
        if (errno == ECONNRESET || errno == ECONNABORTED)
            return receive_result { receive_status::reset, 0 };
        return receive_result { receive_status::failed, 0 };
    }

    int send(const std::uintptr_t socket, const void* data, const std::size_t size) noexcept
    {
        const std::size_t block { std::min<std::size_t>(size, static_cast<std::size_t>(std::numeric_limits<int>::max())) };
        // MSG_NOSIGNAL이 없으면 끊긴 상대에 보낼 때 SIGPIPE가 test 프로세스를 끝낸다.
        return static_cast<int>(::send(native(socket), data, block, MSG_NOSIGNAL));
    }

    void shutdown_send(const std::uintptr_t socket) noexcept
    {
        shutdown(native(socket), SHUT_WR);
    }

    void shutdown_both(const std::uintptr_t socket) noexcept
    {
        shutdown(native(socket), SHUT_RDWR);
    }

    void close(const std::uintptr_t socket) noexcept
    {
        ::close(native(socket));
    }

    void close_abortively(const std::uintptr_t socket) noexcept
    {
        linger option {};
        option.l_onoff = 1;
        option.l_linger = 0;
        setsockopt(native(socket), SOL_SOCKET, SO_LINGER, &option, sizeof(option));
        ::close(native(socket));
    }
}

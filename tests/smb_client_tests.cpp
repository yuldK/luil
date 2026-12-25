#include "luil/net/smb_client.h"

#ifndef __APPLE__
#include "net/mdns_query.h"
#endif
#include "net/socket_no_sigpipe.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#else
#include <sys/prctl.h>
#endif
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

extern char** environ;

// libsmb2가 안에서 쓰는 열쇠 짓기와 암호화다. 공개 헤더에는 없지만 공유 라이브러리가 내보낸다. 알려진 열쇠를 쓰는 서버를 여기서
// 흉내 내는 데에만 쓴다.
extern "C"
{
    void smb2_derive_key(std::uint8_t* key, std::uint32_t key_length, const char* label, std::uint32_t label_length, const char* context, std::uint32_t context_length, std::uint8_t* derived);
    int aes128ccm_encrypt(unsigned char* key, unsigned char* nonce, std::size_t nonce_length, unsigned char* additional, std::size_t additional_length, unsigned char* text, std::size_t text_length, unsigned char* tag, std::size_t tag_length);
}

// libsmb2 위의 SMB client를 기기에서 돌린다. 서버 없이 볼 수 있는 것과, 시험 서버(`smb_test_server.cpp`)와의
// 왕복을 본다. 실제 NAS와의 왕복은 사람 손으로 확인한다 (docs/smb-client-design.md).
//  - Android 기기의 셸과 iOS 시뮬레이터(`xcrun simctl spawn`)에서 돈다. iOS의 찾기는 직접 mDNS가 아니라 시스템 DNS-SD다.
//  - Apple 플랫폼은 프로세스의 SIGPIPE를 기본 처리(끝내기)로 둔 채 돈다. 끊긴 연결에 쓰는 자리가 있으면 test 실행 파일이
//    끝나 드러난다 (client는 소켓마다 SIGPIPE를 막는다).
//  - Android는 앱 프로세스처럼 SIGPIPE를 막은 채 돈다. client는 Android에서 소켓에 아무것도 걸지 않는다.
namespace {
#ifdef __ANDROID__
    // 앱 프로세스는 런타임(ART)이 SIGPIPE를 신호 마스크로 막아 두어 끊긴 연결에 쓰기가 `EPIPE`로 실패한다. 셸에서 도는
    // 이 실행 파일에는 런타임이 없어 같은 마스크를 여기서 건다. 마스크는 새 thread가 만든 쪽에서 물려받으므로 어떤
    // thread도 뜨기 전인 정적 초기화에서 건다.
    [[nodiscard]] bool block_sigpipe() noexcept
    {
        sigset_t signals {};
        sigemptyset(&signals);
        sigaddset(&signals, SIGPIPE);
        return pthread_sigmask(SIG_BLOCK, &signals, nullptr) == 0;
    }

    [[maybe_unused]] const bool sigpipe_blocked { block_sigpipe() };
#endif

    using namespace std::chrono_literals;
    using luil::net::smb_client;
    using luil::net::smb_error_kind;
    using luil::net::smb_request;
    using luil::net::smb_response;

    class collector
    {
    public:
        void add(smb_response response)
        {
            const std::lock_guard lock { mutex_ };
            responses_.push_back(std::move(response));
            arrived_.notify_all();
        }

        [[nodiscard]] bool wait_for(const std::size_t count, const std::chrono::milliseconds limit)
        {
            std::unique_lock lock { mutex_ };
            return arrived_.wait_for(lock, limit, [this, count] { return responses_.size() >= count; });
        }

        [[nodiscard]] std::vector<smb_response> snapshot() const
        {
            const std::lock_guard lock { mutex_ };
            return responses_;
        }

    private:
        mutable std::mutex mutex_ {};
        std::condition_variable arrived_ {};
        std::vector<smb_response> responses_ {};
    };

    [[nodiscard]] std::unique_ptr<smb_client> make_client(collector& sink, const std::size_t max_in_flight = 4, const std::function<void(luil::net::smb_client_config&)>& adjust = {})
    {
        luil::net::smb_client_config config {};
        config.deliver = [&sink](smb_response response) { sink.add(std::move(response)); };
        config.max_in_flight = max_in_flight;
        if (adjust)
            adjust(config);
        std::u8string error {};
        auto client { smb_client::create(std::move(config), error) };
        REQUIRE(client != nullptr);
        return client;
    }

    // 연결은 받지만(커널의 대기열) 한 바이트도 답하지 않는 서버다. 협상 응답을 영영 기다리게 한다.
    class silent_server
    {
    public:
        silent_server()
        {
            socket_ = ::socket(AF_INET, SOCK_STREAM, 0);
            sockaddr_in address {};
            address.sin_family = AF_INET;
            address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            socklen_t length { sizeof(address) };
            if (socket_ >= 0 && ::bind(socket_, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0 && ::listen(socket_, 8) == 0
                && ::getsockname(socket_, reinterpret_cast<sockaddr*>(&address), &length) == 0)
                port_ = ntohs(address.sin_port);
        }

        silent_server(const silent_server&) = delete;
        silent_server& operator=(const silent_server&) = delete;

        ~silent_server()
        {
            if (socket_ >= 0)
                ::close(socket_);
        }

        [[nodiscard]] std::u8string server() const
        {
            const std::string text { "127.0.0.1:" + std::to_string(port_) };
            return std::u8string { reinterpret_cast<const char8_t*>(text.data()), text.size() };
        }

        [[nodiscard]] std::uint16_t port() const noexcept
        {
            return port_;
        }

    private:
        int socket_ { -1 };
        std::uint16_t port_ { 0 };
    };

    // SMB2 메시지 하나를 짓는다: 서버가 보내는 답의 머리 64바이트와 본문이다 (MS-SMB2 2.2.1). 앞의 길이 4바이트는 넣지 않는다.
    [[nodiscard]] std::vector<std::uint8_t> smb_reply(const std::uint16_t command, const std::uint64_t message_id, const std::uint32_t tree_id, const std::uint64_t session_id, const std::vector<std::uint8_t>& body)
    {
        std::vector<std::uint8_t> message(64, 0);
        const auto put = [&message](const std::size_t at, const std::uint64_t value, const std::size_t size) {
            for (std::size_t index { 0 }; index < size; ++index)
                message[at + index] = static_cast<std::uint8_t>((value >> (8u * index)) & 0xffu);
        };
        put(0, 0x424d53feu, 4);
        put(4, 64, 2);
        put(12, command, 2);
        // 답의 credit과 "서버가 보냈다"는 표시다.
        put(14, 1, 2);
        put(16, 1, 4);
        put(24, message_id, 8);
        put(36, tree_id, 4);
        put(40, session_id, 8);
        message.insert(message.end(), body.begin(), body.end());
        return message;
    }

    // 디스크 공유에 붙었다는 TREE_CONNECT 답의 본문이다 (MS-SMB2 2.2.10). `encrypt_share`면 공유가 암호화를 요구한다.
    [[nodiscard]] std::vector<std::uint8_t> tree_connect_body(const bool encrypt_share = false)
    {
        return { 16, 0, 1, 0, 0, static_cast<std::uint8_t>(encrypt_share ? 0x80 : 0), 0, 0, 0, 0, 0, 0, 0xff, 0x01, 0x1f, 0x00 };
    }

    // `negotiate_server`가 올바른 챌린지 없이 받아들이는 로그온이다.
    struct unchallenged_logon
    {
        // 로그온의 답에 싣는 세션 표시다.
        std::uint8_t session_flags { 0 };
        // 공유 연결에 암호화하지 않고, 공유가 암호화를 요구한다고 답한다.
        bool plain_encrypted_share { false };
        // 값이 있으면 첫 요청에는 이 글을 챌린지 자리에 실어 "더 하자"고 답하고, 둘째 요청이 오면 그것을 받아들인다.
        std::optional<std::vector<std::uint8_t>> false_challenge {};
        // 공유 연결의 요청을 받으면 답보다 먼저 client가 청하지 않은 oplock break를 0에서 지은 열쇠로 암호화해 보내고, libsmb2가 스스로
        // 내는 ack를 기다린다.
        bool break_before_tree { false };
    };

    // 협상에만 답하는 서버다. 고른 dialect와 security mode를 그대로 알리고, 그 뒤에 온 것은 세기만 한다. libsmb2의 서버로는 낼 수
    // 없는 답(서명을 못 하는 서버, 제안에 없는 dialect)을 낸다.
    //  - `logon`을 주면 로그온의 첫 요청도 챌린지 없이 받아들인다. 이 서버는 암호를 모르고, 세션 열쇠는 지어지지 않아 모두 0이다.
    //    이어서 오는 공유 연결에는 그 0에서 지은 열쇠로 암호화해 답한다 (dialect 3.0의 짓기).
    class negotiate_server
    {
    public:
        negotiate_server(const std::uint16_t dialect, const std::uint16_t security_mode, const std::optional<unchallenged_logon> logon = std::nullopt)
            : dialect_ { dialect }
            , security_mode_ { security_mode }
            , logon_ { logon }
        {
            socket_ = ::socket(AF_INET, SOCK_STREAM, 0);
            sockaddr_in address {};
            address.sin_family = AF_INET;
            address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            socklen_t length { sizeof(address) };
            if (socket_ >= 0 && ::bind(socket_, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0 && ::listen(socket_, 8) == 0
                && ::getsockname(socket_, reinterpret_cast<sockaddr*>(&address), &length) == 0)
                port_ = ntohs(address.sin_port);
            thread_ = std::thread { [this] { serve(); } };
        }

        negotiate_server(const negotiate_server&) = delete;
        negotiate_server& operator=(const negotiate_server&) = delete;

        ~negotiate_server()
        {
            stopping_ = true;
            thread_.join();
            if (socket_ >= 0)
                ::close(socket_);
        }

        [[nodiscard]] std::u8string server() const
        {
            const std::string text { "127.0.0.1:" + std::to_string(port_) };
            return std::u8string { reinterpret_cast<const char8_t*>(text.data()), text.size() };
        }

        // 첫 연결이 협상을 하고 닫힐 때까지 기다린다.
        [[nodiscard]] bool wait_closed(const std::chrono::milliseconds limit) const
        {
            const auto deadline { std::chrono::steady_clock::now() + limit };
            while (closed_ == false && std::chrono::steady_clock::now() < deadline)
                std::this_thread::sleep_for(5ms);
            return closed_;
        }

        // 협상의 답 뒤에 받은 바이트 수다.
        [[nodiscard]] std::size_t received_after_reply() const noexcept
        {
            return after_reply_;
        }

        // 받은 로그온 요청의 수다.
        [[nodiscard]] std::size_t logon_requests() const noexcept
        {
            return logon_requests_;
        }

        // 공유 연결의 답보다 먼저 보낸 oplock break에 ack를 받았는가.
        [[nodiscard]] bool break_acknowledged() const noexcept
        {
            return break_acknowledged_;
        }

        // 공유 연결에 답했는가. 그 뒤에 받은 바이트는 `received_after_reply`가 센다.
        [[nodiscard]] bool tree_connected() const noexcept
        {
            return tree_connected_;
        }

    private:
        // 읽을 것이 올 때까지 기다린다. 거두는 중이면 거짓이다.
        [[nodiscard]] bool readable(const int socket) const
        {
            while (stopping_ == false)
            {
                pollfd probe { socket, POLLIN, 0 };
                if (::poll(&probe, 1, 20) > 0)
                    return true;
            }
            return false;
        }

        [[nodiscard]] bool read_exactly(const int socket, std::uint8_t* const target, const std::size_t size) const
        {
            std::size_t received { 0 };
            while (received < size)
            {
                if (readable(socket) == false)
                    return false;
                const ssize_t count { ::recv(socket, target + received, size - received, 0) };
                if (count <= 0)
                    return false;
                received += static_cast<std::size_t>(count);
            }
            return true;
        }

        // 길이 4바이트(big endian)와 메시지 하나를 읽어 버린다.
        [[nodiscard]] bool read_message(const int socket) const
        {
            std::array<std::uint8_t, 4> prefix {};
            if (read_exactly(socket, prefix.data(), prefix.size()) == false)
                return false;
            std::vector<std::uint8_t> request((std::size_t { prefix[1] } << 16u) | (std::size_t { prefix[2] } << 8u) | prefix[3]);
            return read_exactly(socket, request.data(), request.size());
        }

        [[nodiscard]] bool read_logon(const int socket)
        {
            if (read_message(socket) == false)
                return false;
            ++logon_requests_;
            return true;
        }

        [[nodiscard]] static bool send_message(const int socket, const std::vector<std::uint8_t>& message)
        {
            std::vector<std::uint8_t> framed { 0, 0, static_cast<std::uint8_t>(message.size() >> 8u), static_cast<std::uint8_t>(message.size() & 0xffu) };
            framed.insert(framed.end(), message.begin(), message.end());
            // client가 먼저 끊었어도 SIGPIPE가 이 실행 파일을 끝내지 않게 한다. Apple은 받은 소켓에 건 옵션이 막는다.
#ifdef __APPLE__
            constexpr int flags { 0 };
#else
            constexpr int flags { MSG_NOSIGNAL };
#endif
            return ::send(socket, framed.data(), framed.size(), flags) == static_cast<ssize_t>(framed.size());
        }

        // 모두 0인 세션 열쇠에서 지은 서버의 열쇠로 메시지를 암호화한다. 꼴과 열쇠는 MS-SMB2 2.2.41과 3.1.4.2다. 실패하면 비어 있다.
        [[nodiscard]] static std::vector<std::uint8_t> seal_with_zero_key(std::vector<std::uint8_t> text, const std::uint64_t session_id, const std::uint8_t nonce)
        {
            std::array<std::uint8_t, 16> session_key {};
            std::array<std::uint8_t, 16> server_key {};
            constexpr char label[] { "SMB2AESCCM" };
            constexpr char context[] { "ServerOut" };
            smb2_derive_key(session_key.data(), session_key.size(), label, sizeof(label), context, sizeof(context), server_key.data());

            // 암호화한 메시지의 머리다: 표지, 서명 16, nonce 16, 원래 길이 4, 빈 칸 2, 표시 2, 세션 8.
            std::vector<std::uint8_t> sealed(52, 0);
            sealed[0] = 0xfd;
            sealed[1] = 'S';
            sealed[2] = 'M';
            sealed[3] = 'B';
            sealed[20] = nonce;
            sealed[36] = static_cast<std::uint8_t>(text.size());
            sealed[42] = 1;
            for (std::size_t index { 0 }; index < 8u; ++index)
                sealed[44 + index] = static_cast<std::uint8_t>((session_id >> (8u * index)) & 0xffu);
            if (aes128ccm_encrypt(server_key.data(), &sealed[20], 11, &sealed[20], 32, text.data(), text.size(), &sealed[4], 16) != 0)
                return {};
            sealed.insert(sealed.end(), text.begin(), text.end());
            return sealed;
        }

        // 로그온의 첫 요청을 받아들이고 공유 연결에 답한다.
        [[nodiscard]] bool accept_logon(const int socket, const unchallenged_logon& logon)
        {
            constexpr std::uint64_t session_id { 0x1122334455667788u };
            // 다음에 답할 요청의 번호다. 협상이 0이다.
            std::uint64_t message_id { 1 };
            if (logon.false_challenge.has_value())
            {
                if (read_logon(socket) == false)
                    return false;
                constexpr std::uint8_t buffer_offset { 72 };
                std::vector<std::uint8_t> body { 9, 0, 0, 0, buffer_offset, 0, static_cast<std::uint8_t>(logon.false_challenge->size()), 0 };
                body.insert(body.end(), logon.false_challenge->begin(), logon.false_challenge->end());
                std::vector<std::uint8_t> more { smb_reply(1, message_id++, 0, session_id, body) };
                // STATUS_MORE_PROCESSING_REQUIRED(0xC0000016)다.
                more[8] = 0x16;
                more[11] = 0xc0;
                if (send_message(socket, more) == false)
                    return false;
            }
            if (read_logon(socket) == false || send_message(socket, smb_reply(1, message_id++, 0, session_id, { 9, 0, logon.session_flags, 0, 0, 0, 0, 0 })) == false)
                return false;
            if (read_message(socket) == false)
                return false;
            if (logon.plain_encrypted_share)
            {
                tree_connected_ = send_message(socket, smb_reply(3, message_id, 1, session_id, tree_connect_body(true)));
                return tree_connected_;
            }

            if (logon.break_before_tree)
            {
                constexpr std::uint16_t oplock_break { 18 };
                constexpr std::uint64_t unsolicited { 0xffffffffffffffffu };
                std::vector<std::uint8_t> body(24, 0);
                body[0] = 24;
                const std::vector<std::uint8_t> notice { seal_with_zero_key(smb_reply(oplock_break, unsolicited, 0, session_id, body), session_id, 2) };
                if (notice.empty() || send_message(socket, notice) == false || read_message(socket) == false)
                    return false;
                break_acknowledged_ = true;
            }

            const std::vector<std::uint8_t> sealed { seal_with_zero_key(smb_reply(3, message_id, 1, session_id, tree_connect_body()), session_id, 1) };
            if (sealed.empty() || send_message(socket, sealed) == false)
                return false;
            tree_connected_ = true;
            return true;
        }

        void answer(const int socket)
        {
            static_cast<void>(luil::net::suppress_sigpipe(socket));
            if (read_message(socket) == false)
                return;
            // 보안 버퍼가 없는 NEGOTIATE 답이다 (MS-SMB2 2.2.4).
            std::vector<std::uint8_t> negotiated(64, 0);
            const auto put = [&negotiated](const std::size_t at, const std::uint32_t value, const std::size_t size) {
                for (std::size_t index { 0 }; index < size; ++index)
                    negotiated[at + index] = static_cast<std::uint8_t>((value >> (8u * index)) & 0xffu);
            };
            put(0, 65, 2);
            put(2, security_mode_, 2);
            put(4, dialect_, 2);
            put(28, 65536, 4);
            put(32, 65536, 4);
            put(36, 65536, 4);
            put(56, 128, 2);
            if (send_message(socket, smb_reply(0, 0, 0, 0, negotiated)) == false)
                return;
            if (logon_.has_value() && accept_logon(socket, *logon_) == false)
                return;

            std::array<std::uint8_t, 512> rest {};
            while (readable(socket))
            {
                const ssize_t count { ::recv(socket, rest.data(), rest.size(), 0) };
                if (count <= 0)
                    return;
                after_reply_ += static_cast<std::size_t>(count);
            }
        }

        void serve()
        {
            while (readable(socket_))
            {
                const int accepted { ::accept(socket_, nullptr, nullptr) };
                if (accepted < 0)
                    continue;
                answer(accepted);
                ::close(accepted);
                closed_ = true;
            }
        }

        std::uint16_t dialect_ { 0 };
        std::uint16_t security_mode_ { 0 };
        std::optional<unchallenged_logon> logon_ {};
        int socket_ { -1 };
        std::uint16_t port_ { 0 };
        std::atomic<bool> stopping_ { false };
        std::atomic<bool> closed_ { false };
        std::atomic<std::size_t> logon_requests_ { 0 };
        std::atomic<bool> break_acknowledged_ { false };
        std::atomic<bool> tree_connected_ { false };
        std::atomic<std::size_t> after_reply_ { 0 };
        std::thread thread_ {};
    };

    // 방금 닫은 포트다. 연결하면 거절된다.
    [[nodiscard]] std::u8string closed_server()
    {
        std::uint16_t port { 0 };
        {
            const silent_server temporary {};
            port = temporary.port();
        }
        const std::string text { "127.0.0.1:" + std::to_string(port) };
        return std::u8string { reinterpret_cast<const char8_t*>(text.data()), text.size() };
    }

    [[nodiscard]] std::u8string loopback(const std::uint16_t port)
    {
        const std::string text { "127.0.0.1:" + std::to_string(port) };
        return std::u8string { reinterpret_cast<const char8_t*>(text.data()), text.size() };
    }

    // 이 실행 파일의 경로다.
    [[nodiscard]] std::string executable_path()
    {
#ifdef __APPLE__
        char self[1024] {};
        std::uint32_t size { sizeof(self) };
        return ::_NSGetExecutablePath(self, &size) == 0 ? std::string { self } : std::string {};
#else
        char self[512] {};
        const ssize_t length { ::readlink("/proc/self/exe", self, sizeof(self) - 1) };
        return length > 0 ? std::string { self, static_cast<std::size_t>(length) } : std::string {};
#endif
    }

    // 실행 파일 옆의 시험 서버를 따로 된 프로세스로 띄운다. thread가 여럿인 프로세스라 자식은 fork 바로 뒤에 exec만
    // 한다 (`posix_spawn`은 API 28부터라 test의 최소 판에 없다). 포트는 비어 있는 것을 하나 골라 두고, 다시 띄워도
    // 같은 포트를 쓴다. 거둘 때 SIGKILL로 끝낸다.
    class test_server
    {
    public:
        // `mode`는 시험 서버의 둘째 인자다 (`signing`, `shares` 등). 비면 빈 글을 넘긴다. 서버는 그것을 없음으로 읽는다.
        explicit test_server(std::string mode = {})
            : port_ { silent_server {}.port() }
            , mode_ { std::move(mode) }
        {
            start();
        }

        test_server(const test_server&) = delete;
        test_server& operator=(const test_server&) = delete;

        ~test_server()
        {
            halt();
        }

        // 들을 준비가 될 때까지 기다린다. 못 띄웠으면 거짓이다.
        bool start()
        {
            std::string program { executable_path() };
            program = program.substr(0, program.rfind('/') + 1) + "luil_smb_test_server";
            static_cast<void>(::chmod(program.c_str(), 0755));
            std::string port { std::to_string(port_) };
            // 서버가 `slow`를 열기 시작한 것을 알리는 통로다. 쓰는 쪽만 서버가 물려받고, 그 번호를 셋째 인자로 넘긴다.
            close_notice();
            int notice[2] { -1, -1 };
            std::string notice_target {};
            if (::pipe(notice) == 0)
            {
                notice_ = notice[0];
                static_cast<void>(::fcntl(notice_, F_SETFD, FD_CLOEXEC));
                notice_target = std::to_string(notice[1]);
            }
            char* const arguments[] { program.data(), port.data(), mode_.data(), notice_target.empty() ? nullptr : notice_target.data(), nullptr };
            process_ = ::fork();
            if (process_ == 0)
            {
#ifndef __APPLE__
                // test 프로세스가 거두지 못하고 죽어도(중단, 파이프 끊김) 서버가 남지 않게 함께 끝낸다. Apple 플랫폼에는 이 길이
                // 없다 — 거두지 못하면 서버가 남으니 손으로 끝낸다.
                ::prctl(PR_SET_PDEATHSIG, SIGKILL);
#endif
                ::execve(program.c_str(), arguments, environ);
                ::_exit(127);
            }
            // 쓰는 쪽을 쥐고 있으면 서버가 죽어도 통로가 닫히지 않는다.
            if (notice[1] >= 0)
                ::close(notice[1]);
            if (process_ < 0)
                return false;
            const auto deadline { std::chrono::steady_clock::now() + 5s };
            while (std::chrono::steady_clock::now() < deadline)
            {
                const int probe { ::socket(AF_INET, SOCK_STREAM, 0) };
                sockaddr_in address {};
                address.sin_family = AF_INET;
                address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
                address.sin_port = htons(port_);
                const bool connected { ::connect(probe, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0 };
                ::close(probe);
                if (connected)
                    return true;
                std::this_thread::sleep_for(20ms);
            }
            return false;
        }

        // 서버 프로세스가 아직 살아 있는가 (죽었으면 거둔다).
        [[nodiscard]] bool alive()
        {
            if (process_ <= 0)
                return false;
            int status { 0 };
            if (::waitpid(process_, &status, WNOHANG) == 0)
                return true;
            process_ = -1;
            return false;
        }

        // 서버가 `slow`를 열기 시작할 때까지 기다린다. 한 번 열 때마다 한 번 온다. 시한을 넘기거나 서버가 죽었으면 거짓이다.
        [[nodiscard]] bool wait_slow_opened()
        {
            const auto deadline { std::chrono::steady_clock::now() + 10s };
            while (notice_ >= 0)
            {
                const auto left { std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()) };
                if (left.count() <= 0)
                    return false;
                pollfd waiting {};
                waiting.fd = notice_;
                waiting.events = POLLIN;
                const int ready { ::poll(&waiting, 1, static_cast<int>(left.count())) };
                if (ready < 0 && errno == EINTR)
                    continue;
                char byte { 0 };
                return ready > 0 && ::read(notice_, &byte, 1) == 1;
            }
            return false;
        }

        void halt()
        {
            close_notice();
            if (process_ <= 0)
                return;
            ::kill(process_, SIGKILL);
            ::waitpid(process_, nullptr, 0);
            process_ = -1;
        }

        [[nodiscard]] std::u8string server() const
        {
            return loopback(port_);
        }

        [[nodiscard]] std::uint16_t port() const noexcept
        {
            return port_;
        }

    private:
        void close_notice()
        {
            if (notice_ >= 0)
                ::close(notice_);
            notice_ = -1;
        }

        std::uint16_t port_ { 0 };
        std::string mode_ {};
        pid_t process_ { -1 };
        // 서버가 알리는 통로의 읽는 쪽이다. 서버를 띄울 때마다 새로 연다.
        int notice_ { -1 };
    };

    // 지나간 바이트에서 읽은 SMB 메시지의 요약이다.
    struct wire_summary
    {
        // 평문으로 지나간 메시지의 명령 번호다 (MS-SMB2 2.2.1).
        std::vector<std::uint16_t> plain_commands {};
        // 암호화된 메시지(transform 머리)의 수다.
        std::size_t sealed { 0 };
    };

    [[nodiscard]] wire_summary summarize(const std::vector<std::uint8_t>& bytes)
    {
        wire_summary summary {};
        std::size_t at { 0 };
        while (at + 4 + 64 <= bytes.size())
        {
            const std::size_t length { (std::size_t { bytes[at + 1] } << 16u) | (std::size_t { bytes[at + 2] } << 8u) | bytes[at + 3] };
            if (bytes[at + 4] == 0xfdu)
                ++summary.sealed;
            else
                summary.plain_commands.push_back(static_cast<std::uint16_t>(bytes[at + 16] | (bytes[at + 17] << 8u)));
            at += 4 + length;
        }
        return summary;
    }

    // client와 서버 사이에서 바이트를 그대로 넘기며 적어 두는 중계다. 답만으로는 보이지 않는 것(무엇이 평문으로 지나갔는가)을 본다.
    // `tamper`를 주면 경로에 낀 상대가 된다: 서버의 메시지(길이 4바이트는 뺀 것)를 하나씩 넘겨받아 고친 것을 client에 보낸다.
    class wire_tap
    {
    public:
        explicit wire_tap(const std::uint16_t target, std::function<void(std::vector<std::uint8_t>&)> tamper = {})
            : target_ { target }
            , tamper_ { std::move(tamper) }
        {
            socket_ = ::socket(AF_INET, SOCK_STREAM, 0);
            sockaddr_in address {};
            address.sin_family = AF_INET;
            address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            socklen_t length { sizeof(address) };
            if (socket_ >= 0 && ::bind(socket_, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0 && ::listen(socket_, 8) == 0
                && ::getsockname(socket_, reinterpret_cast<sockaddr*>(&address), &length) == 0)
                port_ = ntohs(address.sin_port);
            thread_ = std::thread { [this] { serve(); } };
        }

        wire_tap(const wire_tap&) = delete;
        wire_tap& operator=(const wire_tap&) = delete;

        ~wire_tap()
        {
            stopping_ = true;
            thread_.join();
            if (socket_ >= 0)
                ::close(socket_);
        }

        [[nodiscard]] std::u8string server() const
        {
            return loopback(port_);
        }

        [[nodiscard]] wire_summary from_client() const
        {
            const std::lock_guard lock { mutex_ };
            return summarize(from_client_);
        }

        [[nodiscard]] wire_summary from_server() const
        {
            const std::lock_guard lock { mutex_ };
            return summarize(from_server_);
        }

    private:
        // 한쪽에서 온 것을 적고 다른 쪽에 넘긴다. 한쪽이 닫았으면 거짓이다.
        [[nodiscard]] bool forward(const int source, const int target, std::vector<std::uint8_t>& log)
        {
            std::array<std::uint8_t, 16384> buffer {};
            const ssize_t count { ::recv(source, buffer.data(), buffer.size(), 0) };
            if (count <= 0)
                return false;
            const std::vector<std::uint8_t> received(buffer.begin(), buffer.begin() + count);
            return deliver(target, tamper_ && &log == &from_server_ ? altered(received) : received, log);
        }

        // 온 바이트를 메시지로 끊어 고친다. 덜 온 메시지는 남겨 둔다.
        [[nodiscard]] std::vector<std::uint8_t> altered(const std::vector<std::uint8_t>& received)
        {
            pending_.insert(pending_.end(), received.begin(), received.end());
            std::vector<std::uint8_t> result {};
            while (pending_.size() >= 4u)
            {
                const std::size_t length { (std::size_t { pending_[1] } << 16u) | (std::size_t { pending_[2] } << 8u) | pending_[3] };
                if (pending_.size() < 4u + length)
                    break;
                const auto end { pending_.begin() + static_cast<std::ptrdiff_t>(4u + length) };
                std::vector<std::uint8_t> message(pending_.begin() + 4, end);
                pending_.erase(pending_.begin(), end);
                tamper_(message);
                for (const std::size_t shift : { 24u, 16u, 8u, 0u })
                    result.push_back(static_cast<std::uint8_t>((message.size() >> shift) & 0xffu));
                result.insert(result.end(), message.begin(), message.end());
            }
            return result;
        }

        [[nodiscard]] bool deliver(const int target, const std::vector<std::uint8_t>& bytes, std::vector<std::uint8_t>& log)
        {
            {
                const std::lock_guard lock { mutex_ };
                log.insert(log.end(), bytes.begin(), bytes.end());
            }
#ifdef __APPLE__
            constexpr int flags { 0 };
#else
            constexpr int flags { MSG_NOSIGNAL };
#endif
            std::size_t sent { 0 };
            while (sent < bytes.size())
            {
                const ssize_t written { ::send(target, bytes.data() + sent, bytes.size() - sent, flags) };
                if (written <= 0)
                    return false;
                sent += static_cast<std::size_t>(written);
            }
            return true;
        }

        void relay(const int client)
        {
            const int upstream { ::socket(AF_INET, SOCK_STREAM, 0) };
            sockaddr_in address {};
            address.sin_family = AF_INET;
            address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            address.sin_port = htons(target_);
            static_cast<void>(luil::net::suppress_sigpipe(client));
            static_cast<void>(luil::net::suppress_sigpipe(upstream));
            bool open { ::connect(upstream, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0 };
            pending_.clear();
            while (open && stopping_ == false)
            {
                pollfd probes[] { { client, POLLIN, 0 }, { upstream, POLLIN, 0 } };
                if (::poll(probes, 2, 20) <= 0)
                    continue;
                if (probes[0].revents != 0)
                    open = forward(client, upstream, from_client_);
                if (open && probes[1].revents != 0)
                    open = forward(upstream, client, from_server_);
            }
            ::close(upstream);
        }

        // 연결을 하나씩 차례로 중계한다.
        void serve()
        {
            while (stopping_ == false)
            {
                pollfd probe { socket_, POLLIN, 0 };
                if (::poll(&probe, 1, 20) <= 0)
                    continue;
                const int accepted { ::accept(socket_, nullptr, nullptr) };
                if (accepted < 0)
                    continue;
                relay(accepted);
                ::close(accepted);
            }
        }

        std::uint16_t target_ { 0 };
        std::function<void(std::vector<std::uint8_t>&)> tamper_ {};
        // 서버에서 왔지만 아직 메시지 하나가 되지 않은 바이트다. 중계 thread만 만진다.
        std::vector<std::uint8_t> pending_ {};
        int socket_ { -1 };
        std::uint16_t port_ { 0 };
        std::atomic<bool> stopping_ { false };
        mutable std::mutex mutex_ {};
        std::vector<std::uint8_t> from_client_ {};
        std::vector<std::uint8_t> from_server_ {};
        std::thread thread_ {};
    };

    // 실패한 답을 test 출력에 적는다.
    [[nodiscard]] std::string describe(const smb_response& response)
    {
        return "kind " + std::to_string(static_cast<int>(response.error.kind)) + " (" + std::to_string(response.error.native_error) + ") connection "
            + std::to_string(static_cast<int>(response.connection)) + " " + std::string { reinterpret_cast<const char*>(response.error.message.data()), response.error.message.size() };
    }

    [[nodiscard]] smb_request list_on(std::u8string server, const std::chrono::milliseconds timeout)
    {
        smb_request request {};
        request.location.server = std::move(server);
        request.location.share = u8"photos";
        request.location.user = u8"reader";
        request.location.password = u8"secret";
        // 보통의 시험 서버는 서명을 할 수 있다고 알리지 않는다. 계정의 기본값(서명 요구)으로는 붙지 않는다.
        request.location.signing = luil::net::smb_signing::follow_server;
        request.timeout = timeout;
        return request;
    }
}

TEST_CASE("A keyless logon that requires signing or encryption is answered without connecting", "[net][smb][android]")
{
    // 닫힌 포트다. 연결을 걸었으면 `cannot_connect`로 끝난다.
    const std::u8string server { closed_server() };
    collector sink {};
    const auto client { make_client(sink) };
    const auto answer = [&](const bool encrypt, const luil::net::smb_signing signing) {
        smb_request request { list_on(server, 10s) };
        request.location.user.clear();
        request.location.password.clear();
        request.location.encrypt = encrypt;
        request.location.signing = signing;
        const std::size_t index { sink.snapshot().size() };
        std::u8string error {};
        REQUIRE(static_cast<bool>(client->send(request, error)));
        REQUIRE(sink.wait_for(index + 1, 15s));
        return sink.snapshot().at(index);
    };
    for (const bool encrypt : { false, true })
    {
        const smb_response unsigned_logon { answer(encrypt, luil::net::smb_signing::required) };
        INFO(describe(unsigned_logon));
        CHECK(unsigned_logon.error.kind == smb_error_kind::signing_failed);
        CHECK(unsigned_logon.connection == luil::net::smb_connection_use::none);
    }
    const smb_response unsealed { answer(true, luil::net::smb_signing::automatic) };
    INFO(describe(unsealed));
    CHECK(unsealed.error.kind == smb_error_kind::invalid_request);
    CHECK(unsealed.connection == luil::net::smb_connection_use::none);
}

TEST_CASE("A test server exchange lists a folder and reads ranges of a file", "[net][smb][android][server]")
{
    test_server server {};
    collector sink {};
    const auto client { make_client(sink) };
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(list_on(server.server(), 10s), error)));
    REQUIRE(sink.wait_for(1, 15s));
    const smb_response listed { sink.snapshot().at(0) };
    INFO(describe(listed));
    REQUIRE(listed.ok());
    CHECK(listed.entries.size() == 5u);

    smb_request read { list_on(server.server(), 10s) };
    read.operation = luil::net::smb_operation::read;
    read.path = u8"big.bin";
    read.offset = 1000;
    read.length = 5000;
    REQUIRE(static_cast<bool>(client->send(read, error)));
    REQUIRE(sink.wait_for(2, 15s));
    const smb_response chunk { sink.snapshot().at(1) };
    INFO(describe(chunk));
    REQUIRE(chunk.ok());
    REQUIRE(chunk.data.size() == 5000u);
    CHECK(chunk.data.front() == static_cast<std::uint8_t>(1000 & 0xff));
    CHECK(chunk.data.back() == static_cast<std::uint8_t>(5999 & 0xff));
}

TEST_CASE("A server named by a host name is resolved before connecting", "[net][smb][android][server]")
{
    // `localhost`는 주소가 둘일 수 있고(`::1`, `127.0.0.1`) 시험 서버는 IPv4만 듣는다. 붙는 주소를 골라야 한다.
    test_server server {};
    collector sink {};
    const auto client { make_client(sink) };
    std::u8string address { server.server() };
    address.replace(0, address.find(u8':'), u8"localhost");
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(list_on(address, 10s), error)));
    REQUIRE(sink.wait_for(1, 15s));
    const smb_response listed { sink.snapshot().at(0) };
    INFO(describe(listed));
    CHECK(listed.ok());
}

TEST_CASE("A wrong password answers logon_failure", "[net][smb][android][server]")
{
    test_server server {};
    collector sink {};
    const auto client { make_client(sink) };
    smb_request request { list_on(server.server(), 10s) };
    request.location.password = u8"wrong";
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(request, error)));
    REQUIRE(sink.wait_for(1, 15s));
    const smb_response response { sink.snapshot().at(0) };
    CHECK(response.error.kind == smb_error_kind::logon_failure);
    CHECK(response.error.message.find(u8"wrong") == std::u8string::npos);
}

TEST_CASE("An account with the default signing policy lists and reads on a server that can sign", "[net][smb][android][server]")
{
    // 양쪽이 서명 열쇠를 따로 짓고 로그온 뒤의 요청과 답을 서로 검증한다. 열쇠나 서명이 어긋나면 연결이나 요청이 실패한다.
    test_server server { "signing" };
    collector sink {};
    const auto client { make_client(sink) };
    smb_request request { list_on(server.server(), 10s) };
    request.location.signing = luil::net::smb_location {}.signing;
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(request, error)));
    REQUIRE(sink.wait_for(1, 15s));
    const smb_response listed { sink.snapshot().at(0) };
    INFO(describe(listed));
    REQUIRE(listed.ok());
    CHECK(listed.entries.size() == 5u);

    request.operation = luil::net::smb_operation::read;
    request.path = u8"big.bin";
    request.offset = 1000;
    request.length = 5000;
    REQUIRE(static_cast<bool>(client->send(request, error)));
    REQUIRE(sink.wait_for(2, 15s));
    const smb_response chunk { sink.snapshot().at(1) };
    INFO(describe(chunk));
    REQUIRE(chunk.ok());
    CHECK(chunk.connection == luil::net::smb_connection_use::reused);
    REQUIRE(chunk.data.size() == 5000u);
    CHECK(chunk.data.front() == static_cast<std::uint8_t>(1000 & 0xff));
    CHECK(chunk.data.back() == static_cast<std::uint8_t>(5999 & 0xff));
    CHECK(server.alive());
}

TEST_CASE("An account that requires signing refuses a server that cannot sign", "[net][smb][android][server]")
{
    // 3.0.2를 고르고 서명을 할 수 있다고 알리지 않는 서버다. 계정의 로그온을 보내기 전에 그만둔다.
    const negotiate_server server { 0x0302, 0 };
    collector sink {};
    const auto client { make_client(sink) };
    smb_request request { list_on(server.server(), 10s) };
    request.location.signing = luil::net::smb_signing::automatic;
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(request, error)));
    REQUIRE(sink.wait_for(1, 15s));
    const smb_response response { sink.snapshot().at(0) };
    INFO(describe(response));
    CHECK(response.error.kind == smb_error_kind::signing_failed);
    CHECK(response.entries.empty());
    REQUIRE(server.wait_closed(5s));
    CHECK(server.received_after_reply() == 0u);
}

namespace {
    using luil::net::smb_connection_use;

    // 요청 하나를 보내고 답을 기다린다. 답은 `sink`에 쌓이므로 몇 번째인지(`index`)로 꺼낸다.
    [[nodiscard]] smb_response exchange(smb_client& client, collector& sink, const smb_request& request, const std::size_t index)
    {
        std::u8string error {};
        REQUIRE(static_cast<bool>(client.send(request, error)));
        REQUIRE(sink.wait_for(index + 1, 15s));
        return sink.snapshot().at(index);
    }

    [[nodiscard]] smb_request in_folder(std::u8string server, std::u8string path)
    {
        smb_request request { list_on(std::move(server), 10s) };
        request.path = std::move(path);
        return request;
    }
}

TEST_CASE("The same account reuses its connection and another account opens its own", "[net][smb][android][server][reuse]")
{
    test_server server {};
    collector sink {};
    const auto client { make_client(sink) };
    const smb_response first { exchange(*client, sink, list_on(server.server(), 10s), 0) };
    INFO(describe(first));
    REQUIRE(first.ok());
    CHECK(first.connection == smb_connection_use::opened);
    const smb_response second { exchange(*client, sink, list_on(server.server(), 10s), 1) };
    REQUIRE(second.ok());
    CHECK(second.connection == smb_connection_use::reused);

    // 구간 읽기도 같은 연결을 쓴다.
    smb_request read { list_on(server.server(), 10s) };
    read.operation = luil::net::smb_operation::read;
    read.path = u8"big.bin";
    read.length = 64u * 1024u;
    const smb_response chunk { exchange(*client, sink, read, 2) };
    REQUIRE(chunk.ok());
    CHECK(chunk.connection == smb_connection_use::reused);
    read.offset = read.length;
    const smb_response next { exchange(*client, sink, read, 3) };
    REQUIRE(next.ok());
    CHECK(next.connection == smb_connection_use::reused);
    CHECK(next.data.front() == static_cast<std::uint8_t>((64u * 1024u) & 0xffu));

    // 도메인이 다르면 다른 연결이다.
    smb_request other { list_on(server.server(), 10s) };
    other.location.domain = u8"WORKGROUP";
    const smb_response separate { exchange(*client, sink, other, 4) };
    INFO(describe(separate));
    REQUIRE(separate.ok());
    CHECK(separate.connection == smb_connection_use::opened);
}

TEST_CASE("A resting connection closes after its idle time", "[net][smb][android][server][reuse]")
{
    test_server server {};
    collector sink {};
    const auto client { make_client(sink, 4, [](luil::net::smb_client_config& config) { config.idle_timeout = 300ms; }) };
    CHECK(exchange(*client, sink, list_on(server.server(), 10s), 0).connection == smb_connection_use::opened);
    CHECK(exchange(*client, sink, list_on(server.server(), 10s), 1).connection == smb_connection_use::reused);
    std::this_thread::sleep_for(700ms);
    CHECK(exchange(*client, sink, list_on(server.server(), 10s), 2).connection == smb_connection_use::opened);
}

TEST_CASE("Without idle time every request opens its own connection", "[net][smb][android][server][reuse]")
{
    test_server server {};
    collector sink {};
    const auto client { make_client(sink, 4, [](luil::net::smb_client_config& config) { config.idle_timeout = 0ms; }) };
    CHECK(exchange(*client, sink, list_on(server.server(), 10s), 0).connection == smb_connection_use::opened);
    CHECK(exchange(*client, sink, list_on(server.server(), 10s), 1).connection == smb_connection_use::opened);
}

TEST_CASE("A full server makes the next request wait for a connection", "[net][smb][android][server][reuse]")
{
    test_server server {};
    collector sink {};
    const auto client { make_client(sink, 4, [](luil::net::smb_client_config& config) { config.max_connections_per_server = 1; }) };
    std::u8string error {};
    // 시험 서버는 `slow` 폴더를 여는 데 2초를 쓴다. 그동안 그 서버의 연결 하나가 쓰는 중이다.
    const luil::net::smb_ticket slow { client->send(in_folder(server.server(), u8"slow"), error) };
    REQUIRE(static_cast<bool>(slow));
    REQUIRE(server.wait_slow_opened());
    const luil::net::smb_ticket waiting { client->send(list_on(server.server(), 10s), error) };
    REQUIRE(static_cast<bool>(waiting));
    REQUIRE(sink.wait_for(2, 15s));
    const std::vector<smb_response> responses { sink.snapshot() };
    REQUIRE(responses.at(0).ticket == slow);
    REQUIRE(responses.at(1).ticket == waiting);
    CHECK(responses.at(0).ok());
    CHECK(responses.at(1).ok());
    // 기다린 요청은 돌아온 그 연결을 다시 쓴다.
    CHECK(responses.at(1).connection == smb_connection_use::reused);
}

TEST_CASE("A connection dropped during a request is retried once on a new one", "[net][smb][android][server][reuse]")
{
    test_server server {};
    collector sink {};
    const auto client { make_client(sink) };
    CHECK(exchange(*client, sink, list_on(server.server(), 10s), 0).connection == smb_connection_use::opened);
    // 시험 서버는 `drop-once`를 처음 열 때 답하지 않고 연결을 끊는다.
    const smb_response retried { exchange(*client, sink, in_folder(server.server(), u8"drop-once"), 1) };
    INFO(describe(retried));
    CHECK(server.alive());
    CHECK(retried.ok());
    CHECK(retried.connection == smb_connection_use::reopened);
    CHECK(retried.entries.empty());
}

TEST_CASE("A connection closed while resting is replaced before the request", "[net][smb][android][server][reuse]")
{
    test_server server {};
    collector sink {};
    const auto client { make_client(sink) };
    CHECK(exchange(*client, sink, list_on(server.server(), 10s), 0).connection == smb_connection_use::opened);
    // 서버를 끄고 같은 포트에 다시 띄운다. 쉬던 연결은 끊겼다.
    server.halt();
    REQUIRE(server.start());
    const smb_response replaced { exchange(*client, sink, list_on(server.server(), 10s), 1) };
    INFO(describe(replaced));
    CHECK(replaced.ok());
    CHECK(replaced.connection == smb_connection_use::reopened);
}

TEST_CASE("A logon failure is answered without a retry", "[net][smb][android][server][reuse]")
{
    test_server server {};
    collector sink {};
    const auto client { make_client(sink) };
    CHECK(exchange(*client, sink, list_on(server.server(), 10s), 0).connection == smb_connection_use::opened);
    smb_request wrong { list_on(server.server(), 10s) };
    wrong.location.password = u8"wrong";
    const smb_response refused { exchange(*client, sink, wrong, 1) };
    CHECK(refused.error.kind == smb_error_kind::logon_failure);
    CHECK(refused.connection == smb_connection_use::opened);
    // 맞는 계정의 쉬던 연결은 그대로다.
    CHECK(exchange(*client, sink, list_on(server.server(), 10s), 2).connection == smb_connection_use::reused);
}

TEST_CASE("A cancelled request leaves no connection to reuse", "[net][smb][android][server][reuse]")
{
    test_server server {};
    collector sink {};
    const auto client { make_client(sink) };
    std::u8string error {};
    const luil::net::smb_ticket slow { client->send(in_folder(server.server(), u8"slow"), error) };
    REQUIRE(static_cast<bool>(slow));
    REQUIRE(server.wait_slow_opened());
    client->cancel(slow);
    REQUIRE(sink.wait_for(1, 5s));
    CHECK(sink.snapshot().at(0).error.kind == smb_error_kind::cancelled);
    // 끊은 요청의 연결은 상태를 알 수 없어 버렸다. 다음 요청은 새로 연다.
    CHECK(exchange(*client, sink, list_on(server.server(), 10s), 1).connection == smb_connection_use::opened);
}

TEST_CASE("Closing idle connections makes the next request open a new one", "[net][smb][android][server][reuse]")
{
    test_server server {};
    collector sink {};
    const auto client { make_client(sink) };
    CHECK(exchange(*client, sink, list_on(server.server(), 10s), 0).connection == smb_connection_use::opened);
    client->close_idle();
    CHECK(exchange(*client, sink, list_on(server.server(), 10s), 1).connection == smb_connection_use::opened);
    CHECK(server.alive());
    const smb_response third { exchange(*client, sink, list_on(server.server(), 10s), 2) };
    INFO(describe(third));
    CHECK(server.alive());
    CHECK(third.connection == smb_connection_use::reused);
}

TEST_CASE("Stopping with resting connections returns within its budget", "[net][smb][android][server][reuse]")
{
    test_server server {};
    collector sink {};
    const auto client { make_client(sink) };
    CHECK(exchange(*client, sink, list_on(server.server(), 10s), 0).connection == smb_connection_use::opened);
    const auto started { std::chrono::steady_clock::now() };
    client->stop();
    CHECK(std::chrono::steady_clock::now() - started < 1s);
    CHECK(client->in_flight() == 0u);
}

TEST_CASE("A share list on a server without srvsvc fails cleanly and leaves the server usable", "[net][smb][android][server][shares]")
{
    // 보통의 시험 서버는 srvsvc 파이프를 내주지 않는다. 실패가 값으로 오고, IPC$ 연결은 디스크 공유의 연결과 따로이며, 서버는
    // 그대로 쓸 수 있어야 한다.
    test_server server {};
    collector sink {};
    const auto client { make_client(sink) };
    smb_request shares { list_on(server.server(), 10s) };
    shares.operation = luil::net::smb_operation::shares;
    shares.location.share.clear();
    const smb_response refused { exchange(*client, sink, shares, 0) };
    INFO(describe(refused));
    CHECK(refused.ok() == false);
    CHECK(refused.error.kind != smb_error_kind::invalid_request);
    CHECK(refused.connection == smb_connection_use::opened);
    CHECK(refused.shares.empty());
    CHECK(server.alive());
    const smb_response listed { exchange(*client, sink, list_on(server.server(), 10s), 1) };
    INFO(describe(listed));
    CHECK(listed.ok());
    CHECK(listed.connection == smb_connection_use::opened);
}

namespace {
    [[nodiscard]] smb_request shares_on(std::u8string server)
    {
        smb_request request { list_on(std::move(server), 10s) };
        request.operation = luil::net::smb_operation::shares;
        request.location.share.clear();
        return request;
    }
}

TEST_CASE("A share list keeps the kind, flags and comment of every share and reuses its connection", "[net][smb][android][server][shares]")
{
    using luil::net::smb_share_kind;

    test_server server { "shares" };
    collector sink {};
    const auto client { make_client(sink) };
    // 두 번째는 쉬던 연결로 간다. libsmb2는 파이프를 닫는 답을 기다리지 않고 목록을 주므로, 그 답이 소켓에 남아 있어도 연결을 다시
    // 써야 한다.
    for (std::size_t round { 0 }; round < 2; ++round)
    {
        const smb_response listed { exchange(*client, sink, shares_on(server.server()), round) };
        INFO(describe(listed));
        REQUIRE(listed.ok());
        CHECK(listed.connection == (round == 0 ? smb_connection_use::opened : smb_connection_use::reused));

        struct expected
        {
            std::u8string name {};
            smb_share_kind kind { smb_share_kind::disk };
            bool special { false };
            bool temporary { false };
            std::u8string comment {};
            std::uint32_t native_type { 0 };
        };

        // 서버는 이것 뒤에 경로처럼 읽히는 이름 하나를 더 준다. 그것은 싣지 않는다.
        const std::vector<expected> shares {
            { u8"photos", smb_share_kind::disk, false, false, u8"가족 사진", 0x00000000u },
            { u8"C$", smb_share_kind::disk, true, false, u8"Default share", 0x80000000u },
            { u8"IPC$", smb_share_kind::ipc, true, false, u8"Remote IPC", 0x80000003u },
            { u8"laser", smb_share_kind::printer, false, false, u8"", 0x00000001u },
            { u8"modem", smb_share_kind::device, false, false, u8"Serial", 0x00000002u },
            { u8"scratch", smb_share_kind::disk, false, true, u8"", 0x40000000u },
        };
        REQUIRE(listed.shares.size() == shares.size());
        for (std::size_t index { 0 }; index < shares.size(); ++index)
        {
            const luil::net::smb_share& share { listed.shares[index] };
            INFO("share " << index);
            CHECK(share.name == shares[index].name);
            CHECK(share.kind == shares[index].kind);
            CHECK(share.special == shares[index].special);
            CHECK(share.temporary == shares[index].temporary);
            CHECK(share.comment == shares[index].comment);
            CHECK(share.native_type == shares[index].native_type);
        }
    }
    CHECK(server.alive());
}

TEST_CASE("A refused share list carries the Win32 error of the server", "[net][smb][android][server][shares]")
{
    struct refusal
    {
        std::string mode {};
        smb_error_kind kind { smb_error_kind::none };
        int native_error { 0 };
    };

    const std::vector<refusal> refusals {
        { "shares-denied", smb_error_kind::access_denied, 5 },
        { "shares-invalid", smb_error_kind::failed, 124 },
    };
    for (const refusal& expected : refusals)
    {
        test_server server { expected.mode };
        collector sink {};
        const auto client { make_client(sink) };
        const smb_response refused { exchange(*client, sink, shares_on(server.server()), 0) };
        INFO(expected.mode << ": " << describe(refused));
        CHECK(refused.error.kind == expected.kind);
        CHECK(refused.error.native_error == expected.native_error);
        CHECK(refused.shares.empty());
        CHECK(server.alive());
    }
}

TEST_CASE("A share list whose pipe is refused answers access_denied", "[net][smb][android][server][shares]")
{
    // srvsvc에 닿기 전에 파이프를 여는 것이 거절됐다. 오류 번호는 Win32가 아니라 -errno다.
    test_server server { "shares-locked" };
    collector sink {};
    const auto client { make_client(sink) };
    const smb_response refused { exchange(*client, sink, shares_on(server.server()), 0) };
    INFO(describe(refused));
    CHECK(refused.error.kind == smb_error_kind::access_denied);
    CHECK(refused.error.native_error == -EACCES);
    CHECK(refused.shares.empty());
    CHECK(server.alive());
}

TEST_CASE("A share that requires encryption is sealed without the request asking for it", "[net][smb][android][server]")
{
    // 공유가 연결의 답에서 암호화를 요구한다. 요청은 `encrypt`를 켜지 않았다. 협상·로그온·공유 연결 뒤로는 양쪽 다 암호화한 것만
    // 보내야 한다. 시험 서버는 평문도 받으므로 답만으로는 가릴 수 없어 지나간 바이트를 본다. 서명은 계정의 기본값(요구)과
    // 서버를 따르는 것 둘 다 본다.
    const bool signing { GENERATE(false, true) };
    CAPTURE(signing);
    test_server server { signing ? "signing" : "" };
    const wire_tap tap { server.port() };
    collector sink {};
    const auto client { make_client(sink) };
    smb_request request { list_on(tap.server(), 10s) };
    if (signing)
        request.location.signing = luil::net::smb_location {}.signing;
    request.location.share = u8"sealed";
    REQUIRE(request.location.encrypt == false);
    const smb_response listed { exchange(*client, sink, request, 0) };
    INFO(describe(listed));
    REQUIRE(listed.ok());
    CHECK(listed.entries.size() == 5u);

    constexpr std::uint16_t last_plain_command { 3 };
    for (const wire_summary& side : { tap.from_client(), tap.from_server() })
    {
        CHECK(side.sealed > 0u);
        CHECK(std::ranges::all_of(side.plain_commands, [](const std::uint16_t command) { return command <= last_plain_command; }));
    }
}

TEST_CASE("A request that requires encryption sends nothing plain after the logon", "[net][smb][android][server]")
{
    // 공유는 암호화를 요구하지 않는다. 요청이 요구하면 공유 연결부터 암호화한다. 평문은 협상(0)과 로그온(1)뿐이다. 서명까지
    // 요구하는 계정의 기본값이면 로그온의 마지막 답이 서명돼 있어야 한다.
    const bool signing { GENERATE(false, true) };
    CAPTURE(signing);
    test_server server { signing ? "signing" : "" };
    const wire_tap tap { server.port() };
    collector sink {};
    const auto client { make_client(sink) };
    smb_request request { list_on(tap.server(), 10s) };
    if (signing)
        request.location.signing = luil::net::smb_location {}.signing;
    request.location.encrypt = true;
    const smb_response listed { exchange(*client, sink, request, 0) };
    INFO(describe(listed));
    REQUIRE(listed.ok());
    CHECK(listed.entries.size() == 5u);

    constexpr std::uint16_t session_setup { 1 };
    for (const wire_summary& side : { tap.from_client(), tap.from_server() })
    {
        CHECK(side.sealed > 0u);
        CHECK(std::ranges::all_of(side.plain_commands, [](const std::uint16_t command) { return command <= session_setup; }));
    }
}

TEST_CASE("A path that cannot be sent is not reported as a refusal of the server", "[net][smb][android][server]")
{
    // 올바른 UTF-8이 아닌 경로는 UTF-16으로 옮길 수 없어 요청을 만들지 못한다. 서버는 이 경로를 보지 못했으므로 거부도 없음도
    // 아니다.
    test_server server {};
    collector sink {};
    const auto client { make_client(sink) };
    smb_request request { list_on(server.server(), 10s) };
    request.path = std::u8string(1, static_cast<char8_t>(0xff));
    std::size_t index { 0 };
    for (const luil::net::smb_operation operation : { luil::net::smb_operation::list, luil::net::smb_operation::stat, luil::net::smb_operation::read })
    {
        request.operation = operation;
        request.length = 16;
        const smb_response refused { exchange(*client, sink, request, index++) };
        INFO(describe(refused));
        CHECK(refused.error.kind == smb_error_kind::failed);
        CHECK(refused.error.message.empty() == false);
    }
    request.operation = luil::net::smb_operation::list;
    request.path.clear();
    CHECK(exchange(*client, sink, request, index).ok());
    CHECK(server.alive());
}

TEST_CASE("A failure is not reported with the reason of the request before it", "[net][smb][android][server]")
{
    // libsmb2는 따라갈 수 없는 링크의 실패에 NT 상태를 새로 적지 않는다. 같은 연결에서 앞 요청이 권한 거절로 끝났어도 뒤 요청의
    // 갈래가 그것이 되지 않아야 한다.
    test_server server {};
    collector sink {};
    const auto client { make_client(sink) };
    smb_request request { in_folder(server.server(), u8"locked") };
    request.operation = luil::net::smb_operation::read;
    request.length = 16;
    const smb_response denied { exchange(*client, sink, request, 0) };
    INFO(describe(denied));
    REQUIRE(denied.error.kind == smb_error_kind::access_denied);

    request.path = u8"link";
    const smb_response unfollowed { exchange(*client, sink, request, 1) };
    INFO(describe(unfollowed));
    CHECK(unfollowed.connection == smb_connection_use::reused);
    CHECK(unfollowed.error.kind == smb_error_kind::failed);
    CHECK(server.alive());
}

TEST_CASE("Only a read follows a relative symbolic link", "[net][smb][android][server]")
{
    // 시험 서버는 링크에서 멈췄다고만 답한다. 중계가 그 답에 링크가 가리키는 곳을 싣는다 (MS-SMB2 2.2.2.2.1). 상대 링크는 읽기만
    // 따라가고, 절대 링크는 읽기도 따라가지 않는다.
    const bool relative { GENERATE(true, false) };
    CAPTURE(relative);
    test_server server {};
    const auto tamper = [relative](std::vector<std::uint8_t>& message) {
        const auto put = [&message](const std::size_t at, const std::uint32_t value, const std::size_t size) {
            for (std::size_t index { 0 }; index < size; ++index)
                message[at + index] = static_cast<std::uint8_t>((value >> (8u * index)) & 0xffu);
        };
        constexpr std::array<std::uint8_t, 4> stopped_on_symlink { 0x2d, 0x00, 0x00, 0x80 };
        if (std::equal(stopped_on_symlink.begin(), stopped_on_symlink.end(), message.begin() + 8) == false)
            return;
        constexpr std::u16string_view target { u"note.txt" };
        constexpr auto target_size { static_cast<std::uint32_t>(target.size() * 2u) };
        constexpr std::size_t body { 64 };
        constexpr std::size_t link { body + 8u };
        constexpr std::size_t names { link + 28u };
        message.resize(body);
        message.resize(names + target_size, 0);
        put(body, 9, 2);
        put(body + 4u, 28u + target_size, 4);
        put(link, 24u + target_size, 4);
        put(link + 4u, 0x4c4d5953u, 4);
        put(link + 8u, 0xa000000cu, 4);
        put(link + 12u, 12u + target_size, 2);
        // 바꿀 이름과 보일 이름이 같은 글을 가리킨다.
        put(link + 18u, target_size, 2);
        put(link + 22u, target_size, 2);
        put(link + 24u, relative ? 1u : 0u, 4);
        for (std::size_t index { 0 }; index < target.size(); ++index)
            put(names + index * 2u, target[index], 2);
    };
    const wire_tap tap { server.port(), tamper };
    collector sink {};
    const auto client { make_client(sink) };
    smb_request request { in_folder(tap.server(), u8"link") };
    request.operation = luil::net::smb_operation::read;
    request.length = 64;
    const smb_response read { exchange(*client, sink, request, 0) };
    INFO(describe(read));
    if (relative)
    {
        CHECK(read.ok());
        CHECK(std::string { read.data.begin(), read.data.end() } == "hello from smb\n");
    }
    else
    {
        CHECK(read.error.kind == smb_error_kind::failed);
        CHECK(read.error.message.starts_with(u8"Can not follow the absolute symlink"));
    }

    std::size_t index { 1 };
    for (const luil::net::smb_operation operation : { luil::net::smb_operation::stat, luil::net::smb_operation::list })
    {
        request.operation = operation;
        const smb_response stopped { exchange(*client, sink, request, index++) };
        INFO(describe(stopped));
        CHECK(stopped.error.kind == smb_error_kind::failed);
    }
    CHECK(server.alive());
}

TEST_CASE("A server that answers with an SMB 2 dialect is refused when encryption is required", "[net][smb][android][server]")
{
    // 제안은 3.x뿐인데 서버가 2.1을 골랐다. 계정의 로그온도 보내지 않고 그만둔다.
    const negotiate_server server { 0x0210, 1 };
    collector sink {};
    const auto client { make_client(sink) };
    smb_request request { list_on(server.server(), 10s) };
    request.location.encrypt = true;
    const smb_response refused { exchange(*client, sink, request, 0) };
    INFO(describe(refused));
    CHECK(refused.error.kind == smb_error_kind::cannot_connect);
    REQUIRE(server.wait_closed(5s));
    CHECK(server.received_after_reply() == 0u);
}

TEST_CASE("A server that accepts the logon without a challenge gets no request that needs a key", "[net][smb][android][server]")
{
    // 암호를 모르는 서버가 로그온의 첫 요청을 바로 받아들인다. 세션 열쇠가 모두 0이라, 거기서 지은 열쇠로 한 암호화는 이 서버도
    // 푼다. 세션 표시에 암호화를 실으면 libsmb2는 서명 요구까지 끈다. 공유 연결 다음의 요청(경로와 내용)은 나가지 않아야 한다.
    struct logon
    {
        const char* name { "" };
        luil::net::smb_signing signing { luil::net::smb_signing::automatic };
        bool encrypt { false };
        std::uint8_t session_flags { 0 };
        smb_error_kind kind { smb_error_kind::none };
    };

    constexpr std::uint8_t encrypt_data { 4 };
    const std::vector<logon> logons {
        { "signing, the session asks for encryption", luil::net::smb_signing::automatic, false, encrypt_data, smb_error_kind::signing_failed },
        { "signing and encryption", luil::net::smb_signing::automatic, true, encrypt_data, smb_error_kind::signing_failed },
        { "encryption only", luil::net::smb_signing::follow_server, true, 0, smb_error_kind::cannot_connect },
        { "encryption only, the session asks for it", luil::net::smb_signing::follow_server, true, encrypt_data, smb_error_kind::cannot_connect },
        { "signing", luil::net::smb_signing::automatic, false, 0, smb_error_kind::signing_failed },
    };
    for (const logon& expected : logons)
    {
        INFO(expected.name);
        const negotiate_server server { 0x0300, 1, unchallenged_logon { expected.session_flags, false, std::nullopt } };
        collector sink {};
        const auto client { make_client(sink) };
        smb_request request { list_on(server.server(), 2s) };
        request.location.signing = expected.signing;
        request.location.encrypt = expected.encrypt;
        const smb_response refused { exchange(*client, sink, request, 0) };
        INFO(describe(refused));
        CHECK(refused.error.kind == expected.kind);
        CHECK(refused.entries.empty());
        REQUIRE(server.wait_closed(5s));
        CHECK(server.received_after_reply() == 0u);
        // 서명만 요구하고 세션이 암호화를 요구하지 않으면 libsmb2가 공유 연결 전에 그만둔다.
        CHECK(server.tree_connected() == (expected.encrypt || expected.session_flags != 0));
    }
}

TEST_CASE("An unsolicited oplock break does not hide a logon without a challenge", "[net][smb][android][server]")
{
    // libsmb2는 청하지 않은 통지에도 스스로 ack를 보내고, 그것이 보낸 요청의 수를 하나 올린다. 챌린지 없는 로그온이 챌린지를 거친
    // 것과 같은 수가 되어도 공유 연결 다음의 요청은 나가지 않아야 한다.
    struct logon
    {
        const char* name { "" };
        luil::net::smb_signing signing { luil::net::smb_signing::automatic };
        bool encrypt { false };
        std::uint8_t session_flags { 0 };
        smb_error_kind kind { smb_error_kind::none };
    };

    constexpr std::uint8_t encrypt_data { 4 };
    const std::vector<logon> logons {
        { "signing, the session asks for encryption", luil::net::smb_signing::automatic, false, encrypt_data, smb_error_kind::signing_failed },
        { "signing and encryption", luil::net::smb_signing::automatic, true, encrypt_data, smb_error_kind::signing_failed },
        { "encryption only", luil::net::smb_signing::follow_server, true, 0, smb_error_kind::cannot_connect },
    };
    for (const logon& expected : logons)
    {
        INFO(expected.name);
        const negotiate_server server { 0x0300, 1, unchallenged_logon { expected.session_flags, false, std::nullopt, true } };
        collector sink {};
        const auto client { make_client(sink) };
        smb_request request { list_on(server.server(), 2s) };
        request.location.signing = expected.signing;
        request.location.encrypt = expected.encrypt;
        const smb_response refused { exchange(*client, sink, request, 0) };
        INFO(describe(refused));
        CHECK(refused.error.kind == expected.kind);
        CHECK(refused.entries.empty());
        REQUIRE(server.wait_closed(5s));
        // 통지에 답한 뒤에 공유 연결의 답을 받았다. 막지 않으면 수만으로는 가릴 수 없는 자리다.
        CHECK(server.break_acknowledged());
        CHECK(server.tree_connected());
        CHECK(server.received_after_reply() == 0u);
    }
}

TEST_CASE("A logon whose second step carries no real challenge sends nothing more", "[net][smb][android][server]")
{
    // client는 보낸 요청의 수로 챌린지를 거쳤는지 본다. 그 판정은 둘째 로그온 요청이 챌린지를 풀어 열쇠를 지은 뒤에만 나간다는 데
    // 기댄다. 챌린지가 아닌 것으로 한 걸음을 더하게 해도 둘째 요청이 나가지 않아야 한다.
    struct step
    {
        const char* name { "" };
        std::vector<std::uint8_t> buffer {};
    };

    const auto ntlm_message = [](const std::uint8_t type) {
        std::vector<std::uint8_t> message { 'N', 'T', 'L', 'M', 'S', 'S', 'P', 0, type, 0, 0, 0 };
        message.resize(64, 0);
        return message;
    };
    const std::vector<step> steps {
        { "an empty buffer", {} },
        { "bytes that are not NTLM", std::vector<std::uint8_t>(64, 0x41) },
        { "a negotiate message", ntlm_message(1) },
        { "a challenge cut short", { 'N', 'T', 'L', 'M', 'S', 'S', 'P', 0, 2, 0, 0, 0 } },
        { "an authenticate message", ntlm_message(3) },
    };
    constexpr std::uint8_t encrypt_data { 4 };
    for (const step& sent : steps)
        for (const luil::net::smb_signing signing : { luil::net::smb_signing::automatic, luil::net::smb_signing::follow_server })
        {
            INFO(sent.name << ", signing " << (signing == luil::net::smb_signing::automatic));
            const negotiate_server server { 0x0300, 1, unchallenged_logon { encrypt_data, false, sent.buffer } };
            collector sink {};
            const auto client { make_client(sink) };
            smb_request request { list_on(server.server(), 2s) };
            request.location.signing = signing;
            request.location.encrypt = true;
            const smb_response refused { exchange(*client, sink, request, 0) };
            INFO(describe(refused));
            CHECK(refused.ok() == false);
            CHECK(refused.error.kind != smb_error_kind::timed_out);
            CHECK(refused.entries.empty());
            REQUIRE(server.wait_closed(5s));
            CHECK(server.logon_requests() == 1u);
            CHECK(server.tree_connected() == false);
            CHECK(server.received_after_reply() == 0u);
        }
}

TEST_CASE("A share that requires encryption is refused when the session has no keys", "[net][smb][android][server]")
{
    // 3.0의 세션이 서명도 암호화도 쓰지 않아 열쇠를 짓지 않았는데 공유가 암호화를 요구한다. 빈 열쇠로 암호화해 잇지 않는다.
    const negotiate_server server { 0x0300, 1, unchallenged_logon { 0, true, std::nullopt } };
    collector sink {};
    const auto client { make_client(sink) };
    smb_request request { list_on(server.server(), 5s) };
    REQUIRE(request.location.signing == luil::net::smb_signing::follow_server);
    REQUIRE(request.location.encrypt == false);
    const smb_response refused { exchange(*client, sink, request, 0) };
    INFO(describe(refused));
    CHECK(refused.error.kind == smb_error_kind::cannot_connect);
    CHECK(refused.error.message.find(u8"Share requires encryption") != std::u8string::npos);
    REQUIRE(server.wait_closed(5s));
    CHECK(server.tree_connected());
    CHECK(server.received_after_reply() == 0u);
}

TEST_CASE("A signed connection refuses a reply that was changed on the way", "[net][smb][android][server]")
{
    // 경로에 낀 상대가 답 하나를 고친다. 서명 표시를 지우는 것과 서명을 어긋나게 하는 것 둘 다, 로그온의 마지막 답과 읽기의 답에서
    // 본다. 바뀐 바이트는 앱에 가지 않아야 한다.
    struct change
    {
        const char* name { "" };
        std::uint16_t command { 0 };
        bool strip_flag { false };
        bool alter { false };
    };

    constexpr std::uint16_t session_setup { 1 };
    constexpr std::uint16_t read_command { 8 };
    const std::vector<change> changes {
        { "nothing", read_command, false, false },
        { "the logon loses its signature", session_setup, true, false },
        { "the logon is altered", session_setup, false, true },
        { "the data loses its signature", read_command, true, false },
        { "the data is altered", read_command, false, true },
        { "the data is altered and loses its signature", read_command, true, true },
    };
    for (const change& applied : changes)
    {
        INFO(applied.name);
        test_server server { "signing" };
        const auto tamper = [applied](std::vector<std::uint8_t>& message) {
            constexpr std::uint8_t signed_flag { 0x08 };
            const auto command { static_cast<std::uint16_t>(message[12] | (message[13] << 8u)) };
            const bool succeeded { message[8] == 0 && message[9] == 0 && message[10] == 0 && message[11] == 0 };
            if (command != applied.command || succeeded == false)
                return;
            if (applied.strip_flag)
                message[16] = static_cast<std::uint8_t>(message[16] & ~signed_flag);
            // 로그온의 답은 서명 칸을, 읽기의 답은 내용의 마지막 바이트를 바꾼다.
            if (applied.alter)
                message[command == session_setup ? 48u : message.size() - 1u] ^= 0x01u;
        };
        const wire_tap tap { server.port(), tamper };
        collector sink {};
        const auto client { make_client(sink) };
        smb_request request { list_on(tap.server(), 10s) };
        request.location.signing = luil::net::smb_location {}.signing;
        request.operation = luil::net::smb_operation::read;
        request.path = u8"big.bin";
        request.length = 4096;
        const smb_response answered { exchange(*client, sink, request, 0) };
        INFO(describe(answered));
        if (applied.strip_flag == false && applied.alter == false)
        {
            CHECK(answered.ok());
            CHECK(answered.data.size() == 4096u);
            continue;
        }
        CHECK(answered.error.kind == smb_error_kind::signing_failed);
        CHECK(answered.data.empty());
    }
}

TEST_CASE("An encrypted connection refuses a reply that is plain or was changed on the way", "[net][smb][android][server]")
{
    // 암호화한 첫 답(공유 연결)을 평문의 성공으로 바꾸거나 한 바이트를 바꾼다. 서명은 요구하지 않아, 막는 것이 암호화뿐이다.
    const bool plain { GENERATE(true, false) };
    CAPTURE(plain);
    test_server server {};
    std::uint64_t session_id { 0 };
    bool changed { false };
    const auto tamper = [&, plain](std::vector<std::uint8_t>& message) {
        if (message[0] != 0xfdu)
        {
            std::memcpy(&session_id, &message[40], sizeof(session_id));
            return;
        }
        if (std::exchange(changed, true))
            return;
        // 협상 하나와 로그온 둘 다음이라 공유 연결의 번호는 3이다.
        if (plain)
            message = smb_reply(3, 3, 1, session_id, tree_connect_body());
        else
            message.back() ^= 0x01u;
    };
    const wire_tap tap { server.port(), tamper };
    collector sink {};
    const auto client { make_client(sink) };
    smb_request request { list_on(tap.server(), 10s) };
    request.location.encrypt = true;
    const smb_response refused { exchange(*client, sink, request, 0) };
    INFO(describe(refused));
    CHECK(refused.error.kind == smb_error_kind::cannot_connect);
    CHECK(refused.entries.empty());
    // 다른 까닭(시간 초과, 어긋난 답)으로 실패한 것이 아님을 글로 본다.
    if (plain)
        CHECK(refused.error.message.starts_with(u8"Unencrypted PDU received"));
    else
        CHECK(refused.error.message.starts_with(u8"Failed to decry"));
    // 공유 연결 하나 뒤로는 아무것도 보내지 않았다.
    CHECK(tap.from_client().sealed == 1u);
}

TEST_CASE("Discovery answers once at the end of its window", "[net][smb][android][mdns]")
{
    // 같은 네트워크에 실제로 질의를 보낸다. 찾은 서버의 수는 네트워크마다 달라 보지 않고, 창 끝에 한 번 답하는 것만 본다.
    collector sink {};
    const auto client { make_client(sink) };
    std::u8string error {};
    CHECK_FALSE(static_cast<bool>(client->discover(luil::net::smb_discovery_request { 50ms }, error)));
    CHECK(error.empty() == false);
    const auto started { std::chrono::steady_clock::now() };
    const luil::net::smb_ticket ticket { client->discover(luil::net::smb_discovery_request { 600ms }, error) };
    REQUIRE(static_cast<bool>(ticket));
    REQUIRE(sink.wait_for(1, 5s));
    const smb_response found { sink.snapshot().at(0) };
    INFO(describe(found));
    CHECK(found.ticket == ticket);
    CHECK(found.operation == luil::net::smb_operation::discover);
    CHECK(found.connection == smb_connection_use::none);
    const auto elapsed { std::chrono::steady_clock::now() - started };
    CHECK(elapsed >= 550ms);
    CHECK(elapsed < 3s);
#ifdef __APPLE__
    // 시스템 DNS-SD는 네트워크가 없어도 빈 목록으로 끝난다.
    CHECK(found.ok());
#else
    // 와이파이가 꺼져 내보낼 곳이 없으면 그 사실이 오류로 온다. 그 밖에는 성공이다.
    if (luil::net::mdns_destinations().empty() == false)
        CHECK(found.ok());
#endif
}

TEST_CASE("A cancelled discovery answers at once as cancelled", "[net][smb][android][mdns]")
{
    collector sink {};
    const auto client { make_client(sink) };
    std::u8string error {};
    const luil::net::smb_ticket ticket { client->discover(luil::net::smb_discovery_request { 10s }, error) };
    REQUIRE(static_cast<bool>(ticket));
    std::this_thread::sleep_for(200ms);
    const auto cancelled_at { std::chrono::steady_clock::now() };
    client->cancel(ticket);
    REQUIRE(sink.wait_for(1, 3s));
    CHECK(sink.snapshot().at(0).error.kind == smb_error_kind::cancelled);
    CHECK(std::chrono::steady_clock::now() - cancelled_at < 1s);
}

TEST_CASE("The libsmb2 SMB build is supported and refuses a bad request before the wire", "[net][smb][android]")
{
    REQUIRE(smb_client::supported());
    collector sink {};
    const auto client { make_client(sink) };
    smb_request request { list_on(u8"nas box", 1s) };
    std::u8string error {};
    CHECK_FALSE(static_cast<bool>(client->send(request, error)));
    CHECK(error.empty() == false);
    CHECK(client->in_flight() == 0u);
}

TEST_CASE("A closed port answers cannot_connect", "[net][smb][android]")
{
    collector sink {};
    const auto client { make_client(sink) };
    std::u8string error {};
    const luil::net::smb_ticket ticket { client->send(list_on(closed_server(), 5s), error) };
    REQUIRE(static_cast<bool>(ticket));
    REQUIRE(sink.wait_for(1, 10s));
    const smb_response response { sink.snapshot().at(0) };
    CHECK(response.ticket == ticket);
    CHECK(response.error.kind == smb_error_kind::cannot_connect);
    // 열지 못한 시도도 새로 연 것으로 센다.
    CHECK(response.connection == luil::net::smb_connection_use::opened);
    // 오류 글에 암호가 들어가지 않는다.
    CHECK(response.error.message.find(u8"secret") == std::u8string::npos);
}

TEST_CASE("A server that never answers runs into the timeout", "[net][smb][android]")
{
    const silent_server server {};
    REQUIRE(server.port() != 0);
    collector sink {};
    const auto client { make_client(sink) };
    std::u8string error {};
    const auto started { std::chrono::steady_clock::now() };
    REQUIRE(static_cast<bool>(client->send(list_on(server.server(), 300ms), error)));
    REQUIRE(sink.wait_for(1, 10s));
    CHECK(sink.snapshot().at(0).error.kind == smb_error_kind::timed_out);
    CHECK(std::chrono::steady_clock::now() - started < 3s);
}

TEST_CASE("Cancelling a waiting request answers it once as cancelled", "[net][smb][android]")
{
    const silent_server server {};
    collector sink {};
    const auto client { make_client(sink, 1) };
    std::u8string error {};
    const luil::net::smb_ticket ticket { client->send(list_on(server.server(), 10s), error) };
    REQUIRE(static_cast<bool>(ticket));
    // 상한이 1이라 두 번째는 숨은 줄 없이 거절된다.
    CHECK_FALSE(static_cast<bool>(client->send(list_on(server.server(), 10s), error)));
    CHECK(client->in_flight() == 1u);
    client->cancel(ticket);
    REQUIRE(sink.wait_for(1, 5s));
    CHECK(sink.snapshot().at(0).error.kind == smb_error_kind::cancelled);
    // 모르는 표의 취소는 아무 일도 없다.
    client->cancel(luil::net::smb_ticket { 999 });
    CHECK_FALSE(sink.wait_for(2, 300ms));
}

TEST_CASE("Overlapping requests create and tear down their contexts safely", "[net][smb][android]")
{
    // 닫힌 포트는 연결이 바로 실패해, worker들이 libsmb2 문맥을 겹쳐 만들고 거둔다.
    constexpr std::size_t requests { 200 };
    constexpr std::size_t width { 8 };
    collector sink {};
    const auto client { make_client(sink, width) };
    const std::u8string server { closed_server() };
    std::size_t sent { 0 };
    const auto deadline { std::chrono::steady_clock::now() + 60s };
    while (sent < requests && std::chrono::steady_clock::now() < deadline)
    {
        std::u8string error {};
        if (static_cast<bool>(client->send(list_on(server, 5s), error)))
        {
            ++sent;
            continue;
        }
        // 포화다. 숨은 줄이 없으므로 자리가 날 때까지 기다린다.
        std::this_thread::sleep_for(1ms);
    }
    REQUIRE(sent == requests);
    REQUIRE(sink.wait_for(requests, 60s));
    for (const smb_response& response : sink.snapshot())
        CHECK(response.error.kind == smb_error_kind::cannot_connect);
}

TEST_CASE("A second stop waits for the delivery the first one is waiting for", "[net][smb][android]")
{
    // 배달이 도는 동안 두 thread가 `stop`을 부른다. 둘 다 배달이 끝난 뒤에 돌아와야 한다.
    std::atomic<bool> delivering { false };
    std::atomic<bool> delivered { false };
    luil::net::smb_client_config config {};
    config.deliver = [&delivering, &delivered](smb_response) {
        delivering = true;
        std::this_thread::sleep_for(500ms);
        delivered = true;
    };
    std::u8string error {};
    const auto client { smb_client::create(std::move(config), error) };
    REQUIRE(client != nullptr);
    REQUIRE(static_cast<bool>(client->send(list_on(closed_server(), 5s), error)));
    const auto deadline { std::chrono::steady_clock::now() + 10s };
    while (delivering == false && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(1ms);
    REQUIRE(delivering);
    bool delivered_before_first { false };
    const auto stop_first = [&client, &delivered, &delivered_before_first] {
        client->stop();
        delivered_before_first = delivered;
    };
    std::thread first { stop_first };
    std::this_thread::sleep_for(100ms);
    client->stop();
    const bool delivered_before_second { delivered };
    first.join();
    CHECK(delivered_before_first);
    CHECK(delivered_before_second);
}

TEST_CASE("Stopping answers nothing more and returns within its budget", "[net][smb][android]")
{
    const silent_server server {};
    collector sink {};
    const auto client { make_client(sink) };
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(list_on(server.server(), 10s), error)));
    REQUIRE(static_cast<bool>(client->send(list_on(server.server(), 10s), error)));
    const auto started { std::chrono::steady_clock::now() };
    client->stop();
    CHECK(std::chrono::steady_clock::now() - started < 2s);
    CHECK_FALSE(static_cast<bool>(client->send(list_on(server.server(), 10s), error)));
    CHECK_FALSE(sink.wait_for(1, 300ms));
    client->stop();
}

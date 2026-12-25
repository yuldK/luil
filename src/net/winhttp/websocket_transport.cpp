#include "net/websocket_transport.h"

#include "net/winhttp/http_url.h"
#include "net/winhttp/winhttp_error.h"
#include "net/winhttp/winhttp_handle.h"
#include "net/winhttp/winhttp_session.h"
#include "win32/utf8.h"
#include <windows.h>
#include <winhttp.h>

#include <array>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <utility>

namespace luil::net {
    namespace {
        // 비동기 손잡이 하나와, 그 위에서 진행 중인 작업의 결말이다.
        //
        // 전송의 공개 함수는 끝날 때까지 막히지만 WinHTTP의 동기 손잡이를 쓰지 않는다. 막힌 동기 호출을 깨우는 길은
        // 다른 thread에서 그 손잡이를 닫는 것뿐인데, WinHTTP는 호출이 쓰는 중인 손잡이를 닫지 말라고 정한다. 비동기
        // 호출은 곧 돌아오므로 그동안만 손잡이를 빌리고(`winhttp_handle`), 결말은 여기서 기다린다.
        //  - 기다림은 그 작업의 완료 알림이나 `HANDLE_CLOSING`에서만 끝난다. 그래서 돌아온 뒤에는 WinHTTP가 부르는
        //    쪽의 버퍼를 보지 않는다.
        //  - WinHTTP가 이 주소를 문맥으로 쥐므로, 마지막 알림인 `HANDLE_CLOSING`까지 스스로를 붙든다.
        class async_channel : public std::enable_shared_from_this<async_channel>
        {
        public:
            // 한 손잡이 위에 받는 쪽과 보내는 쪽이 하나씩 함께 설 수 있다.
            struct operation
            {
                bool done { false };
                DWORD error { NO_ERROR };
                WINHTTP_WEB_SOCKET_STATUS status {};
            };

            winhttp_handle handle {};
            operation incoming {};
            operation outgoing {};

            // 손잡이에 문맥을 박기 전에 부른다. 이 뒤로는 `HANDLE_CLOSING`이나 `forget`이 짝이다.
            [[nodiscard]] DWORD_PTR watch()
            {
                const std::scoped_lock lock { guard_ };
                self_ = shared_from_this();
                watched_ = true;
                return reinterpret_cast<DWORD_PTR>(this);
            }

            // 문맥을 박은 손잡이가 서지 않았거나 닫혔다.
            void forget() noexcept
            {
                std::shared_ptr<async_channel> released {};
                const std::scoped_lock lock { guard_ };
                released = std::move(self_);
                watched_ = false;
                changed_.notify_all();
            }

            // 작업 하나를 걸고 끝날 때까지 기다린다. `start`는 빌린 손잡이로 WinHTTP를 한 번 부르고 오류 코드를 준다.
            template<typename function>
            [[nodiscard]] DWORD run(operation& target, const function& start)
            {
                {
                    const std::scoped_lock lock { guard_ };
                    target = {};
                }
                {
                    const winhttp_handle::use borrowed { handle.borrow() };
                    if (borrowed.get() == nullptr)
                        return ERROR_WINHTTP_OPERATION_CANCELLED;
                    const DWORD code { start(borrowed.get()) };
                    if (code != NO_ERROR && code != ERROR_IO_PENDING)
                        return code;
                }

                std::unique_lock lock { guard_ };
                changed_.wait(lock, [&] { return target.done || watched_ == false; });
                return target.done ? target.error : ERROR_WINHTTP_OPERATION_CANCELLED;
            }

            void finish(operation& target, const DWORD error, const WINHTTP_WEB_SOCKET_STATUS& status = {}) noexcept
            {
                const std::scoped_lock lock { guard_ };
                target = { .done = true, .error = error, .status = status };
                changed_.notify_all();
            }

            void wait_closed()
            {
                std::unique_lock lock { guard_ };
                changed_.wait(lock, [this] { return watched_ == false; });
            }

        private:
            std::mutex guard_ {};
            std::condition_variable changed_ {};
            bool watched_ { false };
            std::shared_ptr<async_channel> self_ {};
        };

        void finish_failed(async_channel& channel, const void* information, const DWORD length) noexcept
        {
            // WebSocket 손잡이의 오류는 어느 작업인지를 뒤에 덧붙인 더 큰 값으로 온다.
            if (information != nullptr && length >= sizeof(WINHTTP_WEB_SOCKET_ASYNC_RESULT))
            {
                const auto& result { *static_cast<const WINHTTP_WEB_SOCKET_ASYNC_RESULT*>(information) };
                channel.finish(result.Operation == WINHTTP_WEB_SOCKET_RECEIVE_OPERATION ? channel.incoming : channel.outgoing, result.AsyncResult.dwError);
                return;
            }
            // 요청 손잡이에는 작업이 하나씩만 서므로 어느 쪽인지 가리지 않고 둘 다 끝낸다. 한쪽을 잘못 고르면 기다리는
            // 쪽이 영영 돌아오지 않는다.
            const bool described { information != nullptr && length >= sizeof(WINHTTP_ASYNC_RESULT) };
            const DWORD error { described ? static_cast<const WINHTTP_ASYNC_RESULT*>(information)->dwError : ERROR_WINHTTP_INTERNAL_ERROR };
            channel.finish(channel.incoming, error);
            channel.finish(channel.outgoing, error);
        }

        void CALLBACK status_callback(HINTERNET, const DWORD_PTR context, const DWORD status, LPVOID information, const DWORD length)
        {
            // 세션·연결 손잡이의 알림이다 (문맥을 박지 않았다).
            if (context == 0)
                return;

            // 알림을 다루는 동안 붙든다. `HANDLE_CLOSING`이 마지막 참조를 놓게 한다.
            const std::shared_ptr<async_channel> channel { reinterpret_cast<async_channel*>(context)->shared_from_this() };
            switch (status)
            {
            case WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE:
            case WINHTTP_CALLBACK_STATUS_WRITE_COMPLETE:
            case WINHTTP_CALLBACK_STATUS_SHUTDOWN_COMPLETE:
                channel->finish(channel->outgoing, NO_ERROR);
                return;
            case WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE:
                channel->finish(channel->incoming, NO_ERROR);
                return;
            case WINHTTP_CALLBACK_STATUS_READ_COMPLETE:
                if (information == nullptr || length < sizeof(WINHTTP_WEB_SOCKET_STATUS))
                    channel->finish(channel->incoming, ERROR_WINHTTP_INTERNAL_ERROR);
                else
                    channel->finish(channel->incoming, NO_ERROR, *static_cast<const WINHTTP_WEB_SOCKET_STATUS*>(information));
                return;
            case WINHTTP_CALLBACK_STATUS_REQUEST_ERROR:
                finish_failed(*channel, information, length);
                return;
            case WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING:
                channel->forget();
                return;
            default:
                return;
            }
        }

        class winhttp_websocket final : public websocket_transport
        {
        public:
            // 요청과 WebSocket 손잡이가 다 닫힌 것을 본 뒤에 그 부모를 닫는다. 부모가 먼저 닫히면 진행 중인 자식의 결말을
            // 믿을 수 없다.
            ~winhttp_websocket() override
            {
                shutdown();
                request_->wait_closed();
                socket_->wait_closed();
                for (const HINTERNET parent : { connection_, session_ })
                    if (parent != nullptr)
                        (void)WinHttpCloseHandle(parent);
            }

            bool open(const websocket_request& request, std::size_t, http_error& error) override
            {
                auto url { request.url };
                url.replace(0, url.starts_with(u8"wss:") ? 3 : 2, url.starts_with(u8"wss:") ? u8"https" : u8"http");
                const auto parsed { parse_http_url(url, error) };
                if (parsed.has_value() == false)
                    return false;
                session_ = open_winhttp_session(L"luil", request.use_system_proxy, WINHTTP_FLAG_ASYNC);
                if (session_ == nullptr)
                    return fail(error);
                // WebSocket의 닫기 완료는 `ALL_COMPLETIONS`에 들어 있지 않다.
                constexpr DWORD notifications { WINHTTP_CALLBACK_FLAG_ALL_COMPLETIONS | WINHTTP_CALLBACK_STATUS_SHUTDOWN_COMPLETE | WINHTTP_CALLBACK_FLAG_HANDLES };
                if (WinHttpSetStatusCallback(session_, status_callback, notifications, 0) == WINHTTP_INVALID_STATUS_CALLBACK)
                    return fail(error);
                const auto timeout { static_cast<int>(request.connect_timeout.count()) };
                (void)WinHttpSetTimeouts(session_, timeout, timeout, timeout, timeout);
                connection_ = WinHttpConnect(session_, parsed->host.c_str(), parsed->port, 0);
                if (connection_ == nullptr)
                    return fail(error);
                if (open_request(request, *parsed, error) == false)
                    return false;

                const auto context { reinterpret_cast<DWORD_PTR>(request_.get()) };
                const auto start_sending = [context](const HINTERNET handle) {
                    return WinHttpSendRequest(handle, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, context) != FALSE ? NO_ERROR : GetLastError();
                };
                const DWORD sent { request_->run(request_->outgoing, start_sending) };
                if (sent != NO_ERROR)
                    return fail(error, sent);
                const auto start_receiving = [](const HINTERNET handle) {
                    return WinHttpReceiveResponse(handle, nullptr) != FALSE ? NO_ERROR : GetLastError();
                };
                const DWORD answered { request_->run(request_->incoming, start_receiving) };
                if (answered != NO_ERROR)
                    return fail(error, answered);
                return complete_upgrade(error);
            }

            std::u8string subprotocol() const override
            {
                return subprotocol_;
            }

            bool receive(websocket_packet& packet, const std::size_t limit, http_error& error) override
            {
                std::array<std::uint8_t, 16384> buffer {};
                // 비동기 손잡이는 이 둘을 채우지 않는다. 크기와 종류는 완료 알림이 준다.
                DWORD unused_read {};
                WINHTTP_WEB_SOCKET_BUFFER_TYPE unused_type {};
                const auto start = [&](const HINTERNET handle) {
                    return WinHttpWebSocketReceive(handle, buffer.data(), static_cast<DWORD>(buffer.size()), &unused_read, &unused_type);
                };
                const DWORD code { socket_->run(socket_->incoming, start) };
                if (code != NO_ERROR)
                    return fail_opened(error, code);
                const DWORD read { socket_->incoming.status.dwBytesTransferred };
                const WINHTTP_WEB_SOCKET_BUFFER_TYPE type { socket_->incoming.status.eBufferType };
                if (type == WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE)
                {
                    const winhttp_handle::use borrowed { socket_->handle.borrow() };
                    if (borrowed.get() == nullptr)
                        return fail_opened(error, ERROR_WINHTTP_OPERATION_CANCELLED);
                    USHORT status {};
                    DWORD length {};
                    const auto queried { WinHttpWebSocketQueryCloseStatus(borrowed.get(), &status, buffer.data(), 123, &length) };
                    if (queried != NO_ERROR)
                        return fail_opened(error, queried);
                    packet.closed = true;
                    packet.code = status;
                    packet.bytes.assign(buffer.begin(), buffer.begin() + length);
                    return true;
                }
                if (read > limit)
                {
                    error = { .kind = http_error_kind::body_too_large, .message = u8"WebSocket message exceeds its limit." };
                    return false;
                }
                packet.text = type == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE || type == WINHTTP_WEB_SOCKET_UTF8_FRAGMENT_BUFFER_TYPE;
                packet.final = type == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE || type == WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE;
                packet.bytes.assign(buffer.begin(), buffer.begin() + read);
                return true;
            }

            bool send(const std::span<const std::uint8_t> bytes, const bool text, http_error& error) override
            {
                const std::scoped_lock lock { send_mutex_ };
                const auto type { text ? WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE : WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE };
                const auto start = [&](const HINTERNET handle) {
                    return WinHttpWebSocketSend(handle, type, const_cast<std::uint8_t*>(bytes.data()), static_cast<DWORD>(bytes.size()));
                };
                const DWORD code { socket_->run(socket_->outgoing, start) };
                return code == NO_ERROR || fail_opened(error, code);
            }

            bool close(const std::uint16_t code, const std::u8string_view reason, http_error& error) override
            {
                const std::scoped_lock lock { send_mutex_ };
                const auto start = [&](const HINTERNET handle) {
                    return WinHttpWebSocketShutdown(handle, code, const_cast<char8_t*>(reason.data()), static_cast<DWORD>(reason.size()));
                };
                const DWORD result { socket_->run(socket_->outgoing, start) };
                return result == NO_ERROR || fail_opened(error, result);
            }

            void shutdown() noexcept override
            {
                socket_->handle.close();
                request_->handle.close();
            }

        private:
            // 요청 손잡이를 열어 보내기 직전까지 꾸민다.
            bool open_request(const websocket_request& request, const parsed_url& target, http_error& error)
            {
                const HINTERNET opened { WinHttpOpenRequest(connection_, L"GET", target.target.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, target.secure ? WINHTTP_FLAG_SECURE : 0) };
                if (opened == nullptr)
                    return fail(error);
                DWORD_PTR context { request_->watch() };
                if (WinHttpSetOption(opened, WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof(context)) == FALSE)
                {
                    const DWORD code { GetLastError() };
                    request_->forget();
                    (void)WinHttpCloseHandle(opened);
                    return fail(error, code);
                }

                const winhttp_handle::use borrowed { request_->handle.attach(opened) };
                if (request.use_system_proxy == false)
                    connect_winhttp_request_directly(opened);
                DWORD redirects { WINHTTP_OPTION_REDIRECT_POLICY_NEVER };
                if (add_headers(opened, request.headers, error) == false)
                    return false;
                if (restrict_winhttp_request(opened, request.use_integrated_authentication) == false
                    || WinHttpSetOption(opened, WINHTTP_OPTION_REDIRECT_POLICY, &redirects, sizeof(redirects)) == FALSE
                    || WinHttpSetOption(opened, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr, 0) == FALSE)
                    return fail(error);
                return true;
            }

            // 서버의 답을 보고 WebSocket 손잡이를 연다.
            bool complete_upgrade(http_error& error)
            {
                const winhttp_handle::use borrowed { request_->handle.borrow() };
                const HINTERNET request { borrowed.get() };
                if (request == nullptr)
                    return fail(error, ERROR_WINHTTP_OPERATION_CANCELLED);
                DWORD status {};
                DWORD size { sizeof(status) };
                if (WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX) == FALSE || status != 101)
                {
                    error = { .kind = http_error_kind::cannot_connect, .message = u8"WebSocket upgrade was rejected." };
                    return false;
                }
                if (read_subprotocol(request, error) == false)
                    return false;
                // 열린 뒤의 수신은 다음 메시지까지 기다려야 하므로 받기 시한을 없앤다. WebSocket 핸들은 이 옵션을
                // 받지 않아(ERROR_WINHTTP_INCORRECT_HANDLE_TYPE) upgrade 전의 request 핸들에 걸고 그 값을 물려받게 한다.
                DWORD idle_timeout { 0 };
                if (WinHttpSetOption(request, WINHTTP_OPTION_RECEIVE_TIMEOUT, &idle_timeout, sizeof(idle_timeout)) == FALSE)
                    return fail(error);
                const HINTERNET opened { WinHttpWebSocketCompleteUpgrade(request, socket_->watch()) };
                if (opened == nullptr)
                {
                    const DWORD code { GetLastError() };
                    socket_->forget();
                    return fail(error, code);
                }
                // 그 사이 `shutdown`이 지나갔으면 여기서 돌려주는 순간 닫히고, 다음 `receive`가 취소로 끝난다.
                (void)socket_->handle.attach(opened);
                return true;
            }

            static bool add_headers(const HINTERNET handle, const std::vector<http_header>& headers, http_error& error)
            {
                std::u8string text {};
                for (const http_header& header : headers)
                {
                    text += header.name;
                    text += u8": ";
                    text += header.value;
                    text += u8"\r\n";
                }
                const auto wide { win32::utf8_to_utf16(text) };
                if (wide.value.has_value() == false)
                    return fail(error, wide.error.has_value() ? wide.error->native_error : 0ul);
                // 앱의 `User-Agent`는 세션의 것을 갈아 끼운다.
                return add_winhttp_request_headers(handle, *wide.value) || fail(error);
            }

            // 답에 `Sec-WebSocket-Protocol`이 없으면 빈 글로 둔다. 여러 줄이면 쉼표로 이어, 청한 것 하나와
            // 같지 않게 한다.
            bool read_subprotocol(const HINTERNET handle, http_error& error)
            {
                subprotocol_.clear();
                for (DWORD index { 0 };;)
                {
                    std::array<wchar_t, 512> value {};
                    DWORD size { static_cast<DWORD>(value.size() * sizeof(wchar_t)) };
                    if (WinHttpQueryHeaders(handle, WINHTTP_QUERY_CUSTOM, L"Sec-WebSocket-Protocol", value.data(), &size, &index) == FALSE)
                    {
                        const auto code { GetLastError() };
                        return code == ERROR_WINHTTP_HEADER_NOT_FOUND || fail(error, code);
                    }
                    const auto narrow { win32::utf16_to_utf8({ value.data(), size / sizeof(wchar_t) }) };
                    if (narrow.value.has_value() == false)
                        return fail(error, narrow.error.has_value() ? narrow.error->native_error : 0ul);
                    if (subprotocol_.empty() == false)
                        subprotocol_ += u8", ";
                    subprotocol_ += *narrow.value;
                }
            }

            // 여는 중의 실패다.
            static bool fail(http_error& error, const DWORD code = GetLastError())
            {
                error = make_winhttp_websocket_error(code, websocket_phase::opening);
                return false;
            }

            // 열린 뒤의 실패다. 받기에는 시한을 걸지 않으므로(`complete_upgrade`) 여기 오는 시한 초과는 우리가 건
            // 값을 넘긴 것이 아니다. 답 없는 상대를 TCP가 포기한 때 이 코드가 온다면 상대가 답을 멈춘 것으로 알린다. 실제로 어떤 코드가
            // 오는지는 확인하지 못했다.
            static bool fail_opened(http_error& error, const DWORD code)
            {
                error = make_winhttp_websocket_error(code, websocket_phase::opened);
                return false;
            }

            // 이 둘은 `open`을 부르는 thread만 만지고, 소멸자는 그 thread가 끝난 뒤에 닫는다.
            HINTERNET session_ { nullptr };
            HINTERNET connection_ { nullptr };
            const std::shared_ptr<async_channel> request_ { std::make_shared<async_channel>() };
            const std::shared_ptr<async_channel> socket_ { std::make_shared<async_channel>() };
            std::mutex send_mutex_ {};
            std::u8string subprotocol_ {};
        };
    }

    std::unique_ptr<websocket_transport> make_websocket_transport()
    {
        return std::make_unique<winhttp_websocket>();
    }
}

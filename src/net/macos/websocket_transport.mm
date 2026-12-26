#include "net/websocket_transport.h"

#include "macos/macos_text.h"
#include "net/http_request_rules.h"
#include "net/macos/websocket_keepalive.h"

#import <Foundation/Foundation.h>

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

#include <sys/errno.h>

// NSURLSessionWebSocketTask 위의 전송이다. 전송의 단위가 메시지라(`websocket_packet`) 메시지를 주고받는 이 API가
// 맞는다 — 조각 재조립·ping/pong·Close 응답·mask는 시스템이 한다.
//  - 조각은 시스템이 모아 온다. 그래서 받는 packet은 늘 `final`이다.
//  - 상대의 Close에는 시스템이 같은 코드로 곧 답한다. 우리가 뒤이어 부르는 `close`는 이미 접힌 task에 닿아
//    아무 일도 하지 않는다.
//  - **우리가 먼저 닫으면 상대의 답을 기다리지 않는다.** `cancelWithCloseCode:`는 Close를 보내고 곧 task를
//    접으며, 그 뒤의 받기는 우리가 보낸 코드로 끝난다. 그래서 macOS의 로컬 닫기는 상대가 답하지 않아도 깨끗한
//    닫기(보낸 코드, 오류 없음)로 끝나고 `close_timeout`에 걸리지 않는다 (Windows는 답을 기다린다).
//  - 시스템은 ping을 스스로 보내지 않는다. 경로가 말없이 사라진 연결을 알아채려고 받기를 기다리는 thread가 침묵을 재고
//    ping을 보낸다 (websocket_keepalive.h). 타이머를 두지 않아 닫힌 뒤에 도는 것이 없다.
//  - 상한을 넘는 메시지는 받기가 `EMSGSIZE`로 실패한다 (`body_too_large`). 닫기 코드보다 이 실패를 먼저 본다 —
//    시스템이 task에 1009를 적어도 상대가 닫은 것이 아니다.
//  - 규칙을 어긴 frame과 UTF-8이 아닌 텍스트에는 시스템이 상대에게 1002를 보내고 받기를 `EPROTO`로 끝낸다. task에는 코드를
//    적지 않고 둘을 가르는 것도 남기지 않는다. 그래서 둘 다 1006과 `system_error`다.
namespace luil::net {
    namespace {
        // 상대가 닫았는데 코드가 아직 task에 적히지 않았을 때 task가 끝나기를 기다리는 상한이다.
        constexpr std::chrono::milliseconds close_settle_wait { 500 };
        // 연결 뒤의 쉼에 시스템 시한이 걸리지 않게 하는 값이다. 연결 상한은 `open`이 직접 잰다.
        constexpr NSTimeInterval unlimited_seconds { 365.0 * 24.0 * 60.0 * 60.0 };

        // task와 delegate가 함께 보는 상태다. 완료 callback이 전송보다 오래 살 수 있어 공유로 든다.
        struct socket_state
        {
            std::mutex mutex {};
            std::condition_variable changed {};
            bool opened { false };
            bool completed { false };
            bool stopped { false };
            // 시스템에 맡긴 메시지가 아직 다 나가지 않았다.
            bool sending { false };
            // 우리 ping의 답이 마지막으로 온 시각이다.
            std::chrono::steady_clock::time_point ponged {};
            NSError* failure { nil };
            // 서버가 upgrade 답에서 고른 subprotocol이다. 고르지 않았으면 비어 있다.
            std::u8string subprotocol {};
        };

        // 받기·보내기 하나의 결말이다.
        struct operation
        {
            bool done { false };
            NSURLSessionWebSocketMessage* message { nil };
            NSError* error { nil };
        };

        // 받기 하나의 기다림이 끝난 까닭이다. `silent`는 상대가 ping에도 답하지 않은 것이다.
        enum class receive_end
        {
            done,
            stopped,
            silent,
        };
    }
}

// 열림과 끝남을 상태에 적고 인증 요구에 답한다. 그 밖의 사건은 task가 직접 답한다.
@interface LuilWebSocketDelegate : NSObject <NSURLSessionWebSocketDelegate>
- (instancetype)initWithState:(std::shared_ptr<luil::net::socket_state>)state integratedAuthentication:(BOOL)integrated;
@end

@implementation LuilWebSocketDelegate {
    std::shared_ptr<luil::net::socket_state> _state;
    BOOL _integratedAuthentication;
}

- (instancetype)initWithState:(std::shared_ptr<luil::net::socket_state>)state integratedAuthentication:(BOOL)integrated
{
    self = [super init];
    if (self != nil)
    {
        _state = std::move(state);
        _integratedAuthentication = integrated;
    }
    return self;
}

- (void)URLSession:(NSURLSession*)session webSocketTask:(NSURLSessionWebSocketTask*)task didOpenWithProtocol:(NSString*)protocol
{
    static_cast<void>(session);
    static_cast<void>(task);
    {
        const std::scoped_lock lock { _state->mutex };
        _state->subprotocol = luil::macos::from_ns_string(protocol);
        _state->opened = true;
    }
    _state->changed.notify_all();
}

// upgrade의 3xx는 따라가지 않는다. 따라가면 앱의 헤더가 앱이 지정하지 않은 서버로 나가고, 다른 전송과 연결 결과가
// 갈린다. nil로 답하면 그 3xx가 task의 답이 되어 `open`이 거절로 읽는다.
- (void)URLSession:(NSURLSession*)session
                          task:(NSURLSessionTask*)task
    willPerformHTTPRedirection:(NSHTTPURLResponse*)response
                    newRequest:(NSURLRequest*)request
             completionHandler:(void (^)(NSURLRequest*))completionHandler
{
    static_cast<void>(session);
    static_cast<void>(task);
    static_cast<void>(response);
    static_cast<void>(request);
    completionHandler(nil);
}

// 로그인 신원으로 답할 수 있는 요구는 앱이 켜지 않았으면 거절한다. HTTP client(macos_http_client.mm)와 같은 규칙이다.
//  - 거절한 요구의 401·407은 101이 아닌 답이라 `open`이 거절로 읽는다.
//  - 서버 인증서 검증을 비롯한 나머지 요구는 기본 처리다.
- (void)answerChallenge:(NSURLAuthenticationChallenge*)challenge
      completionHandler:(void (^)(NSURLSessionAuthChallengeDisposition, NSURLCredential*))completionHandler
{
    NSString* const method { challenge.protectionSpace.authenticationMethod };
    const bool integrated { [method isEqualToString:NSURLAuthenticationMethodNTLM] == YES || [method isEqualToString:NSURLAuthenticationMethodNegotiate] == YES };
    if (integrated && _integratedAuthentication == NO)
        completionHandler(NSURLSessionAuthChallengeRejectProtectionSpace, nil);
    else
        completionHandler(NSURLSessionAuthChallengePerformDefaultHandling, nil);
}

// NTLM·Negotiate는 세션 단위의 요구라 이쪽으로 온다.
- (void)URLSession:(NSURLSession*)session
    didReceiveChallenge:(NSURLAuthenticationChallenge*)challenge
      completionHandler:(void (^)(NSURLSessionAuthChallengeDisposition, NSURLCredential*))completionHandler
{
    static_cast<void>(session);
    [self answerChallenge:challenge completionHandler:completionHandler];
}

- (void)URLSession:(NSURLSession*)session
                   task:(NSURLSessionTask*)task
    didReceiveChallenge:(NSURLAuthenticationChallenge*)challenge
      completionHandler:(void (^)(NSURLSessionAuthChallengeDisposition, NSURLCredential*))completionHandler
{
    static_cast<void>(session);
    static_cast<void>(task);
    [self answerChallenge:challenge completionHandler:completionHandler];
}

- (void)URLSession:(NSURLSession*)session task:(NSURLSessionTask*)task didCompleteWithError:(NSError*)error
{
    static_cast<void>(session);
    static_cast<void>(task);
    {
        const std::scoped_lock lock { _state->mutex };
        _state->completed = true;
        _state->failure = error;
    }
    _state->changed.notify_all();
}

@end

namespace luil::net {
    namespace {
        [[nodiscard]] http_error native_failure(const std::u8string_view message, NSError* const error)
        {
            http_error failure { .kind = http_error_kind::system_error, .message = std::u8string { message } };
            if (error == nil)
                return failure;
            failure.native_error = static_cast<unsigned long>(error.code);
            failure.message += u8" (";
            failure.message += macos::from_ns_string(error.domain);
            failure.message += u8"=";
            failure.message += macos::widen(std::to_string(static_cast<long long>(error.code)));
            failure.message += u8")";
            return failure;
        }

        class macos_websocket final : public websocket_transport
        {
        public:
            macos_websocket()
                : state_ { std::make_shared<socket_state>() }
            {
            }

            macos_websocket(const macos_websocket&) = delete;
            macos_websocket& operator=(const macos_websocket&) = delete;

            ~macos_websocket() override
            {
                shutdown();
                @autoreleasepool
                {
                    // 세션은 무효가 될 때까지 delegate를 붙잡는다. 닫아야 둘 다 풀린다.
                    [session_ invalidateAndCancel];
                    session_ = nil;
                    task_ = nil;
                }
            }

            bool open(const websocket_request& request, const std::size_t limit, http_error& error) override
            {
                @autoreleasepool
                {
                    // URL은 websocket_client가 이미 ASCII로 걸렀다.
                    NSString* const text { macos::make_ns_string(request.url) };
                    NSURL* const url { text == nil ? nil : [NSURL URLWithString:text] };
                    if (url == nil || url.host == nil)
                    {
                        error = { .kind = http_error_kind::invalid_url, .message = u8"NSURL could not read the WebSocket URL." };
                        return false;
                    }

                    NSURLSessionConfiguration* const settings { [NSURLSessionConfiguration ephemeralSessionConfiguration] };
                    settings.URLCache = nil;
                    settings.HTTPCookieStorage = nil;
                    settings.HTTPShouldSetCookies = NO;
                    settings.URLCredentialStorage = nil;
                    settings.waitsForConnectivity = NO;
                    settings.timeoutIntervalForResource = unlimited_seconds;
                    // 빈 사전은 "proxy 없음"이다. nil(기본값)이면 시스템 설정을 따른다.
                    if (request.use_system_proxy == false)
                        settings.connectionProxyDictionary = @{};
                    NSOperationQueue* const queue { [[NSOperationQueue alloc] init] };
                    queue.maxConcurrentOperationCount = 1;
                    queue.name = @"luil-websocket-delegate";
                    LuilWebSocketDelegate* const delegate { [[LuilWebSocketDelegate alloc] initWithState:state_ integratedAuthentication:request.use_integrated_authentication ? YES : NO] };

                    NSMutableURLRequest* const upgrade { [NSMutableURLRequest requestWithURL:url cachePolicy:NSURLRequestReloadIgnoringLocalCacheData timeoutInterval:unlimited_seconds] };
                    [upgrade setValue:@"luil" forHTTPHeaderField:@"User-Agent"];
                    // 공용 검사를 지난 헤더다. subprotocol 줄도 여기에 들어 있고, 앱의 `User-Agent`는 위의 것을 갈아 끼운다.
                    for (const http_header& header : request.headers)
                    {
                        NSString* const name { macos::make_ns_string(header.name) };
                        NSString* const value { macos::make_ns_string(header.value) };
                        if (name == nil || value == nil)
                        {
                            error = { .kind = http_error_kind::invalid_header, .message = u8"A request header is not valid UTF-8." };
                            return false;
                        }
                        [upgrade setValue:value forHTTPHeaderField:name];
                    }

                    NSURLSessionWebSocketTask* task { nil };
                    {
                        const std::scoped_lock lock { state_->mutex };
                        if (state_->stopped)
                            return stopped(error);
                        session_ = [NSURLSession sessionWithConfiguration:settings delegate:delegate delegateQueue:queue];
                        task_ = [session_ webSocketTaskWithRequest:upgrade];
                        task = task_;
                    }
                    if (task == nil)
                        return native(error, u8"NSURLSession could not create a WebSocket task.", nil);
                    // 시스템의 기본 상한은 1 MiB다. 앱의 상한을 그대로 건다 (`websocket_client`가 64 MiB 아래로 막았다).
                    task.maximumMessageSize = static_cast<NSInteger>(limit);
                    [task resume];

                    // 연결 상한은 여기서 잰다. 요청의 시한은 연결 뒤의 쉼에도 걸리므로 걸지 않는다.
                    std::unique_lock lock { state_->mutex };
                    const bool settled { state_->changed.wait_for(lock, request.connect_timeout, [this] { return state_->opened || state_->completed || state_->stopped; }) };
                    if (state_->stopped)
                        return stopped(error);
                    if (state_->opened)
                        return true;
                    if (settled == false)
                    {
                        lock.unlock();
                        [task cancel];
                        error = { .kind = http_error_kind::timed_out, .message = u8"The WebSocket connection timed out." };
                        return false;
                    }
                    NSError* const failure { state_->failure };
                    lock.unlock();
                    // 101이 아닌 답이 왔으면 서버가 upgrade를 거절한 것이다 (Windows와 같은 갈래다).
                    if ([task.response isKindOfClass:[NSHTTPURLResponse class]] && static_cast<NSHTTPURLResponse*>(task.response).statusCode != 101)
                    {
                        error = { .kind = http_error_kind::cannot_connect, .message = u8"WebSocket upgrade was rejected." };
                        return false;
                    }
                    // 청하지 않은 subprotocol을 고른 101은 시스템이 먼저 거절해 `opened`에 닿지 않는다. 공용 판정과 같은 오류로 알린다.
                    if ([task.response isKindOfClass:[NSHTTPURLResponse class]]
                        && websocket_subprotocol_accepted(request.subprotocols, macos::from_ns_string([static_cast<NSHTTPURLResponse*>(task.response) valueForHTTPHeaderField:@"Sec-WebSocket-Protocol"])) == false)
                    {
                        error = { .kind = http_error_kind::cannot_connect, .message = u8"WebSocket server chose a subprotocol that was not requested." };
                        return false;
                    }
                    return native(error, u8"NSURLSession WebSocket connection failed.", failure);
                }
            }

            [[nodiscard]] std::u8string subprotocol() const override
            {
                const std::scoped_lock lock { state_->mutex };
                return state_->subprotocol;
            }

            bool receive(websocket_packet& packet, const std::size_t limit, http_error& error) override
            {
                @autoreleasepool
                {
                    NSURLSessionWebSocketTask* const task { live_task() };
                    if (task == nil)
                        return stopped(error);
                    const auto pending { std::make_shared<operation>() };
                    const std::shared_ptr<socket_state> state { state_ };
                    [task receiveMessageWithCompletionHandler:^(NSURLSessionWebSocketMessage* message, NSError* failure) {
                        {
                            const std::scoped_lock lock { state->mutex };
                            pending->done = true;
                            pending->message = message;
                            pending->error = failure;
                        }
                        state->changed.notify_all();
                    }];
                    switch (wait_for_message(task, *pending))
                    {
                    case receive_end::done:
                        break;
                    case receive_end::stopped:
                        return stopped(error);
                    case receive_end::silent:
                        [task cancel];
                        error = { .kind = http_error_kind::timed_out, .message = u8"The WebSocket peer stopped responding." };
                        return false;
                    }

                    if (pending->message != nil)
                        return unpack(pending->message, packet, limit, error);
                    return closed_or_failed(task, pending->error, packet, error);
                }
            }

            bool send(const std::span<const std::uint8_t> bytes, const bool text, http_error& error) override
            {
                @autoreleasepool
                {
                    NSURLSessionWebSocketTask* const task { live_task() };
                    if (task == nil)
                        return stopped(error);
                    NSURLSessionWebSocketMessage* message { nil };
                    if (text)
                    {
                        // websocket_client가 이미 UTF-8을 확인했다.
                        NSString* const string { [[NSString alloc] initWithBytes:bytes.data() length:bytes.size() encoding:NSUTF8StringEncoding] };
                        if (string == nil)
                        {
                            error = { .kind = http_error_kind::system_error, .message = u8"WebSocket text is not valid UTF-8." };
                            return false;
                        }
                        message = [[NSURLSessionWebSocketMessage alloc] initWithString:string];
                    }
                    else
                    {
                        message = [[NSURLSessionWebSocketMessage alloc] initWithData:[NSData dataWithBytes:bytes.data() length:bytes.size()]];
                    }

                    const auto pending { std::make_shared<operation>() };
                    const std::shared_ptr<socket_state> state { state_ };
                    {
                        const std::scoped_lock lock { state_->mutex };
                        state_->sending = true;
                    }
                    [task sendMessage:message completionHandler:^(NSError* failure) {
                        {
                            const std::scoped_lock lock { state->mutex };
                            state->sending = false;
                            pending->done = true;
                            pending->error = failure;
                        }
                        state->changed.notify_all();
                    }];
                    if (wait(*pending) == false)
                        return stopped(error);
                    if (pending->error != nil)
                        return native(error, u8"NSURLSession WebSocket send failed.", pending->error);
                    return true;
                }
            }

            bool close(const std::uint16_t code, const std::u8string_view reason, http_error& error) override
            {
                @autoreleasepool
                {
                    NSURLSessionWebSocketTask* const task { live_task() };
                    if (task == nil)
                        return stopped(error);
                    NSData* const payload { reason.empty() ? nil : [NSData dataWithBytes:reason.data() length:reason.size()] };
                    [task cancelWithCloseCode:static_cast<NSURLSessionWebSocketCloseCode>(code) reason:payload];
                    return true;
                }
            }

            void shutdown() noexcept override
            {
                NSURLSessionWebSocketTask* task { nil };
                {
                    const std::scoped_lock lock { state_->mutex };
                    state_->stopped = true;
                    task = task_;
                }
                state_->changed.notify_all();
                @autoreleasepool
                {
                    [task cancel];
                }
            }

        private:
            [[nodiscard]] NSURLSessionWebSocketTask* live_task()
            {
                const std::scoped_lock lock { state_->mutex };
                return state_->stopped ? nil : task_;
            }

            // 결말이 오거나 `shutdown`이 깨울 때까지 기다린다. 깨워졌으면 거짓이다.
            [[nodiscard]] bool wait(const operation& pending)
            {
                std::unique_lock lock { state_->mutex };
                state_->changed.wait(lock, [&] { return pending.done || state_->stopped; });
                return pending.done && state_->stopped == false;
            }

            // 받기의 결말을 기다리며 침묵을 잰다. 받기를 기다리는 동안만 재므로 앱이 받은 것을 처리하느라 읽지 않는 시간은 세지 않는다.
            [[nodiscard]] receive_end wait_for_message(NSURLSessionWebSocketTask* const task, const operation& pending)
            {
                websocket_keepalive keepalive { std::chrono::steady_clock::now() };
                std::int64_t received { task.countOfBytesReceived };
                while (true)
                {
                    bool sending { false };
                    {
                        std::unique_lock lock { state_->mutex };
                        state_->changed.wait_until(lock, keepalive.due(), [&] { return pending.done || state_->stopped; });
                        if (state_->stopped)
                            return receive_end::stopped;
                        if (pending.done)
                            return receive_end::done;
                        keepalive.heard(state_->ponged);
                        sending = state_->sending;
                    }
                    // task에는 잠금 밖에서 묻는다. 받은 바이트가 늘었으면 산 연결로 본다. 지금의 WebSocket task는 메시지가 다 모여도
                    // 이 수를 늘리지 않아(0이다), 큰 메시지가 들어오는 동안의 침묵은 조각 사이에 끼어 온 pong만 깬다.
                    const auto now { std::chrono::steady_clock::now() };
                    if (const std::int64_t total { task.countOfBytesReceived }; total != received)
                    {
                        received = total;
                        keepalive.heard(now);
                    }
                    switch (keepalive.next(now, sending))
                    {
                    case websocket_keepalive::action::wait:
                        break;
                    case websocket_keepalive::action::ping:
                        ping(task);
                        break;
                    case websocket_keepalive::action::give_up:
                        return receive_end::silent;
                    }
                }
            }

            // 답이 오면 시각만 적는다. 기다리는 쪽이 시한에 깨어 읽으므로 깨우지 않는다.
            //  - 상태를 약하게 쥔다. 답 없는 ping의 처리기가 전송이 사라진 뒤까지 상태를 붙잡지 않는다.
            //  - 연결을 잃어 불린 처리기는 오류를 들고 온다. 그것은 답이 아니다.
            void ping(NSURLSessionWebSocketTask* const task)
            {
                const std::weak_ptr<socket_state> weak { state_ };
                // 조용한 연결의 받기는 몇 시간이고 끝나지 않는다. 그 바깥 pool에 쌓지 않는다.
                @autoreleasepool
                {
                    [task sendPingWithPongReceiveHandler:^(NSError* failure) {
                        if (failure != nil)
                            return;
                        const std::shared_ptr<socket_state> state { weak.lock() };
                        if (state == nullptr)
                            return;
                        const std::scoped_lock lock { state->mutex };
                        state->ponged = std::chrono::steady_clock::now();
                    }];
                }
            }

            [[nodiscard]] static bool unpack(NSURLSessionWebSocketMessage* const message, websocket_packet& packet, const std::size_t limit, http_error& error)
            {
                NSData* const data { message.type == NSURLSessionWebSocketMessageTypeString ? [message.string dataUsingEncoding:NSUTF8StringEncoding] : message.data };
                const std::size_t size { data == nil ? 0u : static_cast<std::size_t>(data.length) };
                if (size > limit)
                {
                    error = { .kind = http_error_kind::body_too_large, .message = u8"WebSocket message exceeds its limit." };
                    return false;
                }
                packet.text = message.type == NSURLSessionWebSocketMessageTypeString;
                packet.final = true;
                packet.bytes.resize(size);
                if (size != 0)
                    [data getBytes:packet.bytes.data() length:size];
                return true;
            }

            // 받기가 실패했다. 상한을 넘은 것이 아니면, task에 닫기 코드가 적혀 있으면 닫힌 것이고(상대가 닫았거나 우리가 닫았다)
            // 아니면 오류다.
            [[nodiscard]] bool closed_or_failed(NSURLSessionWebSocketTask* const task, NSError* const failure, websocket_packet& packet, http_error& error)
            {
                if ([failure.domain isEqualToString:NSPOSIXErrorDomain] && failure.code == EMSGSIZE)
                {
                    error = { .kind = http_error_kind::body_too_large, .message = u8"WebSocket message exceeds its limit.", .native_error = static_cast<unsigned long>(failure.code) };
                    return false;
                }
                NSURLSessionWebSocketCloseCode code { task.closeCode };
                if (code == NSURLSessionWebSocketCloseCodeInvalid)
                {
                    // 상대의 Close가 받기 실패보다 늦게 적히는 순서에 대비한다. task가 끝나면 코드는 적혀 있다.
                    std::unique_lock lock { state_->mutex };
                    state_->changed.wait_for(lock, close_settle_wait, [this] { return state_->completed || state_->stopped; });
                    lock.unlock();
                    code = task.closeCode;
                }
                if (code != NSURLSessionWebSocketCloseCodeInvalid)
                {
                    NSData* const reason { task.closeReason };
                    packet.closed = true;
                    packet.code = static_cast<std::uint16_t>(code);
                    packet.bytes.resize(reason == nil ? 0u : static_cast<std::size_t>(reason.length));
                    if (packet.bytes.empty() == false)
                        [reason getBytes:packet.bytes.data() length:packet.bytes.size()];
                    // 시스템은 제가 모르는 코드(1012~1014 따위)를 1005로 적고 코드 두 바이트를 이유 앞에 남긴다. 이유가 없는
                    // 1005는 코드 없는 Close다.
                    if (packet.code == 1005u && packet.bytes.size() >= 2u)
                    {
                        packet.code = static_cast<std::uint16_t>((static_cast<unsigned>(packet.bytes[0]) << 8u) | packet.bytes[1]);
                        packet.bytes.erase(packet.bytes.begin(), packet.bytes.begin() + 2);
                    }
                    return true;
                }
                if ([failure.domain isEqualToString:NSPOSIXErrorDomain] && (failure.code == EPROTO || failure.code == EBADMSG))
                    return native(error, u8"The WebSocket peer sent an invalid frame or invalid UTF-8.", failure);
                return native(error, u8"NSURLSession WebSocket receive failed.", failure);
            }

            static bool native(http_error& error, const std::u8string_view message, NSError* const failure)
            {
                error = native_failure(message, failure);
                return false;
            }

            static bool stopped(http_error& error)
            {
                error = { .kind = http_error_kind::stopped, .message = u8"WebSocket stopped." };
                return false;
            }

            std::shared_ptr<socket_state> state_ {};
            NSURLSession* session_ { nil };
            NSURLSessionWebSocketTask* task_ { nil };
        };
    }

    std::unique_ptr<websocket_transport> make_websocket_transport()
    {
        return std::make_unique<macos_websocket>();
    }
}

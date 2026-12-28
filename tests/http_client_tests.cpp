#include "luil/net/http_client.h"

#include "loopback_http_server.h"
#include "luil/net/http_body.h"
#include "luil/net/http_media_type.h"
#include "luil/net/http_message.h"
#include "luil/net/websocket_client.h"
#include "net/http_engine_rules.h"
#include "net/http_request_rules.h"
#if defined(_WIN32)
#include "net/winhttp/http_url.h"
#endif
#include "sample_image_bytes.h"

#include <nlohmann/json.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <barrier>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace {
    using namespace std::chrono_literals;

    using luil::net::http_body_kind;
    using luil::net::http_client;
    using luil::net::http_client_config;
    using luil::net::http_error_kind;
    using luil::net::http_header_crosses_origins;
    using luil::net::http_heartbeat;
    using luil::net::http_method;
    using luil::net::http_redirect_policy;
    using luil::net::http_request;
    using luil::net::http_response;
    using luil::net::http_ticket;
    using luil::testing::loopback_bytes;
    using luil::testing::loopback_dead_port;
    using luil::testing::loopback_framing;
    using luil::testing::loopback_http_server;
    using luil::testing::loopback_request;
    using luil::testing::loopback_response;
    // 2×2 png. 견본은 `tests/sample_image_bytes.h`가 함께 든다 — 이 축이 묻는 것은
    // "몸이 그림으로 풀렸는가"뿐이라 픽셀 값까지 볼 일이 없다.
    using luil::testing::sample_quadrant_png;

    [[nodiscard]] std::vector<std::uint8_t> request_bytes(const std::string_view text)
    {
        std::vector<std::uint8_t> bytes {};
        bytes.reserve(text.size());
        for (const char character : text)
            bytes.push_back(static_cast<std::uint8_t>(character));
        return bytes;
    }

    [[nodiscard]] loopback_response canned(const std::string_view content_type, const std::string_view body)
    {
        loopback_response response {};
        response.headers.push_back(std::pair<std::string, std::string> { "Content-Type", std::string { content_type } });
        response.body = loopback_bytes(body);
        return response;
    }

    // 답을 모아 개수로 기다린다.
    //
    // 시각이 아니라 **개수**로 기다리는 것이 요점이다 — 부하가 걸린 기계에서 시각은 흔들리고,
    // 이 축이 묻는 것은 "몇 개가 왔는가"이지 "언제 왔는가"가 아니다.
    class collector
    {
    public:
        void add(http_response response)
        {
            {
                std::lock_guard<std::mutex> lock { mutex_ };
                if (sealed_.load())
                    ++late_;
                delivery_thread_ = std::this_thread::get_id();
                responses_.push_back(std::move(response));
            }
            signal_.notify_all();
        }

        [[nodiscard]] bool wait_for(const std::size_t count, const std::chrono::milliseconds limit)
        {
            std::unique_lock<std::mutex> lock { mutex_ };
            return signal_.wait_for(lock, limit, [this, count] { return responses_.size() >= count; });
        }

        [[nodiscard]] std::size_t size() const
        {
            std::lock_guard<std::mutex> lock { mutex_ };
            return responses_.size();
        }

        [[nodiscard]] http_response at(const std::size_t index) const
        {
            std::lock_guard<std::mutex> lock { mutex_ };
            return responses_.at(index);
        }

        [[nodiscard]] std::vector<http_response> snapshot() const
        {
            std::lock_guard<std::mutex> lock { mutex_ };
            return responses_;
        }

        [[nodiscard]] std::thread::id delivery_thread() const
        {
            std::lock_guard<std::mutex> lock { mutex_ };
            return delivery_thread_;
        }

        // `stop()`이 돌아온 뒤로 `deliver`가 불리면 안 된다는 계약의 자리다.
        void seal() noexcept
        {
            sealed_.store(true);
        }

        [[nodiscard]] std::size_t late() const
        {
            std::lock_guard<std::mutex> lock { mutex_ };
            return late_;
        }

    private:
        mutable std::mutex mutex_ {};
        std::condition_variable signal_ {};
        std::vector<http_response> responses_ {};
        std::thread::id delivery_thread_ {};
        std::atomic<bool> sealed_ { false };
        std::size_t late_ { 0 };
    };

    // 되돌이 주소를 쓰므로 proxy를 끈다 — 시스템 proxy가 127.0.0.1을 가로채면
    // 이 파일 전체가 소음이 된다.
    [[nodiscard]] std::unique_ptr<http_client> make_client(
        collector& sink, const std::chrono::milliseconds stop_budget = 1000ms, const std::size_t max_in_flight = 32, const std::size_t max_pending = 128)
    {
        http_client_config configuration {};
        configuration.use_system_proxy = false;
        configuration.stop_budget = stop_budget;
        configuration.max_in_flight = max_in_flight;
        configuration.max_pending_responses = max_pending;
        configuration.deliver = [&sink](http_response response) { sink.add(std::move(response)); };

        std::u8string error {};
        std::unique_ptr<http_client> client { http_client::create(std::move(configuration), error) };
        REQUIRE(client != nullptr);
        REQUIRE(error.empty());
        return client;
    }

    [[nodiscard]] http_ticket send_to(http_client& client, const std::u8string& url)
    {
        http_request request {};
        request.url = url;
        std::u8string error {};
        const http_ticket ticket { client.send(std::move(request), error) };
        CHECK(error.empty());
        return ticket;
    }

    // 표 하나의 답만 온 차례대로 골라 낸다. 되풀이를 여러 번 세우는 축은 답이
    // 뒤섞여 쌓이므로 "이 표의 마지막 답"을 물으려면 이 체가 필요하다.
    [[nodiscard]] std::vector<http_response> responses_for(const collector& sink, const http_ticket ticket)
    {
        std::vector<http_response> mine {};
        for (const http_response& response : sink.snapshot())
            if (response.ticket == ticket)
                mine.push_back(response);
        return mine;
    }

    // 그 표의 답이 `count`개가 될 때까지 기다린다. 상한 안에서만 돈다 — 끝없이
    // 기다리는 자리는 CTest 시한을 통째로 태운다.
    [[nodiscard]] bool wait_for_ticket(const collector& sink, const http_ticket ticket, const std::size_t count, const std::chrono::milliseconds limit)
    {
        const auto deadline { std::chrono::steady_clock::now() + limit };
        while (responses_for(sink, ticket).size() < count)
        {
            if (std::chrono::steady_clock::now() >= deadline)
                return false;
            std::this_thread::sleep_for(5ms);
        }
        return true;
    }

    // 조건이 설 때까지 기다린다. 시한을 넘기면 거짓이다.
    [[nodiscard]] bool wait_until(const std::function<bool()>& done, const std::chrono::milliseconds limit = 10s)
    {
        const auto deadline { std::chrono::steady_clock::now() + limit };
        while (done() == false)
        {
            if (std::chrono::steady_clock::now() >= deadline)
                return false;
            std::this_thread::sleep_for(5ms);
        }
        return true;
    }

    // 거절한 요청이 선을 타지도 답을 내지도 않았는지 본다. 거절한 것이 뒤늦게 나갔다면 뒤이어 보낸 요청의 답이 올 때까지는
    // 드러나므로, 서버와 배출구가 본 것이 그 하나뿐인지 센다.
    void check_only_next_request(http_client& client, const loopback_http_server& server, collector& sink)
    {
        const http_ticket next { send_to(client, server.url("/next")) };
        REQUIRE(static_cast<bool>(next));
        REQUIRE(sink.wait_for(1, 10s));
        CHECK(sink.size() == 1);
        CHECK(sink.at(0).ticket == next);
        CHECK(server.request_count() == 1);
    }

    // "/hop/3"의 3이다. 그 꼴이 아니면 -1이다.
    [[nodiscard]] int hop_number(const std::string& target) noexcept
    {
        constexpr std::string_view prefix { "/hop/" };
        if (target.size() <= prefix.size() || target.compare(0, prefix.size(), prefix) != 0)
            return -1;

        int value { 0 };
        const char* const first { target.data() + prefix.size() };
        const char* const last { target.data() + target.size() };
        if (std::from_chars(first, last, value).ec != std::errc {})
            return -1;
        return value;
    }

    [[nodiscard]] std::size_t header_count(const loopback_request& request, const std::string_view lower_case_name)
    {
        std::size_t count { 0 };
        for (const std::pair<std::string, std::string>& header : request.headers)
            if (header.first == lower_case_name)
                ++count;
        return count;
    }

    [[nodiscard]] std::string url_text(const std::u8string& url)
    {
        return std::string { reinterpret_cast<const char*>(url.data()), url.size() };
    }

    // 각각 "ok"와 'A' 64개의 gzip 바이트다. 푼 크기와 선 위 크기를 다르게
    // 두어 Content-Length가 몸 상한의 기준으로 잘못 쓰이는지 본다.
    constexpr std::array<std::uint8_t, 22> gzip_ok { 0x1f, 0x8b, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0a, 0xcb, 0xcf, 0x06, 0x00, 0x47, 0xdd, 0xdc, 0x79, 0x02, 0x00, 0x00, 0x00 };
    constexpr std::array<std::uint8_t, 24> gzip_repeated_a {
        0x1f, 0x8b, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0a, 0x73, 0x74, 0xa4, 0x0c, 0x00, 0x00, 0x3c, 0x62, 0x4c, 0x41, 0x40, 0x00, 0x00,
        0x00 // gzip 꼬리의 원래 길이는 64바이트다.
    };
}

TEST_CASE("http client delivers a parsed json body", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) { return canned("application/json", R"({"a":1})"); });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };
    const http_ticket ticket { send_to(*client, server.url("/json")) };
    REQUIRE(static_cast<bool>(ticket));
    REQUIRE(sink.wait_for(1, 10s));

    const http_response response { sink.at(0) };
    CHECK(response.error.empty());
    CHECK(response.ok());
    CHECK(response.status_code == 200);
    CHECK(response.ticket == ticket);
    CHECK(response.sequence == 0);
    CHECK(response.last);
    REQUIRE(response.body.kind == http_body_kind::json);
    REQUIRE(response.body.json != nullptr);
    CHECK(response.body.json->at("a") == 1);
}

TEST_CASE("http client decodes an image body", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) {
        loopback_response response {};
        response.headers.push_back(std::pair<std::string, std::string> { "Content-Type", "image/png" });
        response.body.assign(sample_quadrant_png.begin(), sample_quadrant_png.end());
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };
    REQUIRE(static_cast<bool>(send_to(*client, server.url("/image.png"))));
    REQUIRE(sink.wait_for(1, 10s));

    const http_response response { sink.at(0) };
    CHECK(response.error.empty());
    REQUIRE(response.body.kind == http_body_kind::image);
    CHECK(response.body.image.valid());
    CHECK(response.body.still_image().width() == 2);
}

TEST_CASE("http client decodes a text body", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) { return canned("text/plain; charset=utf-8", "hello world"); });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };
    REQUIRE(static_cast<bool>(send_to(*client, server.url("/text"))));
    REQUIRE(sink.wait_for(1, 10s));

    const http_response response { sink.at(0) };
    CHECK(response.error.empty());
    CHECK(response.body.kind == http_body_kind::text);
    CHECK(response.body.as_text() == u8"hello world");
}

TEST_CASE("http client leaves html unparsed", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) { return canned("text/html; charset=utf-8", "<html></html>"); });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };
    REQUIRE(static_cast<bool>(send_to(*client, server.url("/page"))));
    REQUIRE(sink.wait_for(1, 10s));

    const http_response response { sink.at(0) };
    CHECK(response.body.kind == http_body_kind::html);
    CHECK(response.body.as_text().empty());
    CHECK(response.body.data().empty() == false);
    CHECK(response.content_type.charset == u8"utf-8");
}

TEST_CASE("http client reports 404 as a response and not an error", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) {
        loopback_response response { canned("application/problem+json", R"({"title":"missing"})") };
        response.status = 404;
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };
    REQUIRE(static_cast<bool>(send_to(*client, server.url("/missing"))));
    REQUIRE(sink.wait_for(1, 10s));

    const http_response response { sink.at(0) };
    CHECK(response.error.empty());
    CHECK(response.status_code == 404);
    CHECK(response.ok() == false);
    REQUIRE(response.body.kind == http_body_kind::json);
    REQUIRE(response.body.json != nullptr);
    CHECK(response.body.json->at("title") == "missing");
}

TEST_CASE("http client handles a head response with no body", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) { return canned("application/json", ""); });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    http_request request {};
    request.url = server.url("/head");
    request.method = http_method::head;
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    REQUIRE(sink.wait_for(1, 10s));

    const http_response response { sink.at(0) };
    CHECK(response.error.empty());
    CHECK(response.body.kind == http_body_kind::empty);
    CHECK(response.body.data().empty());
    CHECK(response.content_type.essence == u8"application/json");
    // 선에 실제로 나간 동사를 본다 — 몸이 비었다는 것만으로는 GET을 보내고 빈 답을
    // 받은 것과 구별되지 않는다.
    const std::vector<loopback_request> seen { server.requests() };
    REQUIRE(seen.size() == 1);
    CHECK(seen.front().method == "HEAD");
}

TEST_CASE("a HEAD response with a large Content-Length is not too large", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) {
        loopback_response response {};
        response.headers.push_back(std::pair<std::string, std::string> { "Content-Type", "application/json" });
        // HEAD의 답이 적는 길이는 **오지 않을 몸의 크기**다. 서버가 붙이는 길이와
        // 겹치지 않도록 끊음으로 끝내고 몸통은 비운다.
        response.headers.push_back(std::pair<std::string, std::string> { "Content-Length", "999999999" });
        response.framing = loopback_framing::close_delimited;
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    http_request request {};
    request.url = server.url("/head");
    request.method = http_method::head;
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    REQUIRE(sink.wait_for(1, 10s));

    const http_response response { sink.at(0) };
    // 그 길이로 상한을 재면 어떤 HEAD도 `body_too_large`가 된다.
    CHECK(response.error.empty());
    CHECK(response.body.kind == http_body_kind::empty);
    const std::vector<loopback_request> seen { server.requests() };
    REQUIRE(seen.size() == 1);
    CHECK(seen.front().method == "HEAD");
}

TEST_CASE("http client sends a post body and its content type", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) { return canned("application/json", R"({"ok":true})"); });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    const std::vector<std::uint8_t> body { request_bytes(R"({"name":"x"})") };
    http_request request {};
    request.url = server.url("/submit");
    request.method = http_method::post;
    request.content_type = u8"application/json";
    request.body = body;
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    REQUIRE(sink.wait_for(1, 10s));

    const std::vector<loopback_request> seen { server.requests() };
    REQUIRE(seen.size() == 1);
    CHECK(seen[0].method == "POST");
    CHECK(seen[0].header("content-type").value_or("") == "application/json");
    CHECK(seen[0].body == body);
    CHECK(sink.at(0).error.empty());
}

TEST_CASE("a Content-Type given as a header survives", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) { return canned("text/plain", "ok"); });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    SECTION("the app's own header is not overwritten by the default")
    {
        http_request request {};
        request.url = server.url("/typed");
        request.method = http_method::post;
        request.body = request_bytes("x");
        request.headers.push_back({ u8"Content-Type", u8"application/x-demo" });
        std::u8string error {};
        REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
        REQUIRE(sink.wait_for(1, 10s));

        const std::vector<loopback_request> seen { server.requests() };
        REQUIRE(seen.size() == 1);
        // 앱이 적은 줄을 기본값(`application/octet-stream`)으로 덮으면 앱은 그
        // 사실을 알 길이 없다 — 덧붙이기만 해도 두 줄이 나가 서버가 고른다.
        CHECK(header_count(seen.front(), "content-type") == 1u);
        CHECK(seen.front().header("content-type").value_or("") == "application/x-demo");
    }

    SECTION("the content type field beats a header of the same name")
    {
        http_request request {};
        request.url = server.url("/typed");
        request.method = http_method::post;
        request.body = request_bytes("x");
        request.content_type = u8"text/plain";
        request.headers.push_back({ u8"Content-Type", u8"x" });
        std::u8string error {};
        REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
        REQUIRE(sink.wait_for(1, 10s));

        const std::vector<loopback_request> seen { server.requests() };
        REQUIRE(seen.size() == 1);
        // 두 자리가 같은 것을 말하면 이기는 쪽이 한 곳에 적혀 있어야 한다.
        CHECK(header_count(seen.front(), "content-type") == 1u);
        CHECK(seen.front().header("content-type").value_or("") == "text/plain");
    }

    SECTION("an empty header of the app is not replaced by the default")
    {
        http_request request {};
        request.url = server.url("/typed");
        request.method = http_method::post;
        request.body = request_bytes("x");
        request.headers.push_back({ u8"Content-Type", u8"" });
        std::u8string error {};
        REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
        REQUIRE(sink.wait_for(1, 10s));

        const std::vector<loopback_request> seen { server.requests() };
        REQUIRE(seen.size() == 1);
        CHECK(header_count(seen.front(), "content-type") == 1u);
        CHECK(seen.front().header("content-type").value_or("missing").empty());
    }
}

// 빈 `Accept-Encoding`도 앱이 적은 줄이다. 백엔드가 `identity`나 청하는 값으로 바꾸지 않는다.
//  - 풀 답을 받는 요청은 Android에서만 선의 값을 묻는다. WinHTTP는 그때 제 값을 뒤에 덧붙이고, macOS·iOS는 청하는
//    일을 시스템이 한다.
TEST_CASE("http client keeps an empty Accept-Encoding of the app", "[net][client]")
{
#if defined(__ANDROID__)
    const bool decompress { GENERATE(false, true) };
#else
    const bool decompress { false };
#endif
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) { return canned("text/plain", "ok"); });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    http_request request {};
    request.url = server.url("/plain");
    request.headers.push_back({ u8"Accept-Encoding", u8"" });
    request.decompress = decompress;
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    REQUIRE(sink.wait_for(1, 10s));
    CHECK(sink.at(0).error.empty());

    const std::vector<loopback_request> seen { server.requests() };
    REQUIRE(seen.size() == 1);
    CAPTURE(decompress);
    CHECK(header_count(seen.front(), "accept-encoding") == 1u);
    CHECK(seen.front().header("accept-encoding").value_or("missing").empty());
}

TEST_CASE("http client writes every method verb on the wire", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) { return canned("text/plain", "ok"); });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    const std::vector<std::pair<http_method, std::string>> verbs {
        { http_method::put, "PUT" },
        { http_method::patch, "PATCH" },
        { http_method::remove, "DELETE" },
        { http_method::options, "OPTIONS" },
    };
    for (const auto& verb : verbs)
    {
        http_request request {};
        request.url = server.url("/verb");
        request.method = verb.first;
        request.body = request_bytes("x");
        request.content_type = u8"text/plain";
        std::u8string error {};
        REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    }
    REQUIRE(sink.wait_for(verbs.size(), 10s));

    std::set<std::string> seen {};
    for (const loopback_request& request : server.requests())
        seen.insert(request.method);
    for (const auto& verb : verbs)
        CHECK(seen.count(verb.second) == 1);
}

TEST_CASE("http client carries request headers and reads response headers", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) {
        loopback_response response { canned("text/plain", "ok") };
        response.headers.push_back(std::pair<std::string, std::string> { "X-Test", "value" });
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    http_request request {};
    request.url = server.url("/headers");
    request.headers.push_back({ u8"X-Sent", u8"here" });
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    REQUIRE(sink.wait_for(1, 10s));

    const std::vector<loopback_request> seen { server.requests() };
    REQUIRE(seen.size() == 1);
    CHECK(seen[0].header("x-sent").value_or("") == "here");
    // 답의 헤더는 대소문자를 가리지 않고 답한다.
    CHECK(sink.at(0).header(u8"x-test") == u8"value");
    CHECK(sink.at(0).header(u8"X-TEST") == u8"value");
}

TEST_CASE("http client refuses a response longer than the body limit", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) {
        loopback_response response {};
        response.headers.push_back(std::pair<std::string, std::string> { "Content-Type", "application/octet-stream" });
        // 길이를 크게 적고 끊음으로 끝낸다 — 서버가 붙이는 헤더와 겹치지 않는 조합이다.
        response.headers.push_back(std::pair<std::string, std::string> { "Content-Length", "1000000" });
        response.framing = loopback_framing::close_delimited;
        response.body = loopback_bytes("small");
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    http_request request {};
    request.url = server.url("/huge");
    request.max_body_bytes = 1024;
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    REQUIRE(sink.wait_for(1, 10s));

    CHECK(sink.at(0).error.kind == http_error_kind::body_too_large);
    CHECK(server.request_count() == 1);
}

// 풀지 않는 부호화의 길이는 앱이 받을 몸의 길이다. 상한까지 받아 본 뒤에 끊지 않는다.
//  - NSURLSession은 br도 스스로 풀어 macOS·iOS에서는 identity만 묻는다.
TEST_CASE("http client refuses an oversized Content-Length whose encoding it does not decode", "[net][client]")
{
#if defined(__APPLE__)
    const std::string encoding { "identity" };
#else
    const std::string encoding { GENERATE("identity", "br") };
#endif
    CAPTURE(encoding);
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([&encoding](const loopback_request&) {
        loopback_response response {};
        response.headers.emplace_back("Content-Encoding", encoding);
        response.body.assign(4096, std::uint8_t { 'a' });
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };
    http_request request {};
    request.url = server.url("/encoded");
    request.max_body_bytes = 1024;
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    REQUIRE(sink.wait_for(1, 10s));
    CHECK(sink.at(0).error.kind == http_error_kind::body_too_large);
    // 받는 동안 끊은 것과는 글로 갈린다.
    CHECK(sink.at(0).error.message == u8"The response Content-Length exceeds max_body_bytes.");
}

#if !defined(__APPLE__)
// 덩어리로 오는 답의 끝은 덩어리가 정하므로 읽을 수 없는 길이는 답을 거절할 까닭이 아니다. 읽히는 길이는 그래도 상한과 견준다.
//  - NSURLSession은 길이 줄을 덩어리와 견줘, `abc`·아주 큰 수·실제보다 큰 수(`1000000`)인 답을 헤더도 건네지 않고
//    `connection_lost`로 끝낸다. 그래서 macOS·iOS에서는 묻지 않는다.
TEST_CASE("http client takes a chunked response whose Content-Length cannot be read", "[net][client]")
{
    struct length_case
    {
        std::string text;
        http_error_kind expected;
    };
    const length_case value {
        GENERATE(length_case { "abc", http_error_kind::none }, length_case { "-1", http_error_kind::none }, length_case { "+5", http_error_kind::none },
            length_case { "99999999999999999999999", http_error_kind::none }, length_case { "5, 9", http_error_kind::none }, length_case { "1000000", http_error_kind::body_too_large }),
    };
    CAPTURE(value.text);
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([&value](const loopback_request&) {
        loopback_response response { canned("text/plain", "hello") };
        response.headers.emplace_back("Content-Length", value.text);
        response.framing = loopback_framing::chunked;
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    http_request request {};
    request.url = server.url("/length");
    request.max_body_bytes = 1024;
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    REQUIRE(sink.wait_for(1, 10s));

    const http_response response { sink.at(0) };
    CHECK(response.status_code == 200);
    CHECK(response.error.kind == value.expected);
    if (value.expected == http_error_kind::none)
        CHECK(response.body.as_text() == u8"hello");
}
#endif

TEST_CASE("http client applies the body limit to decompressed bytes", "[net][client]")
{
    const bool explicit_encoding { GENERATE(false, true) };
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request& request) {
        loopback_response response {};
        response.headers.emplace_back("Content-Type", "text/plain; charset=utf-8");
        response.headers.emplace_back("Content-Encoding", "gzip");
        if (request.target == "/small")
            response.body.assign(gzip_ok.begin(), gzip_ok.end());
        else
            response.body.assign(gzip_repeated_a.begin(), gzip_repeated_a.end());
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    http_request small {};
    small.url = server.url("/small");
    if (explicit_encoding)
        small.headers.push_back({ u8"Accept-Encoding", u8"gzip" });
    small.max_body_bytes = 2;
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(std::move(small), error)));
    REQUIRE(sink.wait_for(1, 10s));
    CHECK(sink.at(0).error.empty());
    CHECK(sink.at(0).body.as_text() == u8"ok");

    http_request expanded {};
    expanded.url = server.url("/expanded");
    if (explicit_encoding)
        expanded.headers.push_back({ u8"Accept-Encoding", u8"gzip" });
    expanded.max_body_bytes = 32;
    REQUIRE(static_cast<bool>(client->send(std::move(expanded), error)));
    REQUIRE(sink.wait_for(2, 10s));
    CHECK(sink.at(1).error.kind == http_error_kind::body_too_large);

#if !defined(__APPLE__)
    // NSURLSession은 gzip을 끄는 길 없이 풀어 건넨다. `decompress == false`여도 앱이 받는 것은 푼 "ok"라
    // 선의 바이트를 묻는 아래 둘은 macOS에서 물을 수 없다 (macos_http_client.mm의 머리 주석).
    http_request encoded {};
    encoded.url = server.url("/small");
    encoded.headers.push_back({ u8"Accept-Encoding", u8"gzip" });
    encoded.decompress = false;
    encoded.max_body_bytes = 2;
    REQUIRE(static_cast<bool>(client->send(std::move(encoded), error)));
    REQUIRE(sink.wait_for(3, 10s));
    CHECK(sink.at(2).error.kind == http_error_kind::body_too_large);

    http_request raw {};
    raw.url = server.url("/small");
    raw.headers.push_back({ u8"Accept-Encoding", u8"gzip" });
    raw.decompress = false;
    raw.parse.assume_kind = http_body_kind::bytes;
    REQUIRE(static_cast<bool>(client->send(std::move(raw), error)));
    REQUIRE(sink.wait_for(4, 10s));
    CHECK(sink.at(3).error.empty());
    CHECK(std::ranges::equal(sink.at(3).body.data(), gzip_ok));
#endif
}

// 빈 gzip 몸은 빈 몸이다 (머리를 읽다 EOF로 실패하지 않는다). deflate는 머리 없이 보내는 서버가 흔해 그것을 푼다.
//  - RFC 9110의 deflate는 zlib 머리가 있는 것이다. Android는 둘 다 풀지만 WinHTTP는 머리 없는 것만 풀어
//    (zlib 머리가 있으면 E_ABORT로 실패한다) 그 확인은 Android와 macOS·iOS에서만 한다.
TEST_CASE("http client decodes an empty gzip body and both deflate forms", "[net][client]")
{
    // "ok"를 zlib 머리와 함께, 그리고 머리 없이 deflate한 것이다.
    constexpr std::array<std::uint8_t, 10> zlib_ok { 0x78, 0x9c, 0xcb, 0xcf, 0x06, 0x00, 0x01, 0x4b, 0x00, 0xdb };
    constexpr std::array<std::uint8_t, 4> raw_deflate_ok { 0xcb, 0xcf, 0x06, 0x00 };
    const bool explicit_encoding { GENERATE(false, true) };
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([&](const loopback_request& request) {
        loopback_response response {};
        response.headers.emplace_back("Content-Type", "text/plain; charset=utf-8");
        if (request.target == "/empty")
            response.headers.emplace_back("Content-Encoding", "gzip");
        else
        {
            response.headers.emplace_back("Content-Encoding", "deflate");
            if (request.target == "/zlib")
                response.body.assign(zlib_ok.begin(), zlib_ok.end());
            else
                response.body.assign(raw_deflate_ok.begin(), raw_deflate_ok.end());
        }
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };
    std::u8string error {};
#if defined(__ANDROID__) || defined(__APPLE__)
    const std::vector<const char*> targets { "/empty", "/raw", "/zlib" };
#else
    const std::vector<const char*> targets { "/empty", "/raw" };
#endif
    for (const char* const target : targets)
    {
        http_request request {};
        request.url = server.url(target);
        if (explicit_encoding)
            request.headers.push_back({ u8"Accept-Encoding", u8"gzip, deflate" });
        REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    }
    REQUIRE(sink.wait_for(targets.size(), 10s));
    for (std::size_t index { 0 }; index < targets.size(); ++index)
    {
        const http_response response { sink.at(index) };
        CHECK(response.error.empty());
        if (response.final_url.ends_with(u8"/empty"))
            CHECK(response.body.data().empty());
        else
            CHECK(response.body.as_text() == u8"ok");
    }
}

// 303은 GET으로 묻고, 301·302는 POST만 GET으로 바꾼다. HEAD는 언제나 HEAD다.
TEST_CASE("http client changes the method of a followed redirect like a browser", "[net][client]")
{
    struct redirect_case
    {
        http_method method;
        int status;
        std::string expected;
    };
    const redirect_case value {
        GENERATE(redirect_case { http_method::remove, 303, "GET" }, redirect_case { http_method::post, 303, "GET" }, redirect_case { http_method::head, 303, "HEAD" },
            redirect_case { http_method::post, 302, "GET" }, redirect_case { http_method::post, 301, "GET" }, redirect_case { http_method::put, 302, "PUT" },
            redirect_case { http_method::post, 307, "POST" }),
    };
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    std::mutex guard {};
    std::string arrived {};
    server.set_handler([&](const loopback_request& request) {
        if (request.target == "/start")
        {
            loopback_response response {};
            response.status = value.status;
            const std::u8string target { server.url("/final") };
            response.headers.push_back(std::pair<std::string, std::string> { "Location", std::string { reinterpret_cast<const char*>(target.c_str()) } });
            return response;
        }
        const std::lock_guard lock { guard };
        arrived = request.method;
        return canned("text/plain", "arrived");
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };
    http_request request {};
    request.url = server.url("/start");
    request.method = value.method;
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    REQUIRE(sink.wait_for(1, 10s));
    CHECK(sink.at(0).status_code == 200);
    const std::lock_guard lock { guard };
    CHECK(arrived == value.expected);
}

// GET으로 다시 묻는 걸음에는 앱이 단 Content-Type이 실리지 않는다. 다른 헤더는 같은 출처에서 그대로 남는다.
TEST_CASE("http client drops the Content-Type header when a redirect asks again with GET", "[net][client]")
{
    const int status { GENERATE(301, 302, 303, 307, 308) };
    const http_method method { GENERATE(http_method::get, http_method::head, http_method::post, http_method::put, http_method::remove) };
    CAPTURE(status, static_cast<int>(method));
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([status](const loopback_request& request) {
        if (request.target != "/start")
            return canned("text/plain", "arrived");
        loopback_response response {};
        response.status = status;
        response.headers.emplace_back("Location", "/final");
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };
    http_request request {};
    request.url = server.url("/start");
    request.method = method;
    request.headers.push_back({ u8"Content-Type", u8"text/x-app" });
    request.headers.push_back({ u8"Content-Language", u8"ko" });
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    REQUIRE(sink.wait_for(1, 10s));
    CHECK(sink.at(0).status_code == 200);

    const std::vector<loopback_request> seen { server.requests() };
    REQUIRE(seen.size() == 2u);
    CHECK(seen[0].header("content-type") == std::optional<std::string> { "text/x-app" });
    CHECK(seen[1].header("content-type").has_value() != luil::net::redirect_drops_content_type(method, status));
    CHECK(seen[1].header("content-language") == std::optional<std::string> { "ko" });
}

TEST_CASE("http client refuses a streamed body that crosses the limit", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) {
        loopback_response response {};
        response.headers.push_back(std::pair<std::string, std::string> { "Content-Type", "application/octet-stream" });
        response.framing = loopback_framing::chunked;
        response.chunk_size = 1024;
        response.body.assign(64u * 1024u, std::uint8_t { 0x41 });
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    http_request request {};
    request.url = server.url("/stream");
    request.max_body_bytes = 2048;
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    REQUIRE(sink.wait_for(1, 10s));

    CHECK(sink.at(0).error.kind == http_error_kind::body_too_large);
    CHECK(sink.at(0).body.data().empty());
}

TEST_CASE("http client gives up on a hanging server at the total timeout", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) {
        loopback_response response {};
        response.hang_forever = true;
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    http_request request {};
    request.url = server.url("/hang");
    request.total_timeout = 300ms;
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    REQUIRE(sink.wait_for(1, 10s));

    CHECK(sink.at(0).error.kind == http_error_kind::timed_out);
}

// 구간 시한은 total_timeout 없이도 멈춘 상대를 놓는다.
TEST_CASE("http client gives up when the server stops reading the request body", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.stall_request_bodies();

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    http_request request {};
    request.method = http_method::post;
    request.url = server.url("/upload");
    // 양쪽 소켓 버퍼를 채우고도 남는 크기다.
    request.body.assign(12u * 1024u * 1024u, std::uint8_t { 0x42 });
    request.send_timeout = 1s;
    request.receive_timeout = 60s;
    request.total_timeout = 0ms;
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    REQUIRE(sink.wait_for(1, 20s));

    CHECK(sink.at(0).error.kind == http_error_kind::timed_out);
    // 받기 시한이 아니라 보내기 시한이 끊었다. 플랫폼의 시한이 아니라 engine의 시계가 낸 글이다.
    CHECK(sink.at(0).error.message == u8"The request exceeded send_timeout.");
    CHECK(sink.at(0).elapsed >= 1s);
}

// 구간 시한은 그 구간의 길이가 아니라 아무 일도 없는 시간의 상한이다. 몸을 보내는 동안에는 받기 시한도 흐르지 않는다.
TEST_CASE("http client keeps a slow upload alive while it progresses", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.throttle_request_bodies(128u * 1024u, 60ms);
    server.set_handler([](const loopback_request&) { return canned("text/plain", "ok"); });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    // NSURLSession과 Android의 소켓은 몸을 MiB 단위로 미리 가져가므로 서버가 남은 몸을 읽는 동안에도 받기 시한이 흐른다.
    // 서버가 남은 몸을 읽는 시간보다 받기 시한을 길게 잡고, 전체 전송 시간은 그 시한보다 길도록 몸을 키운다.
#if defined(__APPLE__) || defined(__ANDROID__)
    constexpr std::size_t body_bytes { 16u * 1024u * 1024u };
    constexpr std::chrono::seconds receive_limit { 4 };
#else
    constexpr std::size_t body_bytes { 12u * 1024u * 1024u };
    constexpr std::chrono::seconds receive_limit { 2 };
#endif
    constexpr std::chrono::seconds send_limit { 2 };
    std::vector<std::uint8_t> body {};
    body.resize(body_bytes);
    for (std::size_t index { 0 }; index < body.size(); ++index)
        body[index] = static_cast<std::uint8_t>((index * 31u + index / 4099u) & 0xffu);

    http_request request {};
    request.method = http_method::post;
    request.url = server.url("/upload");
    request.body = body;
    request.send_timeout = send_limit;
    request.receive_timeout = receive_limit;
    request.total_timeout = 0ms;
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    REQUIRE(sink.wait_for(1, 60s));

    CHECK(sink.at(0).error.kind == http_error_kind::none);
    CHECK(sink.at(0).status_code == 200);
    // 두 시한을 더한 것보다 오래 걸렸어야 이 시험이 뜻을 갖는다.
    CHECK(sink.at(0).elapsed > send_limit + receive_limit);
    const std::vector<loopback_request> requests { server.requests() };
    REQUIRE(requests.size() == 1);
    CHECK((requests[0].body == body));
}

// 몸이 소켓 버퍼에 다 들어가면 상대가 읽지 않아도 보내기는 곧 끝난다. 그 뒤의 침묵은 받기 시한이 잰다.
TEST_CASE("http client measures the wait after a buffered upload with the receive timeout", "[net][client]")
{
    const std::size_t size { GENERATE(std::size_t { 1000u }, std::size_t { 96u * 1024u }) };
    CAPTURE(size);
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.stall_request_bodies();

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    http_request request {};
    request.method = http_method::post;
    request.url = server.url("/upload");
    request.body.assign(size, std::uint8_t { 0x42 });
    request.send_timeout = 500ms;
    request.receive_timeout = 2s;
    request.total_timeout = 0ms;
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    REQUIRE(sink.wait_for(1, 20s));

    CHECK(sink.at(0).error.kind == http_error_kind::timed_out);
    CHECK(sink.at(0).error.message != u8"The request exceeded send_timeout.");
    CHECK(sink.at(0).elapsed > 1500ms);
}

// 413처럼 몸을 기다리지 않는 답이다. 나머지를 읽어 버리는 서버의 답은 몸을 다 보낸 뒤에 읽어도 그대로 온다.
TEST_CASE("http client delivers an answer sent before the request body was read when the server drains the rest", "[net][client]")
{
    const std::size_t size { GENERATE(std::size_t { 1000u }, std::size_t { 300u * 1024u }, std::size_t { 12u * 1024u * 1024u }) };
    CAPTURE(size);
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    loopback_response refusal { canned("text/plain", "too large") };
    refusal.status = 413;
    server.answer_before_request_bodies(std::move(refusal), luil::testing::loopback_after_early_answer::drain);

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    http_request request {};
    request.method = http_method::post;
    request.url = server.url("/upload");
    request.body.assign(size, std::uint8_t { 0x42 });
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    REQUIRE(sink.wait_for(1, 30s));

    CHECK(sink.at(0).error.kind == http_error_kind::none);
    CHECK(sink.at(0).status_code == 413);
    REQUIRE(sink.at(0).body.bytes != nullptr);
    CHECK(*sink.at(0).body.bytes == loopback_bytes("too large"));
}

#if defined(_WIN32)
// 몸을 다 읽지 않는 서버의 이른 답은 놓칠 수 있다. 그때도 답은 하나이고, 반쪽 답이 아니라 전송의 오류다.
TEST_CASE("WinHTTP ends a large upload once with the early answer or a transport error", "[net][client]")
{
    using luil::testing::loopback_after_early_answer;
    const loopback_after_early_answer after { GENERATE(loopback_after_early_answer::close, loopback_after_early_answer::stop_reading) };
    const std::size_t size { GENERATE(std::size_t { 300u * 1024u }, std::size_t { 12u * 1024u * 1024u }) };
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    loopback_response refusal { canned("text/plain", "too large") };
    refusal.status = 413;
    server.answer_before_request_bodies(std::move(refusal), after);

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    http_request request {};
    request.method = http_method::post;
    request.url = server.url("/upload");
    request.body.assign(size, std::uint8_t { 0x42 });
    // 짧은 시한은 읽기를 멈추는 서버에만 필요하다. 닫는 서버에 걸면 서버 thread가 늦게 돌 때 끊김보다 시한이 먼저 온다.
    if (after == loopback_after_early_answer::stop_reading)
        request.send_timeout = 1s;
    request.total_timeout = 0ms;
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    REQUIRE(sink.wait_for(1, 30s));

    const http_response response { sink.at(0) };
    CAPTURE(static_cast<int>(after), size, response.status_code, static_cast<int>(response.error.kind), response.error.native_error);
    const http_error_kind missed { after == loopback_after_early_answer::close ? http_error_kind::connection_lost : http_error_kind::timed_out };
    if (response.error.empty())
        CHECK(response.status_code == 413);
    else
        CHECK(response.error.kind == missed);
    client->stop();
    CHECK(sink.size() == 1);
}
#endif

TEST_CASE("http client cancels an upload whose body is stuck", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.stall_request_bodies();

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    http_request request {};
    request.method = http_method::post;
    request.url = server.url("/upload");
    request.body.assign(12u * 1024u * 1024u, std::uint8_t { 0x42 });
    request.total_timeout = 0ms;
    std::u8string error {};
    const http_ticket ticket { client->send(std::move(request), error) };
    REQUIRE(static_cast<bool>(ticket));
    // 서버가 머리만 읽고 멈췄다. 몸통이 소켓 버퍼보다 커서 요청은 끝까지 나가지 못한다.
    REQUIRE(wait_until([&server] { return server.stalled_requests() == 1; }));
    REQUIRE(sink.size() == 0);

    client->cancel(ticket);
    REQUIRE(sink.wait_for(1, 10s));
    CHECK(sink.at(0).error.kind == http_error_kind::cancelled);
    // 취소한 요청의 답이 더 있으면 뒤이은 요청의 답과 함께 셋이 된다.
    const http_ticket next { send_to(*client, server.url("/next")) };
    REQUIRE(sink.wait_for(2, 10s));
    CHECK(sink.at(1).ticket == next);
    CHECK(sink.size() == 2);
}

TEST_CASE("http client gives up when the server never answers within the receive timeout", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) {
        loopback_response response {};
        response.hang_forever = true;
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    http_request request {};
    request.url = server.url("/silent");
    request.connect_timeout = 1s;
    request.send_timeout = 1s;
    request.receive_timeout = 1s;
    request.total_timeout = 0ms;
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    REQUIRE(sink.wait_for(1, 20s));

    CHECK(sink.at(0).error.kind == http_error_kind::timed_out);
}

TEST_CASE("http client reports a truncated body as a lost connection", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) {
        loopback_response response {};
        response.headers.push_back(std::pair<std::string, std::string> { "Content-Type", "text/plain" });
        response.body.assign(4096u, std::uint8_t { 0x42 });
        response.truncate_body_after = 16u;
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };
    REQUIRE(static_cast<bool>(send_to(*client, server.url("/cut"))));
    REQUIRE(sink.wait_for(1, 10s));

    const http_response response { sink.at(0) };
    // 되돌이 서버가 RST로 끊으면 WinHTTP가 `ERROR_WINHTTP_CONNECTION_ERROR`
    // (0x2EFE)를 답하고, 그 코드의 뜻이 곧 이 갈래다 — "덜 왔다"를 "다 왔다"와
    // 가르는 자리라 갈래까지 못 박는다.
    CHECK(response.error.kind == http_error_kind::connection_lost);
    CHECK(response.body.data().empty());
}

// 상대가 연결을 곱게(FIN) 닫아 선언한 길이보다 적게 온 몸이다. 전송이 오류 없이 몸의 끝만 알려도 온전한 답이 아니다.
TEST_CASE("http client reports a body shorter than its Content-Length as a lost connection", "[net][client]")
{
    const std::size_t sent { GENERATE(std::size_t { 16u }, std::size_t { 0u }) };
    // 풀지 않는 부호화가 적힌 답도 선의 바이트 그대로라 길이를 견준다.
    const bool encoding_given { GENERATE(false, true) };
    CAPTURE(sent, encoding_given);
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([sent, encoding_given](const loopback_request&) {
        loopback_response response {};
        response.headers.emplace_back("Content-Type", "application/octet-stream");
        response.headers.emplace_back("Content-Length", "4096");
        if (encoding_given)
            response.headers.emplace_back("Content-Encoding", "identity");
        response.framing = loopback_framing::close_delimited;
        response.body.assign(sent, std::uint8_t { 0x42 });
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };
    REQUIRE(static_cast<bool>(send_to(*client, server.url("/short"))));
    REQUIRE(sink.wait_for(1, 10s));

    const http_response response { sink.at(0) };
    CHECK(response.error.kind == http_error_kind::connection_lost);
    CHECK(response.body.data().empty());
}

#if defined(__APPLE__)
// NSURLSession은 길이가 모자란 200 답은 스스로 끊긴 연결로 끝내지만 따라가지 않은 3xx는 오류 없이 끝낸다. 그 답도 잘린
// 답이고, 온전한 3xx의 몸은 그대로 온다. 압축을 푼 몸의 크기와 덩어리 답의 길이 줄은 견주지 않는다.
TEST_CASE("Apple reports a short body of a redirect it does not follow as a lost connection", "[net][client]")
{
    struct body_case
    {
        std::string name;
        http_error_kind expected;
        std::string text;
    };
    const body_case value {
        GENERATE(body_case { "redirects none", http_error_kind::connection_lost, "" }, body_case { "extension method", http_error_kind::connection_lost, "" },
            body_case { "whole body", http_error_kind::none, "hello" }, body_case { "decoded body", http_error_kind::none, "ok" },
            body_case { "chunked", http_error_kind::none, "hello" }),
    };
    CAPTURE(value.name);
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([&value](const loopback_request&) {
        loopback_response response { canned("text/plain", "hello") };
        response.status = 303;
        response.headers.emplace_back("Location", "/final");
        if (value.name == "decoded body")
        {
            // 푼 "ok"는 선의 바이트 수보다 짧다.
            response.headers.emplace_back("Content-Encoding", "gzip");
            response.body.assign(gzip_ok.begin(), gzip_ok.end());
        }
        else if (value.name == "chunked")
        {
            response.headers.emplace_back("Content-Length", "9");
            response.framing = loopback_framing::chunked;
        }
        else if (value.name != "whole body")
        {
            response.headers.emplace_back("Content-Length", "4096");
            response.framing = loopback_framing::close_delimited;
        }
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };
    http_request request {};
    request.url = server.url("/start");
    if (value.name == "extension method")
    {
        request.method = http_method::extension;
        request.method_name = u8"PROPFIND";
    }
    else
        request.redirects = http_redirect_policy::none;
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    REQUIRE(sink.wait_for(1, 10s));

    const http_response response { sink.at(0) };
    CHECK(response.status_code == 303);
    CHECK(response.error.kind == value.expected);
    CHECK(std::string { response.body.data().begin(), response.body.data().end() } == value.text);
    CHECK(server.request_count() == 1);
}
#endif

#if !defined(__APPLE__)
// 덩어리로 오는 답의 길이 줄은 뜻이 없다. 받은 것과 달라도 잘린 답이 아니다.
//  - NSURLSession은 길이 줄이 덩어리와 어긋난 답을 스스로 끊긴 연결로 끝내 macOS·iOS에서는 묻지 않는다.
TEST_CASE("http client does not hold a chunked body to its Content-Length", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) {
        loopback_response response { canned("text/plain", "hello") };
        response.headers.emplace_back("Content-Length", "9");
        response.framing = loopback_framing::chunked;
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };
    REQUIRE(static_cast<bool>(send_to(*client, server.url("/chunked"))));
    REQUIRE(sink.wait_for(1, 10s));

    const http_response response { sink.at(0) };
    CHECK(response.error.empty());
    CHECK(response.body.as_text() == u8"hello");
}
#endif

TEST_CASE("http client reports a closed port as a failed connection", "[net][client]")
{
    // 서버를 세웠다 멈추는 흉내가 아니라 **묶어만 둔 포트**다. 멈춘 포트는 곧바로
    // 남의 것이 될 수 있어 거절이 답이라는 보장이 없다.
    const loopback_dead_port dead {};
    REQUIRE(dead.port() != 0);

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };
    REQUIRE(static_cast<bool>(send_to(*client, dead.url("/gone"))));
    REQUIRE(sink.wait_for(1, 10s));

    CHECK(sink.at(0).error.kind == http_error_kind::cannot_connect);
}

#if defined(__ANDROID__) || defined(__APPLE__)
// HttpURLConnection은 몸 있는 GET을 POST로 바꾸고, NSURLSession은 보내지 않은 채 뜻이 다른 오류(`-1103`)로 실패한다.
// 다른 동사나 엉뚱한 오류가 앱에 닿지 않게 미리 거절한다.
TEST_CASE("Android and macOS refuse a body on GET or HEAD before touching the wire", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) { return canned("text/plain", "ok"); });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };
    for (const http_method method : { http_method::get, http_method::head })
    {
        http_request request {};
        request.url = server.url("/search");
        request.method = method;
        request.body = luil::net::http_text_body(u8"{}");
        std::u8string error {};
        CHECK(static_cast<bool>(client->send(std::move(request), error)) == false);
        CHECK(error.empty() == false);
    }
    // 되풀이 요청도 표를 받기 전에 거절한다. 받고 나면 회차마다 같은 실패가 끝없이 온다.
    http_request repeated {};
    repeated.url = server.url("/search");
    repeated.body = luil::net::http_text_body(u8"{}");
    std::u8string error {};
    CHECK(static_cast<bool>(client->start_heartbeat(std::move(repeated), http_heartbeat {}, error)) == false);
    CHECK(error.empty() == false);
    CHECK(server.request_count() == 0);
}
#endif

#if defined(__ANDROID__)
// https 연결은 다른 연결에 맡기는 껍데기라 확장 메서드의 이름이 그 안까지 닿지 않는다. 엉뚱한 동사(GET)가 나가지 않게
// 선을 건드리기 전에 거절한다.
TEST_CASE("Android refuses an extension method over https before touching the wire", "[net][client][android]")
{
    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };
    http_request request {};
    // 닿지 않는 이름이다 (.invalid). 거절하지 않았다면 이름 풀기에서 실패한다.
    request.url = u8"https://luil.invalid/dav/";
    request.method = http_method::extension;
    request.method_name = u8"PROPFIND";
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    REQUIRE(sink.wait_for(1, 10s));
    CHECK(sink.at(0).error.kind == http_error_kind::system_error);
}
#endif

TEST_CASE("http client refuses a malformed url before touching the wire", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) { return canned("text/plain", "ok"); });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    const std::vector<std::u8string> broken { u8"", u8"ftp://example.invalid/x", u8"not a url" };
    for (const std::u8string& url : broken)
    {
        http_request request {};
        request.url = url;
        std::u8string error {};
        const http_ticket ticket { client->send(std::move(request), error) };
        CHECK(static_cast<bool>(ticket) == false);
        CHECK(error.empty() == false);
    }

    check_only_next_request(*client, server, sink);
}

TEST_CASE("http client sends a header whose value is empty", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) { return canned("text/plain", "ok"); });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    http_request request {};
    request.url = server.url("/empty");
    request.headers.push_back({ u8"X-Before", u8"1" });
    request.headers.push_back({ u8"X-Trace", u8"" });
    request.headers.push_back({ u8"X-Blank", u8" " });
    // 같은 이름은 뒤의 것이 갈아 끼운다. 빈 값도 값이다.
    request.headers.push_back({ u8"X-Emptied", u8"old" });
    request.headers.push_back({ u8"x-emptied", u8"" });
    request.headers.push_back({ u8"X-Filled", u8"" });
    request.headers.push_back({ u8"x-filled", u8"new" });
    request.headers.push_back({ u8"X-After", u8"2" });
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    REQUIRE(sink.wait_for(1, 10s));
    CHECK(sink.at(0).error.empty());
    CHECK(sink.at(0).status_code == 200);

    const std::vector<loopback_request> requests { server.requests() };
    REQUIRE(requests.size() == 1);
    const loopback_request& seen { requests.front() };
    CHECK(seen.header("x-before").value_or("") == "1");
    CHECK(header_count(seen, "x-trace") == 1u);
    CHECK(seen.header("x-trace").value_or("missing").empty());
    CHECK(header_count(seen, "x-blank") == 1u);
    CHECK(seen.header("x-blank").value_or("missing").empty());
    CHECK(header_count(seen, "x-emptied") == 1u);
    CHECK(seen.header("x-emptied").value_or("missing").empty());
    CHECK(header_count(seen, "x-filled") == 1u);
    CHECK(seen.header("x-filled").value_or("missing") == "new");
    CHECK(seen.header("x-after").value_or("") == "2");
}

TEST_CASE("http client refuses a header that carries a line break", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) { return canned("text/plain", "ok"); });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    http_request request {};
    request.url = server.url("/inject");
    request.headers.push_back({ u8"X-Bad", u8"value\r\nX-Injected: yes" });
    std::u8string error {};
    const http_ticket ticket { client->send(std::move(request), error) };
    CHECK(static_cast<bool>(ticket) == false);
    CHECK(error.empty() == false);

    check_only_next_request(*client, server, sink);
}

TEST_CASE("Host, Content-Length and Transfer-Encoding are refused whatever their case", "[net][message]")
{
    for (const std::u8string_view name : { u8"Host", u8"host", u8"HOST", u8"Content-Length", u8"content-length", u8"Transfer-Encoding", u8"transfer-encoding" })
    {
        http_request request {};
        request.headers.push_back({ u8"Accept", u8"text/plain" });
        request.headers.push_back({ std::u8string { name }, u8"5" });
        std::vector<luil::net::http_header> headers {};
        luil::net::http_error failure {};
        CHECK(luil::net::collect_request_headers(request, headers, failure) == false);
        CHECK(failure.kind == http_error_kind::invalid_header);
    }

    // 이름이 겹쳐 보여도 다른 헤더는 그대로 싣는다.
    http_request request {};
    request.headers.push_back({ u8"X-Host", u8"a" });
    request.headers.push_back({ u8"Content-Language", u8"ko" });
    request.headers.push_back({ u8"TE", u8"trailers" });
    std::vector<luil::net::http_header> headers {};
    luil::net::http_error failure {};
    CHECK(luil::net::collect_request_headers(request, headers, failure));
    CHECK(headers == request.headers);
}

TEST_CASE("http client refuses an app supplied framing or Host header before touching the wire", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) { return canned("text/plain", "ok"); });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    for (const luil::net::http_header& header :
        { luil::net::http_header { u8"Host", u8"other.invalid" }, luil::net::http_header { u8"Content-Length", u8"3" }, luil::net::http_header { u8"Transfer-Encoding", u8"chunked" } })
    {
        http_request request {};
        request.url = server.url("/forged");
        request.method = http_method::post;
        request.body = request_bytes("hello");
        request.headers.push_back(header);
        std::u8string error {};
        CHECK(static_cast<bool>(client->send(std::move(request), error)) == false);
        CHECK(error.empty() == false);
    }

    check_only_next_request(*client, server, sink);
}

TEST_CASE("http client follows a redirect unless the policy says otherwise", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([&server](const loopback_request& request) {
        if (request.target == "/start")
        {
            loopback_response response {};
            response.status = 302;
            const std::u8string target { server.url("/final") };
            response.headers.push_back(std::pair<std::string, std::string> { "Location", std::string { reinterpret_cast<const char*>(target.c_str()) } });
            return response;
        }
        return canned("text/plain", "arrived");
    });

    SECTION("the default policy follows it")
    {
        collector sink {};
        const std::unique_ptr<http_client> client { make_client(sink) };
        REQUIRE(static_cast<bool>(send_to(*client, server.url("/start"))));
        REQUIRE(sink.wait_for(1, 10s));

        const http_response response { sink.at(0) };
        CHECK(response.status_code == 200);
        CHECK(response.final_url.ends_with(u8"/final"));
        CHECK(server.request_count() == 2);
    }

    SECTION("the none policy hands the 3xx back")
    {
        collector sink {};
        const std::unique_ptr<http_client> client { make_client(sink) };

        http_request request {};
        request.url = server.url("/start");
        request.redirects = http_redirect_policy::none;
        std::u8string error {};
        REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
        REQUIRE(sink.wait_for(1, 10s));

        const http_response response { sink.at(0) };
        CHECK(response.status_code == 302);
        CHECK(response.header(u8"Location").empty() == false);
        CHECK(server.request_count() == 1);
    }
}

// https에서 http로 내려가는 걸음과 같은 규칙의 자리다. TLS 서버 없이 볼 수 있는 것이 이 갈래다.
TEST_CASE("a redirect to a scheme that is not followed is the answer", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) {
        loopback_response response {};
        response.status = 302;
        response.headers.push_back(std::pair<std::string, std::string> { "Location", "ftp://example.invalid/file" });
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };
    REQUIRE(static_cast<bool>(send_to(*client, server.url("/start"))));
    REQUIRE(sink.wait_for(1, 10s));

    const http_response response { sink.at(0) };
    CHECK(response.error.empty());
    CHECK(response.status_code == 302);
    CHECK(response.header(u8"Location") == u8"ftp://example.invalid/file");
    CHECK(response.final_url == server.url("/start"));
    CHECK(server.request_count() == 1);
}

// 갈 곳이 없는 재지정은 따라가지 않는 걸음이라 횟수에 세지 않고 그 3xx가 답이다.
TEST_CASE("A redirect without a Location is the answer", "[net][client]")
{
    const int status { GENERATE(301, 302, 303, 307, 308) };
    const bool empty_line { GENERATE(false, true) };
    CAPTURE(status, empty_line);
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([status, empty_line](const loopback_request&) {
        loopback_response response {};
        response.status = status;
        response.headers.emplace_back("X-Test", "value");
        if (empty_line)
            response.headers.emplace_back("Location", "");
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };
    http_request request {};
    request.url = server.url("/start");
    request.max_redirects = 0;
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    REQUIRE(sink.wait_for(1, 10s));

    const http_response response { sink.at(0) };
    CHECK(response.error.empty());
    CHECK(response.status_code == status);
    CHECK(response.header(u8"Location").empty());
    CHECK(response.header(u8"X-Test") == u8"value");
    CHECK(response.final_url == server.url("/start"));
    CHECK(server.request_count() == 1);
}

TEST_CASE("A redirect whose Location cannot be read is an invalid URL", "[net][client]")
{
    const std::string location { GENERATE("http://127.0.0.1:99999/x", "http://127.0.0.1:port/x", "//127.0.0.1:99999/x", "http://", "http://[::1/x", "http://a b/x") };
    CAPTURE(location);
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([&location](const loopback_request&) {
        loopback_response response {};
        response.status = 303;
        response.headers.emplace_back("Location", location);
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };
    REQUIRE(static_cast<bool>(send_to(*client, server.url("/start"))));
    REQUIRE(sink.wait_for(1, 10s));
    CHECK(sink.at(0).error.kind == http_error_kind::invalid_url);
    CHECK(sink.at(0).status_code == 303);
    CHECK(sink.at(0).header(u8"Location").empty() == false);

    // 따라가지 않는 걸음은 `Location`을 읽을 까닭이 없다. 그 3xx가 답이다.
    http_request stays {};
    stays.url = server.url("/start");
    stays.redirects = http_redirect_policy::none;
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(std::move(stays), error)));
    REQUIRE(sink.wait_for(2, 10s));
    CHECK(sink.at(1).error.empty());
    CHECK(sink.at(1).status_code == 303);

    http_request extension {};
    extension.url = server.url("/start");
    extension.method = http_method::extension;
    extension.method_name = u8"PROPFIND";
    REQUIRE(static_cast<bool>(client->send(std::move(extension), error)));
    REQUIRE(sink.wait_for(3, 10s));
    CHECK(sink.at(2).error.empty());
    CHECK(sink.at(2).status_code == 303);
    CHECK(server.request_count() == 3);
}

#if defined(_WIN32)
// WinHTTP가 재지정 실패로 끝낸 걸음 가운데 받은 3xx를 답으로 돌려줄 것을 가르는 자리다.
TEST_CASE("Only a redirect the client refuses to follow turns a redirect failure into the answer", "[net][client]")
{
    using luil::net::refused_redirect_is_answer;

    for (const int status : { 301, 302, 303, 307, 308 })
        CHECK(refused_redirect_is_answer(u8"https://a.invalid/x", status, u8"http://b.invalid/y"));
    CHECK(refused_redirect_is_answer(u8"HTTPS://a.invalid/x", 302, u8"HTTP://a.invalid/x"));
    CHECK(refused_redirect_is_answer(u8"https://a.invalid/x", 302, u8"ftp://b.invalid/y"));
    CHECK(refused_redirect_is_answer(u8"http://a.invalid/x", 302, u8"ftp://b.invalid/y"));
    CHECK(refused_redirect_is_answer(u8"http://a.invalid/x", 302, u8"mailto:someone@b.invalid"));
    // `Location`이 없거나 비어 갈 곳이 없다.
    for (const int status : { 301, 302, 303, 307, 308 })
        CHECK(refused_redirect_is_answer(u8"http://a.invalid/x", status, u8""));

    // 따라갈 수 있는 곳에서 난 실패는 오류로 남는다.
    CHECK_FALSE(refused_redirect_is_answer(u8"https://a.invalid/x", 302, u8"https://b.invalid/y"));
    CHECK_FALSE(refused_redirect_is_answer(u8"http://a.invalid/x", 302, u8"http://b.invalid/y"));
    CHECK_FALSE(refused_redirect_is_answer(u8"http://a.invalid/x", 302, u8"https://b.invalid/y"));
    CHECK_FALSE(refused_redirect_is_answer(u8"https://a.invalid/x", 302, u8"/relative"));
    CHECK_FALSE(refused_redirect_is_answer(u8"https://a.invalid/x", 302, u8"//b.invalid/y"));
    CHECK_FALSE(refused_redirect_is_answer(u8"https://a.invalid/x", 302, u8"path/with:colon"));
    // 재지정이 아닌 답은 그대로 답이 되지 않는다.
    CHECK_FALSE(refused_redirect_is_answer(u8"https://a.invalid/x", 200, u8"http://b.invalid/y"));
    CHECK_FALSE(refused_redirect_is_answer(u8"https://a.invalid/x", 304, u8"http://b.invalid/y"));
    CHECK_FALSE(refused_redirect_is_answer(u8"https://a.invalid/x", 0, u8"http://b.invalid/y"));
    CHECK_FALSE(refused_redirect_is_answer(u8"https://a.invalid/x", 304, u8""));
    CHECK_FALSE(refused_redirect_is_answer(u8"https://a.invalid/x", 0, u8""));
}
#endif

TEST_CASE("http client clears app headers before a cross origin redirect", "[net][client]")
{
    loopback_http_server origin {};
    loopback_http_server destination {};
    REQUIRE(origin.port() != 0);
    REQUIRE(destination.port() != 0);
    REQUIRE(origin.port() != destination.port());
    origin.set_handler([&](const loopback_request& request) {
        loopback_response response {};
        response.status = 302;
        response.headers.emplace_back("Location", url_text(request.target == "/start" ? origin.url("/same") : destination.url("/final")));
        return response;
    });
    destination.set_handler([](const loopback_request&) { return canned("text/plain", "arrived"); });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    http_request request {};
    request.url = origin.url("/start");
    request.headers.push_back({ u8"Authorization", u8"Bearer secret" });
    request.headers.push_back({ u8"Cookie", u8"session=secret" });
    request.headers.push_back({ u8"X-Api-Key", u8"secret" });
    request.headers.push_back({ u8"x-api-key", u8"secret" });
    // 요청의 뜻을 정하는 표준 헤더는 다른 출처에도 간다 — 이어받기가 전체 받기로
    // 바뀌거나 형식 협상이 풀리지 않는다.
    request.headers.push_back({ u8"Range", u8"bytes=4-" });
    request.headers.push_back({ u8"accept", u8"text/plain" });
    request.headers.push_back({ u8"If-None-Match", u8"\"v1\"" });
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    REQUIRE(sink.wait_for(1, 10s));

    const http_response response { sink.at(0) };
    CHECK(response.error.empty());
    CHECK(response.status_code == 200);
    CHECK(response.final_url == destination.url("/final"));

    const std::vector<loopback_request> origin_requests { origin.requests() };
    REQUIRE(origin_requests.size() == 2);
    for (const loopback_request& seen : origin_requests)
    {
        CHECK(seen.header("authorization").value_or("") == "Bearer secret");
        CHECK(seen.header("cookie").value_or("") == "session=secret");
        CHECK(seen.header("x-api-key").value_or("") == "secret");
    }

    const std::vector<loopback_request> destination_requests { destination.requests() };
    REQUIRE(destination_requests.size() == 1);
    CHECK(destination_requests[0].header("authorization").has_value() == false);
    CHECK(destination_requests[0].header("cookie").has_value() == false);
    CHECK(header_count(destination_requests[0], "x-api-key") == 0);
    CHECK(destination_requests[0].header("range").value_or("") == "bytes=4-");
    CHECK(destination_requests[0].header("accept").value_or("") == "text/plain");
    CHECK(destination_requests[0].header("if-none-match").value_or("") == "\"v1\"");
}

#if !defined(_WIN32)
// 전송을 직접 모는 백엔드의 규칙이다 (net/http_engine_rules.h). `\`가 든 authority는 해석기마다 호스트가 달라,
// 같은 출처로 판정한 비밀 헤더가 다른 곳으로 갈 수 있다. 플랫폼 해석기가 Location을 어떻게 다시 적든 지킬 것은
// 하나다: `\` 앞의 호스트에 비밀 헤더가 닿지 않는다.
TEST_CASE("Android and macOS keep app headers away from a backslash redirect target", "[net][client]")
{
    loopback_http_server origin {};
    loopback_http_server destination {};
    REQUIRE(origin.port() != 0);
    REQUIRE(destination.port() != 0);
    const std::u8string target { destination.url("\\@127.0.0.1:" + std::to_string(origin.port()) + "/final") };
    origin.set_handler([&](const loopback_request& request) {
        if (request.target != "/start")
            return canned("text/plain", "arrived");
        loopback_response response {};
        response.status = 302;
        response.headers.emplace_back("Location", url_text(target));
        return response;
    });
    destination.set_handler([](const loopback_request&) { return canned("text/plain", "arrived"); });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    http_request request {};
    request.url = origin.url("/start");
    request.headers.push_back({ u8"Authorization", u8"Bearer secret" });
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    REQUIRE(sink.wait_for(1, 10s));

    for (const loopback_request& seen : destination.requests())
        CHECK(seen.header("authorization").has_value() == false);

    http_request direct {};
    direct.url = target;
    CHECK_FALSE(static_cast<bool>(client->send(std::move(direct), error)));
    CHECK(error.empty() == false);
}
#endif

#if defined(__APPLE__)
// 접속할 곳은 NSURL이 읽은 호스트다. 우리가 가른 호스트와 다르면 글이 같은 출처라도 앱의 헤더를 지운다 (`same_host`).
//  - IPv6의 대괄호는 NSURL이 떼고 주므로 다른 것으로 보지 않는다. `::ffff:127.0.0.1`은 되돌이 서버에 닿는다.
//  - 퍼센트로 적은 호스트는 NSURL이 풀어 읽어 우리가 가른 글과 다르다.
TEST_CASE("Apple compares the redirect target's host with the one NSURL reads", "[net][client]")
{
    struct host_case
    {
        std::string host;
        bool kept;
    };
    const host_case value { GENERATE(host_case { "127.0.0.1", true }, host_case { "[::ffff:127.0.0.1]", true }, host_case { "%31%32%37.0.0.1", false }) };
    CAPTURE(value.host);
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request& request) {
        if (request.target != "/start")
            return canned("text/plain", "arrived");
        loopback_response response {};
        response.status = 302;
        response.headers.emplace_back("Location", "/final");
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };
    const std::string url { "http://" + value.host + ":" + std::to_string(server.port()) + "/start" };
    http_request request {};
    request.url = std::u8string { url.begin(), url.end() };
    request.headers.push_back({ u8"Authorization", u8"Bearer secret" });
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    REQUIRE(sink.wait_for(1, 10s));
    CHECK(sink.at(0).error.empty());
    CHECK(sink.at(0).status_code == 200);

    const std::vector<loopback_request> seen { server.requests() };
    REQUIRE(seen.size() == 2u);
    CHECK(seen[0].header("authorization") == std::optional<std::string> { "Bearer secret" });
    CHECK(seen[1].header("authorization").has_value() == value.kept);
}
#endif

TEST_CASE("http client does not carry cookies from one request to the next", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request& received) {
        loopback_response response {};
        if (received.target == "/login")
            response.headers.emplace_back("Set-Cookie", "session=first; Path=/");
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    static_cast<void>(send_to(*client, server.url("/login")));
    REQUIRE(sink.wait_for(1, 10000ms));
    // 받은 `Set-Cookie`는 답의 헤더에 남아 앱이 읽는다.
    CHECK(luil::net::find_header(sink.at(0).headers, u8"set-cookie").empty() == false);

    static_cast<void>(send_to(*client, server.url("/next")));
    REQUIRE(sink.wait_for(2, 10000ms));

    const std::vector<loopback_request> requests { server.requests() };
    REQUIRE(requests.size() == 2);
    CHECK(header_count(requests[1], "cookie") == 0);

    // 앱이 직접 적은 `Cookie`와 `Authorization`은 적은 그대로 한 줄씩 나간다.
    http_request request {};
    request.url = server.url("/explicit");
    request.headers.push_back({ u8"Cookie", u8"session=second" });
    request.headers.push_back({ u8"Authorization", u8"Bearer app-token" });
    std::u8string error {};
    CHECK(client->send(std::move(request), error).value != 0);
    REQUIRE(sink.wait_for(3, 10000ms));
    const std::vector<loopback_request> all { server.requests() };
    REQUIRE(all.size() == 3);
    CHECK(header_count(all[2], "cookie") == 1);
    CHECK(all[2].header("cookie").value_or("") == "session=second");
    CHECK(all[2].header("authorization").value_or("") == "Bearer app-token");
}

TEST_CASE("http client does not replay a cookie along a redirect chain", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([&server](const loopback_request& received) {
        loopback_response response {};
        if (received.target == "/start")
        {
            response.status = 302;
            const std::u8string target { server.url("/final") };
            response.headers.emplace_back("Location", std::string { reinterpret_cast<const char*>(target.c_str()) });
            response.headers.emplace_back("Set-Cookie", "session=first; Path=/");
        }
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    static_cast<void>(send_to(*client, server.url("/start")));
    REQUIRE(sink.wait_for(1, 10000ms));
    CHECK(sink.at(0).status_code == 200);

    const std::vector<loopback_request> requests { server.requests() };
    REQUIRE(requests.size() == 2);
    CHECK(header_count(requests[1], "cookie") == 0);
}

// 자동 로그온 등급은 Windows의 것이다. macOS·iOS의 거절은 이 시험이 보지 않는다.
//  - 가장 높은 자동 로그온 등급은 `localhost`와 IP 주소에 듣지 않으므로, 이 두 주소가 끈 손잡이를 확인하는 자리다.
//  - 켠 쪽의 기대는 OS 정책이 NTLM 송신을 막지 않는다는 전제에 선다. challenge를 주지 않으므로 선에 실리는 것은
//    협상 메시지뿐이고 암호에서 지은 값은 나가지 않는다.
#if defined(_WIN32)
namespace {
    // 늘 401 NTLM으로 답하는 서버로 만든다.
    void challenge_with_ntlm(loopback_http_server& server)
    {
        server.set_handler([](const loopback_request&) {
            loopback_response response {};
            response.status = 401;
            response.headers.emplace_back("WWW-Authenticate", "NTLM");
            return response;
        });
    }

    [[nodiscard]] std::u8string challenge_url(const std::string_view scheme, const std::string_view host, const std::uint16_t port)
    {
        std::string url { scheme };
        url += "://";
        url += host;
        url += ":" + std::to_string(port) + "/secure";
        return std::u8string { reinterpret_cast<const char8_t*>(url.data()), url.size() };
    }

    // 자격 증명 값은 찍지 않는다 — 있는지만 센다.
    [[nodiscard]] std::size_t authorized_requests(const std::vector<loopback_request>& requests)
    {
        std::size_t count { 0 };
        for (const loopback_request& request : requests)
            count += header_count(request, "authorization");
        return count;
    }
}

TEST_CASE("http client answers an NTLM challenge with the logon credentials only when asked", "[net][client]")
{
    const char* const host { GENERATE("127.0.0.1", "localhost") };
    const bool enabled { GENERATE(false, true) };
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    challenge_with_ntlm(server);

    collector sink {};
    http_client_config configuration {};
    configuration.use_system_proxy = false;
    configuration.use_integrated_authentication = enabled;
    configuration.deliver = [&sink](http_response response) { sink.add(std::move(response)); };
    std::u8string error {};
    const std::unique_ptr<http_client> client { http_client::create(std::move(configuration), error) };
    REQUIRE(client != nullptr);

    static_cast<void>(send_to(*client, challenge_url("http", host, server.port())));
    REQUIRE(sink.wait_for(1, 20000ms));
    CHECK(sink.at(0).status_code == 401);

    const std::vector<loopback_request> requests { server.requests() };
    CAPTURE(host, enabled, requests.size());
    CHECK((authorized_requests(requests) != 0) == enabled);
    CHECK((requests.size() == 1) == (enabled == false));
}

// 조각으로 나눠 보내는 큰 몸은 협상의 걸음마다 처음부터 다시 보내야 한다.
TEST_CASE("http client sends a large body again when an NTLM challenge asks for it", "[net][client]")
{
    const bool enabled { GENERATE(false, true) };
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    challenge_with_ntlm(server);

    collector sink {};
    http_client_config configuration {};
    configuration.use_system_proxy = false;
    configuration.use_integrated_authentication = enabled;
    configuration.deliver = [&sink](http_response response) { sink.add(std::move(response)); };
    std::u8string error {};
    const std::unique_ptr<http_client> client { http_client::create(std::move(configuration), error) };
    REQUIRE(client != nullptr);

    const std::vector<std::uint8_t> body(300u * 1024u, std::uint8_t { 0x42 });
    http_request request {};
    request.method = http_method::post;
    request.url = challenge_url("http", "localhost", server.port());
    request.headers.push_back({ u8"X-Upload", u8"1" });
    request.body = body;
    REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    REQUIRE(sink.wait_for(1, 20000ms));
    CHECK(sink.at(0).error.kind == http_error_kind::none);
    CHECK(sink.at(0).status_code == 401);

    const std::vector<loopback_request> requests { server.requests() };
    CAPTURE(enabled, requests.size());
    REQUIRE(requests.empty() == false);
    // 첫 걸음의 몸은 온전하다. 협상만 하는 걸음은 WinHTTP가 몸 없이 보낸다.
    CHECK((requests[0].body == body));
    CHECK((requests.size() == 1) == (enabled == false));
    CHECK((authorized_requests(requests) != 0) == enabled);
    for (const loopback_request& received : requests)
    {
        CHECK(received.method == "POST");
        CHECK(header_count(received, "x-upload") == 1);
    }
}

TEST_CASE("a WebSocket upgrade answers an NTLM challenge with the logon credentials only when asked", "[net][client][websocket]")
{
    const char* const host { GENERATE("127.0.0.1", "localhost") };
    const bool enabled { GENERATE(false, true) };
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    challenge_with_ntlm(server);

    std::mutex mutex {};
    std::condition_variable signal {};
    bool closed { false };
    std::u8string error {};
    luil::net::websocket_request request {};
    request.url = challenge_url("ws", host, server.port());
    request.use_integrated_authentication = enabled;
    request.use_system_proxy = false;
    luil::net::websocket_client_config configuration {};
    configuration.deliver = [&](const luil::net::websocket_event& event) {
        if (event.kind != luil::net::websocket_event_kind::closed)
            return;
        {
            std::lock_guard<std::mutex> lock { mutex };
            closed = true;
        }
        signal.notify_all();
    };
    const auto client { luil::net::websocket_client::create(std::move(request), std::move(configuration), error) };
    REQUIRE(client != nullptr);
    {
        std::unique_lock<std::mutex> lock { mutex };
        REQUIRE(signal.wait_for(lock, 20000ms, [&closed] { return closed; }));
    }
    client->stop();

    const std::vector<loopback_request> requests { server.requests() };
    CAPTURE(host, enabled, requests.size());
    CHECK((authorized_requests(requests) != 0) == enabled);
    CHECK((requests.size() == 1) == (enabled == false));
}
#endif

TEST_CASE("Only headers that carry no secret cross origins on a redirect", "[net][message]")
{
    CHECK(http_header_crosses_origins(u8"Range"));
    CHECK(http_header_crosses_origins(u8"IF-NONE-MATCH"));
    CHECK(http_header_crosses_origins(u8"accept"));
    CHECK_FALSE(http_header_crosses_origins(u8"Authorization"));
    CHECK_FALSE(http_header_crosses_origins(u8"Cookie"));
    CHECK_FALSE(http_header_crosses_origins(u8"X-Api-Key"));
    CHECK_FALSE(http_header_crosses_origins(u8"Accept-Charset-Token"));
}

TEST_CASE("http client never follows a redirect for a request with a body", "[net][client]")
{
    // 통째로 넘기는 몸과 조각으로 나눠 보내는 몸이 같아야 한다.
    const std::size_t size { GENERATE(std::size_t { 7u }, std::size_t { 300u * 1024u }) };
    CAPTURE(size);
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([&server](const loopback_request&) {
        loopback_response response {};
        response.status = 302;
        const std::u8string target { server.url("/final") };
        response.headers.push_back(std::pair<std::string, std::string> { "Location", std::string { reinterpret_cast<const char*>(target.c_str()) } });
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    http_request request {};
    request.url = server.url("/start");
    request.method = http_method::post;
    request.content_type = u8"text/plain";
    request.body.assign(size, std::uint8_t { 0x42 });
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    REQUIRE(sink.wait_for(1, 10s));

    CHECK(sink.at(0).status_code == 302);
    CHECK(server.request_count() == 1);
}

TEST_CASE("redirect chains longer than ten are followed up to max_redirects", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([&server](const loopback_request& request) {
        const int hop { hop_number(request.target) };
        if (hop < 0 || hop >= 12)
            return canned("text/plain", "arrived");

        loopback_response response {};
        response.status = 302;
        response.headers.push_back(std::pair<std::string, std::string> { "Location", url_text(server.url("/hop/" + std::to_string(hop + 1))) });
        return response;
    });

    SECTION("a budget above ten is honoured")
    {
        collector sink {};
        const std::unique_ptr<http_client> client { make_client(sink) };

        http_request request {};
        request.url = server.url("/hop/0");
        request.max_redirects = 15;
        std::u8string error {};
        REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
        REQUIRE(sink.wait_for(1, 10s));

        const http_response response { sink.at(0) };
        // WinHTTP 자신의 상한이 기본 10이다. 그것을 요청마다 올려 두지 않으면
        // `max_redirects`가 무엇이라 적혀 있든 열한 번째 걸음에서 끊긴다.
        CHECK(response.error.empty());
        CHECK(response.status_code == 200);
        CHECK(response.final_url.ends_with(u8"/hop/12"));
    }

    SECTION("a smaller budget stops the chain")
    {
        collector sink {};
        const std::unique_ptr<http_client> client { make_client(sink) };

        http_request request {};
        request.url = server.url("/hop/0");
        request.max_redirects = 3;
        std::u8string error {};
        REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
        REQUIRE(sink.wait_for(1, 10s));

        CHECK(sink.at(0).error.kind == http_error_kind::too_many_redirects);
    }
}

TEST_CASE("http client refuses a request over the in flight limit", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) {
        loopback_response response { canned("text/plain", "slow") };
        response.delay_before_headers = 400ms;
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink, 1000ms, 2) };
    REQUIRE(static_cast<bool>(send_to(*client, server.url("/one"))));
    REQUIRE(static_cast<bool>(send_to(*client, server.url("/two"))));

    http_request third {};
    third.url = server.url("/three");
    std::u8string error {};
    CHECK(static_cast<bool>(client->send(std::move(third), error)) == false);
    CHECK(error.empty() == false);

    REQUIRE(sink.wait_for(2, 10s));
    CHECK(sink.size() == 2);
}

TEST_CASE("http client answers a cancelled request exactly once", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request& request) {
        loopback_response response { canned("text/plain", "late") };
        if (request.target == "/slow")
            response.delay_before_headers = 1500ms;
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };
    const http_ticket ticket { send_to(*client, server.url("/slow")) };
    REQUIRE(static_cast<bool>(ticket));
    // 서버가 요청을 받은 뒤에 취소해야 늦은 답이 생긴다.
    REQUIRE(wait_until([&server] { return server.request_count() == 1; }));

    client->cancel(ticket);
    // 모르는 표는 아무 일도 하지 않는다.
    client->cancel(http_ticket { ticket.value + 1000u });
    REQUIRE(sink.wait_for(1, 10s));

    CHECK(sink.at(0).error.kind == http_error_kind::cancelled);
    CHECK(sink.at(0).ticket == ticket);
    // 서버가 늦은 답을 다 쓰고 연결을 닫은 뒤에 요청을 하나 더 보낸다. 늦은 답이 새어 나왔다면 그 답과 함께 셋이 된다.
    REQUIRE(wait_until([&server] { return server.open_connections() == 0; }));
    const http_ticket next { send_to(*client, server.url("/next")) };
    REQUIRE(sink.wait_for(2, 10s));
    CHECK(sink.at(1).ticket == next);
    CHECK(sink.size() == 2);
}

// 요청이 섞이지 않는지를 본다. 손잡이의 수명을 지키는 것은 winhttp_handle_tests.cpp가 본다.
//
// 취소는 부른 thread에서, 답은 전송의 thread에서 온다. 취소한 요청의 손잡이나 버퍼가 다음 요청에 섞이면 곁에서 끝까지 가는
// 요청의 몸이 상한다.
TEST_CASE("http client keeps other requests whole while many are cancelled at every stage", "[net][client]")
{
    std::vector<std::uint8_t> body {};
    body.resize(300u * 1024u);
    for (std::size_t index { 0 }; index < body.size(); ++index)
        body[index] = static_cast<std::uint8_t>((index * 31u + index / 4099u) & 0xffu);

    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([&body](const loopback_request&) {
        loopback_response response {};
        response.headers.push_back(std::pair<std::string, std::string> { "Content-Type", "application/octet-stream" });
        response.body = body;
        response.framing = loopback_framing::chunked;
        response.chunk_size = 8u * 1024u;
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };
    std::set<std::uint64_t> victims {};
    std::set<std::uint64_t> survivors {};
    constexpr int round_count { 60 };
    constexpr int victims_per_round { 4 };
    for (int round { 0 }; round < round_count; ++round)
    {
        std::vector<http_ticket> cancelled {};
        for (int index { 0 }; index < victims_per_round; ++index)
            cancelled.push_back(send_to(*client, server.url("/victim")));
        survivors.insert(send_to(*client, server.url("/survivor")).value);
        // 연결 전부터 몸을 읽는 중까지 취소가 닿는 자리를 흩는다. 어디에 닿든 아래 판정은 같다.
        for (int index { 0 }; index < round * 20; ++index)
            std::this_thread::yield();
        for (const http_ticket ticket : cancelled)
        {
            victims.insert(ticket.value);
            client->cancel(ticket);
        }
        survivors.insert(send_to(*client, server.url("/survivor")).value);
        REQUIRE(sink.wait_for(victims.size() + survivors.size(), 20s));
    }
    REQUIRE(victims.size() == static_cast<std::size_t>(round_count * victims_per_round));
    REQUIRE(survivors.size() == static_cast<std::size_t>(round_count * 2));
    client->stop();

    std::set<std::uint64_t> answered {};
    for (const http_response& response : sink.snapshot())
    {
        CHECK(answered.insert(response.ticket.value).second);
        const bool whole { response.error.empty() && response.status_code == 200 && response.body.bytes != nullptr && *response.body.bytes == body };
        if (survivors.contains(response.ticket.value))
            CHECK(whole);
        else
            CHECK((whole || response.error.kind == http_error_kind::cancelled));
    }
    CHECK(answered.size() == victims.size() + survivors.size());
}

TEST_CASE("cancelling a heartbeat mid round yields exactly one final response", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) {
        loopback_response response { canned("text/plain", "beat") };
        // 회차가 120 ms를 사는 동안 취소가 떨어지게 한다 — 그 겹치는 창이 이
        // 축이 노리는 자리다 (회차가 없는 취소는 합성 답, 있는 취소는 그 회차의
        // 완료가 마지막이 되어야 하고 **둘이 함께 오면 안 된다**).
        response.delay_before_headers = 120ms;
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    // 경합은 한 번에 걸리지 않는다 — 되풀이가 창을 넓힌다.
    for (int round { 0 }; round < 30; ++round)
    {
        http_request request {};
        request.url = server.url("/beat");
        http_heartbeat schedule {};
        schedule.interval = 100ms;
        schedule.immediate = true;
        std::u8string error {};
        const http_ticket ticket { client->start_heartbeat(std::move(request), schedule, error) };
        REQUIRE(static_cast<bool>(ticket));
        REQUIRE(wait_for_ticket(sink, ticket, 1, 10s));

        client->cancel(ticket);
        std::this_thread::sleep_for(400ms);

        const std::vector<http_response> mine { responses_for(sink, ticket) };
        REQUIRE(mine.empty() == false);
        std::size_t finals { 0 };
        for (const http_response& response : mine)
            if (response.last)
                ++finals;
        // 마지막이 둘이면 앱은 표를 두 번 잊고, 마지막 뒤에 답이 더 오면 잊은
        // 표로 답이 온다.
        CHECK(finals == 1);
        CHECK(mine.back().last);
    }
}

TEST_CASE("cancelling many idle heartbeats answers every one", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) { return canned("text/plain", "beat"); });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink, 1000ms, 32, 200) };

    // 수락 한도를 200으로 올리고 모두 취소한다. 전송 한도보다 많은 합성
    // 응답도 이미 수락한 만큼은 하나도 버리지 않아야 한다.
    constexpr std::size_t beats { 200 };
    std::set<std::uint64_t> tickets {};
    for (std::size_t index { 0 }; index < beats; ++index)
    {
        http_request request {};
        request.url = server.url("/beat");
        http_heartbeat schedule {};
        schedule.interval = 5s;
        schedule.immediate = false;
        std::u8string error {};
        const http_ticket ticket { client->start_heartbeat(std::move(request), schedule, error) };
        REQUIRE(static_cast<bool>(ticket));
        REQUIRE(tickets.insert(ticket.value).second);
    }

    client->cancel_all();
    REQUIRE(sink.wait_for(beats, 10s));

    const std::vector<http_response> seen { sink.snapshot() };
    CHECK(seen.size() == beats);
    std::set<std::uint64_t> answered {};
    for (const http_response& response : seen)
    {
        CHECK(response.error.kind == http_error_kind::cancelled);
        CHECK(response.last);
        // 첫 회차가 나가기 전에 취소된 되풀이의 마지막 답만 0이다.
        CHECK(response.sequence == 0u);
        CHECK(tickets.count(response.ticket.value) == 1);
        CHECK(answered.insert(response.ticket.value).second);
    }
    CHECK(server.request_count() == 0);
}

TEST_CASE("http client repeats a heartbeat under one ticket", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) { return canned("text/plain", "beat"); });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    http_request request {};
    request.url = server.url("/beat");
    http_heartbeat schedule {};
    schedule.interval = 100ms;
    schedule.immediate = true;
    std::u8string error {};
    const http_ticket ticket { client->start_heartbeat(std::move(request), schedule, error) };
    REQUIRE(static_cast<bool>(ticket));
    REQUIRE(error.empty());
    REQUIRE(sink.wait_for(3, 10s));

    const std::vector<http_response> rounds { sink.snapshot() };
    REQUIRE(rounds.size() >= 3);
    for (std::size_t index { 0 }; index < 3; ++index)
    {
        CHECK(rounds[index].ticket == ticket);
        CHECK(rounds[index].sequence == index + 1);
        CHECK(rounds[index].error.empty());
    }
    CHECK(server.request_count() >= 3);

    client->cancel(ticket);
    const auto ended = [&sink] { return sink.snapshot().back().last; };
    REQUIRE(wait_until(ended));
    const std::size_t settled { sink.size() };
    // 취소한 회차의 요청을 서버가 늦게 셀 수 있다. 연결은 온 차례대로 받으므로, 뒤이은 요청의 답이 왔고 열린 연결이 없으면 다 셌다.
    const http_ticket next { send_to(*client, server.url("/next")) };
    REQUIRE(wait_for_ticket(sink, next, 1, 10s));
    REQUIRE(wait_until([&server] { return server.open_connections() == 0; }));
    const std::size_t served { server.request_count() };
    std::this_thread::sleep_for(700ms);
    CHECK(sink.size() == settled + 1);
    CHECK(server.request_count() == served);
    REQUIRE(settled >= 3);
    CHECK(sink.at(settled - 1).last);
}

TEST_CASE("http client never overlaps heartbeat rounds", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) {
        loopback_response response { canned("text/plain", "beat") };
        response.delay_before_headers = 300ms;
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    http_request request {};
    request.url = server.url("/beat");
    http_heartbeat schedule {};
    schedule.interval = 300ms;
    schedule.immediate = true;
    std::u8string error {};
    const http_ticket ticket { client->start_heartbeat(std::move(request), schedule, error) };
    REQUIRE(static_cast<bool>(ticket));

    std::size_t peak { 0 };
    for (int sample { 0 }; sample < 100; ++sample)
    {
        peak = std::max(peak, server.open_connections());
        std::this_thread::sleep_for(20ms);
    }
    client->cancel(ticket);

    // 답을 받고 나서 쉬므로 회차가 겹칠 수가 없다 — 겹침 정책이라는 물음이 없어지는 자리다.
    CHECK(peak <= 1);
    CHECK(sink.size() >= 2);
    // `open_connections()`가 늘 0을 답해도 위의 `peak <= 1`은 통과한다 — 서버가
    // 실제로 두 번 이상 두드려졌다는 것을 따로 본다.
    CHECK(server.request_count() >= 2);
}

TEST_CASE("http client stops a heartbeat after max rounds", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) { return canned("text/plain", "beat"); });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    http_request request {};
    request.url = server.url("/beat");
    http_heartbeat schedule {};
    schedule.interval = 100ms;
    schedule.immediate = true;
    schedule.max_rounds = 2;
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->start_heartbeat(std::move(request), schedule, error)));
    REQUIRE(sink.wait_for(2, 10s));

    std::this_thread::sleep_for(700ms);
    REQUIRE(sink.size() == 2);
    CHECK(sink.at(0).last == false);
    CHECK(sink.at(1).last);
}

TEST_CASE("http client keeps a heartbeat alive across a transport failure", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    std::atomic<int> rounds { 0 };
    server.set_handler([&rounds](const loopback_request&) {
        loopback_response response { canned("text/plain", "beat") };
        if (rounds.fetch_add(1) == 0)
            response.hang_forever = true;
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    http_request request {};
    request.url = server.url("/beat");
    request.total_timeout = 400ms;
    http_heartbeat schedule {};
    schedule.interval = 100ms;
    schedule.immediate = true;
    std::u8string error {};
    const http_ticket ticket { client->start_heartbeat(std::move(request), schedule, error) };
    REQUIRE(static_cast<bool>(ticket));
    REQUIRE(sink.wait_for(3, 10s));
    client->cancel(ticket);

    const std::vector<http_response> seen { sink.snapshot() };
    REQUIRE(seen.size() >= 2);
    CHECK(seen[0].error.empty() == false);
    CHECK(seen[0].last == false);
    CHECK(seen[1].error.empty());
    CHECK(seen[1].sequence == 2);
}

TEST_CASE("http client floors the heartbeat interval", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) { return canned("text/plain", "beat"); });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    http_request request {};
    request.url = server.url("/beat");
    http_heartbeat schedule {};
    schedule.interval = 0ms;
    schedule.immediate = true;
    std::u8string error {};
    const auto started { std::chrono::steady_clock::now() };
    const http_ticket ticket { client->start_heartbeat(std::move(request), schedule, error) };
    REQUIRE(static_cast<bool>(ticket));

    std::this_thread::sleep_for(300ms);
    const std::size_t rounds { sink.size() };
    const auto elapsed { std::chrono::steady_clock::now() - started };
    client->cancel(ticket);
    // 0을 넘기는 것이 서버를 두드리는 고리가 되지 않는다 (바닥은 100 ms다).
    //  - 부하가 걸리면 잠이 길어져 회차도 는다. 그래서 상한을 실제로 흐른 시간에서 셈한다.
    //  - 둘을 더하는 것은 이 축이 재는 것이 **바닥이 있는가**이지 박자의 정확도가 아니기 때문이다. 바닥이 없으면
    //    회차는 수백 개가 되므로 그 둘은 갈린다.
    CHECK(rounds <= static_cast<std::size_t>(elapsed / 100ms) + 2);
}

TEST_CASE("http client accepts a new request from inside deliver", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) { return canned("text/plain", "again"); });

    collector sink {};
    std::unique_ptr<http_client> client {};
    std::atomic<bool> chained { false };

    http_client_config configuration {};
    configuration.use_system_proxy = false;
    const std::u8string next { server.url("/second") };
    configuration.deliver = [&sink, &client, &chained, next](http_response response) {
        if (chained.exchange(true) == false)
        {
            http_request follow {};
            follow.url = next;
            std::u8string error {};
            static_cast<void>(client->send(std::move(follow), error));
        }
        sink.add(std::move(response));
    };

    std::u8string error {};
    client = http_client::create(std::move(configuration), error);
    REQUIRE(client != nullptr);
    REQUIRE(static_cast<bool>(send_to(*client, server.url("/first"))));
    REQUIRE(sink.wait_for(2, 10s));
    CHECK(sink.at(1).error.empty());
}

TEST_CASE("http client delivers on a thread of its own", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) { return canned("text/plain", "ok"); });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };
    REQUIRE(static_cast<bool>(send_to(*client, server.url("/thread"))));
    REQUIRE(sink.wait_for(1, 10s));

    // 파싱이 부르는 쪽 thread에서 돌지 않는다는 계약의 자리다.
    CHECK(sink.delivery_thread() != std::this_thread::get_id());
}

TEST_CASE("in_flight counts a request until its response is delivered", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) { return canned("text/plain", "ok"); });

    collector sink {};
    std::unique_ptr<http_client> client {};
    std::atomic<std::size_t> counted { 0 };

    http_client_config configuration {};
    configuration.use_system_proxy = false;
    configuration.deliver = [&sink, &client, &counted](http_response response) {
        // 배달하는 **동안**에도 그 요청은 아직 답이 나가지 않은 것이다. 선을 탄
        // 것만 세면 여기서 0이 나오고, 화면의 "보내는 중" 표시가 답보다 먼저 꺼진다.
        counted.store(client->in_flight());
        sink.add(std::move(response));
    };

    std::u8string error {};
    client = http_client::create(std::move(configuration), error);
    REQUIRE(client != nullptr);
    REQUIRE(static_cast<bool>(send_to(*client, server.url("/count"))));
    REQUIRE(sink.wait_for(1, 10s));

    CHECK(counted.load() >= 1u);
    // 빠지는 것은 배달이 끝난 **뒤**다.
    CHECK(wait_until([&client] { return client->in_flight() == 0u; }));
}

TEST_CASE("http client answers every concurrent request under its own ticket", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) { return canned("text/plain", "ok"); });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    SECTION("eight at once from one thread")
    {
        std::set<std::uint64_t> tickets {};
        for (int index { 0 }; index < 8; ++index)
        {
            const http_ticket ticket { send_to(*client, server.url("/many")) };
            REQUIRE(static_cast<bool>(ticket));
            CHECK(tickets.insert(ticket.value).second);
        }
        REQUIRE(sink.wait_for(8, 10s));

        for (const http_response& response : sink.snapshot())
            CHECK(tickets.count(response.ticket.value) == 1);
    }

    SECTION("five each from four threads")
    {
        // **worker는 표만 모은다.** Catch2의 단언은 여러 thread에서 함께 부르라고
        // 지은 것이 아니라, 여기서 CHECK를 하면 이 파일이 재는 것이 client가 아니라
        // 시험틀의 내부 상태가 된다 — 판정은 전부 합류한 뒤 이 thread의 몫이다.
        std::mutex guard {};
        std::vector<http_ticket> collected {};
        std::vector<std::thread> senders {};
        const std::u8string url { server.url("/many") };
        for (int worker { 0 }; worker < 4; ++worker)
        {
            senders.emplace_back([&client, &guard, &collected, &url] {
                for (int index { 0 }; index < 5; ++index)
                {
                    http_request request {};
                    request.url = url;
                    std::u8string error {};
                    const http_ticket ticket { client->send(std::move(request), error) };
                    std::lock_guard<std::mutex> lock { guard };
                    collected.push_back(ticket);
                }
            });
        }
        for (std::thread& sender : senders)
            sender.join();

        std::set<std::uint64_t> tickets {};
        for (const http_ticket ticket : collected)
        {
            CHECK(static_cast<bool>(ticket));
            CHECK(tickets.insert(ticket.value).second);
        }
        REQUIRE(sink.wait_for(20, 10s));
        CHECK(tickets.size() == 20);
        for (const http_response& response : sink.snapshot())
            CHECK(tickets.count(response.ticket.value) == 1);
    }
}

TEST_CASE("http client survives stop with requests in flight", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) {
        loopback_response response { canned("text/plain", "slow") };
        response.delay_before_headers = 300ms;
        return response;
    });

    // use-after-free는 한 번에 걸리지 않는다 — 되풀이가 창을 넓힌다.
    constexpr int rounds { 50 };
    constexpr std::chrono::milliseconds stop_budget { 1000 };
    std::chrono::steady_clock::duration stopping {};
    for (int round { 0 }; round < rounds; ++round)
    {
        collector sink {};
        std::unique_ptr<http_client> client { make_client(sink, stop_budget) };
        for (int index { 0 }; index < 8; ++index)
            static_cast<void>(send_to(*client, server.url("/stop")));

        CHECK(client->in_flight() > 0);
        const auto started { std::chrono::steady_clock::now() };
        client->stop();
        sink.seal();
        stopping += std::chrono::steady_clock::now() - started;

        std::this_thread::sleep_for(20ms);
        CHECK(sink.late() == 0);
        client.reset();
    }
    // `stop()`은 손잡이가 놓이는 대로 돌아온다. 놓이지 않으면 회차마다 `stop_budget`을 통째로 태운다.
    // 부하에 따라 개별 회차가 늦어질 수 있으므로 모든 회차의 합을 전체 대기 한도와 견준다.
    CHECK(stopping < rounds * stop_budget);
}

TEST_CASE("http client survives stop right after send without a proxy", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) {
        loopback_response response { canned("text/plain", "slow") };
        response.delay_before_headers = 300ms;
        return response;
    });

    // 요청이 아직 WinHTTP의 proxy 해석 RPC 안에 있을 때 닫는 자리다. 직접 연결을
    // 요청마다 못박지 않으면 WinHTTP가 그 RPC를 취소하다 RPCRT4 안에서 프로세스가
    // 끝난다. 확률로 걸리는 축이라 한 번의 통과가 증명은 아니다. 의심되면
    // `ctest -R "survives stop right after send" --repeat until-fail:200`으로 되풀이한다.
    for (int round { 0 }; round < 1000; ++round)
    {
        collector sink {};
        std::unique_ptr<http_client> client { make_client(sink) };
        for (int index { 0 }; index < 8; ++index)
            static_cast<void>(send_to(*client, server.url("/stop")));

        client->stop();
        client.reset();
    }
}

TEST_CASE("stop answers in-flight requests as stopped", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) {
        loopback_response response { canned("text/plain", "slow") };
        response.delay_before_headers = 300ms;
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };
    for (int index { 0 }; index < 3; ++index)
        static_cast<void>(send_to(*client, server.url("/stop")));

    client->stop();
    sink.seal();
    std::this_thread::sleep_for(100ms);

    // `stop()`은 아직 넘기지 않은 완료를 버리므로 **0개도 옳다** (닫히는 앱에게
    // 초 단위 디코딩을 시킬 이유가 없다). 못 박는 것은 "나간 답이 있다면 그 답이
    // 무엇이라 말하는가"다 — 취소도 시간 초과도 아닌 `stopped`여야 앱이 종료로
    // 끝난 일을 사고와 가른다.
    for (const http_response& response : sink.snapshot())
        CHECK(response.error.kind == http_error_kind::stopped);
    CHECK(sink.late() == 0);
}

TEST_CASE("concurrent stop calls both return with no late delivery", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) {
        loopback_response response { canned("text/plain", "slow") };
        response.delay_before_headers = 300ms;
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };
    for (int index { 0 }; index < 8; ++index)
        static_cast<void>(send_to(*client, server.url("/stop")));

    // 둘이 함께 불러도 **둘 모두에게** "돌아온 뒤에는 deliver가 없다"가 참이어야
    // 한다. 뒤엣것이 앞엣것을 기다리지 않고 곧바로 돌아가면 그쪽 호출자는 아직
    // 살아 있는 배출구를 부수기 시작한다.
    std::atomic<int> returned { 0 };
    const auto stopper = [&client, &returned] {
        client->stop();
        returned.fetch_add(1);
    };
    std::thread first { stopper };
    std::thread second { stopper };
    first.join();
    second.join();
    sink.seal();

    std::this_thread::sleep_for(100ms);
    CHECK(returned.load() == 2);
    CHECK(sink.late() == 0);
}

TEST_CASE("http client stop is idempotent and closes the door", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) { return canned("text/plain", "ok"); });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };
    REQUIRE(static_cast<bool>(send_to(*client, server.url("/once"))));

    client->stop();
    client->stop();

    http_request request {};
    request.url = server.url("/after");
    std::u8string error {};
    CHECK(static_cast<bool>(client->send(std::move(request), error)) == false);
    CHECK(error == u8"client stopped");
    CHECK(client->in_flight() == 0);
}

TEST_CASE("http client cleans up from the destructor alone", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) {
        loopback_response response { canned("text/plain", "slow") };
        response.delay_before_headers = 300ms;
        return response;
    });

    collector sink {};
    std::unique_ptr<http_client> client { make_client(sink) };
    for (int index { 0 }; index < 4; ++index)
        static_cast<void>(send_to(*client, server.url("/drop")));

    const auto started { std::chrono::steady_clock::now() };
    client.reset();
    CHECK(std::chrono::steady_clock::now() - started < 3s);
}

TEST_CASE("http client shuts down quickly after cancel all", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) {
        loopback_response response { canned("text/plain", "slow") };
        response.delay_before_headers = 500ms;
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };
    for (int index { 0 }; index < 4; ++index)
        static_cast<void>(send_to(*client, server.url("/bye")));

    http_request beat {};
    beat.url = server.url("/beat");
    http_heartbeat schedule {};
    schedule.interval = 100ms;
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->start_heartbeat(std::move(beat), schedule, error)));

    // 종료 0단계 + 3단계의 실제 조합이다.
    const auto started { std::chrono::steady_clock::now() };
    client->cancel_all();
    client->stop();
    CHECK(std::chrono::steady_clock::now() - started < 3s);
    CHECK(client->in_flight() == 0);
}

TEST_CASE("Concurrent sends respect the transport limit", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) {
        loopback_response response {};
        response.hang_forever = true;
        return response;
    });
    collector sink {};
    const auto client { make_client(sink, 1000ms, 1) };
    std::barrier start { 16 };
    std::atomic<int> accepted { 0 };
    std::vector<std::thread> senders {};
    for (int index = 0; index < 16; ++index)
        senders.emplace_back([&] {
            http_request request {};
            request.url = server.url("/limit");
            std::u8string error {};
            start.arrive_and_wait();
            if (client->send(std::move(request), error))
                accepted.fetch_add(1);
        });
    for (auto& sender : senders)
        sender.join();
    CHECK(accepted.load() == 1);
    client->cancel_all();
    REQUIRE(sink.wait_for(1, 10s));
}

TEST_CASE("Undelivered responses retain admission slots", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    collector sink {};
    std::mutex mutex {};
    std::condition_variable signal {};
    bool entered { false };
    bool release { false };
    http_client_config config {};
    config.use_system_proxy = false;
    config.max_pending_responses = 1;
    config.deliver = [&](http_response response) {
        {
            std::unique_lock lock { mutex };
            entered = true;
            signal.notify_all();
            signal.wait_for(lock, 10s, [&] { return release; });
        }
        sink.add(std::move(response));
    };
    std::u8string error {};
    const auto client { http_client::create(std::move(config), error) };
    REQUIRE(client != nullptr);
    REQUIRE(send_to(*client, server.url("/first")));
    bool callback_entered {};
    {
        std::unique_lock lock { mutex };
        callback_entered = signal.wait_for(lock, 10s, [&] { return entered; });
    }
    http_request second {};
    second.url = server.url("/second");
    const auto rejected { client->send(second, error) };
    {
        std::lock_guard lock { mutex };
        release = true;
    }
    signal.notify_all();
    REQUIRE(callback_entered);
    CHECK_FALSE(static_cast<bool>(rejected));
    REQUIRE(sink.wait_for(1, 10s));
    http_ticket next {};
    const auto deadline { std::chrono::steady_clock::now() + 5s };
    while (!next && std::chrono::steady_clock::now() < deadline)
    {
        next = client->send(second, error);
        std::this_thread::yield();
    }
    REQUIRE(next);
    REQUIRE(sink.wait_for(2, 10s));
}

TEST_CASE("Idle heartbeats share the pending response limit", "[net][client]")
{
    collector sink {};
    http_client_config config {};
    config.use_system_proxy = false;
    config.max_pending_responses = 2;
    config.deliver = [&](http_response response) { sink.add(std::move(response)); };
    std::u8string error {};
    const auto client { http_client::create(std::move(config), error) };
    REQUIRE(client != nullptr);
    http_request request {};
    request.url = u8"http://127.0.0.1:1/idle";
    http_heartbeat schedule {};
    schedule.immediate = false;
    schedule.interval = 1h;
    REQUIRE(client->start_heartbeat(request, schedule, error));
    REQUIRE(client->start_heartbeat(request, schedule, error));
    CHECK_FALSE(static_cast<bool>(client->start_heartbeat(request, schedule, error)));
    client->cancel_all();
    REQUIRE(sink.wait_for(2, 10s));
    for (const auto& response : sink.snapshot())
    {
        CHECK(response.last);
        CHECK(response.error.kind == http_error_kind::cancelled);
    }
}

TEST_CASE("Method names follow the RFC 9110 token rule", "[net][message]")
{
    CHECK(luil::net::is_http_token(u8"PROPFIND"));
    CHECK(luil::net::is_http_token(u8"M-SEARCH"));
    CHECK(luil::net::is_http_token(u8"version-control"));
    CHECK(luil::net::is_http_token(u8"!#$%&'*+-.^_`|~09azAZ"));
    CHECK_FALSE(luil::net::is_http_token(u8""));
    CHECK_FALSE(luil::net::is_http_token(u8"PROP FIND"));
    CHECK_FALSE(luil::net::is_http_token(u8"GET\r\nX: y"));
    CHECK_FALSE(luil::net::is_http_token(u8"(PROPFIND)"));
    CHECK_FALSE(luil::net::is_http_token(u8"a/b"));
    CHECK_FALSE(luil::net::is_http_token(u8"a,b"));
    CHECK_FALSE(luil::net::is_http_token(u8"동사"));
}

TEST_CASE("An extension method carries its own name and nothing else does", "[net][message]")
{
    http_request request {};
    luil::net::http_error failure {};
    // 표준 동사는 지금처럼 값이 이름이다.
    request.method = http_method::remove;
    CHECK(luil::net::http_method_name(request) == u8"DELETE");
    CHECK(luil::net::check_request_method(request, failure));
    // 확장 메서드는 적은 이름 그대로다 (대소문자도).
    request.method = http_method::extension;
    request.method_name = u8"PROPFIND";
    CHECK(luil::net::http_method_name(request) == u8"PROPFIND");
    CHECK(luil::net::check_request_method(request, failure));
    request.method_name = u8"propfind";
    CHECK(luil::net::http_method_name(request) == u8"propfind");
    CHECK(luil::net::check_request_method(request, failure));
    CHECK(luil::net::http_method_name(http_method::extension).empty());

    const auto refused = [&request](const std::u8string_view name, const http_method method) {
        request.method = method;
        request.method_name = std::u8string { name };
        luil::net::http_error error {};
        return luil::net::check_request_method(request, error) == false && error.kind == http_error_kind::invalid_method;
    };
    // 이름이 없거나 토큰이 아니면 거절한다.
    CHECK(refused(u8"", http_method::extension));
    CHECK(refused(u8"PROP FIND", http_method::extension));
    CHECK(refused(u8"MOVE\r\nHost: other", http_method::extension));
    // 표준 동사와 CONNECT는 이름으로 적지 않는다. 확장이 아닌데 이름이 있으면 어긋난 것이다.
    CHECK(refused(u8"GET", http_method::extension));
    CHECK(refused(u8"DELETE", http_method::extension));
    CHECK(refused(u8"CONNECT", http_method::extension));
    CHECK(refused(u8"PROPFIND", http_method::get));
    CHECK(luil::net::failure_is_permanent(http_error_kind::invalid_method));
}

TEST_CASE("A followed redirect keeps an extension method and stops at 303", "[net][message]")
{
    using luil::net::redirected_method;
    // 표준 동사는 지금 규칙 그대로다.
    CHECK(redirected_method(http_method::post, 301) == http_method::get);
    CHECK(redirected_method(http_method::post, 302) == http_method::get);
    CHECK(redirected_method(http_method::post, 307) == http_method::post);
    CHECK(redirected_method(http_method::put, 302) == http_method::put);
    CHECK(redirected_method(http_method::remove, 303) == http_method::get);
    CHECK(redirected_method(http_method::head, 303) == http_method::head);
    // 확장 메서드는 바꾸지 않는다. 303은 GET으로 다시 물으라는 뜻이라 따라가지 않는다.
    for (const int status : { 301, 302, 307, 308 })
        CHECK(redirected_method(http_method::extension, status) == http_method::extension);
    CHECK(redirected_method(http_method::extension, 303).has_value() == false);
}

TEST_CASE("A refused method name never reaches the wire", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) { return canned("text/plain", "ok"); });
    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    http_request request {};
    request.url = server.url("/dav/");
    request.method = http_method::extension;
    request.method_name = u8"PROP FIND";
    std::u8string error {};
    CHECK_FALSE(static_cast<bool>(client->send(request, error)));
    CHECK_FALSE(error.empty());
    error.clear();
    CHECK_FALSE(static_cast<bool>(client->start_heartbeat(request, http_heartbeat {}, error)));
    CHECK_FALSE(error.empty());
    CHECK(server.request_count() == 0);
}

TEST_CASE("PROPFIND with Depth 1 and an XML body comes back as 207 Multi-Status", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    constexpr std::string_view multistatus {
        R"(<?xml version="1.0" encoding="utf-8"?>
<d:multistatus xmlns:d="DAV:"><d:response><d:href>/dav/</d:href><d:propstat><d:prop><d:resourcetype><d:collection/></d:resourcetype></d:prop><d:status>HTTP/1.1 200 OK</d:status></d:propstat></d:response></d:multistatus>)"
    };
    server.set_handler([multistatus](const loopback_request&) {
        loopback_response response { canned("application/xml; charset=utf-8", multistatus) };
        response.status = 207;
        response.reason = "Multi-Status";
        return response;
    });
    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    constexpr std::string_view query { R"(<?xml version="1.0" encoding="utf-8"?><d:propfind xmlns:d="DAV:"><d:prop><d:resourcetype/></d:prop></d:propfind>)" };
    http_request request {};
    request.url = server.url("/dav/");
    request.method = http_method::extension;
    request.method_name = u8"PROPFIND";
    request.headers.push_back({ u8"Depth", u8"1" });
    request.content_type = u8"application/xml; charset=utf-8";
    request.body = request_bytes(query);
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    REQUIRE(sink.wait_for(1, 10s));

    // 선에는 적은 이름과 헤더와 몸이 그대로 실렸다.
    const std::vector<loopback_request> seen { server.requests() };
    REQUIRE(seen.size() == 1u);
    CHECK(seen[0].method == "PROPFIND");
    CHECK(seen[0].header("depth") == std::optional<std::string> { "1" });
    CHECK(std::string { seen[0].body.begin(), seen[0].body.end() } == query);
    // 207은 다른 2xx처럼 받는다. XML 몸은 글이다.
    const http_response response { sink.at(0) };
    CHECK(response.error.empty());
    CHECK(response.status_code == 207);
    CHECK(response.ok());
    CHECK(response.body.kind == http_body_kind::text);
    CHECK(response.body.as_text().find(u8"multistatus") != std::u8string_view::npos);
}

TEST_CASE("Extension methods keep their name on the wire, case included", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([](const loopback_request&) { return canned("text/plain", "ok"); });
    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };

    const std::vector<std::string> names { "MKCOL", "MOVE", "COPY", "REPORT", "LOCK", "propfind" };
    for (const std::string& name : names)
    {
        http_request request {};
        request.url = server.url("/dav/item");
        request.method = http_method::extension;
        request.method_name = std::u8string { reinterpret_cast<const char8_t*>(name.data()), name.size() };
        // REPORT는 몸이 있어야 하는 메서드다. 나머지는 몸 없이 보낸다.
        if (name == "REPORT")
        {
            request.content_type = u8"application/xml";
            request.body = request_bytes("<report/>");
        }
        if (name == "MOVE" || name == "COPY")
            request.headers.push_back({ u8"Destination", server.url("/dav/other") });
        std::u8string error {};
        REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    }
    REQUIRE(sink.wait_for(names.size(), 10s));
    for (const http_response& response : sink.snapshot())
        CHECK(response.status_code == 200);

    std::set<std::string> seen {};
    for (const loopback_request& request : server.requests())
        seen.insert(request.method);
    for (const std::string& name : names)
        CHECK(seen.count(name) == 1);
}

TEST_CASE("A redirected extension method keeps its name and does not follow 303", "[net][client]")
{
    const int status { GENERATE(301, 302, 303, 307, 308) };
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    std::mutex guard {};
    std::string arrived {};
    server.set_handler([&](const loopback_request& request) {
        if (request.target == "/dav/folder")
        {
            loopback_response response {};
            response.status = status;
            response.headers.push_back(std::pair<std::string, std::string> { "Location", url_text(server.url("/dav/folder/")) });
            return response;
        }
        const std::lock_guard lock { guard };
        arrived = request.method;
        loopback_response response { canned("application/xml", "<d:multistatus xmlns:d=\"DAV:\"/>") };
        response.status = 207;
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };
    http_request request {};
    request.url = server.url("/dav/folder");
    request.method = http_method::extension;
    request.method_name = u8"PROPFIND";
    request.headers.push_back({ u8"Depth", u8"1" });
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    REQUIRE(sink.wait_for(1, 10s));
    const http_response response { sink.at(0) };
    CHECK(response.error.empty());
    if (status == 303)
    {
        // 303은 따라가지 않는다. 그 303이 답이고 Location이 헤더에 있다.
        CHECK(response.status_code == 303);
        CHECK(response.header(u8"location") == server.url("/dav/folder/"));
        CHECK(response.final_url == server.url("/dav/folder"));
        CHECK(server.request_count() == 1);
        return;
    }
    // 그 밖의 재지정은 같은 이름과 Depth로 따라간다.
    CHECK(response.status_code == 207);
    CHECK(response.final_url == server.url("/dav/folder/"));
    const std::lock_guard lock { guard };
    CHECK(arrived == "PROPFIND");
    const std::vector<loopback_request> seen { server.requests() };
    REQUIRE(seen.size() == 2u);
    CHECK(seen[1].header("depth") == std::optional<std::string> { "1" });
}

// 따라가지 않는 걸음은 횟수에 세지 않는다. 303은 답이고, 따라갈 걸음은 상한을 넘은 것이다.
TEST_CASE("An extension method at the redirect limit gets its 303 as the answer", "[net][client]")
{
    const int status { GENERATE(303, 307) };
    CAPTURE(status);
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([status](const loopback_request&) {
        loopback_response response {};
        response.status = status;
        response.headers.emplace_back("Location", "/dav/final/");
        return response;
    });

    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };
    http_request request {};
    request.url = server.url("/dav/start");
    request.method = http_method::extension;
    request.method_name = u8"PROPFIND";
    request.max_redirects = 0;
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    REQUIRE(sink.wait_for(1, 10s));

    const http_response response { sink.at(0) };
    CHECK(server.request_count() == 1);
    if (status == 303)
    {
        CHECK(response.error.empty());
        CHECK(response.status_code == 303);
        CHECK(response.header(u8"location") == u8"/dav/final/");
    }
    else
        CHECK(response.error.kind == http_error_kind::too_many_redirects);
}

TEST_CASE("An extension method with a body does not follow a redirect", "[net][client]")
{
    loopback_http_server server {};
    REQUIRE(server.port() != 0);
    server.set_handler([&server](const loopback_request&) {
        loopback_response response {};
        response.status = 307;
        response.headers.push_back(std::pair<std::string, std::string> { "Location", url_text(server.url("/dav/final/")) });
        return response;
    });
    collector sink {};
    const std::unique_ptr<http_client> client { make_client(sink) };
    http_request request {};
    request.url = server.url("/dav/start");
    request.method = http_method::extension;
    request.method_name = u8"PROPFIND";
    request.content_type = u8"application/xml";
    request.body = request_bytes("<d:propfind xmlns:d=\"DAV:\"><d:allprop/></d:propfind>");
    std::u8string error {};
    REQUIRE(static_cast<bool>(client->send(std::move(request), error)));
    REQUIRE(sink.wait_for(1, 10s));
    // 전송이 몸을 다시 실어 주지 않으므로 앱이 같은 동사와 몸으로 다시 보낸다.
    CHECK(sink.at(0).status_code == 307);
    CHECK(server.request_count() == 1);
}

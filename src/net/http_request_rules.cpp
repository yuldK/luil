#include "net/http_request_rules.h"

namespace luil::net {
    namespace {
        [[nodiscard]] bool header_text_is_safe(const std::u8string_view text) noexcept
        {
            for (const char8_t character : text)
                if (character == u8'\r' || character == u8'\n' || character == 0)
                    return false;
            return true;
        }

        [[nodiscard]] char8_t ascii_lower(const char8_t character) noexcept
        {
            return character >= u8'A' && character <= u8'Z' ? static_cast<char8_t>(character - u8'A' + u8'a') : character;
        }

        // `lower_case`는 소문자로 적은 이름이다.
        [[nodiscard]] bool starts_with_ignoring_case(const std::u8string_view text, const std::u8string_view lower_case) noexcept
        {
            if (text.size() < lower_case.size())
                return false;
            for (std::size_t index { 0 }; index < lower_case.size(); ++index)
                if (ascii_lower(text[index]) != lower_case[index])
                    return false;
            return true;
        }

        [[nodiscard]] bool same_header_name(const std::u8string_view left, const std::u8string_view right) noexcept
        {
            if (left.size() != right.size())
                return false;
            for (std::size_t index { 0 }; index < left.size(); ++index)
                if (ascii_lower(left[index]) != ascii_lower(right[index]))
                    return false;
            return true;
        }

        [[nodiscard]] bool websocket_header_is_reserved(const std::u8string_view name) noexcept
        {
            constexpr std::u8string_view reserved[] { u8"host", u8"upgrade", u8"connection", u8"content-length", u8"transfer-encoding" };
            for (const std::u8string_view entry : reserved)
                if (same_header_name(name, entry))
                    return true;
            return starts_with_ignoring_case(name, u8"sec-websocket-");
        }

        [[nodiscard]] bool websocket_value_is_safe(const std::u8string_view text) noexcept
        {
            for (const char8_t character : text)
                if (character != u8'\t' && (character < 0x20 || character > 0x7e))
                    return false;
            return true;
        }
    }

    http_error make_http_error(const http_error_kind kind, const std::u8string_view message)
    {
        http_error error {};
        error.kind = kind;
        error.message = message;
        return error;
    }

    bool has_header(const std::span<const http_header> headers, const std::u8string_view name) noexcept
    {
        for (const http_header& header : headers)
            if (same_header_name(header.name, name))
                return true;
        return false;
    }

    bool collect_request_headers(const http_request& request, std::vector<http_header>& headers, http_error& failure)
    {
        headers.clear();
        for (const http_header& header : request.headers)
        {
            // 헤더 이름은 토큰 문자만이다 (RFC 9110). 밖에서 온 값이 그대로 실리는 앱이
            // 부르는 사고가 헤더 주입이라, 선을 건드리기 전에 여기서 막는다.
            if (is_http_token(header.name) == false || header_text_is_safe(header.value) == false)
            {
                failure = make_http_error(http_error_kind::invalid_header, u8"A request header name or value is not allowed.");
                return false;
            }
            // 이 둘은 URL과 몸이 정한다. 앱의 줄을 실으면 전송마다 어느 쪽이 선에 나갈지 갈리고,
            // 어긋난 길이는 요청의 경계를 흐린다. 조용히 버리면 앱은 무시된 것을 모른다.
            if (same_header_name(header.name, u8"host") || same_header_name(header.name, u8"content-length"))
            {
                failure = make_http_error(http_error_kind::invalid_header, u8"The Host and Content-Length request headers are set by the transport.");
                return false;
            }
            // 몸은 받은 바이트 그대로 나간다. 이 줄은 덩어리로 감쌌다고 말해 길이 줄까지 밀어내므로 서버가 몸의 끝을 잃는다.
            if (same_header_name(header.name, u8"transfer-encoding"))
            {
                failure = make_http_error(http_error_kind::invalid_header, u8"The Transfer-Encoding request header is not supported.");
                return false;
            }
            headers.push_back(header);
        }

        // 앱이 적은 줄을 기본값으로 덮으면 앱은 그 사실을 알 길이 없다.
        if (request.body.empty() == false && (request.content_type.empty() == false || has_header(request.headers, u8"content-type") == false))
        {
            std::u8string_view content_type { request.content_type };
            if (content_type.empty())
                content_type = u8"application/octet-stream";
            if (header_text_is_safe(content_type) == false)
            {
                failure = make_http_error(http_error_kind::invalid_header, u8"The request content type is not allowed.");
                return false;
            }
            headers.push_back(http_header { std::u8string { u8"Content-Type" }, std::u8string { content_type } });
        }
        return true;
    }

    bool collect_websocket_headers(const std::span<const http_header> headers, const std::span<const std::u8string> subprotocols, std::vector<http_header>& collected, http_error& failure)
    {
        collected.clear();
        const auto refuse = [&](const std::u8string_view message) {
            collected.clear();
            failure = make_http_error(http_error_kind::invalid_header, message);
            return false;
        };

        for (const http_header& header : headers)
        {
            if (is_http_token(header.name) == false || websocket_value_is_safe(header.value) == false)
                return refuse(u8"A WebSocket request header name or value is not allowed.");
            if (websocket_header_is_reserved(header.name))
                return refuse(u8"A WebSocket request header is reserved for the handshake.");

            bool replaced { false };
            for (http_header& existing : collected)
                if (same_header_name(existing.name, header.name))
                {
                    existing = header;
                    replaced = true;
                    break;
                }
            if (replaced == false)
                collected.push_back(header);
        }

        std::u8string offered {};
        for (std::size_t index { 0 }; index < subprotocols.size(); ++index)
        {
            const std::u8string& subprotocol { subprotocols[index] };
            if (is_http_token(subprotocol) == false)
                return refuse(u8"A WebSocket subprotocol is not a token.");
            for (std::size_t earlier { 0 }; earlier < index; ++earlier)
                if (subprotocols[earlier] == subprotocol)
                    return refuse(u8"A WebSocket subprotocol is given twice.");
            if (offered.empty() == false)
                offered += u8", ";
            offered += subprotocol;
        }
        if (offered.empty() == false)
            collected.push_back(http_header { std::u8string { u8"Sec-WebSocket-Protocol" }, std::move(offered) });
        return true;
    }

    bool websocket_subprotocol_accepted(const std::span<const std::u8string> requested, const std::u8string_view selected) noexcept
    {
        if (selected.empty())
            return true;
        for (const std::u8string& subprotocol : requested)
            if (subprotocol == selected)
                return true;
        return false;
    }

    bool check_request_method(const http_request& request, http_error& failure)
    {
        if (request.method != http_method::extension)
        {
            if (request.method_name.empty())
                return true;
            failure = make_http_error(http_error_kind::invalid_method, u8"A method name is given but the method is not http_method::extension.");
            return false;
        }
        if (is_http_token(request.method_name) == false)
        {
            failure = make_http_error(http_error_kind::invalid_method, u8"The extension method name is not an RFC 9110 token.");
            return false;
        }
        // 표준 동사는 값으로 적는다 — 이름으로도 적을 수 있으면 두 길의 규칙(몸·재지정)이 갈린다.
        constexpr std::u8string_view reserved[] { u8"GET", u8"HEAD", u8"POST", u8"PUT", u8"PATCH", u8"DELETE", u8"OPTIONS", u8"CONNECT" };
        for (const std::u8string_view name : reserved)
            if (request.method_name == name)
            {
                failure = make_http_error(http_error_kind::invalid_method, u8"The extension method name is a standard method or CONNECT.");
                return false;
            }
        return true;
    }

    std::optional<http_method> redirected_method(const http_method method, const int status) noexcept
    {
        if (status == 303)
        {
            if (method == http_method::extension)
                return std::nullopt;
            return method == http_method::head ? http_method::head : http_method::get;
        }
        if ((status == 301 || status == 302) && method == http_method::post)
            return http_method::get;
        return method;
    }

    bool failure_is_permanent(const http_error_kind kind) noexcept
    {
        return kind == http_error_kind::invalid_url || kind == http_error_kind::unsupported_scheme || kind == http_error_kind::invalid_header || kind == http_error_kind::invalid_method;
    }

    std::u8string count_text(const std::size_t value)
    {
        if (value == 0)
            return std::u8string { u8"0" };

        std::u8string text {};
        std::size_t rest { value };
        while (rest != 0)
        {
            text.insert(text.begin(), static_cast<char8_t>(static_cast<std::size_t>(u8'0') + rest % 10u));
            rest /= 10u;
        }
        return text;
    }
}

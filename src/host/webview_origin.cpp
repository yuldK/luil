#include "host/webview_origin.h"

#include <cstddef>
#include <cstdint>

namespace luil {
    namespace {
        [[nodiscard]] char8_t lower_ascii(const char8_t letter) noexcept
        {
            if (letter >= u8'A' && letter <= u8'Z')
                return static_cast<char8_t>(letter - u8'A' + u8'a');
            return letter;
        }

        [[nodiscard]] bool digit(const char8_t letter) noexcept
        {
            return letter >= u8'0' && letter <= u8'9';
        }

        [[nodiscard]] bool name_letter(const char8_t letter) noexcept
        {
            const char8_t lower { lower_ascii(letter) };
            return (lower >= u8'a' && lower <= u8'z') || digit(letter) || letter == u8'-' || letter == u8'.' || letter == u8'_';
        }

        [[nodiscard]] bool address_letter(const char8_t letter) noexcept
        {
            const char8_t lower { lower_ascii(letter) };
            return (lower >= u8'a' && lower <= u8'f') || digit(letter) || letter == u8':' || letter == u8'.';
        }

        // `http`·`https`와 그 기본 port다. 그 밖의 scheme은 0이다.
        [[nodiscard]] std::uint32_t default_port(const std::u8string_view scheme) noexcept
        {
            if (scheme == u8"http")
                return 80;
            if (scheme == u8"https")
                return 443;
            return 0;
        }

        // `file:`로 시작하는가. scheme의 대소문자는 가리지 않는다.
        [[nodiscard]] bool file_address(const std::u8string_view text) noexcept
        {
            constexpr std::u8string_view scheme { u8"file:" };
            if (text.size() < scheme.size())
                return false;
            for (std::size_t index { 0 }; index < scheme.size(); ++index)
                if (lower_ascii(text[index]) != scheme[index])
                    return false;
            return true;
        }

        // userinfo를 뗀 `host[:port]`를 `scheme://` 뒤에 붙인다. 읽지 못하는 글자가 하나라도 있으면 비어 있다.
        [[nodiscard]] std::optional<std::u8string> join_origin(const std::u8string_view scheme, const std::u8string_view authority)
        {
            std::size_t host_end { 0 };
            if (authority.starts_with(u8'['))
            {
                host_end = 1;
                while (host_end < authority.size() && address_letter(authority[host_end]))
                    ++host_end;
                if (host_end == 1 || host_end == authority.size() || authority[host_end] != u8']')
                    return std::nullopt;
                ++host_end;
            }
            else
            {
                while (host_end < authority.size() && name_letter(authority[host_end]))
                    ++host_end;
                if (host_end == 0)
                    return std::nullopt;
            }

            std::uint32_t port { default_port(scheme) };
            if (host_end < authority.size())
            {
                const std::u8string_view digits { authority.substr(host_end + 1) };
                if (authority[host_end] != u8':' || digits.empty())
                    return std::nullopt;
                port = 0;
                for (const char8_t letter : digits)
                {
                    if (digit(letter) == false)
                        return std::nullopt;
                    port = port * 10 + static_cast<std::uint32_t>(letter - u8'0');
                    if (port > 65535)
                        return std::nullopt;
                }
            }

            std::u8string origin { scheme };
            origin += u8"://";
            for (const char8_t letter : authority.substr(0, host_end))
                origin.push_back(lower_ascii(letter));
            if (port != default_port(scheme))
            {
                origin.push_back(u8':');
                for (const char letter : std::to_string(port))
                    origin.push_back(static_cast<char8_t>(letter));
            }
            return origin;
        }

        // 소문자로 적은 `http`·`https`와 `://` 뒤의 나머지다.
        struct web_address
        {
            std::u8string scheme {};
            std::u8string_view rest {};
        };

        [[nodiscard]] std::optional<web_address> split_web_address(const std::u8string_view text)
        {
            const std::size_t colon { text.find(u8':') };
            if (colon == std::u8string_view::npos || text.substr(colon).starts_with(u8"://") == false)
                return std::nullopt;
            web_address address {};
            for (const char8_t letter : text.substr(0, colon))
                address.scheme.push_back(lower_ascii(letter));
            if (default_port(address.scheme) == 0)
                return std::nullopt;
            address.rest = text.substr(colon + 3);
            return address;
        }
    }

    std::optional<std::u8string> webview_target_origin(const std::u8string_view origin)
    {
        const std::optional<web_address> address { split_web_address(origin) };
        if (address.has_value() == false)
            return std::nullopt;
        std::u8string_view authority { address->rest };
        if (authority.ends_with(u8'/'))
            authority.remove_suffix(1);
        return join_origin(address->scheme, authority);
    }

    std::optional<std::u8string> webview_document_origin(const std::u8string_view url)
    {
        const std::optional<web_address> address { split_web_address(url) };
        if (address.has_value() == false)
            return std::nullopt;
        // `http`·`https`에서는 브라우저가 `\`도 `/`처럼 읽는다.
        std::u8string_view authority { address->rest.substr(0, address->rest.find_first_of(u8"/?#\\")) };
        if (const std::size_t at { authority.rfind(u8'@') }; at != std::u8string_view::npos)
            authority.remove_prefix(at + 1);
        return join_origin(address->scheme, authority);
    }

    bool webview_targets_local_files(const std::u8string_view post_origin) noexcept
    {
        if (file_address(post_origin) == false)
            return false;
        const std::u8string_view rest { post_origin.substr(post_origin.find(u8':') + 1) };
        return rest == u8"//" || rest == u8"///";
    }

    webview_post_verdict judge_webview_post(const std::u8string_view post_origin, const std::u8string_view document_url, const bool navigating)
    {
        if (post_origin.empty())
            return webview_post_verdict::no_target_origin;
        const bool local_files { webview_targets_local_files(post_origin) };
        const std::optional<std::u8string> wanted { webview_target_origin(post_origin) };
        if (local_files == false && wanted.has_value() == false)
            return webview_post_verdict::invalid_target_origin;
        if (navigating)
            return webview_post_verdict::navigation_in_progress;
        if (local_files ? file_address(document_url) == false : webview_document_origin(document_url) != wanted)
            return webview_post_verdict::origin_mismatch;
        return webview_post_verdict::send;
    }

    std::u8string_view webview_post_drop_reason(const webview_post_verdict verdict) noexcept
    {
        switch (verdict)
        {
        case webview_post_verdict::send:
            return {};
        case webview_post_verdict::no_target_origin:
            return u8"post message: no target origin";
        case webview_post_verdict::invalid_target_origin:
            return u8"post message: invalid target origin";
        case webview_post_verdict::navigation_in_progress:
            return u8"post message: navigation in progress";
        case webview_post_verdict::origin_mismatch:
            return u8"post message: origin mismatch";
        case webview_post_verdict::invalid_message:
            return u8"post message: invalid JSON";
        }
        return {};
    }
}

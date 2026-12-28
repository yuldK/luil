#pragma once

#include "luil/net/http_message.h"
#include "net/http_request_rules.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>

// 전송을 직접 모는 백엔드(Android·macOS·iOS)가 함께 쓰는 순수 규칙이다. OS 호출이 없어 어느 플랫폼에서나 시험한다
// (http_engine_rules_tests.cpp). WinHTTP 백엔드는 `stall_watch`(큰 몸을 나눠 쓸 때 보내기 시한을 직접 잰다), 글자·
// charset 이름 도우미, 길이 헤더의 해석, 읽을 수 없는 `Location`·답·되풀이의 판정을 함께 쓴다. 출처 판정과 별칭표는 제 것이 있다 — 주소는
// WinHTTP가 읽는 규칙으로 갈라야 하고, 이름은 코드 페이지 번호로 옮긴다.
namespace luil::net {
    [[nodiscard]] inline char8_t lower_ascii(const char8_t byte) noexcept
    {
        return byte >= u8'A' && byte <= u8'Z' ? static_cast<char8_t>(byte - u8'A' + u8'a') : byte;
    }

    [[nodiscard]] inline bool same_ascii_ci(const std::u8string_view left, const std::u8string_view right) noexcept
    {
        if (left.size() != right.size())
            return false;
        for (std::size_t index { 0 }; index < left.size(); ++index)
            if (lower_ascii(left[index]) != lower_ascii(right[index]))
                return false;
        return true;
    }

    // 헤더에서 온 charset 이름의 앞뒤 공백과 탭을 뗀다.
    [[nodiscard]] inline std::u8string_view trimmed_charset(std::u8string_view charset) noexcept
    {
        while (charset.empty() == false && (charset.front() == u8' ' || charset.front() == u8'\t'))
            charset.remove_prefix(1);
        while (charset.empty() == false && (charset.back() == u8' ' || charset.back() == u8'\t'))
            charset.remove_suffix(1);
        return charset;
    }

    // 이름이 말하는 표보다 넓은 표로 읽는 charset 묶음이다.
    enum class charset_family
    {
        // 묶음에 없다. 이름 그대로 플랫폼의 표에 맡긴다.
        other,
        // EUC-KR은 확장 한글까지 읽는다 (CP949).
        korean,
        // Shift_JIS는 CP932다.
        japanese,
        // ISO-8859-1이라 적고 windows-1252를 보내는 서버가 흔하다 (0x80~0x9F에 따옴표가 든다).
        latin1,
    };

    struct charset_alias
    {
        std::u8string_view name {};
        charset_family family { charset_family::other };
    };

    // Android와 macOS·iOS의 변환기가 함께 보는 별칭표다. Windows의 표(net/winhttp/http_text_transcode.cpp)와 같은 문자
    // 집합으로 읽어야 한다 (http_text_transcode_tests.cpp가 견준다).
    inline constexpr std::array<charset_alias, 24> charset_aliases {
        charset_alias { u8"euc-kr", charset_family::korean },
        charset_alias { u8"ks_c_5601-1987", charset_family::korean },
        charset_alias { u8"ks_c_5601-1989", charset_family::korean },
        charset_alias { u8"ksc5601", charset_family::korean },
        charset_alias { u8"ksc_5601", charset_family::korean },
        charset_alias { u8"korean", charset_family::korean },
        charset_alias { u8"cp949", charset_family::korean },
        charset_alias { u8"windows-949", charset_family::korean },
        charset_alias { u8"uhc", charset_family::korean },
        charset_alias { u8"shift_jis", charset_family::japanese },
        charset_alias { u8"shift-jis", charset_family::japanese },
        charset_alias { u8"sjis", charset_family::japanese },
        charset_alias { u8"x-sjis", charset_family::japanese },
        charset_alias { u8"ms_kanji", charset_family::japanese },
        charset_alias { u8"cp932", charset_family::japanese },
        charset_alias { u8"windows-31j", charset_family::japanese },
        charset_alias { u8"iso-8859-1", charset_family::latin1 },
        charset_alias { u8"iso8859-1", charset_family::latin1 },
        charset_alias { u8"iso_8859-1", charset_family::latin1 },
        charset_alias { u8"latin1", charset_family::latin1 },
        charset_alias { u8"latin-1", charset_family::latin1 },
        charset_alias { u8"l1", charset_family::latin1 },
        charset_alias { u8"cp819", charset_family::latin1 },
        charset_alias { u8"csisolatin1", charset_family::latin1 },
    };

    [[nodiscard]] inline charset_family find_charset_family(const std::u8string_view charset) noexcept
    {
        const std::u8string_view name { trimmed_charset(charset) };
        for (const charset_alias& entry : charset_aliases)
            if (same_ascii_ci(name, entry.name))
                return entry.family;
        return charset_family::other;
    }

    // 오류 글에 charset 이름을 싣는 자리다. **ASCII만 옮기고 나머지는 `?`다** — 이 글이 `parse_error`를 거쳐 그리기까지
    // 가므로 올바른 UTF-8이어야 하는데, 헤더는 밖에서 오는 값이라 무엇이 들었는지 알 수 없다 (text/utf8_text.h).
    inline void append_charset(std::u8string& output, const std::u8string_view charset)
    {
        for (const char8_t byte : charset)
            output.push_back(byte >= 0x20u && byte < 0x7Fu ? byte : u8'?');
    }

    // 깨진 바이트를 대체 문자로 바꿔 옮긴 글과 함께 남기는 말이다.
    [[nodiscard]] inline std::u8string lossy_charset_note(const std::u8string_view charset)
    {
        std::u8string message { u8"Some bytes are not valid " };
        append_charset(message, charset);
        message += u8"; they were replaced.";
        return message;
    }

    // 표에 없는 바이트에서 통째로 실패하는 변환기(CoreFoundation)로 깨진 글을 살린다.
    //  - `decode(span)`은 조각 전체를 옮긴 UTF-8이고, 못 옮기면 빈 optional이다.
    //  - 옮기지 못한 자리는 바이트 하나를 U+FFFD로 바꾸고 `replaced`를 켠다.
    //  - 큰 조각으로 옮기고 실패한 조각 안에서만 한 글자씩 걷는다. 글 전체를 글자마다 옮기면 큰 본문에서 변환기를
    //    바이트 수만큼 부른다.
    //  - **앞 바이트를 기억해야 읽는 부호화(ISO-2022 따위)에는 쓰지 않는다.** 중간에서 끊어 옮긴 글이 달라진다.
    template <typename Decode>
    [[nodiscard]] std::u8string decode_replacing_invalid(const std::span<const std::uint8_t> bytes, Decode&& decode, bool& replaced)
    {
        constexpr std::size_t block_bytes { 4096u };
        // 가장 긴 글자의 바이트 수다 (GB 18030).
        constexpr std::size_t character_bytes { 4u };

        std::u8string text {};
        std::size_t at { 0 };
        // 여기 앞까지는 한 글자씩 옮긴다.
        std::size_t stepping_end { 0 };
        const auto take = [&](const std::size_t length) {
            const std::optional<std::u8string> part { decode(bytes.subspan(at, length)) };
            if (part.has_value() == false || part->empty())
                return false;
            text += *part;
            at += length;
            return true;
        };
        while (at < bytes.size())
        {
            if (at >= stepping_end)
            {
                const std::size_t block { std::min(block_bytes, bytes.size() - at) };
                // 조각 끝에서 잘린 글자가 있으면 그만큼 물려 다시 옮긴다.
                bool taken { false };
                for (std::size_t back { 0 }; taken == false && back < character_bytes && back < block; ++back)
                    taken = take(block - back);
                if (taken == false)
                    stepping_end = at + block;
                continue;
            }

            bool taken { false };
            for (std::size_t length { 1 }; taken == false && length <= character_bytes && length <= bytes.size() - at; ++length)
                taken = take(length);
            if (taken == false)
            {
                text += u8"\uFFFD";
                replaced = true;
                ++at;
            }
        }
        return text;
    }

    // 전송 한 구간의 멈춤을 재는 시계다. 그 구간의 시한을 플랫폼이 재 주지 않는 백엔드가 쓴다. 진척이 있을 때마다
    // 다시 서므로 구간 전체의 길이가 아니라 **아무 일도 없는 시간**의 상한이다 (http_request의 구간 시한).
    struct stall_watch
    {
        // 선 시계만 뜻이 있다.
        bool armed { false };
        std::chrono::milliseconds limit { 0 };
        std::chrono::steady_clock::time_point since {};
        // 넘겼을 때의 오류 글이다. 문자열 literal을 가리킨다.
        std::u8string_view message {};

        // 0 이하의 상한은 재지 않는다는 뜻이다 (다른 백엔드의 구간 시한과 같다). 이미 선 시계는 내린다.
        void start(const std::chrono::milliseconds value, const std::u8string_view text, const std::chrono::steady_clock::time_point now) noexcept
        {
            armed = value > std::chrono::milliseconds::zero();
            limit = value;
            since = now;
            message = text;
        }

        void progress(const std::chrono::steady_clock::time_point now) noexcept
        {
            since = now;
        }

        void stop() noexcept
        {
            armed = false;
        }

        // 남은 시간이다. 지났으면 0이다. 흐른 시간을 상한에서 빼므로 아주 큰 상한도 넘치지 않는다.
        [[nodiscard]] std::chrono::milliseconds remaining(const std::chrono::steady_clock::time_point now) const noexcept
        {
            const auto idle { std::chrono::duration_cast<std::chrono::milliseconds>(now - since) };
            return idle >= limit ? std::chrono::milliseconds::zero() : limit - idle;
        }

        [[nodiscard]] bool expired(const std::chrono::steady_clock::time_point now) const noexcept
        {
            return armed && remaining(now) <= std::chrono::milliseconds::zero();
        }
    };

    // 두 구간을 가를 수 없을 때의 상한이다. 따로였다면 허락했을 요청을 끊지 않게 합으로 본다. 어느 하나라도
    // 0 이하(재지 않음)면 합도 재지 않고, 넘치면 가장 큰 값이다.
    [[nodiscard]] inline std::chrono::milliseconds combined_timeout(const std::chrono::milliseconds left, const std::chrono::milliseconds right) noexcept
    {
        if (left <= std::chrono::milliseconds::zero() || right <= std::chrono::milliseconds::zero())
            return std::chrono::milliseconds::zero();
        return left > std::chrono::milliseconds::max() - right ? std::chrono::milliseconds::max() : left + right;
    }

    // `Location`을 따라갈 수 있는 상태인가. 따라갈지는 정책과 동사가 더 정한다 (`redirected_method`).
    [[nodiscard]] inline bool is_redirect_status(const int status) noexcept
    {
        return status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
    }

    enum class redirect_action
    {
        // 다음 요청을 보낸다.
        follow,
        // 따라가지 않는다. 이 답이 그대로 답이다.
        answer,
        // 따라갈 걸음이지만 `max_redirects`를 넘었다.
        too_many,
    };

    struct redirect_step
    {
        redirect_action action { redirect_action::answer };
        // 다음 요청의 동사다. `follow`일 때만 뜻이 있다.
        http_method method { http_method::get };
    };

    // 재지정을 스스로 따라가는 백엔드의 한 걸음 판정이다. `followed`는 지금까지 따라간 횟수다.
    //  - **동사를 횟수보다 먼저 본다.** 따라가지 않는 걸음(확장 메서드의 303)은 횟수에 세지 않으므로, 상한에 닿은 채
    //    만나도 그 303이 답이다.
    //  - 정책(`http_redirect_policy`), 몸 있는 요청, 갈 수 없는 주소는 부르는 쪽이 먼저 거른다.
    [[nodiscard]] inline redirect_step decide_redirect(const http_method method, const int status, const int followed, const int max_redirects) noexcept
    {
        if (is_redirect_status(status) == false)
            return { redirect_action::answer, method };
        const std::optional<http_method> next { redirected_method(method, status) };
        if (next.has_value() == false)
            return { redirect_action::answer, method };
        return { followed >= max_redirects ? redirect_action::too_many : redirect_action::follow, *next };
    }

    // 이 걸음이 GET으로 다시 묻는 것이라 앱이 단 `Content-Type`을 떼는가. HEAD 밖의 303(GET이 만난 303도 든다)과
    // POST의 301·302다. 몸 없는 요청에 몸의 형을 말하는 헤더는 뜻이 없고, WinHTTP가 이 걸음에서 떼며 끌 길이 없어
    // 다른 백엔드가 맞춘다. 다른 헤더는 건드리지 않는다.
    [[nodiscard]] inline bool redirect_drops_content_type(const http_method method, const int status) noexcept
    {
        if (status == 303)
            return method != http_method::head && method != http_method::extension;
        return (status == 301 || status == 302) && method == http_method::post;
    }

    // 백엔드가 앱 대신 적을 `Accept-Encoding`이다. 빈 글이면 적지 않는다. 앱이 그 이름의 줄을 적었으면 값이 비어도
    // 빈 글이다.
    //  - `decompress`가 참이면 `compressed`를 적는다. 압축을 시스템이 청하는 백엔드(macOS·iOS)는 빈 글을 넘긴다.
    //  - 거짓이면 압축하지 말라고(`identity`) 적는다.
    [[nodiscard]] inline std::u8string_view added_accept_encoding(const std::span<const http_header> headers, const bool decompress, const std::u8string_view compressed) noexcept
    {
        if (has_header(headers, u8"accept-encoding"))
            return {};
        return decompress ? compressed : std::u8string_view { u8"identity" };
    }

    // 몸이 오는 답인가. HEAD와 1xx·204·304의 답에는 몸이 없다 — 그 `Content-Length`는 오지 않을 몸의 크기라 상한과
    // 견주지 않는다.
    [[nodiscard]] inline bool response_has_body(const http_method method, const int status) noexcept
    {
        const bool informational { status >= 100 && status < 200 };
        return method != http_method::head && status != 204 && status != 304 && informational == false;
    }

    // 답의 `Content-Length`다. 없거나 숫자가 아니거나 넘치면 0이다. 길이를 모르는 답으로 다루고, 몸의 상한은 받는
    // 동안 잰다. 몸의 끝은 플랫폼의 스택이 정하고 이 값은 미리 보는 힌트라, 못 읽었다고 답을 거절하지 않는다.
    [[nodiscard]] inline std::size_t content_length_or_zero(const std::u8string_view text) noexcept
    {
        std::size_t value { 0 };
        const auto* const first { reinterpret_cast<const char*>(text.data()) };
        const auto [end, error] { std::from_chars(first, first + text.size(), value) };
        return error == std::errc {} && end == first + text.size() ? value : 0u;
    }

    // 끝났다고 온 몸이 선언한 길이보다 짧은가. 상대가 연결을 곱게 닫으면 몸의 끝만 알리는 전송(WinHTTP)이 있어, 잘린 몸을
    // 온전한 답과 가르는 자리다.
    //  - `decoded`는 플랫폼이 압축을 풀어 건넨 답인가다. 그때의 길이는 푼 크기가 아니라 견주지 않는다.
    //  - 덩어리로 오는 답의 길이 줄은 뜻이 없고, 못 읽는 길이는 모르는 길이다. 둘 다 견주지 않는다.
    [[nodiscard]] inline bool response_body_is_short(const http_method method, const int status, const std::span<const http_header> headers, const bool decoded, const std::size_t received) noexcept
    {
        if (response_has_body(method, status) == false || decoded || find_header(headers, u8"transfer-encoding").empty() == false)
            return false;
        return received < content_length_or_zero(find_header(headers, u8"content-length"));
    }

    // 선언한 길이만으로 몸이 상한을 넘는가. 넘으면 한 바이트도 읽지 않고 `body_too_large`로 끝낸다.
    //  - `decoded`는 백엔드가 압축을 풀어 건네는 답인가다. 그때의 길이는 푼 크기가 아니라 견주지 않고, 받는 동안 푼
    //    바이트로 잰다. 풀지 않는 부호화(`identity`, `br`)는 선의 바이트가 곧 몸이라 견준다.
    [[nodiscard]] inline bool declared_body_exceeds(const http_method method, const int status, const std::span<const http_header> headers, const bool decoded, const std::size_t limit) noexcept
    {
        return response_has_body(method, status) && decoded == false && content_length_or_zero(find_header(headers, u8"content-length")) > limit;
    }

    // 방금 끝난 회차가 되풀이의 마지막인가. `rounds`는 그 회차까지 띄운 수다. 정한 횟수를 채웠거나 되풀이해도 같은
    // 실패면 마지막이다.
    [[nodiscard]] inline bool heartbeat_round_is_last(const http_heartbeat& schedule, const std::uint64_t rounds, const http_error_kind failure) noexcept
    {
        return (schedule.max_rounds != 0 && rounds >= schedule.max_rounds) || failure_is_permanent(failure);
    }

    [[nodiscard]] inline bool is_scheme_character(const char8_t byte) noexcept
    {
        return (byte >= u8'a' && byte <= u8'z') || (byte >= u8'A' && byte <= u8'Z') || (byte >= u8'0' && byte <= u8'9') || byte == u8'+' || byte == u8'-' || byte == u8'.';
    }

    // URL의 출처다 (scheme·host·port). 재지정이 다른 출처로 가는지 견주는 데 쓴다.
    struct url_origin
    {
        bool valid { false };
        bool secure { false };
        std::u8string host {};
        unsigned int port { 0 };
    };

    // 절대 http·https URL을 출처까지만 가른다. 경로와 질의는 플랫폼의 URL 해석기가 읽는다.
    //
    // 선을 건드리기 **전**에 거절할 것을 가르는 자리다 (`send`가 동기 실패로 답한다). 여기서 통과한 것을
    // 플랫폼이 거절하면 답으로 온다.
    //  - **authority의 역슬래시는 거절한다.** 접속을 정하는 해석기가 `\`에서 호스트를 끝내면
    //    `https://other\@host/`의 호스트가 여기서는 `host`, 선에서는 `other`가 되어, 같은 출처로 판정한 앱의
    //    비밀 헤더가 `other`로 나간다. 두 해석이 갈릴 수 있는 글은 받지 않는다.
    [[nodiscard]] inline url_origin parse_origin(const std::u8string_view url, http_error& failure)
    {
        url_origin origin {};
        const std::size_t scheme_end { url.find(u8':') };
        const bool has_scheme { scheme_end != std::u8string_view::npos && scheme_end > 0 && std::all_of(url.begin(), url.begin() + static_cast<std::ptrdiff_t>(scheme_end), is_scheme_character) };
        if (has_scheme == false)
        {
            failure = make_http_error(http_error_kind::invalid_url, u8"The URL is not an absolute http or https URL.");
            return origin;
        }

        const std::u8string_view scheme { url.substr(0, scheme_end) };
        if (same_ascii_ci(scheme, u8"https"))
            origin.secure = true;
        else if (same_ascii_ci(scheme, u8"http") == false)
        {
            failure = make_http_error(http_error_kind::unsupported_scheme, u8"Only http and https URLs are supported.");
            return origin;
        }

        const std::u8string_view rest { url.substr(scheme_end + 1u) };
        if (rest.starts_with(u8"//") == false)
        {
            failure = make_http_error(http_error_kind::invalid_url, u8"The URL has no authority.");
            return origin;
        }
        for (const char8_t byte : url)
        {
            if (byte <= 0x20u || byte == 0x7Fu)
            {
                failure = make_http_error(http_error_kind::invalid_url, u8"The URL contains a space or a control character.");
                return origin;
            }
        }

        std::u8string_view authority { rest.substr(2) };
        authority = authority.substr(0, authority.find_first_of(u8"/?#"));
        if (authority.find(u8'\\') != std::u8string_view::npos)
        {
            failure = make_http_error(http_error_kind::invalid_url, u8"The URL authority contains a backslash.");
            return origin;
        }
        if (const std::size_t at { authority.rfind(u8'@') }; at != std::u8string_view::npos)
            authority.remove_prefix(at + 1u);

        std::u8string_view host { authority };
        std::u8string_view port_text {};
        if (host.starts_with(u8'['))
        {
            const std::size_t close { host.find(u8']') };
            if (close == std::u8string_view::npos)
            {
                failure = make_http_error(http_error_kind::invalid_url, u8"The URL host is not valid.");
                return origin;
            }
            if (close + 1u < host.size())
            {
                if (host[close + 1u] != u8':')
                {
                    failure = make_http_error(http_error_kind::invalid_url, u8"The URL host is not valid.");
                    return origin;
                }
                port_text = host.substr(close + 2u);
            }
            host = host.substr(0, close + 1u);
        }
        else if (const std::size_t colon { host.rfind(u8':') }; colon != std::u8string_view::npos)
        {
            port_text = host.substr(colon + 1u);
            host = host.substr(0, colon);
        }
        if (host.empty())
        {
            failure = make_http_error(http_error_kind::invalid_url, u8"The URL has no host.");
            return origin;
        }

        origin.port = origin.secure ? 443u : 80u;
        if (port_text.empty() == false)
        {
            unsigned int port { 0 };
            const auto* const first { reinterpret_cast<const char*>(port_text.data()) };
            const auto [end, error] { std::from_chars(first, first + port_text.size(), port) };
            if (error != std::errc {} || end != first + port_text.size() || port == 0 || port > 65535u)
            {
                failure = make_http_error(http_error_kind::invalid_url, u8"The URL port is not valid.");
                return origin;
            }
            origin.port = port;
        }
        origin.host = host;
        origin.valid = true;
        return origin;
    }

    // 절대 주소의 scheme이다 (RFC 3986). 상대 주소면 빈 view다.
    [[nodiscard]] inline std::u8string_view url_scheme(const std::u8string_view url) noexcept
    {
        const std::size_t end { url.find(u8':') };
        if (end == std::u8string_view::npos || end == 0)
            return {};
        const char8_t first { lower_ascii(url.front()) };
        const std::u8string_view scheme { url.substr(0, end) };
        return first >= u8'a' && first <= u8'z' && std::all_of(scheme.begin(), scheme.end(), is_scheme_character) ? scheme : std::u8string_view {};
    }

    // 따라갈 걸음의 `Location`이 갈 곳을 적었지만 읽을 수 없는가 (호스트가 없거나 포트가 틀렸다). 참이면 그 걸음은
    // `invalid_url`이다. `from`은 그 3xx를 준 주소다.
    //  - 따라가지 않는 곳(http·https가 아닌 곳, https에서 http)은 거짓이다. 읽을 것 없이 그 3xx가 답이다.
    //  - 상대 주소와 빈 `Location`은 거짓이다. 적은 호스트가 없다.
    //  - authority의 `\`는 거짓이다. 백엔드마다 정한 규칙이 따로 있다 (`parse_origin`).
    [[nodiscard]] inline bool redirect_location_is_unreadable(const std::u8string_view from, const std::u8string_view location)
    {
        const std::u8string_view scheme { url_scheme(location) };
        const bool secure { same_ascii_ci(scheme, u8"https") };
        if (scheme.empty() == false && secure == false && (same_ascii_ci(scheme, u8"http") == false || same_ascii_ci(url_scheme(from), u8"https")))
            return false;
        const std::u8string_view rest { scheme.empty() ? location : location.substr(scheme.size() + 1u) };
        if (scheme.empty() && rest.starts_with(u8"//") == false)
            return false;

        // 경로의 글자는 플랫폼의 해석기가 고쳐 읽기도 하므로 authority까지만 본다.
        const std::u8string_view target { rest.substr(0, rest.find_first_of(u8"/?#", 2u)) };
        http_error ignored {};
        return target.find(u8'\\') == std::u8string_view::npos && parse_origin(std::u8string { u8"http:" }.append(target), ignored).valid == false;
    }

    [[nodiscard]] inline bool same_origin(const url_origin& left, const url_origin& right) noexcept
    {
        return left.valid && right.valid && left.secure == right.secure && left.port == right.port && same_ascii_ci(left.host, right.host);
    }

    // 우리가 가른 호스트와 플랫폼의 해석기가 읽은 호스트가 같은가. 접속할 곳은 플랫폼이 정하므로, 다르면 부르는 쪽은 다른
    // 출처로 보고 앱의 헤더를 지운다.
    //  - IPv6의 대괄호는 해석기에 따라 붙기도 빠지기도 해 양쪽에서 뗀다. 대소문자는 접는다.
    //  - 어느 쪽이든 비었으면 다르다. 읽지 못한 것을 같다고 하면 비밀이 새는 쪽으로 틀린다.
    [[nodiscard]] inline bool same_host(std::u8string_view parsed, std::u8string_view platform) noexcept
    {
        for (std::u8string_view* const host : { &parsed, &platform })
            if (host->size() >= 2u && host->front() == u8'[' && host->back() == u8']')
                *host = host->substr(1u, host->size() - 2u);
        return parsed.empty() == false && same_ascii_ci(parsed, platform);
    }
}

#include "net/smb_rules.h"

#include "luil/text/utf8_text.h"

#include <algorithm>
#include <cerrno>
#include <limits>
#include <string>
#include <utility>

namespace luil::net {
    namespace {
        [[nodiscard]] bool has_control(const std::u8string_view text) noexcept
        {
            for (const char8_t character : text)
                if (character < 0x20 || character == 0x7f)
                    return true;
            return false;
        }

        // 서버·공유 이름의 글자 규칙이다. 경로 구분자와 공백이 있으면 다른 것을 가리키게 된다.
        [[nodiscard]] bool plain_name(const std::u8string_view text) noexcept
        {
            if (text.empty() || has_control(text))
                return false;
            for (const char8_t character : text)
                if (character == u8' ' || character == u8'/' || character == u8'\\')
                    return false;
            return true;
        }

        [[nodiscard]] smb_error invalid(const std::u8string_view message)
        {
            smb_error error {};
            error.kind = smb_error_kind::invalid_request;
            error.message = message;
            return error;
        }

        // 사람이 읽을 이름이다. 올바른 UTF-8이 아닌 바이트와 NUL·제어 문자는 대체 글자(U+FFFD)가 된다.
        [[nodiscard]] std::u8string readable_name(const std::u8string_view name)
        {
            const std::u8string valid { text::utf8_is_valid(name) ? std::u8string { name } : text::utf8_replace_invalid(name) };
            std::u8string result {};
            result.reserve(valid.size());
            for (const char8_t character : valid)
            {
                if (character < 0x20 || character == 0x7f)
                    result += text::utf8_encode(text::utf8_replacement_character);
                else
                    result.push_back(character);
            }
            return result;
        }

        // 사용자 계정으로 하는 로그온인가. guest와 암호가 빈 로그온은 서명 열쇠가 있다고 보지 않는다.
        [[nodiscard]] bool has_account(const smb_location& location) noexcept
        {
            if (location.user.empty() || location.password.empty())
                return false;
            constexpr std::u8string_view guest { u8"guest" };
            const auto same_letter = [](const char8_t left, const char8_t right) {
                const char8_t folded { left >= u8'A' && left <= u8'Z' ? static_cast<char8_t>(left - u8'A' + u8'a') : left };
                return folded == right;
            };
            return std::ranges::equal(location.user, guest, same_letter) == false;
        }
    }

    bool check_smb_request(const smb_request& request, const std::size_t max_read_bytes, smb_error& failure)
    {
        const smb_location& location { request.location };
        if (plain_name(location.server) == false)
        {
            failure = invalid(u8"The server is empty or has spaces, slashes or control characters.");
            return false;
        }
        // 공유 이름의 상한은 SMB가 정한 80자다. 공유 목록은 공유를 보지 않는다.
        if (request.operation != smb_operation::shares && (plain_name(location.share) == false || location.share.size() > 80u))
        {
            failure = invalid(u8"The share name is empty, too long, or has spaces, slashes or control characters.");
            return false;
        }
        if (has_control(location.domain) || has_control(location.user))
        {
            failure = invalid(u8"The domain or user name has control characters.");
            return false;
        }
        if (location.password.find(u8'\0') != std::u8string::npos)
        {
            failure = invalid(u8"The password has a NUL character.");
            return false;
        }
        if (request.operation != smb_operation::shares && (has_control(request.path) || request.path.find(u8'\\') != std::u8string::npos))
        {
            failure = invalid(u8"The path has control characters or backslashes. Separate it with '/'.");
            return false;
        }
        if (request.timeout.count() < 0)
        {
            failure = invalid(u8"The timeout is negative.");
            return false;
        }
        switch (request.operation)
        {
        case smb_operation::list:
        case smb_operation::stat:
        case smb_operation::shares:
            return true;
        case smb_operation::discover:
            failure = invalid(u8"Use smb_client::discover to find servers.");
            return false;
        case smb_operation::read:
            if (request.length == 0 || request.length > max_read_bytes)
            {
                failure = invalid(u8"The read length must be between 1 and max_read_bytes.");
                return false;
            }
            if (request.offset > std::numeric_limits<std::uint64_t>::max() - request.length)
            {
                failure = invalid(u8"The read range overflows.");
                return false;
            }
            return true;
        }
        failure = invalid(u8"The operation is not known.");
        return false;
    }

    bool smb_signing_required(const smb_location& location) noexcept
    {
        if (location.signing != smb_signing::automatic)
            return location.signing == smb_signing::required;
        return has_account(location);
    }

    smb_error smb_keyless_refusal(const smb_location& location)
    {
        if (smb_signing_required(location) && has_account(location) == false)
            return smb_error { smb_error_kind::signing_failed, u8"Signing is required but a guest or anonymous logon has no signing key.", 0 };
        if (location.encrypt && location.password.empty())
            return smb_error { smb_error_kind::invalid_request, u8"Encryption is required but a logon without a password has no encryption key.", 0 };
        return {};
    }

    smb_error smb_dialect_refusal(const smb_location& location, const std::uint16_t dialect)
    {
        if (location.encrypt == false || dialect == 0 || dialect >= smb_dialect_3_0)
            return {};
        return smb_error { smb_error_kind::cannot_connect, u8"Encryption is required but the server chose an SMB 2 dialect without encryption.", 0 };
    }

    smb_error smb_unchallenged_refusal(const smb_location& location, const std::uint64_t requests, const bool break_received)
    {
        const bool sign { smb_signing_required(location) };
        if (sign == false && location.encrypt == false)
            return {};
        const smb_error_kind kind { sign ? smb_error_kind::signing_failed : smb_error_kind::cannot_connect };
        if (requests < smb_challenged_requests)
            return smb_error { kind, u8"The server accepted the logon without a challenge, so the session has no secret key.", 0 };
        if (break_received)
            return smb_error { kind, u8"The server sent an oplock or lease break that was not asked for while connecting, so the session key cannot be trusted.", 0 };
        return {};
    }

    bool smb_signing_refused(const std::u8string_view message) noexcept
    {
        return message.starts_with(u8"Signing requested but server does not support signing.")
            || message.starts_with(u8"Signing required by server.")
            || message.starts_with(u8"Wrong signature in received PDU")
            || message.ends_with(u8"is not signed but signing is required");
    }

    std::string smb_share_path(const std::u8string_view path)
    {
        std::string result {};
        result.reserve(path.size());
        bool separator { false };
        for (const char8_t character : path)
        {
            if (character == u8'/')
            {
                separator = result.empty() == false;
                continue;
            }
            if (separator)
                result.push_back('/');
            separator = false;
            result.push_back(static_cast<char>(character));
        }
        return result;
    }

    std::u8string smb_last_component(const std::u8string_view path)
    {
        const std::string trimmed { smb_share_path(path) };
        const std::size_t slash { trimmed.rfind('/') };
        const std::string_view last { slash == std::string::npos ? std::string_view { trimmed } : std::string_view { trimmed }.substr(slash + 1) };
        return std::u8string { reinterpret_cast<const char8_t*>(last.data()), last.size() };
    }

    smb_error_kind smb_error_kind_for(const int status, const std::uint32_t nt_status, const bool connecting) noexcept
    {
        switch (nt_status)
        {
        case smb_status_wrong_password:
        case smb_status_logon_failure:
        case smb_status_account_restriction:
        case smb_status_password_expired:
        case smb_status_account_disabled:
            return smb_error_kind::logon_failure;
        case smb_status_access_denied:
            return smb_error_kind::access_denied;
        case smb_status_no_such_file:
        case smb_status_object_name_not_found:
        case smb_status_object_path_not_found:
        case smb_status_bad_network_name:
            return smb_error_kind::not_found;
        default:
            break;
        }
        switch (-status)
        {
        case ECONNREFUSED:
        case EHOSTUNREACH:
        case ENETUNREACH:
        case ETIMEDOUT:
        case ECONNRESET:
            return smb_error_kind::cannot_connect;
        case EACCES:
        case EPERM:
            return smb_error_kind::access_denied;
        case ENOENT:
            return smb_error_kind::not_found;
        default:
            break;
        }
        return connecting ? smb_error_kind::cannot_connect : smb_error_kind::failed;
    }

    bool smb_safe_name(const std::u8string_view name) noexcept
    {
        if (name.empty() || name == u8"." || name == u8".." || has_control(name))
            return false;
        return name.find_first_of(u8"/\\") == std::u8string_view::npos;
    }

    void smb_filter_found_servers(std::vector<smb_server_found>& servers)
    {
        // 이름과 호스트는 같은 망의 다른 기기가 정한 바이트인데, 공개 `u8string`은 올바른 UTF-8이어야 한다.
        // 호스트에 대체 글자를 넣으면 그 서버를 가리키지 않으므로 서버를 뺀다.
        std::erase_if(servers, [](const smb_server_found& server) { return text::utf8_is_valid(server.host) == false || smb_safe_name(server.host) == false; });
        for (smb_server_found& server : servers)
        {
            server.name = readable_name(server.name);
            std::erase_if(server.addresses, [](const std::u8string& address) { return smb_safe_name(address) == false; });
        }
        // 글자를 바꾼 이름이 있으면 차례가 달라진다.
        std::ranges::sort(servers, {}, &smb_server_found::name);
    }

    std::u8string smb_server_found::server() const
    {
        if (addresses.empty())
            return join_smb_server(host, port);
        return join_smb_server(addresses.front(), port);
    }

    smb_server_parts split_smb_server(const std::u8string_view server)
    {
        const auto whole = [server] { return smb_server_parts { std::u8string { server }, 445 }; };
        std::u8string_view host { server };
        std::u8string_view port {};
        if (server.starts_with(u8'['))
        {
            const std::size_t close { server.find(u8']') };
            if (close == std::u8string_view::npos)
                return whole();
            host = server.substr(1, close - 1);
            const std::u8string_view rest { server.substr(close + 1) };
            if (rest.empty() == false)
            {
                if (rest.front() != u8':')
                    return whole();
                port = rest.substr(1);
            }
        }
        else if (const std::size_t colon { server.find(u8':') }; colon != std::u8string_view::npos)
        {
            // 콜론이 둘 이상이면 괄호 없는 IPv6 주소다. 포트를 붙일 수 없다.
            if (server.find(u8':', colon + 1) != std::u8string_view::npos)
                return whole();
            host = server.substr(0, colon);
            port = server.substr(colon + 1);
        }
        smb_server_parts parts { std::u8string { host }, 445 };
        if (port.empty() == false)
        {
            std::uint32_t value { 0 };
            for (const char8_t digit : port)
            {
                if (digit < u8'0' || digit > u8'9' || value > 65535u)
                    return whole();
                value = value * 10u + static_cast<std::uint32_t>(digit - u8'0');
            }
            if (value == 0 || value > 65535u)
                return whole();
            parts.port = static_cast<std::uint16_t>(value);
        }
        return parts;
    }

    std::u8string join_smb_server(const std::u8string_view address, const std::uint16_t port)
    {
        const bool version6 { address.find(u8':') != std::u8string_view::npos };
        std::u8string text { version6 ? u8"[" + std::u8string { address } + u8"]" : std::u8string { address } };
        if (port != 445)
        {
            const std::string digits { std::to_string(port) };
            text += u8":";
            text.append(reinterpret_cast<const char8_t*>(digits.data()), digits.size());
        }
        return text;
    }

    bool is_mdns_host(const std::u8string_view host) noexcept
    {
        constexpr std::u8string_view suffix { u8".local" };
        if (host.size() <= suffix.size())
            return false;
        const std::u8string_view tail { host.substr(host.size() - suffix.size()) };
        for (std::size_t index { 0 }; index < suffix.size(); ++index)
        {
            char8_t character { tail[index] };
            if (character >= u8'A' && character <= u8'Z')
                character = static_cast<char8_t>(character - u8'A' + u8'a');
            if (character != suffix[index])
                return false;
        }
        return true;
    }

    std::u8string_view smb_connection_share(const smb_request& request) noexcept
    {
        return request.operation == smb_operation::shares ? std::u8string_view { u8"IPC$" } : std::u8string_view { request.location.share };
    }

    smb_share make_smb_share(std::u8string name, const std::uint32_t type, std::u8string comment)
    {
        constexpr std::uint32_t kind_mask { 0x3u };
        constexpr std::uint32_t special_flag { 0x80000000u };
        constexpr std::uint32_t temporary_flag { 0x40000000u };
        smb_share share {};
        share.name = std::move(name);
        share.comment = std::move(comment);
        share.native_type = type;
        share.special = (type & special_flag) != 0;
        share.temporary = (type & temporary_flag) != 0;
        switch (type & kind_mask)
        {
        case 0x1u:
            share.kind = smb_share_kind::printer;
            break;
        case 0x2u:
            share.kind = smb_share_kind::device;
            break;
        case 0x3u:
            share.kind = smb_share_kind::ipc;
            break;
        default:
            share.kind = smb_share_kind::disk;
            break;
        }
        return share;
    }

    smb_error_kind smb_error_kind_for_win32(const std::uint32_t code) noexcept
    {
        constexpr std::uint32_t access_denied { 5u };
        return code == access_denied ? smb_error_kind::access_denied : smb_error_kind::failed;
    }

    bool smb_connection_lost(const int status, const std::uint32_t nt_status) noexcept
    {
        switch (nt_status)
        {
        case smb_status_network_name_deleted:
        case smb_status_local_disconnect:
        case smb_status_remote_disconnect:
        case smb_status_user_session_deleted:
        case smb_status_connection_disconnected:
        case smb_status_connection_reset:
        case smb_status_connection_aborted:
        case smb_status_network_session_expired:
            return true;
        default:
            break;
        }
        // 서버가 답한 실패면 전송은 살아 있다.
        if (smb_error_kind_for(0, nt_status, false) != smb_error_kind::failed)
            return false;
        switch (-status)
        {
        case ECONNRESET:
        case ECONNABORTED:
        case EPIPE:
        case ENOTCONN:
        case ENETDOWN:
        case ENETUNREACH:
        case EHOSTUNREACH:
        case ETIMEDOUT:
            return true;
        default:
            return false;
        }
    }
}

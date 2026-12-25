#include "net/winhttp/winhttp_session.h"

namespace luil::net {
    namespace {
        [[nodiscard]] bool set_dword_option(const HINTERNET handle, const DWORD option, DWORD value) noexcept
        {
            return WinHttpSetOption(handle, option, &value, static_cast<DWORD>(sizeof(value))) != FALSE;
        }
    }

    HINTERNET open_winhttp_session(const wchar_t* const user_agent, const bool use_system_proxy, const DWORD flags) noexcept
    {
        const DWORD access { use_system_proxy ? static_cast<DWORD>(WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY) : static_cast<DWORD>(WINHTTP_ACCESS_TYPE_NO_PROXY) };
        HINTERNET session { WinHttpOpen(user_agent, access, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, flags) };
        if (session == nullptr && use_system_proxy && GetLastError() == static_cast<unsigned long>(ERROR_INVALID_PARAMETER))
            session = WinHttpOpen(user_agent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, flags);
        if (session == nullptr)
            return nullptr;

        // TLS 1.3 깃발을 모르는 OS는 1.2만으로 묶는다.
        if (set_dword_option(session, WINHTTP_OPTION_SECURE_PROTOCOLS, WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2 | WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_3) == false
            && set_dword_option(session, WINHTTP_OPTION_SECURE_PROTOCOLS, WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2) == false)
        {
            const DWORD failure { GetLastError() };
            static_cast<void>(WinHttpCloseHandle(session));
            SetLastError(failure);
            return nullptr;
        }
        return session;
    }

    void connect_winhttp_request_directly(const HINTERNET request) noexcept
    {
        WINHTTP_PROXY_INFO direct { WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr };
        static_cast<void>(WinHttpSetOption(request, WINHTTP_OPTION_PROXY, &direct, static_cast<DWORD>(sizeof(direct))));
    }

    bool restrict_winhttp_request(const HINTERNET request, const bool use_integrated_authentication) noexcept
    {
        // 켠 손잡이는 WinHTTP의 기본 등급(로컬 인트라넷에만 응답)을 그대로 둔다.
        //  - 가장 높은 등급은 `localhost`나 IP 주소로 적은 서버에는 듣지 않는다 (WinHTTP 문서). 그래서 끈 손잡이는
        //    자동 인증 기능도 함께 끈다. 이 라이브러리는 자격 증명을 따로 넣지 않으므로 그 기능이 내는 것은 OS의
        //    것뿐이다.
        DWORD disabled { WINHTTP_DISABLE_COOKIES };
        if (use_integrated_authentication == false)
        {
            disabled |= WINHTTP_DISABLE_AUTHENTICATION;
            if (set_dword_option(request, WINHTTP_OPTION_AUTOLOGON_POLICY, WINHTTP_AUTOLOGON_SECURITY_LEVEL_HIGH) == false)
                return false;
        }
        return set_dword_option(request, WINHTTP_OPTION_DISABLE_FEATURE, disabled);
    }

    bool add_winhttp_request_headers(const HINTERNET request, std::wstring_view lines) noexcept
    {
        constexpr std::wstring_view line_end { L"\r\n" };
        while (lines.empty() == false)
        {
            const std::size_t end { lines.find(line_end) };
            const std::wstring_view line { lines.substr(0, end == std::wstring_view::npos ? end : end + line_end.size()) };
            lines.remove_prefix(line.size());

            // WinHTTP는 `REPLACE`에 온 빈 값을 "지워라"로 읽고, 지울 줄이 없으면 실패한다. 그래서 빈 값은 있던 줄을 먼저
            // 지우고 `ADD`만으로 싣는다. 빈칸뿐인 값도 HTTP에서는 빈 값이라 같은 길로 보낸다.
            DWORD flags { WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE };
            const std::size_t name_end { line.find(L':') };
            if (name_end != std::wstring_view::npos && line.find_first_not_of(L" \t\r\n", name_end + 1) == std::wstring_view::npos)
            {
                if (WinHttpAddRequestHeaders(request, line.data(), static_cast<DWORD>(name_end + 1), WINHTTP_ADDREQ_FLAG_REPLACE) == FALSE
                    && GetLastError() != static_cast<DWORD>(ERROR_WINHTTP_HEADER_NOT_FOUND))
                    return false;
                flags = WINHTTP_ADDREQ_FLAG_ADD;
            }

            if (WinHttpAddRequestHeaders(request, line.data(), static_cast<DWORD>(line.size()), flags) == FALSE)
                return false;
        }
        return true;
    }
}

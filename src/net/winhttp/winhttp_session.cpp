#include "net/winhttp/winhttp_session.h"

namespace luil::net {
    namespace {
        [[nodiscard]] bool set_dword_option(const HINTERNET handle, const DWORD option, DWORD value) noexcept
        {
            return WinHttpSetOption(handle, option, &value, static_cast<DWORD>(sizeof(value))) != FALSE;
        }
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
}

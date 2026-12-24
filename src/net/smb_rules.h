#pragma once

#include "luil/net/smb_client.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// SMB client의 순수 규칙이다. libsmb2를 모르므로 어느 구성에서나 세우고 Windows의 core test에서도 돈다.
namespace luil::net {
    // NT 상태 값이다 (MS-ERREF). libsmb2의 smb2-errors.h와 같은 값이고, 그 헤더 없이 쓰려고 옮겨 둔다.
    inline constexpr std::uint32_t smb_status_no_such_file { 0xC000000F };
    inline constexpr std::uint32_t smb_status_access_denied { 0xC0000022 };
    inline constexpr std::uint32_t smb_status_object_name_not_found { 0xC0000034 };
    inline constexpr std::uint32_t smb_status_object_path_not_found { 0xC000003A };
    inline constexpr std::uint32_t smb_status_wrong_password { 0xC000006A };
    inline constexpr std::uint32_t smb_status_logon_failure { 0xC000006D };
    inline constexpr std::uint32_t smb_status_account_restriction { 0xC000006E };
    inline constexpr std::uint32_t smb_status_password_expired { 0xC0000071 };
    inline constexpr std::uint32_t smb_status_account_disabled { 0xC0000072 };
    inline constexpr std::uint32_t smb_status_bad_network_name { 0xC00000CC };
    // 서버가 세션·트리·연결을 잃은 상태다. 다시 쓴 연결이 끊겨 있었다는 뜻이다.
    inline constexpr std::uint32_t smb_status_network_name_deleted { 0xC00000C9 };
    inline constexpr std::uint32_t smb_status_local_disconnect { 0xC000013B };
    inline constexpr std::uint32_t smb_status_remote_disconnect { 0xC000013C };
    inline constexpr std::uint32_t smb_status_user_session_deleted { 0xC0000203 };
    inline constexpr std::uint32_t smb_status_connection_disconnected { 0xC000020C };
    inline constexpr std::uint32_t smb_status_connection_reset { 0xC000020D };
    inline constexpr std::uint32_t smb_status_connection_aborted { 0xC0000241 };
    inline constexpr std::uint32_t smb_status_network_session_expired { 0xC000035C };

    // 요청을 본다. 어기면 `invalid_request`이고 아무것도 보내지 않는다.
    //  - 서버·공유는 비지 않고, 제어 문자·공백·`/`·`\`가 없다. 공유 이름은 80자 이하다. 공유 목록은 공유를 보지 않는다.
    //  - 경로·도메인·사용자 이름에 제어 문자가 없고, 경로는 `\` 대신 `/`로 나눈다.
    //  - `read`의 길이는 1 이상 `max_read_bytes` 이하이고, 시작 자리와 더해 넘치지 않는다.
    //  - 시간 상한은 음수가 아니다.
    [[nodiscard]] bool check_smb_request(const smb_request& request, std::size_t max_read_bytes, smb_error& failure);

    // 이 위치의 연결이 서명을 요구하는가 (`smb_location::signing`). `automatic`은 사용자 이름과 암호가 모두 있고 사용자가
    // `guest`(ASCII 대소문자를 접는다)가 아닐 때 요구한다. 암호가 빈 로그온은 서명 열쇠가 없어 요구할 수 없다.
    [[nodiscard]] bool smb_signing_required(const smb_location& location) noexcept;

    // 로그온에 열쇠가 없어 이 위치에 연결하지 않아야 하면 그 오류다. 연결해도 되면 빈 오류다. 연결을 빌리기 전에 본다.
    //  - 서명을 요구하는데 계정(`smb_signing_required`의 `automatic`이 보는 것)이 없으면 `signing_failed`다. libsmb2도 열쇠 없는
    //    로그온을 거절하지만 서명할 때만 본다. 암호화하면 서명을 꺼서 그대로 이어진다.
    //  - 암호화를 요구하는데 암호가 비었으면 `invalid_request`다. libsmb2는 모두 0인 세션 열쇠에서 지은 열쇠로 암호화해 보낸다.
    //  - 둘 다면 `signing_failed`다.
    [[nodiscard]] smb_error smb_keyless_refusal(const smb_location& location);

    // SMB 3.0의 dialect 번호다 (MS-SMB2 2.2.4). 암호화는 여기부터 있다.
    inline constexpr std::uint16_t smb_dialect_3_0 { 0x0300 };

    // 서버가 고른 dialect에 암호화가 없는데 이 위치가 요구하면 그 오류(`cannot_connect`)다. 이어도 되면 빈 오류다.
    //  - 아직 협상하지 않았으면(0) 판정하지 않는다.
    //  - 요구한 연결은 3.x만 제안하지만, libsmb2는 상대가 제안에 없는 2.x를 골라도 받아들이고 짓지 않은(모두 0인) 열쇠로
    //    암호화해 보낸다. 그래서 암호화한 첫 요청이 나가기 전에 본다.
    [[nodiscard]] smb_error smb_dialect_refusal(const smb_location& location, std::uint16_t dialect);

    // 연결·로그온 단계의 실패 글이 서명 때문인가. libsmb2는 이 실패를 errno로 가릴 수 없게 알려(-ENOMEM, -EACCES) 글을
    // 본다. 글은 submodule이 고정한 판의 것이고, 판을 올릴 때 함께 맞춘다.
    [[nodiscard]] bool smb_signing_refused(std::u8string_view message) noexcept;

    // 공유 안의 경로를 libsmb2가 받는 꼴로 다듬는다. 앞뒤의 `/`를 떼고 겹친 `/`를 하나로 줄인다. 맨 위는 빈 글이다.
    [[nodiscard]] std::string smb_share_path(std::u8string_view path);

    // 경로의 마지막 조각이다. 맨 위면 빈 글이다.
    [[nodiscard]] std::u8string smb_last_component(std::u8string_view path);

    // libsmb2의 결과(-errno)와 NT 상태로 오류 갈래를 정한다. `connecting`은 연결·로그온·공유 연결 단계의 실패다 —
    // 그 단계의 갈래 없는 실패는 서버에 닿지 못한 것으로 본다.
    [[nodiscard]] smb_error_kind smb_error_kind_for(int status, std::uint32_t nt_status, bool connecting) noexcept;

    // 다시 쓴 연결에서 난 실패가 "연결이 끊겨 있었다"는 뜻인가 — 새 연결로 한 번 다시 해 볼 만한가. 전송이 끊겼거나
    // (-errno: 연결 재설정·끊긴 파이프·닿지 않는 망 등) 서버가 세션·트리를 잃었다(NT 상태). 로그온 실패·접근 거부·없는
    // 경로처럼 서버가 요청에 답한 실패는 아니다.
    [[nodiscard]] bool smb_connection_lost(int status, std::uint32_t nt_status) noexcept;

    // 서버가 준 항목·공유 이름을 앱에 넘겨도 되는가. 비었거나 `.`·`..`이거나, 경로 구분자(`/`·`\`)나 제어 문자가 있으면
    // 안 된다 — SMB의 이름에는 올 수 없는 글자이고, 앱이 폴더 경로 뒤에 이어 붙이면 그 폴더 밖을 가리킨다. 공백은 이름의
    // 일부다.
    [[nodiscard]] bool smb_safe_name(std::u8string_view name) noexcept;

    // 찾은 서버를 앱에 넘길 꼴로 만든다. 네트워크에서 온 글이 공개 `u8string`이 되는 마지막 자리다.
    //  - 호스트 이름과 주소는 같은 규칙으로 거른다. 호스트 이름이 어겼거나 올바른 UTF-8이 아닌 서버는 빼고, 어긴 주소만
    //    있으면 그 주소를 뺀다.
    //  - 표시 이름은 사람이 읽는 글이라 빼지 않는다. 올바른 UTF-8이 아닌 바이트와 NUL·제어 문자만 대체 글자(U+FFFD)로
    //    바꾼다. 차례는 바꾼 이름의 차례다.
    void smb_filter_found_servers(std::vector<smb_server_found>& servers);

    // 요청이 붙을 공유다. 공유 목록은 같은 계정의 `IPC$`에 붙는다 (연결의 열쇠와 여는 공유가 같은 값을 쓴다).
    [[nodiscard]] std::u8string_view smb_connection_share(const smb_request& request) noexcept;

    // srvsvc가 준 공유 하나를 옮긴다. 종류 값의 아래 두 비트가 갈래, 0x80000000이 관리용, 0x40000000이 임시다.
    [[nodiscard]] smb_share make_smb_share(std::u8string name, std::uint32_t type, std::u8string comment);

    // 공유 목록을 서버가 거절한 Win32 오류 번호의 갈래다. 접근 거부(5)만 갈래가 있고 그 밖은 `failed`다.
    [[nodiscard]] smb_error_kind smb_error_kind_for_win32(std::uint32_t code) noexcept;

    // 서버 글을 호스트와 포트로 가른다 ("nas.local:4445" → "nas.local"·4445, "[fe80::1]" → "fe80::1"·445). 포트가 숫자가
    // 아니거나 범위 밖이면 글 전체가 호스트이고 포트는 445다.
    struct smb_server_parts
    {
        std::u8string host {};
        std::uint16_t port { 445 };
    };
    [[nodiscard]] smb_server_parts split_smb_server(std::u8string_view server);

    // 주소와 포트로 서버 글을 짓는다. IPv6 주소(콜론이 있다)는 괄호를 치고, 포트가 445면 붙이지 않는다.
    [[nodiscard]] std::u8string join_smb_server(std::u8string_view address, std::uint16_t port);

    // mDNS로 풀 이름(`.local`로 끝난다)인가. ASCII 대소문자를 접는다.
    [[nodiscard]] bool is_mdns_host(std::u8string_view host) noexcept;
}

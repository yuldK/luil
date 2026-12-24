#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// SMB 공유를 읽는 client다 (docs/smb-client-design.md).
//
// Android·iOS에서 `LUIL_ENABLE_SMB`를 켠 구성만 지원한다. 기본은 끔이다. libsmb2(LGPL-2.1)를
// Android는 libsmb2.so로, iOS는 libsmb2.framework로 함께 싣는다. 나머지 구성은 `create`가 nullptr로 답한다.
//
// 계약은 `http_client`와 같은 모양이다: 받은 요청마다 표 하나와 답 하나, 답은 client의 thread 하나에서 차례로
// 배달, 취소, `stop`. 같은 서버·공유·계정의 연결은 잠시 쉬게 두었다 다시 쓴다 (`smb_client_config::idle_timeout`).
// 같은 네트워크의 NAS에 붙는 Android 17 앱은 먼저 로컬 네트워크 권한을 받아야 한다
// (`app_host::request_permission(app_permission::local_network)`). 없으면 연결이 시간 상한까지 기다리다 실패한다.
namespace luil::net {
    // 연결이 SMB 서명을 요구하는가다. 요구하면 요청에 서명하고, 답에 맞는 서명이 없으면 받지 않는다
    // (`smb_error_kind::signing_failed`, docs/smb-client-design.md의 "서명"). 이런 서버에는 붙지 않는다.
    //  - 서명을 못 하는 서버, 세션을 guest로 낮춰 로그온의 답에 서명하지 않는 서버다.
    //  - 챌린지 없이 로그온을 받아들인 서버다. 암호를 안다는 증거가 없고 서명 열쇠도 없다.
    // 암호화한 요청과 답은 암호화가 변조도 막는다. 위의 서버를 거절하는 것은 암호화를 켜도 같다.
    enum class smb_signing
    {
        // 사용자 계정(비지 않은 사용자 이름과 암호, `guest` 밖)이면 요구하고, 그 밖(guest·익명)은 서버를 따른다.
        automatic,
        // 늘 요구한다. 서명에 쓸 열쇠가 없는 요청(guest·익명 — 위의 계정이 아닌 것)은 연결하지 않고 `signing_failed`로 답한다.
        required,
        // 서버가 요구할 때만 서명한다. 서명을 못 하는 서버에 계정으로 붙을 때 고른다. 서명하지 않고 암호화도 켜지 않은 연결은
        // 경로에 낀 상대가 답을 바꿔도 알 수 없다.
        follow_server,
    };

    // SMB 공유 하나에 붙는 정보다.
    struct smb_location
    {
        // 서버다. IP 주소나 DNS 이름이고 포트를 붙일 수 있다 ("192.168.0.10", "nas.example:4445",
        // "[fe80::1]:445"). 기본 포트는 445다.
        //  - `.local` 이름(mDNS)은 client가 먼저 같은 네트워크에 물어 푼다 (Android의 이름 풀기는 풀지 않는다). Android에서
        //    풀지 못하면 그 이름 그대로 운영체제에 묻는다.
        //  - 이름은 client가 풀어 숫자 주소로 붙는다. 그래서 이름 풀기에도 `timeout`과 `cancel`이 닿는다.
        std::u8string server {};
        // 공유 이름이다 ("photos"). 슬래시를 넣지 않는다. 공유 목록(`smb_operation::shares`)은 이것을 보지 않는다.
        std::u8string share {};
        // 도메인(작업 그룹)이다. 비면 서버가 로그온의 챌린지에서 알린 이름을 쓴다. 도메인에 든 서버는 도메인 이름을, 그렇지 않은
        // 서버는 제 이름을 알린다. 그래서 도메인에 든 서버의 로컬 계정으로 붙을 때는 서버의 컴퓨터 이름을 적는다.
        std::u8string domain {};
        // 사용자 이름이다. 비면 `guest`로 붙는다.
        std::u8string user {};
        // 암호다. **client는 이것을 기록에 남기지 않는다** (오류 글·logcat에도). NUL이 들면 `send`가 거절한다.
        std::u8string password {};
        // SMB3 암호화를 요구한다. 서버가 하지 못하면 연결이 실패한다. 로그온 뒤의 요청(공유 연결부터)은 암호화해서만 보내고,
        // 암호화하지 않은 답은 받지 않는다.
        //  - SMB 3.x만 제안한다. SMB 2.x까지만 하는 서버는 `cannot_connect`로 답한다. 3.x인데 암호화를 못 하는 서버에도 요청은
        //    암호화해서만 보내므로, 서버가 거절하거나 끊어 연결이 실패한다.
        //  - 켜지 않으면 요구하지 않을 뿐이다. 암호화를 할 수 있다고는 알리고, 서버나 공유가 요구하면 암호화해 붙는다.
        //  - 암호가 있어야 한다. 암호가 빈 로그온의 암호화 열쇠는 누구나 지을 수 있어 아무것도 가리지 못한다. 그런 요청은 연결하지
        //    않고 `invalid_request`로 답한다 (서명도 요구하면 `signing_failed`).
        //  - 서버가 챌린지 없이 로그온을 받아들여도 열쇠를 누구나 지을 수 있다. 경로와 내용을 보내기 전에 연결을 버리지만, 서버
        //    주소와 공유 이름은 그 앞에 나간다. `cannot_connect`로 답한다 (서명도 요구하면 `signing_failed`).
        bool encrypt { false };
        // 서명을 요구하는가다. 기본은 계정이 있으면 요구한다.
        smb_signing signing { smb_signing::automatic };
    };

    enum class smb_operation
    {
        // 폴더의 항목을 읽는다. `.`·`..`과 경로처럼 읽히는 이름은 뺀다 (`smb_entry::name`).
        list,
        // 항목 하나의 상태를 읽는다.
        stat,
        // 파일의 한 구간을 읽는다 (`offset`부터 `length`까지). 서버가 풀지 않은 상대 심볼릭 링크를 따라간다. `list`와 `stat`은
        // 따라가지 않아, 같은 경로에 `stat`은 실패하고 `read`는 성공할 수 있다.
        read,
        // 서버의 공유 목록을 읽는다 (srvsvc `NetShareEnumAll`). 위치에는 서버와 계정만 있으면 되고 공유·경로는 보지 않는다.
        // 같은 계정의 `IPC$` 연결로 하고, 그 연결도 다시 쓴다.
        shares,
        // 같은 네트워크의 SMB 서버를 찾는다. `send`로는 보내지 않는다 — `smb_client::discover`가 내는 답의 갈래다.
        discover,
    };

    // 요청 하나다. 값이고, client에 넘기면 복사되어 client가 든다.
    struct smb_request
    {
        smb_location location {};
        smb_operation operation { smb_operation::list };
        // 공유 안의 경로다. `/`로 나누고 앞뒤의 `/`는 있어도 없어도 된다. 비면 공유의 맨 위다.
        std::u8string path {};
        // `read`의 시작 자리와 최대 길이다 (바이트). 파일 끝을 넘으면 거기까지만 온다. 길이는 1 이상이고
        // `smb_client_config::max_read_bytes` 이하여야 한다.
        std::uint64_t offset { 0 };
        std::size_t length { 0 };
        // 이름 풀기와 연결부터 답까지의 상한이다. 0이면 걸지 않는다.
        std::chrono::milliseconds timeout { 30000 };
    };

    // 폴더의 항목이나 상태 하나다.
    struct smb_entry
    {
        // 이름이다. **서버가 정한 글이다.** `list`는 빈 이름, `.`·`..`, 경로 구분자(`/`·`\`)나 제어 문자가 든 항목을 싣지
        // 않는다. 그 밖의 글자(앞의 점, 긴 이름, 파일 시스템이 예약한 이름)는 그대로 온다. 로컬 경로로 쓰기 전에 앱이
        // 검사한다.
        std::u8string name {};
        // 폴더인가. 심볼릭 링크와 마운트 지점은 폴더를 가리켜도 거짓이다.
        bool directory { false };
        // 바이트다. 폴더는 0이다.
        std::uint64_t size { 0 };
        // 마지막으로 고친 시각이다.
        std::chrono::system_clock::time_point modified {};
    };

    // 공유의 종류다 (srvsvc 종류 값의 아래 두 비트).
    enum class smb_share_kind
    {
        disk,
        printer,
        device,
        ipc,
    };

    // 공유 하나다. 숨은 공유(이름이 `$`로 끝난다)와 디스크가 아닌 공유를 앱이 거를 수 있게 서버가 준 대로 싣는다.
    struct smb_share
    {
        // 이름이다. 서버가 정한 글이고 `smb_entry::name`과 같은 규칙으로 거른다.
        std::u8string name {};
        smb_share_kind kind { smb_share_kind::disk };
        // 관리용 공유다 (`C$`·`ADMIN$`·`IPC$` 같은 것, STYPE_SPECIAL).
        bool special { false };
        // 임시 공유다 (STYPE_TEMPORARY).
        bool temporary { false };
        // 서버가 적은 설명이다.
        std::u8string comment {};
        // srvsvc가 준 종류 값 그대로다.
        std::uint32_t native_type { 0 };
    };

    // 같은 네트워크에서 찾은 SMB 서버다 (`smb_client::discover`, DNS-SD `_smb._tcp.local`).
    struct smb_server_found
    {
        // 표시 이름이다 (DNS-SD 인스턴스 이름, "Living room NAS"). 네트워크의 다른 기기가 정한 글이다. 올바른 UTF-8이
        // 아닌 바이트와 NUL·제어 문자는 대체 글자(U+FFFD)로 바꾸고 그 밖은 거르지 않는다. 경로 구분자가 있을 수 있으니
        // 로컬 경로로 쓰기 전에 앱이 검사한다.
        std::u8string name {};
        // 호스트 이름이다 ("nas.local"). 올바른 UTF-8이 아니거나 경로 구분자·제어 문자가 든 서버는 찾기의 답에 싣지 않는다.
        std::u8string host {};
        // 주소다. IPv4가 먼저이고, 링크 로컬 IPv6는 받은 인터페이스를 붙인다 ("fe80::1%wlan0").
        std::vector<std::u8string> addresses {};
        std::uint16_t port { 445 };

        // `smb_location::server`에 바로 넣을 꼴이다. 첫 주소(IPv6는 괄호를 친다)이고 포트가 445가 아니면 붙인다. 주소가
        // 없으면 호스트 이름이다.
        [[nodiscard]] std::u8string server() const;
    };

    // 찾기 하나다.
    struct smb_discovery_request
    {
        // 답을 모으는 시간이다. 이 시간이 지나면 찾은 서버를 한 번에 답한다 (오류가 아니다). 100 ms 이상 60초 이하다.
        std::chrono::milliseconds window { 3000 };
    };

    enum class smb_error_kind
    {
        // 오류가 없다.
        none,
        // 요청이 규칙에 맞지 않는다 (선을 건드리지 않았다). 대개는 `send`가 받지 않아 답이 없고, 암호 없이 암호화를 요구한
        // 요청은 답으로 온다.
        invalid_request,
        // 이 구성에는 SMB가 없다.
        unsupported,
        // 서버에 닿지 못했다 (이름 풀기, 연결 거절, 닿지 않음, 로컬 네트워크 권한 없음). 암호화를 요구했는데 서버가 SMB 3의
        // 암호화를 하지 못하거나 암호화하지 않은 답을 보낸 것도 여기다.
        cannot_connect,
        // 사용자 이름이나 암호가 맞지 않는다.
        logon_failure,
        // 공유나 항목에 접근할 권한이 없다.
        access_denied,
        // 공유나 경로가 없다.
        not_found,
        // `timeout`을 넘겼다.
        timed_out,
        // 앱이 `cancel`했다.
        cancelled,
        // `stop()` 중에 끊겼다.
        stopped,
        // 그 밖의 SMB·시스템 오류다. `message`에 libsmb2의 글이 그대로 있다.
        failed,
        // 서명을 요구했는데 서버가 서명하지 못하거나, 이 로그온에 서명 열쇠가 없거나, 답에 맞는 서명이 없다. 서명을 못 하는 옛
        // 서버라면 `smb_location::signing`을 `follow_server`로 둔다. 되던 서버에서 이 답이 오면 경로에 낀 상대가 답을 바꾼 것일 수
        // 있으므로, 앱이 스스로 `follow_server`로 낮춰 다시 붙지 않는다.
        signing_failed,
    };

    // 실패는 예외가 아니라 값이다 (`http_error`와 같은 성격).
    struct smb_error
    {
        smb_error_kind kind { smb_error_kind::none };
        // 개발자가 읽을 진단 영문이다 (libsmb2의 `smb2_get_error` 그대로). 암호는 들어가지 않는다.
        std::u8string message {};
        // libsmb2가 돌려준 값이다 (-errno). 0이면 없다. 공유 목록을 서버가 거절하면 srvsvc의 Win32 오류 번호(양수)다.
        int native_error { 0 };

        [[nodiscard]] bool empty() const noexcept
        {
            return kind == smb_error_kind::none;
        }
    };

    // 요청 하나에 붙는 표다. 0은 "받아들여지지 않았다"는 뜻이다.
    struct smb_ticket
    {
        std::uint64_t value { 0 };

        [[nodiscard]] explicit operator bool() const noexcept
        {
            return value != 0;
        }

        [[nodiscard]] bool operator==(const smb_ticket&) const noexcept = default;
    };

    // 답이 쓴 연결이다 (진단·측정용).
    enum class smb_connection_use
    {
        // 연결을 빌리기 전에 끝났다 (연결을 기다리다 취소·정지·시간 상한).
        none,
        // 새로 열었다. 열지 못한 시도(닿지 못함, 로그온 실패)도 여기다.
        opened,
        // 쉬던 연결을 다시 썼다. 연결·로그온·공유 연결을 건너뛰었다.
        reused,
        // 다시 쓰려던 연결이 끊겨 있어 새로 열었다 (쉬는 동안 끊긴 것을 보았거나, 쓰다가 끊겨 한 번 다시 했다).
        reopened,
    };

    // 답 하나다. 받아들인 요청 하나에 정확히 하나가 온다 (`stop` 뒤는 제외).
    struct smb_response
    {
        smb_ticket ticket {};
        smb_operation operation { smb_operation::list };
        smb_error error {};
        // `list`의 항목이다 (서버가 준 차례).
        std::vector<smb_entry> entries {};
        // `stat`의 항목이다. 이름은 경로의 마지막 조각이다.
        smb_entry entry {};
        // `read`의 바이트다. 파일 끝이면 요청보다 짧다.
        std::vector<std::uint8_t> data {};
        // 요청을 낸 때부터 답을 다 받은 때까지다.
        std::chrono::milliseconds elapsed { 0 };
        // 이 답이 쓴 연결이다.
        smb_connection_use connection { smb_connection_use::none };
        // `shares`의 공유다 (서버가 준 차례).
        std::vector<smb_share> shares {};
        // `discover`가 찾은 서버다 (이름 차례).
        std::vector<smb_server_found> servers {};

        [[nodiscard]] bool ok() const noexcept
        {
            return error.empty();
        }
    };

    struct smb_client_config
    {
        // 유일한 답의 출구다. client의 배달 thread에서 차례로 불린다. 짧게 끝내고 앱 메시지로 넘긴다
        // (`app_host::post_app_message_holding(message, {})`). `post_app_message`는 app inbox가 가득 차면 답을 알림
        // 없이 버린다. 안에서 `send`·`cancel`을 불러도 되고 `stop`은 부르지 않는다.
        std::function<void(smb_response)> deliver {};
        // 동시에 도는 요청의 상한이다. 넘는 `send`는 숨은 줄 없이 바로 거절된다.
        std::size_t max_in_flight { 4 };
        // `read` 하나가 받을 수 있는 최대 길이다 (기본 16 MiB). 큰 파일은 구간으로 나눠 읽는다.
        std::size_t max_read_bytes { 16u * 1024u * 1024u };
        // `stop`이 진행 중인 요청을 기다리는 상한이다.
        std::chrono::milliseconds stop_budget { 1000 };
        // 쉬는 연결을 닫기까지의 시간이다 (연결 다시 쓰기). 같은 서버·공유·도메인·사용자·암호·암호화 요구·서명 요구의 요청이
        // 이 안에 다시 오면 연결·로그온·공유 연결을 건너뛴다. 0이면 다시 쓰지 않고 요청마다 닫는다 (다시 쓰기 전의 동작).
        std::chrono::milliseconds idle_timeout { 30000 };
        // 서버(호스트와 포트) 하나에 동시에 두는 연결(쓰는 중·쉬는 중)의 상한이다. 모두 쓰는 중이면 요청이 하나가 돌아올
        // 때까지 기다리고, 그 시간도 `timeout`에 든다. 기본값은 기본 `max_in_flight`와 같아 줄이지 않으면 기다릴 일이 없다.
        std::size_t max_connections_per_server { 4 };
    };

    class smb_client
    {
    public:
        // 만든다. 지원하지 않는 구성이나 실패 때는 nullptr이고 `error`에 이유가 있다.
        [[nodiscard]] static std::unique_ptr<smb_client> create(smb_client_config config, std::u8string& error);
        // 이 구성에 SMB가 있는가.
        [[nodiscard]] static bool supported() noexcept;

        smb_client(const smb_client&) = delete;
        smb_client(smb_client&&) = delete;
        smb_client& operator=(const smb_client&) = delete;
        smb_client& operator=(smb_client&&) = delete;
        // `stop()`을 부른다.
        ~smb_client();

        // 요청을 받는다. 0이면 받지 않았고(`error`에 이유) 답도 오지 않는다 — 규칙에 맞지 않는 요청, 정지한 client,
        // `max_in_flight` 포화다. **어느 thread에서 불러도 된다.**
        [[nodiscard]] smb_ticket send(smb_request request, std::u8string& error);
        // 같은 네트워크의 SMB 서버를 찾는다 (mDNS·DNS-SD, docs/smb-client-design.md의 "같은 네트워크의 서버 찾기"). 표와
        // 답의 계약은 `send`와 같고 `max_in_flight`에도 든다. 답의 `operation`은 `discover`, 서버는 `servers`다.
        // 0이면 받지 않았다 (`error`에 이유). 어느 thread에서 불러도 된다.
        [[nodiscard]] smb_ticket discover(smb_discovery_request request, std::u8string& error);
        // 진행 중인 요청을 끊는다. 그 요청의 답은 `cancelled`로 하나 온다. 모르는·끝난 표는 아무 일도 없다.
        void cancel(smb_ticket ticket) noexcept;
        void cancel_all() noexcept;
        // 받기를 닫고 진행 중인 요청을 끊고 thread를 거둔다. 돌아온 뒤에는 `deliver`가 불리지 않는다. 여러 번 불러도
        // 되고 여러 thread에서 겹쳐 불러도 된다 — 뒤에 온 호출도 앞의 정리가 끝난 뒤 돌아온다. `deliver` 안에서는 부르지
        // 않는다.
        void stop() noexcept;
        // 받았지만 답의 배달이 끝나지 않은 요청의 수다.
        [[nodiscard]] std::size_t in_flight() const noexcept;
        // 쉬는 연결을 모두 닫고, 쓰는 중인 연결은 그 요청이 끝나면 닫는다. 앱이 뒤로 가거나 네트워크가 바뀔 때 부른다.
        // 어느 thread에서 불러도 된다.
        void close_idle() noexcept;

    private:
        struct engine;

        explicit smb_client(std::unique_ptr<engine> implementation) noexcept;

        std::unique_ptr<engine> engine_ {};
    };
}

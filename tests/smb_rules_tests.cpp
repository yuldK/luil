#include "net/smb_rules.h"

#include "luil/net/smb_client.h"

#include <catch2/catch_test_macros.hpp>

#include <cerrno>
#include <string>
#include <vector>

namespace {
    [[nodiscard]] luil::net::smb_request list_request()
    {
        luil::net::smb_request request {};
        request.location.server = u8"192.168.0.10";
        request.location.share = u8"photos";
        request.location.user = u8"reader";
        request.location.password = u8"secret";
        request.path = u8"2026/summer";
        return request;
    }

    [[nodiscard]] bool refused(const luil::net::smb_request& request, const std::size_t max_read = 1024)
    {
        luil::net::smb_error failure {};
        return luil::net::check_smb_request(request, max_read, failure) == false && failure.kind == luil::net::smb_error_kind::invalid_request
            && failure.message.find(u8"secret") == std::u8string::npos;
    }
}

TEST_CASE("An SMB request names a server and a share and reads a bounded range", "[net][smb]")
{
    luil::net::smb_error failure {};
    luil::net::smb_request request { list_request() };
    REQUIRE(luil::net::check_smb_request(request, 1024, failure));
    // 포트와 IPv6 꼴의 서버도 받는다. 비운 경로는 공유의 맨 위다.
    request.location.server = u8"[fe80::1]:4445";
    request.path.clear();
    REQUIRE(luil::net::check_smb_request(request, 1024, failure));

    // 서버·공유가 비었거나 공백·구분자·제어 문자가 있으면 거절한다.
    for (const std::u8string server : { u8"", u8"nas box", u8"nas/share", u8"nas\\share", u8"nas\r\n" })
    {
        request = list_request();
        request.location.server = server;
        CHECK(refused(request));
    }
    for (const std::u8string& share : std::vector<std::u8string> { u8"", u8"a/b", u8"a\\b", std::u8string(81, u8'x') })
    {
        request = list_request();
        request.location.share = share;
        CHECK(refused(request));
    }
    // 경로는 `/`로 나눈다. 백슬래시와 제어 문자는 받지 않는다.
    request = list_request();
    request.path = u8"2026\\summer";
    CHECK(refused(request));
    request.path = u8"2026/\tsummer";
    CHECK(refused(request));
    request = list_request();
    request.location.user = u8"reader\n";
    CHECK(refused(request));

    // 읽기의 길이는 1 이상 상한 이하이고, 시작 자리와 더해 넘치지 않는다.
    request = list_request();
    request.operation = luil::net::smb_operation::read;
    request.length = 0;
    CHECK(refused(request));
    request.length = 1025;
    CHECK(refused(request));
    request.length = 1024;
    REQUIRE(luil::net::check_smb_request(request, 1024, failure));
    request.offset = ~std::uint64_t { 0 };
    CHECK(refused(request));
    request = list_request();
    request.timeout = std::chrono::milliseconds { -1 };
    CHECK(refused(request));
}

TEST_CASE("An SMB path is trimmed into the form libsmb2 takes", "[net][smb]")
{
    CHECK(luil::net::smb_share_path(u8"") == "");
    CHECK(luil::net::smb_share_path(u8"/") == "");
    CHECK(luil::net::smb_share_path(u8"/2026//summer/") == "2026/summer");
    CHECK(luil::net::smb_share_path(u8"사진/여름.jpg") == std::string { reinterpret_cast<const char*>(u8"사진/여름.jpg") });
    CHECK(luil::net::smb_last_component(u8"/2026/summer/a.jpg") == u8"a.jpg");
    CHECK(luil::net::smb_last_component(u8"a.jpg/") == u8"a.jpg");
    CHECK(luil::net::smb_last_component(u8"") == u8"");
}

TEST_CASE("SMB failures are sorted by their NT status first and errno next", "[net][smb]")
{
    using luil::net::smb_error_kind;
    using luil::net::smb_error_kind_for;
    // 로그온 실패는 연결 단계든 아니든 같다.
    CHECK(smb_error_kind_for(-ECONNREFUSED, luil::net::smb_status_logon_failure, true) == smb_error_kind::logon_failure);
    CHECK(smb_error_kind_for(-EINVAL, luil::net::smb_status_wrong_password, true) == smb_error_kind::logon_failure);
    CHECK(smb_error_kind_for(-EINVAL, luil::net::smb_status_access_denied, false) == smb_error_kind::access_denied);
    // 없는 공유와 없는 경로는 not_found다.
    CHECK(smb_error_kind_for(-EINVAL, luil::net::smb_status_bad_network_name, true) == smb_error_kind::not_found);
    CHECK(smb_error_kind_for(-EINVAL, luil::net::smb_status_object_name_not_found, false) == smb_error_kind::not_found);
    // NT 상태가 없으면 errno다.
    CHECK(smb_error_kind_for(-ECONNREFUSED, 0, true) == smb_error_kind::cannot_connect);
    CHECK(smb_error_kind_for(-EHOSTUNREACH, 0, false) == smb_error_kind::cannot_connect);
    CHECK(smb_error_kind_for(-ENOENT, 0, false) == smb_error_kind::not_found);
    CHECK(smb_error_kind_for(-EACCES, 0, false) == smb_error_kind::access_denied);
    // 갈래 없는 실패는 연결 단계면 닿지 못한 것, 그 뒤면 그 밖의 실패다.
    CHECK(smb_error_kind_for(-EINVAL, 0, true) == smb_error_kind::cannot_connect);
    CHECK(smb_error_kind_for(-EINVAL, 0, false) == smb_error_kind::failed);
}

TEST_CASE("A build without SMB answers that it is not supported", "[net][smb]")
{
    // core test는 libsmb2 없이 "지원 안 함" client를 링크한다 (Windows, LUIL_ENABLE_SMB를 끈 Android와 같다).
    REQUIRE(luil::net::smb_client::supported() == false);
    std::u8string error {};
    REQUIRE(luil::net::smb_client::create(luil::net::smb_client_config {}, error) == nullptr);
    REQUIRE(error.empty() == false);
}

TEST_CASE("Only a broken transport or a lost session counts as a dropped connection", "[net][smb]")
{
    using luil::net::smb_connection_lost;
    // 전송이 끊겼다 — 다시 쓴 연결이면 새 연결로 한 번 다시 한다.
    CHECK(smb_connection_lost(-ECONNRESET, 0));
    CHECK(smb_connection_lost(-EPIPE, 0));
    CHECK(smb_connection_lost(-ENOTCONN, 0));
    CHECK(smb_connection_lost(-ECONNABORTED, 0));
    CHECK(smb_connection_lost(-ENETUNREACH, 0));
    CHECK(smb_connection_lost(-ETIMEDOUT, 0));
    // 서버가 세션·트리를 잃었다.
    CHECK(smb_connection_lost(-EIO, luil::net::smb_status_user_session_deleted));
    CHECK(smb_connection_lost(-EIO, luil::net::smb_status_network_name_deleted));
    CHECK(smb_connection_lost(-EIO, luil::net::smb_status_network_session_expired));
    // 서버가 요청에 답한 실패는 끊김이 아니다. 로그온 실패는 다시 해도 같다.
    CHECK_FALSE(smb_connection_lost(-EACCES, luil::net::smb_status_logon_failure));
    CHECK_FALSE(smb_connection_lost(-EACCES, luil::net::smb_status_access_denied));
    CHECK_FALSE(smb_connection_lost(-ENOENT, luil::net::smb_status_object_name_not_found));
    CHECK_FALSE(smb_connection_lost(-ECONNRESET, luil::net::smb_status_wrong_password));
    CHECK_FALSE(smb_connection_lost(-EINVAL, 0));
    CHECK_FALSE(smb_connection_lost(0, 0));
}

TEST_CASE("A share list needs only a server and connects to IPC$", "[net][smb][shares]")
{
    luil::net::smb_request request { list_request() };
    request.operation = luil::net::smb_operation::shares;
    request.location.share.clear();
    // 공유·경로는 보지 않는다.
    request.path = u8"ignored\\path";
    luil::net::smb_error failure {};
    CHECK(luil::net::check_smb_request(request, 1024, failure));
    CHECK(luil::net::smb_connection_share(request) == u8"IPC$");

    // 서버는 여전히 있어야 한다.
    request.location.server.clear();
    CHECK(refused(request));

    // 그 밖의 갈래는 공유가 있어야 한다.
    for (const auto operation : { luil::net::smb_operation::list, luil::net::smb_operation::stat, luil::net::smb_operation::read })
    {
        luil::net::smb_request other { list_request() };
        other.operation = operation;
        other.length = 16;
        CHECK(luil::net::smb_connection_share(other) == u8"photos");
        other.location.share.clear();
        CHECK(refused(other));
    }
}

TEST_CASE("A share keeps its kind and flags from the srvsvc type", "[net][smb][shares]")
{
    using luil::net::smb_share_kind;
    const luil::net::smb_share disk { luil::net::make_smb_share(u8"photos", 0x0u, u8"Family photos") };
    CHECK(disk.name == u8"photos");
    CHECK(disk.kind == smb_share_kind::disk);
    CHECK(disk.comment == u8"Family photos");
    CHECK_FALSE(disk.special);
    CHECK_FALSE(disk.temporary);

    CHECK(luil::net::make_smb_share(u8"printer", 0x1u, {}).kind == smb_share_kind::printer);
    CHECK(luil::net::make_smb_share(u8"COM1", 0x2u, {}).kind == smb_share_kind::device);
    const luil::net::smb_share ipc { luil::net::make_smb_share(u8"IPC$", 0x80000003u, u8"IPC Service") };
    CHECK(ipc.kind == smb_share_kind::ipc);
    CHECK(ipc.special);
    CHECK(ipc.native_type == 0x80000003u);
    const luil::net::smb_share admin { luil::net::make_smb_share(u8"C$", 0x80000000u, {}) };
    CHECK(admin.kind == smb_share_kind::disk);
    CHECK(admin.special);
    CHECK(luil::net::make_smb_share(u8"scratch", 0x40000000u, {}).temporary);
}

TEST_CASE("A refused share list is sorted by its Win32 error", "[net][smb][shares]")
{
    CHECK(luil::net::smb_error_kind_for_win32(5u) == luil::net::smb_error_kind::access_denied);
    CHECK(luil::net::smb_error_kind_for_win32(53u) == luil::net::smb_error_kind::failed);
    CHECK(luil::net::smb_error_kind_for_win32(124u) == luil::net::smb_error_kind::failed);
}

TEST_CASE("A server string splits into host and port and joins back", "[net][smb][mdns]")
{
    using luil::net::split_smb_server;
    CHECK(split_smb_server(u8"nas.local").host == u8"nas.local");
    CHECK(split_smb_server(u8"nas.local").port == 445);
    CHECK(split_smb_server(u8"nas.local:4445").host == u8"nas.local");
    CHECK(split_smb_server(u8"nas.local:4445").port == 4445);
    CHECK(split_smb_server(u8"[fe80::1%wlan0]:4445").host == u8"fe80::1%wlan0");
    CHECK(split_smb_server(u8"[fe80::1]").port == 445);
    // 괄호 없는 IPv6와 숫자가 아닌 포트는 통째로 호스트다.
    CHECK(split_smb_server(u8"fe80::1").host == u8"fe80::1");
    CHECK(split_smb_server(u8"nas:http").host == u8"nas:http");
    CHECK(split_smb_server(u8"nas:70000").host == u8"nas:70000");

    using luil::net::join_smb_server;
    CHECK(join_smb_server(u8"192.168.0.10", 445) == u8"192.168.0.10");
    CHECK(join_smb_server(u8"192.168.0.10", 4445) == u8"192.168.0.10:4445");
    CHECK(join_smb_server(u8"fe80::1%wlan0", 445) == u8"[fe80::1%wlan0]");
    CHECK(join_smb_server(u8"fe80::1%wlan0", 4445) == u8"[fe80::1%wlan0]:4445");
}

TEST_CASE("Only .local hosts are resolved through mDNS", "[net][smb][mdns]")
{
    CHECK(luil::net::is_mdns_host(u8"nas.local"));
    CHECK(luil::net::is_mdns_host(u8"NAS.LOCAL"));
    CHECK_FALSE(luil::net::is_mdns_host(u8".local"));
    CHECK_FALSE(luil::net::is_mdns_host(u8"nas.example"));
    CHECK_FALSE(luil::net::is_mdns_host(u8"192.168.0.10"));
    CHECK_FALSE(luil::net::is_mdns_host(u8"nas.localhost"));
}

TEST_CASE("A found server gives a server string ready for a location", "[net][smb][mdns]")
{
    luil::net::smb_server_found found {};
    found.host = u8"nas.local";
    CHECK(found.server() == u8"nas.local");
    found.addresses = { u8"fe80::1%wlan0" };
    CHECK(found.server() == u8"[fe80::1%wlan0]");
    found.addresses.insert(found.addresses.begin(), u8"192.168.0.10");
    found.port = 4445;
    CHECK(found.server() == u8"192.168.0.10:4445");
}

TEST_CASE("Discovery is not a request that send accepts", "[net][smb][mdns]")
{
    luil::net::smb_request request { list_request() };
    request.operation = luil::net::smb_operation::discover;
    CHECK(refused(request));
}

TEST_CASE("Signing is required for an account and follows the server for guest and anonymous", "[net][smb]")
{
    using luil::net::smb_signing;
    using luil::net::smb_signing_required;
    luil::net::smb_location location { list_request().location };
    CHECK(location.signing == smb_signing::automatic);
    CHECK(smb_signing_required(location));
    location.user = u8"guests";
    CHECK(smb_signing_required(location));
    for (const std::u8string_view user : { u8"", u8"guest", u8"Guest", u8"GUEST" })
    {
        location.user = user;
        CHECK_FALSE(smb_signing_required(location));
    }
    // 암호가 빈 로그온은 서명 열쇠가 없다.
    location = list_request().location;
    location.password.clear();
    CHECK_FALSE(smb_signing_required(location));
    // 정책을 적으면 계정과 상관없이 그것을 따른다.
    location.signing = smb_signing::required;
    CHECK(smb_signing_required(location));
    location = list_request().location;
    location.signing = smb_signing::follow_server;
    CHECK_FALSE(smb_signing_required(location));
}

TEST_CASE("A logon without a key is refused before connecting when signing is required", "[net][smb]")
{
    using luil::net::smb_error_kind;
    using luil::net::smb_keyless_refusal;
    using luil::net::smb_signing;
    for (const bool encrypt : { false, true })
    {
        INFO("encrypt " << encrypt);
        luil::net::smb_location location { list_request().location };
        location.encrypt = encrypt;
        location.signing = smb_signing::required;
        CHECK(smb_keyless_refusal(location).empty());
        for (const std::u8string_view user : { u8"", u8"guest", u8"Guest", u8"GUEST" })
        {
            location.user = user;
            const luil::net::smb_error refusal { smb_keyless_refusal(location) };
            CHECK(refusal.kind == smb_error_kind::signing_failed);
            CHECK(refusal.message.find(u8"secret") == std::u8string::npos);
        }
        location.user = u8"reader";
        location.password.clear();
        CHECK(smb_keyless_refusal(location).kind == smb_error_kind::signing_failed);
        // 계정의 기본값도 서명을 요구하지만 열쇠가 있다.
        location = list_request().location;
        location.encrypt = encrypt;
        CHECK(smb_keyless_refusal(location).empty());
    }
}

TEST_CASE("Encryption without a password is refused before connecting", "[net][smb]")
{
    using luil::net::smb_error_kind;
    using luil::net::smb_keyless_refusal;
    using luil::net::smb_signing;
    for (const smb_signing signing : { smb_signing::automatic, smb_signing::follow_server })
        for (const std::u8string_view user : { u8"", u8"guest", u8"reader" })
        {
            luil::net::smb_location location { list_request().location };
            location.signing = signing;
            location.user = user;
            location.encrypt = true;
            // 암호가 있으면 guest라도 암호에서 지은 열쇠가 있다.
            CHECK(smb_keyless_refusal(location).empty());
            location.password.clear();
            CHECK(smb_keyless_refusal(location).kind == smb_error_kind::invalid_request);
            // 서명도 암호화도 요구하지 않는 guest·익명은 그대로 붙는다.
            location.encrypt = false;
            CHECK(smb_keyless_refusal(location).empty());
        }
}

TEST_CASE("A connection that requires encryption is dropped when the server picks a dialect without it", "[net][smb]")
{
    using luil::net::smb_dialect_refusal;
    luil::net::smb_location location { list_request().location };
    location.encrypt = true;
    // 2.0.2, 2.1, 그리고 협상을 한 번 더 하자는 2.FF다.
    for (const std::uint16_t dialect : { std::uint16_t { 0x0202 }, std::uint16_t { 0x0210 }, std::uint16_t { 0x02FF } })
    {
        INFO("dialect " << dialect);
        location.encrypt = true;
        const luil::net::smb_error refusal { smb_dialect_refusal(location, dialect) };
        CHECK(refusal.kind == luil::net::smb_error_kind::cannot_connect);
        CHECK(refusal.message.empty() == false);
        CHECK(refusal.message.find(u8"secret") == std::u8string::npos);
        // 요구하지 않으면 2.x에도 붙는다.
        location.encrypt = false;
        CHECK(smb_dialect_refusal(location, dialect).empty());
    }
    // 0은 아직 협상하지 않은 것이다.
    location.encrypt = true;
    for (const std::uint16_t dialect : { std::uint16_t { 0 }, luil::net::smb_dialect_3_0, std::uint16_t { 0x0302 }, std::uint16_t { 0x0311 } })
    {
        INFO("dialect " << dialect);
        CHECK(smb_dialect_refusal(location, dialect).empty());
    }
}

TEST_CASE("A logon accepted without a challenge is refused when signing or encryption is required", "[net][smb]")
{
    using luil::net::smb_error_kind;
    using luil::net::smb_signing;
    using luil::net::smb_unchallenged_refusal;
    // 협상, 로그온 한 걸음, 공유 연결이면 챌린지에 답한 적이 없다.
    constexpr std::uint64_t unchallenged { 3 };
    luil::net::smb_location location { list_request().location };
    for (const bool encrypt : { false, true })
    {
        INFO("encrypt " << encrypt);
        location.encrypt = encrypt;
        for (const smb_signing signing : { smb_signing::automatic, smb_signing::required })
        {
            location.signing = signing;
            const luil::net::smb_error refusal { smb_unchallenged_refusal(location, unchallenged, false) };
            CHECK(refusal.kind == smb_error_kind::signing_failed);
            CHECK(refusal.message.empty() == false);
            CHECK(smb_unchallenged_refusal(location, luil::net::smb_challenged_requests, false).empty());
            // 로그온이 두 걸음보다 길어도 된다.
            CHECK(smb_unchallenged_refusal(location, luil::net::smb_challenged_requests + 1u, false).empty());
            // break 통지의 ack가 수를 올렸을 수 있다. 수가 차도 믿지 않는다.
            CHECK(smb_unchallenged_refusal(location, luil::net::smb_challenged_requests, true).kind == smb_error_kind::signing_failed);
            CHECK(smb_unchallenged_refusal(location, luil::net::smb_challenged_requests + 1u, true).kind == smb_error_kind::signing_failed);
        }
    }
    location.signing = smb_signing::follow_server;
    location.encrypt = true;
    CHECK(smb_unchallenged_refusal(location, unchallenged, false).kind == smb_error_kind::cannot_connect);
    CHECK(smb_unchallenged_refusal(location, luil::net::smb_challenged_requests, false).empty());
    CHECK(smb_unchallenged_refusal(location, luil::net::smb_challenged_requests, true).kind == smb_error_kind::cannot_connect);
    // 아무것도 요구하지 않으면 서버를 따른다.
    location.encrypt = false;
    CHECK(smb_unchallenged_refusal(location, unchallenged, false).empty());
    CHECK(smb_unchallenged_refusal(location, unchallenged, true).empty());
}

TEST_CASE("A password with a NUL is refused before the wire", "[net][smb]")
{
    // libsmb2는 NUL까지만 읽는다. 앞이 비면 암호화의 열쇠를 누구나 지을 수 있는 빈 암호가 된다.
    luil::net::smb_error failure {};
    luil::net::smb_request request { list_request() };
    request.location.encrypt = true;
    for (const std::u8string& password : { std::u8string { u8"\0secret", 7 }, std::u8string { u8"sec\0ret", 7 }, std::u8string { u8"secret\0", 7 } })
    {
        request.location.password = password;
        failure = {};
        CHECK_FALSE(luil::net::check_smb_request(request, 1024, failure));
        CHECK(failure.kind == luil::net::smb_error_kind::invalid_request);
        CHECK(failure.message.find(u8"ret") == std::u8string::npos);
    }
    request.location.password = u8"암호 with spaces\t";
    CHECK(luil::net::check_smb_request(request, 1024, failure));
}

TEST_CASE("libsmb2 signing refusals are told apart from other connect failures", "[net][smb]")
{
    // 답에 서명이 없거나 맞지 않는 것이다.
    CHECK(luil::net::smb_signing_refused(u8"Session setup reply is not signed but signing is required"));
    CHECK(luil::net::smb_signing_refused(u8"PDU for command 8 is not signed but signing is required"));
    CHECK(luil::net::smb_signing_refused(u8"Wrong signature in received PDU"));
    CHECK_FALSE(luil::net::smb_signing_refused(u8"Unencrypted PDU received on an encrypted session"));
    CHECK(luil::net::smb_signing_refused(u8"Signing requested but server does not support signing."));
    CHECK(luil::net::smb_signing_refused(u8"Signing required by server. Session Key is not available "));
    CHECK_FALSE(luil::net::smb_signing_refused(u8"Session setup failed with (0xc000006d) STATUS_LOGON_FAILURE"));
    CHECK_FALSE(luil::net::smb_signing_refused(u8"Encryption requested but server does not support encryption."));
    CHECK_FALSE(luil::net::smb_signing_refused(u8""));
}

TEST_CASE("A server name that reads as a path is not handed to the app", "[net][smb]")
{
    for (const std::u8string_view name : { u8"", u8".", u8"..", u8"../../databases/app.db", u8"a/b", u8"/etc", u8"a\\b", u8"..\\x", u8"line\nbreak", u8"del\x7f" })
        CHECK_FALSE(luil::net::smb_safe_name(name));
    for (const std::u8string_view name : { u8"note.txt", u8"summer 2026", u8".hidden", u8"...", u8"..backup", u8"사진", u8"IPC$" })
        CHECK(luil::net::smb_safe_name(name));
}

TEST_CASE("A found server with a path in its host or address is filtered", "[net][smb][mdns]")
{
    luil::net::smb_server_found good {};
    good.name = u8"Office NAS (1/2)";
    good.host = u8"nas.local";
    good.addresses = { u8"192.168.0.10", u8"../x", u8"fe80::1%wlan0" };
    luil::net::smb_server_found bad {};
    bad.name = u8"bad";
    bad.host = u8"a/b.local";
    std::vector<luil::net::smb_server_found> servers { good, bad };
    luil::net::smb_filter_found_servers(servers);
    REQUIRE(servers.size() == 1u);
    // 표시 이름은 그대로 두고, 어긴 주소만 빠진다.
    CHECK(servers.front().name == u8"Office NAS (1/2)");
    CHECK(servers.front().addresses == std::vector<std::u8string> { u8"192.168.0.10", u8"fe80::1%wlan0" });

    // 올바른 UTF-8인 이름은 글자를 그대로 두고, 차례는 바꾼 뒤의 이름을 따른다.
    luil::net::smb_server_found control {};
    control.name = u8"\x01 first";
    control.host = u8"a.local";
    luil::net::smb_server_found korean {};
    korean.name = u8"거실 NAS";
    korean.host = u8"b.local";
    std::vector<luil::net::smb_server_found> named { control, korean };
    luil::net::smb_filter_found_servers(named);
    REQUIRE(named.size() == 2u);
    CHECK(named[0].name == u8"거실 NAS");
    CHECK(named[1].name == u8"\uFFFD first");
}

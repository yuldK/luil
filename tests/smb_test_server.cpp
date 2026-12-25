// smb2.h는 표준 정수·시각 형을 스스로 들이지 않는다. 앞에 둔다.
#include <cstdint>
#include <ctime>

// libsmb2.h는 smb2.h의 정의(GUID 크기, lease 키)를 먼저 요구한다. 정렬이 순서를 바꾸지 않게 묶음을 나눈다.
#include <smb2/smb2.h>

#include <smb2/libsmb2.h>

// 처리기가 스스로 내는 오류 답(`smb2_cmd_error_reply_async`)이 여기 있다.
#include <smb2/libsmb2-raw.h>

#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

// 기기 SMB 시험의 서버다 (tests/smb_client_tests.cpp가 띄운다).
//
// libsmb2의 서버 쪽 위에 메모리 안의 공유 하나를 둔다 (`IPC$` 밖의 공유 이름은 모두 이 공유다). 시험 프로세스와 따로
// 돈다 — client가 보는 것이 실제 서버와 같은 다른 프로세스의 상대이고, 서버를 죽여 연결이 끊기는 자리도 본다.
//  - 사용자는 `reader`, 암호는 `secret`이다. 틀린 암호는 STATUS_LOGON_FAILURE로 답한다. 손으로 볼 때를 위해 guest도
//    받는다 (mobile demo를 이 서버에 붙여 볼 때 사용자 칸을 비운다).
//  - 둘째 인자가 `signing`이면 서명을 할 수 있다고 알린다. 그때 서명을 요구하는 client의 요청을 검증하고 답에 서명한다.
//    없으면 알리지 않는다. 계정으로 붙는 client는 서명 정책을 `follow_server`로 둔다. 서명을 요구하는 client의 연결은
//    libsmb2의 서버가 협상에 답하지 않고 끊는다.
//  - 둘째 인자가 `shares`로 시작하면 `IPC$`에 srvsvc 파이프를 내고 공유 목록(`NetShareEnumAll`)에 답한다. 없으면 그 파이프가 없다.
//    `shares`는 목록을, `shares-denied`는 srvsvc의 권한 거절(Win32 5)을, `shares-invalid`는 그 밖의 거절(Win32 124)을 답하고,
//    `shares-locked`는 파이프를 여는 것부터 STATUS_ACCESS_DENIED로 거절한다.
//  - 공유 이름이 `sealed`면 공유가 암호화를 요구한다고 알린다. 공유의 내용은 같다.
//  - `drop-once` 폴더를 처음 열면 답하지 않고 연결을 끊는다 (끊긴 연결의 재시도 자리). 그다음부터는 빈 폴더다.
//  - `slow` 폴더는 열기에 2초가 걸린다 (취소·정지 자리). 그동안 서버 전체가 멈춘다. 셋째 인자로 파일 번호를 받았으면 열기 시작할
//    때마다 거기에 한 바이트를 쓴다.
//  - `locked`를 열면 STATUS_ACCESS_DENIED로, `link`를 열면 링크에서 멈췄다(STATUS_STOPPED_ON_SYMLINK)고 답한다. 링크가 가리키는 곳은
//    싣지 않는다. 둘 다 목록에는 없다.
//  - 첫 인자는 들을 포트다. 시험이 SIGKILL로 거둔다.
namespace {
    struct node
    {
        bool directory { false };
        std::vector<std::uint8_t> data {};
        std::vector<std::string> children {};
    };

    struct handle
    {
        std::string path {};
        // 다음에 낼 폴더 항목의 차례다.
        std::size_t next { 0 };
    };

    // `IPC$`의 srvsvc 파이프가 공유 목록을 어떻게 답하는가다.
    enum class share_pipe
    {
        none,
        lists,
        refuses,
        locked,
    };

    constexpr std::string_view share_pipe_name { "srvsvc" };

    share_pipe pipe_mode { share_pipe::none };
    // `slow`를 열기 시작한 것을 알릴 파일 번호다. 음수면 알리지 않는다.
    int slow_notice { -1 };
    // 목록에 답하는 Win32 오류 번호다. 0이면 성공이다.
    std::uint32_t pipe_error { 0 };
    // 파이프의 답이다. libsmb2가 답을 지으며 옮겨 담을 때까지 살아 있어야 한다.
    std::vector<std::uint8_t> pipe_reply {};

    std::map<std::string, node> nodes {};
    std::map<std::uint64_t, handle> handles {};
    std::uint64_t next_handle { 1 };
    bool dropped { false };

    void build_share()
    {
        std::vector<std::uint8_t> big(1024u * 1024u);
        for (std::size_t index { 0 }; index < big.size(); ++index)
            big[index] = static_cast<std::uint8_t>(index & 0xffu);
        const std::string note { "hello from smb\n" };
        nodes[""] = node { true, {}, { "albums", "big.bin", "drop-once", "note.txt", "slow" } };
        nodes["albums"] = node { true, {}, { "a.jpg" } };
        nodes["albums/a.jpg"] = node { false, std::vector<std::uint8_t>(100, 0x5a), {} };
        nodes["big.bin"] = node { false, std::move(big), {} };
        nodes["drop-once"] = node { true, {}, {} };
        nodes["note.txt"] = node { false, std::vector<std::uint8_t>(note.begin(), note.end()), {} };
        nodes["slow"] = node { true, {}, {} };
    }

    // 요청의 이름(`\`로 나뉜 UTF-8)을 `/`로 나눈 경로로 바꾼다.
    [[nodiscard]] std::string path_of(const char* const name)
    {
        std::string path { name != nullptr ? name : "" };
        for (char& character : path)
            if (character == '\\')
                character = '/';
        while (path.empty() == false && path.front() == '/')
            path.erase(path.begin());
        return path;
    }

    [[nodiscard]] std::uint64_t id_of(const smb2_file_id& file_id)
    {
        std::uint64_t value { 0 };
        std::memcpy(&value, file_id, sizeof(value));
        return value;
    }

    // DCE/RPC 답을 짓는다 (C706 12장, 14장). 모두 little endian이다.
    class rpc_writer
    {
    public:
        void u8(const std::uint8_t value)
        {
            bytes_.push_back(value);
        }

        void u16(const std::uint16_t value)
        {
            u8(static_cast<std::uint8_t>(value & 0xffu));
            u8(static_cast<std::uint8_t>(value >> 8u));
        }

        // 머리도 본문도 4바이트 칸은 4의 배수 자리에 놓인다. 답의 머리(24바이트)가 4의 배수라 처음부터 세어도 같다.
        void u32(const std::uint32_t value)
        {
            align();
            u16(static_cast<std::uint16_t>(value & 0xffffu));
            u16(static_cast<std::uint16_t>(value >> 16u));
        }

        void align()
        {
            while (bytes_.size() % 4u != 0)
                u8(0);
        }

        // NDR의 글 하나다: 최대 길이, 시작 자리, 실제 길이, 끝의 NUL을 넣은 UTF-16.
        void text(const std::u16string_view value)
        {
            const auto length { static_cast<std::uint32_t>(value.size() + 1u) };
            u32(length);
            u32(0);
            u32(length);
            for (const char16_t unit : value)
                u16(static_cast<std::uint16_t>(unit));
            u16(0);
        }

        // 답의 공통 머리다. 전체 길이는 `take`가 채운다.
        void header(const std::uint8_t type, const std::uint32_t call_id)
        {
            constexpr std::uint8_t first_and_last { 0x03 };
            constexpr std::uint8_t little_endian { 0x10 };
            u8(5);
            u8(0);
            u8(type);
            u8(first_and_last);
            u32(little_endian);
            u16(0);
            u16(0);
            u32(call_id);
        }

        [[nodiscard]] std::vector<std::uint8_t> take()
        {
            bytes_[8] = static_cast<std::uint8_t>(bytes_.size() & 0xffu);
            bytes_[9] = static_cast<std::uint8_t>((bytes_.size() >> 8u) & 0xffu);
            return std::move(bytes_);
        }

    private:
        std::vector<std::uint8_t> bytes_ {};
    };

    // BIND의 답이다. NDR32를 받아들인다.
    [[nodiscard]] std::vector<std::uint8_t> bind_reply(const std::uint32_t call_id)
    {
        constexpr std::uint8_t bind_ack { 12 };
        constexpr std::uint8_t ndr32[] { 0x04, 0x5d, 0x88, 0x8a, 0xeb, 0x1c, 0xc9, 0x11, 0x9f, 0xe8, 0x08, 0x00, 0x2b, 0x10, 0x48, 0x60, 0x02, 0x00, 0x00, 0x00 };
        constexpr std::string_view address { "\\PIPE\\srvsvc" };
        rpc_writer writer {};
        writer.header(bind_ack, call_id);
        writer.u16(4280);
        writer.u16(4280);
        writer.u32(1);
        writer.u16(static_cast<std::uint16_t>(address.size() + 1u));
        for (const char character : address)
            writer.u8(static_cast<std::uint8_t>(character));
        writer.u8(0);
        // 결과 하나, 받아들임(0)이다.
        writer.u32(1);
        writer.u32(0);
        for (const std::uint8_t byte : ndr32)
            writer.u8(byte);
        return writer.take();
    }

    // `NetShareEnumAll`(수준 1)의 답이다 (MS-SRVS 3.1.4.8).
    [[nodiscard]] std::vector<std::uint8_t> share_list_reply(const std::uint32_t call_id)
    {
        struct share
        {
            std::u16string_view name {};
            std::uint32_t type { 0 };
            // 거짓이면 설명 자리가 NULL 포인터다.
            bool described { true };
            std::u16string_view remark {};
        };

        // 종류마다 하나씩이고, 끝의 이름은 경로처럼 읽혀 client가 뺀다.
        static constexpr share shares[] {
            { u"photos", 0x00000000u, true, u"가족 사진" },
            { u"C$", 0x80000000u, true, u"Default share" },
            { u"IPC$", 0x80000003u, true, u"Remote IPC" },
            { u"laser", 0x00000001u, true, u"" },
            { u"modem", 0x00000002u, true, u"Serial" },
            { u"scratch", 0x40000000u, false, u"" },
            { u"bad/name", 0x00000000u, true, u"" },
        };
        constexpr std::uint8_t response { 2 };
        constexpr std::uint32_t level { 1 };
        const std::uint32_t count { pipe_error == 0 ? static_cast<std::uint32_t>(std::size(shares)) : 0u };
        // NULL이 아닌 포인터의 표시다. 값은 뜻이 없고 서로 다르면 된다.
        std::uint32_t reference { 0x00020000u };
        rpc_writer writer {};
        writer.header(response, call_id);
        writer.u32(0);
        writer.u32(0);
        writer.u32(level);
        writer.u32(level);
        writer.u32(reference++);
        writer.u32(count);
        writer.u32(count != 0 ? reference++ : 0u);
        if (count != 0)
        {
            writer.u32(count);
            for (const share& item : shares)
            {
                writer.u32(reference++);
                writer.u32(item.type);
                writer.u32(item.described ? reference++ : 0u);
            }
            for (const share& item : shares)
            {
                writer.text(item.name);
                if (item.described)
                    writer.text(item.remark);
            }
        }
        // 전체 수, 이어 읽을 자리(없음), 결과다.
        writer.u32(count);
        writer.u32(0);
        writer.u32(pipe_error);
        return writer.take();
    }

    int on_authorize(smb2_server*, smb2_context* const context, const char* const user, const char*, const char*)
    {
        if (user == nullptr || user[0] == '\0' || std::strcmp(user, "guest") == 0)
            return 0;
        if (std::strcmp(user, "reader") != 0)
            return -1;
        smb2_set_user(context, user);
        smb2_set_password(context, "secret");
        return 0;
    }

    int on_session(smb2_server*, smb2_context*)
    {
        return 0;
    }

    int on_logoff(smb2_server*, smb2_context*)
    {
        return 0;
    }

    // 처리기는 요청과 답의 자리가 있는지 먼저 본다.
    int on_tree_connect(smb2_server*, smb2_context*, smb2_tree_connect_request* const request, smb2_tree_connect_reply* const reply)
    {
        if (request == nullptr || reply == nullptr)
            return -1;
        // 경로는 UTF-16 `\\서버\공유`다. 마지막 조각만 ASCII로 본다.
        std::string share {};
        for (std::uint16_t index { 0 }; index < request->path_length / 2u; ++index)
        {
            const std::uint16_t unit { request->path[index] };
            if (unit == u'\\')
                share.clear();
            else
                share.push_back(static_cast<char>(unit < 0x80u ? unit : u'?'));
        }
        for (char& character : share)
            if (character >= 'a' && character <= 'z')
                character = static_cast<char>(character - 'a' + 'A');
        if (share == "IPC$")
        {
            reply->share_type = SMB2_SHARE_TYPE_PIPE;
            reply->maximal_access = 0x1f00a9;
            return 0;
        }
        reply->share_type = SMB2_SHARE_TYPE_DISK;
        if (share == "SEALED")
            reply->share_flags = SMB2_SHAREFLAG_ENCRYPT_DATA;
        reply->maximal_access = 0x101f01ff;
        return 0;
    }

    int on_tree_disconnect(smb2_server*, smb2_context*, const uint32_t)
    {
        return 0;
    }

    // 열기를 이 NT 상태로 거절한다. 처리기가 음수로 돌려주면 libsmb2는 늘 STATUS_NOT_IMPLEMENTED로 답하므로 오류를 스스로 답한다.
    [[nodiscard]] int refuse_create(smb2_context* const context, const std::uint32_t status)
    {
        smb2_error_reply error {};
        smb2_pdu* const answer { smb2_cmd_error_reply_async(context, &error, SMB2_CREATE, static_cast<int>(status), nullptr, nullptr) };
        if (answer == nullptr)
            return -1;
        smb2_set_pdu_message_id(context, answer, smb2_get_last_request_message_id(context));
        smb2_queue_pdu(context, answer);
        return 1;
    }

    // 시험이 잠으로 어림하지 않고 `slow`를 여는 때를 알게 한다. 듣는 쪽이 없으면 쓰기가 실패할 뿐이다 (SIGPIPE는 `main`이 막는다).
    void announce_slow()
    {
        const char byte { 1 };
        if (slow_notice >= 0 && ::write(slow_notice, &byte, 1) != 1)
            slow_notice = -1;
    }

    int on_create(smb2_server*, smb2_context* const context, smb2_create_request* const request, smb2_create_reply* const reply)
    {
        if (request == nullptr || reply == nullptr)
            return -1;
        const std::string path { path_of(request->name) };
        if (path == "drop-once" && dropped == false)
        {
            // 답하지 않고 끊는다. client는 쓰던 연결이 끊긴 것을 본다.
            dropped = true;
            smb2_close_context(context);
            return 1;
        }
        if (path == "slow")
        {
            announce_slow();
            std::this_thread::sleep_for(std::chrono::seconds { 2 });
        }
        if (path == "locked" || (path == share_pipe_name && pipe_mode == share_pipe::locked))
            return refuse_create(context, SMB2_STATUS_ACCESS_DENIED);
        if (path == "link")
            return refuse_create(context, SMB2_STATUS_STOPPED_ON_SYMLINK);
        if (path == share_pipe_name && pipe_mode != share_pipe::none)
        {
            const std::uint64_t id { next_handle++ };
            handles[id] = handle { path, 0 };
            reply->create_action = 1;
            reply->file_attributes = SMB2_FILE_ATTRIBUTE_NORMAL;
            std::memcpy(reply->file_id, &id, sizeof(id));
            return 0;
        }
        const auto found { nodes.find(path) };
        if (found == nodes.end())
            return -1;
        const std::uint64_t id { next_handle++ };
        handles[id] = handle { path, 0 };
        reply->create_action = 1;
        reply->file_attributes = found->second.directory ? SMB2_FILE_ATTRIBUTE_DIRECTORY : SMB2_FILE_ATTRIBUTE_NORMAL;
        reply->end_of_file = found->second.data.size();
        reply->allocation_size = found->second.data.size();
        std::memcpy(reply->file_id, &id, sizeof(id));
        return 0;
    }

    int on_close(smb2_server*, smb2_context*, smb2_close_request* const request, smb2_close_reply* const reply)
    {
        if (request == nullptr || reply == nullptr)
            return -1;
        handles.erase(id_of(request->file_id));
        std::memset(reply, 0, sizeof(*reply));
        return 0;
    }

    int on_read(smb2_server*, smb2_context*, smb2_read_request* const request, smb2_read_reply* const reply)
    {
        if (request == nullptr || reply == nullptr)
            return -1;
        const auto opened { handles.find(id_of(request->file_id)) };
        if (opened == handles.end())
            return -1;
        const std::vector<std::uint8_t>& data { nodes[opened->second.path].data };
        const std::uint64_t begin { std::min<std::uint64_t>(request->offset, data.size()) };
        const std::uint64_t length { std::min<std::uint64_t>(request->length, data.size() - begin) };
        reply->data_length = static_cast<uint32_t>(length);
        reply->data_remaining = 0;
        reply->data = nullptr;
        if (length != 0)
        {
            reply->data = static_cast<uint8_t*>(std::malloc(length));
            if (reply->data == nullptr)
                return -1;
            std::memcpy(reply->data, data.data() + begin, length);
        }
        return 0;
    }

    int on_ioctl(smb2_server*, smb2_context*, smb2_ioctl_request* const request, smb2_ioctl_reply* const reply)
    {
        if (request == nullptr || reply == nullptr)
            return -1;
        std::memset(reply, 0, sizeof(*reply));
        reply->ctl_code = request->ctl_code;
        std::memcpy(reply->file_id, request->file_id, SMB2_FD_SIZE);
        if (request->ctl_code == SMB2_FSCTL_PIPE_TRANSCEIVE)
        {
            constexpr std::uint8_t rpc_request { 0 };
            constexpr std::uint8_t rpc_bind { 11 };
            constexpr std::uint8_t share_enum_operation { 15 };
            const auto opened { handles.find(id_of(request->file_id)) };
            if (opened == handles.end() || opened->second.path != share_pipe_name || request->input == nullptr || request->input_count < 24u)
                return -1;
            const auto* const input { static_cast<const std::uint8_t*>(request->input) };
            const std::uint32_t call_id { input[12] | (std::uint32_t { input[13] } << 8u) | (std::uint32_t { input[14] } << 16u) | (std::uint32_t { input[15] } << 24u) };
            if (input[2] == rpc_bind)
                pipe_reply = bind_reply(call_id);
            else if (input[2] == rpc_request && input[22] == share_enum_operation)
                pipe_reply = share_list_reply(call_id);
            else
                return -1;
            reply->output = pipe_reply.data();
            reply->output_count = static_cast<uint32_t>(pipe_reply.size());
            return 0;
        }
        return request->ctl_code == SMB2_FSCTL_VALIDATE_NEGOTIATE_INFO ? 0 : -1;
    }

    int on_nothing(smb2_server*, smb2_context*)
    {
        return 0;
    }

    int on_query_directory(smb2_server*, smb2_context*, smb2_query_directory_request* const request, smb2_query_directory_reply* const reply)
    {
        if (request == nullptr || reply == nullptr)
            return -1;
        // libsmb2의 서버는 항목을 이 구조체(64비트로 맞춘 칸)로 받아 선 위의 꼴로 바꾼다. 빈 답은
        // STATUS_NO_MORE_FILES다. 답마다 하나씩 내, client가 다 받을 때까지 다시 묻는 길을 지나게 한다.
        reply->output_buffer = nullptr;
        reply->output_buffer_length = 0;
        const auto opened { handles.find(id_of(request->file_id)) };
        if (opened == handles.end())
            return 0;
        const node& folder { nodes[opened->second.path] };
        if (opened->second.next >= folder.children.size())
            return 0;
        const std::size_t index { opened->second.next++ };
        const std::size_t slot { (sizeof(smb2_fileidbothdirectoryinformation) + 7u) & ~std::size_t { 7u } };
        auto* const buffer { static_cast<uint8_t*>(std::calloc(1, slot)) };
        if (buffer == nullptr)
            return -1;
        const std::string& name { folder.children[index] };
        const std::string child { opened->second.path.empty() ? name : opened->second.path + "/" + name };
        const node& item { nodes[child] };
        auto* const entry { reinterpret_cast<smb2_fileidbothdirectoryinformation*>(buffer) };
        entry->file_index = static_cast<uint32_t>(index);
        entry->end_of_file = item.data.size();
        entry->allocation_size = item.data.size();
        entry->file_attributes = item.directory ? SMB2_FILE_ATTRIBUTE_DIRECTORY : SMB2_FILE_ATTRIBUTE_NORMAL;
        // 이름은 서버가 답을 지을 때까지 살아 있어야 한다. 표의 이름 칸을 그대로 가리킨다.
        entry->name = name.c_str();
        reply->output_buffer = buffer;
        reply->output_buffer_length = static_cast<uint32_t>(slot);
        return 0;
    }

    smb2_server_request_handlers handlers {};
    smb2_server server {};

    void on_new_client(smb2_context* const context, void*)
    {
        smb2_set_version(context, SMB2_VERSION_ANY);
    }
}

int main(const int argc, char** const argv)
{
    // libsmb2의 서버 쪽도 `writev`로 쓴다. client가 먼저 끊은 뒤에 써도 서버가 죽지 않고 `EPIPE`를 받게 한다.
#ifdef SIGPIPE
    std::signal(SIGPIPE, SIG_IGN);
#endif
    if (argc < 2)
        return 2;
    build_share();
    const std::string_view mode { argc > 2 ? argv[2] : "" };
    if (mode == "shares")
        pipe_mode = share_pipe::lists;
    else if (mode == "shares-locked")
        pipe_mode = share_pipe::locked;
    else if (mode == "shares-denied" || mode == "shares-invalid")
    {
        pipe_mode = share_pipe::refuses;
        pipe_error = mode == "shares-denied" ? 5u : 124u;
    }
    if (argc > 3)
        slow_notice = std::atoi(argv[3]);
    handlers.authorize_user = on_authorize;
    handlers.session_established = on_session;
    handlers.logoff_cmd = on_logoff;
    handlers.tree_connect_cmd = on_tree_connect;
    handlers.tree_disconnect_cmd = on_tree_disconnect;
    handlers.create_cmd = on_create;
    handlers.close_cmd = on_close;
    handlers.read_cmd = on_read;
    handlers.ioctl_cmd = on_ioctl;
    handlers.cancel_cmd = on_nothing;
    handlers.echo_cmd = on_nothing;
    handlers.query_directory_cmd = on_query_directory;
    server.port = static_cast<uint16_t>(std::atoi(argv[1]));
    server.handlers = &handlers;
    server.allow_anonymous = 1;
    server.signing_enabled = mode == "signing" ? 1 : 0;
    std::strcpy(server.hostname, "luil-test");
    return smb2_serve_port(&server, 16, on_new_client, nullptr) == 0 ? 0 : 1;
}

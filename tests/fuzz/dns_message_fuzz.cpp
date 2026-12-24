#include "fuzz_support.h"

#include "net/dns_message.h"

#include <cstddef>
#include <cstdint>
#include <vector>

// 같은 네트워크의 아무 기기나 보낼 수 있는 mDNS 응답이다. 패킷을 읽고, 서버를 짓고, 다음에 물을 질의까지 짓는다.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* const data, const std::size_t size)
{
    std::vector<luil::net::dns_record> records {};
    luil::net::add_dns_response({ data, size }, "eth0", records);
    luil_fuzz::require(records.size() <= luil::net::dns_record_limit);

    const auto servers { luil::net::collect_smb_servers(records) };
    luil_fuzz::require(servers.size() <= luil::net::smb_server_limit);
    const auto questions { luil::net::missing_smb_questions(records) };
    luil_fuzz::require(luil::net::make_dns_query(0, questions).size() <= luil::net::dns_packet_limit);
    for (const luil::net::dns_record& record : records)
        static_cast<void>(luil::net::dns_address_text(record));
    return 0;
}

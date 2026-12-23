#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <vector>

// 끊을 수 없는 이름 풀기를 끊을 수 있게 기다린다 (docs/smb-client-design.md의 "이름 풀기").
//
// `getaddrinfo`는 답이 올 때까지 돌아오지 않는다. 그래서 따로 도는 thread에 맡기고, 부른 쪽은 취소와 시한을 보며 기다린다.
// 기다리기를 그만둔 뒤에도 그 thread는 풀기가 끝날 때까지 돈다. 제 공유 상태만 들어 이 객체가 사라진 뒤에도 안전하다.
// libsmb2도 소켓도 모르므로 Windows의 core test에서도 돈다.
namespace luil::net {
    // 풀기의 답이다.
    struct smb_lookup_answer
    {
        // 숫자 주소다. 비면 풀지 못했고 `message`가 이유다.
        std::vector<std::string> addresses {};
        std::string message {};
    };

    // 이름을 푸는 막히는 함수다. 따로 도는 thread에서 불린다. 부른 쪽이 먼저 사라질 수 있으니 빌린 것을 잡지 않는다.
    using smb_lookup_function = std::function<smb_lookup_answer(const std::string& host)>;

    enum class smb_lookup_outcome
    {
        // 답이 왔다 (풀지 못한 답도 답이다).
        answered,
        // `give_up`이 참이 되어 기다리기를 그만두었다.
        abandoned,
        // 끝나지 않은 풀기가 상한에 찼다.
        busy,
        // thread를 띄우지 못했다.
        failed,
    };

    class smb_name_lookups
    {
    public:
        // `max_pending`은 끝나지 않은 풀기(이름 수)의 상한이다. 버린 풀기가 요청마다 thread를 쌓지 않게 한다.
        smb_name_lookups(smb_lookup_function lookup, std::size_t max_pending);

        // `host`를 푼다. 같은 이름을 이미 풀고 있으면 새 thread 없이 그 답을 함께 기다린다. `give_up`은 시작하기 전과
        // 기다리는 동안 100 ms마다 본다. 여러 thread에서 불러도 된다.
        [[nodiscard]] smb_lookup_outcome resolve(const std::string& host, const std::function<bool()>& give_up, smb_lookup_answer& answer);

        // 끝나지 않은 풀기의 수다.
        [[nodiscard]] std::size_t pending() const;

    private:
        struct state;

        std::shared_ptr<state> state_ {};
    };
}

#pragma once

#include <cerrno>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>

namespace luil::android {
    // 원자적 파일 교체가 대상을 고르는 규칙이다 (platform-services-design.md). 파일 시스템에 묻는 일은 부르는 쪽이 넘긴다.
    //  - OS 헤더를 쓰지 않아 header 하나로 둔다. 파일을 만지지 않는 규칙이라 어느 플랫폼의 core test에서나 본다.

    // 심볼릭 링크를 따라 실제로 바꿀 경로를 찾는다. 링크 자리에 새 파일을 놓으면 링크가 보통 파일이 되고 원래 대상은
    // 옛 내용에 남는다.
    //  - `read_link(경로)`는 링크의 글을 답한다. 링크가 아니거나 없는 경로면 `std::nullopt`, 링크인데 읽지 못했으면 빈 글이다
    //    (그때의 `errno`를 그대로 둔다).
    //  - 끊긴 링크는 링크가 가리키는 자리를 답한다 (링크를 열어 쓰는 것과 같다). 고리는 `errno`를 `ELOOP`로 두고 실패한다.
    template<typename ReadLink>
    [[nodiscard]] std::optional<std::string> follow_links(std::string path, ReadLink read_link)
    {
        for (int hop { 0 }; hop < 32; ++hop)
        {
            std::optional<std::string> destination { read_link(std::as_const(path)) };
            if (destination.has_value() == false)
                return path;
            if (destination->empty())
                return std::nullopt;
            // 상대 링크는 링크가 든 폴더가 기준이다. `..`는 커널이 풀게 글자 그대로 잇는다.
            const std::size_t slash { path.rfind('/') };
            if (destination->front() == '/' || slash == std::string::npos)
                path = std::move(*destination);
            else
                path = path.substr(0, slash + 1) + *destination;
        }
        errno = ELOOP;
        return std::nullopt;
    }

    // 옛 그룹을 새 파일에 옮기지 못했을 때의 권한이다. 그룹 권한을 다른 사용자의 것까지로 좁힌다 — 옛 그룹에 준 권한이
    // 다른 그룹에 열리지 않는다.
    [[nodiscard]] constexpr unsigned int permissions_without_group(const unsigned int permissions) noexcept
    {
        return (permissions & ~070u) | (permissions & ((permissions & 007u) << 3u));
    }
}

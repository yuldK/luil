#pragma once

#include "luil/app/platform_services.h"

#include <windows.h>

namespace luil::win32 {
    // 임시 파일의 이름을 대상 이름으로 바꾸는 시도의 수와 첫 시도 뒤의 대기다. 대기는 시도마다 두 배다 (모두 310 ms).
    //  - 백신·색인기처럼 `FILE_SHARE_DELETE` 없이 잠깐 여는 쪽을 넘기는 값이다. 저장은 UI thread에서도 부를 수 있어
    //    오래 쥔 잠금은 기다리지 않는다.
    inline constexpr int file_publish_attempts { 6 };
    inline constexpr DWORD file_publish_first_retry_ms { 10 };

    // 실패 시험도 생성·닫기·삭제는 실제 핸들과 같은 경로를 거친다.
    struct file_operations
    {
        decltype(&WriteFile) write { &WriteFile };
        decltype(&FlushFileBuffers) flush { &FlushFileBuffers };
        decltype(&MoveFileExW) replace { &MoveFileExW };
    };

    [[nodiscard]] platform_result replace_file(std::u8string_view path, std::span<const std::uint8_t> contents, const file_operations& operations);
}

#pragma once

#include "luil/app/platform_services.h"

#include <windows.h>

namespace luil::win32 {
    // 실패 시험도 생성·닫기·삭제는 실제 핸들과 같은 경로를 거친다.
    struct file_operations
    {
        decltype(&WriteFile) write { &WriteFile };
        decltype(&FlushFileBuffers) flush { &FlushFileBuffers };
        decltype(&MoveFileExW) replace { &MoveFileExW };
    };

    [[nodiscard]] platform_result replace_file(std::u8string_view path, std::span<const std::uint8_t> contents, const file_operations& operations);
}

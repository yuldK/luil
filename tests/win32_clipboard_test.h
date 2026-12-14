#pragma once

#include <catch2/catch_test_macros.hpp>

#include <windows.h>

namespace luil_test {
    // 백업도 일부 형식만 보존하므로 격리된 데스크톱에서 명시적으로 허용한 경우에만 시스템 클립보드를 건드린다.
    inline void require_system_clipboard()
    {
        wchar_t enabled[2] {};
        if (GetEnvironmentVariableW(L"LUIL_CLIPBOARD_TESTS", enabled, 2) != 1 || enabled[0] != L'1')
            SKIP("Set LUIL_CLIPBOARD_TESTS=1 on an isolated desktop to allow overwriting the system clipboard.");
    }
}

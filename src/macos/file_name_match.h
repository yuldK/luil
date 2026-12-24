#pragma once

#include <CoreFoundation/CoreFoundation.h>

#include <string_view>
#include <unistd.h>

// 파일 감시가 앱이 준 이름과 디스크의 이름을 볼륨처럼 견주는 규칙이다 (file-watch-design.md). macOS·iOS 감시자가 함께 쓴다.
//  - Apple의 파일 시스템은 조합형과 분해형을 같은 이름으로 연다. 기본 APFS는 대소문자도 가리지 않는다. 글자 그대로
//    견주면 그렇게 연 파일의 변경이 앱에 오지 않는다.
namespace luil::macos {
    // 그 폴더의 볼륨이 이름의 대소문자를 가리지 않는가다. 묻지 못하면 가리는 것으로 본다.
    [[nodiscard]] inline bool folder_ignores_case(const char* const folder) noexcept
    {
        return ::pathconf(folder, _PC_CASE_SENSITIVE) == 0;
    }

    // 두 UTF-8 이름이 그 볼륨에서 같은 파일을 가리키는가다. UTF-8이 아닌 이름은 바이트가 같을 때만 같다.
    [[nodiscard]] inline bool same_file_name(const std::u8string_view left, const std::u8string_view right, const bool ignores_case) noexcept
    {
        if (left == right)
            return true;
        const auto string_of = [](const std::u8string_view text) {
            return CFStringCreateWithBytes(kCFAllocatorDefault, reinterpret_cast<const UInt8*>(text.data()), static_cast<CFIndex>(text.size()), kCFStringEncodingUTF8, false);
        };
        const CFStringRef first { string_of(left) };
        const CFStringRef second { string_of(right) };
        CFStringCompareFlags options { kCFCompareNonliteral };
        if (ignores_case)
            options |= kCFCompareCaseInsensitive;
        const bool same { first != nullptr && second != nullptr && CFStringCompare(first, second, options) == kCFCompareEqualTo };
        if (first != nullptr)
            CFRelease(first);
        if (second != nullptr)
            CFRelease(second);
        return same;
    }
}

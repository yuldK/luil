#pragma once

#include <cstddef>
#include <functional>

namespace luil::win32 {
    // 이 뒤에 거는 감시의 버퍼 크기를 바꾼다. 0이면 기본(64 KB)이다.
    //  - test 손잡이다. 작은 버퍼로 OS 넘침(빈 결과)을 일으켜 rescan을 본다. 앱이 부를 자리가 아니다.
    void set_file_watch_buffer_bytes_for_tests(std::size_t bytes) noexcept;
    // 폴더를 열기 직전에 여는 thread에서 부를 것을 건다. 비면 거둔다.
    //  - test 손잡이다. 응답 없는 서버처럼 막히는 열기를 흉내 낸다. 앱이 부를 자리가 아니다.
    void set_file_watch_open_hook_for_tests(std::function<void()> hook);
    // 연 폴더를 걸기 직전에 감시 thread에서 부를 것을 건다. 비면 거둔다.
    //  - test 손잡이다. 던져서 감시 thread가 실패로 끝나는 길을 흉내 낸다. 앱이 부를 자리가 아니다.
    void set_file_watch_adopt_hook_for_tests(std::function<void()> hook);
}

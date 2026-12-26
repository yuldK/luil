#pragma once

#include <functional>

namespace luil::macos {
    // 폴더를 건 뒤 감시를 표에 올리기 직전에 감시 thread에서 부를 것을 건다. 비면 거둔다. macOS와 iOS의 감시자가 각자 세운다.
    //  - test 손잡이다. 던져서 감시 thread가 실패로 끝나는 길을 흉내 낸다. 앱이 부를 자리가 아니다.
    void set_file_watch_register_hook_for_tests(std::function<void()> hook);
}

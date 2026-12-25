#pragma once

#include <windows.h>

#include <string>

namespace luil::win32 {
    // popup·보조 창·도킹 표면의 창 클래스 하나다. 그 모양의 창을 처음 만들 때 등록한다.
    //  - 등록을 풀지 않는다. 클래스는 프로세스가 끝날 때 OS가 거두고, 같은 이름이 이미 있으면 그것을 쓴다.
    class surface_window_class
    {
    public:
        surface_window_class() = default;
        surface_window_class(const surface_window_class&) = delete;
        surface_window_class& operator=(const surface_window_class&) = delete;

        // 등록된 클래스의 이름이다. 등록하지 못했으면 nullptr이고 다음 호출이 다시 해 본다.
        //  - 등록한 뒤에는 인자를 보지 않는다.
        //  - 이름이 비었거나 255자를 넘으면 OS에 묻지 않고 등록하지 못한 것으로 답한다.
        [[nodiscard]] const std::wstring* ensure(HINSTANCE instance, std::wstring name, UINT style, WNDPROC procedure);

    private:
        std::wstring name_ {};
        bool registered_ { false };
    };
}

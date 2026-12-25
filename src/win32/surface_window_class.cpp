#include "win32/surface_window_class.h"

#include <cstddef>
#include <utility>

namespace luil::win32 {
    namespace {
        // Win32가 받는 창 클래스 이름의 가장 긴 길이다 (끝의 0은 세지 않는다).
        constexpr std::size_t max_class_name_length { 255 };
    }

    const std::wstring* surface_window_class::ensure(const HINSTANCE instance, std::wstring name, const UINT style, const WNDPROC procedure)
    {
        if (registered_)
            return &name_;
        // OS도 이런 이름을 거절하지만, 거절하기 전에 자기 버퍼 밖까지 길이를 센다.
        if (name.empty() || name.size() > max_class_name_length)
            return nullptr;
        name_ = std::move(name);
        WNDCLASSEXW window_class {};
        window_class.cbSize = sizeof(window_class);
        window_class.style = style;
        window_class.lpfnWndProc = procedure;
        window_class.hInstance = instance;
        window_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        window_class.lpszClassName = name_.c_str();
        registered_ = RegisterClassExW(&window_class) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
        return registered_ ? &name_ : nullptr;
    }
}

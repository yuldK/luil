#include "win32/surface_window_class.h"

#include <utility>

namespace luil::win32 {
    const std::wstring* surface_window_class::ensure(const HINSTANCE instance, std::wstring name, const UINT style, const WNDPROC procedure)
    {
        if (registered_)
            return &name_;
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

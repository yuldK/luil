#include "win32/surface_window_class.h"

#include <utility>

namespace luil::win32 {
    bool valid_window_class_name(const std::wstring_view name) noexcept
    {
        return name.empty() == false && name.size() <= max_window_class_name_length && name.find(L'\0') == std::wstring_view::npos;
    }

    bool valid_app_class_name(const std::wstring_view name) noexcept
    {
        return valid_window_class_name(name) && name.size() <= max_app_class_name_length;
    }

    std::wstring surface_class_name(const std::wstring_view app_class_name, const surface_class_kind kind)
    {
        std::wstring name { app_class_name };
        name += surface_class_suffixes[static_cast<std::size_t>(kind)];
        return name;
    }

    const std::wstring* surface_window_class::ensure(const HINSTANCE instance, std::wstring name, const UINT style, const WNDPROC procedure)
    {
        if (registered_)
            return &name_;
        // OS도 이런 이름을 거절하지만, 거절하기 전에 자기 버퍼 밖까지 길이를 센다.
        if (valid_window_class_name(name) == false)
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

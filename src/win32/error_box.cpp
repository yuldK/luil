#include "win32/error_box.h"

#include "win32/utf8.h"

#include <utility>

namespace luil::win32 {
    namespace {
        [[nodiscard]] error_box_function& error_box_override()
        {
            static error_box_function box {};
            return box;
        }
    }

    std::wstring diagnostic_text(const std::u8string& error)
    {
        if (auto converted { utf8_to_utf16(error) }; converted.value.has_value() && converted.value->empty() == false)
            return std::move(*converted.value);
        return L"An error occurred, but its description could not be read.";
    }

    void show_error_box(const HWND owner, const std::wstring& text, const std::wstring& title)
    {
        if (const error_box_function& box { error_box_override() }; box != nullptr)
        {
            box(owner, text, title);
            return;
        }
        MessageBoxW(owner, text.c_str(), title.c_str(), MB_OK | MB_ICONERROR);
    }

    scoped_error_box::scoped_error_box(error_box_function box)
        : previous_ { std::exchange(error_box_override(), std::move(box)) }
    {
    }

    scoped_error_box::~scoped_error_box()
    {
        error_box_override() = std::move(previous_);
    }
}

#pragma once

#include <windows.h>

#include <functional>
#include <string>

namespace luil::win32 {
    // 사용자와 디버거에 보일 진단 글이다. 옮기지 못한 글은 고정 글로 대신해 실패 자체는 늘 알린다.
    [[nodiscard]] std::wstring diagnostic_text(const std::u8string& error);

    // 오류 상자 하나를 띄우고 닫힐 때까지 기다리는 함수다. `MessageBoxW`를 대신하는 seam이다.
    //  - 상자는 사람이 누를 때까지 돌아오지 않는다. test가 가짜를 꽂아 멈추지 않고 무엇을 띄우려 했는지 본다.
    using error_box_function = std::function<void(HWND owner, const std::wstring& text, const std::wstring& title)>;

    // 오류 상자를 띄운다. 기본은 실제 `MessageBoxW`이고, `scoped_error_box`가 살아 있는 동안은 그것이다.
    //  - **`WM_QUIT`이 큐에 있으면 실제 상자는 뜨자마자 닫힌다.** 상자의 modal 루프가 그것을 만나 끝나기 때문이다.
    //    부르는 쪽은 `PostQuitMessage`보다 먼저 부른다.
    void show_error_box(HWND owner, const std::wstring& text, const std::wstring& title);

    // 살아 있는 동안 오류 상자를 `box`로 바꾼다 (`scoped_tray_shell`과 같은 비공개 test 길이다).
    class scoped_error_box
    {
    public:
        explicit scoped_error_box(error_box_function box);
        scoped_error_box(const scoped_error_box&) = delete;
        scoped_error_box& operator=(const scoped_error_box&) = delete;
        ~scoped_error_box();

    private:
        error_box_function previous_ {};
    };
}

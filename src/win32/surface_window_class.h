#pragma once

#include <windows.h>

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>

namespace luil::win32 {
    // 보조 표면의 창 클래스 이름은 앱의 `window_config::class_name`에 이 접미사를 붙인 것이다. 차례가 `surface_class_suffixes`의 자리다.
    enum class surface_class_kind : std::size_t
    {
        secondary,
        docked,
        popup,
        rounded_popup,
    };

    inline constexpr std::wstring_view surface_class_suffixes[] { L".Secondary", L".Docked", L".Popup", L".PopupRounded" };

    // Win32가 받는 창 클래스 이름의 가장 긴 길이다 (끝의 0은 세지 않는다).
    inline constexpr std::size_t max_window_class_name_length { 255 };
    // 앱이 고를 수 있는 가장 긴 이름이다. 가장 긴 접미사를 붙여도 위의 한도 안이다.
    inline constexpr std::size_t max_app_class_name_length { max_window_class_name_length - std::ranges::max(surface_class_suffixes, {}, &std::wstring_view::size).size() };

    // 등록할 수 있는 창 클래스 이름인가다. 비지 않고, 한도 안이고, 가운데에 0 문자가 없다 (OS는 그 앞까지만 읽는다).
    [[nodiscard]] bool valid_window_class_name(std::wstring_view name) noexcept;
    // 앱의 `window_config::class_name`으로 쓸 수 있는가다. 넘는 이름은 주 창만 뜨고 popup이나 보조 창이 뜨지 않는다.
    [[nodiscard]] bool valid_app_class_name(std::wstring_view name) noexcept;
    // 그 앱 이름에서 짓는 보조 표면의 클래스 이름이다.
    [[nodiscard]] std::wstring surface_class_name(std::wstring_view app_class_name, surface_class_kind kind);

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
        //  - 등록할 수 없는 이름(`valid_window_class_name`)이면 OS에 묻지 않고 등록하지 못한 것으로 답한다.
        [[nodiscard]] const std::wstring* ensure(HINSTANCE instance, std::wstring name, UINT style, WNDPROC procedure);

    private:
        std::wstring name_ {};
        bool registered_ { false };
    };
}

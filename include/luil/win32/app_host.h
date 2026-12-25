#pragma once

// 옛 경로다. host API는 플랫폼을 가리지 않으므로 `luil/app/app_host.h`와 네임스페이스
// `luil`로 옮겼다 (docs/android-design.md).
//
// 이 헤더는 옛 이름을 그대로 쓰게 하는 다리이며, 이 헤더와 옛 이름은 luil 0.2.0에서 지운다. 아래 별칭은 새 타입 **그 자체**를
// 가리키므로 `luil::win32::logic_driver`를 상속한 구동기, `luil::win32::ui_frame`을 만드는 코드가 새 이름의 코드와 섞여도 맞는다.
//  - 옛 이름을 쓰면 컴파일러가 지울 판과 새 이름을 알린다. 경고를 오류로 보는 앱(`/WX`·`/sdl`, `-Werror`)에서는 그 자리에서
//    빌드가 멈춘다.
//  - 곧바로 옮기지 못하는 앱은 `LUIL_KEEP_OLD_NAMES`를 정의해 표시를 끈다. 이 정의도 옛 이름과 함께 없어진다.
//  - 별칭이라 옛 이름으로 쓸 수 없는 꼴이 있다. 전방 선언(`namespace luil::win32 { class logic_driver; }`)은 언제나 깨지고,
//    `class`·`struct`·`enum`을 붙인 이름(`friend class luil::win32::logic_driver;`)은 표시를 켠 clang에서 깨진다.
//  - 이름을 찾는 자리도 `luil`로 옮겨 갔다. 앱이 `luil::win32`에 둔 함수를 옮겨 간 타입의 인자만으로 한정 없이 부르면 찾지
//    못하고, `using namespace luil;`을 쓰는 소스에 같은 이름의 앱 타입이 있으면 모호해진다. 둘 다 이름을 한정해 쓴다.
//  - 새 코드는 `luil/app/app_host.h`와 `luil::` 이름을 쓴다.
#include "luil/app/app_host.h"
#include "luil/win32/webview.h"

namespace luil::win32 {
#if defined(LUIL_KEEP_OLD_NAMES)
    using luil::app_host;
    using luil::logic_driver;
    using luil::popup_dismiss_reason;
    using luil::ui_frame;
    using luil::ui_popup;
    using luil::ui_window;
    using luil::window_placement;
#else
    using app_host [[deprecated("Removed in luil 0.2.0. Use luil::app_host.")]] = luil::app_host;
    using logic_driver [[deprecated("Removed in luil 0.2.0. Use luil::logic_driver.")]] = luil::logic_driver;
    using popup_dismiss_reason [[deprecated("Removed in luil 0.2.0. Use luil::popup_dismiss_reason.")]] = luil::popup_dismiss_reason;
    using ui_frame [[deprecated("Removed in luil 0.2.0. Use luil::ui_frame.")]] = luil::ui_frame;
    using ui_popup [[deprecated("Removed in luil 0.2.0. Use luil::ui_popup.")]] = luil::ui_popup;
    using ui_window [[deprecated("Removed in luil 0.2.0. Use luil::ui_window.")]] = luil::ui_window;
    using window_placement [[deprecated("Removed in luil 0.2.0. Use luil::window_placement.")]] = luil::window_placement;
#endif
}

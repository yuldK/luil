#pragma once

// 옛 경로다. 웹뷰를 frame에 싣는 값은 플랫폼을 가리지 않으므로 `luil/app/webview.h`와
// 네임스페이스 `luil`로 옮겼다. 별칭의 뜻과 한계, 지우는 판은 `luil/win32/app_host.h`와 같다.
#include "luil/app/webview.h"

namespace luil::win32 {
#if defined(LUIL_KEEP_OLD_NAMES)
    using luil::ui_webview;
    using luil::webview_creation_failure;
    using luil::webview_event;
    using luil::webview_event_kind;
    using luil::webview_layer;
    using luil::webview_policy;
#else
    using ui_webview [[deprecated("Removed in luil 0.2.0. Use luil::ui_webview.")]] = luil::ui_webview;
    using webview_creation_failure [[deprecated("Removed in luil 0.2.0. Use luil::webview_creation_failure.")]] = luil::webview_creation_failure;
    using webview_event [[deprecated("Removed in luil 0.2.0. Use luil::webview_event.")]] = luil::webview_event;
    using webview_event_kind [[deprecated("Removed in luil 0.2.0. Use luil::webview_event_kind.")]] = luil::webview_event_kind;
    using webview_layer [[deprecated("Removed in luil 0.2.0. Use luil::webview_layer.")]] = luil::webview_layer;
    using webview_policy [[deprecated("Removed in luil 0.2.0. Use luil::webview_policy.")]] = luil::webview_policy;
#endif
}

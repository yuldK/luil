#pragma once

#include "host/app_call_guard.h"

// iOS host가 부르는 이름이다. 방벽은 네 host가 함께 쓰는 `luil::guard_app_call`이다.
//  - 예외가 UIKit의 콜백 밖으로 나가면 앱이 끝난다.
namespace luil::ios {
    using luil::guard_app_call;
}

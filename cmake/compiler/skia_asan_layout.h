#pragma once

// ASan 구성에서 Skia 헤더의 배치를 미리 지은 Skia와 맞춘다. 그 구성의 모든 Skia 소비 소스가 맨 앞에 들인다
// (skia_asan_layout.cmake의 `/FI`). 설치본에도 실려 ASan을 건 소비자 앱이 같은 것을 들인다.
//  - Skia 패키지는 ASan 없이 지은 것이다. `SkTArray`는 `SK_SANITIZE_ADDRESS`가 서면 멤버를 하나 더 두어, 그것을 품은
//    형(`SkSVGSVG` 같은)의 크기와 멤버 자리가 라이브러리와 달라진다. 링크는 되고 실행 중에 남의 자리를 읽는다.
//  - `SkASAN.h`가 그 매크로를 세우는 한 곳이다. 먼저 들여 include guard를 세운 뒤 매크로를 거둔다. luil 자신의 코드와
//    표준 라이브러리는 `__SANITIZE_ADDRESS__`를 그대로 본다.
#include "include/private/SkASAN.h"

#undef SK_SANITIZE_ADDRESS

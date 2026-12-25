#pragma once

#include <windows.h>
#include <mfplay.h>

namespace luil::win32 {
    // 이 사건이 지금 연 원본의 것이 아닌가다. 참이면 상태를 바꾸지도 앱에 알리지도 않는다.
    //  - MFPlay는 사건을 자기 thread의 큐로 나른다. 새 원본을 연 뒤에도 앞 원본의 재생·끝 사건이 늦게 온다.
    //  - `generation`은 마지막 `open`의 번호이고, 매체 항목은 자기를 연 번호를 사용자 값으로 든다.
    //  - 항목을 싣지 않은 재생 사건은 여는 중(`opening`)이면 앞 원본의 것으로 본다. 새 원본은 준비되기 전에 재생되지 않는다.
    //  - 매체를 뗀 사건(`MFP_EVENT_TYPE_MEDIAITEM_CLEARED`)은 늘 앞 원본의 것이다. `open`이 새 원본을 청하기 전에 뗀다.
    //  - 항목을 싣지 않는 오류 사건(`MFP_EVENT_TYPE_ERROR`)은 가릴 수 없어 늘 지금 것으로 본다. 버리면 앱이 실패를 모른다.
    [[nodiscard]] bool media_event_outdated(const MFP_EVENT_HEADER& header, ULONG_PTR generation, bool opening) noexcept;
}

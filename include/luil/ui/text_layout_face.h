#pragma once

namespace luil {
    // 글을 그리는 글꼴의 종류다. `code`는 문맥의 고정폭 코드 글꼴이고, 없으면 UI 글꼴이다.
    //  - 측정 문맥(`measure_context::text_width`)과 배치(`text_layout_request`)가 함께 써서 ui_element.h가 읽을 수 있게 따로 둔다.
    enum class text_layout_face
    {
        ui,
        code
    };
}

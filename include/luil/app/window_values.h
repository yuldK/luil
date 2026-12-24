#pragma once

// 주 창·보조 창·popup·frame이 함께 쓰는 창의 값이다. `luil/app/app_host.h`가 들인다.

namespace luil {
    // 저장·복원되는 창 배치다.
    struct window_placement
    {
        int x { 0 };
        int y { 0 };
        int width { 0 };
        int height { 0 };
        bool maximized { false };
        // 창이 화면을 덮고 있는가다 (주 창 전용 — 전체 화면은 주 창의 것이라 보조 창의 배치에서는 늘 거짓이다).
        //
        // **참이면 나머지 값은 지금 창의 사각형이 아니라 "돌아갈 자리"다.**
        // 전체 화면 창의 사각형은 모니터가 정하므로 적어 둘 것이 없고, 적어 둘
        // 가치가 있는 것은 나올 때 되돌아갈 배치뿐이다. 그래서 이 값을 그대로
        // 저장했다가 그대로 다시 넣으면 **전체 화면으로 열리면서 돌아갈 자리도 함께
        // 산다** — 둘을 따로 저장하지 않아도 되는 이유다.
        //  - `maximized`는 뜻이 그대로이고 이 값과 **겹쳐 쓴다.** 둘 다 참이면
        //    "지금은 전체 화면, 나오면 최대화된 창"이다. 최대화 상태에서 전체
        //    화면에 들어간 사용자가 나왔을 때 창이 복원 크기로 앉지 않는 길이
        //    그것이다.
        //  - 전체 화면은 테두리 없는 창이다 (독점 전체 화면은 합성 스왑체인에
        //    설 수 없다 — docs/concepts/window.md).
        //  - **꼬리에 둔다.** 이 집합체를 위치 초기화로 짓는 앱이 있어
        //    (examples/demo_main.cpp) 가운데 끼우면 그 자리들의 뜻이 조용히 어긋난다.
        bool fullscreen { false };

        [[nodiscard]] bool valid() const noexcept
        {
            return width > 0 && height > 0;
        }

        [[nodiscard]] bool operator==(const window_placement&) const noexcept = default;
    };

    // top-level 표면 뒤에 까는 배경 효과다 (docs/backdrop-design.md).
    // 주 창(`ui_frame::backdrop`)·보조 창(`ui_window::backdrop`)·popup(`ui_popup::backdrop`)이 같은 값으로 고른다.
    // 뜻으로 고르고, 어떤 길로 세울지는 플랫폼이 표면의 표시 방식·활성화 여부에 맞춰 고른다. 서지 않으면 표면은
    // 지금처럼 불투명하고 그 까닭은 플랫폼이 알린다 (Win32는 `window_delegate::make_backdrop_message`).
    //  - 효과가 선 표면은 바탕을 `backdrop_background`로 칠한다. 표면·입력칸 같은 다른 역할은 그대로 불투명하다.
    //  - Android는 보지 않는다.
    enum class window_backdrop
    {
        none,
        // 바탕화면 색을 옅게 깐다. 뒤 창은 비치지 않는다.
        //  - 활성 창의 재질이라 활성화되지 않는 popup에는 서지 않는다 (`unsupported_presentation`).
        mica,
        // mica보다 진한 변형이다 (탭이 많은 창의 바탕).
        mica_alt,
        // 뒤에 있는 것을 흐리게 비춘다. 메뉴·플라이아웃처럼 떠 있는 판의 재질이다.
        acrylic,
    };
}

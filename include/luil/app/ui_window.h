#pragma once

// 주 창 곁의 보조 top-level 창의 계약이다. `luil/app/app_host.h`가 들인다.

#include "luil/app/taskbar.h"
#include "luil/app/window_values.h"
#include "luil/ui/app_message.h"
#include "luil/ui/caption_element.h"
#include "luil/ui/ui_events.h"
#include "luil/ui/ui_tree.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace luil {
    // 화면의 한 점에 창을 세우는 닻이다 (`ui_window::screen_anchor`).
    // 새 창 client의 논리 점 (`client_x`, `client_y`)이 화면의 물리 점 `screen`에 오게 놓는다 — 끌어 낸 탭을 놓은
    // 자리에 그 탭이 그대로 오는 새 창이 이것이다.
    //  - 논리 점을 물리로 바꾸는 배율은 **그 화면 점이 있는 모니터의 것**이다. 앱은 모니터 배치도 배율도 모른 채
    //    "탭이 이 점에 오게"만 말한다.
    //  - 그 뒤 창을 그 모니터의 작업 영역 안으로 민다 (다른 초기 배치와 같은 규칙). 밀린 만큼 점은 어긋난다.
    struct window_screen_anchor
    {
        screen_point screen {};
        float client_x { 0.0f };
        float client_y { 0.0f };

        [[nodiscard]] bool operator==(const window_screen_anchor&) const noexcept = default;
    };

    // 주 창 곁의 보조 top-level 창 하나다. 기본은 주 창이 소유하는 도구·문서 창이고, `independent`면 주 창에 매이지
    // 않는 창이다 (브라우저의 창 하나처럼).
    // 열림·닫힘은 popup처럼 앱 상태다: frame에 실으면 창이 생기고 빼면 사라진다.
    // 자기 캡션(custom caption)·테두리·DPI를 갖고 화면 어디로든 움직인다
    // (multi-window-design.md).
    // tree는 그 창 client의 (0,0)에서 시작하는 분리 tree이고,
    // 주 창처럼 caption_element를 tree 맨 위에 앱이 담는다.
    struct ui_window
    {
        // 표면 id다. popup id와 같은 이름 공간을 쓴다.
        std::u8string id {};
        // custom caption의 제목·아이콘·툴팁이다.
        // 비클라이언트 hit test가 이 metrics를 쓴다.
        caption_config caption {};
        // 초기 배치다 (논리 픽셀). x·y는 주 창 client 기준이다.
        // 창을 만들 때 한 번만 쓰고, 이후의 이동·크기 조절은 사용자의 것이다 (앱은 `placement`로 그 결과를 받는다).
        //  - 화면 자리로 놓으려면 `screen_anchor`, 저장해 둔 배치로 되돌리려면 `initial_placement`다. 둘이 x·y보다 앞선다.
        float x { 0.0f };
        float y { 0.0f };
        //  - 저장 배치가 없는 창은 그 모니터의 작업 영역 안에 연다. 청한 크기가 작업 영역보다 크면 작업 영역으로 줄이고(최소
        //    크기 아래로는 줄이지 않는다), 최소 크기보다 작으면 최소 크기로 늘린다. 밖으로 나가면 안으로 민다. 앱은
        //    `metrics`로 실제 크기를 받는다.
        // client 크기다. 0 이하면 창을 만들지 않는다.
        float width { 0.0f };
        float height { 0.0f };
        // 사용자가 이보다 작게 줄일 수 없는 client 크기다. 이보다 작은 창을 열려면 이 값도 함께 줄인다.
        float minimum_width { 200.0f };
        float minimum_height { 120.0f };
        std::shared_ptr<const ui_tree> tree {};
        // 크기·배율이 정해지거나 바뀔 때 게시할 메시지다 (생성 직후·크기 조절·DPI 변경).
        // 앱은 이것으로 그 창의 tree를 다시 배치한다.
        // 비어 있으면 알리지 않는다 (고정 배치 창).
        std::function<app_message(float width, float height, float scale)> metrics {};
        // 닫힘 요청(캡션 close, Alt+F4)에서 낼 메시지다.
        // UI thread는 이 메시지만 내고, 창을 없애는 것은 앱이 목록에서 빼는 것이다.
        // 비어 있으면 닫힘 요청을 무시한다 (앱이 다른 경로로만 닫는 창).
        std::function<input_action()> close {};
        // 화면 자리로 만든다 (끌어 낸 탭을 놓은 자리에 새 창을 세울 때 — `drag_release::screen`).
        // 있으면 `x`·`y` 대신 쓴다. 만들 때 한 번만이다.
        std::optional<window_screen_anchor> screen_anchor {};
        // 주 창에 매이지 않는 최상위 창이다 — 작업 표시줄에 따로 서고, 따로 최소화되고, 주 창 위에 붙어 있지 않다.
        // 거짓(기본)이면 지금처럼 주 창이 소유하는 창이다 (주 창 위에 뜨고 주 창과 함께 숨는다).
        //  - 만들 때 정한다. 같은 id로 값을 바꿔 실어도 살아 있는 창은 그대로다 — 바꾸려면 id를 빼고 다시 싣는다.
        //  - 여전히 앱 상태다. 목록에서 빼면 사라지고, 주 창과 같은 입력 pump·renderer 정책·popup 앵커를 쓴다.
        //  - 주 창이 닫힐 때 이 창들을 어떻게 할지는 앱이 `ui_frame::close`로 정한다 (multi-window-design.md).
        bool independent { false };
        // 저장해 둔 배치로 만든다. 있으면 `x`·`y`·크기·`screen_anchor`보다 앞선다.
        //  - 값의 규약은 주 창의 `window_config::initial_placement`와 같다 — `placement`로 받은 그대로다
        //    (x·y는 작업 영역 좌표, 크기는 물리 픽셀). 잘못된 값·화면 밖 배치는 통째로 무시한다.
        //  - `fullscreen`은 보지 않는다. 전체 화면은 주 창의 것이다.
        std::optional<window_placement> initial_placement {};
        // 처음 표시한 자리와 이동·크기·최대화 변경을 알린다. 끌기 안에서는 끝에 한 번 알린다.
        //  - 앱은 받은 값을 저장했다가 다음 실행의 `initial_placement`로 되돌린다. 주 창의
        //    `window_delegate::make_window_placement_message`와 같은 값이다 (`fullscreen`은 늘 거짓).
        //  - macOS에서 제목 막대가 있는 창은 시스템의 전체 화면인 동안 알리지 않는다. 화면을 덮은 크기를 돌아갈 자리로
        //    저장하지 않게 하려는 것이다.
        //  - 비어 있으면 알리지 않는다.
        std::function<app_message(const window_placement&)> placement {};
        // 이 창 뒤의 배경 효과다. 주 창(`ui_frame::backdrop`)과 같은 규칙으로 서고, 기본값이면 지금까지의 창이다.
        //  - 효과가 선 창은 바탕과 캡션이 `backdrop_background`다. 비활성 창에서는 OS가 효과를 단색으로 깐다 (주 창과 같다).
        //  - 상태는 주 창처럼 알린다 (`backdrop_report::surface`가 이 창의 id다).
        //  - 같은 id에서 이 값만 바뀌면 창을 다시 만들지 않고 효과만 다시 건다.
        window_backdrop backdrop { window_backdrop::none };
        // 이 창의 작업 표시줄 단추에 바라는 진행률과 오버레이다 (`independent`인 창만 읽는다).
        //  - 소유된 창은 단추가 없어 읽지 않는다. 독립 창은 주 창(`ui_frame::taskbar`)과 따로 단추가 서므로 요청도 따로 건다.
        //  - 창이 사라지면 그 창의 기록과 아이콘도 함께 사라진다. 상태는 주 창처럼 알린다
        //    (`taskbar_report::surface`가 이 창의 id다).
        //  - 점프 목록(`taskbar_request::jump_list`)은 앱마다 하나라 이 창의 것은 읽지 않는다. 주 창의 것이 이 창 단추에도 보인다.
        taskbar_request taskbar {};
    };
}

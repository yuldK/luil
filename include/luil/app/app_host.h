#pragma once

#include "luil/app/webview.h"
#include "luil/app/file_dialog.h"
#include "luil/app/taskbar.h"
#include "luil/app/tray_icon.h"
#include "luil/app/global_hotkey.h"
#include "luil/messaging/channel.h"
#include "luil/messaging/latest_slot.h"
#include "luil/theme/appearance.h"
#include "luil/theme/ui_style.h"
#include "luil/ui/app_message.h"
#include "luil/ui/caption_element.h"
#include "luil/ui/ui_events.h"
#include "luil/ui/ui_inspect.h"
#include "luil/ui/ui_interaction.h"
#include "luil/ui/ui_platform.h"
#include "luil/ui/ui_tree.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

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

    // popup이 닫힐 만한 계기다.
    // UI thread가 계기를 감지해 `ui_popup::dismiss`에 그대로 넘긴다 —
    // 무엇에 닫히고 무엇에 남을지는 앱이 계기를 보고 정한다.
    enum class popup_dismiss_reason
    {
        // popup 밖을 눌렀다. 캡션·테두리를 잡은 것도 이것이다.
        pointer_press_outside,
        // 앵커가 있던 내용이 휠로 스크롤됐다 — 닻이 움직인다.
        wheel_scrolled,
        // Esc를 눌렀다.
        escape_key,
        // 창 하나가 움직였다. 남는 popup은 자기 앵커를 따라 함께 옮겨진다.
        surface_moved,
        // 창 하나의 크기가 바뀌었다.
        surface_resized,
        // 창 활성이 바뀌었다 (alt-tab, 다른 창 클릭).
        activation_changed,
        // 앵커 popup이 사라졌다. 자식도 자기 닫힘 상태를 정리한다.
        anchor_closed,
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

    // popup이 붙을 수 있는, 라이브러리가 관리하는 시스템 항목이다 (popup-system-anchor-design.md).
    enum class popup_system_item
    {
        // 알림 영역 아이콘이다 (`ui_frame::tray`, macOS는 메뉴 막대의 상태 항목).
        tray,
    };

    // 앵커 사각형의 어느 변 바깥에 popup을 놓는가다.
    enum class popup_edge
    {
        bottom,
        top,
        left,
        right,
    };

    // 놓는 변을 따라 어디에 맞추는가다. 위·아래 변에서는 가로(`start`가 왼쪽), 왼쪽·오른쪽 변에서는 세로(`start`가 위)다.
    enum class popup_alignment
    {
        // popup의 시작 끝을 앵커의 시작 끝에 맞춘다.
        start,
        center,
        // popup의 끝을 앵커의 끝에 맞춘다.
        end,
    };

    // 시스템 항목을 앵커로 삼는 배치다 (`ui_popup::system_anchor`).
    //  - 자리는 그 항목의 지금 화면 사각형과 그 항목이 선 화면의 작업 영역·배율로 UI thread가 셈한다. 앱은 화면을 모른다.
    //  - 포인터로 열었든 키보드로 열었든 같은 항목 사각형에 선다 (사건의 `point`를 쓰지 않는다).
    //  - 자리가 모자라면 먼저 반대 변을 보고(`flip`), 그 뒤 작업 영역 안으로 민다. 작업 영역보다 긴 popup은 그 높이로 줄고 흘린다.
    struct popup_system_anchor
    {
        popup_system_item item { popup_system_item::tray };
        popup_edge edge { popup_edge::bottom };
        popup_alignment alignment { popup_alignment::start };
        // 앵커 변과 popup 사이의 간격이다 (논리 픽셀).
        float gap { 0.0f };
        // 고른 변 쪽 자리가 popup보다 좁고 반대 변 쪽이 더 넓으면 반대 변에 놓는다. 거짓이면 변을 지키고 밀기만 한다.
        bool flip { true };

        [[nodiscard]] bool operator==(const popup_system_anchor&) const noexcept = default;
    };

    // popup이 실제로 선 내용 영역의 크기와 배율이다 (`ui_popup::metrics`, popup-metrics-design.md).
    //  - 크기는 보조 창의 `metrics`처럼 물리 픽셀이고 `scale`은 그 popup을 그리는 배율이다 (창 앵커 popup은 앵커 표면의 배율,
    //    시스템 항목 popup은 그 항목이 선 화면의 배율). 앱은 이 배율로 popup의 tree를 배치한다.
    //  - `width`·`height`는 보이는 영역이다. `content_width`·`content_height`는 앱이 실은 논리 크기에 배율을 곱한 원래 내용이다.
    //    보이는 영역이 화면(작업 영역)에 맞춰 줄었으면 내용이 더 크고, 그 차이만큼 popup이 흘려 보인다.
    struct popup_metrics
    {
        float width { 0.0f };
        float height { 0.0f };
        float content_width { 0.0f };
        float content_height { 0.0f };
        float scale { 1.0f };

        // 보이는 영역이 내용보다 작아 흘려 보이는가다.
        [[nodiscard]] bool clipped() const noexcept
        {
            return width < content_width || height < content_height;
        }

        [[nodiscard]] bool operator==(const popup_metrics&) const noexcept = default;
    };

    // 주 창 위에 띄우는 가벼운 popup 하나다 (메뉴·드롭다운·앱이 짓는 판). tooltip은 표면 tree가 그린다.
    // 열림·닫힘은 앱 상태다: frame에 실으면 창이 생기고 빼면 사라진다.
    // 자리는 앵커 표면 client 좌표의 논리 픽셀이며, 화면 좌표 변환과 모니터 경계
    // 다듬기는 UI thread가 한다 (앱은 모니터 배치를 모른다).
    // tree는 popup 창의 (0,0)에서 시작하는 분리 tree다
    // (popup-overlay-design.md).
    struct ui_popup
    {
        // 같은 frame의 popup을 구분하는 앱 정의 키다.
        std::u8string id {};
        // 이 popup이 붙는 창 또는 popup id다. 같은 frame의 부모는 순서와 무관하게 먼저 만든다.
        // 비어 있으면 주 창이다.
        // 자리·소유자·배율이 전부 이 표면을 따르므로, 보조 창 안에서 연
        // 메뉴는 그 창 기준 자리에 그 창 위로 뜬다
        // (popup-anchor-design.md).
        //  - 앵커 표면이 아직 없는 frame에서는 popup을 만들지 않는다.
        std::u8string anchor {};
        float x { 0.0f };
        float y { 0.0f };
        // 크기가 0 이하면 popup을 만들지 않는다.
        float width { 0.0f };
        float height { 0.0f };
        std::shared_ptr<const ui_tree> tree {};
        // 닫힘 계기에서 낼 메시지다. 어느 계기인지는 인자가 알려 준다.
        // UI thread는 계기를 감지해 이 메시지만 내고, popup을 빼는 것은 앱이다.
        // 없으면 계기를 감지해도 아무것도 내지 않는다 (popup이 계속 남는다).
        //  - **빈 액션은 "이 계기에는 닫지 않는다"는 뜻이다.** 검색 칸이 있는
        //    popup은 창 이동·활성 전환에 남기고 메뉴는 닫는 식으로 앱이 계기마다
        //    가른다.
        //  - 어느 popup도 닫자고 하지 않은 Esc는 삼켜지지 않고 앱의 키 라우팅으로
        //    간다 — 남기로 한 popup이 Esc를 자기 뜻대로 쓰는 길이다.
        std::function<input_action(popup_dismiss_reason)> dismiss {};
        // popup 둘레에 경계를 둔다.
        // popup은 다른 화면 위에 뜨는 판이라 경계가 있어야 아래 화면과 갈린다 — 그래서
        // 기본이 참이다. 경계를 일부러 지우는 popup(꼬리 달린 말풍선)만 끈다.
        //  - 직각 창이면 표면이 tree를 다 그린 뒤 1px `tooltip_border` 선을 긋는다 (처음부터의 모양).
        //  - 둥근 창이면 사각 선을 긋지 않는다 — OS 테두리와 겹치고 모서리에서 사각으로 튀어나온다. 대신 OS가 긋는
        //    테두리를 같은 색(`tooltip_border`)으로 맞춘다. 끄면 OS 테두리도 없앤다 (`DWMWA_COLOR_NONE`).
        //  - 그림자는 여기 없다. popup은 자기 창이라 그림자를 밖으로 드리울 자리가 없고, 직각 창은 창 클래스의
        //    drop shadow가, 둥근 창은 DWM이 같은 모양으로 맡는다 (popup-overlay-design.md).
        bool border { true };
        // 모서리다. 비어 있으면 앱 스타일(`ui_style::popup.corner`, 기본은 OS 기본)이다. 스타일은 이 popup tree의 것,
        // `ui_frame::style`, 내장 스타일의 차례로 읽는다.
        //  - 둥근 모서리를 못 쓰는 OS·환경에서는 무엇을 골라도 직각이다 (`ui_platform::rounded_popup_corners`).
        //  - 같은 id의 popup이 둥근 창과 직각 창 사이를 오가면 host는 창을 다시 만든다. 그림자가 창 클래스의 것이라
        //    만든 뒤 바꿀 수 없다.
        std::optional<popup_corner> corner {};
        // popup 뒤의 배경 효과다. 기본값이면 지금까지의 불투명한 popup이다.
        //  - 서면 popup의 바탕(`draw_frame`의 전체 칠)이 `backdrop_background`가 된다. tree가 바탕을 따로 칠하면 그
        //    칠이 효과를 덮는다 — 메뉴(`menu_element`)는 효과가 선 표면에서 몸통을 칠하지 않는다
        //    (`draw_context::backdrop`).
        //  - popup은 활성화되지 않는 표면이라 `acrylic`만 선다. `mica`·`mica_alt`는 서지 않는다.
        //  - 상태를 알리지 않는다 (`win32::backdrop_report`). 서지 않는 OS 사정은 주 창 보고와 같다.
        //  - 같은 id에서 이 값만 바뀌면 창을 다시 만들지 않고 효과만 다시 건다.
        window_backdrop backdrop { window_backdrop::none };
        // Win32에서 tree의 픽셀 알파로 창 모양과 입력 영역을 정한다.
        bool transparent { false };
        // 작업 영역에 맞춘 최종 자리다. x·y와 같은 앵커 기준 논리 픽셀이다.
        //  - `system_anchor`가 있으면 그 항목 사각형의 왼쪽 위 기준이다.
        std::function<app_message(const rect_f&)> placed {};
        // 창이 아니라 시스템 항목(알림 영역 아이콘)에 붙인다 (popup-system-anchor-design.md). 있으면 `anchor`·`x`·`y`를 쓰지 않는다.
        //  - 할 수 있는 플랫폼은 `ui_platform_capabilities::system_item_popups`가 말한다 (macOS). 못 하는 플랫폼은 이 popup과
        //    그것에 붙은 하위 popup을 만들지 않고 아무 메시지도 내지 않는다.
        //  - 항목이 아직 없으면(트레이가 꺼졌거나 서지 않았다) 만들지 않고 다음 frame에 다시 본다. 선 뒤에 항목이 사라지면
        //    판을 거두고 `dismiss`에 `anchor_closed`를 묻는다.
        //  - 주 창이 숨어 있어도 선다. 주 창이 아니라 항목을 따라 서고, 항목이 움직이면(다른 상태 항목이 늘거나 글이 바뀌어
        //    너비가 바뀌면) 닫힘 계기 없이 새 자리로 옮긴다.
        //  - 바깥 누름(다른 앱 포함)은 `pointer_press_outside`, Esc는 `escape_key`, 다른 창·앱으로의 전환은 `activation_changed`다.
        //    항목 자체를 누르는 것은 바깥 누름이 아니다 — 앱이 `tray_icon::activate`에서 열고 닫는다.
        //  - 같은 id에서 `item`이 바뀌거나 이 칸이 서거나 빠지면 판을 다시 만든다. 변·맞춤·간격만 바뀌면 옮기기만 한다.
        std::optional<popup_system_anchor> system_anchor {};
        // popup이 처음 선 때와 실제 크기·배율이 바뀐 때 게시할 메시지다 (popup-metrics-design.md).
        //  - 논리 자리와 크기가 같아도 배율이 다른 화면으로 옮기면(앵커 창이 옮겼다, 항목이 다른 화면으로 갔다) 알린다.
        //  - 값이 지난번 알린 것과 같은 frame에는 알리지 않는다. 판을 다시 만들면(앵커가 바뀌었다, 닫혔다 다시 열렸다) 처음처럼 알린다.
        //  - 비어 있으면 알리지 않는다 (지금까지의 popup). 비었다가 채우면 다음 배치에서 처음처럼 알린다.
        std::function<app_message(const popup_metrics&)> metrics {};
    };

    // 그 모서리 선택이 이 플랫폼에서 실제로 갖는 반지름이다 (논리 픽셀).
    // popup 안의 tree가 창과 같은 반지름으로 바탕·선택 행을 그릴 때 쓴다. 둥근 모서리를 못 쓰면 0이다.
    //  - `system`은 OS가 popup에 쓰는 모양이다 (Windows 11은 작게 둥근 4, 그 밖은 0).
    //  - 반지름은 OS가 창을 자르는 값이다 (Windows 11: 둥글게 8, 작게 4). 화면 배율은 OS가 곱한다.
    [[nodiscard]] float popup_corner_radius(popup_corner corner, const ui_platform& platform = current_ui_platform()) noexcept;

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
        //    크기 아래로는 줄이지 않는다), 밖으로 나가면 안으로 민다. 앱은 `metrics`로 실제 크기를 받는다.
        // client 크기다. 0 이하면 창을 만들지 않는다.
        float width { 0.0f };
        float height { 0.0f };
        // 사용자가 이보다 작게 줄일 수 없는 client 크기다.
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
        //  - 비어 있으면 알리지 않는다.
        std::function<app_message(const window_placement&)> placement {};
        // 이 창 뒤의 배경 효과다. 주 창(`ui_frame::backdrop`)과 같은 규칙으로 서고, 기본값이면 지금까지의 창이다.
        //  - 효과가 선 창은 바탕과 캡션이 `backdrop_background`다. 비활성 창에서는 OS가 효과를 단색으로 깐다 (주 창과 같다).
        //  - 상태는 주 창처럼 알린다 (`win32::backdrop_report::surface`가 이 창의 id다).
        //  - 같은 id에서 이 값만 바뀌면 창을 다시 만들지 않고 효과만 다시 건다.
        window_backdrop backdrop { window_backdrop::none };
        // 이 창의 작업 표시줄 단추에 바라는 진행률과 오버레이다 (`independent`인 창만 읽는다).
        //  - 소유된 창은 단추가 없어 읽지 않는다. 독립 창은 주 창(`ui_frame::taskbar`)과 따로 단추가 서므로 요청도 따로 건다.
        //  - 창이 사라지면 그 창의 기록과 아이콘도 함께 사라진다. 상태는 주 창처럼 알린다
        //    (`win32::taskbar_report::surface`가 이 창의 id다).
        //  - 점프 목록(`taskbar_request::jump_list`)은 앱마다 하나라 이 창의 것은 읽지 않는다. 주 창의 것이 이 창 단추에도 보인다.
        taskbar_request taskbar {};
    };

    // 화면의 사각형이다 (가상 화면 물리 픽셀). 왼쪽·위에 놓인 모니터에서는 음수다.
    //  - `right`·`bottom`은 포함하지 않는 끝이다 (Win32 `RECT`와 같다).
    struct screen_rect
    {
        int left { 0 };
        int top { 0 };
        int right { 0 };
        int bottom { 0 };

        [[nodiscard]] int width() const noexcept
        {
            return right - left;
        }
        [[nodiscard]] int height() const noexcept
        {
            return bottom - top;
        }
        // 너비나 높이가 0 이하면 빈 사각형이다.
        [[nodiscard]] bool empty() const noexcept
        {
            return width() <= 0 || height() <= 0;
        }

        [[nodiscard]] bool operator==(const screen_rect&) const noexcept = default;
    };

    // 모니터 하나다 (`ui_frame::displays`, docked-surface-design.md).
    struct display_info
    {
        // 모니터를 가리키는 안정된 이름이다 (Win32는 `\\.\DISPLAY1` 같은 장치 이름). 같은 연결이면 실행 중에 바뀌지 않는다.
        std::u8string id {};
        // 모니터 전체와 작업 영역(작업 표시줄·앱 바를 뺀 곳)이다.
        screen_rect bounds {};
        screen_rect work_area {};
        // 논리 픽셀당 물리 픽셀 수다 (150%면 1.5).
        float scale { 1.0f };
        bool primary { false };

        [[nodiscard]] bool operator==(const display_info&) const noexcept = default;
    };

    // 화면 가장자리다.
    enum class screen_edge
    {
        left,
        top,
        right,
        bottom,
    };

    // 가장자리를 따라 어느 끝에 맞추는가다.
    //  - 가로 가장자리(위·아래)에서 `start`는 왼쪽, 세로 가장자리(왼쪽·오른쪽)에서는 위쪽이다.
    enum class edge_alignment
    {
        start,
        center,
        end,
    };

    // 모니터의 가장자리에 붙는 자리다 (`ui_docked_surface::placement`).
    // 앱은 모니터 배치도 배율도 모른 채 "이 모니터의 아래 가장자리, 오른쪽 끝에서 12만큼, 두께 40"처럼만 말한다. 물리 사각형으로
    // 바꾸는 것은 UI thread이고, 모니터·작업 영역·배율이 바뀌면 같은 값으로 다시 푼다.
    //  - 길이·거리는 **그 모니터 배율의 논리 픽셀**이다.
    struct docked_edge_placement
    {
        // 모니터 id다 (`display_info::id`). 비어 있으면 주 모니터다.
        //  - 그 모니터가 없으면(빠졌다) 표면을 숨긴다. 앱은 `ui_frame::displays`로 그 사실을 받고 다른 모니터를 고른다.
        std::u8string monitor {};
        screen_edge edge { screen_edge::bottom };
        // 참이면 작업 영역의 가장자리(작업 표시줄 안쪽), 거짓이면 모니터 전체의 가장자리(작업 표시줄 위에 겹친다)다.
        bool work_area { true };
        edge_alignment alignment { edge_alignment::start };
        // 맞춘 끝에서 가장자리를 따라 띄우는 거리다. `center`면 가운데에서 `start` 쪽의 반대로 민다.
        float offset { 0.0f };
        // 가장자리에서 안쪽으로 띄우는 거리다.
        float inset { 0.0f };
        // 가장자리를 따라 잰 길이다. 0 이하면 가장자리 전체다. 가장자리보다 길면 가장자리 길이로 줄인다.
        float length { 0.0f };
        // 가장자리에서 안쪽으로 잰 두께다. 0 이하면 표면을 숨긴다.
        float thickness { 0.0f };

        [[nodiscard]] bool operator==(const docked_edge_placement&) const noexcept = default;
    };

    // 일반 창과 따로 화면에 붙는 작은 판 하나다 (작업 표시줄 곁의 위젯, 화면 가장자리 패널, 알림 띠 — docked-surface-design.md).
    // popup·보조 창처럼 앱 상태다: frame에 실으면 서고 빼면 사라진다.
    //  - 캡션·테두리·작업 표시줄 단추가 없고, 언제나 위에 뜨며, 눌러도 활성화되지 않는다.
    //  - 자리와 크기는 앱의 것이다. 매 frame 실은 값이 이기고 바뀐 frame에서 바로 옮긴다. 사용자가 끌어 옮기거나 크기를
    //    바꾸지 않고, 최소 크기도 없다 (몇 픽셀 두께의 띠도 된다).
    //  - 키보드를 받으려면 앱이 잠깐 활성화를 청한다: `ui_frame::focus`에 이 id와 `activate`를 싣는다. 사용자가 다른 곳을
    //    누르면 다시 비활성이 된다.
    //  - popup의 앵커(`ui_popup::anchor`)가 될 수 있다. 비활성인 동안에는 다른 앱을 눌러도 활성 전환이 없어
    //    `activation_changed`가 오지 않는다 — 메뉴를 여는 앱은 그때 잠깐 활성화를 함께 청한다.
    //  - Android는 지원하지 않는다 (받고 무시한다).
    struct ui_docked_surface
    {
        // 표면 id다. popup·보조 창 id와 같은 이름 공간을 쓴다.
        std::u8string id {};
        // 물리 화면 사각형(`screen_rect`)이거나 모니터 가장자리의 자리다. 풀리지 않으면(빈 사각형·두께 0·없는 모니터) 표면을
        // 숨긴다. 표면과 tree는 남아 자리가 다시 풀리면 그대로 보인다.
        //  - 물리 사각형이면 배율은 그 사각형이 놓인 모니터의 것이다 (`metrics`의 `scale`).
        std::variant<screen_rect, docked_edge_placement> placement {};
        // 보조 기술과 작업 관리자가 읽는 창 이름이다. 그려지지 않는다.
        std::u8string title {};
        std::shared_ptr<const ui_tree> tree {};
        // 크기·배율이 정해지거나 바뀔 때 게시할 메시지다 (생성 직후·자리 변경·모니터 이동·배율 변경).
        // 크기는 보조 창의 `metrics`처럼 client 물리 픽셀이고 `scale`은 그 모니터의 배율이다. 앱은 이것으로 tree를 다시
        // 배치한다. 비어 있으면 알리지 않는다.
        std::function<app_message(float width, float height, float scale)> metrics {};
    };

    // 앱이 바라는 화면 방향이다 (device-request-design.md).
    enum class screen_orientation
    {
        // 시스템을 따른다 — 사용자의 자동 회전 설정과 앱 매니페스트가 정한다.
        system,
        // 세로다. 사용자가 자동 회전을 켰으면 거꾸로 든 세로로도 돈다.
        portrait,
        // 가로다. 사용자가 자동 회전을 켰으면 반대쪽 가로로도 돈다.
        landscape,
        // 이 요청이 처음 실린 순간의 방향에 고정한다. 기기를 돌려도 그대로다.
        //  - 고정한 방향은 요청이 이어지는 동안 그대로다. 다른 값을 실었다가 다시 실으면 그때의
        //    방향을 새로 읽는다.
        current,
    };

    // 시스템 막대(상태 표시줄·내비게이션 막대)의 표시다 (device-request-design.md).
    enum class system_bars_mode
    {
        // 보인다. 안전 영역이 막대를 비킨다.
        visible,
        // 숨긴다 (몰입 모드). 화면 가장자리에서 쓸면 막대가 내용 위에 잠시 나타났다가 다시 숨는다.
        //  - 숨기면 안전 영역이 막대만큼 넓어지고 창 metrics 메시지가 다시 간다. 잠시 나타난 막대는
        //    안전 영역을 바꾸지 않는다 — 쓸 때마다 내용이 튀지 않게.
        immersive,
    };

    // 앱이 기기의 화면·키에 바라는 것이다 (device-request-design.md).
    // 모든 값의 기본은 "플랫폼에 맡긴다"라서, 이 값을 건드리지 않는 앱은 동작이 같다.
    //  - 하지 못하는 플랫폼은 받고 무시한다. 무엇을 하는지는 `ui_platform::capabilities`가 말한다.
    //  - 앱 상태다. 매 frame 지금 바라는 값을 싣고, UI thread가 바뀐 것만 플랫폼에 옮긴다. 마지막
    //    frame의 값이 이긴다. 다른 thread가 바꾸려면 앱 메시지(`app_host::post_app_message`)로 상태를
    //    바꾼다.
    struct device_request
    {
        screen_orientation orientation { screen_orientation::system };
        system_bars_mode system_bars { system_bars_mode::visible };
        // 디스플레이 컷아웃(카메라 구멍)이 덮는 가장자리까지 그린다. 거짓이면 그 자리를 비킨다.
        //  - 막대와 따로 정한다. 몰입 모드에서도 거짓이면 컷아웃 자리는 비어 있고, 가로 화면에서는 막대가
        //    보여도 참이면 옆의 컷아웃 밑까지 그린다.
        bool draw_under_cutout { false };
        // 볼륨 올림·내림 키를 앱이 받는다 (`key_code::volume_up`·`volume_down`). 거짓이면 시스템이 소리 크기를
        // 바꾼다.
        //  - 뒤로 가기(`ui_frame::back`)처럼 받을 화면(쪽을 넘기는 콘텐츠)에 있는 동안만 싣는다.
        //  - 누르고 있으면 자동 반복(`key_pressed_event::repeat`)으로 이어 온다. luil에는 키 뗌 이벤트가 없어
        //    뗌은 앱에 가지 않고 시스템에도 가지 않는다.
        //  - 음소거·미디어·카메라·전원 키는 늘 시스템의 것이다. 앱이 보이지 않게 되면 저절로 시스템에 돌아간다.
        bool volume_keys { false };

        [[nodiscard]] bool operator==(const device_request&) const noexcept = default;
    };

    // 앱이 쓰기 전에 사용자에게 물어야 하는 권한이다 (device-request-design.md).
    enum class app_permission
    {
        // 같은 네트워크(LAN)의 기기에 연결한다 — 집 안 NAS의 SMB나 http. Android 17부터 targetSdk 37 이상인
        // 앱은 이것 없이 로컬 주소로 가는 연결이 막힌다 (`ACCESS_LOCAL_NETWORK`). iOS는 앱이 묻지 않는다 — 처음 로컬
        // 주소에 붙을 때 시스템이 Info.plist의 `NSLocalNetworkUsageDescription`으로 묻고, 앱은 늘 `not_required`를 받는다.
        local_network,
        // OS 알림을 올린다 (os-notification-design.md). Android 13부터 targetSdk 33 이상인 앱은 이것 없이 알림이
        // 보이지 않는다 (`POST_NOTIFICATIONS`). macOS는 처음 한 번 묻는다 (UserNotifications의 허락).
        // Windows는 늘 묻지 않는다. 끈 설정은 `notification_status`가 말한다.
        notifications,
    };

    // 권한의 지금 상태다.
    enum class permission_state
    {
        // 이 플랫폼·이 앱에서는 묻지 않아도 된다 (Windows, Android 16 이하, targetSdk 36 이하, iOS의 로컬 네트워크).
        not_required,
        granted,
        // 아직 받지 못했다 (묻지 않았거나 거절됐다).
        denied,
    };

    // 나중에 서는 초점·창 활성화 요청이다 (deferred-focus-design.md).
    // "보조 창을 띄우고 그 안의 입력 칸에 초점", "목록을 그 행까지 흘린 뒤 그 행에 초점"처럼 요청하는 frame에
    // 아직 없는 대상을 UI thread가 들고 있다가, 대상이 서는 순간 한 번 이행한다.
    struct focus_request
    {
        // 요청 번호다. 0이면 요청이 없다.
        //  - **번호가 바뀔 때만 새 요청이다** (`window_placement_revision`과 같은 규칙). 같은 요청을 frame마다
        //    실어도 한 번만 이행한다.
        std::uint64_t id { 0 };
        // 표면 id다. 비어 있으면 주 창, 아니면 `ui_window::id`나 `ui_popup::id`다.
        std::u8string surface {};
        // 초점을 옮길 element다. 비어 있으면 초점은 그대로 두고 표면만 활성화한다.
        ui_element_id target {};
        // 그 표면의 창을 앞으로 세우고 활성화한다. 최소화돼 있으면 되살린다.
        //  - popup은 활성화를 받지 않는 표면이라 무시한다.
        //  - 앱이 앞 창이 아니면 OS가 막고 작업 표시줄 단추만 깜빡인다. 그래도 초점은 세운다.
        //  - Android는 지원하지 않는다 (Activity를 앞으로 세우는 것은 앱의 Java 쪽 일이다).
        bool activate { false };
        // 대상이 이 시간 안에 서지 않으면 버린다.
        std::chrono::milliseconds timeout { 2000 };
    };

    // 초점 요청 하나의 결과다. 요청마다 한 번 알린다.
    enum class focus_request_outcome
    {
        // 대상이 서서 초점 요청(과 활성화)을 보냈다.
        fulfilled,
        // 기한 안에 대상이 서지 않아 버렸다.
        expired,
        // 이행 전에 새 번호의 요청이 와서 버렸다.
        superseded,
    };

    // logic thread가 게시하고 UI thread가 읽는 한 frame의 상태다.
    // 프레임워크가 아는 값만 담으며, tree 밖의 앱 데이터는 여기에 싣지 않는다.
    //  - 필요하면 앱이 driver 구현에서 따로 공유한다.
    //  - 시간에 따라 변하는 내용(경과 시간 표시 등)의 다시 그리기는 frame이 아니라 그 element가
    //    `ui_element::next_update`로 예고한다.
    struct ui_frame
    {
        std::shared_ptr<const ui_tree> tree {};
        // 창 경계를 넘을 수 있는 popup들이다.
        // 뒤에 있는 것이 위에 온다.
        std::vector<ui_popup> popups {};
        // 주 창 곁의 보조 top-level 창들이다.
        std::vector<ui_window> windows {};
        // 일반 창과 따로 화면에 붙는 도킹 표면들이다 (docked-surface-design.md).
        std::vector<ui_docked_surface> docked_surfaces {};
        // 모니터 목록을 알릴 메시지다. 처음 실린 frame에서 한 번, 그 뒤로는 모니터 연결·해상도·작업 영역·배율이 바뀔 때마다
        // 새 목록으로 온다. 비어 있으면 알리지 않는다.
        //  - 도킹 표면의 자리(`docked_edge_placement::monitor`)를 고르거나 물리 사각형을 계산할 때 쓴다.
        //  - Android는 부르지 않는다.
        std::function<app_message(const std::vector<display_info>& displays)> displays {};
        // 표면들에 얹힌 웹뷰들이다.
        // popup·보조 창처럼 실으면 서고 빼면 사라진다. **자리는 여기 없다** —
        // tree의 자리표(`webview_element`)가 정한다 (webview.h에 이유가 있다).
        //  - 웹뷰를 세울 수 있는 실행 파일인지는 `ui_platform_capabilities::webviews`가 말한다. 거짓인 곳에 실은 웹뷰는
        //    서지 않고 `on_event`로 `creation_failed`를 받는다.
        std::vector<ui_webview> webviews {};
        // 외양·글꼴의 유효 선호다.
        // 실제 팔레트는 UI thread가 OS 상태(고대비·밝은 모드)와 함께 해석한다.
        appearance_settings appearance {};
        font_settings fonts {};
        // 앱의 스타일이다 (두 테마의 중립 색·accent tone·치수).
        // 비어 있으면 내장 스타일(assets/style.json)이다. 앱이 한 번 세워 두고 매 frame
        // 같은 포인터를 실으면 되고, 바꾸면 다음 frame부터 새 값이다.
        //  - 선호(`appearance`)가 아니라 여기 있는 이유: 사용자 설정이 아니라 **앱의
        //    것**이라 계층이 다르다 (ui_style.h).
        //  - tree에 스타일을 싣지 않는 앱의 길이다. tree가 스타일을 들면(`ui_tree::style`) 그 표면은 그 값으로 그리고,
        //    주 tree의 것이 이 칸과 다르면 host가 게시하는 frame의 이 칸에 tree의 것을 싣는다.
        std::shared_ptr<const ui_style> style {};
        // 주 창의 배경 효과다. 테마처럼 frame마다 실으며, 바뀐 frame에서 UI thread가 다시 건다.
        // 보조 창과 popup은 각자 고른다 (`ui_window::backdrop`·`ui_popup::backdrop`).
        window_backdrop backdrop { window_backdrop::none };
        // 창 배치 적용 요청이다.
        // revision이 바뀐 경우에만 UI thread가 적용한다.
        std::uint64_t window_placement_revision { 0 };
        std::optional<window_placement> window_placement_request {};
        // 뒤로 가기(Android의 뒤로 가기 단추·몸짓)에서 낼 동작이다.
        // 앱이 안쪽 화면(목록에서 들어간 페이지 등)에 있을 때 싣고, 맨 앞 화면이면 비운다.
        //  - 비어 있으면 플랫폼의 기본 동작이다 (Android는 Activity를 끝낸다).
        //  - popup이 떠 있으면 popup을 닫는 것이 먼저다. 그때는 이것을 부르지 않는다.
        //  - 데스크톱 창(Win32)은 지금 이것을 부르지 않는다. 앱 바의 뒤로 단추가 같은 일을 한다.
        std::function<input_action()> back {};
        // 화면 방향·시스템 막대 등 기기에 바라는 것이다. 기본값이면 플랫폼에 맡긴다.
        device_request device {};
        std::optional<file_dialog_request> file_dialog {};
        // 주 창의 닫힘 요청(캡션 close, Alt+F4, 작업 표시줄 닫기, `ui_command::window_close`)에서 낼 동작이다.
        //  - 비어 있으면 지금처럼 앱을 끝낸다 (다른 창도 함께 사라진다).
        //  - 있으면 이 동작만 내고 아무것도 닫지 않는다. 나머지 창을 어떻게 할지는 앱이 정한다: 독립 창
        //    (`ui_window::independent`)을 남기려면 `main_hidden`으로 주 창을 숨기고, 끝내려면
        //    `ui_command::application_exit`를 낸다.
        //  - 보조 창의 `close`처럼 게시된 frame당 한 번만 낸다. 같은 frame에 거듭 와도 앱이 넘치지 않는다.
        //  - 세션 종료(로그오프·재시작)는 이것을 거치지 않고 끝낸다 — 저장은 종료 메시지가 한다.
        //  - logic이나 input thread가 멈췄으면(`app_host::faulted`) 이것을 부르지 않고 끝낸다. 낸 동작을 받을 logic이 없다.
        //  - logic thread가 비동기 작업을 기다렸다가 끝낼 때는 `app_host::post_ui_command`로 `application_exit`(훅을 거치지
        //    않는다)나 `window_close`(훅을 다시 거친다)를 낸다.
        std::function<input_action()> close {};
        // 주 창을 숨긴다 (작업 표시줄에서도 빠진다). 독립 창만 남기고 앱을 계속 돌리는 동안이다.
        //  - 주 창이 소유한 보조 창과 주 창에 앵커한 popup은 함께 숨지 않는다 — 앱이 같은 frame에서 뺀다.
        //  - 숨긴 동안에도 앱은 살아 있다. 마지막 창을 닫을 때 `ui_command::application_exit`를 내는 것은 앱의 몫이다.
        bool main_hidden { false };
        // 나중에 서는 초점·활성화 요청이다 (`focus_request`). 비어 있으면 요청이 없다.
        std::optional<focus_request> focus {};
        // 초점 요청의 결과를 알릴 메시지다. 비어 있으면 알리지 않는다.
        std::function<app_message(std::uint64_t id, focus_request_outcome outcome)> focus_report {};
        // 주 창의 작업 표시줄 단추에 바라는 진행률과 오버레이다 (taskbar-design.md). 기본값이면 셸을 만지지 않는다.
        //  - 주 창이 숨은 동안(`main_hidden`)은 단추가 없어 요청을 쥐기만 한다. 보이면 단추가 새로 서고 그때 한 번에 낸다.
        //  - Win32와 macOS(Dock 타일)가 한다. 하지 못하는 플랫폼(Android·iOS)은 받고 무시한다. 독립 창은 `ui_window::taskbar`다.
        //  - 점프 목록(`taskbar_request::jump_list`)은 이 칸의 것만 읽는다 (docs/jump-list-design.md).
        taskbar_request taskbar {};
        // 실행 중인 화면에 요소의 윤곽과 정보를 얹는 검사기다 (inspector-design.md). 기본값이면 아무것도 그리지 않는다.
        //  - 앱은 상태 하나로 켠다 (`inspector.enabled = state_.inspecting;`). 켜는 단축키는 앱이 정한다.
        //  - 그리기만 한다. 켠다고 다시 그릴 계기가 늘지 않고 접근성 tree, 입력, 초점에 닿지 않는다.
        inspector_config inspector {};
        // 알림 영역(트레이) 아이콘이다 (tray-icon-design.md). 비면 아이콘이 없다 (기본).
        //  - 주 창이 숨은 동안(`main_hidden`)에도 선다. 주 창을 숨기고 트레이에서 되살리는 앱이 쓴다.
        //  - Win32와 macOS(메뉴 막대 상태 항목)가 한다. 하지 못하는 플랫폼(Android·iOS)은 받고 무시한다
        //    (`ui_platform::capabilities::tray`).
        std::optional<tray_icon> tray {};
        // 앱이 뒤에 있어도 받는 전역 단축키 목록이다 (global-hotkey-design.md). 비면 건 것이 없다 (기본).
        //  - 주 창이 숨거나 최소화돼도 받는다. 눌림은 항목의 `pressed`로 온다.
        //  - 건 결과는 `hotkey_report`가 항목마다 알린다 (Win32·macOS). 하지 못하는 플랫폼(Android·iOS)은 받고 무시한다
        //    (`ui_platform::capabilities::global_hotkeys`).
        std::vector<global_hotkey> hotkeys {};
        // Windows Direct3D 주 창에서 대기 중인 옛 그림보다 새 그림을 우선한다.
        // 연속 영상처럼 뒤 프레임이 앞 프레임을 대체할 수 있을 때만 켠다.
        // 연속 프레임에서만 켠다. GPU나 표시 큐가 바쁘면 그 장을 건너뛸 수 있다. 마지막 정지 장에서는 끈다.
        bool prefer_latest_presentation { false };
        // 주 창에 바라는 전체 화면 상태다. 빈 값이면 명령과 배치 요청이 정한다.
        // 보인 뒤 게시 wake에서 대조하며 같은 frame의 배치 요청보다 우선한다.
        //  - **앱이 정한 값만 싣는다.** 배치 보고의 `fullscreen`을 여기에 되비추지 않는다. 대조는 게시마다 하고
        //    전환마다 보고가 나가므로, 보고를 되비추면 늦게 도착한 보고와 새 frame이 서로를 뒤집어 전체 화면이
        //    끝없이 들락거린다.
        //  - 이 값을 싣는 앱은 `ui_command::window_toggle_fullscreen`을 쓰지 않고 자기 상태를 뒤집는다. 명령이 뒤집은
        //    상태는 다음 게시 wake가 이 값으로 되돌린다.
        //  - 최소화된 동안에는 전환을 미루고 창이 되살아난 뒤에 대조한다.
        //  - 하지 못하는 플랫폼(Android·iOS)은 받고 무시한다 (`ui_platform::capabilities::fullscreen`).
        std::optional<bool> fullscreen {};
        // 주 창이 다른 앱의 창 위에 늘 뜨는가다 (Windows의 topmost). 빈 값이면 시작 설정을 그대로 둔다.
        //  - 바뀐 frame에서 옮긴다. 앱 상태 하나로 싣는다 (`topmost = state_.pinned;`).
        //  - macOS는 `NSFloatingWindowLevel`이다. 시작 값은 `macos::application_config::topmost`다.
        //  - Windows는 `HWND_TOPMOST`다. 시작 설정은 따로 없어 주 창은 맨 위가 아닌 채로 선다. 소유된 창은 함께 옮겨지고
        //    독립 창(`ui_window::independent`)은 따라가지 않는다.
        //  - Android·iOS는 받고 무시한다 (`ui_platform::capabilities::topmost`).
        std::optional<bool> topmost {};
    };

    // 플랫폼이 쥐여 준 배경 작업 시간 하나다 (iOS `beginBackgroundTaskWithName:expirationHandler:`). 쥐고 있는 동안은 앱이 뒤로
    // 가도 OS가 프로세스를 멈추지 않는다. 놓으면(`release`·소멸·다른 값의 대입) 그 시간을 OS에 돌려준다.
    //  - `app_host::hold_background_work`로 얻는다. 시간을 주는 플랫폼은 지금 iOS뿐이다. 나머지(Android·macOS·Windows)는
    //    빈 값을 돌려주고 놓기도 아무 일이 없다 — 앱은 플랫폼을 가리지 않고 같은 코드를 쓴다.
    //  - 옮기기만 된다. 아무 thread에서 놓아도 된다. 한 값을 여러 thread가 함께 만지지는 않는다.
    //  - 시간에는 OS가 정한 끝이 있다 (iOS는 흔히 30초 안팎). 그 끝에 OS가 만료를 알리면 host가 곧바로 시간을 돌려주고
    //    (iOS는 만료 처리기 안에서 돌려주지 않으면 앱을 죽인다) `expired`가 참이 된다. 그 직후 앱은 멈춘다 — 저장은 늘 끝까지
    //    쓰고 바꿔 다는 식(임시 파일 + 이름 바꾸기)으로 해서 반쯤 쓴 파일이 남지 않게 한다.
    class background_work
    {
    public:
        // 플랫폼이 구현하는 짝이다. 앱은 쓰지 않는다.
        class grant
        {
        public:
            grant() = default;
            grant(const grant&) = delete;
            grant& operator=(const grant&) = delete;
            virtual ~grant() = default;
            // 시간을 OS에 돌려준다. 여러 번 불려도, 만료와 엇갈려도 한 번만 돌려준다. 아무 thread에서 불린다.
            virtual void release() noexcept = 0;
            // OS가 시간이 다 됐다고 알려 와 이미 돌려주었는가다. 아무 thread에서 불린다.
            [[nodiscard]] virtual bool expired() const noexcept = 0;
        };

        background_work() noexcept = default;
        explicit background_work(std::unique_ptr<grant> granted) noexcept;
        background_work(const background_work&) = delete;
        background_work& operator=(const background_work&) = delete;
        background_work(background_work&& other) noexcept = default;
        // 쥐고 있던 시간을 먼저 놓고 `other`의 것을 받는다.
        background_work& operator=(background_work&& other) noexcept;
        ~background_work();

        // 시간을 돌려준다. 빈 값이나 이미 놓은 값이면 아무 일도 없다.
        void release() noexcept;
        // 시간을 쥐고 있는가다. 플랫폼이 시간을 주지 않는다(빈 값), OS가 거절했다, 놓았다, 만료됐다면 거짓이다.
        [[nodiscard]] bool held() const noexcept;
        // OS가 만료를 알려 host가 이 시간을 거두어 갔는가다. 오래 걸리는 저장이 이것을 보고 남은 일을 멈춘다.
        [[nodiscard]] bool expired() const noexcept;

    private:
        std::unique_ptr<grant> grant_ {};
    };

    // 앱이 logic thread에 꽂는 구동기다.
    // `start`·`handle`·`make_frame`·`tick`처럼 상태를 다루는 메서드는 app_host의 logic thread에서 불린다.
    //  - `cancel`·`make_close_message`·`shutdown_completed`·`stop_workers`는 `shutdown()`을 부른 thread(플랫폼 host의 UI thread)에서
    //    logic thread가 도는 동안 불리므로 thread-safe해야 한다.
    //
    // 예외는 오류 전달 수단이 아니다. 콜백이 던지면 logic thread가 그 예외를
    // 삼키고 `app_host::faulted()`에 기록한 뒤 멈춘다 — frame 게시와 메시지
    // 처리가 함께 멎으므로, 오류는 값(메시지·frame 상태)으로 나른다.
    //  - 멈춘 뒤에는 플랫폼 host가 `app_delegate::on_runtime_failure`로 앱에 알린다. 그 훅은 UI thread에서 불리고 driver는
    //    이미 멈춰 있다.
    class logic_driver
    {
    public:
        logic_driver() = default;
        logic_driver(const logic_driver&) = delete;
        logic_driver(logic_driver&&) = delete;
        logic_driver& operator=(const logic_driver&) = delete;
        logic_driver& operator=(logic_driver&&) = delete;
        virtual ~logic_driver() = default;

        // logic thread 시작 직후 한 번이다.
        // 초기 상태 로드를 여기서 제출한다.
        virtual void start()
        {
        }

        // app inbox 메시지 1건을 처리한다.
        virtual void handle(app_message message) = 0;

        // 처리 후 게시할 frame이다.
        // tree를 포함해 불변 값으로 만든다.
        [[nodiscard]] virtual std::shared_ptr<const ui_frame> make_frame() = 0;

        // 종료가 시작됐다는 알림이다.
        // shutdown()이 종료 신호를 게시하기 직전에 UI thread에서 부른다.
        // 오래 걸리는 handle·tick·make_frame이 이를 보고 일찍 돌아와야
        // 종료 예산 안에 logic thread가 빠져나온다. 짧은 콜백만 쓰면 비워 둔다.
        virtual void cancel() noexcept
        {
        }

        // 종료 신호 메시지다.
        // shutdown()이 app inbox에 넣고, 앱 logic은 이를 처리하며 종료 저장을 제출한다.
        [[nodiscard]] virtual app_message make_close_message() = 0;

        // 종료 신호를 처리해 종료 저장까지 내보냈는지다 (UI thread가 조회).
        [[nodiscard]] virtual bool shutdown_completed() const = 0;

        // 종료 순서 중 worker pool을 멈출 시점이다.
        // worker가 없으면 비워 둔다.
        //  - logic thread가 아니라 `shutdown()`을 부른 thread에서, logic thread를 합류하기 전에 불린다. 그동안 `handle`·`tick`·
        //    `make_frame`이 함께 돌 수 있다. 둘이 같이 쓰는 객체는 동기화하고, logic thread에 묶인 객체는 여기서 없애지 않는다.
        //  - 돌아온 뒤에도 logic은 inbox에 남은 메시지를 처리한다. 멈춘 worker에 그때 내는 일은 거절하거나 버려야 한다.
        virtual void stop_workers()
        {
        }

        // 시간이 흘러야 바뀌는 logic 상태(토스트 만료·진행률·시간 제한)의 예고다.
        // frame 게시 뒤마다 물어, 답한 시각이 되면 메시지가 없어도 `tick`이
        // 불리고 frame이 다시 게시된다. 답이 없으면 시간 경로는 완전히 잠잔다.
        //  - `ui_element::next_update`와 같은 규칙이되, 그쪽은 그림만 다시
        //    그리고 이쪽은 logic 상태가 실제로 바뀐다.
        // 앱이 스레드를 만들지 않고도 "3초 뒤 지운다"를 표현하는 경로다.
        [[nodiscard]] virtual std::optional<std::chrono::steady_clock::time_point> next_tick()
        {
            return std::nullopt;
        }

        // `next_tick`이 예고한 시각이 지나면 logic thread에서 불린다.
        // 만료 처리를 하고 나면 새 frame이 게시된다.
        virtual void tick(std::chrono::steady_clock::time_point now)
        {
            static_cast<void>(now);
        }
    };

    // 스레드 3종(UI는 호출자)·채널·slot의 조립체다.
    // UI thread(창)는 이 객체를 통해서만 나머지 스레드와 통신한다.
    //
    // wake 신호가 비어 있으면 게시를 생략한다.
    // 창 없는 조립 test가 이 경로를 쓴다.
    class app_host
    {
    public:
        // 같은 명령이어도 앱이 작업을 마치고 낸 닫기는 사용자 입력의 중복 방지를 비켜 간다.
        // 출처는 명령마다 함께 나른다 — 별도 표식은 다음 사용자 닫기에 남거나 여러 요청을 하나로 뭉친다.
        struct ui_command_request
        {
            luil::ui_command command {};
            bool from_app { false };

            [[nodiscard]] bool operator==(const ui_command_request&) const noexcept = default;
        };

        // UI thread를 깨우는 신호들이다.
        // platform 창이 자기 메시지 루프에 맞는 구현을 꽂는다
        // (Win32 창은 PostMessage — 공개 API는 그 타입을 드러내지 않는다).
        // logic·input thread에서 불리므로 구현은 thread-safe해야 하고,
        // 신호만 나른다 — 내용(명령·요청)은 내부 큐가 나른다.
        struct wake_signals
        {
            // frame·상호작용 상태가 게시됐다 (다시 그릴 때다).
            // 전달에 성공했는지를 돌려준다 (창 메시지 큐 포화 같은 실패).
            // 실패를 알리면 slot이 다음 게시에서 다시 신호한다 — 한 번의
            // 실패가 영구적인 미갱신으로 굳지 않는 길이다.
            std::function<bool()> snapshot {};
            // input thread가 요청한 창 명령(`ui_command`)이 큐에 들어갔다.
            // 내용은 `take_ui_commands()`가 나른다 — 신호가 유실돼도 명령은
            // 큐에 남아 다음 신호에서 실행된다.
            std::function<void()> ui_command {};
            // 앱 UI 명령이 큐에 들어갔다.
            std::function<void()> app_ui_command {};
            // 클립보드 요청이 큐에 들어갔다.
            std::function<void()> clipboard {};
            // 표를 단 키(`key_pressed_event::report_ticket`)를 input thread가 처리했다 — 받았는가와 함께다.
            // 내용이 표와 참거짓 하나라 큐 없이 신호가 나른다. 유실되면 그 키의 답은 오지 않는다 (플랫폼이 견딘다).
            std::function<void(std::uint64_t ticket, bool handled)> key_report {};
            // 화면 남기기·녹화 요청이 큐에 들어갔다.
            std::function<void()> capture {};
        };

        struct config
        {
            wake_signals wake {};
            // input thread의 controller 설정이다.
            //  - 플랫폼의 창 runner는 `double_click_time`·`touch`와, 플랫폼에 따라 `measure_text`·`text_edit_menu`를 스스로 채운다.
            //  - 나머지(`region_cycle_keys`·`focus_on_removal`·`double_click_with_modifiers`·`auto_scroll` 등)는 앱이 고른다.
            //    Windows와 Android의 runner는 설정의 `interaction`(`interaction_preferences`)으로 받아 옮긴다. macOS와 iOS의 runner
            //    설정에는 아직 받는 칸이 없어 기본값이다.
            interaction_config interaction {};
            // 플랫폼의 햅틱 출력이다 (device-request-design.md). 비어 있으면 햅틱이 없는 플랫폼이다.
            // input thread(길게 누르기, element 액션)와 `perform_haptic`을 부른 아무 thread에서 불리므로
            // 구현은 thread-safe해야 하고 오래 붙잡지 않는다 (Android는 메인 thread로 넘기기만 한다).
            std::function<void(haptic_feedback)> haptic {};
            // 플랫폼의 권한 조회와 묻기다. 비어 있으면 묻는 권한이 없는 플랫폼이라 늘 `not_required`다.
            // 아무 thread에서 불리므로 thread-safe해야 한다. 묻기는 사용자의 답을 기다리지 않고 돌아오며, 답은 플랫폼이
            // `app_delegate::make_permission_message`로 앱에 알린다.
            std::function<permission_state(app_permission)> permission {};
            std::function<bool(app_permission)> request_permission {};
            // 플랫폼의 배경 작업 시간이다 (`background_work`). 비어 있으면 시간을 주지 않는 플랫폼이라 늘 빈 값이다.
            // 아무 thread에서 불리므로 thread-safe해야 하고 막히지 않아야 한다.
            std::function<background_work()> hold_background {};
            // driver.start() 뒤, 최초 make_frame() 전에 순서대로 처리한다.
            // 플랫폼이 창을 확정한 크기·배율을 첫 레이아웃부터 쓰게 하는 시작 메시지다.
            std::vector<app_message> initial_messages {};
        };

        app_host(config configuration, logic_driver& driver, interaction_policy* policy);
        app_host(const app_host&) = delete;
        app_host(app_host&&) = delete;
        app_host& operator=(const app_host&) = delete;
        app_host& operator=(app_host&&) = delete;
        ~app_host();

        // 정해진 순서로 스레드를 정리한다: 취소 알림 → 종료 신호 → logic의
        // 처리 확인 → worker 정지 → logic join → input join.
        // 게시와 처리 대기는 3초 예산을 나눠 쓰고, inbox를 닫은 뒤에는 logic이
        // 실제로 빠져나오는지 별도 상한 안에서 확인한 뒤에만 join한다.
        // cancel·close에도 나오지 않는 logic은 회복 불능이다 — 보이지 않는
        // 무기한 hang 대신 fail-fast한다 (세션 종료 유예도 이 상한들이 지킨다).
        // 멱등이며 UI thread에서 호출한다.
        void shutdown() noexcept;

        // logic 또는 input thread가 예외로 멈췄는지다 (임의 스레드에서 조회 가능).
        // 참이면 새 frame과 입력 처리가 더는 없다 — 창을 닫고 종료하는 것이 맞다.
        //  - 멈춘 thread가 `wake_signals::snapshot`으로 UI thread를 깨운다. 플랫폼 host는 그 신호를 처리할 때마다 이것을 보고
        //    앱에 알린 뒤(`app_delegate::on_runtime_failure`) 자기 방식으로 끝낸다.
        [[nodiscard]] bool faulted() const noexcept;
        // 멈춘 까닭이다: 어느 thread인지와 예외의 `what()`이다 (임의 스레드에서 조회 가능). 멈추지 않았으면 빈 글이다.
        //  - 둘 다 멈췄으면 먼저 멈춘 쪽의 것이다. 개발자가 읽을 영어 진단이고 올바른 UTF-8이다.
        [[nodiscard]] std::u8string fault_message() const;

        // UI thread 전용 진입점이다 (창 프로시저가 받은 입력을 그대로 넣는다).
        // 입력 inbox는 drop_oldest라 밀리면 오래된 것부터 버려진다.
        void post_raw_input(raw_input_event event) noexcept;
        // **어느 thread에서 불러도 된다.** app inbox는 MPSC라 넣기가 thread-safe하고
        // 막히지 않는다 — 라이브러리의 input thread가 이미 UI thread가 아닌 곳에서
        // 같은 inbox에 넣고 있다.
        //  - 포화하면 조용히 버려진다 (reject_newest). 유실 여부는
        //    `app_inbox_statistics`가 답한다. 잃으면 안 되는 것(`http_client_config::deliver` 같은
        //    worker의 완료 답)은 `post_app_message_holding`으로 보낸다 (http-client-design.md).
        void post_app_message(app_message message) noexcept;
        // UI thread에서 만든 대화상자 결과를 보낸다. 포화 중에는 logic이 빈자리에 다시 게시한다.
        void post_file_dialog_message(app_message message) noexcept;
        // `post_app_message`와 같고, 받았으면 이 메시지의 표(0보다 큰 수)를, 버려졌으면 0을 돌려준다.
        // 표는 게시 순서대로 커진다. `acquired_tree_ticket`이 이 값 이상이면 그 tree는 이 메시지를 처리한 뒤에
        // 지어졌다 — 플랫폼이 "새 크기로 배치한 tree가 왔는가"를 앱의 협조 없이 아는 길이다
        // (layered-presentation-design.md).
        [[nodiscard]] std::uint64_t post_app_message_ticketed(app_message message) noexcept;
        // `post_app_message`와 같고, logic이 이 메시지를 처리(`logic_driver::handle`이 돌아옴)할 때까지 `work`를 쥐고 있다가
        // 놓는다. 가득 찬 큐는 순서를 보존해 재시도하고, 빈 메시지와 종료 뒤 요청은 즉시 놓는다. **어느 thread에서 불러도 된다.**
        //  - iOS host가 뒤로 갈 때의 lifecycle 메시지를 이것으로 게시한다. 앱이 그 메시지를 받아 logic thread에서 저장하는
        //    동안 OS가 앱을 멈추지 않는다.
        //  - worker의 완료 답을 잃지 않고 넘기는 길이기도 하다 (`work`는 비워 `{}`로 부른다). 순서를 지키는 것은 이
        //    함수로 보낸 것끼리라, 큐가 찬 동안 `post_app_message`로 보낸 것이 들고 있는 것을 앞지를 수 있다. 들고
        //    있는 메시지에는 상한이 없다.
        void post_app_message_holding(app_message message, background_work work) noexcept;
        // 배경 작업 시간을 하나 쥔다 (`background_work`). **어느 thread에서 불러도 된다.** 시간을 주지 않는 플랫폼은 빈 값이다.
        //  - lifecycle 메시지를 처리한 뒤에도 이어지는 저장(worker에 맡긴 쓰기, 망 업로드)이 있으면 앱이 이것을 쥐었다가 끝날 때
        //    놓는다. logic thread 안에서 오래 저장하면서 만료를 지켜보려는 앱도 처리 첫머리에 쥐고 `expired`를 본다.
        [[nodiscard]] background_work hold_background_work() const noexcept;
        // 실행 중 터치 몸짓 설정을 바꾼다. **어느 thread에서 불러도 된다.**
        // 잘못된 값이면 거짓이고 직전 설정이 남는다.
        //  - 참은 **게시**의 성공이지 적용 완료가 아니다. input thread가 다음 이벤트를
        //    처리하기 전(또는 받기 대기의 시간 만료)에 최신 값을 읽은 시점부터 쓴다.
        //    이미 접수된 입력 큐와의 순서를 묶어 주지 않는다.
        //  - 진행 중 접촉은 누를 때의 거리·시간을 그대로 쓴다. 끈 몸짓이 진행 중이면
        //    그 접촉을 취소한다 (`interaction_controller::set_touch_config`).
        bool set_touch_gesture_config(const touch_gesture_config& config) noexcept;
        // 햅틱을 한 번 낸다. **어느 thread에서 불러도 된다.** logic thread가 앱 상태에서 정한 순간(쪽이
        // 넘어감, 끌어 놓기 완료 등)에 쓴다. element 액션은 `haptic_request`를 돌려주면 같은 출력으로 간다.
        //  - 플랫폼에 출력이 없으면(`config::haptic`이 비었다) 아무 일도 없다. 사용자가 시스템에서 진동을
        //    껐으면 플랫폼이 조용히 둔다.
        void perform_haptic(haptic_feedback feedback) const noexcept;
        // 클립보드 요청을 UI thread에 넘긴다. **어느 thread에서 불러도 된다.** logic thread가 앱 상태에서 정한
        // 순간(골라 둔 파일의 잘라내기·복사)에 쓴다. element 액션은 같은 요청을 돌려주면 같은 길로 간다.
        //  - 플랫폼이 클립보드 길을 꽂지 않았으면(`wake_signals::clipboard`가 비었다) 아무 일도 없다.
        void post_clipboard_request(clipboard_request request) noexcept;
        // 창 명령(`ui_command`)을 UI thread에 넘긴다. **어느 thread에서 불러도 된다.** logic thread가 앱 상태에서 정한
        // 순간(기다리던 비동기 작업이 끝났다)에 앱을 끝내거나 주 창을 닫는 길이다. element 액션이 같은 명령을 돌려주면
        // 같은 큐로 간다.
        //  - `ui_command::application_exit`는 주 창의 닫힘 훅(`ui_frame::close`)을 거치지 않고 끝낸다. 훅이 종료를 미뤄
        //    두었다가 작업이 끝난 뒤 정말로 끝내는 길이 이것이다.
        //  - `ui_command::window_close`는 사용자가 닫기를 누른 것과 같다 — 훅이 있으면 훅을 다시 거친다.
        //  - 플랫폼이 창 명령의 길을 꽂지 않았으면(`wake_signals::ui_command`가 비었다) 아무 일도 없다.
        void post_ui_command(ui_command command) noexcept;
        // 앱 정의 UI 명령(`app_ui_command` — 셸 실행·파일 대화상자 같은 것)을 UI thread에 넘긴다. **어느 thread에서 불러도
        // 된다.** 오래 걸리는 작업이 끝난 순간 logic thread가 앱 상태에서 정한 명령을 내는 길이다. element 액션이 같은
        // 명령을 돌려주면 같은 큐로 가서, 둘이 섞여도 낸 차례대로 `app_delegate::execute_app_ui_command`에 간다.
        //  - 플랫폼이 길을 꽂지 않았으면(`wake_signals::app_ui_command`가 비었다) 아무 일도 없다.
        void post_app_ui_command(app_ui_command command) noexcept;
        // 화면 남기기·녹화 요청(`capture_command`)을 UI thread에 넘긴다. **어느 thread에서 불러도 된다.** element 액션이
        // 돌려준 요청과 같은 큐·같은 처리다 (`post_app_ui_command`와 같은 규약).
        //  - 플랫폼이 길을 꽂지 않았으면(`wake_signals::capture`가 비었다) 아무 일도 없다.
        void post_capture_command(capture_command command) noexcept;
        // 권한의 지금 상태다. **어느 thread에서 불러도 된다.**
        [[nodiscard]] permission_state permission(app_permission permission) const noexcept;
        // 사용자에게 권한을 묻는다. **어느 thread에서 불러도 된다.**
        //  - 참이면 물었고, 사용자의 답은 앱 메시지로 온다 (`app_delegate::make_permission_message`).
        //  - 거짓이면 묻지 않았다. 필요 없거나(`not_required`) 이미 받았거나 묻는 길이 없다 — 메시지도 오지 않는다.
        //  - Android: 다른 권한을 묻는 중이면 줄에 세워 두었다가 앞의 답 뒤에 묻고, 이때도 참이다. 묻는 중이거나 줄에 선
        //    권한을 다시 물어도 참이며 답은 한 번만 온다.
        bool request_permission(app_permission permission) const noexcept;
        // 아래 셋도 UI thread 전용이다 — 마지막으로 본 판을 멤버에 들고 있어서다.
        // 마지막으로 게시된 frame이다.
        // 새 것이 없으면 이전 값이다.
        [[nodiscard]] std::shared_ptr<const ui_frame> acquire_frame();
        // 마지막으로 게시된 ui tree다.
        // 그리기와 caption 버튼의 동기 실행이 쓴다.
        [[nodiscard]] std::shared_ptr<const ui_tree> acquire_ui_tree();
        // 마지막 `acquire_ui_tree`가 집은 tree를 짓기 전에 logic이 처리를 마친 app 메시지의 표다.
        // 이 값 이하의 표(`post_app_message_ticketed`)는 모두 그 tree에 반영됐다. 아직 아무 메시지도
        // 처리하지 않았으면 0이다.
        [[nodiscard]] std::uint64_t acquired_tree_ticket() const noexcept
        {
            return current_tree_ticket_;
        }
        // input thread가 게시한 최신 상호작용 상태다.
        // hover·tooltip 그리기가 쓴다.
        [[nodiscard]] interaction_snapshot acquire_interaction();
        // input thread가 큐에 넣은 창 명령을 모두 꺼낸다 (UI thread 전용).
        //  - 아래 `take_*`가 꺼내는 큐(창 명령·앱 UI 명령·클립보드·화면 남기기)에는 상한이 없고 버리지 않는다. UI thread가
        //    묶인 동안 다른 thread가 거듭 넣으면 그만큼 메모리에 쌓인다.
        [[nodiscard]] std::vector<ui_command> take_ui_commands();
        // 명령과 그 출처를 함께 꺼낸다. 닫힘 훅의 중복 방지를 구분하는 플랫폼은 이 짝을 쓴다.
        [[nodiscard]] std::vector<ui_command_request> take_ui_command_requests();
        // input thread가 큐에 넣은 앱 UI 명령을 모두 꺼낸다 (UI thread 전용).
        [[nodiscard]] std::vector<app_ui_command> take_app_ui_commands();
        // input thread가 큐에 넣은 클립보드 요청을 모두 꺼낸다 (UI thread 전용).
        [[nodiscard]] std::vector<clipboard_request> take_clipboard_requests();
        // input thread가 큐에 넣은 화면 남기기·녹화 요청을 모두 꺼낸다 (UI thread 전용).
        [[nodiscard]] std::vector<capture_command> take_capture_requests();
        // app inbox의 게시·유실 통계다 (임의 스레드에서 조회 가능).
        // reject_newest 정책이라 포화 중의 게시는 조용히 버려진다
        // (의도된 한계 — docs/concepts/input-pump.md). 유실 여부는 rejected로 관찰한다.
        [[nodiscard]] messaging::channel_statistics app_inbox_statistics() const;

    private:
        void logic_thread_main();
        void logic_loop();
        void publish_frame();
        // logic이 처리를 마친 메시지가 쥐고 있던 배경 작업 시간을 놓는다 (logic thread).
        void release_handled_work();
        // logic이 종료 신호를 처리할 때까지 기다린다.
        // 한계를 넘으면 포기한다.
        void wait_for_logic_shutdown() noexcept;
        // 닫힌 inbox를 소진한 logic thread가 진입 함수를 벗어날 때까지 기다린다.
        // 한계를 넘으면 포기한다 — 판단은 shutdown()이 한다.
        void wait_for_logic_exit() noexcept;

        struct assembly;
        std::unique_ptr<assembly> assembly_ {};

        logic_driver& driver_;
        std::shared_ptr<const ui_frame> current_frame_ {};
        std::uint64_t seen_frame_version_ { 0 };
        std::shared_ptr<const ui_tree> current_tree_ {};
        std::uint64_t seen_tree_version_ { 0 };
        std::uint64_t current_tree_ticket_ { 0 };
        interaction_snapshot current_interaction_ {};
        std::uint64_t seen_interaction_version_ { 0 };
        bool shut_down_ { false };
    };
}

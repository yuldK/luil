#pragma once

// popup 하나의 계약이다: 선언(`ui_popup`), 닫힘 계기, 시스템 항목 앵커, 실제 크기 통지. `luil/app/app_host.h`가 들인다.

#include "luil/app/window_values.h"
#include "luil/theme/ui_style.h"
#include "luil/ui/app_message.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_events.h"
#include "luil/ui/ui_platform.h"
#include "luil/ui/ui_tree.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace luil {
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
        //  - 상태를 알리지 않는다 (`backdrop_report`). 서지 않는 OS 사정은 주 창 보고와 같다.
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
}

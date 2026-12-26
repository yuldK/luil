#pragma once

#include "luil/app/webview.h"
#include "luil/theme/ui_style.h"

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace luil {
    struct ui_frame;
    struct ui_platform;
    struct ui_popup;

    // popup 하나의 자리다 (물리 픽셀, 앵커 표면 client 기준).
    struct popup_placement
    {
        std::u8string id {};
        int x { 0 };
        int y { 0 };
        int width { 0 };
        int height { 0 };
        // 이 popup이 붙는 표면이다 (비어 있으면 주 창).
        // 자리의 기준이자 창의 소유자다.
        std::u8string anchor {};
        // OS가 둥글게 잘라 내는 창인가다 (`popup_shape::rounded`). 그림자가 창 클래스의 것이라 만든 뒤 바꿀 수 없다.
        bool rounded { false };
        bool transparent { false };

        [[nodiscard]] bool operator==(const popup_placement&) const = default;
    };

    // popup 창 하나의 모양이다 — 모서리, 그림자, 경계를 누가 긋는가.
    //  - 둥근 창: OS가 모서리를 자르고 같은 모양의 그림자와 테두리를 얹는다. 표면은 사각 선을 긋지 않는다.
    //  - 직각 창: 처음부터의 모양이다. 창 클래스의 drop shadow와 표면의 1px 선이다.
    struct popup_shape
    {
        // 실제 모서리다. `system`은 남지 않는다 — 이 OS의 답으로 풀린다.
        popup_corner corner { popup_corner::square };
        // 창 클래스의 drop shadow(`CS_DROPSHADOW`)를 쓴다. 둥근 창 밑에 깔면 사각 그림자가 모서리 밖으로 보인다.
        bool drop_shadow { true };
        // 표면이 tree 위에 1px 선을 긋는다 (`frame_state::border`).
        bool line { true };
        // OS 테두리를 팔레트 색으로 긋는다. 거짓인 둥근 창은 OS 테두리를 없앤다 (`DWMWA_COLOR_NONE`).
        bool system_border { false };

        [[nodiscard]] bool rounded() const noexcept
        {
            return corner != popup_corner::square;
        }

        [[nodiscard]] bool operator==(const popup_shape&) const noexcept = default;
    };

    // 고른 모서리를 이 OS의 실제 모서리로 푼다. 둥근 모서리를 못 쓰면 무엇이든 직각이다.
    [[nodiscard]] popup_corner resolve_popup_corner(popup_corner requested, bool rounded_supported) noexcept;
    // popup 하나의 모양을 정한다. `border`는 `ui_popup::border`다.
    [[nodiscard]] popup_shape resolve_popup_shape(popup_corner requested, bool border, bool rounded_supported) noexcept;
    // frame의 popup 하나의 모양이다. popup이 모서리를 고르지 않았으면 앱 스타일의 것이고, 스타일은 그 popup tree의 것,
    // frame의 것(`ui_frame::style`), 내장 스타일의 차례로 읽는다.
    //  - 투명 popup은 tree의 픽셀 알파가 모양이라 그림자도 선도 없다.
    //  - `rounded_supported`는 이 OS·환경이 둥근 popup 창을 만들 수 있는가다 (Win32는 DWM 모서리, macOS는 늘 참).
    [[nodiscard]] popup_shape resolve_popup_shape_for(const ui_frame& frame, const ui_popup& popup, bool rounded_supported) noexcept;
    // 풀린 모서리의 반지름이다 (논리 픽셀, Windows 11의 DWM 값 — 둥글게 8, 작게 4, 직각 0).
    [[nodiscard]] float popup_corner_logical_radius(popup_corner resolved) noexcept;

    // 부모가 먼저인 유효 popup 순서다. 없는 앵커·순환·중복 id는 내보내지 않는다.
    [[nodiscard]] std::vector<std::size_t> order_popup_placements(std::span<const popup_placement> wanted, std::span<const std::u8string> roots);

    // frame의 각 popup이 키 입력을 받을 수 있는가다. 배치와 같은 사슬 규칙을 쓰되 순서는 frame의 선언 순서다.
    [[nodiscard]] std::vector<bool> input_popup_mask(const ui_frame& frame, const ui_platform& platform);

    // 파일 대화의 소유 표면이다. 요청이 popup을 소유자로 적었으면 그 사슬의 뿌리(주 창·보조 창)로 올린다.
    //  - popup은 소유 창으로 쓰지 않는다. 대화상자가 활성·초점을 가져가면 popup은 그 변화로 닫히므로, popup을 소유자로
    //    주면 modal 도중에 소유 창이 사라져 대화상자가 함께 끝난다.
    //  - 사슬이 고리여도 popup 수만큼만 오른다. 요청이 없으면 비었다 (주 창).
    [[nodiscard]] std::u8string file_dialog_owner_root(const ui_frame& frame);

    // 살아 있는 popup 창과 frame이 원하는 popup을 id로 대조한 결과다.
    // create·move의 index는 원하는 목록(wanted)의 자리다.
    struct popup_reconcile_result
    {
        std::vector<std::size_t> create {};
        std::vector<std::size_t> move {};
        std::vector<std::u8string> destroy {};
    };

    // frame이 올 때마다 창을 만들고·옮기고·없앨 대상을 정한다.
    // 크기가 0 이하인 wanted 항목은 없는 것으로 본다 (살아 있으면 destroy로 간다).
    // 같은 id에 같은 자리면 아무 일도 내지 않는다.
    // 같은 id라도 **앵커가 다르면** 옮기지 않고 없앴다가 다시 만든다 —
    // Win32의 창 소유자는 만든 뒤 바꾸는 것이 정식 경로가 아니다
    // (popup-anchor-design.md).
    [[nodiscard]] popup_reconcile_result reconcile_popups(std::span<const popup_placement> alive, std::span<const popup_placement> wanted);

    // 살아 있는 보조 창과 frame이 원하는 보조 창을 id로 대조한 결과다.
    // create의 index는 원하는 목록(wanted)의 자리다.
    // 배치는 창을 만들 때만 적용하므로(multi-window-design.md) popup과 달리 move가 없다.
    struct window_reconcile_result
    {
        std::vector<std::size_t> create {};
        std::vector<std::u8string> destroy {};
    };

    // frame이 올 때마다 만들고 없앨 보조 창을 정한다.
    // 없던 id는 만들고 사라진 id는 없앤다. 크기 유효성은 호출자가 미리 거른다.
    [[nodiscard]] window_reconcile_result reconcile_windows(std::span<const std::u8string> alive, std::span<const std::u8string> wanted);

    // 웹뷰 하나의 **수명**이다.
    //
    // 자리가 없는 것이 이 타입의 요점이다 — 웹뷰의 자리는 목록이 아니라 tree의
    // 자리표(`webview_element`)가 정한다. 앱은 `arrange` 결과를 미리 모르고,
    // 흘리는 창 안의 잘림은 `ui_tree::visible_bounds`만 아는 답이기 때문이다
    // (webview-composition-design.md).
    struct webview_placement
    {
        std::u8string id {};
        // 이 웹뷰가 앉는 표면이다 (`ui_window::id`와 같은 이름 공간).
        // 비어 있으면 주 창이다.
        std::u8string anchor {};
        // 브라우저 프로필이 사는 자리다 (`ui_webview::user_data_folder`).
        std::u8string user_data_folder {};

        [[nodiscard]] bool operator==(const webview_placement&) const = default;
    };

    // 살아 있는 웹뷰와 frame이 원하는 웹뷰를 대조한 결과다.
    // create의 index는 원하는 목록(wanted)의 자리다.
    // 자리를 목록이 갖지 않으므로 `move`가 없다 — popup이 아니라 보조 창과 같은 모양이다.
    struct webview_reconcile_result
    {
        std::vector<std::size_t> create {};
        std::vector<std::u8string> destroy {};
    };

    // frame이 올 때마다 만들고 없앨 웹뷰를 정한다.
    // 없던 id는 만들고 사라진 id는 없앤다.
    //  - 같은 id라도 **앵커가 다르면** 없앴다가 다시 만든다. 웹뷰는 그 표면의
    //    합성 visual과 `parentWindow`에 함께 매여 있어, 옮기려면 둘을 같이 옮겨야
    //    한다 — popup의 소유자와 같은 판정이다 (popup-anchor-design.md).
    //  - **프로필 자리가 다르면** 그것도 다시 만든다. 프로필은 컨트롤러를 세울 때 정해지고,
    //    옛 것을 두면 앱이 계정을 바꾼 뒤에도 앞 계정의 cookie로 읽는다.
    //  - 페이지 상태가 날아가는 것이 그 대가다. 둘 다 앱이 목록의 값을 바꿔 적었을 때뿐이라
    //    드물고, 조용히 옮기거나 옛 프로필로 도는 것보다 낫다.
    [[nodiscard]] webview_reconcile_result reconcile_webviews(std::span<const webview_placement> alive, std::span<const webview_placement> wanted);

    // 웹뷰 host가 없는 실행 파일(웹뷰를 뺀 build, Android)에 실린 웹뷰 하나다.
    struct unhosted_webview
    {
        const ui_webview* source { nullptr };
        // 앵커 표면이 있는가다. 없으면 이번에는 알리지 않고 표면이 선 frame에서 알린다.
        bool anchored { true };
    };

    // 세우지 못하는 웹뷰 가운데 이번에 새로 알릴 것과 그 `creation_failed` 사건이다. 갈래는 `not_built`이고 `error`가 설명이다.
    //  - 실제 host가 만들기를 시작하는 것(`id`와 `user_data_folder`가 있는 것)마다 한 번이다. 목록에서 빠졌다가 다시
    //    실리거나 `anchor`·`user_data_folder`를 바꾸어 실으면 다시 알린다 (webview.h).
    //  - `told`는 이미 알린 것이고 이 함수가 고친다. 웹뷰가 없는 frame에서도 불러야 빠진 것을 잊는다.
    [[nodiscard]] std::vector<std::pair<const ui_webview*, webview_event>> report_unhosted_webviews(
        std::vector<webview_placement>& told, std::span<const unhosted_webview> wanted, std::u8string_view error);

    // 화면의 한 영역이다 (물리 픽셀, 반열림).
    struct screen_area
    {
        int left { 0 };
        int top { 0 };
        int right { 0 };
        int bottom { 0 };
    };

    // popup 왼쪽 위 좌표를 영역 안으로 민다.
    // popup이 영역보다 크면 왼쪽 위를 맞춰 시작 부분이 보이게 한다.
    [[nodiscard]] std::pair<int, int> clamp_popup_position(int x, int y, int width, int height, const screen_area& area) noexcept;
}

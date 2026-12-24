#pragma once

#include "luil/app/renderer_policy.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_tree.h"

#include <chrono>
#include <memory>
#include <optional>
#include <span>
#include <string>

class SkCanvas;
class SkTypeface;

namespace luil {
    struct inspector_config;
    struct ui_frame;

    // 물리 픽셀 사각형이다 (창 client 기준).
    struct pixel_rect
    {
        int x { 0 };
        int y { 0 };
        int width { 0 };
        int height { 0 };

        [[nodiscard]] bool operator==(const pixel_rect&) const noexcept = default;
    };

    // 주 tree 위에 겹쳐 그리는 popup 하나다 (모바일).
    // 데스크톱은 popup마다 창이 따로 있어 쓰지 않는다 (popup-overlay-design.md). 창이 하나뿐인
    // 플랫폼은 같은 `ui_popup`을 주 표면 안의 layer로 그린다.
    struct overlay_layer
    {
        // popup의 분리 tree다. layer 원점 (0, 0)에서 시작한다. 렌더 호출 동안만 유효하면 된다.
        const ui_tree* tree { nullptr };
        // 표면 안의 자리다 (물리 픽셀, 표면 좌표).
        pixel_rect bounds {};
        // 둘레에 1px 테두리를 긋는가다 (`ui_popup::border`).
        bool border { true };
        // 이 popup 표면의 상호작용 상태다 (`interaction_for_surface`).
        interaction_snapshot interaction {};
        // 판의 자리는 그대로 두고 tree만 위로 옮긴다 (물리 픽셀).
        float scroll_y { 0.0f };
    };

    // 렌더러가 한 frame을 그리는 데 필요한 전부다.
    // UI thread가 매 frame 채우고,
    // 값의 근원은 logic이 게시한 tree·외양 선호와 input thread의 상호작용 발행본이다.
    struct frame_state
    {
        int width { 0 };
        int height { 0 };
        float dpi_scale { 1.0F };
        // 표면 안에서 내용이 시작하는 자리다 (물리 픽셀). `width`·`height`는 이 자리부터 잰다.
        // 모바일 창은 화면 끝까지 그려져 시스템 막대·컷아웃이 가장자리를 덮으므로 그만큼
        // 비킨다. 배경은 표면 전체에 칠한다. 데스크톱 창은 0이다.
        int origin_x { 0 };
        int origin_y { 0 };
        renderer_backend backend { renderer_backend::cpu };
        bool used_fallback { false };
        color_theme theme { color_theme::dark };
        // 앱 설정이 고른 키 컬러 id다.
        // 비어 있거나 목록에 없으면 기본색이다.
        std::u8string accent_id {};
        // theme이 고대비일 때 팔레트를 합성할 시스템 색이다.
        // platform이 OS에서 읽어 채운다 (기본값은 검정 바탕 fallback).
        high_contrast_colors high_contrast {};
        // 앱이 frame에 실은 스타일이다 (`ui_frame::style`). 그리는 `tree`가 스타일을 들면 그쪽이 앞선다 (`frame_style`).
        // 포인터는 렌더 호출 동안만 유효하면 된다 (tree와 같은 규칙).
        const ui_style* style { nullptr };
        // 시스템의 움직임 줄이기 설정이다 (`draw_context::reduce_motion`). platform이 OS에서 읽어 채운다.
        bool reduce_motion { false };
        bool maximized { false };
        // 테두리 없는 전체 화면인가다.
        // 최대화와 마찬가지로 view snapshot에 없는 창 상태라 표면이 채운다 —
        // 채우는 곳은 그 상태를 든 자리(`caption_surface::prepare_frame`)이고,
        // 거기서 둘을 한 모드에서 함께 세워 둘이 동시에 참이 되지 않는다.
        bool fullscreen { false };
        // 이 표면의 창이 활성인가다 (`draw_context::window_active`). 창 상태라 표면이 채운다
        // (`caption_surface::prepare_frame`). 채우지 않는 표면은 활성 모양이다.
        bool window_active { true };
        // 표면 둘레에 1px 테두리를 긋는가다 (`tooltip_border`).
        // popup 표면이 켠다 (`popup_surface::prepare_frame`) — 다른 화면 위에 뜨는 판이라
        // 경계가 있어야 아래 화면과 갈린다. tree를 다 그린 뒤 그 위에 긋는다.
        bool border { false };
        // 배경 효과가 선 표면이다 (주 창 `ui_frame::backdrop`, 보조 창·popup은 각자의 `backdrop`).
        // 효과가 선 popup이면 그리기 문맥에도 간다 (`draw_context::backdrop`, `popup`).
        // 참이면 창 전체를 칠하는 바탕과 캡션 바탕이 `backdrop_background`가 된다 — 그 알파만큼 효과가 비친다.
        //  - 효과가 **실제로 선** frame에서만 참이다. 서지 않은 창에 옅은 바탕을 칠하면 창이 검거나 통째로 비친다.
        bool backdrop { false };
        // popup 표면이다 (`popup_surface::prepare_frame`이 켠다). 효과가 선 popup에서만 창 바탕을 대신하는 판(메뉴 몸통)이
        // 바탕을 비운다 — 주 창·보조 창 안에 둔 메뉴는 효과와 상관없이 지금처럼 불투명하다.
        bool popup { false };
        // 내용이 표면보다 길어 흘리는 popup의 위·아래 화살표 칸이다 (물리 픽셀 높이, 0이면 없다).
        //  - tree를 그린 뒤 그 위에 칠한다. 칸 밑의 내용은 가려진다 — 그 자리는 칸의 것이다 (`popup_surface`).
        //  - 위 칸은 위로 흘릴 것이 있을 때, 아래 칸은 아래로 흘릴 것이 있을 때만 선다.
        int scroll_up_strip { 0 };
        int scroll_down_strip { 0 };

        // input thread가 게시한 상호작용 상태다.
        // caption의 비클라이언트 hover는 UI thread가 게시 전에 합쳐 둔다.
        interaction_snapshot interaction {};

        // 그릴 tree다.
        // 포인터는 렌더 호출 동안만 유효하면 된다.
        // 없으면 창 배경만 칠한다 (조립 전·smoke의 기본 화면).
        const ui_tree* tree { nullptr };

        // 고정폭 본문의 글꼴이다.
        // 없으면 UI 글꼴을 쓴다.
        // 글꼴 미리 보기는 `fonts`가 해석한다.
        SkTypeface* code_typeface { nullptr };
        const font_resolver* fonts { nullptr };

        // 이 frame에서 알파 0으로 비울 사각형들이다 (물리 픽셀, client 기준).
        //
        // tree를 **다 그린 뒤** 비운다. 그 자리 아래에 웹뷰 visual이 있어 비워진
        // 만큼 페이지가 드러난다 (webview-composition-design.md).
        //  - 그리기 도중에 비우면 뒤에 그려지는 것이 도로 덮는다. 반대로 다 그린
        //    뒤에 비우면 **그 자리에 그려진 것이 전부 지워진다** — 그래서 무언가
        //    그 위를 덮어야 하는 frame에서는 목록에 아예 담기지 않는다. 담을지
        //    말지는 `plan_webview_layout`이 판정한다.
        //  - 비어 있는 것이 보통이다. 웹뷰를 싣지 않은 앱은 이 경로를 지나지 않는다.
        std::span<const pixel_rect> holes {};

        // 주 tree 위에 차례로 겹쳐 그릴 popup이다 (뒤의 것이 위). 모바일만 채운다.
        std::span<const overlay_layer> overlays {};

        // 앱이 frame에 실은 검사기다 (`ui_frame::inspector`). 없거나 꺼져 있으면 그리지 않는다.
        // 포인터는 렌더 호출 동안만 유효하면 된다 (tree와 같은 규칙).
        //  - tree와 popup layer의 tree를 모두 그린 변환 안에서 그린다. 표면마다 자기 tree와 걸러진 상호작용으로 따로 집는다.
        const inspector_config* inspector { nullptr };
        bool transparent { false };
        bool prefer_latest_presentation { false };
        // 그림의 시각이다. 비우면 지금이다 (창). 창 없는 그리기(`render_frame`)는 정한 시각으로 같은 그림을 낸다.
        std::optional<std::chrono::steady_clock::time_point> now {};
    };

    // frame이 쓸 스타일이다. 그리는 tree의 스타일(`ui_tree::style`), frame에 실은 스타일, 내장 스타일의 차례로 읽는다.
    [[nodiscard]] const ui_style& frame_style(const frame_state& state) noexcept;
    // 게시하는 frame이 실어야 할 스타일이다. 주 tree의 스타일이 `ui_frame::style`과 값이 다르면 tree의 것이고,
    // 아니면 `ui_frame::style` 그대로다. 두 포인터가 같으면 값을 비교하지 않는다.
    //  - 창 테두리, 웹뷰 바닥색, popup 모서리, 한 줄 글의 줄바꿈 처리처럼 플랫폼이 frame에서 읽는 자리가 이 값으로
    //    tree를 따른다.
    [[nodiscard]] const std::shared_ptr<const ui_style>& published_style(const ui_frame& frame) noexcept;
    // `published_style`을 실은 frame이다. 바꿀 것이 없으면 받은 포인터를 그대로, 있으면 사본을 돌려준다.
    [[nodiscard]] std::shared_ptr<const ui_frame> with_tree_style(std::shared_ptr<const ui_frame> frame);
    // frame의 팔레트다.
    // 고대비는 시스템 색으로, 나머지는 스타일의 중립 색 위에 키 컬러를 얹어 합성한다.
    // 그리기(`draw_frame`)와 창 테두리(DWM)가 **같은 함수**로 같은 팔레트를 본다.
    [[nodiscard]] ui_color_palette frame_palette(const frame_state& state) noexcept;

    // frame을 그린다.
    // 팔레트는 `frame_palette`가 합성하고,
    // tree가 있으면 tree가 화면 전체를 그린다 (tooltip·drag 표시 포함).
    void draw_frame(SkCanvas& canvas, SkTypeface* codicon_typeface, SkTypeface* ui_typeface, const frame_state& state);
}

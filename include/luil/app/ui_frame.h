#pragma once

// logic thread가 게시하는 한 frame의 계약이다 (`ui_frame`과 그것에 싣는 초점 요청). `luil/app/app_host.h`가 들인다.

#include "luil/app/device_request.h"
#include "luil/app/docked_surface.h"
#include "luil/app/file_dialog.h"
#include "luil/app/global_hotkey.h"
#include "luil/app/taskbar.h"
#include "luil/app/tray_icon.h"
#include "luil/app/ui_popup.h"
#include "luil/app/ui_window.h"
#include "luil/app/webview.h"
#include "luil/app/window_values.h"
#include "luil/theme/appearance.h"
#include "luil/theme/ui_style.h"
#include "luil/ui/app_message.h"
#include "luil/ui/ui_element_id.h"
#include "luil/ui/ui_events.h"
#include "luil/ui/ui_inspect.h"
#include "luil/ui/ui_tree.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace luil {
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
        //  - Windows는 요청한 사각형이 어느 모니터에도 걸치지 않으면 자리는 지금의 복원 자리(전체 화면이면 전체 화면에서
        //    돌아갈 자리)를 두고 요청한 크기만 적용한다. `maximized`·`fullscreen`은 그대로 듣는다.
        //  - Windows는 다음 요청을 `maximized`·`fullscreen`까지 통째로 무시한다: 폭이나 높이가 0 이하이거나 `window_config`의
        //    최소 client 크기(지금 배율로 옮긴 값)보다 작은 것, 좌표에 크기를 더한 값이 화면 좌표 범위를 넘는 것(복원 자리에
        //    크기를 더한 값도 같다).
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
}

#pragma once

#include "luil/app/app_delegate.h"
#include "luil/app/app_host.h"
#include "luil/app/platform_services.h"
#include "luil/app/renderer_policy.h"
#include "luil/app/window_delegate.h"
#include "luil/ui/ui_cursor.h"
#include "luil/ui/ui_interaction.h"
// 이 헤더만 들이고 `luil::win32`의 옛 이름을 쓰는 앱을 위한 include다. 옛 이름과 함께 0.2.0에서 없어진다. 새 코드는 쓰는 헤더를 스스로 들인다.
#include "luil/win32/win32_window.h"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace luil::macos {
    // 앱이 Dock과 앱 전환기(Command+Tab)에 서는가다 (`NSApplicationActivationPolicy`). 시작할 때 한 번 정한다.
    //  - 시작한 뒤 앱이 `[NSApp setActivationPolicy:]`로 바꾸면 그 사이 Dock 아이콘이 잠깐 보였다 사라진다. 처음부터 바라는 값을 준다.
    enum class activation_policy
    {
        // 번들의 Info.plist를 따른다. `LSUIElement`가 참이면 `accessory`, 아니면 `regular`다. 번들 밖의 맨 실행 파일은 `regular`다.
        automatic,
        // 보통 앱이다. Dock 아이콘과 메뉴 막대가 선다.
        regular,
        // Dock과 앱 전환기에 서지 않는 앱이다. 창은 그대로 서고 눌러 활성화할 수 있다. 메뉴 막대는 앞에 있을 때도 서지 않는다.
        accessory,
    };

    // macOS 앱 하나의 설정이다. 길이는 논리 픽셀(점)이다 — 화면 배율(레티나 2배)을 곱한 값이 물리 픽셀이다.
    struct application_config
    {
        // 창 제목이다. 앱 메뉴의 "… 가리기"·"… 종료" 항목에도 쓴다.
        std::u8string title { u8"luil" };
        int initial_width { 1280 };
        int initial_height { 720 };
        // 창 바깥 사각형의 왼쪽 위 자리다 (화면 픽셀, `run_application`의 화면 좌표 약속). 비어 있으면 주 화면 가운데다.
        //  - Windows `window_config::initial_position`과 같은 자리다. 그 화면의 보이는 영역(메뉴 막대·Dock을 뺀 곳) 안으로 민다.
        std::optional<window_position> initial_position {};
        // 저장해 둔 배치로 주 창을 연다. 있으면 `initial_position`과 처음 크기보다 앞선다 (Windows `window_config::initial_placement`).
        //  - 값의 규약은 `window_delegate::make_window_placement_message`로 받은 그대로다: x·y는 창 내용의 왼쪽 위, 크기는
        //    내용의 픽셀이다. 최대화(`maximized`)·전체 화면(`fullscreen`)이면 x·y·크기는 돌아갈 자리이고, 창은 처음부터 그 상태로 선다.
        //  - 크기가 0 이하이거나, 끝이 32-bit 화면 좌표를 넘거나(`placement_in_screen_range`), 최소 크기보다 작거나, 어느
        //    화면에도 걸치지 않으면 통째로 무시하고 `initial_position`·처음 크기를 따른다 (Windows와 같은 규칙).
        std::optional<window_placement> initial_placement {};
        // 사용자가 이보다 작게 줄일 수 없는 창 내용 크기다.
        int minimum_width { 480 };
        int minimum_height { 320 };
        // 제목 막대와 창 단추 없이 앱이 caption을 그리는 창이다 (Windows의 주 창과 같은 모양). 가장자리를 끌어 크기를 바꾸는 것은 남는다.
        //  - `ui_platform::window_caption`이 참이 된다. `caption_element`가 자리를 차지하고 제목·창 단추·앱 단추를 그린다.
        //  - 끌기 판정은 Windows의 비클라이언트 판정과 같은 규칙이다: tree가 배치한 `caption_element`의 띠에서 창 단추는 그 창의
        //    최소화·확대·닫기, `caption_client` 표시를 단 element(앱 단추·검색 칸)의 자리는 tree, 나머지는 창 끌기다. 두 번 누르면
        //    시스템 설정(제목 막대를 두 번 클릭할 때)을 따른다. tree에 `caption_element`가 없으면 끌 자리가 없다.
        //  - 보조 창(`ui_frame::windows`)도 같은 모양이다. caption을 그리는가는 플랫폼에 하나뿐이라 (`ui_platform`) 창마다 가를 수 없다.
        //  - 키 창이 될 수 있다. 확대(`ui_command::window_toggle_maximize`)는 그 화면의 보이는 영역을 채우고 다시 누르면 돌아온다.
        bool borderless { false };
        // 주 창의 그림을 내는 방식이다 (Windows `window_config::presentation`과 같은 값).
        //  - `layered`면 창이 불투명하지 않다. 바탕을 알파 0으로 비우고 tree가 그린 알파대로 뒤의 창과 바탕화면이 비친다. 창 그림자는
        //    그린 모양을 따른다. Windows와 달리 Metal로도 그린다.
        //  - 보조 창·popup·도킹 표면은 그대로다 (Windows와 같다).
        window_presentation presentation { window_presentation::standard };
        // `layered` 주 창에서 알파 0인 픽셀의 누름이 뒤의 창으로 간다 (Windows `window_config::layered_click_through`).
        //  - 거짓(기본)이면 창 사각형 안의 누름이 모두 이 창에 온다.
        bool layered_click_through { false };
        // 주 창 모서리의 반지름이다 (논리 픽셀). 0보다 크면 창 내용을 그 반지름으로 둥글게 자른다. 창 그림자도 그 모양이다.
        //  - 제목 막대가 있는 창은 시스템이 모서리를 정하므로 `borderless` 창에서만 쓴다.
        float corner_radius { 0.0f };
        // 주 창이 다른 앱의 창 위에 늘 뜬다 (Windows의 topmost, `NSFloatingWindowLevel`). 실행 중에는 `ui_frame::topmost`로 바꾼다.
        //  - 소유된 보조 창과 popup은 주 창 위에 선다.
        bool topmost { false };
        // 주 창이 모든 공간(Space)에 함께 서고 다른 앱의 전체 화면 위에도 선다. 거짓이면 연 공간에만 선다.
        bool all_spaces { false };
        // Dock과 앱 전환기에 서는가다 (`activation_policy`).
        activation_policy activation { activation_policy::automatic };
        // 가리기·최소화 같은 표준 메뉴 항목과 그 단축키(Command+H, Option+Command+H, Command+M)를 host가 세운다.
        //  - 그 단축키는 메뉴가 먼저 받아 앱의 키로 오지 않는다. macOS에서 Ctrl+H·Ctrl+Alt+H·Ctrl+M은 Command 조합이므로
        //    그 조합의 명령은 불리지 않는다. 수정자가 더 있는 조합(Shift+Command+H 등)은 그대로 앱에 온다.
        //  - 닫기(Command+W)는 앱이 먼저다. 앱과 tree가 갖지 않은 때에만 키 창을 닫기 단추처럼 닫는다. 키보드가 웹뷰에 있으면
        //    앱이 키를 보지 못하므로 앱의 Command+W 명령 대신 창이 닫힌다.
        //  - 거짓이면 종료와 편집 메뉴만 세우고 그 단축키는 앱의 키로 온다. `ui_platform::standard_menu_shortcuts`가 이 값이다.
        //  - `notices_menu_title`을 주었으면 고지 항목은 어느 쪽이든 선다.
        bool standard_menu_items { true };
        // 앱이 앞에 있지 않아도 보이는 창이 포인터 이동·hover·`hover_dwell`을 받는다 (Windows처럼). 거짓이면 앱이 활성일 때만 받는다.
        //  - 누름은 이 값과 상관없이 늘 받는다 (첫 누름도 그 자리의 element에 간다).
        bool inactive_hover { true };
        // 렌더러다. `automatic`은 Metal(Ganesh)을 먼저 쓰고, 만들거나 그리다 실패하면 CPU로 물러선다. 한 번 물러서면 다시
        // Metal을 쓰지 않는다. `gpu`(`direct3d`도 같은 뜻으로 받는다)는 Metal을 세우지 못하면 시작하지 않고, 그리다 잃으면 끝낸다.
        renderer_mode renderer { renderer_mode::automatic };
        // Metal 렌더러를 **만들 때** 실패시킨다 (smoke test). Windows `window_config`의 `simulate_direct3d_failure`와 같은 자리다.
        bool simulate_gpu_failure { false };
        // Metal로 이만큼 그린 뒤 다음 frame을 실패시킨다 (0이면 하지 않는다). `simulate_direct3d_loss_after_frames`와 같다.
        int simulate_gpu_loss_after_frames { 0 };
        // 한 frame만 그리고 끝낸다 (renderer smoke test). 창은 보이지 않는다.
        bool smoke_test { false };
        // 주 창·보조 창·도킹 표면이 OS 파일 끌기를 받는다 (Finder에서 끌어 온 파일, 다른 앱의 주소·글·HTML·그림). popup은 받지 않는다.
        // 놓인 자리의 drop 대상 element가 받고(`ui_action_context::native_drop_data`는 끌기의 `NSPasteboard*`다), 없으면
        // delegate가 `window_delegate`를 구현했을 때 그 `on_file_dropped`가 본다 (os-dragdrop-design.md).
        bool accept_file_drop { false };
        // `ui_cursor`를 실제 커서로 옮긴다. 돌려주는 값은 `NSCursor*`다 (ARC가 쥐지 않은 맨 포인터, 앱이 살려 둔다).
        // 비어 있거나 nullptr를 돌려주면 라이브러리의 기본 매핑(시스템 커서)이다. 앱이 정의한 모양(`application_cursor`)을
        // 여기서 준다 (Windows `window_config::resolve_cursor`의 자리). 시스템 모양은 `system_cursor`로 얻는다.
        std::function<void*(ui_cursor)> resolve_cursor {};
        // 터치 몸짓의 시작 설정이다. 트랙패드는 마우스로 오므로 길게 누르기와 끌어 스크롤하기는 붙지 않는다.
        touch_gesture_config touch {};
        // 앱 메뉴에서 제3자 고지를 여는 항목의 이름이다. 비어 있으면(기본) 항목을 세우지 않는다.
        //  - 이름을 주면 번들 자원에 `third_party_notices.txt`가 있을 때만 앱 메뉴 맨 위에 서고, 누르면 그 파일을 기본 편집기로
        //    연다 (docs/concepts/consumer-contract.md의 "제3자 고지"). `standard_menu_items`와 상관없다.
        //  - 글은 앱의 언어로 준다. 라이브러리는 옮기지 않는다.
        std::u8string notices_menu_title {};
        // 앱이 고르는 입력 설정이다 (Windows `window_config::interaction`과 같은 값). 시작할 때 정하고 실행 중에는 바꾸지 않는다.
        interaction_preferences interaction {};
    };

    // 앱이 꽂는 조각이다. driver·policy·delegate와 선택인 instance가 있고, 비어 있지 않은 것은 모두 `run_application`이
    // 돌아올 때까지 살아 있어야 한다 (세션 종료에서는 프로세스가 끝날 때까지다).
    //  - delegate는 `app_delegate`로 불린다. `window_delegate`도 구현했으면 Windows와 같은 훅(창 이동·배치·배경 효과
    //    보고·파일 놓기·둘째 인스턴스 인자·네이티브 창)도 부른다. Windows용 앱 delegate를 그대로 넘기면 된다.
    struct application_environment
    {
        logic_driver* driver { nullptr };
        interaction_policy* policy { nullptr };
        app_delegate* delegate { nullptr };
        // 첫째 인스턴스면 같은 이름의 둘째가 보낸 인자를 받는다 (`single_instance::send_to_primary`). 비어 있으면 받지 않는다.
        //  - 받은 인자는 delegate가 `window_delegate`를 구현했을 때 그 `on_instance_arguments`로 간다 (Windows와 같다).
        //  - 둘째가 앞으로 세워 달라고 했으면 보이는 주 창을 앞으로 세운다. 숨은 주 창은 보이게 하지 않는다.
        const single_instance* instance { nullptr };
    };

    // AppKit 앱을 돌린다. 앱의 `main`에서 부르고, 창이 닫혀 종료가 끝나면 돌아온다. 로그아웃·재시작·시스템 종료로 끝나면
    // 돌아오지 않는다 (아래).
    //
    // 부른 thread는 프로세스의 메인 thread여야 하고, 그것이 luil의 UI thread다 (AppKit은 메인 thread에서만 불린다).
    // input과 logic thread는 `app_host`가 세운다 (docs/concepts/threading-model.md).
    //  - 제목 막대와 창 단추는 시스템의 것이라 `caption_element`는 자리를 차지하지 않는다
    //    (`ui_platform::window_caption`이 거짓이다). 주 창 제목은 `application_config::title`이고
    //    보조 창 제목은 `ui_window::caption.title`이다.
    //    `caption_element`의 앱 단추(`caption_config::app_buttons`)는 그 창 제목 막대의 오른쪽 끝에 같은 글리프·tooltip·접근성
    //    이름·동작·켬 상태의 단추로 선다 (`NSTitlebarAccessoryViewController`). `borderless`면 앱이 caption 전체를 그린다.
    //  - 메뉴 막대는 host가 세운다: 앱(가리기·기타 가리기·모두 보기·종료), 편집, 윈도우(닫기·최소화·확대/축소와 시스템의 창 목록)다.
    //    닫기와 최소화, 확대/축소는 키 창의 것이고, 할 수 없는 창(닫기를 주지 않은 보조 창의 닫기, 소유된 보조 창의 최소화,
    //    전체 화면 창의 최소화와 확대/축소)이면 꺼진다. 닫기는 닫기 단추와 같아 주 창의 닫힘 훅을 거친다. 글은
    //    `set_text_languages`의 언어를 따르고 정하지 않았으면 OS 언어다. 가리기와 최소화는 닫힘 훅을 부르지 않는다.
    //    `application_config::standard_menu_items`가 거짓이면 종료와 편집 메뉴만 세운다. 메뉴의 단축키가 아닌
    //    Command·Control 조합은 앱과 tree가 먼저 받고, 아무도 갖지 않으면 메뉴와 시스템에 간다.
    //  - 크기와 배율은 창 내용 영역의 것을 `app_delegate::make_metrics_message`로 알린다. 배율은 창이 놓인 화면의
    //    `backingScaleFactor`다. 다른 배율의 화면으로 옮기면 다시 알린다.
    //  - 보조 창(`ui_frame::windows`)을 창으로 세운다. 소유된 창은 주 창 위에 뜨는 판(`NSPanel`)이고 앱이 뒤로 가면 함께 숨는다.
    //    `independent`는 보통 창이다. 닫기 단추는 `ui_window::close`를, 크기·배율은 `metrics`를, 자리는 `placement`를 낸다.
    //    `main_hidden`은 주 창과 소유된 창을 숨긴다.
    //  - 화면 좌표(`screen_point`, `window_placement`, `window_screen_anchor`)는 주 화면 왼쪽 위가 원점이고 아래로 늘며,
    //    점에 주 화면의 배율을 곱한 픽셀이다.
    //  - frame의 popup은 popup마다 테두리 없는 판(`NSPanel`)으로 앵커 표면 곁에 선다. 자리는 앵커 기준 그대로 화면에 서고 창 밖으로도
    //    나간다. 판은 앵커 창의 자식 창이라 함께 움직이고, 앱을 활성화하거나 키 창을 빼앗지 않는다 (popup-overlay-design.md의 macOS 갈래).
    //  - frame의 웹뷰(`ui_frame::webviews`)는 WKWebView로 그 앵커 창(주 창·보조 창·도킹 표면)의 자리표 자리에 선다
    //    (webview-composition-design.md의 macOS 갈래).
    //  - 도킹 표면(`ui_frame::docked_surfaces`)은 테두리 없고 활성화되지 않는 판이다. 자리는 모니터 목록으로 푼다.
    //  - 마우스·트랙패드·키보드 입력을 옮긴다. Command가 주 단축키(`key_chord::control`의 자리), Option이 낱말 이동이다.
    //    텍스트 칸에 초점이 서면 입력기(한글 조합 등)가 붙는다.
    //  - 클립보드는 일반 붙여넣기 판(NSPasteboard)의 글·HTML·그림·파일이다. 파일 대화 상자는 sheet, OS 끌어 놓기는 창 view가 받는다.
    //  - delegate가 `window_delegate`도 구현했으면 Windows와 같은 훅을 부른다: 주 창 배치·배경 효과·작업 표시줄(Dock)·
    //    점프 목록(Dock 메뉴)·트레이(메뉴 막대 상태 항목)·전역 단축키의 보고, 파일 놓기의 물러섬, 둘째 인스턴스의 인자,
    //    네이티브 창(`NSWindow*`)의 생성·frame·소멸.
    //  - 시스템의 밝은·어두운 모양과 강조색, 대비·움직임·투명도 줄이기 설정을 따른다.
    //  - 창의 닫기 단추와 Command+Q는 앱이 frame에 실은 닫힘 훅(`ui_frame::close`)을 먼저 부른다. 훅이 없으면
    //    (또는 `ui_command::application_exit`이면) `app_host::shutdown`이 종료 신호를 돌린 뒤 창이 사라지고 이 함수가 돌아온다.
    //  - 로그아웃·재시작·시스템 종료는 훅을 거치지 않고 끝낸다. `app_host::shutdown`까지 마친 뒤 AppKit이 프로세스를 끝내므로 이
    //    함수는 **돌아오지 않고**, `main`의 남은 코드와 지역 객체의 소멸자도 돌지 않는다. 저장은 종료 메시지
    //    (`logic_driver::make_close_message`)에서 한다. 이 함수가 돌아온 뒤에 하던 저장은 세션 종료에서 일어나지 않는다.
    //    45초 안에 끝나지 않으면 macOS가 세션 종료를 그만둔다. 배경 프로세스는 기다려 주지 않으므로, Dock에 서지 않는
    //    앱(`activation_policy::accessory`)은 바뀔 때마다 저장해 두는 쪽이 안전하다.
    //  - 실행 중 실패는 `app_delegate::on_runtime_failure`로 알린다. 앱이 받지 않은 치명적인 실패는 알림 창(NSAlert)으로 보인 뒤
    //    닫힘 훅 없이 끝낸다. 창 크기를 끌거나 메뉴·modal 창이 떠 있는 동안은 그것이 끝난 뒤에 알린다 (macos-window-design.md).
    // 반환값은 0이면 정상 종료, 1이면 시작에 실패했거나 치명적인 실행 중 실패로 끝난 것이다.
    int run_application(const application_config& config, const application_environment& environment);

    // 기본 매핑의 시스템 커서다 (`NSCursor*`, 맨 포인터). 앱 정의 모양을 시스템 모양으로 보일 때 `resolve_cursor`에서 쓴다.
    [[nodiscard]] void* system_cursor(ui_cursor cursor) noexcept;

    // 명령 줄 인자를 UTF-8 목록으로 옮긴다. Windows의 `win32::command_line_arguments`와 같이 첫 항목이 실행 파일(`argv[0]`)이다.
    [[nodiscard]] std::vector<std::u8string> command_line_arguments(int argc, const char* const* argv);
}

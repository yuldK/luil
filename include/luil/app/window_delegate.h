#pragma once

// 데스크톱 창의 값과 보고, 그리고 UI thread 훅이다. Windows host와 macOS host가 함께 쓰므로 네임스페이스는 `luil`이다.
// 창을 만들고 돌리는 Win32 조립(`win32::window_config`, `win32::run_application_window`)은 `luil/win32/win32_window.h`다.

#include "luil/app/app_delegate.h"
#include "luil/app/app_host.h"
#include "luil/app/platform_services.h"
#include "luil/ui/app_message.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace luil {
    // 창이 처음 뜰 화면 자리다.
    //
    // **물리 픽셀**이고 가상 화면 좌표다 — 왼쪽·위에 놓인 모니터에서는 음수다.
    // 크기(`initial_width`·`initial_height`)가 논리 96 DPI인 것과 단위가 다른데,
    // 그 비대칭이 이 타입의 요점이다.
    //  - 크기는 "얼마나 크게"라 어느 모니터에 뜨는지 알아야 배율을 곱할 수 있고,
    //    그래서 창을 만든 뒤 그 모니터의 배율로 다시 잡는다.
    //  - 자리는 "어느 점에"라 배율을 곱할 대상이 없다. 곱하면 오히려 사용자가
    //    가리킨 그 점이 아닌 곳으로 간다.
    //  - 그 자리에서 창이 모니터의 작업 영역을 벗어나면 안으로 민다. 처음 크기가 작업 영역보다 크면 작업 영역으로 줄인다.
    struct window_position
    {
        int x { 0 };
        int y { 0 };
    };

    // "x,y"를 창 자리로 읽는다 (십진 정수 둘, 음수 가능).
    // 숫자가 아니거나 쉼표가 없으면 빈 값이다.
    //  - 예제 셋이 `--position=` 인자를 같은 방식으로 읽으므로 식이 세 벌이 되지
    //    않게 여기 둔다 (`parse_renderer_mode`와 같은 자리).
    //  - 아래 `placement_in_screen_range`와 함께 Windows·macOS·iOS에 몸이 있다. 값만 다루는 함수라 창 배치가 없는 iOS에서도
    //    답은 같다. Android에는 몸이 없어 부르면 링크되지 않는다.
    [[nodiscard]] std::optional<window_position> parse_window_position(std::u8string_view text) noexcept;

    // 배치의 좌표에 크기를 더한 끝(오른쪽·아래)이 32-bit 화면 좌표 범위 안인가다.
    // `window_placement::valid()`는 크기가 양수인 것만 보므로, 손상된 저장값이
    // 화면 사각형의 int 덧셈에서 넘치는 것은 적용하는 쪽이 이것으로 먼저 거른다.
    [[nodiscard]] bool placement_in_screen_range(const window_placement& placement) noexcept;

    // 주 창의 그림을 화면에 내는 방식이다 (docs/layered-presentation-design.md).
    enum class window_presentation
    {
        // 렌더러가 창에 그리고 창 크기는 OS가 바로 바꾼다. 지금까지의 방식이다.
        //  - 위·왼쪽 끝이 움직이는 크기 변경에서 한 합성 동안 이전 frame이 새 창의 왼쪽 위에 붙어 보인다.
        //    아래·오른쪽에 붙은 내용(아래 캡션 등)이 그 한 frame 동안 제자리를 벗어난다.
        standard,
        // 레이어드 창(`WS_EX_LAYERED`)에 `UpdateLayeredWindow`로 낸다.
        // 크기가 바뀌는 배치는 새 크기로 배치한 tree가 올 때까지 미뤘다가 그 frame과 **같은 호출로** 위치·크기를
        // 함께 넘긴다. 사용자의 테두리 끌기·최대화·배율 변경·앱의 배치 요청이 모두 이 길을 지난다.
        //  - CPU 렌더러만 쓴다. `renderer`가 `direct3d`·`gpu`면 창이 시작하지 않는다(시작 실패로 알린다).
        //    `automatic`은 CPU다.
        //  - 웹뷰는 설 자리가 없다 (CPU 렌더러와 같다 — 자리표가 placeholder를 그린다).
        //  - 배경 효과(`ui_frame::backdrop`)는 acrylic만 선다. mica는 `backdrop_status::unsupported_presentation`이다.
        //  - 주 창만 이 방식이다. 보조 창과 popup은 `standard`로 남는다 (배경 효과도 표준 표시의 길로 선다).
        //  - 크기 변경은 앱이 새 tree를 낼 때까지 한두 frame 늦게 따라온다. 앱이 정해진 시간 안에 tree를 내지
        //    않으면 가진 tree로 내고 넘어간다.
        layered,
    };

    // 표면 하나의 배경 효과가 지금 어떤 상태인가다 (docs/backdrop-design.md).
    enum class backdrop_status
    {
        // 효과를 고르지 않았다 (`window_backdrop::none`).
        off,
        // 고른 효과가 섰다.
        applied,
        // 이 표시 방식·표면이 그 효과를 세울 수 없다. 레이어드 표시와 활성화되지 않는 표면(popup)은 acrylic만 선다.
        unsupported_presentation,
        // 이 Windows에 그 효과가 없다 (시스템 배경 효과는 Windows 11 22H2부터다).
        unsupported_system,
        // 사용자가 OS 설정에서 투명 효과를 껐다.
        transparency_disabled,
        // 고대비다. 효과를 깔면 사용자가 맞춘 대비가 무너진다.
        high_contrast,
        // 원격 데스크톱이다. 원격 세션은 DWM 효과를 그리지 않는다.
        remote_session,
    };

    // 배경 효과 상태 보고다. 표면마다 상태가 바뀔 때 한 번 알린다.
    //  - 주 창과 보조 창이 알린다. popup은 알리지 않는다 — 수명이 짧고, popup만의 까닭(mica는
    //    `unsupported_presentation`)은 값으로 정해져 있으며, OS 사정(투명 효과·고대비·원격)은 주 창 보고가 같이 말한다.
    //  - 보조 창은 효과를 고른 적이 없으면(처음부터 `none`) 알리지 않는다. 창을 다시 만들면 처음부터 다시 알린다.
    struct backdrop_report
    {
        // 앱이 frame에 실은 효과다.
        window_backdrop requested { window_backdrop::none };
        backdrop_status status { backdrop_status::off };
        // 표면 id다. 비어 있으면 주 창, 아니면 보조 창(`ui_window::id`)이다.
        //  - 뒤에 둔 것은 주 창만 알리던 때의 `{ requested, status }` 초기화가 그대로 주 창을 뜻하게 하려는 것이다.
        std::u8string surface {};

        [[nodiscard]] bool operator==(const backdrop_report&) const = default;
    };

    // 작업 표시줄 단추에 앱의 요청이 닿은 정도다 (docs/taskbar-design.md).
    enum class taskbar_status
    {
        // 요청이 기본값이다. 셸에 걸린 것이 없다.
        off,
        // 요청이 있으나 단추가 아직 없다 (단추가 설 때까지, 주 창이 숨은 동안).
        waiting,
        // 셸 호출이 모두 성공했다.
        applied,
        // 셸 개체(`ITaskbarList3`)를 만들지 못했다.
        unavailable,
        // 셸 호출이 실패했다. `error`가 그 까닭이다.
        failed,
    };

    // 작업 표시줄 단추 하나의 상태 보고다. 단추마다 상태가 바뀔 때 한 번 알린다.
    //  - 주 창과 독립 창(`ui_window::independent`)이 알린다. 소유된 창은 단추가 없어 알리지 않는다.
    //  - 요청이 기본값이던 단추는 알리지 않는다. 창을 다시 만들면 처음부터 다시 알린다.
    //  - 셸에는 읽는 길이 없어 `applied`는 호출이 오류 없이 끝났다는 뜻이다. 단추에 실제로 보이는 모양은 사람이 본다.
    struct taskbar_report
    {
        // 표면 id다. 비어 있으면 주 창, 아니면 독립 창(`ui_window::id`)이다.
        std::u8string surface {};
        taskbar_status status { taskbar_status::off };
        // `failed`일 때 첫 실패의 영문 진단이다 (HRESULT가 붙는다). 그 밖에는 비었다.
        std::u8string error {};

        [[nodiscard]] bool operator==(const taskbar_report&) const = default;
    };

    // 점프 목록(`taskbar_request::jump_list`)에 앱의 요청이 닿은 정도다 (docs/jump-list-design.md).
    enum class jump_list_status
    {
        // 작업 목록을 지었다.
        applied,
        // 이 앱의 목록을 지웠다.
        removed,
        // 셸 개체(`ICustomDestinationList`)를 만들지 못했다.
        unavailable,
        // 요청이 규칙 밖이거나 셸 호출이 실패했다. `error`가 그 까닭이다.
        failed,
    };

    // 점프 목록의 보고다. 셸에 낸 일(짓기·지우기)마다 한 번 알린다. 요청이 비어 있거나 바뀌지 않았으면 알리지 않는다.
    //  - 셸에는 읽는 길이 없어 `applied`는 호출이 오류 없이 끝났다는 뜻이다. 목록에 실제로 보이는 모양은 사람이 본다.
    struct jump_list_report
    {
        jump_list_status status { jump_list_status::applied };
        // 지은 작업 수다. 지웠거나 실패했으면 0이다. 셸은 자리가 모자라면 덜 보인다.
        std::size_t tasks { 0 };
        // `failed`·`unavailable`일 때의 영문 진단이다 (HRESULT가 붙는다). 그 밖에는 비었다.
        std::u8string error {};

        [[nodiscard]] bool operator==(const jump_list_report&) const = default;
    };

    // 알림 영역 아이콘(`ui_frame::tray`)에 앱의 요청이 닿은 정도다 (docs/tray-icon-design.md).
    enum class tray_status
    {
        // 요청이 없다. 셸에 걸린 것이 없다.
        off,
        // 요청이 있으나 셸이 받지 않았다 (탐색기가 아직 없다). `TaskbarCreated`를 기다린다.
        waiting,
        // 아이콘이 섰다. Windows 11은 넘침 칸에 숨어 있을 수 있다.
        shown,
        // 셸 호출이나 그림 변환이 실패했거나 툴팁이 올바른 UTF-8이 아니다. `error`가 그 까닭이다.
        failed,
    };

    // 알림 영역 아이콘의 상태 보고다. 상태가 바뀔 때 한 번 알린다.
    //  - 셸에는 읽는 길이 없어 `shown`은 호출이 오류 없이 끝났다는 뜻이다. 알림 영역에 실제로 보이는 모양은 사람이 본다.
    //  - 실패는 다음 셸 호출(요청 변화나 탐색기 재시작)까지 남는다. 같은 요청으로 다시 하지 않는다.
    struct tray_report
    {
        tray_status status { tray_status::off };
        // `failed`일 때 첫 실패의 영문 진단이다. 그 밖에는 비었다.
        std::u8string error {};

        [[nodiscard]] bool operator==(const tray_report&) const = default;
    };

    // 전역 단축키(`ui_frame::hotkeys`) 하나를 걸어 본 결과다 (docs/global-hotkey-design.md).
    enum class hotkey_status
    {
        // 걸렸다. 같은 요청이 이어지는 동안 눌림이 `global_hotkey::pressed`로 온다.
        registered,
        // 다른 프로그램이나 같은 목록의 앞 항목이 이미 쓰는 조합이다 (`ERROR_HOTKEY_ALREADY_REGISTERED`).
        conflict,
        // OS가 예약한 조합이다 (`system_reserved_chord`와 F12). OS를 부르지 않고 걸렀다.
        reserved,
        // 글자·이동·편집 키는 Ctrl이나 Alt와 함께여야 한다. 수정자 없이 걸면 그 키가 시스템 전체에서 앱으로만 간다.
        needs_modifier,
        // 키가 없거나 Win32 가상 키로 옮길 수 없다 (`key_code::none`, 수정자 키, 휴대폰 키).
        invalid_key,
        // id가 비었거나 앞 항목과 겹친다.
        invalid_id,
        // 그 밖의 OS 실패다. `error`에 까닭이 있다.
        failed,
    };

    // 전역 단축키 하나의 시도 결과다. 항목마다 결과가 바뀔 때 한 번 알린다.
    //  - 처음 건 시도, 조합을 바꾼 시도, 다시 걸어 결과가 달라진 때다. 목록에서 뺀 항목은 알리지 않는다.
    //  - `conflict`와 `failed`는 요청이 같으면 frame마다 다시 걸지 않는다. 주 창이 활성화될 때 한 번 다시 건다.
    struct hotkey_report
    {
        // 결과가 가리키는 `global_hotkey::id`다. `invalid_id`가 빈 id를 알릴 때는 비었다.
        std::u8string id {};
        hotkey_status status { hotkey_status::registered };
        // `failed`일 때의 영문 진단이다. 그 밖에는 비었다.
        std::u8string error {};

        [[nodiscard]] bool operator==(const hotkey_report&) const = default;
    };

    // 앱이 UI thread에 꽂는 훅이다.
    // 플랫폼을 가리지 않는 훅(시작, 앱 UI 명령, 크기·배율, 수명 주기)은 `app_delegate`에 있고,
    // 여기는 데스크톱 창만 갖는 것(배치, 파일 드롭)을 더한다.
    //  - Windows host는 `win32::window_environment::delegate`로 받는다. macOS host는 받은 `app_delegate`가 이것을 구현했으면
    //    여기의 훅도 부른다.
    //  - Android·iOS host는 `app_delegate`의 훅만 부른다. 이것을 구현한 앱 delegate를 그대로 넘길 수 있다.
    // 모든 메서드는 UI thread에서 불리고 기본 구현은 "아무 일도 하지 않음"이다.
    class window_delegate : public app_delegate
    {
    public:
        // 주 창의 네이티브 표면을 앱이 소유할 자리다 (media_player). HWND(macOS는 `NSWindow*`)를 void*로 받으며 보관은 UI thread만 한다.
        // on_started 앞에 한 번 오고, on_native_window_destroying에서 반드시 놓는다.
        // 던지면 `on_started`와 같이 예외가 `run_application…`을 부른 쪽으로 나간다.
        virtual void on_native_window_created(app_host& host, void* window)
        {
            static_cast<void>(host);
            static_cast<void>(window);
        }
        // 새 frame을 UI thread가 반영한다. 게시된 tree는 읽기만 하고 native 자식 창의 자리·가시성만 맞춘다.
        virtual void on_native_frame(app_host& host, const ui_frame& frame)
        {
            static_cast<void>(host);
            static_cast<void>(frame);
        }
        // host의 shutdown 앞에 한 번 온다. worker callback의 배달과 native 자식 창을 여기서 끝낸다.
        virtual void on_native_window_destroying(app_host& host)
        {
            static_cast<void>(host);
        }

        // 끌기 끝과 끌기 밖의 이동·크기 변경, 전체 화면 전환, 종료 직전의 배치를 보고한다.
        // 빈 메시지는 게시하지 않는다.
        [[nodiscard]] virtual app_message make_window_placement_message(const window_placement& placement)
        {
            static_cast<void>(placement);
            return {};
        }

        // 사용자가 caption을 잡고 주 창을 끄는 동안, 창이 갈 자리를 앱이 고친다 (Win32 `WM_MOVING`의 자리).
        // `bounds`는 이번 포인터 이동으로 창 바깥 사각형이 갈 자리다. 고쳐 두면 창이 그 자리로 간다. 크기는 바꾸지 않는다
        // (너비·높이를 바꾸면 왼쪽 위만 쓴다).
        //  - 화면 작업 영역 안으로 맞추기(`ui_frame::displays`의 `work_area`), 머릿줄의 자리를 기준으로 한 끌기 같은 데 쓴다.
        //  - 끌기의 포인터 이동마다 UI thread에서 불린다. 곧 돌아와야 하고, 메시지를 게시하지 않는다 (배치는 끌기 끝에 한 번 알린다).
        //  - Win32 host는 주 창의 `WM_MOVING`에서 부른다 (caption 끌기와 시스템 메뉴의 "이동"). 좌표는 화면 좌표의 물리 픽셀이다.
        //  - macOS host는 테두리 없는 주 창(`macos::application_config::borderless`)의 caption 끌기에서 부른다. 좌표는 그 host의
        //    화면 좌표 약속(주 화면 왼쪽 위 원점, 점 × 주 화면 배율)이다.
        //  - 던진 호출은 버리고 그 걸음은 처음에 건넨 자리를 쓴다. 던지기 전에 고친 `bounds`도 버린다.
        virtual void on_window_moving(app_host& host, screen_rect& bounds)
        {
            static_cast<void>(host);
            static_cast<void>(bounds);
        }

        // 주 창이나 보조 창의 배경 효과 상태가 바뀌었다 (앱이 고른 효과가 바뀌었거나, OS 설정·고대비가 바뀌었다).
        // 어느 표면인지는 `report.surface`다. 빈 메시지는 게시하지 않는다. 설정 화면이 "이 표시 방식에서는 mica를 쓸 수
        // 없다" 같은 까닭을 보일 때 쓴다.
        [[nodiscard]] virtual app_message make_backdrop_message(const backdrop_report& report)
        {
            static_cast<void>(report);
            return {};
        }

        // 주 창이나 독립 창의 작업 표시줄 단추 상태가 바뀌었다 (`make_backdrop_message`와 같은 모양이다).
        // 어느 창인지는 `report.surface`다. 빈 메시지는 게시하지 않는다. 앱이 "셸이 요청을 받았는가"를 화면에 보일 때 쓴다.
        [[nodiscard]] virtual app_message make_taskbar_message(const taskbar_report& report)
        {
            static_cast<void>(report);
            return {};
        }

        // 점프 목록을 셸에 냈다 (짓기·지우기마다 한 번). 빈 메시지는 게시하지 않는다. UI thread에서 불린다.
        [[nodiscard]] virtual app_message make_jump_list_message(const jump_list_report& report)
        {
            static_cast<void>(report);
            return {};
        }

        // 드롭된 파일 경로다 (절대 경로 아님 — 셸이 준 그대로).
        // true면 소비했다는 뜻이라 다음 파일을 보지 않는다.
        //  - 수락한 drop 대상 element가 없는 드롭의 물러섬이다.
        //    자리가 뜻을 갖는 드롭은 element의 `drop_target`이 좌표와 함께 받는다.
        [[nodiscard]] virtual bool on_file_dropped(app_host& host, const std::u8string& path)
        {
            static_cast<void>(host);
            static_cast<void>(path);
            return false;
        }

        // 같은 이름의 둘째 인스턴스가 보낸 인자와 작업 폴더다 (`single_instance::send_to_primary`,
        // docs/single-instance-args-design.md). `win32::window_environment::instance`를 단 첫째의 주 창이 받는다.
        // true면 앱이 받았다는 뜻이고 보낸 쪽은 `ok`를 본다. false는 보낸 쪽의 `failed`다.
        //  - UI thread의 주 창 프로시저 안에서 불린다. 보낸 쪽이 끝나기를 기다리므로 곧 돌아와야 한다:
        //    `host.post_app_message_ticketed`로 게시하고 표가 0이 아닌지를 답한다. 대화 상자나 막는 호출을 하지 않는다.
        //  - 던진 예외는 삼키고 false로 본다.
        //  - 인자는 명령 줄과 같이 믿을 수 없는 입력이다. 파일 연결이나 URL 프로토콜로 뜬 둘째의 인자는 문서와 웹 링크에서 온다.
        //  - 콜백 뒤 보낸 쪽이 `activate`를 켰고 주 창이 보이면 라이브러리가 주 창을 앞으로 세운다 (최소화는 되살린다).
        //    답이 true든 false든 같다.
        [[nodiscard]] virtual bool on_instance_arguments(app_host& host, const instance_arguments& arguments)
        {
            static_cast<void>(host);
            static_cast<void>(arguments);
            return false;
        }

        // 알림 영역 아이콘의 상태가 바뀌었다 (`make_taskbar_message`와 같은 모양이다). 빈 메시지는 게시하지 않는다.
        // 아이콘의 사건(누름·메뉴)은 여기가 아니라 `tray_icon::activate`로 온다.
        [[nodiscard]] virtual app_message make_tray_message(const tray_report& report)
        {
            static_cast<void>(report);
            return {};
        }

        // 전역 단축키 하나를 걸어 본 결과가 정해졌다 (`make_tray_message`와 같은 모양이다). 빈 메시지는 게시하지 않는다.
        // 항목마다 한 번씩 불린다. 눌림은 여기가 아니라 `global_hotkey::pressed`로 온다.
        [[nodiscard]] virtual app_message make_hotkey_message(const hotkey_report& report)
        {
            static_cast<void>(report);
            return {};
        }
    };
}

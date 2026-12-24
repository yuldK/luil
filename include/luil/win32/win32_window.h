#pragma once

#include "luil/app/app_delegate.h"
#include "luil/app/platform_services.h"
#include "luil/app/renderer_policy.h"
#include "luil/ui/caption_element.h"
#include "luil/ui/ui_events.h"
#include "luil/ui/ui_interaction.h"
// 이 헤더만 include한 소비자가 `luil::win32::app_host` 같은 옛 이름을 그대로 쓰도록
// 별칭 헤더를 들인다 (luil/win32/app_host.h).
#include "luil/win32/app_host.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace luil::win32 {
    // platform 커서의 불투명 핸들이다.
    // 값은 Win32 HCURSOR지만 공개 API는 그 타입을 드러내지 않는다.
    // 아래 load_* 도우미로만 만들며, 빈 핸들은 기본 매핑으로 물러선다.
    struct cursor_handle
    {
        void* value { nullptr };

        [[nodiscard]] explicit operator bool() const noexcept
        {
            return value != nullptr;
        }
    };

    // 시스템 표준 커서다.
    // `ui_cursor`의 기본 매핑에 없는 모양을 앱 정의 커서로 쓸 때 고른다.
    enum class system_cursor
    {
        arrow,
        hand,
        text,
        wait,
        not_allowed,
        resize_horizontal,
        resize_vertical,
        resize_all,
        cross,
        help,
    };

    // 시스템 표준 커서를 읽는다.
    // 실패하면 빈 핸들이다 (기본 매핑으로 물러선다).
    [[nodiscard]] cursor_handle load_system_cursor(system_cursor cursor) noexcept;

    // 실행 파일 resource의 커서를 읽는다.
    // 실패하면 빈 핸들이다.
    [[nodiscard]] cursor_handle load_cursor_resource(int resource_id) noexcept;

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
    [[nodiscard]] std::optional<window_position> parse_window_position(std::u8string_view text) noexcept;

    // 배치의 좌표에 크기를 더한 끝(오른쪽·아래)이 32-bit 화면 좌표 범위 안인가다.
    // `window_placement::valid()`는 크기가 양수인 것만 보므로, 손상된 저장값이
    // 화면 사각형의 int 덧셈에서 넘치는 것은 적용하는 쪽이 이것으로 먼저 거른다.
    [[nodiscard]] bool placement_in_screen_range(const window_placement& placement) noexcept;

    // 시작에 실패했을 때(리소스 검증·창 생성) 사용자에게 내는 메시지 상자다.
    // 창도 delegate도 서기 전이라 값으로 받는다.
    //  - `title`이 비어 있으면 "luil startup error"다.
    //  - `preface`가 비어 있지 않으면 진단 글 앞에 한 문단으로 둔다 — 앱 이름으로
    //    "…을 시작할 수 없습니다" 같은 안내를 쓰는 자리다. 진단 글은 그대로 뒤따른다.
    // 디버거 출력(`OutputDebugString`)은 언제나 진단 글만이며, smoke test에서는
    // 상자를 띄우지 않는다.
    struct startup_error_config
    {
        std::u8string title {};
        std::u8string preface {};
    };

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

    // 앱 식별(AUMID)이다 (docs/os-notification-design.md). OS 알림(`show_notification`)이 이것으로 선다.
    //  - id가 있으면 `run_application_window`가 창보다 먼저 프로세스에 AUMID를 걸고(`SetCurrentProcessExplicitAppUserModelID`)
    //    `HKCU\Software\Classes\AppUserModelId\<id>`에 표시 이름·아이콘을 쓴다. 바로가기와 설치기가 없어도 빌드 폴더의
    //    실행 파일이 알림을 올린다.
    //  - 이 프로세스의 창은 모두 이 id로 작업 표시줄에 묶인다. 식별 없이 고정한 옛 단추와는 갈려 사용자가 다시 고정한다.
    //  - 라이브러리는 항목을 스스로 지우지 않는다. 앱이 꺼진 뒤에도 알림 센터의 알림이 앱을 가리켜야 해서다.
    //    지우는 것은 앱의 제거 길이다 (`unregister_app_identity`).
    struct app_identity
    {
        // AUMID다. 비면 앱 식별을 세우지 않는다. 128자(UTF-16) 이하, 공백·제어 문자·백슬래시 없음, `회사.제품` 꼴을 권한다.
        //  - 규칙 밖이면 창이 시작하지 않는다 (시작 실패로 알린다).
        std::u8string id {};
        // 알림에 보이는 앱 이름이다. 비면 `caption.title`이다.
        std::u8string display_name {};
        // 앱 아이콘 파일(.png·.ico)의 절대 경로다. 비면 적지 않는다. 실행 파일 리소스는 가리킬 수 없다.
        std::u8string icon_path {};
        // 꺼진 앱도 알림 클릭으로 띄운다 (COM 활성화기, 결정 4).
        //  - 참이면 `CustomActivator`와 `HKCU\Software\Classes\CLSID\{clsid}\LocalServer32`(`"<실행 파일>" -luil-notification`)를
        //    쓰고, 주 창이 서면 그 CLSID의 클래스 개체를 건다. CLSID는 id에서 이름 기반 UUID(v5)로 짓는다.
        //  - 꺼진 앱의 알림을 누르면 COM이 그 명령 줄로 앱을 띄운다. 앱은 `notification_launch`로 그 실행을 알아본다.
        //  - 거짓이면 떠 있는 동안의 눌림만 받고, 창을 거둘 때 이 앱의 알림을 거둔다.
        bool activator { true };
    };

    // 앱 식별의 레지스트리 항목을 지운다. 앱의 제거 길에서 부른다. 없으면 `not_found`, id가 규칙 밖이면 `failed`다.
    //  - 알림 센터에 남은 알림은 거두지 않는다. 먼저 `close_all_notifications`를 부른다.
    [[nodiscard]] platform_result unregister_app_identity(std::u8string_view id);

    // accent acrylic(레이어드 창·popup의 배경 효과)을 거는 값이다 (docs/backdrop-design.md).
    // 비공개 `SetWindowCompositionAttribute`의 `ACCENT_POLICY`를 그대로 옮긴 것이라 뜻이 OS 판마다 다를 수 있다.
    // 기본값이 지금까지의 모습이다. 앱이 실측으로 고른 값을 넣는다.
    struct acrylic_accent_style
    {
        // `AccentFlags`다. 0은 색 막을 쓰지 않고, 2는 색 막(`dark_tint`·`light_tint`)을 쓴다.
        //  - 2에서 색 막의 알파가 낮으면 판이 어두워진다 (0x10 이하에서 거의 검다 — 실측).
        std::uint32_t flags { 0 };
        // 색 막이다 (`GradientColor`, 0xAABBGGRR). 표면 바탕이 어두우면 `dark_tint`, 밝으면 `light_tint`다.
        std::uint32_t dark_tint { 0x40202020u };
        std::uint32_t light_tint { 0x40f3f3f3u };

        [[nodiscard]] bool operator==(const acrylic_accent_style&) const noexcept = default;
    };

    // 창의 겉모습과 정책이다.
    // 값만 바꾸면 되도록 한곳에 모아 둔다 (단위를 별도로 적지 않은 크기는 논리 96 DPI 기준 px).
    struct window_config
    {
        std::wstring class_name { L"Luil.Window" };
        // caption의 제목·아이콘·툴팁이다.
        // Win32 창 제목도 title에서 만든다.
        caption_config caption {};
        int initial_width { 1280 };
        int initial_height { 720 };
        // 비어 있으면 OS가 자리를 정한다 (`CW_USEDEFAULT`) — 지금까지의 동작이다.
        //  - 없음을 말하는 법은 이 `optional` 하나다. x·y를 따로 optional로 두면
        //    "x만 정한 창"이라는 불가능한 조합이 생긴다.
        std::optional<window_position> initial_position {};
        // 사용자가 이보다 작게 줄일 수 없는 client 영역 크기다.
        int minimum_client_width { 480 };
        int minimum_client_height { 320 };
        // 창 가장자리에서 크기 조절로 잡히는 두께다.
        // 좁을수록 가장자리에 붙은 UI(스크롤 막대)를 잡기 쉽다.
        // 모서리는 가장자리보다 넓게 두어야 잡기 쉽다.
        int resize_border_thickness { 4 };
        int resize_corner_thickness { 10 };
        // 실행 파일 resource의 창 아이콘 id다.
        // 0이면 시스템 기본 아이콘이다.
        int icon_resource { 0 };
        renderer_mode renderer { renderer_mode::automatic };
        // 주 창의 표시 방식이다. 기본값은 지금까지의 방식이다.
        window_presentation presentation { window_presentation::standard };
        // 레이어드 창에서 알파 0인 픽셀이 마우스를 뒤 창으로 통과시키게 둔다 (`layered` 전용).
        //  - 레이어드 창은 알파 0인 픽셀을 마우스 판정에서 투명하게 본다. 이 값이 거짓(기본값)이면 그린 바탕이
        //    알파 0인 frame에서 알파 0 픽셀을 1로 올려 낸다 — 창 안의 빈 자리 클릭이 창에 온다.
        //  - 바탕 알파가 0이 아닌 테마(기본 테마, 배경 효과의 옅은 바탕)에서는 알파 0 픽셀이 없어 어느 쪽이든 같다.
        bool layered_click_through { false };
        // accent acrylic을 거는 값이다 (`acrylic_accent_style`). 레이어드 주 창과 popup의 `acrylic`이 이 길로 선다.
        //  - 시작할 때 정하고 실행 중에는 바꾸지 않는다.
        acrylic_accent_style acrylic_accent {};
        // 설정 > 접근성 > 텍스트 크기를 글자 크기에 싣는가다 (docs/concepts/fonts.md).
        //  - 끄면 앱의 글자 크기가 설정과 상관없이 그대로다. 고정 높이로 지은 화면을 아직 옮기지 못한 앱의 물러설 자리다.
        //  - 시작할 때 정하고 실행 중에는 바꾸지 않는다.
        bool follow_text_scale { true };
        // Direct3D를 **만들 때** 실패시킨다. 그러면 스왑체인이 아예 없는 채로
        // 처음부터 CPU로 시작한다.
        bool simulate_direct3d_failure { false };
        // Direct3D를 **성공적으로 그린 뒤** 실패시킨다 (0이면 하지 않는다).
        // 이 frame 수만큼 그리고 나서 다음 `render`가 실패해 CPU로 물러선다.
        //
        // 위의 생성 시점 실패와 갈라 두는 이유: 두 경로가 화면에서 하는 일이
        // 다르다. 생성 시점 실패는 창이 제시에 붙기 전이라 CPU가 곧바로 그리지만,
        // 런타임 물러섬은 이미 제시에 붙은 창을 **놓고** 나서야 CPU가 화면에 닿는다.
        // 그 순서가 틀리면 오류 하나 없이 화면이 마지막 frame에 얼어붙으므로,
        // 재현할 길이 있어야 한다.
        int simulate_direct3d_loss_after_frames { 0 };
        // 한 frame만 그리고 끝낸다 (renderer smoke test).
        // host를 조립하지 않는다.
        // 위의 런타임 손실을 주입하면 그 손실이 실제로 오는 frame까지 그린다.
        bool smoke_test { false };
        // 시작 실패 메시지 상자의 제목과 앞글이다.
        startup_error_config startup_error {};
        // 주 창·보조 창·도킹 표면이 OS 파일 끌기를 받는다 (표면마다 IDropTarget 하나). popup은 받지 않는다.
        // 놓인 자리의 drop 대상 element가 받고, 없으면 delegate의
        // `on_file_dropped`가 본다 (os-dragdrop-design.md).
        //  - 웹뷰 자리의 끌기는 파일이 아닌 것까지 페이지가 받고 drop 대상 element와 `on_file_dropped`에는 오지 않는다
        //    (webview-composition-design.md).
        //  - 끄면 웹뷰의 페이지도 끌기를 받지 않는다. 파일을 끌어다 올리는 페이지를 쓰는 application은 켠다.
        bool accept_file_drop { false };
        // `ui_cursor`를 실제 커서로 옮긴다.
        // 비어 있으면 라이브러리의 기본 매핑(시스템 커서)을 쓴다.
        // 앱이 정의한 모양(`application_cursor`)이나 자기 커서 리소스를 여기서 준다
        // (`load_system_cursor`·`load_cursor_resource`로 얻는다).
        //  - 빈 핸들을 돌려주면 그 값도 기본 매핑으로 물러선다.
        std::function<cursor_handle(ui_cursor)> resolve_cursor {};
        // 터치 몸짓의 시작 설정이다 (touch-pen-input-design.md).
        // 잘못된 값(`valid_touch_gesture_config`)이면 창이 시작하지 않고 시작 실패로 알린다.
        // 실행 중에는 `app_host::set_touch_gesture_config`로 바꾼다.
        touch_gesture_config touch {};
        // 저장 배치를 첫 표시·첫 frame 전에 적용한다. initial_position과 초기 논리 크기보다 우선한다.
        // x·y는 GetWindowPlacement로 보고한 작업 영역 좌표, 크기는 물리 픽셀이다.
        // 대상 모니터의 DPI로 최소 크기를 검사하며, 잘못된 값·화면 밖 배치는 전체를 무시한다.
        // 비어 있거나 무시된 배치는 기존 initial_position·initial_width·initial_height를 따른다.
        // STARTUPINFO의 비활성·최소화·숨김 실행 정책은 유지한다.
        std::optional<window_placement> initial_placement {};
        // 앱 식별이다. 비어 있으면 지금처럼 세우지 않고, OS 알림은 `unsupported`다.
        //  - smoke test(`smoke_test`)는 id를 검사만 하고 적용하지 않는다.
        app_identity identity {};
        // 화면 배율 재정의다. 0이면 시스템 배율(`GetDpiForWindow`)이다 (docs/scale-override-design.md).
        //  - 0.5..4 안의 값이면 모든 표면(주 창·보조 창·도킹 창·popup)이 시스템 배율 대신 `96 × 값`의 DPI로 그리고,
        //    `metrics` 메시지의 `scale`도 그 값이다. 모니터를 옮기거나 시스템 배율이 바뀌어도 그대로다.
        //  - 0이면 환경 변수 `LUIL_SCALE`("1.5" 또는 "150%")을 읽는다. 설정 값이 환경 변수보다 앞선다.
        //  - 문서 캡처·시각 검증·자동 test에서 시스템 설정을 바꾸지 않고 큰 배율의 모양을 보는 용도다.
        float scale_override { 0.0f };
        // 앱이 고르는 입력 설정이다 (F6 영역 순환, 초점을 쥔 요소가 사라질 때 할 일, 끌기 시작 거리 같은 것).
        // 시작할 때 정하고 실행 중에는 바꾸지 않는다. 두 번 누르기의 시간은 여기 없다. 사용자의 시스템 설정을 따른다.
        interaction_preferences interaction {};
    };

    // 앱이 UI thread에 꽂는 훅이다.
    // 플랫폼을 가리지 않는 훅(시작, 앱 UI 명령, 크기·배율, 수명 주기)은 `app_delegate`에 있고,
    // 여기는 데스크톱 창만 갖는 것(배치, 파일 드롭)을 더한다. Android host는 `app_delegate`를
    // 받으므로, 이것을 구현한 앱 delegate를 그대로 넘길 수 있다.
    // 모든 메서드는 UI thread에서 불리고 기본 구현은 "아무 일도 하지 않음"이다.
    class window_delegate : public app_delegate
    {
    public:
        // 주 창의 네이티브 표면을 앱이 소유할 자리다 (media_player). HWND(macOS는 `NSWindow*`)를 void*로 받으며 보관은 UI thread만 한다.
        // on_started 앞에 한 번 오고, on_native_window_destroying에서 반드시 놓는다.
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
        //  - 던진 호출은 버리고 그 걸음은 OS가 낸 자리를 쓴다 (Win32).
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
        // docs/single-instance-args-design.md). `window_environment::instance`를 단 첫째의 주 창이 받는다.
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

    // 창을 만들고 메시지 루프를 돈다.
    // driver가 null이면 smoke 모드처럼 host 없이 caption만 있는 화면을 그린다.
    // 반환값은 프로세스 종료 코드다.
    //  - 창을 세우지 못했거나 계속할 수 없는 실패로 끝났으면 1이다 (`app_delegate::on_runtime_failure`).
    //  - smoke에서 Direct3D가 없으면 77이다.
    //  - CTest의 SKIP_RETURN_CODE와 짝이다.
    struct window_environment
    {
        logic_driver* driver { nullptr };
        interaction_policy* policy { nullptr };
        window_delegate* delegate { nullptr };
        // 이 프로세스의 단일 인스턴스다. 첫째(`primary()`)이면 주 창이 같은 이름의 둘째가 보낸 인자를 받는다
        // (`window_delegate::on_instance_arguments`). 창보다 오래 살아야 한다.
        //  - 비었거나 둘째이거나 host가 없는 smoke 모드이거나 delegate가 없으면 받지 않는다. 보내는 쪽은 `not_found`를 본다.
        const single_instance* instance { nullptr };
        // 관리자 권한으로 도는 첫째가 낮은 권한 프로세스(일반 권한의 탐색기에서 연 파일)의 인자도 받는다 (UIPI를 연다).
        //  - 기본은 닫힘이다. 인자가 높은 권한 앱의 입력이 되므로 앱이 그 위험을 알고 켠다.
        //    닫힌 채 낮은 권한 둘째가 보내면 `send_to_primary`가 접근 거부로 `failed`다.
        //  - 샌드박스 안의 프로세스를 포함해 낮은 권한 프로세스가 인자를 먹일 수 있다.
        bool instance_from_lower_integrity { false };
    };

    // 실행 module은 라이브러리가 스스로 얻는다 (Win32 HINSTANCE를 받지 않는다).
    //  - 부른 thread에 COM STA와 OLE를 스스로 세우고 돌아올 때 놓는다. 앱이 이미 STA를 세웠으면 그대로 두고 함께 쓴다.
    //    그 thread가 MTA로 초기화돼 있으면 창을 만들지 않고 시작 실패를 알린 뒤 1을 돌려준다.
    int run_application_window(const window_config& config, const window_environment& environment);

    // wWinMain 앞머리의 공통 준비다.
    // DPI 인지는 창을 만들기 전에 한 번 켠다.
    void enable_per_monitor_dpi_awareness() noexcept;

    // COM STA와 OLE를 잡는 RAII다 (파일 dialog·TSF·OS 파일 끌기·접근성이 요구). 겹쳐 잡아도 된다.
    //  - `run_application_window`가 스스로 잡으므로 창에는 필요 없다. 앱이 그 앞이나 뒤에 COM을 쓰거나, 창이 끝난 뒤까지
    //    COM 개체를 쥐면 앱이 더 넓게 잡는다.
    //  - UIA provider는 모든 호출을 창 thread로 모으는 것(`ProviderOptions_UseComThreading`)을 전제로 표면 상태를 잠그지
    //    않는데, 그 전제가 곧 이 STA다 (accessibility-action-design.md).
    //  - 그 thread가 MTA로 초기화돼 있으면 `succeeded()`가 거짓이다.
    class com_sta_scope
    {
    public:
        com_sta_scope() noexcept;
        com_sta_scope(const com_sta_scope&) = delete;
        com_sta_scope(com_sta_scope&&) = delete;
        com_sta_scope& operator=(const com_sta_scope&) = delete;
        com_sta_scope& operator=(com_sta_scope&&) = delete;
        ~com_sta_scope();

        [[nodiscard]] bool succeeded() const noexcept;

    private:
        bool succeeded_ { false };
    };

    // 명령행을 UTF-8 인자 목록으로 바꾼다.
    // 변환 실패면 nullopt다.
    [[nodiscard]] std::optional<std::vector<std::u8string>> command_line_arguments();
}

#pragma once

#include "luil/app/app_delegate.h"
#include "luil/app/platform_services.h"
#include "luil/app/renderer_policy.h"
#include "luil/app/window_delegate.h"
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
    // 데스크톱 창의 값·보고·훅은 `luil/app/window_delegate.h`로 옮겼다. 아래는 옛 이름의 별칭이며 luil 0.2.0에서 지운다.
    // 별칭의 뜻과 한계는 `luil/win32/app_host.h`와 같다. 새 코드는 `luil::` 이름을 쓴다.
    //  - 이 헤더의 선언은 `luil::`로 한정한다. 한정하지 않으면 별칭으로 먼저 풀려, 새 이름만 쓰는 소비자도 여기서 경고를 받는다.
#if defined(LUIL_KEEP_OLD_NAMES)
    using luil::backdrop_report;
    using luil::backdrop_status;
    using luil::hotkey_report;
    using luil::hotkey_status;
    using luil::jump_list_report;
    using luil::jump_list_status;
    using luil::taskbar_report;
    using luil::taskbar_status;
    using luil::tray_report;
    using luil::tray_status;
    using luil::window_delegate;
    using luil::window_position;
    using luil::window_presentation;
#else
    using backdrop_report [[deprecated("Removed in luil 0.2.0. Use luil::backdrop_report.")]] = luil::backdrop_report;
    using backdrop_status [[deprecated("Removed in luil 0.2.0. Use luil::backdrop_status.")]] = luil::backdrop_status;
    using hotkey_report [[deprecated("Removed in luil 0.2.0. Use luil::hotkey_report.")]] = luil::hotkey_report;
    using hotkey_status [[deprecated("Removed in luil 0.2.0. Use luil::hotkey_status.")]] = luil::hotkey_status;
    using jump_list_report [[deprecated("Removed in luil 0.2.0. Use luil::jump_list_report.")]] = luil::jump_list_report;
    using jump_list_status [[deprecated("Removed in luil 0.2.0. Use luil::jump_list_status.")]] = luil::jump_list_status;
    using taskbar_report [[deprecated("Removed in luil 0.2.0. Use luil::taskbar_report.")]] = luil::taskbar_report;
    using taskbar_status [[deprecated("Removed in luil 0.2.0. Use luil::taskbar_status.")]] = luil::taskbar_status;
    using tray_report [[deprecated("Removed in luil 0.2.0. Use luil::tray_report.")]] = luil::tray_report;
    using tray_status [[deprecated("Removed in luil 0.2.0. Use luil::tray_status.")]] = luil::tray_status;
    using window_delegate [[deprecated("Removed in luil 0.2.0. Use luil::window_delegate.")]] = luil::window_delegate;
    using window_position [[deprecated("Removed in luil 0.2.0. Use luil::window_position.")]] = luil::window_position;
    using window_presentation [[deprecated("Removed in luil 0.2.0. Use luil::window_presentation.")]] = luil::window_presentation;
#endif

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

    // "x,y"를 창 자리로 읽는다 (십진 정수 둘, 음수 가능).
    // 숫자가 아니거나 쉼표가 없으면 빈 값이다.
    //  - 예제 셋이 `--position=` 인자를 같은 방식으로 읽으므로 식이 세 벌이 되지
    //    않게 여기 둔다 (`parse_renderer_mode`와 같은 자리).
    [[nodiscard]] std::optional<luil::window_position> parse_window_position(std::u8string_view text) noexcept;

    // 배치의 좌표에 크기를 더한 끝(오른쪽·아래)이 32-bit 화면 좌표 범위 안인가다.
    // `window_placement::valid()`는 크기가 양수인 것만 보므로, 손상된 저장값이
    // 화면 사각형의 int 덧셈에서 넘치는 것은 적용하는 쪽이 이것으로 먼저 거른다.
    [[nodiscard]] bool placement_in_screen_range(const luil::window_placement& placement) noexcept;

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
    // 기본값은 색 막을 쓰지 않는다. 다른 모습이 필요한 앱이 값을 골라 넣는다.
    struct acrylic_accent_style
    {
        // `AccentFlags`다. 0은 색 막을 쓰지 않고, 2는 색 막(`dark_tint`·`light_tint`)을 쓴다.
        //  - 2에서 색 막의 알파가 낮으면 판이 어두워진다 (0x10 이하에서 거의 검다).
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
        // 주 창의 클래스 이름이다. 1~242자이고 0 문자를 품을 수 없다. 어기면 창의 시작이 실패한다.
        //  - 보조 표면(보조 창, popup, 도킹 표면)의 클래스는 이 이름에 접미사를 붙여 만든다. 242는 OS의 한도 255에서 가장 긴 접미사를 뺀 수다.
        std::wstring class_name { L"Luil.Window" };
        // caption의 제목·아이콘·툴팁이다.
        // Win32 창 제목도 title에서 만든다.
        caption_config caption {};
        int initial_width { 1280 };
        int initial_height { 720 };
        // 비어 있으면 OS가 자리를 정한다 (`CW_USEDEFAULT`) — 지금까지의 동작이다.
        //  - 없음을 말하는 법은 이 `optional` 하나다. x·y를 따로 optional로 두면
        //    "x만 정한 창"이라는 불가능한 조합이 생긴다.
        std::optional<luil::window_position> initial_position {};
        // 사용자가 이보다 작게 줄일 수 없는 client 영역 크기다.
        //  - 저장 배치 없이 처음 열 때 `initial_width`·`initial_height`가 이보다 작으면 이 크기로 연다.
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
        luil::window_presentation presentation { luil::window_presentation::standard };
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
        std::optional<luil::window_placement> initial_placement {};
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

    // 창을 만들고 메시지 루프를 돈다.
    // driver가 null이면 smoke 모드처럼 host 없이 caption만 있는 화면을 그린다.
    // 반환값은 프로세스 종료 코드다.
    //  - 창을 세우지 못했거나 계속할 수 없는 실패로 끝났으면 1이다 (`app_delegate::on_runtime_failure`).
    //  - smoke에서 Direct3D가 없으면 77이다.
    //  - CTest의 SKIP_RETURN_CODE와 짝이다.
    struct window_environment
    {
        luil::logic_driver* driver { nullptr };
        interaction_policy* policy { nullptr };
        luil::window_delegate* delegate { nullptr };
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

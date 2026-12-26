#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace luil {
    // 플랫폼 도구의 답이다 (platform-services-design.md).
    enum class platform_status
    {
        ok,
        // 대상이 없다 (경로, 또는 취소할 I/O).
        not_found,
        // 이 플랫폼에는 그 일이 없다.
        unsupported,
        // OS가 거절했다. `error`가 그 이유를 든다.
        failed,
    };

    struct platform_result
    {
        platform_status status { platform_status::failed };
        // 개발자가 읽을 진단 영문이다. `ok`면 비었다.
        std::u8string error {};
        // `launch_program`을 기다렸으면 그 종료 코드다.
        std::optional<int> exit_code {};

        [[nodiscard]] bool ok() const noexcept
        {
            return status == platform_status::ok;
        }
    };

    struct file_save_options
    {
        // 같은 문서의 편집 번호다. 0이면 도착 순서를 쓴다. 번호를 쓰는 문서는 자동 저장에도 번호를 준다.
        std::uint64_t revision {};
        bool automatic { false };
    };

    // 같은 문서의 저장은 순서대로 실행한다. 뒤에 대기하는 연속 자동 저장은 최신본으로 합친다.
    //  - 같은 폴더의 임시 파일에 다 쓰고 디스크까지 내린 뒤 대상 자리에 놓는다. 실패하면 임시 파일을 지운다.
    //    대상에서 옮긴 접근 규칙(Windows의 DACL, macOS·iOS의 ACL)이 지우기를 막고 그 규칙을 걷지도 못하면 남는다.
    //  - Windows: 대상이 있으면 그 속성(숨김·시스템·보관·색인 제외)·생성 시각·따로 준 접근 규칙(DACL)을 새 파일에 옮긴다.
    //    소유자, 대체 데이터 스트림, 압축·암호화 지정은 옮기지 않는다. 다른 프로세스가 잠깐 쥐어 이름을 바꾸지 못하면
    //    310 ms 안에서 여섯 번까지 시도한다. 읽기 전용 대상은 `failed`다. 대상이 심볼릭 링크면 따라가지 않고 링크 자체를
    //    새 파일로 바꾼다 (끝의 파일은 그대로 남는다).
    //  - macOS·iOS: 대상이 심볼릭 링크면 따라가 그 끝의 파일을 바꾼다. 대상이 있으면 그 권한·그룹·확장 속성·ACL을 새 파일에
    //    옮기고, 새 문서는 umask를 따른다. 만든 시각과 하드 링크의 다른 이름은 옮기지 않는다.
    //  - Android: 심볼릭 링크는 macOS·iOS처럼 따라간다. 대상이 있으면 그 권한·그룹을 새 파일에 옮기고, 새 문서는 0600이다.
    //    확장 속성과 하드 링크의 다른 이름은 옮기지 않는다.
    //  - 폴더가 없으면 `failed`다 (만들지 않는다).
    [[nodiscard]] platform_result replace_file_atomically(std::u8string_view path, std::span<const std::uint8_t> contents);
    [[nodiscard]] platform_result replace_file_atomically(std::u8string_view path, std::span<const std::uint8_t> contents, file_save_options options);
    // 마지막 쓰기를 마치고 문서를 닫을 때 판본 기록을 지운다. 진행 중인 저장이 있으면 거짓이다.
    [[nodiscard]] bool reset_file_save_revision(std::u8string_view path);

    // 둘째가 첫째에 건넨 값이다 (single-instance-args-design.md). 라이브러리는 해석하지 않는다 (경로를 풀지도, 열지도 않는다).
    struct instance_arguments
    {
        // 보낸 쪽이 준 목록 그대로다. 실행 파일 경로(argv[0])는 앱이 넣어야 들어간다.
        std::vector<std::u8string> arguments {};
        // 보낸 프로세스의 작업 폴더다. 상대 경로를 풀 때 쓴다. 보내는 쪽이 늘 채운다.
        std::u8string working_directory {};
    };

    struct instance_send_options
    {
        // 첫 창이 설 때까지의 기다림과 답을 기다림을 합친 시한이다.
        std::chrono::milliseconds timeout { 3000 };
        // 첫째의 보이는 주 창을 앞으로 세운다. 숨은 주 창(`ui_frame::main_hidden`)은 보이게 하지 않는다.
        //  - 다르게 하려는 앱은 거짓으로 보내고 자기 `focus_request`를 쓴다.
        bool activate { true };
    };

    // 같은 이름의 인스턴스 가운데 첫째인가. 객체가 사는 동안 쥐고 없어질 때 놓는다.
    //  - Windows: 이름 있는 뮤텍스 `Local\luil-instance:<name>`(같은 사용자 세션 안에서 하나).
    //  - Android·iOS: OS가 앱마다 프로세스를 하나로 묶는다. `primary()`는 참, `status()`는 `unsupported`다.
    //  - macOS: 사용자 임시 폴더의 잠금 파일 `luil-instance-<이름의 해시>.lock`에 건 `flock`(같은 사용자 안에서 하나).
    //    인자는 그 옆의 Unix 소켓으로 가고, 첫째의 host가 받는 자리를 연다 (src/macos/single_instance_receiver.h).
    class single_instance
    {
    public:
        explicit single_instance(std::u8string_view name);
        single_instance(const single_instance&) = delete;
        single_instance(single_instance&&) noexcept;
        single_instance& operator=(const single_instance&) = delete;
        single_instance& operator=(single_instance&&) noexcept;
        ~single_instance();

        [[nodiscard]] bool primary() const noexcept;
        [[nodiscard]] const platform_result& status() const noexcept;
        // 받은 이름이다. 옮겨 간 뒤의 빈 객체는 빈 글이다.
        [[nodiscard]] std::u8string_view name() const noexcept;

        // 첫째에 인자를 보내고 앱이 받을 때까지 기다린다. 둘째(`primary() == false`)가 어느 thread에서나 부른다.
        //  - `ok`: 첫째의 앱이 받았다 (`window_delegate::on_instance_arguments`가 true).
        //  - `failed`: 받지 않았다. 앱이 false를 답했거나, 인자가 잘못되었거나(잘못된 UTF-8, NUL, 항목 4096개·글 256 KiB 초과,
        //    이름이 UTF-16 241 코드 단위 초과), 시한이 지났거나, 첫째가 더 높은 권한이다. 시한이 지난 보내기는 첫째가 나중에 받을 수 있다.
        //  - `not_found`: 시한 안에 첫째의 주 창이 서지 않았거나 이 객체가 첫째다.
        //  - 보내는 동안 부른 thread는 다른 메시지를 풀지 않는다. Android·iOS는 늘 `unsupported`다.
        [[nodiscard]] platform_result send_to_primary(std::span<const std::u8string> arguments, const instance_send_options& options = {}) const;

    private:
        struct state;
        std::unique_ptr<state> state_ {};
    };

    // 파일 하나의 배타 잠금이다. 없으면 파일을 만든다. 이미 잠겨 있으면 기다리지 않고 `locked()`가 거짓이다.
    //  - 같은 프로세스의 두 객체도 서로 막는다. 객체가 없어지거나 프로세스가 죽으면 놓인다.
    class file_lock
    {
    public:
        explicit file_lock(std::u8string_view path);
        file_lock(const file_lock&) = delete;
        file_lock(file_lock&&) noexcept;
        file_lock& operator=(const file_lock&) = delete;
        file_lock& operator=(file_lock&&) noexcept;
        ~file_lock();

        [[nodiscard]] bool locked() const noexcept;
        [[nodiscard]] const platform_result& status() const noexcept;

    private:
        struct state;
        std::unique_ptr<state> state_ {};
    };

    // 파일 관리자를 열고 그 파일(폴더면 그 폴더)을 고른 채로 둔다. 없는 경로는 `not_found`다.
    //  - Windows: 탐색기. macOS: Finder.
    //  - Android·iOS는 `unsupported`다 (앱이 경로를 열 수 있는 파일 관리자가 없다).
    [[nodiscard]] platform_result reveal_in_file_manager(std::u8string_view path);

    struct launch_options
    {
        // 비어 있으면 부른 프로세스의 지금 폴더다.
        std::u8string working_directory {};
        // 거짓이면 콘솔 창을 띄우지 않는다. Windows만 읽는다.
        bool show_window { true };
        // 참이면 끝날 때까지 기다려 `exit_code`를 싣는다.
        bool wait { false };
    };

    // 외부 프로그램을 띄운다. 인자는 목록으로 받는다.
    //  - Windows: 인자를 Windows 명령 줄 규칙(따옴표 안의 백슬래시와 따옴표)으로 이어 넘긴다.
    //  - Windows: 폴더를 적지 않은 이름은 실행 파일의 폴더, 시스템 폴더, Windows 폴더, `PATH`의 절대 경로에서 찾는다.
    //    **지금 폴더는 보지 않는다.** 확장자가 없으면 `.exe`를 붙인다. 지금 폴더의 파일은 `.\tool.exe`처럼 적는다.
    //  - Windows: 배치 파일(`.bat`·`.cmd`)은 시스템의 `cmd.exe`로 돌리며 인자를 `cmd`의 규칙으로 인용한다 (`&`·`|`·`%`·`!`가
    //    든 인자도 글자 그대로 간다). 줄 바꿈이 든 인자와 8191자를 넘는 명령 줄은 `failed`다. 스크립트가 인자를 다시
    //    해석하는 것(`%~1`로 따옴표를 벗기기, `call`, 지연 확장 켜기)은 막지 못한다 — 믿을 수 없는 값을 받는 배치 파일은
    //    `"%~1"`처럼 감싸 쓴다.
    //  - macOS: `posix_spawnp`에 인자 목록을 그대로 넘긴다. 폴더를 적지 않은 이름은 `PATH`에서 찾는다.
    //    `show_window`는 읽지 않는다.
    //  - Android·iOS는 `unsupported`다 (Android의 다른 앱은 프로세스가 아니라 Intent로 열리고, iOS의 샌드박스는 다른 프로세스를
    //    띄우지 못하게 한다). 주소는 `open_url`이 연다.
    [[nodiscard]] platform_result launch_program(std::u8string_view program, std::span<const std::u8string> arguments, const launch_options& options = {});

    struct open_url_options
    {
        // 열어도 되는 scheme이다. 대소문자를 가리지 않는다.
        //  - 글 안의 링크처럼 믿을 수 없는 주소가 들어오는 길이라, 실행 파일·`file:`·스크립트 scheme을 기본으로 막는다.
        std::vector<std::u8string> schemes { u8"http", u8"https", u8"mailto" };
    };

    // 주소의 scheme(RFC 3986: 알파벳 하나 뒤에 알파벳·숫자·`+-.`, 그리고 `:`)이 목록에 있는가.
    //  - scheme이 없거나 깨졌으면, `:` 뒤가 비었으면, 제어 문자가 섞였으면 거짓이다.
    //  - URI에 올 수 없는 빈칸·`"`·`<`·`>`·백틱이 어디든 있으면 거짓이다 (처리기의 명령 줄에 다른 인자가 끼는 것을 막는다).
    //    그런 글자를 담으려는 앱은 `%20`·`%22`처럼 percent-encode해 넘긴다.
    [[nodiscard]] bool url_scheme_allowed(std::u8string_view url, std::span<const std::u8string> schemes);

    // 기본 브라우저·메일 앱으로 주소를 연다. 어느 thread에서나 부른다.
    //  - 허용되지 않은 주소는 열지 않고 `failed`다. 열 앱이 없으면 `not_found`다. iOS는 예외다.
    //  - Windows: `ShellExecuteExW`(open). Android: `ACTION_VIEW` Intent를 앱 context로 띄운다. macOS: `NSWorkspace`.
    //  - iOS: `UIApplication`에 주 thread에서 넘긴다. 결과가 비동기로 와 `ok`는 "시스템에 넘겼다"는 뜻이고, 열 앱이 없어도
    //    `not_found`가 오지 않는다. 열지 못하면 표준 오류에 scheme을 남긴다. `not_found`로 대신할 길(주소 복사·안내)을 띄우는
    //    앱은 iOS에서 그 길을 따로 둔다.
    [[nodiscard]] platform_result open_url(std::u8string_view url, const open_url_options& options = {});

    // **부른 thread**를 배경 우선순위로 내리거나(참) 되돌린다(거짓). 색인 작성·섬네일처럼 사용자를 기다리게 하지 않는 일에 쓴다.
    //  - Windows: CPU·I/O·메모리 우선순위를 함께 내리는 배경 모드다. Android: nice 10 / 0이다.
    //  - macOS·iOS: thread의 QoS를 `utility`로 내리고 기본으로 되돌린다.
    [[nodiscard]] platform_result set_background_priority(bool background);

    // 지은 thread를 붙들어, 다른 thread에서 그 thread의 막힌 동기 I/O를 끊는다.
    //  - Windows: 막힌 I/O가 없으면 `not_found`다. 끊긴 쪽은 `ERROR_OPERATION_ABORTED`를 받는다.
    //  - Android·macOS·iOS는 `unsupported`다 (같은 일을 하는 시스템 호출이 없다).
    class blocking_io_canceller
    {
    public:
        blocking_io_canceller();
        blocking_io_canceller(const blocking_io_canceller&) = delete;
        blocking_io_canceller(blocking_io_canceller&&) noexcept;
        blocking_io_canceller& operator=(const blocking_io_canceller&) = delete;
        blocking_io_canceller& operator=(blocking_io_canceller&&) noexcept;
        ~blocking_io_canceller();

        // 어느 thread에서나 부른다.
        [[nodiscard]] platform_result cancel() const;

    private:
        struct state;
        std::unique_ptr<state> state_ {};
    };

    // 사용자 지역 설정의 주 첫 요일이다. OS가 답하지 않으면 빈 값이다. 어느 thread에서나 부른다.
    //  - 라이브러리는 이 값을 스스로 쓰지 않는다. `calendar_config::first_day`의 기본은 일요일 그대로이고 앱이 넣는다.
    //  - 부를 때마다 OS에 묻는다. frame마다 부르지 말고 시작할 때와 앞으로 올 때(`app_lifecycle::foreground`) 읽어 둔다.
    //  - Windows: `GetLocaleInfoEx`(`LOCALE_IFIRSTDAYOFWEEK`). Android: `java.util.Calendar.getFirstDayOfWeek()`.
    //    macOS·iOS: `NSCalendar`의 `firstWeekday`.
    [[nodiscard]] std::optional<std::chrono::weekday> user_first_weekday();

    // 사용자가 고른 표시 언어의 BCP 47 태그다. 앞이 먼저다. 읽지 못하면 빈 목록이다. 어느 thread에서나 부른다.
    //  - 라이브러리 기본 문구는 이 값을 읽지 않는다. OS 언어를 따르려는 앱이 `set_text_languages(user_ui_languages())`로 넣는다.
    //  - Windows: `GetUserPreferredUILanguages`의 목록. Android: 호스트가 `AConfiguration`에서 읽어 둔 태그 하나(Activity가 다시 설 때 새로 읽는다).
    //    macOS·iOS: `NSLocale`의 `preferredLanguages`.
    [[nodiscard]] std::vector<std::u8string> user_ui_languages();
}

#pragma once

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace luil::win32 {
    // 인자 하나를 `CommandLineToArgvW`·MSVC CRT가 같은 값으로 되읽는 꼴로 감싼다.
    //  - 빈칸·탭·따옴표가 없고 비지 않았으면 그대로다.
    //  - 따옴표 앞의 백슬래시는 두 배로 하고 따옴표는 `\"`로, 끝의 백슬래시도 닫는 따옴표 앞이라 두 배로 한다.
    [[nodiscard]] std::wstring quote_argument(std::wstring_view argument);
    // 프로그램과 인자를 한 명령 줄로 잇는다. 프로그램 이름도 같은 규칙으로 감싼다.
    [[nodiscard]] std::wstring make_command_line(std::wstring_view program, std::span<const std::wstring> arguments);

    // 확장자가 `.bat`·`.cmd`인가 (대소문자를 가리지 않는다). Windows가 `cmd.exe`로 돌리는 대상이다.
    //  - `GetFullPathNameW`로 다듬은 경로를 준다. 그 전의 경로에는 OS가 떼는 끝의 점·빈칸이 남아 있을 수 있다.
    [[nodiscard]] bool batch_file_path(std::wstring_view path) noexcept;

    // 배치 파일을 돌리는 `cmd.exe`의 명령 줄이다. `cmd`는 `CommandLineToArgvW`의 규칙을 쓰지 않아 `quote_argument`로는
    // 인자의 `&`·`|`가 새 명령이 된다.
    //  - `/d`는 AutoRun을, `/v:OFF`는 `!` 확장을 끈다. `/e:ON`은 아래 `%` 처리에 필요하다.
    //  - 영문자·숫자와 `#$*+-./:?@\_`만으로 된 인자 말고는 따옴표로 감싼다. 안의 따옴표는 `""`로 겹쳐 쓴다
    //    (`\"`는 `cmd`가 따옴표를 닫는 것으로 센다).
    //  - `%`는 `%%cd:~,%`로 쓴다. `cmd`가 길이 0인 조각을 지우고 `%` 하나를 남겨, 환경 변수 이름이 펼쳐지지 않는다.
    //  - 스크립트나 인자에 CR·LF·NUL이 있거나, 스크립트가 비었거나 따옴표를 담았으면 nullopt다 (명령 줄이 거기서 끊긴다).
    //  - `script`는 절대 경로다. 상대 경로는 `cmd`가 지금 폴더에서 먼저 찾는다.
    [[nodiscard]] std::optional<std::wstring> make_batch_command_line(std::wstring_view script, std::span<const std::wstring> arguments);

    // `PATH` 값을 `;`로 나눠 절대 경로(`C:\…`, `\\서버\…`)인 폴더만 차례대로 돌려준다. 따옴표는 벗기고 그 안의 `;`는 나누지 않는다.
    //  - 빈 칸, `.`, 상대 경로는 지금 폴더를 가리키므로 버린다.
    [[nodiscard]] std::vector<std::wstring> absolute_path_entries(std::wstring_view path_variable);

    // 폴더 구분자가 없는 프로그램 이름을 준 폴더에서 차례로 찾아 첫 파일의 경로를 돌려준다. 지금 폴더는 보지 않는다.
    //  - 이름에 `.`이 없으면 `.exe`를 붙인다 (`CreateProcessW`와 같다).
    [[nodiscard]] std::optional<std::wstring> find_program(std::wstring_view name, std::span<const std::wstring> directories);
}

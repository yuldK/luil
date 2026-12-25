cmake_minimum_required(VERSION 4.2)

# 소스 형식 검사 스크립트를 작은 폴더에 돌려 본다 (scripts/check_source_style.ps1).
#  - 저장소가 깨끗할 때는 그 검사가 `.mm`의 위반을 잡는지, 보지 않는 규칙을 말하는지 알 수 없다.
set(root "${BINARY_DIR}/source-style-check")
file(REMOVE_RECURSE "${root}")
file(MAKE_DIRECTORY "${root}")

find_program(powershell_executable NAMES pwsh NO_CACHE)
if(NOT powershell_executable)
    message(FATAL_ERROR "Source style check needs pwsh (PowerShell 7) on PATH.")
endif()

# 검사가 보는 파일은 CRLF여야 한다. 어느 플랫폼에서 돌아도 같게 쓴다.
function(write_source name content)
    file(CONFIGURE OUTPUT "${root}/${name}" CONTENT "${content}" @ONLY NEWLINE_STYLE CRLF)
endfunction()

# 빌드 폴더는 저장소가 무시하는 자리라 git이 그 안의 파일을 모두 걸러 낸다. 위 저장소를 찾지 않게 한다.
function(expect_check what expected)
    execute_process(COMMAND "${CMAKE_COMMAND}" -E env "GIT_CEILING_DIRECTORIES=${BINARY_DIR}"
        "${powershell_executable}" -NoProfile -ExecutionPolicy Bypass
        -File "${SOURCE_DIR}/scripts/check_source_style.ps1" -root "${root}"
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
    if(expected STREQUAL "pass" AND NOT result EQUAL 0)
        message(FATAL_ERROR "${what}: the check should pass\n${output}")
    endif()
    if(expected STREQUAL "fail" AND result EQUAL 0)
        message(FATAL_ERROR "${what}: the check should fail\n${output}")
    endif()
    set(last_output "${output}" PARENT_SCOPE)
endfunction()

function(expect_output what text)
    string(FIND "${last_output}" "${text}" position)
    if(position EQUAL -1)
        message(FATAL_ERROR "${what}: the output does not say '${text}'\n${last_output}")
    endif()
endfunction()

write_source("clean.cpp" "namespace sample {\n}\n")
expect_check("A clean folder" pass)
# 파일이 걸러져 아무것도 보지 않으면 아래 사례가 모두 헛통과한다.
expect_output("A clean folder" "passed: 1 file(s)")

# 여러 줄 중괄호를 식 끝에서 닫는 자리는 `.cpp`에서는 위반이고 `.mm`에서는 보지 않는다. 보지 않는다고 말한다.
set(closing_brace "const int value { first\n    + second };\n")
write_source("brace.mm" "${closing_brace}")
expect_check("A closing brace in an Objective-C++ file" pass)
expect_output("A closing brace in an Objective-C++ file" "passed: 2 file(s)")
# 보지 않는 규칙을 말한다.
expect_output("A closing brace in an Objective-C++ file" "Not checked in 1 .mm file(s)")
write_source("brace.cpp" "${closing_brace}")
expect_check("A closing brace in a C++ file" fail)
expect_output("A closing brace in a C++ file" "brace.cpp:2")
file(REMOVE "${root}/brace.mm" "${root}/brace.cpp")

# 숫자의 자리 구분은 문자 리터럴을 열지 않는다. 연다고 읽으면 그 뒤에서 코드와 글이 뒤집혀 위반을 놓친다.
#  - 구분이 짝수 개면 우연히 제자리로 돌아오므로 홀수 개인 숫자로 본다.
foreach(number IN ITEMS "1'000" "0xFFFF'FFFFu" "0b1'0" "1'000.5e-3")
    write_source("digits.cpp" "const auto limit { ${number} };\n${closing_brace}")
    expect_check("A closing brace after ${number}" fail)
    expect_output("A closing brace after ${number}" "digits.cpp:3")
endforeach()
# 문자 리터럴 안의 괄호와 따옴표는 여전히 코드가 아니다. 위반은 그 뒤의 한 곳뿐이다.
write_source("digits.cpp" "const char open { '{' };\nconst char8_t quote { u8'\"' };\nconst char digit { '1' };\nconst char tick { '\\'' };\n${closing_brace}")
expect_check("A closing brace after character literals" fail)
expect_output("A closing brace after character literals" "digits.cpp:6")
expect_output("A closing brace after character literals" "failed: 1 violation(s)")
file(REMOVE "${root}/digits.cpp")

# raw string을 여는 것은 대문자 R뿐이다. 사용자 정의 리터럴을 선언하는 `operator""`의 끝 글자 r은 열지 않는다.
write_source("literal.cpp" "constexpr int operator\"\"_px(unsigned long long v);\n${closing_brace}")
expect_check("A closing brace after a literal operator" fail)
expect_output("A closing brace after a literal operator" "literal.cpp:3")
file(REMOVE "${root}/literal.cpp")

# 나머지 C++ 규칙은 `.mm`도 본다.
function(expect_violation what content message)
    write_source("broken.mm" "${content}")
    expect_check("${what}" fail)
    expect_output("${what}" "broken.mm")
    expect_output("${what}" "${message}")
    file(REMOVE "${root}/broken.mm")
endfunction()

expect_violation("A type that is not snake_case" "struct trailing_\n{\n}\n" "not snake_case: trailing_")
foreach(definition IN ITEMS
    "struct CamelCase\n{\n}\n"
    "class CamelCase final : public base\n{\n}\n"
    "enum class CamelCase : int\n{\n    first\n}\n"
    "namespace sample::CamelCase {\n}\n"
    "template <typename value_type>\nstruct CamelCase<value_type*>\n{\n}\n"
    "struct [[nodiscard]] CamelCase // 까닭\n{\n}\n")
    expect_violation("A CamelCase definition" "${definition}" "not snake_case: CamelCase")
endforeach()
# 바깥 이름의 전방 선언, 바깥 라이브러리의 이름공간, 글 안의 낱말, template 인자는 우리가 짓는 이름이 아니다.
write_source("names.mm" "@class NSView;
class SkFont;
struct SkRect;
enum class ThreadSafe : bool;
namespace SkShapers {
    class Factory;
}
// class CamelCase {
/* struct CamelCase { */
const char* const text { \"class CamelCase {\" };
const char* const raw { R\"js(class CamelCase { })js\" };
struct SkRect bounds { 0, 0 };
template <class T>
struct holder
{
};
@interface LuilView : NSView {
}
@end
")
expect_check("Names that are not ours" pass)
file(REMOVE "${root}/names.mm")
expect_violation("A line that ends with an operator" "const bool both { first &&\n    second };\n" "A line must not end with")
expect_violation("A one-value json brace" "json copy { other }\n" "one-element array")
expect_violation("A template on the signature line" "template <typename value_type> void run();\n" "must be on separate lines")
write_source("template.mm" "// Template <typename value_type> 꼴의 글은 선언이 아니다.\n")
expect_check("A word that only looks like a template declaration" pass)
file(REMOVE "${root}/template.mm")
expect_violation("A joined empty body" "void run()\n    {}\n" "An empty body on its own line")

# 사용자 홈 폴더의 경로는 확장자와 폴더를 가리지 않고 잡는다.
#  - 이 파일도 저장소 검사가 읽는다. 걸리는 경로를 글자 그대로 적지 않고 이름을 끼워 만든다.
set(account "hong.gildong")
function(expect_home_path name path)
    write_source("${name}" "첫 줄\n${path}\n")
    expect_check("${path} in ${name}" fail)
    expect_output("${path} in ${name}" "Home folder path of '${account}'")
    get_filename_component(file_name "${name}" NAME)
    expect_output("${path} in ${name}" "${file_name}:2")
    file(REMOVE "${root}/${name}")
endfunction()

expect_home_path("docs/note.md" "C:\\Users\\${account}\\work")
expect_home_path("src/path.cpp" "// \"c:\\\\users\\\\${account}\\\\work\"")
expect_home_path("scripts/tool.py" "C:/Users/${account}/work")
expect_home_path("scripts/tool.ps1" "/c/Users/${account}/work")
expect_home_path("tests/Sample.java" "/Users/${account}/work")
expect_home_path("tests/sample.txt" "file:///home/${account}/work")
expect_home_path("LICENSE" "/home/${account}")

# 지어낸 이름, 자리표시자, 홈 폴더가 아닌 절대 경로는 쓸 수 있다.
write_source("docs/allowed.md" "C:\\Users\\someone\\a.txt\n/Users/me/a.txt\nC:\\Users\\<user>\\a.txt\n/home/$USER/a.txt\n%SystemDrive%\\Users\\%USERNAME%\nC:\\Program Files\\Tool\\tool.exe\nD:\\work\\a.txt\n")
expect_check("Made-up names and placeholders" pass)
file(REMOVE "${root}/docs/allowed.md")

# 웹 주소의 경로 마디는 이 기기의 경로가 아니다. 웹이 아닌 주소(`file:`, `ssh:`, `smb:`)와, 주소 뒤에 붙여 쓴 경로는 잡는다.
write_source("docs/links.md" "[안내](https://example.com/home/${account}/guide)\nhttps://example.com/docs/Users/${account}\nwss://example.com/home/${account}\n")
expect_check("A web address with a segment that looks like a home folder" pass)
file(REMOVE "${root}/docs/links.md")
expect_home_path("docs/local.md" "file://localhost/home/${account}/work")
expect_home_path("docs/remote.md" "ssh://build-box/home/${account}/work")
expect_home_path("docs/share.md" "smb://nas/Users/${account}/work")
expect_home_path("docs/joined.md" "url=https://example.com/a,path=/home/${account}/work")

# 저장소 안의 상대 경로에 든 마디도 이 기기의 경로가 아니다.
write_source("docs/relative.md" "[안내](../docs/home/${account}/page.md)\n`docs/home/${account}/page.md`\n")
write_source("demo/relative.cpp" "#include \"demo/home/${account}/page.h\"\n#include \"./home/${account}/page.h\"\n")
expect_check("A relative path with a segment that looks like a home folder" pass)
file(REMOVE "${root}/docs/relative.md" "${root}/demo/relative.cpp")
# 상대 경로처럼 보여도 저장소를 벗어나거나, 옵션·드라이브 문자·글·주소에 붙여 쓴 것은 이 기기의 경로다.
expect_home_path("docs/outside.md" "[기록](../../../home/${account}/work)")
expect_home_path("docs/outside.md" "../../home/${account}/work")
expect_home_path("cmake/option.cmake" "-I/home/${account}/include")
expect_home_path("docs/drive.md" "mnt/c/Users/${account}/work")
expect_home_path("docs/drive.md" "(/c/Users/${account}/work)")
expect_home_path("docs/address.md" "(file:///home/${account}/work)")
expect_home_path("docs/address.md" "build-box:/home/${account}/work")
expect_home_path("docs/sentence.md" "폴더는/home/${account}/work")
expect_home_path("docs/variable.md" "$PREFIX/home/${account}/work")
# 지어낸 이름은 적힌 그대로일 때만 봐준다.
set(other_case "App")
write_source("docs/account.md" "/home/${other_case}/work\n")
expect_check("An account name that differs from a made-up one in case" fail)
file(REMOVE "${root}/docs/account.md")

# git 작업 트리에서는 git이 아는 파일을 본다. 형식 검사가 건너뛰는 third_party도 보고, 무시하는 파일은 보지 않는다.
find_program(git_executable NAMES git NO_CACHE)
if(git_executable)
    set(root "${BINARY_DIR}/source-style-check-repository")
    file(REMOVE_RECURSE "${root}")
    file(MAKE_DIRECTORY "${root}")
    execute_process(COMMAND "${git_executable}" init --quiet "${root}" COMMAND_ERROR_IS_FATAL ANY)
    write_source(".gitignore" "/ignored.txt\n")
    write_source("ignored.txt" "/home/${account}/work\n")
    expect_check("A home folder path in an ignored file" pass)
    expect_home_path("third_party/notice.txt" "/home/${account}/work")
    # ASCII 밖 이름의 파일도 찾아 읽는다. 출력의 파일 이름은 콘솔의 코드 페이지를 따르므로 계정 이름만 본다.
    write_source("docs/한글 이름.txt" "/home/${account}/work\n")
    expect_check("A home folder path in a file with a Korean name" fail)
    expect_output("A home folder path in a file with a Korean name" "Home folder path of '${account}'")
endif()

cmake_minimum_required(VERSION 4.2)

# 문서 검사 스크립트를 작은 폴더에 돌려 본다 (scripts/check_doc_links.ps1).
#  - 저장소의 문서가 깨끗할 때는 그 검사가 낡은 이름을 잡는지 알 수 없다.
set(root "${BINARY_DIR}/document-check")
file(REMOVE_RECURSE "${root}")
file(MAKE_DIRECTORY "${root}")

find_program(powershell_executable NAMES pwsh NO_CACHE)
if(NOT powershell_executable)
    message(FATAL_ERROR "Document check needs pwsh (PowerShell 7) on PATH.")
endif()

function(write_source name content)
    file(CONFIGURE OUTPUT "${root}/${name}" CONTENT "${content}" @ONLY NEWLINE_STYLE CRLF)
endfunction()

# 빌드 폴더는 저장소가 무시하는 자리라 git이 그 안의 파일을 모두 걸러 낸다. 위 저장소를 찾지 않게 한다.
function(expect_check what expected)
    execute_process(COMMAND "${CMAKE_COMMAND}" -E env "GIT_CEILING_DIRECTORIES=${BINARY_DIR}"
        "${powershell_executable}" -NoProfile -ExecutionPolicy Bypass
        -File "${SOURCE_DIR}/scripts/check_doc_links.ps1" -root "${root}"
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
    if(expected STREQUAL "pass" AND NOT result EQUAL 0)
        message(FATAL_ERROR "${what}: the check should pass\n${output}")
    endif()
    # 검사가 도중에 죽어도 0이 아니다. 걸린 것을 다 말하고 끝난 것만 실패로 센다.
    if(expected STREQUAL "fail")
        string(FIND "${output}" "relative document links" summary)
        if(result EQUAL 0 OR summary EQUAL -1)
            message(FATAL_ERROR "${what}: the check should fail\n${output}")
        endif()
    endif()
    set(last_output "${output}" PARENT_SCOPE)
endfunction()

function(expect_output what text)
    string(FIND "${last_output}" "${text}" position)
    if(position EQUAL -1)
        message(FATAL_ERROR "${what}: the output does not say '${text}'\n${last_output}")
    endif()
endfunction()

set(components "# 컴포넌트\n\n| `sample_element` | [sample](../include/luil/ui/sample_element.h) |\n")
write_source("README.md" "# 읽을거리\n\n[안내](docs/guide.md)\n")
write_source("docs/components.md" "${components}")
write_source("docs/guide.md" "# 안내\n\n`draw_sample()`은 `src/sample.cpp`에 있다.\n")
write_source("include/luil/ui/sample_element.h" "namespace luil {\n    class sample_element final : public ui_element\n    {\n    };\n}\n")
write_source("src/sample.cpp" "void draw_sample()\n{\n}\n")
# 검사는 자기와 그 시험에 적힌 낱말을 코드로 세지 않는다. 세면 아래의 없는 이름이 모두 통과한다.
set(missing_names read_color popup_screen_position make_dialog_body)
foreach(name IN ITEMS "scripts/check_doc_links.ps1" "tests/doc_check_tests.cmake")
    write_source("${name}" "# ${missing_names}\n")
endforeach()

expect_check("A clean folder" pass)
# 문서나 요소를 하나도 보지 않으면 아래 사례가 헛통과한다.
expect_output("A clean folder" "2 relative document links, 0 exceptions, 0 missing.")
expect_output("A clean folder" "3 documents against")
expect_output("A clean folder" "1 elements, 0 stale.")

# 안내의 셋째 줄에 글을 넣고 검사가 그 자리를 말하는지 본다.
function(expect_stale what text message)
    write_source("docs/guide.md" "# 안내\n\n${text}\n")
    expect_check("${what}" fail)
    expect_output("${what}" "docs/guide.md:3")
    expect_output("${what}" "${message}")
    set(last_output "${last_output}" PARENT_SCOPE)
endfunction()
function(expect_clean what text)
    write_source("docs/guide.md" "# 안내\n\n${text}\n")
    expect_check("${what}" pass)
    set(last_output "${last_output}" PARENT_SCOPE)
endfunction()

expect_stale("A missing link target" "[없는 문서](missing.md)" "missing.md")

# 파일 이름은 저장소에 그 파일이 있어야 한다. 폴더를 적었으면 폴더까지 맞아야 한다.
foreach(name IN ITEMS "ui_style_json.cpp" "style_sheet_sample.h" "tests/sample.cpp")
    expect_stale("The missing file ${name}" "값은 `${name}`에 있다." "not in the repository: ${name}")
endforeach()
# 식별자는 코드에 온전한 낱말로 있어야 한다. 한정이나 괄호 없이 적은 이름도 본다.
foreach(name IN LISTS missing_names ITEMS "draw_samples" "draw_samp")
    expect_stale("The missing name ${name}" "`${name}`이 정한다." "not in the code: ${name}")
endforeach()
expect_stale("A missing member" "`sample_element::Missing`이다." "not in the code: Missing")
expect_stale("A missing function" "`missing()`을 부른다." "not in the code: missing")
expect_stale("A name with a particle" "``draw_samples를` 부른다``" "not in the code: draw_samples")
expect_clean("Names that are in the code" "`luil::sample_element`, `sample_element::draw_sample(...)`, `sample.cpp`, `../src/sample.cpp`")
# 밖의 이름은 허용 목록에 있고, 자리표시자와 글롭은 파일 하나의 이름이 아니다.
expect_clean("Names from outside" "`<windows.h>`, `zoned_time`, `<이름>.json`, `*_tests.cpp`, `.cpp`")
expect_clean("Names without backticks" "read_color는 역따옴표가 없다.")

# 코드 울타리 안의 이름은 보지 않는다. 울타리가 닫힌 뒤는 본다.
expect_clean("A name in a code fence" "```cpp\nread_color();\n`popup_screen_position`\n```")
write_source("docs/guide.md" "# 안내\n\n````\n```\n````\n\n`read_color`\n")
expect_check("A name after a code fence" fail)
expect_output("A name after a code fence" "docs/guide.md:7")

# 소스의 줄 번호는 코드가 한 줄만 바뀌어도 틀린다.
foreach(citation IN ITEMS
    "`sample.cpp:12`"
    "`sample.cpp`:12"
    "`sample.cpp` 12행"
    "`src/sample.cpp` 12~30줄"
    "`sample.cpp`(12행)"
    "`sample.cpp`의 12번째 줄"
    "`sample.cpp` line 12"
    "[sample](../src/sample.cpp#L12)"
    "[sample.cpp](../src/sample.cpp) 12행"
    "```\n// sample_element.h:12\n```")
    write_source("docs/guide.md" "# 안내\n\n${citation}\n")
    expect_check("The citation ${citation}" fail)
    expect_output("The citation ${citation}" "docs/guide.md:")
    expect_output("The citation ${citation}" "cites a source line")
endforeach()
expect_clean("Numbers that are not line citations"
    "`sample.cpp`는 두 줄 상태를 그린다. 소스 0줄, 글 12줄, 12:30, `sample.cpp`가 3행을 만든다, `sample.cpp`, 12행")

# 요소는 헤더의 링크와 역따옴표로 적은 이름이 모두 컴포넌트 안내에 있어야 한다.
write_source("docs/components.md" "# 컴포넌트\n\n| sample_element | [sample](../include/luil/ui/sample_element.h) |\n")
expect_check("An element without backticks" fail)
expect_output("An element without backticks" "does not name the element: sample_element")
write_source("docs/components.md" "# 컴포넌트\n\n| `sample_element` | `sample_element.h` |\n")
expect_check("An element header without a link" fail)
expect_output("An element header without a link" "does not link the element header: include/luil/ui/sample_element.h")
write_source("docs/components.md" "${components}")
# 다른 이름의 헤더에 든 요소도 본다.
write_source("include/luil/ui/dialogs.h" "class second_element : public ui_element\n{\n};\n")
expect_check("An element in another header" fail)
expect_output("An element in another header" "does not name the element: second_element")
file(REMOVE "${root}/include/luil/ui/dialogs.h")

# 저장소에서는 git이 무시하는 파일의 낱말을 세지 않는다. 세면 빌드한 PC에서만 통과한다.
find_program(git_executable NAMES git NO_CACHE)
if(NOT git_executable)
    message(STATUS "Skipped the repository case: git is not on PATH.")
    return()
endif()
write_source("examples/build/generated.cpp" "void read_color()\n{\n}\n")
expect_clean("A generated name outside a repository" "`read_color`는 `generated.cpp`에 있다.")
execute_process(COMMAND "${git_executable}" -c init.defaultBranch=main init --quiet "${root}" COMMAND_ERROR_IS_FATAL ANY)
write_source(".gitignore" "build/\ndocs/notes/\n")
expect_stale("A generated name in a repository" "`read_color`는 `generated.cpp`에 있다." "not in the code: read_color")
expect_output("A generated file in a repository" "not in the repository: generated.cpp")
# 무시하는 문서도 저장소에 들어가지 않으므로 보지 않는다.
write_source("docs/notes/draft.md" "`read_color`\n")
expect_clean("An ignored document" "`draw_sample`")
expect_output("An ignored document" "3 documents against")

# AppKit host를 창으로 띄워 입력 대본(LUIL_MACOS_INPUT_SCRIPT)을 돌리고 stderr 줄을 본다 (tests/CMakeLists.txt의 macOS 창 test).
#
#   cmake -DEXECUTABLE=<앱 실행 파일> -DSCRIPT=<대본> [-DARGUMENTS=<목록>] [-DEXPECT=<정규식 목록>] [-DONCE=<정규식 목록>]
#         [-DABSENT=<정규식 목록>] [-DACTIVE=ON] -P run_window_script.cmake
#
#  - 목록은 `%%`로 잇는다 (명령 줄의 `;`는 인자를 가른다).
#
#  - EXPECT의 정규식은 출력에 **차례대로** 나와야 한다 (CTest의 PASS_REGULAR_EXPRESSION은 하나만 맞아도 통과라 쓰지 않는다).
#  - ONCE의 정규식은 출력에 정확히 한 번 나와야 하고, ABSENT의 정규식은 나오지 않아야 한다.
#  - 대본의 마지막 줄은 `quit`이다. 앱이 60초 안에 끝나지 않으면 실패다.
#  - 대본의 `settle`이 기다린 활성 상태가 오지 않으면 실패다. 화면이 잠긴 동안만 예외다. 그때 시스템은 잠금 화면 말고는 어느 앱도
#    앞에 세우지 않는다. ACTIVE(활성이 있어야 볼 수 있는 test)는 앱을 띄우지 않고 그렇다고 적으며, CTest가 그 줄을 건너뜀으로 센다.
cmake_minimum_required(VERSION 3.25)

if(NOT EXECUTABLE OR NOT SCRIPT)
    message(FATAL_ERROR "run_window_script.cmake needs EXECUTABLE and SCRIPT.")
endif()
# 목록은 `%%`로 이어 온다 (tests/CMakeLists.txt의 luil_add_window_script_test).
foreach(name IN ITEMS ARGUMENTS EXPECT ONCE ABSENT)
    string(REPLACE "%%" ";" ${name} "${${name}}")
endforeach()

# 이 화면에서 앱이 활성을 얻을 수 없는가. 콘솔에 로그인한 세션이 없거나 그 화면이 잠겼으면 참이다.
function(luil_screen_unavailable out)
    execute_process(COMMAND /usr/sbin/ioreg -n Root -d1 OUTPUT_VARIABLE registry ERROR_QUIET RESULT_VARIABLE status)
    set("${out}" FALSE PARENT_SCOPE)
    # 상태를 읽지 못했으면 쓸 수 있다고 본다. 활성을 얻지 못한 test가 건너뛰지 않고 실패한다.
    if(NOT status EQUAL 0 OR NOT registry MATCHES "\"IOConsoleLocked\"")
        return()
    endif()
    string(REGEX MATCH "{[^{}]*\"kCGSSessionOnConsoleKey\"=Yes[^{}]*}" session "${registry}")
    if(registry MATCHES "\"IOConsoleLocked\" = Yes" OR session STREQUAL "" OR session MATCHES "\"CGSSessionScreenIsLocked\"=Yes")
        set("${out}" TRUE PARENT_SCOPE)
    endif()
endfunction()

# tests/CMakeLists.txt의 SKIP_REGULAR_EXPRESSION이 찾는 줄이다.
set(skip_line "luil window test: skipped, the screen is locked")

luil_screen_unavailable(unavailable)
if(ACTIVE AND unavailable)
    message("${skip_line}")
    return()
endif()

execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env "LUIL_MACOS_INPUT_SCRIPT=${SCRIPT}" "${EXECUTABLE}" ${ARGUMENTS}
    OUTPUT_VARIABLE output
    ERROR_VARIABLE output
    RESULT_VARIABLE result
    TIMEOUT 60)
message("${output}")
if(NOT result EQUAL 0)
    message(FATAL_ERROR "The app ended with ${result}.")
endif()
if(output MATCHES "luil script: settle (active|inactive) timed out")
    set(timed_out "${CMAKE_MATCH_0}")
    # 도는 동안 잠겼을 수 있다.
    luil_screen_unavailable(unavailable)
    if(NOT unavailable)
        message(FATAL_ERROR "The screen is not locked, but the app did not reach the state: ${timed_out}")
    endif()
    if(ACTIVE)
        message("${skip_line}")
        return()
    endif()
endif()

set(rest "${output}")
foreach(pattern IN LISTS EXPECT)
    string(REGEX MATCH "${pattern}" found "${rest}")
    if(found STREQUAL "")
        message(FATAL_ERROR "Expected, in order: ${pattern}")
    endif()
    string(FIND "${rest}" "${found}" position)
    string(LENGTH "${found}" length)
    math(EXPR position "${position} + ${length}")
    string(SUBSTRING "${rest}" ${position} -1 rest)
endforeach()

foreach(pattern IN LISTS ONCE)
    string(REGEX MATCHALL "${pattern}" found "${output}")
    list(LENGTH found count)
    if(NOT count EQUAL 1)
        message(FATAL_ERROR "Expected exactly once (${count} times): ${pattern}")
    endif()
endforeach()

foreach(pattern IN LISTS ABSENT)
    string(REGEX MATCH "${pattern}" found "${output}")
    if(NOT found STREQUAL "")
        message(FATAL_ERROR "Not expected: ${found}")
    endif()
endforeach()

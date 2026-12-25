# 실행기(inactive_launcher.cpp)가 띄운 명령의 끝 코드와 출력, 인자를 그대로 넘기는지 본다.
# 인자: LAUNCHER(실행기의 경로), BINARY_DIR.

set(work "${BINARY_DIR}/inactive-launcher-test")
file(REMOVE_RECURSE "${work}")
# 빈칸이 든 경로의 script가 받은 인자를 적고 정한 코드로 끝난다.
set(child "${work}/child folder/child.cmake")
file(WRITE "${child}" [=[
math(EXPR last "${CMAKE_ARGC} - 1")
message(STATUS "argument: [${CMAKE_ARGV${last}}]")
message("on stderr")
cmake_language(EXIT 7)
]=])
set(argument "Focus, \"quoted\" and spaced")
execute_process(
    COMMAND "${LAUNCHER}" "${CMAKE_COMMAND}" -P "${child}" -- "${argument}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE errors)
if(NOT result EQUAL 7)
    message(FATAL_ERROR "The exit code was not passed on: ${result}\n${output}\n${errors}")
endif()
string(FIND "${output}" "argument: [${argument}]" found)
if(found EQUAL -1)
    message(FATAL_ERROR "The arguments or the output were changed.\n${output}\n${errors}")
endif()
if(NOT errors MATCHES "on stderr")
    message(FATAL_ERROR "The error output was not passed on.\n${output}\n${errors}")
endif()

# 띄우지 못한 것은 시험이 통과하거나 건너뛴 것으로 읽히지 않는다.
execute_process(COMMAND "${LAUNCHER}" "${work}/missing.exe" RESULT_VARIABLE result OUTPUT_QUIET ERROR_VARIABLE errors)
if(NOT result EQUAL 125 OR NOT errors MATCHES "CreateProcess failed")
    message(FATAL_ERROR "A missing executable was not reported: ${result}\n${errors}")
endif()

file(REMOVE_RECURSE "${work}")

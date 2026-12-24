cmake_minimum_required(VERSION 4.2)

# GameActivity 설치본과 핀의 대조(cmake/dependencies/game_activity.cmake)를 지어낸 폴더로 본다.
# 여기서 빌드하지 않는 Android 구성의 검사다.
# 인자: SOURCE_DIR(luil 소스 트리), BINARY_DIR. `CHECK_ROOT`를 주면 그 설치본 하나를 대조한다.

if(DEFINED CHECK_ROOT)
    include("${SOURCE_DIR}/cmake/dependencies/game_activity.cmake")
    luil_check_game_activity_pin("${CHECK_ROOT}" "${CHECK_PIN}" version)
    message(STATUS "matched ${version}")
    return()
endif()

set(work "${BINARY_DIR}/game-activity-pin-test")
file(REMOVE_RECURSE "${work}")
file(WRITE "${work}/pin.json" [=[{ "version": "4.4.2", "asset": { "sha256": "abcdef" } }]=])

function(check case_name installed_json result_variable output_variable)
    file(MAKE_DIRECTORY "${work}/${case_name}")
    if(NOT installed_json STREQUAL "")
        file(WRITE "${work}/${case_name}/VERSION.json" "${installed_json}")
    endif()
    execute_process(
        COMMAND "${CMAKE_COMMAND}" "-DSOURCE_DIR=${SOURCE_DIR}" "-DBINARY_DIR=${BINARY_DIR}"
            "-DCHECK_ROOT=${work}/${case_name}" "-DCHECK_PIN=${work}/pin.json" -P "${CMAKE_CURRENT_LIST_FILE}"
        RESULT_VARIABLE result
        OUTPUT_VARIABLE output
        ERROR_VARIABLE errors)
    set(${result_variable} "${result}" PARENT_SCOPE)
    set(${output_variable} "${output}\n${errors}" PARENT_SCOPE)
endfunction()

function(expect_match case_name installed_json)
    check("${case_name}" "${installed_json}" result output)
    if(NOT result EQUAL 0 OR NOT output MATCHES "matched 4\\.4\\.2")
        message(FATAL_ERROR "The package of ${case_name} was not accepted:\n${output}")
    endif()
endfunction()

function(expect_mismatch case_name installed_json expected_text)
    check("${case_name}" "${installed_json}" result output)
    if(result EQUAL 0)
        message(FATAL_ERROR "The package of ${case_name} was accepted.")
    endif()
    # 진단은 줄을 접어 찍힌다. 공백을 고르게 한 뒤 견준다.
    string(REGEX REPLACE "[ \t\r\n]+" " " folded "${output}")
    foreach(expected IN ITEMS "does not match the pin file" "${expected_text}")
        string(FIND "${folded}" "${expected}" found)
        if(found EQUAL -1)
            message(FATAL_ERROR "${case_name} stopped for another reason.\nExpected: ${expected}\nGot: ${output}")
        endif()
    endforeach()
endfunction()

expect_match(same [=[{ "version": "4.4.2", "sha256": "abcdef" }]=])
expect_match(upper_hash [=[{ "version": "4.4.2", "sha256": "ABCDEF" }]=])
expect_mismatch(old_version [=[{ "version": "4.0.0", "sha256": "abcdef" }]=] "installed: 4.0.0")
expect_mismatch(other_archive [=[{ "version": "4.4.2", "sha256": "000000" }]=] "sha256 000000")
expect_mismatch(no_manifest "" "not recorded")
expect_mismatch(broken_manifest "{" "not recorded")

# 저장소의 핀이 이 검사가 읽는 꼴이다. 핀에서 지어낸 설치본은 맞아야 한다.
file(READ "${SOURCE_DIR}/third_party/game-activity-prep.json" pin_text)
string(JSON pinned_version GET "${pin_text}" version)
string(JSON pinned_sha256 GET "${pin_text}" asset sha256)
file(WRITE "${work}/repository/VERSION.json" "{ \"version\": \"${pinned_version}\", \"sha256\": \"${pinned_sha256}\" }")
include("${SOURCE_DIR}/cmake/dependencies/game_activity.cmake")
luil_check_game_activity_pin("${work}/repository" "${SOURCE_DIR}/third_party/game-activity-prep.json" version)

file(REMOVE_RECURSE "${work}")

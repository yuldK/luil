# tests/subdirectory_consumer를 configure해 부모 scope에서 만든 고지와 .rc를 본다.
# 인자: BINARY_DIR, SOURCE_DIR(luil 소스 트리), CONFIG, GENERATOR, PLATFORM, SKIA_ROOT, SKIA_BUILD_DEBUG,
#       SKIA_BUILD_RELEASE, WEBVIEW2_ROOT.
set(work "${BINARY_DIR}/subdirectory-consumer-${CONFIG}")
# 앞선 실행의 캐시가 남으면 기본 구성이 아닌 값으로 configure한다.
file(REMOVE_RECURSE "${work}")
set(generator_options -G "${GENERATOR}")
if(PLATFORM)
    list(APPEND generator_options -A "${PLATFORM}")
endif()
execute_process(
    COMMAND "${CMAKE_COMMAND}" -S "${SOURCE_DIR}/tests/subdirectory_consumer" -B "${work}"
        ${generator_options}
        "-DCMAKE_CONFIGURATION_TYPES=${CONFIG}" "-DCMAKE_BUILD_TYPE=${CONFIG}"
        "-DLUIL_CHECKOUT=${SOURCE_DIR}"
        "-DLUIL_SKIA_ROOT=${SKIA_ROOT}"
        "-DLUIL_SKIA_BUILD_DEBUG=${SKIA_BUILD_DEBUG}"
        "-DLUIL_SKIA_BUILD_RELEASE=${SKIA_BUILD_RELEASE}"
        "-DLUIL_WEBVIEW2_ROOT=${WEBVIEW2_ROOT}"
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE errors)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "The subdirectory consumer did not configure.\n${output}\n${errors}")
endif()

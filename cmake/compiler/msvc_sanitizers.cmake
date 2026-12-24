include_guard(GLOBAL)

# MSVC의 AddressSanitizer와 libFuzzer 구성이다 (LUIL_ENABLE_ASAN, LUIL_BUILD_FUZZERS).
# 개발용 구성이라 라이브러리를 배포하거나 설치하는 데 쓰지 않는다 (docs/concepts/build-system.md의 "메모리 오류 검사"와 "퍼징").

# 이 구성에서 돌 수 있는지 본다.
#  - `/fsanitize=address`는 Debug가 거는 `/RTC1`과 함께 설 수 없다. 최적화한 구성만 받는다.
#  - 계측한 정적 라이브러리는 ASan 런타임이 있는 실행 파일에만 링크된다. 남의 프로젝트 아래에 들어간 luil에는 켜지 않는다.
function(luil_validate_msvc_sanitizers)
    if(NOT PROJECT_IS_TOP_LEVEL)
        message(FATAL_ERROR "LUIL_ENABLE_ASAN is for luil's own development builds, not for a consumer project.")
    endif()
    if(CMAKE_CONFIGURATION_TYPES)
        set(configurations "${CMAKE_CONFIGURATION_TYPES}")
    else()
        set(configurations "${CMAKE_BUILD_TYPE}")
    endif()
    if("Debug" IN_LIST configurations)
        message(FATAL_ERROR
            "LUIL_ENABLE_ASAN needs an optimized configuration: /fsanitize=address conflicts with /RTC1 of Debug.\n"
            "Use -DCMAKE_CONFIGURATION_TYPES=Release (preset vs2026-asan).")
    endif()
endfunction()

# 뒤에 세우는 모든 target(Catch2·md4c·라이브러리·test)에 ASan을 건다. 의존성을 찾기 전에 부른다.
# 한쪽만 계측하면 같은 표준 라이브러리 형을 두 가지로 컴파일한 꼴이 된다.
#  - 표준 라이브러리의 컨테이너 주석은 끈다. Skia 패키지는 ASan 없이 지은 것이라 주석이 켜진 개체와 링크되지 않고
#    (LNK2038), Skia가 바꾼 컨테이너의 크기를 주석이 따라가지 못한다. heap·stack·전역의 경계 검사는 그대로다.
#  - 보고의 줄 번호를 위해 최적화한 구성에도 debug 정보를 둔다 (C5072).
macro(luil_enable_msvc_asan)
    add_compile_options(
        "$<$<COMPILE_LANG_AND_ID:C,MSVC>:/fsanitize=address;/Zi>"
        "$<$<COMPILE_LANG_AND_ID:CXX,MSVC>:/fsanitize=address;/Zi>")
    add_compile_definitions("$<$<COMPILE_LANGUAGE:CXX>:_DISABLE_STL_ANNOTATION>")
    add_link_options(/INCREMENTAL:NO /DEBUG)
endmacro()

# Skia 헤더의 배치를 ASan 없이 지은 패키지와 맞춘다 (skia_asan_layout.h에 이유가 있다).
function(luil_match_skia_asan_layout skia_target)
    target_compile_options("${skia_target}" INTERFACE
        "$<$<COMPILE_LANG_AND_ID:CXX,MSVC>:/FI${LUIL_CMAKE_DIRECTORY}/compiler/skia_asan_layout.h>")
endfunction()

# libFuzzer의 coverage 계측을 건다. 퍼징 실행 파일과 그것이 부르는 라이브러리에만 쓴다.
# 계측한 개체가 `main`까지 담은 libFuzzer 라이브러리를 링커에 알리므로, 실행 파일에는 `LLVMFuzzerTestOneInput`만 둔다.
function(luil_instrument_for_fuzzing)
    foreach(target IN LISTS ARGN)
        target_compile_options("${target}" PRIVATE
            "$<$<COMPILE_LANG_AND_ID:C,MSVC>:/fsanitize=fuzzer>"
            "$<$<COMPILE_LANG_AND_ID:CXX,MSVC>:/fsanitize=fuzzer>")
    endforeach()
endfunction()

function(luil_collect_executables variable directory)
    set(executables)
    get_property(targets DIRECTORY "${directory}" PROPERTY BUILDSYSTEM_TARGETS)
    foreach(target IN LISTS targets)
        get_target_property(target_type "${target}" TYPE)
        if(target_type STREQUAL "EXECUTABLE")
            list(APPEND executables "${target}")
        endif()
    endforeach()
    get_property(subdirectories DIRECTORY "${directory}" PROPERTY SUBDIRECTORIES)
    foreach(subdirectory IN LISTS subdirectories)
        luil_collect_executables(nested "${subdirectory}")
        list(APPEND executables ${nested})
    endforeach()
    set("${variable}" ${executables} PARENT_SCOPE)
endfunction()

# ASan 런타임 DLL을 실행 파일마다 그 옆에 둔다. 모든 target을 세운 뒤에 부른다.
#  - 런타임은 늘 DLL이다. 빌드 뒤에 실행 파일을 불러 test를 찾는 단계(catch_discover_tests)부터 필요하다.
#  - 복사는 target 하나가 한다. 같은 폴더에 놓이는 실행 파일들이 저마다 복사하면 병렬 빌드에서 서로의 파일을 막는다.
function(luil_deploy_msvc_asan_runtime)
    get_filename_component(compiler_directory "${CMAKE_CXX_COMPILER}" DIRECTORY)
    set(runtime "${compiler_directory}/clang_rt.asan_dynamic-x86_64.dll")
    if(NOT EXISTS "${runtime}")
        message(FATAL_ERROR
            "The AddressSanitizer runtime was not found: ${runtime}\n"
            "Install the \"C++ AddressSanitizer\" component of Visual Studio.")
    endif()

    luil_collect_executables(executables "${PROJECT_SOURCE_DIR}")
    set(commands)
    foreach(executable IN LISTS executables)
        list(APPEND commands
            COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:${executable}>"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${runtime}" "$<TARGET_FILE_DIR:${executable}>")
    endforeach()
    if(NOT commands)
        return()
    endif()
    add_custom_target(luil_asan_runtime ${commands}
        COMMENT "Copying the AddressSanitizer runtime"
        VERBATIM)
    luil_set_ide_folder("Tooling" luil_asan_runtime)
    foreach(executable IN LISTS executables)
        add_dependencies("${executable}" luil_asan_runtime)
    endforeach()
endfunction()

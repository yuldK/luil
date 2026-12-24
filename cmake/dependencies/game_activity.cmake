include_guard(GLOBAL)

# GameActivity의 네이티브 절반이다 (scripts/fetch_game_activity.ps1).
# Android 앱 host가 쓰는 헤더와 arm64-v8a 정적 라이브러리를 imported target으로 노출한다.
# CMake는 네트워크를 건드리지 않고 이미 존재하는 파일만 검사하며, 설치본의 판을 핀과 대조한다.
#
# AGP의 prefab을 거치지 않고 luil의 CMake가 직접 링크한다. luil 라이브러리는 Gradle
# 없이 CMake만으로 세우기 때문이다 (docs/android-design.md).
#  - 라이브러리의 abi.json은 c++_shared·NDK 23으로 적혀 있다. prefab이면 c++_static
#    소비자를 거절하는 조합이지만, 직접 링크해 보면 libc++ 기호를 c++_static이 그대로
#    채우고 libc++_shared.so 의존이 생기지 않는다 (2026-10-02, NDK r27d).
#  - 정적 라이브러리의 JNI 진입점은 앱 코드가 부르지 않으므로 링커가 버린다.
#    `-u`로 그 기호를 붙잡아 진입점이 끌어오는 나머지가 함께 남게 한다.
# 설치본이 핀이 말하는 그 판인지 본다. Java 절반은 Gradle이 핀의 판번으로 받으므로
# (examples/android), 핀을 올리고 다시 받지 않으면 두 절반의 판번이 어긋난 채 빌드되고
# 실행 중에야 깨진다. 판정의 근거는 설치본이 스스로 적어 둔 VERSION.json이다.
# 같으면 판번을 `version_variable`에 담는다.
function(luil_check_game_activity_pin package_root pin_file version_variable)
    if(NOT EXISTS "${pin_file}")
        message(FATAL_ERROR "The GameActivity pin file was not found: ${pin_file}")
    endif()
    file(READ "${pin_file}" pin_text)
    string(JSON pinned_version GET "${pin_text}" version)
    string(JSON pinned_sha256 GET "${pin_text}" asset sha256)

    # 읽지 못한 값은 비워 두어 "다르다"가 되게 한다.
    set(installed_version "")
    set(installed_sha256 "")
    if(EXISTS "${package_root}/VERSION.json")
        file(READ "${package_root}/VERSION.json" installed_text)
        string(JSON installed_version ERROR_VARIABLE version_error GET "${installed_text}" version)
        if(version_error)
            set(installed_version "")
        endif()
        string(JSON installed_sha256 ERROR_VARIABLE sha256_error GET "${installed_text}" sha256)
        if(sha256_error)
            set(installed_sha256 "")
        endif()
    endif()

    string(TOLOWER "${pinned_sha256}" pinned_sha256)
    string(TOLOWER "${installed_sha256}" installed_sha256)
    if(NOT installed_version STREQUAL pinned_version OR NOT installed_sha256 STREQUAL pinned_sha256)
        if(installed_version STREQUAL "")
            set(installed_text "not recorded (no readable VERSION.json)")
        else()
            set(installed_text "${installed_version}, sha256 ${installed_sha256}")
        endif()
        message(FATAL_ERROR
            "The GameActivity package does not match the pin file.\n"
            "Package  : ${package_root}\n"
            "installed: ${installed_text}\n"
            "pinned   : ${pinned_version}, sha256 ${pinned_sha256}\n"
            "Gradle fetches the Java half at the pinned version, so the two halves "
            "would not match at run time.\n"
            "Fetch it: pwsh -File scripts/fetch_game_activity.ps1\n"
            "The script only replaces a folder it installed: delete the folder "
            "first if it has no VERSION.json.")
    endif()
    set(${version_variable} "${pinned_version}" PARENT_SCOPE)
endfunction()

function(luil_find_game_activity)
    set(library "${LUIL_GAME_ACTIVITY_ROOT}/lib/libgame-activity_static.a")
    if(NOT EXISTS "${LUIL_GAME_ACTIVITY_ROOT}/include/game-activity/native_app_glue/android_native_app_glue.h"
        OR NOT EXISTS "${library}")
        message(FATAL_ERROR
            "The GameActivity package was not found: ${LUIL_GAME_ACTIVITY_ROOT}\n"
            "Fetch it: pwsh -File scripts/fetch_game_activity.ps1\n"
            "It downloads the AAR pinned by third_party/game-activity-prep.json and "
            "keeps only the native headers and the arm64-v8a static library.")
    endif()

    get_filename_component(pin_file
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../../third_party/game-activity-prep.json" ABSOLUTE)
    luil_check_game_activity_pin("${LUIL_GAME_ACTIVITY_ROOT}" "${pin_file}" version)
    # 핀이나 설치본이 바뀌면 다시 구성해 대조한다.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${pin_file}" "${LUIL_GAME_ACTIVITY_ROOT}/VERSION.json")

    if(TARGET luil_game_activity)
        return()
    endif()

    add_library(luil_game_activity_static STATIC IMPORTED GLOBAL)
    set_target_properties(luil_game_activity_static PROPERTIES
        IMPORTED_LOCATION "${library}")

    add_library(luil_game_activity INTERFACE)
    target_include_directories(luil_game_activity SYSTEM INTERFACE "${LUIL_GAME_ACTIVITY_ROOT}/include")
    target_link_libraries(luil_game_activity
        INTERFACE
            luil_game_activity_static
            android
            log)
    target_link_options(luil_game_activity INTERFACE
        "LINKER:-u,Java_com_google_androidgamesdk_GameActivity_initializeNativeCode")
    add_library(luil::game_activity ALIAS luil_game_activity)

    message(STATUS "GameActivity: ${LUIL_GAME_ACTIVITY_ROOT} (${version})")
endfunction()

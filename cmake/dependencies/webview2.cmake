include_guard(GLOBAL)

# WebView2 SDK는 배포된 패키지로 온다 (scripts/fetch_webview2.ps1).
# 패키지에서 우리가 쓰는 것은 넷뿐이다 — 헤더 둘, 정적 로더 하나, 라이선스 하나.
# CMake는 네트워크를 건드리지 않고 이미 존재하는 파일만 검사해 imported target으로
# 노출한다.
#
# **flavor 축이 없다.** Skia와 갈리는 자리다: `WebView2LoaderStatic.lib`는 Chromium이
# `/Zl`(기본 라이브러리 이름 생략)로 낸 **CRT 중립** 아카이브라 CRT DEFAULTLIB 지시자도
# `_ITERATOR_DEBUG_LEVEL` FAILIFMISMATCH도 없고, `/MT`·`/MTd`·`/MD`·`/MDd` 넷 다
# LNK 진단 없이 링크된다 (docs/webview-composition-design.md).
# 그래서 아카이브가 아키텍처당 하나이고, 그것이 옳다 — 여기에
# `IMPORTED_CONFIGURATIONS`와 per-config location을 두면 없는 구분을 지어내는 것이다.

# 설치본이 핀이 말하는 그 판인지 본다. 핀을 올리고 받기 스크립트를 다시 돌리지 않으면 파일 검사만으로는 옛 SDK로
# 조용히 빌드된다. 판정의 근거는 받기 스크립트가 설치본에 적은 VERSION.json이고, 없으면 손으로 둔 폴더라 지나간다.
#  - 있는데 읽지 못하면 따로 알린다. 받기 스크립트가 제 것으로 알아보지 못하는 폴더라 먼저 지워야 한다.
function(luil_check_webview2_pin package_root pin_file)
    if(DEFINED LUIL_CHECK_DEPENDENCY_PINS AND NOT LUIL_CHECK_DEPENDENCY_PINS)
        return()
    endif()
    if(NOT EXISTS "${package_root}/VERSION.json")
        return()
    endif()
    if(NOT EXISTS "${pin_file}")
        message(FATAL_ERROR "The WebView2 pin file was not found: ${pin_file}")
    endif()
    file(READ "${pin_file}" pin_text)
    file(READ "${package_root}/VERSION.json" installed_text)
    string(JSON pinned_version GET "${pin_text}" version)
    string(JSON pinned_sha256 GET "${pin_text}" asset sha256)

    string(JSON version_type ERROR_VARIABLE version_type_error TYPE "${installed_text}" version)
    string(JSON sha256_type ERROR_VARIABLE sha256_type_error TYPE "${installed_text}" sha256)
    string(JSON installed_version ERROR_VARIABLE version_error GET "${installed_text}" version)
    if(version_error)
        set(installed_version "")
    endif()
    string(JSON installed_sha256 ERROR_VARIABLE sha256_error GET "${installed_text}" sha256)
    if(sha256_error)
        set(installed_sha256 "")
    endif()
    if(NOT version_type STREQUAL "STRING" OR NOT sha256_type STREQUAL "STRING")
        message(FATAL_ERROR
            "The WebView2 SDK package's VERSION.json could not be read, so the package cannot be compared with the pin file.\n"
            "Package: ${package_root}\n"
            "Pin    : ${pin_file}\n"
            "The fetch script only replaces a folder it can recognise by that file. "
            "Delete the folder first, then fetch it:\n"
            "  pwsh -File scripts/fetch_webview2.ps1\n"
            "To build with this package anyway, set LUIL_CHECK_DEPENDENCY_PINS=OFF.")
    endif()
    string(JSON incomplete ERROR_VARIABLE incomplete_error GET "${installed_text}" incomplete)
    if(incomplete_error)
        set(incomplete FALSE)
    endif()
    # 받기 스크립트는 설치를 시작할 때 두 칸을 비워 적고 끝나면 채운다. 끊긴 폴더는 다시 돌린 스크립트가 갈아 끼운다.
    if(installed_version STREQUAL "" OR installed_sha256 STREQUAL "")
        set(incomplete TRUE)
    endif()

    string(TOLOWER "${pinned_sha256}" pinned_sha256)
    string(TOLOWER "${installed_sha256}" installed_sha256)
    if(incomplete OR NOT installed_version STREQUAL pinned_version OR NOT installed_sha256 STREQUAL pinned_sha256)
        set(state "")
        if(incomplete)
            set(state " (the installation is incomplete)")
        endif()
        message(FATAL_ERROR
            "The WebView2 SDK package does not match the pin file.\n"
            "Package  : ${package_root}\n"
            "installed: ${installed_version}, sha256 ${installed_sha256}${state}\n"
            "pinned   : ${pinned_version}, sha256 ${pinned_sha256}\n"
            "Fetch it:\n  pwsh -File scripts/fetch_webview2.ps1\n"
            "To build with this package anyway, set LUIL_CHECK_DEPENDENCY_PINS=OFF.")
    endif()
endfunction()

function(luil_find_webview2)
    if(NOT IS_DIRECTORY "${LUIL_WEBVIEW2_ROOT}"
        OR NOT EXISTS "${LUIL_WEBVIEW2_ROOT}/WebView2.h")
        message(FATAL_ERROR
            "The WebView2 SDK package was not found: ${LUIL_WEBVIEW2_ROOT}\n"
            "Fetch it:\n  pwsh -File scripts/fetch_webview2.ps1\n"
            "It downloads the package pinned by third_party/webview2-prep.json - "
            "two headers, one static loader and the licence, nothing else "
            "(13 MB, no NuGet client needed).\n"
            "The Evergreen Runtime that renders pages is a separate install and "
            "is not needed to build.")
    endif()

    foreach(component IN ITEMS
        "WebView2EnvironmentOptions.h"
        "WebView2LoaderStatic.lib"
        "LICENSE.txt")
        if(NOT EXISTS "${LUIL_WEBVIEW2_ROOT}/${component}")
            message(FATAL_ERROR
                "The WebView2 SDK package is incomplete: "
                "${LUIL_WEBVIEW2_ROOT}/${component}\n"
                "Fetch it again:\n  pwsh -File scripts/fetch_webview2.ps1 -Force")
        endif()
    endforeach()

    # 핀은 설치본 config 옆의 것이 먼저다. 빌드 트리에서는 third_party의 것이다.
    set(pin_file "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/webview2-prep.json")
    if(NOT EXISTS "${pin_file}")
        get_filename_component(pin_file
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../../third_party/webview2-prep.json" ABSOLUTE)
    endif()
    luil_check_webview2_pin("${LUIL_WEBVIEW2_ROOT}" "${pin_file}")
    if(EXISTS "${pin_file}" AND EXISTS "${LUIL_WEBVIEW2_ROOT}/VERSION.json")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
            "${pin_file}" "${LUIL_WEBVIEW2_ROOT}/VERSION.json")
    endif()

    # 설치본의 config는 `find_package(luil)`마다 이 함수를 다시 부른다. 전역 target은 한 번만 세운다.
    if(TARGET luil_webview2)
        return()
    endif()

    add_library(luil_webview2_loader STATIC IMPORTED GLOBAL)
    set_target_properties(luil_webview2_loader PROPERTIES
        IMPORTED_LOCATION "${LUIL_WEBVIEW2_ROOT}/WebView2LoaderStatic.lib")

    add_library(luil_webview2 INTERFACE)
    # SYSTEM으로 노출한다. 헤더가 지금은 /W4 /WX에 깨끗하지만, 판번이 오르며 바뀔
    # 것을 우리 /WX가 지고 갈 이유가 없다 (Skia·nlohmann과 같은 판단이다).
    target_include_directories(luil_webview2 SYSTEM INTERFACE "${LUIL_WEBVIEW2_ROOT}")
    target_link_libraries(luil_webview2
        INTERFACE
            luil_webview2_loader
            # 로더가 요구하는 것이다. ole32·uuid는 아카이브의 /DEFAULTLIB이 스스로
            # 끌어오지만 advapi32는 그러지 않는다 — 없으면 레지스트리·ETW·토큰
            # 기호 12개가 LNK2019로 남는다.
            advapi32)
    add_library(luil::webview2 ALIAS luil_webview2)

    message(STATUS "WebView2 SDK: ${LUIL_WEBVIEW2_ROOT}")
endfunction()

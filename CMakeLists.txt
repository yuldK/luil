cmake_minimum_required(VERSION 4.2.0 FATAL_ERROR)

cmake_policy(SET CMP0091 NEW)

# 최상위 빌드에서는 Skia 산출물(/MT·/MTd)과 맞는 정적 CRT를 강제한다.
# 소비자 프로젝트의 하위로 포함될 때는 소비자의 런타임 설정을 그대로 따른다.
if(NOT DEFINED PROJECT_NAME)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

project(luil VERSION 0.1.0 LANGUAGES C CXX)

# 대상 플랫폼이다. 플랫폼을 모르는 층(luil_core)은 어디서나 같고, 그 위의 조립과
# 검사·Skia 계약이 여기서 갈린다 (docs/android-design.md).
#  - Android는 core·GameActivity 앱 host·예제를 세운다 (APK 포장은 examples/android의 Gradle).
#  - macOS는 core·AppKit host(luil)·예제·test를 세운다.
# 아래의 플랫폼 갈래는 모두 이 이름으로 가른다. "Windows가 아니면 Android"처럼 나머지로
# 받는 갈래를 두지 않는다 — 플랫폼이 하나 더 늘 때 조용히 남의 설정을 받게 된다.
if(CMAKE_SYSTEM_NAME STREQUAL "Android")
    set(LUIL_PLATFORM "android")
elseif(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    # iPhone·iPad다. 기기(iphoneos)와 Apple Silicon 시뮬레이터(iphonesimulator)를 같은 이름으로 받고,
    # 어느 쪽인지는 SDK로 가른다 (LUIL_IOS_SIMULATOR). 플랫폼 조립(UIKit)이 Objective-C++다.
    set(LUIL_PLATFORM "ios")
    enable_language(OBJCXX)
    if(CMAKE_OSX_SYSROOT MATCHES "[Ss]imulator")
        set(LUIL_IOS_SIMULATOR TRUE)
    else()
        set(LUIL_IOS_SIMULATOR FALSE)
    endif()
elseif(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    set(LUIL_PLATFORM "macos")
    # 플랫폼 조립이 Objective-C++(.mm)다. core는 C++만 쓴다.
    enable_language(OBJCXX)
elseif(WIN32)
    set(LUIL_PLATFORM "windows")
    # 실행 파일 resource(.rc)는 Windows에만 있다.
    enable_language(RC)
else()
    message(FATAL_ERROR
        "luil supports Windows 11 x64, Android arm64, macOS arm64 and iOS arm64. "
        "${CMAKE_SYSTEM_NAME} is not supported.")
endif()

# Catch2 등 외부 target을 라이브러리와 같은 CRT로 맞출 때 쓴다.
set(LUIL_MSVC_RUNTIME_LIBRARY "${CMAKE_MSVC_RUNTIME_LIBRARY}")

set(LUIL_CXX_STANDARD 20)
set(LUIL_MINIMUM_MSVC_VERSION 1940)
set(LUIL_MINIMUM_WINDOWS_SDK_VERSION "10.0.22621.0")
set(LUIL_TARGET_ARCHITECTURE "x64")
set(LUIL_SUPPORTED_GENERATORS
    "Visual Studio 17 2022"
    "Visual Studio 18 2026"
)
# macOS의 대상이다. Skia 패키지(mac-arm64)가 정한 것과 같아야 한다.
#  - 아키텍처는 arm64 하나다. 패키지가 그것만 담는다.
#  - 최소 판은 패키지의 배포 하한(toolchain.json의 macos_deployment_target)과 같은 11이다.
#    libc++의 부동소수점 `to_chars`(chrono·`std::format`의 실수 서식)는 13.3부터라 쓰지 않는다.
set(LUIL_MACOS_ARCHITECTURE "arm64")
set(LUIL_MINIMUM_MACOS_VERSION "11.0")
# iOS는 기기와 시뮬레이터 모두 arm64다 (skia-prep의 ios-arm64·ios-arm64-simulator). 하한은 패키지와 같은 15.0이다.
set(LUIL_IOS_ARCHITECTURE "arm64")
set(LUIL_MINIMUM_IOS_VERSION "15.0")

set(LUIL_CMAKE_DIRECTORY "${PROJECT_SOURCE_DIR}/cmake")
set(LUIL_THIRD_PARTY_DIRECTORY "${PROJECT_SOURCE_DIR}/third_party")
# 공개 헤더는 include/luil/ 아래에 있고 소비자는 이 디렉터리 하나만 본다.
# `#include "luil/..."` 접두가 소비자의 include 공간을 오염시키지 않는다.
# src/에는 구현과 비공개 header(win32 내부)만 남는다.
set(LUIL_INCLUDE_DIRECTORY "${PROJECT_SOURCE_DIR}/include")
set(LUIL_SOURCE_DIRECTORY "${PROJECT_SOURCE_DIR}/src")
set(LUIL_TEST_DIRECTORY "${PROJECT_SOURCE_DIR}/tests")
set(LUIL_ASSET_DIRECTORY "${PROJECT_SOURCE_DIR}/assets/codicons")
set(LUIL_GENERATED_DIRECTORY "${PROJECT_BINARY_DIR}/generated")
set(LUIL_GENERATED_INCLUDE_DIRECTORY "${LUIL_GENERATED_DIRECTORY}/include")
set(LUIL_GENERATED_CODICONS
    "${LUIL_GENERATED_INCLUDE_DIRECTORY}/luil/generated/codicons.h")
# 키 컬러 정의는 JSON에서 빌드 시점에 만든다.
# 소비자는 자기 카탈로그 JSON으로 바꿔칠 수 있다
# (같은 스키마여야 하며 LUIL_DEFAULT_ACCENT_ID를 담아야 한다).
set(LUIL_ACCENT_CATALOG "${PROJECT_SOURCE_DIR}/assets/accents.json"
    CACHE FILEPATH "Accent catalog JSON embedded at build time.")
set(LUIL_DEFAULT_ACCENT_ID "mint" CACHE STRING "Default accent id in the embedded catalog.")
if(NOT LUIL_DEFAULT_ACCENT_ID MATCHES "^[a-z0-9-]+$" OR LUIL_DEFAULT_ACCENT_ID STREQUAL "system")
    message(FATAL_ERROR "LUIL_DEFAULT_ACCENT_ID must be a non-reserved accent id.")
endif()
configure_file("${LUIL_CMAKE_DIRECTORY}/accent_defaults.h.in"
    "${LUIL_GENERATED_INCLUDE_DIRECTORY}/luil/generated/accent_defaults.h" @ONLY)
set(LUIL_GENERATED_ACCENTS
    "${LUIL_GENERATED_INCLUDE_DIRECTORY}/luil/generated/accents.h")
# 중립 색·tone·치수(스타일)도 JSON에서 빌드 시점에 만든다.
# 소비자는 자기 파일로 바꿔칠 수 있다 (같은 스키마여야 한다 — 생성 script가 검사한다).
set(LUIL_STYLE "${PROJECT_SOURCE_DIR}/assets/style.json"
    CACHE FILEPATH "Style JSON (neutral palettes, accent tones, metrics) embedded at build time.")
set(LUIL_GENERATED_STYLE
    "${LUIL_GENERATED_INCLUDE_DIRECTORY}/luil/generated/ui_style.h")
# 내부 문자열 표는 설치하지 않는다. 공개 생성 헤더와 다른 경로에 둔다.
set(LUIL_GENERATED_PRIVATE_INCLUDE_DIRECTORY "${LUIL_GENERATED_DIRECTORY}/private")
# 이름 붙은 프리셋(색 테마와 모양 세트)의 폴더다. `<id>.json` 하나가 프리셋 하나이고, 파일을 더하면 목록에 선다
# (docs/theme-preset-design.md). 소비자는 자기 폴더로 바꾸거나, 빈 값으로 두어 프리셋 없이 지을 수 있다.
set(LUIL_STYLE_PRESETS "${PROJECT_SOURCE_DIR}/assets/styles"
    CACHE PATH "Style preset directory (one <id>.json per preset) embedded at build time. Empty for none.")
set(LUIL_GENERATED_STYLE_PRESETS
    "${LUIL_GENERATED_PRIVATE_INCLUDE_DIRECTORY}/luil/generated/style_presets.h")
# 라이브러리 기본 문구의 문자열 표도 JSON에서 빌드 시점에 만든다 (docs/i18n-design.md). 내부 표라 같은 자리에 둔다.
# 소비자는 자기 폴더로 통째로 바꿔칠 수 있다. 키 집합은 저장소의 assets/strings/ko.json과 같아야 하고 기본 언어는 ko다.
# `ja.json`을 더하면 라이브러리 기본 문구에 일본어가 선다. 생성 script가 검사한다.
set(LUIL_STRINGS "${PROJECT_SOURCE_DIR}/assets/strings"
    CACHE PATH "String table directory (one <tag>.json per language) embedded at build time.")
set(LUIL_GENERATED_STRINGS
    "${LUIL_GENERATED_PRIVATE_INCLUDE_DIRECTORY}/luil/generated/library_text.h")
# 판번 헤더는 project VERSION 하나에서 생성한다.
# version.cpp와 소비자 매크로가 같은 근원을 본다.
configure_file(
    "${LUIL_CMAKE_DIRECTORY}/version.h.in"
    "${LUIL_GENERATED_INCLUDE_DIRECTORY}/luil/generated/version.h"
    @ONLY)

# 받아 온 Skia·WebView2 설치본(VERSION.json이 있는 폴더)이 저장소의 핀과 다르면 configure를 멈춘다.
# 일부러 다른 판을 쓰는 자리에서만 끈다. 손으로 빌드한 트리는 켠 채로도 지나간다.
option(LUIL_CHECK_DEPENDENCY_PINS "Fail when a fetched Skia or WebView2 package differs from the pin file." ON)

# Skia 헤더와 라이브러리 위치를 정한다.
# 기본값은 fetch_skia.ps1의 설치 디렉터리이며 직접 빌드한 트리도 지정할 수 있다.
# skia-prep에 헤더가 없고 third_party/skia에 있으면 해당 소스 트리를 사용한다.
# 검사에는 패키지와 소스 트리에 같은 규칙을 적용한다.
# 패키지는 대상마다 따로 설치된다 (scripts/fetch_skia.ps1 -Target).
if(LUIL_PLATFORM STREQUAL "android")
    set(LUIL_SKIA_DEFAULT_ROOT "${LUIL_THIRD_PARTY_DIRECTORY}/skia-prep-android-arm64")
elseif(LUIL_PLATFORM STREQUAL "macos")
    set(LUIL_SKIA_DEFAULT_ROOT "${LUIL_THIRD_PARTY_DIRECTORY}/skia-prep-mac-arm64")
elseif(LUIL_PLATFORM STREQUAL "ios" AND LUIL_IOS_SIMULATOR)
    set(LUIL_SKIA_DEFAULT_ROOT "${LUIL_THIRD_PARTY_DIRECTORY}/skia-prep-ios-arm64-simulator")
elseif(LUIL_PLATFORM STREQUAL "ios")
    set(LUIL_SKIA_DEFAULT_ROOT "${LUIL_THIRD_PARTY_DIRECTORY}/skia-prep-ios-arm64")
elseif(EXISTS "${LUIL_THIRD_PARTY_DIRECTORY}/skia-prep/include/core/SkCanvas.h"
    OR NOT EXISTS "${LUIL_THIRD_PARTY_DIRECTORY}/skia/include/core/SkCanvas.h")
    set(LUIL_SKIA_DEFAULT_ROOT "${LUIL_THIRD_PARTY_DIRECTORY}/skia-prep")
else()
    set(LUIL_SKIA_DEFAULT_ROOT "${LUIL_THIRD_PARTY_DIRECTORY}/skia")
endif()
set(LUIL_SKIA_ROOT "${LUIL_SKIA_DEFAULT_ROOT}"
    CACHE PATH "Skia package (or source tree) that provides headers and libraries.")
set(LUIL_SKIA_BUILD_DEBUG "${LUIL_SKIA_ROOT}/out/skia-ui-debug"
    CACHE PATH "Skia Debug build directory.")
set(LUIL_SKIA_BUILD_RELEASE "${LUIL_SKIA_ROOT}/out/skia-ui-release"
    CACHE PATH "Skia Release build directory.")
set(LUIL_CATCH2_ROOT "${LUIL_THIRD_PARTY_DIRECTORY}/catch2")
# HTTP 응답의 JSON 본문 타입이다 (header-only submodule, 라이브러리 구성마다 필요).
set(LUIL_NLOHMANN_JSON_ROOT "${LUIL_THIRD_PARTY_DIRECTORY}/nlohmann_json")
# 고지·resource 생성 함수는 `add_subdirectory`로 들인 소비자의 scope에서도 부른다
# (cmake/generate_notices.cmake). 이 디렉터리의 일반 변수는 거기서 보이지 않으므로 그 함수들이
# 읽는 자리는 캐시에도 둔다.
foreach(luil_location IN ITEMS LUIL_SOURCE_DIRECTORY LUIL_ASSET_DIRECTORY LUIL_NLOHMANN_JSON_ROOT)
    set(${luil_location} "${${luil_location}}" CACHE INTERNAL "Read by the luil resource and notice generators.")
endforeach()
unset(luil_location)
# SMB client의 전송이다 (LGPL-2.1 submodule, LUIL_ENABLE_SMB를 켠 Android·iOS 구성에서만 세운다).
set(LUIL_LIBSMB2_ROOT "${LUIL_THIRD_PARTY_DIRECTORY}/libsmb2")
# WebView2 SDK는 LUIL_ENABLE_WEBVIEW가 켜진 라이브러리 구성에서 필요하다.
# scripts/fetch_webview2.ps1로 헤더와 정적 로더를 준비한다.
set(LUIL_WEBVIEW2_ROOT "${LUIL_THIRD_PARTY_DIRECTORY}/webview2-prep"
    CACHE PATH "WebView2 SDK package that provides the headers and the static loader.")
# Android 앱 host의 GameActivity 네이티브 절반이다.
# scripts/fetch_game_activity.ps1로 헤더와 정적 라이브러리를 준비한다.
set(LUIL_GAME_ACTIVITY_ROOT "${LUIL_THIRD_PARTY_DIRECTORY}/game-activity-prep"
    CACHE PATH "GameActivity native package that provides the headers and the static library.")

# Skia 패키지의 대상이다. fetch_skia.ps1의 -Target과 같은 이름이다.
if(LUIL_PLATFORM STREQUAL "windows")
    set(LUIL_SKIA_TARGET "win-x64")
    # Skia 빌드가 내는 라이브러리다.
    # 직접 빌드에서는 external별로 나오므로 모두 링크한다.
    # 이름은 파일 이름 그대로다 — png는 rust 코덱으로 세우고 그것은 bazel 산출물(.a)이라
    # 확장자가 하나로 정해지지 않는다.
    #  - jpeg가 셋인 것은 libjpeg-turbo 3.x가 정밀도(8·12·16bit)별로 같은 소스를
    #    다시 컴파일하기 때문이고, webp가 둘인 것은 SSE4.1 조각이 따로 나기 때문이다.
    set(LUIL_SKIA_COMPONENTS
        skia.lib
        skcms.lib
        spirv_cross.lib
        d3d12allocator.lib
        libjpeg.lib
        libjpeg12.lib
        libjpeg16.lib
        libwebp.lib
        libwebp_sse41.lib
        wuffs.lib
        librust_png_ffi_rs.a
        libcxx_cc.a)

    # Rust PNG 정적 아카이브가 요구하는 Windows 시스템 라이브러리다.
    # Rust의 `#[link]` 지시가 CMake의 정적 링크에 전파되지 않아 명시적으로 연결한다.
    # 소켓 함수는 ws2_32, GetUserProfileDirectoryW는 userenv,
    # NtReadFile·RtlNtStatusToDosError는 ntdll이 제공한다.
    set(LUIL_SKIA_RUST_PNG_SYSTEM_LIBRARIES
        ws2_32
        userenv
        ntdll)

    # 라이브러리가 요구하는 Skia GN 설정이다. configure에서 일치 여부를 검사한다.
    # PNG는 APNG를 지원하는 Rust 코덱을 사용한다.
    set(LUIL_SKIA_REQUIRED_ARGUMENTS
        "skia_use_direct3d=true"
        "skia_use_libjpeg_turbo_decode=true"
        "skia_use_libjpeg_turbo_encode=true"
        "skia_use_libwebp_decode=true"
        "skia_use_libwebp_encode=true"
        "skia_use_wuffs=true"
        "skia_use_rust_png_decode=true"
        "skia_use_rust_png_encode=true")

    # Skia 자신을 컴파일한 도구사슬이다.
    # 바뀌는 것은 Skia를 컴파일한 컴파일러 하나이며 luil와 소비자는 그대로 MSVC다 —
    # Skia의 GN이 MSVC의 헤더와 CRT를 가리키므로 나오는 아카이브의 C++ ABI도 MSVC의
    # 것이다. 그런데도 이것을 요구하는 이유는 성능이다: SkRasterPipeline의 벡터 형이
    # clang·gcc의 확장이라 MSVC로 세운 Skia는 CPU 래스터를 픽셀 하나씩 처리한다.
    #
    # 검사는 패키지가 적어 둔 toolchain.json을 읽는 것이다 (cmake/dependencies/skia.cmake).
    # configure는 컴파일러를 찾지도 부르지도 않으므로 소비자에게 clang 설치가 필요 없다.
    set(LUIL_SKIA_REQUIRED_TOOLCHAIN "clang-cl")

    # Skia가 더 요구하는 Windows 시스템 라이브러리다.
    set(LUIL_SKIA_SYSTEM_LIBRARIES
        d3dcompiler
        FontSub
        Usp10)

    # 기능별 아카이브다 (skia-prep docs/skia-build.md 6.1). 켠 기능의 것만 더한다.
    # 셋 다 시스템 라이브러리를 더 요구하지 않는다 — 텍스트의 ICU는 실행 시점에 연다.
    set(LUIL_SKIA_SVG_COMPONENTS svg.lib skshaper.lib skresources.lib)
    set(LUIL_SKIA_TEXT_COMPONENTS
        skparagraph.lib skshaper.lib skunicode_icu.lib skunicode_core.lib harfbuzz.lib)
    set(LUIL_SKIA_TEXT_FALLBACK_COMPONENTS skunicode_libgrapheme.lib)
    set(LUIL_SKIA_LOTTIE_COMPONENTS
        skottie.lib sksg.lib jsonreader.lib skresources.lib skshaper.lib)
    set(LUIL_SKIA_AVIF_COMPONENTS avif_decoder.lib libavif.lib libgav1.lib libyuv.lib)
elseif(LUIL_PLATFORM STREQUAL "android")
    set(LUIL_SKIA_TARGET "android-arm64")
    # android-arm64 패키지의 정적 아카이브다 (skia-prep docs/skia-build.md 8.4).
    #  - rust 아카이브의 중복 Skia 오브젝트는 패키지에 들어 있지 않다 (8.5).
    #    아카이브끼리 서로 부르는 기호는 skia.cmake의 재검색 묶음으로 푼다.
    #  - 글꼴은 FreeType과 expat으로 읽는다 (SkFontMgr_android).
    set(LUIL_SKIA_COMPONENTS
        libskia.a
        libskcms.a
        libjpeg.a
        libjpeg12.a
        libjpeg16.a
        libwebp.a
        libwebp_sse41.a
        libwuffs.a
        libfreetype2.a
        libexpat.a
        libpng.a
        libzlib.a
        libcpu-features.a
        librust_png_ffi_rs.a
        libcxx_cc.a)
    # rust png 아카이브는 libc·libm·libdl 밖의 것을 요구하지 않는다.
    set(LUIL_SKIA_RUST_PNG_SYSTEM_LIBRARIES "")
    # AHardwareBuffer(Vulkan)는 libandroid, Skia의 로그는 liblog다 (8.5).
    set(LUIL_SKIA_SYSTEM_LIBRARIES
        android
        log)
    # GPU는 Vulkan(Ganesh)이고 글꼴은 FreeType·expat이다. 코덱은 Windows와 같다.
    set(LUIL_SKIA_REQUIRED_ARGUMENTS
        "skia_use_vulkan=true"
        "skia_use_freetype=true"
        "skia_use_expat=true"
        "skia_use_libjpeg_turbo_decode=true"
        "skia_use_libjpeg_turbo_encode=true"
        "skia_use_libwebp_decode=true"
        "skia_use_libwebp_encode=true"
        "skia_use_wuffs=true"
        "skia_use_rust_png_decode=true"
        "skia_use_rust_png_encode=true")
    # NDK의 clang이다. luil도 같은 NDK의 clang으로 컴파일한다.
    set(LUIL_SKIA_REQUIRED_TOOLCHAIN "clang")

    # 기능별 아카이브다 (skia-prep docs/skia-build.md 6.1·6.2).
    # rust 아카이브 둘 앞에 끼운다 (아래 기능 옵션).
    set(LUIL_SKIA_SVG_COMPONENTS libsvg.a libskshaper.a libskresources.a)
    set(LUIL_SKIA_TEXT_COMPONENTS
        libskparagraph.a libskshaper.a libskunicode_icu.a libskunicode_core.a libharfbuzz.a)
    set(LUIL_SKIA_TEXT_FALLBACK_COMPONENTS libskunicode_libgrapheme.a)
    set(LUIL_SKIA_LOTTIE_COMPONENTS
        libskottie.a libsksg.a libjsonreader.a libskresources.a libskshaper.a)
    set(LUIL_SKIA_AVIF_COMPONENTS libavif_decoder.a libavif.a libgav1.a libyuv.a)
elseif(LUIL_PLATFORM STREQUAL "macos" OR LUIL_PLATFORM STREQUAL "ios")
    # mac-arm64 패키지의 정적 아카이브다 (skia-prep docs/skia-build.md 9장, NOTICE.json의 core).
    # win-x64 목록에서 Direct3D 몫(spirv_cross·d3d12allocator)을 뺀 모양이다. libskia.a가
    # expat·코덱을 담고, 글꼴은 CoreText라 Android의 FreeType·expat 묶음이 없다.
    #  - iOS 패키지(ios-arm64·ios-arm64-simulator)는 mac과 같은 모양·목록·framework다. 글꼴은 CoreText, GPU는 Metal이다.
    #    기기용과 시뮬레이터용은 섞이지 않는다 (링커가 "building for 'iOS-simulator'"로 멈춘다). SDK가 패키지를 고른다.
    if(LUIL_PLATFORM STREQUAL "ios" AND LUIL_IOS_SIMULATOR)
        set(LUIL_SKIA_TARGET "ios-arm64-simulator")
    elseif(LUIL_PLATFORM STREQUAL "ios")
        set(LUIL_SKIA_TARGET "ios-arm64")
    else()
        set(LUIL_SKIA_TARGET "mac-arm64")
    endif()
    set(LUIL_SKIA_COMPONENTS
        libskia.a
        libskcms.a
        libjpeg.a
        libjpeg12.a
        libjpeg16.a
        libwebp.a
        libwebp_sse41.a
        libwuffs.a
        librust_png_ffi_rs.a
        libcxx_cc.a)
    set(LUIL_SKIA_RUST_PNG_SYSTEM_LIBRARIES "")
    # Skia가 요구하는 시스템 프레임워크 다섯이다 (NOTICE.json core의 system_libraries).
    # 글꼴이 CoreText, GPU가 Metal이다. 텍스트의 ICU는 시스템 libicucore를 실행 시점에 열므로
    # 링크할 것이 없다.
    set(LUIL_SKIA_SYSTEM_LIBRARIES
        "-framework CoreFoundation"
        "-framework CoreGraphics"
        "-framework CoreText"
        "-framework Foundation"
        "-framework Metal")
    # GPU는 Metal(Ganesh)이고 글꼴은 CoreText다. 코덱은 다른 대상과 같다.
    set(LUIL_SKIA_REQUIRED_ARGUMENTS
        "skia_use_metal=true"
        "skia_use_fonthost_mac=true"
        "skia_use_libjpeg_turbo_decode=true"
        "skia_use_libjpeg_turbo_encode=true"
        "skia_use_libwebp_decode=true"
        "skia_use_libwebp_encode=true"
        "skia_use_wuffs=true"
        "skia_use_rust_png_decode=true"
        "skia_use_rust_png_encode=true")
    # Xcode의 clang이다. luil도 같은 것으로 컴파일한다.
    set(LUIL_SKIA_REQUIRED_TOOLCHAIN "clang")

    set(LUIL_SKIA_SVG_COMPONENTS libsvg.a libskshaper.a libskresources.a)
    set(LUIL_SKIA_TEXT_COMPONENTS
        libskparagraph.a libskshaper.a libskunicode_icu.a libskunicode_core.a libharfbuzz.a)
    set(LUIL_SKIA_TEXT_FALLBACK_COMPONENTS libskunicode_libgrapheme.a)
    set(LUIL_SKIA_LOTTIE_COMPONENTS
        libskottie.a libsksg.a libjsonreader.a libskresources.a libskshaper.a)
    set(LUIL_SKIA_AVIF_COMPONENTS libavif_decoder.a libavif.a libgav1.a libyuv.a)
endif()

if(PROJECT_IS_TOP_LEVEL)
    set(CMAKE_CXX_STANDARD ${LUIL_CXX_STANDARD})
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_CXX_EXTENSIONS OFF)
    # Objective-C++ 소스도 같은 표준으로 컴파일한다 (macOS의 플랫폼 조립).
    set(CMAKE_OBJCXX_STANDARD ${LUIL_CXX_STANDARD})
    set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
    set(CMAKE_OBJCXX_EXTENSIONS OFF)
endif()

# 기본 구성에는 라이브러리 target만 둔다.
# test와 개발 도구 target은 명시적으로 켤 때만 만들어진다.
#   cmake --preset vs2026-tests-debug     → test target과 CTest 등록 포함
#   -DLUIL_BUILD_TOOLING=ON      → 소스 style 검사 target 포함
# 설치·Direct3D·웹뷰는 Windows의 것이라 다른 플랫폼에서는 일반 변수로 먼저 꺼 둔다.
# 아래 option이 그 값을 따른다 (CMP0077).
#  - macOS·iOS·Android의 설치 규칙은 아직 정하지 않았다(AppKit host는 서 있지만 설치 규칙이 없다).
if(NOT LUIL_PLATFORM STREQUAL "windows")
    set(LUIL_ENABLE_DIRECT3D OFF)
    set(LUIL_ENABLE_WEBVIEW OFF)
    set(LUIL_ENABLE_MSVC_ANALYZE OFF)
    set(LUIL_INSTALL OFF)
endif()
option(LUIL_BUILD_TESTS "Build the luil test targets." OFF)
option(LUIL_BUILD_POINTER_INTEGRATION_TESTS "Build the opt-in interactive touch/pen integration runner (requires LUIL_BUILD_TESTS)." OFF)
if(LUIL_BUILD_POINTER_INTEGRATION_TESTS AND NOT LUIL_BUILD_TESTS)
    message(FATAL_ERROR "LUIL_BUILD_POINTER_INTEGRATION_TESTS requires LUIL_BUILD_TESTS=ON.")
endif()
# iOS 시뮬레이터 구성에서 core test를 CTest에 올린다 (docs/concepts/build-system.md).
option(LUIL_BUILD_IOS_CORE_TESTS "Register luil_core_tests to run in an iOS simulator (requires LUIL_BUILD_TESTS)." OFF)
if(LUIL_BUILD_IOS_CORE_TESTS AND NOT (LUIL_BUILD_TESTS AND LUIL_PLATFORM STREQUAL "ios" AND LUIL_IOS_SIMULATOR))
    message(FATAL_ERROR "LUIL_BUILD_IOS_CORE_TESTS requires LUIL_BUILD_TESTS=ON and an iOS simulator configuration.")
endif()
option(LUIL_BUILD_EXAMPLES "Build the luil example targets." OFF)
option(LUIL_BUILD_TOOLING "Build the source style check target." OFF)
option(LUIL_ENABLE_MSVC_ANALYZE "Enable MSVC /analyze for library sources." OFF)
# 라이브러리·test·예제를 모두 AddressSanitizer로 짓는다. 개발용이라 최상위의 Windows Release 구성에서만 선다
# (docs/concepts/build-system.md의 "메모리 오류 검사").
#  - 계측한 라이브러리는 ASan 런타임 없이는 링크되지 않으므로 설치 규칙을 함께 끈다.
option(LUIL_ENABLE_ASAN "Build luil and its tests with AddressSanitizer (Windows MSVC, optimized configurations only)." OFF)
if(LUIL_ENABLE_ASAN)
    if(NOT LUIL_PLATFORM STREQUAL "windows")
        message(FATAL_ERROR "LUIL_ENABLE_ASAN is available on Windows (MSVC) only.")
    endif()
    set(LUIL_INSTALL OFF)
endif()
# 같은 것을 clang의 UndefinedBehaviorSanitizer로 짓는다. 개발용이라 최상위 구성에서만 선다. Windows에서는 clang-cl이 짓는다
# (docs/concepts/build-system.md의 "정의되지 않은 동작 검사").
option(LUIL_ENABLE_UBSAN "Build luil and its tests with UndefinedBehaviorSanitizer (clang only, clang-cl on Windows)." OFF)
if(LUIL_ENABLE_UBSAN)
    if(LUIL_ENABLE_ASAN)
        message(FATAL_ERROR
            "LUIL_ENABLE_UBSAN and LUIL_ENABLE_ASAN cannot share a build: "
            "AddressSanitizer is built with MSVC and UndefinedBehaviorSanitizer with clang.")
    endif()
    set(LUIL_INSTALL OFF)
endif()
# 바깥에서 온 바이트를 읽는 분석기의 libFuzzer 진입점을 짓는다 (tests/fuzz).
#  - 라이브러리까지 퍼징용으로 계측하므로 제 `main`을 가진 test와 한 빌드에 두지 않는다.
option(LUIL_BUILD_FUZZERS "Build the libFuzzer entry points (requires LUIL_ENABLE_ASAN, excludes LUIL_BUILD_TESTS)." OFF)
if(LUIL_BUILD_FUZZERS AND (NOT LUIL_ENABLE_ASAN OR LUIL_BUILD_TESTS OR LUIL_BUILD_EXAMPLES))
    message(FATAL_ERROR "LUIL_BUILD_FUZZERS requires LUIL_ENABLE_ASAN=ON with LUIL_BUILD_TESTS and LUIL_BUILD_EXAMPLES off (preset vs2026-fuzz).")
endif()
# Direct3D 12 렌더러를 넣는다. 끄면 CPU 렌더러만 남는다 — `automatic`은 CPU로
# 그리고 `direct3d`를 명시한 창은 만들기에 실패한다. 공개 API는 그대로다.
# 작은 앱이 D3D12 드라이버 몫의 상주 메모리와 Ganesh 코드를 빼는 자리다:
# luil이 Ganesh를 부르지 않으면 링커가 Skia의 GPU 코드를 걷어 내므로
# Skia 패키지는 같은 것을 쓴다 (docs/concepts/rendering.md).
option(LUIL_ENABLE_DIRECT3D "Build the Direct3D 12 renderer (CPU rendering only when OFF)." ON)
# 웹뷰를 WebView2로 세운다. 끄면 SDK를 찾지도 로더를 링크하지도 않고, 고지에서도
# 빠진다. 공개 API는 그대로다 — 웹뷰를 실은 frame에서는 placeholder만 남는다
# (런타임이 없는 기계와 같은 모습). 웹뷰를 쓰지 않는 앱이 SDK 준비 절차와
# 그 네트워크 접근을 빼는 자리다.
#
# 기본값은 Direct3D를 따른다. 웹뷰는 Direct3D 렌더러의 합성 아래에만 서므로
# CPU 전용 구성에서는 켜 두어도 placeholder뿐이다.
#  - option은 캐시에 이미 값이 있으면 기본값을 다시 보지 않는다. 한 번 구성한
#    빌드 디렉터리에서 Direct3D만 끄면 웹뷰는 켜진 채 남으므로 아래에서 경고한다.
if(LUIL_ENABLE_DIRECT3D)
    set(luil_webview_default ON)
else()
    set(luil_webview_default OFF)
endif()
option(LUIL_ENABLE_WEBVIEW "Host web content with WebView2 (requires the SDK package)." ${luil_webview_default})
unset(luil_webview_default)
# SMB client(`luil::net::smb_client`)를 libsmb2 위에 세운다. **Android·iOS 전용이고 기본은 끈다.** libsmb2는
# LGPL-2.1이라 켠 앱만 따로 선 라이브러리(Android `libsmb2.so`, iOS `libsmb2.framework`)와 그 고지를 싣는다.
# 끈 구성의 `smb_client::create`는 "지원 안 함"으로 답한다 (docs/smb-client-design.md).
option(LUIL_ENABLE_SMB "Build the SMB client on libsmb2 (LGPL-2.1, Android and iOS only)." OFF)
if(LUIL_ENABLE_SMB AND NOT LUIL_PLATFORM STREQUAL "android" AND NOT LUIL_PLATFORM STREQUAL "ios")
    message(FATAL_ERROR
        "LUIL_ENABLE_SMB is Android and iOS only. Windows and macOS reach SMB shares through the OS.")
endif()
# libsmb2는 C다. 켠 구성에서만 C를 쓴다 (enable_language는 함수 안에서 부를 수 없다).
if(LUIL_ENABLE_SMB)
    enable_language(C)
endif()
# macOS·iOS host의 개발용 길이다. 환경 변수로 입력 대본을 돌리고(`LUIL_MACOS_INPUT_SCRIPT`, macOS) 그린 frame을 파일에
# 남긴다(`LUIL_MACOS_FRAME_CAPTURE`). **기본은 끈다** — 배포한 앱이 환경 변수만으로 입력을 받거나 화면을 내놓지 않게 한다.
# 끈 구성은 그 소스를 넣지 않는다. 다른 플랫폼에서는 뜻이 없다 (docs/concepts/build-system.md).
option(LUIL_ENABLE_APPLE_DEVELOPMENT_HOOKS "Build the macOS/iOS development hooks driven by environment variables (input script, frame capture)." OFF)
# Skia 패키지의 기능별 아카이브를 쓰는 기능이다. **모두 기본은 끈다.**
# 끈 기능은 그 아카이브를 링크하지도, 그 고지를 싣지도 않고, 공개 API는 그대로
# 남아 "지원 안 함"으로 답한다 (SMB와 같은 규칙). 켠 기능도 앱이 그 API를 부르지
# 않으면 실행 파일에 들어오지 않는다 — 기능 코드가 따로 떨어진 파일에 있어서다.
# AVIF만 예외다: 켜면 디코더가 등록되어 이미지를 읽는 앱이면 들어온다.
#  - SVG: `decode_svg_bytes`·`load_svg_file`이 SVG를 벡터 그림(ui_image)으로 읽는다.
#  - 텍스트 모양 잡기: HarfBuzz와 플랫폼 ICU(Windows 10 1903+, Android 12+)로 글자를
#    모양 잡는다. 지금은 SVG의 `<text>`와 Lottie의 글자 레이어가 쓴다.
#    fallback을 함께 켜면 ICU가 없는 플랫폼에서도 libgrapheme으로 모양 잡는다.
#  - AVIF: 이미지 디코더가 AVIF(정지·움직임)를 읽는다.
#  - Lottie: `decode_lottie_bytes`·`load_lottie_file`이 Lottie JSON을 읽는다.
option(LUIL_ENABLE_SVG "Read SVG as vector images (Skia SVG module)." OFF)
option(LUIL_ENABLE_TEXT_SHAPING "Shape text with HarfBuzz and the platform ICU (SVG text, Lottie text layers)." OFF)
option(LUIL_ENABLE_TEXT_SHAPING_FALLBACK "Keep HarfBuzz shaping without platform ICU using libgrapheme (requires text shaping)." OFF)
option(LUIL_ENABLE_AVIF "Decode AVIF images (libavif + libgav1)." OFF)
option(LUIL_ENABLE_LOTTIE "Play Lottie animations (Skia Skottie module)." OFF)
if(LUIL_ENABLE_TEXT_SHAPING_FALLBACK AND NOT LUIL_ENABLE_TEXT_SHAPING)
    message(FATAL_ERROR "LUIL_ENABLE_TEXT_SHAPING_FALLBACK requires LUIL_ENABLE_TEXT_SHAPING=ON.")
endif()

# 켠 기능의 아카이브를 Skia 링크 목록에 더한다. svg·텍스트·Lottie가 공유하는
# skshaper·skresources는 한 번만 넣는다. 자리는 rust 아카이브 둘 앞이다. Windows는
# 순서를 보지 않는다.
# 고지 생성기와 설치 config는 `LUIL_SKIA_FEATURES`로 켠 기능을 안다 (이름은 패키지의
# NOTICE.json이 쓰는 것이다). 기능마다 요구 인자도 더한다 — 기능별 아카이브가 없는
# 패키지를 "파일이 없다"가 아니라 원인으로 잡는다.
set(LUIL_SKIA_FEATURES "")
set(luil_skia_feature_components "")
if(LUIL_ENABLE_SVG)
    list(APPEND LUIL_SKIA_FEATURES svg)
    list(APPEND luil_skia_feature_components ${LUIL_SKIA_SVG_COMPONENTS})
    list(APPEND LUIL_SKIA_REQUIRED_ARGUMENTS "skia_enable_svg=true")
endif()
if(LUIL_ENABLE_TEXT_SHAPING)
    list(APPEND LUIL_SKIA_FEATURES text)
    list(APPEND luil_skia_feature_components ${LUIL_SKIA_TEXT_COMPONENTS})
    # ICU를 싣지 않고 실행 시점에 플랫폼의 것을 여는 구성이어야 한다.
    list(APPEND LUIL_SKIA_REQUIRED_ARGUMENTS
        "skia_use_harfbuzz=true"
        "skia_use_runtime_icu=true")
endif()
if(LUIL_ENABLE_TEXT_SHAPING_FALLBACK)
    list(APPEND LUIL_SKIA_FEATURES text_fallback)
    list(APPEND luil_skia_feature_components ${LUIL_SKIA_TEXT_FALLBACK_COMPONENTS})
    list(APPEND LUIL_SKIA_REQUIRED_ARGUMENTS "skia_use_libgrapheme=true")
endif()
if(LUIL_ENABLE_LOTTIE)
    list(APPEND LUIL_SKIA_FEATURES skottie)
    list(APPEND luil_skia_feature_components ${LUIL_SKIA_LOTTIE_COMPONENTS})
    list(APPEND LUIL_SKIA_REQUIRED_ARGUMENTS "skia_enable_skottie=true")
endif()
if(LUIL_ENABLE_AVIF)
    list(APPEND LUIL_SKIA_FEATURES avif)
    list(APPEND luil_skia_feature_components ${LUIL_SKIA_AVIF_COMPONENTS})
    # AVIF가 기본 디코더 목록 밖의 따로 선 아카이브여야 한다. skia_use_libavif로
    # 세운 Skia는 AVIF를 쓰지 않는 앱에도 그 라이브러리를 요구한다 (6.3).
    list(APPEND LUIL_SKIA_REQUIRED_ARGUMENTS "skia_prep_avif_archive=true")
endif()
if(luil_skia_feature_components)
    list(REMOVE_DUPLICATES luil_skia_feature_components)
    list(FIND LUIL_SKIA_COMPONENTS librust_png_ffi_rs.a luil_rust_png_index)
    if(luil_rust_png_index EQUAL -1)
        list(APPEND LUIL_SKIA_COMPONENTS ${luil_skia_feature_components})
    else()
        list(INSERT LUIL_SKIA_COMPONENTS ${luil_rust_png_index} ${luil_skia_feature_components})
    endif()
    unset(luil_rust_png_index)
endif()
unset(luil_skia_feature_components)

if(LUIL_ENABLE_WEBVIEW AND NOT LUIL_ENABLE_DIRECT3D)
    message(WARNING
        "LUIL_ENABLE_WEBVIEW is ON while LUIL_ENABLE_DIRECT3D is OFF.\n"
        "Web content composes only under the Direct3D renderer, so every "
        "webview stays a placeholder. Set LUIL_ENABLE_WEBVIEW=OFF to drop the "
        "WebView2 SDK, or LUIL_ENABLE_DIRECT3D=ON to show web content.")
endif()
# 라이브러리 자신의 경고를 오류로 본다 (/WX). 저장소 안에서는 늘 켠다.
# 소비자가 끄는 자리다 — 핀으로 박힌 luil 소스를 새 toolset이 경고할 때
# 소비자가 소스를 고칠 수 없으므로, 빌드가 막히지 않을 길은 이것뿐이다.
option(LUIL_WARNINGS_AS_ERRORS "Treat luil's own compiler warnings as errors." ON)
# 설치 규칙은 최상위 빌드에서만 기본으로 켠다.
# add_subdirectory 소비자의 install에 끼어들지 않는다.
option(LUIL_INSTALL "Generate install and find_package rules." ${PROJECT_IS_TOP_LEVEL})

include("${LUIL_CMAKE_DIRECTORY}/macro.cmake")
if(LUIL_PLATFORM STREQUAL "windows")
    include("${LUIL_CMAKE_DIRECTORY}/compiler/msvc.cmake")
    include("${LUIL_CMAKE_DIRECTORY}/platform/windows.cmake")

    luil_validate_windows_platform(
        ARCHITECTURE "${LUIL_TARGET_ARCHITECTURE}"
        MINIMUM_SDK_VERSION "${LUIL_MINIMUM_WINDOWS_SDK_VERSION}"
        SUPPORTED_GENERATORS ${LUIL_SUPPORTED_GENERATORS}
    )
    luil_validate_msvc(MINIMUM_VERSION "${LUIL_MINIMUM_MSVC_VERSION}")
    luil_configure_msvc_link_directories()
    # ASan을 건 소비자 target이 부르는 함수다 (설치본의 config도 들인다). luil의 ASan 구성도 같은 것을 쓴다.
    include("${LUIL_CMAKE_DIRECTORY}/compiler/skia_asan_layout.cmake")
    if(LUIL_ENABLE_ASAN)
        include("${LUIL_CMAKE_DIRECTORY}/compiler/msvc_sanitizers.cmake")
        luil_validate_msvc_sanitizers()
        luil_enable_msvc_asan()
    endif()
elseif(LUIL_PLATFORM STREQUAL "android")
    include("${LUIL_CMAKE_DIRECTORY}/compiler/clang.cmake")
    include("${LUIL_CMAKE_DIRECTORY}/platform/android.cmake")

    # Skia 패키지와 같은 조합이다 (skia-prep docs/skia-build.md 8.4).
    luil_validate_android_platform(
        ABI "arm64-v8a"
        MINIMUM_API_LEVEL 26
        STL "c++_static"
    )
elseif(LUIL_PLATFORM STREQUAL "macos")
    include("${LUIL_CMAKE_DIRECTORY}/compiler/clang.cmake")
    include("${LUIL_CMAKE_DIRECTORY}/platform/macos.cmake")

    luil_validate_macos_platform(
        ARCHITECTURE "${LUIL_MACOS_ARCHITECTURE}"
        MINIMUM_VERSION "${LUIL_MINIMUM_MACOS_VERSION}"
    )
elseif(LUIL_PLATFORM STREQUAL "ios")
    include("${LUIL_CMAKE_DIRECTORY}/compiler/clang.cmake")
    # Apple 헤더의 매크로를 막는 선택은 macOS와 같다 (luil_apply_macos_options).
    include("${LUIL_CMAKE_DIRECTORY}/platform/macos.cmake")
    include("${LUIL_CMAKE_DIRECTORY}/platform/ios.cmake")
    # 앱이 부르는 번들 함수다. libsmb2.framework를 싣는 `luil_ios_embed_smb`(LUIL_ENABLE_SMB를 켠 구성)와 서명·권한을 싣는
    # `luil_ios_sign_bundle`이다 (docs/concepts/consumer-contract.md의 "iOS 앱 번들").
    include("${LUIL_CMAKE_DIRECTORY}/ios/embed_smb.cmake")
    include("${LUIL_CMAKE_DIRECTORY}/ios/sign.cmake")

    luil_validate_ios_platform(
        ARCHITECTURE "${LUIL_IOS_ARCHITECTURE}"
        MINIMUM_VERSION "${LUIL_MINIMUM_IOS_VERSION}"
    )
endif()
if(LUIL_ENABLE_UBSAN)
    include("${LUIL_CMAKE_DIRECTORY}/compiler/clang_sanitizers.cmake")
    luil_validate_clang_ubsan()
    luil_enable_clang_ubsan()
endif()

# 내부 규율(경고 수준·경고를 오류로·분석)이다.
# 라이브러리·test·예제가 PRIVATE로 쓰고 소비자에게는 전파하지 않는다 —
# 라이브러리의 경고 정책이 소비자 앱의 빌드를 깨면 안 된다.
add_library(luil_options INTERFACE)
target_compile_features(luil_options INTERFACE cxx_std_${LUIL_CXX_STANDARD})
if(LUIL_PLATFORM STREQUAL "windows")
    luil_apply_windows_options(luil_options)
    luil_apply_msvc_options(
        luil_options
        ENABLE_ANALYZE "${LUIL_ENABLE_MSVC_ANALYZE}"
        WARNINGS_AS_ERRORS "${LUIL_WARNINGS_AS_ERRORS}"
    )
elseif(LUIL_PLATFORM STREQUAL "android" OR LUIL_PLATFORM STREQUAL "macos" OR LUIL_PLATFORM STREQUAL "ios")
    # 셋이 같은 규율을 쓴다. 모두 clang 계열이고, 위의 갈래가 clang.cmake를 들였다.
    luil_apply_clang_options(
        luil_options
        WARNINGS_AS_ERRORS "${LUIL_WARNINGS_AS_ERRORS}"
    )
endif()
if(LUIL_PLATFORM STREQUAL "macos" OR LUIL_PLATFORM STREQUAL "ios")
    luil_apply_macos_options(luil_options)
endif()

# 소비자에게 전파되는 사용 요건이다.
# 공개 헤더를 컴파일하는 데 실제로 필요한 것만 담는다:
# C++20과 UTF-8 소스(헤더에 한국어 주석·u8 리터럴)다.
# 공개 헤더는 <windows.h>를 품지 않으므로 매크로 차단도 필요 없다.
add_library(luil_usage INTERFACE)
target_compile_features(luil_usage INTERFACE cxx_std_${LUIL_CXX_STANDARD})
target_compile_options(luil_usage INTERFACE
    $<$<COMPILE_LANG_AND_ID:CXX,MSVC>:/utf-8>)

# 의존성은 submodule과 사용자가 손으로 빌드한 Skia로만 구성한다.
# 취득을 자동화하지 않으므로 configure는 네트워크를 전혀 쓰지 않는다.
include("${LUIL_CMAKE_DIRECTORY}/dependencies.cmake")
luil_find_dependencies(
    BUILD_TESTS ${LUIL_BUILD_TESTS}
    ENABLE_WEBVIEW ${LUIL_ENABLE_WEBVIEW})
if(LUIL_ENABLE_ASAN)
    luil_match_skia_asan_layout(luil_skia)
endif()

# 고지 생성과 .rc 조각 구성 함수다.
# 소비자 실행 파일과 test가 쓴다.
include("${LUIL_CMAKE_DIRECTORY}/generate_notices.cmake")
# 문자열 표 생성 함수다. 라이브러리 표와 앱·선택 라이브러리의 표가 함께 쓴다 (docs/i18n-design.md).
include("${LUIL_CMAKE_DIRECTORY}/string_table.cmake")

# `include(CTest)`는 dashboard target을 함께 만들어 솔루션을 부풀린다.
# 필요한 것은 test 등록뿐이라 enable_testing만 쓴다.
if(LUIL_BUILD_TESTS OR LUIL_BUILD_FUZZERS)
    enable_testing()
endif()

add_subdirectory(src)
if(LUIL_INSTALL)
    include("${LUIL_CMAKE_DIRECTORY}/install.cmake")
    luil_install_rules()
endif()
# smoke test가 예제 실행 파일을 쓰므로 test 구성은 예제를 함께 만든다.
# Android 예제는 공유 라이브러리이고 APK 포장은 examples/android의 Gradle이 한다.
if(LUIL_PLATFORM STREQUAL "windows" AND (LUIL_BUILD_EXAMPLES OR LUIL_BUILD_TESTS))
    add_subdirectory(examples)
elseif(LUIL_PLATFORM STREQUAL "android" AND LUIL_BUILD_EXAMPLES)
    add_subdirectory(examples/android)
elseif(LUIL_PLATFORM STREQUAL "macos" AND LUIL_BUILD_EXAMPLES)
    # AppKit host 위의 hello·도구 창·데스크톱 demo·video 예제다 (examples/macos.cmake).
    include("${PROJECT_SOURCE_DIR}/examples/macos.cmake")
elseif(LUIL_PLATFORM STREQUAL "ios" AND LUIL_BUILD_EXAMPLES)
    # UIKit host 위의 hello와 모바일 demo다 (examples/ios.cmake).
    include("${PROJECT_SOURCE_DIR}/examples/ios.cmake")
endif()
if(LUIL_BUILD_TESTS)
    add_subdirectory(tests)
endif()
if(LUIL_BUILD_FUZZERS)
    luil_instrument_for_fuzzing(luil_core luil_md4c)
    add_subdirectory(tests/fuzz)
endif()
if(LUIL_ENABLE_ASAN)
    luil_deploy_msvc_asan_runtime()
endif()

# clang-format은 **검사하지 않는다.**
# 손으로 고른 줄바꿈(뜻 단위로 묶은 조건, 제 줄에 닫는 중괄호)을 formatter가 다시 채워
# 버린다. `.clang-format`은 편집기에서 고른 범위에 쓰는 선택 도구로만 남긴다.
# 검사는 인코딩·줄 끝·식별자·닫는 중괄호 같은 문자 규칙만 본다 (run_style_check.cmake).
if(LUIL_BUILD_TOOLING)
    add_custom_target(luil_style_check
        COMMAND
            "${CMAKE_COMMAND}"
            "-DROOT_DIRECTORY=${PROJECT_SOURCE_DIR}"
            -P "${LUIL_CMAKE_DIRECTORY}/run_style_check.cmake"
        COMMENT "Checking project source style"
        VERBATIM)
    luil_set_ide_folder("Tooling" luil_style_check)
endif()

if(TARGET luil)
    luil_set_ide_folder("Libraries" luil luil_core)
else()
    luil_set_ide_folder("Libraries" luil_core)
endif()

# 플랫폼 진입점이 Skia를 먼저 세우는지 본다 (docs/skia-build.md).
#
# Skia는 전역 컨텍스트를 처음 만든 호출이 `SkGraphics::Init()`일 때만 CPU에 맞는 SIMD 경로를 켠다. 순서가 어긋나도 오류나
# 경고가 없어 느려질 뿐이다. Windows는 `luil_skia_init_check`가 실행해 보지만 Android·iOS·macOS host는 그 기계에서만
# 돌므로, 네 host의 `run_application*`과 글꼴 관리자를 내는 `platform_font_source()`의 **첫 문장**이 `prepare_skia();`인지
# 소스에서 본다.
if(NOT DEFINED SOURCE_DIRECTORY)
    message(FATAL_ERROR "SOURCE_DIRECTORY is required.")
endif()

set(entry_points
    "win32/win32_window.cpp|int run_application_window"
    "android/android_app.cpp|int run_application"
    "ios/ios_app.mm|int run_application"
    "macos/macos_app.mm|int run_application"
    "win32/win32_fonts.cpp|const font_source& platform_font_source"
    "android/android_fonts.cpp|const font_source& platform_font_source"
    "macos/macos_fonts.cpp|const font_source& platform_font_source")

set(violations "")
foreach(entry_point IN LISTS entry_points)
    string(REPLACE "|" ";" parts "${entry_point}")
    list(GET parts 0 source)
    list(GET parts 1 signature)
    file(READ "${SOURCE_DIRECTORY}/${source}" text)
    # 규칙을 설명하는 줄은 문장이 아니다.
    string(REGEX REPLACE "(^|\n)[ \t]*//[^\n]*" "\\1" text "${text}")
    if(NOT text MATCHES "\n[ \t]*${signature}\\([^{;]*\\)( noexcept)?[ \t\r\n]*{[ \t\r\n]*prepare_skia\\(\\);")
        list(APPEND violations "${source}: ${signature}")
    endif()
endforeach()

if(violations)
    list(JOIN violations "\n  " listed)
    message(FATAL_ERROR "prepare_skia() must be the first statement of:\n  ${listed}")
endif()

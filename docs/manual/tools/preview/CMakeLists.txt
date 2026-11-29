# 설명서 카드의 컴포넌트 미리보기 그림을 luil의 실제 그리기로 뽑는 실행 파일이다.
#
# 저장소 파일은 하나도 고치지 않는다. 저장소 뿌리를 하위 디렉터리로 들이고(바이너리 폴더는 이 빌드 아래),
# 플랫폼 계층 대신 macOS 글꼴 자원(src/macos/macos_fonts.cpp)만 이 실행 파일에 함께 컴파일한다.
#
#   cmake -S docs/manual/tools/preview -B build/manual-preview -G Ninja -DCMAKE_BUILD_TYPE=Release \
#         -DLUIL_SKIA_ROOT=<skia-prep-mac-arm64> -DLUIL_PREVIEW_NLOHMANN_JSON_ROOT=<nlohmann_json>
#   cmake --build build/manual-preview --target luil_manual_preview
#   build/manual-preview/luil_manual_preview [출력 폴더]
cmake_minimum_required(VERSION 4.2.0 FATAL_ERROR)

# 저장소의 macOS 검사(cmake/platform/macos.cmake)가 요구하는 값이다. 프리셋 macos-arm64-core와 같다.
set(CMAKE_OSX_ARCHITECTURES "arm64" CACHE STRING "")
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")

project(luil_manual_preview LANGUAGES C CXX OBJCXX)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    message(FATAL_ERROR "The manual preview tool builds on macOS only (it uses the CoreText font source).")
endif()

get_filename_component(LUIL_PREVIEW_REPOSITORY "${CMAKE_CURRENT_SOURCE_DIR}/../../../.." ABSOLUTE)

# nlohmann/json은 submodule이다. worktree에는 submodule이 비어 있을 수 있어 다른 체크아웃의 것을 가리킬 수 있게 한다.
#  - 저장소의 `LUIL_NLOHMANN_JSON_ROOT`는 캐시 변수가 아니라 밖에서 바꿀 수 없다. 그래서 그 파일을 먼저 들여
#    include_guard(GLOBAL)를 세우고, 찾는 함수만 같은 모양으로 다시 정의한다 (뒤에 오는 정의가 이긴다).
set(LUIL_PREVIEW_NLOHMANN_JSON_ROOT "${LUIL_PREVIEW_REPOSITORY}/third_party/nlohmann_json"
    CACHE PATH "nlohmann/json checkout (the folder that holds single_include/).")
include("${LUIL_PREVIEW_REPOSITORY}/cmake/dependencies/nlohmann_json.cmake")
function(luil_find_nlohmann_json)
    set(single_include "${LUIL_PREVIEW_NLOHMANN_JSON_ROOT}/single_include")
    if(NOT EXISTS "${single_include}/nlohmann/json.hpp")
        message(FATAL_ERROR "nlohmann/json was not found: ${LUIL_PREVIEW_NLOHMANN_JSON_ROOT}")
    endif()
    add_library(luil_nlohmann_json INTERFACE)
    target_include_directories(luil_nlohmann_json SYSTEM INTERFACE "${single_include}")
    add_library(luil::nlohmann_json ALIAS luil_nlohmann_json)
endfunction()

# 라이브러리 구성이다. 시험·예제는 세우지 않는다. 기능 아카이브(SVG·텍스트 모양 잡기 등)는 켜지 않는다 —
# 컴포넌트 그림에 쓰지 않는다.
set(LUIL_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(LUIL_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
add_subdirectory("${LUIL_PREVIEW_REPOSITORY}" luil EXCLUDE_FROM_ALL)

add_executable(luil_manual_preview
    preview.cpp
    cards_layout.cpp
    cards_controls.cpp
    cards_collections.cpp
    cards_surfaces.cpp
    # core가 링크로 묶어 부르는 글꼴 hook의 macOS 정의다 (CoreText 관리자, `.AppleSystemUIFont`).
    "${LUIL_PREVIEW_REPOSITORY}/src/macos/macos_fonts.cpp")
target_compile_features(luil_manual_preview PRIVATE cxx_std_20)
# src/는 글꼴 등록부(host/font_registry.h), examples/는 데모의 코드 렉서(demo/code_lexer.h)다.
target_include_directories(luil_manual_preview PRIVATE "${LUIL_PREVIEW_REPOSITORY}/src" "${LUIL_PREVIEW_REPOSITORY}/examples")
target_link_libraries(luil_manual_preview PRIVATE luil::luil_core)
target_compile_definitions(luil_manual_preview PRIVATE
    __ASSERT_MACROS_DEFINE_VERSIONS_WITHOUT_UNDERSCORES=0
    "LUIL_PREVIEW_REPOSITORY=\"${LUIL_PREVIEW_REPOSITORY}\""
    "LUIL_PREVIEW_CODICON_FONT=\"${LUIL_PREVIEW_REPOSITORY}/assets/codicons/codicon.ttf\""
    "LUIL_PREVIEW_OUTPUT_DIRECTORY=\"${LUIL_PREVIEW_REPOSITORY}/docs/manual/assets/previews\"")

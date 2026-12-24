include_guard(GLOBAL)

# 설치와 find_package 지원이다.
# 소비 경로 두 가지가 같은 target 이름을 쓴다:
#   add_subdirectory → luil::luil (alias)
#   find_package     → luil::luil (imported)
# Skia는 imported target이라 export 대상이 될 수 없어, 설치되는 package
# config가 빌드 트리와 같은 검사(dependencies/skia.cmake)로 다시 만든다.
function(luil_install_rules)
    include(CMakePackageConfigHelpers)

    # Debug 산출물에는 접미사 d를 붙인다.
    # 한 설치 prefix의 lib/에 Debug·Release가 서로 덮어쓰지 않고 공존해야
    # 구성별 소비자가 각각 맞는 CRT의 라이브러리에 링크된다.
    set_target_properties(luil luil_core PROPERTIES DEBUG_POSTFIX "d")

    install(TARGETS luil luil_core luil_usage luil_options
        EXPORT luil-targets
        ARCHIVE DESTINATION lib)
    # 공개 헤더와 생성 헤더(codicons·accents·version)를 한 include 루트로 합친다.
    install(DIRECTORY "${LUIL_INCLUDE_DIRECTORY}/" DESTINATION include)
    install(DIRECTORY "${LUIL_GENERATED_INCLUDE_DIRECTORY}/" DESTINATION include)
    # 공개 헤더가 `<nlohmann/json_fwd.hpp>`를 들이므로 그 헤더들도 같은 include 루트에 둔다.
    # 빌드 트리에서는 $<BUILD_INTERFACE>로 submodule을 보고, 설치본은 이 사본을 본다
    # (Skia와 같은 갈래 — imported target은 export되지 않는다).
    install(DIRECTORY "${LUIL_NLOHMANN_JSON_ROOT}/single_include/" DESTINATION include)

    # Codicons의 LICENSE와 이름이 겹치므로 luil 자체 원문은 별도 이름으로 설치한다.
    install(FILES "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../LICENSE"
        DESTINATION share/luil
        RENAME LICENSE.luil)
    install(FILES "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../third_party/md4c/LICENSE.md"
        DESTINATION share/luil
        RENAME LICENSE.md4c)
    install(FILES "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../third_party/unicode-LICENSE.txt"
        DESTINATION share/luil
        RENAME LICENSE.unicode)
    install(FILES
        "${LUIL_NLOHMANN_JSON_ROOT}/LICENSE.MIT"
        "${LUIL_ASSET_DIRECTORY}/codicon.ttf"
        "${LUIL_ASSET_DIRECTORY}/LICENSE"
        "${LUIL_ASSET_DIRECTORY}/LICENSE-CODE"
        "${LUIL_SOURCE_DIRECTORY}/win32/resource_ids.h"
        "${LUIL_SOURCE_DIRECTORY}/win32/resources/luil_resources.rc.in"
        DESTINATION share/luil)

    install(EXPORT luil-targets
        NAMESPACE luil::
        FILE luil-targets.cmake
        DESTINATION lib/cmake/luil)

    configure_package_config_file(
        "${LUIL_CMAKE_DIRECTORY}/luil-config.cmake.in"
        "${PROJECT_BINARY_DIR}/luil-config.cmake"
        INSTALL_DESTINATION lib/cmake/luil)
    # 1.0 전의 minor 판은 API를 깨뜨릴 수 있으므로 같은 minor만 호환이라고 답한다. 1.0부터는 같은 major다.
    if(PROJECT_VERSION_MAJOR EQUAL 0)
        set(compatibility SameMinorVersion)
    else()
        set(compatibility SameMajorVersion)
    endif()
    write_basic_package_version_file(
        "${PROJECT_BINARY_DIR}/luil-config-version.cmake"
        VERSION "${PROJECT_VERSION}"
        COMPATIBILITY ${compatibility})
    install(FILES
        "${PROJECT_BINARY_DIR}/luil-config.cmake"
        "${PROJECT_BINARY_DIR}/luil-config-version.cmake"
        "${LUIL_CMAKE_DIRECTORY}/dependencies/skia.cmake"
        "${LUIL_CMAKE_DIRECTORY}/dependencies/webview2.cmake"
        "${LUIL_CMAKE_DIRECTORY}/generate_notices.cmake"
        "${LUIL_CMAKE_DIRECTORY}/string_table.cmake"
        "${LUIL_CMAKE_DIRECTORY}/generate_strings.cmake"
        "${LUIL_CMAKE_DIRECTORY}/compiler/skia_asan_layout.cmake"
        "${LUIL_CMAKE_DIRECTORY}/compiler/skia_asan_layout.h"
        DESTINATION lib/cmake/luil)

    # config가 소비자의 Skia·WebView2 설치본을 이 luil을 빌드한 핀과 대조한다 (dependencies/skia.cmake·webview2.cmake).
    if(LUIL_SKIA_TARGET STREQUAL "win-x64")
        set(skia_pin "${LUIL_THIRD_PARTY_DIRECTORY}/skia-prep.json")
    else()
        set(skia_pin "${LUIL_THIRD_PARTY_DIRECTORY}/skia-prep-${LUIL_SKIA_TARGET}.json")
    endif()
    install(FILES "${skia_pin}" DESTINATION lib/cmake/luil)
    if(LUIL_ENABLE_WEBVIEW)
        install(FILES "${LUIL_THIRD_PARTY_DIRECTORY}/webview2-prep.json" DESTINATION lib/cmake/luil)
    endif()
endfunction()

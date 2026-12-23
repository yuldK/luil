cmake_minimum_required(VERSION 4.2)
# luil을 `add_subdirectory`로 들인 소비자가 부모 scope에서 고지를 만드는 길이다 (docs/concepts/consumer-contract.md).
# 고지는 configure 때 생기므로 빌드하지 않는다. LUIL_CHECKOUT은 luil 소스 트리다.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
project(luil_subdirectory_consumer LANGUAGES CXX RC)
add_subdirectory("${LUIL_CHECKOUT}" luil)

# 부모 scope에서 기능 목록이 보이면 이 시험이 보는 자리를 지나치게 된다.
if(DEFINED LUIL_SKIA_FEATURES)
    message(FATAL_ERROR "The parent scope is not expected to see LUIL_SKIA_FEATURES.")
endif()

set(LUIL_ASSET_DIRECTORY "${LUIL_CHECKOUT}/assets/codicons")
set(LUIL_NLOHMANN_JSON_ROOT "${LUIL_CHECKOUT}/third_party/nlohmann_json")
set(notices "${CMAKE_CURRENT_BINARY_DIR}/third_party_notices.txt")
luil_generate_third_party_notices("${notices}")

file(READ "${notices}" text)
string(FIND "${text}" "Component: Skia\n" skia_position)
if(skia_position EQUAL -1)
    message(FATAL_ERROR "The notices do not contain Skia: ${notices}")
endif()
# 기본 구성은 Skia 기능을 모두 끈다. 링크하지 않은 것의 고지는 싣지 않는다.
foreach(component IN ITEMS "HarfBuzz" "ICU (" "libgrapheme" "libavif" "libgav1" "libyuv")
    string(FIND "${text}" "Component: ${component}" position)
    if(NOT position EQUAL -1)
        message(FATAL_ERROR "The notices contain a component of a disabled Skia feature: ${component}")
    endif()
endforeach()

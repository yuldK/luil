cmake_minimum_required(VERSION 4.2)
# luil을 `add_subdirectory`로 들인 소비자다. 시작 가이드(docs/how-to-start.md)의 CMake를 그대로 따르고
# luil의 디렉터리 변수는 하나도 정하지 않는다. 고지와 .rc는 configure 때 생기므로 빌드하지 않는다.
# LUIL_CHECKOUT은 luil 소스 트리다.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
project(luil_subdirectory_consumer LANGUAGES CXX RC)
add_subdirectory("${LUIL_CHECKOUT}" luil)

# 부모 scope에서 기능 목록이 보이면 이 시험이 보는 자리를 지나치게 된다.
if(DEFINED LUIL_SKIA_FEATURES)
    message(FATAL_ERROR "The parent scope is not expected to see LUIL_SKIA_FEATURES.")
endif()

add_executable(subdirectory_consumer WIN32 main.cpp)
set(notices "${CMAKE_CURRENT_BINARY_DIR}/third_party_notices.txt")
set(resources "${CMAKE_CURRENT_BINARY_DIR}/luil_resources.rc")
luil_generate_third_party_notices("${notices}")
luil_configure_resource_script("${resources}" "${notices}")
target_sources(subdirectory_consumer PRIVATE "${resources}")
target_link_libraries(subdirectory_consumer PRIVATE luil::luil)

# 빌드하지 않으므로 .rc가 가리키는 파일이 모두 있는지 여기서 본다. 빈 디렉터리 변수는 뿌리의 경로가 된다.
file(READ "${resources}" resource_text)
string(REGEX MATCHALL "\"[^\"\r\n]+\"" referenced_files "${resource_text}")
list(LENGTH referenced_files referenced_count)
if(referenced_count LESS 5)
    message(FATAL_ERROR "The resource script names too few files:\n${resource_text}")
endif()
foreach(referenced IN LISTS referenced_files)
    string(REPLACE "\"" "" referenced "${referenced}")
    if(NOT EXISTS "${referenced}")
        message(FATAL_ERROR "The resource script names a missing file: ${referenced}")
    endif()
endforeach()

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

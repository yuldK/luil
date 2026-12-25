cmake_minimum_required(VERSION 3.25)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
project(luil_package_consumer LANGUAGES CXX RC)

# `find_package(luil)`은 형제 폴더마다, 또 `find_dependency`를 거쳐 한 폴더에서 여러 번 불린다.
# 그때마다 Skia가 한 번만 이어져 있어야 한다.
function(check_luil_links)
    foreach(target IN ITEMS luil::luil_core luil::luil)
        get_target_property(links "${target}" INTERFACE_LINK_LIBRARIES)
        list(FILTER links INCLUDE REGEX "^luil_skia$")
        list(LENGTH links count)
        if(NOT count EQUAL 1)
            message(FATAL_ERROR "${CMAKE_CURRENT_SOURCE_DIR}: ${target} links luil_skia ${count} times.")
        endif()
    endforeach()
endfunction()

# 설치본의 판 호환 규칙을 본다. install_consumer.cmake가 설치한 luil의 판번(`LUIL_CONSUMER_VERSION`)을 넘긴다.
#  - 1.0 전에는 같은 minor만 호환이다. 앞 minor를 요청해도, 뒤 minor를 요청해도 거절한다.
if(NOT LUIL_CONSUMER_VERSION MATCHES "^([0-9]+)[.]([0-9]+)[.]")
    message(FATAL_ERROR "LUIL_CONSUMER_VERSION is not a version: ${LUIL_CONSUMER_VERSION}")
endif()
set(installed_major "${CMAKE_MATCH_1}")
set(installed_minor "${CMAKE_MATCH_2}")
if(installed_major EQUAL 0)
    math(EXPR next_minor "${installed_minor} + 1")
    set(other_minors "${next_minor}")
    if(installed_minor GREATER 0)
        math(EXPR previous_minor "${installed_minor} - 1")
        list(APPEND other_minors "${previous_minor}")
    endif()
    foreach(minor IN LISTS other_minors)
        find_package(luil "0.${minor}" CONFIG QUIET)
        if(luil_FOUND)
            message(FATAL_ERROR "find_package(luil 0.${minor}) accepted the installed luil ${luil_VERSION}.")
        endif()
    endforeach()
endif()

add_subdirectory(sibling)
find_package(luil "${installed_major}.${installed_minor}" CONFIG REQUIRED)
find_package(luil CONFIG REQUIRED)
check_luil_links()

luil_generate_third_party_notices("${CMAKE_CURRENT_BINARY_DIR}/notices.txt")
luil_configure_resource_script("${CMAKE_CURRENT_BINARY_DIR}/resources.rc"
    "${CMAKE_CURRENT_BINARY_DIR}/notices.txt")
add_executable(package_consumer main.cpp "${CMAKE_CURRENT_BINARY_DIR}/resources.rc")
target_link_libraries(package_consumer PRIVATE luil::luil)
# ASan을 건 소비자가 부르는 함수다. 설치본에 함수와 header가 있고 옮긴 경로(공백 포함)에서도 붙는지 본다.
# 강제 include가 빠지면 main.cpp가 컴파일되지 않는다.
luil_match_skia_asan_layout(package_consumer)
target_compile_definitions(package_consumer PRIVATE UNICODE _UNICODE
    "LUIL_CONSUMER_SVG=$<BOOL:${LUIL_ENABLE_SVG}>"
    "LUIL_CONSUMER_LOTTIE=$<BOOL:${LUIL_ENABLE_LOTTIE}>")
luil_add_string_table(package_consumer NAME consumer_strings DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/strings" BASE ko)

# 창 타입의 새 이름만 쓰는 소스는 경고를 오류로 보아도 빌드되고, 옛 이름은 지울 판을 알린다.
add_library(consumer_new_names OBJECT new_names.cpp)
target_link_libraries(consumer_new_names PRIVATE luil::luil)
if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    target_compile_options(consumer_new_names PRIVATE /W4 /WX /sdl)
else()
    target_compile_options(consumer_new_names PRIVATE -Wall -Wextra -Werror)
endif()
include(old_names.cmake)

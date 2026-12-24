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
add_subdirectory(sibling)
find_package(luil CONFIG REQUIRED)
find_package(luil CONFIG REQUIRED)
check_luil_links()

luil_generate_third_party_notices("${CMAKE_CURRENT_BINARY_DIR}/notices.txt")
luil_configure_resource_script("${CMAKE_CURRENT_BINARY_DIR}/resources.rc"
    "${CMAKE_CURRENT_BINARY_DIR}/notices.txt")
add_executable(package_consumer main.cpp "${CMAKE_CURRENT_BINARY_DIR}/resources.rc")
target_link_libraries(package_consumer PRIVATE luil::luil)
target_compile_definitions(package_consumer PRIVATE UNICODE _UNICODE
    "LUIL_CONSUMER_SVG=$<BOOL:${LUIL_ENABLE_SVG}>"
    "LUIL_CONSUMER_LOTTIE=$<BOOL:${LUIL_ENABLE_LOTTIE}>")
luil_add_string_table(package_consumer NAME consumer_strings DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/strings" BASE ko)

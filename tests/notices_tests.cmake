# 고지 생성기(cmake/generate_notices.cmake)가 대상 플랫폼과 켠 기능에 맞는 것만 싣는지 본다.
# 여기서 빌드할 수 없는 플랫폼도 `CMAKE_SYSTEM_NAME`을 바꿔 지어낸 Skia 루트로 확인한다.
# 인자: SOURCE_DIR(luil 소스 트리), BINARY_DIR.
set(work "${BINARY_DIR}/notices-tests")
file(REMOVE_RECURSE "${work}")

set(skia_package "${work}/skia-package")
set(rule "----------------------------------------")
set(markdown "preamble\n")
foreach(title IN ITEMS "Skia" "HarfBuzz" "libavif")
    string(APPEND markdown "${rule}\nComponent: ${title}\n${rule}\nbody of ${title}\n")
endforeach()
file(WRITE "${skia_package}/NOTICE.md" "${markdown}")
file(WRITE "${skia_package}/NOTICE.json" [=[
{
  "notices": { "skia": "Skia", "harfbuzz": "HarfBuzz", "libavif": "libavif" },
  "features": {
    "core": { "notices": [ "skia" ] },
    "text": { "notices": [ "harfbuzz" ] },
    "avif": { "notices": [ "libavif" ] }
  }
}
]=])

# NOTICE.md가 없는 소스 트리다. Direct3D의 것은 두지 않는다.
set(skia_tree "${work}/skia-tree")
foreach(file IN ITEMS
    "LICENSE"
    "third_party/externals/libjpeg-turbo/LICENSE.md"
    "third_party/externals/libjpeg-turbo/README.ijg"
    "third_party/externals/libwebp/COPYING"
    "third_party/externals/wuffs/LICENSE")
    file(WRITE "${skia_tree}/${file}" "license of ${file}\n")
endforeach()

file(WRITE "${work}/webview2/LICENSE.txt" "webview2 license\n")
set(LUIL_WEBVIEW2_ROOT "${work}/webview2")
set(LUIL_ASSET_DIRECTORY "${SOURCE_DIR}/assets/codicons")
set(LUIL_NLOHMANN_JSON_ROOT "${SOURCE_DIR}/third_party/nlohmann_json")
include("${SOURCE_DIR}/cmake/generate_notices.cmake")

function(generate name)
    luil_generate_third_party_notices("${work}/${name}/notices.txt")
    file(READ "${work}/${name}/notices.txt" text)
    set(notices "${text}" PARENT_SCOPE)
endfunction()

function(expect present)
    foreach(part IN LISTS ARGN)
        string(FIND "${notices}" "${part}" position)
        if(present AND position EQUAL -1)
            message(FATAL_ERROR "${CMAKE_SYSTEM_NAME}: the notices do not contain \"${part}\".")
        elseif(NOT present AND NOT position EQUAL -1)
            message(FATAL_ERROR "${CMAKE_SYSTEM_NAME}: the notices must not contain \"${part}\".")
        endif()
    endforeach()
endfunction()

set(LUIL_SKIA_ROOT "${skia_package}")
set(LUIL_SKIA_FEATURES "text")
# 어느 플랫폼에나 들어가는 것이다.
set(common
    "Component: Skia\n" "Component: HarfBuzz\n" "Component: luil\n" "Component: Unicode Data Files\n"
    "Component: MD4C\n" "Component: nlohmann/json\n" "Component: Visual Studio Code Icons (Codicons)\n")

set(CMAKE_SYSTEM_NAME "Windows")
generate(windows)
expect(TRUE ${common} "Component: Microsoft Edge WebView2 SDK\n")
expect(FALSE "Component: libavif\n" "GameActivity" "Apache License")

# 끈 값을 모르는 부모 scope도, 켠 값을 들고 온 호출자도 Windows 밖에는 웹뷰가 없다.
foreach(webview IN ITEMS unset ON)
    if(webview STREQUAL "unset")
        unset(LUIL_ENABLE_WEBVIEW)
    else()
        set(LUIL_ENABLE_WEBVIEW ON)
    endif()

    set(CMAKE_SYSTEM_NAME "Android")
    generate(android-${webview})
    expect(TRUE ${common} "GameActivity and AppCompat" "Apache License")
    expect(FALSE "WebView2" "Component: libavif\n")

    foreach(system IN ITEMS Darwin iOS)
        set(CMAKE_SYSTEM_NAME "${system}")
        generate(${system}-${webview})
        expect(TRUE ${common})
        expect(FALSE "WebView2" "GameActivity" "Component: libavif\n")
    endforeach()
endforeach()

set(LUIL_SKIA_ROOT "${skia_tree}")
set(CMAKE_SYSTEM_NAME "Android")
generate(android-tree)
expect(TRUE "Component: Skia\n" "Component: Wuffs\n" "GameActivity and AppCompat")
expect(FALSE "D3D12" "SPIRV" "WebView2")

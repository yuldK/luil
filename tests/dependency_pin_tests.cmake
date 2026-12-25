cmake_minimum_required(VERSION 4.2)

# Skia·WebView2 설치본과 핀의 대조(cmake/dependencies/skia.cmake·webview2.cmake)를 지어낸 폴더로 본다.
# 인자: SOURCE_DIR(luil 소스 트리), BINARY_DIR. `CHECK_KIND`를 주면 설치본 하나를 대조한다.
#  - `skia_missing`은 대조 대신 없는 패키지를 찾게 해 그때의 안내를 본다.
#  - `CHECK_FLAVORS`는 아카이브까지 볼 Skia 구성이고 `CHECK_PINS=OFF`는 대조를 끄는 선택 항목이다.

if(DEFINED CHECK_KIND)
    if(DEFINED CHECK_PINS)
        set(LUIL_CHECK_DEPENDENCY_PINS "${CHECK_PINS}")
    endif()
    if(CHECK_KIND STREQUAL "skia")
        include("${SOURCE_DIR}/cmake/dependencies/skia.cmake")
        string(REPLACE "," ";" flavors "${CHECK_FLAVORS}")
        luil_check_skia_pin("${CHECK_ROOT}" "${CHECK_PIN}" ${flavors})
    elseif(CHECK_KIND STREQUAL "skia_missing")
        include("${SOURCE_DIR}/cmake/dependencies/skia.cmake")
        set(LUIL_SKIA_ROOT "${CHECK_ROOT}")
        set(LUIL_SKIA_TARGET "android-arm64")
        luil_find_skia()
    else()
        include("${SOURCE_DIR}/cmake/dependencies/webview2.cmake")
        luil_check_webview2_pin("${CHECK_ROOT}" "${CHECK_PIN}")
    endif()
    message(STATUS "accepted")
    return()
endif()

set(work "${BINARY_DIR}/dependency-pin-test")
file(REMOVE_RECURSE "${work}")
file(WRITE "${work}/skia.json" [=[{
    "skia_commit": "c0ffee", "package_revision": 2, "png_codec": "rust", "target": "win-x64", "toolchain": "clang-cl",
    "assets": { "Release": { "sha256": "aa11" }, "Debug": { "sha256": "bb22" }, "ReleaseSymbols": { "sha256": "cc33" } }
}]=])
file(WRITE "${work}/webview2.json" [=[{ "version": "1.2.3", "asset": { "sha256": "abcdef" } }]=])

# 설치본의 기록을 지어낸다. 인자를 주지 않은 값은 핀과 같다.
function(skia_manifest output_variable)
    cmake_parse_arguments(PARSE_ARGV 1 record "" "COMMIT;REVISION;CODEC;TARGET;COMPILER;DEBUG;RELEASE;EXTRA" "")
    foreach(pair IN ITEMS COMMIT=c0ffee REVISION=2 CODEC=rust TARGET=win-x64 COMPILER=clang-cl DEBUG=bb22 RELEASE=aa11)
        string(REGEX MATCH "^([A-Z]+)=(.+)$" matched "${pair}")
        if(NOT DEFINED record_${CMAKE_MATCH_1})
            set(record_${CMAKE_MATCH_1} "${CMAKE_MATCH_2}")
        endif()
    endforeach()
    set(${output_variable} "{ ${record_EXTRA}\
\"package_revision\": ${record_REVISION}, \"png_codec\": \"${record_CODEC}\", \"target\": \"${record_TARGET}\",\
\"skia\": { \"commit\": \"${record_COMMIT}\" }, \"toolchain\": { \"compiler\": \"${record_COMPILER}\" },\
\"configurations\": { \"Debug\": { \"archive_sha256\": \"${record_DEBUG}\" },\
\"Release\": { \"archive_sha256\": \"${record_RELEASE}\" } } }" PARENT_SCOPE)
endfunction()

# `installed_json`이 비면 기록이 없는 폴더이고, `<empty>`면 내용이 없는 기록이다.
function(check kind case_name installed_json result_variable output_variable)
    file(MAKE_DIRECTORY "${work}/${case_name}")
    if(installed_json STREQUAL "<empty>")
        file(WRITE "${work}/${case_name}/VERSION.json" "")
    elseif(NOT installed_json STREQUAL "")
        file(WRITE "${work}/${case_name}/VERSION.json" "${installed_json}")
    endif()
    execute_process(
        COMMAND "${CMAKE_COMMAND}" "-DSOURCE_DIR=${SOURCE_DIR}" "-DBINARY_DIR=${BINARY_DIR}"
            "-DCHECK_KIND=${kind}" "-DCHECK_ROOT=${work}/${case_name}" "-DCHECK_PIN=${work}/${kind}.json"
            ${ARGN} -P "${CMAKE_CURRENT_LIST_FILE}"
        RESULT_VARIABLE result
        OUTPUT_VARIABLE output
        ERROR_VARIABLE errors)
    set(${result_variable} "${result}" PARENT_SCOPE)
    set(${output_variable} "${output}\n${errors}" PARENT_SCOPE)
endfunction()

function(expect_match kind case_name installed_json)
    check("${kind}" "${case_name}" "${installed_json}" result output ${ARGN})
    if(NOT result EQUAL 0 OR NOT output MATCHES "accepted")
        message(FATAL_ERROR "The package of ${case_name} was not accepted:\n${output}")
    endif()
endfunction()

function(expect_mismatch kind case_name installed_json expected_text)
    check("${kind}" "${case_name}" "${installed_json}" result output ${ARGN})
    if(result EQUAL 0)
        message(FATAL_ERROR "The package of ${case_name} was accepted.")
    endif()
    # 진단은 줄을 접어 찍힌다. 공백을 고르게 한 뒤 견준다.
    string(REGEX REPLACE "[ \t\r\n]+" " " folded "${output}")
    foreach(expected IN ITEMS "does not match the pin file" "${expected_text}" "LUIL_CHECK_DEPENDENCY_PINS=OFF")
        string(FIND "${folded}" "${expected}" found)
        if(found EQUAL -1)
            message(FATAL_ERROR "${case_name} stopped for another reason.\nExpected: ${expected}\nGot: ${output}")
        endif()
    endforeach()
endfunction()

# 기록을 읽지 못한 설치본이다. 받기 스크립트는 그 폴더를 자기 것으로 알아보지 못해 거절하므로 먼저 지우라고 안내해야 한다.
function(expect_unreadable kind case_name installed_json)
    check("${kind}" "${case_name}" "${installed_json}" result output ${ARGN})
    if(result EQUAL 0)
        message(FATAL_ERROR "The package of ${case_name} was accepted.")
    endif()
    string(REGEX REPLACE "[ \t\r\n]+" " " folded "${output}")
    foreach(expected IN ITEMS "VERSION.json could not be read" "Delete the folder first" "LUIL_CHECK_DEPENDENCY_PINS=OFF")
        string(FIND "${folded}" "${expected}" found)
        if(found EQUAL -1)
            message(FATAL_ERROR "${case_name} stopped for another reason.\nExpected: ${expected}\nGot: ${output}")
        endif()
    endforeach()
    if(folded MATCHES "installed ''|installed: ,")
        message(FATAL_ERROR "${case_name} showed the values it could not read.\n${output}")
    endif()
endfunction()

# 안내하는 명령은 그대로 붙여 쓸 수 있게 한 줄로 찍힌다. `message`는 들여쓰지 않은 줄을 접고 줄마다 두 칸을 더 붙인다.
function(expect_command kind case_name installed_json command)
    check("${kind}" "${case_name}" "${installed_json}" result output ${ARGN})
    string(FIND "${output}" "\n    ${command}\n" found)
    if(result EQUAL 0 OR found EQUAL -1)
        message(FATAL_ERROR "${case_name} did not print the command on its own line.\nExpected: ${command}\nGot: ${output}")
    endif()
endfunction()

set(both -DCHECK_FLAVORS=Debug,Release)

skia_manifest(same)
expect_match(skia same "${same}" ${both})
skia_manifest(symbols RELEASE cc33)
expect_match(skia symbols "${symbols}" ${both})
skia_manifest(upper_hash DEBUG BB22 RELEASE AA11)
expect_match(skia upper_hash "${upper_hash}" ${both})
# 손으로 빌드한 트리에는 기록이 없다.
expect_match(skia hand_built "" ${both})

skia_manifest(old_commit COMMIT 0ld)
expect_mismatch(skia old_commit "${old_commit}" "installed '0ld', pinned 'c0ffee'" ${both})
skia_manifest(old_revision REVISION 1)
expect_mismatch(skia old_revision "${old_revision}" "package_revision: installed '1', pinned '2'" ${both})
skia_manifest(other_codec CODEC libpng)
expect_mismatch(skia other_codec "${other_codec}" "png_codec: installed 'libpng'" ${both})
skia_manifest(other_target TARGET android-arm64)
expect_mismatch(skia other_target "${other_target}" "target: installed 'android-arm64'" ${both})
skia_manifest(other_compiler COMPILER msvc)
expect_mismatch(skia other_compiler "${other_compiler}" "toolchain: installed 'msvc'" ${both})
skia_manifest(old_archive DEBUG 0000)
expect_mismatch(skia old_archive "${old_archive}" "Debug archive sha256: installed '0000', pinned 'bb22'" ${both})
# 요청하지 않는 구성의 아카이브는 보지 않는다. 다른 곳의 빌드를 가리킨 구성이다.
expect_match(skia old_archive_unused "${old_archive}" -DCHECK_FLAVORS=Release)
skia_manifest(interrupted EXTRA "\"incomplete\": true, ")
expect_mismatch(skia interrupted "${interrupted}" "the installation is incomplete" ${both})
foreach(field IN ITEMS package_revision png_codec target)
    string(JSON without_field REMOVE "${same}" ${field})
    expect_mismatch(skia no_${field} "${without_field}" "${field}: installed ''" ${both})
endforeach()
string(JSON without_field REMOVE "${same}" toolchain compiler)
expect_mismatch(skia no_compiler "${without_field}" "toolchain: installed ''" ${both})
string(JSON without_field REMOVE "${same}" configurations Debug)
expect_mismatch(skia no_debug "${without_field}" "Debug archive sha256: installed ''" ${both})
# 설치가 끊긴 폴더는 남긴 구성이 없어도 받기 스크립트가 알아본다. 지우라고 하지 않는다.
string(JSON started SET "${same}" configurations "{}")
string(JSON started SET "${started}" incomplete true)
expect_mismatch(skia started "${started}" "Debug archive sha256: installed ''" ${both})
# 받기 스크립트가 제 설치본을 알아보는 두 칸이다.
string(JSON without_field REMOVE "${same}" skia)
expect_unreadable(skia no_commit "${without_field}" ${both})
string(JSON without_field REMOVE "${same}" configurations)
expect_unreadable(skia no_configurations "${without_field}" ${both})
expect_unreadable(skia broken_manifest "{" ${both})
expect_unreadable(skia cut_manifest "{ \"package_revision\": 2, \"skia\": { \"comm" ${both})
expect_unreadable(skia empty_manifest "<empty>" ${both})
expect_unreadable(skia empty_object "{}" ${both})
expect_unreadable(skia empty_array "[]" ${both})
expect_unreadable(skia null_manifest "null" ${both})
expect_match(skia broken_switched_off "{" ${both} -DCHECK_PINS=OFF)
set(fetch_command "pwsh -Command \"& ./scripts/fetch_skia.ps1 -Target win-x64 -Configuration Debug,Release\"")
expect_command(skia mismatch_command "${old_commit}" "${fetch_command}" ${both})
expect_command(skia unreadable_command "{" "${fetch_command}" ${both})
expect_command(skia_missing missing_command ""
    "pwsh -Command \"& ./scripts/fetch_skia.ps1 -Target android-arm64 -Configuration Debug,Release\"")
expect_match(skia switched_off "${old_revision}" ${both} -DCHECK_PINS=OFF)

expect_match(webview2 wv_same [=[{ "version": "1.2.3", "sha256": "ABCDEF" }]=])
expect_match(webview2 wv_hand_placed "")
expect_mismatch(webview2 wv_old_version [=[{ "version": "1.0.0", "sha256": "abcdef" }]=] "installed: 1.0.0")
expect_mismatch(webview2 wv_other_archive [=[{ "version": "1.2.3", "sha256": "000000" }]=] "sha256 000000")
expect_mismatch(webview2 wv_interrupted [=[{ "version": "1.2.3", "sha256": "abcdef", "incomplete": true }]=]
    "the installation is incomplete")
# 받기 스크립트가 설치를 시작할 때 적는 기록이다. 끊긴 폴더도 제 것으로 알아보므로 지우라고 하지 않는다.
expect_mismatch(webview2 wv_started [=[{ "version": "", "sha256": "" }]=] "the installation is incomplete")
expect_unreadable(webview2 wv_null_fields [=[{ "version": null, "sha256": null }]=])
expect_unreadable(webview2 wv_broken "{")
expect_unreadable(webview2 wv_empty "<empty>")
expect_unreadable(webview2 wv_empty_object "{}")
expect_unreadable(webview2 wv_no_version [=[{ "sha256": "abcdef" }]=])
expect_unreadable(webview2 wv_no_sha256 [=[{ "version": "1.2.3" }]=])
expect_command(webview2 wv_command [=[{ "version": "1.0.0", "sha256": "abcdef" }]=] "pwsh -File scripts/fetch_webview2.ps1")
expect_match(webview2 wv_switched_off [=[{ "version": "1.0.0", "sha256": "abcdef" }]=] -DCHECK_PINS=OFF)

# 저장소의 핀이 이 검사가 읽는 꼴이다. 핀에서 지어낸 설치본은 맞아야 한다.
include("${SOURCE_DIR}/cmake/dependencies/skia.cmake")
include("${SOURCE_DIR}/cmake/dependencies/webview2.cmake")
file(GLOB skia_pins "${SOURCE_DIR}/third_party/skia-prep*.json")
foreach(pin IN LISTS skia_pins)
    file(READ "${pin}" pin_text)
    string(JSON commit GET "${pin_text}" skia_commit)
    string(JSON revision GET "${pin_text}" package_revision)
    string(JSON codec GET "${pin_text}" png_codec)
    string(JSON target GET "${pin_text}" target)
    string(JSON compiler GET "${pin_text}" toolchain)
    string(JSON debug_hash GET "${pin_text}" assets Debug sha256)
    string(JSON release_hash GET "${pin_text}" assets Release sha256)
    skia_manifest(from_pin COMMIT "${commit}" REVISION "${revision}" CODEC "${codec}" TARGET "${target}"
        COMPILER "${compiler}" DEBUG "${debug_hash}" RELEASE "${release_hash}")
    file(WRITE "${work}/repository/VERSION.json" "${from_pin}")
    luil_check_skia_pin("${work}/repository" "${pin}" Debug Release)
endforeach()
file(READ "${SOURCE_DIR}/third_party/webview2-prep.json" pin_text)
string(JSON pinned_version GET "${pin_text}" version)
string(JSON pinned_sha256 GET "${pin_text}" asset sha256)
file(WRITE "${work}/repository/VERSION.json" "{ \"version\": \"${pinned_version}\", \"sha256\": \"${pinned_sha256}\" }")
luil_check_webview2_pin("${work}/repository" "${SOURCE_DIR}/third_party/webview2-prep.json")

file(REMOVE_RECURSE "${work}")

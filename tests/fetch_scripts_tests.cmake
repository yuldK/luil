cmake_minimum_required(VERSION 4.2)

# 받기 스크립트(scripts/fetch_*.ps1)가 설치 자리를 바꾸는 규칙을 지어낸 패키지와 핀으로 본다.
#  - 네트워크와 third_party의 설치본은 건드리지 않는다. 모든 실행에 -Destination, -PinFile,
#    -ArchiveDirectory, -Offline을 준다.
# 인자: SOURCE_DIR(luil 소스 트리), BINARY_DIR.

find_program(powershell_executable NAMES pwsh NO_CACHE)
if(NOT powershell_executable)
    message(FATAL_ERROR "The fetch script test needs pwsh on PATH.")
endif()

set(work "${BINARY_DIR}/fetch-scripts-test")
file(REMOVE_RECURSE "${work}")
file(MAKE_DIRECTORY "${work}/archives")

# `source`의 내용을 zip으로 묶고 파일 이름의 SHA-256을 돌려준다.
function(make_archive source archive_name hash_variable)
    file(GLOB entries RELATIVE "${source}" "${source}/*")
    file(ARCHIVE_CREATE OUTPUT "${work}/archives/${archive_name}" PATHS ${entries}
        FORMAT zip WORKING_DIRECTORY "${source}")
    file(SHA256 "${work}/archives/${archive_name}" hash)
    set(${hash_variable} "${hash}" PARENT_SCOPE)
endfunction()

function(run_script script result_variable output_variable)
    execute_process(
        COMMAND "${powershell_executable}" -NoProfile -ExecutionPolicy Bypass
            -File "${SOURCE_DIR}/scripts/${script}" ${ARGN}
            -ArchiveDirectory "${work}/archives" -Offline
        RESULT_VARIABLE result
        OUTPUT_VARIABLE output
        ERROR_VARIABLE errors)
    set(${result_variable} "${result}" PARENT_SCOPE)
    set(${output_variable} "${output}\n${errors}" PARENT_SCOPE)
endfunction()

function(expect_success script)
    run_script("${script}" result output ${ARGN})
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "${script} ${ARGN} failed:\n${output}")
    endif()
    set(last_output "${output}" PARENT_SCOPE)
endfunction()

# 오류 글의 줄 바꿈은 PowerShell이 창 너비에 맞춰 접으므로, 접히지 않는 짧은 조각을 본다.
function(expect_failure script expected_text)
    run_script("${script}" result output ${ARGN})
    if(result EQUAL 0)
        message(FATAL_ERROR "${script} ${ARGN} was expected to fail:\n${output}")
    endif()
    string(FIND "${output}" "${expected_text}" found)
    if(found EQUAL -1)
        message(FATAL_ERROR "${script} ${ARGN} failed for another reason.\nExpected: ${expected_text}\nGot: ${output}")
    endif()
endfunction()

function(expect_file path)
    if(NOT EXISTS "${path}")
        message(FATAL_ERROR "Expected to exist: ${path}")
    endif()
endfunction()

function(expect_no_file path)
    if(EXISTS "${path}")
        message(FATAL_ERROR "Expected to be gone: ${path}")
    endif()
endfunction()

function(expect_configurations destination)
    file(READ "${destination}/VERSION.json" manifest)
    string(JSON count LENGTH "${manifest}" configurations)
    set(names)
    if(count GREATER 0)
        math(EXPR last "${count} - 1")
        foreach(index RANGE ${last})
            string(JSON name MEMBER "${manifest}" configurations ${index})
            list(APPEND names "${name}")
        endforeach()
    endif()
    list(SORT names)
    if(NOT names STREQUAL "${ARGN}")
        message(FATAL_ERROR "${destination}/VERSION.json records [${names}], expected [${ARGN}].")
    endif()
endfunction()

# Skia 패키지 판번 하나의 zip과 핀을 짓는다. Debug·Release가 따로 선다.
# `package_revision`은 VERSION.json에 적는 판번이다. 핀과 다르게 주면 어긋난 아카이브가 된다.
function(make_skia_pin pin_name revision package_revision)
    set(assets)
    foreach(configuration IN ITEMS Debug Release)
        string(TOLOWER "${configuration}" flavor)
        set(source "${work}/skia-source/${pin_name}-${flavor}")
        set(build "${source}/out/skia-ui-${flavor}")
        file(WRITE "${build}/args.gn" "# ${pin_name} ${configuration}\n")
        file(WRITE "${build}/skia.lib" "${pin_name} ${configuration} library")
        file(SHA256 "${build}/args.gn" args_hash)
        file(SIZE "${build}/skia.lib" library_size)
        file(WRITE "${source}/include/core/SkCanvas.h" "// ${pin_name}\n")
        file(WRITE "${source}/VERSION.json" "{
  \"package_revision\": ${package_revision},
  \"packaged_at\": \"2000-01-01T00:00:00Z\",
  \"include_vendor_headers\": false,
  \"png_codec\": \"rust\",
  \"target\": \"win-x64\",
  \"toolchain\": { \"compiler\": \"clang-cl\" },
  \"skia\": { \"commit\": \"abc\", \"patches\": [] },
  \"configurations\": {
    \"${configuration}\": { \"args_sha256\": \"${args_hash}\", \"files\": { \"skia.lib\": { \"size\": ${library_size} } } }
  }
}
")
        make_archive("${source}" "${pin_name}-${flavor}.zip" hash)
        list(APPEND assets "\"${configuration}\": { \"file\": \"${pin_name}-${flavor}.zip\", \"sha256\": \"${hash}\" }")
    endforeach()
    list(JOIN assets ",\n    " assets_json)
    file(WRITE "${work}/${pin_name}.json" "{
  \"skia_commit\": \"abc\",
  \"skia_milestone\": \"1\",
  \"png_codec\": \"rust\",
  \"target\": \"win-x64\",
  \"package_revision\": ${revision},
  \"toolchain\": \"clang-cl\",
  \"assets\": {
    ${assets_json}
  }
}
")
endfunction()

make_skia_pin(skia-r1 1 1)
make_skia_pin(skia-r2 2 2)
# 핀은 판번 3이라 하는데 아카이브는 2다. 해시는 핀과 맞으므로 풀고 나서야 어긋난 것을 안다.
make_skia_pin(skia-bad 3 2)

set(skia "${work}/skia-destination")
set(debug_build "${skia}/out/skia-ui-debug")
set(release_build "${skia}/out/skia-ui-release")
set(pin -PinFile "${work}/skia-r1.json" -Destination "${skia}")

expect_success(fetch_skia.ps1 ${pin} -Configuration Release)
expect_file("${release_build}/skia.lib")
expect_file("${skia}/include/core/SkCanvas.h")
expect_configurations("${skia}" Release)

# 구성 하나를 더 받아도 다른 구성은 남는다.
expect_success(fetch_skia.ps1 ${pin} -Configuration Debug)
expect_file("${debug_build}/skia.lib")
expect_file("${release_build}/skia.lib")
expect_configurations("${skia}" Debug Release)
expect_success(fetch_skia.ps1 ${pin} -Configuration Release -Force)
expect_file("${debug_build}/skia.lib")
expect_configurations("${skia}" Debug Release)

# 둘 다 서 있으면 어느 것을 물어도 다시 설치하지 않는다.
expect_success(fetch_skia.ps1 ${pin} -Configuration Debug)
if(NOT last_output MATCHES "Already installed")
    message(FATAL_ERROR "The kept configuration was installed again:\n${last_output}")
endif()

# 상하거나 잘린 구성은 남기지 않는다.
file(WRITE "${debug_build}/skia.lib" "cut")
expect_success(fetch_skia.ps1 ${pin} -Configuration Release -Force)
expect_no_file("${debug_build}")
expect_configurations("${skia}" Release)

# 어긋난 아카이브는 서 있는 설치본을 건드리지 않는다.
expect_success(fetch_skia.ps1 ${pin} -Configuration Debug)
expect_failure(fetch_skia.ps1 "does not match the pin file"
    -PinFile "${work}/skia-bad.json" -Destination "${skia}" -Configuration Release)
expect_file("${debug_build}/skia.lib")
expect_file("${release_build}/skia.lib")
expect_configurations("${skia}" Debug Release)

# 판번이 오르면 앞 판번의 구성은 새 헤더와 어긋나므로 남기지 않는다.
expect_success(fetch_skia.ps1 -PinFile "${work}/skia-r2.json" -Destination "${skia}" -Configuration Debug)
expect_no_file("${release_build}")
expect_configurations("${skia}" Debug)

# 설치본이 아닌 폴더는 -Force를 주어도 건드리지 않는다.
set(foreign "${work}/foreign")
file(WRITE "${foreign}/keep.txt" "mine")
expect_failure(fetch_skia.ps1 "left untouched" -PinFile "${work}/skia-r1.json" -Destination "${foreign}")
expect_failure(fetch_skia.ps1 "left untouched" -PinFile "${work}/skia-r1.json" -Destination "${foreign}" -Force)
expect_file("${foreign}/keep.txt")
expect_no_file("${foreign}/VERSION.json")

# 파일을 자리로 주어도 지우지 않는다.
expect_failure(fetch_skia.ps1 "left untouched" -PinFile "${work}/skia-r1.json" -Destination "${foreign}/keep.txt")
expect_file("${foreign}/keep.txt")

# 빈 폴더는 새 자리다.
file(MAKE_DIRECTORY "${work}/empty")
expect_success(fetch_skia.ps1 -PinFile "${work}/skia-r1.json" -Destination "${work}/empty")
expect_configurations("${work}/empty" Release)

# WebView2와 GameActivity: 지어낸 패키지 하나로 설치 자리의 규칙을 본다.
#  - `source`가 다른 설치본(서로의 것)은 덮지 않는다.
function(make_small_pin pin_name source_name version entry)
    set(source "${work}/small-source/${pin_name}")
    file(WRITE "${source}/${entry}" "${pin_name}")
    make_archive("${source}" "${pin_name}.zip" hash)
    file(WRITE "${work}/${pin_name}.json" "{
  \"source\": \"${source_name}\",
  \"version\": \"${version}\",
  \"target\": \"test\",
  \"asset\": { \"file\": \"${pin_name}.zip\", \"sha256\": \"${hash}\" },
  \"install\": { \"${entry}\": \"${entry}\" }
}
")
endfunction()

foreach(script IN ITEMS fetch_webview2.ps1 fetch_game_activity.ps1)
    get_filename_component(name "${script}" NAME_WE)
    set(destination "${work}/${name}-destination")
    make_small_pin("${name}-1" "https://example.invalid/${name}" "1.0" "one.txt")
    make_small_pin("${name}-2" "https://example.invalid/${name}" "2.0" "two.txt")
    # 같은 판번이 다른 아카이브를 가리키는 핀이다.
    make_small_pin("${name}-repacked" "https://example.invalid/${name}" "2.0" "three.txt")
    # 핀이 아카이브에 없는 파일을 요구한다.
    file(READ "${work}/${name}-1.json" incomplete_pin)
    string(REPLACE "\"one.txt\": \"one.txt\"" "\"missing.txt\": \"missing.txt\"" incomplete_pin "${incomplete_pin}")
    file(WRITE "${work}/${name}-incomplete.json" "${incomplete_pin}")

    expect_success(${script} -PinFile "${work}/${name}-1.json" -Destination "${destination}")
    expect_file("${destination}/one.txt")
    expect_failure(${script} "missing a file" -PinFile "${work}/${name}-incomplete.json" -Destination "${destination}" -Force)
    expect_file("${destination}/one.txt")
    expect_success(${script} -PinFile "${work}/${name}-2.json" -Destination "${destination}")
    expect_file("${destination}/two.txt")
    expect_no_file("${destination}/one.txt")
    expect_success(${script} -PinFile "${work}/${name}-repacked.json" -Destination "${destination}")
    expect_file("${destination}/three.txt")

    expect_failure(${script} "left untouched" -PinFile "${work}/${name}-1.json" -Destination "${foreign}" -Force)
    expect_file("${foreign}/keep.txt")
    expect_failure(${script} "left untouched" -PinFile "${work}/${name}-1.json" -Destination "${skia}" -Force)
    expect_file("${debug_build}/skia.lib")
endforeach()
expect_failure(fetch_game_activity.ps1 "left untouched" -PinFile "${work}/fetch_game_activity-1.json"
    -Destination "${work}/fetch_webview2-destination")
expect_file("${work}/fetch_webview2-destination/three.txt")

file(REMOVE_RECURSE "${work}")

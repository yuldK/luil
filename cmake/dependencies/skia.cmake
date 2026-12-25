include_guard(GLOBAL)

# Skia 헤더·정적 라이브러리·고지·args.gn을 검사해 imported target으로 노출한다.
# 패키지와 직접 빌드한 Skia 트리에 같은 검사를 적용한다 (docs/skia-build.md).
# CMake는 네트워크나 GN을 실행하지 않는다.
# 검사는 Debug·Release 단위로 독립이며 configure 대상 구성의 산출물만 요구한다.
#
# 검사가 보는 것은 **패키지가 자기 옆에 적어 둔 파일**이다 — args.gn과
# toolchain.json. 컴파일러를 찾지도 부르지도 않으므로, 미리 빌드된 패키지를 쓰는
# 소비자에게 clang 설치를 요구하지 않는다. 소비자의 컴파일러는 그대로 MSVC다.

# 산출물이 실제로 luil와 맞는지 configure 시점에 검사한다.
# 잘못된 옵션으로 빌드한 Skia를 링크 오류가 아니라 원인이 드러나는 메시지로 잡는다.
function(luil_check_skia_arguments build_directory)
    set(arguments_file "${build_directory}/args.gn")
    if(NOT EXISTS "${arguments_file}")
        message(FATAL_ERROR
            "Skia args.gn was not found: ${arguments_file}\n"
            "It is part of the package, so this is not a complete one.\n"
            "Fetch it again:\n  ${luil_skia_refetch}\n"
            "See docs/skia-build.md.")
    endif()

    file(READ "${arguments_file}" arguments_text)
    set(LUIL_SKIA_ARGUMENTS_TEXT "${arguments_text}" PARENT_SCOPE)
    foreach(requirement IN LISTS LUIL_SKIA_REQUIRED_ARGUMENTS)
        string(REPLACE "=" ";" requirement_parts "${requirement}")
        list(GET requirement_parts 0 requirement_name)
        list(GET requirement_parts 1 requirement_value)
        if(NOT arguments_text MATCHES
            "${requirement_name}[ \t]*=[ \t]*${requirement_value}")
            message(FATAL_ERROR
                "Skia was built without ${requirement_name} = ${requirement_value}.\n"
                "Build directory: ${build_directory}\n"
                "Rebuild Skia with the argument file in third_party/skia-args.")
        endif()
    endforeach()
endfunction()

# 무엇이 이 산출물을 컴파일했는지 본다.
# args.gn은 "그렇게 gen했다"는 말이고 CRT 지시문은 두 도구사슬이 똑같이 내므로,
# 컴파일러는 패키지가 따로 적어 둔 toolchain.json이 말한다. 그것이 없는 트리
# (손으로 gn gen한 자리)에서는 args.gn의 clang_win이 근거다.
#
# 이것이 계약인 이유는 어긋나도 링크가 성립하기 때문이다. SkRasterPipeline의
# 벡터 형이 clang·gcc의 확장이라, MSVC로 세운 Skia는 CPU 래스터를 픽셀 하나씩
# 처리한다 — 4000x7000 cubic 축소가 13.6 ms 대신 799.8 ms다
# (skia-prep docs/skia-build.md 5.4의 실측).
function(luil_check_skia_toolchain flavor build_directory arguments_text)
    set(toolchain_file "${build_directory}/toolchain.json")
    set(compiler "")
    if(EXISTS "${toolchain_file}")
        file(READ "${toolchain_file}" toolchain_text)
        string(JSON compiler ERROR_VARIABLE toolchain_error
            GET "${toolchain_text}" compiler)
        if(toolchain_error)
            set(compiler "")
        endif()
    elseif(arguments_text MATCHES "clang_win[ \t]*=[ \t\r\n]*\"[^\"]")
        set(compiler "clang-cl")
    endif()

    if(NOT compiler STREQUAL "${LUIL_SKIA_REQUIRED_TOOLCHAIN}")
        if(compiler)
            set(recorded "${compiler}")
        else()
            set(recorded "not recorded")
        endif()
        message(FATAL_ERROR
            "Skia was not compiled with ${LUIL_SKIA_REQUIRED_TOOLCHAIN} "
            "(${flavor}: ${recorded}).\n"
            "Build directory: ${build_directory}\n"
            "luil needs it for the CPU raster path: SkRasterPipeline only "
            "vectorises under clang or gcc, so a Skia built with anything else "
            "links fine and then rasterises one pixel at a time.\n"
            "With the pinned package:\n  ${luil_skia_refetch}\n"
            "  The package is already compiled - nothing here needs a clang "
            "installation, and your own compiler stays MSVC.\n"
            "With a Skia tree you built by hand: build it with clang-cl and "
            "keep the toolchain.json that records it next to the libraries.\n"
            "See docs/skia-build.md.")
    endif()
endfunction()

# MSVC 소비자와 같은 ABI·CRT로 세운 것인지 본다.
#  - is_trivial_abi가 참이면 sk_sp 같은 형이 clang에서만
#    `[[clang::trivial_abi]]`를 달아 호출 규약이 바뀐다. 그 헤더를 MSVC로
#    컴파일하는 luil와 소비자에게는 그 속성이 없으므로, 같은 형이 서로 다른
#    ABI가 되고 링크가 성립한 채 런타임에 깨진다.
#  - CRT는 Debug가 /MTd, 그 밖의 구성이 /MT다. 링커의 /FAILIFMISMATCH가 결국
#    잡지만 그 메시지는 무엇을 어떻게 고쳐야 하는지 말하지 않는다.
function(luil_check_skia_abi flavor build_directory arguments_text)
    if(NOT arguments_text MATCHES "is_trivial_abi[ \t]*=[ \t]*false")
        message(FATAL_ERROR
            "Skia was not built with is_trivial_abi = false.\n"
            "Build directory: ${build_directory}\n"
            "That argument makes clang give sk_sp and friends "
            "[[clang::trivial_abi]], which changes how they are passed. "
            "luil and its consumers compile the same headers with MSVC, "
            "where the attribute does not exist - the two halves would "
            "disagree at run time while linking cleanly.\n"
            "Fetch the pinned package:\n  ${luil_skia_refetch}\n"
            "or rebuild Skia with the argument file in third_party/skia-args.")
    endif()

    # CRT 검사는 MSVC CRT가 있는 대상의 것이다. 대상은 이름으로 가른다 — 설치본의 package config도
    # 이 파일을 쓰고, 거기에는 LUIL_PLATFORM이 없다.
    #  - Android는 대신 패키지가 기대하는 최저 API 수준을 본다.
    #  - macOS는 패키지의 배포 하한을 본다. luil 자신의 하한은 platform/macos.cmake가 본다.
    if(LUIL_SKIA_TARGET MATCHES "^android-")
        luil_check_skia_android_api("${build_directory}" "${arguments_text}")
        return()
    endif()
    if(LUIL_SKIA_TARGET MATCHES "^mac-")
        luil_check_skia_macos_deployment("${build_directory}")
        return()
    endif()
    #  - iOS는 패키지의 배포 하한과, 기기·시뮬레이터 빌드가 이 구성과 같은지를 본다.
    if(LUIL_SKIA_TARGET MATCHES "^ios-")
        luil_check_skia_ios_deployment("${build_directory}")
        return()
    endif()
    if(NOT LUIL_SKIA_TARGET MATCHES "^win-")
        return()
    endif()

    if(flavor STREQUAL "Debug")
        set(expected_runtime "/MTd")
        set(other_runtime "/MT")
    else()
        set(expected_runtime "/MT")
        set(other_runtime "/MTd")
    endif()
    set(runtime_flags "")
    string(REGEX MATCHALL "\"/MTd?\"" runtime_matches "${arguments_text}")
    foreach(match IN LISTS runtime_matches)
        string(REPLACE "\"" "" match "${match}")
        list(APPEND runtime_flags "${match}")
    endforeach()
    if(NOT "${expected_runtime}" IN_LIST runtime_flags
        OR "${other_runtime}" IN_LIST runtime_flags)
        message(FATAL_ERROR
            "Skia's ${flavor} build does not use ${expected_runtime}.\n"
            "Build directory: ${build_directory}\n"
            "extra_cflags says: ${runtime_flags}\n"
            "luil links the static CRT and a ${flavor} configuration needs the "
            "${expected_runtime} flavour of it. Mixing them is what the "
            "linker's /FAILIFMISMATCH would report later, without the "
            "reason.\n"
            "Fetch the pinned package for this configuration:\n  ${luil_skia_refetch}")
    endif()
endfunction()

# Android 패키지가 세워진 API 수준(`ndk_api`)이 이 구성의 API 수준 이하인지 본다.
# 패키지가 쓰는 함수가 그 수준부터 있으므로, 더 낮은 구성은 링크가 되어도 그보다
# 오래된 기기에서 기호를 찾지 못한다 (skia-prep docs/skia-build.md 8.4).
function(luil_check_skia_android_api build_directory arguments_text)
    if(NOT arguments_text MATCHES "ndk_api[ \t]*=[ \t]*([0-9]+)")
        message(FATAL_ERROR
            "Skia's args.gn does not record ndk_api.\n"
            "Build directory: ${build_directory}\n"
            "Fetch the pinned package:\n  ${luil_skia_refetch}")
    endif()
    set(package_api "${CMAKE_MATCH_1}")
    if(ANDROID_PLATFORM_LEVEL LESS package_api)
        message(FATAL_ERROR
            "The Skia package needs Android API ${package_api} or newer, "
            "but this configure targets ${ANDROID_PLATFORM_LEVEL}.\n"
            "Raise ANDROID_PLATFORM to android-${package_api}.")
    endif()
endfunction()

# mac 패키지가 세워진 배포 하한이 이 구성의 것 이하인지 본다. 하한은 toolchain.json이 적는다
# (args.gn에는 없다 — Skia의 GN이 스스로 붙인다). 구성이 더 낮으면 ld가 아카이브마다
# `built for newer macOS version`을 내고, 그보다 오래된 macOS에서 기호를 찾지 못한다.
function(luil_check_skia_macos_deployment build_directory)
    set(toolchain_file "${build_directory}/toolchain.json")
    set(package_minimum "")
    if(EXISTS "${toolchain_file}")
        file(READ "${toolchain_file}" toolchain_text)
        string(JSON package_minimum ERROR_VARIABLE toolchain_error
            GET "${toolchain_text}" macos_deployment_target)
        if(toolchain_error)
            set(package_minimum "")
        endif()
    endif()
    if(NOT package_minimum)
        message(FATAL_ERROR
            "Skia's toolchain.json does not record macos_deployment_target.\n"
            "Build directory: ${build_directory}\n"
            "Fetch the pinned package:\n  ${luil_skia_refetch}")
    endif()
    if(CMAKE_OSX_DEPLOYMENT_TARGET VERSION_LESS package_minimum)
        message(FATAL_ERROR
            "The Skia package needs macOS ${package_minimum} or newer, "
            "but this configure targets ${CMAKE_OSX_DEPLOYMENT_TARGET}.\n"
            "Raise CMAKE_OSX_DEPLOYMENT_TARGET to ${package_minimum}.")
    endif()
endfunction()

# iOS 패키지가 세워진 배포 하한(`ios_deployment_target`)이 이 구성의 것 이하인지, 기기·시뮬레이터
# (`ios_simulator`)가 이 구성의 SDK와 같은지 본다. 시뮬레이터 아카이브는 기기 SDK로 링크되지 않는다 (같은 arm64라도
# 플랫폼 표지가 다르다) — ld가 `building for iOS, but linking in object file built for iOS Simulator`를 낸다.
function(luil_check_skia_ios_deployment build_directory)
    set(toolchain_file "${build_directory}/toolchain.json")
    set(package_minimum "")
    set(package_simulator "")
    if(EXISTS "${toolchain_file}")
        file(READ "${toolchain_file}" toolchain_text)
        string(JSON package_minimum ERROR_VARIABLE toolchain_error
            GET "${toolchain_text}" ios_deployment_target)
        if(toolchain_error)
            set(package_minimum "")
        endif()
        string(JSON package_simulator ERROR_VARIABLE simulator_error
            GET "${toolchain_text}" ios_simulator)
        if(simulator_error)
            set(package_simulator "")
        endif()
    endif()
    if(NOT package_minimum)
        message(FATAL_ERROR
            "Skia's toolchain.json does not record ios_deployment_target.\n"
            "Build directory: ${build_directory}\n"
            "Fetch the pinned package:\n  ${luil_skia_refetch}")
    endif()
    if(CMAKE_OSX_DEPLOYMENT_TARGET VERSION_LESS package_minimum)
        message(FATAL_ERROR
            "The Skia package needs iOS ${package_minimum} or newer, "
            "but this configure targets ${CMAKE_OSX_DEPLOYMENT_TARGET}.\n"
            "Raise CMAKE_OSX_DEPLOYMENT_TARGET to ${package_minimum}.")
    endif()
    if(NOT package_simulator STREQUAL "")
        if(package_simulator AND NOT LUIL_SKIA_TARGET MATCHES "-simulator$")
            message(FATAL_ERROR
                "The Skia package at ${build_directory} is built for the iOS Simulator, "
                "but this configure targets ${LUIL_SKIA_TARGET} (a device).")
        elseif(NOT package_simulator AND LUIL_SKIA_TARGET MATCHES "-simulator$")
            message(FATAL_ERROR
                "The Skia package at ${build_directory} is built for iOS devices, "
                "but this configure targets ${LUIL_SKIA_TARGET} (the simulator).")
        endif()
    endif()
endfunction()

# JSON 글에서 값 하나를 읽는다. 읽지 못하면 비운다.
function(luil_read_skia_record output_variable json_text)
    string(JSON value ERROR_VARIABLE error GET "${json_text}" ${ARGN})
    if(error)
        set(value "")
    endif()
    set(${output_variable} "${value}" PARENT_SCOPE)
endfunction()

# 설치본이 핀이 말하는 그 패키지인지 본다. 핀을 올리고 받기 스크립트를 다시 돌리지 않은 자리는 파일과 GN 인자
# 검사를 모두 지나 옛 Skia로 조용히 빌드되기 때문이다. 판정의 근거는 받기 스크립트가 설치본에 적은 VERSION.json이고,
# 견주는 값은 그 스크립트가 설치를 생략할 때 보는 것과 같다 (scripts/fetch_skia.ps1).
#  - VERSION.json이 없으면 손으로 빌드한 트리다. 견줄 것이 없으므로 지나간다.
#  - 있는데 읽지 못하면 칸마다 다르다고 말하지 않고 따로 알린다. 받기 스크립트는 `skia.commit`과 `configurations`로 제
#    설치본을 알아보며, 그것을 읽지 못한 폴더는 건드리지 않는다. 그래서 폴더를 먼저 지우라고 안내한다.
#  - 남은 인자는 이 패키지의 `out/` 산출물을 쓰는 구성(Debug·Release)이다. 그 구성은 아카이브의 해시까지 본다.
#  - `-Symbols`로 받은 Release는 심볼 자산의 해시를 적으므로 그것도 받아들인다.
function(luil_check_skia_pin package_root pin_file)
    if(DEFINED LUIL_CHECK_DEPENDENCY_PINS AND NOT LUIL_CHECK_DEPENDENCY_PINS)
        return()
    endif()
    if(NOT EXISTS "${package_root}/VERSION.json")
        return()
    endif()
    if(NOT EXISTS "${pin_file}")
        message(FATAL_ERROR "The Skia pin file was not found: ${pin_file}")
    endif()
    file(READ "${pin_file}" pin_text)
    file(READ "${package_root}/VERSION.json" installed_text)

    set(flavors ${ARGN})
    if(NOT flavors)
        set(flavors Debug Release)
    endif()
    string(JOIN "," flavor_list ${flavors})
    luil_read_skia_record(target "${pin_text}" target)
    set(fetch_command
        "pwsh -Command \"& ./scripts/fetch_skia.ps1 -Target ${target} -Configuration ${flavor_list}\"")

    luil_read_skia_record(installed_commit "${installed_text}" skia commit)
    luil_read_skia_record(installed_configurations "${installed_text}" configurations)
    if(installed_commit STREQUAL "" OR installed_configurations STREQUAL "")
        message(FATAL_ERROR
            "The Skia package's VERSION.json could not be read, so the package cannot be compared with the pin file.\n"
            "Package: ${package_root}\n"
            "Pin    : ${pin_file}\n"
            "The fetch script only replaces a folder it can recognise by that file. "
            "Delete the folder first, then fetch it:\n"
            "  ${fetch_command}\n"
            "To build with this package anyway, set LUIL_CHECK_DEPENDENCY_PINS=OFF.")
    endif()

    set(differences "")
    foreach(field IN ITEMS
        "skia_commit=skia.commit"
        "package_revision=package_revision"
        "png_codec=png_codec"
        "target=target"
        "toolchain=toolchain.compiler")
        string(REGEX MATCH "^([^=]+)=(.+)$" matched "${field}")
        set(name "${CMAKE_MATCH_1}")
        string(REPLACE "." ";" installed_path "${CMAKE_MATCH_2}")
        luil_read_skia_record(pinned "${pin_text}" "${name}")
        luil_read_skia_record(installed "${installed_text}" ${installed_path})
        if(NOT installed STREQUAL pinned)
            list(APPEND differences "${name}: installed '${installed}', pinned '${pinned}'")
        endif()
    endforeach()

    # 옮기다 끊긴 설치 자리는 받기 스크립트가 이 표지를 남긴다.
    luil_read_skia_record(incomplete "${installed_text}" incomplete)
    if(incomplete)
        list(APPEND differences "the installation is incomplete")
    endif()

    foreach(flavor IN LISTS ARGN)
        luil_read_skia_record(installed "${installed_text}" configurations "${flavor}" archive_sha256)
        string(TOLOWER "${installed}" installed)
        set(accepted "")
        foreach(asset IN ITEMS "${flavor}" "${flavor}Symbols")
            luil_read_skia_record(pinned "${pin_text}" assets "${asset}" sha256)
            string(TOLOWER "${pinned}" pinned)
            if(NOT pinned STREQUAL "")
                list(APPEND accepted "${pinned}")
            endif()
        endforeach()
        if(installed STREQUAL "" OR NOT installed IN_LIST accepted)
            string(JOIN "' or '" accepted_text ${accepted})
            list(APPEND differences "${flavor} archive sha256: installed '${installed}', pinned '${accepted_text}'")
        endif()
    endforeach()

    if(differences STREQUAL "")
        return()
    endif()
    string(JOIN "\n  " difference_text ${differences})
    message(FATAL_ERROR
        "The Skia package does not match the pin file.\n"
        "Package: ${package_root}\n"
        "Pin    : ${pin_file}\n"
        "  ${difference_text}\n"
        "Fetch it:\n  ${fetch_command}\n"
        "To build with this package anyway, set LUIL_CHECK_DEPENDENCY_PINS=OFF.")
endfunction()

# flavor 하나의 산출물 전체를 검사한다.
# Skia 빌드는 skia.lib 하나가 아니라 external별 라이브러리를 함께 낸다.
function(luil_check_skia_build flavor build_directory)
    # 이 아래의 검사가 안내하는 명령이다. CMake의 변수는 부르는 함수에도 보인다.
    #  - 안내하는 글은 명령을 두 칸 들여쓴 제 줄에 둔다. `message`는 들여쓰지 않은 줄을 접어 그대로 붙여 쓸 수 없게 한다.
    # 받기 스크립트는 요청하지 않은 구성을 남기므로 걸린 구성만 다시 받게 한다.
    set(luil_skia_refetch
        "pwsh -File scripts/fetch_skia.ps1 -Target ${LUIL_SKIA_TARGET} -Configuration ${flavor} -Force")
    foreach(component IN LISTS ARGN)
        if(NOT EXISTS "${build_directory}/${component}")
            message(FATAL_ERROR
                "A Skia ${flavor} build output is missing: "
                "${build_directory}/${component}\n"
                "This configure builds a ${flavor}-flavored configuration, "
                "so that Skia flavour is required.\n"
                "Fetch it:\n  pwsh -File scripts/fetch_skia.ps1 -Target ${LUIL_SKIA_TARGET} -Configuration ${flavor}\n"
                "or point LUIL_SKIA_BUILD_DEBUG/RELEASE at existing builds.")
        endif()
    endforeach()
    luil_check_skia_arguments("${build_directory}")
    # 기능 인자가 맞아도 무엇이 어떻게 컴파일했는가는 따로다.
    # 그쪽이 어긋나면 링크가 성립한 채 조용히 다른 물건이 된다.
    luil_check_skia_toolchain("${flavor}" "${build_directory}"
        "${LUIL_SKIA_ARGUMENTS_TEXT}")
    luil_check_skia_abi("${flavor}" "${build_directory}"
        "${LUIL_SKIA_ARGUMENTS_TEXT}")
endfunction()

# 검증된 flavor의 location만 노출한다.
# per-config location이 독립이라 반대쪽 flavor가 없어도 target은 성립한다.
#  - 인자는 **파일 이름**이다. rust png를 쓰는 Skia는 bazel 산출물(.a)을 내므로
#    확장자가 하나로 정해지지 않는다. target 이름은 그 이름에서 확장자를 뗀다.
function(luil_add_skia_component file_name)
    get_filename_component(name "${file_name}" NAME_WE)
    set(target "luil_skia_${name}")
    # 설치본의 config는 `find_package(luil)`마다 luil_find_skia를 다시 부른다. 전역 target은 한 번만 세운다.
    if(TARGET "${target}")
        return()
    endif()
    add_library("${target}" STATIC IMPORTED GLOBAL)
    set(imported_configurations "")
    if(LUIL_SKIA_NEEDS_DEBUG)
        list(APPEND imported_configurations DEBUG)
        set_target_properties("${target}" PROPERTIES
            IMPORTED_LOCATION_DEBUG "${LUIL_SKIA_BUILD_DEBUG}/${file_name}")
    endif()
    if(LUIL_SKIA_NEEDS_RELEASE)
        list(APPEND imported_configurations RELEASE)
        # 접미사 없는 location은 build type을 정하지 않은 단일 구성 빌드가
        # 결정적으로 Release 산출물을 집게 한다.
        set_target_properties("${target}" PROPERTIES
            IMPORTED_LOCATION_RELEASE "${LUIL_SKIA_BUILD_RELEASE}/${file_name}"
            IMPORTED_LOCATION "${LUIL_SKIA_BUILD_RELEASE}/${file_name}")
    endif()
    set_target_properties("${target}" PROPERTIES
        IMPORTED_CONFIGURATIONS "${imported_configurations}")
    # Debug 외 구성(MinSizeRel·RelWithDebInfo·사용자 정의)은 Release 산출물을 쓴다.
    # 전역 변수는 target 생성 이후라 여기 닿지 않으므로 target 속성으로 직접 건다.
    foreach(configuration IN LISTS LUIL_SKIA_MAPPED_CONFIGURATIONS)
        set_target_properties("${target}" PROPERTIES
            "MAP_IMPORTED_CONFIG_${configuration}" "Release")
    endforeach()
endfunction()

# 검사를 마친 아카이브를 소비자가 링크하는 target 하나(`luil_skia`)로 묶는다.
function(luil_add_skia_interface skia_components)
    set(component_targets "")
    foreach(component IN LISTS skia_components)
        luil_add_skia_component("${component}")
        get_filename_component(component_stem "${component}" NAME_WE)
        list(APPEND component_targets "luil_skia_${component_stem}")
    endforeach()

    add_library(luil_skia INTERFACE)
    target_include_directories(luil_skia SYSTEM INTERFACE "${LUIL_SKIA_ROOT}")
    if(LUIL_SKIA_TARGET MATCHES "^android-")
        # Android 소비자의 링크 계약이다 (skia-prep docs/skia-build.md 8.5).
        # 157 r1은 rust 아카이브의 중복 Skia 오브젝트를 걷었으므로 중복 정의를
        # 허용하지 않는다. 아카이브끼리 서로 부르는 기호만 한 묶음으로 다시 훑어 푼다.
        string(JOIN "," component_group ${component_targets})
        set(component_link_items "$<LINK_GROUP:RESCAN,${component_group}>")
    else()
        # 다시 훑는 묶음은 한 번만 훑는 GNU 계열 링커의 것이다. MSVC와 Apple의 링커는 아카이브를
        # 순서와 무관하게 풀고, CMake도 Apple 대상에는 RESCAN을 정의하지 않는다.
        set(component_link_items ${component_targets})
    endif()
    target_link_libraries(luil_skia
        INTERFACE
            ${component_link_items}
            # Skia가 요구하는 시스템 라이브러리다 (대상마다 CMakeLists.txt에 있다).
            # luil가 직접 쓰는 것은 src/CMakeLists.txt에 따로 있다.
            ${LUIL_SKIA_SYSTEM_LIBRARIES}
            # rust png 코덱이 더 요구하는 것이다 (CMakeLists.txt에 이유가 있다).
            ${LUIL_SKIA_RUST_PNG_SYSTEM_LIBRARIES})
    # APNG(움직이는 png)를 읽는다. rust 코덱을 요구 인자에 두었으므로 늘 그렇다.
    # 매크로를 남겨 두는 것은 소비자가 이미 이것으로 가드한 코드를 쓸 수 있어서다.
    target_compile_definitions(luil_skia INTERFACE LUIL_ANIMATED_PNG=1)
    # 텍스트 기능의 소비자 정의다 (skia-prep docs/skia-build.md 6.1). skshaper·skunicode의
    # public_config가 붙이는 것과 같고, `SkShaper.h`·`FactoryHelpers.h`가 이것으로
    # 선언을 가른다. 클래스 배치는 바꾸지 않으므로 텍스트를 끈 구성에는 주지 않는다.
    #  - `SK_DISABLE_LEGACY_SKSHAPER_FUNCTIONS`는 주지 않는다. SkShaper의 순수 가상
    #    함수를 없애 vtable이 패키지와 어긋난다.
    if("text" IN_LIST LUIL_SKIA_FEATURES)
        target_compile_definitions(luil_skia INTERFACE
            SK_SHAPER_PRIMITIVE_AVAILABLE
            SK_SHAPER_HARFBUZZ_AVAILABLE
            SK_SHAPER_UNICODE_AVAILABLE
            SK_UNICODE_AVAILABLE
            SK_UNICODE_ICU_IMPLEMENTATION)
    endif()
    if("text_fallback" IN_LIST LUIL_SKIA_FEATURES)
        target_compile_definitions(luil_skia INTERFACE SK_UNICODE_LIBGRAPHEME_IMPLEMENTATION)
    endif()
    # 소비자가 쓰는 공개 이름이다.
    # 다른 Skia 패키지의 별칭 (unofficial::skia::skia 등)과 충돌하지 않도록 하나만 정의한다.
    add_library(luil::skia ALIAS luil_skia)
endfunction()

function(luil_find_skia)
    if(NOT IS_DIRECTORY "${LUIL_SKIA_ROOT}"
        OR NOT EXISTS "${LUIL_SKIA_ROOT}/include/core/SkCanvas.h")
        message(FATAL_ERROR
            "The Skia package was not found: ${LUIL_SKIA_ROOT}\n"
            "Fetch it:\n  pwsh -Command \"& ./scripts/fetch_skia.ps1 -Target ${LUIL_SKIA_TARGET} -Configuration Debug,Release\"\n"
            "It downloads the package pinned by third_party/skia-prep*.json - "
            "headers, static libraries and notices, nothing else.\n"
            "See docs/skia-build.md. To use a Skia tree you built by hand "
            "instead, point LUIL_SKIA_ROOT at it.")
    endif()

    # 이 configure가 실제로 빌드하는 구성을 모은다.
    # Debug 구성은 /MTd 산출물을, 그 밖의 구성은 /MT 산출물을 쓴다.
    get_property(generator_is_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
    if(generator_is_multi_config)
        set(build_configurations ${CMAKE_CONFIGURATION_TYPES})
    else()
        set(build_configurations "${CMAKE_BUILD_TYPE}")
    endif()
    # 구성이 비면(단일 구성 + build type 미지정) Release 산출물로 링크한다.
    if(NOT build_configurations)
        set(build_configurations "Release")
    endif()

    set(LUIL_SKIA_NEEDS_DEBUG FALSE)
    set(LUIL_SKIA_NEEDS_RELEASE FALSE)
    set(LUIL_SKIA_MAPPED_CONFIGURATIONS "")
    foreach(configuration IN LISTS build_configurations)
        string(TOUPPER "${configuration}" configuration_name)
        if(configuration_name STREQUAL "DEBUG")
            set(LUIL_SKIA_NEEDS_DEBUG TRUE)
        else()
            set(LUIL_SKIA_NEEDS_RELEASE TRUE)
            if(NOT configuration_name STREQUAL "RELEASE")
                list(APPEND LUIL_SKIA_MAPPED_CONFIGURATIONS
                    "${configuration_name}")
            endif()
        endif()
    endforeach()
    list(REMOVE_DUPLICATES LUIL_SKIA_MAPPED_CONFIGURATIONS)

    set(skia_components ${LUIL_SKIA_COMPONENTS})

    set(validated_flavors "")
    if(LUIL_SKIA_NEEDS_DEBUG)
        luil_check_skia_build(Debug "${LUIL_SKIA_BUILD_DEBUG}" ${skia_components})
        list(APPEND validated_flavors Debug)
    endif()
    if(LUIL_SKIA_NEEDS_RELEASE)
        luil_check_skia_build(Release "${LUIL_SKIA_BUILD_RELEASE}" ${skia_components})
        list(APPEND validated_flavors Release)
    endif()

    # 핀은 설치본 config 옆의 것이 먼저다. 그 luil을 빌드할 때의 핀이다. 빌드 트리에서는 third_party의 것이다.
    if(LUIL_SKIA_TARGET STREQUAL "win-x64")
        set(pin_name "skia-prep.json")
    else()
        set(pin_name "skia-prep-${LUIL_SKIA_TARGET}.json")
    endif()
    set(pin_file "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/${pin_name}")
    if(NOT EXISTS "${pin_file}")
        get_filename_component(pin_file
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../../third_party/${pin_name}" ABSOLUTE)
    endif()
    # 다른 곳의 빌드를 가리킨 구성은 패키지의 아카이브와 상관이 없다.
    set(packaged_flavors "")
    foreach(flavor IN LISTS validated_flavors)
        string(TOUPPER "${flavor}" flavor_name)
        string(TOLOWER "${flavor}" flavor_directory)
        get_filename_component(build_directory "${LUIL_SKIA_BUILD_${flavor_name}}" ABSOLUTE)
        get_filename_component(packaged_directory
            "${LUIL_SKIA_ROOT}/out/skia-ui-${flavor_directory}" ABSOLUTE)
        if(build_directory STREQUAL packaged_directory)
            list(APPEND packaged_flavors "${flavor}")
        endif()
    endforeach()
    luil_check_skia_pin("${LUIL_SKIA_ROOT}" "${pin_file}" ${packaged_flavors})
    # 핀이나 설치본이 바뀌면 다시 구성해 대조한다.
    if(EXISTS "${pin_file}" AND EXISTS "${LUIL_SKIA_ROOT}/VERSION.json")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
            "${pin_file}" "${LUIL_SKIA_ROOT}/VERSION.json")
    endif()

    # 두 번째 `find_package(luil)`에서는 target이 이미 서 있다. 위의 검사와 아래에서 호출자에게
    # 올리는 값은 호출마다 필요하므로 target을 세우는 자리만 건너뛴다.
    if(NOT TARGET luil_skia)
        luil_add_skia_interface("${skia_components}")
    endif()

    # luil-targets.cmake가 뒤에 만드는 imported target도 같은 맵핑을 따른다.
    # 앱은 Debug와 Release만 쓰지만 IDE가 다른 구성을 만들 수 있어 매핑을 명시한다.
    set(CMAKE_MAP_IMPORTED_CONFIG_MINSIZEREL "Release;" PARENT_SCOPE)
    set(CMAKE_MAP_IMPORTED_CONFIG_RELWITHDEBINFO "Release;" PARENT_SCOPE)
    # 설치 config가 설치본의 구성 완결성을 같은 flavor 기준으로 검사한다.
    set(LUIL_SKIA_NEEDS_DEBUG "${LUIL_SKIA_NEEDS_DEBUG}" PARENT_SCOPE)
    set(LUIL_SKIA_NEEDS_RELEASE "${LUIL_SKIA_NEEDS_RELEASE}" PARENT_SCOPE)

    string(REPLACE ";" ", " validated_flavors_text "${validated_flavors}")
    if(LUIL_SKIA_FEATURES)
        string(REPLACE ";" ", " features_text "${LUIL_SKIA_FEATURES}")
    else()
        set(features_text "core only")
    endif()
    message(STATUS
        "Skia: ${LUIL_SKIA_ROOT} "
        "(${LUIL_SKIA_TARGET}; ${validated_flavors_text}; ${LUIL_SKIA_REQUIRED_TOOLCHAIN}; "
        "features: ${features_text})")
endfunction()

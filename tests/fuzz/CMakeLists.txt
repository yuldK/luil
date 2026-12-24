# 바깥에서 온 바이트를 읽는 분석기의 퍼징 진입점이다 (LUIL_BUILD_FUZZERS, docs/concepts/build-system.md의 "퍼징").
# 진입점마다 실행 파일 하나다. 새 진입점은 `<이름>_fuzz.cpp`를 두고, seeds.cpp가 같은 이름의 폴더에 씨앗을 짓게 한 뒤
# 아래에서 luil_add_fuzzer(<이름>)을 부른다.

set(luil_fuzz_seed_directory "${CMAKE_CURRENT_BINARY_DIR}/seeds")

# 씨앗을 짓는 도구다. 계측한 luil_core를 링크하면 libFuzzer의 `main`이 따라오므로 필요한 소스만 따로 컴파일한다.
add_executable(luil_fuzz_seeds
    seeds.cpp
    "${LUIL_SOURCE_DIRECTORY}/macos/instance_message.cpp"
    "${LUIL_SOURCE_DIRECTORY}/text/utf8_text.cpp"
    "${LUIL_SOURCE_DIRECTORY}/win32/instance_message.cpp"
    "${LUIL_SOURCE_DIRECTORY}/win32/utf8.cpp")
target_include_directories(luil_fuzz_seeds
    PRIVATE
        "${LUIL_INCLUDE_DIRECTORY}"
        "${LUIL_SOURCE_DIRECTORY}"
        "${PROJECT_SOURCE_DIR}/tests")
target_link_libraries(luil_fuzz_seeds PRIVATE luil_options)

add_test(NAME luil_fuzz_seeds COMMAND luil_fuzz_seeds "${luil_fuzz_seed_directory}")
set_tests_properties(luil_fuzz_seeds PROPERTIES FIXTURES_SETUP luil_fuzz_seeds TIMEOUT 60 LABELS "fuzz")

# 모든 진입점과 씨앗 도구를 짓는 target이다 (빌드 프리셋이 부른다).
add_custom_target(luil_fuzz DEPENDS luil_fuzz_seeds)

# 진입점 하나를 세운다. ARGN은 luil_core 밖에 있어 함께 컴파일하고 계측할 소스다.
# ctest는 씨앗을 한 번씩만 돌린다. 새 입력을 찾는 실행은 사람이 시간을 정해 한다.
function(luil_add_fuzzer name)
    set(target "luil_fuzz_${name}")
    add_executable("${target}"
        "${name}_fuzz.cpp"
        fuzz_support.h
        "${PROJECT_SOURCE_DIR}/tests/core_platform_stub.cpp"
        ${ARGN})
    target_include_directories("${target}" PRIVATE "${LUIL_SOURCE_DIRECTORY}")
    target_link_libraries("${target}" PRIVATE luil::luil_core luil_options)
    luil_instrument_for_fuzzing("${target}")
    add_dependencies(luil_fuzz "${target}")
    luil_set_ide_folder("Tests/Fuzz" "${target}")

    add_test(NAME "${target}" COMMAND "${target}" -runs=0 "${luil_fuzz_seed_directory}/${name}")
    set_tests_properties("${target}" PROPERTIES FIXTURES_REQUIRED luil_fuzz_seeds TIMEOUT 120 LABELS "fuzz")
endfunction()

luil_add_fuzzer(clipboard_dib)
luil_add_fuzzer(dns_message "${LUIL_SOURCE_DIRECTORY}/net/dns_message.cpp")
luil_add_fuzzer(image_decode)
luil_add_fuzzer(instance_message_unix "${LUIL_SOURCE_DIRECTORY}/macos/instance_message.cpp")
luil_add_fuzzer(instance_message_win32
    "${LUIL_SOURCE_DIRECTORY}/win32/instance_message.cpp"
    "${LUIL_SOURCE_DIRECTORY}/win32/utf8.cpp")
luil_add_fuzzer(markdown)
luil_add_fuzzer(rich_text_html)
luil_set_ide_folder("Tests/Fuzz" luil_fuzz luil_fuzz_seeds)

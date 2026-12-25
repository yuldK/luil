include_guard(GLOBAL)

# clang의 UndefinedBehaviorSanitizer 구성이다 (LUIL_ENABLE_UBSAN). macOS와 Android는 그 플랫폼의 clang이, Windows는 Visual Studio에
# 딸린 clang-cl이 짓는다. 개발용 구성이라 라이브러리를 배포하거나 설치하는 데 쓰지 않는다
# (docs/concepts/build-system.md의 "정의되지 않은 동작 검사").

# 이 구성에서 돌 수 있는지 본다.
function(luil_validate_clang_ubsan)
    if(NOT PROJECT_IS_TOP_LEVEL)
        message(FATAL_ERROR "LUIL_ENABLE_UBSAN is for luil's own development builds, not for a consumer project.")
    endif()
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "^(Clang|AppleClang)$")
        message(FATAL_ERROR
            "LUIL_ENABLE_UBSAN needs clang. Current compiler: ${CMAKE_CXX_COMPILER_ID}\n"
            "On Windows configure with the clang-cl toolset (preset vs2026-ubsan).")
    endif()
    if(NOT WIN32)
        return()
    endif()
    # Windows의 test에는 Debug가 아닌 구성에서 AddressSanitizer를 거는 것이 있다. 두 검사를 한 빌드에 두지 않는다.
    if(CMAKE_CONFIGURATION_TYPES)
        set(configurations "${CMAKE_CONFIGURATION_TYPES}")
    else()
        set(configurations "${CMAKE_BUILD_TYPE}")
    endif()
    if(NOT configurations STREQUAL "Debug")
        message(FATAL_ERROR
            "LUIL_ENABLE_UBSAN builds the Debug configuration only on Windows.\n"
            "Use -DCMAKE_CONFIGURATION_TYPES=Debug (preset vs2026-ubsan).")
    endif()
endfunction()

# 뒤에 세우는 모든 target(Catch2·md4c·라이브러리·test)에 UBSan을 건다. 의존성을 찾기 전에 부른다.
#  - 어긋난 자리를 찍은 뒤 프로세스를 끝낸다. 이어 달리게 두면 test가 통과로 끝나 ctest가 보고를 감춘다.
#  - `vptr`와 `function` 검사는 끈다. 형 정보와 계측이 필요한데 Skia 패키지는 둘 다 없이 지은 것이다.
macro(luil_enable_clang_ubsan)
    set(luil_ubsan_options -fsanitize=undefined -fno-sanitize=vptr,function -fno-sanitize-recover=undefined)
    if(WIN32)
        # MSBuild는 clang 드라이버를 거치지 않고 링커를 부르므로 런타임의 자리를 직접 준다. 어느 라이브러리인지는 개체마다 적혀 있다.
        #  - 개체는 `_cxx` 런타임도 청한다. vptr 검사에만 쓰이고 release CRT로 지은 것이라 Debug 개체와 링크되지 않아 뺀다.
        execute_process(COMMAND "${CMAKE_CXX_COMPILER}" --print-runtime-dir
            OUTPUT_VARIABLE luil_ubsan_directory
            OUTPUT_STRIP_TRAILING_WHITESPACE)
        cmake_path(SET luil_ubsan_directory NORMALIZE "${luil_ubsan_directory}")
        if(NOT EXISTS "${luil_ubsan_directory}/clang_rt.ubsan_standalone-x86_64.lib")
            message(FATAL_ERROR
                "The UndefinedBehaviorSanitizer runtime was not found in \"${luil_ubsan_directory}\".\n"
                "Install the \"C++ Clang Compiler for Windows\" component of Visual Studio.")
        endif()
        link_directories("${luil_ubsan_directory}")
        add_link_options(/NODEFAULTLIB:clang_rt.ubsan_standalone_cxx-x86_64.lib)
        unset(luil_ubsan_directory)
        # `luil_options`의 MSVC 옵션은 컴파일러 ID로 갈려 clang-cl에는 붙지 않는다. 뜻을 바꾸는 것만 여기서 맞춘다.
        #  - 경고는 끈다. 라이브러리를 짓는 컴파일러들의 구성이 오류로 보며, 여기서는 보고만 남아야 읽힌다.
        add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:/w>" "$<$<COMPILE_LANGUAGE:CXX>:/utf-8;/Zc:__cplusplus>")
    else()
        list(APPEND luil_ubsan_options -fno-omit-frame-pointer)
        add_link_options(-fsanitize=undefined)
        if(ANDROID)
            # Android의 clang은 런타임을 공유 라이브러리로 건다. 기기에 test 실행 파일 하나만 올려도 돌게 실행 파일에는 넣는다.
            add_link_options("$<$<STREQUAL:$<TARGET_PROPERTY:TYPE>,EXECUTABLE>:-static-libsan>")
        endif()
    endif()
    add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX,OBJCXX>:${luil_ubsan_options}>")
    unset(luil_ubsan_options)
endmacro()

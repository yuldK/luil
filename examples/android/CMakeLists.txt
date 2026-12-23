# Android 예제의 네이티브 절반이다.
# luil의 CMake가 공유 라이브러리로 세우고, 이 디렉터리의 Gradle 프로젝트가 APK로 싼다.
# Gradle은 <빌드>/jniLibs/<SMB 설정>/<예제>/<구성>/<abi>에서 그 예제의 라이브러리만 집는다
# (app/build.gradle.kts). target 이름은 luil_<예제>이고 Gradle의 flavor 이름이 그 <예제>다.
set(luil_package plain)
if(TARGET luil_smb2)
    set(luil_package smb)
endif()
# APK assets에 싣는 자리다. 고지 화면(NoticesActivity)이 여기의 글을 읽는다.
set(luil_notice_directory "${CMAKE_BINARY_DIR}/notices/${luil_package}")
if(TARGET luil_smb2)
    configure_file("${LUIL_LIBSMB2_ROOT}/LICENCE-LGPL-2.1.txt"
        "${luil_notice_directory}/LICENCE-LGPL-2.1.txt" COPYONLY)
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/../libsmb2-notice.txt"
        "${luil_notice_directory}/libsmb2-notice.txt" COPYONLY)
endif()
# 생성기는 출력 파일 옆에 중간 파일을 쓰므로 만드는 자리와 assets를 나눈다.
set(luil_android_notices "${LUIL_GENERATED_DIRECTORY}/third_party_notices.txt")
luil_generate_third_party_notices("${luil_android_notices}")
configure_file("${luil_android_notices}" "${luil_notice_directory}/third_party_notices.txt" COPYONLY)
# 같은 빌드 디렉터리에서 옵션을 바꿔도 이전 패키지의 라이브러리와 고지는 읽지 않는다.
file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/luil-android.properties" CONTENT "package=${luil_package}\n")
set(luil_jni_root "${CMAKE_BINARY_DIR}/jniLibs/${luil_package}")

function(luil_add_android_example example)
    cmake_parse_arguments(PARSE_ARGV 1 arguments "" "" "SOURCES")
    set(target luil_${example})
    add_library(${target} SHARED ${arguments_SOURCES})
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/..")
    target_link_libraries(${target} PRIVATE luil::luil luil_options)
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:${target}>"
            "${luil_jni_root}/${example}/$<CONFIG>/${ANDROID_ABI}/$<TARGET_FILE_NAME:${target}>"
        VERBATIM)
    # SMB를 켠 구성은 libsmb2.so를 따로 싼다. 앱 라이브러리에 섞지 않은 공유 라이브러리라야 LGPL-2.1의
    # "바꿔 끼울 수 있다"가 선다 (docs/smb-client-design.md).
    if(TARGET luil_smb2)
        add_dependencies(${target} luil_smb2)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "$<TARGET_FILE:luil_smb2>"
                "${luil_jni_root}/${example}/$<CONFIG>/${ANDROID_ABI}/$<TARGET_FILE_NAME:luil_smb2>"
            VERBATIM)
    endif()
endfunction()

# hello — 앱 쪽 절반(hello_app)은 Windows와 같은 파일이다.
luil_add_android_example(hello
    SOURCES
        ../hello/android_main.cpp
        ../hello/hello_app.cpp
        ../hello/hello_app.h)

# widgets — 섹션 파일과 앱 골격은 Windows와 같은 파일이다.
luil_add_android_example(widgets
    SOURCES
        ../widgets/android_main.cpp
        ../widgets/app.cpp
        ../widgets/app.h
        ../widgets/choices_section.cpp
        ../widgets/controls_section.cpp
        ../widgets/inputs_section.cpp
        ../widgets/popups_section.cpp
        ../widgets/status_section.cpp
        ../widgets/toasts_section.cpp)

# mobile demo — 휴대폰·태블릿용 demo다. 페이지와 셸은 Windows와 같은 파일이다.
include("${CMAKE_CURRENT_SOURCE_DIR}/../mobile_demo/mobile_demo.cmake")
luil_mobile_demo_sources(luil_mobile_demo_files)
luil_add_android_example(mobile_demo
    SOURCES
        ../mobile_demo/android_main.cpp
        ${luil_mobile_demo_files})

luil_set_ide_folder("Examples" luil_hello luil_mobile_demo luil_widgets)

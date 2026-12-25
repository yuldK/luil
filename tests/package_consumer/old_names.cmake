# 옛 이름(`luil::win32`의 별칭)의 지울 판 표시가 설치본의 소비자에게 닿는지 본다 (docs/concepts/consumer-contract.md).
#  1. 옛 이름마다 새 이름을 적은 경고가 나고, 그 밖의 것은 그대로 빌드된다.
#  2. 그 경고를 오류로 보는 소비자는 빌드에 실패한다.
#  3. 같은 소비자가 `LUIL_KEEP_OLD_NAMES`를 정의하면 다시 빌드된다.
# 새 이름만 쓰는 소스(new_names.cpp)가 경고 없이 빌드되는 것은 CMakeLists.txt의 target이 본다.
set(old_names
    app_host
    logic_driver
    popup_dismiss_reason
    ui_frame
    ui_popup
    ui_window
    window_placement
    ui_webview
    webview_creation_failure
    webview_event
    webview_event_kind
    webview_layer
    webview_policy
    backdrop_report
    backdrop_status
    hotkey_report
    hotkey_status
    jump_list_report
    jump_list_status
    taskbar_report
    taskbar_status
    tray_report
    tray_status
    window_delegate
    window_position
    window_presentation
)

# 이름을 함수 인자의 형으로 쓴다. MSVC는 상속 목록과 `이름::값` 꼴에서는 알리지 않는다.
set(old_names_source "#include \"luil/luil.h\"\n")
foreach(name IN LISTS old_names)
    string(APPEND old_names_source "void take(luil::win32::${name}*);\n")
endforeach()

if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    set(warning_options /W4)
    set(error_options /W4 /we4996)
else()
    set(warning_options -Wdeprecated-declarations)
    set(error_options -Werror=deprecated-declarations)
endif()

# 컴파일만 본다. 링크할 것이 없고, 설치본을 다시 지은 뒤의 답이 앞 실행의 캐시로 남지 않게 한다.
#  - try_compile은 imported target만 옮긴다. config가 세우는 `luil_skia`는 보통 INTERFACE target이라 include 경로를 따로 넘긴다.
function(compile_old_names result output)
    set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
    get_target_property(skia_include luil_skia INTERFACE_INCLUDE_DIRECTORIES)
    try_compile(compiled
        SOURCE_FROM_VAR old_names.cpp old_names_source
        CMAKE_FLAGS "-DINCLUDE_DIRECTORIES=${skia_include}"
        COMPILE_DEFINITIONS ${ARGN}
        LINK_LIBRARIES luil::luil
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        OUTPUT_VARIABLE compile_output
        NO_CACHE)
    set(${result} "${compiled}" PARENT_SCOPE)
    set(${output} "${compile_output}" PARENT_SCOPE)
endfunction()

compile_old_names(warned warned_output ${warning_options})
if(NOT warned)
    message(FATAL_ERROR "The old window names do not compile.\n${warned_output}")
endif()
foreach(name IN LISTS old_names)
    # 안내 글이 적는 새 이름을 찾는다. 이름 하나가 다른 이름의 앞부분일 수 있으므로 (`webview_event`, `webview_event_kind`) 끝을 함께 본다.
    if(NOT warned_output MATCHES "luil::${name}[^a-z_]")
        message(FATAL_ERROR "luil::win32::${name} does not announce its new name.\n${warned_output}")
    endif()
endforeach()

compile_old_names(refused refused_output ${error_options})
if(refused)
    message(FATAL_ERROR "The old window names compiled with their warning as an error.\n${refused_output}")
endif()

compile_old_names(kept kept_output ${error_options} -DLUIL_KEEP_OLD_NAMES)
if(NOT kept)
    message(FATAL_ERROR "LUIL_KEEP_OLD_NAMES does not switch the warning off.\n${kept_output}")
endif()

# 시험은 옛 이름(`luil::win32`의 별칭)이 그대로 빌드되는 것도 본다. 지울 판 표시를 여기서는 끈다 (luil/win32/app_host.h).
#  - 표시가 켜진 모습은 window_new_names_tests.cpp와 설치본 소비자(package_consumer)가 본다.
add_compile_definitions(LUIL_KEEP_OLD_NAMES)

include(Catch)

# 플랫폼을 모르는 층(luil_core)의 test다.
# core만 링크하므로 Win32 없이도 세울 수 있어야 하고, 다른 플랫폼에서도 이 실행
# 파일을 그대로 돌린다 (docs/android-design.md). Win32 계층의 비공개 header나
# 실행 파일 resource가 필요한 test는 아래 luil_tests에 둔다.
add_executable(luil_core_tests
    accent_list_tests.cpp
    text_layout_tests.cpp
    readonly_ime_tests.cpp
    file_dialog_gate_tests.cpp
    combo_suggestion_tests.cpp
    combo_box_element_tests.cpp
    composite_enabled_tests.cpp
    text_document_tests.cpp
    submenu_tests.cpp
    command_tests.cpp
    context_menu_access_tests.cpp
    ui_foundation_tests.cpp
    access_multiple_selection_tests.cpp
    access_name_role_tests.cpp
    action_origin_tests.cpp
    accessibility_tests.cpp
    app_bar_element_tests.cpp
    app_host_tests.cpp
    badge_element_tests.cpp
    button_element_tests.cpp
    calendar_date_tests.cpp
    calendar_element_tests.cpp
    check_element_tests.cpp
    control_sizes_tests.cpp
    hit_size_tests.cpp
    theme_picker_tests.cpp
    caption_glyph_segment_padding_tests.cpp
    code_face_tests.cpp
    small_control_tests.cpp
    toast_layout_tests.cpp
    text_input_trailing_warning_tests.cpp
    progress_segment_tests.cpp
    caption_subtitle_tests.cpp
    window_namespace_tests.cpp
    window_new_names_tests.cpp
    scale_override_tests.cpp
    back_forward_click_tests.cpp
    tooltip_fields_tests.cpp
    table_sort_glyph_tests.cpp
    region_hover_tests.cpp
    keyboard_context_menu_tests.cpp
    keyboard_reorder_tests.cpp
    focus_fallback_tests.cpp
    access_leaf_tests.cpp
    inset_border_tests.cpp
    frame_render_tests.cpp
    fallback_families_tests.cpp
    text_button_elide_tests.cpp
    choice_group_element_tests.cpp
    clipboard_image_tests.cpp
    color_picker_element_tests.cpp
    color_space_tests.cpp
    case_fold_tests.cpp
    command_palette_tests.cpp
    content_layout_tests.cpp
    cursor_idle_tests.cpp
    default_text_tests.cpp
    date_field_element_tests.cpp
    dialog_elements_tests.cpp
    document_saves_tests.cpp
    drag_auto_scroll_tests.cpp
    dropdown_element_tests.cpp
    fence_wait_tests.cpp
    field_popup_tests.cpp
    file_watch_batch_tests.cpp
    focus_request_tests.cpp
    font_scale_tests.cpp
    group_element_tests.cpp
    hover_dwell_tests.cpp
    grouped_list_element_tests.cpp
    image_animation_tests.cpp
    image_element_tests.cpp
    image_encode_tests.cpp
    info_bar_element_tests.cpp
    info_bar_inline_tests.cpp
    ink_canvas_tests.cpp
    ink_stroke_tests.cpp
    inspector_overlay_tests.cpp
    item_model_tests.cpp
    key_propagation_tests.cpp
    keyboard_shortcut_tests.cpp
    label_wrap_tests.cpp
    font_style_tests.cpp
    text_block_tests.cpp
    wrap_policy_tests.cpp
    keyboard_selection_tests.cpp
    list_element_tests.cpp
    menu_element_tests.cpp
    menu_bar_tests.cpp
    message_box_tests.cpp
    messaging_channel_tests.cpp
    messaging_latest_slot_tests.cpp
    modal_host_element_tests.cpp
    multi_item_drag_tests.cpp
    notification_queue_tests.cpp
    number_input_tests.cpp
    composition_overlay_tests.cpp
    overlay_input_tests.cpp
    palette_role_raster_tests.cpp
    page_transition_tests.cpp
    panel_element_tests.cpp
    pointer_drag_start_tests.cpp
    pointer_modifier_tests.cpp
    pointer_sequence_tests.cpp
    popup_dismiss_tests.cpp
    popup_metrics_tests.cpp
    popup_reconcile_tests.cpp
    system_popup_tests.cpp
    docked_placement_tests.cpp
    progress_element_tests.cpp
    raster_draw_tests.cpp
    text_render_policy_tests.cpp
    rating_element_tests.cpp
    renderer_host_tests.cpp
    renderer_policy_tests.cpp
    scroll_area_element_tests.cpp
    scroll_view_element_tests.cpp
    scrollbar_element_tests.cpp
    selection_model_tests.cpp
    severity_paint_tests.cpp
    sheet_host_element_tests.cpp
    sidebar_element_tests.cpp
    single_line_text_tests.cpp
    slider_element_tests.cpp
    split_button_element_tests.cpp
    split_handle_element_tests.cpp
    spring_tests.cpp
    text_area_element_tests.cpp
    text_change_tests.cpp
    text_format_tests.cpp
    rich_text_tests.cpp
    rich_text_html_tests.cpp
    syntax_highlighter_tests.cpp
    text_link_tests.cpp
    stack_element_tests.cpp
    strip_element_tests.cpp
    style_raster_tests.cpp
    screen_position_tests.cpp
    surface_invalidate_tests.cpp
    tab_bar_element_tests.cpp
    tab_bar_style_tests.cpp
    tab_fit_content_tests.cpp
    taskbar_sync_tests.cpp
    tray_sync_tests.cpp
    hotkey_sync_tests.cpp
    table_element_tests.cpp
    teaching_tip_element_tests.cpp
    text_button_element_tests.cpp
    text_edit_menu_tests.cpp
    grapheme_tests.cpp
    line_break_tests.cpp
    text_edit_tests.cpp
    markdown_element_tests.cpp
    tooltip_tests.cpp
    tooltip_passthrough_tests.cpp
    menu_item_detail_tests.cpp
    menu_scroll_tests.cpp
    menu_bar_detail_tests.cpp
    breadcrumb_detail_tests.cpp
    virtual_list_item_role_tests.cpp
    toast_element_tests.cpp
    toast_interaction_tests.cpp
    touch_input_tests.cpp
    transition_tests.cpp
    tree_style_tests.cpp
    ui_element_tests.cpp
    ui_inspect_tests.cpp
    ui_interaction_tests.cpp
    style_presets_tests.cpp
    ui_style_tests.cpp
    ui_theme_tests.cpp
    undo_stack_tests.cpp
    vector_image_tests.cpp
    virtual_list_access_tests.cpp
    virtual_list_benchmark_tests.cpp
    virtual_list_element_tests.cpp
    virtual_list_grid_tests.cpp
    virtual_tree_tests.cpp
    webview_element_tests.cpp
    webview_layout_tests.cpp
    webview_message_gate_tests.cpp
    webview_origin_tests.cpp
    webview_rules_tests.cpp
    wheel_axis_tests.cpp
    window_display_mode_tests.cpp
    window_metrics_tests.cpp
    wrap_element_tests.cpp
    zoom_view_tests.cpp
    # core가 링크로 묶어 부르는 플랫폼 hook의 test용 정의다 (파일에 이유가 있다).
    core_platform_stub.cpp
    raster_probe.cpp
    string_table_tests.cpp)
# IME 연결은 OS 헤더를 쓰지 않아 Windows에서도 지연·선택 회귀를 실행할 수 있다.
# 기기 요청의 값 변환(Java 상수를 옮길 뿐이다)과 실행 중 실패를 앱에 내는 차례도 같다.
# 원자적 파일 교체는 대상을 고르는 규칙(헤더만 있다)을 어디서나 보고, 실제 파일의 권한과 링크는 기기에서만 본다.
target_sources(luil_core_tests PRIVATE
    "${LUIL_SOURCE_DIRECTORY}/android/android_text_input.cpp"
    "${LUIL_SOURCE_DIRECTORY}/android/device_request.cpp"
    "${LUIL_SOURCE_DIRECTORY}/android/runtime_failure_queue.cpp"
    android_atomic_file_tests.cpp
    android_runtime_failure_tests.cpp
    android_secret_name_tests.cpp
    android_text_input_tests.cpp
    device_request_tests.cpp)
# macOS·iOS host의 순수 층도 AppKit·UIKit 헤더를 쓰지 않아 Windows에서도 회귀를 실행할 수 있다.
#  - macOS 키 변환, OS 알림의 규칙, Dock 타일·메뉴의 계산, 상태 항목 누름 풀이(macos_tray_tests는 헤더만 쓴다), 창·popup의 값 규칙,
#    창을 맞추는 도중에 다시 불린 일을 미루는 문(macos_reentry_gate_tests는 헤더만 쓴다)이다.
#  - 실행 중 실패를 앱에 알리는 차례(macos_runtime_failures_tests는 헤더만 쓴다)도 두 host가 함께 쓰는 값 규칙이다.
#  - 둘째 인스턴스가 보내는 글의 운반 형식, 동영상 재생기의 상태 짝과 시각 변환도 OS 호출이 없는 순수 변환이다.
#  - VoiceOver 다리의 역할 표·값·실행 번역·좌표·UTF-16 offset·알림 대조도 같다.
#  - 화면 남기기와 녹화는 core의 그리기를 파일로 옮길 뿐이라 AppKit이 없다.
#  - iOS 하드웨어 키보드의 HID 자리 변환은 키 이름을 macOS 변환에 그대로 넘긴다.
#  - iOS host가 앱의 delegate를 부를 때의 예외 방벽(ios_app_call_guard_tests는 헤더만 쓴다)이다.
#  - 글을 묻다 던지는 칸을 다루는 규칙(macos_focused_text_tests는 헤더만 쓴다)은 macOS와 iOS host가 함께 쓴다.
# Android 기기 test에는 넣지 않는다. NDK로 컴파일해 본 적이 없고 기기에서 돌릴 까닭도 없다.
if(NOT LUIL_PLATFORM STREQUAL "android")
    target_sources(luil_core_tests
        PRIVATE
            "${LUIL_SOURCE_DIRECTORY}/macos/accessibility_mapping.cpp"
            "${LUIL_SOURCE_DIRECTORY}/macos/dock_plan.cpp"
            "${LUIL_SOURCE_DIRECTORY}/macos/ime_document.cpp"
            "${LUIL_SOURCE_DIRECTORY}/macos/instance_message.cpp"
            "${LUIL_SOURCE_DIRECTORY}/macos/macos_input.cpp"
            "${LUIL_SOURCE_DIRECTORY}/macos/media_rules.cpp"
            "${LUIL_SOURCE_DIRECTORY}/macos/menu_rules.cpp"
            "${LUIL_SOURCE_DIRECTORY}/macos/notification_rules.cpp"
            "${LUIL_SOURCE_DIRECTORY}/macos/surface_capture.cpp"
            "${LUIL_SOURCE_DIRECTORY}/macos/webview_post.cpp"
            "${LUIL_SOURCE_DIRECTORY}/macos/window_rules.cpp"
            "${LUIL_SOURCE_DIRECTORY}/ios/ios_input.cpp"
            dock_plan_tests.cpp
            ios_app_call_guard_tests.cpp
            ios_input_tests.cpp
            macos_accessibility_tests.cpp
            macos_drag_format_rules_tests.cpp
            macos_file_dialog_filters_tests.cpp
            macos_focused_text_tests.cpp
            macos_ime_document_tests.cpp
            macos_input_tests.cpp
            macos_instance_message_tests.cpp
            macos_media_rules_tests.cpp
            macos_menu_rules_tests.cpp
            macos_notification_tests.cpp
            macos_paste_text_tests.cpp
            macos_reentry_gate_tests.cpp
            macos_runtime_failures_tests.cpp
            macos_surface_capture_tests.cpp
            macos_tray_tests.cpp
            macos_webview_post_tests.cpp
            macos_window_rules_tests.cpp)
    # 표준 fopen을 쓴다. MSVC의 권고(C4996)는 이 파일이 도는 플랫폼에 없는 함수를 가리킨다.
    set_source_files_properties("${LUIL_SOURCE_DIRECTORY}/macos/surface_capture.cpp" PROPERTIES COMPILE_DEFINITIONS _CRT_SECURE_NO_WARNINGS)
endif()
# WebSocket 닫기 경쟁을 전송 대역으로 고정 순서에서 재현하고, upgrade 헤더·subprotocol 규칙과 협상 결과의 판정을 본다.
target_sources(luil_core_tests PRIVATE
    "${LUIL_SOURCE_DIRECTORY}/net/http_message.cpp"
    "${LUIL_SOURCE_DIRECTORY}/net/http_request_rules.cpp"
    "${LUIL_SOURCE_DIRECTORY}/net/websocket_client.cpp"
    websocket_client_tests.cpp)
# macOS·iOS WebSocket 전송의 keepalive 판단이다. 헤더만 있어 어느 플랫폼에서나 돈다.
target_sources(luil_core_tests PRIVATE
    macos_websocket_keepalive_tests.cpp)
# 전송을 직접 모는 HTTP 백엔드(Android·macOS·iOS)의 순수 규칙이다. 헤더만 있어 어느 플랫폼에서나 돈다.
target_sources(luil_core_tests PRIVATE
    http_engine_rules_tests.cpp)
# SMB client의 순수 규칙, 연결 장부, DNS 메시지(서버 찾기), "지원 안 함" client, 끊긴 소켓의 SIGPIPE 막기다. libsmb2 없이 어느 플랫폼에서나 돈다.
target_sources(luil_core_tests PRIVATE
    "${LUIL_SOURCE_DIRECTORY}/net/dns_message.cpp"
    "${LUIL_SOURCE_DIRECTORY}/net/smb_client_unsupported.cpp"
    "${LUIL_SOURCE_DIRECTORY}/net/smb_name_lookup.cpp"
    "${LUIL_SOURCE_DIRECTORY}/net/smb_pool.cpp"
    "${LUIL_SOURCE_DIRECTORY}/net/smb_rules.cpp"
    "${LUIL_SOURCE_DIRECTORY}/net/socket_no_sigpipe.cpp"
    dns_message_tests.cpp
    smb_name_lookup_tests.cpp
    smb_pool_tests.cpp
    smb_rules_tests.cpp
    socket_no_sigpipe_tests.cpp)
# 모바일 demo의 적응형 시트, 비동기 SMB 목록 상태, 확대 보기 페이지의 회전 표시, 잉크 페이지와 검사기 페이지의 상태 줄, 파일 감시 묶음의 표시,
# 서버·감시자 없이 검증한다. 첫 화면의 페이지 목록 칸이 내는 접근 이름과 실행도 같은 목록에 오른다.
# 기본 페이지는 앱 빌드가 만드는 견본 바이트 기호 여섯을 부르므로 빈 바이트 대역을 함께 넣는다 (mobile_demo_assets_stub.cpp).
target_sources(luil_core_tests PRIVATE
    "${PROJECT_SOURCE_DIR}/examples/mobile_demo/basics_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/mobile_demo/common.cpp"
    "${PROJECT_SOURCE_DIR}/examples/mobile_demo/device_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/mobile_demo/files_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/mobile_demo/groups_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/mobile_demo/ink_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/mobile_demo/inspector_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/mobile_demo/lists_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/mobile_demo/page_list.cpp"
    "${PROJECT_SOURCE_DIR}/examples/mobile_demo/popups_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/mobile_demo/sheets_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/mobile_demo/smb_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/mobile_demo/tabs_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/mobile_demo/theme_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/mobile_demo/toasts_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/mobile_demo/zoom_page.cpp"
    mobile_demo_assets_stub.cpp
    mobile_demo_page_list_tests.cpp
    mobile_demo_page_tests.cpp)
# Android는 비밀 저장소의 JNI 흐름을 test하느라 원본을 묶는다 (아래 android_jni_order_tests.cpp의 자리). JavaVM이 없으면 대역처럼 "지원 안 함"이다.
if(NOT LUIL_PLATFORM STREQUAL "android")
    target_sources(luil_core_tests PRIVATE secret_store_stub.cpp)
endif()
# 데스크톱 demo의 변경 작업대도 창 없이 조립·지연 로딩·양식 배치를 검증한다 (커스텀 element 없는 조립).
# 확대 보기 페이지는 도면 요소가 luil과 Skia 헤더만 써서 같은 목록에 오른다. 줌 단추 글을 바꾸는 단추를 검증한다.
target_sources(luil_core_tests PRIVATE
    "${PROJECT_SOURCE_DIR}/examples/demo/common.cpp"
    "${PROJECT_SOURCE_DIR}/examples/demo/workbench_page.cpp"
    workbench_page_tests.cpp
    "${PROJECT_SOURCE_DIR}/examples/demo/gallery_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/demo/groups_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/demo/images_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/demo/ink_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/demo/inspector_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/demo/lists_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/demo/palette.cpp"
    "${PROJECT_SOURCE_DIR}/examples/demo/theme_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/demo/tabs_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/demo/popups_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/demo/rich_text_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/demo/shell_menu.cpp"
    "${PROJECT_SOURCE_DIR}/examples/demo/toasts_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/demo/zoom_page.cpp"
    demo_gallery_tests.cpp)

# MSBuild는 동명 소스의 객체 경로가 달라도 모듈 스캔 결과를 같은 파일에 쓴다.
# 두 demo의 소스 목록에서 디렉터리 이름을 가져와 새 페이지도 서로 덮어쓰지 않게 한다.
if(CMAKE_GENERATOR MATCHES "^Visual Studio")
    get_target_property(core_test_sources luil_core_tests SOURCES)
    foreach(source IN LISTS core_test_sources)
        if(source MATCHES "/examples/(demo|mobile_demo)/([^/]+[.]cpp)$")
            set_property(SOURCE "${source}" APPEND PROPERTY VS_SETTINGS
                "ModuleDependenciesFile=$(IntDir)${CMAKE_MATCH_1}.${CMAKE_MATCH_2}.module.json")
        endif()
    endforeach()
endif()

target_include_directories(luil_core_tests
    PRIVATE
        "${LUIL_SOURCE_DIRECTORY}"
        "${PROJECT_SOURCE_DIR}/examples"
        "${LUIL_TEST_DIRECTORY}"
        "${LUIL_GENERATED_PRIVATE_INCLUDE_DIRECTORY}")
target_link_libraries(luil_core_tests
    PRIVATE
        luil::luil_core
        luil_options
        "$<BUILD_INTERFACE:luil_nlohmann_json>"
        Catch2::Catch2WithMain)
set(luil_tests_embedded_directory "${CMAKE_CURRENT_BINARY_DIR}/embedded")

# SVG·Lottie 진입점은 켠 구성에서 실제 모듈로 읽어 그리고, 끈 구성에서 "지원 안 함"으로 답한다.
target_compile_definitions(luil_core_tests PRIVATE
    "LUIL_TESTS_AVIF=$<BOOL:${LUIL_ENABLE_AVIF}>"
    "LUIL_TESTS_SVG=$<BOOL:${LUIL_ENABLE_SVG}>"
    "LUIL_TESTS_LOTTIE=$<BOOL:${LUIL_ENABLE_LOTTIE}>")
# 저장소의 프리셋으로 짓는 구성인가. 프리셋 폴더를 비우거나 바꾼 구성에서는 저장소 프리셋을 전제하는 단언을 뺀다.
set(luil_tests_repository_presets 0)
if(NOT LUIL_STYLE_PRESETS STREQUAL "")
    get_filename_component(luil_tests_preset_directory "${LUIL_STYLE_PRESETS}" REALPATH BASE_DIR "${PROJECT_SOURCE_DIR}")
    get_filename_component(luil_tests_repository_preset_directory "${PROJECT_SOURCE_DIR}/assets/styles" REALPATH)
    if(luil_tests_preset_directory STREQUAL luil_tests_repository_preset_directory)
        set(luil_tests_repository_presets 1)
    endif()
endif()
target_compile_definitions(luil_core_tests PRIVATE "LUIL_TESTS_REPOSITORY_PRESETS=${luil_tests_repository_presets}")
# 문자열 표 test의 시험 표다. 앱이 쓰는 공개 함수를 저장소 안에서 먼저 쓴다.
luil_add_string_table(luil_core_tests NAME test_strings DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/strings" BASE en)

# ICU가 없는 환경은 별도 프로세스에서 재현한다. Skia와 luil의 초기화 캐시를 공유하지 않는다.
if(LUIL_ENABLE_TEXT_SHAPING)
    add_executable(luil_text_shaping_tests text_shaping_tests.cpp)
    target_include_directories(luil_text_shaping_tests PRIVATE "${LUIL_SOURCE_DIRECTORY}")
    target_link_libraries(luil_text_shaping_tests PRIVATE luil::luil_core luil_options Catch2::Catch2WithMain)
    target_compile_definitions(luil_text_shaping_tests PRIVATE
        "LUIL_TESTS_TEXT_SHAPING_FALLBACK=$<BOOL:${LUIL_ENABLE_TEXT_SHAPING_FALLBACK}>")
    luil_set_ide_folder("Tests" luil_text_shaping_tests)
endif()

if(LUIL_PLATFORM STREQUAL "android")
    # 기기에서 돌린다. CTest와 Catch2의 발견이 실행 파일을 부를 때마다 adb로 올리고
    # 기기의 셸에서 실행한다 (cmake/android/adb_run.cmake).
    #  - 발견을 test 시점으로 미룬다. 빌드할 때 기기가 꽂혀 있지 않아도 된다.
    #  - 기기는 adb가 고른다. 여럿이면 ANDROID_SERIAL로 정한다.
    # Android SDK(Android Studio가 까는 자리)의 adb를 PATH보다 먼저 본다. 기기와 붙는
    # adb 서버는 하나라, 버전이 다른 adb가 둘이면 서로의 서버를 끊고 다시 띄운다.
    find_program(LUIL_ADB_EXECUTABLE
        NAMES adb
        HINTS
            "$ENV{ANDROID_HOME}/platform-tools"
            "$ENV{ANDROID_SDK_ROOT}/platform-tools"
            "$ENV{LOCALAPPDATA}/Android/Sdk/platform-tools"
        REQUIRED)
    # 기기에서 SKIP으로 끝난 test를 건너뜀으로 센다. 실행기(cmake -P)는 Catch2의 종료 코드 4를 전하지 못하고
    # 이 글을 남긴다 (adb_run.cmake). 글에 정규식 기호를 넣지 않는다.
    set(luil_device_skip_pattern "skipped its test on the device")
    set_target_properties(luil_core_tests PROPERTIES
        CROSSCOMPILING_EMULATOR
            "${CMAKE_COMMAND};-DADB=${LUIL_ADB_EXECUTABLE};-DDEVICE_DIRECTORY=/data/local/tmp/luil;-P;${LUIL_CMAKE_DIRECTORY}/android/adb_run.cmake")
    # Android 입력 변환과 IME 연결은 GameActivity를 모르는 순수 층이라 core test에 함께 넣어 기기에서 돌린다.
    target_sources(luil_core_tests
        PRIVATE
            "${LUIL_SOURCE_DIRECTORY}/android/android_input.cpp"
            android_input_tests.cpp)
    # 파일 감시도 JNI 없이 inotify만 부르므로 같은 길로 기기 셸에서 실제 폴더를 본다.
    target_sources(luil_core_tests
        PRIVATE
            "${LUIL_SOURCE_DIRECTORY}/android/file_watcher_android.cpp"
            file_watcher_tests.cpp)
    # 설정 읽기의 JNI 흐름은 가짜 JNIEnv로 잠근다. 틀과 예외 거둠을 실패 지점마다 친다 (android_settings_tests.cpp).
    target_sources(luil_core_tests
        PRIVATE
            "${LUIL_SOURCE_DIRECTORY}/android/android_settings.cpp"
            android_settings_tests.cpp)
    # 알림 작은 아이콘 고르기도 같은 가짜 JNIEnv 길로 잠근다. 앱 아이콘이 없는 앱의 framework 갈음까지 친다.
    target_sources(luil_core_tests
        PRIVATE
            "${LUIL_SOURCE_DIRECTORY}/android/notification_icon.cpp"
            "${LUIL_SOURCE_DIRECTORY}/android/notification_intent.cpp"
            android_notification_icon_tests.cpp)
    # 시스템 색·대비·막대·햅틱·권한, 앱 context 잡기, 클립보드, 주소 열기, 비밀 저장소, HTTP client의 JNI 흐름도 가짜 JNIEnv로 잠근다. 틀을 여는 첫 호출부터 지점마다 실패를 친다
    # (android_jni_order_tests.cpp). 자리 전체의 검사 순서는 호스트의 luil_jni_order가 본다. HTTP의 진짜 전송은 아래 luil_net_tests가 JVM 안에서 잰다.
    target_compile_definitions(luil_core_tests PRIVATE LUIL_TESTS_ANDROID_WEBSOCKET=1)
    target_sources(luil_core_tests
        PRIVATE
            "${LUIL_SOURCE_DIRECTORY}/android/android_clipboard.cpp"
            "${LUIL_SOURCE_DIRECTORY}/android/android_system_theme.cpp"
            "${LUIL_SOURCE_DIRECTORY}/android/android_window_control.cpp"
            "${LUIL_SOURCE_DIRECTORY}/android/java_vm.cpp"
            "${LUIL_SOURCE_DIRECTORY}/android/platform_services_android.cpp"
            "${LUIL_SOURCE_DIRECTORY}/android/secret_store_android.cpp"
            "${LUIL_SOURCE_DIRECTORY}/luil/url_scheme.cpp"
            "${LUIL_SOURCE_DIRECTORY}/net/android/android_http_client.cpp"
            "${LUIL_SOURCE_DIRECTORY}/net/android/android_text_transcode.cpp"
            "${LUIL_SOURCE_DIRECTORY}/net/android/websocket_transport.cpp"
            "${LUIL_SOURCE_DIRECTORY}/net/http_body.cpp"
            "${LUIL_SOURCE_DIRECTORY}/net/http_media_type.cpp"
            "${LUIL_SOURCE_DIRECTORY}/net/http_message.cpp"
            "${LUIL_SOURCE_DIRECTORY}/net/http_request_rules.cpp"
            android_jni_order_tests.cpp)
    # 주 첫 요일의 JNI 흐름도 같은 가짜 JNIEnv 길로 잠근다 (android_locale_tests.cpp).
    target_sources(luil_core_tests
        PRIVATE
            "${LUIL_SOURCE_DIRECTORY}/android/android_locale.cpp"
            android_locale_tests.cpp)
    # 창 조절의 원본이 로그를 쓴다 (`__android_log_print`).
    target_link_libraries(luil_core_tests PRIVATE log)
    catch_discover_tests(luil_core_tests DISCOVERY_MODE PRE_TEST PROPERTIES TIMEOUT 120 SKIP_REGULAR_EXPRESSION "${luil_device_skip_pattern}")
    if(LUIL_ENABLE_TEXT_SHAPING)
        set_target_properties(luil_text_shaping_tests PROPERTIES
            CROSSCOMPILING_EMULATOR
                "${CMAKE_COMMAND};-DADB=${LUIL_ADB_EXECUTABLE};-DDEVICE_DIRECTORY=/data/local/tmp/luil;-P;${LUIL_CMAKE_DIRECTORY}/android/adb_run.cmake")
        catch_discover_tests(luil_text_shaping_tests DISCOVERY_MODE PRE_TEST PROPERTIES TIMEOUT 120 SKIP_REGULAR_EXPRESSION "${luil_device_skip_pattern}")
    endif()

    # HTTP client는 JNI로 java.net을 부르므로 JVM 안에서만 돈다. 셸에서 띄운 실행 파일에는 JVM이
    # 없어, test를 공유 라이브러리로 세우고 app_process가 띄운 JVM이 읽게 한다
    # (cmake/android/adb_run.cmake의 JVM_DEX). 라이브러리(luil)는 GameActivity 진입점을 붙잡으므로
    # 링크하지 않고 HTTP 소스를 직접 넣는다.
    #  - 본문의 그림 해독이 core의 그림 요소를 거쳐 글꼴 registry까지 끌어온다. 플랫폼 hook은 core test와
    #    같은 대역으로 채운다 (core_platform_stub.cpp).
    add_library(luil_net_tests SHARED
        "${LUIL_SOURCE_DIRECTORY}/android/java_vm.cpp"
        core_platform_stub.cpp
        "${LUIL_SOURCE_DIRECTORY}/net/android/android_http_client.cpp"
        "${LUIL_SOURCE_DIRECTORY}/net/android/android_text_transcode.cpp"
        "${LUIL_SOURCE_DIRECTORY}/net/http_body.cpp"
        "${LUIL_SOURCE_DIRECTORY}/net/http_media_type.cpp"
        "${LUIL_SOURCE_DIRECTORY}/net/http_message.cpp"
        "${LUIL_SOURCE_DIRECTORY}/net/http_request_rules.cpp"
        android_jvm_test_main.cpp
        android_charset_tests.cpp
        http_body_tests.cpp
        http_client_tests.cpp
        http_media_type_tests.cpp
        loopback_http_server.cpp
        loopback_http_server_tests.cpp
        loopback_socket_posix.cpp)
    # 쓴다 (플랫폼 도구는 주소 열기에 쓰는 UTF-8 변환을 함께 끌어온다). 미리 서명한 봉투만 쓴다. Android는 받지 않는다.
    # 적용(스토어 열기)은 상태 기계가 부르므로 링크하지만, GameActivity가 없는 이 JVM에서는 열리지 않아 돌리지 않는다.
    target_sources(luil_net_tests PRIVATE
        "${LUIL_SOURCE_DIRECTORY}/android/android_locale.cpp"
        "${LUIL_SOURCE_DIRECTORY}/android/android_text_input.cpp"
        "${LUIL_SOURCE_DIRECTORY}/android/platform_services_android.cpp"
        "${LUIL_SOURCE_DIRECTORY}/luil/url_scheme.cpp"
        )
    target_include_directories(luil_net_tests
        PRIVATE
            "${LUIL_SOURCE_DIRECTORY}"
            "${LUIL_TEST_DIRECTORY}")
    target_link_libraries(luil_net_tests
        PRIVATE
            luil::luil_core
            luil_nlohmann_json
            luil_options
            Catch2::Catch2
            log)

    # JVM 쪽 진입점을 dex로 짓는다. javac는 Android Studio의 JBR, d8은 SDK build-tools의 것이다.
    # 시스템의 JAVA_HOME은 바꾸지 않는다 (docs/concepts/build-system.md).
    get_filename_component(luil_android_sdk "${LUIL_ADB_EXECUTABLE}" DIRECTORY)
    get_filename_component(luil_android_sdk "${luil_android_sdk}" DIRECTORY)
    find_program(LUIL_JAVAC_EXECUTABLE
        NAMES javac
        HINTS
            "$ENV{JAVA_HOME}/bin"
            "$ENV{ProgramFiles}/Android/Android Studio/jbr/bin"
        REQUIRED)
    get_filename_component(luil_java_bin "${LUIL_JAVAC_EXECUTABLE}" DIRECTORY)
    find_program(LUIL_JAVA_EXECUTABLE NAMES java HINTS "${luil_java_bin}" REQUIRED NO_DEFAULT_PATH)
    file(GLOB luil_d8_jars "${luil_android_sdk}/build-tools/*/lib/d8.jar")
    file(GLOB luil_android_jars "${luil_android_sdk}/platforms/android-*/android.jar")
    if(NOT luil_d8_jars OR NOT luil_android_jars)
        message(FATAL_ERROR "The Android SDK at ${luil_android_sdk} needs build-tools (d8) and a platform (android.jar).")
    endif()
    list(SORT luil_d8_jars COMPARE NATURAL ORDER DESCENDING)
    list(SORT luil_android_jars COMPARE NATURAL ORDER DESCENDING)
    list(GET luil_d8_jars 0 luil_d8_jar)
    list(GET luil_android_jars 0 luil_android_jar)

    set(luil_jvm_runner_directory "${CMAKE_CURRENT_BINARY_DIR}/jvm_test_main")
    set(luil_jvm_runner_dex "${luil_jvm_runner_directory}/classes.dex")
    add_custom_command(
        OUTPUT "${luil_jvm_runner_dex}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${luil_jvm_runner_directory}/classes"
        COMMAND "${LUIL_JAVAC_EXECUTABLE}" -encoding UTF-8 --release 8 -nowarn
            -d "${luil_jvm_runner_directory}/classes" "${CMAKE_CURRENT_SOURCE_DIR}/android/JvmTestMain.java"
        COMMAND "${LUIL_JAVA_EXECUTABLE}" -cp "${luil_d8_jar}" com.android.tools.r8.D8
            --min-api 26 --lib "${luil_android_jar}" --output "${luil_jvm_runner_directory}"
            "${luil_jvm_runner_directory}/classes/luil/testing/JvmTestMain.class"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/android/JvmTestMain.java"
        COMMENT "Building the JVM test entry point"
        VERBATIM)
    add_custom_target(luil_jvm_test_main DEPENDS "${luil_jvm_runner_dex}")
    add_dependencies(luil_net_tests luil_jvm_test_main)
    set_target_properties(luil_net_tests PROPERTIES
        CROSSCOMPILING_EMULATOR
            "${CMAKE_COMMAND};-DADB=${LUIL_ADB_EXECUTABLE};-DDEVICE_DIRECTORY=/data/local/tmp/luil;-DJVM_DEX=${luil_jvm_runner_dex};-P;${LUIL_CMAKE_DIRECTORY}/android/adb_run.cmake")
    # UBSan 구성에서는 공유 라이브러리를 여는 test를 짓기만 하고 등록하지 않는다 (아래의 luil_smb_tests도 같다). 공유 라이브러리는
    # 기기에 런타임 `.so`가 따로 있어야 열리는데 실행기는 그것을 올리지 않는다. 등록하면 ctest가 test 목록을 읽다가 실패해 core
    # test까지 돌지 못한다.
    if(LUIL_ENABLE_UBSAN)
        message(STATUS "luil_net_tests is built but not registered with CTest: with LUIL_ENABLE_UBSAN its shared library needs a sanitizer runtime that is not on the device.")
    else()
        catch_discover_tests(luil_net_tests DISCOVERY_MODE PRE_TEST PROPERTIES TIMEOUT 120 SKIP_REGULAR_EXPRESSION "${luil_device_skip_pattern}")
    endif()
    luil_set_ide_folder("Tests" luil_core_tests luil_net_tests luil_jvm_test_main)

    # SMB client는 LUIL_ENABLE_SMB를 켠 구성에서 기기의 셸로 돈다 (JVM이 필요 없다). libsmb2.so와 시험 서버를
    # 실행 파일 옆에 두고 함께 올린다 (adb_run.cmake의 LIBRARIES). 거절, 닫힌 포트, 답하지 않는 서버의 시간
    # 상한·취소·정지와, 시험 서버(libsmb2의 서버 쪽 위의 메모리 공유)와의 왕복을 본다. 실제 NAS와의 왕복은 사람
    # 손으로 확인한다 (docs/smb-client-design.md).
    if(TARGET luil_smb2)
        # 시험 서버는 따로 된 실행 파일이다. 시험이 fork·exec로 띄우고, 끊긴 연결을 보려고 도중에 죽이기도 한다.
        add_executable(luil_smb_test_server smb_test_server.cpp)
        target_link_libraries(luil_smb_test_server
            PRIVATE
                luil_smb2
                luil_options)
        add_executable(luil_smb_tests
            "${LUIL_SOURCE_DIRECTORY}/net/dns_message.cpp"
            "${LUIL_SOURCE_DIRECTORY}/net/mdns_query.cpp"
            "${LUIL_SOURCE_DIRECTORY}/net/smb_client_libsmb2.cpp"
            "${LUIL_SOURCE_DIRECTORY}/net/smb_name_lookup.cpp"
            "${LUIL_SOURCE_DIRECTORY}/net/smb_pool.cpp"
            "${LUIL_SOURCE_DIRECTORY}/net/smb_rules.cpp"
            "${LUIL_SOURCE_DIRECTORY}/net/socket_no_sigpipe.cpp"
            "${LUIL_SOURCE_DIRECTORY}/text/utf8_text.cpp"
            mdns_query_tests.cpp
            smb_client_tests.cpp
            socket_no_sigpipe_tests.cpp)
        target_include_directories(luil_smb_tests
            PRIVATE
                "${LUIL_SOURCE_DIRECTORY}"
                "${LUIL_INCLUDE_DIRECTORY}")
        target_link_libraries(luil_smb_tests
            PRIVATE
                luil_smb2
                luil_options
                Catch2::Catch2WithMain)
        add_dependencies(luil_smb_tests luil_smb_test_server)
        add_custom_command(TARGET luil_smb_tests POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:luil_smb2>" "$<TARGET_FILE_DIR:luil_smb_tests>"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:luil_smb_test_server>" "$<TARGET_FILE_DIR:luil_smb_tests>"
            VERBATIM)
        set_target_properties(luil_smb_tests PROPERTIES
            CROSSCOMPILING_EMULATOR
                "${CMAKE_COMMAND};-DADB=${LUIL_ADB_EXECUTABLE};-DDEVICE_DIRECTORY=/data/local/tmp/luil;-DLIBRARIES=libsmb2.so,luil_smb_test_server;-P;${LUIL_CMAKE_DIRECTORY}/android/adb_run.cmake")
        if(LUIL_ENABLE_UBSAN)
            message(STATUS "luil_smb_tests is built but not registered with CTest: with LUIL_ENABLE_UBSAN libsmb2.so needs a sanitizer runtime that is not on the device.")
        else()
            catch_discover_tests(luil_smb_tests DISCOVERY_MODE PRE_TEST PROPERTIES TIMEOUT 120 SKIP_REGULAR_EXPRESSION "${luil_device_skip_pattern}")
        endif()
        luil_set_ide_folder("Tests" luil_smb_tests luil_smb_test_server)
    endif()
    # 나머지 test는 Win32 계층이나 Windows 도구(rc, pwsh, MSVC ASan)를 쓴다.
    return()
endif()

if(LUIL_PLATFORM STREQUAL "ios")
    # iOS는 시뮬레이터에서만 test를 돌린다. 둘이고 따로 켠다.
    #  - SMB client의 libsmb2 갈래: LUIL_ENABLE_SMB를 켠 ios-arm64-simulator 구성.
    #  - core test: LUIL_BUILD_IOS_CORE_TESTS를 켠 시뮬레이터 구성.
    #  - 실행은 `xcrun simctl spawn <기기>`다. 기기는 LUIL_IOS_TEST_SIMULATOR(기본 `booted`, 켜 둔 시뮬레이터 하나)다.
    #    시뮬레이터의 프로세스는 Mac의 파일과 루프백을 그대로 쓴다. SMB 시험 서버도 같은 길(fork·exec)로 뜬다.
    #  - 실행 파일은 앱 번들이 아니다. SMB test는 빌드 폴더의 libsmb2.framework를 rpath로 찾는다.
    #  - 기기 구성(ios-arm64)은 test를 돌리지 않는다.
    if(LUIL_IOS_SIMULATOR)
        set(LUIL_IOS_TEST_SIMULATOR "booted" CACHE STRING "Simulator (name, UDID or booted) that runs the iOS tests through xcrun simctl spawn.")
    endif()
    if(LUIL_BUILD_IOS_CORE_TESTS)
        set_target_properties(luil_core_tests PROPERTIES
            MACOSX_BUNDLE OFF
            CROSSCOMPILING_EMULATOR "xcrun;simctl;spawn;${LUIL_IOS_TEST_SIMULATOR}")
        catch_discover_tests(luil_core_tests DISCOVERY_MODE PRE_TEST PROPERTIES TIMEOUT 120)
    endif()
    if(LUIL_IOS_SIMULATOR AND TARGET luil_smb2)
        add_executable(luil_smb_test_server smb_test_server.cpp)
        target_link_libraries(luil_smb_test_server
            PRIVATE
                luil_smb2
                luil_options)
        # iOS의 찾기와 `.local` 풀기는 시스템 DNS-SD다. 직접 mDNS(mdns_query.cpp)와 그 test는 세우지 않는다.
        add_executable(luil_smb_tests
            "${LUIL_SOURCE_DIRECTORY}/net/dns_message.cpp"
            "${LUIL_SOURCE_DIRECTORY}/net/ios/dns_sd_query.cpp"
            "${LUIL_SOURCE_DIRECTORY}/net/smb_client_libsmb2.cpp"
            "${LUIL_SOURCE_DIRECTORY}/net/smb_name_lookup.cpp"
            "${LUIL_SOURCE_DIRECTORY}/net/smb_pool.cpp"
            "${LUIL_SOURCE_DIRECTORY}/net/smb_rules.cpp"
            "${LUIL_SOURCE_DIRECTORY}/net/socket_no_sigpipe.cpp"
            "${LUIL_SOURCE_DIRECTORY}/text/utf8_text.cpp"
            smb_client_tests.cpp
            socket_no_sigpipe_tests.cpp)
        target_include_directories(luil_smb_tests
            PRIVATE
                "${LUIL_SOURCE_DIRECTORY}"
                "${LUIL_INCLUDE_DIRECTORY}")
        target_link_libraries(luil_smb_tests
            PRIVATE
                luil_smb2
                luil_options
                Catch2::Catch2WithMain)
        add_dependencies(luil_smb_tests luil_smb_test_server)
        # 앱 번들이 아닌 명령 줄 실행 파일이다 (iOS 도구 사슬의 기본은 번들이다). 시험 서버는 test 옆에 놓인다.
        set_target_properties(luil_smb_tests luil_smb_test_server PROPERTIES MACOSX_BUNDLE OFF)
        set_target_properties(luil_smb_tests PROPERTIES
            CROSSCOMPILING_EMULATOR "xcrun;simctl;spawn;${LUIL_IOS_TEST_SIMULATOR}")
        catch_discover_tests(luil_smb_tests DISCOVERY_MODE PRE_TEST PROPERTIES TIMEOUT 120)
        luil_set_ide_folder("Tests" luil_smb_tests luil_smb_test_server)
    endif()
    return()
endif()

if(LUIL_PLATFORM STREQUAL "macos")
    # 빌드한 기계에서 그대로 돈다. 기기도 실행기도 없으므로 발견도 빌드 뒤에 바로 한다.
    #  - core만 링크하는 실행 파일 둘이다. AppKit host 자체는 예제의 smoke test(`--smoke-test`)가 띄워 본다.
    #  - AppKit·UIKit을 모르는 macOS·iOS 순수 층은 위에서 Android 밖의 모든 구성의 core test에 넣었다.
    catch_discover_tests(luil_core_tests PROPERTIES TIMEOUT 120)
    # HTTP client·charset 변환·WebSocket 전송은 NSURLSession·CoreFoundation 위에 서고 실제 되돌이 서버와 주고받는다.
    # Android의 luil_net_tests와 같은 묶음이다. 라이브러리(luil)는 AppKit host를 끌어오므로 링크하지 않고 net 소스를
    # 직접 넣는다.
    #  - WebSocket은 test 안의 작은 서버(websocket_test_server.h)와 주고받는다. 전송 대역으로 닫기 경쟁을 보는 축은
    #    core test에 따로 있다 (websocket_client_tests.cpp).
    #  - 본문의 그림 해독이 core의 그림 요소를 거쳐 글꼴 registry까지 끌어온다. 플랫폼 hook은 core test와 같은 대역으로
    #    채운다 (core_platform_stub.cpp).
    #  - 되돌이 서버는 POSIX 소켓 쪽이다 (Android와 같은 파일).
    add_executable(luil_net_tests
        core_platform_stub.cpp
        "${LUIL_SOURCE_DIRECTORY}/net/http_body.cpp"
        "${LUIL_SOURCE_DIRECTORY}/net/http_media_type.cpp"
        "${LUIL_SOURCE_DIRECTORY}/net/http_message.cpp"
        "${LUIL_SOURCE_DIRECTORY}/net/http_request_rules.cpp"
        "${LUIL_SOURCE_DIRECTORY}/net/macos/macos_http_client.mm"
        "${LUIL_SOURCE_DIRECTORY}/net/macos/macos_text_transcode.cpp"
        "${LUIL_SOURCE_DIRECTORY}/net/macos/websocket_transport.mm"
        "${LUIL_SOURCE_DIRECTORY}/net/websocket_client.cpp"
        http_body_tests.cpp
        http_client_tests.cpp
        http_media_type_tests.cpp
        http_text_transcode_tests.cpp
        loopback_http_server.cpp
        loopback_http_server_tests.cpp
        loopback_socket_posix.cpp
        macos_charset_tests.cpp
        macos_websocket_tests.cpp
        websocket_upgrade_tests.cpp)
    target_include_directories(luil_net_tests
        PRIVATE
            "${LUIL_SOURCE_DIRECTORY}"
            "${LUIL_TEST_DIRECTORY}")
    target_compile_options(luil_net_tests PRIVATE "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")
    target_link_libraries(luil_net_tests
        PRIVATE
            luil::luil_core
            luil_nlohmann_json
            luil_options
            Catch2::Catch2WithMain
            "-framework Foundation"
            "-framework CoreFoundation")
    catch_discover_tests(luil_net_tests PROPERTIES TIMEOUT 120)
    # 플랫폼 서비스를 실제 OS로 본다. Keychain에 쓰고 지우는 비밀 저장소, 임시 폴더를 보는 FSEvents 파일 감시,
    # 잠금과 Unix 소켓의 단일 인스턴스다 (둘째 프로세스는 이 실행 파일을 숨은 test 하나로 다시 띄운다).
    # 동영상 재생기 둘(AVPlayer)은 AVAssetWriter로 그 자리에서 만든 짧은 영상을 연다 (macos_media_tests.mm).
    # Metal 렌더러가 제출하지 못한 frame을 알아채 CPU로 물러서는지 본다 (macos_metal_submit_failure_tests.mm).
    # 메뉴 막대의 상태 항목에 글을 걸고 같은 항목인지와 단추의 칸을 되읽는다 (macos_tray_host_tests.mm).
    # 원자적 파일 교체가 권한·확장 속성·심볼릭 링크를 지키는지 임시 폴더에서 본다 (macos_atomic_file_tests.cpp).
    # 붙여넣기 그림의 크기를 헤더로 보는 규칙은 시스템 클립보드 없이 본다 (macos_clipboard_picture_tests.mm).
    # 클립보드의 파일·글·HTML·그림은 이름 붙인 붙여넣기 판에 쓰고 읽는다. 사용자의 클립보드는 바꾸지 않는다 (macos_clipboard_tests.mm).
    #  - 플랫폼 층(luil)을 링크하므로 core test와 따로 선다 (Windows의 luil_tests 자리다).
    # 창의 그릇이 modal 뒤의 웹뷰를 화면 읽기에서 빼는지는 띄우지 않은 창으로 본다 (macos_content_container_tests.mm).
    # 웹뷰의 새 창 알림은 진짜 WKWebView로 본다. 사용자 폴더에 자료를 남겨 숨긴 시험이다 (macos_webview_host_tests.mm).
    # 창 자리 도우미는 Windows와 같은 test로 macOS의 몸을 본다 (window_position_tests.cpp).
    # 접근성 다리의 요소 객체, Dock 타일과 메뉴, 전역 단축키의 등록도 실제 OS 객체로 본다.
    add_executable(luil_macos_platform_tests
        file_watcher_tests.cpp
        macos_accessibility_bridge_tests.mm
        macos_app_menu_tests.mm
        macos_atomic_file_tests.cpp
        macos_clipboard_picture_tests.mm
        macos_clipboard_tests.mm
        macos_content_container_tests.mm
        macos_dock_host_tests.mm
        macos_drop_data_tests.mm
        macos_hotkey_host_tests.cpp
        macos_media_tests.mm
        macos_metal_submit_failure_tests.mm
        macos_single_instance_tests.cpp
        macos_tray_host_tests.mm
        macos_webview_host_tests.mm
        secret_store_tests.cpp
        window_position_tests.cpp)
    # 생성 헤더는 언어를 되돌리는 guard가 읽는 라이브러리 문자열 표다.
    target_include_directories(luil_macos_platform_tests
        PRIVATE
            "${LUIL_SOURCE_DIRECTORY}"
            "${LUIL_TEST_DIRECTORY}"
            "${LUIL_GENERATED_PRIVATE_INCLUDE_DIRECTORY}")
    target_compile_options(luil_macos_platform_tests PRIVATE "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")
    target_compile_definitions(luil_macos_platform_tests PRIVATE "LUIL_VIDEO_SAMPLES=\"${PROJECT_SOURCE_DIR}/examples/video/assets\"")
    target_link_libraries(luil_macos_platform_tests
        PRIVATE
            luil::luil
            luil_options
            Catch2::Catch2WithMain)
    catch_discover_tests(luil_macos_platform_tests PROPERTIES TIMEOUT 120)
    # iOS의 파일 감시(kqueue)를 같은 test로 본다. kqueue는 BSD 그대로라 Mac에서 돈다.
    #  - 감시자 소스를 직접 넣고 core만 링크한다. 플랫폼 층(luil)은 FSEvents 감시자를 담고 있어 함께 링크할 수 없다.
    #  - `replace_file_atomically`는 플랫폼 층의 것이라 그 test는 뺀다.
    add_executable(luil_kqueue_watcher_tests
        core_platform_stub.cpp
        "${LUIL_SOURCE_DIRECTORY}/ios/file_watcher_ios.cpp"
        file_watcher_tests.cpp)
    target_include_directories(luil_kqueue_watcher_tests
        PRIVATE
            "${LUIL_SOURCE_DIRECTORY}")
    target_compile_definitions(luil_kqueue_watcher_tests PRIVATE LUIL_KQUEUE_WATCHER_TEST)
    target_link_libraries(luil_kqueue_watcher_tests
        PRIVATE
            luil::luil_core
            luil_options
            Catch2::Catch2WithMain
            "-framework CoreFoundation")
    # test 이름이 luil_macos_platform_tests와 같아 앞에 표지를 붙인다.
    catch_discover_tests(luil_kqueue_watcher_tests TEST_PREFIX "kqueue." PROPERTIES TIMEOUT 120)
    # AppKit host가 창을 보이지 않은 채 첫 frame을 그리고 끝나는지 본다 (예제를 켠 구성에서만).
    if(TARGET luil_hello)
        add_test(NAME luil_macos_hello_smoke COMMAND "$<TARGET_FILE:luil_hello>" --smoke-test)
        set_tests_properties(luil_macos_hello_smoke PROPERTIES LABELS smoke TIMEOUT 60)
    endif()
    if(TARGET luil_demo)
        add_test(NAME luil_macos_demo_smoke COMMAND "$<TARGET_FILE:luil_demo>" --smoke-test)
        # 렌더러 갈래마다 한 frame이다. 기본은 Metal, `cpu`는 CPU, `gpu`는 Metal을 요구하고, 만들기 실패를 넣으면
        # `automatic`은 CPU로 물러서고 `gpu`는 시작하지 않는다 (Windows의 Direct3D smoke와 같은 짝이다).
        add_test(NAME luil_macos_demo_smoke_cpu COMMAND "$<TARGET_FILE:luil_demo>" --smoke-test --renderer=cpu)
        add_test(NAME luil_macos_demo_smoke_gpu COMMAND "$<TARGET_FILE:luil_demo>" --smoke-test --renderer=gpu)
        add_test(NAME luil_macos_demo_smoke_gpu_fallback COMMAND "$<TARGET_FILE:luil_demo>" --smoke-test --simulate-direct3d-failure)
        add_test(NAME luil_macos_demo_smoke_gpu_required COMMAND "$<TARGET_FILE:luil_demo>" --smoke-test --renderer=gpu --simulate-direct3d-failure)
        set_tests_properties(luil_macos_demo_smoke luil_macos_demo_smoke_cpu luil_macos_demo_smoke_gpu luil_macos_demo_smoke_gpu_fallback luil_macos_demo_smoke_gpu_required
            PROPERTIES LABELS smoke TIMEOUT 60)
        set_tests_properties(luil_macos_demo_smoke_gpu_fallback PROPERTIES PASS_REGULAR_EXPRESSION "renderer cpu \\(fallback\\)")
        set_tests_properties(luil_macos_demo_smoke_gpu PROPERTIES PASS_REGULAR_EXPRESSION "renderer metal")
        # PASS_REGULAR_EXPRESSION이 서면 CTest는 종료 코드를 보지 않는다. renderer 줄은 첫 frame을 그리기 전에 찍히므로, 같은 인자를
        # 종료 코드로만 보는 짝을 둬 첫 frame 그리기 실패(`run()`이 1을 돌려준다)도 잡는다. `cpu`는 거꾸로 종료 코드만 보므로
        # `--renderer=cpu`를 무시하고 Metal로 그려도 통과한다. 그 짝은 renderer 줄을 본다.
        add_test(NAME luil_macos_demo_smoke_gpu_exit COMMAND "$<TARGET_FILE:luil_demo>" --smoke-test --renderer=gpu)
        add_test(NAME luil_macos_demo_smoke_gpu_fallback_exit COMMAND "$<TARGET_FILE:luil_demo>" --smoke-test --simulate-direct3d-failure)
        add_test(NAME luil_macos_demo_smoke_cpu_renderer COMMAND "$<TARGET_FILE:luil_demo>" --smoke-test --renderer=cpu)
        set_tests_properties(luil_macos_demo_smoke_gpu_exit luil_macos_demo_smoke_gpu_fallback_exit luil_macos_demo_smoke_cpu_renderer
            PROPERTIES LABELS smoke TIMEOUT 60)
        set_tests_properties(luil_macos_demo_smoke_cpu_renderer PROPERTIES PASS_REGULAR_EXPRESSION "renderer cpu")
        # gpu 필수 모드는 Metal 실패를 넣으면 CPU로 물러서지 않고 시작을 거절한다. WILL_FAIL은 시작 중 크래시나 다른 까닭의 실패도
        # 통과로 바꾸므로 쓰지 않는다. 넣은 실패의 진단 줄이 나와야 하고, 렌더러를 세웠다는 줄(물러섬 포함)은 나오면 안 된다.
        set_tests_properties(luil_macos_demo_smoke_gpu_required PROPERTIES
            PASS_REGULAR_EXPRESSION "injected a Metal creation failure"
            FAIL_REGULAR_EXPRESSION "luil: renderer ")
    endif()
    # 도구 창 예제(테두리 없는 작은 주 창)다. smoke는 창 없이 첫 frame을 그린다.
    #  - `window` 표지가 붙은 test는 창을 실제로 띄우고 입력 대본(LUIL_MACOS_INPUT_SCRIPT)을 돌린다. 대본이 앱 자신의 이벤트 큐에
    #    사건을 넣고, run_window_script.cmake가 앱의 `luil tool:`·`luil script:` 줄을 차례대로 본다. 화면 기록·손쉬운 사용 권한은
    #    필요 없다. 창이 잠깐 앞에 서고, popup test는 Finder에 활성을 넘긴다 — 로그인한 화면이 있는 기계에서 돈다.
    if(TARGET luil_tool_window)
        add_test(NAME luil_macos_tool_window_smoke COMMAND "$<TARGET_FILE:luil_tool_window>" --smoke-test)
        set_tests_properties(luil_macos_tool_window_smoke PROPERTIES LABELS smoke TIMEOUT 60)
        # 목록은 `%%`로 이어 건넨다 (명령 줄의 `;`는 인자를 가른다). 실행기가 다시 목록으로 푼다.
        # SKIP의 정규식이 출력에 나오면 실패가 아니라 건너뜀이다 (그 세션에서는 검증할 수 없는 경우).
        function(luil_add_window_script_test name script)
            # 입력 대본을 넣지 않은 구성에는 창 test가 없다. 대본이 돌지 않아 앱이 끝나지 않는다 (preset `macos-arm64-core`가 켠다).
            if(NOT LUIL_ENABLE_APPLE_DEVELOPMENT_HOOKS)
                return()
            endif()
            cmake_parse_arguments(PARSE_ARGV 2 test "" "SKIP" "ARGUMENTS;EXPECT;ONCE;ABSENT")
            list(JOIN test_ARGUMENTS "%%" arguments)
            list(JOIN test_EXPECT "%%" expect)
            list(JOIN test_ONCE "%%" once)
            list(JOIN test_ABSENT "%%" absent)
            add_test(NAME "${name}"
                COMMAND "${CMAKE_COMMAND}" "-DEXECUTABLE=$<TARGET_FILE:luil_tool_window>" "-DSCRIPT=${CMAKE_CURRENT_SOURCE_DIR}/macos/${script}"
                    "-DARGUMENTS=${arguments}" "-DEXPECT=${expect}" "-DONCE=${once}" "-DABSENT=${absent}" -P "${CMAKE_CURRENT_SOURCE_DIR}/macos/run_window_script.cmake")
            set_tests_properties("${name}" PROPERTIES LABELS window TIMEOUT 90 RUN_SERIAL TRUE)
            if(test_SKIP)
                set_tests_properties("${name}" PROPERTIES SKIP_REGULAR_EXPRESSION "${test_SKIP}")
            endif()
        endfunction()
        # 활성과 키 창은 test가 정할 수 없다 (macOS 14부터 앞에 있지 않은 프로세스는 스스로 활성을 가져오지 못한다). popup 판이 키
        # 창이 되지 않는 것(`key=0`)과 비활성 앱이 비활성인 채인 것만 본다.
        # 1. popup은 창 밖의 판으로 서고, 키 창과 앱의 활성을 빼앗지 않는다. Esc·바깥 누름에 닫히고, 비활성 앱에서도 머무름 카드가 선다.
        luil_add_window_script_test(luil_macos_window_popups tool_window_popups.script
            EXPECT
                "placed detail 328 36 220 140"
                "popup detail [0-9 -]+ parent=[0-9 -]+ key=0"
                "popups 1 key_window=[0-9a-z -]+ active=[01]"
                "popups 0 "
                "popup list [0-9 -]+ parent=[0-9 -]+ key=0"
                "popups 0 "
                "dwell 1"
                "popup detail [0-9 -]+ parent=[0-9 -]+ key=0"
                "popups 1 key_window=none active=0"
                "frame [0-9 -]+ key=0 main=0 level=0 all_spaces=0 opaque=0 titled=0 visible=1 active=0")
        # 상태 항목(알림 영역 아이콘)에 붙은 popup이다 (popup-system-anchor-design.md). 판은 부모 창 없이 메뉴 막대 위 층에 서고,
        # 마우스로 열든 마우스 사건 없이 열든 항목 아래에 끝을 맞춰 선다. Esc·주 창 누름·항목 사라짐에 기존 닫힘 계기로 닫힌다.
        # 앱이 주 창을 숨겨도 판은 남아 키보드를 이어 받고, 숨은 주 창·비활성 앱에서도 열리며, 항목이 넓어지면 따라 옮긴다.
        #  - 다른 앱의 누름(전역 감시)은 대본이 앱 자신의 큐에만 사건을 넣을 수 있어 여기서 보지 않는다.
        #  - 키 창 규칙은 앱이 활성일 때만 성립한다. 앞 test가 Finder에 활성을 넘긴 뒤라 이 앱이 활성을 얻지 못하면(macOS 14부터 앞에
        #    있지 않은 프로세스는 스스로 활성을 가져오지 못한다) 건너뛴다.
        luil_add_window_script_test(luil_macos_window_tray_popup tool_window_tray.script
            SKIP "luil script: settle active timed out"
            ARGUMENTS --tray
            EXPECT
                "tray select keyboard=0 open=1"
                "popup metrics tray-panel n=1 visible=[0-9]+x[0-9]+ content=[0-9]+x[0-9]+ scale=[0-9.]+ clipped=0 match=1"
                "popup tray-panel [0-9 -]+ parent=none key=0 level=101"
                "anchored tray-panel edge=bottom gap=4 end=0 inside=1"
                "tray dismissed escape_key"
                "popups 0 "
                "tray select keyboard=1 open=1"
                "anchored tray-panel edge=bottom gap=4 end=0 inside=1"
                "tray dismissed pointer_press_outside"
                "tray main hidden"
                "frame [0-9 -]+ key=0 main=0 level=0 all_spaces=0 opaque=0 titled=0 visible=0"
                "popup tray-panel [0-9 -]+ parent=none key=1 level=101"
                "tray dismissed escape_key"
                "popups 0 "
                "popup tray-panel [0-9 -]+ parent=none key=1 level=101"
                "anchored tray-panel edge=bottom gap=4 end=0 inside=1"
                "tray text longer"
                "placed tray-panel "
                "anchored tray-panel edge=bottom gap=4 end=0 inside=1"
                "tray taller"
                "popup metrics tray-panel n=2 visible=[0-9]+x[0-9]+ content=[0-9]+x[0-9]+ scale=[0-9.]+ clipped=1 match=1"
                "tray removed"
                "tray dismissed anchor_closed"
                "popups 0 "
                "frame [0-9 -]+ key=[01] main=[01] level=0 all_spaces=0 opaque=0 titled=0 visible=1"
            ONCE
                "popup metrics tray-panel n=2 "
            ABSENT
                "tray dismissed activation_changed"
                "anchored tray-panel missing"
                "anchored tray-panel edge=(top|overlap)"
                "popup metrics tray-panel n=3"
                "match=0")
        # popup의 실제 크기·배율 통지다 (popup-metrics-design.md). 처음 선 때 한 번, 값이 그대로인 frame에는 다시 없고, 열린 채
        # 주 창이 배율이 다른 화면으로 옮기면(대본의 `scale`이 흉내 낸다) 논리 크기가 같아도 새 배율로 알린다. 닫고 다시 열면 그
        # 화면의 배율로 처음부터 알린다. 같은 배율을 두 번 줘도 n은 늘지 않는다 (n=4가 없다).
        #  - 대본의 `luil script:` 줄과 앱의 `luil tool:` 줄은 다른 thread가 적어 서로의 순서를 보지 않는다.
        #  - 앞 test가 남긴 활성 전환이 늦게 와도 카드가 닫히지 않게 `--keep-popups`로 돈다.
        #  - 판을 적는 `popups`는 두 번이다. 300%로 옮긴 뒤에는 판이 있고, "자세히"를 다시 눌러 닫은 뒤에는 없다. 그래서 판 줄은 한 번이다.
        luil_add_window_script_test(luil_macos_window_popup_metrics tool_window_popup_metrics.script
            ARGUMENTS --keep-popups
            EXPECT
                "popup metrics detail n=1 visible=[0-9]+x[0-9]+ content=[0-9]+x[0-9]+ scale=[0-9.]+ clipped=0 match=1"
                "popup metrics detail n=2 visible=660x420 content=660x420 scale=3.00 clipped=0 match=1"
                "popup metrics detail n=3 visible=330x210 content=330x210 scale=1.50 clipped=0 match=1"
                "popup metrics detail n=1 visible=330x210 content=330x210 scale=1.50 clipped=0 match=1"
                "popup metrics detail n=2 visible=[0-9]+x[0-9]+ content=[0-9]+x[0-9]+ scale=[12].00 clipped=0 match=1"
            ONCE
                "popup detail [0-9 -]+ parent=[0-9 -]+ key=0"
            ABSENT
                "popup metrics detail n=4"
                "match=0")
        # 2·4. 테두리 없고 비치는 주 창, 늘 위·모든 공간·accessory, 비활성 앱에서도 도는 포인터 추적이다. 끄면 앱이 활성일 때만이다.
        luil_add_window_script_test(luil_macos_window_look tool_window_look.script
            ARGUMENTS --topmost --all-spaces --accessory
            EXPECT
                "frame [0-9 -]+ key=[01] main=[01] level=3 all_spaces=1 opaque=0 titled=0 visible=1 active=[01] policy=accessory"
                "tracking always=1 active_app=0")
        luil_add_window_script_test(luil_macos_window_active_hover tool_window_look.script
            ARGUMENTS --active-hover
            EXPECT
                "frame [0-9 -]+ key=[01] main=[01] level=0 all_spaces=0 opaque=0 titled=0 visible=1 active=[01] policy=regular"
                "tracking always=0 active_app=1")
        # 3·7. caption 끌기(끌기 중 자리 고치기, 끝에 한 번 알림), 두 번 누르기·확대 단추의 확대와 그 보고, 앱 단추다.
        luil_add_window_script_test(luil_macos_window_caption tool_window_caption.script
            ARGUMENTS --placement=400,500,640,400 --clamp-top=80
            EXPECT
                "placement 400 500 640 400 max=0"
                "frame 400 500 640 400 "
                "moving [0-9-]+ 80"
                "placement 600 80 640 400 max=0"
                "frame 600 80 640 400 "
                "placement 600 80 640 400 max=1"
                "placement 600 80 640 400 max=0"
                "placement 600 80 640 400 max=1"
                "placement 600 80 640 400 max=0"
                "pinned 1"
                "frame 600 80 640 400 key=[01] main=[01] level=3 ")
        # 5·6. 저장 배치로 처음부터 그 자리·크기·확대 상태로 연다. 처음 자리는 창이 보인 뒤 한 번만 알리고, 화면 밖 배치는 거른다.
        luil_add_window_script_test(luil_macos_window_placement tool_window_placement.script
            ARGUMENTS --placement=200,300,700,500
            EXPECT "luil tool: placement 200 300 700 500 max=0" "frame 200 300 700 500 "
            ONCE "luil tool: placement ")
        luil_add_window_script_test(luil_macos_window_placement_zoomed tool_window_placement.script
            ARGUMENTS --placement=200,300,700,500,max
            EXPECT "luil tool: placement 200 300 700 500 max=1"
            ONCE "luil tool: placement ")
        # 화면 밖 배치를 거르면 `--position` 자리(화면 픽셀)에 예제의 처음 크기 320x200점으로 연다. 픽셀 크기는 주 화면 배율에
        # 따르므로(배율 2면 640x400, 1이면 320x200) 둘 다 받는다.
        luil_add_window_script_test(luil_macos_window_placement_offscreen tool_window_placement.script
            ARGUMENTS --placement=90000,300,700,500 --position=120,140
            EXPECT "luil tool: placement 120 140 (640 400|320 200) max=0" "frame 120 140 (640 400|320 200) "
            ONCE "luil tool: placement ")
        # 8. 시스템 제목 막대가 있는 창은 caption 앱 단추를 제목 막대에 세운다. 누르면 tree의 그 단추와 같은 액션이다.
        luil_add_window_script_test(luil_macos_window_titlebar tool_window_titled.script
            ARGUMENTS --titled
            EXPECT
                "titlebar pin tooltip=\"늘 위에 고정\" name=\"늘 위에 고정\" enabled=1 image=1"
                "pinned 1"
                "titlebar pin tooltip=\"늘 위 고정 풀기\" name=\"늘 위 고정 풀기\" enabled=1 image=1"
                "frame [0-9 -]+ key=[01] main=[01] level=3 all_spaces=0 opaque=1 titled=1"
                "ax AXButton \"늘 위 고정 풀기\"")
        # 9. 메뉴 막대다. 가리기·최소화가 메뉴로 가고 앱에는 키가 오지 않는다. 시스템 제목 막대 창, 테두리 없는 창, accessory 앱이 같다.
        #  - 키 창에 닿는 단축키라 앱이 활성을 얻지 못하면 건너뛴다. 기타 가리기는 다른 앱을 가리므로 실행하지 않는다.
        set(menu_keys
            "frame [^\n]* key=1 [^\n]* miniaturized=0 hidden=0"
            "key H cmd=1 option=0 shift=1 control=0"
            "key M cmd=1 option=0 shift=1 control=0"
            "key M cmd=1 option=1 shift=0 control=0"
            "key H cmd=0 option=0 shift=0 control=1"
            "frame [^\n]* miniaturized=1 hidden=0"
            "frame [^\n]* visible=1 [^\n]* miniaturized=0 hidden=0"
            "key K cmd=1 "
            "frame [^\n]* visible=0 [^\n]* hidden=1"
            "frame [^\n]* visible=1 [^\n]* miniaturized=0 hidden=0"
            "key J cmd=1 "
            "language ko"
            "menu [^\n]*\"luil tool 가리기\" key=cmd\\+h enabled=1"
            "\"기타 가리기\" key=option\\+cmd\\+h enabled=1"
            "\"모두 보기\" key= "
            "\"luil tool 종료\" key=cmd\\+q enabled=1"
            "menu \\[편집\\] \"실행 취소\""
            "menu \\[윈도우\\] \"닫기\" key=cmd\\+w enabled=1"
            "menu \\[윈도우\\] \"최소화\" key=cmd\\+m enabled=1"
            "menu \\[윈도우\\] \"확대/축소\" key= enabled=1"
            "max=1"
            "max=0"
            "close hook")
        set(menu_absent "key [HMQ] cmd=1 option=0 shift=0" "key H cmd=1 option=1")
        foreach(shape IN ITEMS borderless titled accessory)
            set(shape_arguments --fields --language=en)
            if(NOT shape STREQUAL "borderless")
                list(APPEND shape_arguments "--${shape}")
            endif()
            luil_add_window_script_test(luil_macos_window_menu_${shape} tool_window_menu.script
                SKIP "luil script: settle active timed out"
                ARGUMENTS ${shape_arguments}
                EXPECT
                    "\"Hide luil tool\" key=cmd\\+h enabled=1 action=hide:"
                    "\"Hide Others\" key=option\\+cmd\\+h enabled=1 action=hideOtherApplications:"
                    "\"Show All\" key= "
                    "\"Quit luil tool\" key=cmd\\+q enabled=1 action=terminate:"
                    "menu \\[Window\\] \"Close\" key=cmd\\+w enabled=1"
                    "menu \\[Window\\] \"Minimize\" key=cmd\\+m enabled=1"
                    "menu \\[Window\\] \"Zoom\" key= enabled=1"
                    ${menu_keys}
                ONCE "close hook"
                ABSENT ${menu_absent})
        endforeach()
        # 글 칸(조합 중), 키 잡기 칸, 열린 popup에서도 같다. 닫힘을 물리치는 popup도 앱·앵커 창과 함께 숨는다.
        luil_add_window_script_test(luil_macos_window_menu_fields tool_window_menu_fields.script
            SKIP "luil script: settle active timed out"
            ARGUMENTS --fields
            EXPECT
                "note \"하\""
                "frame [^\n]* hidden=1"
                "capture K cmd=1 "
                "frame [^\n]* miniaturized=1 hidden=0"
                "popups 1 "
                "popups 0 "
                "popups 0 "
                "popups 0 "
                "popups 0 "
            ABSENT ${menu_absent} "capture [HM]")
        luil_add_window_script_test(luil_macos_window_menu_kept_popup tool_window_menu_fields.script
            SKIP "luil script: settle active timed out"
            ARGUMENTS --fields --keep-popups
            EXPECT "popups 1 " "popups 0 " "popups 1 " "popups 0 " "popups 1 "
            ABSENT ${menu_absent} "capture [HM]")
        luil_add_window_script_test(luil_macos_window_menu_windows tool_window_menu_windows.script
            SKIP "luil script: settle active timed out"
            ARGUMENTS --windows --language=en
            EXPECT
                "frame [^\n]* key=1 "
                "menu \\[Window\\] \"Minimize\" key=cmd\\+m enabled=0"
                "menu \\[Window\\] \"Zoom\" key= enabled=1"
                "frame [^\n]* key=1 [^\n]* miniaturized=0 hidden=0"
                "frame [^\n]* key=1 [^\n]* miniaturized=0 hidden=0"
                "frame [^\n]* miniaturized=1 hidden=0"
                "frame [^\n]* visible=1 [^\n]* miniaturized=0 hidden=0"
                "frame [^\n]* hidden=1"
                "frame [^\n]* visible=1 [^\n]* miniaturized=0 hidden=0"
                "frame [^\n]* miniaturized=1 hidden=0"
                "frame [^\n]* visible=1 [^\n]* miniaturized=0 hidden=0"
            ABSENT ${menu_absent})
        # 앱이 숨긴 주 창(`ui_frame::main_hidden`)은 가렸다 다시 보여도 나타나지 않는다.
        luil_add_window_script_test(luil_macos_window_menu_tray tool_window_menu_tray.script
            SKIP "luil script: settle active timed out"
            ARGUMENTS --tray
            EXPECT
                "tray main hidden"
                "frame [^\n]* visible=0 [^\n]* hidden=0"
                "popups 1 "
                "frame [^\n]* visible=0 [^\n]* hidden=1"
                "popups 0 "
                "frame [^\n]* visible=0 [^\n]* hidden=0"
                "popups 0 "
                "frame [^\n]* visible=0 [^\n]* hidden=1"
                "frame [^\n]* visible=0 [^\n]* hidden=0"
                "popups 1 ")
        luil_add_window_script_test(luil_macos_window_menu_off tool_window_menu_off.script
            SKIP "luil script: settle active timed out"
            ARGUMENTS --fields --no-standard-menu --language=en
            EXPECT
                "\"Quit luil tool\" key=cmd\\+q enabled=1"
                "key H cmd=1 option=0 shift=0 control=0"
                "key H cmd=1 option=1 shift=0 control=0"
                "key M cmd=1 option=0 shift=0 control=0"
                "frame [^\n]* visible=1 [^\n]* miniaturized=0 hidden=0"
            ABSENT "menu \\[Window\\]" "Hide luil tool")
        # 키보드가 웹뷰에 있어도 닫기(Command+W)는 앱이 먼저다. 처음 것은 앱이 써 창이 남고, 다음 것은 아무도 쓰지 않아 창이 닫힌다.
        #  - 페이지는 그 키를 받지 않는다. 창이 닫히지 않으면 대본이 메뉴를 적어 실패한다.
        luil_add_window_script_test(luil_macos_window_menu_webview tool_window_menu_webview.script
            SKIP "luil script: settle active timed out"
            ARGUMENTS --webview
            EXPECT
                "page \"pressed\""
                "page \"key k\""
                "key W cmd=1 option=0 shift=0 control=0"
                "tab closed"
                "page \"key k\""
                "frame [^\n]* key=1 [^\n]* visible=1"
                "key W cmd=1 option=0 shift=0 control=0"
                "close hook"
            ONCE "tab closed" "close hook"
            ABSENT "page \"key [^k]" "menu end")
    endif()
    # 장 재생기 예제는 견본을 열고 첫 frame을 그린 뒤 끝난다.
    if(TARGET luil_video)
        add_test(NAME luil_macos_video_smoke COMMAND "$<TARGET_FILE:luil_video>" --smoke-test)
        set_tests_properties(luil_macos_video_smoke PROPERTIES LABELS smoke TIMEOUT 60)
    endif()
    luil_set_ide_folder("Tests" luil_core_tests luil_net_tests luil_macos_platform_tests luil_kqueue_watcher_tests)
    if(LUIL_ENABLE_TEXT_SHAPING)
        catch_discover_tests(luil_text_shaping_tests PROPERTIES TIMEOUT 120)
    endif()
    # 나머지 test는 Win32 계층이나 Windows 도구(rc, pwsh, MSVC ASan)를 쓴다.
    return()
endif()
luil_disable_automatic_windows_manifest(luil_core_tests)

# Windows의 UBSan 구성은 core test만 짓고 돌린다. 그것을 짓는 clang-cl은 Skia Debug 패키지와 표준 라이브러리 함수 일부의
# 호출 규약이 어긋나, 그 함수를 지나는 렌더러 test가 계측과 상관없이 죽을 수 있다.
if(LUIL_ENABLE_UBSAN)
    catch_discover_tests(luil_core_tests PROPERTIES TIMEOUT 600)
    return()
endif()

add_test(NAME luil_accent_catalog
    COMMAND "${CMAKE_COMMAND}" "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "-DBINARY_DIR=${PROJECT_BINARY_DIR}" -P "${CMAKE_CURRENT_SOURCE_DIR}/accent_catalog_tests.cmake")
add_test(NAME luil_style
    COMMAND "${CMAKE_COMMAND}" "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "-DBINARY_DIR=${PROJECT_BINARY_DIR}" -P "${CMAKE_CURRENT_SOURCE_DIR}/style_tests.cmake")
add_test(NAME luil_strings
    COMMAND "${CMAKE_COMMAND}" "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "-DBINARY_DIR=${PROJECT_BINARY_DIR}" -P "${CMAKE_CURRENT_SOURCE_DIR}/string_table_tests.cmake")

# 고지 생성기의 플랫폼 갈래를 본다. 여기서 빌드하지 않는 플랫폼도 함께 친다.
add_test(NAME luil_notices
    COMMAND "${CMAKE_COMMAND}" "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "-DBINARY_DIR=${PROJECT_BINARY_DIR}" -P "${CMAKE_CURRENT_SOURCE_DIR}/notices_tests.cmake")

# iOS 설정 앱의 고지 plist를 짓는 함수를 본다. CMake만 써서 여기서도 돈다.
add_test(NAME luil_ios_settings_notices
    COMMAND "${CMAKE_COMMAND}" "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "-DBINARY_DIR=${PROJECT_BINARY_DIR}" -P "${CMAKE_CURRENT_SOURCE_DIR}/ios_settings_notices_tests.cmake")

# Android 구성의 GameActivity 핀 대조와 받기 스크립트의 설치 규칙을 지어낸 폴더로 본다.
add_test(NAME luil_game_activity_pin
    COMMAND "${CMAKE_COMMAND}" "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "-DBINARY_DIR=${PROJECT_BINARY_DIR}" -P "${CMAKE_CURRENT_SOURCE_DIR}/game_activity_pin_tests.cmake")
add_test(NAME luil_dependency_pins
    COMMAND "${CMAKE_COMMAND}" "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "-DBINARY_DIR=${PROJECT_BINARY_DIR}" -P "${CMAKE_CURRENT_SOURCE_DIR}/dependency_pin_tests.cmake")
add_test(NAME luil_fetch_scripts
    COMMAND "${CMAKE_COMMAND}" "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "-DBINARY_DIR=${PROJECT_BINARY_DIR}" -P "${CMAKE_CURRENT_SOURCE_DIR}/fetch_scripts_tests.cmake")
set_tests_properties(luil_fetch_scripts PROPERTIES TIMEOUT 300 LABELS "package")

# `add_subdirectory`로 들인 소비자가 시작 가이드대로 부모 scope에서 고지와 .rc를 만드는지,
# 고지에 끈 기능의 것이 없는지 본다.
add_test(NAME luil_subdirectory_notices
    COMMAND "${CMAKE_COMMAND}" "-DBINARY_DIR=${PROJECT_BINARY_DIR}"
        "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}" "-DCONFIG=$<CONFIG>"
        "-DGENERATOR=${CMAKE_GENERATOR}" "-DPLATFORM=${CMAKE_GENERATOR_PLATFORM}"
        "-DSKIA_ROOT=${LUIL_SKIA_ROOT}"
        "-DSKIA_BUILD_DEBUG=${LUIL_SKIA_BUILD_DEBUG}"
        "-DSKIA_BUILD_RELEASE=${LUIL_SKIA_BUILD_RELEASE}"
        "-DWEBVIEW2_ROOT=${LUIL_WEBVIEW2_ROOT}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/subdirectory_notices_tests.cmake")
set_tests_properties(luil_subdirectory_notices PROPERTIES TIMEOUT 120 LABELS "package")

if(LUIL_INSTALL)
    add_test(NAME luil_installed_consumer
        COMMAND "${CMAKE_COMMAND}" "-DBINARY_DIR=${PROJECT_BINARY_DIR}"
            "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}" "-DCONFIG=$<CONFIG>"
            "-DGENERATOR=${CMAKE_GENERATOR}" "-DPLATFORM=${CMAKE_GENERATOR_PLATFORM}"
            "-DVERSION=${PROJECT_VERSION}"
            "-DSKIA_ROOT=${LUIL_SKIA_ROOT}" "-DPIN_CHECK=${LUIL_CHECK_DEPENDENCY_PINS}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/install_consumer.cmake")
    # 설치·구성·빌드에 더해 핀을 어긋나게 한 구성을 두 번 더 한다.
    set_tests_properties(luil_installed_consumer PROPERTIES TIMEOUT 300 LABELS "package")
endif()

# test 실행 파일도 라이브러리 resource(코디콘 폰트·라이선스·고지)를
# 내장해야 embedded assets 경로가 실제와 같은 방식으로 검증된다.
set(luil_tests_notices "${LUIL_GENERATED_DIRECTORY}/third_party_notices.txt")
set(luil_tests_resource "${LUIL_GENERATED_DIRECTORY}/luil_tests.rc")
luil_generate_third_party_notices("${luil_tests_notices}")
luil_configure_resource_script("${luil_tests_resource}" "${luil_tests_notices}")

add_executable(luil_tests
    text_layout_native_tests.cpp
    text_block_native_tests.cpp
    "${luil_tests_resource}"
    backdrop_tests.cpp
    breadcrumb_tests.cpp
    caption_layout_tests.cpp
    app_identity_tests.cpp
    dialog_caption_glyph_tests.cpp
    caption_subtitle_native_tests.cpp
    table_sort_glyph_native_tests.cpp
    dpi_scale_tests.cpp
    embedded_assets_tests.cpp
    file_watcher_tests.cpp
    font_fallback_tests.cpp
    font_style_native_tests.cpp
    code_face_native_tests.cpp
    global_hotkey_tests.cpp
    glyph_element_tests.cpp
    http_body_tests.cpp
    http_client_tests.cpp
    http_media_type_tests.cpp
    http_text_transcode_tests.cpp
    image_decode_tests.cpp
    instance_message_tests.cpp
    jump_list_tests.cpp
    layered_placement_tests.cpp
    loopback_http_server.cpp
    loopback_http_server_tests.cpp
    loopback_socket_win32.cpp
    menu_bar_native_tests.cpp
    raster_probe.cpp
    docked_surface_tests.cpp
    secondary_surface_tests.cpp
    platform_services_tests.cpp
    runtime_failure_tests.cpp
    secret_store_tests.cpp
    surface_input_tests.cpp
    surface_window_class_tests.cpp
    taskbar_button_tests.cpp
    text_render_policy_raster_tests.cpp
    toast_payload_tests.cpp
    tray_icon_tests.cpp
    tsf_input_tests.cpp
    uia_provider_tests.cpp
    update_schedule_tests.cpp
    utf8_tests.cpp
    webview_drop_tests.cpp
    webview_failure_tests.cpp
    webview_post_tests.cpp
    win32_clipboard_tests.cpp
    win32_file_clipboard_tests.cpp
    win32_image_clipboard_tests.cpp
    win32_drop_tests.cpp
    win32_fonts_tests.cpp
    win32_window_tests.cpp
    window_messages_tests.cpp
    window_mode_tests.cpp
    window_position_tests.cpp
    # 데스크톱 데모의 창 페이지는 Win32 호출(탐색기·메모장)을 부르므로 Windows 전용 test에서 읽는다.
    "${PROJECT_SOURCE_DIR}/examples/demo/common.cpp"
    "${PROJECT_SOURCE_DIR}/examples/demo/windows_page.cpp"
    windows_page_tests.cpp
    # 데스크톱 데모의 기본 페이지도 <windows.h>와 비밀 저장소를 불러 Windows 전용 test에서 읽는다. 확인 대화의 열기·결과·닫기를 검증한다.
    "${PROJECT_SOURCE_DIR}/examples/demo/basics_page.cpp"
    basics_page_tests.cpp
    # 선택 노드 예제의 화면 원본이다. 진입점(main.cpp)은 뺀다.
    "${PROJECT_SOURCE_DIR}/examples/selected_nodes/scene.cpp"
    # 선택 노드 여섯(dock·pager·time_picker·합자 caret·WebSocket·MFPlay)이다. 실제 글꼴·WinHTTP·Media Foundation을 쓰므로 여기다.
    selected_nodes_tests.cpp
    # WinHTTP WebSocket 전송의 upgrade를 test 안의 되돌이 서버로 본다 (loopback_socket_win32.cpp).
    websocket_upgrade_tests.cpp
    winhttp_handle_tests.cpp)
# 데스크톱 데모의 네트워크 페이지 원본을 이 test 실행 파일에서도 컴파일한다.
target_sources(luil_tests PRIVATE
    "${PROJECT_SOURCE_DIR}/examples/demo/network_page.cpp"
    demo_network_page_tests.cpp)
# 데스크톱 데모의 파일 페이지 원본이다. 고른 것을 적는 줄이 목록의 이름을 쓰는지 본다.
target_sources(luil_tests PRIVATE
    "${PROJECT_SOURCE_DIR}/examples/demo/files_page.cpp"
    demo_files_page_tests.cpp)
# 데스크톱 데모의 웹뷰 페이지 원본이다. 페이지로 보내는 글에 싣는 받을 출처를 본다.
target_sources(luil_tests PRIVATE
    "${PROJECT_SOURCE_DIR}/examples/demo/webview_page.cpp"
    demo_webview_page_tests.cpp
    demo_control_size_tests.cpp)
# 두 데모의 나머지 페이지 원본이다. 큰 시스템 글자에서 글이 잘리지 않는지는 실제 글꼴로 재므로 core test가 아니라 여기서 본다.
target_sources(luil_tests PRIVATE
    "${PROJECT_SOURCE_DIR}/examples/demo/gallery_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/demo/groups_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/demo/images_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/demo/ink_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/demo/inspector_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/demo/lists_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/demo/popups_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/demo/rich_text_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/demo/tabs_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/demo/theme_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/demo/toasts_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/demo/workbench_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/demo/zoom_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/demo/shell_menu.cpp"
    "${PROJECT_SOURCE_DIR}/examples/mobile_demo/common.cpp"
    "${PROJECT_SOURCE_DIR}/examples/mobile_demo/basics_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/mobile_demo/device_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/mobile_demo/files_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/mobile_demo/groups_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/mobile_demo/ink_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/mobile_demo/inspector_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/mobile_demo/lists_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/mobile_demo/popups_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/mobile_demo/sheets_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/mobile_demo/smb_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/mobile_demo/tabs_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/mobile_demo/theme_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/mobile_demo/toasts_page.cpp"
    "${PROJECT_SOURCE_DIR}/examples/mobile_demo/zoom_page.cpp"
    mobile_demo_assets_stub.cpp
    demo_text_scale_tests.cpp)
# widgets 예제의 화면 원본이다. 진입점(main.cpp)은 뺀다.
target_sources(luil_tests PRIVATE
    "${PROJECT_SOURCE_DIR}/examples/widgets/app.cpp"
    "${PROJECT_SOURCE_DIR}/examples/widgets/choices_section.cpp"
    "${PROJECT_SOURCE_DIR}/examples/widgets/controls_section.cpp"
    "${PROJECT_SOURCE_DIR}/examples/widgets/inputs_section.cpp"
    "${PROJECT_SOURCE_DIR}/examples/widgets/popups_section.cpp"
    "${PROJECT_SOURCE_DIR}/examples/widgets/status_section.cpp"
    "${PROJECT_SOURCE_DIR}/examples/widgets/toasts_section.cpp"
    widgets_capture_tests.cpp
    widgets_popups_tests.cpp
    widgets_toasts_tests.cpp)
# video 예제의 화면 원본이다. 예제와 같은 문자열 표를 만든다.
target_sources(luil_tests PRIVATE
    "${PROJECT_SOURCE_DIR}/examples/video/scene.cpp"
    video_scene_tests.cpp)
luil_add_string_table(luil_tests NAME video_strings DIRECTORY "${PROJECT_SOURCE_DIR}/examples/video/strings" BASE ko)
# video 예제와 선택 노드 예제의 원본이 이름이 같아 모듈 스캔 결과 파일을 가른다 (위의 두 demo와 같은 까닭이다).
if(CMAKE_GENERATOR MATCHES "^Visual Studio")
    set_property(SOURCE "${PROJECT_SOURCE_DIR}/examples/selected_nodes/scene.cpp" APPEND PROPERTY VS_SETTINGS
        "ModuleDependenciesFile=$(IntDir)selected_nodes.scene.cpp.module.json")
    get_target_property(windows_test_sources luil_tests SOURCES)
    foreach(source IN LISTS windows_test_sources)
        if(source MATCHES "/examples/(demo|mobile_demo)/([^/]+[.]cpp)$")
            set_property(SOURCE "${source}" APPEND PROPERTY VS_SETTINGS
                "ModuleDependenciesFile=$(IntDir)${CMAKE_MATCH_1}.${CMAKE_MATCH_2}.module.json")
        endif()
    endforeach()
endif()
target_include_directories(luil_tests
    PRIVATE
        "${LUIL_SOURCE_DIRECTORY}"
        "${PROJECT_SOURCE_DIR}/examples"
        "${LUIL_TEST_DIRECTORY}")
target_link_libraries(luil_tests
    PRIVATE
        luil::luil
        luil_options
        # loopback_http_server가 raw Winsock으로 서므로 test 실행 파일만 이것을 건다 (loopback_socket_win32.cpp).
        ws2_32
        Catch2::Catch2WithMain)
# test는 win32 내부의 순수 계산(window_mode·layered_placement 등)도 검증하므로
# 비공개 header가 있는 src/를 직접 본다. 소비자에게는 열리지 않는 경로다.
target_include_directories(luil_tests PRIVATE "${LUIL_SOURCE_DIRECTORY}")
# 고지 검사가 웹뷰 구성을 따라간다 — 끈 구성의 실행 파일에는 로더가 없다.
target_compile_definitions(luil_tests PRIVATE "LUIL_TESTS_WEBVIEW=$<BOOL:${LUIL_ENABLE_WEBVIEW}>")
# 내장 모양의 개수를 전제하는 단언이 저장소의 프리셋으로 지은 구성에서만 서게 한다 (위의 luil_core_tests와 같은 값이다).
target_compile_definitions(luil_tests PRIVATE "LUIL_TESTS_REPOSITORY_PRESETS=${luil_tests_repository_presets}")
# Skia 기능별 아카이브를 쓰는 기능도 같다 — 켠 구성은 그 기능이 서는지를, 끈 구성은
# "지원 안 함"으로 답하고 고지에서도 빠지는지를 본다.
target_compile_definitions(luil_tests PRIVATE
    "LUIL_TESTS_AVIF=$<BOOL:${LUIL_ENABLE_AVIF}>"
    "LUIL_TESTS_SVG=$<BOOL:${LUIL_ENABLE_SVG}>"
    "LUIL_TESTS_LOTTIE=$<BOOL:${LUIL_ENABLE_LOTTIE}>"
    "LUIL_TESTS_TEXT_SHAPING=$<BOOL:${LUIL_ENABLE_TEXT_SHAPING}>"
    "LUIL_TESTS_TEXT_SHAPING_FALLBACK=$<BOOL:${LUIL_ENABLE_TEXT_SHAPING_FALLBACK}>")
luil_disable_automatic_windows_manifest(luil_tests)
# GPU 렌더러의 큰 그림 타일 그리기를 창 없는 Direct3D 12 문맥에서 픽셀로 본다 (image-frames-scaling-design.md).
# 렌더러를 뺀 구성에는 그 문맥을 세울 Ganesh Direct3D가 없다.
if(LUIL_ENABLE_DIRECT3D)
    target_sources(luil_tests PRIVATE gpu_image_tiling_tests.cpp)
    # 제출하지 못한 frame을 렌더러가 스스로 알아채는지 본다.
    target_sources(luil_tests PRIVATE direct3d_submit_failure_tests.cpp)
endif()

# messaging의 ASan 검증이다.
# messaging은 header-only라 이 실행 파일만
# /fsanitize=address로 컴파일해도 component 전체가 검사된다.
# Debug 구성의 /RTC1과 ASan이 충돌하므로 Debug가 아닌 구성에서만 ASan을 켠다.
# 검증은 Release로 실행한다.
add_executable(luil_messaging_asan_tests
    asan_guard_tests.cpp
    messaging_channel_tests.cpp
    messaging_latest_slot_tests.cpp)
# messaging은 header-only라 라이브러리를 링크하지 않고 include 경로만 있으면 된다.
target_include_directories(luil_messaging_asan_tests PRIVATE "${LUIL_INCLUDE_DIRECTORY}")
target_link_libraries(luil_messaging_asan_tests
    PRIVATE
        luil_options
        Catch2::Catch2WithMain)
# ASAN 보고에 기호가 필요해 이 target만 Release에서도 debug 정보를 켠다 (C5072).
# Catch2는 ASan 없이 빌드되어 STL 주석이 꺼져 있으므로(LNK2038)
# 이 target도 주석을 끄고 heap 검사만 사용한다.
# `optional`은 나중에 MSVC STL이 더한 세 번째 주석이라 최신 toolset에서 새로 어긋난다.
target_compile_options(luil_messaging_asan_tests PRIVATE "$<$<NOT:$<CONFIG:Debug>>:/fsanitize=address;/Zi>")
target_compile_definitions(luil_messaging_asan_tests PRIVATE "$<$<NOT:$<CONFIG:Debug>>:_DISABLE_STRING_ANNOTATION;_DISABLE_VECTOR_ANNOTATION;_DISABLE_OPTIONAL_ANNOTATION>")
target_link_options(luil_messaging_asan_tests PRIVATE "$<$<NOT:$<CONFIG:Debug>>:/INCREMENTAL:NO;/DEBUG>")
luil_disable_automatic_windows_manifest(luil_messaging_asan_tests)
# 최신 MSVC의 ASan runtime은 항상 동적 DLL이라 실행 파일 옆에 있어야 한다.
# 경로는 configure 시점의 컴파일러(cl.exe) 디렉터리에서 해석해 따옴표 문제를 피한다.
get_filename_component(LUIL_MSVC_BIN_DIRECTORY "${CMAKE_CXX_COMPILER}" DIRECTORY)
if (EXISTS "${LUIL_MSVC_BIN_DIRECTORY}/clang_rt.asan_dynamic-x86_64.dll")
    add_custom_command(TARGET luil_messaging_asan_tests POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${LUIL_MSVC_BIN_DIRECTORY}/clang_rt.asan_dynamic-x86_64.dll"
            "$<TARGET_FILE_DIR:luil_messaging_asan_tests>"
        VERBATIM)
else ()
    message(WARNING "clang_rt.asan_dynamic-x86_64.dll을 찾지 못했습니다. asan test 실행에 PATH 구성이 필요할 수 있습니다.")
endif ()
# Debug는 ASan이 꺼진 채 빌드되므로 같은 이름의 test가 sanitizer 없이 도는
# 허위 신호가 된다 — Debug 구성에서는 DISABLED로 등록해 아예 돌리지 않는다.
# (POST_BUILD 발견이 구성별로 실행되어 $<CONFIG:...>가 빌드 시점에 풀린다.)
catch_discover_tests(luil_messaging_asan_tests TEST_PREFIX "asan: " PROPERTIES TIMEOUT 120 LABELS "asan" DISABLED "$<CONFIG:Debug>")
# hang 유형의 회귀가 무기한 대기 대신 실패로 드러나도록 모든 Catch2 test에 timeout을 부여한다.
catch_discover_tests(luil_core_tests PROPERTIES TIMEOUT 120)
if(LUIL_ENABLE_TEXT_SHAPING)
    catch_discover_tests(luil_text_shaping_tests PROPERTIES TIMEOUT 120)
endif()
# 사람의 화면에 창을 띄우는 test는 `[desktop]` 태그를 달고 `desktop` 레이블로 등록한다. Windows의 test preset은 그 레이블을
# 빼서, 일하는 중에 돌려도 창이 뜨거나 초점을 가져가지 않는다. 창 배치의 회귀는 따로 돌려야 잡힌다 (README의 "테스트").
#  - `[.uia-client-move-keys]`는 실제 창을 보이는 시험이라 이 레이블로만 돈다. 실행 파일을 통째로 한 프로세스에서 돌릴 때만
#    뒤 시험에 영향을 주어 숨긴 것이고, ctest는 시험마다 프로세스를 새로 띄운다.
catch_discover_tests(luil_tests TEST_SPEC "~[desktop]~[.]" PROPERTIES TIMEOUT 120)
# `desktop` 시험은 비활성 시작 정보로 띄우는 실행기로 감싼다. 창이 앞 창의 초점을 가져가지 않게 하려는 것이다.
#  - `catch_discover_tests`는 부르는 순간의 `CROSSCOMPILING_EMULATOR`를 읽는다. 이 등록에만 걸리게 뒤에서 비운다.
#  - 빌드 직후 시험 목록을 읽을 때도 실행기를 거치므로 먼저 지어 둔다.
add_executable(luil_inactive_launcher inactive_launcher.cpp)
target_link_libraries(luil_inactive_launcher PRIVATE luil_options)
luil_disable_automatic_windows_manifest(luil_inactive_launcher)
add_dependencies(luil_tests luil_inactive_launcher)
set_target_properties(luil_tests PROPERTIES CROSSCOMPILING_EMULATOR "$<TARGET_FILE:luil_inactive_launcher>")
catch_discover_tests(luil_tests TEST_SPEC "[desktop]~[.],[.uia-client-move-keys]" PROPERTIES TIMEOUT 120 LABELS "desktop")
set_property(TARGET luil_tests PROPERTY CROSSCOMPILING_EMULATOR)
add_test(NAME luil_inactive_launcher
    COMMAND "${CMAKE_COMMAND}"
        "-DLAUNCHER=$<TARGET_FILE:luil_inactive_launcher>"
        "-DBINARY_DIR=${PROJECT_BINARY_DIR}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/inactive_launcher_tests.cmake")

add_test(NAME luil_assets_checksum
    COMMAND "${CMAKE_COMMAND}"
        "-DASSET_DIRECTORY=${LUIL_ASSET_DIRECTORY}"
        -P "${LUIL_CMAKE_DIRECTORY}/verify_codicons.cmake")

# umbrella header가 공개 헤더를 하나도 빠뜨리지 않았는지 본다.
# 컴파일러가 잡지 못하는 종류라 관문이 따로 필요하다 (script에 이유가 있다).
add_test(NAME luil_umbrella_header
    COMMAND "${CMAKE_COMMAND}"
        "-DINCLUDE_DIRECTORY=${LUIL_INCLUDE_DIRECTORY}"
        -P "${LUIL_CMAKE_DIRECTORY}/verify_umbrella_header.cmake")

# core가 플랫폼 헤더를 들이지 않았는지 본다.
# Windows에서는 들여도 빌드되므로 컴파일러가 잡지 못한다 (script에 이유가 있다).
add_test(NAME luil_core_portability
    COMMAND "${CMAKE_COMMAND}"
        "-DSOURCE_DIRECTORY=${LUIL_SOURCE_DIRECTORY}"
        "-DINCLUDE_DIRECTORY=${LUIL_INCLUDE_DIRECTORY}"
        -P "${LUIL_CMAKE_DIRECTORY}/verify_core_portability.cmake")

# 라이브러리와 동영상 데모의 코드 줄에 한글이 박혀 있지 않은지 본다.
# 글은 문자열 표와 강조색 카탈로그에 산다 (script에 이유가 있다).
add_test(NAME luil_default_text
    COMMAND "${CMAKE_COMMAND}"
        "-DSOURCE_DIRECTORY=${LUIL_SOURCE_DIRECTORY}"
        "-DINCLUDE_DIRECTORY=${LUIL_INCLUDE_DIRECTORY}"
        "-DCHECKED_DIRECTORIES=${LUIL_SOURCE_DIRECTORY};${LUIL_INCLUDE_DIRECTORY};${PROJECT_SOURCE_DIR}/examples/video"
        -P "${LUIL_CMAKE_DIRECTORY}/verify_default_text.cmake")
# 그 검사 자체를 본다. 선택 라이브러리가 쓰는 두 선택 인자도 여기서 친다.
add_test(NAME luil_default_text_check
    COMMAND "${CMAKE_COMMAND}"
        "-DCMAKE_DIRECTORY=${LUIL_CMAKE_DIRECTORY}"
        "-DBINARY_DIR=${PROJECT_BINARY_DIR}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/default_text_check_tests.cmake")

# JNI 실패 검사(`jni_failed`)는 `||`·`&&` 체인의 맨 앞에 둔다. nullptr 검사가 먼저면 예외가 남은 채 돌아간다.
# 기기 test는 자리의 일부만 치므로 전체 자리를 여기서 본다 (script에 이유가 있다).
add_test(NAME luil_jni_order
    COMMAND "${CMAKE_COMMAND}"
        "-DSOURCE_DIRECTORY=${LUIL_SOURCE_DIRECTORY}"
        -P "${LUIL_CMAKE_DIRECTORY}/verify_jni_order.cmake")
add_test(NAME luil_jni_order_check
    COMMAND "${CMAKE_COMMAND}"
        "-DCMAKE_DIRECTORY=${LUIL_CMAKE_DIRECTORY}"
        "-DBINARY_DIR=${PROJECT_BINARY_DIR}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/jni_order_check_tests.cmake")

# 플랫폼 진입점의 첫 문장이 Skia 초기화인지 소스에서 본다. 다른 플랫폼의 host는 여기서 돌려 볼 수 없다.
add_test(NAME luil_skia_init_order
    COMMAND "${CMAKE_COMMAND}"
        "-DSOURCE_DIRECTORY=${LUIL_SOURCE_DIRECTORY}"
        -P "${LUIL_CMAKE_DIRECTORY}/verify_skia_init_order.cmake")

# PowerShell은 script가 돌 때 PATH에서 찾는다 (run_style_check.cmake에 이유가 있다).
add_test(NAME luil_source_style
    COMMAND "${CMAKE_COMMAND}"
        "-DROOT_DIRECTORY=${PROJECT_SOURCE_DIR}"
        -P "${LUIL_CMAKE_DIRECTORY}/run_style_check.cmake")
# 그 검사 자체를 본다.
add_test(NAME luil_source_style_check
    COMMAND "${CMAKE_COMMAND}"
        "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "-DBINARY_DIR=${PROJECT_BINARY_DIR}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/style_check_tests.cmake")

# 문서가 저장소에 있는 것만 가리키는지 본다.
add_test(NAME luil_doc_links
    COMMAND "${CMAKE_COMMAND}"
        "-DROOT_DIRECTORY=${PROJECT_SOURCE_DIR}"
        -P "${LUIL_CMAKE_DIRECTORY}/run_doc_check.cmake")
# 그 검사 자체를 본다.
add_test(NAME luil_doc_links_check
    COMMAND "${CMAKE_COMMAND}"
        "-DSOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "-DBINARY_DIR=${PROJECT_BINARY_DIR}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/doc_check_tests.cmake")

add_test(NAME luil_smoke_cpu
    COMMAND "$<TARGET_FILE:luil_demo>" --renderer=cpu --smoke-test)
add_test(NAME luil_smoke_auto
    COMMAND "$<TARGET_FILE:luil_demo>" --renderer=auto --smoke-test)
# Direct3D 렌더러를 뺀 구성에서는 건너뜀(77)으로 끝난다 — 명시한 direct3d가
# 창을 세우지 못하고 그 사실을 종료 코드로 알리는 것까지가 이 구성의 계약이다.
add_test(NAME luil_smoke_direct3d
    COMMAND "$<TARGET_FILE:luil_demo>" --renderer=direct3d --smoke-test)
set_tests_properties(luil_smoke_direct3d PROPERTIES SKIP_RETURN_CODE 77)
set(luil_smoke_tests
    luil_smoke_cpu
    luil_smoke_auto
    luil_smoke_direct3d)
# video 예제의 smoke다. 그 실행 파일은 Media Foundation DLL을 직접 불러, 그것이 없는 Windows(미디어 기능 팩이 없는 N 판
# 같은 곳)에서는 뜨지도 못하므로 시험을 끈다.
if(TARGET luil_video)
    add_test(NAME luil_smoke_video
        COMMAND "$<TARGET_FILE:luil_video>" --smoke-test)
    list(APPEND luil_smoke_tests
        luil_smoke_video)
    if(NOT EXISTS "$ENV{SystemRoot}/System32/mfplat.dll")
        set_tests_properties(luil_smoke_video PROPERTIES DISABLED TRUE)
    endif()
endif()
# 두 주입은 Direct3D가 서 있어야 뜻이 있다. 렌더러를 뺀 구성에서는 처음부터
# CPU라 아무것도 주입되지 않은 채 통과하므로 등록하지 않는다.
if(LUIL_ENABLE_DIRECT3D)
    add_test(NAME luil_smoke_auto_fallback
        COMMAND "$<TARGET_FILE:luil_demo>" --renderer=auto --smoke-test
            --simulate-direct3d-failure)
    # 성공적으로 그린 뒤 잃는 경로다. 생성 시점 실패(위)와 달리 창이 이미 제시에
    # 붙어 있으므로, 물러서면서 그것을 놓지 않으면 CPU 픽셀이 화면에 닿지 못한다
    # (docs/webview-composition-design.md).
    add_test(NAME luil_smoke_auto_runtime_loss
        COMMAND "$<TARGET_FILE:luil_demo>" --renderer=auto --smoke-test
            --simulate-direct3d-loss-after-frames=1)
    list(APPEND luil_smoke_tests
        luil_smoke_auto_fallback
        luil_smoke_auto_runtime_loss)
endif()
set_tests_properties(${luil_smoke_tests} PROPERTIES TIMEOUT 30 LABELS "smoke")

luil_set_ide_folder("Tests"
    luil_core_tests
    luil_inactive_launcher
    luil_messaging_asan_tests
    luil_tests)

# 옛 판·새 판으로 띄우고, 도우미 실행은 `run_update_helper`가 평소 길보다 먼저 가른다. luil_tests 옆에 놓여 test가 거기서 찾는다.

# 어느 진입점으로 들어와도 `SkGraphics::Init()`이 Skia의 첫 사용보다 앞서는지 본다 (docs/skia-build.md).
# 한 프로세스에서는 처음 부른 진입점만 뜻이 있어 이름마다 새 프로세스로 띄운다. AVX2가 없는 기계에서는 건너뜀(77)이다.
add_executable(luil_skia_init_check
    "${luil_tests_resource}"
    skia_init_check.cpp)
target_link_libraries(luil_skia_init_check PRIVATE luil::luil luil_options)
luil_disable_automatic_windows_manifest(luil_skia_init_check)
luil_set_ide_folder("Tests" luil_skia_init_check)
set(luil_skia_init_entries
    decode_image decode_image_on_worker load_image make_rgba make_bgrx render_ink
    list_fonts load_font_file load_codicons measure_default_text measure_with_own_font lay_out_text
    render_frame run_window)
# 기능을 끈 구성의 이 진입점들은 Skia를 부르지 않고 돌아와 볼 순서가 없다.
if(LUIL_ENABLE_SVG)
    list(APPEND luil_skia_init_entries decode_svg)
endif()
if(LUIL_ENABLE_LOTTIE)
    list(APPEND luil_skia_init_entries decode_lottie)
endif()
if(LUIL_ENABLE_TEXT_SHAPING)
    list(APPEND luil_skia_init_entries split_graphemes)
endif()
foreach(entry IN LISTS luil_skia_init_entries)
    add_test(NAME "luil_skia_init_${entry}" COMMAND luil_skia_init_check "${entry}")
    set_tests_properties("luil_skia_init_${entry}" PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60 LABELS "skia_init")
endforeach()

# 위·왼쪽 끝 크기 변경에서 아래·오른쪽 내용이 한 합성이라도 튀는지 합성된 화면을 캡처해 본다
# (layered-presentation-design.md). 사람의 입력 데스크톱에 창을 띄우므로 LUIL_SCREEN_TESTS=1일 때만 돌고,
# 아니면 건너뜀(77)으로 끝난다. `--drag`를 손으로 주면 실제 마우스로 테두리를 끄는 길도 잰다.
add_executable(luil_layered_screen_check
    "${luil_tests_resource}"
    layered_screen_check.cpp)
target_link_libraries(luil_layered_screen_check PRIVATE luil::luil luil_options dwmapi)
luil_disable_automatic_windows_manifest(luil_layered_screen_check)
luil_set_ide_folder("Tests" luil_layered_screen_check)
add_test(NAME luil_layered_screen COMMAND luil_layered_screen_check)
set_tests_properties(luil_layered_screen PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS "screen")

# 주 창·보조 창·popup의 배경 효과가 합성된 화면에서 서는지 본다 (backdrop-design.md). 같은 까닭으로 LUIL_SCREEN_TESTS=1일 때만 돈다.
add_executable(luil_backdrop_screen_check
    "${luil_tests_resource}"
    backdrop_screen_check.cpp)
target_link_libraries(luil_backdrop_screen_check PRIVATE luil::luil luil_options dwmapi)
luil_disable_automatic_windows_manifest(luil_backdrop_screen_check)
luil_set_ide_folder("Tests" luil_backdrop_screen_check)
add_test(NAME luil_backdrop_screen COMMAND luil_backdrop_screen_check)
set_tests_properties(luil_backdrop_screen PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 LABELS "screen")

# 실제 입력 데스크톱을 쓰므로 일반 ctest에 등록하지 않는다.
# --interactive를 준 전용 대화형 검증 환경에서만 입력을 주입한다.
if(LUIL_BUILD_POINTER_INTEGRATION_TESTS)
    add_executable(luil_pointer_integration
        "${luil_tests_resource}"
        pointer_integration_fixture.cpp
        pointer_integration_runner.cpp
        loopback_http_server.cpp
        loopback_socket_win32.cpp)
    target_link_libraries(luil_pointer_integration PRIVATE luil::luil luil_options uiautomationcore comctl32 ws2_32)
    luil_disable_automatic_windows_manifest(luil_pointer_integration)
    target_compile_definitions(luil_pointer_integration PRIVATE LUIL_POINTER_TEST_WEBVIEW=$<BOOL:${LUIL_ENABLE_WEBVIEW}>)
    luil_set_ide_folder("Tests" luil_pointer_integration)
endif()

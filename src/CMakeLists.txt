# 라이브러리의 소스는 `luil::win32`에 남긴 옛 이름을 쓴다 (`namespace luil::win32` 안의 한정 없는 이름이 별칭으로 먼저 풀린다).
# 옛 이름의 지울 판 표시(luil/win32/app_host.h)는 소비자에게 알리는 것이므로 여기서는 끈다.
#  - 이 폴더의 target에만 걸린다. `luil_options`나 PUBLIC으로 걸면 예제와 소비자에게서도 표시가 꺼진다.
add_compile_definitions(LUIL_KEEP_OLD_NAMES)

# Codicons C++ 매핑은 파일 하나를 만드는 custom command다.
# 결과 header를 라이브러리 소스에 넣어 두면 빌드 순서가 저절로 맞으므로 별도 target을 두지 않는다.
add_custom_command(
    OUTPUT "${LUIL_GENERATED_CODICONS}"
    COMMAND "${CMAKE_COMMAND}"
        "-DINPUT_FILE=${LUIL_ASSET_DIRECTORY}/mapping.json"
        "-DOUTPUT_FILE=${LUIL_GENERATED_CODICONS}"
        -P "${LUIL_CMAKE_DIRECTORY}/generate_codicons.cmake"
    DEPENDS
        "${LUIL_ASSET_DIRECTORY}/mapping.json"
        "${LUIL_CMAKE_DIRECTORY}/generate_codicons.cmake"
    COMMENT "Generating the Codicons C++ mapping"
    VERBATIM)

# 키 컬러 표도 같은 방식이다.
# JSON이 원본이고 형식 검증은 생성 script가 한다.
add_custom_command(
    OUTPUT "${LUIL_GENERATED_ACCENTS}"
    COMMAND "${CMAKE_COMMAND}"
        "-DINPUT_FILE=${LUIL_ACCENT_CATALOG}"
        "-DDEFAULT_ACCENT_ID=${LUIL_DEFAULT_ACCENT_ID}"
        "-DOUTPUT_FILE=${LUIL_GENERATED_ACCENTS}"
        -P "${LUIL_CMAKE_DIRECTORY}/generate_accents.cmake"
    DEPENDS
        "${LUIL_ACCENT_CATALOG}"
        "${LUIL_CMAKE_DIRECTORY}/generate_accents.cmake"
    COMMENT "Generating the accent catalog"
    VERBATIM)

# 스타일은 한 생성기가 기본값 헤더와 프리셋 표를 낸다. 기본값 헤더는 설치하고 표는 라이브러리 안에만 둔다.
add_custom_command(
    OUTPUT "${LUIL_GENERATED_STYLE}"
    COMMAND "${CMAKE_COMMAND}"
        "-DINPUT_FILE=${LUIL_STYLE}"
        "-DOUTPUT_FILE=${LUIL_GENERATED_STYLE}"
        -P "${LUIL_CMAKE_DIRECTORY}/generate_style.cmake"
    DEPENDS
        "${LUIL_STYLE}"
        "${LUIL_CMAKE_DIRECTORY}/generate_style.cmake"
    COMMENT "Generating the style"
    VERBATIM)

# 프리셋 파일은 구성할 때 폴더에서 모은다. 더하거나 빼면 CONFIGURE_DEPENDS가 다시 구성한다.
#  - 목록을 파일로 적어 그것에도 기댄다. 파일을 빼기만 하면 남은 입력이 모두 출력보다 오래되어 표가 낡은 채 남는다.
#  - 상대 경로는 뿌리 폴더에서 푼다. 생성은 빌드 폴더에서 돌아 그대로 넘기면 다른 자리를 본다.
set(luil_style_preset_directory "")
set(luil_style_preset_files)
if(NOT LUIL_STYLE_PRESETS STREQUAL "")
    get_filename_component(luil_style_preset_directory "${LUIL_STYLE_PRESETS}" ABSOLUTE BASE_DIR "${PROJECT_SOURCE_DIR}")
    file(GLOB luil_style_preset_files CONFIGURE_DEPENDS LIST_DIRECTORIES false "${luil_style_preset_directory}/*.json")
endif()
set(luil_style_preset_list "${LUIL_GENERATED_DIRECTORY}/style_presets.txt")
list(JOIN luil_style_preset_files "\n" luil_style_preset_list_text)
file(CONFIGURE OUTPUT "${luil_style_preset_list}" CONTENT "${luil_style_preset_list_text}\n" @ONLY)
add_custom_command(
    OUTPUT "${LUIL_GENERATED_STYLE_PRESETS}"
    COMMAND "${CMAKE_COMMAND}"
        "-DPRESET_DIRECTORY=${luil_style_preset_directory}"
        "-DDEFAULT_STYLE_FILE=${LUIL_STYLE}"
        "-DOUTPUT_FILE=${LUIL_GENERATED_STYLE_PRESETS}"
        -P "${LUIL_CMAKE_DIRECTORY}/generate_style.cmake"
    DEPENDS
        ${luil_style_preset_files}
        "${luil_style_preset_list}"
        "${LUIL_STYLE}"
        "${LUIL_CMAKE_DIRECTORY}/generate_style.cmake"
    COMMENT "Generating the style presets"
    VERBATIM)

# 라이브러리 기본 문구의 문자열 표도 같은 방식이다 (docs/i18n-design.md). 앱의 표와 같은 생성 명령을 쓴다.
#  - 소비자가 `LUIL_STRINGS`로 폴더를 바꿔도 키 집합은 저장소 파일과 같아야 한다. 라이브러리 코드가 생성 enum으로 부른다.
luil_add_string_table_command(
    OUTPUT "${LUIL_GENERATED_STRINGS}"
    NAMESPACE "luil::library_text"
    DIRECTORY "${LUIL_STRINGS}"
    BASE ko
    REFERENCE_FILE "${PROJECT_SOURCE_DIR}/assets/strings/ko.json")

# 파일은 IDE 필터 단위로 적고, 그렇게 모인 것이 곧 라이브러리의 source 목록이다
# (luil_add_source_filter, cmake/macro.cmake).
#
# 묶음은 **하는 일** 단위다. 낱개 element마다 나누면 필터가 파일 목록을 한 번 더
# 적은 것에 지나지 않아 아무것도 줄여 주지 않는다.
# 한 묶음 안에는 구현(.cpp)과 그 header(.h)를 함께 둔다 — 공개 헤더가 include/에,
# 구현이 src/에 있어 디렉터리로는 갈라지지만, 고칠 때 여는 파일은 한자리에 모인다.
#
# 소스는 두 target으로 나뉜다. `luil_core`는 플랫폼을 모르는 층(messaging·text·
# theme·ui)이고, `luil`은 그 위의 플랫폼 조립(win32·net)이다. 경계를 target으로
# 긋는 이유는 다른 플랫폼에서 core만 세워 검증하기 위해서다
# (docs/android-design.md). core에 Win32 헤더가 들어오지 않았는지는
# `luil_core_portability` test가 본다.
set(public_headers "${LUIL_INCLUDE_DIRECTORY}/luil")
set(luil_core_files)
set(luil_files)

# 생성 파일이다. source tree 밖에 있어 어느 계층에도 속하지 않는다.
luil_add_source_filter(luil_core_files "generated"
    "${LUIL_GENERATED_CODICONS}"
    "${LUIL_GENERATED_ACCENTS}"
    "${LUIL_GENERATED_STYLE}"
    "${LUIL_GENERATED_STYLE_PRESETS}"
    "${LUIL_GENERATED_STRINGS}")

# core: 판번이다.
luil_add_source_filter(luil_core_files "core"
    luil/version.cpp
    "${public_headers}/version.h")

# messaging: thread 사이로 값을 나르는 통로다 (header-only).
luil_add_source_filter(luil_core_files "messaging"
    "${public_headers}/messaging/channel.h"
    "${public_headers}/messaging/envelope.h"
    "${public_headers}/messaging/latest_slot.h")

# text: 도메인 무관 텍스트 규칙이다 (UTF-8 순회, 편집 상태 기계).
luil_add_source_filter(luil_core_files "text"
    text/case_fold.cpp
    "${public_headers}/text/case_fold.h"
    text/grapheme.cpp
    text/grapheme_data.h
    text/grapheme_internal.h
    "${public_headers}/text/grapheme.h"
    text/line_break.cpp
    text/line_break_data.h
    "${public_headers}/text/line_break.h"
    text/skia_setup.cpp
    text/skia_setup.h
    text/selection_change.h
    text/text_change.cpp
    "${public_headers}/text/text_change.h"
    text/text_edit.cpp
    text/text_format.cpp
    text/text_format_internal.h
    "${public_headers}/text/text_format.h"
    "${public_headers}/text/fonts.h"
    "${public_headers}/text/font_style.h"
    "${public_headers}/text/text_edit.h"
    text/utf8_text.cpp
    "${public_headers}/text/utf8_text.h"
    text/library_text.h
    text/url_characters.h
    text/srt.cpp
    "${public_headers}/text/srt.h"
    text/string_table.cpp
    "${public_headers}/text/string_table.h")

# theme: 색·글꼴 선호 값과 팔레트 합성이다.
luil_add_source_filter(luil_core_files "theme"
    theme/accent_list.cpp
    theme/appearance.cpp
    "${public_headers}/theme/appearance.h"
    theme/color_math.cpp
    theme/color_math.h
    theme/color_rules.cpp
    theme/color_rules.h
    theme/style_preset_data.h
    theme/style_presets.cpp
    theme/style_presets.h
    theme/ui_style.cpp
    "${public_headers}/theme/ui_style.h"
    theme/ui_theme.cpp
    "${public_headers}/theme/ui_theme.h")

# ui: view 무관 UI element 계층이다.
# 불변 tree와 그 위에 얹히는 element를, 하는 일에 따라 나눈다.

# tree 자체와 그 정체성이다. 앱으로 나가는 메시지와 보조 기술이 읽는 역할도 여기 있다.
luil_add_source_filter(luil_core_files "ui/foundation"
    ui/accessibility.cpp
    "${public_headers}/ui/accessibility.h"
    "${public_headers}/ui/app_message.h"
    ui/undo_commands.cpp
    "${public_headers}/ui/undo_commands.h"
    ui/undo_stack.cpp
    "${public_headers}/ui/undo_stack.h"
    ui/ui_element.cpp
    "${public_headers}/ui/ui_element.h"
    ui/text_measurer.cpp
    ui/line_fold.cpp
    ui/line_fold.h
    ui/text_layout.cpp
    ui/text_layout_skia.cpp
    ui/text_layout_internal.h
    ui/text_layout_skia.h
    ui/tab_stops.h
    "${public_headers}/ui/text_layout.h"
    "${public_headers}/ui/text_layout_face.h"
    "${public_headers}/ui/ui_element_id.h"
    ui/ui_platform.cpp
    "${public_headers}/ui/ui_platform.h"
    ui/font_scale.cpp
    "${public_headers}/ui/font_scale.h"
    ui/default_text.cpp
    ui/default_text.h
    ui/ui_tree.cpp
    "${public_headers}/ui/ui_tree.h"
    ui/inspect_geometry.h
    ui/inspect_names.cpp
    ui/ui_inspect.cpp
    "${public_headers}/ui/ui_inspect.h")

# 들어온 입력과 그 해석이다 (포인터·키 이벤트, 편집 동작, 커서 모양).
luil_add_source_filter(luil_core_files "ui/interaction"
    "${public_headers}/ui/text_input_state.h"
    "${public_headers}/ui/text_input_options.h"
    "${public_headers}/ui/ui_cursor.h"
    "${public_headers}/ui/ui_events.h"
    ui/ui_interaction.cpp
    "${public_headers}/ui/ui_interaction.h")

# element가 공유하는 그리기 조각과 배치 값이다.
luil_add_source_filter(luil_core_files "ui/drawing"
    ui/draw_primitives.cpp
    "${public_headers}/ui/draw_primitives.h"
    ui/control_fit.h
    ui/hover_ink.h
    ui/font_synthesis.cpp
    ui/font_synthesis.h
    ui/palette_fallback.h
    ui/text_block.cpp
    "${public_headers}/ui/text_block.h"
    "${public_headers}/ui/layout_metrics.h"
    "${public_headers}/ui/spring.h"
    "${public_headers}/ui/transition.h")

# 자식을 담고 자리를 정하는 element다.
luil_add_source_filter(luil_core_files "ui/layout"
    ui/flexible_lengths.h
    ui/grid_element.cpp
    "${public_headers}/ui/grid_element.h"
    ui/group_element.cpp
    "${public_headers}/ui/group_element.h"
    ui/layer_element.cpp
    "${public_headers}/ui/layer_element.h"
    ui/page_transition.cpp
    "${public_headers}/ui/page_transition.h"
    ui/page_transition_element.cpp
    "${public_headers}/ui/page_transition_element.h"
    ui/palette_scope_element.cpp
    "${public_headers}/ui/palette_scope_element.h"
    ui/panel_element.cpp
    "${public_headers}/ui/panel_element.h"
    ui/root_element.cpp
    "${public_headers}/ui/root_element.h"
    ui/scroll_area_element.cpp
    "${public_headers}/ui/scroll_area_element.h"
    ui/zoom_view_element.cpp
    "${public_headers}/ui/zoom_view_element.h"
    ui/scroll_view_element.cpp
    "${public_headers}/ui/scroll_view_element.h"
    ui/scrollbar_element.cpp
    "${public_headers}/ui/scrollbar_element.h"
    ui/sidebar_element.cpp
    "${public_headers}/ui/sidebar_element.h"
    ui/split_handle_element.cpp
    "${public_headers}/ui/split_handle_element.h"
    ui/stack_element.cpp
    "${public_headers}/ui/stack_element.h"
    ui/strip_element.cpp
    "${public_headers}/ui/strip_element.h"
    ui/wrap_element.cpp
    "${public_headers}/ui/wrap_element.h")

# 사용자가 값을 바꾸는 element다.
luil_add_source_filter(luil_core_files "ui/controls"
    ui/breadcrumb_element.cpp
    "${public_headers}/ui/breadcrumb_element.h"
    ui/button_element.cpp
    "${public_headers}/ui/button_element.h"
    ui/check_element.cpp
    "${public_headers}/ui/check_element.h"
    ui/theme_picker_element.cpp
    "${public_headers}/ui/theme_picker_element.h"
    ui/choice_group_element.cpp
    "${public_headers}/ui/choice_group_element.h"
    ui/combo_box_element.cpp
    ui/combo_suggestions.cpp
    "${public_headers}/ui/combo_box_element.h"
    ui/dropdown_element.cpp
    "${public_headers}/ui/dropdown_element.h"
    ui/field_popup.cpp
    "${public_headers}/ui/field_popup.h"
    ui/slider_element.cpp
    "${public_headers}/ui/slider_element.h"
    ui/rating_element.cpp
    "${public_headers}/ui/rating_element.h"
    ui/color_picker_element.cpp
    "${public_headers}/ui/color_picker_element.h"
    ui/calendar_element.cpp
    "${public_headers}/ui/calendar_element.h"
    ui/split_button_element.cpp
    "${public_headers}/ui/split_button_element.h")

# 보여 주기만 하는 element다 (글·그림·상태 표시).
luil_add_source_filter(luil_core_files "ui/content"
    ui/glyph_element.cpp
    "${public_headers}/ui/glyph_element.h"
    ui/badge_element.cpp
    "${public_headers}/ui/badge_element.h"
    ui/badge_paint.cpp
    ui/badge_paint.h
    ui/info_bar_element.cpp
    "${public_headers}/ui/info_bar_element.h"
    ui/ink.cpp
    ui/ink_backing.h
    "${public_headers}/ui/ink.h"
    ui/ink_canvas_element.cpp
    "${public_headers}/ui/ink_canvas_element.h"
    ui/severity_paint.cpp
    ui/severity_paint.h
    "${public_headers}/ui/severity.h"
    ui/image_element.cpp
    "${public_headers}/ui/image_element.h"
    "${public_headers}/ui/ui_image.h"
    ui/markdown_element.cpp
    "${public_headers}/ui/markdown_element.h"
    ui/label_element.cpp
    "${public_headers}/ui/label_element.h"
    ui/webview_element.cpp
    "${public_headers}/ui/webview_element.h"
    ui/spinner_element.cpp
    "${public_headers}/ui/spinner_element.h"
    ui/progress_element.cpp
    "${public_headers}/ui/progress_element.h")

# 이미지 파일과 바이트를 픽셀로 읽는다 (Skia 코덱 — png·jpeg·webp·gif, 켜면 avif).
# element가 아니라 값을 만드는 자리라 `ui/content`와 나눈다.
#  - AVIF를 끈 구성은 아무것도 등록하지 않는 파일을 대신 컴파일한다. 등록하는 파일이
#    libavif를 부르는 유일한 자리라, 빠지면 링크할 것도 없다.
if(LUIL_ENABLE_AVIF)
    set(luil_image_codecs_source ui/image_codecs_avif.cpp)
else()
    set(luil_image_codecs_source ui/image_codecs_default.cpp)
endif()
# SVG·Lottie도 같은 규칙이다. 끈 구성은 "지원 안 함"으로 답하는 파일을 컴파일하고, 켠 구성도
# 그 진입점을 부르는 앱만 그 파일과 모듈을 링크한다 (docs/vector-image-design.md).
# 텍스트 모양 잡기는 둘이 함께 부르는 공장이다.
if(LUIL_ENABLE_SVG)
    set(luil_svg_decode_source ui/svg_decode.cpp)
else()
    set(luil_svg_decode_source ui/svg_decode_unsupported.cpp)
endif()
if(LUIL_ENABLE_LOTTIE)
    set(luil_lottie_decode_source ui/lottie_decode.cpp)
else()
    set(luil_lottie_decode_source ui/lottie_decode_unsupported.cpp)
endif()
if(LUIL_ENABLE_TEXT_SHAPING)
    set(luil_text_shaping_source ui/text_shaping_harfbuzz.cpp)
else()
    set(luil_text_shaping_source ui/text_shaping_default.cpp)
endif()
luil_add_source_filter(luil_core_files "ui/image"
    ui/clipboard_image.cpp
    "${public_headers}/ui/clipboard_image.h"
    ui/image_decode.cpp
    "${public_headers}/ui/image_decode.h"
    ui/image_backing.h
    ui/image_resample.cpp
    ui/image_resample.h
    ui/image_source.cpp
    ui/image_source.h
    ui/image_codecs.h
    ui/embedded_images.h
    "${luil_image_codecs_source}"
    "${luil_svg_decode_source}"
    "${luil_lottie_decode_source}"
    ui/text_shaping.h
    "${luil_text_shaping_source}")

# 이미지를 파일 바이트로 짓는다 (png·jpeg·webp). 형식마다 파일이 따로라 앱이 부른 형식의
# 인코더만 링크된다 (docs/image-encode-design.md).
luil_add_source_filter(luil_core_files "ui/image"
    "${public_headers}/ui/image_encode.h"
    ui/image_encode_jpeg.cpp
    ui/image_encode_png.cpp
    ui/image_encode_webp.cpp
    ui/image_pixels.cpp
    ui/image_pixels.h)

# 항목을 늘어놓고 그중 하나를 고르는 element다.
luil_add_source_filter(luil_core_files "ui/lists"
    ui/grouped_list_element.cpp
    "${public_headers}/ui/grouped_list_element.h"
    ui/item_model.cpp
    "${public_headers}/ui/item_model.h"
    ui/list_element.cpp
    "${public_headers}/ui/list_element.h"
    ui/reorder_drop.h
    ui/selection_model.cpp
    "${public_headers}/ui/selection_model.h"
    ui/tab_bar_element.cpp
    "${public_headers}/ui/tab_bar_element.h"
    ui/table_element.cpp
    "${public_headers}/ui/table_element.h"
    ui/lateral_focus.h
    ui/tree_expander.cpp
    ui/tree_expander.h
    ui/virtual_list_element.cpp
    ui/virtual_list_probe.h
    "${public_headers}/ui/virtual_list_element.h")

# 다른 것 위에 떠서 잠깐 사는 element다.
luil_add_source_filter(luil_core_files "ui/overlays"
    ui/dialog_elements.cpp
    "${public_headers}/ui/dialog_elements.h"
    ui/text_button_paint.h
    ui/number_input.cpp
    "${public_headers}/ui/number_input.h"
    ui/color_space.cpp
    "${public_headers}/ui/color_space.h"
    ui/calendar_date.cpp
    "${public_headers}/ui/calendar_date.h"
    ui/command_palette.cpp
    "${public_headers}/ui/command_palette.h"
    ui/text_document.cpp
    "${public_headers}/ui/text_document.h"
    ui/text_link_element.cpp
    ui/text_link_element.h
    ui/text_area_element.cpp
    "${public_headers}/ui/text_area_element.h"
    ui/visible_text_ranges.cpp
    ui/visible_text_ranges.h
    ui/text_span_color.h
    ui/syntax_highlighter.cpp
    "${public_headers}/ui/syntax_highlighter.h"
    ui/rich_text.cpp
    ui/rich_text_html.cpp
    "${public_headers}/ui/rich_text.h"
    ui/rich_text_commands.cpp
    "${public_headers}/ui/rich_text_commands.h"
    ui/commands.cpp
    "${public_headers}/ui/commands.h"
    ui/menu_element.cpp
    "${public_headers}/ui/menu_element.h"
    ui/menu_bar_element.cpp
    "${public_headers}/ui/menu_bar_element.h"
    ui/access_key.h
    ui/ui_element_id_hash.h
    ui/message_box.cpp
    "${public_headers}/ui/message_box.h"
    ui/message_box_element.cpp
    ui/message_box_element.h
    ui/modal_host_element.cpp
    "${public_headers}/ui/modal_host_element.h"
    ui/sheet_host_element.cpp
    "${public_headers}/ui/sheet_host_element.h"
    ui/teaching_tip_element.cpp
    "${public_headers}/ui/teaching_tip_element.h"
    ui/toast_element.cpp
    "${public_headers}/ui/toast_element.h")

# 화면 맨 위의 막대다. 데스크톱은 직접 그리는 창 캡션(치수는 win32의 비클라이언트
# hit test와 나눠 쓴다), 모바일은 앱 바다.
luil_add_source_filter(luil_core_files "ui/caption"
    ui/app_bar_element.cpp
    "${public_headers}/ui/app_bar_element.h"
    ui/caption_element.cpp
    "${public_headers}/ui/caption_element.h"
    "${public_headers}/ui/caption_metrics.h")

# app: 플랫폼을 가리지 않는 앱 계약이다 (스레드 조립, frame, 렌더러 정책, 웹뷰 값).
# 회복할 수 없는 종료(`platform_fail_fast`)와 글꼴 자원은 플랫폼 계층이 정의한다.
luil_add_source_filter(luil_core_files "app"
    host/app_delegate.cpp
    "${public_headers}/app/app_delegate.h"
    host/app_host.cpp
    host/menu_popup.cpp
    "${public_headers}/app/menu_popup.h"
    host/color_picker_popup.cpp
    "${public_headers}/app/color_picker_popup.h"
    host/date_picker_popup.cpp
    "${public_headers}/app/date_picker_popup.h"
    "${public_headers}/app/notification.h"
    "${public_headers}/app/file_dialog.h"
    host/app_call_guard.h
    host/file_dialog_gate.h
    "${public_headers}/app/file_watcher.h"
    "${public_headers}/app/app_host.h"
    "${public_headers}/app/window_values.h"
    "${public_headers}/app/ui_popup.h"
    "${public_headers}/app/ui_window.h"
    "${public_headers}/app/docked_surface.h"
    "${public_headers}/app/device_request.h"
    "${public_headers}/app/background_work.h"
    "${public_headers}/app/ui_frame.h"
    "${public_headers}/app/frame_render.h"
    host/fail_fast.h
    host/renderer_policy.cpp
    "${public_headers}/app/renderer_policy.h"
    "${public_headers}/app/taskbar.h"
    "${public_headers}/app/tray_icon.h"
    "${public_headers}/app/global_hotkey.h"
    "${public_headers}/app/webview.h"
    "${public_headers}/app/window_delegate.h"
    )

# host: 플랫폼 host가 함께 쓰는 순수 계산이다.
# 창도 OS 시계도 모르고 값만 받아 값을 돌려주므로 플랫폼마다 다시 쓰지 않는다
# (한 frame 그리기, 렌더러 실패 물러섬, 터치·펜 접촉 추적, popup·웹뷰 자리 대조,
# 다시 그릴 표면과 timer 계획, GPU fence 대기 예산, 파일 감시의 합치기와 디바운스,
# 작업 표시줄 요청과 적용한 상태의 대조, 직접 그리는 caption의 버튼 자리와 판정,
# 웹뷰 한 frame의 자리와 web message 상한, 창의 표시 모드와 전체 화면의 자리·알릴 배치).
# host/fonts: 글꼴 registry다 (설정된 글꼴, 가족 cache, 글자별 대체, 파일·바이트 로딩).
# OS 글꼴 관리자와 사용자 언어는 플랫폼이 `platform_font_source()`로 공급한다.
luil_add_source_filter(luil_core_files "host/fonts"
    host/font_registry.cpp
    host/font_registry.h
    host/registry_font_resolver.h
    host/font_fallback_scope.cpp
    host/typeface_loading.cpp)

luil_add_source_filter(luil_core_files "host"
    host/cursor_idle.h
    host/fence_wait.h
    host/file_watch_batch.cpp
    host/file_watch_batch.h
    host/focus_request_tracker.cpp
    host/focus_request_tracker.h
    host/frame_render.cpp
    host/frame_state.cpp
    host/frame_state.h
    host/hotkey_sync.cpp
    host/hotkey_sync.h
    host/inspector_overlay.cpp
    host/inspector_overlay.h
    host/key_mapping.cpp
    host/key_mapping.h
    host/notification_queue.cpp
    host/notification_queue.h
    host/pointer_sequence.cpp
    host/composition_overlay.cpp
    host/composition_overlay.h
    host/overlay_input.cpp
    host/overlay_input.h
    host/text_edit_menu.cpp
    host/text_edit_menu.h
    host/pointer_sequence.h
    host/popup_dismiss.cpp
    host/popup_dismiss.h
    host/popup_metrics.cpp
    host/popup_metrics.h
    host/popup_reconcile.cpp
    host/popup_reconcile.h
    host/docked_placement.cpp
    host/docked_placement.h
    host/screen_position.cpp
    host/screen_position.h
    host/skia_renderer.cpp
    host/skia_renderer.h
    host/surface_invalidate.cpp
    host/surface_invalidate.h
    host/taskbar_sync.cpp
    host/taskbar_sync.h
    host/text_input_host.h
    host/tick_wait.h
    host/system_popup.cpp
    host/system_popup.h
    host/tray_sync.cpp
    host/tray_sync.h
    host/ui_request_queue.h
    host/caption_layout.cpp
    host/caption_layout.h
    host/scale_override.cpp
    host/scale_override.h
    host/webview_layout.cpp
    host/webview_layout.h
    host/webview_message_gate.cpp
    host/webview_message_gate.h
    host/webview_origin.cpp
    host/webview_origin.h
    host/webview_rules.cpp
    host/webview_rules.h
    host/window_display_mode.cpp
    host/window_display_mode.h
    )

# 우산 헤더는 플랫폼 조립까지 들이므로 core가 아니라 이쪽에 둔다.
luil_add_source_filter(luil_files "umbrella"
    "${public_headers}/luil.h")

# win32: Win32와 Skia 조립이다.
# 여기 남은 header는 비공개 구현 세부이고, 묶음은 계층 안의 관심사로 나눈다.

# 앱 runtime과 창 하나의 수명, 그리고 한 frame이 나르는 것이다.
# 옛 경로의 app_host·renderer_policy·webview 헤더는 `luil/app/`을 가리키는 별칭이다.
luil_add_source_filter(luil_files "win32/host"
    win32/application_window.h
    win32/application_window_activation.cpp
    win32/application_window_appearance.cpp
    win32/application_window_docks.cpp
    win32/application_window_failures.cpp
    win32/application_window_placement.cpp
    win32/application_window_popups.cpp
    win32/application_window_repaint.cpp
    win32/application_window_requests.cpp
    win32/application_window_secondary.cpp
    win32/application_window_shell.cpp
    win32/application_window_webviews.cpp
    win32/file_dialog.cpp
    win32/file_dialog.h
    "${public_headers}/app/secret_store.h"
    win32/secret_store_win32.cpp
    "${public_headers}/app/platform_services.h"
    win32/command_line.h
    win32/executable_path.cpp
    win32/executable_path.h
    win32/owned_handle.h
    win32/initial_placement.cpp
    win32/initial_placement.h
    win32/instance_message.cpp
    win32/instance_message.h
    win32/platform_services_win32.cpp
    win32/win32_locale.h
    win32/app_identity.cpp
    win32/app_identity.h
    win32/notification_win32.cpp
    win32/notification_win32.h
    win32/toast_payload.cpp
    win32/toast_payload.h
    win32/file_watcher_win32.cpp
    win32/file_watcher_win32.h
    luil/url_scheme.cpp
    win32/error_box.cpp
    win32/error_box.h
    win32/fail_fast.cpp
    "${public_headers}/win32/app_host.h"
    "${public_headers}/win32/renderer_policy.h"
    win32/win32_window.cpp
    "${public_headers}/win32/win32_window.h"
    win32/window_messages.cpp
    win32/window_messages.h
    "${public_headers}/win32/webview.h")

# 작업 표시줄 단추다 (taskbar-design.md). 어떤 호출을 할지는 core의 host/taskbar_sync가 고르고, 여기는
# ITaskbarList3 호출과 창별 아이콘 핸들만 쥔다. 점프 목록(jump-list-design.md)은 ICustomDestinationList로 같은 자리에서 낸다.
# 알림 영역 아이콘(tray-icon-design.md)도 같은 그림 변환을 쓰고, 어떤 호출을 할지는 core의 host/tray_sync가 고른다.
# 전역 단축키(global-hotkey-design.md)는 RegisterHotKey 호출만 여기서 하고, 어떤 호출을 할지는 core의 host/hotkey_sync가 고른다.
luil_add_source_filter(luil_files "win32/taskbar"
    win32/hotkey_win32.cpp
    win32/hotkey_win32.h
    win32/icon_from_image.cpp
    win32/icon_from_image.h
    win32/jump_list.cpp
    win32/jump_list.h
    win32/taskbar_button.cpp
    win32/taskbar_button.h
    win32/tray_icon_win32.cpp
    win32/tray_icon_win32.h)

# Direct3D 렌더러다. 끈 구성은 "없음"을 돌려주는 stub을 대신 컴파일한다 —
# Ganesh를 부르는 파일이 이것 하나라, 빠지면 링커가 Skia의 GPU 코드를 걷어 낸다.
if(LUIL_ENABLE_DIRECT3D)
    set(luil_direct3d_renderer_source win32/direct3d_skia_renderer.cpp)
else()
    set(luil_direct3d_renderer_source win32/direct3d_skia_renderer_stub.cpp)
endif()

# Skia 뒷단 선택과 frame 그리기다 (CPU·Direct3D).
luil_add_source_filter(luil_files "win32/renderer"
    win32/composition_device.cpp
    win32/composition_device.h
    win32/cpu_skia_renderer.cpp
    "${luil_direct3d_renderer_source}"
    win32/renderer_factory.cpp
    win32/skia_renderer.h)

# 웹뷰 host다. 웹뷰를 끈 구성은 같은 인터페이스의 stub을 대신 컴파일한다 —
# 창 계층은 어느 쪽인지 모르고, SDK 헤더를 드는 파일은 실제 host 하나뿐이다.
if(LUIL_ENABLE_WEBVIEW)
    set(luil_webview_host_source win32/webview_host.cpp)
else()
    set(luil_webview_host_source win32/webview_host_stub.cpp)
endif()

# 창 하나가 그리는 표면과 다시 그릴 자리 판정이다.
luil_add_source_filter(luil_files "win32/surface"
    win32/dpi_scale.h
    win32/docked_surface.cpp
    win32/docked_surface.h
    win32/main_surface.cpp
    win32/main_surface.h
    win32/secondary_surface.cpp
    win32/secondary_surface.h
    win32/surface_window_class.cpp
    win32/surface_window_class.h
    win32/system_appearance_win32.cpp
    win32/system_appearance_win32.h
    win32/text_scale.cpp
    win32/text_scale.h
    win32/update_schedule.h
    "${luil_webview_host_source}"
    win32/webview_failure.cpp
    win32/webview_failure.h
    win32/webview_host.h
    win32/window_surface.cpp
    win32/window_surface.h)

# 캡션 표면과 비클라이언트 hit test다. 버튼 자리와 띠 판정은 core의 host/caption_layout이다.
luil_add_source_filter(luil_files "win32/caption"
    win32/caption_surface.cpp
    win32/caption_surface.h
    win32/window_mode.cpp
    win32/window_mode.h)

# 레이어드 주 창이 미룬 배치다 (layered-presentation-design.md).
luil_add_source_filter(luil_files "win32/layered"
    win32/layered_placement.cpp
    win32/layered_placement.h)

# 주 창 배경 효과를 어느 길로 세울지다 (backdrop-design.md).
luil_add_source_filter(luil_files "win32/backdrop"
    win32/backdrop.cpp
    win32/backdrop.h)

# 떠 있는 창의 자리·대조·닫힘이다 (메뉴·드롭다운).
luil_add_source_filter(luil_files "win32/popup"
    win32/popup_surface.cpp
    win32/popup_surface.h)

# 창 밖으로 끌고 나간 항목의 그림이다 (투명한 층 창).
luil_add_source_filter(luil_files "win32/drag"
    win32/drag_ghost_window.cpp
    win32/drag_ghost_window.h)

# OS에서 들어오는 것이다 (포인터·휠 번역, IME, 클립보드, 파일 끌어놓기).
luil_add_source_filter(luil_files "win32/input"
    win32/surface_input.cpp
    win32/surface_input.h
    win32/win32_clipboard.cpp
    win32/win32_clipboard.h
    win32/win32_image_clipboard.cpp
    win32/win32_image_clipboard.h
    win32/drop_data.cpp
    "${public_headers}/win32/drop_data.h"
    win32/win32_drop.cpp
    win32/win32_drop.h
    win32/win32_tsf_input.cpp
    win32/win32_tsf_input.h)

# 글꼴이다. DirectWrite 글꼴 자원과 실행 파일 resource에 박힌 codicon 폰트·고지다.
# cache·설정·대체 규칙은 core의 host/fonts에 있고, 여기는 OS 자원만 공급한다.
luil_add_source_filter(luil_files "win32/fonts"
    win32/embedded_assets.cpp
    win32/embedded_assets.h
    win32/resource_ids.h
    win32/win32_fonts.cpp)

# 보조 기술이 읽는 UIA provider다.
luil_add_source_filter(luil_files "win32/accessibility"
    win32/uia_provider.cpp
    win32/uia_provider.h)

# 계층 안에서 두루 쓰는 것이다 (UTF-8 변환, HRESULT 오류 글).
luil_add_source_filter(luil_files "win32/support"
    win32/utf8.cpp
    win32/utf8.h
    win32/win32_error.cpp
    win32/win32_error.h)

# net: HTTP 요청과 답이다.
# 어휘와 몸 판정은 창도 소켓도 모르는 값·순수 함수라 test가 서버 없이 규약 전부를
# 잠근다. 전송은 OS 백엔드가 맡는다 (net/winhttp).
#  - `win32` 안이 아닌 이유는 그 계층의 정체가 **창**이어서다 (HWND·메시지 루프·
#    COM STA·렌더러·IME 어느 것도 HTTP에 없다). `win32` **위**인 이유는 의존
#    방향이다 — WinHTTP 백엔드가 utf8 변환과 오류 글을 그 계층에서 가져다 쓴다.
#  - 이 묶음은 **플랫폼마다 같다.** 전송만 플랫폼의 것이라(net/winhttp, net/android) 따로 모아
#    아래의 플랫폼 조립이 함께 가져다 쓴다. 플랫폼 블록마다 다시 적으면 새 파일이 한쪽에만 들어간다.
#  - WebSocket client는 전송을 `websocket_transport.h` 뒤에 두므로 몸은 여기에 있다.
#  - SMB client의 실제 구현은 Android의 것이다 (libsmb2). 규칙·연결 장부·DNS 메시지만 공통이고,
#    "지원 안 함"으로 답하는 파일은 구현이 없는 플랫폼이 제 블록에서 더한다.
set(luil_net_files)
luil_add_source_filter(luil_net_files "net"
    net/http_body.cpp
    "${public_headers}/net/http_body.h"
    "${public_headers}/net/http_client.h"
    net/http_media_type.cpp
    "${public_headers}/net/http_media_type.h"
    net/http_message.cpp
    "${public_headers}/net/http_message.h"
    net/http_request_rules.cpp
    net/http_request_rules.h
    net/http_engine_rules.h
    net/http_utf16_text.h
    net/websocket_client.cpp
    net/websocket_transport.h
    "${public_headers}/net/websocket_client.h"
    net/dns_message.cpp
    net/dns_message.h
    "${public_headers}/net/smb_client.h"
    net/smb_name_lookup.cpp
    net/smb_name_lookup.h
    net/smb_pool.cpp
    net/smb_pool.h
    net/smb_rules.cpp
    net/smb_rules.h
    net/socket_no_sigpipe.cpp
    net/socket_no_sigpipe.h)
list(APPEND luil_files ${luil_net_files})
# Windows는 운영체제의 SMB가 있어 `smb_client::create`가 "지원 안 함"으로 답한다.
luil_add_source_filter(luil_files "net"
    net/smb_client_unsupported.cpp)

# net/winhttp: WinHTTP 비동기 세션 위의 `http_client`다.
# URL 가르기, 오류 코드 옮기기, 코드 페이지 변환도 WinHTTP·Win32에 기대므로 여기 있다.
luil_add_source_filter(luil_files "net/winhttp"
    net/winhttp/http_request_context.cpp
    net/winhttp/http_request_context.h
    net/winhttp/http_text_transcode.cpp
    net/winhttp/http_text_transcode.h
    net/winhttp/http_url.cpp
    net/winhttp/http_url.h
    net/winhttp/winhttp_client.cpp
    net/winhttp/winhttp_error.cpp
    net/winhttp/winhttp_error.h
    net/winhttp/winhttp_handle.cpp
    net/winhttp/winhttp_handle.h
    net/winhttp/winhttp_session.cpp
    net/winhttp/winhttp_session.h)

luil_add_source_filter(luil_core_files "ui/layout"
    ui/video_element.cpp
    "${public_headers}/ui/video_element.h"
    ui/pager_element.cpp
    ui/dock_element.cpp
    ui/dock_layout.cpp
    "${public_headers}/ui/pager_element.h"
    "${public_headers}/ui/dock_element.h")
luil_add_source_filter(luil_core_files "ui/controls"
    ui/time_picker_element.cpp
    "${public_headers}/ui/time_picker_element.h")
luil_add_source_filter(luil_core_files "ui/foundation"
    ui/ligature_carets.cpp
    ui/ligature_carets.h)
luil_add_source_filter(luil_files "net/winhttp"
    net/winhttp/websocket_transport.cpp)
luil_add_source_filter(luil_files "win32/media"
    win32/video_frame_player.cpp
    "${public_headers}/win32/video_frame_player.h"
    win32/media_player.cpp
    win32/media_player_events.h
    "${public_headers}/win32/media_player.h")

# 플랫폼을 모르는 층이다 (messaging → text → theme → ui).
# 층 사이의 방향은 디렉터리 구조와 코드 리뷰로 지키고, 플랫폼과의 경계만
# target으로 긋는다.
add_library(luil_core STATIC ${luil_core_files})
if(LUIL_ENABLE_TEXT_SHAPING)
    target_sources(luil_core PRIVATE text/grapheme_skia.cpp)
    target_compile_definitions(luil_core PRIVATE LUIL_GRAPHEME_SKIA LUIL_UI_TEXT_LAYOUT)
endif()
add_library(luil::luil_core ALIAS luil_core)
target_include_directories(luil_core
    PUBLIC
        "$<BUILD_INTERFACE:${LUIL_INCLUDE_DIRECTORY}>"
        "$<BUILD_INTERFACE:${LUIL_GENERATED_INCLUDE_DIRECTORY}>"
        "$<INSTALL_INTERFACE:include>"
    PRIVATE
        "${LUIL_SOURCE_DIRECTORY}"
        "${LUIL_GENERATED_PRIVATE_INCLUDE_DIRECTORY}")
target_link_libraries(luil_core
    PUBLIC
        # 소비자 요건(C++20·/utf-8)만 전파한다.
        # /W4 /WX 같은 내부 규율은 PRIVATE의 luil_options에 있다.
        luil_usage
        # Skia는 imported target이라 export할 수 없다.
        # 빌드 트리에서만 여기서 잇고, 설치본은 package config가
        # 같은 검사(cmake/dependencies/skia.cmake)로 다시 만들어 잇는다.
        "$<BUILD_INTERFACE:luil_skia>"
    PRIVATE
        luil_options)

# 자산 checksum 검증은 빌드마다 한 번 실행한다.
# 별도 target 대신 라이브러리의 빌드 전 단계에 붙여 솔루션 구성 요소를 늘리지 않는다.
# codicon 매핑을 쓰는 것이 core라 이쪽에 붙인다.
add_custom_command(TARGET luil_core PRE_BUILD
    COMMAND "${CMAKE_COMMAND}"
        "-DASSET_DIRECTORY=${LUIL_ASSET_DIRECTORY}"
        -P "${LUIL_CMAKE_DIRECTORY}/verify_codicons.cmake"
    COMMENT "Verifying Codicons checksums"
    VERBATIM)

# core 위의 플랫폼 조립이다. 플랫폼마다 소스가 다르고, 소비자가 링크하는 이름은
# 어디서나 `luil::luil`이다.
if(LUIL_PLATFORM STREQUAL "windows")
    # core 위의 플랫폼 조립이다 (win32 → net).
    # 소비자가 링크하는 이름은 지금처럼 `luil::luil` 하나이고, core는 PUBLIC으로 따라온다.
    add_library(luil STATIC ${luil_files})
    add_library(luil::luil ALIAS luil)
    target_include_directories(luil
        PRIVATE
            "${LUIL_SOURCE_DIRECTORY}"
            "${LUIL_GENERATED_PRIVATE_INCLUDE_DIRECTORY}")
    target_link_libraries(luil
        PUBLIC
            luil_core
            luil_usage
            "$<BUILD_INTERFACE:luil_skia>"
            # JSON 본문 타입이다 (header-only). Skia와 같은 이유로 빌드 트리에서만
            # 여기서 잇고, 설치본은 헤더 사본을 include/에 함께 둔다 (cmake/install.cmake).
            "$<BUILD_INTERFACE:luil_nlohmann_json>"
            # 웹뷰가 붙는 SDK다 (헤더 둘 + 정적 로더). Skia와 같은 이유로 빌드
            # 트리에서만 여기서 잇는다 — 감싸지 않으면 install(EXPORT)가 "export set에
            # 없는 target"으로 세운다. include 경로는 그 target 안에만 있어야 한다:
            # luil에 직접 걸면 **경고 하나 없이** 설치본에 빌드 트리 절대 경로가 박힌다.
            # 웹뷰를 끈 구성에는 그 target이 없다 (LUIL_ENABLE_WEBVIEW).
            "$<$<BOOL:${LUIL_ENABLE_WEBVIEW}>:$<BUILD_INTERFACE:luil_webview2>>"
            # win32 계층이 쓰는 Windows 시스템 라이브러리다.
            # static library라 최종 링크는 소비자 몫이므로 PUBLIC으로 나른다.
            # Skia가 요구하는 것은 cmake/dependencies/skia.cmake에 따로 있다.
            # 비밀 저장소의 자격 증명 관리자 API다 (CredWriteW 등, secret-store-design.md).
            advapi32
            bcrypt
            d3d12
            # Direct3D 제시가 창이 아니라 합성에 붙는다
            # (webview-composition-design.md).
            dcomp
            dwrite
            dwmapi
            dxgi
            gdi32
            imm32
            ole32
            oleaut32
            # OS 알림의 활성화 팩토리와 텍스트 크기(UISettings)를 WinRT로 읽는다.
            runtimeobject
            shell32
            shcore
            uiautomationcore
            user32
            # Windows 미디어와 net 계층의 HTTP/WebSocket이다.
            d3d11
            shlwapi
            mfplat
            wmcodecdspuuid
            mfplay
            mfuuid
            propsys
            winhttp
        PRIVATE
            luil_options)
endif()

# codicon 글꼴을 라이브러리 안에 싣는다. Windows 밖에는 실행 파일 resource가 없다. Android는 앱이 APK assets에,
# macOS·iOS는 앱 번들에 자원을 따로 넣는 단계를 만들지 않으려는 것이다 (docs/android-design.md).
#  - 플랫폼 블록마다 다시 적으면 한쪽만 고치게 된다. 세 블록은 `${luil_codicon_source}`만 소스에 더한다.
if(NOT LUIL_PLATFORM STREQUAL "windows")
    set(luil_codicon_source "${LUIL_GENERATED_DIRECTORY}/codicon_font.cpp")
    add_custom_command(
        OUTPUT "${luil_codicon_source}"
        COMMAND "${CMAKE_COMMAND}"
            "-DINPUT_FILE=${LUIL_ASSET_DIRECTORY}/codicon.ttf"
            "-DOUTPUT_FILE=${luil_codicon_source}"
            "-DSYMBOL=luil_codicon_font"
            -P "${LUIL_CMAKE_DIRECTORY}/embed_binary.cmake"
        DEPENDS
            "${LUIL_ASSET_DIRECTORY}/codicon.ttf"
            "${LUIL_CMAKE_DIRECTORY}/embed_binary.cmake"
        COMMENT "Embedding the Codicons font"
        VERBATIM)
endif()

if(LUIL_PLATFORM STREQUAL "android")
    # android: GameActivity 위의 앱 host다.
    # 이벤트 루프·수명 주기·안전 영역·한 frame 조립, Vulkan·CPU 렌더러, 글꼴 자원과 내장 codicon이다.
    set(luil_android_files)
    luil_add_source_filter(luil_android_files "android"
        "${public_headers}/android/android_app.h"
        android/android_app.cpp
        android/android_assets.cpp
        android/android_clipboard.cpp
        android/android_clipboard.h
        android/android_fonts.cpp
        android/android_fonts.h
        android/android_input.cpp
        android/android_input.h
        android/android_locale.cpp
        android/android_locale.h
        android/android_system_theme.cpp
        android/android_system_theme.h
        android/android_settings.cpp
        android/android_settings.h
        android/android_text_input.cpp
        android/android_text_input.h
        android/android_window_control.cpp
        android/android_window_control.h
        android/popup_dismiss_answer.h
        "${public_headers}/app/secret_store.h"
        android/secret_store_android.cpp
        android/secret_name_rules.h
        "${public_headers}/app/platform_services.h"
        android/atomic_file_rules.h
        android/errno_text.h
        android/platform_services_android.cpp
        android/file_watcher_android.cpp
        luil/url_scheme.cpp
        android/cpu_skia_renderer.cpp
        android/cpu_skia_renderer.h
        android/device_request.cpp
        android/device_request.h
        android/fail_fast.cpp
        android/main_thread.cpp
        android/main_thread.h
        "${public_headers}/app/notification.h"
        android/notification_android.cpp
        android/notification_icon.cpp
        android/notification_icon.h
        android/notification_intent.cpp
        android/notification_intent.h
        android/runtime_failure_queue.cpp
        android/runtime_failure_queue.h
        android/vulkan_device.cpp
        android/vulkan_device.h
        android/vulkan_memory_allocator.h
        android/vulkan_skia_renderer.cpp
        android/vulkan_skia_renderer.h
        "${luil_codicon_source}")

    # net: HTTP 값과 JNI의 HttpURLConnection 위에 선 `http_client`다.
    # JavaVM은 앱 host가 시작할 때 적는다 (android/java_vm.h). charset은 utf-8과 utf-16만 옮긴다.
    #  - 값·규칙·WebSocket client의 몸은 플랫폼 공통 묶음이다 (위의 luil_net_files).
    list(APPEND luil_android_files ${luil_net_files})
    luil_add_source_filter(luil_android_files "net"
        android/java_vm.cpp
        android/java_vm.h
        net/android/websocket_transport.cpp
        net/android/android_http_client.cpp
        net/android/android_text_transcode.cpp)
    # SMB client다. LUIL_ENABLE_SMB를 켠 구성은 libsmb2(따로 싼 libsmb2.so) 위에 서고, 끈 구성은 "지원 안 함"으로 답한다.
    if(LUIL_ENABLE_SMB)
        luil_add_source_filter(luil_android_files "net" net/mdns_query.cpp net/mdns_query.h net/smb_client_libsmb2.cpp)
    else()
        luil_add_source_filter(luil_android_files "net" net/smb_client_unsupported.cpp)
    endif()
    add_library(luil STATIC ${luil_android_files})
    add_library(luil::luil ALIAS luil)
    target_include_directories(luil
        PRIVATE
            "${LUIL_SOURCE_DIRECTORY}")
    target_link_libraries(luil
        PUBLIC
            luil_core
            luil_usage
            "$<BUILD_INTERFACE:luil_skia>"
            # HTTP 값 헤더가 JSON 타입을 쓴다.
            "$<BUILD_INTERFACE:luil_nlohmann_json>"
            # 앱 host가 GameActivity의 native_app_glue 위에 선다.
            # JNI 진입점을 붙잡는 링크 옵션도 이 target이 함께 나른다.
            "$<BUILD_INTERFACE:luil_game_activity>"
            android
            log
        PRIVATE
            luil_options)
    # GameActivity가 메인 thread에서 부르는 생성 함수를 luil이 먼저 받는다 (android/main_thread.h).
    # GameActivity의 Java 쪽은 이름을 바꿀 길을 주지 않아 링크에서 돌린다.
    target_link_options(luil INTERFACE "LINKER:--wrap=GameActivity_onCreate")
    if(LUIL_ENABLE_SMB)
        target_link_libraries(luil PRIVATE luil_smb2)
    endif()
endif()

if(LUIL_PLATFORM STREQUAL "macos")
    # macos: AppKit 위의 앱 host다.
    # 창 하나·popup overlay·입력과 입력기·Metal과 CPU 렌더러·웹뷰(WKWebView), CoreText 글꼴과 내장 codicon, 플랫폼 도구다.
    # OS 알림은 UserNotifications이고 앱 번들에서만 선다 (macos/notification_macos.mm).
    #  - 전역 단축키는 Carbon `RegisterEventHotKey`로 건다 (macos/hotkey_macos.mm). 어떤 호출을 할지는 core의 host/hotkey_sync가 고른다.
    #  - Dock 타일·메뉴(macos/dock_macos.mm)는 작업 표시줄 요청의 macOS 갈래다. 무엇을 낼지는 core의 host/taskbar_sync가 고른다.
    #  - 비밀 저장소는 Keychain의 일반 암호 항목이다 (macos/secret_store_macos.mm).
    #  - 파일 감시는 감시마다 FSEvents stream 하나다 (macos/file_watcher_macos.mm).
    #  - 단일 인스턴스는 사용자 임시 폴더의 flock, 인자 넘기기는 그 옆의 Unix 소켓이다 (macos/single_instance_macos.mm).
    #  - 동영상은 AVFoundation이다. 네이티브 표면은 AVPlayerLayer(macos/media_player_macos.mm), 장 복사는
    #    AVPlayerItemVideoOutput(macos/video_frame_player_macos.mm)이고, 공개 헤더는 Windows와 같은 win32/ 헤더다.
    #  - VoiceOver의 창구는 표면마다 NSAccessibilityElement 다리 하나다 (macos/accessibility_macos.mm). 역할 표·값·알림 대조는
    #    AppKit을 모르는 macos/accessibility_mapping.cpp가 하고 core test로 돈다.
    set(luil_macos_files)
    luil_add_source_filter(luil_macos_files "macos"
        "${public_headers}/macos/macos_app.h"
        macos/macos_app.mm
        macos/macos_assets.cpp
        macos/macos_fonts.cpp
        macos/macos_input.cpp
        macos/macos_input.h
        macos/menu_rules.cpp
        macos/menu_rules.h
        macos/app_menu_macos.h
        macos/app_menu_macos.mm
        macos/ime_document.cpp
        macos/ime_document.h
        macos/focused_text.h
        macos/secret_keyboard.h
        macos/secret_keyboard.mm
        macos/clipboard_picture.h
        macos/macos_clipboard.h
        macos/macos_clipboard.mm
        macos/surface_capture.h
        macos/surface_capture.cpp
        macos/tray_icon_macos.h
        macos/tray_icon_macos.mm
        macos/macos_text.h
        macos/paste_text.h
        macos/reentry_gate.h
        macos/runtime_failures.h
        macos/cpu_skia_renderer.h
        macos/cpu_skia_renderer.mm
        macos/content_container.h
        macos/content_container.mm
        macos/dock_macos.h
        macos/dock_macos.mm
        macos/dock_plan.cpp
        macos/dock_plan.h
        macos/file_dialog_filters.h
        macos/file_dialog_macos.h
        macos/file_dialog_macos.mm
        macos/frame_capture.h
        macos/hotkey_macos.h
        macos/hotkey_macos.mm
        macos/metal_skia_renderer.h
        macos/metal_skia_renderer.mm
        macos/desktop_compat.cpp
        "${public_headers}/win32/drop_data.h"
        macos/drag_format_rules.h
        macos/drop_data_macos.mm
        macos/input_script.h
        "${public_headers}/app/webview.h"
        macos/webview_host.h
        macos/webview_host.mm
        macos/webview_post.h
        macos/webview_post.cpp
        macos/window_rules.cpp
        macos/window_rules.h
        "${public_headers}/app/platform_services.h"
        macos/platform_services_macos.mm
        macos/instance_message.cpp
        macos/instance_message.h
        macos/single_instance_macos.mm
        macos/single_instance_receiver.h
        luil/url_scheme.cpp
        "${public_headers}/app/secret_store.h"
        macos/secret_store_macos.mm
        macos/file_name_match.h
        macos/file_watcher_hooks.h
        macos/file_watcher_macos.mm
        "${public_headers}/app/notification.h"
        macos/notification_center.h
        macos/notification_macos.mm
        macos/notification_rules.cpp
        macos/notification_rules.h
        "${public_headers}/win32/media_player.h"
        "${public_headers}/win32/video_frame_player.h"
        macos/media_rules.cpp
        macos/media_rules.h
        macos/media_player_macos.mm
        macos/video_frame_player_macos.mm
        macos/accessibility_macos.h
        macos/accessibility_macos.mm
        macos/accessibility_mapping.cpp
        macos/accessibility_mapping.h
        "${luil_codicon_source}")
    # net: HTTP 값과 NSURLSession 위에 선 `http_client`, NSURLSessionWebSocketTask 위의 WebSocket 전송이다.
    # charset은 utf-16을 손으로, 나머지는 CoreFoundation의 표로 옮긴다.
    #  - 값·규칙·WebSocket client의 몸은 플랫폼 공통 묶음이다 (위의 luil_net_files).
    list(APPEND luil_macos_files ${luil_net_files})
    luil_add_source_filter(luil_macos_files "net"
        net/macos/macos_http_client.mm
        net/macos/macos_text_transcode.cpp
        net/macos/websocket_transport.mm
        net/smb_client_unsupported.cpp)
    # 환경 변수로 모는 개발용 길(frame 갈무리, 입력 대본)은 켠 구성에만 넣는다. 끈 구성은 헤더의 빈 대역이 대신한다.
    if(LUIL_ENABLE_APPLE_DEVELOPMENT_HOOKS)
        luil_add_source_filter(luil_macos_files "macos" macos/frame_capture.mm macos/input_script.mm)
    endif()
    add_library(luil STATIC ${luil_macos_files})
    add_library(luil::luil ALIAS luil)
    target_include_directories(luil
        PRIVATE
            "${LUIL_SOURCE_DIRECTORY}"
            "${LUIL_GENERATED_PRIVATE_INCLUDE_DIRECTORY}")
    if(LUIL_ENABLE_APPLE_DEVELOPMENT_HOOKS)
        target_compile_definitions(luil PRIVATE LUIL_ENABLE_APPLE_DEVELOPMENT_HOOKS)
    endif()
    # Objective-C++ 소스는 ARC로 컴파일한다. 창·view·시계의 수명을 손으로 세지 않는다.
    target_compile_options(luil PRIVATE "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")
    target_link_libraries(luil
        PUBLIC
            luil_core
            luil_usage
            "$<BUILD_INTERFACE:luil_skia>"
            "$<BUILD_INTERFACE:luil_nlohmann_json>"
            "-framework AppKit"
            "-framework QuartzCore"
            "-framework Foundation"
            "-framework CoreFoundation"
            "-framework CoreGraphics"
            "-framework ImageIO"
            "-framework WebKit"
            "-framework Metal"
            "-framework UniformTypeIdentifiers"
            "-framework UserNotifications"
            "-framework Carbon"
            "-framework Security"
            "-framework CoreServices"
            "-framework AVFoundation"
            "-framework CoreMedia"
            "-framework CoreVideo"
        PRIVATE
            luil_options)
endif()

if(LUIL_PLATFORM STREQUAL "ios")
    # ios: UIKit 위의 앱 host다 (iPhone·iPad). 장면 하나의 창·popup overlay·터치와 Apple Pencil·하드웨어 키보드·입력기(UITextInput),
    # 웹뷰(WKWebView)·VoiceOver(UIAccessibility)·문서 선택기·붙여넣기 판(UIPasteboard)이다.
    #  - AppKit을 모르는 macOS 파일을 그대로 쓴다: Metal·CPU 렌더러, CoreText 글꼴, 갈무리, Keychain 비밀 저장소, UserNotifications
    #    알림, AVFoundation 장 복사, 플랫폼 도구, NSURLSession 네트워크다. iOS가 다른 곳은 그 파일 안에서 `TARGET_OS_IPHONE`으로 가른다.
    #  - 하드웨어 키의 이름·단축키는 macOS 변환(macos/macos_input.cpp)이다. iOS의 HID 자리를 Carbon 가상 키로 옮겨 넘긴다.
    #  - 입력기 연결은 Android의 그림자 문서(android/android_text_input.cpp)다. 둘 다 UTF-16 index로 IME와 주고받는다.
    #  - 파일 감시는 FSEvents가 없어 kqueue다 (ios/file_watcher_ios.cpp). 단일 인스턴스는 늘 첫째다 (Android와 같다).
    #  - VoiceOver의 역할 표·값·알림 대조는 macOS와 같은 macos/accessibility_mapping.cpp다.
    set(luil_ios_files)
    luil_add_source_filter(luil_ios_files "ios"
        "${public_headers}/ios/ios_app.h"
        ios/ios_app.mm
        ios/app_call_guard.h
        ios/ios_input.cpp
        ios/ios_input.h
        ios/ios_clipboard.h
        ios/ios_clipboard.mm
        macos/clipboard_picture.h
        ios/file_dialog_ios.h
        ios/file_dialog_ios.mm
        ios/webview_host_ios.h
        ios/webview_host_ios.mm
        ios/accessibility_ios.h
        ios/accessibility_ios.mm
        ios/file_watcher_ios.cpp
        macos/file_name_match.h
        macos/file_watcher_hooks.h
        ios/single_instance_ios.cpp
        android/android_text_input.cpp
        android/android_text_input.h
        "${public_headers}/app/webview.h"
        "${public_headers}/app/platform_services.h"
        "${public_headers}/app/secret_store.h"
        "${public_headers}/app/notification.h"
        "${public_headers}/win32/video_frame_player.h"
        luil/url_scheme.cpp
        "${luil_codicon_source}")
    luil_add_source_filter(luil_ios_files "macos"
        macos/macos_assets.cpp
        macos/macos_fonts.cpp
        macos/macos_input.cpp
        macos/macos_input.h
        macos/macos_text.h
        macos/focused_text.h
        macos/ime_document.h
        macos/paste_text.h
        macos/runtime_failures.h
        macos/surface_capture.h
        macos/surface_capture.cpp
        macos/cpu_skia_renderer.h
        macos/cpu_skia_renderer.mm
        macos/metal_skia_renderer.h
        macos/metal_skia_renderer.mm
        macos/frame_capture.h
        macos/desktop_compat.cpp
        macos/platform_services_macos.mm
        macos/secret_store_macos.mm
        macos/notification_center.h
        macos/notification_macos.mm
        macos/notification_rules.cpp
        macos/notification_rules.h
        macos/media_rules.cpp
        macos/media_rules.h
        macos/video_frame_player_macos.mm
        macos/accessibility_mapping.cpp
        macos/accessibility_mapping.h
        macos/webview_post.h
        macos/webview_post.cpp)
    # net: macOS와 같은 NSURLSession 위의 `http_client`와 WebSocket 전송이다.
    #  - SMB client는 LUIL_ENABLE_SMB를 켠 구성이 libsmb2(따로 싼 libsmb2.framework) 위에 세우고, 끈 구성은 "지원 안 함"으로 답한다.
    list(APPEND luil_ios_files ${luil_net_files})
    luil_add_source_filter(luil_ios_files "net"
        net/macos/macos_http_client.mm
        net/macos/macos_text_transcode.cpp
        net/macos/websocket_transport.mm)
    if(LUIL_ENABLE_SMB)
        # 같은 네트워크의 서버 찾기와 `.local` 이름 풀기는 직접 mDNS(net/mdns_query.cpp)가 아니라 시스템 DNS-SD로 한다.
        # iOS는 앱의 직접 멀티캐스트를 막는다.
        luil_add_source_filter(luil_ios_files "net" net/smb_client_libsmb2.cpp net/ios/dns_sd_query.cpp net/ios/dns_sd_query.h)
    else()
        luil_add_source_filter(luil_ios_files "net" net/smb_client_unsupported.cpp)
    endif()
    # 환경 변수로 모는 frame 갈무리는 켠 구성에만 넣는다 (macOS와 같다).
    if(LUIL_ENABLE_APPLE_DEVELOPMENT_HOOKS)
        luil_add_source_filter(luil_ios_files "macos" macos/frame_capture.mm)
    endif()
    add_library(luil STATIC ${luil_ios_files})
    add_library(luil::luil ALIAS luil)
    target_include_directories(luil
        PRIVATE
            "${LUIL_SOURCE_DIRECTORY}"
            "${LUIL_GENERATED_PRIVATE_INCLUDE_DIRECTORY}")
    if(LUIL_ENABLE_APPLE_DEVELOPMENT_HOOKS)
        target_compile_definitions(luil PRIVATE LUIL_ENABLE_APPLE_DEVELOPMENT_HOOKS)
    endif()
    # Objective-C++ 소스는 ARC로 컴파일한다 (macOS와 같다).
    target_compile_options(luil PRIVATE "$<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>")
    target_link_libraries(luil
        PUBLIC
            luil_core
            luil_usage
            "$<BUILD_INTERFACE:luil_skia>"
            "$<BUILD_INTERFACE:luil_nlohmann_json>"
            "-framework UIKit"
            "-framework CoreHaptics"
            "-framework QuartzCore"
            "-framework Foundation"
            "-framework CoreFoundation"
            "-framework CoreGraphics"
            "-framework CoreText"
            "-framework ImageIO"
            "-framework WebKit"
            "-framework Metal"
            "-framework UniformTypeIdentifiers"
            "-framework UserNotifications"
            "-framework Security"
            "-framework AVFoundation"
            "-framework CoreMedia"
            "-framework CoreVideo"
        PRIVATE
            luil_options)
    if(LUIL_ENABLE_SMB)
        target_link_libraries(luil PRIVATE luil_smb2)
    endif()
endif()

# Visual Studio는 한 target의 C와 C++에 같은 경고 수준을 쓴다.
# 외부 C 소스만 따로 컴파일하고 객체는 기존 core 정적 라이브러리에 담는다.
add_library(luil_md4c OBJECT
    "${LUIL_THIRD_PARTY_DIRECTORY}/md4c/md4c.c"
    "${LUIL_THIRD_PARTY_DIRECTORY}/md4c/entity.c")
target_compile_options(luil_md4c PRIVATE
    $<$<C_COMPILER_ID:MSVC>:/W0>
    $<$<C_COMPILER_ID:Clang,AppleClang>:-w>)
luil_set_ide_folder("Libraries" luil_md4c)
target_sources(luil_core PRIVATE $<TARGET_OBJECTS:luil_md4c>)
target_include_directories(luil_core SYSTEM PRIVATE "${LUIL_THIRD_PARTY_DIRECTORY}/md4c")

# 원본의 줄 끝을 유지한 채 고정 릴리스의 체크섬을 확인한다.
file(READ "${LUIL_THIRD_PARTY_DIRECTORY}/md4c/version.json" md4c_manifest)
string(JSON md4c_file_count LENGTH "${md4c_manifest}" files)
math(EXPR md4c_last_file "${md4c_file_count} - 1")
foreach(index RANGE ${md4c_last_file})
    string(JSON md4c_file GET "${md4c_manifest}" files ${index} name)
    string(JSON md4c_expected GET "${md4c_manifest}" files ${index} sha256)
    file(SHA256 "${LUIL_THIRD_PARTY_DIRECTORY}/md4c/${md4c_file}" md4c_actual)
    if(NOT md4c_actual STREQUAL md4c_expected)
        message(FATAL_ERROR "MD4C checksum mismatch: ${md4c_file}")
    endif()
endforeach()

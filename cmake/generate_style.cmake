# 스타일 정의(assets/style.json)를 C++ 상수(`luil::generated::default_style`)로 바꾼다.
# 두 테마의 중립 색, accent tone, 치수가 한 파일에 있다 — `ui_style` 하나가 곧 그 파일이다.
#
# 생성물은 `ui_style`의 지정 초기화라 키가 하나라도 빠지거나 낯선 키가 있으면 여기서
# 막는다. 색은 `#rrggbb` 또는 `#rrggbbaa`다 — 중립 색에는 알파가 실린 역할
# (구분선·보조 글자)이 있어 accent 카탈로그와 달리 알파를 받는다.
if(NOT DEFINED INPUT_FILE OR NOT DEFINED OUTPUT_FILE)
    message(FATAL_ERROR "INPUT_FILE and OUTPUT_FILE are required.")
endif()
file(READ "${INPUT_FILE}" style_json)
string(JSON root_type ERROR_VARIABLE type_error TYPE "${style_json}")
if(type_error OR NOT root_type STREQUAL "OBJECT")
    message(FATAL_ERROR "The style file must be a JSON object: ${INPUT_FILE}\n${type_error}")
endif()

# 객체의 키가 기대한 목록과 정확히 같은지 본다.
# 낯선 키는 오타일 가능성이 커서 조용히 지나가면 "바꿨는데 안 바뀐다"가 된다.
#  - 넷째 인자부터는 빠져도 되는 키다. 낯선 키 검사에는 들지만 없어도 막지 않는다.
function(luil_style_expect_keys object_json path expected_keys)
    set(known_keys ${expected_keys} ${ARGN})
    string(JSON count LENGTH "${object_json}")
    set(seen "")
    if(count GREATER 0)
        math(EXPR last "${count} - 1")
        foreach(index RANGE 0 ${last})
            string(JSON key MEMBER "${object_json}" ${index})
            if(NOT key IN_LIST known_keys)
                message(FATAL_ERROR "Unknown key in ${path}: ${key}")
            endif()
            list(APPEND seen "${key}")
        endforeach()
    endif()
    foreach(key IN LISTS expected_keys)
        if(NOT key IN_LIST seen)
            message(FATAL_ERROR "Missing key in ${path}: ${key}")
        endif()
    endforeach()
endfunction()

# `#rrggbb`·`#rrggbbaa`를 ARGB 상수로 바꾼다. 알파를 생략하면 불투명이다.
function(luil_style_color output_variable path color_text)
    if(color_text MATCHES "^#([0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F])$")
        set(rgb "${CMAKE_MATCH_1}")
        set(alpha "FF")
    elseif(color_text MATCHES "^#([0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F][0-9a-fA-F])([0-9a-fA-F][0-9a-fA-F])$")
        set(rgb "${CMAKE_MATCH_1}")
        set(alpha "${CMAKE_MATCH_2}")
    else()
        message(FATAL_ERROR "Invalid color at ${path}: ${color_text} (expected #rrggbb or #rrggbbaa)")
    endif()
    string(TOUPPER "${alpha}${rgb}" digits)
    set(${output_variable} "0x${digits}u" PARENT_SCOPE)
endfunction()

# 0 이상의 실수를 float 리터럴로 바꾼다.
function(luil_style_number output_variable path number_text minimum maximum)
    if(NOT number_text MATCHES "^[0-9]+(\\.[0-9]+)?$")
        message(FATAL_ERROR "Invalid number at ${path}: ${number_text}")
    endif()
    if(number_text LESS minimum OR number_text GREATER maximum)
        message(FATAL_ERROR "Number out of range at ${path}: ${number_text} (expected ${minimum}..${maximum})")
    endif()
    if(number_text MATCHES "\\.")
        set(${output_variable} "${number_text}f" PARENT_SCOPE)
    else()
        set(${output_variable} "${number_text}.0f" PARENT_SCOPE)
    endif()
endfunction()

# JSON 키와 C++ 필드의 짝이다. 순서가 곧 지정 초기화의 순서라 struct 선언과 같아야 한다.
set(caption_fields
    "background|background"
    "foreground|foreground"
    "buttonHoverBackground|button_hover_background"
    "buttonHoverForeground|button_hover_foreground"
    "closeButtonHoverBackground|close_button_hover_background"
    "closeButtonHoverForeground|close_button_hover_foreground")
# 빠지면 적지 않는 caption 역할이다. `neutral_composed_fields`와 같은 규칙이고 struct에서는 `caption_fields`의 뒤에 선다.
set(caption_composed_fields
    "inactiveForeground|inactive_foreground")
set(neutral_fields
    "windowBackground|window_background"
    "surfaceBackground|surface_background"
    "primaryForeground|primary_foreground"
    "secondaryForeground|secondary_foreground"
    "disabledForeground|disabled_foreground"
    "divider|divider"
    "inputBackground|input_background"
    "inputBorder|input_border"
    "controlBorder|control_border"
    "groupBorder|group_border"
    "warningAccent|warning_accent"
    "errorAccent|error_accent"
    "buttonHoverBackground|button_hover_background"
    "buttonHoverForeground|button_hover_foreground"
    "buttonPressedBackground|button_pressed_background"
    "tooltipBackground|tooltip_background"
    "tooltipBorder|tooltip_border"
    "contentShadow|content_shadow"
    "noticeBackground|notice_background")
# 나중에 생긴 중립 역할이다. 앱이 LUIL_STYLE로 준 옛 JSON이 그대로 빌드되어야 하므로 빠져도 된다.
#  - 짝은 `key|field|대신할 key`다. 빠지면 같은 테마의 그 key 값을 쓴다 — 옛 JSON은 역할이 갈리기 전과 같은 색으로 그린다.
#  - struct에서는 `neutral_fields`의 뒤, `caption`의 앞에 이 순서로 선다.
set(neutral_optional_fields
    "raisedBackground|raised_background|noticeBackground"
    "thumbBackground|thumb_background|buttonPressedBackground"
    "backdropBackground|backdrop_background|windowBackground"
    # 구문 색이다. 옛 JSON은 본문색으로 그려 구문 색 없이 읽힌다.
    "syntaxKeyword|syntax_keyword|primaryForeground"
    "syntaxString|syntax_string|primaryForeground"
    "syntaxComment|syntax_comment|primaryForeground"
    "syntaxNumber|syntax_number|primaryForeground"
    "syntaxType|syntax_type|primaryForeground"
    "syntaxFunction|syntax_function|primaryForeground")
# 빠지면 적지 않는 중립 역할이다. 값은 struct의 0으로 남고 팔레트 합성이 물러설 색을 정한다 —
# 손으로 채운 `ui_style`도 같은 규칙을 따른다. struct에서는 위의 뒤, `caption`의 앞에 이 순서로 선다.
set(neutral_composed_fields
    "placeholderForeground|placeholder_foreground"
    "successAccent|success_accent")
set(tone_fields
    "pressed|pressed"
    "softButton|soft_button"
    "softButtonHover|soft_button_hover"
    "activeToggle|active_toggle"
    "selection|selection"
    "rowSelection|row_selection"
    "dropTarget|drop_target"
    "dangerButton|danger_button"
    "dangerButtonHover|danger_button_hover"
    "dangerButtonPressed|danger_button_pressed")
# 빠져도 되는 tone이다. 빠진 칸은 `accent_tones`의 기본값이다. struct에서는 `tone_fields`의 뒤에 이 순서로 선다.
set(tone_optional_fields
    "documentChange|document_change"
    "documentSearch|document_search")
set(metric_fields
    "bodyFontSize|body_font_size"
    "smallFontSize|small_font_size"
    "controlCornerRadius|control_corner_radius"
    "rowCornerRadius|row_corner_radius")

function(luil_style_keys_of output_variable field_pairs)
    set(keys "")
    foreach(pair IN LISTS field_pairs)
        string(REGEX REPLACE "\\|.*$" "" key "${pair}")
        list(APPEND keys "${key}")
    endforeach()
    set(${output_variable} "${keys}" PARENT_SCOPE)
endfunction()

# 짝은 `key|field`다 — `;`로 가르면 CMake 리스트가 짝을 두 원소로 풀어 버린다.
function(luil_style_split_pair pair key_variable field_variable)
    string(REGEX REPLACE "\\|.*$" "" key "${pair}")
    string(REGEX REPLACE "^.*\\|" "" field "${pair}")
    set(${key_variable} "${key}" PARENT_SCOPE)
    set(${field_variable} "${field}" PARENT_SCOPE)
endfunction()

# 한 테마의 중립 색을 `neutral_color_palette` 지정 초기화로 적는다.
function(luil_style_neutral output_variable theme_key)
    string(JSON theme_json ERROR_VARIABLE theme_error GET "${style_json}" "${theme_key}")
    if(theme_error)
        message(FATAL_ERROR "The style file has no ${theme_key} palette: ${theme_error}")
    endif()
    luil_style_keys_of(neutral_keys "${neutral_fields}")
    list(APPEND neutral_keys "caption")
    luil_style_keys_of(optional_keys "${neutral_optional_fields}")
    luil_style_keys_of(composed_keys "${neutral_composed_fields}")
    luil_style_expect_keys("${theme_json}" "${theme_key}" "${neutral_keys}" ${optional_keys} ${composed_keys})

    set(text "        .${theme_key} = {\n")
    foreach(pair IN LISTS neutral_fields)
        luil_style_split_pair("${pair}" key field)
        string(JSON color_text GET "${theme_json}" "${key}")
        luil_style_color(color "${theme_key}.${key}" "${color_text}")
        string(APPEND text "            .${field} = ${color},\n")
    endforeach()
    foreach(spec IN LISTS neutral_optional_fields)
        string(REPLACE "|" ";" parts "${spec}")
        list(GET parts 0 key)
        list(GET parts 1 field)
        list(GET parts 2 fallback_key)
        string(JSON color_text ERROR_VARIABLE absent GET "${theme_json}" "${key}")
        if(absent)
            set(key "${fallback_key}")
            string(JSON color_text GET "${theme_json}" "${key}")
        endif()
        luil_style_color(color "${theme_key}.${key}" "${color_text}")
        string(APPEND text "            .${field} = ${color},\n")
    endforeach()
    foreach(pair IN LISTS neutral_composed_fields)
        luil_style_split_pair("${pair}" key field)
        string(JSON color_text ERROR_VARIABLE absent GET "${theme_json}" "${key}")
        if(absent)
            continue()
        endif()
        luil_style_color(color "${theme_key}.${key}" "${color_text}")
        string(APPEND text "            .${field} = ${color},\n")
    endforeach()

    string(JSON caption_json GET "${theme_json}" "caption")
    luil_style_keys_of(caption_keys "${caption_fields}")
    luil_style_keys_of(caption_optional_keys "${caption_composed_fields}")
    luil_style_expect_keys("${caption_json}" "${theme_key}.caption" "${caption_keys}" ${caption_optional_keys})
    string(APPEND text "            .caption = {\n")
    foreach(pair IN LISTS caption_fields caption_composed_fields)
        luil_style_split_pair("${pair}" key field)
        string(JSON color_text ERROR_VARIABLE absent GET "${caption_json}" "${key}")
        if(absent)
            # 필수 칸은 위의 키 검사가 이미 지켰다. 여기서 없는 것은 선택 칸뿐이다.
            continue()
        endif()
        luil_style_color(color "${theme_key}.caption.${key}" "${color_text}")
        string(APPEND text "                .${field} = ${color},\n")
    endforeach()
    string(APPEND text "            },\n        },\n")
    set(${output_variable} "${text}" PARENT_SCOPE)
endfunction()

# 숫자 객체(tones·metrics)를 지정 초기화로 적는다.
#  - `optional_pairs`는 빠져도 되는 숫자 칸이다. 있으면 `field_pairs` 뒤에 적고, 없으면 struct의 기본값이다.
#  - 일곱째 인자부터는 숫자가 아닌, 빠져도 되는 칸이다 (metrics의 `fontWeights`). 낯선 키 검사만 통과시키고 따로 적는다.
function(luil_style_numbers output_variable object_key field_pairs optional_pairs minimum maximum)
    string(JSON object_json ERROR_VARIABLE object_error GET "${style_json}" "${object_key}")
    if(object_error)
        message(FATAL_ERROR "The style file has no ${object_key} object: ${object_error}")
    endif()
    luil_style_keys_of(keys "${field_pairs}")
    luil_style_keys_of(optional_keys "${optional_pairs}")
    luil_style_expect_keys("${object_json}" "${object_key}" "${keys}" ${optional_keys} ${ARGN})
    set(text "        .${object_key} = {\n")
    foreach(pair IN LISTS field_pairs optional_pairs)
        luil_style_split_pair("${pair}" key field)
        # GET은 문자열 "0.5"와 숫자 0.5를 같은 글로 돌려주므로 형을 따로 본다.
        string(JSON number_type ERROR_VARIABLE absent TYPE "${object_json}" "${key}")
        if(absent)
            # 필수 칸은 위의 키 검사가 이미 지켰다. 여기서 없는 것은 선택 칸뿐이다.
            continue()
        endif()
        if(NOT number_type STREQUAL "NUMBER")
            message(FATAL_ERROR "Expected a number at ${object_key}.${key}, got ${number_type}")
        endif()
        string(JSON number_text GET "${object_json}" "${key}")
        luil_style_number(number "${object_key}.${key}" "${number_text}" ${minimum} ${maximum})
        string(APPEND text "            .${field} = ${number},\n")
    endforeach()
    string(APPEND text "        },\n")
    set(${output_variable} "${text}" PARENT_SCOPE)
endfunction()

# 컴포넌트 스타일(`tabBar`·`popup`·`text`)은 **빠져도 된다** — 앱이 LUIL_STYLE로 준 옛 JSON이 그대로 빌드되어야 하고,
# 빠진 칸은 struct의 기본값(처음부터의 모양)이다. 낯선 키와 모르는 값은 여기서도 막는다.
#  - 짝은 `key|field|enum type|허용 값들`이고 허용 값은 `,`로 적는다. JSON 값은 camelCase, C++ 값은 snake_case다.
set(palette_roles "windowBackground,surfaceBackground,inputBackground,tooltipBackground,noticeBackground,captionBackground,buttonHoverBackground,accentSoft")
set(tab_bar_fields
    "variant|variant|tab_bar_variant|underline,connected,flat"
    "closeVisibility|close_visibility|tab_close_visibility|always,selectedOrHovered"
    "indicatorPlacement|indicator_placement|tab_indicator_placement|iconCorner,closeSlot"
    "barBackground|bar_background|palette_role|${palette_roles}"
    "selectedBackground|selected_background|palette_role|${palette_roles}")
set(popup_fields
    "corner|corner|popup_corner|system,round,roundSmall,square")
set(text_fields
    "lineBreak|line_break|single_line_break|space,symbol,paragraphs")
# `metrics.fontWeights`다 (`ui_font_weights`). 값은 굵기의 이름이고 빠진 칸은 struct의 기본값이다.
set(font_weight_names "thin,extraLight,light,regular,medium,semibold,bold,extraBold,black")
set(font_weight_fields
    "bodyText|body_text|font_weight|${font_weight_names}"
    "smallText|small_text|font_weight|${font_weight_names}"
    "buttonText|button_text|font_weight|${font_weight_names}"
    "selectedTab|selected_tab|font_weight|${font_weight_names}"
    "selectedChoice|selected_choice|font_weight|${font_weight_names}"
    "title|title|font_weight|${font_weight_names}")

# `metrics.controls`다 (`ui_control_sizes`). 짝은 `key|field|최솟값`이다. 간격과 최소 누름 자리는 0이 뜻을 갖고, 나머지는
# 크기라 1보다 작을 수 없다.
set(control_size_fields
    "controlHeight|control_height|1"
    "choiceHeight|choice_height|1"
    "rowHeight|row_height|1"
    "headerHeight|header_height|1"
    "menuItemHeight|menu_item_height|1"
    "sliderRowHeight|slider_row_height|1"
    "checkSize|check_size|1"
    "switchWidth|switch_width|1"
    "switchHeight|switch_height|1"
    "knobSize|knob_size|1"
    "inputClearSize|input_clear_size|1"
    "inputSpinWidth|input_spin_width|1"
    "tabCloseSize|tab_close_size|1"
    "expanderWidth|expander_width|1"
    "accentSwatchSize|accent_swatch_size|1"
    "accentSwatchGap|accent_swatch_gap|0"
    "minHitSize|min_hit_size|0")

# 컴포넌트 칸의 JSON 키와 C++ 필드, 그 필드 표다. 순서가 곧 지정 초기화의 순서라 struct 선언과 같아야 한다.
set(component_sections
    "tabBar|tab_bar|tab_bar_fields"
    "popup|popup|popup_fields"
    "text|text|text_fields")

# camelCase를 snake_case로 바꾼다 (`selectedOrHovered` → `selected_or_hovered`).
function(luil_style_snake_case output_variable text)
    string(REGEX REPLACE "([A-Z])" "_\\1" snake "${text}")
    string(TOLOWER "${snake}" snake)
    set(${output_variable} "${snake}" PARENT_SCOPE)
endfunction()

# 컴포넌트 칸 하나를 지정 초기화로 적는다. 칸이 없으면 아무것도 적지 않는다 (struct의 기본값).
#  - `parent_json` 안의 `json_key` 칸을 읽는다. `path`는 오류 글에 쓰는 자리이고 `indent`는 적을 들여쓰기다.
function(luil_style_enum_section output_variable parent_json path json_key cpp_field field_specs indent)
    string(JSON section_type ERROR_VARIABLE missing TYPE "${parent_json}" "${json_key}")
    if(missing)
        set(${output_variable} "" PARENT_SCOPE)
        return()
    endif()
    if(NOT section_type STREQUAL "OBJECT")
        message(FATAL_ERROR "${path} must be an object, got ${section_type}")
    endif()
    string(JSON section_json GET "${parent_json}" "${json_key}")
    set(known_keys "")
    foreach(spec IN LISTS field_specs)
        string(REPLACE "|" ";" parts "${spec}")
        list(GET parts 0 key)
        list(APPEND known_keys "${key}")
    endforeach()
    string(JSON count LENGTH "${section_json}")
    if(count GREATER 0)
        math(EXPR last "${count} - 1")
        foreach(index RANGE 0 ${last})
            string(JSON key MEMBER "${section_json}" ${index})
            if(NOT key IN_LIST known_keys)
                message(FATAL_ERROR "Unknown key in ${path}: ${key}")
            endif()
        endforeach()
    endif()
    # 지정 초기화는 선언 순서라야 하므로 JSON 순서가 아니라 표의 순서로 적는다.
    set(text "${indent}.${cpp_field} = {\n")
    foreach(spec IN LISTS field_specs)
        string(REPLACE "|" ";" parts "${spec}")
        list(GET parts 0 key)
        list(GET parts 1 field)
        list(GET parts 2 enum_type)
        list(GET parts 3 allowed)
        string(JSON value ERROR_VARIABLE absent GET "${section_json}" "${key}")
        if(absent)
            continue()
        endif()
        string(REPLACE "," ";" allowed "${allowed}")
        if(NOT value IN_LIST allowed)
            message(FATAL_ERROR "Invalid value at ${path}.${key}: ${value} (expected one of ${allowed})")
        endif()
        luil_style_snake_case(enum_value "${value}")
        string(APPEND text "${indent}    .${field} = ${enum_type}::${enum_value},\n")
    endforeach()
    string(APPEND text "${indent}},\n")
    set(${output_variable} "${text}" PARENT_SCOPE)
endfunction()

function(luil_style_component output_variable json_key cpp_field field_specs)
    luil_style_enum_section(text "${style_json}" "${json_key}" "${json_key}" "${cpp_field}" "${field_specs}" "        ")
    set(${output_variable} "${text}" PARENT_SCOPE)
endfunction()

# 컨트롤 크기를 플랫폼의 내장 기본 위에 덮는 함수로 적는다. 칸이 없으면 아무것도 적지 않는다.
#  - 지정 초기화로 적으면 빠진 칸이 데스크톱 값이 된다. 기본은 컴파일하는 플랫폼이 정하므로 준 칸만 고쳐 적는다.
function(luil_style_control_sizes output_variable metrics_json)
    set(path "metrics.controls")
    set(${output_variable} "" PARENT_SCOPE)
    string(JSON section_type ERROR_VARIABLE missing TYPE "${metrics_json}" "controls")
    if(missing)
        return()
    endif()
    if(NOT section_type STREQUAL "OBJECT")
        message(FATAL_ERROR "${path} must be an object, got ${section_type}")
    endif()
    string(JSON section_json GET "${metrics_json}" "controls")
    luil_style_keys_of(known_keys "${control_size_fields}")
    luil_style_expect_keys("${section_json}" "${path}" "" ${known_keys})
    set(text "    [[nodiscard]] constexpr ui_control_sizes default_style_controls() noexcept\n    {\n")
    string(APPEND text "        ui_control_sizes sizes { default_control_sizes() };\n")
    foreach(spec IN LISTS control_size_fields)
        string(REPLACE "|" ";" parts "${spec}")
        list(GET parts 0 key)
        list(GET parts 1 field)
        list(GET parts 2 minimum)
        string(JSON number_type ERROR_VARIABLE absent TYPE "${section_json}" "${key}")
        if(absent)
            continue()
        endif()
        if(NOT number_type STREQUAL "NUMBER")
            message(FATAL_ERROR "Expected a number at ${path}.${key}, got ${number_type}")
        endif()
        string(JSON number_text GET "${section_json}" "${key}")
        luil_style_number(number "${path}.${key}" "${number_text}" ${minimum} 1000)
        string(APPEND text "        sizes.${field} = ${number};\n")
    endforeach()
    string(APPEND text "        return sizes;\n    }\n\n")
    set(${output_variable} "${text}" PARENT_SCOPE)
endfunction()

set(root_keys "dark;light;tones;metrics")
set(components_text "")
foreach(section IN LISTS component_sections)
    string(REPLACE "|" ";" parts "${section}")
    list(GET parts 0 json_key)
    list(GET parts 1 cpp_field)
    list(GET parts 2 fields_variable)
    string(JSON probe ERROR_VARIABLE absent GET "${style_json}" "${json_key}")
    if(NOT absent)
        list(APPEND root_keys "${json_key}")
    endif()
    luil_style_component(section_text "${json_key}" "${cpp_field}" "${${fields_variable}}")
    string(APPEND components_text "${section_text}")
endforeach()
luil_style_expect_keys("${style_json}" "root" "${root_keys}")
luil_style_neutral(dark_text "dark")
luil_style_neutral(light_text "light")
# tone은 알파라 0~1이고, 치수는 논리 픽셀이라 위가 열려 있다 (상한은 실수 방지용이다).
luil_style_numbers(tones_text "tones" "${tone_fields}" "${tone_optional_fields}" 0 1)
luil_style_numbers(metrics_text "metrics" "${metric_fields}" "" 0 1000 "fontWeights" "controls")
# 굵기 묶음과 컨트롤 크기는 metrics의 마지막 두 칸이다 (struct 선언 순서). 닫는 줄 앞에 끼운다.
string(JSON metrics_json GET "${style_json}" "metrics")
luil_style_enum_section(weights_text "${metrics_json}" "metrics.fontWeights" "fontWeights" "font_weights" "${font_weight_fields}" "            ")
if(NOT weights_text STREQUAL "")
    string(REGEX REPLACE "        },\n$" "${weights_text}        },\n" metrics_text "${metrics_text}")
endif()
luil_style_control_sizes(controls_text "${metrics_json}")
if(NOT controls_text STREQUAL "")
    string(REGEX REPLACE "        },\n$" "            .controls = default_style_controls(),\n        },\n" metrics_text "${metrics_text}")
endif()

set(output_text "#pragma once\n\n")
string(APPEND output_text "// 스타일 JSON에서 생성된 파일이다. 직접 고치지 않는다.\n")
# 파일 이름만 적는다. 이 헤더는 설치되므로, 경로를 적으면 빌드한 사람의 폴더가 따라가고 같은 소스의 산출물이 갈린다.
get_filename_component(input_name "${INPUT_FILE}" NAME)
string(APPEND output_text "// 원본: ${input_name}\n\n")
string(APPEND output_text "#include \"luil/theme/ui_style.h\"\n\n")
string(APPEND output_text "namespace luil::generated {\n")
string(APPEND output_text "${controls_text}")
# `ui_style`은 강조색 목록의 공유 저장을 들어 constexpr이 될 수 없다. constinit이 상수 초기화를 지켜, 다른 정적 객체가
# 초기화 중에 읽어도 값이 서 있다.
string(APPEND output_text "    inline constinit const ui_style default_style {\n")
string(APPEND output_text "${dark_text}${light_text}${tones_text}${metrics_text}${components_text}")
string(APPEND output_text "    };\n}\n")

get_filename_component(output_directory "${OUTPUT_FILE}" DIRECTORY)
file(MAKE_DIRECTORY "${output_directory}")
file(WRITE "${OUTPUT_FILE}" "${output_text}")

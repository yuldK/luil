# 스타일 JSON을 C++ 상수로 바꾼다. 중립 색, accent tone, 치수가 한 파일에 있다 — `ui_style` 하나가 곧 그 파일이다.
#  - `INPUT_FILE`을 주면 그 파일을 `luil::generated::default_style`로 적는다 (내장 기본, LUIL_STYLE).
#  - `PRESET_DIRECTORY`를 주면 그 폴더의 `<id>.json`을 모두 읽어 프리셋 표(`luil::generated::style_presets`)로 적는다.
#    빈 값이면 빈 표다. 목록의 `default`가 쓸 이름과 강조색은 `DEFAULT_STYLE_FILE`에서 읽는다.
#
# 생성물은 지정 초기화라 키가 하나라도 빠지거나 낯선 키가 있으면 여기서 막는다. 색은 `#rrggbb` 또는
# `#rrggbbaa`다 — 중립 색에는 알파가 실린 역할(구분선·보조 글자)이 있어 accent 카탈로그와 달리 알파를 받는다.
if(NOT DEFINED OUTPUT_FILE OR NOT (DEFINED INPUT_FILE OR (DEFINED PRESET_DIRECTORY AND DEFINED DEFAULT_STYLE_FILE)))
    message(FATAL_ERROR "OUTPUT_FILE and either INPUT_FILE or PRESET_DIRECTORY with DEFAULT_STYLE_FILE are required.")
endif()

# 아래 함수들은 부르는 쪽의 `style_json`(지금 읽는 파일의 글)과 `style_name`(그 파일 이름)을 본다.
# 폴더 하나를 한 번에 읽으므로 오류마다 어느 파일인지 적는다.
function(luil_style_fail text)
    message(FATAL_ERROR "${style_name}: ${text}")
endfunction()

function(luil_style_read_file json_variable name_variable input_file)
    get_filename_component(style_name "${input_file}" NAME)
    file(READ "${input_file}" json)
    string(JSON root_type ERROR_VARIABLE type_error TYPE "${json}")
    if(type_error OR NOT root_type STREQUAL "OBJECT")
        luil_style_fail("The style file must be a JSON object\n${type_error}")
    endif()
    set(${json_variable} "${json}" PARENT_SCOPE)
    set(${name_variable} "${style_name}" PARENT_SCOPE)
endfunction()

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
                luil_style_fail("Unknown key in ${path}: ${key}")
            endif()
            list(APPEND seen "${key}")
        endforeach()
    endif()
    foreach(key IN LISTS expected_keys)
        if(NOT key IN_LIST seen)
            luil_style_fail("Missing key in ${path}: ${key}")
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
        luil_style_fail("Invalid color at ${path}: ${color_text} (expected #rrggbb or #rrggbbaa)")
    endif()
    string(TOUPPER "${alpha}${rgb}" digits)
    set(${output_variable} "0x${digits}u" PARENT_SCOPE)
endfunction()

# 0 이상의 실수를 float 리터럴로 바꾼다.
function(luil_style_number output_variable path number_text minimum maximum)
    if(NOT number_text MATCHES "^[0-9]+(\\.[0-9]+)?$")
        luil_style_fail("Invalid number at ${path}: ${number_text}")
    endif()
    if(number_text LESS minimum OR number_text GREATER maximum)
        luil_style_fail("Number out of range at ${path}: ${number_text} (expected ${minimum}..${maximum})")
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
# 손으로 채운 `ui_style`도 같은 규칙을 따른다. 기존 위치 초기화를 지키려고 `caption` 뒤에 둔다.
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
        luil_style_fail("The style file has no ${theme_key} palette: ${theme_error}")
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
    string(APPEND text "            },\n")

    foreach(pair IN LISTS neutral_composed_fields)
        luil_style_split_pair("${pair}" key field)
        string(JSON color_text ERROR_VARIABLE absent GET "${theme_json}" "${key}")
        if(absent)
            continue()
        endif()
        luil_style_color(color "${theme_key}.${key}" "${color_text}")
        string(APPEND text "            .${field} = ${color},\n")
    endforeach()
    string(APPEND text "        },\n")
    set(${output_variable} "${text}" PARENT_SCOPE)
endfunction()

# 숫자 객체(tones·metrics)를 지정 초기화로 적는다.
#  - `optional_pairs`는 빠져도 되는 숫자 칸이다. 있으면 `field_pairs` 뒤에 적고, 없으면 struct의 기본값이다.
#  - 일곱째 인자부터는 숫자가 아닌, 빠져도 되는 칸이다 (metrics의 `fontWeights`). 낯선 키 검사만 통과시키고 따로 적는다.
function(luil_style_numbers output_variable object_key field_pairs optional_pairs minimum maximum)
    string(JSON object_json ERROR_VARIABLE object_error GET "${style_json}" "${object_key}")
    if(object_error)
        luil_style_fail("The style file has no ${object_key} object: ${object_error}")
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
            luil_style_fail("Expected a number at ${object_key}.${key}, got ${number_type}")
        endif()
        string(JSON number_text GET "${object_json}" "${key}")
        luil_style_number(number "${object_key}.${key}" "${number_text}" ${minimum} ${maximum})
        string(APPEND text "            .${field} = ${number},\n")
    endforeach()
    string(APPEND text "        },\n")
    set(${output_variable} "${text}" PARENT_SCOPE)
endfunction()

# 컴포넌트 스타일(`tabBar`·`popup`·`text`·`slider`·`progress`·`choiceGroup`)은 **빠져도 된다** — 앱이 LUIL_STYLE로 준 옛 JSON이 그대로 빌드되어야 하고,
# 빠진 칸은 struct의 기본값이다. 낯선 키와 모르는 값은 여기서도 막는다.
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
set(track_outlines "controlBorder,none")
set(slider_fields
    "outline|outline|track_outline|${track_outlines}")
set(progress_fields
    "outline|outline|track_outline|${track_outlines}")
set(choice_group_fields
    "outline|outline|track_outline|${track_outlines}"
    "selectedEdge|selected_edge|segment_edge|divider,controlBorder,accent")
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
#  - `base`는 칸을 덮을 바탕이다. 빠지면 어느 플랫폼에서나 데스크톱 크기인 내장 기본(`default_control_sizes`)이고,
#    `touch`는 손가락에 맞는 크기(`touch_control_sizes`)다. 적은 칸은 어느 플랫폼에서나 그 숫자다.
#    터치 값을 파일에 숫자로 되풀이하지 않게 한다.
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
    "text|text|text_fields"
    "slider|slider|slider_fields"
    "progress|progress|progress_fields"
    "choiceGroup|choice_group|choice_group_fields")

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
        luil_style_fail("${path} must be an object, got ${section_type}")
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
                luil_style_fail("Unknown key in ${path}: ${key}")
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
            luil_style_fail("Invalid value at ${path}.${key}: ${value} (expected one of ${allowed})")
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

# 컨트롤 크기를 바탕 위에 덮는 함수(`function_name`)로 적는다. 칸이 없으면 아무것도 적지 않는다.
#  - 바탕은 함수로 부르고 준 칸만 고쳐 적는다. `touch`의 값은 컴파일하는 플랫폼이 정하므로 숫자로 옮겨 적을 수 없다.
function(luil_style_control_sizes output_variable metrics_json function_name)
    set(path "metrics.controls")
    set(${output_variable} "" PARENT_SCOPE)
    string(JSON section_type ERROR_VARIABLE missing TYPE "${metrics_json}" "controls")
    if(missing)
        return()
    endif()
    if(NOT section_type STREQUAL "OBJECT")
        luil_style_fail("${path} must be an object, got ${section_type}")
    endif()
    string(JSON section_json GET "${metrics_json}" "controls")
    luil_style_keys_of(known_keys "${control_size_fields}")
    luil_style_expect_keys("${section_json}" "${path}" "" base ${known_keys})
    set(base_function "default_control_sizes")
    string(JSON base ERROR_VARIABLE absent GET "${section_json}" "base")
    if(NOT absent)
        if(NOT base STREQUAL "touch")
            luil_style_fail("Invalid value at ${path}.base: ${base} (expected touch)")
        endif()
        set(base_function "touch_control_sizes")
    endif()
    set(text "    [[nodiscard]] constexpr ui_control_sizes ${function_name}() noexcept\n    {\n")
    string(APPEND text "        ui_control_sizes sizes { ${base_function}() };\n")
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
            luil_style_fail("Expected a number at ${path}.${key}, got ${number_type}")
        endif()
        string(JSON number_text GET "${section_json}" "${key}")
        luil_style_number(number "${path}.${key}" "${number_text}" ${minimum} 1000)
        string(APPEND text "        sizes.${field} = ${number};\n")
    endforeach()
    string(APPEND text "        return sizes;\n    }\n\n")
    set(${output_variable} "${text}" PARENT_SCOPE)
endfunction()

# 색 테마의 칸(dark·light·tones)을 지정 초기화로 적는다. tone은 알파라 0~1이다.
function(luil_style_colors output_variable)
    luil_style_neutral(dark_text "dark")
    luil_style_neutral(light_text "light")
    luil_style_numbers(tones_text "tones" "${tone_fields}" "${tone_optional_fields}" 0 1)
    set(${output_variable} "${dark_text}${light_text}${tones_text}" PARENT_SCOPE)
endfunction()

# 모양 세트의 칸(metrics와 컴포넌트 칸)을 지정 초기화로 적는다.
#  - 컨트롤 크기를 적은 파일이면 `functions_variable`에 그 값을 짓는 함수(`controls_function`)가 서고, metrics는 그 함수가
#    답한 값을 그대로 받는다.
function(luil_style_shape output_variable functions_variable controls_function)
    # 치수는 논리 픽셀이라 위가 열려 있다 (상한은 실수 방지용이다).
    luil_style_numbers(metrics_text "metrics" "${metric_fields}" "" 0 1000 "fontWeights" "controls")
    # 굵기 묶음과 컨트롤 크기는 metrics의 마지막 두 칸이다 (struct 선언 순서). 닫는 줄 앞에 끼운다.
    string(JSON metrics_json GET "${style_json}" "metrics")
    luil_style_enum_section(weights_text "${metrics_json}" "metrics.fontWeights" "fontWeights" "font_weights" "${font_weight_fields}" "            ")
    if(NOT weights_text STREQUAL "")
        string(REGEX REPLACE "        },\n$" "${weights_text}        },\n" metrics_text "${metrics_text}")
    endif()
    luil_style_control_sizes(functions_text "${metrics_json}" "${controls_function}")
    if(NOT functions_text STREQUAL "")
        string(REGEX REPLACE "        },\n$" "            .controls = ${controls_function}(),\n        },\n" metrics_text "${metrics_text}")
    endif()

    set(components_text "")
    foreach(section IN LISTS component_sections)
        string(REPLACE "|" ";" parts "${section}")
        list(GET parts 0 json_key)
        list(GET parts 1 cpp_field)
        list(GET parts 2 fields_variable)
        luil_style_component(section_text "${json_key}" "${cpp_field}" "${${fields_variable}}")
        string(APPEND components_text "${section_text}")
    endforeach()
    set(${output_variable} "${metrics_text}${components_text}" PARENT_SCOPE)
    set(${functions_variable} "${functions_text}" PARENT_SCOPE)
endfunction()

# 글을 C++ 문자열로 안전하게 내보낸다.
function(luil_style_escape output_variable text)
    string(REPLACE "\\" "\\\\" text "${text}")
    string(REPLACE "\"" "\\\"" text "${text}")
    string(REPLACE "\n" "\\n" text "${text}")
    string(REPLACE "\r" "\\r" text "${text}")
    string(REPLACE "\t" "\\t" text "${text}")
    set(${output_variable} "${text}" PARENT_SCOPE)
endfunction()

# `label`·`description`을 언어별 글의 배열(`preset_text`)로 적는다. 칸이 없으면 빈 글이다.
#  - 값은 글 하나거나 언어 맵이다. 규칙은 강조색 이름과 같다 (generate_accents.cmake): 맵에는 `ko`가 있어야 하고 태그는
#    문자열 표의 꼴이다. `ko`가 첫 칸이고 나머지는 태그 차례라 같은 원본이 같은 헤더가 된다.
function(luil_style_texts output_variable parent_json path key array_name)
    set(${output_variable} "" PARENT_SCOPE)
    string(JSON value_type ERROR_VARIABLE absent TYPE "${parent_json}" "${key}")
    if(absent)
        return()
    endif()
    set(languages "ko")
    if(value_type STREQUAL "OBJECT")
        string(JSON count LENGTH "${parent_json}" "${key}")
        set(languages "")
        set(folded_languages "")
        if(count GREATER 0)
            math(EXPR last "${count} - 1")
            foreach(index RANGE 0 ${last})
                string(JSON language MEMBER "${parent_json}" "${key}" ${index})
                if(NOT language MATCHES "^[a-z][a-z][a-z]?(-[A-Za-z0-9]+)*$")
                    luil_style_fail("Invalid language tag in ${path}: ${language}")
                endif()
                string(TOLOWER "${language}" folded_language)
                if(folded_language IN_LIST folded_languages)
                    luil_style_fail("${path} has two tags that differ only in case: ${language}")
                endif()
                list(APPEND folded_languages "${folded_language}")
                list(APPEND languages "${language}")
            endforeach()
        endif()
        if(NOT "ko" IN_LIST languages)
            luil_style_fail("${path} must have ko")
        endif()
        list(REMOVE_ITEM languages "ko")
        list(SORT languages)
        list(PREPEND languages "ko")
    elseif(NOT value_type STREQUAL "STRING")
        luil_style_fail("${path} must be a string or a language map, got ${value_type}")
    endif()

    set(text "    inline constexpr preset_text ${array_name}[] {\n")
    foreach(language IN LISTS languages)
        if(value_type STREQUAL "OBJECT")
            string(JSON text_type TYPE "${parent_json}" "${key}" "${language}")
            string(JSON language_text GET "${parent_json}" "${key}" "${language}")
        else()
            set(text_type "STRING")
            string(JSON language_text GET "${parent_json}" "${key}")
        endif()
        if(NOT text_type STREQUAL "STRING" OR language_text STREQUAL "")
            luil_style_fail("${path} for ${language} must be a non-empty string")
        endif()
        luil_style_escape(escaped_text "${language_text}")
        string(APPEND text "        { u8\"${language}\", u8\"${escaped_text}\" },\n")
    endforeach()
    string(APPEND text "    };\n")
    set(${output_variable} "${text}" PARENT_SCOPE)
endfunction()

# 강조색 id를 읽는다. `system`은 실행 시점 항목의 예약 id다.
# 이름에 세미콜론이나 괄호가 있어도 JSON은 한 인자로 넘긴다. ARGN에는 정해진 키와 배열 첨자만 둔다.
function(luil_style_accent_id output_variable path object_json)
    string(JSON value_type ERROR_VARIABLE absent TYPE "${object_json}" ${ARGN})
    if(absent OR NOT value_type STREQUAL "STRING")
        luil_style_fail("${path} must be an accent id")
    endif()
    string(JSON value GET "${object_json}" ${ARGN})
    if(NOT value MATCHES "^[a-z0-9-]+$" OR value STREQUAL "system")
        luil_style_fail("Invalid accent id at ${path}: ${value}")
    endif()
    set(${output_variable} "${value}" PARENT_SCOPE)
endfunction()

# 강조색의 색이다. 알파를 받지 않는다 (accent 카탈로그와 같다).
function(luil_style_accent_color output_variable path object_json key)
    string(JSON color_text ERROR_VARIABLE absent GET "${object_json}" "${key}")
    if(absent OR NOT color_text MATCHES "^#[0-9a-fA-F]+$")
        luil_style_fail("Invalid color at ${path}: ${color_text} (expected #rrggbb)")
    endif()
    string(LENGTH "${color_text}" color_length)
    if(NOT color_length EQUAL 7)
        luil_style_fail("Invalid color at ${path}: ${color_text} (expected #rrggbb)")
    endif()
    luil_style_color(color "${path}" "${color_text}")
    set(${output_variable} "${color}" PARENT_SCOPE)
endfunction()

# 한 강조색의 네 역할이다. 키는 accent 카탈로그의 것이고, 짝의 차례가 `accent_color_set`·`accent_ramp_tones`의 선언 순서다.
set(accent_role_fields
    "accent|accent"
    "accentHover|hover"
    "accentSoft|soft"
    "accentEmphasisFg|emphasis_foreground")

# 밝기 사다리(`accents.ramp`)를 `accent_ramp`를 짓는 함수로 적는다. 빠진 역할은 내장 사다리의 자리다.
function(luil_style_ramp output_variable ramp_json function_name)
    luil_style_expect_keys("${ramp_json}" "accents.ramp" "" dark light)
    luil_style_keys_of(role_keys "${accent_role_fields}")
    set(text "    [[nodiscard]] constexpr accent_ramp ${function_name}() noexcept\n    {\n        accent_ramp ramp {};\n")
    foreach(theme_key dark light)
        string(JSON theme_json ERROR_VARIABLE absent GET "${ramp_json}" "${theme_key}")
        if(absent)
            continue()
        endif()
        luil_style_expect_keys("${theme_json}" "accents.ramp.${theme_key}" "" ${role_keys})
        foreach(pair IN LISTS accent_role_fields)
            luil_style_split_pair("${pair}" key field)
            string(JSON step_json ERROR_VARIABLE absent GET "${theme_json}" "${key}")
            if(absent)
                continue()
            endif()
            set(path "accents.ramp.${theme_key}.${key}")
            luil_style_expect_keys("${step_json}" "${path}" "lightness;maxChroma")
            set(step "")
            foreach(number_key lightness maxChroma)
                string(JSON number_type TYPE "${step_json}" "${number_key}")
                if(NOT number_type STREQUAL "NUMBER")
                    luil_style_fail("Expected a number at ${path}.${number_key}, got ${number_type}")
                endif()
                string(JSON number_text GET "${step_json}" "${number_key}")
                luil_style_number(number "${path}.${number_key}" "${number_text}" 0 1)
                # 사다리는 double이다.
                string(REGEX REPLACE "f$" "" number "${number}")
                list(APPEND step "${number}")
            endforeach()
            list(JOIN step ", " step)
            string(APPEND text "        ramp.${theme_key}.${field} = { ${step} };\n")
        endforeach()
    endforeach()
    string(APPEND text "        return ramp;\n    }\n")
    set(${output_variable} "${text}" PARENT_SCOPE)
endfunction()

# 색 테마의 강조색 목록(`accents`)을 `preset_accents`로 적는다. 색은 짓지 않고 자료만 옮긴다 — 계산은 C++의
# `make_accent_list` 한 곳에 있다. 칸이 없으면 빈 글이다 (카탈로그를 따른다).
function(luil_style_accents output_variable prefix)
    set(${output_variable} "" PARENT_SCOPE)
    string(JSON accents_type ERROR_VARIABLE absent TYPE "${style_json}" "accents")
    if(absent)
        return()
    endif()
    if(NOT accents_type STREQUAL "OBJECT")
        luil_style_fail("accents must be an object, got ${accents_type}")
    endif()
    string(JSON accents_json GET "${style_json}" "accents")
    luil_style_expect_keys("${accents_json}" "accents" "" default inherit ramp remove items)
    set(declarations "")
    set(fields "")

    string(JSON present ERROR_VARIABLE absent GET "${accents_json}" "default")
    if(NOT absent)
        luil_style_accent_id(default_id "accents.default" "${accents_json}" "default")
        string(APPEND fields "        .default_id = u8\"${default_id}\",\n")
    endif()

    string(JSON inherit_type ERROR_VARIABLE absent TYPE "${accents_json}" "inherit")
    if(NOT absent)
        if(NOT inherit_type STREQUAL "BOOLEAN")
            luil_style_fail("accents.inherit must be a boolean, got ${inherit_type}")
        endif()
        string(JSON inherit GET "${accents_json}" "inherit")
        if(inherit)
            string(APPEND fields "        .inherit = true,\n")
        else()
            string(APPEND fields "        .inherit = false,\n")
        endif()
    endif()

    string(JSON ramp_type ERROR_VARIABLE absent TYPE "${accents_json}" "ramp")
    if(NOT absent)
        if(NOT ramp_type STREQUAL "OBJECT")
            luil_style_fail("accents.ramp must be an object, got ${ramp_type}")
        endif()
        string(JSON ramp_json GET "${accents_json}" "ramp")
        luil_style_ramp(ramp_text "${ramp_json}" "${prefix}_ramp")
        string(APPEND declarations "${ramp_text}")
        string(APPEND fields "        .ramp = ${prefix}_ramp(),\n")
    endif()

    foreach(array_key remove items)
        string(JSON array_type ERROR_VARIABLE absent TYPE "${accents_json}" "${array_key}")
        if(absent)
            continue()
        endif()
        if(NOT array_type STREQUAL "ARRAY")
            luil_style_fail("accents.${array_key} must be an array, got ${array_type}")
        endif()
        string(JSON count LENGTH "${accents_json}" "${array_key}")
        if(count EQUAL 0)
            continue()
        endif()
        math(EXPR last "${count} - 1")
        set(rows "")
        set(seen "")
        foreach(index RANGE 0 ${last})
            set(path "accents.${array_key}[${index}]")
            if(array_key STREQUAL "remove")
                luil_style_accent_id(accent_id "${path}" "${accents_json}" "remove" ${index})
                string(APPEND rows "        u8\"${accent_id}\",\n")
                continue()
            endif()

            string(JSON item_json GET "${accents_json}" "items" ${index})
            string(JSON item_type TYPE "${accents_json}" "items" ${index})
            if(NOT item_type STREQUAL "OBJECT")
                luil_style_fail("${path} must be an object, got ${item_type}")
            endif()
            luil_style_accent_id(accent_id "${path}.id" "${item_json}" "id")
            if(accent_id IN_LIST seen)
                luil_style_fail("Duplicate accent id at ${path}: ${accent_id}")
            endif()
            list(APPEND seen "${accent_id}")
            luil_style_texts(label_text "${item_json}" "${path}.label" "label" "${prefix}_accent_${index}_label")
            if(label_text STREQUAL "")
                luil_style_fail("${path} has no label")
            endif()
            string(APPEND declarations "${label_text}")
            set(row ".id = u8\"${accent_id}\", .label = ${prefix}_accent_${index}_label")
            string(JSON key_text ERROR_VARIABLE absent GET "${item_json}" "key")
            if(NOT absent)
                luil_style_expect_keys("${item_json}" "${path}" "id;label;key")
                luil_style_accent_color(color "${path}.key" "${item_json}" "key")
                string(APPEND row ", .key = ${color}")
            else()
                luil_style_expect_keys("${item_json}" "${path}" "id;label;dark;light" swatch)
                foreach(theme_key dark light)
                    luil_style_keys_of(role_keys "${accent_role_fields}")
                    string(JSON roles_json GET "${item_json}" "${theme_key}")
                    luil_style_expect_keys("${roles_json}" "${path}.${theme_key}" "${role_keys}")
                    set(roles "")
                    foreach(role_key IN LISTS role_keys)
                        luil_style_accent_color(color "${path}.${theme_key}.${role_key}" "${roles_json}" "${role_key}")
                        list(APPEND roles "${color}")
                    endforeach()
                    list(JOIN roles ", " roles)
                    string(APPEND row ", .${theme_key} = { ${roles} }")
                endforeach()
                string(JSON swatch_text ERROR_VARIABLE absent GET "${item_json}" "swatch")
                if(NOT absent)
                    luil_style_accent_color(color "${path}.swatch" "${item_json}" "swatch")
                    string(APPEND row ", .swatch = ${color}")
                endif()
            endif()
            string(APPEND rows "        { ${row} },\n")
        endforeach()
        if(array_key STREQUAL "remove")
            string(APPEND declarations "    inline constexpr std::u8string_view ${prefix}_accent_remove[] {\n${rows}    };\n")
        else()
            string(APPEND declarations "    inline constexpr preset_accent ${prefix}_accent_items[] {\n${rows}    };\n")
        endif()
        string(APPEND fields "        .${array_key} = ${prefix}_accent_${array_key},\n")
    endforeach()

    set(${output_variable} "${declarations}    inline constexpr preset_accents ${prefix}_accents {\n${fields}    };\n" PARENT_SCOPE)
endfunction()

# 스타일 파일의 키다. `dark`·`light`·`tones`가 색 테마, `metrics`와 컴포넌트 칸이 모양 세트이고, `label`·`description`·`accents`는 프리셋의 선택 키다.
# 내장 기본이 될 파일도 프리셋의 키를 받는다. 프리셋 파일을 그대로 LUIL_STYLE에 줄 수 있어야 한다.
set(color_keys "dark;light;tones")
set(component_keys "")
foreach(section IN LISTS component_sections)
    string(REGEX REPLACE "\\|.*$" "" json_key "${section}")
    list(APPEND component_keys "${json_key}")
endforeach()

get_filename_component(output_directory "${OUTPUT_FILE}" DIRECTORY)
file(MAKE_DIRECTORY "${output_directory}")

if(DEFINED INPUT_FILE)
    luil_style_read_file(style_json style_name "${INPUT_FILE}")
    luil_style_expect_keys("${style_json}" "root" "${color_keys};metrics" ${component_keys} label description accents)
    luil_style_colors(colors_text)
    luil_style_shape(shape_text controls_text "default_style_controls")

    set(output_text "#pragma once\n\n")
    string(APPEND output_text "// 스타일 JSON에서 생성된 파일이다. 직접 고치지 않는다.\n")
    # 파일 이름만 적는다. 이 헤더는 설치되므로, 경로를 적으면 빌드한 사람의 폴더가 따라가고 같은 소스의 산출물이 갈린다.
    string(APPEND output_text "// 원본: ${style_name}\n\n")
    string(APPEND output_text "#include \"luil/theme/ui_style.h\"\n\n")
    string(APPEND output_text "namespace luil::generated {\n")
    string(APPEND output_text "${controls_text}")
    # `ui_style`은 강조색 목록의 공유 저장을 들어 constexpr이 될 수 없다. constinit이 상수 초기화를 지켜, 다른 정적 객체가
    # 초기화 중에 읽어도 값이 서 있다.
    string(APPEND output_text "    inline constinit const ui_style default_style {\n")
    string(APPEND output_text "${colors_text}${shape_text}")
    string(APPEND output_text "    };\n}\n")
    file(WRITE "${OUTPUT_FILE}" "${output_text}")
    return()
endif()

set(output_text "#pragma once\n\n")
string(APPEND output_text "// 프리셋 JSON에서 생성된 파일이다. 직접 고치지 않는다.\n\n")
string(APPEND output_text "#include \"theme/style_preset_data.h\"\n\n#include <array>\n#include <string_view>\n\n")
string(APPEND output_text "namespace luil::generated {\n")

# `default`는 내장 스타일을 가리키므로 값은 `default_style`에 있다. 여기에는 그 파일의 이름과, 상수로 지을 수 없는 강조색만 싣는다.
luil_style_read_file(style_json style_name "${DEFAULT_STYLE_FILE}")
luil_style_texts(default_label "${style_json}" "label" "label" "default_style_label")
luil_style_texts(default_description "${style_json}" "description" "description" "default_style_description")
if(default_label STREQUAL "")
    set(default_label "    inline constexpr preset_text default_style_label[] {\n        { u8\"ko\", u8\"기본\" },\n        { u8\"en\", u8\"Default\" },\n    };\n")
endif()
if(default_description STREQUAL "")
    set(default_description "    inline constexpr preset_text default_style_description[] {\n        { u8\"ko\", u8\"내장된 기본 모양\" },\n        { u8\"en\", u8\"The built-in look\" },\n    };\n")
endif()
luil_style_accents(accents_text "default_style")
string(APPEND output_text "${default_label}${default_description}${accents_text}")
if(accents_text STREQUAL "")
    string(APPEND output_text "    inline constexpr const preset_accents* default_style_accent_list { nullptr };\n\n")
else()
    string(APPEND output_text "    inline constexpr const preset_accents* default_style_accent_list { &default_style_accents };\n\n")
endif()

set(preset_ids "")
if(NOT PRESET_DIRECTORY STREQUAL "")
    if(NOT IS_DIRECTORY "${PRESET_DIRECTORY}")
        message(FATAL_ERROR "The preset directory does not exist: ${PRESET_DIRECTORY}")
    endif()
    file(GLOB preset_files LIST_DIRECTORIES false RELATIVE "${PRESET_DIRECTORY}" "${PRESET_DIRECTORY}/*.json")
    foreach(style_name IN LISTS preset_files)
        string(REGEX REPLACE "\\.json$" "" preset_id "${style_name}")
        if(NOT preset_id MATCHES "^[a-z0-9-]+$")
            luil_style_fail("A preset file name must be lower case ASCII with digits and hyphens")
        endif()
        if(preset_id STREQUAL "default")
            luil_style_fail("The preset id is reserved for the built-in style: default")
        endif()
        list(APPEND preset_ids "${preset_id}")
    endforeach()
    # 파일 이름이 아니라 id의 차례다. 확장자까지 견주면 `a-b`가 `a`보다 앞선다.
    list(SORT preset_ids)
endif()

set(rows "")
foreach(preset_id IN LISTS preset_ids)
    luil_style_read_file(style_json style_name "${PRESET_DIRECTORY}/${preset_id}.json")
    string(REPLACE "-" "_" prefix "preset_${preset_id}")
    luil_style_expect_keys("${style_json}" "root" "" ${color_keys} metrics ${component_keys} label description accents)

    set(present_keys "")
    foreach(key ${color_keys} metrics ${component_keys} accents)
        string(JSON present ERROR_VARIABLE absent TYPE "${style_json}" "${key}")
        if(NOT absent)
            list(APPEND present_keys "${key}")
        endif()
    endforeach()
    set(has_colors FALSE)
    foreach(key IN LISTS color_keys ITEMS accents)
        if(key IN_LIST present_keys)
            set(has_colors TRUE)
        endif()
    endforeach()
    set(has_shape FALSE)
    foreach(key metrics ${component_keys})
        if(key IN_LIST present_keys)
            set(has_shape TRUE)
        endif()
    endforeach()
    if(NOT has_colors AND NOT has_shape)
        luil_style_fail("A preset needs dark, light and tones, or metrics, or both")
    endif()
    # 한쪽의 키를 하나라도 적었으면 그쪽의 필수 키가 모두 있어야 한다.
    if(has_colors)
        foreach(key IN LISTS color_keys)
            if(NOT key IN_LIST present_keys)
                luil_style_fail("Missing key in root: ${key} (a color scheme needs dark, light and tones)")
            endif()
        endforeach()
    endif()
    if(has_shape AND NOT "metrics" IN_LIST present_keys)
        luil_style_fail("Missing key in root: metrics (a shape style needs it)")
    endif()

    set(row "            .id = u8\"${preset_id}\",\n")
    luil_style_texts(label_text "${style_json}" "label" "label" "${prefix}_label")
    if(label_text STREQUAL "")
        set(label_text "    inline constexpr preset_text ${prefix}_label[] {\n        { u8\"ko\", u8\"${preset_id}\" },\n    };\n")
    endif()
    string(APPEND output_text "${label_text}")
    string(APPEND row "            .label = ${prefix}_label,\n")
    luil_style_texts(description_text "${style_json}" "description" "description" "${prefix}_description")
    if(NOT description_text STREQUAL "")
        string(APPEND output_text "${description_text}")
        string(APPEND row "            .description = ${prefix}_description,\n")
    endif()
    if(has_colors)
        luil_style_accents(accents_text "${prefix}")
        luil_style_colors(colors_text)
        string(APPEND output_text "${accents_text}    inline constexpr preset_colors ${prefix}_colors {\n${colors_text}")
        if(NOT accents_text STREQUAL "")
            string(APPEND output_text "        .accents = &${prefix}_accents,\n")
        endif()
        string(APPEND output_text "    };\n")
        string(APPEND row "            .colors = &${prefix}_colors,\n")
    endif()
    if(has_shape)
        luil_style_shape(shape_text controls_text "${prefix}_controls")
        string(APPEND output_text "${controls_text}    inline constexpr ui_shape_style ${prefix}_shape {\n${shape_text}    };\n")
        string(APPEND row "            .shape = &${prefix}_shape,\n")
    endif()
    string(APPEND output_text "\n")
    string(APPEND rows "        style_preset_entry {\n${row}        },\n")
endforeach()

list(LENGTH preset_ids preset_count)
if(preset_count EQUAL 0)
    string(APPEND output_text "    inline constexpr std::array<style_preset_entry, 0> style_presets {};\n}\n")
else()
    string(APPEND output_text "    inline constexpr std::array<style_preset_entry, ${preset_count}> style_presets {\n${rows}    };\n}\n")
endif()
file(WRITE "${OUTPUT_FILE}" "${output_text}")

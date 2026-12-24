cmake_minimum_required(VERSION 4.2)

# 스타일 생성 script의 계약이다 — 받아야 할 파일은 받고, 어긋난 파일은 막는다.
# 생성물이 `ui_style`의 지정 초기화라, 여기서 새는 것은 컴파일 오류나 조용한 기본값이 된다.
set(generator "${SOURCE_DIR}/cmake/generate_style.cmake")
file(MAKE_DIRECTORY "${BINARY_DIR}/style-test")
set(input "${BINARY_DIR}/style-test/style.json")
set(output "${BINARY_DIR}/style-test/ui_style.h")

function(luil_expect_generation input_text should_succeed what)
    file(WRITE "${input}" "${input_text}")
    execute_process(COMMAND "${CMAKE_COMMAND}" "-DINPUT_FILE=${input}" "-DOUTPUT_FILE=${output}"
        -P "${generator}" RESULT_VARIABLE result OUTPUT_QUIET ERROR_QUIET)
    if(should_succeed AND NOT result EQUAL 0)
        message(FATAL_ERROR "Generation failed but should succeed: ${what}")
    endif()
    if(NOT should_succeed AND result EQUAL 0)
        message(FATAL_ERROR "Generation succeeded but should fail: ${what}")
    endif()
endfunction()

# 내장 파일은 그대로 지나가고 생성물에 지정 초기화가 선다.
file(READ "${SOURCE_DIR}/assets/style.json" style)
luil_expect_generation("${style}" TRUE "the built-in style")
file(READ "${output}" header)
foreach(needle
    "inline constinit const ui_style default_style"
    ".window_background = 0xFF1E1E1Eu"
    ".secondary_foreground = 0xBFFFFFFFu"
    ".close_button_hover_background = 0xFFC42B1Cu"
    ".raised_background = 0xFF38383Cu"
    ".thumb_background = 0x29FFFFFFu"
    ".syntax_keyword = 0xFF6CB2F2u"
    ".syntax_string = 0xFFDBA184u"
    ".syntax_comment = 0xFF8DBB78u"
    ".syntax_number = 0xFFB5CEA8u"
    ".syntax_type = 0xFF4EC9B0u"
    ".syntax_function = 0xFFDCDCAAu"
    ".syntax_keyword = 0xFF0000FFu"
    ".syntax_function = 0xFF6E5320u"
    ".body_font_size = 12.0f"
    ".soft_button = 0.25f"
    ".selected_choice = font_weight::semibold"
    ".line_break = single_line_break::space")
    string(FIND "${header}" "${needle}" position)
    if(position EQUAL -1)
        message(FATAL_ERROR "The generated header lacks: ${needle}")
    endif()
endforeach()

# 원본은 파일 이름만 적는다. 설치되는 헤더에 빌드한 기계의 경로가 들어가지 않는다.
string(FIND "${header}" "원본: style.json" name_position)
string(FIND "${header}" "${BINARY_DIR}" path_position)
if(name_position EQUAL -1 OR NOT path_position EQUAL -1)
    message(FATAL_ERROR "The generated header must name its source file without the build machine's path")
endif()

# 소비자가 바꿀 자리 — 색은 알파를 받고 숫자는 정수·실수 둘 다 받는다.
string(JSON custom SET "${style}" dark windowBackground "\"#1a1b26\"")
string(JSON custom SET "${custom}" light divider "\"#10203080\"")
string(JSON custom SET "${custom}" metrics controlCornerRadius "6.5")
string(JSON custom SET "${custom}" tones pressed "1")
string(JSON custom SET "${custom}" text lineBreak "\"paragraphs\"")
string(JSON custom SET "${custom}" metrics fontWeights bodyText "\"medium\"")
string(JSON custom SET "${custom}" metrics fontWeights title "\"extraBold\"")
luil_expect_generation("${custom}" TRUE "a customized style")
file(READ "${output}" header)
foreach(needle
    ".window_background = 0xFF1A1B26u"
    ".divider = 0x80102030u"
    ".control_corner_radius = 6.5f"
    ".pressed = 1.0f"
    ".body_text = font_weight::medium"
    ".title = font_weight::extra_bold"
    ".line_break = single_line_break::paragraphs")
    string(FIND "${header}" "${needle}" position)
    if(position EQUAL -1)
        message(FATAL_ERROR "The customized header lacks: ${needle}")
    endif()
endforeach()

# 컴포넌트 칸은 빠져도 된다 — 앱이 가진 옛 JSON이 그대로 빌드되고, 빠진 칸은 struct의 기본값이다.
string(JSON legacy REMOVE "${style}" text)
luil_expect_generation("${legacy}" TRUE "a style without the text section")
file(READ "${output}" header)
string(FIND "${header}" ".line_break" position)
if(NOT position EQUAL -1)
    message(FATAL_ERROR "A style without the text section still wrote line_break")
endif()

# 굵기 묶음도 빠져도 된다. 빠진 칸은 struct의 기본값이다 — 옛 JSON은 처음부터의 굵기로 그린다.
string(JSON legacy REMOVE "${style}" metrics fontWeights)
luil_expect_generation("${legacy}" TRUE "a style without font weights")
file(READ "${output}" header)
string(FIND "${header}" ".font_weights" position)
if(NOT position EQUAL -1)
    message(FATAL_ERROR "A style without font weights still wrote font_weights")
endif()
string(JSON legacy REMOVE "${style}" metrics fontWeights selectedTab)
luil_expect_generation("${legacy}" TRUE "a style with some font weights")
file(READ "${output}" header)
string(FIND "${header}" ".selected_tab" position)
if(NOT position EQUAL -1)
    message(FATAL_ERROR "A style without selectedTab still wrote selected_tab")
endif()

# 컨트롤 크기는 빠져도 된다. 빠진 칸은 컴파일하는 플랫폼의 내장 기본이라, 내장 스타일은 아무 칸도 적지 않는다.
luil_expect_generation("${style}" TRUE "the built-in style without control sizes")
file(READ "${output}" header)
string(FIND "${header}" ".controls" position)
if(NOT position EQUAL -1)
    message(FATAL_ERROR "The built-in style wrote control sizes and would pin one platform's sizes everywhere")
endif()
string(JSON custom SET "${style}" metrics controls "{\"minHitSize\": 0, \"controlHeight\": 36, \"knobSize\": 14.5}")
luil_expect_generation("${custom}" TRUE "a style with some control sizes")
file(READ "${output}" header)
foreach(needle
    "ui_control_sizes sizes { default_control_sizes() };"
    "sizes.control_height = 36.0f;"
    "sizes.knob_size = 14.5f;"
    "sizes.min_hit_size = 0.0f;"
    ".controls = default_style_controls(),")
    string(FIND "${header}" "${needle}" position)
    if(position EQUAL -1)
        message(FATAL_ERROR "The header with control sizes lacks: ${needle}")
    endif()
endforeach()
string(FIND "${header}" "sizes.row_height" position)
if(NOT position EQUAL -1)
    message(FATAL_ERROR "A style without rowHeight still wrote row_height")
endif()

# 나중에 생긴 중립 역할(`raisedBackground`)도 빠져도 된다. 옛 JSON은 그 자리를 notice 바탕으로 채워 전과 같게 그린다.
string(JSON legacy REMOVE "${style}" dark raisedBackground)
string(JSON legacy REMOVE "${legacy}" light raisedBackground)
luil_expect_generation("${legacy}" TRUE "a style without raisedBackground")
file(READ "${output}" header)
foreach(needle ".raised_background = 0xFF422427u" ".raised_background = 0xFFFDE7E9u")
    string(FIND "${header}" "${needle}" position)
    if(position EQUAL -1)
        message(FATAL_ERROR "A style without raisedBackground did not fall back to noticeBackground: ${needle}")
    endif()
endforeach()
string(JSON legacy REMOVE "${style}" dark thumbBackground)
luil_expect_generation("${legacy}" TRUE "a style without thumbBackground")
file(READ "${output}" header)
string(FIND "${header}" ".thumb_background = 0x2DFFFFFFu" position)
if(position EQUAL -1)
    message(FATAL_ERROR "A style without thumbBackground did not fall back to buttonPressedBackground")
endif()
# 배경 효과의 바탕이 없는 옛 JSON은 창 바탕을 그대로 쓴다. 효과가 서도 불투명해 지금과 같은 그림이다.
string(JSON legacy REMOVE "${style}" dark backdropBackground)
luil_expect_generation("${legacy}" TRUE "a style without backdropBackground")
file(READ "${output}" header)
string(FIND "${header}" ".backdrop_background = 0xFF1E1E1Eu" position)
if(position EQUAL -1)
    message(FATAL_ERROR "A style without backdropBackground did not fall back to windowBackground")
endif()
# 구문 색(`syntaxKeyword`…`syntaxFunction`)도 빠져도 된다. 옛 JSON은 구문 색 없이 같은 테마의 본문색으로 그린다.
set(syntax_keys syntaxKeyword syntaxString syntaxComment syntaxNumber syntaxType syntaxFunction)
set(legacy "${style}")
foreach(key IN LISTS syntax_keys)
    string(JSON legacy REMOVE "${legacy}" dark ${key})
    string(JSON legacy REMOVE "${legacy}" light ${key})
endforeach()
luil_expect_generation("${legacy}" TRUE "a style without syntax colors")
file(READ "${output}" header)
foreach(field syntax_keyword syntax_string syntax_comment syntax_number syntax_type syntax_function)
    foreach(needle ".${field} = 0xFFFFFFFFu" ".${field} = 0xFF1F1F1Fu")
        string(FIND "${header}" "${needle}" position)
        if(position EQUAL -1)
            message(FATAL_ERROR "A style without syntax colors did not fall back to primaryForeground: ${needle}")
        endif()
    endforeach()
endforeach()
# 하나만 빠지면 그 칸만 본문색이고 나머지는 JSON 값이다.
string(JSON legacy REMOVE "${style}" dark syntaxType)
luil_expect_generation("${legacy}" TRUE "a style without one syntax color")
file(READ "${output}" header)
foreach(needle ".syntax_type = 0xFFFFFFFFu" ".syntax_keyword = 0xFF6CB2F2u" ".syntax_type = 0xFF1D6C84u")
    string(FIND "${header}" "${needle}" position)
    if(position EQUAL -1)
        message(FATAL_ERROR "A style without syntaxType lacks: ${needle}")
    endif()
endforeach()
# 소비자가 바꾼 구문 색이 그대로 서고, 알파도 받는다.
string(JSON custom SET "${style}" dark syntaxComment "\"#11223344\"")
luil_expect_generation("${custom}" TRUE "a customized syntax color")
file(READ "${output}" header)
string(FIND "${header}" ".syntax_comment = 0x44112233u" position)
if(position EQUAL -1)
    message(FATAL_ERROR "A customized syntax color did not reach the header")
endif()
# 자리 표시 글·성공 색과 문서 tone은 빠지면 적지 않는다. 값은 struct의 기본값이고 물러설 색은 팔레트 합성이 정한다.
file(READ "${SOURCE_DIR}/assets/style.json" header_source)
luil_expect_generation("${header_source}" TRUE "the built-in style again")
file(READ "${output}" header)
foreach(needle ".placeholder_foreground = 0xA6FFFFFFu" ".success_accent = 0xFF4CC38Au" ".success_accent = 0xFF17784Au"
    ".document_change = 0.12f" ".document_search = 0.34999999999999998f")
    string(FIND "${header}" "${needle}" position)
    if(position EQUAL -1)
        message(FATAL_ERROR "The generated header lacks: ${needle}")
    endif()
endforeach()
set(legacy "${style}")
foreach(key placeholderForeground successAccent)
    string(JSON legacy REMOVE "${legacy}" dark ${key})
    string(JSON legacy REMOVE "${legacy}" light ${key})
endforeach()
foreach(key documentChange documentSearch)
    string(JSON legacy REMOVE "${legacy}" tones ${key})
endforeach()
luil_expect_generation("${legacy}" TRUE "a style without the composed colors and document tones")
file(READ "${output}" header)
foreach(field placeholder_foreground success_accent document_change document_search)
    string(FIND "${header}" ".${field}" position)
    if(NOT position EQUAL -1)
        message(FATAL_ERROR "A style without it still wrote ${field}")
    endif()
endforeach()
string(JSON broken SET "${style}" dark successAccent "\"#4cc38\"")
luil_expect_generation("${broken}" FALSE "a short success color")
# 비활성 caption 색도 같은 규칙이다. 내장 스타일은 적지 않아 합성이 비활성 글자색으로 채운다.
luil_expect_generation("${header_source}" TRUE "the built-in style without an inactive caption color")
file(READ "${output}" header)
string(FIND "${header}" ".inactive_foreground" position)
if(NOT position EQUAL -1)
    message(FATAL_ERROR "A style without it still wrote inactive_foreground")
endif()
string(JSON custom SET "${style}" light caption inactiveForeground "\"#11223344\"")
luil_expect_generation("${custom}" TRUE "a customized inactive caption color")
file(READ "${output}" header)
string(FIND "${header}" ".inactive_foreground = 0x44112233u" position)
if(position EQUAL -1)
    message(FATAL_ERROR "A customized inactive caption color did not reach the header")
endif()
string(JSON broken SET "${style}" dark caption inactiveForeground "\"#12345\"")
luil_expect_generation("${broken}" FALSE "a short inactive caption color")
string(JSON broken SET "${style}" dark caption inactiveForground "\"#123456\"")
luil_expect_generation("${broken}" FALSE "an unknown caption key (typo)")
string(JSON broken SET "${style}" tones documentSearch "1.5")
luil_expect_generation("${broken}" FALSE "a document tone above 1")
string(JSON broken SET "${style}" tones documentSerch "0.35")
luil_expect_generation("${broken}" FALSE "an unknown tone key (typo)")

string(JSON broken SET "${style}" dark raisedBackground "\"#38383\"")
luil_expect_generation("${broken}" FALSE "a short optional color")
string(JSON broken SET "${style}" light syntaxKeyword "\"#12345\"")
luil_expect_generation("${broken}" FALSE "a short syntax color")
string(JSON broken SET "${style}" dark syntaxString "\"dba184\"")
luil_expect_generation("${broken}" FALSE "a syntax color without the hash")
string(JSON broken SET "${style}" dark syntaxKeywrd "\"#6cb2f2\"")
luil_expect_generation("${broken}" FALSE "an unknown syntax key (typo)")

# 어긋난 파일은 막는다.
luil_expect_generation("[]" FALSE "a non-object root")
luil_expect_generation("{}" FALSE "an empty object")
string(JSON broken SET "${style}" dark windowBackground "\"#12345\"")
luil_expect_generation("${broken}" FALSE "a short color")
string(JSON broken SET "${style}" dark windowBackground "\"1e1e1e\"")
luil_expect_generation("${broken}" FALSE "a color without the hash")
string(JSON broken SET "${style}" dark windowBackgrund "\"#1e1e1e\"")
luil_expect_generation("${broken}" FALSE "an unknown key (typo)")
string(JSON broken REMOVE "${style}" dark noticeBackground)
luil_expect_generation("${broken}" FALSE "a missing neutral key")
string(JSON broken REMOVE "${style}" light caption closeButtonHoverForeground)
luil_expect_generation("${broken}" FALSE "a missing caption key")
string(JSON broken SET "${style}" tones pressed "1.5")
luil_expect_generation("${broken}" FALSE "a tone above 1")
string(JSON broken SET "${style}" tones pressed "\"0.5\"")
luil_expect_generation("${broken}" FALSE "a tone given as a string")
string(JSON broken SET "${style}" metrics bodyFontSize "-1")
luil_expect_generation("${broken}" FALSE "a negative metric")
string(JSON broken REMOVE "${style}" metrics)
luil_expect_generation("${broken}" FALSE "a missing metrics object")
string(JSON broken SET "${style}" metrics fontWeights bodyText "\"heavy\"")
luil_expect_generation("${broken}" FALSE "an unknown font weight name")
string(JSON broken SET "${style}" metrics fontWeights bodyText "700")
luil_expect_generation("${broken}" FALSE "a font weight given as a number")
string(JSON broken SET "${style}" metrics fontWeights bodyTxt "\"bold\"")
luil_expect_generation("${broken}" FALSE "an unknown font weight key (typo)")
string(JSON broken SET "${style}" metrics fontWeights "\"bold\"")
luil_expect_generation("${broken}" FALSE "font weights given as a string")
string(JSON broken SET "${style}" metrics controls "{\"controlHieght\": 36}")
luil_expect_generation("${broken}" FALSE "an unknown control size key (typo)")
string(JSON broken SET "${style}" metrics controls "{\"controlHeight\": \"36\"}")
luil_expect_generation("${broken}" FALSE "a control size given as a string")
string(JSON broken SET "${style}" metrics controls "{\"rowHeight\": 0}")
luil_expect_generation("${broken}" FALSE "a zero row height")
string(JSON broken SET "${style}" metrics controls "36")
luil_expect_generation("${broken}" FALSE "control sizes given as a number")
string(JSON broken SET "${style}" extra "{}")
luil_expect_generation("${broken}" FALSE "an unknown root key")
string(JSON broken SET "${style}" text lineBreak "\"newline\"")
luil_expect_generation("${broken}" FALSE "an unknown line break value")
string(JSON broken SET "${style}" text lineBrake "\"space\"")
luil_expect_generation("${broken}" FALSE "an unknown key in text (typo)")
string(JSON broken SET "${style}" text "\"space\"")
luil_expect_generation("${broken}" FALSE "a text section that is not an object")

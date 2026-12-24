# 컨트롤의 작은 표현 칸

설정·확인 화면을 짜다 보면 컨트롤마다 한두 개의 칸이 모자라 호출하는 쪽이 그림을 겹치거나 폭을 어림한다. 이 문서는 그런 칸을 모은다. 칸마다 비우면 지금과 같은 그림이다.

## 대화상자 머리의 글리프

`dialog_caption_config::glyph`(codicon 코드포인트, 0이면 없음)는 제목 앞에 16px 글리프(톱니·물음표·경고)를 둔다.

- 글리프는 제목 시작 자리(왼쪽 14)의 16px 칸 가운데, 캡션의 세로 가운데에 선다. 제목은 칸과 간격 8만큼 밀린다 — 호출하는 쪽이 따로 그려 겹치던 자리를 캡션이 정한다.
- 색은 `glyph_color`(팔레트 선택자)이고 비면 제목 글자색이다. 팔레트를 받으므로 고대비에서는 그 역할 색을 고른다.
- 꾸밈이다. 접근 이름은 제목 그대로다.

## 코드 글꼴과 폭 재기

경로·해시·식별자·패턴은 고정폭으로 읽기 좋다. 여러 줄 칸에만 있던 코드 글꼴(`text_area_config::face`)을 label과 한 줄 입력 칸에도 둔다.

- `label_config::face`·`text_input_config::face`(`text_layout_face`, 기본 `ui`). `code`면 문맥의 코드 글꼴로 그리고, 없으면 UI 글꼴이다.
- `measure_context::text_width(text, size, style, face)`가 그 글꼴로 잰다. label의 `preferred_size`·`measure_wrap`이 이 값이라 배치가 그린 폭을 안다 — 호출하는 쪽이 글자 폭을 어림하지 않는다.
- 입력 칸은 그리기·caret·누른 자리(`offset_at`)·IME 질의(`text_span_bounds`)·링크 자리·보이는 글 범위가 모두 코드 글꼴로 잰다. host는 UI 측정기를 넘기므로 코드 칸은 배치에서 고른 코드 측정기를 쓴다(여러 줄 칸의 `measure_with`와 같은 규칙).
- 문맥에 넣은 측정기(test의 고정 폭 측정기)는 글꼴보다 앞선다 — 굵기와 같은 규칙이다.
- `text_layout_face`는 `ui_element.h`가 읽도록 `text_layout_face.h`로 옮겼다. `text_layout.h`가 그것을 포함해 쓰는 쪽은 그대로다.

## 선택 묶음 칸의 안쪽 여백

`choice_group_config::segment_padding`은 선택 묶음 칸 안의 좌우 여백이다. 음수거나 유한하지 않으면 `choice_segment_padding`(14)이다. 맞춤 폭(`preferred_size`)과 그림이 같은 값을 쓰고 글은 칸 안 가운데에 선다. 좁은 칸 디자인(4~8)이나 칸 폭이 좁은 설정 화면에서 줄인다.

## 탭의 내용 맞춤 폭과 배지 자리

`tab_bar_config::width_mode = fit_content`와 `badge_placement = after_label`이다. 규칙은 [탭 막대 스타일](tab-bar-style-design.md#내용-맞춤-폭과-배지-자리)에 있다.

## 글자 단추의 치수와 꼬리 글

`text_button_config`의 끝에 붙은 칸이다. 비우면(0·음수·NaN) 지금 모양이다.

| 칸 | 기본 | 뜻 |
| --- | --- | --- |
| `font_size` | 12 | 글자 크기. 메뉴 단추·밀도 높은 도구 막대에서 줄인다. |
| `glyph_size` | 14 | 아이콘 크기. 아이콘 폭은 이 값 + 간격 6이다(`icon_width_for`). |
| `padding` | 12 | 좌우 안쪽 여백. 0은 값이다. |
| `minimum_width` | 64 | 맞춤 폭의 최소. 0이면 내용 폭이 그대로 맞춤 폭이다. |
| `content_align` | `center` | 아이콘+글 묶음을 여백 안의 남은 자리에서 가운데·앞·끝에 둔다. 목록처럼 늘린 단추에서 `start`. |
| `trailing_text` | 없음 | 오른쪽 끝에 흐린 색(`secondary_foreground`)으로 그리는 꼬리 글(단축키·개수). 글과 12 떨어진다. 고대비의 강조·위험 단추에서는 라벨과 같은 색이다. |
| `elide` | `end` | 글이 넘칠 때 줄이는 쪽(`text_elide`: 끝·가운데·앞). 경로를 단 단추는 `start`로 파일 이름을 남긴다. 접근 이름은 언제나 온전한 글이고, link 밑줄은 줄여 그린 폭만큼이다. 그리기는 `draw_text_within(..., elide)`·`elide_text_as`를 쓴다. |

- 맞춤 폭은 `여백 + 아이콘 + 글 + (꼬리 글이 있으면 12 + 꼬리 글) + 여백`과 최소 폭 중 큰 값이다. 분할 단추의 주 부분도 같은 식(`text_button_preferred_width`)을 쓴다.
- 꼬리 글은 접근 이름에 들지 않는다 — 읽는 이름은 `text`(또는 `access_name`)다. 단축키를 접근성 속성으로 알리는 일은 이 칸이 하지 않는다.
- 꼬리 글이 늘 오른쪽 끝을 차지하므로 `content_align`은 꼬리 글을 뺀 자리 안에서 정렬한다.

## 체크 상자의 크기와 모서리

- `check_config::box_size`는 체크 상자와 라디오 표시의 한 변이다. 0이면 `check_box_size`(14)다. 표시 폭(`indicator_width_for`)·맞춤 폭·누를 자리가 같은 값을 쓰고, 체크 표시와 라디오 점은 그 크기에 비례해 그린다.
- `check_config::corner_radius`는 체크 상자 모서리 반지름이다. 음수면 테마의 `control_corner_radius`(3)다. 0은 각진 상자이고, 한 변의 절반보다 크면 절반으로 다듬어 상자 밖으로 나가지 않는다. 라디오는 늘 원이라 쓰지 않는다.

## 토글 칩의 앞 글리프와 색 견본

- `check_config::chip_glyph`(codicon)와 `chip_swatch`(팔레트 선택자)는 토글 칩의 체크 자리 뒤, 글 앞에 선다. 견본은 8 원 + 간격 6, 글리프는 14 + 간격 6이다. 둘 다 있으면 견본, 글리프 차례다.
- 맞춤 폭은 켠 칩과 끈 칩이 같다 — 켜고 끌 때 칩 줄이 흔들리지 않는다. 끈 칩은 앞 표시와 글 묶음을 가운데에 둔다.
- 견본은 `group_border` 테두리를 둘러 밝은 색도 배경에서 보인다. 고대비에서는 선택자가 받은 팔레트로 색을 고르므로 앱이 고대비 색을 돌려줄 수 있다.

## 배지의 범주 색

`badge_config::tone_color`는 중립(`neutral`) 배지의 테두리와 글 색을 정하는 팔레트 선택 함수 포인터다(`ui_color (*)(const ui_color_palette&)`). 태그 범주처럼 심각도가 아닌 색 구분에 쓴다.

- 중립이 아닌 tone(`accent`·`warning`·`error`)에는 입히지 않는다 — 강조색과 심각도 색은 테마가 정한다.
- `std::function`이 아니라 함수 포인터다. `badge_config`는 literal 형이어서 `height_for`가 상수식이고, 이 성질을 지킨다. 캡처가 필요한 색은 팔레트 칸을 고르는 함수로 바꿔 쓴다.

## 토스트의 가운데 자리, 단추 폭, 줄 수

- `toast_corner::top_center`·`bottom_center`: 스택이 slot 가로 가운데에 선다. `margin`은 위·아래 가장자리에만 쓰고 `spacing`·`maximum_count`·쌓는 차례(첫 장이 모서리 쪽)는 네 모서리와 같다.
- `toast_config::action_width`: 동작 단추 폭이다. 0·음수·NaN이면 `toast_action_width`(64)다. 배치와 글 폭 예약(단추 폭 + 16, 닫기 단추가 함께 서면 그 한 변에 4를 더한다)이 같은 값을 쓴다. 라벨에 맞춘 폭은 `toast_element::action_width_for(context, label)`가 글자 단추의 맞춤 폭 식으로 잰다(64보다 작지 않다).
- `toast_config::max_lines`: 1(기본)이면 지금처럼 높이 40의 한 줄이고 넘치는 글은 끝을 줄인다 — 그리는 길도 그대로라 raster가 같다. 2 이상이면 글 폭에서 줄을 바꾸고(넘치는 마지막 줄은 끝을 줄인다) 높이는 `max(40, 줄 높이 합 + 20)`이다(`toast_element::height_for`, `preferred_size`). 단추가 있고 스타일의 단추가 32보다 크면 높이의 하한은 40이 아니라 단추 + 8이다([토스트](info-bar-design.md)).
  - 가로 스택이 폭 제한 없이 물으면 글 한 줄, 글리프, 여백, 동작 단추를 더한 폭을 답한다. 폭을 줄이면 그 폭에서 줄을 바꿔 높이도 다시 잰다.
  - 스택은 장마다 그 높이를 재서 쌓는다. 만료 흐림은 몸통 상자를 쓰므로 같은 높이다.
  - 글리프·글 덩어리·동작 단추는 토스트의 세로 가운데에 선다.

## 입력 칸의 꼬리 글과 경고 상태

- `text_input_config::trailing_text`: 글 오른쪽, 지우기·스핀 단추 앞에 흐린 색(`secondary_foreground`, 비활성이면 `disabled_foreground`)으로 그리는 꼬리 글이다(단위 "MB", 안내 "Enter").
  - 폭은 배치에서 UI 글꼴 11로 재고 간격 5를 더한다. 글이 보이는 안쪽 폭(`inner_width`)이 그만큼 줄고 그리기·caret·스크롤·누른 자리(`offset_at`)·IME 구간(`text_span_bounds`)·링크 자리가 모두 그 폭을 쓴다.
  - 본문을 표시할 폭이 0이 되어도 꼬리 글은 지우기·스핀 단추와 테두리 앞에서 줄인다. 간격을 빼고 자리가 남지 않으면 꼬리 글을 그리지 않는다.
  - 칸 폭을 정하는 쪽은 `trailing_width_for(config, context)`를 쓴다. 한 인자 판은 측정 문맥이 없어 지금처럼 단추 몫만이다 — 기존 호출이 그대로 맞는다.
  - 값이 아니라 칸의 표식이라 보조 기술의 값에 들지 않는다. 코드 글꼴 칸에서도 UI 글꼴이다.
- `text_input_config::warning`·`warning_text`: 경고 상태다. 경고 글이 있으면 `warning`으로도 본다(오류 글과 같은 규칙).
  - 테두리가 `warning_accent`다. 초점을 받으면 오류처럼 두께만 2로 늘린다.
  - 경고 글은 오류 줄과 같은 자리(`error_height_for`, 16)에 경고 글리프(`warning_accent`)를 앞세워 보조 글자색으로 그린다. 노란 계열 경고색은 밝은 바탕의 글로 읽히지 않아서다.
  - 보조 기술에는 도움말(`help`)로 읽힌다. 바뀌면 platform이 알린다.
  - 오류(`invalid`·`error`·`accessible_error`)와 함께면 오류가 이긴다 — 테두리, 아래 줄, 도움말 모두 경고를 쓰지 않는다(`warned()`가 거짓).

## 진행 막대의 구간과 심각도 색

- `progress_config::segments`: `{ value, color, label }` 목록이다. 비면 지금처럼 `value` 하나이고 그리는 길도 그대로다.
  - 있으면 `value`를 읽지 않는다. 앞 구간부터 이어 그리고 합이 1을 넘으면 넘는 몫을 자른다(`segment_extents`). 음수·NaN은 0이다.
  - 구간 전체를 트랙 모양으로 잘라 그린다 — 양 끝만 둥글다. 경계는 픽셀에 맞추고, 이웃 구간 사이에 트랙 색 틈 1px을 남긴다. 고대비에서 구간 색이 같게 접혀도 경계가 보인다.
  - `color`는 팔레트 선택 함수 포인터다(배지의 `tone_color`와 같은 까닭 — 설정이 literal로 남아 `height_for`가 상수식이다). 비면 막대의 채움 색이다.
  - 보조 기술의 값은 자른 몫의 합(`total_value`)이다. 이름(`label`)이 있는 구간은 "Used 40%, Free 30%"처럼 도움말(`help`)로 읽힌다.
- `progress_config::tone`: 채움 색의 심각도다. 비거나 `info`면 `accent`, `success`·`warning`·`error`는 그 역할색(토스트·정보 막대와 같은 `severity_color`)이다. 색 없는 구간도 따른다.

## 확인

- `tests/caption_glyph_segment_padding_tests.cpp`: 캡션 글리프가 접근 이름에 들지 않는지, 칸 여백이 맞춤 폭과 배치를 정하는지(0은 값, 음수·NaN은 기본).
- `tests/code_face_tests.cpp`: 코드 칸이 host의 UI 측정기 대신 배치의 측정기로 누른 자리와 IME 구간을 재는지(UI 칸은 지금처럼), 넣은 측정기가 글꼴보다 앞서는지, 코드 label의 맞춤 폭.
- `tests/code_face_native_tests.cpp`(Windows test 묶음): 배율 1·1.5·2에서 한글·영문·기호가 섞인 코드 label이 잰 폭에서 줄지 않고 3 좁으면 주는지(잰 폭 = 그린 폭), 코드 글꼴 폭이 고정폭인지, 코드 입력 칸의 누른 자리와 IME 구간이 코드 글꼴 폭인지.
- `tests/small_control_tests.cpp`: 글자 단추의 글자 크기·아이콘 크기·여백·최소 폭·꼬리 글이 맞춤 폭에 들어가는지와 꼬리 글이 접근 이름에 없는지, 체크 상자 크기 12가 표시 폭과 그림을 정하는지, 모서리 0은 각지고 기본·큰 값은 둥근지, 칩의 앞 글리프·견본 폭이 켜고 끈 상태에서 같은지와 견본 자리, 범주 색이 중립 배지에만 입혀지는지.
- `tests/toast_layout_tests.cpp`: 가운데 모서리 스택의 자리(배율 1·1.5, 최대 개수·margin·간격), 단추 폭 설정과 기본값·라벨 맞춤 폭, 줄 수에 따른 높이(기본 40, 줄 높이 배수 + 20, 단추 폭만큼 줄어든 글 폭), 높이가 다른 장을 쌓는 배치와 단추의 세로 가운데.
- `tests/raster_draw_tests.cpp`에서 좁은 입력 칸의 꼬리 글이 단추와 테두리를 침범하지 않는지, 빈 자리가 없으면 생략되는지 픽셀을 비교한다.
- `tests/text_input_trailing_warning_tests.cpp`: 꼬리 글 폭이 두 인자 `trailing_width_for`에 들고 한 인자 판은 그대로인지, 안쪽 폭이 줄어 마지막 글자 자리(IME 구간)와 누른 자리가 같은 스크롤로 풀리는지, 꼬리 글이 값에 없는지, 경고 줄 높이·`warned()`·도움말과 오류가 이기는 규칙, 경고·오류 테두리 색.
- `tests/progress_segment_tests.cpp`: 합이 1을 넘는 구간 자르기와 음수·NaN, 합계 값과 도움말, 구간이 차례로 그려지고 사이에 트랙 색 틈이 남는지, 색 없는 구간과 `tone`의 색.
- `tests/dialog_caption_glyph_tests.cpp`(Windows test 묶음, 글꼴을 싣는다): 배율 1·1.5·2에서 글리프가 14..30 칸의 세로 가운데에 서고, 제목이 24만큼 밀려 겹치지 않으며, 색이 팔레트 선택자의 색인지.

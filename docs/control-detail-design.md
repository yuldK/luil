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

## 확인

- `tests/caption_glyph_segment_padding_tests.cpp`: 캡션 글리프가 접근 이름에 들지 않는지, 칸 여백이 맞춤 폭과 배치를 정하는지(0은 값, 음수·NaN은 기본).
- `tests/code_face_tests.cpp`: 코드 칸이 host의 UI 측정기 대신 배치의 측정기로 누른 자리와 IME 구간을 재는지(UI 칸은 지금처럼), 넣은 측정기가 글꼴보다 앞서는지, 코드 label의 맞춤 폭.
- `tests/code_face_native_tests.cpp`(Windows test 묶음): 배율 1·1.5·2에서 한글·영문·기호가 섞인 코드 label이 잰 폭에서 줄지 않고 3 좁으면 주는지(잰 폭 = 그린 폭), 코드 글꼴 폭이 고정폭인지, 코드 입력 칸의 누른 자리와 IME 구간이 코드 글꼴 폭인지.
- `tests/dialog_caption_glyph_tests.cpp`(Windows test 묶음, 글꼴을 싣는다): 배율 1·1.5·2에서 글리프가 14..30 칸의 세로 가운데에 서고, 제목이 24만큼 밀려 겹치지 않으며, 색이 팔레트 선택자의 색인지.

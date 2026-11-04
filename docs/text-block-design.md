# 직접 그리는 글

element를 직접 짓거나 그림·도형을 칠한 뒤 그 위에 글을 얹을 때, label과 같은 규칙으로 글을 놓는다. 공개 형식은 [text_block.h](../include/luil/ui/text_block.h)의 `draw_text_block`·`measure_text_block`·`make_text_font`다.

## 문제

글을 놓는 규칙(글꼴 크기, 세로 가운데, 가로 정렬, 말줄임, 줄 바꿈, 줄 수 제한)을 한 줄 도우미(`draw_text`·`measure_text`·`elide_text`·`centered_text_baseline`)만으로 이으면 직접 그리는 element마다 같은 일을 다시 짓고, 다음과 같은 실수가 난다.

- 글꼴을 `size * scale`로 지어 시스템 글자 크기(`scaled_font_size`)를 놓친다. 스타일 치수도 거의 읽지 않는다.
- 세로 자리를 고정 픽셀(`+5 * scale`)이나 글자 크기의 비율로 잡는다.
- 가운데·끝 정렬을 손으로 잰다. 줄인 글을 원문 폭으로 재 자리가 밀리는 실수가 난다.
- 줄 바꿈을 앱마다 따로 짓는다. 글자 하나씩 재거나 글자 폭 표로 짐작하고, 배치는 한 글꼴로 재고 그리기는 다른 글꼴로 그린다.
- 그림 위 글이 읽히도록 글자를 테두리 색으로 한 번 더 그린다. 두께와 이음새가 앱마다 다르다.

## 규칙

`text_block_style` 하나가 상자에 글을 놓는 방식을 정한다. 크기·줄 높이·테두리 두께는 논리 픽셀이고 상자와 돌려받는 자리는 물리 픽셀이다.

| 칸 | 뜻 |
| --- | --- |
| `font` | 크기, `ui`/`code` 글꼴, 굵기(`weight`)·기울임(`slant`), 앱 글꼴(`typeface`) |
| `align` | 줄마다 시작·가운데·끝. 줄인 글은 줄인 폭으로 맞춘다 |
| `vertical` | 글 덩어리를 상자의 위·가운데·아래에 세운다 |
| `elide` | 한 줄 글이 넘칠 때 끝·가운데·앞을 줄인다 |
| `wrap`·`max_lines` | 폭에서 줄을 바꾸고, 넘치면 마지막 줄이 남은 글을 펴서 끝을 줄인다 |
| `line_height` | 한 줄 높이. 0이면 label의 한 줄 높이다 |
| `halo_color`·`halo_width` | 글자 둘레의 테두리. 모든 줄의 테두리를 먼저 칠하고 글자를 얹는다 |

- 글꼴은 `make_text_font`가 문맥의 글꼴과 배율, 시스템 글자 크기로 짓는다. `code` 글꼴이 문맥에 없으면 UI 글꼴이다.
- 한 줄을 가운데 세우면 baseline을 상자 높이로 잡는다. 한 줄 label이 그려 온 자리 그대로다. 여러 줄은 위·가운데·아래에서 줄 높이만큼 쌓고, 줄마다 그 줄 높이의 가운데에 baseline을 둔다.
- 줄 바꿈은 여러 줄 label·여러 줄 칸과 같은 `text_layout` 배치다. UAX #14의 후보에서 바꾸고, 후보가 없는 긴 낱말은 글자소 경계에서 바꾼다. 후보를 고르는 규칙은 `text_block_style::line_break`다([줄 나눔 규칙](line-break-design.md)). 칸이 비면 측정(`measure_text_block`)은 측정 문맥의 앱 스타일(`text.wrap_policy`)로, 배치한 줄 없이 그리는 길은 `draw_context::wrap_policy`로 푼다([줄 나눔 정책 스타일 키](wrap-policy-key-design.md)). `\n`은 줄 바꿈이다.
- 한 줄(`wrap`이 거짓)이면 글 안의 줄바꿈은 한 줄 도우미의 규칙(`single_line_break`)을 따른다.
- 상자는 자르지 않는다. 높이가 모자라면 `max_lines`로 줄을 막는다.
- 돌려받는 자리는 그린 글이 차지한 사각형이다. 글 뒤에 바탕을 깔거나 옆에 다른 그림을 이을 때 쓴다.

## 배치와 그리기가 같은 글꼴로 잰다

`measure_text_block(context, text, style, width)`는 배치에서 칸 높이를 정할 때 쓴다. 논리 픽셀로 답하고, 그리기와 같은 글꼴로 잰다.

- 문맥에 측정기가 있으면 그것으로 잰다. test와 앱 측정기의 길이다.
- 굵기·기울임을 건 글과 앱 글꼴은 기본 측정기가 모르므로 그리기와 같은 글꼴을 지어 잰다. 그 밖은 설정된 UI·고정폭 글꼴의 기본 측정기다. 굵기는 그 굵기의 진짜 face로 그린다 ([글꼴 굵기와 기울임](font-style-design.md)).
- `draw_text_block`의 layout을 받는 overload는 배치에서 잰 줄로 그린다. 그리기마다 줄을 다시 바꾸지 않는다. 받은 줄 구간이 글과 어긋나도 글 밖을 읽지 않는다.

## label과의 관계

`label_element`는 이 함수로 그리고 잰다. `label_wrap`은 `text_block_layout`의 다른 이름이다. 바탕(`notice`·`raised`)과 양옆 여백, 색 역할만 label의 몫이다.

- 한 줄 label은 줄이기·정렬·baseline이 같은 순서의 같은 식이다.
- 여러 줄 label은 줄마다 `align`을 따른다.

## 없는 기능

- 한 상자 안의 여러 모양(굵기·색·밑줄·글 안의 아이콘). `text_layout_style`에 색과 장식이 없고 cache key에 걸린다.
- 흐린 그림자. 테두리로 읽기 문제는 풀리고, 흐림은 그리기 비용이 크다.
- 글에 맞춘 둥근 바탕(알약·배지). 돌려받는 자리로 앱이 깔 수 있다.

## 검증

- `tests/text_block_tests.cpp`(글꼴 없음): 한 줄의 자연 폭과 넘침, label과 같은 줄 바꿈·줄 높이·배율 무관, 여백을 뺀 폭, 어긋난 줄 구간과 빈 글.
- `tests/text_block_native_tests.cpp`(Windows 실제 글꼴): 세 정렬의 돌려받은 자리와 실제 잉크 열, 좁은 상자의 줄임, 아래에서 쌓은 두 줄, 굵기·기울임을 건 글의 배치·그리기 폭 일치, 테두리 색이 서는지.
- 데모 "그림" 페이지: 드롭 영역의 가운데 글, 미리 보기 그림 아래쪽에 테두리를 두른 굵은 이름(두 줄까지).

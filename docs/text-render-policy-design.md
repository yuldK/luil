# 글자 그리기 품질 정책

글자 둘레의 색 번짐(LCD 서브픽셀 안티앨리어싱)은 화면 캡처, 반투명 합성, 회전·확대, 모양이 늘 같아야 하는 제품에서 바라지 않는 경우가 있다. 앱이 "항상 회색조로 그린다"를 정할 수 있도록 `text_render_policy`를 둔다.

공개 형식은 [draw_primitives.h](../include/luil/ui/draw_primitives.h)의 `text_render_policy`, `set_text_render_policy`, `text_render_policy_mode`, `effective_text_render_quality`다.

## 문제

`set_text_render_quality`는 프로세스의 값 하나다. Win32 창이 만들어질 때와 OS 설정이 바뀔 때(`WM_SETTINGCHANGE`)마다 platform이 OS의 글꼴 다듬기 설정을 읽어 이 값을 덮어쓴다. 앱이 시작할 때 한 번 정해도 곧 OS 값으로 돌아가므로, 이 값만으로는 앱이 frame마다 다시 부르는 길밖에 없다.

## 정책

```cpp
luil::set_text_render_policy(luil::text_render_policy::grayscale);  // 앱이 시작할 때 한 번
```

| 정책 | 그리는 품질 |
| --- | --- |
| `follow_system`(기본) | platform이 읽은 OS 설정 — 지금과 같다 |
| `grayscale` | OS 설정과 무관하게 회색조 |
| `subpixel_lcd` | OS 설정과 무관하게 LCD를 청한다 |

- 값은 둘로 나뉜다. platform이 읽은 OS 값(`set_text_render_quality`)과 앱의 정책이다. 그리는 품질(`effective_text_render_quality`)은 정책이 `follow_system`이면 OS 값, 아니면 정책의 값이다. 그래서 platform이 OS 설정을 다시 읽어도 정책이 남고, 정책을 `follow_system`으로 되돌리면 마지막으로 읽은 OS 값이 다시 선다.
- LCD는 청하는 것이다. 표면이 픽셀 배치를 알려야(가로 RGB) 실제로 켜진다. 투명 합성, WebView 구멍이 있는 frame, 끌기 그림자처럼 픽셀 배치를 모르는 표면(`kUnknown_SkPixelGeometry`)은 지금처럼 회색조로 낮아진다. `subpixel_lcd` 정책도 이 규칙을 넘지 않는다.
- 그리는 품질이 바뀔 때만 글 배치 cache를 비운다. 정책이 앞서는 동안 OS 값이 바뀌는 것은 저장만 한다.
- 글리프는 어느 정책에서나 소수 자리에 놓는다(픽셀 격자에 스냅하지 않는다). 자간과 caret 자리는 정책과 무관하다.
- 정책은 그리기 thread와 입력 thread(측정)가 함께 읽어 atomic이다. 품질처럼 프로세스에 하나다 — 창마다 다른 정책은 두지 않는다.

## 확인

- `tests/text_render_policy_tests.cpp`(`[text-render-policy]`): 기본이 OS 값을 따르는지, `grayscale` 정책 뒤에 platform이 OS 값을 다시 넣어도(`WM_SETTINGCHANGE` 경로가 부르는 그 함수) 회색조로 남는지, `subpixel_lcd`가 OS 표준 다듬기에서도 LCD인지, `follow_system`으로 되돌리면 마지막 OS 값이 서는지, 그리기·측정의 관문 글꼴이 정책의 가장자리 처리를 받고 늘 소수 위치인지.
- `tests/text_render_policy_raster_tests.cpp`(Windows test 묶음, 글꼴을 싣는다): `grayscale`에서 밝은·어두운 바탕에 그린 글리프에 세 채널이 다른 픽셀이 없는지, `follow_system`+ClearType이 픽셀 배치를 아는 표면에서는 색이 번지고 모르는 표면에서는 회색조인지.

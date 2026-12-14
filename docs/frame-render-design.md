# 창 없는 frame 그리기

`render_frame(frame, options)`([frame_render.h](../include/luil/app/frame_render.h))는 앱이 게시하는 `ui_frame` 한 장을 창·GPU 없이 straight alpha RGBA `ui_image`로 그린다. 문서·스토어 화면·회귀 비교용 그림을 만드는 생성기나 test가 창을 띄우지 않고 창과 같은 그림을 얻는 자리다.

```cpp
const luil::scoped_registry_font_fallback fallback {};   // 배치 전에 세운다
luil::ui_frame frame { build_frame(state, /* scale */ 2.0f) };
luil::render_options options { .width = 1600, .height = 1000, .scale = 2.0f };
options.codicon_typeface = luil::load_codicon_typeface();
const luil::ui_image image { luil::render_frame(frame, options) };
const std::vector<std::uint8_t> png { luil::encode_png(image, error) };
```

## 창과 같은 것

- **같은 그리기 경로다.** 창의 렌더러가 부르는 `draw_frame`(src/host/frame_state.cpp)을 CPU 비트맵에 부른다. 팔레트는 frame의 스타일·`appearance`(테마·accent)에서 같은 규칙으로 접고, 글자는 지금 설정된 UI·코드 글꼴로 그린다. tooltip·끌기 표시·모달 막(scrim)은 주 tree가 그리는 것이라 그대로 나온다.
- **글자 대체.** 창은 만들 때 글꼴 registry의 대체 해석기를 세운다. 창 없는 프로세스는 `scoped_registry_font_fallback`이 같은 해석기를 세우고 사라질 때 앞의 것으로 되돌린다. 글 폭은 배치가 재므로 **배치 전에** 세워야 잰 폭과 그린 글이 맞는다.
- **시각이 입력이다.** `options.now`가 그림의 시각이다 (`frame_state::now`). tooltip 지연·caret·spinner·움직이는 그림이 이 시각의 함수라 같은 입력이면 같은 그림이다.
- 글자는 회색조다 — 그림은 어느 화면의 서브픽셀 배치도 모른다 (macOS 캡처와 같다).

## popup

데스크톱의 popup은 자기 창이다. 여기서는 모바일 host처럼 주 그림 위에 겹친다 (`overlay_layer` — 아래로 번지는 그림자, 창 바탕, tree, `border`면 1px 테두리).

- 자리는 앵커 표면 기준 논리 좌표에 배율을 곱한 물리 픽셀이다. popup에 붙은 popup은 부모의 자리를 더한다. 순서는 부모 먼저이고(`order_popup_placements`), 같은 높이에서는 frame의 뒤가 위다.
- 그림 밖으로 나가면 그림 안으로 민다. 데스크톱 host가 모니터 작업 영역 안으로 미는 것과 같은 규칙이고, 작업 영역이 그림이다. 그림보다 큰 popup은 그림 크기로 자른다 (흘리기 화살표 칸은 없다).
- 보조 창(`ui_window`)·시스템 항목(`system_anchor`)에 붙은 popup과 그 하위는 그리지 않는다. `options.popups = false`면 주 tree만이다.

## 한계

- frame의 tree들은 `options.scale`로 배치된 것이어야 한다. 그리기는 다시 배치하지 않는다.
- frame의 `fonts`(글꼴 설정)는 적용하지 않는다. 지금 설정된 가족으로 그린다 — 전역 설정을 그리기가 바꾸면 같은 프로세스의 창이 흔들린다.
- 웹뷰 자리(`webviews`)·보조 창·docked 표면·caption의 OS 부분(DWM 테두리·효과)은 그리지 않는다.
- Codicons는 코어 라이브러리에 실리지 않는다. 창과 같은 아이콘이면 `options.codicon_typeface`에 `load_codicon_typeface()`를 준다.

## 검증

[frame_render_tests.cpp](../tests/frame_render_tests.cpp)는 배율 1·1.5·2에서 주 tree의 자리·바탕, 테마 선택과 frame 설정 풀기, popup 겹침(하위 popup의 앵커 더하기·부모 먼저·그림 안으로 밀기·보조 창 popup 제외·끄기), 같은 입력의 같은 그림, `scoped_registry_font_fallback`의 세움·쌓음·되돌림을 본다. 코어 test에는 OS 글꼴이 없어 글자 폭의 일치(한글·굵은 글)는 Windows 창 test 몫이다.

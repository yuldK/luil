# 컴포넌트 미리보기 그림 도구

설명서 카탈로그 카드(`docs/manual/tools/catalog.json`)에 붙는 미리보기 그림을 luil의 실제 그리기로 뽑는 실행 파일이다.
카드마다 element tree를 지어 창·GPU 없이 SkBitmap에 그리고 `docs/manual/assets/previews/<카드 id>-light.png`,
`<카드 id>-dark.png`로 쓴다. 손으로 그린 흉내가 아니라 라이브러리의 `ui_tree::draw`가 그린 픽셀이다.

## 준비물

- macOS arm64, Xcode(Apple clang), CMake 4.2 이상, Ninja.
- Skia mac-arm64 패키지(`third_party/skia-prep-mac-arm64`, `scripts/fetch_skia.ps1 -Target mac-arm64`로 받는다).
- nlohmann/json 체크아웃(`third_party/nlohmann_json` submodule). worktree처럼 submodule이 비어 있으면 다른 체크아웃의 것을 가리킨다.

## 구성·빌드·실행

경로는 예시다. Skia와 nlohmann/json 위치를 인자로 준다.

```sh
cmake -S docs/manual/tools/preview -B build/manual-preview -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DLUIL_SKIA_ROOT=/path/to/luil/third_party/skia-prep-mac-arm64 \
  -DLUIL_PREVIEW_NLOHMANN_JSON_ROOT=/path/to/luil/third_party/nlohmann_json
cmake --build build/manual-preview --target luil_manual_preview
build/manual-preview/luil_manual_preview                 # 모든 카드, 출력은 docs/manual/assets/previews
build/manual-preview/luil_manual_preview --only tab      # 한 카드만 (여러 번 줄 수 있다)
build/manual-preview/luil_manual_preview --verbose       # 무손실 WebP 크기도 함께 적는다
build/manual-preview/luil_manual_preview /tmp/out        # 다른 출력 폴더
```

처음 구성은 몇 초, 처음 빌드(luil_core 전체)는 코어 수에 따라 수 초에서 몇 분이다. 실행은 1초 안팎이다.
그림을 바꾼 뒤에는 `python3 docs/manual/tools/gen_catalog.py`로 카탈로그(`assets/catalog.js`)의 미리보기 표시를 다시 만든다.

### 어떻게 엮었나

- 저장소 파일은 고치지 않는다. 이 폴더의 `CMakeLists.txt`가 저장소 뿌리를 `add_subdirectory(... EXCLUDE_FROM_ALL)`로 들이고
  `luil::luil_core`에만 링크한다. 플랫폼 조립(`luil::luil`, AppKit host)은 세우지 않는다.
- core가 링크로 묶어 부르는 플랫폼 hook 둘을 이 실행 파일이 채운다.
  - 글꼴 자원(`platform_font_source`)은 `src/macos/macos_fonts.cpp`를 그대로 함께 컴파일한다(CoreText, `.AppleSystemUIFont`).
  - 즉시 종료(`platform_fail_fast`)는 `preview.cpp`에 있다.
- 글자 대체는 macOS host와 같은 해석기(`registry_font_resolver`)를 `set_font_fallback`으로 건다. 걸지 않으면 SF에 없는 한글이
  `.notdef`로 그려진다. Codicons는 `assets/codicons/codicon.ttf`를 `load_typeface_file`로 읽는다.
- 그리기는 `tests/raster_probe.cpp`와 `src/host/frame_state.cpp`(`draw_frame`·`draw_overlay`)가 하는 일을 옮긴 것이다.
  `raster_probe`는 codicon 글꼴을 싣지 않고 비트맵을 내주지 않아 쓰지 않는다.
- **nlohmann/json 우회**: 저장소의 `LUIL_NLOHMANN_JSON_ROOT`는 캐시 변수가 아니라 밖에서 바꿀 수 없다. 그래서 이 CMakeLists가
  `cmake/dependencies/nlohmann_json.cmake`를 먼저 include해 그 파일의 `include_guard(GLOBAL)`을 세우고, `luil_find_nlohmann_json`을
  같은 모양으로 다시 정의해 `LUIL_PREVIEW_NLOHMANN_JSON_ROOT`를 보게 한다. 저장소가 그 경로를 캐시 변수로 열면 이 우회는 지운다.

## 그림 규격

- 언제나 **640×360 픽셀(16:9)**이다. 카탈로그 칸이 16:9에 `object-fit: cover`로 담으므로 다른 비율은 잘린다.
- 논리 판은 320×180이고 배율 2로 그린다. 판에 들지 않는 카드는 확대율(`zoom`)을 두어 판을 (320z × 180z)로 키우고 배율을
  2/z로 낮춘다. 그래서 PNG는 늘 같은 크기다. 요소는 판 가운데에 둔다.
- 테마는 밝게(`-light`)·어둡게(`-dark`) 둘이다. 팔레트는 `color_palette_for(theme)`(기본 강조색 mint, 내장 스타일)다.
- **결정적이다.** 그리기 시각은 시계 원점에서 한 시간 뒤로 고정이고(`preview::now`), 움직임 줄이기가 기본으로 켜져 있다.
  같은 소스는 같은 바이트를 낸다(md5로 확인했다). 돌아가는 표시·화면 전환처럼 시각의 그림을 보여 줄 카드만 끈다.
- 상호작용 상태(hover·초점 테·caret·툴팁·끌기)는 카드의 `interaction`이 `interaction_snapshot`으로 준다.
- popup(메뉴·드롭다운·달력·콤보 후보)은 라이브러리 팩토리가 지은 `ui_popup`을 주 tree 위에 겹쳐 그린다. 겹침 그림은
  모바일 host의 것(`draw_overlay`: 그림자·창 바탕·tree·1px 테두리)과 같다.

## 카드를 더하는 법

1. `cards_*.cpp` 가운데 맞는 파일에 tree를 짓는 함수를 둔다. 설정 구조체와 팩토리는 `include/luil/ui/*.h`에서 확인하고,
   쓰임은 `tests/`와 `examples/`에서 찾아 함수 위 주석에 근거를 적는다. 지어내지 않는다.
2. 같은 파일 끝의 카드 표에 한 줄을 더한다.

```cpp
{ .id = "my-card", .zoom = 1.25f, .build = build_my_card, .interaction = my_card_interaction, .popups = my_card_popups },
```

- `id`는 `catalog.json`의 카드 id다. 카드 id가 아닌 보조 그림(`button-states`)도 둘 수 있다.
- 판 가운데 배치는 `centered_box`·`centered_row`·`centered_column`이 한다. 판 크기·배율이 필요하면 `current_board()`를 읽는다.
- 앱 메시지 자리는 `no_message()`·`no_action()`으로 채운다. 액션이 비면 "누를 수 없음"으로 서서 모양이 달라지는 element가 있다.

## 알려진 한계

- **macOS에서만 돌려 봤다.** Windows·Linux에서 돌리려면 `src/macos/macos_fonts.cpp` 자리에 그 플랫폼의 글꼴 자원
  (`platform_font_source`를 정의하는 파일, 예: Win32의 DirectWrite 쪽)이 필요하고, CMakeLists의 macOS 검사도 풀어야 한다.
  글꼴이 다르면 그림도 달라진다.
- popup은 데스크톱에서 자기 창이라 OS가 그림자와 둥근 모서리를 그린다. 여기서는 모바일 host의 겹침 그림이라 그림자가
  모바일 모양이고, `menu` 카드처럼 popup 없이 element만 그린 것은 그림자가 없다.
- 글자는 회색조 안티에일리어싱이다(표면 속성의 픽셀 배치를 정하지 않았다). 실제 renderer는 서브픽셀(`kRGB_H`)일 수 있다.
- 사진이 든 카드(`image`·`video`·`zoom-view`)는 PNG가 170–260 KB로 크다. 나머지는 대개 5–30 KB다.
- 웹뷰는 창 없이 그리면 자리 표시 글만 선다. 비디오는 재생기가 건네는 한 장(`video_config::frame`) 자리에 정지 사진을 넣었다.
- OS나 host가 그리는 서비스(파일 대화, 시스템 알림, 트레이, 작업 표시줄, 전역 단축키, 창 자체, 단축키, popup 규약)는 그리지 않는다.

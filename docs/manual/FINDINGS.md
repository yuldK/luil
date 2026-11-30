# 설명서를 쓰며 찾은 것

컴포넌트 상세 83쪽과 가이드 160쪽을 쓰면서 헤더, 예제, 설계 문서를 코드와 대조했다. 그때 드러난 **라이브러리 쪽에서 볼 것** 86항목을 모았었다.
2026-11-30에 다른 세션이 `main`에서 항목을 하나씩 다시 확인하고 고쳤다(`103a58d..c7fce9d`, 커밋 9개). 이 문서는 그 뒤의 상태다.

- **고친 것**은 §3에 한 줄씩 남겼다. 설명서도 고쳐진 코드에 맞췄다.
- **남은 것**은 §1(저장소 주인이 정할 것)과 §2(기기나 다른 OS에서 확인할 것)다.
- 줄 번호는 `c7fce9d` 기준이다. 거의 모두 코드를 읽어서 내린 결론이고, 기기나 OS에서 돌려 확인한 것이 아니다.

## 1. 정할 것 (고치지 않고 남겼다)

코드 읽기는 맞지만 설계 판단이 필요해서 고치지 않은 것이다. **권함**은 고친 세션의 추천이다.

1. **휴대폰 데모의 그룹 리스트가 터치 드래그로 흐르지 않는다.** `scroll_view_element`는 일부러 `scroll_source`를 세우지 않는 원시 창이고, 데모는 `pan_target_at`을 재정의하지 않는다(`examples/mobile_demo/lists_page.cpp`). (a) 데모의 `scroll_view_element`를 `scroll_area_element`로 바꾼다 (b) 데모의 정책이 `pan_target_at`을 재정의한다 (c) `scroll_view_config`에 흘리기 메시지를 받는 칸을 더한다(API 추가). **권함 (a)**. 기기 확인이 필요하다.
2. **"움직임 줄이기"를 보지 않는 움직임.** `image_element`의 애니메이션과 토스트의 흐려짐이다. (a) 줄이기가 켜지면 이미지는 첫 장에 멈추고 토스트는 흐려짐 없이 사라진다 (b) 그대로 두고 앱이 고르게 한다. **권함 (a)**: 시트와 화면 전환이 이미 따르는 규칙과 같아진다.
3. **Android의 비밀번호 칸은 늘 텍스트 암호 키보드를 띄운다**(`src/android/android_app.cpp:399`). (a) `input.kind`가 숫자면 숫자 암호 키보드를 띄운다(iOS와 같다) (b) 그대로. **권함 (a)**. 기기 확인이 필요하다.
4. **단축키 잡기 칸이 수식 키 없는 글자 키도 조합으로 잡는다.** 잡기가 끝나면 그 키는 문자 입력으로 가서 단축키로 오지 않는다. (a) 라이브러리가 거절한다 (b) 그대로 받고 앱이 거른다, 헤더에 적는다 (c) 그대로. **권함 (b)**: 함수 키와 Esc처럼 수식 키 없이도 단축키인 키가 있다.
5. **세로 스크롤 안의 페이저가 세로 휠을 끝 장에서도 놓지 않는다.** (a) 페이저가 처음·끝 장에서는 바깥 창으로 넘긴다 (b) 페이저는 가로 휠만 받는다 (c) 그대로. **권함 (a)**.
6. **`register_font_family`에 읽을 수 있는 face가 하나도 없으면 같은 이름의 기존 등록이 지워진다.** 헤더와 설계 문서가 정한 계약이다(버그가 아니다). (a) 그대로 (b) 기존 등록을 남긴다. **권함 (a)**.
7. **전역 단축키의 reserved 표가 macOS에도 Windows 기준이다**(`hotkey_sync.cpp`가 공유 코드다). Option+Tab처럼 macOS에서 쓸 수 있는 조합이 막힌다. (a) macOS 전용 표를 둔다 (b) 그대로. **권함 (a)**.
8. **iOS에서 메시지 박스의 버튼이 VoiceOver에 따로 서지 않을 수 있다.** iOS는 static_text를 자식째 잎으로 삼고, 메시지 박스의 root가 static_text다. (a) 메시지 박스 root의 역할을 바꾸고 본문을 static_text 자식으로 세운다 (b) iOS의 잎 규칙을 고친다 (c) 그대로. **권함 (a)**. 기기 VoiceOver 확인이 먼저다.
9. **고정 열이 있으면 테이블 머리글 경계 핸들의 접근 순서가 열 순서와 다르다.** (a) 그대로 (b) 접근 순서만 열 순서로 매긴다. **권함 (a)**: 우선순위가 낮다.
10. **열린 메뉴를 연 버튼을 다시 누를 때의 보정이 `expanded == true`인 요소에만 걸린다.** 평범한 버튼으로 연 메뉴는 다시 누르면 닫혔다 다시 열릴 수 있다. (a) popup의 anchor인 요소를 다시 누르면 닫기로 본다 (b) 그대로 두고 "메뉴를 여는 버튼은 expanded를 세운다"를 문서에 적는다. **권함 (b)**.
11. **엄격한 콤보 박스의 Enter는 텍스트가 정확히 같아야 한다**(대소문자도 가린다. 설계 문서대로다). 원천이 대소문자를 무시하고 후보를 보여 줘도 강조 없이 Enter를 치면 invalid가 나간다. (a) 그대로 (b) 정확 일치가 없고 대소문자를 접어 맞는 후보가 하나뿐이면 그것을 고른다 (c) 앱이 같음 판정 함수를 준다(API 추가). **권함 (b)**.
12. **애니메이션 바퀴 수의 규칙이 둘이다.** `make_animated_image`는 음수 전부, `ui_lottie::with_play_count`는 −1만 끝없음이다. (a) 둘 다 음수 전부로 맞춘다 (b) 그대로. **권함 (a)**.
13. **선택 그룹의 항목 id에 그룹의 `owner`가 들어가지 않는다.** 그룹이 여럿이면 값이 겹치지 않게 지어야 한다(헤더에 적었다). (a) 항목 id에 owner를 넣는다(앱의 포커스 요청 id가 바뀐다) (b) 그대로. **권함 (b)**.
14. **데모의 `--unregister-app-identity`가 알림을 거두지 않고 식별만 지운다.** 헤더는 `close_all_notifications`를 먼저 부르라고 한다. (a) 데모가 먼저 부른다 (b) 그대로. **권함 (a)**, Windows에서 돌려 확인한 뒤.
15. **휴대폰 데모의 탭 스크롤 값이 위쪽 한계로 잘리지 않는다.** (a) 데스크톱 데모처럼 레인 폭을 계산해 자른다 (b) 탭 바가 다듬은 값을 앱에 돌려주는 길을 더한다(API 추가) (c) 그대로. **권함 (a)**.
16. **명령표의 `control`이 macOS에서 Command라서 데모의 "다음 탭"(Ctrl+Tab)이 Command+Tab이 된다.** OS가 앱 전환에 먼저 가져가는 조합이다. (a) 데모가 macOS에서 다른 조합을 준다 (b) `key_chord`에 물리 Control을 나타낼 길을 더한다(API 추가) (c) 그대로. **권함 (a)**.
17. **스타일 JSON의 `text.wrapPolicy` 키가 설계 문서에만 있다.** 생성기(`cmake/generate_style.cmake`)와 `assets/style.json`에는 없고 C++ 칸 `text_style::wrap_policy`만 있다. (a) 생성기에 한 줄을 더한다 (b) 설계 문서를 "구조체로만 정한다"로 고친다. **권함 (a)**.
18. **테이블 머리글 메뉴에 키보드로 가는 길이 없다.** Shift+F10은 포커스의 조상에서 우클릭 임자를 찾는데 머리글 칸은 포커스를 받지 않는다. (a) 본문에서 셀 커서가 선 열의 머리글 메뉴를 여는 키를 둔다 (b) 머리글 칸을 Tab 자리로 만든다 (c) 그대로. **권함 (a)**.
19. **Application 키(메뉴 키)를 키 이벤트로 옮기는 코드가 없다.** (a) Win32의 VK_APPS와 Android의 AKEYCODE_MENU를 Shift+F10과 같은 길로 옮긴다 (b) 그대로. **권함 (a)**.
20. **색 값.** 라이트 팔레트의 `accent_soft`가 `accent`보다 어둡다(`assets/accents.json`). 보통 텍스트 버튼의 hover 바탕 차이가 아주 작다. 디자인 판단이다.
21. **흐려지는 중인 토스트도 본문이 누름을 받는다.** (a) 흐려지기 시작한 토스트는 누름을 받지 않는다 (b) 그대로. **권함 (a)**. 탭을 닫는 키는 앱 명령표의 몫으로 그대로 둔다.

## 1.1 고친 뒤에 새로 보인 것

설명서를 `c7fce9d`에 맞추면서 찾았다. 아직 아무도 손대지 않았다. 모두 코드를 읽은 결론이다.

- **데모의 옅은 판에서 강조 버튼의 바탕이 오히려 짙어진다.** `23ab0a7`이 `soft_button_background`·`soft_button_hover_background`에 `with_alpha(…, 0.45f)`를 건다(`examples/demo/gallery_page.cpp:598-599`). `with_alpha`는 알파를 곱하지 않고 그 값으로 바꾼다(`include/luil/theme/ui_theme.h:30-35`). 옅은 강조 바탕의 기본 알파는 0.25, hover는 0.35다(`ui_theme.h:201-202`). 그래서 0.45는 기본보다 불투명하다. 글자색 쪽(`accent_emphasis_foreground`, 0.55)은 뜻대로 옅어진다. 화면으로는 보지 않았다.
- **`root_element::add`는 nullptr를 거르지 않는다**(`src/ui/root_element.cpp:11-14`). stack·wrap·grid·layer는 이제 모두 거른다.
- **`include/luil/ui/ui_interaction.h:439`의 주석 "policy는 nullptr일 수 있고, 그 경우 텍스트 입력·휠·키 라우팅이 전부 꺼진다"가 휠에 대해서는 코드와 다르다.** 정책이 없으면 휠은 표 없는 `route_wheel`이 맡는다(`src/ui/ui_interaction.cpp:408`). 처음 목록이 이 문장의 자리를 `table_element.h`로 잘못 적어서 고친 세션이 찾지 못했다.
- **`docs/combo-box-design.md:25`는 창의 비활성화(Alt+Tab)에 popup이 남는다고 적는다.** 코드는 후보 popup의 `dismiss`가 계기를 가리지 않아 닫는다. `combo_box_element.cpp`의 주석은 고쳐졌고 설계 문서는 그대로다.
- **`examples/demo/workbench_page.h:253`의 주석 "읽기 전용 차이 보기가 이 키를 삼키므로 단추가 따로 있다"가 낡았다.** 같은 말을 하던 `.cpp` 쪽 주석은 고쳐졌다.
- **`docs/taskbar-design.md:183`과 `docs/jump-list-design.md:201`의 macOS 절은 "host가 아직 잇지 않았다"고 적는다.** 같은 문서의 머리와 `ui_platform.h`는 macOS가 한다고 적는다. 어느 쪽이 지금 상태인지 확인이 필요하다.
- `appearance_overrides`와 `apply_overrides`는 이제 새 테스트(`tests/ui_theme_tests.cpp`)가 쓴다. 라이브러리와 예제는 여전히 쓰지 않고, `font_overrides`는 어디서도 쓰지 않는다.

## 2. 확인하지 못한 것

- macOS에서 트리 테이블 행은 펼침 상태를 속성으로 내지 않는다(`src/macos/accessibility_macos.mm`: 행이 data_item이라 expanded도 disclosed도 내지 않는다). 고치려면 VoiceOver 확인과 함께 해야 한다.
- `panel_config::shadow`를 주면 창 없이 그릴 때 짙은 검은 테로 나온다. 실제 화면에서도 그런지 보지 못했다. 기존 raster 테스트는 통과한다.
- 고친 것 가운데 맥에서 돌리지 못한 것: Windows·Android·iOS 빌드와 테스트, Windows 전용 `tests/selected_nodes_tests.cpp`(dock 경계 탐침), 맥 빌드에 들지 않는 예제(`selected_nodes`, `tool_window`, `widgets`는 `-fsyntax-only`로만 확인), 휴대폰 데모의 Android 갈래, 데모 화면의 눈 확인(옅은 판 팔레트, 하위 메뉴의 Esc, 붙여넣기 버튼).
- 알고 쓸 것(고칠 것이 아니라고 본 것): `tree_column`이 `columns`에 없는 키여도 오류가 없다. macOS의 보고 훅과 파일 드롭 물러섬은 앱 delegate가 `win32::window_delegate`를 구현했을 때만 불린다. 창 밖 ghost(`drag_ghost_window`)는 `src/win32`에만 있다. `dialog_caption_element`와 `find_conflicts`를 쓰는 예제가 없다. 예제에 `user_shortcuts`를 정책에 넘기는 길이 없다.

## 3. 고친 것 (`103a58d..c7fce9d`)

동작이 바뀐 것만 풀어 적는다. macOS에서 테스트 2,254개가 통과했다(고치기 전 2,246개, 새 테스트 8개).

- `3ffe921` **`stack_element::add`와 `wrap_element::add`가 nullptr 자식을 담지 않는다.** 전에는 자식으로 남아 그리기에서 역참조했다. stack은 자리도 남기지 않는다(자리만 비우려면 `add_gap`).
- `75f909c` **내용을 하나 담는 element의 `set_content`가 앞의 내용을 갈아 끼운다.** `strip_element`, `panel_element`, `scroll_view_element`, `palette_scope_element`다. 전에는 두 번 부르면 앞의 내용이 arrange되지 않은 자식으로 남았다. `zoom_view_element`는 전처럼 두 번째에 예외를 던진다.
- `a3eee7b` **placeholder가 없는 드롭다운과 콤보 박스의 접근 이름이 `set_access_name`으로 단 이름으로 물러선다.** placeholder가 있으면 전처럼 그것이 이름이다.
- `6d16df3` **`appearance_overrides::accent_id`가 빈 문자열이면 정의로 보지 않는다.** 전에는 빈 id로 앱 설정 색을 덮었다.
- `4375516`, `23ab0a7` **예제.** 데모의 팔레트·검사기 단축키를 `match_command`로 맞춘다. 변경 작업대의 하위 메뉴에서 Esc가 한 단계만 닫는다. 탭 옮기기의 대상이 없으면 옮기지 않는다. 클립보드에 이미지가 없으면 "그림 붙여넣기"를 끈다. 옅은 판 팔레트가 강조 버튼이 읽는 색도 옅게 한다. macOS·iOS·Android 데모에 코드 폰트를 준다. 휴대폰 데모가 마지막 탭까지 닫으면 고른 탭을 비우고, 탭 바에 접근 이름을 단다. `selected_nodes`가 빈 id 대신 kind와 owner를 준다. `tool_window`가 popup을 남길 때 빈 액션을 돌려주고, 고정 메시지가 목표 값을 나른다. `widgets`의 접이식 그룹이 접혀 있으면 내용을 짓지 않는다. 데모가 옛 별칭 `luil::win32::ui_popup` 대신 `luil::ui_popup`을 쓴다.
- `976405b` **테스트.** 포커스와 기본 버튼의 우선순위를 가르는 SECTION, dock 가장자리 25% 경계의 탐침을 더했다.
- `96de52b`, `c7fce9d` **주석과 설계 문서 38곳을 코드에 맞췄다.** 동작은 바뀌지 않았다. stack 정렬, 폭 등급의 +∞, 시트 `side_width`의 방향, 선택 그룹의 fill 폭과 owner, 스크롤바의 가로 축, 테이블이 덮는 `rows` 칸, 편집 메뉴와 submit의 iOS, 정책 함수가 불리는 스레드, `route_wheel`의 이벤트 짝, `drag_start_distance`의 단위, 툴팁을 세우는 hover, 콤보 후보가 Alt+Tab에 닫히는 길, 달력 처리기의 조건, 컬러 피커의 `emit`, 슬라이더가 삼키는 키, 트레이·전역 단축키·작업 표시줄·클립보드의 macOS·iOS, macOS 창 제목과 다시 그리기 간격, 웹뷰 자리를 찾는 id, 비디오 bounds를 부르는 쪽, 체크 모양 다섯, 바퀴 수의 음수, 잉크 비율, 배지 높이, 라벨 padding, 글자 크기 표, 기본 UI 폰트와 cache, 선택 사각형의 줄 바꿈 표시, 가상 리스트의 nullptr 행, 예제와 테스트의 낡은 주석.

목록이 틀렸던 것도 있다: `sidebar_element.h`가 쓰는 `transition`은 있는 이름이다(`include/luil/ui/transition.h`). `table_element.h`에 "정책이 없으면 휠 라우팅이 꺼진다"는 문장은 없다. `selection_rects`의 1/3 문장은 헤더가 아니라 옛 설명서의 서술이었다(헤더에는 실제 규칙을 적었다).

## 4. 설명서 쪽에 남은 것

- 홈의 기능 지도(`assets/atlas.js`)가 스스로 적은 기준 커밋이 `563a855`다. 설명서의 기준(`c7fce9d`)과 다르다. 항목 157개를 새 커밋에서 다시 조사하지는 않았다.
- 플랫폼 매트릭스(`assets/platforms.js`)의 `source_commit`도 `563a855`다. `testing.html`의 "테스트 지도" 가운데 범위별 표(`SCOPE`)도 그 커밋의 값이다. 셈법을 다시 세울 수 없어 그대로 뒀다(같은 그림의 큰 파일·태그 값은 새로 셌다).
- `main`의 새 커밋은 아직 GitHub에 없다. 설명서의 "원문 보기" 링크는 `c7fce9d`를 가리키므로 `main`을 올리기 전에는 열리지 않는다. 올릴 때 커밋 해시가 달라지면 `assets/manual.js`의 `DOCS.commit`·`commitShort`와 홈(`index.html`)의 기준 커밋 표기만 고치면 된다. 줄 번호는 내용이 같으면 그대로다.

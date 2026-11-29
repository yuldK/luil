# 설명서를 쓰며 찾은 것

컴포넌트 상세 83쪽을 쓰면서 가족 문서와 헤더를 코드와 대조했다. 그때 드러난, **라이브러리 쪽에서 볼 것**을 모았다.
설명서는 모두 코드대로 썼다. 여기 적힌 것은 하나도 고치지 않았다. 고칠지는 저장소 주인이 정한다.
거의 모두 코드를 읽어서 내린 결론이고, 기기나 OS에서 돌려 확인한 것이 아니다. 줄 번호는 `103a58d` 기준이다.

## 1. 동작 (버그일 수 있거나, 알고 써야 하는 것)

- 그룹 리스트(`grouped_list_element`)를 `scroll_view_element`에 담으면 터치 드래그로 흐르지 않는 것으로 읽힌다. 터치 드래그의 임자는 정책의 `pan_target_at`이 찾는데 기본 `route_pan`은 `scroll_source`를 든 창만 찾고 `scroll_view_element`는 그것을 세우지 않는다(`ui_interaction.h:399-402`, `ui_interaction.cpp:1090-1105`). 휴대폰 데모(`examples/mobile_demo/lists_page.cpp:583-627`)도 재정의하지 않는다. 기기에서는 확인하지 않았다.
- macOS에서 트리 테이블 행은 펼침 상태를 속성으로 내지 않는다(행이 data_item이라 AXExpanded가 빠진다, `src/macos/accessibility_macos.mm:1075-1078`). VoiceOver로는 확인하지 않았다.
- `tree_column`이 `columns`에 없는 키여도 오류가 없다(들여쓰기·삼각형만 사라지고 ←→·보조 기술 펼치기는 돈다).
- `stack_element::add`·`wrap_element::add`는 nullptr를 거르지 않고 draw_children이 역참조한다(`ui_element.cpp:827-839`). grid·layer는 거른다.
- `image_element`는 reduce_motion을 보지 않는다(`image_element.cpp:514`의 draw·next_update). 애니메이션 이미지는 "움직임 줄이기" 설정에서도 돈다. (토스트 흐려짐과 같은 종류의 미정 동작)
- Android host는 비밀번호 칸이면 input.kind를 보지 않고 늘 텍스트 암호 키보드를 띄운다(`src/android/android_app.cpp:399`). 숫자 PIN 키보드를 고를 수 없다. iOS는 kind를 따른다(`src/ios/ios_app.mm:1896`).
- 단축키 잡기 칸: 포커스가 있는 동안 수식 키 없는 글자 키("N", "Shift+N")도 조합으로 잡히지만, 잡기가 끝나면 그 키는 문자 입력으로 가서 단축키로 오지 않는다. 데모의 잡기 칸도 거르지 않는다(코드로 읽은 결론).
- 세로 스크롤 안에 페이저를 두면 페이저 위의 세로 휠을 페이저가 받아 장을 넘기고, 끝 장에서도 바깥으로 넘기지 않는다(`ui_interaction.cpp:893-912, 1072`. step_wheel은 at_end를 보지 않음). 코드로 읽은 결론.
- strip_element::set_content를 두 번 부르면 앞의 내용이 자식으로 남아 arrange되지 않는다(`strip_element.cpp:15-19, 92`).
- register_font_family에 읽지 못한 face만 넘기면 같은 이름의 기존 등록까지 지워진다(`font_registry.cpp:405-411`). 앱이 등록한 가족은 글자별 대체 후보가 아니다(:587-602).
- 전역 단축키 reserved 표가 macOS에도 Windows 기준으로 적용된다(`hotkey_sync.cpp:15-37`이 공유 코드) → Option+Tab 같은 조합도 macOS에서 reserved.
- macOS의 보고 훅과 파일 드롭 물러섬(on_file_dropped)은 앱 delegate가 win32::window_delegate를 구현했을 때만 불린다(`macos_app.mm:1415, 2698`). macOS 보고 상태가 Windows보다 적다(트레이 waiting 없음 등).

## 2. 주석·설계 문서가 코드와 다른 곳

- `stack_element.h:30-31` 주석 "유연 항목이 하나라도 있으면 정렬이 뜻이 없다" — 코드는 유연 항목이 모두 상한에 섰을 때 남는 자리를 main_alignment대로 둔다(`stack_element.cpp:121-129`).
- `layout_metrics.h:32` 주석 "폭이 유한하지 않으면 compact" — 가족 문서는 코드가 +∞를 expanded로 본다고 적는다(재확인 안 함).
- `include/luil/ui/ui_interaction.h:422` 주석 "Android host만 켠다"(text_edit_menu) — iOS도 켠다(`src/ios/ios_app.mm:492`).
- `src/macos/macos_app.mm:112` 주석 "Win32·Android와 같다"(다시 그리기 간격) — 상수는 macOS·iOS 16ms, Win32·Android 33ms(`macos_app.mm:113`, `ios_app.mm:127`, `win32_window.cpp:175`, `android_app.cpp:67`).
- `include/luil/ui/sheet_host_element.h` 92행 `side_width` 주석의 방향이 코드와 반대다. 주석은 "오른쪽(서랍은 왼쪽)에 56을 남긴다", 코드(`sheet_host_element.cpp:261-264`)와 테스트(`tests/sheet_host_element_tests.cpp:623-624`)는 옆 시트가 왼쪽, 서랍이 오른쪽에 남긴다.
- `table_element.h` 주석: 테이블이 덮는 rows 필드가 주석에는 넷인데 코드는 여섯(tree_gutter·tree_keys 포함). "정책이 없으면 휠 라우팅이 꺼진다"는 휠에 대해 코드와 다르다.
- `examples/widgets/status_section.cpp:15-17`, `tests/badge_element_tests.cpp:42-43`이 "배지 폭을 잴 수 없다"고 적지만 낡았다. `badge_element.cpp:31-36`의 preferred_size가 알약 폭을 답한다.
- `badge_element.h:44` "라벨 한 줄과 같은 식"은 시스템 글자 크기 표가 서면 어긋난다(배지는 font_size + 7 고정).
- `slider_element.cpp:88-90` 주석 "끝에 닿으면 삼킨다" — 코드는 델타가 0일 때(Home·End)와 범위가 없을 때만 삼킨다(:91).
- `include/luil/ui/check_element.h:10` "넷은 …"이라 적지만 check_style 값은 다섯이다. 클래스 주석(70행)도 토글 버튼·칩이 빠졌다.
- `image_element.h:60` "−1만 끝없음" — make_animated_image는 모든 음수를 끝없음으로 받는다(`image_element.cpp:196`). with_play_count는 −1만(:371).
- `video_element.h:16` "UI thread가 set_video_bounds를 부른다"로 읽히지만 실제로 부르는 곳은 테스트뿐이다. 앱이 불러야 한다.
- `include/luil/ui/scrollbar_element.h:42` 클래스 주석 "세로 스크롤 막대다" — axis로 가로도 지원한다(`scrollbar_element.cpp:30,39,97-98,162-165`).
- text_input_config::submit 주석은 "Android"만 적지만 iOS host도 읽는다. interaction_policy 주석은 구현이 input thread에서 불린다고 적지만 make_text_edit_action은 UI thread에서도 불린다. (가족 문서에 이미 있음)
- `webview_element.h:11`: webview_config::webview가 웹뷰를 가리킨다고 적지만 어느 호스트도 읽지 않는다(element id로 찾는다). `ink.h:37`: 비율이 음수면 0이라 적지만 코드는 0~1로 자른다(`ink.cpp:178-181`). (가족 문서에 이미 있음)
- `sidebar_element.h` 주석이 `transition`이라는 이름을 쓰지만 그런 식별자는 코드에 없다.
- `combo_box_element.cpp:58` "Alt+Tab으로는 닫히지 않는다" — suggestion_popup()의 dismiss(160줄)가 계기를 가리지 않고 닫으므로 Alt+Tab에도 닫힌다.
- calendar: 버튼·키 처리기가 서는 조건(`calendar_element.cpp:258, 262`)과 헤더 주석이 다르다. color_picker emit이 같은 값을 거르지 않는다(`color_picker_element.h:130` 주석 대 `.cpp:454`). (가족 문서에 이미 있음)
- `include/luil/macos/macos_app.h:117` "창 제목은 caption.title" — application_config에는 caption 칸이 없고 title이 있다(:33). host도 config_.title로 창을 만든다(`macos_app.mm:1424`). 보조 창만 ui_window::caption.title.
- `choice_group_element.h:90`: preferred_size를 "fit의 트랙 폭"이라고만 적지만 fill일 때는 받은 폭을 그대로 답한다(`choice_group_element.cpp:275-276`).
- `docs/tooltip-design.md`와 `include/luil/ui/ui_element.h:993`의 hover_point 주석은 키보드·보조 기술·터치도 툴팁을 세우는 것처럼 읽힌다. 실제로 호버 시계를 세우는 곳은 마우스·펜 이동(`ui_interaction.cpp:4261-4304`)과 Windows 창 버튼 호버(`src/win32/caption_surface.cpp:544-551`)뿐이다. 터치는 호버를 남기지 않는다(:533).
- `fonts.h:25, 27`(set_ui_typeface_families): "빈 목록이면 Segoe UI" — 코드는 플랫폼 기본 가족(`font_registry.cpp:305-308`). "이미 생성된 화면을 갱신하지 않는다"는 절반만 맞다(폰트·레이아웃 cache는 비운다, :522-542).
- `font_scale.h:7` "Windows의 기본은 logical × scale"은 낡았다(follow_text_scale 기본 참, `win32_window.cpp:1875-1882`). `label_config::padding` 주석 "바탕이 있을 때" — 코드는 바탕이 없어도 좌우로 들인다(`label_element.cpp:89-90`).
- `ui_platform.h`의 tray/global_hotkeys/taskbar 주석과 설계 문서는 "Win32 전용"이라 적지만 macOS도 구현한다(`src/macos/macos_app.mm:1407-1411`, tray_icon_macos.mm, hotkey_macos.mm, dock_macos.mm). `app_host.h` 주석의 "받고 무시한다 (Android)"는 iOS도 해당.
- `appearance.h:38` "빈 문자열은 정의로 보지 않는다" — `appearance.cpp:6,14`는 값이 있는지만 본다. apply_overrides·appearance_overrides·font_overrides는 저장소 어디서도 쓰이지 않는다.

## 3. 예제

- `examples/demo/lists_page.cpp:219-221` 주석 "누름에 select만 낸다"가 낡았다. 누름은 move도 함께 낸다(`virtual_list_element.cpp` make_row).
- `examples/mobile_demo/tabs_page.cpp:166-178`: 마지막 탭까지 닫으면 selected_가 닫힌 키로 남는다(데스크톱 데모는 비운다).
- selected_nodes 예제는 내용 레이블에 빈 id를 쓴다(`scene.cpp:7`) → 페이저 장·dock 내용에서 id 중복.
- `examples/mobile_demo`는 code_family를 주지 않아 코드 칸이 UI 폰트(비례폭)로 그려진다.
- `examples/tool_window/main.cpp:223,225`가 popup "남기기"에 `luil::app_message {}`를 돌려준다. 빈 액션은 std::monostate인데 app_message {}는 메시지 하나로 나가서 그 frame에 "닫자고 했다"로 표시되고 Esc를 삼킨다(`src/host/popup_dismiss.cpp:14`).
- `examples/demo/popups_page.cpp:475-484`는 set_access_name만 부르고 placeholder를 비운다. 드롭다운의 접근 이름은 placeholder만 쓴다(`dropdown_element.cpp:101`) → 이름 없는 콤보 상자로 읽힌다. 콤보 박스도 안쪽 칸의 placeholder가 이름(`combo_box_element.cpp:196-201`).
- `examples/demo/gallery_page.cpp:589-603` 주석 "안의 기본 컨트롤을 옅게 그린다"가 코드와 맞지 않는다. 가지 안의 버튼은 text_button_visual::accent라 soft_button_background·accent_emphasis_foreground를 읽고, 함수가 고치는 accent·accent_hover는 읽지 않는다(`dialog_elements.cpp:170-250`). 옅어지는 것은 primary_foreground 텍스트뿐(코드로 읽은 결론).

## 4. 실제로 돌려 확인이 필요한 것

- 명령표의 control은 macOS에서 Command라서 데모의 "다음 탭"(Ctrl+Tab)이 Command+Tab이 된다(`src/ui/commands.cpp:12`). OS의 앱 전환 조합이라 앱에 오는지 돌려 보지 않음.
- macOS의 AVI·MPEG-TS: 예제 주석(`examples/video/main.cpp:413`)과 설계 문서가 다르다.
- 스타일 JSON 키 `text.wrapPolicy`가 코드·테스트에 없다(설계 문서 `docs/wrap-policy-key-design.md`에만). 가족 문서는 "JSON text.wrapPolicy"라 적는다.
- 창 밖 ghost(drag_ghost_window)는 src/win32에만 있다. macOS에서는 찾지 못함.

## 5. 앞서 적어 둔 것 (그대로다)

- `panel_config::shadow`를 주면 창 없이 그릴 때 짙은 검은 테로 나온다. 실제 화면에서도 그런지는 확인하지 못했다.
- 라이트 팔레트의 `accent_soft`가 `accent`보다 어둡다.
- 보통 텍스트 버튼의 hover 바탕 차이가 아주 작다(light E6→E4, dark 2F→34).
- 흐려지는 중인 토스트도 본문이 누름을 받는다. 토스트가 흐려지는 움직임은 "움직임 줄이기"를 보지 않는다. 라이브러리는 탭 닫기 키를 묶어 두지 않는다.
- 홈의 기능 지도(`assets/atlas.js`)가 스스로 적은 기준 커밋이 `563a855`다. 설명서의 기준(`103a58d`)과 다르다.


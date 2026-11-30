# 설명서를 쓰며 찾은 것

컴포넌트 상세 83쪽과 가이드 160쪽을 쓰면서 옛 가족 문서와 헤더, 예제를 코드와 대조했다. 그때 드러난, **라이브러리 쪽에서 볼 것**을 모았다.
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
- iOS는 static_text를 자식이 있어도 잎으로 삼아 안쪽 글을 label로 삼킨다(`accessibility_ios.mm:66-95, 103-118`). 메시지 박스의 본문 element(static_text)는 버튼과 확인 칸을 자식으로 갖는다(`message_box_element.cpp:225-259, 362`). VoiceOver에서 버튼이 따로 서지 않을 수 있다. 기기에서 확인하지 못했다.
- 고정 열이 있으면 테이블의 접근 tree에서 경계 핸들 형제의 순서가 달라진다(흐르는 열의 핸들이 고정 열의 핸들보다 앞선다, `table_element.cpp:651-662`).
- (참고) up_increases는 숫자 입력과 컬러 피커의 판이 켠다. access_range::step·page는 별점과 컬러 피커 채널이 채운다(슬라이더·프로그레스 바는 채우지 않는다).
- (참고) 길게 누르기 햅틱은 Windows뿐 아니라 macOS host도 기본으로 끈 채다(`macos_app.h:95`).
- 열린 메뉴를 연 버튼을 다시 누를 때의 보정(open_press_tree)은 accessibility().expanded == true인 요소에만 걸린다(`ui_interaction.cpp:4049-4073`). 평범한 버튼으로 연 메뉴는 다시 누르면 닫혔다 다시 열릴 수 있다(코드로 읽은 결론).
- 데모의 `chord_of(event) == palette_shortcut` 비교는 match_command보다 느슨하다(macOS에서 Control+Command+Shift+P도 연다. 코드로 읽은 결론).
- 엄격한 콤보(allow_custom=false)의 Enter 정확 일치는 `item.label == query`로 대소문자를 가린다(`combo_box_element.cpp:141`). matches가 대소문자를 무시해 후보가 보여도 강조 없이 Enter면 invalid가 나간다.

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
- `include/luil/app/app_host.h`의 ui_popup 주석 "(메뉴·드롭다운·긴 tooltip)" — 툴팁은 표면 tree가 그린다(낡은 주석으로 보임).
- `docs/scroll-area-design.md:105` scroll_source를 "생성 시점에" 세운다 — 코드는 arrange에서, 흘릴 것이 있을 때만(`scroll_area_element.cpp:107-119`). `docs/focus-reveal-design.md:41`의 ui_element_kind::scroll_view는 없는 이름.
- `ui_interaction.h:110-112`는 정책 몸통으로 좌표 짝 route_wheel(tree, x, y, delta)을 적지만 같은 헤더 :127-132는 이벤트 짝이 낫다고 한다(좌표 짝은 축을 몰라 가로 휠을 세로 창에 보낸다).
- `text_layout.h`/원재료: selection_rects가 "줄 바꿈을 넘는 선택에 글자 크기의 1/3을 더한다" — 코드는 \n으로 끝나는 줄에만 더한다(`text_layout.cpp:178-180`).
- choice_group_config::owner 주석 "같은 화면에 그룹이 여럿일 때 구분하는 키" — owner는 그룹 root id에만 들어가고 항목 id는 { choice, value }다(`choice_group_element.cpp:28, 99, 193`). 그룹 여럿이면 항목 id가 겹친다.
- 알림 제거 순서: 헤더 주석·consumer-contract.md는 close_all_notifications 뒤 unregister_app_identity인데 데모 `--unregister-app-identity`(demo_main.cpp:1614-1632)는 식별만 지운다.
- `examples/demo/workbench_page.cpp:1101` "읽기 전용 차이 보기에 포커스가 있으면 Ctrl+Z가 앱에 닿지 않는다" — 지금 코드는 읽기 전용 칸이 Ctrl+Z·Ctrl+Y를 밖으로 넘긴다(`src/ui/ui_interaction.cpp:3446-3450`).
- `include/luil/ui/ui_interaction.h:406` drag_start_distance 주석 "논리 픽셀 × scale 없이 창 좌표" — 읽기 모호하다. 비교는 창 좌표(물리 픽셀)로 한다(`ui_interaction.cpp:680`, `ui_element.h:401`).
- `examples/demo/lists_page.h:42` 주석 "세 가지 앱 상태 변화" — 메시지는 넷이다.
- `virtual_list_element.h:52-53`·`tests/virtual_list_element_tests.cpp:821` build_row가 nullptr이면 "내용 없이 배경과 선택 표시만" — 코드는 이름 한 줄을 그린다(`virtual_list_element.cpp:211-221`).
- `include/luil/ui/image_element.h:60` 바퀴 수 "−1만 끝없음" — make_animated_image는 음수를 모두 끝없음으로 받는다(`image_element.cpp:196`, `tests/image_animation_tests.cpp:400`). ui_lottie::with_play_count는 −1만이다(`:371`).
- `include/luil/app/app_delegate.h:140` 클립보드 바뀜 알림 "지금은 Win32만" — macOS(`macos_app.mm:3591-3592`)와 iOS(`ios_app.mm:1076-1077`)도 알린다.
- `examples/demo/workbench_page.cpp:1436` "왼쪽·Esc가 한 단계만 닫는다" — 같은 파일 1452행의 dismiss가 Esc에도 메뉴 전체를 닫는다.

## 3. 예제

- `examples/demo/lists_page.cpp:219-221` 주석 "누름에 select만 낸다"가 낡았다. 누름은 move도 함께 낸다(`virtual_list_element.cpp` make_row).
- `examples/mobile_demo/tabs_page.cpp:166-178`: 마지막 탭까지 닫으면 selected_가 닫힌 키로 남는다(데스크톱 데모는 비운다).
- selected_nodes 예제는 내용 레이블에 빈 id를 쓴다(`scene.cpp:7`) → 페이저 장·dock 내용에서 id 중복.
- `examples/mobile_demo`는 code_family를 주지 않아 코드 칸이 UI 폰트(비례폭)로 그려진다.
- `examples/tool_window/main.cpp:223,225`가 popup "남기기"에 `luil::app_message {}`를 돌려준다. 빈 액션은 std::monostate인데 app_message {}는 메시지 하나로 나가서 그 frame에 "닫자고 했다"로 표시되고 Esc를 삼킨다(`src/host/popup_dismiss.cpp:14`).
- `examples/demo/popups_page.cpp:475-484`는 set_access_name만 부르고 placeholder를 비운다. 드롭다운의 접근 이름은 placeholder만 쓴다(`dropdown_element.cpp:101`) → 이름 없는 콤보 상자로 읽힌다. 콤보 박스도 안쪽 칸의 placeholder가 이름(`combo_box_element.cpp:196-201`).
- `examples/demo/gallery_page.cpp:589-603` 주석 "안의 기본 컨트롤을 옅게 그린다"가 코드와 맞지 않는다. 가지 안의 버튼은 text_button_visual::accent라 soft_button_background·accent_emphasis_foreground를 읽고, 함수가 고치는 accent·accent_hover는 읽지 않는다(`dialog_elements.cpp:170-250`). 옅어지는 것은 primary_foreground 텍스트뿐(코드로 읽은 결론).
- `examples/demo/gallery_page.cpp:62` 주석 "기능 색인은 카드를 세 줄로" — 코드(310-311행)는 세 열이고 카드 15개는 5줄이다.
- `examples/widgets/choices_section.cpp:37,48` 접이식 섹션의 내용 그룹을 접힌 동안에도 지어 두고 nullptr만 넘긴다(짓는 비용은 줄지 않는다).
- `examples/tool_window/main.cpp:125-129` pin_intent가 목표 값이 아니라 뒤집는 메시지다(다른 예제의 원칙과 갈린다).
- (테스트) `tests/ui_interaction_tests.cpp:2081-2089` "초점이 이긴다" 테스트는 초점과 기본 버튼이 같은 자리라 우선순위를 가르지 못한다.
- (테스트) dock 가장자리 드롭 경계(가장 가까운 가장자리에서 25% 안쪽, `dock_element.cpp:90-97`)를 테스트는 5%·95%에서만 본다.
- 데모는 has_image를 글로만 보이고 붙여넣기 버튼을 끄지 않는다(`examples/demo/images_page.cpp:364-377`). 헤더 주석은 버튼을 켜고 끄는 근거라고 적는다.
- 데모의 make_popups가 옛 별칭 `luil::win32::ui_popup`·`luil::win32::popup_dismiss_reason`을 쓴다(새 이름은 `luil::ui_popup`, `luil::popup_dismiss_reason`).
- `examples/mobile_demo/tabs_page.cpp`: 스크롤 값을 0 밑만 자르고 위쪽 한계로는 자르지 않는다. 탭 바에 set_access_name이 없다.
- `examples/demo/tabs_page.cpp:184-192` 순서 바꾸기: 대상 탭이 없으면 find가 end()라 옮길 탭이 목록 끝에 끼워진다.

## 4. 실제로 돌려 확인이 필요한 것

- 명령표의 control은 macOS에서 Command라서 데모의 "다음 탭"(Ctrl+Tab)이 Command+Tab이 된다(`src/ui/commands.cpp:12`). OS의 앱 전환 조합이라 앱에 오는지 돌려 보지 않음.
- macOS의 AVI·MPEG-TS: 예제 주석(`examples/video/main.cpp:413`)과 설계 문서가 다르다.
- 스타일 JSON 키 `text.wrapPolicy`가 코드·테스트에 없다(설계 문서 `docs/wrap-policy-key-design.md`에만). 설명서에 남아 있던 "JSON text.wrapPolicy"라는 서술은 지웠다.
- 창 밖 ghost(drag_ghost_window)는 src/win32에만 있다. macOS에서는 찾지 못함.
- `dialog_caption_element`·`dialog_caption_config`를 쓰는 곳이 examples/·src/에 없다. `make_message_box`도 캡션을 쓰지 않는다.
- `find_conflicts`를 부르는 곳이 src/·examples/에 없다(테스트만). `text_button_config::selected`에 값을 주는 예제·테스트도 없다. `user_shortcuts`를 채운 표를 input thread 정책에 넘기는 길이 예제에 없다.
- 테이블 머리글 메뉴에 키보드 길이 없다(Shift+F10이 닿지 않음, `ui_interaction.cpp:3631` 근처. 코드로 읽은 결론, 테스트 없음).
- Application 키(VK_APPS, AKEYCODE_MENU)를 키 이벤트로 옮기는 코드가 src/·include/에 없다.

## 5. 앞서 적어 둔 것 (그대로다)

- `panel_config::shadow`를 주면 창 없이 그릴 때 짙은 검은 테로 나온다. 실제 화면에서도 그런지는 확인하지 못했다.
- 라이트 팔레트의 `accent_soft`가 `accent`보다 어둡다.
- 보통 텍스트 버튼의 hover 바탕 차이가 아주 작다(light E6→E4, dark 2F→34).
- 흐려지는 중인 토스트도 본문이 누름을 받는다. 토스트가 흐려지는 움직임은 "움직임 줄이기"를 보지 않는다. 라이브러리는 탭 닫기 키를 묶어 두지 않는다.
- 홈의 기능 지도(`assets/atlas.js`)가 스스로 적은 기준 커밋이 `563a855`다. 설명서의 기준(`103a58d`)과 다르다.


# 시스템 항목에 붙는 popup

`ui_popup::system_anchor`는 popup을 창이 아니라 라이브러리가 관리하는 시스템 항목에 붙인다. 지금 항목은 알림 영역 아이콘(`ui_frame::tray`, macOS는 메뉴 막대의 상태 항목) 하나다. 트레이 앱이 주 창을 숨긴 채 항목 아래에 luil 테마의 판(빠른 설정, 상태 요약)을 띄우는 길이다. 시스템 메뉴는 [알림 영역 아이콘](tray-icon-design.md)의 `tray_icon::menu`가 계속 맡는다.

공개 형식은 [app_host.h](../include/luil/app/app_host.h)의 `popup_system_item`·`popup_edge`·`popup_alignment`·`popup_system_anchor`·`ui_popup::system_anchor`, [ui_platform.h](../include/luil/ui/ui_platform.h)의 `ui_platform_capabilities::system_item_popups`다.

## 선언

```cpp
luil::ui_popup popup {
    .id = u8"tray-panel",
    .width = 240.0f,
    .height = 160.0f,
    .tree = make_panel_tree(),
    .dismiss = close_on_everything_but_moves,
    .system_anchor = luil::popup_system_anchor {
        .item = luil::popup_system_item::tray,
        .edge = luil::popup_edge::bottom,           // 항목의 어느 변 바깥인가
        .alignment = luil::popup_alignment::end,    // 그 변을 따라 어디에 맞추는가
        .gap = 4.0f,                                // 논리 픽셀
        .flip = true,                               // 자리가 모자라면 반대 변
    },
};
```

- `system_anchor`가 있으면 `anchor`·`x`·`y`는 쓰지 않는다. `width`·`height`·`tree`·`dismiss`·`border`·`corner`·`backdrop`·`transparent`·`placed`·`metrics`는 창 앵커 popup과 같다. `placed`는 항목 사각형 왼쪽 위 기준의 논리 픽셀이다.
- 판은 항목이 선 화면의 배율로 그린다. 주 창과 배율이 다를 수 있으니, 앱은 `metrics`([popup의 실제 크기와 배율](popup-metrics-design.md))의 배율로 tree를 배치한다.
- 이 popup에 다른 popup을 붙이는 사슬(`anchor`에 이 popup의 id)은 [popup 앵커](popup-anchor-design.md)의 사슬 규칙 그대로다.
- 앱은 열림을 `tray_icon::activate`의 `select`에서 켜고 끈다. 항목을 다시 누르는 것은 바깥 누름이 아니다.

## 자리

UI thread가 항목의 지금 화면 사각형을 읽어 core의 [system_popup.h](../src/host/system_popup.h)로 셈한다.

1. 항목이 가장 많이 걸친 화면을 고른다(`display_for_anchor`). 걸친 화면이 없으면 항목 가운데에서 가장 가까운 화면이다. 그 화면의 작업 영역이 자리의 한계이고 그 화면의 배율로 그린다. 배율이 다른 화면이 섞여도 항목이 선 화면의 것을 쓴다.
2. 논리 크기와 간격에 배율을 곱한다(`place_system_popup`). 작업 영역보다 긴 popup은 그 높이로 줄고 흘린다.
3. 고른 변 바깥의 자리(간격을 뺀 앵커 변에서 작업 영역 끝까지)가 popup보다 좁고 반대 변 쪽이 더 넓으면, `flip`일 때 반대 변에 놓는다. 둘 다 좁아도 더 넓은 쪽이고, 넓이가 같으면 고른 변을 지킨다.
4. 변을 따라 맞춘다. 위·아래 변에서는 가로(`start`가 왼쪽), 왼쪽·오른쪽 변에서는 세로(`start`가 위)다.
5. 작업 영역 안으로 민다(`clamp_popup_position`). 밀기가 맞춤보다 앞선다.

자리는 항목 사각형과 규칙만으로 정한다. `tray_icon_event::point`(커서나 단추 가운데)를 쓰지 않으므로 포인터로 열든 키보드·VoiceOver로 열든 같은 자리다.

## 수명과 닫힘

| 일 | 결과 |
| --- | --- |
| 항목이 아직 없다(트레이가 꺼졌거나 서지 않았다) | 만들지 않는다. 다음 frame에 다시 본다 (없는 창 앵커와 같다) |
| 항목이 움직이거나 크기가 바뀐다(다른 상태 항목이 늘었다, 항목 글이 바뀌었다, 화면이 바뀌었다) | 닫힘 계기 없이 새 자리로 옮긴다 |
| 선 뒤에 항목이 사라진다(`ui_frame::tray`를 뺐다) | 판을 거두고 `dismiss`에 `anchor_closed`를 묻는다 |
| 판 밖을 누른다(이 앱의 창, 다른 앱, 바탕화면) | `pointer_press_outside` |
| Esc | `escape_key` (맨 위 자식 하나만 닫는 규칙 그대로) |
| 다른 창·앱으로 옮긴다 | `activation_changed` |
| 주 창이 움직이거나 크기가 바뀐다 | `surface_moved`·`surface_resized` (모든 popup에 가는 규칙 그대로). 남으면 자리는 그대로다 |
| `item`이 바뀌거나 `system_anchor`가 서거나 빠진다 | 판을 다시 만든다 (창 앵커가 바뀐 것과 같다). 변·맞춤·간격만 바뀌면 옮기기만 한다 |

닫힘은 다른 popup처럼 메시지만 낸다. 판을 빼는 것은 앱이다.

## 미지원 플랫폼

`system_item_popups`가 거짓인 플랫폼(Win32·Android·iOS)은 이런 popup을 만들지 않고 아무 메시지도 내지 않는다. `app_host::publish_frame`이 frame을 게시하기 전에 `drop_unsupported_system_popups`로 빼므로 UI thread·입력 표면 목록 어디에도 닿지 않는다. 앱의 frame은 그대로이고, 시스템 popup이 없는 frame은 복사하지 않는다. 그 popup에 붙은 하위 popup은 앵커가 없어 사슬 규칙대로 서지 않는다. 앱은 능력으로 그 기능을 감추거나 주 창 앵커 popup으로 물러선다.

Win32는 `Shell_NotifyIconGetRect`로 같은 자리를 셈할 수 있다. 소유자 없는 popup 창의 닫힘(다른 앱 누름)과 활성화 규칙을 Windows에서 실측한 뒤 켠다.

## macOS

[macos_app.mm](../src/macos/macos_app.mm)의 popup 판 갈래다.

- 판(`LuilPopupPanel`)은 부모 창이 없고 `NSPopUpMenuWindowLevel`에 선다. 주 창이 숨어도(`main_hidden`) 선다.
- 앵커는 [tray_icon_macos.h](../src/macos/tray_icon_macos.h)의 `native_item()`이 준 상태 항목 단추의 화면 사각형이다. 화면 목록은 `NSScreen`의 `frame`·`visibleFrame`·`backingScaleFactor`다. host 화면 픽셀(점 × 주 화면 배율)로 자리를 셈하므로 배율 인자는 주 화면 배율이고, 그림은 항목 화면의 배율로 그린다.
- 항목 이동은 상태 항목 단추 창의 `NSWindowDidMoveNotification`·`NSWindowDidResizeNotification`이 `tray_icon_host::set_anchor_moved`로 알린다. frame에서 알림 영역 아이콘을 popup보다 먼저 맞춰(`apply_shell` → `update_popups`) 같은 frame의 항목 변화가 popup에 보인다.
- 키보드: 처음 보일 때 이 앱에 키 창이 없으면(앱이 뒤에 있거나 주 창이 숨었다) 판이 키 창이 된다. 비활성화 판(`NSWindowStyleMaskNonactivatingPanel`)이라 다른 창을 앞으로 세우지 않는다. 키 창이 있으면 판은 키 창이 될 수 없다 — 그 판을 눌러 키를 가져가면 키 창이던 주 창이 키를 잃어 판에 `activation_changed`가 가기 때문이다. 키는 원래 길대로 키 창이 받아 논리 초점으로 간다.
- 앱이 주 창을 숨겨 키를 잃은 것은 사용자의 전환이 아니다. 그 키 상실은 시스템 항목 판(과 그 사슬)에 `activation_changed`를 묻지 않고, 키 창이 사라졌으면 맨 위 시스템 항목 판이 키보드를 이어 받는다. 주 창에 붙은 popup의 규칙은 그대로다.
- 판이 키를 잃으면(다른 앱으로 옮겼다) `activation_changed`다.
- 시스템 항목 판이 떠 있는 동안 `NSEvent`의 전역 감시로 다른 앱의 마우스 누름을 받아 `pointer_press_outside`를 묻는다. 마우스 사건의 전역 감시에는 손쉬운 사용 권한이 필요 없다. 이 앱의 창 누름은 원래 길이 맡고, 상태 항목 누름은 이 앱의 사건이라 전역 감시에 오지 않는다.

## 확인

- [system_popup_tests.cpp](../tests/system_popup_tests.cpp)(core): 변 넷과 맞춤 셋, 간격, 자리가 없는 변의 뒤집기(메뉴 막대 위, 아래 작업 표시줄, 오른쪽 끝), 뒤집기를 끈 밀기, 양쪽이 다 좁을 때 변 지키기, 작업 영역 밀기와 긴 popup 줄이기, 200%·100%·150% 화면의 배율과 화면 고르기(걸친 항목, 화면 밖 항목, 빈 목록), 여는 길과 무관한 자리, 미지원 플랫폼이 popup을 빼고 하위 popup이 서지 않는지, 지원 플랫폼과 시스템 popup 없는 frame은 복사하지 않는지.
- `luil_macos_window_tray_popup`(창 test, [tool_window_tray.script](../tests/macos/tool_window_tray.script)): 도구 창 예제 `--tray`로 실제 상태 항목과 판을 띄운다. 입력 대본의 `tray click`(실제 마우스 누름)·`tray press`(마우스 사건 없는 누름)로 열어 `anchored`가 판이 항목 아래 4점에 오른쪽 끝을 맞춰 작업 영역 안에 섰는지 본다. 부모 창이 없고 층이 101인지, Esc·주 창 누름의 닫힘 계기, 앱이 주 창을 숨겨도 판이 남아 키보드를 이어 받고 Esc에 닫히는지, 비활성 앱·숨은 주 창에서 판이 키 창으로 열리는지, 항목 글을 늘이면 판이 따라 옮기는지, 항목을 거두면 `anchor_closed`가 오는지, `activation_changed`가 한 번도 오지 않는지.
- 다른 앱 누름(전역 감시)과 배율이 다른 두 화면의 실제 메뉴 막대는 대본이 만들 수 없어 사람 확인으로 남는다.
- 기존 `luil_macos_window_popups`와 [popup_reconcile_tests.cpp](../tests/popup_reconcile_tests.cpp)가 창 앵커 popup의 기본 동작을 지킨다.

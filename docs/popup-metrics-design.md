# popup의 실제 크기와 배율

`ui_popup::metrics`는 popup이 실제로 선 내용 영역의 물리 크기와 배율을 앱에 알린다. 앱은 그 배율로 popup의 tree를 배치한다. 보조 창의 `ui_window::metrics`, 도킹 표면의 `ui_docked_surface::metrics`와 같은 자리의 통지다.

공개 형식은 [app_host.h](../include/luil/app/app_host.h)의 `popup_metrics`·`ui_popup::metrics`다. 값 규칙은 core의 [popup_metrics.h](../src/host/popup_metrics.h)(`measure_popup`, `popup_metrics_report`)가 맡고, 각 host는 popup을 세운 값을 거기에 넘긴다.

## 왜 필요한가

popup의 tree는 앱이 물리 픽셀로 배치한다. 지금까지 앱은 주 창 metrics의 배율을 빌렸는데, 이 배율이 popup의 배율과 늘 같지는 않다.

- 시스템 항목 popup([시스템 항목에 붙는 popup](popup-system-anchor-design.md))은 항목이 선 화면의 배율로 그린다. 주 창이 200% 화면에, 메뉴 막대가 100% 화면에 있으면 배율이 다르다.
- 보조 창이나 도킹 표면에 붙은 popup은 그 표면의 배율을 쓴다.
- 화면보다 긴 popup은 보이는 높이가 줄고 내용을 흘린다. 앱은 지금까지 그 사실을 알 수 없었다.

## 선언

```cpp
popup.metrics = [](const luil::popup_metrics& metrics) {
    return luil::app_message { panel_metrics_intent { metrics } };
};
```

| 칸 | 뜻 |
| --- | --- |
| `width`, `height` | 보이는 영역의 크기(물리 픽셀). popup 창이나 판의 client다 |
| `content_width`, `content_height` | 원래 내용의 크기(물리 픽셀). 앱이 실은 논리 크기에 배율을 곱해 반올림한 값이다 |
| `scale` | 그 popup을 그리는 배율 |
| `clipped()` | 보이는 영역이 내용보다 작아 흘려 보이는가 |

tree는 내용 크기로 배치한다. 보이는 영역이 줄었으면 host가 그 차이만큼 흘린다. 흘린 양은 지금처럼 표면의 것이고 앱은 모른다.

## 언제 알리는가

| 일 | 통지 |
| --- | --- |
| popup이 처음 선다 | 알린다 |
| 값이 지난번 알린 것과 같은 frame이다 (tree만 바뀌었다, 자리만 옮겼다, 시스템 항목이 넓어져 판이 따라 옮겼다) | 알리지 않는다 |
| 열린 채 앵커가 배율이 다른 화면으로 옮긴다. 논리 자리와 크기는 그대로다 | 새 배율로 알린다 |
| 앱이 논리 크기를 바꾼다 | 알린다 |
| 작업 영역이 바뀌어 보이는 높이만 달라진다 (다른 화면으로 옮겼다) | 알린다 |
| 판을 다시 만든다 (닫았다 다시 열었다, 앵커가 바뀌었다) | 처음처럼 알린다 |
| `metrics`가 비어 있다 | 알리지 않는다. 비었다가 채우면 다음 배치에서 처음처럼 알린다 |

같은 id가 같은 앵커로 이어 실리는 동안 지난번 값을 기억한다. 견주는 값은 `popup_metrics` 전체다. 그래서 자리는 그대로이고 배율만 바뀐 경우도 알린다.

처음 frame은 popup의 배율을 아직 모른다. 앱은 그 frame에서 주 창의 배율을 빌리고, 통지가 오면 tree를 고친다. 도구 창 예제([main.cpp](../examples/tool_window/main.cpp))의 `scale_of`가 이렇게 한다.

## host

| host | 보이는 영역 | 내용 | 배율 | 알리는 때 |
| --- | --- | --- | --- | --- |
| macOS | 판의 그림 크기(작업 영역에 맞춰 준 높이) | 논리 크기 × 배율 | 앵커 표면의 배율. 시스템 항목 판은 항목 화면의 배율 | 판을 앉힐 때마다(`present_popup`) |
| Win32 | 창 너비와 보이는 높이(`viewport_height`) | 자리의 물리 크기 | 사슬 뿌리 표면의 DPI | popup 대조 뒤(`synchronize_popups`), 앵커가 옮겼을 때(`surface_scrolled`) |
| Android, iOS | layer 크기(화면 폭·높이로 자름) | 논리 크기 × 배율 | 표면의 배율 | layer를 앉힐 때마다(`place_overlays`) |

- macOS: 창이 배율만 바뀌고 물리 크기는 같아도(`windowDidChangeBackingProperties:`) 붙은 판을 다시 앉힌다.
- Win32: 앵커가 다른 DPI의 모니터로 옮기면 살아 있는 popup의 DPI도 그 값을 따른다. 전에는 popup을 만들 때만 앵커의 DPI를 받아, 열린 채 옮기면 물리 크기는 새 배율이고 그리는 배율은 옛 값으로 남았다.

## 확인

- [popup_metrics_tests.cpp](../tests/popup_metrics_tests.cpp)(core)
  - 100%·125%·150%·200%의 물리 크기와 반올림
  - 보이는 높이·너비가 한계에 걸린 popup의 보이는 영역과 내용
  - 처음 한 번 알리고 같은 값은 다시 알리지 않는다
  - 같은 논리 크기로 200% → 100% → 150% → 200% 화면을 옮긴다
  - 작업 영역만 바뀐다
  - 배율이 다른 화면에서 처음 연다
  - 구독하지 않은 popup, 나중에 구독, 구독을 끊었다 다시 한 경우
- `luil_macos_window_popup_metrics`(창 test, [tool_window_popup_metrics.script](../tests/macos/tool_window_popup_metrics.script)): 도구 창의 "Details" 카드를 연다. 대본의 `scale`이 주 창의 `backingScaleFactor`를 흉내 내 배율 변경 알림을 보낸다. 실제로 다른 화면으로 옮겼을 때와 같은 host 길이다. 확인하는 것은 다음과 같다.
  - 실제 배율에서 처음 열 때 한 번 알린다.
  - 포인터 이동으로 다시 그려도 알리지 않는다.
  - 열린 채 300%로 옮기면 660×420으로, 다시 150%로 옮기면 330×210으로 알린다.
  - 같은 배율을 두 번 줘도 한 번만 알린다.
  - 150%에서 닫았다 다시 열면 처음처럼 알린다.
  - 실제 배율로 돌아오면 알린다.
- `luil_macos_window_tray_popup`: 상태 항목 판은 열 때마다 처음 한 번 알린다. 항목이 넓어져 판이 옮겨도 다시 알리지 않는다. "Taller"로 판을 화면보다 길게 늘이면 `clipped=1`과 함께 한 번 알린다.
- 기존 popup 창 test와 [popup_reconcile_tests.cpp](../tests/popup_reconcile_tests.cpp)는 `metrics`를 쓰지 않는 popup이 지금 그대로인지 지킨다.
- 창 test를 묶어 돌리면 앱의 활성 전환이 늦게 와서 popup이 `activation_changed`로 닫히는 흔들림이 있었다. 이 변경 전부터 있던 흔들림이다. 다음처럼 막았다.
  - 대본에 `settle <active|inactive> <ms>`를 더했다. 그 활성 상태가 될 때까지 기다린다.
  - 이 test는 `--keep-popups`로 돈다. 닫힘을 보지 않으므로 늦은 활성 전환에 카드가 닫히지 않게 한다.
  - `luil_macos_window_tray_popup`의 키 창 규칙은 앱이 활성일 때만 성립한다. 앱이 끝내 활성을 얻지 못하는 세션(앞 test가 Finder에 활성을 넘겼다, 화면이 잠겼다)에서는 실패가 아니라 건너뜀이다.
- 확인하지 못한 것
  - 배율이 다른 실제 두 화면 사이의 이동. 이 기계는 화면이 하나라 흉내 배율로 대신했다.
  - Win32·Android 빌드. Win32는 이 기계에서 빌드할 수 없고, Android는 GameActivity 헤더가 없어 컴파일하지 못했다. iOS는 빌드했다.

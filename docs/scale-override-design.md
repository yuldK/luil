# 화면 배율 재정의

시스템 배율을 바꾸지 않고 창을 150%·200%로 본다. 문서 캡처, 시각 검증, 자동 test가 큰 배율의 모양을 시스템 설정과 무관하게 재현하려고 쓴다.

## 설정

- `win32::window_config::scale_override`: 0이면 지금처럼 시스템 배율(`GetDpiForWindow`, `WM_DPICHANGED`)이다. 0.5..4 안의 값이면 그 배율이다.
- 환경 변수 `LUIL_SCALE`: 설정 값이 0일 때만 읽는다. "1.5"처럼 배수로, "150%"처럼 백분율로 쓴다. 앞뒤 공백은 무시한다.
- 범위 밖·읽을 수 없는 값(0, 음수, NaN, "1.5x", 8)은 재정의가 없는 것이다. 잘못 친 값으로 창이 쓸 수 없게 커지거나 작아지지 않는다.

## 규칙

- 모든 표면(주 창·보조 창·도킹 창·popup)의 배율은 `window_surface::set_dpi` 한 곳을 지나고, 거기서 재정의를 적용한다(`dpi_with_override`). 시스템이 알린 DPI 대신 `96 × 재정의`다. 그래서 그리기, `metrics` 메시지의 `scale`, caption 띠와 창 버튼의 비클라이언트 판정, popup 자리 계산이 모두 같은 배율을 본다.
- 모니터를 옮기거나 시스템 배율이 바뀌어도 그대로다. 주 창과 보조 창은 재정의가 있으면 `WM_DPICHANGED`의 제안 사각형을 쓰지 않는다 — 배율이 그대로이니 물리 크기도 그대로다. 도킹 창은 원래 제안 사각형을 쓰지 않는다.
- 첫 크기(`initial_width`·`initial_height`, 논리 픽셀)는 재정의 배율로 물리 크기가 된다. 400×300에 1.5면 600×450이다. 저장한 배치(`initial_placement`)는 물리 픽셀이라 그대로다.
- OS가 그리는 것(작업 표시줄 아이콘 크기, 알림 영역 아이콘, 끌기 유령 창)은 모니터 배율을 따른다. 앱의 tree가 아니라서다.

## 범위 밖

- 실행 중에 재정의를 바꾸는 API는 두지 않는다. 시작 설정과 환경 변수로 정하는 시험·캡처용이다.
- macOS·Android host에는 아직 없다. 각 host의 배율 원천(backing scale, density)에 같은 helper(`host/scale_override.h`)를 끼우면 된다.

## 확인

- `tests/scale_override_tests.cpp`: 배수·백분율 읽기와 잘못된 글, 설정이 환경 변수보다 앞서는 것, 재정의가 시스템 DPI를 대신하는 것.
- `tests/win32_window_tests.cpp`(Windows test 묶음): `scale_override = 1.5`로 만든 창의 첫 `metrics` 배율이 1.5이고 논리 400×300이 600×450 물리 픽셀인지.

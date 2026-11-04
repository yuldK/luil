# 잉크 입력

펜의 압력·기울기·지우개 표식을 포인터 이벤트에 싣고, 합쳐 온 과거 표본을 하나씩 건넨다. 지우개 끝의 접촉을 삼키는 자리는 추적기에서 컨트롤러로 옮긴다. 일반 컨트롤은 지금처럼 지우개를 삼키고 [잉크 캔버스](ink-design.md)만 받는다.

공개 형식은 [ui_events.h](../include/luil/ui/ui_events.h)의 `pen_sample`, `pointer_moved_event`·`pointer_pressed_event`·`pointer_released_event`의 마지막 필드 `pen`, `pointer_cancelled_event`의 마지막 필드 `button_switch`다. 접촉과 제스처의 규칙은 [터치 제스처와 펜 입력](touch-pen-input-design.md)에 있다.

## 문제

- 공개 이벤트에 펜 값이 없다. `pointer_moved_event`·`pressed`·`released`(ui_events.h 76~146행)는 장치·포인터 id·접촉·수식 키·배율뿐이다.
- Win32는 펜 값을 읽고 버린다. `handle_pointer_message`(window_surface.cpp 1152행)가 `GetPointerPenInfo`로 `POINTER_PEN_INFO`를 복사하지만(1171행) `pointer_sample`로 옮기는 것은 배럴과 지우개뿐이다(1282~1283행). 합쳐 온 과거 표본(`GetPointerPenInfoHistory`)은 읽지 않는다.
- Android는 축을 켜지 않는다. `copy_motion`(android_app.cpp 199행)은 x·y와 휠 값만 옮기고, `start`는 `GameActivityPointerAxes_enableAxis`로 휠 축 둘만 켠다(653~654행). GameActivity는 켠 축만 옮긴다. `motion_pointer`(android_input.h 13행)는 id·도구·x·y뿐이다.
- 지우개는 추적기가 통째로 삼킨다. `pointer_sequence_tracker::accept`의 누름(pointer_sequence.cpp 44행), 취소(72행), 이동(76행), 뗌(105행)과 `cancel`(146행)이 지우개 접촉이면 아무 이벤트도 내지 않는다. 그 아래의 컨트롤러는 지우개를 볼 수 없다.
- 접촉 중 배럴 전환의 취소와 시스템 취소가 같은 `pointer_cancelled_event`다(pointer_sequence.cpp 82행). 그리던 획을 남길지 버릴지 가를 수 없다.

## 공개 형식

```cpp
// include/luil/ui/ui_events.h: 펜 하나의 표본 값이다. 펜이 낸 이동·누름·뗌만 싣는다.
//  - pressure는 0~1이다. 장치가 알리지 않으면(Win32 `PEN_MASK_PRESSURE`가 없다) 비어 있다.
//  - 기울기는 도(-90~90)이고 W3C Pointer Events의 tiltX·tiltY와 같다. 오른쪽·사용자 쪽으로 눕힌 것이 양수다.
//  - eraser는 지우개 끝이다. hover에도 실린다. 접촉이면 일반 컨트롤은 실행하지 않는다.
struct pen_sample
{
    std::optional<float> pressure {};
    float tilt_x { 0.0f };
    float tilt_y { 0.0f };
    bool eraser { false };

    [[nodiscard]] bool operator==(const pen_sample&) const noexcept = default;
};

// pointer_moved_event·pointer_pressed_event·pointer_released_event의 마지막 필드다.
// 앞 필드만 채운 기존 초기화가 그대로 마우스이고 펜 값이 없다.
std::optional<pen_sample> pen {};

// pointer_cancelled_event의 마지막 필드다. 접촉 중 배럴 버튼이 바뀌어 거둔 취소다.
// 바로 뒤에 같은 포인터의 새 누름이 온다.
bool button_switch { false };
```

비공개 형식.

- `pointer_sample`(src/host/pointer_sequence.h)의 끝에 `std::optional<float> pressure`·`float tilt_x`·`float tilt_y`를 더한다. 추적기는 펜 표본이면 세 이벤트에 `pen`을 채운다.
- `motion_pointer`(src/android/android_input.h)의 끝에 `pressure`·`tilt`·`orientation`(Android 축 값 그대로)을 더한다. 극좌표 기울기를 옮기는 순수 함수 `pen_tilt_of(tilt, orientation)`도 같은 헤더에 둔다(host test가 식을 잠근다).
- `src/win32/surface_input.h`에 순수 도우미 둘을 더한다. `pen_values_of(const POINTER_PEN_INFO&)`는 마스크를 보고 압력(0~1024를 0~1로)과 기울기를 옮겨 `pen_values`로 돌려준다. `pen_history_order(entries, last_frame)`는 과거 표본 중 보낼 것의 자리(0번 현재 표본을 뺀, 오래된 것부터)를 돌려준다. frameId는 32비트에서 돌므로 차이를 부호 있는 값으로 본다.

## 규칙

값.

- 압력은 0~1로 접는다. 접기는 추적기가 한 곳에서 한다. Android의 1을 넘는 값도 1이다. 마우스·터치는 `pen`이 없다. 펜 hover의 압력은 0이다(압력을 모르는 장치는 hover도 비어 있다).
- Win32 기울기는 `tiltX`·`tiltY`(도)를 그대로 옮긴다. 마스크가 없으면 0이다. `rotation`(펜 축 회전)은 옮기지 않는다.
- Android 기울기는 극좌표(`AXIS_TILT` θ, `AXIS_ORIENTATION` φ)를 W3C의 두 축으로 옮긴다. `tilt_x = atan(tan θ · sin φ)`, `tilt_y = atan(−tan θ · cos φ)`이고 θ가 90도면 ±90이다. 식은 host test가 잠근다.

과거 표본.

- 표본 하나가 이동 이벤트 하나다. Android가 이미 그렇다(android_input.cpp 195~197행). Win32도 같은 순서를 지킨다.
- Win32는 luil이 쥔 펜 접촉의 `WM_POINTERUPDATE`에서 `POINTER_INFO::historyCount`가 1보다 크면 `GetPointerPenInfoHistory`를 부른다. 결과는 최근 것이 앞이라 뒤집어, 현재 표본 앞에 오래된 것부터 추적기에 넣는다. 표본마다 자기 `ptPixelLocation`·`PerformanceCount`(없으면 `dwTime`)로 자리와 시각을, 자기 마스크로 압력·기울기를 옮긴다. 버튼·수식 키는 현재 표본의 값이다.
- 포인터마다 마지막으로 보낸 `frameId`를 들고 그보다 이른 표본은 거른다. 기록 조회가 실패하면 현재 표본만 보낸다. 접촉을 취소하지 않는다.
- 웹뷰가 임자인 접촉은 지금처럼 원본(`historyCount` 포함)을 중계하고 기록을 읽지 않는다.

지우개 삼킴.

- 추적기는 지우개 접촉도 누름·이동·뗌·취소로 낸다. 표식은 `pen->eraser`다. 지우개인지는 누를 때 정하고 접촉 동안 바꾸지 않는다. 지우개 접촉에는 배럴 전환이 없다.
- 컨트롤러가 이벤트를 받는 맨 앞(`interaction_controller::process`의 첫 줄, tooltip 판정보다 앞)에서 지우개 누름의 임자를 가린다. 누른 자리가 지우개를 받는 잉크 캔버스(`ink()->eraser`)면 잉크 접촉이다. 아니면 그 접촉을 "삼킨 접촉"으로 적고 아무 상태도 바꾸지 않는다. 관성·터치 조작·초점·누름 표시·tooltip·policy의 `on_press`가 그대로다. 삼킨 접촉의 이동·뗌·취소도 hover를 바꾸지 않고 사라진다.
- 삼킨 접촉은 그 포인터의 뗌·취소에 잊는다. 같은 포인터의 새 누름도 새 접촉이라 잊는다. 끊긴 잉크 접촉의 나머지(아래 끊긴 접촉)도 같은 자리에 적고, 배럴 전환 뒤의 다시 누름만 함께 삼킨다. 마우스의 이동은 버튼을 싣지 않아 삼키지 않는다(hover로 흐른다).
- 표면 쪽은 바뀌지 않는다. popup 밖 누름(window_surface.cpp 1225행), 조합 확정(1223행), 웹뷰 중계는 지금도 추적기 앞에서 지우개에 돈다.

끊긴 접촉.

- 접촉 중 배럴이 바뀌면 추적기가 내는 취소에 `button_switch`를 단다(pointer_sequence.cpp 82행). 그 밖의 취소는 거짓이다.
- 입력 큐 유실(`cancel_dropped_gestures`, ui_interaction.cpp 4299행)과 `button_switch` 취소는 잉크 접촉을 받은 표본까지로 닫는다. 남은 이벤트는 삼킨다(결정 4). `button_switch` 뒤에 오는 같은 포인터의 오른쪽 다시 누름도 남은 이벤트라 우클릭이 되지 않는다.

## 결정

**1. 펜 값의 자리.** 세 이벤트 끝의 `std::optional<pen_sample> pen` 하나다. 펜만 값이 있어 마우스의 압력 0과 "모름"이 갈리고, 앞 필드만 채운 기존 초기화가 그대로 선다. 새 이벤트 종류를 두면 펜 경로가 둘이 된다. 펜 값을 읽는 곳은 optional을 푼다.

**2. 과거 표본.** 표본마다 이동 이벤트 하나다. UI thread가 바쁠 때도 빠른 획이 매끈하고, Win32와 Android가 같은 순서라 컨트롤러와 이동을 읽는 곳은 기록을 몰라도 된다. 그만큼 raw 입력 큐(`drop_oldest` 4096)를 더 쓴다. 펜은 접촉 하나라 큐를 채울 만큼은 아니다.

**3. 지우개를 삼키는 자리.** 컨트롤러가 삼킨다. 추적기는 표식만 단다. 지우개를 받는 캔버스인지는 tree를 아는 곳만 가릴 수 있고, 표면이 가리면 UI thread가 tree에서 hit를 해야 한다. 잘못 가리면 일반 컨트롤이 실행되므로 단추·텍스트·확대 보기 위의 지우개를 test가 막는다.

**4. 끊긴 접촉.** 큐 유실과 배럴 전환은 받은 표본까지를 `end`에 `interrupted`로 닫고 남은 접촉을 삼킨다. 손잡이의 `on_release`가 유실을 알리는 것과 같다. `cancel`로 거두면 길게 쓴 획이 통째로 사라진다. 시스템 취소(손바닥 판정, 캡처 상실)는 `cancel`이다. 둘을 가르려고 `pointer_cancelled_event`에 `button_switch`가 있고, 끝 몇 점이 빠진 획이 남을 수 있다.

## 플랫폼

### Win32

- `window_surface::handle_pointer_message`만 고친다. 현재 표본은 이미 복사한 `input.pen`을 `pen_values_of`로 옮긴다. 과거 표본은 위 규칙대로 `GetPointerPenInfoHistory`를 부른다. 포인터별 마지막 `frameId`는 `pointer_owners_` 옆 멤버 하나다(window_surface.h).
- `win32_window.cpp`는 고치지 않는다.
- 합성 입력과 원격 연결은 기록이 비거나 압력 마스크가 없을 수 있다. 그때는 현재 표본과 빈 압력이다.

### Android

- `copy_motion`이 현재 표본은 `GameActivityPointerAxes_getAxisValue`로, 과거 표본은 `GameActivityMotionEvent_getHistoricalAxisValue(event, axis, pointer, position)`로 `AMOTION_EVENT_AXIS_PRESSURE`·`TILT`·`ORIENTATION`을 읽는다. 인자 순서는 축이 먼저다(GameActivityEvents.h 196행).
- `start`가 휠 축 둘 옆에서 세 축을 켠다. 켜기는 프로세스 전체 설정이다.
- 지우개는 `AMOTION_EVENT_TOOL_TYPE_ERASER`(이미 `sample.eraser`), 손바닥 취소는 `FLAG_CANCELED`(이미 `canceled`)다. Java 소스·JNI·framework 호출이 없다. adb 주입은 압력과 기울기를 주지 못한다.

## 확인

- [pointer_sequence_tests.cpp](../tests/pointer_sequence_tests.cpp): 지우개 접촉이 표식을 단 누름·이동·뗌·취소로 나오는 것, 배럴 전환의 취소만 `button_switch`인 것, 압력·기울기가 세 이벤트에 실리고 터치에는 `pen`이 없는 것.
- [android_input_tests.cpp](../tests/android_input_tests.cpp): 지우개 표식, 압력 접기, 극좌표 기울기 식, 과거 표본 축 값의 순서. Android 구성의 `luil_core_tests`에만 있다.
- [surface_input_tests.cpp](../tests/surface_input_tests.cpp)(`luil_tests`): `pen_values_of`의 마스크와 `pen_history_order`(뒤집기, 보낸 `frameId` 거르기, 32비트 경계).
- 일반 컨트롤의 삼킴은 컨트롤러 test가 맡는다([잉크 캔버스](ink-design.md#확인)의 `tests/ink_canvas_tests.cpp`).
- `luil_pointer_integration`([pointer_integration_runner.cpp](../tests/pointer_integration_runner.cpp)): 합성 펜으로 일반 컨트롤 위의 지우개가 클릭이 되지 않는 것과 캔버스에 닿은 압력을 본다.

## 범위 밖

- 펜 축 회전(`rotation`·twist), 펜 버튼 둘째(`BUTTON_STYLUS_SECONDARY`를 따로 가르기), 접촉 크기.
- 웹뷰에 보내는 펜 원본의 변경, 마우스·터치의 압력, 움직임 예측.

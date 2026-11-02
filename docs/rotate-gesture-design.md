# 두 손가락 회전

확대 보기의 두 접촉이 핀치와 함께 회전도 알리게 한다. 컨트롤러가 두 손가락을 잇는 선의 방향 변화를 재어 `rotate_by(각도, 기준점)` 메시지를 보내고, 각도는 앱이 든다. 돌려서 그리고 누른 자리를 가리는 일은 내용 요소가 맡는다. 키보드는 Shift+좌우 화살표와 Shift+Home이 같은 메시지를 낸다.

공개 형식은 [ui_element.h](../include/luil/ui/ui_element.h)의 `zoom_source::rotate_by`, [zoom_view_element.h](../include/luil/ui/zoom_view_element.h)의 `zoom_view_config::rotate_by`·`rotation`·`rotation_step`과 `rotate_about`·`rotate_point`·`rotated_bounds`, [ui_interaction.h](../include/luil/ui/ui_interaction.h)의 `touch_gesture_config::rotate_enabled`·`minimum_rotation_angle`이다.

## 문제

- 둘째 접촉은 컨트롤러가 가져간다. 같은 확대 보기의 대기·이동 접촉에 합류한 둘째 손가락만 받고 다른 추가 손가락은 삼키므로(`interaction_controller::process_touch_press`), 내용 요소와 앱은 두 손가락의 위치를 받지 못한다. 앱이 회전을 직접 지원할 길이 없다.
- 컨트롤러는 두 점의 가운데 이동(`pan_by`)과 거리 비율(`zoom_by`)만 잰다(`process_touch_move`의 `touch_phase::pinching`). 선의 방향은 읽지 않는다.
- [터치 제스처와 펜 입력](touch-pen-input-design.md)은 회전을 후속 범위로 남겼다. 터치는 `WM_POINTER` 접촉으로만 받고 OS 제스처를 섞지 않는 계약이라 OS가 대신 주지도 않는다.
- 그림을 돌리는 것은 이미 된다. spinner가 `canvas.rotate`로 돌고 그 각도(`spinner_angle`)는 도다. 없는 것은 입력과 계약이다. 내용에 회전을 알리는 메시지, 손가락 아래의 내용을 지키는 식, 키보드 대안이다.

## 공개 형식

```cpp
// include/luil/ui/ui_element.h: `zoom_source`의 마지막 필드다. 앞 필드만 채운 기존 초기화가 그대로 선다.
// 내용을 `degrees`만큼 돌리자는 메시지다. 기준점은 `zoom_by`와 같다 (보기 가운데 기준 논리 픽셀).
// 비어 있으면 컨트롤러가 각도를 재지도 않는다.
std::function<input_action(float degrees, zoom_point anchor)> rotate_by {};
```

```cpp
// include/luil/ui/zoom_view_element.h
struct zoom_view_state
{
    float zoom { 1.0f };
    zoom_point origin {};
    // 도다. 시계 방향이 양수이고 (-180, 180]로 접는다.
    float rotation { 0.0f };
};

// zoom_view_config의 마지막 필드들이다.
std::function<input_action(float degrees, zoom_point anchor)> rotate_by {};
float rotation { 0.0f };       // 앱이 든 지금 각도 (도)
float rotation_step { 15.0f }; // 키 한 번의 각도 (도). 유한한 양수이고 180 이하

// 기준점 아래의 내용을 두고 `degrees`만큼 돌린 상태다. 원점은 규칙의 식대로 움직이고 `rotation`은 접은 합이다.
[[nodiscard]] zoom_view_state rotate_about(const zoom_view_config& config, zoom_point viewport, float degrees, zoom_point anchor) noexcept;
// 원점 둘레로 `degrees`만큼 돌린 점이다. 누른 점을 내용 쪽으로 되돌릴 때는 `-degrees`를 준다. 유한하지 않은 각도는 점 그대로다.
[[nodiscard]] zoom_point rotate_point(zoom_point point, float degrees) noexcept;
// 네 꼭짓점을 원점 둘레로 돌린 경계 상자다. 0도면 그대로다.
[[nodiscard]] rect_f rotated_bounds(const rect_f& bounds, float degrees) noexcept;
```

```cpp
// include/luil/ui/ui_interaction.h: `touch_gesture_config`의 마지막 필드들이다 (`operator==`는 기본이라 따라온다).
// 같은 확대 보기의 핀치가 각도도 알린다. 보기가 `rotate_by`를 줘야 선다.
bool rotate_enabled { true };
// 쌓인 각도(도)가 이만큼 되어야 회전이 선다.
float minimum_rotation_angle { 6.0f };
```

앱은 `pan_by`·`zoom_by`처럼 지금 상태에 메시지를 적용한다. 돌린 내용의 경계 상자는 앱이 `content_bounds`에 준다.

```cpp
else if (const auto* const rotate { message.get<rotate_intent>() }; rotate != nullptr)
    state_ = luil::rotate_about(config(), viewport_, rotate->degrees, rotate->anchor);
// config()
.rotate_by = [](const float degrees, const luil::zoom_point anchor) { return luil::make_app_action(rotate_intent { degrees, anchor }); },
.rotation = state_.rotation,
.content_bounds = luil::rotated_bounds(page_bounds, state_.rotation),
```

- 기존 도우미(`zoom_about`·`pan_by`·`zoom_to_fit`)와 `zoom_view_element::state()`는 `rotation`을 접어 그대로 돌려준다. `{ 1.0f, {} }` 같은 기존 초기화는 0도다.
- `rotate_about`은 경계를 다듬지 않는다. 각도가 바뀌면 `rotated_bounds`도 바뀌므로, 다듬기는 새 각도의 경계를 담은 config로 `zoom_about(config, viewport, 1.0f, {})`를 불러 한다. 데모의 `build`가 이미 하는 일이다. 배치도 같은 식으로 다듬는다.
- 생성자는 유한하지 않은 `rotation`과 범위 밖 `rotation_step`을 `invalid_argument`로 거절한다.

## 규칙

각도와 식.

- 각도는 도이고 시계 방향이 양수다. `SkCanvas::rotate`와 같은 쪽이라 내용 요소가 `canvas.rotate(rotation)`에 그대로 먹이고, 값이 커지는 쪽이 양수라는 [스프링](spring-design.md)의 규칙과도 같다.
- 내용 좌표 `p`의 위치는 `origin + zoom × R(rotation) p`다 ([확대 보기](zoom-view-design.md)의 식에 `R`을 더한 것). `R`은 화면(아래가 +y)에서 양수가 시계 방향인 회전이고, 중심은 내용 좌표의 원점이다. 가운데에서 돌리려면 경계를 원점 중심으로 둔다.
- 기준점 고정 식은 `origin' = anchor − R(δ)(anchor − origin)`이다. 기준점 아래의 내용은 제자리이고, 배율과 지금 각도에 상관없다.
- 원점·기준점·이동량은 보기 가운데 기준 논리 픽셀이다. 회전한 뒤에도 `pan_by`의 이동량은 손가락이 움직인 화면 방향 그대로다.

컨트롤러.

- 핀치의 이동마다 두 점을 잇는 선의 이전·현재 방향에서 `δ = atan2(외적, 내적)`을 얻는다. 값은 (-180, 180]이라 선이 왼쪽을 가리키는 방향(±180도)을 건너도 작은 값이다. 이전 방향은 이동을 반영하기 전의 `contact.last_x`·`last_y`와 `second` 좌표에서 구한다. 거리(`old_distance`)와 같은 방식이라 저장하는 필드가 없다.
- 거리 규칙은 배율과 같다. 이전·현재 간격이 모두 `minimum_pinch_distance` 이상일 때만 `δ`를 재고 쌓는다. 겹친 손가락의 방향은 불안정하다.
- 문턱. 잰 `δ`를 부호째 쌓는다. 합의 절댓값이 `minimum_rotation_angle`에 닿으면 회전이 서고 그 쌍이 끝날 때까지 유지한다. 서는 이벤트가 쌓은 합 전체를 한 번에 보내고 이후는 이벤트마다 `δ`를 보낸다. 서기 전에는 보내지 않는다. 확대와 이동은 문턱과 무관하게 나간다.
- 쌓는 값과 서 있는지는 접촉 쌍의 것이다. 하나를 떼면 지워지고, 남은 접촉에 새 둘째가 합류하면 0에서 다시 쌓는다.
- 발행 순서는 `pan_by`, `zoom_by`, `rotate_by`다. 기준점은 `zoom_by`와 같은 현재 가운데다. 앱은 셋을 지금 상태에 차례로 적용한다.
- 보기에 `rotate_by`가 있어야 잰다. 접촉 쌍은 지금처럼 `zoom_by`·`pan_by`가 있어야 선다. `rotate_by`가 없는 보기는 핀치만 한다. 접촉 중에 최신 tree의 보기가 `rotate_by`를 잃으면 회전만 멈추고 접촉은 취소하지 않는다.
- 진행 중에 `rotate_enabled`를 끄면 그 접촉의 회전만 멈추고 핀치와 이동은 이어진다. 다시 켜도 되살아나지 않는다. 설정은 `pinch_enabled`처럼 누른 접촉이 든 것이라, 첫 손가락을 떼고 새 손가락이 합류한 쌍도 그 접촉이 끝날 때까지 돌리지 않는다. `pinch_enabled`를 끄면 지금처럼 두 접촉을 함께 취소한다.
- `minimum_rotation_angle`은 유한한 양수여야 한다(`valid_touch_gesture_config`). 잘못된 설정은 거절되고 기존 설정이 남는다.
- 취소, 입력 큐 유실, 표면 소멸, 마우스·펜의 새 누름은 핀치와 같이 두 접촉을 함께 거둔다. 마우스·펜에는 회전이 없다. 핀치가 섞인 접촉이 경계 쓸기를 알리지 않는 규칙도 그대로다.

내용.

- `zoom_view_element`는 `rotation`을 배치·그리기에 쓰지 않는다. 경계(`overlap`·`contain`), `zoom_to_fit`, 두 번 탭 맞춤, 경계 쓸기가 돌린 내용을 보려면 앱이 `content_bounds`에 `rotated_bounds`를 준다. 안 주면 돌리기 전의 경계를 본다. `contain`은 돌린 상자의 빈 모서리를 막지 못한다.
- 내용은 지금처럼 한 번 배치된다. slot은 `content_bounds`가 정하고, 내용은 자기 원점의 화면 자리를 `slot − 돌린 경계의 왼쪽 위 × 배율`로 얻는다.
- 자식을 돌릴 때는 자리만 돌린다. 글자가 선 채 회전한 자리의 축 정렬 slot을 주면 기본 `hit_test`, 접근성 bounds, popup 앵커, IME caret이 그대로 맞는다. 글을 눕히지 않는다.
- 요소 하나를 통째로 돌려 그리는 내용은 가상 함수 `ui_element::hit_test`를 재정의해 누른 점을 `rotate_point(점, -rotation)`으로 되돌린다. 그 요소의 접근성 bounds는 축 정렬인 slot이다.

키보드.

- 초점 있는 보기에 `rotate_by`가 있을 때만 쓴다. Shift+←는 `-rotation_step`, Shift+→는 `+rotation_step`, Shift+Home은 0도 복귀다 (`rotate_by(-rotation, {})`). 발행본이 이미 0도면 키만 소비하고 메시지는 없다. 기준점은 보기 가운데다.
- `rotate_by`가 없으면 Shift+화살표는 지금처럼 이동이다. Ctrl이 든 키는 앱 단축키로 남는다(`zoom_source::on_key`의 기존 규칙). 키는 `zoom_view_element::keys`에서 처리하고 문자 입력 경로는 고치지 않는다.

움직임·접근성.

- 손가락을 따르는 직접 조작이라 [움직임 줄이기](reduce-motion-design.md)와 닿지 않는다. 키 한 번의 각도를 앱이 부드럽게 잇는다면 그 앱이 `motion_duration`·`spring_to`를 거친다. 거리는 `zoom_source::scale`로 나눈 논리 픽셀이고 각도는 배율과 무관하다. 테마·고대비와 닿는 곳이 없다.
- `access_range`는 배율 그대로다. 각도를 접근성에 싣지 않는다(결정 6).

## 결정

**1. 회전의 뜻.** 컨트롤러는 `rotate_by`로 알리기만 하고 각도는 앱이 든다. 내용 요소가 돌려서 그리고, 자식은 회전한 자리의 slot에 놓고, 통째로 돌려 그리는 요소는 `hit_test`를 재정의한다. 보기가 내용을 돌리면 축 정렬 `bounds()`를 읽는 hit test, 접근성 bounds, popup 앵커, IME caret에 모두 역변환이 필요하고, 그림 배율·배치 배율·hit test 좌표가 같다는 확대 보기의 불변식도 깨진다. 그래서 글자와 칸이 든 화면을 통째로 돌릴 수는 없다.

**2. 대상.** `zoom_source`를 확장해 확대 보기가 회전도 받는다. 핀치와 접촉 쌍, 수명, 취소, 설정 변경이 같은 코드를 쓰고 보기 하나가 확대·이동·회전의 임자다. 돌릴 내용은 `zoom_view_element`로 감싸야 한다.

**3. 한 쌍이 하는 일과 문턱.** 한 쌍이 확대·이동·회전을 모두 낸다. 회전만 문턱으로 잠그고, 서는 순간 쌓은 합을 한 번에 보낸다. 합을 버리면 내용이 손가락보다 문턱만큼 덜 돈 채 남는다. 대신 서는 이벤트에서 내용이 약 6도를 한 번에 돈다.

**4. 켜는 길.** 보기의 `rotate_by`가 비면 회전을 끈다(`edge_swipe`와 같다). 쓰지 않는 앱의 동작이 그대로이고, 메시지 없이 켠 보기가 생기지 않는다. 설정의 `rotate_enabled`는 창 전체의 끔이다.

**5. 키보드 대안.** Shift+←/→/Home이다. `zoom_source::on_key`만 거치므로 자판 배열과 문자 입력 상태를 타지 않는다. 맨 `[`·`]`는 키가 아니라 문자 입력으로 온다. `rotate_by`를 켠 보기에서는 Shift+화살표가 이동이 아니라 회전이고 Shift+Home도 보기가 가져간다.

**6. 보조 기술.** 회전을 UIA에 내보이지 않고 키를 대안으로 둔다. UIA의 Transform 패턴은 이동·크기·회전을 한 패턴으로 내걸고 현재 각도를 읽는 속성이 없다. 키 없이 UIA 명령만 쓰는 도구는 회전하지 못한다.

**7. 스냅과 0도 복귀.** 손을 뗄 때 각도를 맞추지 않는다. 가까운 90도로 맞추려면 컨트롤러가 누를 때의 각도와 접촉 동안의 합을 따로 들어야 한다. 0도 복귀는 Shift+Home과 앱 단추가 보낸 `rotate_by(-rotation)`이다.

## 플랫폼

### Win32

플랫폼 호출이 없다. `src/win32`는 고치지 않는다. 두 접촉은 이미 `WM_POINTER`에서 `pointer_sequence_tracker`를 지나 컨트롤러에 온다. 각도는 그 좌표로 잰다. 정밀 터치패드는 기본 처리에 맡기는 기존 계약이라 회전하지 않는다. 키는 Shift+화살표·Home의 기존 키 경로다. UIA Transform은 노출하지 않는다(결정 6).

### Android

같은 코드다. 둘째 손가락은 `AMOTION_EVENT_ACTION_POINTER_DOWN`으로 와 `pointer_phase::down`이 되고(`src/android/android_input.cpp`), 이후는 공용 추적기와 컨트롤러다. Java 소스와 JNI가 필요 없고 unsupported로 둘 것도 없다. 시스템 터치 설정(`apply_system_input_settings`)이 덮는 것은 길게 누르기 시간, 스크롤 시작 시간·거리, 이동 허용 거리 넷뿐이라 새 설정은 `application_config::touch`가 정한 값 그대로다. 하드웨어 키보드의 Shift+화살표는 Win32와 같은 키 어휘를 탄다. Android에는 접근성 계층이 없다.

## 다른 기능과의 관계

- **[잉크 캔버스](ink-design.md).** 회전한 보기 위의 점을 내용 좌표로 되돌리는 규약은 이 문서가 세운다. 내용 좌표 `p = R(-rotation)((점 − 보기 가운데 − origin × scale) / (scale × zoom))`이고 `R(-rotation)`이 `rotate_point(…, -rotation)`이다.
- **[스프링](spring-design.md).** 손을 뗄 때의 각속도는 건네지 않는다. 앱이 각속도를 쓴다면 스프링의 규칙대로 도/초이고 시계 방향이 양수다.

## 확인

- [zoom_view_tests.cpp](../tests/zoom_view_tests.cpp)(`luil_core_tests`): 기준점 고정 식과 ±180 접기, `rotate_point`의 역변환, `rotated_bounds`. 핀치에서는 메시지 순서, 문턱 앞의 상쇄와 한 번에 보내는 합, ±180도를 건너는 선, 새 둘째 손가락이 0에서 쌓는 것, `rotate_enabled`를 끄면 회전만 멈추는 것. 키 규칙과 생성자의 거절도 여기에 있다.
- [touch_input_tests.cpp](../tests/touch_input_tests.cpp): `minimum_rotation_angle`의 검사와 거절된 설정이 기존 설정을 지키는 것.
- [pointer_integration_runner.cpp](../tests/pointer_integration_runner.cpp)(`luil_pointer_integration`): 합성 핀치로 회전의 부호와 크기를 본다. 합성한 두 접촉이 동시에 서지 않으면 SKIP이고 통과로 세지 않는다.
- [mobile_demo_page_tests.cpp](../tests/mobile_demo_page_tests.cpp)(`[mobile-demo][zoom][rotate]`): 단추·키·두 손가락이 같은 label `zoom-rotation`을 바꾸는 것, 노드의 자리만 옮겨 가고 크기는 그대로인 것.

## 범위 밖

- 보기가 내용을 변환하는 것(결정 1). 접근성 bounds, hit test, popup 앵커, IME caret 전반의 역변환이 필요한 별도 설계다.
- 정밀 터치패드·마우스·펜의 회전, 세 손가락 이상, 서로 다른 보기에 걸친 쌍.
- 놓을 때의 스냅, 관성, 각속도 전달(결정 7).
- UIA Transform 패턴(결정 6). 이동과 함께 따로 정한다.
- `zoom_controls_element`의 회전 단추, 회전 각도 제한, 웹뷰 내용의 회전. 웹뷰는 원시 포인터를 받는다.

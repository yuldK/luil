# 움직임 줄이기 연결

시스템의 움직임 줄이기 설정을 앱이 든 값(전환·스프링)까지 닿게 한다. 공개 형식은 [app_delegate.h](../include/luil/app/app_delegate.h)의 `window_metrics::reduce_motion`과 [transition.h](../include/luil/ui/transition.h)의 `motion_duration`이다. Android도 이 설정을 읽어 `spinner_element`·배지·`tab_bar_element`가 멈춘 그림으로 선다.

## 문제

설정은 UI thread 안에서만 쓰인다.

- Win32는 `src/win32/system_appearance_win32.cpp`의 `read_reduce_motion`이 `SPI_GETCLIENTAREAANIMATION`을 읽는다. `WM_SETTINGCHANGE`·`WM_THEMECHANGED`에서 다시 읽는다. 값은 `frame_state::reduce_motion`을 거쳐 `draw_context::reduce_motion`으로, 예고 시각을 묻는 `arm_update_timer`에서 `update_context::reduce_motion`으로 간다.
- logic thread에는 닿는 길이 없다. `window_metrics`·`app_delegate`·`ui_frame` 어디에도 이 값이 없다. 앱이 든 `transition`(데모의 사이드바 접힘 폭)은 앱이 logic thread에서 현재 값을 셈해 config로 먹인다. element는 전환 중인지 모르므로 앱은 움직임 줄이기를 지킬 방법이 없다. 스프링과 화면 전환도 같은 모양이다.
- Android는 이 값을 읽지 않는다. `src/android/android_app.cpp`의 `render`는 `frame_state::reduce_motion`을 채우지 않고, 예고 시각을 묻는 `update_context { now }`도 그렇다. 그래서 `spinner_element`·`badge_paint`·`tab_bar_element`가 Android에서 계속 돈다.
- 토스트의 흐려짐(`toast_element::opacity_at`)은 Win32에서도 이 값을 읽지 않는다. 캐럿 깜빡임(`text_input_element::next_update`)과 움직이는 이미지(`image_element::next_update`)도 읽지 않는다.

## 공개 형식

```cpp
// include/luil/app/app_delegate.h
struct window_metrics
{
    // ... 기존 칸
    float text_scale { 1.0f };
    // 시스템의 움직임 줄이기 설정이다 (`draw_context::reduce_motion`과 같은 값).
    // 참이면 앱이 든 전환·스프링은 길이 없이 끝값으로 선다 (`motion_duration`).
    bool reduce_motion { false };
};
```

```cpp
// include/luil/ui/transition.h
// 움직임 줄이기면 0이다. 길이가 0인 `transition`은 언제 물어도 끝값이다.
[[nodiscard]] constexpr std::chrono::milliseconds motion_duration(std::chrono::milliseconds duration, bool reduce_motion) noexcept
{
    return reduce_motion ? std::chrono::milliseconds { 0 } : duration;
}
```

앱은 metrics 메시지를 받으면 상태에 두고, 새 전환을 시작할 때 읽는다.

```cpp
fade_ = luil::transition_to(fade_, 1.0f, now, luil::motion_duration(luil::transition_duration, metrics_.reduce_motion));
```

데모의 사이드바 접힘은 이 길이 아니라 스프링이 맡는다. `spring_to`가 같은 `reduce_motion` 인자를 받는다([spring-design.md](spring-design.md)).

Android의 읽기는 비공개다 (`src/android/android_settings.h`).

```cpp
// 시스템의 애니메이션 배율이 0인가다 (`Settings.Global.ANIMATOR_DURATION_SCALE`). 읽지 못하면 거짓이다.
[[nodiscard]] bool read_reduce_motion(JNIEnv& env, jobject context);
```

`window_metrics`의 새 칸은 꼬리에 둔다. `make_window_metrics`가 쓰는 위치 초기화와 `operator==`(기본)가 그대로 선다.

## 규칙

- 값의 주인은 시스템이다. 앱이 고르지 않고 라이브러리가 해석하지도 않는다.
- 같은 값이 둘로 간다. UI thread의 `draw_context`·`update_context`와 logic thread의 `window_metrics`다. 둘 다 플랫폼이 읽어 둔 값 하나에서 나온다. logic thread에는 메시지로 늦게 닿으므로, 바뀐 직후 한두 frame은 element가 멈춘 그림을 그리는데 앱 값은 아직 움직일 수 있다. 어느 쪽도 틀린 그림은 아니다.
- 배율은 싣지 않는다. 앱이 정할 것은 줄일지 여부이고 Windows에는 배율이 없다.
- 바뀔 때만 다시 알린다. 값이 같으면 메시지가 늘지 않는다. 크기·배율이 바뀌어 보내는 metrics도 지금 값을 싣는다.
- 시작 값은 첫 metrics가 싣는다. Win32의 첫 metrics는 최초 `make_frame()` 앞에서 처리된다(`app_host::config::initial_messages`). Android는 첫 창이 설 때 알린다. 그 전까지 앱 상태의 기본값은 거짓이다.
- 읽지 못하면 거짓이다. 움직임을 두는 쪽이 지금까지의 그림이다.
- 앱은 새 전환을 시작할 때 `motion_duration`을 거친다. 길이 0이면 전환이 없다는 `transition`의 규칙이 그대로 선다.
- 도는 중에 참으로 바뀌면 앱이 끝값으로 붙인다(`transition { to, to, {}, 0ms }`, 데모의 사이드바가 손으로 끌 때 쓰는 모양). 두면 남은 길이만큼 더 돌고 끝난다.
- 보조 창은 시스템 값이라 창마다 다르지 않다. `ui_window::metrics` 콜백(세 값)은 바꾸지 않는다. 앱은 주 창 metrics로 받은 값을 보조 창 tree에도 쓴다.
- UI thread의 element는 지금처럼 `draw_context::reduce_motion`·`update_context::reduce_motion`을 읽는다.
- 세 값짜리 `make_window_metrics_message`만 넓힌 앱은 이 값을 받지 못한다. 폭 등급(`width_class`)과 같은 규칙이다. 받으려면 `make_metrics_message`를 넓힌다.
- 입력·초점·접근성·배율·테마·고대비와 닿는 곳이 없다.

## 결정

**1. 앱에 닿는 길.** `window_metrics`에 칸을 둔다. 크기·배율이 바뀔 때와 같은 `make_metrics_message` 길이라, 앱은 메시지 하나만 처리하고 바뀐 순간에 logic thread가 깨어난다. 조회 함수는 logic thread를 깨우지 못해 도는 중인 전환을 바뀐 순간에 붙일 수 없다. 세 값짜리만 넓힌 앱과 보조 창 콜백은 이 값을 받지 못한다.

**2. Android가 읽는 값.** `Settings.Global`의 `animator_duration_scale`이 0이면 움직임 줄이기로 본다. 앱 animator가 따르는 배율이고 Context만 있으면 한 번에 읽는다. 창 전환 배율(`window_animation_scale`·`transition_animation_scale`)은 보지 않는다. 읽는 값은 `read_reduce_motion` 안에서만 정한다.

**3. Android가 설정 변경을 아는 때.** 시작, `APP_CMD_RESUME`, `APP_CMD_GAINED_FOCUS`에서 다시 읽는다. 설정 앱에서 돌아오거나 분할 화면에서 초점이 돌아오는 흐름을 덮고, frame 경로에 들지 않는다. 변경 관찰(`ContentObserver`, `DurationScaleChangeListener`)은 Java 클래스가 필요해 Java 0줄 방침에 막힌다. 앱이 보이고 초점도 있는 채로 바뀌면 다음 재개나 초점까지 모른다.

**4. Win32 변경을 누가 고치나.** Win32의 알림은 두 곳이 맡는다. `src/win32/application_window_placement.cpp`의 `make_window_metrics_message`가 칸을 채우고, `src/win32/win32_window.cpp`의 `WM_SETTINGCHANGE` case가 값이 달라졌을 때만 metrics를 다시 보낸다. 그 case는 테마·플랫폼 능력·알림 영역 아이콘 갱신과 함께 쓰고 이 설정이 아닌 일로도 자주 온다. 그래서 다른 갱신을 모두 마친 뒤 앞뒤 값을 견준다.

**5. 앱이 값을 쓰는 helper.** `motion_duration` 하나를 `transition.h`에 둔다. 앱마다 줄인 길이를 다시 짓지 않고 같은 규칙을 쓴다. 스프링은 길이가 없어 `spring_to`가 같은 이름의 `reduce_motion` 인자를 받는다. 앱이 `motion_duration`을 거치지 않으면 그 전환은 줄지 않는다.

## 플랫폼

### Win32

`WM_SETTINGCHANGE`와 `WM_THEMECHANGED`가 같은 case이고 `wParam`으로 거르지 않고 모두 다시 읽는다. 값이 바뀌면 `invalidate_all_surfaces`가 다시 그리고 `arm_update_timer`가 새 값으로 예고를 다시 모은다.

logic thread에는 두 곳이 알린다.

```cpp
// make_window_metrics_message(): 칸 하나를 채운다.
window_metrics metrics { make_window_metrics(width, height, scale) };
metrics.reduce_motion = reduce_motion_;
return environment_.delegate->make_metrics_message(metrics);

// WM_SETTINGCHANGE: 기존 갱신을 모두 한 뒤, 값이 달라졌으면 알린다.
const bool was_reduced { std::exchange(reduce_motion_, read_reduce_motion()) };
// ... 기존 갱신
if (was_reduced != reduce_motion_)
    post_window_metrics();
```

- 레이어드 창이 크기 변경을 미룬 동안에도 `make_window_metrics_message`가 가장 새 미룬 배치의 크기를 싣는다. 크기가 어긋난 metrics는 나가지 않는다. 메시지의 표는 inbox 순서라, 뒤따라 보내는 이 메시지가 앞선 미룬 배치의 표 비교(`deferred_placements::take_ready`)를 흔들지 않는다.
- host가 아직 없을 때(`host_ == nullptr`)의 변경은 `post_window_metrics`가 버린다. 첫 metrics가 그때의 값을 싣는다.
- 보조 창·popup은 같은 `reduce_motion_`을 `apply_frame_appearance`로 받는다. 따로 할 일이 없다.

### Android

읽기는 JNI 호출 둘이고 Java 소스가 필요 없다. `Context.getContentResolver()`(Activity에서)와 정적 `Settings$Global.getFloat(ContentResolver, String, float)`다. 기존 `android_settings.cpp`의 `read_system_input_settings`와 같은 모양이며 `animator_duration_scale`을 기본값 1로 묻는다. 0 이하면 참이다. 0.5배 같은 배율은 움직임 줄이기가 아니다.

Android API의 사실은 이렇다.

- `Settings.Global`은 API 17부터이고 `getFloat`은 정적이다. `ANIMATOR_DURATION_SCALE`은 `"animator_duration_scale"`이다.
- `ValueAnimator.areAnimatorsEnabled()`는 API 26이다. `registerDurationScaleChangeListener`와 `DurationScaleChangeListener` interface는 API 33이다.
- `ContentObserver`는 abstract class이고 `DurationScaleChangeListener`는 interface다. 둘 다 구현하는 Java 클래스가 필요해 unsupported다(`java.lang.reflect.Proxy`는 런타임 코드 생성이라 쓰지 않는다).
- `Configuration`에는 `fontScale`만 있고 애니메이션 배율이 없다. 그래서 `APP_CMD_CONFIG_CHANGED`에서는 읽지 않는다. 배율은 구성 변경으로 오지 않는다.

연결 지점은 `android_app.cpp` 다섯 곳이다.

- 멤버 `reduce_motion_`과 `refresh_reduce_motion()`. 다시 읽어 값이 달라졌으면 `dirty_`를 세우고 `post_metrics()`를 부른다.
- `start()`에서 `refresh_system_theme()` 곁에서 한 번, `APP_CMD_RESUME`(설정 앱에서 돌아올 때, 고대비와 같은 이유)과 `APP_CMD_GAINED_FOCUS`(분할 화면처럼 재개 상태인 채 초점만 오가는 경우)에서 부른다. 글자 크기 표처럼 큰 조회가 아니므로 `refresh_system_settings()`에 묶지 않는다.
- `post_metrics()`가 `metrics.reduce_motion`을 채우고, 같은 값 걸러내기에 `reported_reduce_motion_`을 더한다.
- `render()`가 `state.reduce_motion = reduce_motion_`을 채운다.
- `render()` 끝에서 `reduce_motion_`을 실은 `update_context` 하나를 지어 주 tree와 overlay의 `next_update`가 함께 쓴다.

## 다른 기능과의 관계

- **스프링.** `spring_to`는 `reduce_motion`이 참이면 목표에 정지한 값(속도 0)을 돌려준다. 놓은 속도(`drag_velocity`)가 있어도 쓰지 않는다([spring-design.md](spring-design.md)).
- **화면 전환.** 전환 element는 UI thread에서 `draw_context::reduce_motion`을 읽어 끝 상태를 바로 그린다. 이전 tree를 쥐고 전환을 시작하는 앱은 `window_metrics::reduce_motion`이 참이면 시작하지 않는다. 이전 tree를 쥘 이유가 없다([page-transition-design.md](page-transition-design.md)).
- **앱이 시간 기반 값을 소유하는 기능 모두.** 새 값의 시작 길이를 `motion_duration`으로 거친다. 도는 중에 바뀌면 끝값으로 붙인다.

## 확인

- [window_metrics_tests.cpp](../tests/window_metrics_tests.cpp): 기본은 거짓이고 이 칸만 다른 두 metrics는 같지 않다. 세 값짜리만 넓힌 delegate는 참인 값이 와도 크기·배율만 받는다.
- [transition_tests.cpp](../tests/transition_tests.cpp): 참인 길이로 시작한 `transition_to`는 어느 시각에 물어도 목표값이고 다음 갱신을 청하지 않는다.
- [win32_window_tests.cpp](../tests/win32_window_tests.cpp): 첫 metrics가 `SystemParametersInfoW`로 읽은 값을 싣고, 값이 그대로인 `WM_SETTINGCHANGE`에는 metrics가 늘지 않는다. OS 설정을 바꾸는 test는 두지 않는다.
- [mobile_demo_page_tests.cpp](../tests/mobile_demo_page_tests.cpp): 기기 페이지의 `motion-state`가 값에 맞는 문구를 보인다. 기기 페이지가 비밀 저장소를 부르므로 core test는 "지원 안 함"으로 답하는 대역([secret_store_stub.cpp](../tests/secret_store_stub.cpp))을 함께 링크한다.
- Android의 JNI 읽기는 자동 test가 없다. 기기 test 실행기(`app_process`)에는 앱 Context가 없다.

## 범위 밖

- 토스트 흐려짐·캐럿 깜빡임·움직이는 이미지의 재생. 어느 플랫폼도 지금 읽지 않는다. 흐려짐은 움직임이 아니라는 견해도 있어 따로 정한다. 이미지 재생은 앱이 `playback`으로 정하므로, 앱이 이 칸을 보고 멈출 수 있다.
- 애니메이션 배율(느리게·빠르게) 값 전달.
- 다른 접근성 설정(Windows의 메뉴 애니메이션·투명 효과 등)의 logic thread 전달.
- Android의 변경 관찰(`ContentObserver`, `DurationScaleChangeListener`). Java 0줄 방침 때문에 unsupported다.

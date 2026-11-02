# 스프링

값 하나가 목표를 향해 스프링처럼 움직이게 한다. 손을 뗀 속도에서 이어 출발하고, 도는 중에 목표가 바뀌어도 값과 속도가 끊기지 않는다. 공개 형식은 새 헤더 [spring.h](../include/luil/ui/spring.h)의 `spring`·`spring_config`와 짝 함수(`spring_value`·`spring_to`·`spring_release`)다. [transition.h](../include/luil/ui/transition.h)의 `transition`과 같은 규칙으로, 앱이 값을 들고 시각만의 함수로 지금 값을 묻는다.

## 문제

- `transition_to`는 도는 중에 값은 잇지만 속도는 잇지 못한다. 새 전환은 `ease_in_out`으로 출발하고 그 곡선의 시작 기울기는 0이라(`2t²`), 움직이던 값이 멈칫했다가 다시 출발한다. 데모의 사이드바 접힘(`examples/demo_main.cpp`의 `sidebar_motion_`)을 연타하면 그렇게 된다.
- 손을 뗀 속도는 멈출 자리를 고르는 데만 쓰인다. `settle_sheet(config, height, velocity)`가 속도로 멈춤점을 고르고, 앱은 `settle` 메시지를 받으면 `drag_offset_`을 0으로 바로 붙인다(`examples/mobile_demo/sheets_page.cpp`의 `handle`). 시트가 놓은 자리에서 멈춤점으로 순간이동한다.
- 그 속도는 앱에 닿지도 않는다. `sheet_host_config::settle`은 멈춤점만, `dismiss`는 계기만 싣는다(`src/ui/sheet_host_element.cpp`의 `release_action`).
- 속도의 단위가 곳마다 다르다. `drag_velocity`는 초당 물리 픽셀이고, `pan_handoff_target::release`는 초당 논리 픽셀이다. 시트 손잡이의 `on_release`는 물리 값을 받아 `/ scale`로 바꿔 쓴다.
- 가까운 것으로 스크롤 관성(`interaction_controller::advance_inertia`)이 있다. 지수 감쇠이고 경계에서 멈추는 스크롤 전용이라 목표를 향하는 스프링과 다르다. 이 기능은 건드리지 않는다.

## 공개 형식

헤더 하나(header-only)이고 함수는 그 안의 `inline`이다. `transition.h`는 건드리지 않는다. 계산은 `exp`·`cos`·`sin`을 쓰므로 `constexpr`이 아니다. 값은 `float`이고 안쪽 계산은 `double`이다. 안쪽 구현은 `luil::spring_detail`에 있고 약속이 아니다.

```cpp
// include/luil/ui/spring.h
namespace luil {
    // 스프링의 성질이다. 값의 단위와 무관하다 (질량은 1로 둔다).
    struct spring_config
    {
        // 감쇠가 없을 때 한 번 진동하는 시간이다. 짧을수록 빠르다. 0 이하면 전환이 없다.
        std::chrono::milliseconds response { 350 };
        // 감쇠 비율이다. 1이면 넘치지 않고 가장 빨리 선다. 작을수록 목표를 넘었다 돌아온다. 0 이하면 전환이 없다.
        float damping_fraction { 1.0f };
        // 이만큼 가까워지면 끝이다 (값의 단위, 규칙 절). 0 이하면 기본값으로 본다.
        float rest_threshold { 0.01f };
    };

    inline constexpr spring_config spring_smooth { std::chrono::milliseconds { 350 }, 1.0f };
    inline constexpr spring_config spring_snappy { std::chrono::milliseconds { 300 }, 0.75f };
    inline constexpr spring_config spring_bouncy { std::chrono::milliseconds { 500 }, 0.5f };

    // (질량, 강성, 감쇠)와 같은 운동의 config다. 하나라도 0 이하이거나 유한하지 않으면 전환 없는 config다.
    [[nodiscard]] inline spring_config spring_from_physics(float mass, float stiffness, float damping, float rest_threshold = 0.01f) noexcept;

    // 값 하나가 목표로 가는 중이다. 앱이 들고, 지금 값을 물어 element에 넘긴다 (`transition`과 같다).
    struct spring
    {
        float from { 0.0f };
        float to { 0.0f };
        std::chrono::steady_clock::time_point started {};
        spring_config config {};
        // 출발할 때의 속도다 (값의 단위 / 초).
        float velocity { 0.0f };
    };

    // 정지한 스프링이다. 언제 물어도 `value`이고 끝나 있다.
    [[nodiscard]] constexpr spring spring_at_rest(const float value) noexcept
    {
        return spring { value, value, {}, {}, 0.0f };
    }

    [[nodiscard]] inline float spring_value(const spring& value, std::chrono::steady_clock::time_point now) noexcept;
    // 값의 시간 미분이다 (값의 단위 / 초). 끝났으면 0이다.
    [[nodiscard]] inline float spring_velocity(const spring& value, std::chrono::steady_clock::time_point now) noexcept;
    [[nodiscard]] inline bool spring_finished(const spring& value, std::chrono::steady_clock::time_point now) noexcept;
    // `transition_next_update`와 같은 계약이다. 시작 전이면 시작 시각, 도는 중이면 `transition_frame` 뒤, 끝났으면 nullopt.
    [[nodiscard]] inline std::optional<std::chrono::steady_clock::time_point> spring_next_update(const spring& value, std::chrono::steady_clock::time_point now) noexcept;

    // 도는 중이면 지금 값과 속도에서 `target`으로 이어 출발한다. `reduce_motion`이 참이면 목표에 정지한 스프링이다.
    [[nodiscard]] inline spring spring_to(const spring& value, float target, std::chrono::steady_clock::time_point now, const spring_config& config, bool reduce_motion) noexcept;
    // 손을 뗀 값과 속도에서 출발한다 (`velocity`는 값의 단위 / 초). `reduce_motion`이 참이면 속도도 쓰지 않는다.
    [[nodiscard]] inline spring spring_release(float value, float velocity, float target, std::chrono::steady_clock::time_point now, const spring_config& config, bool reduce_motion) noexcept;
}
```

앱은 지금처럼 값을 들고 config에 먹인다. 사이드바 접힘은 `transition`을 `spring`으로 바꾼다.

```cpp
luil::spring sidebar_motion_ { luil::spring_at_rest(sidebar_default_width) };
sidebar_motion_ = luil::spring_to(sidebar_motion_, target_sidebar_width(), now, luil::spring_smooth, metrics_.reduce_motion);
sidebar_motion_ = luil::spring_at_rest(sidebar_width_);                       // 손잡이로 끄는 동안
config.width = luil::spring_value(sidebar_motion_, now);
```

시트는 놓은 속도를 받는 칸(`release`)을 하나 둔다(결정 7).

```cpp
// include/luil/ui/sheet_host_element.h
struct sheet_release
{
    sheet_settle settle {};        // `settle_sheet`가 정한 결과 (닫는 쪽이면 `settle.dismiss`)
    float visible_height { 0.0f }; // 놓은 순간 보이던 높이 (논리 픽셀, 마지막 이동까지 더한 값)
    float target_height { 0.0f };  // 멈출 자리의 높이 (논리 픽셀, 닫으면 0)
    float velocity { 0.0f };       // 놓은 순간 높이가 변하는 속도 (초당 논리 픽셀, 높아지는 쪽이 양수). 취소·입력 유실이면 0
};
// sheet_host_config: 있으면 끌기를 놓은 결과가 `settle`·`dismiss(drag)` 대신 이것으로 나간다.
std::function<input_action(const sheet_release&)> release {};
```

## 규칙

1. **앱이 든다.** 라이브러리는 `spring`을 들지 않는다. element는 스프링을 모르고 앱이 준 값(`sidebar_config::width`, `sheet_host_config::drag_offset`)을 그린다.
2. **닫힌 해다.** 목표와의 차를 `y`, `ω = 2π / response`, `ζ = damping_fraction`, `y0 = from - to`, `v0 = velocity`라 하면 `y'' + 2ζω·y' + ω²·y = 0`의 해다. 단계 적분이 아니라서 시각만의 함수 계약이 선다.

   | ζ | y(t) |
   | --- | --- |
   | 1 미만 | `e^(-ζωt)·(y0·cos ω_d·t + (v0 + ζω·y0) / ω_d · sin ω_d·t)`, `ω_d = ω√(1-ζ²)` |
   | 1 | `e^(-ωt)·(y0 + (v0 + ω·y0)·t)` |
   | 1 초과 | `c1·e^(r1·t) + c2·e^(r2·t)`, `r = -ω(ζ ∓ √(ζ²-1))`, `c2 = (v0 - r1·y0) / (r2 - r1)`, `c1 = y0 - c2` |

   - `|ζ - 1| < 1e-6`이면 임계해를 쓴다. 두 쪽 식이 나눗셈에서 불안정해지는 띠이고, 띠 안의 오차는 띠의 폭과 같은 비율(1e-6)이다.
   - 느린 뿌리 `r1`은 `-ω / (ζ + √(ζ²-1))`로 구한다. `ζ - √(ζ²-1)`을 그대로 빼면 큰 ζ에서 두 수가 같아져 0으로 뭉개진다.
   - 시간은 `started`부터 초 단위 `double`이다. 밀리초로 자르지 않는다. `now`가 `started`보다 이르면 `from`과 `velocity`다.
   - 속도는 같은 해의 미분이라 값과 어긋나지 않는다.
3. **끝 판정.** `s = √(y² + (y' / ω)²)`가 `rest_threshold` 이하면 끝이다. `E = ½(y'² + ω²·y²)`는 `dE/dt = -2ζω·y'² ≤ 0`이라 `s`는 줄기만 한다. 한 번 끝난 스프링은 다시 움직이지 않으므로 `spring_next_update`가 잠든 뒤 되살아날 일이 없다. 끝나면 값은 정확히 `to`이고 속도는 0이다(`transition`과 같다).
   - 값과 속도에 허용치를 따로 두면 상자 모서리에서 끝났다가 다시 나갈 수 있다. 속도의 허용치는 `ω·rest_threshold`로 따라온다.
   - 기본 0.01은 논리 픽셀 값에 맞췄다. 불투명도나 배율처럼 0~1 쪽 값은 앱이 0.001쯤으로 낮춘다. 안 낮추면 마지막 1%가 한 번에 붙는다.
   - 허용치가 작을수록 꼬리가 길다. 이동 100, 허용치 0.01에서 끝나기까지 `spring_smooth`는 약 0.67초, `spring_snappy`는 약 0.61초, `spring_bouncy`는 약 1.5초다. 허용치 0.1이면 각각 약 0.53초, 0.42초, 1.1초다. 그동안 앱은 `transition_frame`(16ms)마다 tree를 다시 짓는다. 사이드바 선례와 비용은 같고 길이만 길다.
4. **넘침.** ζ가 1보다 작으면 목표를 넘었다 돌아온다. `spring_smooth`는 넘지 않는다. 폭처럼 배치에 닿는 값은 ζ가 1 이상이어야 이웃이 따라 흔들리지 않는다. 값을 범위로 자르는 쪽은 넘침이 잘려 보인다(시트 높이는 `sheet_visible_height`가 0과 전체 높이 사이로 자른다).
5. **속도의 단위는 값의 단위 / 초이고 값이 커지는 쪽이 양수다.** 값이 논리 픽셀이면 논리 픽셀 / 초다. 라이브러리가 주는 속도는 다음처럼 바꾼다.

   | 출처 | 단위 | 논리 픽셀 값에 넣을 때 |
   | --- | --- | --- |
   | `drag_velocity` (`pointer_drag_target::on_release`) | 초당 물리 픽셀, 아래·오른쪽이 양수 | `/ scale` |
   | `pan_handoff_target::release`의 `velocity` | 초당 논리 픽셀, 손가락 방향이 양수 | 그대로 |
   | `sheet_release::velocity` | 초당 논리 픽셀, 높아지는 쪽이 양수 | 그대로 |

   값이 줄어드는 쪽이 손가락 방향이면 부호를 뒤집는다(시트 높이는 아래로 끌면 줄어든다).

6. **재목표와 놓기를 나눈다.** `spring_to`는 이어받는 값과 속도를 쓰고 속도 인자가 없다. 같은 목표로 매 frame 불러도 궤적이 같다(같은 값과 속도에서 다시 출발하면 같은 미래다. 부동소수 오차 안에서다). 손을 뗀 속도는 `spring_release`로만 준다. 이어받는 속도를 실수로 덮지 않으려는 것이다.
7. **움직임 줄이기.** `reduce_motion`은 필수 인자다. 참이면 `spring_to`·`spring_release` 모두 목표에 정지한 스프링을 돌려주고 놓은 속도도 쓰지 않는다. 값은 앱의 `window_metrics::reduce_motion`([움직임 줄이기 연결](reduce-motion-design.md))이다. 도는 중에 참으로 바뀌면 앱이 `spring_at_rest(target)`으로 붙인다.
8. **잘못된 값.** `response`가 0 이하, `damping_fraction`이 0 이하(끝나지 않는 스프링)이거나 유한하지 않음, `from`·`to`·`velocity`가 유한하지 않으면 전환이 없다. 언제 물어도 `to`이고 NaN을 내지 않는다. `to`가 유한하지 않으면 `from`, 그것도 아니면 0이다. `rest_threshold`가 유한하지 않은 것은 0 이하와 같이 기본값으로 본다.
9. 입력·초점·접근성·테마·고대비와 닿는 곳이 없다. 값만 계산한다. 배율은 값의 단위가 정한다.

## 결정

**1. 새 타입인가, transition 확장인가.** 새 값 타입 `spring`과 짝 함수를 두고 `transition.h`는 그대로 둔다. 스프링에는 길이가 없고 끝이 허용치로 정해진다는 차이가 타입에 드러난다. `transition`에 곡선 칸을 더하면 `duration`이 뜻을 잃고 `constexpr` 계산이 곡선에 따라 깨진다. 그래서 앱이 곡선마다 값 타입을 고르고, 곡선을 받는 자리는 둘을 모두 받는다.

**2. 계산.** 닫힌 해로 구한다(규칙 2). 시각만의 함수 계약이 서고 재목표 속도를 해에서 바로 얻는다. 단계 적분은 상태가 있어 frame을 건너뛰면 값이 달라진다. 그래서 영역이 셋이고 ζ=1 근처의 띠 처리가 든다.

**3. 매개변수 어휘.** `response`와 `damping_fraction`(SwiftUI의 `response`·`dampingFraction` 어휘)을 주로 두고 `spring_from_physics`로 (질량, 강성, 감쇠)를 바꾼다. "얼마나 빠르게, 얼마나 튕기게"가 각자 한 손잡이다. 끝이 허용치로 정해지므로 `duration`이라는 이름은 쓰지 않는다. 변환의 `response`는 밀리초로 반올림된다(1ms보다 짧아지지 않는다).

**4. 끝 판정과 허용치.** `rest_threshold` 한 칸(기본 0.01)과 값·속도를 합친 척도 `s`로 본다(규칙 3). 한 번 끝나면 되돌아오지 않아 `spring_next_update`가 되살아나지 않는다. 값과 속도에 허용치를 따로 두면 끝났다가 다시 나갈 수 있다. 그래서 속도 허용치를 따로 못 고르고, 0~1 값은 앱이 허용치를 낮춰야 한다.

**5. 속도 입력.** 이어받기(`spring_to`)와 손을 뗀 값에서의 출발(`spring_release`)을 두 함수로 가른다. 한 함수에 속도 인자를 두면 이어받은 속도에 더하는지 덮는지 읽히지 않는다. 이어받는 속도를 실수로 덮지 않으려는 것이다.

**6. 움직임 줄이기.** 필수 `bool reduce_motion` 인자다. `motion_duration`처럼 거쳐 가는 helper는 앱이 잊을 수 있다. 앱은 `window_metrics::reduce_motion`을 상태에 들고 호출마다 넘긴다.

**7. 시트가 놓은 속도를 앱에 건네는 길.** `sheet_host_config::release` 칸과 `sheet_release`다(공개 형식). 놓은 순간의 높이·멈출 자리 높이·속도가 한 번에 와서 앱이 화면 높이를 몰라도 스프링을 짠다. `release`를 쓰면 끌기 끝이 `settle`·`dismiss(drag)` 대신 이 칸으로 나가고, 칸이 없으면 그 둘이 그대로 나간다.

**8. 적용 범위.** 값 타입까지가 라이브러리의 몫이고, 데모의 사이드바 접힘과 시트 놓기가 이것을 쓴다. 시트·사이드바가 스프링을 내장하면 라이브러리가 시간 상태를 쥐어 "앱 상태" 규칙과 어긋난다. 그래서 앱이 값을 직접 든다.

## 플랫폼

### Win32

플랫폼 호출이 없는 순수 계산이라 `src/win32`는 고치지 않는다. 손잡이를 마우스로 끌 때도 `end_pointer_drag`가 `on_release`에 `drag_velocity`를 준다. 데스크톱 데모는 `window_metrics_intent`(`examples/demo/common.h`)에 `reduce_motion` 꼬리 칸을 더하고, 세 값짜리 `make_window_metrics_message` 대신 `make_metrics_message`를 넓혀 받는다. 값은 Win32 전달이 서기 전에는 항상 거짓이다. 그 전달은 같은 라운드의 taskbar가 낸다([움직임 줄이기 연결](reduce-motion-design.md)의 결정 4).

### Android

같은 코드다. Java 소스와 닿는 곳이 없고 unsupported로 둘 것도 없다. 터치 접촉의 속도는 controller 공용 경로(`motion_track::velocity_at`)가 `drag_velocity`로 만든다. `luil_core_tests`는 플랫폼을 모르는 층의 test라 Android에서도 그대로 돌린다. 움직임 줄이기는 Android에서도 `window_metrics::reduce_motion`으로 온다. 모바일 데모는 `app.cpp`가 `sheets_page::set_reduce_motion`으로 넘긴다(`sheets_page::handle`은 metrics 메시지를 보지 못한다).

## 다른 기능과의 관계

- **움직임 줄이기.** `window_metrics::reduce_motion`을 쓴다([움직임 줄이기 연결](reduce-motion-design.md)). 스프링에는 길이가 없어 `motion_duration`을 못 쓰므로 같은 이름의 인자를 `spring_to`·`spring_release`가 받는다.
- **화면 전환.** [화면 전환](page-transition-design.md)의 스프링 곡선은 0에서 1로 가는 스프링이다. 허용치는 0.001을 넘지 않게 쓰고 진행은 [0, 1]로 자른다. 끝은 되돌아오지 않으므로 끝난 뒤 이전 tree를 놓아도 된다. 끝을 시각 하나로 예고할 때는 `spring.h`의 `spring_rest_time`을 쓴다.
- **놓은 속도를 앱에 건네는 요소.** 속도는 값의 단위 / 초로 건넨다(규칙 5의 표).

## 확인

- [spring_tests.cpp](../tests/spring_tests.cpp)(core): 출발과 수렴, 넘침, RK4 적분과의 대조, 임계 띠 양쪽의 연속과 큰 ζ, 재목표와 놓기의 속도, 끝 판정이 한 번뿐인 것, 시각만의 함수, 움직임 줄이기, 잘못된 값, `spring_from_physics`의 변환.
- [sheet_host_element_tests.cpp](../tests/sheet_host_element_tests.cpp): `release`가 `settle`·`dismiss(drag)`를 대신하고 없으면 그 둘이 나가는 것, 높이와 속도의 단위·부호, 손잡이·시트 몸·마우스가 같은 값을 내는 것, 멈췄다 놓기와 취소의 속도 0.
- [mobile_demo_page_tests.cpp](../tests/mobile_demo_page_tests.cpp): 놓은 시트가 높이와 속도를 잇는 것, 도는 중 다시 잡기, 움직임 줄이기, 닫는 놓기, `sheet-fling` 단추. 페이지의 `handle`·`add_overlay`가 시각을 인자로 받아 시각을 정해 본다.

데모 코드를 고칠 때 지킬 것이다.

- 도는 중 다음 frame은 마지막으로 지은 frame의 시각(`frame_time_`)에서 센다. 예고를 묻는 지금 시각에서 세면, frame을 지은 뒤 예고를 묻기 전에 끝난 스프링이 label에 "도는 중"을 남긴 채 잠든다.
- 시트는 높이를 직접 태우지 않고 **끄는 양(`drag_offset`)을 0으로 보내는 스프링**으로 짠다. 놓은 순간의 끄는 양이 `target_height - visible_height`이고 속도는 `-velocity`(높이가 오르면 끄는 양이 줄어든다)다. 도는 중에 손잡이를 다시 잡을 때 지금 끄는 양이 곧 스프링의 지금 값이라 화면 높이를 몰라도 이어 끌 수 있다. 닫는 놓기는 바로 거둔다(범위 밖).

## 범위 밖

- 스크롤 관성(`advance_inertia`)과 가장자리 튕김. controller의 몫이다.
- 시트가 닫히며 날아가는 움직임. `dismiss`는 tree에서 빼는 일이고 scrim도 함께 사라진다. 페이드와 초점 복귀를 같이 정해야 한다.
- 시트·사이드바에 스프링을 라이브러리가 내장하는 것.
- 벡터(2차원) 값. 축마다 `spring`을 하나씩 든다.
- 외력, 경계 반발, 서로 이어진 스프링.

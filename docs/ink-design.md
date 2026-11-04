# 잉크 캔버스

펜으로 그린 획을 받아 그리고 지운다. 컨트롤러는 펜 접촉 하나를 통째로 쥐고 압력·기울기·시각이 든 표본을 캔버스에 건넨다. 획은 앱 상태이고 캔버스는 그 획을 그리며 앱 메시지를 낸다. 지우개 끝과 지우개 도구는 닿은 획을 통째로 지운다.

공개 형식은 [ui_element.h](../include/luil/ui/ui_element.h)의 입력 역할 `ink_source`·`ink_input`·`ink_sample`, 새 헤더 [ink.h](../include/luil/ui/ink.h)의 `ink_point`·`ink_style`·`ink_stroke`·`ink_layer`와 도우미, 새 헤더 [ink_canvas_element.h](../include/luil/ui/ink_canvas_element.h)의 `ink_canvas_config`·`ink_canvas_element`와 좌표 함수 `ink_content_point`다. 펜 값이 이벤트에 실리는 길과 지우개 계약의 개정은 [잉크 입력](ink-input-design.md)에 따로 적었다. 새 헤더 둘은 `luil.h`에도 더한다(`luil_umbrella_header` 검사가 막는다).

## 문제

- 펜 접촉은 지금 마우스 왼쪽 버튼이다([터치 제스처와 펜 입력](touch-pen-input-design.md)). 앱이 그리기를 지으려면 `pointer_drag_target`을 세워야 한다. 그 손잡이가 받는 `ui_action_context`(ui_element.h 99행)는 자리와 수식 키뿐이라 압력·시각·포인터 id가 없다.
- 손잡이가 된 요소 위에서는 터치가 흐르지 않는다. `process_touch_press`(ui_interaction.cpp 1678행)는 `pointer_drag()`가 있는 요소를 확대 보기 이동에서 뺀다. 펜으로 그리는 화면을 손가락으로 옮길 수 없다.
- 지우개 끝의 접촉은 추적기가 삼킨다(`pointer_sequence_tracker::accept`, pointer_sequence.cpp 44·72·76·105행과 `cancel`의 146행). 앱은 지우개를 받을 길이 없다. 문서도 "잉크 편집은 후속 기능의 범위다"라고 남겼다(touch-pen-input-design.md).
- 압력은 Win32가 이미 읽는다(`GetPointerPenInfo`, window_surface.cpp 1171행). 그러나 `pointer_sample`로 옮기는 것은 배럴과 지우개 표식뿐이다(1282~1283행). Android는 압력 축을 켜지도 않는다(android_app.cpp 653~654행은 휠 축 둘만 켠다).
- 획 수천 개를 그릴 자리가 없다. tree는 표본이 올 때마다 다시 지어지고 요소는 매번 새로 선다. 요소에 캐시를 두면 다음 tree에서 사라진다.

## 공개 형식

```cpp
// include/luil/ui/ui_element.h: zoom_source 뒤에 둔다.
enum class ink_phase { begin, extend, end, cancel };

// 표본 하나다. 좌표는 표면 client 물리 픽셀이다 (이벤트와 같다).
//  - pressure는 0~1이고, 장치가 알리지 않으면(마우스·터치·압력 없는 펜) 비어 있다.
//  - 기울기는 도(-90~90)이고 W3C Pointer Events의 tiltX·tiltY와 같다. 모르면 0이다.
struct ink_sample
{
    float x { 0.0f };
    float y { 0.0f };
    std::chrono::steady_clock::time_point time {};
    std::optional<float> pressure {};
    float tilt_x { 0.0f };
    float tilt_y { 0.0f };
};

// `eraser`는 지우개 끝의 접촉이다. `interrupted`는 `end`가 정상적인 뗌이 아니라는 뜻이다
// (입력 큐 유실, 접촉 중 배럴 전환). 받은 표본까지가 획이다. cancel의 `sample`에는 뜻이 없다.
// `previous`는 직전에 건넨 표본이다. begin이면 `sample`과 같다 (결정 10).
struct ink_input
{
    ink_phase phase { ink_phase::begin };
    pointer_device device { pointer_device::pen };
    std::uint32_t pointer_id { 0 };
    bool eraser { false };
    bool interrupted { false };
    ink_sample sample {};
    ink_sample previous {};
};

// 접촉 하나를 처음부터 끝까지 받는 역할이다. 콜백은 input thread에서 부른다 (최신 tree의 factory).
//  - 기본은 펜만 받는다. `mouse`·`touch`를 켜면 마우스 왼쪽 버튼과 손가락도 받는다.
//  - `eraser`가 거짓이면 지우개 접촉은 일반 컨트롤처럼 삼킨다.
struct ink_source
{
    std::function<std::vector<input_action>(const ink_input&)> on_ink {};
    bool mouse { false };
    bool touch { false };
    bool eraser { true };
};
// ui_element: void set_ink_source(std::optional<ink_source>); const ink_source* ink() const noexcept;
// 역할을 세운 요소는 hit test의 대상이다 (`interactive()`).
```

```cpp
// include/luil/ui/ink.h
struct ink_point { float x { 0.0f }; float y { 0.0f }; float pressure { 1.0f }; }; // 내용 논리 픽셀
// color가 비면 팔레트의 `primary_foreground`다 (결정 6). width는 가장 센 압력의 폭이다 (내용 논리 픽셀).
// 폭 = width × (minimum_ratio + (1 − minimum_ratio) × pressure)이다.
struct ink_style { std::optional<ui_color> color {}; float width { 2.0f }; float minimum_ratio { 0.25f }; };
// 위 식의 폭이다. 압력은 0~1로 접는다.
[[nodiscard]] float ink_width_at(const ink_style& style, float pressure) noexcept;
// 굳은 획 하나다. 만들 때 그릴 path와 경계를 지어 든다. 값이 바뀌지 않아 thread 사이로 나눠 그린다.
// 접근자: id(), points(), style(), bounds(), empty().
class ink_stroke;
// 유한하지 않은 점은 버린다. 점이 없으면 빈 획이다. 점 하나는 둥근 점이다.
[[nodiscard]] ink_stroke make_ink_stroke(std::uint64_t id, std::vector<ink_point> points, ink_style style);
// 확정 때 점을 줄인다 (Ramer-Douglas-Peucker). 자리 오차와 압력 오차를 함께 본다. 0이면 그대로다.
[[nodiscard]] std::vector<ink_point> simplify_ink_points(std::span<const ink_point> points, float tolerance, float pressure_tolerance);
// 굳은 획 묶음이다. 불변 값이고 그림 한 장(SkPicture)을 memo로 든다 (결정 7).
// 접근자: strokes(), size(), empty(). 더하기·빼기는 새 묶음을 돌려준다: with(ink_stroke), without(span<const uint64_t> ids).
class ink_layer;
// 지우개가 `from`에서 `to`까지 반지름 `radius`로 쓸 때 닿는 획 id다. 경계 상자로 먼저 거른다.
[[nodiscard]] std::vector<std::uint64_t> ink_strokes_hit(const ink_layer& layer, ink_point from, ink_point to, float radius);
// 묶음을 그림 하나로 옮긴다 (내보내기). 기본색 획은 `palette`로 칠한다.
[[nodiscard]] ui_image render_ink_image(const ink_layer& layer, size_f size, float scale, const ui_color_palette& palette);
```

```cpp
// include/luil/ui/ink_canvas_element.h
enum class ink_tool { pen, eraser };
// 캔버스가 앱에 건네는 획 입력이다. 자리는 내용 좌표다.
//  - `point.pressure`는 접은 압력이고 장치가 알리지 않았으면 1이다. 알렸는지는 `pressure_reported`다.
//  - `time`은 표본의 시각이다. 뗄 때의 속도는 앱이 이 시각으로 잰다 (결정 11).
struct ink_stroke_input
{
    ink_phase phase {}; pointer_device device {}; std::uint32_t pointer_id {}; ink_point point {}; float tilt_x {}; float tilt_y {};
    bool interrupted { false }; bool pressure_reported { false }; std::chrono::steady_clock::time_point time {};
};
//  - strokes는 굳은 획, wet는 진행 중 획이다 (결정 2). eraser_radius는 내용 논리 픽셀이다.
//  - rotation·content_bounds는 내용 좌표 변환이다 (rotate-gesture-design.md의 규약). 확대 보기 밖이면 기본값이다. zoom 칸은 없다 (좌표와 배율).
//  - access_name·access_summary가 비면 기본 문구다.
struct ink_canvas_config
{
    std::u8string owner {};
    ink_layer strokes {};
    ink_stroke wet {};
    ink_tool tool { ink_tool::pen };
    bool mouse { false };
    bool touch { false };
    float eraser_radius { 8.0f };
    float rotation { 0.0f };
    std::optional<rect_f> content_bounds {};
    std::function<input_action(const ink_stroke_input&)> on_stroke {};
    std::function<input_action(std::vector<std::uint64_t> ids)> on_erase {};
    std::u8string access_name {};
    std::function<std::u8string(std::size_t strokes)> access_summary {};
};
// 표면 물리 픽셀의 점을 내용 좌표로 옮긴다 (좌표와 배율의 식). 캔버스와 test가 같은 함수를 쓴다.
[[nodiscard]] point_f ink_content_point(const rect_f& slot, float scale, float rotation, const std::optional<rect_f>& content_bounds, float x, float y) noexcept;
class ink_canvas_element final : public ui_element { public: explicit ink_canvas_element(ink_canvas_config config); };
```

```cpp
// 앱은 점을 모으다가 끝에 굳힌다. build: .strokes = layer_, .wet = luil::make_ink_stroke(0, points_, style_)
if (input.phase == luil::ink_phase::begin) points_ = { input.point };
else if (input.phase == luil::ink_phase::extend) points_.push_back(input.point);
else if (input.phase == luil::ink_phase::end) layer_ = layer_.with(luil::make_ink_stroke(next_id_++, luil::simplify_ink_points(std::exchange(points_, {}), 0.25f, 0.05f), style_));
else points_.clear(); // cancel
```

## 규칙

입력.

- 펜촉 접촉이 캔버스(`ink()`가 그 장치를 받는 요소)를 누르면 컨트롤러가 그 접촉을 쥔다. 누름마다 `begin`, 이동마다 `extend`, 뗌에 `end`를 하나씩 낸다. 묶여 온 과거 표본도 이동 하나씩이다([잉크 입력](ink-input-design.md)).
- 캔버스 판정은 지금의 누름 대상 찾기(`press_target`) 뒤, 확대 보기 이동(`zoom_owner_at`) 앞이다. 캔버스 위의 자식 단추는 지금처럼 먼저 hit한다. 확대 보기 안의 캔버스는 보기 이동보다 앞선다([확대 보기](zoom-view-design.md)의 "자식의 손잡이가 앞선다"와 같다).
- 쥔 동안 캔버스 밖으로 나간 점도 같은 획이다. 그리기는 캔버스 안으로 자른다. 이동마다 최신 tree에서 같은 id의 캔버스를 다시 찾는다. 사라졌거나 숨었거나 비활성이면 `cancel`을 내고 접촉의 나머지를 삼킨다. 표면 소멸도 같다. 표면이 사라지면 그 접촉의 이벤트가 더 오지 않으므로, 입력 pump가 새 tree를 받을 때마다 부르는 `refresh_hover_tracking`도 같은 판정으로 `cancel`을 낸다(결정 12).
- 시스템의 접촉 취소(`pointer_cancelled_event`)는 `cancel`이다. 손바닥 판정의 취소가 여기로 온다. 마우스 캡처 상실의 뗌(`pointer_released_event::cancelled`)도 `cancel`이다. 배럴 전환으로 온 취소와 입력 큐 유실은 `end`에 `interrupted`를 단다([잉크 입력](ink-input-design.md#결정)의 결정 4). 배럴 전환 뒤에 오는 같은 포인터의 다시 누름도 남은 이벤트라 삼킨다.
- 누름 관찰(`interaction_policy::on_press`)은 펜촉·마우스 왼쪽·손가락의 누름이라 지금처럼 부른다. 지우개 끝으로 캔버스를 누른 것도 캔버스를 누른 것이라 부른다. 텍스트 초점은 지금처럼 거둔다. 손가락 획도 누르는 즉시 쥐므로 초점을 누를 때 옮긴다(손잡이와 같다). 캔버스는 클릭·더블 클릭·길게 누르기를 만들지 않고 누름 표시(`snapshot.pressed`)도 세우지 않는다. 배럴 버튼 접촉은 지금처럼 우클릭이다.
- 마우스는 `mouse`를 켠 캔버스에서만 그린다. 끄면 지금처럼 일반 요소다. 손가락은 `touch`를 켠 캔버스에서만 그린다. 끄면 손가락은 감싼 창의 스크롤, 확대 보기 이동·핀치를 한다. 켜면 `pointer_drag()`처럼 누르는 즉시 쥐고 스크롤 후보가 아니다. 쥐는 자리가 확대 보기 판정(1678행) 앞이라 그 조건은 고치지 않는다.
- 그리는 동안의 둘째 손가락, 펜이 쥔 동안의 터치 누름은 지금처럼 삼킨다. 펜의 새 누름은 진행 중인 터치 조작을 취소한다. 손바닥이 먼저 닿아 시작한 터치 획(`touch`를 켠 캔버스)은 펜이 닿는 순간 `cancel`이다. 마우스·펜의 새 누름은 다른 장치의 잉크 접촉도 같은 길로 거둔다.

지우개.

- 지우개 끝의 접촉과 `tool == eraser`인 펜촉·마우스·손가락은 지우개다. 캔버스는 직전 표본(`ink_input::previous`)에서 이번 표본까지의 선분을 `eraser_radius`로 쓸어 `ink_strokes_hit`로 닿은 획을 찾고, 있으면 `on_erase(ids)`를 낸다. 누름은 그 점 하나다. 획을 쪼개지 않는다(결정 3).
- 같은 id가 앱이 지우기 전에 다시 올 수 있다. 앱은 없는 id를 무시한다. `without`이 그렇게 한다. 캔버스가 아닌 요소 위의 지우개 접촉은 지금처럼 아무 일도 하지 않는다. 그 자리가 추적기에서 컨트롤러로 옮겨 간다([잉크 입력](ink-input-design.md#규칙)).

좌표와 배율.

- 확대 보기는 내용을 `창 배율 × zoom`의 `arrange_context`로 한 번만 배치하고 그림 문맥도 같은 배율로 준다(`zoom_view_element.cpp`의 `arrange`와 `draw`, [확대 보기](zoom-view-design.md) 배치와 그림). 캔버스가 받는 `context.scale`에 zoom이 이미 들어 있어 따로 곱하지 않는다. 내용 좌표는 [두 손가락 회전](rotate-gesture-design.md)의 규약이다. 원점의 화면 자리 `o = slot의 왼쪽 위 − rotated_bounds(content_bounds, rotation)의 왼쪽 위 × context.scale`, 점 `p = rotate_point((표본 − o) / context.scale, −rotation)`이다. 캔버스 slot의 왼쪽 위는 rotate 식에서 rotated_bounds의 왼쪽 위가 놓인 화면 자리라, 위 식은 그 문서의 식을 slot 기준으로 옮긴 것이다. rotate 문서의 식은 확대 보기가 `scale`과 `zoom`을 따로 알고 쓴 것이고, 자식 캔버스가 받는 값은 그 곱이다. `content_bounds`가 비면 원점이 왼쪽 위이고 크기는 `slot 크기 / context.scale`이다. 앱은 캔버스에 돌리기 전의 `content_bounds`를, 확대 보기에는 `rotated_bounds(content_bounds, rotation)`을 준다.
- 폭·지우개 반지름·단순화 오차는 내용 논리 픽셀이다. 그릴 때 `context.scale`만 곱한다. 확대하면 획도 굵어진다.
- 압력은 0~1로 접는다. `pressure`가 비면 점의 압력은 1이다. 마우스와 압력 없는 펜은 `width` 그대로다.

그리기.

- 획은 점마다 반지름이 폭의 절반인 원과 이웃 원을 잇는 사다리꼴을 한 path에 모아 nonzero로 채운다. 원과 사다리꼴은 모두 같은 방향으로 감는다(반대로 감긴 윤곽이 겹치면 그 자리가 구멍이 된다). 겹친 곳이 두 번 칠해지지 않아 반투명 색도 고르다. 선분 사이는 Catmull-Rom으로 보간해 그린다. 저장한 점은 바꾸지 않는다(결정 5).
- 굳은 획은 `strokes`의 그림 한 장으로, 진행 중 획은 `wet`의 path로 그린다. 바탕은 칠하지 않는다. 캔버스는 투명하고 앱이 판 위에 놓는다.
- 기본색 획은 그리기 시점의 팔레트 `primary_foreground`라 테마·고대비 전환을 따른다. 색을 가진 획은 그 색 그대로다(결정 6). 움직임이 없어 [움직임 줄이기](reduce-motion-design.md)와 닿지 않는다.

접근성.

- 역할은 `access_role::image`다. 이름은 `access_name` → `set_access_name` → 기본 문구 순이다. 값(`access_info::value`)은 `access_summary(획 수)`이고 비면 기본 요약이다. 값이 있으면 UIA Value 패턴이 선다(uia_provider.cpp 987~990행).
- Tab 자리가 아니다. 키보드로 그리지 않는다. 지우기·되돌리기·도구 바꾸기는 앱이 단추와 단축키로 둔다(결정 9).

## 결정

**1. 입력 경로.** 새 역할 `ink_source`로 받는다. 컨트롤러가 접촉을 처음부터 끝까지 쥐고 압력·기울기·시각·포인터 id를 건넨다. `pointer_drag_target`에 펜 값을 더하면 손잡이가 된 요소 위에서 터치가 흐르지 않고, 지우개를 받는 요소와 삼키는 요소를 가를 자리가 없다.

**2. 진행 중 획의 자리.** 앱 상태다. 표본마다 앱 메시지가 logic으로 가고 tree가 다시 서서 `wet`로 그린다. 불변 tree 규칙이 그대로이고 앱이 진행 중 획을 되돌리기·저장·다른 창 표시에 그대로 쓴다. 대신 UI → input → logic → UI 왕복 지연이 펜 끝과 획 끝 사이에 보인다. 점을 `interaction_snapshot`에 싣지 않는 것은 값 비교·복사가 이동마다 돌아 점이 늘수록 무거워지기 때문이다.

**3. 지우개의 단위.** 닿은 획을 통째로 지운다. 지우개 끝과 지우개 도구가 같은 메시지(`on_erase(ids)`)를 내므로 지우개 끝이 없는 펜과 마우스도 지운다. 획을 쪼개면 id 규칙과 단순화가 얽힌다. 획 일부만 지울 수는 없다.

**4. 받는 장치.** 기본은 펜만이다. 마우스와 손가락은 config의 `mouse`·`touch`로 켠다. 그래야 손가락이 스크롤·핀치로 남고 손바닥이 그리지 않는다. WinUI `InkPresenter.InputDeviceTypes`의 기본(펜)과 같다.

**5. 평활과 단순화.** 원본 점을 두고 그릴 때 보간한다. 점을 줄이는 일은 확정 때 앱이 `simplify_ink_points`로 한다. 입력 중에 점을 걸러 바꾸면 획이 펜 끝보다 늦고 원본을 잃는다.

**6. 획의 색과 테마.** 획은 색을 데이터로 들고, 비면 팔레트의 `primary_foreground`다. 사용자가 고른 잉크 색은 이미지의 픽셀 같은 문서 내용이라 [테마](concepts/theming.md) 원칙의 "내용의 색" 예외다. 캔버스 자신(테·바탕)은 색을 받지 않는다. 색 있는 획은 고대비·어두운 테마에서도 바뀌지 않아 내보낸 그림과 화면이 같다.

**7. 그리기 캐시의 자리.** 획이 path를 만들 때 지어 들고, 묶음(`ink_layer`)이 그림 한 장을 memo로 든다. 그림은 처음 그릴 때 기록하고 기본색이 같으면 다시 쓴다. 요소는 tree마다 새로 서서 캐시를 둘 수 없다. 획을 더하거나 지우면 다음 그리기에서 한 번 다시 기록한다.

**8. 저장과 내보내기.** 라이브러리는 점 목록과 순수 모델, 그림 한 장(`render_ink_image`)까지 한다. PNG는 앱이 `encode_png`로 쓴다. ISF·SVG 같은 저장 형식은 형식마다 판과 호환을 떠안아야 해서 두지 않으므로, 앱이 점을 직접 직렬화한다.

**9. 보조 기술과 키보드.** 이미지 역할에 이름과 요약 값("획 3개")을 준다. 키보드로 그리지 않고 도구·지우기·되돌리기는 앱의 단추다. 획 하나하나는 보조 기술이 읽지 못한다.

**10. 지우개 선분의 앞 표본.** `ink_input::previous`가 직전 표본을 건넨다. 캔버스는 표본마다 새로 서서 직전 자리를 기억하지 못하고, 쥔 접촉의 마지막 표본은 컨트롤러가 들고 있다. 이번 점만 보면 빠른 지우개가 표본 사이의 획을 건너뛴다.

**11. 획 입력의 압력 표식과 시각.** `ink_stroke_input`이 `pressure_reported`와 `time`을 싣는다. `point.pressure`만으로는 압력 1이 "모름"인지 "가장 세게"인지 갈리지 않고, 시각이 없으면 앱이 뗄 때의 속도를 잴 수 없다.

**12. 사라진 표면의 잉크 접촉.** 입력 pump가 tree를 받을 때마다 부르는 `refresh_hover_tracking`이 쥔 캔버스를 다시 찾고, 없으면 `cancel`을 낸다. 표면이 닫히면 다음 이동이 오지 않아, 이동 때만 판정하면 `wet`이 다음 누름까지 남는다. 이동마다의 판정도 함께 둔다.

## 플랫폼

### Win32

- 펜 값은 `handle_pointer_message`가 이미 읽는 `POINTER_PEN_INFO`에서 옮기고, 과거 표본은 `GetPointerPenInfoHistory`다([잉크 입력](ink-input-design.md#win32)). `win32_window.cpp`는 고치지 않는다.
- 캔버스 그리기는 공용 Skia 경로다. Windows Ink(`InkPresenter`, DirectInk)의 저지연 그리기는 쓰지 않는다. 원격 연결이 압력을 보존하지 않으면 `pressure`가 비어 `width`로 그린다.

### Android

- 압력·기울기는 `AMOTION_EVENT_AXIS_PRESSURE`·`TILT`·`ORIENTATION` 축을 켜서 읽는다. 지우개는 `AMOTION_EVENT_TOOL_TYPE_ERASER`, 손바닥 취소는 이미 옮기는 `FLAG_CANCELED`다. Java 소스와 JNI가 필요 없다.
- androidx 저지연 앞 버퍼(`androidx.graphics.lowlatency`)와 움직임 예측(`androidx.input.motionprediction`)은 androidx 라이브러리가 Java라서 unsupported이고, framework의 움직임 예측(`MotionPredictor`)은 새 API 수준 분기와 표본마다 JNI 객체 생성이 들어 이 기능의 범위 밖이다([Android 플랫폼 구조](android-design.md)의 Java 0줄 조건). 지연은 결정 2로만 다룬다. Android에는 접근성 계층이 없어 요약 값을 읽지 못한다.

## 다른 기능과의 관계

- **[두 손가락 회전](rotate-gesture-design.md).** 회전한 보기 위의 점을 되돌리는 식은 그 문서의 것을 쓰되 `scale × zoom`은 캔버스의 `context.scale`이다. 잉크는 `zoom_source`를 넓히지 않는다.
- **[스프링](spring-design.md).** 뗄 때의 속도를 건네지 않는다. 표본마다 시각이 있어(`ink_stroke_input::time`) 앱이 잴 수 있다.
- **[기본 문구](default-text-design.md).** 기본 이름("잉크 캔버스")과 기본 요약("획 N개")은 `default_text`의 `ink_canvas_name()`·`ink_canvas_summary(strokes)`다.
- **[실행 취소 stack](undo-stack-design.md).** 잉크는 되돌리기를 짓지 않는다. `on_stroke`의 끝과 `on_erase`는 앱 메시지라 앱이 stack에 넣는다.
- **[그림 클립보드](image-clipboard-design.md).** 잉크는 `render_ink_image`로 `ui_image`를 내줄 뿐이다.

## 확인

입력 쪽 test(추적기·Android·Win32 변환)는 [잉크 입력](ink-input-design.md#확인)에 있다.

- [ink_stroke_tests.cpp](../tests/ink_stroke_tests.cpp)(`luil_core_tests`): 압력과 폭, 단순화의 오차, 지우개의 선분-획 거리, 없는 id를 무시하는 것, 묶음 그림의 memo. 내용 좌표 식은 zoom이 든 `context.scale`에서 zoom을 따로 곱하지 않는지와 [두 손가락 회전](rotate-gesture-design.md)의 식과 같은 값인지를 본다. 그리기는 `raster_frame`으로 압력에 따른 폭, 캔버스 밖 자르기, 반투명 획의 겹친 곳이 한 번만 칠해지는 것을 본다.
- [ink_canvas_tests.cpp](../tests/ink_canvas_tests.cpp)(`luil_core_tests`의 controller 시나리오): 장치마다 그리기와 스크롤·확대 보기 이동이 갈리는 것, 지우개 끝과 지우개 도구, 일반 컨트롤 위의 지우개가 클릭·초점·관성·터치 조작을 바꾸지 않는 것, `cancel`과 `end`+`interrupted`의 갈림, 펜 누름이 손가락 획을 거두는 것, 접근 이름과 요약 값.
- [pointer_integration_runner.cpp](../tests/pointer_integration_runner.cpp)(`luil_pointer_integration`): 합성 펜으로 획을 긋고 지우개 접촉으로 지운다.
- [mobile_demo_page_tests.cpp](../tests/mobile_demo_page_tests.cpp)(`[mobile-demo][ink]`): 펜 이벤트를 실제 입력 경로로 넣어 데모의 label `ink-count`·`ink-last`를 읽는다. 두 데모의 잉크 페이지는 상태(획 묶음·진행 중 점·도구·상태 글)를 `examples/demo/ink_sketch.h` 하나로 함께 쓴다.

## 범위 밖

- 획 일부 지우기(결정 3), 올가미 선택·옮기기, 도형·글씨 인식, 둘 이상의 동시 획. 기울기·회전에 따른 붓 모양, 형광펜 겹침 규칙, 압력 곡선 설정.
- 저지연 앞 버퍼와 움직임 예측(결정 2, Android의 androidx), 저장 형식(결정 8).

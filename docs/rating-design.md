# 별점

사용자가 별 몇 개로 점수를 매기게 하고, 같은 모양으로 평균 점수를 보여 준다. 별을 누르거나 끌거나 키로 옮기면 앱이 준 절대 메시지(`change_to`)가 나가고, 그 메시지가 없으면 표시 전용이다. 마우스와 펜은 별 위에서 채워질 모양을 미리 보여 준다. 공개 형식은 [rating_element.h](../include/luil/ui/rating_element.h)의 `rating_config`·`rating_precision`·`rating_element`다.

값을 조작하는 규약은 `slider_element`를, 표시 전용의 선례는 `progress_element`를 따른다. 접근 이름과 값 글은 [default-text-design.md](default-text-design.md)의 헤더 규칙을 따른다.

## 문제

앱이 별점을 만들려면 slider를 비틀거나 단추 다섯을 직접 놓아야 한다.

- `slider_element`는 연속 막대다. 눈금 반올림은 값을 가진 앱의 몫이라고 못 박혀 있어([slider_element.h](../include/luil/ui/slider_element.h) 25행) 값이 별 수로 떨어지지 않는다. 별 모양도, 같은 별을 다시 눌러 지우는 규칙도 없다.
- 단추 다섯이면 접근 tree에 단추 다섯이 선다. 보조 기술이 읽어야 하는 것은 값 하나를 가진 슬라이더 하나다. 키 걸음, UIA 절대 값 요청, 값 글을 앱마다 다시 짓는다.
- 미리 보기를 그릴 근거가 없다. `interaction_snapshot::hovered`는 id 하나이고([ui_element.h](../include/luil/ui/ui_element.h) 859행), 포인터 자리 `hover_point`는 tooltip이 있는 요소에서만 기록되며 지연이 지나면 멈춘다(874~879행). element 하나의 `draw`는 포인터가 어느 별 위인지 모른다.
- 평균 같은 소수 값을 별의 일부로 채워 보이는 표시 요소가 없다. `progress_element`는 0..1 막대이고 눌리지 않는다([progress_element.h](../include/luil/ui/progress_element.h)).
- 스크롤 안에서 끌기가 부딪힌다. slider가 쓰는 시작 거리 0의 손잡이는 누르는 즉시 조작이라 스크롤 후보가 아니다([touch-pen-input-design.md](touch-pen-input-design.md)). 별 줄 위에서 시작한 쓸기가 창을 흘리지 못한다.
- 기본 문구가 없다. "별점 N / M" 꼴의 값 이름을 앱이 매번 짓는다.

## 공개 형식

```cpp
// include/luil/ui/rating_element.h
inline constexpr std::size_t rating_default_count { 5 };
inline constexpr std::size_t rating_max_count { 20 };
inline constexpr float rating_default_cell_size { 28.0f };  // 논리 픽셀. 별 한 칸의 한 변이다
inline constexpr float rating_star_inset { 4.0f };  // 칸 안쪽 여백이다. 별은 칸보다 한 변이 8 작다
inline constexpr float rating_drag_start_distance { 6.0f };  // 물리 픽셀. 누른 채 이 거리를 넘으면 끌기다

enum class rating_precision
{
    whole,  // 한 별이 한 걸음이다
    half,  // 반 별이 한 걸음이다
};

struct rating_config
{
    std::u8string owner {};  // 상자와 칸의 owner다
    std::size_t count { rating_default_count };  // 별 수다. 1 이상 `rating_max_count` 이하로 자른다
    // 앱 상태다. 0은 아직 매기지 않음이다. [0, count]로 자르고 소수는 별을 일부만 채워 그린다.
    float value { 0.0f };
    rating_precision precision { rating_precision::whole };
    // 값을 이것으로 하라는 절대 메시지다. 눌림, 끌기, 키, 보조 기술이 모두 이 하나를 탄다.
    // 없으면 표시 전용이다. 칸도 커서도 Tab 자리도 서지 않고 보조 기술은 읽기만 한다 (slider에서는 `change`가 가르던 자리다).
    std::function<input_action(float value)> change_to {};
    // 참이면 칸의 값이 현재 값과 같은 칸을 다시 눌러 0으로 지울 수 있다. 거짓이면 한 번 매긴 뒤에는 0으로 돌아갈 수 없다(최소가 한 걸음이다).
    bool clearable { true };
    float control_size { 0.0f };  // 별 칸의 한 변이다. 0이면 `rating_default_cell_size`. 터치 앱이 올린다
    std::u8string name {};  // 접근 이름이다. 비면 기본 문구(별점)
    // 접근 값 글이다. 비면 기본 문구("3 / 5", 소수면 "3.5 / 5")
    std::function<std::u8string(float value, std::size_t count)> value_name {};
};

class rating_element final : public ui_element
{
public:
    explicit rating_element(rating_config config);
    // 둘 다 헤더 안에 정의한다. 선언만 보이면 다른 번역 단위에서 링크가 깨진다 (badge_element.h의 height_for와 같다).
    [[nodiscard]] static constexpr float height_for(const rating_config& config) noexcept;  // 칸의 한 변
    [[nodiscard]] static constexpr float width_for(const rating_config& config) noexcept;  // 별 수 곱하기 칸의 한 변
    [[nodiscard]] static constexpr std::size_t count_of(const rating_config& config) noexcept;  // [1, rating_max_count]로 자른 별 수 (결정 9)
    [[nodiscard]] static constexpr float step_of(const rating_config& config) noexcept;  // 한 걸음의 값. 정수 별 1, 반 별 0.5 (결정 9)
    // 범위 안으로 자른 값이다. NaN은 0이다. 그리기와 test가 같은 함수를 쓴다.
    [[nodiscard]] static float clamp_value(const rating_config& config) noexcept;
    // 만들 수 있는 가장 작은 값이다. 지울 수 있거나 값이 0이면 0, 아니면 한 걸음이다.
    [[nodiscard]] static float minimum_for(const rating_config& config) noexcept;
    // arrange 뒤에 유효하다. 가로 자리(물리 픽셀)가 정하는 값이다. 왼쪽 밖은 최소, 오른쪽 밖은 `count`다.
    // 왼쪽 밖의 최소는 `minimum_for`와 달리 지금 값을 읽지 않는다 (결정 10).
    [[nodiscard]] float value_at(float x) const noexcept;
    void arrange(const arrange_context& context) override;
    void draw(draw_context& context, const interaction_snapshot& interaction) const override;
    [[nodiscard]] access_info accessibility() const override;
    [[nodiscard]] std::optional<std::vector<input_action>> access_actions(const access_request& request) const override;
};

// include/luil/ui/accessibility.h, access_range 끝 (결정 7)
float step { 0.0f };  // 화살표 한 번이 옮기는 값이다. 0이면 알리지 않는다
float page { 0.0f };  // Page 키 한 번이 옮기는 값이다. 0이면 알리지 않는다
```

```cpp
luil::rating_config rating {};
rating.owner = u8"review";
rating.value = review_stars_;
rating.change_to = [](const float value) { return luil::make_app_action(review_rating_intent { value }); };
const float height { luil::rating_element::height_for(rating) };
const float width { luil::rating_element::width_for(rating) };
column.add(std::make_unique<luil::rating_element>(std::move(rating)), { .length = height, .cross_length = width });
```

## 규칙

**구성.** root(`rating`)는 접근 역할 slider다. 별, 채움, 미리 보기는 root가 직접 그리고 `draw_children`을 부른다. `change_to`가 있으면 걸음 하나마다 자식 칸(`rating_cell`)을 더한다. 정수 별은 `count`개, 반 별은 `2 * count`개다. 칸의 owner는 `owner`, U+001F, 칸 번호(1부터 십진수) 순이다.

- 칸은 hit와 hover와 끌기만 맡는다. 그리지 않고, 접근 역할은 none, Tab 자리는 아니며(`set_tab_stop(false)`), 손 모양 커서를 든다. 눌러서 얻는 초점은 root로 보낸다(`set_pointer_focus_target`). 칸을 누른 뒤 곧바로 ← →가 먹히게 하려는 것이다.
- root는 Tab 자리이고 `key_step_target`(가로 축)을 든다. 키는 초점을 따르므로 hit 대상은 넓히지 않는다. 표시 전용에는 칸도 커서도 키 역할도 없다.
- kind 둘(`rating`, `rating_cell`)은 `ui_element_id.h`의 `end_of_library_kinds` 바로 위에 더한다. test와 UIA 스크립트에 kind 숫자를 박지 않는다.
- root의 bounds는 별 줄이 차지한 폭이다 (결정 11). 비활성은 앱이 root에 거는 `set_enabled(false)`이고 칸이 arrange에서 따라간다 (결정 12).

**치수.** 논리 픽셀이고 그릴 때 배율을 곱한다.

| 부분 | 값 |
| --- | --- |
| 칸의 한 변 | `control_size`, 0이면 28. 자리 폭 / 별 수보다 크면 그 값으로 줄인다. 0 이하나 NaN은 기본 28이다 |
| 높이와 폭 | `height_for`는 한 변, `width_for`는 별 수 곱하기 한 변. 자리가 더 넓으면 왼쪽에 붙이고 남는 자리는 비운다. root의 bounds가 별 줄의 폭이라 남는 자리는 hit도 초점 테도 받지 않는다 |
| 별 | 칸 안 가운데, 한 변은 칸보다 8 작다. 칸이 16보다 좁으면 여백이 칸의 1/4로 줄어 별이 칸의 절반 아래로 작아지지 않는다. 윗꼭짓점이 아랫꼭짓점보다 더 오르므로 세로 가운데는 별의 경계 상자로 맞춘다. 안쪽 반지름은 바깥 반지름의 0.45배다 (결정 13) |
| hit 칸 | 걸음 하나의 폭 곱하기 자리 높이. 칸이 빈틈없이 이어져 별 사이도 칸이다 |

터치 앱은 한 변을 44(모바일 데모의 `touch_height`)로 올린다. 별 다섯이 220이다. 반 별은 칸 폭이 별의 절반(28이면 14, 44면 22)이라 터치에서는 더 올려야 한다.

**값.** 걸음 `s`는 정수 별 1, 반 별 0.5다. 격자점은 `s`의 정수배다. 증가 걸음은 현재 값보다 큰 가장 가까운 격자점, 감소 걸음은 작은 가장 가까운 격자점이고 `[minimum_for, count]`로 자른다(← →는 `value_step`의 decrease·increase로, PageUp·PageDown은 decrease_page·increase_page로 온다). 부동소수 오차는 걸음의 1/1000 안에서 같다고 본다. 메시지는 절대 값만이다. 값이 이산이라 델타(`change`)를 두지 않는다. 다음 frame 전에 같은 키가 겹쳐도 같은 목표라 한 걸음만 가는 것은 받아들인다(slider의 `change_to`와 같은 이유, [slider_element.h](../include/luil/ui/slider_element.h) 28~34행).

**그리기.** 별 `i`(0부터)의 채움 비율은 `clamp(값 - i, 0, 1)`이다. 0이면 빈 별(선), 1이면 채운 별(면), 그 사이는 별 가로의 그 비율 지점에서 clip을 둘로 나눠 왼쪽은 채움, 오른쪽은 빈 별로 그린다. 4.3이면 별 넷과 다섯째의 30%다.

| 상태 | 채움 | 빈 별의 선 |
| --- | --- | --- |
| 보통 | `accent` | `secondary_foreground` 1.5px |
| 미리 보기 | `accent_hover` | 같음 |
| 비활성 | `disabled_foreground` | `disabled_foreground` |

미리 보기는 활성이고 `change_to`가 있으며 `interaction.hovered`가 이 root의 칸이고 `interaction.pressed`가 이 root의 칸이 아닐 때 선다. 값을 그 칸의 값으로 바꿔 그린다. 칸의 값이 현재 값보다 작으면 사이의 별이 빈 별로 돌아간다. 누른 동안은 미리 보기를 끄고 값을 그린다. 끌기가 서면 controller가 hover를 갱신하지 않아(`ui_interaction.cpp` 547~570행의 끌기 분기는 `update_hover`를 부르지 않고 돌아간다) `hovered`가 누른 칸에 머무는데, 값은 절대 메시지가 이동마다 나가 포인터의 칸을 따르기 때문이다. 대가는 클릭 하나다. 시작 거리를 둔 손잡이라 누름과 뗌 사이에 메시지가 없어, 그 짧은 구간 동안 그림이 현재 값으로 돌아갔다가 뗀 뒤 새 값으로 간다. 이것은 받아들인다. 움직임이 없어 움직임 줄이기와 무관하다.

**입력.** 칸의 값은 칸 번호 곱하기 걸음이다.

| 입력 | 결과 |
| --- | --- |
| 칸을 눌렀다 뗌(클릭, 탭) | 칸의 값이 현재 값과 같고 `clearable`이면 `change_to(0)`, 아니면 `change_to(칸의 값)`. 초점이 root에 선다 |
| 시작 거리를 넘긴 끌기 | 넘는 순간 눌린 자리의 칸 값을, 이어서 포인터의 칸이 바뀔 때마다 그 칸의 값을 낸다. 줄 왼쪽 밖은 지울 수 있으면 0, 아니면 한 걸음(`minimum_for`와 달리 지금 값을 읽지 않는다, 결정 10), 오른쪽 밖은 `count`. 지우기 규칙은 없다 |
| ← → | 격자 한 걸음 |
| PageUp PageDown | 한 별(정수 별에서는 화살표와 같고 반 별에서는 걸음 둘이다). PageUp이 감소, PageDown이 증가다 (결정 14) |
| Home End | `minimum_for`, `count` |
| 끝에 닿은 키 | 빈 목록으로 삼킨다. 앱 단축키로 새지 않는다 |
| Ctrl·Alt를 든 키 | 앱 단축키로 흐른다([값 조절](value-step-design.md)) |

끌기는 지금 값을 읽지 않는다. 앞뒤 포인터의 칸이 같으면 메시지가 없고 다르면 뒤 칸의 값이다(slider의 [손잡이 규칙](slider-magnet-design.md)과 같다). 클릭은 그 frame의 `value`로 지우기를 판정한다. 빠른 두 번 누름은 클릭이 두 번이라 매기고 바로 지우는 데서 끝난다.

**접근성.** root는 역할 slider다(UIA Slider).

- 이름은 `name`, 비면 기본 문구다. 범위는 `{ minimum_for, count, 값, step, page }`다. `step`은 걸음이고 `page`는 한 별이다. 최소는 값을 품도록 `minimum_for`와 값 중 작은 쪽이다 (결정 15). 값 글(`access_info::value`)은 `value_name`, 비면 기본 문구다. 값 글이 비지 않아 UIA Value 패턴도 함께 선다(결정 8).
- `minimum_for`가 지우기 규칙을 범위로 말한다. 지울 수 없고 값이 있으면 최소가 한 걸음이라 UIA `SetValue(0)`은 provider가 먼저 `E_INVALIDARG`로 거절한다. 값이 0이면 최소가 0이다. 최소가 값에 따라 바뀌어도 UIA는 경계 변화를 알리지 않으므로(`uia_provider.cpp` 500행) 클라이언트가 쥔 최소가 낡을 수 있다. 거절은 호출 때 현재 범위로 하니 값은 어긋나지 않는다.
- `access_actions`의 `set_value`는 요청을 가장 가까운(같은 거리면 큰 쪽) 격자점으로 반올림하고 `[minimum_for, count]`로 자른다. 현재 값과 같으면 빈 목록, 아니면 `change_to(값)`이다. `change_to`가 없으면 nullopt라 읽기 전용이다. `get_IsReadOnly`가 현재 값으로 이 계획을 묻기 때문에 표시 전용만 읽기 전용으로 읽힌다([uia_provider.cpp](../src/win32/uia_provider.cpp) 1362행).
- 칸은 역할이 none이라 접근 tree에서 접히고, 별 위의 좌표 질의(`access_element_at`)는 root를 돌려준다.

**테마와 배율.** 색은 팔레트 역할뿐이고 글꼴 크기 설정은 보지 않는다. 별은 글이 아니다. 큰 글꼴 앱은 `control_size`를 올린다. 고대비에서는 채운 별이 면이고 빈 별이 선이라 색을 접어도 모양이 남는다. 미리 보기와 확정은 색만 다르다. 미리 보기는 포인터가 그 칸 위에 있는 동안만 서므로 받아들인다.

## 결정

**1. 미리 보기와 hit 구조.** 걸음마다 자식 칸을 두고 root가 별을 모두 그린다. `hovered`가 칸 하나를 가리켜 미리 보기가 반 별까지 정확하고, 칸이 빈틈없이 이어져 별 사이를 지나도 깜빡이지 않는다. 단일 요소로 미리 보기를 하려면 controller가 hover 자리를 포인터 이동마다 발행해야 하고, 그러면 모든 창이 다시 그려진다. 그래서 칸 수(정수 별은 `count`, 반 별은 그 두 배)만큼 element가 선다.

**2. 정수 별과 반 별.** `precision`이 정수(기본) 또는 반 별을 고른다. 걸음이 곧 칸이라 구조와 미리 보기가 그대로다. 임의 걸음은 두지 않는다. 칸이 별 폭을 잘게 가르면 손으로 맞출 수 없다. 반 별은 칸 폭이 별의 절반이라 터치에서 `control_size`를 올려야 한다.

**3. 지우기와 값 0.** 0은 아직 매기지 않음이고 값이다. `clearable`(기본 참)이면 같은 별을 다시 눌러 0으로 지우고 ← 끝과 Home도 0까지 간다. 거짓이면 한 번 매긴 뒤 최소가 한 걸음이고, UIA 범위가 그 거절을 대신 말한다. 빠른 두 번 누름은 매기고 지우는 데서 끝나고, 끌기는 지우지 않는다.

**4. 표시 전용과 소수 값.** `change_to`가 없으면 표시 전용이고, 모든 경우에 소수 값을 별의 일부 채움으로 그린다. slider와 같은 "조작 메시지가 없으면 읽기 전용" 규칙이라, 모드 칸을 따로 두어 `change_to`가 있는 표시 전용 같은 불가능한 조합이 생기지 않는다. 걸음 격자로 반올림해 그리면 평균 4.3이 4.5로 보여 정보를 잃는다. 평균과 내 점수를 함께 보이려면 요소 둘을 쓴다.

**5. 별 모양과 그리는 방법.** `SkPathBuilder` 경로로 그린다. 채움은 면, 빈 별은 선, 부분 채움은 clip 둘이다. 글꼴 크기와 hinting에 달리지 않아 반쪽이 정확하고 두 플랫폼이 같으며, typeface를 싣지 않는 [raster test](raster-test-design.md)가 픽셀로 잠근다. codicon 아이콘과는 선 굵기가 다를 수 있다.

**6. 터치의 시작 거리와 스크롤.** 칸의 끌기 손잡이에 시작 거리(`rating_drag_start_distance`)를 둔다. 터치는 탭이 클릭(칸의 값)이고, 축에 맞는 빠른 쓸기는 감싼 창의 스크롤이며, 스크롤이 될 수 없게 된 뒤 허용치를 넘기면 끌기다([touch-pen-input-design.md](touch-pen-input-design.md)). 마우스·펜은 누른 채 6 물리 픽셀을 넘기면 끌기다. slider처럼 거리 0이면 별 줄 위의 쓸기가 창을 흘리지 못하고 클릭이 없어 지우기(결정 3)도 서지 않는다. 그래서 값은 누르는 순간이 아니라 뗄 때 또는 거리를 넘길 때 바뀌고, 가로로 흐르는 창 안에서 별을 훑으려면 잠시 눌러 스크롤 후보가 닫힌 뒤 옮겨야 한다.

**7. 접근성 단계.** `access_range` 끝의 `step`·`page`(0이면 알리지 않는다)를 UIA `get_SmallChange`·`get_LargeChange`가 읽고, 별점은 걸음과 한 별을 채운다. 걸음이 이 컨트롤의 본질이라 보조 기술이 별 단위를 알아야 한다. 기본이 0이라 값을 채우지 않는 slider·scrollbar·진행률은 단계를 알리지 않는다.

**8. 접근 이름과 값 글.** 이름(`name`)과 값 글(`access_info::value`, "3 / 5")을 따로 둔다. 숫자만 알리면 5점 만점인 줄 모를 수 있고, 이름에 값을 넣으면 값이 바뀔 때마다 Name 속성이 바뀐다. 그래서 슬라이더에 Value 패턴이 RangeValue와 함께 서고 값이 바뀌면 두 알림이 모두 난다. Value 쪽 `IsReadOnly`는 같은 함수가 답하고, `SetValue(글)`은 텍스트 칸이 아니므로 `E_ACCESSDENIED`다.

## 구현에서 정한 결정

**9. 공개 helper 둘.** `count_of`(자른 별 수)와 `step_of`(한 걸음의 값)를 공개한다. `height_for`·`width_for`가 쓰는 같은 식을 test와 앱이 다시 짓지 않게 한다. 둘 다 헤더 안의 `constexpr`이라 다른 번역 단위에서 링크가 깨지지 않는다.

**10. 끌기의 왼쪽 밖.** `value_at`의 왼쪽 밖은 지울 수 있으면 0, 아니면 한 걸음이다. `minimum_for`는 지금 값을 읽어 값이 0이면 0을 주는데, 끌기가 그것을 쓰면 지울 수 없는 별점이 아직 매기지 않은 frame에서 끌 때 왼쪽 밖이 0이 되어 같은 끌기가 frame에 따라 다른 값을 낸다. 키와 보조 기술은 지금 값을 읽는 `minimum_for`를 그대로 쓴다.

**11. root의 bounds.** 슬롯 전체가 아니라 별 줄이 차지한 폭이다. 초점 테와 보조 기술의 사각형이 별에 붙고 빈 자리는 누르는 자리가 아니다. 높이는 슬롯 그대로이고 별은 그 안에서 세로 가운데에 선다.

**12. 비활성.** `rating_config`에 `enabled` 칸을 두지 않는다. 다른 요소처럼 앱이 root에 `set_enabled(false)`를 걸고, 칸은 arrange에서 root의 상태를 따라가 hit와 초점을 받지 않는다. 메시지를 내는 길(`emit`)도 한 번 더 막아 칸을 거치지 않는 호출도 비활성에서 말이 없다. 그림은 채움과 선이 모두 `disabled_foreground`다.

**13. 별 기하.** 안쪽 반지름은 바깥 반지름의 0.45배(정오각 별은 0.382), 빈 별의 선은 1.5 논리 픽셀에 둥근 이음이다. 칸이 16보다 좁으면 여백이 칸의 1/4로 줄어 별이 칸의 절반 아래로 작아지지 않는다. raster test가 채움·선·부분 채움의 위치를 잠근다.

**14. PageUp과 PageDown의 방향.** controller가 PageUp을 `decrease_page`, PageDown을 `increase_page`로 보낸다(슬라이더와 같고 세로 스크롤 막대의 관례다). 가로 별점에서는 PageUp이 줄이고 PageDown이 늘린다. 한 별은 정수 별에서 걸음 하나, 반 별에서 걸음 둘이다.

**15. 알리는 범위의 최소.** `minimum_for`와 값 중 작은 쪽이다. 표시 전용 평균이 한 걸음보다 작은 소수 값(0.4)을 가지면서 지울 수 없는 설정이면 `minimum_for`(한 걸음)가 값보다 커 UIA가 범위 밖 값을 읽는다. 값 정하기(`set_value`)는 `minimum_for`만 쓴다.

**16. 범위가 없는 요소의 변화량.** `get_SmallChange`·`get_LargeChange`는 `access_range`가 없는 요소에서 `get_Minimum`처럼 `UIA_E_INVALIDOPERATION`을 내지 않고 `S_OK`와 0을 돌려준다. 걸음을 알리지 않는 요소도 같은 답이다. 요소가 tree에서 사라졌을 때만 `UIA_E_ELEMENTNOTAVAILABLE`을 낸다. `get_Minimum`과 같은 COM 경계 가드를 거친다.

## 플랫폼

**Win32.** `win32_window.cpp`와 `window_surface.cpp`를 고치지 않는다. UIA는 Slider에 RangeValue(Value·Minimum·Maximum·IsReadOnly)와 값 글의 Value 패턴을 낸다. SmallChange·LargeChange는 별점이 걸음과 한 별을 알린다(결정 7). `step`·`page`를 비워 둔 요소는 0이다. 마우스·펜의 hover 미리 보기와 손 모양 커서는 지금의 입력 경로 그대로고, Windows 터치도 같은 controller라 결정 6의 규칙을 따른다.

**Android.** Java 소스는 0줄이다. 코어 element라 JNI도 unsupported도 없다.

- 별은 Skia 경로라 글꼴 없이 CPU와 Vulkan이 같다. 터치에는 hover가 없어 미리 보기는 마우스·펜이 연결된 때뿐이다. 터치는 탭이 칸의 값이고 끌기는 결정 6의 규칙이다. 스크롤과 가르는 허용치는 Android 설정의 `touch_slop`이 정한다([android_settings.cpp](../src/android/android_settings.cpp) 148행).
- 터치 앱은 `control_size`에 44를 준다. 별 다섯이 220이라 폭 360의 화면에서 양쪽 여백 16을 두고도 들어간다. 별이 10개인 앱은 폭에 맞춰 칸이 줄므로 목표가 작아진다.
- 접근성은 Android에서 소비되지 않는다([number-input-design.md](number-input-design.md)와 같은 까닭). 이름과 값 글은 Windows UIA만 읽는다.

## 다른 기능과의 관계

- **기본 문구.** `default_text.h`의 `rating_name()`(별점)과 `rating_value_name(value, count)`("3 / 5")를 쓰고 `rating_element.cpp`에는 한글 리터럴을 두지 않는다. 값 글은 값을 10배 반올림한 정수로 정수부와 소수 첫째 자리를 지어 로케일과 부동소수 서식 함수에 달리지 않는다.
- **값 조절.** [값 조절](value-step-design.md)의 변화량 계약은 델타이고, 별점은 절대 값만 나르는 예외다.
- **색 고르기.** 색상·알파 막대도 `access_range`의 `step`·`page`를 채운다([색 고르기](color-picker-design.md)).

## 확인

UIA test를 뺀 나머지는 `luil_core_tests`라 Windows와 Android에서 함께 돈다.

- [rating_element_tests.cpp](../tests/rating_element_tests.cpp): 칸의 배치와 값 자르기, 클릭·지우기·끌기·키의 메시지, 터치 쓸기와 감싼 창의 스크롤, 표시 전용과 비활성, 접근 범위·값 글과 `set_value`의 반올림.
- [raster_draw_tests.cpp](../tests/raster_draw_tests.cpp): 채운 별과 빈 별의 색, 소수 값의 부분 채움, hover 미리 보기와 누른 동안의 꺼짐, 비활성 색. hover는 UIA로 만들 수 없어 여기서 잠근다.
- [accessibility_tests.cpp](../tests/accessibility_tests.cpp): 칸이 접혀 접근 tree에 slider 한 노드만 서는 것과 `step`·`page`. [default_text_tests.cpp](../tests/default_text_tests.cpp): 값 글의 숫자 짓기.
- [uia_provider_tests.cpp](../tests/uia_provider_tests.cpp)(`luil_tests`, Windows): RangeValue·Value 패턴, 범위 밖 `SetValue`의 `E_INVALIDARG`와 표시 전용의 `E_ACCESSDENIED`, SmallChange·LargeChange, 단계를 채우지 않은 slider의 0.
- [demo_gallery_tests.cpp](../tests/demo_gallery_tests.cpp)와 [mobile_demo_page_tests.cpp](../tests/mobile_demo_page_tests.cpp): 데모의 별점 줄과 값을 되읽는 label. 모바일은 가로로 흐르는 창 안의 별 줄도 본다.

## 범위 밖

- 별 모양을 앱이 바꾸기(하트, 이미지)와 색 지정. 요소가 앱에서 색을 받는 자리는 없다([theming.md](concepts/theming.md)).
- 평균과 내 점수를 한 컨트롤에 함께 보이기(결정 4)와 별 옆 설명 글.
- 수 키(1~5)로 정하기, 세로 배치, 오른쪽에서 왼쪽 글 방향.
- 값 글의 숫자 서식(자릿점, 지역마다 다른 소수점 글자). 언어별 문장은 [문자열 표](i18n-design.md)에서 온다.
- slider·scrollbar가 `step`·`page`를 채우는 일.
- Android 접근성 계층.

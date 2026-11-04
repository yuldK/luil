# 색 고르기

사용자가 채도·명도 판, 색상 막대, 알파 막대, 미리 정한 견본, 16진 칸으로 색 하나를 고른다. 값은 앱이 드는 HSV(`hsv_color`)이고 판·막대·키·견본·보조 기술이 모두 절대 메시지 하나(`change_to`)를 탄다. 본체는 인라인으로 놓거나, 닫힌 색 칸이 여는 popup에 싣는다. 공개 형식은 [color_picker_element.h](../include/luil/ui/color_picker_element.h)의 `color_picker_config`·`color_picker_element`·`color_field_config`·`color_field_element`, [color_picker_popup.h](../include/luil/app/color_picker_popup.h)의 `make_color_picker_popup`이다. 값 형과 16진 함수([color_space.h](../include/luil/ui/color_space.h))는 [색 공간과 16진 색](color-space-design.md)에 있다.

값 조작은 [별점](rating-design.md)과 `slider_element`의 절대 메시지 규약을, 닫힌 칸과 popup은 [분할 버튼](split-button-design.md)의 "필드 popup 열림 규약"을, 기본 이름은 [기본 문구](default-text-design.md)의 헤더를 따른다.

## 문제

앱이 색 고르기를 만들려면 색 계산부터 그리기까지 모두 짓는다.

- 색 계산이 없다. HSV 변환과 공개 16진 함수가 없다(16진은 비공개로 스타일 읽기·검사기·데모가 각자 짓는다). [색 공간과 16진 색](color-space-design.md)이 푼다.
- 그라디언트를 그리는 요소가 없다. `src`에 `SkShader`를 쓰는 곳이 없고 slider 트랙은 단색이다. `SkShaders::LinearGradient`는 두 패키지의 `include/effects/SkGradient.h`에 있다.
- 2차원 끌기와 키가 없다. `slider_element`는 가로 한 축이고 끌기와 키는 델타다([slider_element.h](../include/luil/ui/slider_element.h) 11~16행). 판은 x·y 두 값을 절대로 낸다. 두 축 키 조합의 선례는 가상 목록 격자다([virtual_list_element.cpp](../src/ui/virtual_list_element.cpp) 540행 ←→ 처리기, 576행 세로 `key_step_target`).
- 보조 기술의 범위 값은 노드마다 하나다(`access_info::range`, [uia_provider.cpp](../src/win32/uia_provider.cpp) 942행). 판은 값이 둘이다.
- `accent_picker_element`는 카탈로그 강조색 id를 고르는 묶음이라 임의 색을 고르지 못한다([theme_picker_element.h](../include/luil/ui/theme_picker_element.h)).
- 요소는 앱에서 `ui_color`를 받지 않는다는 규칙이 있고 예외는 내용의 색(잉크 획)뿐이다([theming.md](concepts/theming.md)). 고를 색은 내용이므로 예외를 넓혀야 한다.

## 공개 형식

```cpp
// include/luil/ui/color_picker_element.h (치수는 논리 픽셀)
inline constexpr float color_picker_plane_size { 200.0f };
inline constexpr float color_picker_bar_height { 16.0f };
inline constexpr float color_picker_gap { 8.0f };
inline constexpr float color_picker_swatch_size { 32.0f };
inline constexpr float color_picker_preset_size { 24.0f };
inline constexpr float color_picker_hex_width { 96.0f };
inline constexpr float color_picker_hex_height { 28.0f };  // 견본 줄의 세로 가운데
inline constexpr float color_picker_drag_start_distance { 6.0f };  // 물리 픽셀 (결정 5)

struct color_picker_preset { ui_color color { 0 }; std::u8string name {}; };  // 이름이 비면 16진 글
struct color_picker_hex
{
    ui_element_id id {};  // 앱 kind다. 앱 정책의 text_target_of가 편집 대상으로 옮긴다 (결정 2)
    text_input_view value {};  // 앱의 초안이다
    bool invalid { false };  // 앱이 check_hex_color로 정한다
    ui_action commit {};  // 같은 표면 안에서 칸을 떠날 때와 Enter(Android 확정 단추)에 낸다 (결정 8). popup이 닫힐 때는 앱이 dismiss에서 확정한다
    std::u8string name {};  // 비면 기본 문구
};
struct color_picker_config
{
    std::u8string owner {};
    hsv_color value {};  // 앱 상태다
    bool alpha { false };  // 알파 막대와 8자리 16진 (색 공간 결정 2)
    std::function<input_action(hsv_color value)> change_to {};  // 없으면 표시 전용
    std::optional<color_picker_hex> hex {};
    std::vector<color_picker_preset> presets {};  // 내용의 색이다 (결정 6)
    float plane_size { 0.0f };  // 0이면 200. 자리 폭보다 크면 줄인다
    float bar_height { 0.0f };  // 0이면 16. 터치 앱이 올린다
    std::u8string name {}, plane_name {}, hue_name {}, alpha_name {};  // 비면 기본 문구
};
class color_picker_element final : public ui_element
{
public:
    explicit color_picker_element(color_picker_config config);
    [[nodiscard]] static size_f size_for(const color_picker_config& config) noexcept;
    [[nodiscard]] static ui_element_id plane_id(std::u8string_view owner);  // popup 초점 요청의 대상 (결정 3)
    // arrange 뒤에 유효하다. 물리 좌표를 받고 트랙 밖은 끝으로 자른다. 끌기·클릭·test가 같은 함수를 쓴다.
    [[nodiscard]] hsv_color value_at_plane(float x, float y) const noexcept;
    [[nodiscard]] float hue_at(float x) const noexcept;
    [[nodiscard]] float alpha_at(float x) const noexcept;
    void arrange(const arrange_context& context) override;
    void draw(draw_context& context, const interaction_snapshot& interaction) const override;
    [[nodiscard]] access_info accessibility() const override;
};

struct color_field_config
{
    std::u8string owner {};
    hsv_color value {};
    bool alpha { false };
    bool open { false };  // popup이 떠 있는지는 앱 상태다
    std::function<input_action(bool open)> set_open {};
    std::u8string name {};  // 비면 기본 문구
};
class color_field_element final : public ui_element  // 높이는 dropdown_height(28)
{
public:
    explicit color_field_element(color_field_config config);
    void arrange(const arrange_context& context) override;
    void draw(draw_context& context, const interaction_snapshot& interaction) const override;
    [[nodiscard]] access_info accessibility() const override;
    [[nodiscard]] std::optional<std::vector<input_action>> access_actions(const access_request& request) const override;
};

// include/luil/app/color_picker_popup.h (make_menu_popup과 같은 꼴, 정의는 src/host/color_picker_popup.cpp)
inline constexpr float color_picker_popup_padding { 8.0f };  // 본체를 두르는 여백
struct color_picker_popup_config
{
    std::u8string id {}, anchor {};
    float scale { 1.0f };
    field_popup_anchor below {};  // place_field_popup으로 x·y를 정한다
    std::function<input_action(popup_dismiss_reason)> dismiss {};
    std::optional<popup_corner> corner {};
};
[[nodiscard]] ui_popup make_color_picker_popup(color_picker_config picker, color_picker_popup_config popup);

// include/luil/ui/ui_element_id.h, end_of_library_kinds 바로 위 (frozen_col의 table_row_lane 뒤)
color_picker, color_picker_plane, color_picker_bar, color_picker_preset, color_field,
```

## 규칙

**구성.** root(`color_picker`)가 견본을 직접 그리고 `draw_children`을 부른다. 자식은 판(`color_picker_plane`), 색상 막대와 알파 막대(`color_picker_bar`), 견본 칸(`color_picker_preset`), 앱 id의 16진 칸(`text_input_element`, [combo_box_element.cpp](../src/ui/combo_box_element.cpp) 41행처럼 앱이 준 id를 쓴다)이다. owner는 `owner`, U+001F, `plane`·`hue`·`alpha`·견본 번호(1부터) 순이다. 세로로 판, 색상 막대, 알파 막대, 견본과 16진 칸의 줄, 견본 칸 줄이 `color_picker_gap`을 두고 선다. 견본 칸은 폭에 맞춰 다음 줄로 넘긴다. 비활성은 앱이 root에 거는 `set_enabled(false)`이고 자식이 arrange에서 따라간다(별점 결정 12).

**값과 메시지.** 메시지는 `change_to(hsv_color)` 하나다(결정 1). 부분은 자기 채널만 바꾸고 나머지는 그 frame의 `value`에서 옮긴다. 판은 채도와 명도, 막대는 색상이나 알파, 견본 칸은 `hsv_from_color(견본, value)`다. 끌기는 자기 채널의 지금 값을 읽지 않는다. 앞뒤 포인터의 값이 같으면 메시지가 없다. 키는 지금 값에서 한 걸음이고, 값이 격자 사이면 이웃 격자점으로 간다(별점과 같다). 클릭은 뗀 자리의 값이다. 범위는 `clamp_hsv`로 자르고 8비트 색은 `color_from_hsv`로만 짓는다. 16진 확정은 앱이 `hsv_from_color(색, 지금 값)`로 받아 회색·검정에서도 색상을 지킨다. 앱은 `change_to`를 받을 때 16진 초안을 `format_hex_color`로 다시 쓴다.

**입력.**

| 부분 | 포인터 | 키 |
| --- | --- | --- |
| 판 | 클릭·탭은 그 자리의 채도·명도다. 시작 거리를 넘기면 끌기이고 넘는 순간 누른 자리 값을 낸다 | ←→ 채도 1%, ↑↓ 명도 1%, PageUp·PageDown 명도 10%, Home·End 명도 0·100% |
| 색상 막대 | 같다(가로 자리의 색상) | ←→ 1°, PageUp·PageDown 10°, Home·End 0°·360° |
| 알파 막대 | 같다 | ←→ 1%, PageUp·PageDown 10%, Home·End 0·100% |
| 견본 칸 | 클릭·탭 | Enter·Space. 칸 사이는 ←→ |

- 판의 ↑↓·Page·Home·End는 세로 `key_step_target`(`up_increases`), ←→는 `set_key_handler`다. 가상 목록 격자의 조합이다. 막대는 가로 `key_step_target`이다.
- 끝에 닿은 키는 빈 목록으로 삼킨다. Ctrl·Alt를 든 키는 앱 단축키로 흐른다([값 조절](value-step-design.md)).
- 16진 칸은 같은 표면 안에서 떠날 때와 수식 키 없는 Enter에 `commit`을 낸다(결정 8). Enter는 칸의 키 처리기가 받는다. 한 줄 칸이 쓰지 않은 Enter가 조상 전파의 첫 자리인 칸에 온다.
- Tab 자리는 판, 색상 막대, 알파 막대, 16진 칸, 견본 칸 줄(가로 `set_focus_group`, 한 자리) 순이다. root는 자리가 아니다. 커서는 `ui_cursor`에 십자가 없어 손 모양이다.

**접근성.** 키보드 초점이 서는 노드가 곧 보조 기술이 보는 노드다.

- root는 `group`이고 이름은 `name`, 비면 기본 문구(색)다. 값 글은 `format_hex_color`라 UIA Value 패턴이 읽기 전용으로 선다(989행, `SetValue`는 1798행에서 `E_ACCESSDENIED`). 견본은 root가 그리고 노드가 아니다.
- 판은 `slider`, 이름 기본 "채도와 명도", 값 글 "채도 40%, 명도 80%"이고 범위는 없다(결정 4). RangeValue가 서지 않는다.
- 막대는 `slider`이고 범위는 색상 `{ 0, 360, h, 1, 10 }`, 알파 `{ 0, 100, a * 100, 1, 10 }`이다. 별점이 연 `step`·`page`(SmallChange·LargeChange, 1426~1456행)를 채운다. `set_value`는 그 채널만 바꾼 `change_to`이고 같은 값이면 빈 목록, `change_to`가 없으면 nullopt라 읽기 전용이다.
- 견본 칸은 `button`이고 이름은 `name`, 비면 16진 글이다. 16진 칸은 `edit`이라 UIA `SetValue`가 앱의 편집 대상을 탄다.

**그리기·테마·고대비.** 판은 색상의 순색을 칠하고, 가로 흰색에서 투명한 흰색으로, 세로 투명에서 검정으로 그라디언트 둘을 얹는다. 결과가 sRGB 부호 값에서 HSV 식 `v * ((1 - s) * 흰색 + s * 순색)`과 같다. 색상 막대는 일곱 정지점(빨강, 노랑, 초록, 청록, 파랑, 자홍, 빨강)이다. 알파 막대와 견본은 4 논리 픽셀 체커(흰색, #CCCCCC) 위에 색을 얹는다.

- 판·막대·견본·견본 칸은 내용의 색이라 모든 테마와 고대비에서 실제 색이다(theming.md의 예외를 넓힌다). 고대비에서 그림을 덮을지 요소가 고르는 선례는 `palette_scope_element.cpp` 27행(`in_high_contrast`)이다. 둘레 1px은 `control_border`(고대비에서 `window_foreground`, ui_theme.cpp 245행), 초점 테는 `ui_tree::draw_focus_ring`이다.
- 손잡이는 원(판, 반지름 7)과 세로 막대(막대, 폭 6)다. 안쪽 2px 테는 손잡이 아래 색이 `is_dark_background`면 흰색, 아니면 검정이고 바깥 1px은 반대 색이다(강조색 견본의 체크 색 판정, theme_picker_element.cpp 107행). 어느 색 위에서도 보인다.
- 비활성은 내용을 40% 불투명으로, 손잡이를 `disabled_foreground`로 그린다. 움직임이 없어 움직임 줄이기와 무관하다. 치수는 논리 픽셀이고 그릴 때 배율을 곱한다.

**색 칸과 popup.** `color_field_element`는 `dropdown_element`의 모양이다. 견본 사각형(18), 16진 글, 펼침 화살표를 그린다.

- 접근 역할 `combo_box`, 이름 기본(색), `expanded = open`, 값은 16진 글이다. expand·collapse는 `set_open(목표)`다. 클릭은 `set_open(!open)`, 키는 `field_popup_key_handler(open, set_open, true)`, 열린 동안 root에 `set_focus_leave_action`을 단다(분할 버튼 규약).
- `make_color_picker_popup`이 `size_for`로 크기를 정하고, tree를 `scale`로 배치하고, `place_field_popup`으로 자리를 놓는다. 크기는 논리 상수의 합이라 글 폭을 재지 않는다. 배율로 잰 글 폭이 모자라 생기는 잘림은 이 popup에 없다.
- 열 때 앱은 `focus_request { surface = popup id, target = plane_id(owner) }`를 싣는다. 다른 표면으로 옮긴 초점은 떠남으로 치지 않아([ui_interaction.cpp](../src/ui/ui_interaction.cpp) 4464~4467행) 칸이 스스로 닫히지 않는다. Tab은 초점이 선 표면의 tree에서 돈다(4061행). Esc 닫기(`escape_key`)에서는 앱이 칸으로 돌아오는 초점 요청을 한 번 더 싣는다. popup이 사라지면 초점은 지워질 뿐이다. 다른 닫는 계기에서는 돌리지 않는다. 사용자가 누른 자리가 초점을 가진다.
- 닫는 계기는 분할 버튼 표 그대로다. 16진 칸을 실은 popup은 글을 치는 popup이라 앱이 `surface_moved`·`activation_changed`에 빈 액션을 줘 남긴다. popup이 사라지면 그 tree가 없어 초점 떠남 훅이 서지 않으므로(ui_interaction.cpp 4460~4461행) 앱은 닫는 메시지를 처리할 때 읽히는 16진 초안을 확정한다. 다른 필드를 눌러 임자가 바뀌는 길은 열기 메시지가 바깥 누름 닫기보다 먼저 와 닫는 메시지가 아무것도 하지 않으므로, 데모는 임자가 바뀌는 자리(`show_popup`)에서도 같은 확정을 한다. 한 번에 하나만은 앱의 열린 필드 owner 하나(`open_popup_`)로 지킨다.
- 열린 동안 칸을 다시 누르면 [X-4 규칙](menu-focus-fixes-design.md)("펼친 요소의 클릭은 누를 때의 액션")이 닫는다. 칸이 `expanded`를 알리므로 따로 할 일은 없다.

## 결정

색 모델(HSV, `hsv_color`를 앱이 든다)과 8자리 순서(`#RRGGBBAA`)는 [색 공간과 16진 색](color-space-design.md)의 결정 1·2다.

**1. 메시지 모양.** `change_to(hsv_color)` 하나다. 앱 처리기가 하나이고 견본·16진·보조 기술이 같은 길을 탄다. 판을 끄는 메시지는 build 때의 색상·알파를 담으므로, 같은 frame 안에서 두 부분을 함께 조작하면 앞의 것이 덮인다.

**2. 16진 칸.** 컨트롤이 앱이 준 id(앱 kind)로 `text_input_element`를 품는다. 자리·폭·오류 테두리·접근 이름이 한 컨트롤 안에서 서고 popup에 한 덩어리로 실린다(콤보와 같다). 거르기·검사·쓰기는 순수 함수다. 글 편집은 앱의 것이라 앱이 초안을 들고, 정책 `text_target_of`에 그 kind를 잇고, `apply_text_edit`에 `hex_color_filter`를 준다.

**3. 놓는 자리와 popup 초점.** 인라인 본체, 색 칸, `make_color_picker_popup`을 주고, 열 때 초점을 popup의 판으로 옮긴다. 열자마자 화살표가 판을 움직이고 화면 읽기가 판을 읽는다. 초점을 칸에 두면 막대·견본·16진 칸에 키로 닿지 못한다. popup이 사라지면 초점이 지워지므로, Esc로 닫을 때 칸으로 돌리는 요청은 앱이 싣는다.

**4. 판의 접근성.** `slider` 한 노드가 두 값을 글로 알리고 범위는 없다. 초점 노드와 읽히는 노드가 같다. 한 노드의 범위는 한 축만 말할 수 있어, 명도만 실으면 채도와 헷갈린다. 보조 기술이 숫자로 값을 정하는 길은 막대와 16진 칸이다.

**5. 터치 시작 거리.** 판과 두 막대 모두 시작 거리가 6 물리 픽셀이다(별점과 같다). 터치에서 판 위 쓸기가 감싼 창을 흘리고, 탭과 클릭이 그 자리 값이다([touch-pen-input-design.md](touch-pen-input-design.md)). `pointer_drag_target::start_distance`는 포인터 종류를 가르지 않는 칸 하나라 마우스만 0으로 둘 수 없다. 그래서 마우스로 눌러도 떼거나 6을 넘기 전까지 손잡이가 오지 않고, 터치로 판을 끌려면 잠깐 눌러야 한다.

**6. 미리 정한 견본.** `presets`(색과 이름)를 설정에 둔다. 비면 줄이 없다. 자주 쓰는 색과 원래 색 되돌리기(첫 견본)를 앱이 준다. 고를 값과 함께 요소가 앱의 `ui_color`를 받는 자리라 내용의 색 예외에 든다.

**7. 판 그리기.** Skia 선형 그라디언트로 그린다. 크기·배율과 무관하게 한 번에 그리고 식이 HSV와 같다. CPU에서 색상마다 그림을 지으면 색상이 바뀔 때마다 판 크기의 픽셀을 다시 지어야 한다.

**8. 16진 칸의 Enter.** 수식 키 없는 Enter와 Android 확정 단추(`text_input_config::submit`)가 `commit`을 낸다. 칸에 머물러 이어 고칠 수 있고, 초점을 옮기지 않는 Android 확정 단추로도 확정된다. 칸에 초점이 있는 동안 Enter는 기본 단추로 가지 않는다.

## 플랫폼

**Win32.** UIA는 root에 Value(읽기 전용), 판에 Value, 막대에 RangeValue(SmallChange·LargeChange 포함), 색 칸에 ExpandCollapse와 Value를 낸다. popup은 활성화를 받지 않는 별도 창이라 키는 앵커 창에서 오고 논리 초점이 popup tree로 보낸다. popup 안 16진 칸의 IME는 [popup-ime-design.md](popup-ime-design.md)의 길이다.

**Android.** Java 소스는 0줄이다. 코어 요소와 overlay라 JNI도 unsupported도 없다. 시스템 대화를 부르지 않고 같은 요소를 그린다.

- 시작 거리와 스크롤을 가르는 허용치는 Android 설정의 `touch_slop`이다([android_settings.cpp](../src/android/android_settings.cpp) 120행). 터치 앱은 `bar_height`를 올리고 `plane_size`는 폭에 맞춰 준다.
- 소프트 키보드에서 16진 칸은 일반 키보드다.
- Android의 luil에는 접근성 계층이 없다. 접근성 규칙은 Win32 UIA 기준이다.

## 다른 기능과의 관계

- **기본 문구.** `default_text`의 `color_picker_name()`(색), `color_picker_plane_name()`(채도와 명도), `color_picker_plane_value(s, v)`("채도 40%, 명도 80%", 백분율은 lround 정수), `color_picker_hue_name()`(색상), `color_picker_alpha_name()`(불투명도), `color_picker_hex_name()`(16진 색)이다.
- **popup 초점 규약.** 메뉴가 아닌 popup은 초점을 popup으로 옮긴다(결정 3). [날짜 고르기](date-picker-design.md)가 같은 규약을 따른다.
- **16진 칸의 kind.** 편집 메시지는 대상으로만 갈린다. 한 앱에 16진 칸이 둘이면 앱 kind와 편집 대상도 둘이어야 한다([text_targets.h](../examples/demo/text_targets.h)).

## 확인

- [color_picker_element_tests.cpp](../tests/color_picker_element_tests.cpp)(core): 부분의 자리와 값(`value_at_plane`의 모서리와 밖 자르기), 클릭과 끌기의 경계, 키 표, 표시 전용과 비활성, Tab 순서, 16진 칸의 `commit`, 색 칸의 열림 규약, popup의 크기와 자리. 색 계산의 시험은 [색 공간과 16진 색](color-space-design.md)에 있다.
- [accessibility_tests.cpp](../tests/accessibility_tests.cpp)(core): 접근 tree의 모양과, 막대의 `set_value`가 그 채널만 바꾸는지. [uia_provider_tests.cpp](../tests/uia_provider_tests.cpp): 판은 Value만, 막대는 RangeValue, root의 `SetValue`는 `E_ACCESSDENIED`, 색 칸의 Expand.
- [raster_draw_tests.cpp](../tests/raster_draw_tests.cpp)(core): 판의 모서리와 가운데 색, 색상 막대의 정지점, 알파 체커, 손잡이 테의 색, 고대비의 둘레. 투명 정지점이 검정이면 판의 가운데가 회색으로 틀린다.
- [demo_gallery_tests.cpp](../tests/demo_gallery_tests.cpp)와 [mobile_demo_page_tests.cpp](../tests/mobile_demo_page_tests.cpp)(core): 데모의 조립. popup이 닫히거나 다른 필드가 열릴 때 16진 초안이 확정되는지는 앱의 몫이라 여기서 잡는다.

## 범위 밖

- 화면에서 색 뽑기(스포이트), OKLCH·HSL 판, 넓은 색역, 색 이름.
- RGB 숫자 칸. 앱이 `number_input_range { 0, 255 }`로 둔다.
- 이전 색 견본과 사용자 견본 저장. 앱이 첫 견본으로 원래 색을 준다.
- 강조색 고르기와 합치기, 고른 색으로 강조색 만들기. `accent_picker_element`를 대신하지 않는다.
- 세로 막대 배치와 원형 색상환. Android 접근성 계층.

# 테마와 글꼴

`current_system_appearance()`는 어느 스레드에서나 host가 마지막으로 관찰한 표시 설정 전체를 돌려준다. `resolve_color_theme(preference, value.high_contrast, value.prefers_light)`로 표면과 같은 테마를 고른다. 고대비이면 `high_contrast_palette_for(value.contrast_colors)`를 쓴다.

`app_delegate::make_system_appearance_message`는 UI 스레드에서 불린다. 첫 메시지는 첫 frame 전에 처리하며 이후에는 값이 달라질 때만 알린다. 기본 훅은 빈 메시지를 돌려준다. inbox가 찰 수 있으므로 메시지를 계기로 최신 값을 다시 읽을 수 있다. 고대비가 꺼지면 대비 색은 기본값이다. Windows는 시스템 색 변경도 관찰한다. Android는 시스템 대비에 맞춘 기본색을 쓰고 별도 투명 효과 설정이 없어 `transparency`가 참이다.

앱은 [`appearance_settings`](../../include/luil/theme/appearance.h)로 테마 선호와 accent id를, `font_settings`로 UI·고정폭 글꼴 가족을 게시한다. 좁은 범위는 `appearance_overrides`와 `font_overrides`의 optional 값으로 덮어쓴다.

`theme_preference`는 `system`, `light`, `dark`다. `apply_overrides()`는 지정된 항목만 대체한다. accent override의 빈 문자열은 미지정으로 취급하지만, font override의 빈 문자열은 내장 기본 글꼴을 명시적으로 선택한다. accent id를 모르는 경우에도 저장된 문자열은 보존하고 표시 계층은 색 테마의 기본 강조색으로 물러선다. 테마가 정하지 않았으면 라이브러리 기본(`mint`)이다. font family가 비어 있거나 설치되지 않아도 설정 값은 보존하고 font resolver가 내장 글꼴을 선택한다.

## 팔레트

`resolve_color_theme()`는 high contrast, system의 OS 선호, 명시적 light/dark 순서로 실제 테마를 고른다. `accent_definition`은 하나의 대표색(`swatch`, 라이브러리 화면은 읽지 않는다)과 dark/light별 네 역할을 제공한다.

| 역할 | 용도 |
| --- | --- |
| `accent` | 채움·테두리·정상 상태 |
| `hover` | 강조 요소의 hover |
| `soft` | 배지·선택 행 같은 옅은 바탕 |
| `emphasis_foreground` | 강조 바탕 위 글자 |

`compose_palette()`는 중립 색(`neutral_color_palette`)과 이 네 역할, 그리고 `accent_tones`를 한 `ui_color_palette`로 접는다. 의미를 색 하나에만 싣지 않고 disabled, warning, error, divider 같은 별도 역할을 둔다. `color_palette_for()`는 그 위의 편의 함수로, 테마에 맞는 중립 색과 accent 정의의 테마별 역할을 골라 넘긴다. high contrast에서는 accent도 중립 색도 무시하고 OS 시스템 색을 `high_contrast_palette_for()`로 사용한다.

accent 4역할에서 파생한 역할은 팔레트에 따로 있다. element가 알파를 발명하지 않도록 합성이 tone을 얹어 만든 색이다.

| 파생 역할 | 얹는 자리 | 양 (`accent_tones`) |
| --- | --- | --- |
| `accent_pressed` | `accent` | `pressed` |
| `soft_button_background`·`soft_button_hover_background` | `soft`·`hover` | `soft_button`·`soft_button_hover` |
| `active_toggle_background` | `soft` | `active_toggle` |
| `selection_background` (+ `selection_foreground`) | `soft` | `selection` |
| `row_selection_background` | `soft` | `row_selection` |
| `drop_target_background` | `accent` | `drop_target` |
| `danger_button_background`·`_hover_`·`_pressed_` | `error_accent` | `danger_button`·`_hover`·`_pressed` |

high contrast는 이 파생 역할도 알파 없이 highlight 짝으로 접는다. `row_selection_background`만은 알파 0으로 접어 채움을 없앤다 — 행의 글자는 앱이 그려 highlight 글자로 바꿀 수 없으므로 온전한 highlight를 깔면 글이 사라지고, 왼쪽 표식(`accent`)이 어느 행인지 남긴다. `selection_foreground`는 텍스트 입력이 고른 구간의 글자에 쓰는 짝이라 high contrast에서만 본문 글자와 달라진다.

accent 카탈로그는 `assets/accents.json`에서 빌드 시 생성된다. `system` accent는 OS key color를 실행 시점에 `make_system_accent()`로 합성하고 `set_system_accent()`의 atomic 값으로 교체한다. 정적 `accent_catalog()`에는 넣지 않고 `system_accent()`가 optional 값으로 반환한다. `accent_for()`는 값으로 반환하므로 정적 카탈로그나 실행 시점 합성 결과의 수명이 호출자에게 새지 않는다. 항목의 이름은 `accent_label()`이 라이브러리 언어(`set_text_languages`)로 고른다.

고를 수 있는 강조색은 색 테마마다 다를 수 있고 실행 중에 더하고 뺄 수 있다 ([강조색 더하기와 빼기](#강조색-더하기와-빼기)).

입력 칸과 컨트롤의 경계(`input_border`·`control_border`)는 반투명 색이다. 내장 색 테마 모두에서 그 색을 창·표면·올라온 바탕(`window_background`·`surface_background`·`raised_background`) 위에 합성한 값은 바탕과 3:1 이상이다 (WCAG 1.4.11 비글자 대비, `tests/ui_theme_tests.cpp`의 `[border-contrast]`). 라이트의 `inputBorder`는 `#1f1f1f80`이다.

## 스타일 — 앱이 정하는 중립 색과 치수

키 컬러는 사용자 설정이지만 바탕·표면·글자·구분선 같은 **중립 색**은 앱의 것이다. [`ui_style`](../../include/luil/theme/ui_style.h)이 그 자리다: 두 테마의 `neutral_color_palette`, `accent_tones`, 치수 `ui_metrics`(본문·작은 글자 크기, 컨트롤·행 모서리, 컴포넌트 글의 굵기 `font_weights`, [컨트롤 크기](#컨트롤-크기)), 컴포넌트 칸, 강조색 목록이다. 굵기는 JSON의 `metrics.fontWeights`이고 빠져도 된다 ([글꼴 굵기와 기울임](../font-style-design.md)).

내장값은 `assets/style.json`에서 빌드 시 생성되며 `default_ui_style()`이 돌려준다. 앱이 손대는 길은 둘이다.

- **빌드 시점** — 같은 스키마의 JSON을 `LUIL_STYLE`로 준다 ([자산 파이프라인](asset-pipeline.md)). 앱 브랜딩처럼 고정된 값이면 이것으로 충분하다.
- **실행 시점** — `ui_style` 값을 세워 배치(`make_arranged_tree`)에 `shared_ptr`로 넘긴다. tree가 그 값을 들고(`ui_tree::style`) 그 tree는 그 값으로 그려진다. 값을 계산해서 만드는 앱(OS 색에서 중립 색을 뽑는 경우 등)은 `compose_palette()`가 같은 규칙으로 팔레트를 접어 주므로 그리기 코드가 그것을 구별하지 못한다.
  - 스타일 JSON을 실행 중에 읽는 공개 함수는 없다.
  - **읽는 차례**는 그리는 tree의 스타일, `ui_frame::style`, 내장 스타일이다. `ui_frame::style`은 tree에 스타일을 싣지 않은 앱의 길이다. 주 tree의 스타일이 `ui_frame::style`과 다르면 host가 게시하는 frame에 tree의 것을 실으므로, 창 테두리처럼 frame에서 읽는 자리도 tree를 따른다.
  - 직접 배치하는 앱은 뿌리의 `arrange_context::style`을 채우고 `ui_tree { root, style }`로 싣는다. 치수(`metrics`)만 넘긴 배치는 스타일을 싣지 않으므로 `ui_frame::style`의 치수를 같게 맞춰야 한다.
  - popup 도우미(`make_menu_popup`·`make_color_picker_popup`·`make_date_picker_popup`)는 config의 `style`에 받는다. 비우면 내장 스타일로 재므로 스타일을 바꾼 앱은 반드시 준다. 하위 메뉴는 부모 popup의 것을 잇는다. 앱이 직접 짓는 popup tree는 주 tree처럼 `make_arranged_tree`에 넘긴다.

중립 색 가운데 `backdrop_background`(`backdropBackground`)는 창 배경 효과가 선 표면(주 창·보조 창·popup)의 바탕이다. 알파가 효과를 얼마나 비출지를 정하고, 효과가 서지 않은 창은 이 색을 쓰지 않는다([창 배경 효과](../backdrop-design.md)). 이 키가 없는 스타일은 `windowBackground`로 물러선다.

구문 색 여섯(`syntax_keyword`·`syntax_string`·`syntax_comment`·`syntax_number`·`syntax_type`·`syntax_function`, JSON은 `syntaxKeyword`…`syntaxFunction`)은 코드 칸의 `text_span`이 `text_color_role::keyword`…`function`으로 고르는 색이다. 경고·오류색처럼 키 컬러와 무관한 중립 색이라 `compose_palette`가 그대로 옮기고, 키가 없는 스타일은 본문색(`primaryForeground`)으로 물러선다. 내장값은 창·표면·입력 칸의 바탕 위에서 대비 4.5:1 이상이다. 고대비 팔레트는 여섯을 모두 시스템 창 글자색 하나로 접으므로, 렉서는 의미를 색에만 싣지 않고 굵기·기울임(`text_span::bold`·`italic`)에도 싣는 편이 좋다 ([구문 강조](../syntax-highlight-design.md)).

글과 선으로 읽히는 색은 채움 색과 따로 선다. `accent`와 `accent_hover`는 채움·테두리의 색이라 어두운 바탕에서는 글의 대비가 모자라기 때문이다.

| 팔레트 역할 | 보통 테마 | 고대비 | 쓰는 자리 |
| --- | --- | --- | --- |
| `link_foreground` | `accent.emphasis_foreground` | 링크 색 | 링크 단추·마크다운·입력 칸의 링크, `text_color_role::accent` |
| `focus_ring` | `accent`, `hover`, `emphasis_foreground` 차례로 창·표면·올라온 바탕에서 3:1 이상인 첫 색 (없으면 마지막) | highlight 바탕색 | 키보드 초점 테, 한 줄·여러 줄 입력 칸의 초점 테두리, 열린 dropdown·날짜 칸·색 칸의 테두리, 가상 목록의 커서 테와 표의 셀 커서 테 |
| `placeholder_foreground` | `neutral_color_palette::placeholder_foreground` | 비활성 글자색 | 한 줄·여러 줄 입력 칸의 자리 표시 글 |
| `success_accent` | `neutral_color_palette::success_accent` | 링크 색 | 성공 알림, 추가된 줄의 바탕 |
| `caption.inactive_foreground` | `neutral_color_palette::caption.inactive_foreground` (비면 캡션 글자색을 캡션 바탕 쪽으로 섞은, 대비 4.5:1에 닿는 가장 흐린 색) | 비활성 글자색 | 비활성 창의 캡션 글과 글리프. 0이면 비활성 글자색, 그것도 0이면 캡션 글자색 |
| `danger_button_foreground`·`_hover_`·`_pressed_` | `error_accent`에서 본문색 쪽으로 8분의 1씩 옮겨, 그 상태의 위험 채움을 창·표면·올라온 바탕에 얹은 색 모두와 4.5:1 이상인 첫 색 (없으면 본문색) | 쉼은 단추 글자색, hover·눌림은 highlight 글자색 | 옅은 위험 단추의 글자. 0이면 `error_accent` |

앱이 가상 목록의 행(`build_row`), table의 칸(`build_cell`), 머리 칸(`build_header`)에 지어 넣은 내용은 앱의 것이라 라이브러리가 색을 바꾸지 않는다. 고대비에서 그 내용이 hover·눌림·놓을 자리 채움 위에 서면 앱이 `button_hover_foreground`를 골라야 읽힌다. 탭의 배지 알약은 제 바탕이 있어 그대로 그린다. 고대비의 강조·위험 글자 단추는 쉼의 채움부터 보조 글자색이 묻히므로 꼬리 글도 라벨 색이다.

`focus_ring`은 테마 이름이 아니라 바탕과의 대비로 고른다. 합성은 자기가 어두운 쪽인지 모르고, 앱은 `dark`에 밝은 바탕을 둘 수 있다. 내장 색의 글자 역할은 창·표면·올라온 바탕에서 4.5:1 이상이다. 팔레트를 `compose_palette()` 없이 손으로 채우며 앞의 넷을 비우면(0) 그리는 쪽이 그 역할이 생기기 전의 색으로 물러선다. `link_foreground`·`focus_ring`·`success_accent`는 `accent`, `placeholder_foreground`는 `primary_foreground`의 절반 알파다. 비운 칸은 바탕과의 대비를 보장하지 않으므로 읽히는 색을 정하려면 채운다. 이 넷에서 0은 투명이 아니라 채우지 않음이다. 투명하게 하려면 알파가 0이고 RGB가 0이 아닌 값(예: `0x00ffffff`)을 넣는다. `with_alpha(검정, 0)`은 0이라 비운 것으로 읽힌다. 비활성 캡션과 옅은 위험 단추의 글자는 비우면 표에 적은 색으로 물러서 그린다.

hover·눌림 채움(`button_hover_background`·`button_pressed_background`) 위의 본문 글자는 `button_hover_foreground`다. 고대비의 채움은 highlight라 보조 글자·글리프·선·채운 표시까지 그 짝을 쓰고, 채운 표시 위의 체크는 채움 바탕색으로 판다. 고대비의 놓을 자리 채움(`drop_target_background`)도 highlight라 목록 행, 표 행, 탭의 글·글리프·커서 테가 같은 짝을 쓴다. 채움이 깔린 표 행은 체크 상자도 테와 채움이 짝 색이고 그 위의 체크는 채움 바탕색이다. 끄는 동안에도 hover는 포인터를 따라가므로 지나는 행도 같고, 끌려 나간 원본 행은 채움이 흐려 쉼의 색을 둔다. 표의 고정 열 경계선은 채움에 덮인 구간만 짝 색이다. dropdown·날짜 칸·색 칸의 테두리도 채움 위에서는 열렸든 닫혔든 짝 색이다. 열림은 dropdown과 색 칸에서는 뒤집힌 화살표가 말하고, 테두리가 하나뿐인 표시인 날짜 칸은 두 테두리의 색이 같아지는 고대비에서 열린 쪽을 한 단계 두껍게 그린다. 그 밖의 테마에서 놓을 자리는 강조색의 옅은 알파라 쉼의 색 그대로다. 고대비에서는 알파도 섞지 않으므로 스크롤 손잡이, 시트의 손잡이 막대, 고르지 않은 탭의 이름은 온전한 색이다. 이어지는 모양에서 끌려 나간 탭은 흐리지 않고 글과 글리프를 `disabled_foreground`로 그린다. 비활성 강조색 견본은 내용인 색만 옅게 하고 테·고리·체크는 `disabled_foreground`로 그린다. 끌려 나간 행과 밑줄 모양 탭의 채움, 포인터를 따라다니는 끌기 그림, modal과 시트의 뒤 가림막은 '옮기는 중'과 '뒤가 막힘'을 옅음으로 말하므로 고대비에서도 알파를 둔다. 표면 그림자(`draw_surface_shadow`)는 긋지 않는다. `content_shadow`가 창 글자색이라 번짐이 후광이 되기 때문이다. 그림자로만 뜨던 판(테두리 없는 `panel_element`, 시트)은 `control_border` 둘레선으로 가르고, 흘림 가장자리 그림자 자리에는 내용이 남은 쪽에 `divider` 선을 긋는다. 비활성 달력도 알파로 흐리지 않고 `disabled_foreground`를 쓴다.

슬라이더·진행 막대·선택 묶음의 트랙은 옅은 채움(`input_background`)만으로는 바탕과 갈리지 않아 기본은 모든 테마에서 `control_border`의 가는 테를 두른다. 내장 색의 그 테는 창·표면·올라온 바탕과 3:1 이상이다 (WCAG 1.4.11). 값은 채운 색으로, 빈 자리는 테만 선 옅은 채움으로 갈린다. 비활성 슬라이더와 선택 묶음의 테는 비활성 글자색이다. 테 없이 옅은 채움만 둔 모양은 [컴포넌트 칸](#컴포넌트-칸--공용-스타일)의 `outline`으로 고른다. 그때 빈 트랙은 위의 대비를 갖지 않으므로, 빈 자리의 길이를 읽어야 하는 화면에서는 기본을 쓴다. 고대비는 어느 값에서도 테를 두른다.

```cpp
auto style { std::make_shared<luil::ui_style>(luil::default_ui_style()) };
style->dark.window_background = luil::make_ui_color(26, 27, 38);
style->dark.surface_background = luil::make_ui_color(36, 40, 59);
style->metrics.control_corner_radius = 6.0f;
// 매 frame 같은 포인터를 넘기면 된다
auto tree { luil::make_arranged_tree(std::move(root), slot, scale, {}, style) };
frame->tree = std::make_shared<const luil::ui_tree>(std::move(tree));
```

표시 계층은 `frame_palette()`로 스타일·테마·accent에서 팔레트 하나를 만들고, 그리기와 창 테두리(DWM)와 웹뷰의 바닥색이 그 하나를 본다. 스타일은 표면마다 그 표면의 tree, `ui_frame::style`, 내장의 차례로 읽는다. popup의 OS 테두리와 웹뷰의 바닥색은 그 표면의 것이고, 주 창의 테두리는 주 tree의 것이다. 창 요소의 명암은 테마 이름이 아니라 `is_dark_background(window_background)`가 정한다 — 앱이 "dark"에 밝은 바탕을 두어도 OS 그림이 바탕을 따라간다. high contrast는 스타일을 무시한다. 접근성 설정은 앱의 스타일보다 세다.

### 색과 모양을 따로 고르기

`ui_style` 하나에 색과 모양이 함께 있다. 둘을 따로 고르는 앱은 나눈 값을 쓴다. `ui_color_scheme`은 두 테마의 중립 색과 tone, 고를 수 있는 강조색 목록이고, `ui_shape_style`은 치수(컨트롤 크기 포함)와 컴포넌트 칸이다. `color_scheme_of()`와 `shape_style_of()`가 스타일에서 한쪽을 떼어 내고 `compose_style()`이 둘을 합친다. **고른** 키 컬러는 사용자 설정이라 어느 쪽에도 없다.

```cpp
// 색은 brand의 것, 글자와 컨트롤 크기는 compact의 것이다
auto style { std::make_shared<const luil::ui_style>(
    luil::compose_style(luil::color_scheme_of(brand), luil::shape_style_of(compact))) };
```

나눠서 다시 합친 값은 처음 스타일과 같다. 고대비는 색 테마만 무시하고 모양 세트는 그대로 쓴다. 두 형의 구성과 합성 규칙은 [색 테마, 모양 세트, 강조색](../theme-preset-design.md#형)에 있다.

### 프리셋

라이브러리는 이름 붙은 색 테마와 모양 세트를 싣고 앱이 자기 것을 더 등록할 수 있다. 고르개는 id를 코드에 적지 않고 `color_schemes()`·`shape_styles()`가 주는 목록(`id`, `label`, `description`)으로 짓는다. 맨 앞은 언제나 `default`(`default_ui_style()`)다.

```cpp
for (const luil::style_preset_info& scheme : luil::color_schemes())
    choices.items.push_back({ scheme.id, scheme.label });

// 고를 때 한 번 합쳐 두고 배치마다 같은 포인터를 넘긴다
if (auto style { luil::style_preset(color_id, shape_id) }; style != nullptr)
    current_style = std::move(style);
```

- 모르는 id는 빈 포인터다. 저장해 둔 id가 사라졌는지를 앱이 알 수 있다.
- `register_color_scheme()`·`register_shape_style()`로 등록한 것도 같은 목록에 선다. 내장 id와 `default`는 거절한다.
- 라이브러리를 `LUIL_STYLE_PRESETS`가 빈 값인 구성으로 지으면 목록에 `default`만 선다. 위의 코드는 그대로 돈다.

프리셋 파일의 형식과 색 규칙은 [색 테마, 모양 세트, 강조색](../theme-preset-design.md#프리셋)에 있고, 고르는 화면의 본보기는 데모의 [모양과 색](../../examples/demo/theme_page.cpp) 페이지다.

### 강조색 더하기와 빼기

고를 수 있는 강조색의 목록은 `ui_style::accents`(색 테마의 `accents`)다. 비어 있으면 라이브러리 카탈로그를 따른다. 스타일은 `shared_ptr<const ui_style>`로 thread를 건너므로 제자리에서 고치지 않고, 사본에 `add_accent()`·`remove_accent()`를 불러 새 포인터로 싣는다. 색 하나(`accent_key`)만 주면 그 테마의 밝기 사다리로 네 역할을 짓고, 글이 읽히지 않는 색은 밝기를 옮긴다.

목록은 색 테마마다 따로이므로 앱의 색은 테마를 바꿀 때 `with_accents()`로 다시 싣는다.

```cpp
const std::vector<luil::accent_key> own { { u8"brand", u8"브랜드", luil::make_ui_color(200, 69, 44) } };
current_style = luil::with_accents(*chosen_preset, own);   // 더한다
appearance.accent_id = u8"brand";

current_style = chosen_preset;                             // 뺀다
```

화면에 적용되는 색은 `accent_for(style, id)`다. 고른 색이 목록에서 빠지면 그 테마의 기본 강조색으로 보이고, 저장된 id는 지우지 않으므로 다시 더하면 돌아온다. `accent_picker_config::style`과 `theme_picker_config::style`에 화면에 싣는 것과 같은 포인터를 주면 고르개에도 그 목록이 선다. 목록의 계약은 [강조색](../theme-preset-design.md#강조색)에 있다.

### 컨트롤 크기

단추·체크·선택 묶음·메뉴 줄·강조색 견본 같은 컨트롤의 크기는 `ui_metrics::controls`(`ui_control_sizes`, JSON `metrics.controls`)에 있다. 내장 기본은 어느 플랫폼에서나 같은 데스크톱 크기라, 라이브러리를 올리는 것만으로 기존 화면의 배치가 달라지지 않는다. iOS와 Android는 누름 자리만 플랫폼의 값(44, 48)으로 넓힌다.

- 앱이 stack의 길이를 정하는 산수에는 `check_element::height_for(config, metrics)` 같은 높이 함수를 쓰고, 배치에 싣는 스타일의 치수를 준다.
- 손가락에 맞는 높이는 앱이 고른다. 모양 세트 `touch`를 고르거나 `metrics.controls`에 `touch_control_sizes()`를 넣는다. 프리셋이 숫자로 적은 칸은 어느 플랫폼에서나 그 숫자다.
- `check_row_height` 같은 `inline constexpr`는 기본 크기다. 그것으로 잡은 자리가 스타일의 크기보다 작으면 컨트롤이 자리에 맞춰 줄어든다.
- 작은 요소의 누름 자리는 `min_hit_size`가 그림과 따로 넓힌다.

표와 플랫폼별 손가락 크기는 [컨트롤 크기](../theme-preset-design.md#컨트롤-크기)에 있다.

### 컴포넌트 칸 — 공용 스타일

앱이 화면 전체에서 통일하고 싶은 **모양의 선택**은 컴포넌트마다 `ui_style`의 한 칸에 둔다. 첫 칸은 탭 막대의 `ui_style::tab_bar`(모양·닫기 단추 보이기·상태 표시 자리·바탕 역할)다. popup 창의 모서리(`ui_style::popup`)도 같은 모양의 칸이지만 tree가 아니라 host가 만드는 창이라 `ui_popup::corner`가 비면 host가 그 popup tree의 스타일, `ui_frame::style`의 차례로 읽는다. popup 도우미는 config의 `style`에서 읽어 `ui_popup::corner`를 채운다 ([popup 오버레이](../popup-overlay-design.md#모서리그림자테두리)). 한 줄 글의 줄바꿈 처리(`ui_style::text`, JSON `text.lineBreak`: `space`·`symbol`·`paragraphs`, 기본 `space`)도 host가 그리는 표면의 스타일(그 tree의 것, `ui_frame::style`의 차례)에서 읽어 한 줄 도우미(`draw_text`·`measure_text`)에 건다 — 도우미에 문맥 인자가 없어서다 ([한 줄 도우미의 줄바꿈](../text-layout-design.md#한-줄-도우미의-줄바꿈)). 슬라이더·진행 막대·선택 묶음의 빈 트랙에 테를 두를지도 컴포넌트마다 한 칸이다(`ui_style::slider`·`progress`·`choice_group`의 `outline`: `control_border`·`none`, 기본 `control_border`). 선택 묶음에서 고른 칸의 가장자리도 같은 칸의 `selected_edge`로 고른다. 기본은 옅은 구분선(`divider`)이고, 고른 칸이 더 또렷해야 하는 화면은 `control_border`나 `accent`를 고른다. 판의 채움까지 바꾸려면 색 테마의 `thumb_background`를 바꾼다. 칸의 값은 enum과 `palette_role`뿐이라 비교되고 JSON(`tabBar`·`slider`·`progress`·`choiceGroup` 등)에 적힌다. 컴포넌트는 그 칸을 **배치 문맥**(`arrange_context::style`, `make_arranged_tree`의 `style`)에서 읽고, 컴포넌트 config의 `std::optional` 칸이 그 요소 하나만 덮는다. 앱이 한 번 적으면 config에 모양을 적지 않은 모든 막대가 따른다. 자세한 규칙과 다음 컴포넌트를 늘리는 모양은 [탭 막대 스타일과 공용 스타일](../tab-bar-style-design.md)에 있다.

여러 줄 글의 줄 나눔 정책도 `ui_style::text`의 한 칸이다(`text.wrap_policy`: `hangul_words`·`unicode`, 기본 `hangul_words`. 스타일 JSON에는 이 키가 없어 값은 코드에서 정한다). label·markdown·여러 줄 칸·`text_block_style`의 `line_break`가 비면 이 값이고, config에 적은 값이 앞선다. 배치·측정은 배치 문맥의 `style`(`measure_context::style`로 이어진다)에서, 배치한 줄 없이 그리는 글은 `draw_context::wrap_policy`에서 읽는다. 스타일을 실행 중에 바꾸는 앱은 `make_arranged_tree`에 `shared_ptr`로 넘기면 배치와 그리기에 함께 닿는다 ([줄 나눔 정책 스타일 키](../wrap-policy-key-design.md)).

`ui_metrics`는 배치에서 `measure_context::style_metrics()`, 그리기에서 `draw_context::metrics`로 element에 닿는다. element 하나만 다르게 하는 값(`label_config::font_size`·`button_config::corner_radius`·`panel_config::corner_radius`)은 그 config에 적고 `ui_metrics`에 따로 칸을 두지 않는다. 텍스트 입력의 글꼴 크기도 담지 않는다 — 포인터를 caret으로 옮기는 계산이 그리기 밖에서 같은 글꼴을 재기 때문이다. 입력 칸의 글자는 config로 준다(`text_input_config::font_size`·`text_area_config::font_size`, 0이면 11). 본문 크기를 키운 앱은 입력 칸에도 같은 값을 준다.

## 색은 역할로 말한다

element 설정은 구체 색을 담지 않는다. [`button_visual_role`](../../include/luil/ui/button_element.h), [`text_button_visual`](../../include/luil/ui/dialog_elements.h), [`badge_tone`](../../include/luil/ui/badge_element.h), [`ui_severity`](../../include/luil/ui/severity.h), [`label_color_role`](../../include/luil/ui/label_element.h)는 모두 "이 자리가 무엇을 뜻하는가"만 담고, 그 뜻을 색으로 바꾸는 일은 그리기 시점에 팔레트가 한다. 그래서 테마를 바꾸면 element를 하나도 손대지 않고 화면 전체가 따라온다.

element가 `ui_color`를 앱에서 받는 자리는 라이브러리 어디에도 없다. 색을 그대로 받으면 그 색은 dark에서 고른 값 그대로 light에 남고, 고대비에서는 사용자가 OS에서 고른 색을 그 element 하나만 무시한다. 접근성 설정을 element가 뒤엎는 자리가 되는 것이라 열지 않는다.

예외는 **내용의 색**이다. 사용자가 고른 잉크 획의 색(`ink_style::color`)은 그림의 픽셀처럼 문서 내용이라 테마를 따르지 않는다. 캔버스 자신(테·바탕)은 색을 받지 않고, 색이 빈 획은 그리는 시점 팔레트의 `primary_foreground`라 테마와 고대비를 따른다 ([잉크 캔버스](../ink-design.md)의 결정 6).

색 고르기가 고르는 색(`color_picker_config::value`)과 미리 정한 견본 칸의 색(`color_picker_preset::color`)도 내용의 색이다. 판·막대·견본·견본 칸은 앱이 준 색 그대로 모든 테마와 고대비에서 실제 색으로 그린다. 둘레(`control_border`, 고대비에서 창 전경색)와 손잡이·초점 테는 팔레트의 역할색이다 ([색 고르기](../color-picker-design.md)).

이 원칙의 예외는 팔레트 자체다. `ui_style`은 색을 받지만 element 하나의 색이 아니라 **역할 전체의 값**이고, 테마마다 따로 있으며, 고대비는 그것을 무시한다. 그래서 element가 색을 받을 때 생기던 세 문제(테마를 따라오지 못함·역할 사이의 어긋남·접근성 설정을 뒤엎음)가 그대로 열리지 않는다.

## 선택자 — 하나뿐인 escape hatch

역할로 이름 붙일 수 없는 모양이 필요할 때만 **팔레트 선택자**를 받는다. 형태는 언제나 `std::function<ui_color(const ui_color_palette&)>`이고 비어 있으면 "역할이 정한 색 그대로"다. 색이 아니라 **고르는 방법**을 받으므로 고르는 시점은 여전히 그리기이고, 테마 전환과 고대비가 그대로 성립한다.

| 자리 | 무엇을 고르는가 |
| --- | --- |
| [`panel_config::background`](../../include/luil/ui/panel_element.h) | panel의 바탕 (기본은 `surface_background`) |
| [`button_config`](../../include/luil/ui/button_element.h)의 다섯 슬롯 | 아이콘 버튼의 쉼·hover·눌림 바탕과 글리프 색 |
| [`text_button_config::fill`·`label_color`](../../include/luil/ui/dialog_elements.h) | 글자 버튼의 채움과 라벨 색 |
| [`modal_host_config::scrim_background`](../../include/luil/ui/modal_host_element.h) | modal scrim의 색 (주면 `scrim_opacity`는 쓰이지 않는다) |

선택자를 준 자리는 상태에 따라 색을 흔들지 않는다. 색 하나를 받았으므로 hover·눌림에도 그 색이 그대로 남는다. `panel_config::hover_fill`을 켠 판은 고른 바탕을 둔 채 그 위에 hover·눌림 채움을 얹는다. 상태마다 다른 색을 고를 수 있는 것은 상태별 슬롯이 팔레트에 이미 있는 아이콘 버튼뿐이다.

## 선택자 대신 역할을 세워야 할 때

같은 선택자가 여러 화면·여러 앱에서 되풀이되면 그것은 팔레트에 역할이 하나 빠져 있다는 신호다. 특히 다음은 선택자가 아니라 역할의 일이다.

- 뜻이 있는 색: 되돌릴 수 없는 동작은 `button_visual_role::danger`·`text_button_visual::danger`가 `error_accent`로 말한다. 앱마다 붉은색을 고르면 한 화면의 두 붉은색이 갈린다.
- 고대비에서 접히는 방식을 정해야 하는 색: `high_contrast_palette_for()`가 역할마다 어떤 시스템 색으로 접을지 정한다. 선택자로 고른 색에는 그 자리가 없다.
- 비활성 표시: element마다 알파를 발명하지 않고 `disabled_foreground` 하나를 쓴다.

역할이 늘면 `ui_color_palette`와 합성 둘(`compose_palette`·`high_contrast_palette_for`)이 함께 늘어난다. 중립 역할이면 `neutral_color_palette`와 `assets/style.json`, [스타일 생성기](../../cmake/generate_style.cmake)의 키 표에도 한 행을 더한다.

## 글꼴 fallback

공개 `font_resolver::family(name)`는 글꼴 가족 이름을 미리 보기용 `SkTypeface*`로 바꾸는 인터페이스다. 빈 이름은 기본 글꼴이며 찾지 못한 이름은 null을 반환한다. draw 호출 동안 포인터가 유효하도록 구현이 수명을 유지해야 한다.

내부 [글꼴 registry](../../src/host/font_registry.h)는 설정된 UI·코드 글꼴과 글리프 fallback을 관리한다. 그리기와 입력 측정이 같은 글꼴을 사용하도록 registry를 공유한다. registry 자체는 플랫폼을 모르고, 시스템 글꼴 관리자·기본 UI 가족·사용자 언어만 플랫폼이 `font_source`로 공급한다(Win32는 DirectWrite와 Segoe UI). `fallback_typeface(codepoint)`는 사용자 UI 언어를 사용해 시스템 글꼴 관리자에 대체 글꼴을 요청하고 `sk_sp<SkTypeface>`를 반환한다. code point별 cache는 4096개 상한에 닿으면 비운다. `WM_FONTCHANGE`에서는 글꼴 cache와 관리자를 무효화하고 다음 조회에서 다시 만든다. 이미 반환한 `sk_sp`의 typeface는 계속 살아 있다.

## 시스템 글자 크기

Android host는 시작·구성 변경·설정 앱에서 복귀할 때 `TypedValue.applyDimension(COMPLEX_UNIT_SP)`를 C++ JNI로 호출해 글자 크기 변환 표를 읽는다. Android 14 이후의 비선형 확대를 보존한다. 내장 element의 UI 글자는 이 표로 그리며 아이콘과 여백은 기존 dp 배율을 유지한다. Windows는 기본 변환이 기존의 `font_size * scale`이다.

커스텀 element는 `scaled_font_size(logical_size, display_scale)`로 글자 크기를 구한다. 글과 고정 여백으로 행을 만들면 `text_line_height(logical_size, padding)`를 쓰고, label은 `label_element::height_for`를 쓴다. 앱이 직접 정한 고정 행 높이는 자동으로 늘어나지 않는다. 글이 든 element를 맞춤 항목(`stack_element::add_fit`, `grid_track::fit`)으로 담으면 같은 글자 크기로 잰 크기를 받는다 ([stack-expressiveness-design.md](../stack-expressiveness-design.md#내용-크기)). 글 크기를 키우는 행은 이 함수로 높이와 스크롤 콘텐츠 높이도 함께 정해야 한다. mobile demo의 기본 입력 칸·탐색 목록·페이지 글은 이 방식이다.

글자 설정만 바뀌어도 `app_delegate::make_metrics_message`를 다시 부른다. `window_metrics::text_scale`은 12sp의 대표 배율이며, 비선형 변환의 실제 크기는 위 함수로 조회한다. 텍스트 칸은 배치할 때 크기를 저장해 그리기·hit test·IME 범위 측정이 같은 크기를 쓰게 한다.

## 움직임 줄이기

시스템의 움직임 줄이기 설정은 UI thread의 element(`draw_context::reduce_motion`·`update_context::reduce_motion`)와 logic thread의 앱(`window_metrics::reduce_motion`)에 같은 값으로 닿는다. 값의 주인은 시스템이라 앱이 고르지 않는다. 앱이 든 전환은 새로 시작할 때 `motion_duration(transition_duration, metrics.reduce_motion)`을 거치고, 참이면 길이 0이라 어느 시각에 물어도 끝값이다. 도는 중에 참으로 바뀌면 앱이 끝값으로 붙인다. 값은 바뀔 때만 다시 알린다. `make_metrics_message`를 넓힌 앱만 받는다. 세 값짜리 `make_window_metrics_message`만 넓힌 앱은 받지 못한다.

Windows는 `SPI_GETCLIENTAREAANIMATION`을 읽는다. Android host는 `Settings.Global`의 `animator_duration_scale`이 0인지를 JNI로 읽고, 시작·`APP_CMD_RESUME`·`APP_CMD_GAINED_FOCUS`에서 다시 읽는다. 구성 변경으로는 오지 않고 변경 관찰은 Java 클래스가 필요해 쓰지 않는다. 읽지 못하면 거짓이다. 설계는 [reduce-motion-design.md](../reduce-motion-design.md)다.

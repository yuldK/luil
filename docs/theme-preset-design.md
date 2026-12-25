# 색 테마, 모양 세트, 강조색

앱의 겉모습은 서로 따로 고르는 셋으로 이루어진다. **색 테마**(중립 색과 tone), **모양 세트**(글자·모서리·컨트롤 크기·컴포넌트 모양), **강조색**이다. 색은 A, 밀도는 B, 강조색은 C처럼 섞을 수 있고, 셋을 합친 값이 [`ui_style`](../include/luil/theme/ui_style.h)과 `appearance_settings::accent_id`다.

이 문서는 세 값의 형, 이름 붙은 프리셋의 등록부, 테마마다 다른 강조색 목록, 색 규칙, 컨트롤 크기, 그리고 스타일이 배치와 그리기에 닿는 길을 정한다. 팔레트의 기본 원칙은 [테마와 글꼴](concepts/theming.md)에 있다.

```text
색 테마  (dark · light · tones · accents) ─┐
                                           ├─ compose_style ─> ui_style ─> tree ─┬─> 배치
모양 세트 (metrics · 컴포넌트 칸) ─────────┘                                     ├─> 그리기
                                                                                 └─> popup
강조색   (accent_id) ── 그 색 테마의 목록에서 찾는다 ────────────────> 팔레트
```

## 기본값의 약속

- 내장 기본 색 테마와 모양 세트는 `assets/style.json`, 기본 강조색은 `LUIL_DEFAULT_ACCENT_ID`다. 프리셋은 앱이 고를 때만 화면에 닿는다.
- 스타일 JSON에서 `dark`·`light`·`tones`·`metrics`의 기본 키 밖에 있는 것은 선택이다. 빠진 키와 채우지 않은 필드가 무엇으로 물러서는지는 [팔레트 역할과 tone](#팔레트-역할과-tone)과 [컨트롤 크기](#컨트롤-크기)의 표가 정한다.
- 컨트롤 크기의 기본값은 어느 플랫폼에서나 같은 데스크톱 크기다([기본 크기와 손가락 크기](#기본-크기와-손가락-크기)). 같은 뜻의 공개 상수와도 같아, 글자 배율 1과 기본 스타일에서는 상수로 잡은 자리와 스타일로 잡은 자리가 한 픽셀도 다르지 않다. iOS와 Android는 그림을 그대로 두고 [누름 자리](#최소-누름-자리)만 넓힌다.
- 고대비는 색 테마와 강조색을 모두 무시하고 시스템 색으로 합성한다. 모양 세트는 고대비에서도 그대로 쓴다.

## 형

`ui_style`은 평평한 aggregate다. 색 테마와 모양 세트는 그것을 나눈 별도의 값이고, 함수 셋이 오간다.

```cpp
struct ui_color_scheme
{
    neutral_color_palette dark {};
    neutral_color_palette light {};
    accent_tones tones {};
    accent_list accents {};
};

struct ui_shape_style
{
    ui_metrics metrics {};
    tab_bar_style tab_bar {};
    popup_style popup {};
    text_style text {};
    slider_style slider {};
    progress_style progress {};
    choice_group_style choice_group {};
};

[[nodiscard]] ui_style compose_style(const ui_color_scheme& colors, const ui_shape_style& shape);
[[nodiscard]] ui_color_scheme color_scheme_of(const ui_style& style);
[[nodiscard]] ui_shape_style shape_style_of(const ui_style& style);
```

- `ui_style`의 칸은 두 형의 칸을 펼친 것이고 마지막 칸이 `accents`다. 앱은 `style->dark`, `style->metrics`처럼 멤버를 바로 읽고 쓰고 지정 초기화를 쓴다.
- `compose_style(color_scheme_of(s), shape_style_of(s)) == s`가 언제나 참이다. `ui_style`에 칸을 더하면 둘 중 한쪽에도 더해야 하고, 모든 칸을 기본값이 아닌 값으로 채운 왕복 시험이 빠뜨린 칸을 잡는다.
- `metrics` 밖의 모양 칸은 컴포넌트의 모양이다: 탭 막대(`tab_bar`), popup 창의 모서리(`popup`), 글의 줄바꿈(`text`), 슬라이더·진행 막대·선택 묶음의 트랙 테와 선택 묶음에서 고른 칸의 가장자리(`slider`·`progress`·`choice_group`). 프리셋 파일이 적지 않은 칸은 struct의 기본값이다. 값의 뜻은 [공용 스타일](tab-bar-style-design.md#공용-스타일--컴포넌트-칸)에 있다.
- `accents`가 공유 저장을 들므로 `ui_style`은 literal 형이 아니다. 생성된 기본 스타일은 `constexpr` 대신 상수 초기화되는 `const` 객체다.
- 이름에 `color_theme`를 쓰지 않는다. 그 이름은 어두움·밝음·고대비를 가르는 enum이다.

버린 대안:

- `ui_style`이 두 형을 상속한다. aggregate의 지정 초기화가 깨진다.
- `ui_style`을 두 칸(`colors`, `shape`)으로 겹친다. 앱이 값 하나를 읽을 때마다 어느 쪽 칸인지 알아야 하고, `style->dark`를 쓰는 코드가 깨진다.

## 프리셋

### 자료

`assets/styles/<id>.json` 파일 하나가 프리셋 하나다. 파일을 더하고 다시 빌드하면 목록에 선다. C++ 코드나 CMake 목록을 고치지 않는다.

- `id`는 파일 이름이고 소문자·숫자·붙임표만 쓴다. `default`는 예약이다.
- 형식은 `LUIL_STYLE`이 받는 스타일 JSON과 같다. 그래서 프리셋 파일을 그대로 `LUIL_STYLE`에 줄 수 있다. 프리셋만의 선택 키는 `label`(언어별 이름), `description`(언어별 설명), `accents`([강조색](#강조색))다.
- `label`과 `description`은 글 하나거나 `{ "ko": "…", "en": "…" }` 꼴의 언어 맵이다. 맵에는 `ko`가 있어야 한다. `label`이 없으면 id가 이름이고, `description`이 없으면 설명이 비어 있다.
- `dark`·`light`·`tones`가 있으면 색 테마로, `metrics`가 있으면 모양 세트로 등록한다. 둘 다 있으면 같은 id로 양쪽에 선다. 색 키 셋은 함께 있거나 함께 없어야 한다. 양쪽이 다 없는 파일과 낯선 키는 생성이 막는다. `LUIL_STYLE`로 쓰는 파일에는 `dark`·`light`·`tones`·`metrics`가 모두 필요하다.

`default`는 파일이 아니라 `default_ui_style()`(`assets/style.json`이나 `LUIL_STYLE`)을 가리킨다. 같은 값을 두 파일에 적지 않기 위해서다. 이름은 그 파일의 `label`이고, 없으면 "기본"이다. `LUIL_STYLE`로 준 파일의 `accents`도 그대로 기본 스타일의 목록이 된다. 목록의 맨 앞은 언제나 `default`이고 나머지는 id 차례, 그 뒤에 앱이 등록한 것이 등록 차례로 선다.

모양 세트 `touch`는 기본 모양에 [손가락으로 쓰는 크기](#기본-크기와-손가락-크기)만 얹은 것이다. 파일은 크기를 숫자로 적지 않고 `metrics.controls`에 `"base": "touch"`를 적는다. `base`가 없으면 바탕은 어느 플랫폼에서나 데스크톱 크기인 내장 기본이고, 어느 쪽이든 함께 적은 칸이 그 위에 덮인다.

프리셋이 숫자로 적은 컨트롤 크기는 데스크톱, iOS, Android에서 모두 그 숫자다. 적은 숫자가 그 프리셋의 모양이고, 작은 컨트롤도 [최소 누름 자리](#최소-누름-자리)가 플랫폼의 값을 지킨다. `LUIL_STYLE`로 준 파일도 같다.

### 조회와 등록

```cpp
struct style_preset_info
{
    std::u8string id {};
    std::u8string label {};
    std::u8string description {};
    bool built_in { false };
};

[[nodiscard]] std::vector<style_preset_info> color_schemes();
[[nodiscard]] std::vector<style_preset_info> shape_styles();
[[nodiscard]] std::shared_ptr<const ui_color_scheme> find_color_scheme(std::u8string_view id);
[[nodiscard]] std::shared_ptr<const ui_shape_style> find_shape_style(std::u8string_view id);

// 한 id의 색과 모양, 또는 따로 고른 색과 모양을 합친 스타일이다. 모르는 id가 있으면 빈 포인터다.
[[nodiscard]] std::shared_ptr<const ui_style> style_preset(std::u8string_view id);
[[nodiscard]] std::shared_ptr<const ui_style> style_preset(std::u8string_view color_id, std::u8string_view shape_id);

bool register_color_scheme(style_preset_info info, ui_color_scheme scheme);
bool register_shape_style(style_preset_info info, ui_shape_style shape);
bool unregister_color_scheme(std::u8string_view id);
bool unregister_shape_style(std::u8string_view id);
```

- **모르는 id는 빈 포인터다.** 기본으로 조용히 물러서면 저장된 설정이 낡은 것을 앱이 알 수 없다. 빈 포인터를 tree와 `ui_frame::style`에 그대로 실으면 내장 기본으로 그려지므로 화면은 비지 않는다.
- `style_preset(id)`는 한쪽만 있는 프리셋에서 다른 쪽을 `default`로 채운다. 부를 때마다 새로 합치므로, 앱은 고를 때 한 번 불러 그 포인터를 배치마다 넘긴다.
- 등록은 같은 id의 앱 항목을 바꾼다. 내장 id, `default`, 규칙에 맞지 않는 id는 거절하고 `false`를 돌려준다. 모양 세트에만 있는 내장 id도 색 테마로 등록할 수 없다. 한 id가 서로 다른 둘을 가리키면 `style_preset(id)`의 뜻이 흐려진다. 앱이 내장 프리셋을 고쳐 쓰려면 조회한 값을 복사해 자기 id로 등록한다.
- 등록부는 어느 thread에서나 부를 수 있다. 조회가 돌려준 값은 불변이고 공유 소유라, 뺀 뒤에도 그것을 쥔 frame은 그대로 그린다. 등록부는 frame을 바꾸지 않는다. 화면은 앱이 새 스타일을 실은 tree를 게시할 때 바뀐다. tree에 스타일을 싣지 않는 앱이면 새 `ui_frame::style`이다 ([스타일이 닿는 길](#스타일이-닿는-길)).
- 내장 프리셋의 이름은 라이브러리 언어(`set_text_languages`)로 고르고, 앱 항목의 이름은 앱이 준 글 그대로다. 프리셋이 더한 강조색의 이름도 `accent_label`이 같은 언어로 고른다.
- 이름과 id 목록은 공개 계약이다. 내장 id를 지우거나 다른 모양에 다시 쓰지 않는다.

전용 고르개 요소는 두지 않는다. 목록이 이름과 id를 주므로 dropdown이나 선택 묶음이면 된다.

버린 대안:

- 프리셋마다 C++ 함수나 enum을 둔다. 하나를 더할 때마다 공개 헤더가 바뀌고 앱의 프리셋이 같은 목록에 설 수 없다.
- 실행 중에 JSON 파일을 읽는다. 라이브러리가 파일 형식 오류와 자산 배포를 떠안는다. 앱은 자기 형식에서 읽은 값을 등록하면 된다.

### 빌드와 설치

`LUIL_STYLE_PRESETS`가 프리셋 폴더다. 기본은 `assets/styles`이고, 앱이 자기 폴더로 바꾸거나 빈 값으로 두어 프리셋 없이 빌드할 수 있다. 빈 값이면 목록에 `default`만 선다. 폴더의 파일은 구성 때 모으고 추가·삭제를 감지해 다시 구성한다.

라이브러리 시험은 폴더를 비우거나 바꾼 구성에서도 선다. 저장소 프리셋의 약속(설명과 두 언어의 이름, `touch`)은 폴더가 `assets/styles`인 구성에서만 본다. 색 규칙 시험은 어느 구성에서나 그 구성의 내장 색 테마를 모두 보므로, 규칙을 어기는 프리셋을 넣으면 실패한다.

켜고 끄는 별도의 항목은 두지 않는다. 프리셋은 상수 표라 코드 경로가 갈리지 않고, API는 표가 비어도 그대로 있다. 소비자가 `#if`로 나눌 일이 없다.

생성된 표는 라이브러리 안에만 있고 설치하지 않는다. `find_package`로 쓰는 소비자는 설치본을 지을 때 넣은 프리셋을 같은 API로 보고, 자기 프리셋은 실행 중에 등록한다.

## 강조색

### 목록은 색 테마의 것이다

라이브러리 카탈로그는 빌드 때 박히는 한 벌이다. `cmake/generate_accents.cmake`가 `assets/accents.json`(또는 `LUIL_ACCENT_CATALOG`가 가리킨 파일)에서 상수 표를 만들고, `accent_catalog()`가 그 표를 JSON 차례로 돌려준다. 기본 id는 `LUIL_DEFAULT_ACCENT_ID`가 정하고 카탈로그 안에 있어야 한다. OS가 알려 준 시스템 강조색(`system`)은 실행 중에 생기고 사라지므로 표 밖에 따로 선다. 카탈로그는 테마를 모르고 실행 중에 바뀌지 않는다.

테마마다의 목록은 색 테마의 `accents`가 든다.

- `accent_list`는 불변 값이다. 복사는 싸고 비교는 내용으로 한다.
- 빈 목록(기본 생성)은 **카탈로그를 따른다**는 뜻이다. 색도 순서도 카탈로그 그대로다. 항목을 모두 뺀 목록은 빈 목록과 다르며 고를 색이 없다는 뜻이다.
- 목록은 기본 강조색의 id와 밝기 사다리(`accent_ramp`)를 함께 든다.
- 코드에서는 `make_accent_list(accent_list_config)`가 목록을 짓는다. 칸은 아래 JSON 키와 하나씩 짝을 이루고, 색은 보정하지 않는다. 목록은 바탕을 모르기 때문이다.

프리셋 JSON의 `accents`는 다음 선택 키를 가진다.

| 키 | 뜻 | 빠지면 |
| --- | --- | --- |
| `default` | `accent_id`가 비었을 때의 강조색 | 라이브러리 기본 강조색 |
| `inherit` | 카탈로그 항목을 이어받는가 | `true` |
| `ramp` | 어두움·밝음마다 네 역할의 밝기와 채도 상한 | 카탈로그 값 그대로 |
| `remove` | 이어받은 것에서 뺄 id | 없음 |
| `items` | 더하거나 같은 id를 바꿀 항목. `assets/accents.json`의 항목과 같은 꼴이거나, `dark`·`light` 대신 `key` 색 하나 | 없음 |

`ramp`가 있으면 이어받은 항목의 색상(hue)만 남기고 그 테마의 밝기와 채도로 다시 짓는다. 어두운 쪽은 `dark.accent`를, 밝은 쪽은 `light.accent`를 키로 삼고, 사다리의 채도 상한보다 흐린 색은 흐린 대로 남는다. 테마마다 모든 강조색을 손으로 적지 않아도 바탕에 맞는 한 벌이 선다. `items`는 적은 순서로 끝에 서고, 이미 있는 id는 제자리에서 바뀐다. 손으로 맞춘 색(`dark`·`light`)은 사다리를 거치지 않는다.

생성기는 자료만 옮긴다. 색 공간 계산은 C++에서 `make_system_accent`와 같은 함수가 하고, 프리셋을 처음 찾을 때 한 번 지어 보관한다. 시험과 앱이 같은 길로 색을 얻는다.

### 실행 중에 더하고 빼기

```cpp
struct accent_key
{
    std::u8string id {};
    std::u8string label {};
    ui_color key { 0 };
};

struct accent_spec
{
    std::u8string id {};
    std::u8string label {};
    accent_color_set dark {};
    accent_color_set light {};
    ui_color swatch { 0 };          // 비우면 dark.soft
};

bool add_accent(ui_style& style, const accent_key& accent);
bool add_accent(ui_style& style, const accent_spec& accent);
bool remove_accent(ui_style& style, std::u8string_view id);
[[nodiscard]] std::span<const accent_definition> accents_of(const ui_style& style) noexcept;
```

`ui_color_scheme`에도 같은 함수가 있다. 스타일은 `shared_ptr<const ui_style>`로 thread를 건너므로 제자리에서 고치지 않는다. 앱은 사본을 고쳐 새 포인터를 싣는다.

```cpp
auto style { std::make_shared<luil::ui_style>(*current_style) };
luil::add_accent(*style, luil::accent_key { u8"brand", u8"브랜드", luil::make_ui_color(200, 69, 44) });
current_style = style;               // 다음 frame의 tree와 ui_frame::style이 이것을 든다
appearance.accent_id = u8"brand";
```

- 카탈로그를 따르던 목록에 처음 더하거나 빼면 그때의 카탈로그가 목록에 펼쳐진다.
- `accent_key`는 색 하나로 네 역할을 짓는다. 테마의 사다리가 있으면 그것을, 없으면 시스템 강조색의 사다리를 쓴다.
- 같은 id는 제자리에서 바꾼다. 빈 id와 예약 id `system`은 거절한다. 카탈로그 항목도 뺄 수 있다.
- 테마마다 목록이 따로다. 모든 테마에서 보일 색은 앱이 테마를 바꿀 때 새 스타일에 다시 더한다. `with_accents(style, keys)`가 그 한 줄이다(아래). 라이브러리에 전역 목록을 두지 않는다. 전역 목록은 게시된 frame의 색을 뒤에서 바꾸고 thread 사이에 잠금을 부른다.
- `accent_definition`의 `id`와 `label`은 정적 수명 view라는 계약을 지킨다. 실행 중에 더한 id와 이름은 프로세스가 끝날 때까지 한 벌씩 보관한다. 같은 글은 다시 쓰므로 색만 계속 바꾸는 앱에서는 늘지 않는다. 형을 소유 문자열로 바꾸면 `accent_for(id).label`을 view로 받는 기존 코드가 조용히 매달린다.
- 카탈로그의 id를 앱이 자기 색과 이름으로 바꾸면 `accent_label`도 앱의 이름을 돌려준다.

앱의 강조색은 앱이 들고, 테마를 바꿀 때 다시 싣는다. 같은 id라도 색은 그 테마의 사다리와 바탕으로 새로 지어지므로 테마마다 다르고, 어느 쪽이든 아래 색 규칙을 넘는다.

```cpp
const std::vector<luil::accent_key> own { { u8"brand", u8"브랜드", luil::make_ui_color(200, 69, 44) } };
current_style = luil::with_accents(luil::compose_style(chosen_colors, chosen_shape), own);
```

사용자가 색을 지우면 `own`에서 빼고 다시 싣는다. 저장된 `accent_id`는 고치지 않아도 테마의 기본색으로 물러선다.

### 고른 id의 해석

`accent_for(const ui_style&, id)`가 팔레트·고르개·테마 카드가 함께 쓰는 유일한 길이다.

1. `system`이면 시스템 강조색이다. 테마에 사다리가 있으면 그 사다리로 짓는다.
2. 테마의 목록에서 id를 찾는다.
3. 없거나 비었으면 테마의 기본 강조색이다. 그것도 없으면 라이브러리 기본 강조색이다. 목록이 그것까지 뺐으면 카탈로그의 것을 테마의 사다리로 짓는다.

해석은 저장된 id를 지우지 않는다. 어떤 테마에 없는 색을 골라 둔 채 테마를 바꾸면 그 테마의 기본색으로 보이고, 돌아오면 고른 색이 다시 선다. `appearance_settings::accent_id`의 기본값은 라이브러리 기본 강조색의 id이므로, 테마의 대표색을 따르려는 앱은 빈 id를 준다.

스타일을 받지 않는 `accent_for(id)`, `accent_catalog()`, `accent_exists(id)`는 카탈로그만 본다. 테마의 목록이 필요한 자리는 스타일을 받는 쪽을 쓴다.

### 견본과 고르개

견본은 **그리는 테마에 실제로 적용될 색**, 곧 `accent.for_theme(theme).accent`를 칠한다. 테마를 바꾸면 견본도 바뀐다. 고대비에서는 강조색이 적용되지 않으므로, 창 바탕의 명암에 맞는 쪽 색을 칠하고 `control_border` 테를 두른다.

고른 것으로 표시하고 Tab이 들어가는 견본은 `accent_for(style, selected)`의 id다. 저장된 id가 이 테마에 없으면 화면에 적용되는 기본색의 견본이 고른 것으로 선다. 화면의 색과 고르개가 서로 다른 말을 하지 않는다.

`accent_definition::swatch`는 앱이 테마 밖에서 쓰는 대표색이다. 라이브러리 화면은 읽지 않는다. JSON의 `swatch`는 선택이며 빠지면 어두운 쪽의 `accentSoft`다.

`accent_picker_config`의 세 칸이 목록과 크기를 정한다.

| 칸 | 뜻 | 비면 |
| --- | --- | --- |
| `style` (`shared_ptr<const ui_style>`) | 목록과 기본 크기를 읽을 스타일 | 목록은 내장 스타일, 크기는 배치 문맥의 치수 |
| `swatch_size` | 견본 한 칸 | `style`, 배치 문맥 차례로 그 `accent_swatch_size` |
| `swatch_gap` | 견본 사이 | `style`, 배치 문맥 차례로 그 `accent_swatch_gap` |

`height_for(config, width)`가 tree 밖에서 견본 수와 크기를 알아야 하므로 목록은 config로 온다. `theme_picker_config`도 `style`을 받아 카드의 미리 보기를 그 스타일의 팔레트로 그린다. 카드는 자리가 스타일과 무관하므로, 비우면 배치 문맥의 스타일을 따른다. 배치 때 문맥의 스타일로 견본을 만드는 길은 버렸다. 배치 전의 초점 진입과 높이 계산이 견본을 볼 수 없다.

## 색 규칙

바탕 셋은 창(`window_background`), 표면(`surface_background`), 올라온 바탕(`raised_background`)이다. 알파가 있는 색은 바탕에 합성한 뒤 잰다.

| 규칙 | 최소 대비 | 바탕 | 어길 때 옮기는 값 |
| --- | --- | --- | --- |
| 링크와 강조 글자 | 4.5 | 셋 모두 | `emphasis_foreground`의 밝기 |
| 옅은 강조 단추(쉼·hover)와 켜진 토글의 글자 | 4.5 | 창·표면 위의 그 채움 | `emphasis_foreground`의 밝기 |
| 고른 글 구간의 글자 | 4.5 | 창·표면 위 입력 칸의 선택 바탕 | `soft`의 밝기 |
| 초점 테 | 3 | 셋 모두 | 역할의 후보에서 고른다 (아래) |
| 채운 강조 위의 글자 | 4.5 | `accent` | 없다. `accent_foreground`가 흰색과 거의 검정에서 골라 늘 지킨다 |
| 자리 표시 글 | 4.5 | 셋 위의 입력 칸 | 테마의 값 |
| 오류·성공 글 | 4.5 | 셋 모두 | 테마의 값 |
| 캡션의 제목과 글리프 | 4.5 | 캡션 바탕 | 테마의 값 |
| 비활성 창의 캡션 제목과 글리프 | 3 | 캡션 바탕 | 테마의 값. 적지 않으면 합성이 규칙에 맞춰 고른다 ([비활성 창의 캡션](#비활성-창의-캡션)) |

채움색(`accent`)과 바탕의 대비는 규칙이 아니다. 채움은 앱이 고른 색 그대로여야 하고, 채움을 알아보게 하는 것은 그 위의 글자와 모양이다.

### 어긴 색은 보정한다

- **앱이 더한 강조색은 보정한다.** `add_accent`와 색 테마 등록이 위 표의 값만 옮긴다. 이미 지킨 색은 바이트까지 그대로다. 색상과 채도는 되도록 지키고 밝기를 규칙을 넘는 가장 가까운 자리로 옮긴다. `soft`를 먼저, `emphasis_foreground`를 나중에 맞춘다. `soft`는 바탕 쪽으로만 옮기므로 뒤의 규칙을 어렵게 하지 않는다. 흰색이나 검정까지 가도 넘지 못하면 가장 나은 값에서 멈춘다. `accent`와 `hover`는 옮기지 않는다.
- **중립 색은 고치지 않는다.** 색 테마의 바탕과 글자는 앱의 정체성이고, 하나를 옮기면 다른 규칙이 흔들린다. `color_scheme_issues(scheme)`가 어긴 규칙(`color_rule`), 바탕(`color_rule_surface`), 두 색, 잰 값, 기준을 목록으로 돌려준다. 두 테마와 `accents_of`의 모든 항목, 그리고 목록 밖으로 물러설 때의 기본색에 대고 잰다. 강조색과 무관한 규칙은 id를 비우고 한 번만 적는다. 채운 강조 위의 글자는 늘 지키므로 목록에 없다. 앱은 자기 시험에서 빈 목록인지 본다. 어긴 테마도 등록된다.
- **내장 프리셋은 보정 없이 통과해야 한다.** 시험은 보정 전의 값을 잰다. 파일에 적힌 값과 화면의 값이 같다.
- 카탈로그를 따르는 목록, 손으로 채운 `ui_style`, `compose_palette`는 보정하지 않는다. 앱이 적은 색이 그대로 화면의 색이다.

버린 대안은 거절과 경고다. 거절하면 사용자가 고른 색을 앱이 쓰지 못해 결국 앱마다 보정을 다시 짠다. 경고만 하면 읽히지 않는 화면이 그대로 나간다.

### 시험이 도는 방식

시험은 파일 목록이 아니라 `color_schemes()`를 돌며, 색 테마마다 어두움·밝음 × `accents_of`의 모든 항목에 표를 적용한다. JSON 하나를 더하면 시험도 저절로 는다. 프리셋이 통과하지 못하면 그 파일의 tone, 사다리, 중립 색을 고친다. 목록의 id가 겹치지 않는지, `default`가 목록 안의 id인지, 왕복 합성이 같은지도 함께 본다.

## 팔레트 역할과 tone

| 역할 (`ui_color_palette`) | 일반 테마 | 고대비 |
| --- | --- | --- |
| `link_foreground` | `accent.emphasis_foreground` | 링크 색 (`emphasis`) |
| `focus_ring` | `accent`, `hover`, `emphasis_foreground` 차례로 세 바탕에서 규칙을 넘는 첫 색. 없으면 마지막 | `highlight_background` |
| `placeholder_foreground` | 중립 색 `placeholderForeground` | `disabled_foreground` |
| `success_accent` | 중립 색 `successAccent` | 링크 색 (`emphasis`) |
| `caption.inactive_foreground` | 중립 색 `caption.inactiveForeground`. 없으면 캡션의 글자색과 바탕을 섞은 색 | `disabled_foreground` |

- 요소는 역할만 읽는다. 링크 단추, 마크다운 링크, 글 칸의 링크 구간, `text_color_role::accent`가 `link_foreground`를 쓴다. 한 줄·여러 줄 입력 칸은 알파를 곱하지 않고 `placeholder_foreground`를 쓴다. tree의 초점 테와 한 줄·여러 줄 입력 칸의 초점 테두리는 `focus_ring`을 쓴다.
- `focus_ring`을 테마 이름으로 고르지 않는다. 합성은 자기가 어두운 쪽인지 모르고, 앱은 `dark`에 밝은 바탕을 둘 수 있다.
- 성공 알림(`ui_severity::success`)과 추가된 줄의 바탕이 `success_accent`를 쓴다. 강조색이 붉어도 추가와 삭제가 갈린다.

아래 중립 색 키는 선택이고, 빠진 필드의 값은 0(완전히 투명)이다. 합성이 0을 만나면 다음으로 물러선다. 생성기가 아니라 합성이 하므로 JSON과 손으로 채운 `ui_style`이 같은 규칙을 따른다. `ui_color_palette`를 합성 없이 손으로 채우는 코드는 이 역할들도 채워야 한다. `caption.inactive_foreground`만은 그리는 자리에서도 물러선다(`disabled_foreground`, 그것도 0이면 `caption.foreground`). 이 역할은 창이 뒤로 갔을 때만 쓰여, 비운 것을 앱이 알아채기 전에 제목과 창 단추가 사라지기 때문이다.

| 키 | 빠지면 |
| --- | --- |
| `placeholderForeground` | `primaryForeground`에 알파 0.5 |
| `successAccent` | `accent` |
| `caption.inactiveForeground` | 캡션의 글자색을 캡션 바탕 쪽으로 섞은 색 ([비활성 창의 캡션](#비활성-창의-캡션)) |

문서 바탕의 진하기는 `accent_tones`의 두 값이 정한다. `document_change`(JSON `documentChange`, 기본 0.12)는 추가·삭제·변경 줄, `document_search`(`documentSearch`, 기본 0.35)는 찾은 자리다. 둘 다 선택 키다.

내장 스타일은 `placeholderForeground`(전경색의 알파, 어두움 0.65·밝음 0.68)와 `successAccent`를 갖고, 어두운 `errorAccent`는 세 바탕에서 글자 기준을 넘는 밝기다.

### 비활성 창의 캡션

창이 비활성이면 캡션의 제목, 보조 글, 아이콘 글리프, 앱 단추와 창 단추의 글리프를 `caption.inactive_foreground`로 그린다. 바탕은 바꾸지 않는다. 포인터가 올라간 단추는 활성일 때의 hover 색 그대로이고, 꺼진 앱 단추는 `disabled_foreground` 그대로다.

색 테마가 `caption.inactiveForeground`를 적으면 그 값이다. 적지 않으면 합성이 활성 글자색을 캡션 바탕 쪽으로 섞어 짓는다.

- 바탕과의 대비가 4.5:1에 닿는 색 가운데 가장 흐린 것이다. 비활성 창의 제목은 꺼진 컨트롤이 아니라 창을 고를 때 읽는 글이라, 대비 기준이 없는 `disabled_foreground`를 쓰지 않는다.
- 흐려진 것이 눈에 보여야 한다. 활성 글자의 대비가 낮아 4.5:1로는 차이가 작으면 목표를 활성 대비의 4분의 3으로 낮춘다. 그래도 3:1 아래로는 내리지 않고, 활성 글자가 이미 3:1에 못 미치면 그 색 그대로다. 읽히는 것이 흐림보다 앞선다.
- 알파가 있는 캡션 바탕은 다른 바탕처럼 창 바탕에 얹어 잰다.
- 값을 프리셋마다 적지 않고 규칙으로 두었다. 새 색 테마가 캡션의 두 색만 적어도 읽히는 비활성 색이 함께 선다.

- 앱 단추도 흐려진다. 창 단추와 같은 줄에서 같은 역할을 읽는 캡션의 글리프라, 이것만 남으면 활성 창처럼 읽힌다.
- 보조 글도 같은 색이다. 보조 글자색을 두면 흐려진 제목보다 밝게 선다.
- `caption_config::application_icon_color`는 부르지 않는다. 브랜드 색 아이콘이 남으면 비활성 창에서 그것이 가장 눈에 띈다.

`frame_state`와 `draw_context`의 `window_active`가 그 사실을 나른다. 기본은 참이라, 값을 채우지 않는 문맥과 창이 하나인 모바일은 언제나 활성 모양이다. 보조 창과 떼어 낸 탭 창은 저마다 자기 값을 갖는다. 플랫폼은 활성 상태가 바뀔 때 그 창을 다시 그린다. 비활성 캡션 팔레트를 한 벌 더 두는 길은 버렸다. 바탕을 바꾸지 않으므로 전경색 하나면 된다.

## 컨트롤 크기

`ui_metrics::controls`(`ui_control_sizes`, JSON `metrics.controls`)가 컨트롤의 크기를 담는다. 값은 논리 픽셀이고 키는 모두 선택이다. JSON에서 빠진 키는 내장 기본으로 물러선다. 기본은 어느 플랫폼에서나 같다. `assets/style.json`에는 `controls`를 적지 않는다. 같은 값을 라이브러리와 파일 두 곳에 두지 않기 위해서다.

| 필드 | JSON 키 | 기본 | 쓰는 자리 |
| --- | --- | --- | --- |
| `control_height` | `controlHeight` | 28 | 글자 단추, 분리 단추, 메뉴 막대, 색 고르기와 명령표의 입력 칸. dropdown과 색·날짜 칸은 높이를 스스로 정하지 않으므로 앱이 이 값으로 자리를 준다 |
| `choice_height` | `choiceHeight` | 26 | 선택 묶음의 칸 |
| `row_height` | `rowHeight` | 24 | 체크·라디오 줄, breadcrumb, 목록 머리, 토스트의 동작·닫기 단추(24보다 작아지지 않는다) |
| `header_height` | `headerHeight` | 28 | 묶음 머리, 표 머리 |
| `menu_item_height` | `menuItemHeight` | 26 | 메뉴 항목 |
| `slider_row_height` | `sliderRowHeight` | 20 | 슬라이더 줄 |
| `check_size` | `checkSize` | 14 | 체크 상자, 라디오 고리. `check_config::box_size`가 앞선다 |
| `switch_width`, `switch_height` | `switchWidth`, `switchHeight` | 30, 16 | 스위치 |
| `knob_size` | `knobSize` | 12 | 슬라이더 손잡이 |
| `input_clear_size` | `inputClearSize` | 18 | 입력 칸의 지우기 단추 |
| `input_spin_width` | `inputSpinWidth` | 14 | 입력 칸의 스핀 단추 |
| `tab_close_size` | `tabCloseSize` | 18 | 탭 닫기 단추 |
| `expander_width` | `expanderWidth` | 16 | 목록의 펼침 삼각형 |
| `accent_swatch_size`, `accent_swatch_gap` | `accentSwatchSize`, `accentSwatchGap` | 32, 8 | 강조색 견본 |
| `min_hit_size` (`optional`) | `minHitSize` | 비움 | 최소 누름 자리 |

토스트의 몸, 알림 막대, 달력 칸, 스크롤 막대, 별점은 넣지 않는다. 내용이나 config가 크기를 정하는 것들이라 밀도와 함께 움직이면 오히려 어긋난다. 토스트의 단추만은 손가락으로 누를 크기가 필요해 `row_height`를 따른다. 목록 행의 높이와 글자 단추의 자리처럼 앱이 준 값은 언제나 스타일보다 앞선다.

### 읽는 방식

- **요소는 문맥에서 읽는다.** 배치와 측정은 `style_metrics()`(문맥의 치수, 스타일의 치수, 내장 스타일 차례), 그리기는 `draw_context::metrics`다. 한 tree가 한 스타일이므로 둘이 같다.
- **높이는 글자 배율을 따른다.** `scaled_control_height(height)`는 메뉴 행과 같은 식(시스템 글자 배율이 1보다 크면 그만큼 곱한다)이다. 이름이 `_height`인 것 가운데 글이 서는 줄에만 쓴다. 체크·스위치·손잡이처럼 그림인 것은 배율을 따르지 않고 줄의 가운데 선다.
- **tree 밖의 높이 함수는 치수를 받는다.** `check_element::height_for`처럼 문맥 없이 높이를 답하는 정적 함수와 `menu_row_height`에는 `const ui_metrics&`를 받는 오버로드가 있다. 앱이 stack의 길이를 정할 때 배치와 같은 스타일의 치수를 준다. 치수를 받지 않는 오버로드는 내장 스타일(`LUIL_STYLE`로 바꾼 값 포함)로 답한다. 그 값은 상수식이 아니므로 `slider_element::height_for`를 비롯해 표의 크기를 읽는 높이 함수는 `constexpr`이 아니다. 표에 없는 요소(배지, 진행 막대, 별점)의 높이 함수는 상수식이다.
- **배치에서 정한 크기로 그린다.** 요소는 표시 부분의 크기를 배치 때 한 번 정해 두고 그리기와 끌기가 그것을 쓴다. 그린 손잡이와 끄는 손잡이가 갈리지 않는다.
- **공개 상수는 기본 크기다.** `check_row_height`나 `text_button_height`로 자리를 잡은 앱은 글자 배율 1의 기본 스타일에서 어느 플랫폼에서나 그대로 맞는다. 크기가 다른 스타일을 고르거나 시스템 글자 크기를 따르는 앱은 높이 함수로 자리를 잡는다.
- **모자란 자리에는 맞춰 줄인다.** 높이를 스스로 정하는 요소(체크, 선택 묶음, 묶음 머리, 목록 머리, 강조색 견본)와 표시 부분은 받은 자리가 스타일의 크기보다 작으면 자리만큼 줄어든다. 그래서 상수로 잡은 자리에서도 이웃을 덮지 않는다. 상수보다 작게는 줄이지 않는다. 자리를 정하지 않은 조립에서 컨트롤이 사라지지 않게 하고, 기본 스타일의 배치가 자리의 크기에 흔들리지 않게 하기 위해서다. 자리가 남으면 체크는 세로 가운데에 선다. 높은 행에 놓아도 이웃한 글이나 단추와 가운데가 맞는다.
- 메뉴의 스크롤 한 칸처럼 입력이 높이를 쓰는 자리는 그 tree의 스타일을 읽는다.

### 최소 누름 자리

`min_hit_size`가 0보다 크면 `ui_tree::hit_test`가 작은 요소의 누름 자리를 넓힌다. 그림, 접근성 자리, 초점 테는 바뀌지 않는다.

1. 그려진 자리로 하는 정확한 판정이 먼저다. 맞은 요소가 있고 그것이 어느 후보의 조상도 아니면 그대로 끝난다. 이웃한 단추와 위에 뜬 불투명 판은 자기 자리를 빼앗기지 않는다.
2. 아무것도 맞지 않았거나 후보의 조상(행, 입력 칸)만 맞았으면 후보를 본다. 후보는 누름이나 끌기를 받거나 Tab의 자리인, 켜진 보이는 요소이고, `min_hit_size`보다 짧은 축만 양쪽으로 같게 넓힌 자리에 좌표가 든 것이다. 넓힌 자리는 자르는 조상과 tree의 표면 안으로 줄인다. popup의 바깥 누름이 가장자리 항목의 것이 되지 않는다.
3. 그려진 자리까지 가장 가까운 후보가 이긴다. 거리가 같으면 위에 그려진 쪽이다.

`ui_element::set_hit_expandable(false)`를 준 요소는 후보가 아니다. 내장 요소로는 자기만의 판정을 가진 글 속 링크, 마크다운 링크, 가상 목록과 스크롤 막대다. 막대를 넓히면 그 옆에서 시작한 내용 밀기가 막대 끌기로 바뀐다. 꺼진 요소도 후보가 아니다. 넓히면 그 옆의 누름을 아무 일 없이 삼킨다. 꺼진 요소의 그려진 자리에서는 이웃도 넓히지 않는다. 꺼진 행을 눌렀는데 옆 행이 받는 일이 없다. 다만 정확한 판정이 꺼진 요소보다 위에 그려진 것(대화 상자, 불투명 판)에 맞은 자리에서는 꺼진 요소가 가려졌으므로 그 위의 작은 단추를 그대로 넓힌다. modal이 떠 있으면 그 안의 요소만 후보다.

`min_hit_size`가 비면 플랫폼의 기본이다. iOS는 44, Android는 48, 나머지는 0(넓히지 않음)이다. 프리셋마다 플랫폼 값을 되풀이해 적지 않고도 모든 모양 세트에서 터치 자리가 선다. 0을 적으면 어느 플랫폼에서나 넓히지 않는다.

**배율과 치수가 tree에 닿는 길.** 판정은 물리 픽셀에서 하므로 tree는 배치의 배율을 알아야 한다.

- `make_arranged_tree`는 받은 배율과 스타일(또는 치수)을 넘긴다.
- 뿌리가 `root_element`이면 그것이 배치에서 받은 배율과 치수를 기억하고 `ui_tree`가 읽는다. `root->arrange`를 직접 부르고 `ui_tree { root }`로 싣는 앱이 고칠 것이 없다.
- 다른 요소를 뿌리로 직접 배치하는 앱은 `ui_tree` 생성자에 배율을 넘긴다. 넘기지 않으면 배율 1로 보아 덜 넓힌다.
- 치수는 생성자의 `metrics`, tree에 실은 스타일, `root_element`의 배치, 내장 스타일 차례다. `ui_frame::style`에만 실은 스타일은 tree가 보지 못한다. 그 앱의 `min_hit_size`는 뿌리를 배치할 때 같은 스타일을 주어야 닿는다.

후보는 tree를 지을 때 한 번 모은다. 넓히지 않는 tree에서는 목록이 비어 포인터 이동의 판정이 그려진 자리만 볼 때와 같다.

### 기본 크기와 손가락 크기

`ui_metrics::controls`의 내장 기본은 `default_control_sizes()`이고 어느 플랫폼에서나 위 표의 기본이다. 라이브러리를 올리는 것만으로 기존 화면의 배치가 달라지지 않게 하기 위해서다. 손대지 않은 모바일 앱은 그림이 데스크톱과 같고 [최소 누름 자리](#최소-누름-자리)만 플랫폼의 값만큼 넓다. 데스크톱 크기 한 벌의 이름은 `desktop_control_sizes()`이고 값은 내장 기본과 같다.

손가락에 맞는 높이는 앱이 고른다. 모양 세트 `touch`를 고르거나 스타일의 `metrics.controls`에 `touch_control_sizes()`를 넣는다.

```cpp
auto style { std::make_shared<luil::ui_style>(luil::default_ui_style()) };
style->metrics.controls = luil::touch_control_sizes();
```

| `touch_control_sizes(platform)` | 높이 여섯 | 최소 누름 자리 | 표시 부분 |
| --- | --- | --- | --- |
| iOS | 44 | 플랫폼의 기본(44) | 체크 22, 스위치 48×28, 손잡이 22, 지우기·스핀 32, 탭 닫기 28, 펼침 28, 견본 40 |
| Android | 48 | 플랫폼의 기본(48) | iOS와 같다 |
| 데스크톱 | 44 | 44 | iOS와 같다 |

- 플랫폼은 `control_platform`이고, 인자를 주지 않으면 컴파일하는 플랫폼(`current_control_platform()`)이다. 플랫폼을 인자로 받으므로 어느 플랫폼의 값이든 한 플랫폼의 시험에서 확인한다.
- 손가락에 맞는 값은 `touch_control_sizes(minimum_height)` 한 곳에만 있다. 앱이 정한 높이로 부르면 그 높이의 한 벌을 답하고 최소 누름 자리는 비운다.
- 손가락용 크기를 고른 앱은 stack의 길이도 [높이 함수](#읽는-방식)로 잡는다. 공개 상수로 잡은 자리에서는 컨트롤이 그 자리만큼 작게 선다.
- 누름 자리까지 그림에 맞추려면 `min_hit_size`에 0을 준다.

## 스타일이 닿는 길

`ui_tree`가 배치에 쓴 스타일을 `shared_ptr<const ui_style>`로 든다. 그래서 앱은 스타일을 한 곳에만 넘기고, 잰 폭과 그린 글이 어긋나지 않는다.

```cpp
auto tree { luil::make_arranged_tree(std::move(root), slot, scale, {}, style) }; // style은 shared_ptr다
frame.tree = std::make_shared<const luil::ui_tree>(std::move(tree));
```

- `make_arranged_tree`는 `shared_ptr<const ui_style>`을 받는 오버로드로 tree에 스타일을 싣는다. 스타일은 표면(`surface`) 다음의 기본값 없는 인자다. 표면 자리에 `{}`를 주는 호출이 모호해지지 않는 차례다. 직접 배치하는 앱은 `ui_tree { root, style }`로 싣는다. `ui_tree::style()`이 그것을 돌려주고, 싣지 않았으면 빈 포인터다.
- 생 포인터를 받는 오버로드는 스타일을 복사해 싣는다. `metrics`를 함께 주면 치수를 그것으로 바꾼 사본이다. `metrics`만 주면 싣지 않는다. 치수만 넘긴 앱의 색이 바뀌지 않게 하기 위해서다.
- **읽는 차례**는 그리는 tree의 스타일, `ui_frame::style`, 내장 스타일이다. `ui_frame::style`은 tree에 스타일을 싣지 않은 앱의 길이다.
- **맞추는 곳은 하나다.** `app_host`가 frame을 게시할 때 주 tree의 스타일이 `ui_frame::style`과 값이 다르면 frame의 사본에 tree의 것을 싣는다. 두 포인터가 같으면 비교도 사본도 없다. tree에만 실은 앱은 게시마다 frame 사본 하나를 치르며, 같은 포인터를 `ui_frame::style`에도 실으면 그것도 없다. 창 테두리, 웹뷰 바닥색, popup 모서리, 한 줄 글의 줄바꿈 처리처럼 플랫폼이 frame에서 읽는 자리가 플랫폼마다의 처리 없이 tree를 따른다. 창 없이 그리는 `render_frame`도 같은 함수를 거친다.
- **popup은 주인의 스타일을 잇는다.** 메뉴·색·날짜 popup의 config에 `style` 칸이 있고, 폭 측정, 글자 크기와 굵기, 모서리, tree의 배치가 모두 그것을 쓴다. 하위 메뉴는 부모 popup의 tree에서 받는다. 비우면 내장 스타일로 재고 모서리를 정하며 tree에는 싣지 않는다. 싣지 않은 popup tree는 `ui_frame::style`(주 tree의 것)로 그려지므로 스타일을 바꾼 앱은 config에 준다. 내장 스타일을 tree에 박지 않는 것은 `ui_frame::style`만 세운 앱의 popup 색이 내장값이 되지 않게 하기 위해서다. config의 개별 칸(`font_size`, `corner`)은 그것을 덮는다.
- **라이브러리가 스스로 짓는 popup과 내용 tree**도 같다. 콤보의 후보 popup은 콤보를 배치한 문맥의 스타일을 받아 tree에 싣고, 줄 높이는 그 스타일의 `controls.row_height`다. 스타일 없이 배치한 콤보의 popup에는 싣지 않는다. 편집 메뉴(`make_text_edit_menu`)는 편집 칸이 선 tree의 스타일을 인자로 받고 줄 높이가 본문 크기를 따른다. markdown tooltip(`make_markdown_tooltip`)은 주인이 tree에 들기 전에 지어지므로 앱이 스타일을 인자로 넘긴다. 글 tooltip(`set_tooltip`)은 주인 tree를 그리는 문맥으로 그려 넘길 것이 없다.
- 주 tree 위에 겹쳐 그리는 popup은 자기 tree의 스타일이 주 tree와 다르면 그 스타일의 팔레트와 치수로 그린다.
- 배치한 tree를 보관해 다시 쓰는 앱은 스타일을 바꾸면 다시 배치한다. 보관한 tree는 옛 스타일로 배치되고 옛 스타일로 그려진다. 옛 모양이 남을 뿐 어긋나지는 않는다.

버린 대안은 디버그 빌드에서 어긋남을 검사하는 것과 문서로 안내하는 것이다. 둘 다 넘길 곳이 여럿인 구조를 남긴다.

## 입력 칸의 글자 크기

`text_input_config::font_size`가 한 줄 입력 칸의 글자 크기다. 0이면 11이다. 그리기, 포인터에서 caret 자리를 찾는 계산, 꼬리 글의 폭, IME 자리가 배치 때 정한 같은 크기를 쓴다. 오류와 경고 글은 입력 글의 10/11이고, 그 줄의 높이도 같은 비율로 커진다.

스타일의 본문 크기를 저절로 따르지 않는다. 칸의 높이는 앱이 주므로, 스타일만 바뀌었을 때 글이 칸을 넘칠 수 있다.

## 계약과 파일

| 계약 | 파일 |
| --- | --- |
| tree의 스타일과 읽는 차례 | `include/luil/ui/ui_tree.h`, `src/ui/ui_tree.cpp`, `src/host/frame_state.cpp` |
| 게시할 때 맞추기 | `src/host/frame_state.cpp`, `src/host/app_host.cpp`, `src/host/frame_render.cpp` |
| popup의 스타일 | `include/luil/app/`의 세 popup 헤더, `src/host/menu_popup.cpp`, `src/host/color_picker_popup.cpp`, `src/host/date_picker_popup.cpp` |
| 라이브러리가 짓는 popup·내용 tree의 스타일 | `src/ui/combo_box_element.cpp`, `src/host/text_edit_menu.cpp`, `src/ui/markdown_element.cpp` |
| 팔레트 역할, tone, 물러서는 값 | `include/luil/theme/ui_theme.h`, `src/theme/ui_theme.cpp`, `assets/style.json`, `cmake/generate_style.cmake` |
| 컨트롤 크기와 높이 함수 | `include/luil/theme/ui_style.h`, 표의 요소 헤더와 `src/ui/`의 구현 |
| 최소 누름 자리 | `src/ui/ui_tree.cpp`, `include/luil/ui/ui_element.h`, `include/luil/ui/root_element.h` |
| 입력 칸의 글자 | `include/luil/ui/dialog_elements.h`, `src/ui/dialog_elements.cpp` |
| 색 테마·모양 세트의 형과 합성 | `include/luil/theme/ui_style.h`, `src/theme/ui_style.cpp` |
| 강조색 목록, 사다리, 보정, 검사 | `include/luil/theme/ui_theme.h`, `include/luil/theme/ui_style.h`, `src/theme/accent_list.cpp`, `src/theme/color_rules.cpp`, `src/theme/color_math.cpp` |
| 고르개와 견본 | `include/luil/ui/theme_picker_element.h`, `src/ui/theme_picker_element.cpp` |
| 프리셋 자료와 등록부 | `assets/styles/`, `cmake/generate_style.cmake`, `src/CMakeLists.txt`, `include/luil/theme/ui_style.h`, `src/theme/style_preset_data.h`, `src/theme/style_presets.cpp` |
| 비활성 캡션 | `src/ui/caption_element.cpp`, `src/host/frame_state.h`, 데스크톱 플랫폼의 창 활성 처리 |

## 스타일 값으로 열지 않는 것

초점 테의 굵기와 틈, 테두리 굵기, 단추와 입력 칸의 바탕을 가르는 역할, 컨트롤마다 다른 모서리, 카드의 채움과 그림자, 밑줄 꼴 입력 칸, 제목 전용 글꼴은 스타일에 없다. 새 값을 열 때는 이 문서의 규칙을 따른다. 색이면 중립 색이나 역할, 크기와 모양이면 모양 세트에 두고, 선택 키로 더하고, 빠진 값이 기본 그림이 되게 한다.

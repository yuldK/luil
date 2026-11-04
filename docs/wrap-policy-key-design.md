# 줄 나눔 정책 스타일 키

> 코드에 있는 것은 스타일 칸 `ui_style::text.wrap_policy`와 그 값이 배치·그리기에 닿는 길이다. 스타일 파일(JSON)의 `text.wrapPolicy` 키와 실행 중에 스타일 파일을 읽는 기능은 없다. [빌드 생성기](../cmake/generate_style.cmake)의 `text_fields`는 `lineBreak`만 읽고, 파일의 `text` 절에 `wrapPolicy`를 적으면 낯선 키라 빌드가 멎는다. 앱은 정책을 `ui_style` 구조체 값으로 정한다.

앱이 여러 줄 글의 줄 나눔 정책(`hangul_words`·`unicode`)을 스타일 파일 한 곳에서 고른다. 키는 `text.wrapPolicy`이고 값은 `hangulWords`·`unicode`다. label·markdown·여러 줄 칸의 config와 `text_block_style`의 `line_break`는 `std::optional`이 되어, 비어 있으면 앱 스타일의 `text.wrap_policy`를 따른다. 값이 배치와 그리기에 닿도록 `measure_context`는 앱 스타일 포인터를, `draw_context`는 정책 값을 든다. 키 이름·값, 네 칸의 optional, 두 문맥이 스타일을 나르는 것은 길 b가 정했으므로 다시 묻지 않는다. 이 문서가 [줄 나눔](line-break-design.md) 137·164행의 미룸을 닫는다.

## 문제

- 정책을 컨트롤마다만 적으면 앱 전체를 `unicode`로 바꾸려는 앱은 label·markdown·여러 줄 칸마다 적어야 하고, 새로 짓는 컨트롤에 적는 것을 잊으면 그 칸만 어절에서 바뀐다.
- "적지 않음"을 나타낼 값이 있어야 한다. config 칸이 구체 값 `hangul_words`로 시작하면 앱이 일부러 고른 `hangul_words`와 적지 않은 기본이 같은 값이라 스타일이 끼어들 자리가 없다. 그래서 네 칸이 `std::optional`이다.
- 스타일이 측정에도 닿아야 한다. `preferred_size`가 받는 것은 `arrange_context`가 아니라 `measure_context`이고, label의 줄 접기(`label_element::measure_wrap`)와 `measure_text_block`은 이 측정 문맥만 본다.
- 그리기에서 줄을 새로 접는 길이 하나 있다. 배치한 줄 없이 부르는 `draw_text_block(context, text, box, style, paint)`가 `wrap`이면 그리기에서 `wrap_lines`를 돈다. 그리기 문맥도 정책을 들어야 한다.
- `text_block_style`을 쓰는 요소는 config에 칸이 없다. info_bar의 본문처럼 칸을 열지 않은 요소도 앱 스타일을 따라야 한다.

## 공개 형식

```cpp
// include/luil/theme/ui_style.h
#include "luil/text/line_break.h"

namespace luil {
    // text 이름공간의 정책을 이 이름으로도 본다.
    using line_break_policy = text::line_break_policy;

    struct text_style
    {
        // 한 줄 도우미의 줄바꿈 처리다. host가 frame의 스타일에서 읽어 `set_single_line_break`에 건다 (지금과 같다).
        single_line_break line_break { single_line_break::space };
        // 여러 줄 글이 config에 정책을 적지 않았을 때의 정책이다.
        //  - label·markdown·여러 줄 칸·`text_block_style`의 `line_break`가 비면 이 값이다. 배치·측정은
        //    `measure_context::style`로, 그리기에서 접는 길은 `draw_context::wrap_policy`로 받는다.
        line_break_policy wrap_policy { line_break_policy::hangul_words };

        [[nodiscard]] bool operator==(const text_style&) const noexcept = default;
    };
}
```

```cmake
# cmake/style_keys.cmake: 한 행을 더한다. 생성기와 파서는 고치지 않는다.
set(text_fields
    "lineBreak|line_break|single_line_break|space,symbol,paragraphs"
    "wrapPolicy|wrap_policy|line_break_policy|hangulWords,unicode")
```

```json
// assets/style.json의 text 절
"text": {
    "lineBreak": "space",
    "wrapPolicy": "hangulWords"
}
```

```cpp
// 네 칸. 비면 앱 스타일의 `text.wrap_policy`다. 지정 초기화와 대입(`.line_break = text::line_break_policy::unicode`)은 그대로다.
struct label_config     { /* ... */ std::optional<text::line_break_policy> line_break {}; };
struct markdown_config  { /* ... */ std::optional<text::line_break_policy> line_break {}; };
struct text_area_config { /* ... */ std::optional<text::line_break_policy> line_break {}; };
struct text_block_style { /* ... */ std::optional<text::line_break_policy> line_break {}; };

// `text_layout_request::line_break`는 구체 값 그대로다. 요소가 정책을 풀어 싣는다.
```

```cpp
// include/luil/ui/ui_element.h
struct measure_context
{
    float scale { 1.0f };
    const text_measurer* measurer { nullptr };
    const ui_metrics* metrics { nullptr };
    // 앱 스타일이다 (`arrange_context::style`에서 온다). 비어 있으면 내장 스타일(`default_ui_style`, LUIL_STYLE로 바꾼 값)이다.
    //  - 끝에 더해 세 칸만 적은 초기화(`{ scale, &measurer, metrics }`, `{ .scale = 2.0f }`)가 그대로다.
    //  - 포인터만 들고 잰 뒤 잊는다 (`metrics`와 같다).
    const ui_style* style { nullptr };

    // 이 문맥이 쓸 앱 스타일이다 (비었으면 내장 스타일).
    [[nodiscard]] const ui_style& app_style() const noexcept;
    // config가 고른 정책이 있으면 그것, 없으면 앱 스타일의 `text.wrap_policy`다.
    [[nodiscard]] text::line_break_policy line_break_for(std::optional<text::line_break_policy> chosen) const noexcept;
    // ... 나머지는 지금과 같다
};

// arrange_context
[[nodiscard]] measure_context measure() const noexcept
{
    return { scale, measurer, metrics, style };
}

struct draw_context
{
    // ... `metrics`까지 지금과 같다
    ui_metrics metrics {};
    // 스타일의 여러 줄 정책이다 (`ui_style::text::wrap_policy`). 그리기에서 줄을 접는 길(배치한 줄 없이 부르는
    // `draw_text_block`)이 config 칸이 빈 글에 쓴다.
    //  - 기본값은 struct 기본값이라 채우지 않은 문맥은 지금의 그림이다 (`metrics`와 같은 규칙이다).
    //  - 배치에서 접은 줄을 그리는 label·markdown·여러 줄 칸·info_bar 본문은 이 값을 읽지 않는다.
    text::line_break_policy wrap_policy { text::line_break_policy::hangul_words };
    bool reduce_motion { false };
    // ... 나머지는 지금과 같다
};
```

```cpp
// 앱: 스타일 값 하나로 앱 전체를 음절 접기로 바꾼다.
luil::ui_style style { luil::default_ui_style() };
style.text.wrap_policy = luil::line_break_policy::unicode;
style_ = std::make_shared<const luil::ui_style>(std::move(style));
frame->style = style_;  // 그리기의 `draw_context::wrap_policy`
frame->tree = make_tree(luil::make_arranged_tree(std::move(root), slot, scale, {}, nullptr, style_.get()));  // 배치·측정
// 한 칸만 어절로 두려면 그 config에 적는다. 적은 값이 스타일보다 앞선다.
luil::label_config title { .text = u8"설정을 저장했습니다", .wrap = true, .line_break = luil::text::line_break_policy::hangul_words };
```

## 규칙

**우선순위는 셋이다.** config에 적은 값, 문맥이 든 앱 스타일의 `text.wrap_policy`, 문맥이 비었을 때의 내장값 순이다(결정 2).

- 측정 문맥이 비면(`style == nullptr`) 내장 스타일이다. `default_ui_style()`은 LUIL_STYLE로 구운 값이라 파일로 `unicode`를 구운 앱은 손으로 지은 빈 측정 문맥에서도 `unicode`다.
- 그리기 문맥을 채우지 않으면 struct 기본값 `hangul_words`다. `draw_context::metrics`가 이미 이 규칙이다(결정 1의 대가).
- 스타일 파일에서 `text.wrapPolicy`가 빠지면 struct 기본값 `hangul_words`다. 컴포넌트 칸과 같은 규칙이다([실행 중 스타일 읽기](style-sheet-design.md) 115행). 그래서 지금 있는 스타일 파일은 모두 받히고 뜻도 같다.
- 아무것도 적지 않은 앱은 지금과 같다. config가 비고 스타일이 `hangul_words`라 접는 자리가 바뀌지 않는다.

**정책을 푸는 자리는 넷이다.** 요소가 optional을 구체 값으로 풀어 `text_layout_request::line_break`에 싣는다. 이 밖에서는 풀지 않는다(결정 3).

| 자리 | 푸는 때 | 푸는 식 |
| --- | --- | --- |
| `text_block.cpp`의 `measure_text_block` | 측정 | `context.line_break_for(style.line_break)`를 `wrap_lines`에 넘긴다 |
| `text_block.cpp`의 `draw_text_block`(배치한 줄 없는 다섯 인자) | 그리기 | `style.line_break.value_or(context.wrap_policy)` |
| `markdown_element::layout(measure_context, width)` | 측정·배치 | `context.line_break_for(config_.line_break)` |
| `text_area_element::arrange` | 배치 | `context.measure().line_break_for(config_.line_break)`를 멤버(`resolved_line_break_`)에 쥔다 |

- `wrap_lines`(`text_block.cpp`)는 스타일의 optional이 아니라 푼 정책을 인자로 받는다.
- label은 풀지 않는다. `block_style`(`label_element.cpp`)이 config의 optional을 `text_block_style`로 그대로 옮기고, `measure_text_block`이 푼다. label의 그리기는 배치에서 접은 줄(`wrapped_`)을 그리는 여섯 인자 길이라 그리기 문맥을 보지 않는다.
- 여러 줄 칸은 배치 밖에서도 정책을 쓴다(`lines_for`, `layout_request`, `wrap_displayed`). 셋 다 배치에서 쥔 `resolved_line_break_`를 읽는다. 배치 전에는 `config_.line_break.value_or(default_ui_style().text.wrap_policy)`로 시작한다.
- 여섯 인자 `draw_text_block`(배치한 줄을 받는 길)은 정책을 쓰지 않는다. info_bar 본문이 이 길이라 info_bar는 측정 문맥만으로 앱 스타일을 따른다.

**cache는 푼 값을 본다.**

- `text_area_wrap_cache::line_break_`는 푼 정책을 기억한다. 무효화 조건은 `config_.line_break`가 아니라 `resolved_line_break_`와 견준다. 그래서 config가 비어 있고 앱이 실행 중에 스타일을 바꿔 정책이 뒤집히면 다음 배치에서 `entries_`·`rows_`가 함께 비워진다. config가 같아도 그렇다.
- `text_layout_request`의 cache key(`operator==`, `layout_key_hash`)는 구체 값이라 바뀌지 않는다. 풀린 값이 같으면 같은 항목이다.

**두 자리에 같은 값을 준다.** 앱이 스타일을 `make_arranged_tree(..., style)`(배치·측정)와 `ui_frame::style`(그리기)에 같은 포인터로 주는 규칙([실행 중 스타일 읽기](style-sheet-design.md) 130행)이 그대로 정책에도 닿는다. 배치 쪽은 `arrange_context::style`이 이미 tree 끝까지 잇고(`for_child`) `measure()`가 이번에 넘긴다. 그리기 쪽은 host가 `draw_frame`에서 `frame_style(state).text.wrap_policy`를 채운다(통합 몫, 아래 약속). 그리기에서 줄을 접는 길은 다섯 인자 `draw_text_block` 하나뿐이라, 통합 전에는 그 길만 스타일이 `unicode`여도 `hangul_words`로 그린다.

**키 표는 한 행이다.** 데이터 파일 `text_fields`의 `lineBreak` 뒤에 한 행을 더하고 생성기와 파서는 고치지 않는다(결정 4).

- 형 이름은 `line_break_policy`이고 `ui_style.h`의 별칭으로 `luil` 이름공간에서 보인다. 생성 헤더는 `luil::generated::style_keys`와 `luil::generated` 안이라 바깥 이름공간의 별칭을 찾는다(`tab_bar_variant`를 찾는 것과 같다).
- 값 이름은 생성기의 `luil_style_snake_case`가 `hangulWords`를 `hangul_words`로 바꾼다(`generate_style.cmake` 43~47행). `unicode`는 그대로다.
- `text_style`의 선언 순서가 `line_break`, `wrap_policy`라 행도 그 순서다. 순서가 어긋나면 기본값 헤더의 지정 초기화가 컴파일에서 막히고, 행이 빠지면 키 표 자리 시험이 잡는다.
- 허용 값 밖은 `Invalid value at text.wrapPolicy: keepAll (expected one of hangulWords, unicode)`로 두 쪽이 막는다. 낯선 키·형 오류도 기존 칸과 같은 글이다.
- `assets/style.json`에 `"wrapPolicy": "hangulWords"`를 적는다. 내장 파일을 읽은 값이 `default_ui_style()`과 같다는 시험은 빠져도 통과하지만, 앱이 복사해 고치는 견본 파일에 키가 보여야 한다.

**닿지 않는 것.** 한 줄 도우미(`set_single_line_break`)와 `text.lineBreak`는 그대로다. 초점·입력·접근성 이름·UIA 글 범위는 원문이고, 화면 줄 단위 범위만 새 접은 줄을 따른다(지금과 같다). 배율·테마·고대비와 무관하다. 고대비에서 스타일의 색은 쓰이지 않지만 `text`·`metrics`처럼 색이 아닌 칸은 고대비에서도 앱의 값이다. 움직임이 없다.

## 결정

**1. 문맥이 드는 것.** `measure_context`는 `const ui_style* style`(배치 문맥과 같다), `draw_context`는 정책 값 `wrap_policy`(그리기 문맥의 `metrics`와 같다)를 든다. 측정에서는 `measure()`가 이미 가진 `style`을 넘기면 되고, 스타일의 다른 칸이 필요해져도 문맥 칸이 늘지 않는다. 그리기는 값이라 수명을 따질 것이 없고, 포인터를 들면 치수의 원천이 `metrics`와 `style->metrics` 둘이 된다. 그래서 두 문맥의 빈 값이 다르다. 빈 측정 문맥은 내장 스타일, 채우지 않은 그리기 문맥은 struct 기본값 `hangul_words`다.

**2. 칸이 비었을 때의 우선순위.** config에 적은 값, 문맥의 앱 스타일, 내장값 순이다. 탭 막대가 `config_.style`을 앱 스타일보다 앞세우는 것과 같다. 한 칸만 어절로 두는 앱은 그 칸에 적으면 된다. 앱이 스타일로 모든 칸을 강제할 길은 없다. 적은 칸은 스타일을 바꿔도 그대로다.

**3. 푸는 때.** 측정·배치에서 풀고 요소가 푼 값을 쥔다. 그리기에서 접는 다섯 인자 `draw_text_block`만 그리기 문맥에서 푼다(위의 표). 잰 줄과 그린 줄이 한 정책이라 글이 칸을 넘치지 않고, 여러 줄 칸의 cache가 푼 값을 견주어 실행 중의 스타일 변경도 무효화한다. `text_layout_request::line_break`는 구체 값이라 cache key와 배치 함수가 스타일을 모른다. 그래서 여러 줄 칸은 멤버 `resolved_line_break_`를 든다.

**4. enum 형 이름.** `ui_style.h`에 `using line_break_policy = text::line_break_policy;`를 둔다. 스타일의 다른 enum과 같은 `luil` 이름공간에서 정책을 적을 수 있고, `luil::text::line_break_policy`를 쓰는 코드도 그대로다. 같은 enum이라 두 이름이 섞여도 형이 같다. 그래서 `ui_style.h`가 `luil/text/line_break.h`를 include한다. 생성기의 키 표에는 이 정책의 행이 없다.

**5. 손으로 짓는 문맥 자리.** 새 칸에 기본값이 있어 문맥을 손으로 짓는 자리는 `style`·`wrap_policy`를 적지 않아도 컴파일되고 내장 스타일(그리기는 struct 기본값)로 잰다. 만드는 함수를 강제하면 지정 초기화를 쓰는 모든 자리가 깨진다. 그래서 손으로 지은 문맥은 앱 스타일을 모른다. 앱 스타일로 재려면 `.style`을 적는다(아래 절).

**6. `measure_context::text_width`의 인자 이름.** 인자 이름이 `face_style`이다. `style`이면 같은 이름의 멤버를 가려 MSVC가 경고(C4458, 경고를 오류로 본다)를 낸다. 멤버는 배치 문맥(`arrange_context::style`)과 이름을 맞춘다.

**7. 그리기 길의 시험 자리.** core test(`luil_core_tests`)는 글꼴 관리자가 비어 다섯 인자 `draw_text_block`이 쓰는 글꼴 측정(`font_measurer`)이 폭 0을 잰다. 모든 글이 한 줄에 들어 두 정책의 차이가 서지 않는다. 그래서 그리기 길의 줄 수 견주기는 실제 UI 글꼴이 있는 `tests/text_block_native_tests.cpp`(`luil_tests`, Windows)에 두고, `derive_draw_context`가 정책을 옮기는지와 채우지 않은 문맥의 기본값은 core의 `tests/wrap_policy_tests.cpp`에 둔다. Android에서는 그리기 길의 줄 수를 시험이 보지 않는다.

**8. 테마 페이지의 측정 도우미.** `examples/demo/line_break_sample.h`에 정책 칸이 빈 label(`style_wrap_label_config`)과 그것을 스타일을 실은 문맥으로 재는 `measure_style_wrap`·`measure_style_wrap_status`가 있다. 기본 페이지의 칸은 config에 정책을 적어 스타일이 닿지 않으므로 `measure_line_break_status`와 나눴다. 지금 이 도우미를 부르는 데모 페이지는 없다.

## 손으로 짓는 문맥 자리

`arrange_context::measure()`와 `derive_draw_context`가 스타일과 정책을 잇는다. `palette_scope_element`, tooltip, `zoom_view_element`는 `derive_draw_context`를 지나 저절로 잇는다. 이 길을 거치지 않고 문맥을 짓는 자리는 아래를 따른다.

- 앱 스타일로 배치될 여러 줄 글을 재는 문맥에는 `.style`을 적는다. `modal_host_element`가 내용에게 높이를 묻는 문맥이 그 예다. 확인 대화 상자의 본문이 앱 스타일의 정책으로 줄 수를 잰다.
- 스타일 없이 재는 자리는 배치도 스타일 없이 해야 한다. `make_markdown_tooltip`은 빈 문맥으로 재고 뒤의 `make_arranged_tree`도 스타일 없이 배치해 잰 값과 배치가 같은 내장 스타일이다.
- 데모 toasts 페이지(데스크톱·모바일)는 info_bar의 높이를 `.scale`만 적은 문맥으로 잰다. 앱 스타일이 정책을 `unicode`로 바꾸면 잰 높이와 배치가 어긋날 수 있다.
- 끌기 ghost 창(`drag_ghost_window.cpp`)은 한 줄 글만 그려 정책을 읽지 않는다.
- config의 `line_break`를 `text::line_break_policy::hangul_words`와 견주는 앱 코드는 그대로 컴파일되지만 칸이 비면 거짓이다. 정책을 견주려면 `context.line_break_for(config.line_break)`로 푼 값을 쓴다.

## 플랫폼

**Win32.** 호스트가 `frame->style`을 `frame_state.style`로 옮기고, `src/host/frame_state.cpp`의 `draw_frame`이 그리기 문맥의 `wrap_policy`를 채운다. 끈 구성과 켠 구성이 같은 규칙으로 접는다.

**Android.** Java 소스는 0줄이고 JNI도 부르지 않는다. 코드는 모두 core(`theme/`, `ui/`, `text/`)이고, 그리기 문맥은 Win32와 같은 `frame_state.cpp`가 짓는다. unsupported인 부분은 없다.

## 다른 기능과의 관계

- **여러 줄 칸과 서식 편집.** 정책은 `text_layout_request::line_break`(구체 값)로만 배치에 들어간다. `text_area_wrap_cache`는 config의 칸이 아니라 푼 정책으로 무효화한다.
- **`text_block_style`을 쓰는 새 요소.** config에 칸을 열지 않아도 측정 문맥으로 앱 스타일의 정책을 따른다. 배치한 줄 없이 그리면 `draw_context::wrap_policy`를 따른다.
- **스타일을 실행 중에 바꾸는 앱.** 새 스타일 포인터를 배치와 frame 두 자리에 주면 다음 배치에서 정책이 바뀌고 여러 줄 칸의 cache가 비워진다. 따로 할 일이 없다.

## 확인

- [wrap_policy_tests.cpp](../tests/wrap_policy_tests.cpp)(`luil_core_tests`, 고정 폭 측정기): config·문맥 스타일·내장값의 우선순위, `measure()`와 `make_arranged_tree`가 스타일을 tree 아래까지 잇는 것, markdown·여러 줄 칸·`text_block`·info_bar가 스타일의 정책으로 접는 것, 스타일만 바꿔 다시 배치하면 `text_area_wrap_cache`가 비워지는 것, `derive_draw_context`가 `wrap_policy`를 옮기는 것.
- [text_block_native_tests.cpp](../tests/text_block_native_tests.cpp)(`luil_tests`, Windows, 실제 UI 글꼴): 다섯 인자 `draw_text_block`이 칸이 비면 `draw_context::wrap_policy`로 접고 적은 칸이 앞서는 것(결정 7).
- [modal_host_element_tests.cpp](../tests/modal_host_element_tests.cpp): 내용에게 높이를 묻는 측정 문맥이 앱 스타일을 싣는 것.

## 범위 밖

- 스타일 파일의 `text.wrapPolicy` 키와 실행 중에 스타일 파일을 읽는 일. 구조체 값으로만 정한다.
- `keep-all`([줄 나눔](line-break-design.md) 결정 2).
- 컨트롤 종류별 스타일 정책(label만 `unicode` 같은 것)과 선택자.
- info_bar처럼 `text_block_style`을 쓰는 요소의 config에 칸을 여는 일. 칸이 없어도 앱 스타일을 따른다.
- host가 짓는 메뉴 popup·글 편집 메뉴 tree의 스타일. 한 줄 글이라 정책을 읽지 않는다.
- 데모 toasts 페이지의 손으로 지은 측정 문맥(위의 절).

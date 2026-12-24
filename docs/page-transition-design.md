# 화면 전환 움직임

페이지를 바꿀 때 이전 화면이 밀려 나가고 새 화면이 들어오는 움직임을 요소 하나가 그린다. 앱은 떠나는 화면을 따로 지은 tree로 한 번 넘기고, 요소는 시각만의 함수로 두 화면을 겹쳐 그린다. 앱은 시작과 끝에만 tree를 짓는다. 공개 형식은 새 헤더 `include/luil/ui/page_transition.h`의 `page_transition`·`page_transition_style`·`page_transition_curve`와 짝 함수(`start_page_transition`·`page_transition_progress`·`page_transition_finished`·`page_transition_end`·`page_transition_next_update`), 새 헤더 `include/luil/ui/page_transition_element.h`의 `page_transition_element`, [spring.h](../include/luil/ui/spring.h)의 `spring_rest_time`(결정 2), 새 kind `page_transition`·`page_transition_cover`다.

## 문제

- 데모의 페이지 바꿈은 값 하나를 바꿀 뿐이다. [demo_main.cpp](../examples/demo_main.cpp) 441~449줄이 `navigate_intent`에서 `page_`를 바꾸고 popup을 닫는다. 다음 `make_frame`이 `build_page`로 새 페이지만 짓는다(689줄). 이전 페이지는 그 frame에 통째로 사라진다. 모바일 데모도 같다([app.cpp](../examples/mobile_demo/app.cpp) 39~51줄의 이동·뒤로, 144~162줄의 본문).
- 움직임 값은 앱이 든다([transition.h](../include/luil/ui/transition.h) 9~16줄). 사이드바는 `spring_value`로 폭을 config에 넣고(demo_main.cpp 935줄), 도는 동안 `next_tick`이 `spring_next_update`를 내 16ms마다 tree를 다시 짓는다(836~845줄). 이 길로는 값 하나가 움직일 뿐 두 화면을 겹쳐 그릴 수 없다. 이전 화면은 tree에 없다.
- 하위 tree를 시각만으로 옮겨 그리는 요소가 없다. 독립 tree를 그리는 선례는 tooltip 하나다(`tooltip_config::content`, [ui_element.h](../include/luil/ui/ui_element.h) 1031줄). `draw_tooltip_content`([ui_tree.cpp](../src/ui/ui_tree.cpp) 60~89줄)가 옮기고 자른 canvas에 빈 snapshot으로 그린다. 그룹 알파는 요소 안의 `saveLayerAlphaf`뿐이다([color_picker_element.cpp](../src/ui/color_picker_element.cpp) 364줄, [list_element.cpp](../src/ui/list_element.cpp) 199줄).
- 그리기 밖은 모두 배치한 `bounds()`를 읽는다. hit test([ui_element.cpp](../src/ui/ui_element.cpp) 566~589줄), 놓을 자리(617~641줄), 초점 테(ui_tree.cpp 711~757줄의 `draw_focus_ring`이 `visible_bounds`를 부른다), UIA 좌표다. 앱이 이전 화면을 같은 tree에 넣으면 id가 겹치고([ui_tree.h](../include/luil/ui/ui_tree.h) 94~100줄) 두 화면이 함께 눌리고 읽힌다.

## 공개 형식

`include/luil/ui/page_transition.h`, namespace `luil`. 값과 순수 함수라 Skia가 없고 core 검사 범위다. `transition.h`·`spring.h`를 들인다. `luil.h`가 include한다.

```cpp
namespace luil {
    class ui_tree;

    // 밀기(두 화면이 축을 따라 나란히 움직인다)·옅어짐(앞 절반에 이전 화면이 사라지고 뒤 절반에 새 화면이 나타난다)·확대(옅어짐 + 배율)다.
    enum class page_transition_effect { slide, fade, zoom };
    enum class page_transition_axis { horizontal, vertical };
    // 앞으로(깊이 들어감)인가 뒤로(돌아옴)인가다. 밀기의 쪽과 확대의 쪽을 정한다.
    enum class page_transition_direction { forward, backward };
    inline constexpr std::chrono::milliseconds page_transition_duration { 250 };
    using page_transition_easing = float (*)(float) noexcept;
    // 길이 곡선이다. easing은 [0, 1] → [0, 1]이다. 길이가 0 이하면 전환이 없다.
    struct page_transition_timing
    {
        std::chrono::milliseconds duration { page_transition_duration };
        page_transition_easing easing { ease_in_out };
    };
    // 스프링 곡선이다. 진행이 0에서 1로 간다. velocity는 진행 / 초다 (끌다 놓은 속도 ÷ 요소의 폭).
    struct page_transition_spring
    {
        spring_config config { spring_smooth };
        float velocity { 0.0f };
    };
    using page_transition_curve = std::variant<page_transition_timing, page_transition_spring>;
    struct page_transition_style
    {
        page_transition_effect effect { page_transition_effect::slide };
        page_transition_axis axis { page_transition_axis::horizontal };
        page_transition_direction direction { page_transition_direction::forward };
        page_transition_curve curve { page_transition_timing {} };
    };
    // 도는 전환이다. 앱 상태다 (`transition`·`spring`과 같다).
    struct page_transition
    {
        // 떠나는 화면이다. 비면 전환이 없다 (언제 물어도 끝).
        std::shared_ptr<const ui_tree> prior {};
        std::chrono::steady_clock::time_point started {};
        page_transition_style style {};
    };
    // `reduce_motion`(`window_metrics::reduce_motion`)이 참이면 prior를 버린 값이다.
    [[nodiscard]] page_transition start_page_transition(
        std::shared_ptr<const ui_tree> prior, const page_transition_style& style, std::chrono::steady_clock::time_point now, bool reduce_motion);
    // [0, 1]이다 (결정 6). 시작 전이면 0, 끝났거나 prior가 없으면 1이다.
    [[nodiscard]] float page_transition_progress(const page_transition& value, std::chrono::steady_clock::time_point now) noexcept;
    [[nodiscard]] bool page_transition_finished(const page_transition& value, std::chrono::steady_clock::time_point now) noexcept;
    // 끝나는 시각이다 (prior가 없으면 nullopt). 앱이 `next_tick`에 싣는다 (결정 2).
    [[nodiscard]] std::optional<std::chrono::steady_clock::time_point> page_transition_end(const page_transition& value) noexcept;
    // `transition_next_update`와 같은 계약이다. 요소의 `next_update`가 쓴다.
    [[nodiscard]] std::optional<std::chrono::steady_clock::time_point> page_transition_next_update(
        const page_transition& value, std::chrono::steady_clock::time_point now) noexcept;
}
```

`spring.h` 끝에는 `[[nodiscard]] inline std::chrono::steady_clock::time_point spring_rest_time(const spring& value, std::chrono::milliseconds limit = std::chrono::seconds { 10 }) noexcept`를 더한다. `started`부터 `transition_frame` 간격으로 재어 처음 끝난 시각을 답하고, `limit` 안에 끝나지 않으면 `started + limit`이다.

`include/luil/ui/page_transition_element.h`다.

```cpp
namespace luil {
    struct page_transition_config
    {
        // 요소 id의 owner다 (`{ page_transition, owner }`, 덮개는 `{ page_transition_cover, owner }`).
        std::u8string owner {};
        page_transition transition {};
    };

    // 새 화면(content)을 담고, 전환이 도는 동안 이전 화면을 시각만으로 함께 그린다.
    //  - 이전 tree는 자식이 아니다. 색인·hit·초점·접근 tree에 없다.
    //  - prior가 있는 동안 마지막 자식으로 투명한 덮개(hit_opaque)를 둔다.
    class page_transition_element final : public ui_element
    {
    public:
        page_transition_element(page_transition_config config, std::unique_ptr<ui_element> content);
        void arrange(const arrange_context& context) override;
        void draw(draw_context& context, const interaction_snapshot& interaction) const override;
        [[nodiscard]] std::optional<size_f> preferred_size(const measure_context& context, float available_width) const override;
        [[nodiscard]] std::optional<std::chrono::steady_clock::time_point> next_update(const update_context& context, const interaction_snapshot& interaction) const override;
    };
}
```

앱은 이렇게 쓴다(데스크톱 데모의 모양). 이동 메시지에서 `page_`가 아직 옛 값일 때 지난 frame의 본문 자리(`content_slot_`)와 배율로 떠나는 화면 `prior`를 `build_page`로 따로 짓고 `arrange`한 뒤 넘기고, 그다음 `page_`를 바꾼다. `make_frame`은 늘 감싼다(prior가 비면 새 화면만 그리는 껍질). `next_tick`은 `page_transition_end`를 견주고 `tick`은 끝났으면 놓는다.

```cpp
page_motion_ = luil::start_page_transition(std::make_shared<const luil::ui_tree>(std::move(prior)), page_style_, now, metrics_.reduce_motion);
shell->add_flexible(std::make_unique<luil::page_transition_element>(luil::page_transition_config { u8"page", page_motion_ }, build_page(w, h, scale)));
```

## 규칙

**효과.** p는 `page_transition_progress`다. 이전 화면을 먼저, 새 화면을 위에 그린다.

| 효과 | forward | backward |
| --- | --- | --- |
| `slide` | 새 화면이 끝 가장자리(가로는 오른쪽, 세로는 아래)에서 `(1 - p)·폭`만큼 떨어져 들어오고 이전 화면이 `p·폭`만큼 시작 쪽으로 나간다 | 쪽이 반대다 |
| `fade` | p < 0.5에서 이전 화면 알파 `1 - 2p`, 뒤 절반에 새 화면 알파 `2p - 1`이다. 두 화면이 반투명으로 겹치지 않는다 | 같다 |
| `zoom` | `fade`의 알파에 이전 화면 1 → 1.04배, 새 화면 0.94 → 1배를 얹는다 | 이전 1 → 0.94배, 새 1.04 → 1배 |

- 배율은 요소 bounds의 가운데가 기준이다. 밀기 거리는 기기 픽셀로 반올림해 글이 반 픽셀에 걸려 번지지 않게 한다. 나간 거리만 반올림하고 들어오는 쪽은 그 나머지라 두 화면 사이에 틈이 없다. 옅어짐·확대는 화면 하나를 한 층(`saveLayerAlphaf`)으로 옅게 그려 겹친 자식이 따로 비치지 않는다.
- 요소는 `clip_children`이 참이다. 밀리는 화면이 칸 밖으로 새지 않고, frozen_col 선례대로 그리기·hit·`visible_bounds`·접근 좌표가 같은 상자를 따른다([frozen-columns-design.md](frozen-columns-design.md)).

**이전 tree.**

- 앱이 지은 독립 tree다. root를 요소가 설 자리와 **같은 크기·같은 배율**(물리 픽셀)로 배치한다. 원점은 달라도 된다. 요소가 root의 왼쪽 위를 자기 bounds의 왼쪽 위에 맞춰 옮긴다. tooltip처럼 배율 1로 짓고 키워 그리면 글이 번지므로 그렇게 하지 않는다.
- 넘기는 tree에는 전환 요소를 넣지 않는다. 넣으면 안의 전환이 `draw_context::now`로 따로 돈다. modal·시트·토스트처럼 root에 겹치는 것도 넣지 않는다. 화면 본문만이다.
- 요소는 `prior->root()->draw`를 빈 snapshot(`interaction_snapshot {}`)으로 부른다. hover·누름·caret·초점 테·tooltip이 없다(`draw_focus_ring`은 `focus_visible`이 거짓이면 돌아간다). 이전 tree의 `next_update`는 합치지 않는다. tooltip은 내용의 예고를 합치지만(ui_tree.cpp 519줄) 떠나는 화면의 도는 표시는 전환 frame에 그려질 뿐이다.
- 넘기는 순간은 페이지를 바꾸는 메시지를 처리할 때 한 번이다. 놓는 순간은 `tick`에서 `page_transition_finished`가 참일 때, 새 전환이 덮을 때(결정 4), 움직임 줄이기가 켜질 때다. 놓기 전까지 이전 화면의 그림·글 배치 cache가 산다.
- `shared_ptr<const ui_tree>`라 logic thread가 짓고 UI thread가 읽기만 한다. tooltip 내용과 같은 규칙이다.

**곡선.** 길이는 `easing(clamp((now - started) / duration, 0, 1))`이고 끝은 `started + duration`이다. 스프링은 `spring { 0, 1, started, config, velocity }`를 `spring_value`로 묻고 끝은 `spring_rest_time`이다. 허용치는 0.001을 넘지 않게 쓰고 진행은 [0, 1]로 자른다(결정 6). 두 곡선 모두 시작 전이면 0이다. 움직이지 않는 곡선은 결정 7을 따른다. `started`는 앱이 적으므로, 그 뒤 새 화면의 배치와 첫 그리기가 길면 첫 그림이 이미 진행 중간이다. 한계로 둔다. 데모 셸은 본문을 지은 직후에 적는다.

**입력과 초점.**

- prior가 있는 동안(시각과 무관하게) 요소는 마지막 자식으로 덮개를 담는다. 덮개는 칠하지 않는 `hit_opaque` 판이다(scrim은 진하기 0이어도 막는다는 [modal_host_element.h](../include/luil/ui/modal_host_element.h) 29~31줄 선례). 누름·요소의 hover·끌어 놓기가 덮개에서 멈춘다. 커서 자동 숨김도 hit 검사로 멈춘다(`cursor_idle_hide_at`, [ui_tree.cpp](../src/ui/ui_tree.cpp) 696~709줄). hover 영역(`hover_region_target`)은 덮개 아래에서도 들고 난다. `hover_regions_at`(같은 파일 687~694줄)이 hit 없이 보이는 자리만 보기 때문이다. 전환이 도는 짧은 동안 메뉴 막대 같은 영역이 들 수 있고, modal 아래 등 전환 밖의 동작까지 바뀌므로 규칙을 고치지 않고 한계로 둔다. `drop_hit_test`는 virtual이 아니고 자식부터 걷기 때문에(ui_element.cpp 617~641줄) `hit_test` 재정의가 아니라 자식으로 둔다. `hit_test`는 시각을 받지 않아 요소가 끝을 스스로 알 수 없다. 입력이 풀리는 것은 앱이 prior 없는 tree를 낼 때다. 그래서 끝 시각을 앱에 알리는 길이 필요하다(결정 2).
- 키는 막지 않는다. 키는 자리와 무관하고 controller가 새 tree의 초점 자리에 보낸다. Tab은 새 화면으로 들어간다.
- 초점은 새 tree에만 선다. controller가 받는 것은 발행한 tree 하나이고(`set_tree`, [ui_interaction.cpp](../src/ui/ui_interaction.cpp) 168~172줄) 사라진 자리의 초점은 `update_focus`가 거둔다. controller의 `prior_tree_`([ui_interaction.h](../include/luil/ui/ui_interaction.h) 904줄)는 닫힌 popup 누름 판정 전용이라 이 전환과 무관하다. **controller를 고치지 않는다.**
- 새 화면 안에 키보드 초점이 있는 채 밀기·확대가 돌면 초점 테와 IME 후보 창은 최종 자리에 먼저 선다(결정 1). 전환이 끝나 tree가 바뀌면 `set_tree`가 hover를 다시 판정해 포인터 아래 자리가 곧 선다.

**접근성(Win32 UIA).**

- 새 화면은 시작 frame부터 접근 tree에 서고 이전 화면은 어느 frame에도 없다. 요소와 덮개는 역할 `none`이라 접혀, 새 화면이 부모 아래 바로 읽힌다.
- 새 화면 알림 API는 두지 않는다. 자식 목록이 바뀌면 `diff_access_snapshots`가 부모의 structure 변화를 내고([accessibility.cpp](../src/ui/accessibility.cpp) 437~443줄) UIA가 StructureChanged를 쏜다([uia_provider.cpp](../src/win32/uia_provider.cpp) 589~599줄). 제목을 읽히려는 앱은 새 화면의 머리글로 `focus_request`를 싣는다([색 고르기](color-picker-design.md) 결정 3의 길).
- UIA 좌표는 최종 bounds다. Invoke 같은 패턴은 포인터가 아니라 덮개에 막히지 않는다.

**배율·크기·회전.** 그릴 때 이전 root의 크기가 요소 bounds의 크기와 0.5 물리 픽셀 넘게 다르면(창 크기 바뀜·배율 바뀜·기기 회전) 새 화면만 그리고 예고를 멈춘다(결정 5). 두 손가락 회전([rotate-gesture-design.md](rotate-gesture-design.md))은 확대 보기 내용이 `canvas.rotate`로 그리는 일이라 이 요소와 닿지 않는다.

**테마·고대비.** 요소와 덮개는 제 색이 없다. 이전 tree는 지금 문맥의 팔레트로 그리므로 도중에 테마나 고대비가 바뀌면 이전 화면도 새 색이다. layered presentation에서 옅어짐의 반투명 픽셀은 그 아래 바탕과 합성된다. 바탕 알파가 0인 창의 규칙은 그대로다([layered-presentation-design.md](layered-presentation-design.md)).

**움직임 줄이기.** [reduce-motion-design.md](reduce-motion-design.md)의 규칙을 따른다.

- `start_page_transition`은 `reduce_motion`이 참이면 prior를 버린다. 짓는 비용까지 아끼려는 앱은 먼저 `window_metrics::reduce_motion`을 보고 이전 화면을 짓지 않는다. 옅어짐으로 바꾸지 않는다. `motion_duration`이 모든 전환을 0으로 두는 규칙과 같다.
- 도는 중에 켜지면 요소가 `draw_context::reduce_motion`을 읽어 `transition_*`·`spring_*`를 부르기 전에 끝으로 보고 새 화면만 그린다. `update_context::reduce_motion`이면 예고도 없다. 앱은 metrics를 받으면 전환을 놓는다(사이드바 선례, demo_main.cpp 433~438줄).

**기본 문구.** 없다. 요소와 덮개는 이름이 없어 `src/ui/default_text.*`에 더할 것이 없다.

## 결정

- **G1-state.** 앱이 이전 화면을 따로 지은 tree로 한 번 넘기고 전환 요소가 시각만으로 두 화면을 그린다. 도는 동안 앱이 tree를 다시 짓지 않고([transition.h](../include/luil/ui/transition.h) 9~16줄), 독립 tree를 그리는 모양은 `tooltip_config::content`와 같다.
- **G1-curve.** 곡선 칸은 길이(+ easing) 또는 `spring_config`를 받는다. 끌다 놓은 속도를 잇는 전환은 스프링이, 정한 시간에 끝나는 전환은 길이가 맞는다.

**1. 새 화면도 움직이는가.** 두 화면이 함께 움직인다(위 표). 새 화면을 제자리에 두고 이전 화면만 움직이면 새 화면이 들어오는 밀기를 못 하고 옅어짐에서 두 화면이 겹쳐 비친다. 그림이 최종 자리와 어긋나므로 도는 동안 포인터 입력을 막고, 새 화면 안 키보드 초점의 테는 먼저 제자리에 선다.

**2. 끝을 앱이 아는 길.** `page_transition_end`가 두 곡선 모두 시각 하나를 답하고, 스프링의 끝은 `spring.h`의 `spring_rest_time`이 잰다. 앱은 `next_tick`에 시각 하나를 싣고 `tick` 한 번에 놓아, 스프링이어도 frame마다 tree를 다시 짓지 않는다. 끝 판정의 척도는 줄기만 하므로([spring-design.md](spring-design.md)) 처음 끝난 frame이 하나로 정해진다. 10초 상한에서 평가는 많아야 625번이다.

**3. 이전 tree 그리기.** 매 frame `prior->root()->draw`를 부른다. 배율·팔레트·고대비가 지금 문맥을 따르고, 상태가 없어 시각만의 함수 규칙이 그대로다. 그림으로 굳히면 const `draw` 안에 mutable cache가 서고 테마·배율이 바뀔 때 다시 굳혀야 한다. 전환 동안 그리기가 두 배라 무거운 화면은 CPU 렌더러와 큰 창에서 frame이 늦을 수 있다.

**4. 도는 중에 또 바뀔 때.** 끊고 새 전환을 시작한다. 앱은 들어오던 화면을 독립 tree로 다시 지어 새 prior로 넘기고 `started`는 지금이며 옛 prior는 놓는다. 늘 두 화면이고 규칙이 하나다. 반쯤 들어온 화면은 제자리로 한 번 튄 뒤 나간다.

**5. 도중에 크기·배율이 바뀔 때.** 요소가 이전 root와 자기 크기가 다르면 새 화면만 그린다. 앱 코드 없이 창 끌기·배율 바뀜·기기 회전 도중 옛 크기 그림이 남지 않는다. 전환이 한 번에 끝나 보이고, 포인터 입력은 앱이 prior를 놓을 때까지 막힌다. 데모는 metrics 메시지에서 prior도 놓아 입력을 바로 푼다.

**6. 스프링 진행 규칙.** 허용치를 0.001 이하로 쓰고 진행을 [0, 1]로 자른다. 기본 허용치 0.01이면 마지막 1%가 한 번에 붙고(1280픽셀 밀기에서 13픽셀), ζ가 1보다 작으면 밀기가 넘쳐 가장자리에 바탕 띠가 보인다([spring.h](../include/luil/ui/spring.h) 20~22줄이 0~1 값에 권하는 값이다). ζ < 1 곡선은 넘침이 잘려 끝에서 잠깐 멈춘 듯 보이고, 앱이 준 더 큰 허용치는 쓰이지 않는다.

**7. 움직이지 않는 곡선.** 길이 0 이하이거나 쓸 수 없는 스프링(`response` 0 이하 등)이면 `start_page_transition`이 `reduce_motion`처럼 prior를 버린다. 언제 물어도 끝인 전환이 앱의 첫 `tick`까지 덮개로 입력을 막지 않는다. 빈 easing은 `ease_in_out`으로, 유한하지 않은 진행은 끝(1)으로 본다.

## 플랫폼

### Win32

고칠 플랫폼 파일이 없다. 요소의 `next_update`를 [application_window_repaint.cpp](../src/win32/application_window_repaint.cpp)의 `arm_update_timer`가 받고, 움직임 줄이기는 [system_appearance_win32.cpp](../src/win32/system_appearance_win32.cpp)의 `read_reduce_motion`이 이미 채운다. `win32_window.cpp`·`window_surface.cpp`·`surface_input.cpp`를 고치지 않는다. `draw_frame`([frame_state.cpp](../src/host/frame_state.cpp) 107~115줄)도 그대로라 검사기는 지금 tree만 본다. WebView2와 네이티브 자식 표면은 표면 좌표의 구멍과 창으로 서서 함께 움직이지 않는다. 그런 화면은 전환하지 않는다.

### Android

같은 Skia 코드이고 Java 소스는 0줄이다. 예고는 [android_app.cpp](../src/android/android_app.cpp) 1838~1839줄이 받고, `reduce_motion`은 1774·1838줄이 채운다. 뒤로 가기는 `ui_frame::back`([ui_frame.h](../include/luil/app/ui_frame.h))이 내는 메시지에서 앱이 backward 전환을 시작한다. 손가락을 따라가는 예측형 뒤로 가기는 `OnBackAnimationCallback` 인터페이스 구현이 필요해 unsupported다. Android에는 접근성 계층이 없어 위 접근성 규칙은 Win32에만 해당한다.

## 다른 기능과의 관계

- **검사기.** `draw_frame`의 overlay 호출은 지금의 tree에만 둔다([검사기](inspector-design.md)). 이전 화면은 요소가 그리므로 검사기가 보지 않고, 도는 중에 `inspect_at`은 덮개를 답한다.
- **안내 풍선과 modal.** root에 겹치는 것이라 이전 tree에 넣지 않는다. 화면이 바뀌면 앱이 닫는다(데모가 popup을 닫는 자리와 같다). [안내 풍선](teaching-tip-design.md)의 나타남은 이 요소를 쓰지 않는다.
- **오른쪽에서 왼쪽으로 쓰는 앱.** 밀기에서는 앱이 forward·backward를 바꿔 넣어 같은 쪽을 얻는다. 확대는 바꾸지 않는다.

## 확인

- `tests/page_transition_tests.cpp`(`luil_core_tests`): 두 곡선의 진행·끝·예고, 프리셋의 진행이 [0, 1]인지, `reduce_motion`과 움직이지 않는 곡선이 prior를 버리는지. 그림은 `raster_frame::draw`([raster_probe.h](../tests/raster_probe.h) 39줄)에 고정 시각을 주어 글 없는 색 판 두 장으로 본다. 이전 tree의 id가 색인·초점·접근 tree에 없는지, prior가 있는 동안 덮개가 포인터와 놓기를 막는지도 잠근다.
- `tests/spring_tests.cpp`: `spring_rest_time`이 `spring_finished`와 맞고 끝나지 않는 config에서 상한을 답하는지.
- `tests/uia_provider_tests.cpp`(`luil_tests`): 전환 중인 tree의 UIA 자식이 새 화면 것뿐인지.
- `tests/mobile_demo_page_tests.cpp`: 기기 페이지의 전환 스위치와 상태 label.
- 데모는 상태를 label `page-transition-state`로 그려 UIA가 되읽는다. 데스크톱 데모의 label은 검사기 페이지에 있어, 도는 중은 다른 페이지에서 검사기 페이지로 들어가며 읽는다. 모바일 데모의 label은 기기 페이지에 있다. 도는 동안 tree를 다시 짓지 않아 시작 frame의 "도는 중"이 끝 tick까지 남는다. 데스크톱은 보기 메뉴의 "페이지 전환" 라디오와 `--page-transition=none|slide|fade|zoom|spring`으로 고르고, `--page-transition-ms=`(스프링이면 `response`)로 길이를 늘려 도는 중을 읽는다.

## 범위 밖

- 공유 요소(Hero) 짝짓기와 사각형 보간.
- popup·보조 창 표면의 전환. 주 tree 안의 요소만이다.
- 끄는 동안 진행을 손가락이 정하는 뒤로 가기. 놓은 뒤는 스프링 `velocity`로 된다. Android의 예측형 뒤로 가기는 Java가 필요하다.
- WebView·네이티브 자식 표면이 든 화면의 전환.
- 앱이 주는 효과 함수(사용자 정의 그리기). `page_transition_effect` 끝에 값을 더하는 길로 자란다.

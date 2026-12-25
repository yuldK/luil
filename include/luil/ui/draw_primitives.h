#pragma once

#include "luil/text/font_style.h"
#include "luil/theme/ui_style.h"
#include "luil/ui/layout_metrics.h"
#include "luil/ui/ui_element.h"

// 대체 typeface는 소유권을 함께 건네므로 `sk_sp`의 정의가 필요하다.
// (전방 선언으로 끝나던 `SkTypeface`와 달리 값으로 담긴다.)
#include "include/core/SkRefCnt.h"

#include <chrono>
#include <string>
#include <string_view>
#include <vector>

class SkFont;
class SkPaint;
class SkTypeface;

namespace luil {
    enum class text_elide;

    // element 구현들이 공유하는 Skia 그리기 조각이다.
    // canvas 상태를 저장·복원하지 않으므로 호출자가 paint를 소유한다.
    [[nodiscard]] SkPaint solid_paint(ui_color color);

    // Skia로 가는 모든 글은 이 관문을 지난다.
    // 잘못된 UTF-8을 Skia에 넘기면 `SkFont::countText`가 -1을 돌려주고 그 값이
    // `AutoSTArray::reset`의 `SkASSERT(count >= 0)`에 걸려 **프로세스가 죽는다**.
    // 밖에서 오는 글(프로세스 출력·경로·설정 파일·클립보드)은
    // 언제든 깨질 수 있으므로 근본 원인을 고쳐도 관문은 남긴다.
    //
    // 온전한 글이면 `text`를 그대로 돌려주고 `storage`를 건드리지 않는다.
    //  - 위반이 없으면 할당도 복사도 없다.
    [[nodiscard]] std::u8string_view drawable_text(std::u8string_view text, std::u8string& storage);

    // 고른 글꼴에 없는 글자를 대신 그릴 typeface를 찾는다.
    // `Cascadia Code`에는 한글이 없고 어느 코드 글꼴에도 이모지가 없다.
    // 대체가 없으면 그 자리는 빈 네모가 된다.
    //
    // 해석은 platform이 하고 presentation은 이 interface만 안다.
    // 앱 상태가 아니라 OS 자원 cache라 단일 소유 규칙
    // 밖이다 (`win32_fonts`의 registry와 같은 성격이다).
    struct font_fallback
    {
        font_fallback() = default;
        font_fallback(const font_fallback&) = delete;
        font_fallback(font_fallback&&) = delete;
        font_fallback& operator=(const font_fallback&) = delete;
        font_fallback& operator=(font_fallback&&) = delete;
        virtual ~font_fallback() = default;

        // 찾지 못하면 nullptr다.
        // 그리기와 입력 thread가 함께 부르므로 구현은 thread-safe해야 한다.
        //
        // **소유권을 함께 건넨다.** 날 포인터를 돌려주면 부르는 쪽이 쓰는 동안
        // 그 typeface가 살아 있다는 것을 **해석기의 cache가 절대 놓지 않는다**는
        // 사실에만 기대게 된다 — 그래서 cache에 상한도 무효화도 둘 수 없었다
        // (글꼴이 설치·삭제되면 낡은 답이 그대로 남는다). `sk_sp`를 돌려주면
        // 그 의존이 사라져 해석기가 자기 cache를 자유롭게 비울 수 있다.
        [[nodiscard]] virtual sk_sp<SkTypeface> for_codepoint(char32_t codepoint) const = 0;

        // 굵기·기울임을 맞춰 고른 대체 typeface다 — 굵은 글 속 한글이 Bold 대체 face로 그려진다.
        //  - 기본은 모양 없이 찾는다(`for_codepoint`). 모양을 아는 해석기(글꼴 등록부)가 덮어쓴다.
        //  - 찾은 face가 모양을 다 내지 못하면 덧칠·눕힘은 그리는 쪽이 건다.
        //  - 몸통은 .cpp에 둔다. 이 header는 `SkTypeface`를 전방 선언만 해서 여기서 `sk_sp`를 돌려줄 수 없다.
        [[nodiscard]] virtual sk_sp<SkTypeface> for_styled_codepoint(char32_t codepoint, font_style style) const;
    };

    // platform이 시작할 때 한 번 등록하고 끝날 때 nullptr로 되돌린다.
    // 등록하지 않으면 대체 없이 기본 typeface로만 그린다.
    //  - test가 이 경로다.
    void set_font_fallback(const font_fallback* fallback) noexcept;
    // 지금 등록된 대체 해석기다. 없으면 nullptr다. 잠시 바꾼 해석기를 되돌릴 때 쓴다 (`scoped_registry_font_fallback`).
    [[nodiscard]] const font_fallback* installed_font_fallback() noexcept;

    // 글자를 그리는 방식이다.
    // `grayscale`은 회색조 anti-alias, `subpixel_lcd`는 LCD 서브픽셀(ClearType 계열)이다.
    // 어느 쪽이든 글리프는 픽셀 격자에 스냅하지 않고 소수 자리에 놓는다 —
    // 분수 배율(125%·150%)에서 자간이 뭉치고 caret과 어긋나는 것을 막는다.
    enum class text_render_quality
    {
        grayscale,
        subpixel_lcd,
    };

    // platform이 시작할 때와 OS 설정이 바뀔 때 OS의 글꼴 다듬기 설정을 읽어 정한다.
    // 정하지 않으면 회색조다 — LCD 서브픽셀은 표면의 픽셀 배치를 알아야 해서
    // 렌더러가 그 정보를 준 표면에서만 실제로 켜진다.
    //  - 앱이 정책(`set_text_render_policy`)을 `follow_system` 밖으로 정했으면 이 값은 저장만 되고 그리기는 정책을
    //    따른다. 정책을 `follow_system`으로 되돌리면 마지막으로 읽은 이 값이 다시 선다.
    void set_text_render_quality(text_render_quality quality) noexcept;

    // 앱이 정하는 글자 그리기 품질의 정책이다 (docs/text-render-policy-design.md).
    enum class text_render_policy
    {
        // platform이 읽은 OS 설정을 따른다 (기본).
        follow_system,
        // OS 설정과 무관하게 회색조다 — 화면 캡처, 반투명 합성, 회전·확대, 모양이 늘 같아야 하는 제품.
        grayscale,
        // OS 설정과 무관하게 LCD 서브픽셀을 청한다. 픽셀 배치를 모르는 표면(투명 합성, WebView 구멍이 있는 frame,
        // 끌기 그림자)은 지금처럼 회색조로 낮아진다.
        subpixel_lcd,
    };

    // 앱이 시작할 때 한 번 정한다. platform이 OS 설정을 다시 읽어도(`WM_SETTINGCHANGE`) 이 정책이 앞선다.
    //  - 소수 위치 글리프 배치(픽셀 격자에 스냅하지 않음)는 정책과 무관하다 — 자간과 caret 자리가 같다.
    //  - 바뀌어 그리는 품질이 달라지면 글 배치 cache를 비운다.
    void set_text_render_policy(text_render_policy policy) noexcept;
    [[nodiscard]] text_render_policy text_render_policy_mode() noexcept;
    // 지금 글자를 그리는 품질이다. 정책이 `follow_system`이면 platform이 읽은 값, 아니면 정책의 값이다.
    [[nodiscard]] text_render_quality effective_text_render_quality() noexcept;

    // 한 줄 도우미(`draw_text`·`measure_text`)가 글 안의 줄바꿈을 다루는 방식이다 (`single_line_break`).
    // 도우미에 문맥 인자가 없어 그리기 품질처럼 프로세스에 하나다. host가 frame의 외양을 옮길 때마다
    // frame의 스타일(`ui_style::text`, 없으면 내장 스타일)에서 정한다. 정하지 않으면 `space`다 — test가 이 경로다.
    //  - 그리기와 측정이 같은 값을 읽어 폭과 그림이 맞는다. 배치는 그리기 전에 서므로 값을 바꾼 첫 frame의
    //    tree는 앞 값으로 잰 폭을 들 수 있고, 다음 배치부터 새 값이다.
    void set_single_line_break(single_line_break mode) noexcept;
    [[nodiscard]] single_line_break single_line_break_mode() noexcept;

    // `font`가 그리는 굵기·기울임이다. face의 굵기(가변 글꼴은 `wght` 축 자리)에 덧칠·눕힘을 더해 읽는다.
    //  - 대체 글꼴을 고를 때 바탕 글꼴의 모양을 잇는 데 쓴다. 덧칠한 글은 Bold로 읽는다.
    [[nodiscard]] font_style font_style_of(const SkFont& font);

    // `font`의 face를 `style`로 바꾼다 (docs/font-style-design.md). 크기·품질 같은 나머지 설정은 그대로 둔다.
    // 직접 `SkFont`를 짓는 element가 굵기를 거는 길이다 — `make_text_font`도 이 함수로 굵기를 건다.
    //  - 시스템 가족과 등록한 앱 가족(`register_font_family`)은 그 굵기의 face를 찾는다. 가변 글꼴은 `wght` 축으로
    //    clone한다. 그래도 모자라면 덧칠·눕힘으로 메운다 (`synthetic_bold_threshold`).
    //  - 기본 모양(regular·upright)은 face를 그대로 둔다. 앞서 걸린 덧칠·눕힘은 지운다.
    void apply_font_style(SkFont& font, font_style style);

    // 이어 그릴 한 조각이다.
    // `typeface`가 nullptr이면 기본 글꼴 그대로다.
    struct text_run
    {
        std::u8string_view text {};
        // nullptr이면 기본 글꼴이다.
        // 대체 typeface는 **run이 소유한다** — 그리는 동안 해석기가 cache를
        // 비워도 이 run은 자기 것을 들고 있다.
        sk_sp<SkTypeface> typeface {};
    };

    // 기본 typeface에 **없는 글자만** 대체 typeface로 갈라낸다.
    //
    // 규칙은 하나다: 기본 글꼴이 그릴 수 있으면 기본 글꼴이다.
    // 그래서 한글 뒤의 영문이 다시 원래 글꼴로 돌아오고, 코드 글꼴에서 공백이 고정폭을 유지한다.
    //
    // 측정과 그리기가 **이 함수 하나를** 함께 써야 caret 자리와 글자가 어긋나지 않는다.
    // 경계를 test가 직접 확인할 수 있도록 노출한다.
    [[nodiscard]] std::vector<text_run> split_text_runs(std::u8string_view text, const SkFont& font);

    // 한 줄 글을 baseline `y`에 그린다. 글 안의 줄바꿈은 `set_single_line_break`의 값을 따른다
    // (`measure_text`도 같은 값으로 잰다).
    //  - 탭 멈춤은 `text`의 처음에서 센다. 한 줄을 조각으로 나눠 그을 때 탭이 든 조각을 그대로 넘기면 자리가 어긋난다
    //    (`measure_text`의 설명).
    void draw_text(SkCanvas& canvas, std::u8string_view text, float x, float y, const SkFont& font, const SkPaint& paint);

    // `with_alpha`는 theme/ui_theme.h로 옮겼다 — 팔레트 합성이 같은 함수로 tone을 얹는다.

    // hover·눌림 배경을 그린다.
    // 상태 판정(눌림 > hover)과 색 역할 선택이 한곳이라 element마다 어긋나지 않는다.
    // 비활성이면 아무것도 그리지 않고, radius는 논리 픽셀이다 (0이면 직각).
    // 반투명 색이라 기존 배경 위에 겹쳐 칠한다 — 배경을 대체하지 않는다.
    void draw_hover_fill(draw_context& context, const rect_f& box, const ui_element_id& id, const interaction_snapshot& interaction, bool enabled = true, float radius = 0.0f);

    // 한 줄 글의 폭이다.
    //  - 탭의 폭은 글의 처음에서 세는 탭 멈춤에 달려, 조각마다 잰 폭의 합은 이은 글의 폭과 다를 수 있다. 조각의 자리는
    //    줄 처음부터 그 조각 앞까지를 이어 잰 값으로 잡고, 조각 안의 탭에서는 다시 나눠 긋는다. 색만 나눌 때는
    //    `make_text_layout`으로 줄 전체를 배치해 `draw_text_layout`의 구간을 긋는다.
    [[nodiscard]] float measure_text(std::u8string_view text, const SkFont& font);

    // `max_width` 안에 들어가도록 뒤를 잘라 `…`를 붙인 문자열이다.
    // `…`조차 들어가지 않으면 빈 값이다.
    // 자르는 위치는 UTF-8 문자 경계다.
    [[nodiscard]] std::u8string elide_text(std::u8string_view text, float max_width, const SkFont& font);

    // 경로처럼 끝이 중요한 글은 앞뒤를 남기고 가운데를 줄인다.
    [[nodiscard]] std::u8string elide_text_middle(std::u8string_view text, float max_width, const SkFont& font);

    // 끝만 남기고 앞을 줄인다: "…ments\\report.txt". 긴 경로에서 파일 이름이 가장 중요할 때다.
    // 자르는 위치는 글자소 경계다. `…`조차 들어가지 않으면 빈 값이다.
    [[nodiscard]] std::u8string elide_text_start(std::u8string_view text, float max_width, const SkFont& font);

    // `max_width` 안에서 잘라 그린다.
    // 좁은 창에서 글자가 옆 UI를 침범하지 않게 하는 공통 경로다.
    // 반환값은 실제로 그린 폭이다.
    float draw_text_within(SkCanvas& canvas, std::u8string_view text, float x, float y, float max_width, const SkFont& font, const SkPaint& paint);
    // 줄이는 쪽을 고른다 (`text_elide`: 끝·가운데·앞). 넘치지 않으면 그대로 그린다.
    float draw_text_within(SkCanvas& canvas, std::u8string_view text, float x, float y, float max_width, const SkFont& font, const SkPaint& paint, text_elide elide);
    // `max_width` 안에 들도록 `elide` 쪽을 줄인 글이다 (`elide_text`·`elide_text_middle`·`elide_text_start`).
    [[nodiscard]] std::u8string elide_text_as(std::u8string_view text, float max_width, const SkFont& font, text_elide elide);

    // `area` 위쪽 경계에서 아래로 옅어지는 그림자다.
    // 스크롤된 내용이 상단 막대 아래로 지나간다는 것을 보여 준다.
    // 셰이더 없이 알파를 낮춘 띠를 쌓는다.
    void draw_downward_shadow(SkCanvas& canvas, const rect_f& area, ui_color color, float strength);
    // 상자 **안에** 드는 둥근 테다. 획의 중심을 반 획 안으로 들여, 획 전체가 상자 안의 물리 픽셀을 덮는다.
    //  - 가운데에 그린 1 px 획은 상자 가장자리의 두 픽셀에 반씩 번져 배율 1·1.25·1.5에서 흐린 두 줄이 되고,
    //    반은 상자 밖(이웃 요소의 자리)에 떨어진다. panel·info bar와 같은 규칙을 입력 칸·toast·group·tooltip이 함께 쓴다.
    //  - `radius`는 상자의 바깥 반지름이다. 안쪽으로 든 획의 반지름은 그만큼 줄인다 (0 아래로는 가지 않는다).
    //  - `width`는 물리 픽셀 획 두께다 (보통 `scale`, 초점 오류 테는 `2 * scale`).
    void draw_inset_border(SkCanvas& canvas, const rect_f& box, float radius, float width, ui_color color);

    // `area` 아래쪽 경계에서 위로 옅어지는 그림자다.
    // 흘린 내용이 바닥 아래로 더 이어진다는 것을 보여 준다 — `draw_downward_shadow`의 짝이다.
    void draw_upward_shadow(SkCanvas& canvas, const rect_f& area, ui_color color, float strength);

    // 둥근 사각형 `box` 바깥으로 드리우는 그림자다 (dialog·카드가 바탕에서 떠 있음을 말한다).
    // 바깥으로 넓힌 둥근 사각형을 옅은 알파로 겹쳐 쌓아 가장자리로 갈수록 진해지고, 아래로 조금
    // 밀어 빛이 위에서 오는 것처럼 보인다. 셰이더 없이 그린다. 색은 `content_shadow`다.
    //  - `radius`는 상자의 모서리 반지름이다 (`box`와 같은 물리 픽셀).
    //  - `strength`는 가장자리에 닿는 진하기의 대략값이다 (0~1). 0 이하면 아무것도 그리지 않는다.
    //  - 바깥에 그릴 자리가 있을 때만 뜻이 있다. 표면(창·popup)의 가장자리에 붙은 상자에서는 잘린다.
    //  - 고대비에서는 아무것도 그리지 않는다 (알파를 섞지 않는다). 그림자로만 경계를 말하던 상자는 테두리를 긋는다.
    void draw_surface_shadow(draw_context& context, const rect_f& box, float radius, float strength);

    // 가장자리 그림자가 다 짙어지기까지 흘리는 거리다 (논리 픽셀).
    inline constexpr float scroll_edge_fade_distance { 24.0f };

    // 끝에서 `distance`(논리 픽셀)만큼 떨어진 가장자리 그림자의 짙기다 [0, 1].
    // 반 픽셀 안쪽은 0, `scroll_edge_fade_distance`부터 1이고 그 사이는 smoothstep으로 오른다.
    // 흘리기 시작한 순간 그림자가 툭 켜지지 않게 한다. 그림자를 손으로 그리는 앱(가로 띠 등)도 같은 곡선을 쓴다.
    [[nodiscard]] float scroll_edge_strength(float distance) noexcept;

    // 흘리는 창의 위·아래 가장자리를 그린다 (`scroll_edges`의 규칙).
    // 흘린 내용이 위로 지나갔으면(`scroll_offset > 0`) 위에, 아래에 더 있으면
    // (`scroll_offset < maximum_scroll`) 아래에 그림자를 드리운다. 짙기는 끝에서 떨어진 거리를 따라
    // `scroll_edge_strength`로 오른다. 구분선은 설정이 켠 쪽에 늘 긋는다.
    // 값은 전부 논리 픽셀이고 `box`는 물리 픽셀이다 (element의 bounds).
    //  - 고대비에서는 그림자 대신 그림자가 설 쪽의 가장자리에 `divider` 선을 긋는다.
    //  - `scroll_area_element`·`list_element`가 부르고, 자기 창을 손으로 지은 앱도 같은 함수로
    //    같은 그림을 얻는다.
    void draw_scroll_edges(draw_context& context, const rect_f& box, float scroll_offset, float maximum_scroll, const scroll_edges& edges);

    // 고른 행의 표시다 — 행 안쪽의 둥근 옅은 채움과 왼쪽 가장자리의 키 컬러 표식이다.
    // 목록·가상 목록의 행과 앱이 지은 행이 같은 함수를 써야 한 화면의 고름이 한 모양이다.
    //  - 채움은 `accent_soft`의 낮은 알파라 위의 글이 읽히고, 표식은 고대비 팔레트가 옅은 바탕을
    //    접어도 어느 행인지 남긴다.
    //  - 안쪽으로 조금 들여 그린다. 진행 막대나 hover 채움이 같은 행에 겹쳐도 각각의 경계가 남는다.
    void draw_row_selection(draw_context& context, const rect_f& box);

    // 행의 hover·눌림 채움이다. 놓을 자리 표시는 이것을 쓰지 않는다 (행 전체다).
    void draw_row_fill(draw_context& context, const rect_f& box, const SkPaint& paint, row_fill_shape shape);

    // target 중앙에 글리프 하나를 그린다.
    // 글리프가 없으면 아무것도 그리지 않는다.
    void draw_centered_glyph(SkCanvas& canvas, char32_t codepoint, const rect_f& target, const SkFont& font, const SkPaint& paint);

    // 진행 표시 글리프가 한 바퀴 도는 데 걸리는 시간이다.
    // 정지 글리프는 "멈췄다"로 읽혀 작업이 살아 있다는 것을 전하지 못한다.
    inline constexpr std::chrono::milliseconds spinner_period { 1000 };

    // `target` 중앙을 축으로 글리프를 돌려 그린다.
    // 윤곽선이 있는 글리프는 글꼴의 가로 진행 폭과 위아래 메트릭이 정한 칸의 중심을 축에 맞춘다.
    // 각도는 `now`만의 함수라 어느 frame에 그려도 위상이 같다.
    //  - caret 깜빡임과 같은 규칙이다.
    void draw_spinning_glyph(SkCanvas& canvas, char32_t codepoint, const rect_f& target, const SkFont& font, const SkPaint& paint, std::chrono::steady_clock::time_point now);

    // 지금 시각의 회전 각도(도)다.
    // [0, 360)이며 test가 위상을 확인한다.
    [[nodiscard]] float spinner_angle(std::chrono::steady_clock::time_point now) noexcept;

    // target_height 안에서 세로 중앙 정렬된 텍스트 baseline을 돌려준다.
    [[nodiscard]] float centered_text_baseline(const SkFont& font, float target_height);

}

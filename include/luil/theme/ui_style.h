#pragma once

#include "luil/text/font_style.h"
#include "luil/text/line_break.h"
#include "luil/theme/ui_theme.h"

#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace luil {
    // 여러 줄 글의 줄 나눔 정책이다 (`text::line_break_policy`). 같은 형을 두 이름공간에서 쓸 수 있다.
    using line_break_policy = text::line_break_policy;

    // 컴포넌트 글의 굵기다 (`ui_metrics::font_weights`, docs/font-style-design.md).
    // 글자 크기처럼 config에 자리가 없는 글의 굵기를 앱이 한 번에 정한다. JSON에서는 `metrics.fontWeights`이고
    // 값은 이름이다 (`regular`·`semibold`·`extraBold` 같은 것).
    //  - 측정과 그리기가 같은 값을 읽는다. 굵은 face는 대개 넓어서, 측정이 다른 굵기로 재면 글이 말줄임된다.
    //  - 필드 이름에 `small`을 쓰지 않는다. Windows 헤더(rpcndr.h)가 그 낱말을 `char`로 바꾼다.
    struct ui_font_weights
    {
        // 본문 글자(`body_font_size`)다 — 목록 행·메뉴·탭·드롭다운·체크 라벨·표 칸·toast.
        font_weight body_text { font_weight::regular };
        // 작은 글자(`small_font_size`)다 — 머리행 제목·tooltip·끌기 ghost.
        font_weight small_text { font_weight::regular };
        // 글 단추(`text_button`)의 이름이다.
        font_weight button_text { font_weight::regular };
        // 고른 탭의 이름이다. 고르지 않은 탭은 `body_text`다.
        //  - 탭의 자리는 이름 폭으로 정하지 않아 굵기를 바꿔도 탭이 들썩이지 않는다. 좁은 탭에서는 이름이 먼저 줄어든다.
        font_weight selected_tab { font_weight::regular };
        // 선택지 묶음(`choice_group_element`)에서 고른 칸의 이름이다. 칸 폭은 이 굵기와 `body_text` 중 넓은 쪽으로 잰다 —
        // 고른 칸이 바뀌어도 칸이 들썩이지 않는다.
        font_weight selected_choice { font_weight::semibold };
        // 제목이다 — dialog·app bar·caption 줄·묶음 틀의 제목.
        font_weight title { font_weight::regular };

        [[nodiscard]] bool operator==(const ui_font_weights&) const noexcept = default;
    };

    // 최소 누름 자리와 손가락으로 쓰는 크기를 가르는 플랫폼이다. 내장 컨트롤 크기는 어느 플랫폼에서나 같다.
    enum class control_platform
    {
        desktop,
        ios,
        android,
    };

    // 이 빌드가 도는 플랫폼이다.
    [[nodiscard]] constexpr control_platform current_control_platform() noexcept
    {
#if defined(__ANDROID__)
        return control_platform::android;
#elif defined(__APPLE__)
        // core는 플랫폼 SDK의 헤더를 들이지 않으므로 컴파일러에게 대상 OS를 묻는다.
    #if __is_target_os(ios)
        return control_platform::ios;
    #else
        return control_platform::desktop;
    #endif
#else
        return control_platform::desktop;
#endif
    }

    // 컨트롤의 크기다 (`ui_metrics::controls`, docs/theme-preset-design.md의 "컨트롤 크기"). 값은 논리 픽셀이다.
    //  - 칸의 기본값은 데스크톱 크기이고 요소 헤더의 공개 상수(`text_button_height` 같은 것)와 같다. 어느 플랫폼에서나
    //    같은 값이라 라이브러리를 올리는 것만으로 기존 화면의 배치가 달라지지 않는다.
    //  - 모바일은 누름 자리만 플랫폼의 값으로 넓힌다 (`min_hit_size`). 손가락에 맞는 높이는 앱이 `touch_control_sizes`나
    //    손가락용 모양 세트(`touch`)로 고른다.
    //  - 글이 서는 줄의 높이(`control_height`·`choice_height`·`row_height`·`header_height`·`menu_item_height`)는 시스템 글자
    //    배율을 따라 커진다 (`scaled_control_height`). 그림인 칸은 그대로이고 줄의 가운데 선다.
    //  - 앱이 config로 준 크기는 언제나 이 값보다 앞선다.
    struct ui_control_sizes
    {
        // 글자 단추·드롭다운·분리 단추·메뉴 막대·색 고르기와 명령표의 입력 칸이다.
        float control_height { 28.0f };
        // 선택 묶음의 칸이다.
        float choice_height { 26.0f };
        // 체크·라디오 줄과 breadcrumb, 목록 머리다.
        float row_height { 24.0f };
        // 묶음 머리와 표 머리다.
        float header_height { 28.0f };
        float menu_item_height { 26.0f };
        float slider_row_height { 20.0f };
        // 체크 상자와 라디오 고리의 한 변이다.
        float check_size { 14.0f };
        float switch_width { 30.0f };
        float switch_height { 16.0f };
        // 슬라이더 손잡이의 지름이다.
        float knob_size { 12.0f };
        // 입력 칸 안의 지우기 단추와 스핀 단추 기둥이다.
        float input_clear_size { 18.0f };
        float input_spin_width { 14.0f };
        float tab_close_size { 18.0f };
        // 목록과 표의 펼침 삼각형이 서는 칸이다.
        float expander_width { 16.0f };
        float accent_swatch_size { 32.0f };
        float accent_swatch_gap { 8.0f };
        // 최소 누름 자리다 (`ui_tree::hit_test`). 비면 플랫폼의 기본(`default_min_hit_size`)이고, 0이면 넓히지 않는다.
        std::optional<float> min_hit_size {};

        [[nodiscard]] bool operator==(const ui_control_sizes&) const noexcept = default;
    };

    // 플랫폼이 권하는 누름 자리의 한 변이다. 포인터로 겨누는 데스크톱은 0(넓히지 않음)이다.
    [[nodiscard]] constexpr float default_min_hit_size(const control_platform platform) noexcept
    {
        switch (platform)
        {
        case control_platform::ios:
            return 44.0f;
        case control_platform::android:
            return 48.0f;
        case control_platform::desktop:
            break;
        }
        return 0.0f;
    }

    // 손가락으로 쓰는 크기다. 줄의 높이는 `minimum_height`이고, 표시 부분은 그 줄에 어울리게 키운 값이다.
    // 터치에 맞는 값은 이 함수 한 곳에만 둔다.
    [[nodiscard]] constexpr ui_control_sizes touch_control_sizes(const float minimum_height) noexcept
    {
        return {
            .control_height = minimum_height,
            .choice_height = minimum_height,
            .row_height = minimum_height,
            .header_height = minimum_height,
            .menu_item_height = minimum_height,
            .slider_row_height = minimum_height,
            .check_size = 22.0f,
            .switch_width = 48.0f,
            .switch_height = 28.0f,
            .knob_size = 22.0f,
            .input_clear_size = 32.0f,
            .input_spin_width = 32.0f,
            .tab_close_size = 28.0f,
            .expander_width = 28.0f,
            .accent_swatch_size = 40.0f,
            .accent_swatch_gap = 8.0f,
        };
    }

    // 이 플랫폼에서 손가락으로 쓰는 크기다. 앱이 스타일의 `metrics.controls`에 넣어 고른다.
    //  - 줄의 높이는 플랫폼의 최소 누름 자리(iOS 44, Android 48)다.
    //  - 데스크톱의 터치 화면에는 플랫폼이 정한 값이 없으므로, 줄의 높이와 최소 누름 자리를 모두 44로 준다.
    //  - 스타일 JSON의 `metrics.controls.base`가 `touch`면 이 값이 바탕이다.
    [[nodiscard]] constexpr ui_control_sizes touch_control_sizes(const control_platform platform = current_control_platform()) noexcept
    {
        if (const float platform_size { default_min_hit_size(platform) }; platform_size > 0.0f)
            return touch_control_sizes(platform_size);

        constexpr float desktop_touch_size { 44.0f };
        ui_control_sizes sizes { touch_control_sizes(desktop_touch_size) };
        sizes.min_hit_size = desktop_touch_size;
        return sizes;
    }

    // 데스크톱 크기 한 벌이다. 손가락용 스타일을 고른 앱이 일부 화면만 마우스로 쓰는 크기로 되돌릴 때 부른다.
    //  - 최소 누름 자리는 비어 있어 플랫폼의 기본을 지킨다. 그것까지 끄려면 `min_hit_size`에 0을 준다.
    [[nodiscard]] constexpr ui_control_sizes desktop_control_sizes() noexcept
    {
        return {};
    }

    // 크기를 정하지 않은 앱이 받는 내장 기본이다. `desktop_control_sizes`는 데스크톱 크기 한 벌의 이름이고, 두 값은 어느
    // 플랫폼에서나 같다.
    [[nodiscard]] constexpr ui_control_sizes default_control_sizes() noexcept
    {
        return desktop_control_sizes();
    }

    // 이 크기로 배치한 tree가 지키는 최소 누름 자리다 (논리 픽셀). 0이면 넓히지 않는다.
    [[nodiscard]] constexpr float min_hit_size_of(const ui_control_sizes& sizes, const control_platform platform = current_control_platform()) noexcept
    {
        const float size { sizes.min_hit_size.value_or(default_min_hit_size(platform)) };
        return size > 0.0f ? size : 0.0f;
    }

    // 라이브러리가 그리기 안에 박아 두었던 논리 픽셀 치수다.
    // element config에 이미 열린 값(`label_config::font_size`·`button_config::corner_radius`
    // 같은 것)은 앱이 element마다 정하므로 여기 담지 않는다 — 여기 담는 것은 config에
    // 자리가 없어 앱이 손댈 수 없던 값들이다.
    //  - 입력 칸의 글자 크기는 앱이 config로 준다 (`text_input_config::font_size`). 칸의 높이를 앱이 정하므로 스타일만
    //    바뀌었을 때 글이 칸을 넘치지 않게 한다.
    struct ui_metrics
    {
        // 목록 행·메뉴·탭·버튼·드롭다운·체크 라벨의 본문 글자다.
        float body_font_size { 12.0f };
        // 머리행 제목·tooltip·끌기 ghost의 작은 글자다.
        float small_font_size { 11.0f };
        // 버튼·입력칸·메뉴 항목·hover 채움의 모서리다.
        float control_corner_radius { 3.0f };
        // 고른 행의 채움·그룹 틀의 모서리다.
        float row_corner_radius { 4.0f };
        // 컴포넌트 글의 굵기다. JSON에서 빠져도 된다 — 빠진 칸은 이 기본값이다.
        ui_font_weights font_weights {};
        // 컨트롤의 크기다. JSON(`metrics.controls`)에서 빠진 칸은 내장 기본(`default_control_sizes`)이다.
        ui_control_sizes controls { default_control_sizes() };

        [[nodiscard]] bool operator==(const ui_metrics&) const noexcept = default;
    };

    // 팔레트의 역할 하나를 이름으로 가리킨다.
    // 컴포넌트 스타일이 "어느 역할로 칠할지"를 값으로 고르는 자리다 — 색 자체가 아니라 역할이라 테마 전환과
    // 고대비가 그대로 따라온다. 선택자(`std::function`)와 달리 비교되고 JSON에 적힌다.
    //  - 바탕으로 칠할 만한 역할만 둔다. 글자·선 역할은 그 자리의 뜻이 정해져 있어 고를 일이 없다.
    enum class palette_role
    {
        window_background,
        surface_background,
        input_background,
        tooltip_background,
        notice_background,
        caption_background,
        button_hover_background,
        accent_soft,
    };

    // 역할이 그 팔레트에서 갖는 색이다.
    [[nodiscard]] ui_color palette_color(const ui_color_palette& palette, palette_role role) noexcept;

    // 탭 막대를 어떤 모양으로 그리는가다.
    enum class tab_bar_variant
    {
        // 선택된 탭 바탕 + 아래 강조선이다 (처음부터의 모양).
        underline,
        // 선택된 탭을 아래 내용 영역과 한 판으로 잇는다. 위 모서리는 둥글고 아래 끝은 바깥으로 휜다.
        connected,
        // 탭을 세로 칸막이로 맞붙인다. 선택된 칸은 위 강조선을 긋고 내용 바탕으로 아래가 열린다.
        flat,
    };

    // 탭의 닫기 단추를 언제 보이는가다. 숨어도 자리는 지켜 이름이 들썩이지 않는다.
    enum class tab_close_visibility
    {
        always,
        // 선택된 탭과 포인터가 올라간 탭에서만 보인다.
        selected_or_hovered,
    };

    // 탭 상태 표시(`tab_indicator`)를 어디에 두는가다.
    enum class tab_indicator_placement
    {
        // 아이콘의 오른쪽 아래 모서리다. 진행 중이면 아이콘을 감싸는 호다.
        icon_corner,
        // 닫기 단추 자리다. 포인터를 단추에 올리거나 초점이 가면 닫기 단추로 바뀐다.
        close_slot,
    };

    // 자기 창을 갖는 popup(메뉴·목록·떠 있는 판)의 모서리다 (`ui_popup::corner`).
    //  - 둥근 모서리는 OS가 창을 잘라 내는 것이다 (Windows 11의 DWM). 그것을 못 하는 OS·환경(Windows 10 이하,
    //    원격 데스크톱)에서는 모두 직각으로 물러서고 처음부터의 모양(창 그림자 + 1px 선)이다.
    //  - 고른 모서리의 실제 반지름은 `popup_corner_radius`가 답한다 (luil/app/ui_popup.h).
    enum class popup_corner
    {
        // 이 OS가 popup에 쓰는 모양이다. Windows 11은 메뉴·tooltip처럼 작게 둥글다.
        system,
        round,
        round_small,
        // 직각이다. 꼬리 달린 말풍선처럼 모양을 직접 그리는 popup이 고른다.
        square,
    };

    // popup의 앱 스타일이다 (`ui_style::popup`). popup마다 적지 않으면 이 값이다.
    struct popup_style
    {
        popup_corner corner { popup_corner::system };

        [[nodiscard]] bool operator==(const popup_style&) const noexcept = default;
    };

    // 탭 막대의 앱 스타일이다 (`ui_style::tab_bar`).
    //  - 막대마다 config에 적지 않고 앱이 한 번 정하면 그 앱의 모든 탭 막대가 같은 모양이다. 한 막대만 달라야
    //    하면 `tab_bar_config::style`이 통째로 덮는다.
    //  - 값은 enum과 역할뿐이다 — 비교되고 JSON(`assets/style.json`의 `tabBar`)에 적힌다.
    struct tab_bar_style
    {
        tab_bar_variant variant { tab_bar_variant::underline };
        tab_close_visibility close_visibility { tab_close_visibility::always };
        tab_indicator_placement indicator_placement { tab_indicator_placement::icon_corner };
        // 이어지는 두 모양(`connected`·`flat`)의 막대 바탕과 선택된 탭 바탕이다.
        //  - 선택된 탭 바탕은 막대 아래 내용 영역과 같은 역할이어야 한 판으로 이어 보인다.
        //  - 두 역할이 같은 색이 되면(고대비는 창 바탕과 표면이 같다) 선택된 탭에 테를 둘러 선택을 남긴다.
        //  - `underline`은 막대 바탕을 칠하지 않는다 (처음부터의 모양).
        palette_role bar_background { palette_role::window_background };
        palette_role selected_background { palette_role::surface_background };

        [[nodiscard]] bool operator==(const tab_bar_style&) const noexcept = default;
    };

    // 옅은 채움으로 깔리는 트랙(슬라이더의 빈 쪽, 진행 막대, 선택 묶음의 바닥)에 테를 두르는가다.
    //  - 트랙의 채움(`input_background`)은 바탕과 거의 같은 색이라, 기본은 테를 둘러 빈 트랙의 자리를 보인다.
    //  - 고대비는 이 값을 보지 않고 언제나 테를 두른다. 고대비의 트랙 채움은 창 바탕색이라 테가 없으면 트랙이 사라진다.
    enum class track_outline
    {
        // 컨트롤 테두리 색(`control_border`)의 가는 테다. 비활성 슬라이더와 선택 묶음은 비활성 글자색이다.
        control_border,
        // 테 없이 옅은 채움만 둔다. 트랙이 옅게 묻히는 만큼 값은 채움·손잡이·고른 칸이 말한다.
        none,
    };

    // 슬라이더의 앱 스타일이다 (`ui_style::slider`, JSON `slider`). 한 막대만 달라야 하면 `slider_config::outline`이 덮는다.
    struct slider_style
    {
        // 손잡이 오른쪽 빈 트랙의 테다. 채운 쪽에는 어느 값에서도 테가 없다.
        track_outline outline { track_outline::control_border };

        [[nodiscard]] bool operator==(const slider_style&) const noexcept = default;
    };

    // 진행 막대의 앱 스타일이다 (`ui_style::progress`, JSON `progress`). 한 막대만 달라야 하면 `progress_config::outline`이 덮는다.
    struct progress_style
    {
        // 트랙 전체의 테다. 채움은 테 위에 덮인다.
        track_outline outline { track_outline::control_border };

        [[nodiscard]] bool operator==(const progress_style&) const noexcept = default;
    };

    // 선택 묶음에서 고른 칸의 판에 긋는 가장자리의 색이다. 굵기와 자리는 어느 값이나 같다.
    //  - 비활성 칸은 어느 값이든 `divider`의 그림이다. 또렷한 테가 누를 수 있는 칸처럼 보이게 하지 않는다.
    //  - 고대비에서는 팔레트가 그 역할에 준 색을 그대로 쓴다. `divider`와 `control_border`는 고대비에서 같은 색이다.
    enum class segment_edge
    {
        // 옅은 구분선(`divider`)이다.
        divider,
        // 컨트롤 테두리 색(`control_border`)이다. 고른 판이 트랙에서 더 또렷이 갈린다.
        control_border,
        // 강조색(`accent`)이다. 키보드 초점 고리와 비슷해 보일 수 있다.
        accent,
    };

    // 선택 묶음(`choice_style::toggle`)의 앱 스타일이다 (`ui_style::choice_group`, JSON `choiceGroup`). 한 묶음만 달라야 하면
    // `choice_group_config`의 같은 이름 칸이 덮는다.
    //  - 라디오 꼴에는 트랙도 판도 없어 쓰이지 않는다.
    struct choice_group_style
    {
        // 칸들이 앉는 트랙의 테다.
        track_outline outline { track_outline::control_border };
        // 고른 칸의 판 가장자리다. 기본은 옅은 구분선이고, 고른 칸을 더 또렷이 하려면 `control_border`를 고른다.
        //  - 판의 채움은 이 값이 아니라 색 테마의 `thumb_background`가 정한다.
        segment_edge selected_edge { segment_edge::divider };

        [[nodiscard]] bool operator==(const choice_group_style&) const noexcept = default;
    };

    // 한 줄 도우미(`draw_text`·`measure_text`)가 글 안의 줄바꿈을 어떻게 다루는가다.
    // 라벨·버튼·표 칸처럼 baseline 하나를 받고 폭 하나를 돌려주는 자리에 여러 줄 글(프로세스 출력·커밋 제목·
    // 붙여 넣은 값)이 오면, 전에는 shaping 구성이 줄을 아래로 내려 칸을 벗어나고 끈 구성은 .notdef 네모를
    // 그려 두 구성이 서로 다른 그림을 냈다. 어느 값이든 **두 구성이 같은 그림과 폭**을 낸다.
    //  - 줄바꿈 하나는 CR, LF, 또는 CRLF 짝(한 번으로 센다)이다.
    //  - 여러 줄을 offset과 함께 다루는 자리(`make_text_layout`·텍스트 입력·문서 보기)는 이 값을 보지 않는다.
    enum class single_line_break
    {
        // 줄바꿈마다 공백 하나로 그리고 잰다 (기본). 한 줄 칸이 무너지지 않는다.
        space,
        // 줄바꿈마다 보이는 되돌림 표시(U+21B5 "↵")로 그린다. 줄바꿈이 있다는 사실 자체가 내용인 로그·값 보기의 자리다.
        symbol,
        // 문단마다 첫 줄 아래로 한 줄씩 내려 그리고(글꼴의 줄 간격만큼), 가장 넓은 줄의 폭을 잰다.
        //  - 도우미는 높이를 알려 주지 않는다. 줄 수만큼 높은 칸은 부르는 쪽이 마련해야 하고, 그렇지 않으면
        //    아래 줄이 이웃을 덮는다.
        paragraphs,
    };

    // 글의 앱 스타일이다 (`ui_style::text`). 앱은 구조체 값으로 여러 줄 정책을 지정할 수 있다.
    struct text_style
    {
        // 한 줄 도우미의 줄바꿈 처리다 (JSON `text.lineBreak`).
        //  - host가 그리는 표면의 스타일(그 tree의 것, `ui_frame::style`, 내장의 차례)에서 읽어 한 줄 도우미에
        //    건다(`set_single_line_break`). 도우미에는 문맥 인자가 없어 배치 문맥으로는 닿지 않는다.
        single_line_break line_break { single_line_break::space };
        // 여러 줄 글이 config에 정책을 적지 않았을 때의 정책이다 (docs/wrap-policy-key-design.md).
        //  - label·markdown·여러 줄 칸·`text_block_style`의 `line_break`가 비면 이 값이다. 배치·측정은
        //    `measure_context::style`로, 그리기에서 접는 길은 `draw_context::wrap_policy`로 받는다.
        //  - config에 적은 값이 이것보다 앞선다. 한 칸만 어절로 두려면 그 칸에 적는다.
        line_break_policy wrap_policy { line_break_policy::hangul_words };

        [[nodiscard]] bool operator==(const text_style&) const noexcept = default;
    };

    // 앱이 정하는 스타일이다 — 두 테마의 중립 색, accent tone, 고를 수 있는 강조색, 치수.
    // **고른** 키 컬러(accent)와 테마 선호는 여기 없다. 그 둘은 사용자 설정(`appearance_settings`)이고,
    // 이것은 **앱의 것**이라 계층이 다르다: 설정이 바뀌어도 스타일은 그대로다.
    //
    // 내장값은 assets/style.json에서 빌드 시점에 만들어진다 (`default_ui_style`).
    // 앱은 (1) 자기 JSON으로 내장값을 바꿔치거나(LUIL_STYLE), (2) 실행 시점에 값을 세워
    // `ui_frame::style`로 싣는다. 둘 다 같은 자리로 온다.
    struct ui_style
    {
        neutral_color_palette dark {};
        neutral_color_palette light {};
        accent_tones tones {};
        ui_metrics metrics {};
        // 컴포넌트 스타일이다. 컴포넌트마다 한 칸이고, 그 컴포넌트가 그리기에서 읽는다
        // (`arrange_context::app_style`). 막대 config의 `style`이 비어 있으면 이 값이다.
        tab_bar_style tab_bar {};
        // popup 창의 모양이다. popup은 tree가 아니라 host가 만드는 창이라 배치 문맥이 아니라 host가 읽는다.
        // 차례는 그리기와 같다 (그 popup tree의 스타일, `ui_frame::style`).
        popup_style popup {};
        // 글의 스타일이다. 한 줄 도우미의 줄바꿈 처리(`line_break`)는 host가 그리는 표면의 스타일에서 읽고,
        // 여러 줄 글의 정책(`wrap_policy`)은 배치 문맥(`arrange_context::style`)과 그리기 문맥(`draw_context::wrap_policy`)으로 닿는다.
        text_style text {};
        // 슬라이더, 진행 막대, 선택 묶음의 모양이다. `tab_bar`처럼 배치에서 읽고 config의 칸이 덮는다.
        slider_style slider {};
        progress_style progress {};
        choice_group_style choice_group {};
        // 이 색 테마가 고르게 하는 강조색이다. 비우면 카탈로그(`accent_catalog`)를 따른다.
        //  - 고른 id는 `accent_for(style, id)`가 이 목록에서 찾는다. 더하고 빼는 것은 `add_accent`·`remove_accent`다.
        accent_list accents {};

        // 테마의 중립 색이다.
        // 고대비는 중립 색을 쓰지 않으므로 dark를 돌려준다 — 부르는 쪽이 고대비를
        // 먼저 걸러야 하고(`color_palette_for`가 그렇게 한다), 여기서는 답이 비지 않는다.
        [[nodiscard]] const neutral_color_palette& neutral_for(color_theme theme) const noexcept;

        [[nodiscard]] bool operator==(const ui_style&) const noexcept = default;
    };

    // 색 테마다. `ui_style`에서 색을 정하는 칸만 모은 값이라, 모양은 그대로 두고 색만 갈아 끼울 수 있다.
    //  - 고대비는 이 값을 쓰지 않는다 (`color_palette_for`).
    struct ui_color_scheme
    {
        neutral_color_palette dark {};
        neutral_color_palette light {};
        accent_tones tones {};
        // 이 색 테마의 강조색 목록과 사다리다 (`ui_style::accents`).
        accent_list accents {};

        [[nodiscard]] bool operator==(const ui_color_scheme&) const noexcept = default;
    };

    // 모양 세트다. `ui_style`에서 글자·모서리·컨트롤 크기와 컴포넌트 모양을 정하는 칸만 모은 값이다.
    //  - 색을 담지 않으므로 어느 색 테마와도 합쳐지고, 고대비에서도 그대로 쓰인다.
    struct ui_shape_style
    {
        ui_metrics metrics {};
        tab_bar_style tab_bar {};
        popup_style popup {};
        text_style text {};
        slider_style slider {};
        progress_style progress {};
        choice_group_style choice_group {};

        [[nodiscard]] bool operator==(const ui_shape_style&) const noexcept = default;
    };

    // 따로 고른 색 테마와 모양 세트를 한 스타일로 합친다 (docs/theme-preset-design.md의 "형").
    //  - `compose_style(color_scheme_of(s), shape_style_of(s)) == s`가 언제나 참이다. `ui_style`에 칸을 더하면
    //    위 두 형 가운데 한쪽과 아래 세 함수에도 더한다.
    [[nodiscard]] ui_style compose_style(const ui_color_scheme& colors, const ui_shape_style& shape);
    // 스타일에서 색 테마만 떼어 낸 값이다.
    [[nodiscard]] ui_color_scheme color_scheme_of(const ui_style& style);
    // 스타일에서 모양 세트만 떼어 낸 값이다.
    [[nodiscard]] ui_shape_style shape_style_of(const ui_style& style);

    // --- 색 테마의 강조색 (docs/theme-preset-design.md의 "강조색") ---
    // 이 테마에서 고를 수 있는 강조색이다. 시스템 강조색은 넣지 않는다 (`system_accent`).
    //  - 자리는 그 값의 `accents`를 고치지 않는 동안 유효하다.
    [[nodiscard]] std::span<const accent_definition> accents_of(const ui_style& style) noexcept;
    [[nodiscard]] std::span<const accent_definition> accents_of(const ui_color_scheme& scheme) noexcept;

    // 고른 id가 이 테마에서 뜻하는 강조색이다. 팔레트, 강조색 견본, 테마 카드가 모두 이것으로 찾는다.
    //  - `system`은 시스템 강조색을 이 테마의 사다리로 지은 것이다. 나머지는 이 테마의 목록에서 찾는다.
    //  - 없거나 비었으면 테마의 기본 강조색, 그것도 없으면 라이브러리 기본 강조색이다. 앱에 저장된 id는 그대로 두므로
    //    그 색이 있는 테마로 돌아오면 고른 색이 다시 선다.
    [[nodiscard]] accent_definition accent_for(const ui_style& style, std::u8string_view id) noexcept;

    // 이 테마의 목록에 강조색을 더한다. 같은 id가 있으면 제자리에서 바꾼다. 카탈로그를 따르던 목록에는 카탈로그가 펼쳐진다.
    //  - 빈 id와 예약 id(`system_accent_id`)는 거절하고 `false`다.
    //  - 글이 읽히지 않는 색은 옮긴다. `soft`와 `emphasis_foreground`의 밝기만, 색 규칙을 넘는 가장 가까운 자리로 옮기고
    //    `accent`와 `hover`는 그대로 둔다. 잰 바탕은 부를 때의 중립 색과 tone이므로 그것을 먼저 채운다.
    //  - 게시한 스타일은 다른 thread가 읽는다. 제자리에서 고치지 말고 사본을 고쳐 새 포인터를 싣는다.
    bool add_accent(ui_style& style, const accent_key& accent);
    bool add_accent(ui_style& style, const accent_spec& accent);
    bool add_accent(ui_color_scheme& scheme, const accent_key& accent);
    bool add_accent(ui_color_scheme& scheme, const accent_spec& accent);
    // 목록에서 뺀다. 카탈로그 항목도 뺄 수 있다. 목록에 없는 id면 `false`다.
    bool remove_accent(ui_style& style, std::u8string_view id);
    bool remove_accent(ui_color_scheme& scheme, std::u8string_view id);

    // `style`에 앱의 강조색을 모두 더한 새 스타일이다. 목록은 테마마다 따로이므로, 어느 테마에서나 보일 색을 가진 앱은
    // 테마를 바꿀 때 이것으로 다시 싣는다. 색마다 그 테마의 사다리로 새로 짓는다.
    //  - `add_accent`가 거절하는 항목은 건너뛴다.
    [[nodiscard]] std::shared_ptr<const ui_style> with_accents(const ui_style& style, std::span<const accent_key> accents);

    // --- 색 규칙 (docs/theme-preset-design.md의 "색 규칙") ---
    // 글과 선이 읽히는지를 재는 규칙이다.
    enum class color_rule
    {
        // 링크와 강조 글자(`link_foreground`)다.
        link_text,
        // 옅은 강조 단추의 쉼과 hover, 켜진 토글 위의 글자(`accent_emphasis_foreground`)다.
        soft_button_text,
        soft_button_hover_text,
        active_toggle_text,
        // 입력 칸에서 고른 구간의 글자(`selection_foreground`)다.
        selection_text,
        // 키보드 초점 테(`focus_ring`)다.
        focus_ring,
        // 입력 칸의 자리 표시 글(`placeholder_foreground`)이다.
        placeholder_text,
        error_text,
        success_text,
        // 창 제목과 캡션 단추의 글리프(`caption.foreground`)다. 자리는 `color_rule_surface::caption`이다.
        caption_text,
        // 비활성 창의 같은 글(`caption.inactive_foreground`)이다. 흐린 글이라 기준이 활성보다 낮다.
        inactive_caption_text,
    };

    // 규칙을 잰 자리다. 단추나 입력 칸의 채움은 이 바탕 위에 얹는다.
    enum class color_rule_surface
    {
        window,
        surface,
        raised,
        caption,
    };

    // 규칙을 어긴 자리 하나다.
    struct color_scheme_issue
    {
        color_rule rule { color_rule::link_text };
        color_rule_surface surface { color_rule_surface::window };
        // `dark`나 `light`다.
        color_theme theme { color_theme::dark };
        // 어긴 강조색이다. 강조색과 무관한 규칙이면 비어 있다. 정적 수명이다.
        std::u8string_view accent_id {};
        // 잰 두 색이다. 알파를 바탕에 합성한 불투명 색이다.
        ui_color foreground { 0 };
        ui_color background { 0 };
        float contrast { 0.0f };
        float minimum { 0.0f };

        [[nodiscard]] bool operator==(const color_scheme_issue&) const noexcept = default;
    };

    // 이 색 테마가 어긴 색 규칙이다. 두 테마와 `accents_of`의 모든 강조색에 대고 잰다. 비었으면 모두 지킨 것이다.
    //  - 색을 고치지 않는다. 바탕과 글자는 앱의 정체성이라 라이브러리가 옮기지 않으므로, 색 테마를 짓는 앱은 자기
    //    시험에서 이 목록이 비었는지 본다.
    [[nodiscard]] std::vector<color_scheme_issue> color_scheme_issues(const ui_color_scheme& scheme);

    // --- 이름 붙은 프리셋 (docs/theme-preset-design.md의 "프리셋") ---
    // 목록에 서는 색 테마나 모양 세트 하나다.
    struct style_preset_info
    {
        // 소문자, 숫자, 붙임표만 쓴다.
        std::u8string id {};
        // 화면에 보일 이름과 설명이다. 내장 프리셋은 부를 때의 라이브러리 언어(`set_text_languages`)로 고른 글이고,
        // 앱이 등록한 것은 앱이 준 글 그대로다.
        std::u8string label {};
        std::u8string description {};
        // 라이브러리에 내장된 것이다. 등록할 때 준 값은 보지 않는다.
        bool built_in { false };

        [[nodiscard]] bool operator==(const style_preset_info&) const noexcept = default;
    };

    // 고를 수 있는 색 테마와 모양 세트다. 맨 앞은 언제나 내장 스타일을 가리키는 `default`이고, 내장 프리셋이 id 차례로,
    // 앱이 등록한 것이 등록 차례로 뒤를 잇는다.
    //  - 이 절의 함수는 어느 thread에서나 부를 수 있다.
    [[nodiscard]] std::vector<style_preset_info> color_schemes();
    [[nodiscard]] std::vector<style_preset_info> shape_styles();

    // id의 값이다. 모르는 id면 빈 포인터다. 저장된 설정이 낡은 것을 앱이 알 수 있게 기본으로 물러서지 않는다.
    //  - 값은 불변이고 공유 소유라, 등록을 거둔 뒤에도 쥐고 있는 쪽은 그대로 쓴다.
    [[nodiscard]] std::shared_ptr<const ui_color_scheme> find_color_scheme(std::u8string_view id);
    [[nodiscard]] std::shared_ptr<const ui_shape_style> find_shape_style(std::u8string_view id);

    // 한 id의 색과 모양을 합친 스타일이다. 한쪽만 있는 프리셋이면 다른 쪽은 `default`다. 모르는 id면 빈 포인터다.
    //  - 부를 때마다 새로 합친다. 고를 때 한 번 불러 그 포인터를 배치마다 넘긴다.
    [[nodiscard]] std::shared_ptr<const ui_style> style_preset(std::u8string_view id);
    // 따로 고른 색 테마와 모양 세트를 합친 스타일이다. 어느 한쪽이라도 모르는 id면 빈 포인터다.
    [[nodiscard]] std::shared_ptr<const ui_style> style_preset(std::u8string_view color_id, std::u8string_view shape_id);

    // 앱의 색 테마나 모양 세트를 목록에 더한다. 같은 id로 등록한 것이 있으면 제자리에서 바꾼다.
    //  - 내장 id(`default`와 두 목록의 프리셋)와 규칙에 맞지 않는 id는 거절하고 `false`다.
    //  - 색 테마가 자기 강조색 목록을 들었으면 글이 읽히지 않는 항목을 `add_accent`처럼 옮긴다. 중립 색은 고치지 않는다
    //    (`color_scheme_issues`).
    //  - 화면은 바뀌지 않는다. 새 스타일을 실은 tree를 게시할 때 바뀐다.
    bool register_color_scheme(style_preset_info info, ui_color_scheme scheme);
    bool register_shape_style(style_preset_info info, ui_shape_style shape);
    // 앱이 등록한 것을 거둔다. 그런 id가 없거나 내장 id면 `false`다.
    bool unregister_color_scheme(std::u8string_view id);
    bool unregister_shape_style(std::u8string_view id);

    // 빌드 시점에 내장된 스타일이다 (assets/style.json 또는 LUIL_STYLE이 가리킨 파일).
    [[nodiscard]] const ui_style& default_ui_style() noexcept;

    // 스타일의 중립 색 위에 키 컬러를 얹은 팔레트다.
    // 고대비는 스타일을 무시하고 기본 시스템 색(검정 바탕 fallback)으로 합성한다 —
    // 접근성 설정은 앱의 스타일보다 세다. 실제 시스템 색을 아는 platform은
    // `high_contrast_palette_for`를 쓴다.
    [[nodiscard]] ui_color_palette color_palette_for(const ui_style& style, color_theme theme, const accent_definition& accent) noexcept;
}

#pragma once

#include "luil/theme/appearance.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace luil {
    using ui_color = std::uint32_t;

    enum class color_theme
    {
        dark,
        // 밝은 바탕이다.
        // 설정의 선호나 OS 설정이 고른다.
        light,
        high_contrast,
    };

    [[nodiscard]] constexpr ui_color make_ui_color(const std::uint8_t red, const std::uint8_t green, const std::uint8_t blue, const std::uint8_t alpha = 255) noexcept
    {
        return static_cast<ui_color>(alpha) << 24U | static_cast<ui_color>(red) << 16U | static_cast<ui_color>(green) << 8U | static_cast<ui_color>(blue);
    }

    // 색의 알파만 바꾼다 (0~1, 범위 밖은 잘라 낸다).
    // 팔레트 합성이 accent 위에 tone을 얹는 자리이자 그리기가 역할색을 겹치는 자리다 —
    // 같은 함수라야 "합성이 만든 색"과 "그리기가 만든 색"이 같은 바이트다.
    [[nodiscard]] constexpr ui_color with_alpha(const ui_color color, const float alpha) noexcept
    {
        const float clamped { alpha < 0.0f ? 0.0f : (alpha > 1.0f ? 1.0f : alpha) };
        const auto value { static_cast<std::uint32_t>(clamped * 255.0f + 0.5f) };
        return (color & 0x00ffffffU) | (value << 24U);
    }

    // sRGB 상대 밝기다 (0=검정, 1=흰색). 알파는 보지 않는다.
    // 바탕이 어두운지 밝은지를 **색 자체로** 판정한다 — 앱이 세운 중립 팔레트는
    // "dark 테마"라는 이름과 무관하게 밝을 수 있어, 이름이 아니라 값이 답이어야 한다.
    [[nodiscard]] float relative_luminance(ui_color color) noexcept;
    // 그 바탕 위에는 밝은 글자가 맞는가다 (창 테두리·OS 그림의 명암을 고를 때).
    [[nodiscard]] bool is_dark_background(ui_color color) noexcept;

    struct caption_color_palette
    {
        ui_color background { 0 };
        ui_color foreground { 0 };
        ui_color button_hover_background { 0 };
        ui_color button_hover_foreground { 0 };
        ui_color close_button_hover_background { 0 };
        ui_color close_button_hover_foreground { 0 };
        // 창이 비활성일 때 제목과 글리프의 색이다 (`draw_context::window_active`). 중립 색에서 0으로 두면 합성이 짓는다.
        // `foreground`를 `background` 쪽으로 섞어 대비 4.5:1에 닿는 가장 흐린 색이고, 활성의 대비가 낮으면 흐려진 것이
        // 보이게 그 4분의 3까지(3:1 아래로는 아니다) 내려간다. 값을 적으면 그대로 쓴다.
        //  - 합성 없이 손으로 채운 팔레트에서 0이면 caption은 `disabled_foreground`로, 그것도 0이면 `foreground`로 그린다.
        ui_color inactive_foreground { 0 };

        [[nodiscard]] bool operator==(const caption_color_palette&) const noexcept = default;
    };

    // 키 컬러 하나가 한 테마에서 맡는 네 역할이다.
    // 값은 assets/accents.json에서 빌드 시점에 들어온다.
    struct accent_color_set
    {
        // 채움·테두리·상태 표시의 기본 색이다.
        ui_color accent { 0 };
        // 위 요소의 hover다.
        ui_color hover { 0 };
        // 낮은 알파로 겹치는 옅은 강조 바탕이다 (배지·토글 트랙·선택 행).
        ui_color soft { 0 };
        // 바탕 위 강조 글자다 (설정 행 제목·강조 버튼 라벨).
        ui_color emphasis_foreground { 0 };

        [[nodiscard]] bool operator==(const accent_color_set&) const noexcept = default;
    };

    // 고를 수 있는 키 컬러 하나다.
    // 문자열은 정적 수명이다. 카탈로그 항목은 생성 표를 가리키고, 실행 중에 더한 항목(`add_accent`)의 글은 프로세스가
    // 끝날 때까지 한 벌씩 보관된다.
    struct accent_definition
    {
        std::u8string_view id {};
        std::u8string_view label {};
        // 앱이 테마 밖에서 쓰는 대표색이다 (목록 파일, 미리 보기 그림 같은 것).
        //  - 라이브러리 화면은 읽지 않는다. 강조색 견본은 그리는 테마에 실제로 적용될 색(`for_theme(theme).accent`)이다.
        ui_color swatch { 0 };
        accent_color_set dark {};
        accent_color_set light {};

        [[nodiscard]] const accent_color_set& for_theme(color_theme theme) const noexcept;
        [[nodiscard]] bool operator==(const accent_definition&) const noexcept = default;
    };

    // 강조색 한 역할이 서는 자리다 (OKLCH). 색상(hue)은 키의 것이고 밝기를 고정한다.
    struct accent_ramp_step
    {
        // 0(검정)~1(흰색)이다.
        double lightness { 0.0 };
        // 채도의 상한이다. 키가 이보다 흐리면 흐린 대로 남는다.
        double max_chroma { 0.0 };

        [[nodiscard]] bool operator==(const accent_ramp_step&) const noexcept = default;
    };

    // 한 테마에서 네 역할이 서는 자리다.
    struct accent_ramp_tones
    {
        accent_ramp_step accent {};
        accent_ramp_step hover {};
        accent_ramp_step soft {};
        accent_ramp_step emphasis_foreground {};

        [[nodiscard]] bool operator==(const accent_ramp_tones&) const noexcept = default;
    };

    // 색 하나에서 두 테마의 네 역할을 짓는 밝기 사다리다. 색 테마마다 자기 바탕에 맞는 사다리를 둔다.
    //  - 기본값은 내장 카탈로그(assets/accents.json)를 OKLCH로 읽어 얻은 자리다. 이 사다리로 지은 색은 카탈로그
    //    항목들 곁에서 다른 규칙으로 만든 색처럼 보이지 않는다.
    struct accent_ramp
    {
        accent_ramp_tones dark {
            .accent = { 0.58, 0.12 },
            .hover = { 0.65, 0.12 },
            .soft = { 0.84, 0.09 },
            .emphasis_foreground = { 0.90, 0.06 },
        };
        accent_ramp_tones light {
            .accent = { 0.49, 0.14 },
            .hover = { 0.43, 0.14 },
            .soft = { 0.40, 0.14 },
            .emphasis_foreground = { 0.40, 0.14 },
        };

        [[nodiscard]] bool operator==(const accent_ramp&) const noexcept = default;
    };

    // 색 하나로 더하는 강조색이다. 네 역할은 그 테마의 사다리가 짓는다. `key`의 알파는 보지 않는다.
    struct accent_key
    {
        std::u8string id {};
        std::u8string label {};
        ui_color key { 0 };

        [[nodiscard]] bool operator==(const accent_key&) const noexcept = default;
    };

    // 네 역할을 손으로 맞춘 강조색이다. 사다리를 거치지 않는다. 색의 알파는 보지 않는다.
    struct accent_spec
    {
        std::u8string id {};
        std::u8string label {};
        accent_color_set dark {};
        accent_color_set light {};
        // 대표색이다 (`accent_definition::swatch`). 0이면 `dark.soft`다.
        ui_color swatch { 0 };

        [[nodiscard]] bool operator==(const accent_spec&) const noexcept = default;
    };

    // 강조색 목록을 짓는 값이다 (`make_accent_list`).
    struct accent_list_config
    {
        // `accent_id`가 비었거나 목록에 없을 때의 강조색이다. 비면 라이브러리 기본 강조색이다.
        std::u8string default_id {};
        // 카탈로그 항목을 이어받는가다.
        bool inherit { true };
        // 이 테마의 사다리다. 있으면 이어받은 항목도 색상과 흐린 정도만 남기고 이 사다리로 다시 짓는다.
        std::optional<accent_ramp> ramp {};
        // 이어받은 것에서 뺄 id다.
        std::vector<std::u8string> remove {};
        // 더하거나 같은 id를 바꿀 항목이다. 적은 차례로 끝에 서고, 이미 있는 id는 제자리에서 바뀐다.
        // 빈 id와 예약 id(`system_accent_id`)는 건너뛴다.
        std::vector<std::variant<accent_key, accent_spec>> items {};
    };

    // 한 색 테마가 고르게 하는 강조색 목록이다 (`ui_color_scheme::accents`). 기본 강조색의 id와 사다리를 함께 든다.
    //  - 불변 값이다. 복사는 공유 포인터 하나이고 비교는 내용으로 한다.
    //  - 기본 생성한 값은 카탈로그를 따른다. 색도 차례도 `accent_catalog()` 그대로다. 항목을 모두 뺀 목록은 이것과
    //    다르며 고를 색이 없다는 뜻이다.
    //  - 짓는 것은 `make_accent_list`, 실행 중에 고치는 것은 `add_accent`·`remove_accent`다 (ui_style.h).
    class accent_list
    {
    public:
        constexpr accent_list() noexcept = default;

        // 목록이다. 자리는 이 값이나 그 사본이 사는 동안 유효하다. 항목의 글은 정적 수명이다.
        [[nodiscard]] std::span<const accent_definition> items() const noexcept;
        // 이 테마의 기본 강조색이다. 비었으면 라이브러리 기본 강조색이다.
        [[nodiscard]] std::u8string_view default_id() const noexcept;
        // 이 테마의 사다리다. 없으면 빈 값이다.
        [[nodiscard]] std::optional<accent_ramp> ramp() const noexcept;

        [[nodiscard]] bool operator==(const accent_list& other) const noexcept;

    private:
        friend struct accent_list_access;

        struct contents;

        std::shared_ptr<const contents> contents_ {};
    };

    // 카탈로그, 사다리, 앱의 항목으로 목록을 짓는다.
    //  - 색을 대비에 맞춰 옮기지 않는다. 바탕을 모르기 때문이다. 어긴 색은 `color_scheme_issues`가 알리고, 보정까지
    //    받으려면 `add_accent`로 더한다 (ui_style.h).
    [[nodiscard]] accent_list make_accent_list(const accent_list_config& config);

    // 앱 설정이 모르는 id를 담고 있을 때 물러설 기본 키 컬러다.
    // default_accent_id는 LUIL_DEFAULT_ACCENT_ID로 구성하며 appearance.h가 제공한다.

    // 빌드 시점에 내장된 키 컬러 목록이다.
    // 순서는 JSON 그대로다.
    [[nodiscard]] std::span<const accent_definition> accent_catalog() noexcept;
    // id로 찾는다.
    // 없으면 기본 키 컬러다.
    //  - 저장된 값은 지우지 않는다.
    // 참조가 아니라 값이다 — 참조는 답의 수명을 정적 표에 묶는 계약이라,
    // 표 밖에서 합성되는 항목이 설 수 없다.
    //  - 카탈로그만 본다. 색 테마의 목록까지 보는 자리는 스타일을 받는 쪽을 쓴다 (ui_style.h).
    [[nodiscard]] accent_definition accent_for(std::u8string_view id) noexcept;
    // 목록에 그 id가 있는지다.
    // 설정을 읽을 때 경고를 남길지 판정한다.
    [[nodiscard]] bool accent_exists(std::u8string_view id) noexcept;
    // 키 컬러의 이름을 라이브러리 언어(`set_text_languages`)로 고른다. 카탈로그에 그 언어가 없으면 `label`이다.
    //  - 앱이 더한 항목은 앱이 준 `label` 그대로다. 카탈로그의 id를 자기 이름으로 바꾼 항목도 같다.
    //  - 프레임마다 견본 수만큼 부르므로 라이브러리 표에서 고른 언어를 잠금 없이 읽는다. 표에 없는 언어는 고르지 않는다.
    [[nodiscard]] std::u8string_view accent_label(const accent_definition& accent) noexcept;

    // 실행 시점 항목이 쓰는 예약 id다.
    // 정적 목록(assets/accents.json)은 이 id를 가질 수 없다 — 생성이 거른다.
    inline constexpr std::u8string_view system_accent_id { u8"system" };

    // OS가 알려 준 키 컬러 하나로 시스템 accent 항목을 합성한다.
    // 입력의 알파는 무시하고 역할은 전부 불투명이다.
    // `ramp`가 색 테마의 사다리다. 기본 사다리는 내장 표와 같은 자리라 정적 항목들 곁에 두어도 다른 규칙으로 만든
    // 색처럼 보이지 않는다.
    [[nodiscard]] accent_definition make_system_accent(ui_color key, const accent_ramp& ramp = {}) noexcept;

    // 실행 시점 항목을 세우거나 거둔다.
    // platform이 OS accent를 읽어 부른다. 빈 값은 "OS가 답하지 않았다"이고 항목이 내려간다.
    // 어느 스레드에서든 안전하다 — 키 하나만 원자로 바꾸고, 조회가 그때마다 합성한다.
    //  - 항목을 통째로 저장하면 읽는 중에 바뀌는 자리가 생긴다.
    void set_system_accent(std::optional<ui_color> key) noexcept;
    // 실행 시점 항목이다. 서 있지 않으면 빈 값이다.
    // 정적 목록(accent_catalog)에는 넣지 않는다 — span은 정적 수명·연속 배열의
    // 계약이라 실행 시점 항목이 낄 수 없다. 목록을 보여 주는 쪽이 곁에 세운다.
    [[nodiscard]] std::optional<accent_definition> system_accent(const accent_ramp& ramp = {}) noexcept;

    // 키 컬러와 무관한 한 테마의 중립 색이다.
    // 값은 assets/style.json에서 빌드 시점에 들어오고(`default_ui_style`), 앱은
    // 자기 값으로 세운 것을 `ui_style`에 실어 같은 자리에 둘 수 있다 (ui_style.h).
    //
    // 파생 역할(secondary·disabled·divider·input·control_border·group_border)은
    // **전경색의 낮은 알파**로 두는 것이 규약이다. element가 알파를 발명하지 않고
    // 역할 하나를 쓰므로, 바탕과 전경만 뒤집어도 그리기 코드가 그대로 성립한다.
    // 규약이지 강제는 아니다 — 앱이 불투명한 회색을 넣어도 합성은 그대로 지나간다.
    struct neutral_color_palette
    {
        ui_color window_background { 0 };
        ui_color surface_background { 0 };
        ui_color primary_foreground { 0 };
        // 흐린 보조 글자다 (아이콘·설명·머리행 제목).
        ui_color secondary_foreground { 0 };
        // 비활성 글자·글리프다.
        ui_color disabled_foreground { 0 };
        // 1px 구분선이다.
        ui_color divider { 0 };
        // 입력칸(텍스트 박스·드롭다운)의 표면과 테두리다.
        ui_color input_background { 0 };
        ui_color input_border { 0 };
        // 꺼진 체크 상자·라디오 고리의 선이다.
        // input_border보다 진하다 — 칸의 테두리가 아니라 표시 자체의 윤곽이라 눈에 띄어야 한다.
        ui_color control_border { 0 };
        // 접히는 그룹의 둘레 선이다.
        ui_color group_border { 0 };
        ui_color warning_accent { 0 };
        ui_color error_accent { 0 };
        // caption 밖의 일반 버튼(도구 막대·목록 항목)의 hover와 눌림 표시다.
        ui_color button_hover_background { 0 };
        ui_color button_hover_foreground { 0 };
        ui_color button_pressed_background { 0 };
        ui_color tooltip_background { 0 };
        ui_color tooltip_border { 0 };
        // 상단 막대 아래로 내용이 지나갈 때 쓰는 그림자다.
        // 알파는 그리는 쪽이 거리에 따라 낮춘다.
        ui_color content_shadow { 0 };
        // notice 배너의 바탕이다.
        // 일반 표면과 같은 색으로 보이지 않도록 구분한다.
        ui_color notice_background { 0 };
        // 표면 위로 한 단 올라온 중립 바탕이다 — 배지, 고정되는 묶음 머리행, 토스트의 몸.
        //  - 불투명하다. 머리행은 그 아래로 행이 지나가고 토스트는 내용 위에 뜬다.
        //  - 뜻이 없는 색이라 notice와 갈린다. 경고처럼 읽히지 않는다.
        ui_color raised_background { 0 };
        // 트랙 위에 떠 있는 판이다 — 선택 묶음(`choice_style::toggle`)에서 고른 칸.
        //  - 트랙(`input_background`)보다 **밝아야** 한다. 어두우면 고른 칸이 눌려 들어가 꺼진 것으로 읽힌다.
        //  - 라이트는 표면 흰색, 다크는 전경색의 옅은 알파라 트랙 위에서 한 단 뜬다.
        ui_color thumb_background { 0 };
        // 창 배경 효과(`window_backdrop`)가 선 창의 바탕이다. 창 전체를 칠하는 바탕과 캡션 바탕이 이 색이 된다.
        //  - 알파가 효과를 얼마나 비출지다. 불투명하면 효과가 서도 보이지 않는다.
        //  - 효과가 서지 않은 창(설정이 끔·OS 투명 효과 꺼짐·고대비)은 이 색을 쓰지 않고 `window_background`다.
        ui_color backdrop_background { 0 };
        // 구문 색이다 (`text_color_role`의 keyword·string·comment·number·type·function).
        //  - 키 컬러와 무관한 중립 색이라 `warning_accent`·`error_accent`처럼 합성이 그대로 옮긴다.
        //  - 바탕 위에서 대비 4.5:1 이상이어야 한다. 입력 칸의 합성 바탕(`input_background`을 표면에 얹은 색)도 포함한다.
        ui_color syntax_keyword { 0 };
        ui_color syntax_string { 0 };
        ui_color syntax_comment { 0 };
        ui_color syntax_number { 0 };
        ui_color syntax_type { 0 };
        ui_color syntax_function { 0 };
        // 입력 칸의 자리 표시 글이다. 보조 글자보다 옅되 입력 칸의 바탕 위에서 대비 4.5:1 이상이어야 한다.
        //  - 비우면(0) 합성이 `primary_foreground`에 알파 0.5를 얹는다.
        ui_color placeholder_foreground { 0 };
        // 성공 알림과 추가된 줄의 색이다. 키 컬러가 붉어도 추가와 삭제가 갈린다.
        //  - 바탕 위에서 대비 4.5:1 이상이어야 한다. 비우면(0) 합성이 `accent`를 쓴다.
        ui_color success_accent { 0 };
        caption_color_palette caption {};

        [[nodiscard]] bool operator==(const neutral_color_palette&) const noexcept = default;
    };

    // accent 4역할 위에 얹어 파생 역할을 만드는 알파들이다 (0~1).
    // element마다 흩어져 있던 숫자(0.70·0.25·0.35·0.18·0.30·0.22·0.42…)를 한 표로 모았다.
    // 어느 accent 역할에 얹는지는 `compose_palette`가 정하고, 여기에는 **양**만 있다.
    struct accent_tones
    {
        // 채운 강조 버튼을 누르는 동안이다 (`accent`에 얹는다).
        float pressed { 0.70f };
        // 옅은 강조 버튼의 쉼과 hover다 (`soft`·`hover`에 얹는다).
        float soft_button { 0.25f };
        float soft_button_hover { 0.35f };
        // 켜진 토글 버튼의 바탕이다 (`soft`에 얹는다).
        float active_toggle { 0.22f };
        // 텍스트 입력의 고른 구간이다 (`soft`에 얹는다).
        float selection { 0.35f };
        // 고른 목록 행의 옅은 채움이다 (`soft`에 얹는다).
        float row_selection { 0.18f };
        // 끌어다 놓을 자리의 채움이다 (`accent`에 얹는다).
        float drop_target { 0.30f };
        // 옅은 위험 버튼의 쉼·hover·눌림이다 (`error_accent`에 얹는다 — 오류색에는
        // hover·soft 짝이 없어 역할 하나를 알파로 층 짓는다).
        float danger_button { 0.20f };
        float danger_button_hover { 0.32f };
        float danger_button_pressed { 0.42f };
        // 문서의 추가·삭제·변경 줄 바탕이다 (`success_accent`·`error_accent`·`warning_accent`에 얹는다).
        float document_change { 0.12f };
        // 문서에서 찾은 자리의 바탕이다 (`soft`에 얹는다).
        float document_search { 0.35f };

        [[nodiscard]] bool operator==(const accent_tones&) const noexcept = default;
    };

    // 그리기가 보는 팔레트다. 중립 색 + accent 4역할 + 둘에서 파생한 역할이다.
    // element는 여기의 역할만 고르고 알파를 발명하지 않는다 (concepts/theming.md).
    struct ui_color_palette
    {
        ui_color window_background { 0 };
        ui_color surface_background { 0 };
        ui_color primary_foreground { 0 };
        // 흐린 보조 글자다 (아이콘·설명·머리행 제목).
        ui_color secondary_foreground { 0 };
        // 비활성 글자·글리프다.
        // element마다 알파를 발명하지 않고 이 역할 하나를 쓴다.
        ui_color disabled_foreground { 0 };
        // 1px 구분선이다.
        ui_color divider { 0 };
        // 입력칸(텍스트 박스·드롭다운)의 표면과 테두리다.
        ui_color input_background { 0 };
        ui_color input_border { 0 };
        // 꺼진 체크 상자·라디오 고리의 선이다.
        ui_color control_border { 0 };
        // 접히는 그룹의 둘레 선이다.
        ui_color group_border { 0 };
        // 키 컬러의 네 역할이다. 채움·테두리·표시의 색이고, 글자로 읽는 링크는 `link_foreground`다.
        ui_color accent { 0 };
        ui_color accent_hover { 0 };
        ui_color accent_soft { 0 };
        // 옅은 강조 바탕(고른 토글, 옅은 강조 단추) 위의 글자다.
        ui_color accent_emphasis_foreground { 0 };
        // --- accent에서 파생한 역할이다 (`accent_tones`가 양을 정한다) ---
        // 채운 강조 바탕(`accent`) 위의 글자와 기호다 (기본 단추, 체크 표시, 켜진 스위치 손잡이, 강조 배지).
        // 바탕에 대고 대비가 큰 쪽(흰색이나 거의 검정)을 고른다. 옅은 바탕의 글자(`accent_emphasis_foreground`)와
        // 따로인 이유는 밝은 테마에서 두 바탕의 밝기가 반대쪽이라 한 색으로 둘 다 읽히게 할 수 없어서다.
        ui_color accent_foreground { 0 };
        // 채운 오류색 바탕(`error_accent`) 위의 글자다 (위험 단추의 hover). 고르는 규칙은 `accent_foreground`와 같다.
        ui_color error_foreground { 0 };
        // 채운 강조 버튼을 누르는 동안의 바탕이다.
        ui_color accent_pressed { 0 };
        // 옅은 강조 버튼의 쉼과 hover 바탕이다.
        ui_color soft_button_background { 0 };
        ui_color soft_button_hover_background { 0 };
        // 켜진 토글 버튼이 쉬는 동안 깔고 앉는 바탕이다.
        ui_color active_toggle_background { 0 };
        // 텍스트 입력의 고른 구간과 그 위의 글자다.
        // 고대비는 highlight 짝이라 글자도 함께 바뀐다 — 둘을 한 쌍으로 쓴다.
        ui_color selection_background { 0 };
        ui_color selection_foreground { 0 };
        // 고른 목록 행의 옅은 채움이다 (왼쪽 표식은 `accent`).
        // 알파 0일 수 있다 — 고대비는 채움을 접고 표식만 남긴다.
        ui_color row_selection_background { 0 };
        // 끌어다 놓을 자리의 채움이다.
        ui_color drop_target_background { 0 };
        // 옅은 위험 버튼의 쉼·hover·눌림 바탕이다.
        ui_color danger_button_background { 0 };
        ui_color danger_button_hover_background { 0 };
        ui_color danger_button_pressed_background { 0 };
        ui_color warning_accent { 0 };
        ui_color error_accent { 0 };
        // caption 밖의 일반 버튼(도구 막대·목록 항목)의 hover와 눌림 표시다.
        ui_color button_hover_background { 0 };
        ui_color button_hover_foreground { 0 };
        ui_color button_pressed_background { 0 };
        ui_color tooltip_background { 0 };
        ui_color tooltip_border { 0 };
        // 상단 막대 아래로 내용이 지나갈 때 쓰는 그림자다.
        // 알파는 그리는 쪽이 거리에 따라 낮춘다.
        ui_color content_shadow { 0 };
        // notice 배너의 바탕이다.
        // 일반 표면과 같은 색으로 보이지 않도록 구분한다.
        ui_color notice_background { 0 };
        // 표면 위로 한 단 올라온 중립 바탕이다 — 배지, 고정되는 묶음 머리행, 토스트의 몸.
        //  - 불투명하다. 머리행은 그 아래로 행이 지나가고 토스트는 내용 위에 뜬다.
        //  - 뜻이 없는 색이라 notice와 갈린다. 경고처럼 읽히지 않는다.
        ui_color raised_background { 0 };
        // 트랙 위에 떠 있는 판이다 — 선택 묶음(`choice_style::toggle`)에서 고른 칸.
        //  - 트랙(`input_background`)보다 **밝아야** 한다. 어두우면 고른 칸이 눌려 들어가 꺼진 것으로 읽힌다.
        //  - 라이트는 표면 흰색, 다크는 전경색의 옅은 알파라 트랙 위에서 한 단 뜬다.
        ui_color thumb_background { 0 };
        // 창 배경 효과가 선 창의 바탕이다 (`neutral_color_palette::backdrop_background`).
        ui_color backdrop_background { 0 };
        caption_color_palette caption {};

        ui_color document_added_background { 0 };
        ui_color document_removed_background { 0 };
        ui_color document_changed_background { 0 };
        ui_color document_search_background { 0 };
        ui_color document_search_foreground { 0 };
        // 구문 색이다 (`neutral_color_palette::syntax_*`). 고대비는 여섯 모두 창 글자색으로 접는다.
        ui_color syntax_keyword { 0 };
        ui_color syntax_string { 0 };
        ui_color syntax_comment { 0 };
        ui_color syntax_number { 0 };
        ui_color syntax_type { 0 };
        ui_color syntax_function { 0 };
        // --- 글자와 선을 위한 역할이다 ---
        // 아래 넷은 합성(`compose_palette`·`high_contrast_palette_for`)이 값을 정한다.
        // 팔레트를 합성 없이 손으로 채우는 코드가 비워 두면(0) 그리는 쪽이 그 역할이 생기기 전의 색으로 물러선다
        // (칸마다 아래에 적었다). 비운 칸의 색은 대비를 보장하지 않으므로, 읽히는 색을 정하려면 채운다.
        //  - 0은 투명이 아니라 채우지 않음이다. 투명하게 하려면 알파가 0이고 RGB가 0이 아닌 값(예: `0x00ffffff`)을
        //    넣는다. `with_alpha(검정, 0)`은 0이라 비운 것으로 읽힌다.
        // 링크 글자와 밑줄, 강조 글 구간(`text_color_role::accent`)이다. 고대비는 시스템의 링크 색이다. 0이면 `accent`다.
        ui_color link_foreground { 0 };
        // 키보드 초점 테다. 창·표면·올라온 바탕 모두와 3:1 이상이 되는 강조색이고, 고대비는 highlight 바탕색이다.
        //  - 초점을 받은 입력 칸(한 줄, 여러 줄)의 테두리도 이 색으로 그린다.
        //  - 0이면 `accent`다.
        ui_color focus_ring { 0 };
        // 입력 칸의 자리 표시 글이다. 알파를 이미 실었으므로 그리는 쪽이 더 낮추지 않는다. 고대비는 비활성 글자색이다.
        //  - 0이면 `primary_foreground`를 절반 알파로 쓴다.
        ui_color placeholder_foreground { 0 };
        // 성공 알림과 추가된 줄의 색이다. 고대비는 시스템의 링크 색이다. 0이면 `accent`다.
        ui_color success_accent { 0 };
        // --- 옅은 위험 단추의 글자다 ---
        // 쉼·hover·눌림의 바탕(`danger_button_*_background`)마다 따로 선다. 합성은 오류색을 본문색 쪽으로 필요한 만큼만
        // 옮겨, 그 바탕을 창·표면·올라온 바탕에 얹은 색과 4.5:1 이상이 되게 한다. 고대비는 채움의 짝 글자색이다.
        //  - 0이면 단추는 오류색(`error_accent`)으로 그린다. 합성 없이 손으로 채운 팔레트의 길이다.
        ui_color danger_button_foreground { 0 };
        ui_color danger_button_hover_foreground { 0 };
        ui_color danger_button_pressed_foreground { 0 };

        [[nodiscard]] bool operator==(const ui_color_palette&) const noexcept = default;
    };

    // 고대비 팔레트를 합성할 시스템 색이다.
    // 고대비는 사용자가 색을 직접 고르는 접근성 설정이라(검정 바탕만이 아니라
    // 흰 바탕 테마·사용자 지정 색이 있다) 라이브러리가 색을 정하지 않고
    // platform이 OS에서 읽어 채운다 (Win32는 GetSysColor).
    // 기본값은 OS를 읽을 수 없을 때 물러설 검정 바탕이다.
    struct high_contrast_colors
    {
        ui_color window_background { make_ui_color(0, 0, 0) };
        ui_color window_foreground { make_ui_color(255, 255, 255) };
        // 선택·hover의 바탕과 글자다 (COLOR_HIGHLIGHT 계열).
        ui_color highlight_background { make_ui_color(255, 255, 255) };
        ui_color highlight_foreground { make_ui_color(0, 0, 0) };
        // 링크·강조의 색이다 (COLOR_HOTLIGHT).
        ui_color emphasis { make_ui_color(255, 255, 255) };
        // 버튼·caption 표면과 글자다 (COLOR_BTNFACE 계열).
        ui_color button_background { make_ui_color(0, 0, 0) };
        ui_color button_foreground { make_ui_color(255, 255, 255) };
        // 비활성 글자다 (COLOR_GRAYTEXT).
        ui_color disabled_foreground { make_ui_color(0, 255, 0) };

        [[nodiscard]] bool operator==(const high_contrast_colors&) const = default;
    };

    struct system_appearance
    {
        bool prefers_light { false };
        bool high_contrast { false };
        high_contrast_colors contrast_colors {};
        std::optional<ui_color> accent {};
        bool reduce_motion { false };
        bool transparency { true };

        [[nodiscard]] bool operator==(const system_appearance&) const noexcept = default;
    };

    // host가 마지막으로 읽은 값이다. 첫 관찰 전에는 기본값이다.
    [[nodiscard]] system_appearance current_system_appearance() noexcept;

    // 시스템 색으로 고대비 팔레트를 합성한다.
    // 키 컬러도 앱의 중립 색도 쓰지 않고, 강조·선택은 시스템의 hotlight·highlight가 맡는다.
    [[nodiscard]] ui_color_palette high_contrast_palette_for(const high_contrast_colors& colors) noexcept;

    // 채운 바탕 위의 글자색이다. 흰색과 거의 검정 가운데 그 바탕에 대고 대비가 큰 쪽이다
    // (`is_dark_background`의 경계). `compose_palette`가 채운 강조·오류 바탕의 글자를 이것으로 짓는다.
    [[nodiscard]] ui_color foreground_on(ui_color background) noexcept;

    // 중립 색 위에 accent 4역할을 얹고 tone으로 파생 역할을 만든다.
    // **동적 합성의 진입점이다.** 테마 이름을 묻지 않는다 — 어떤 중립 색과 어떤 accent를
    // 짝지을지는 부르는 쪽의 일이고, 여기는 그 둘을 한 팔레트로 접기만 한다.
    // 실행 시점에 색을 계산하는 앱은 이것으로 팔레트를 세우고 `ui_style`로 싣는다.
    [[nodiscard]] ui_color_palette compose_palette(const neutral_color_palette& neutral, const accent_color_set& accent, const accent_tones& tones = {}) noexcept;

    // 내장 스타일(assets/style.json)의 중립 색 위에 키 컬러를 얹은 팔레트다.
    // 고대비는 키 컬러를 무시하고 기본 시스템 색(검정 바탕 fallback)으로
    // 합성한다 — 실제 시스템 색을 아는 platform은 `high_contrast_palette_for`를 쓴다.
    // 앱이 세운 스타일로 합성하는 오버로드는 ui_style.h에 있다.
    [[nodiscard]] ui_color_palette color_palette_for(color_theme theme, const accent_definition& accent) noexcept;
    // 기본 키 컬러(mint)를 쓰는 팔레트다.
    // 설정을 아직 모르는 경로가 쓴다.
    [[nodiscard]] ui_color_palette color_palette_for(color_theme theme) noexcept;

    // 설정의 선호를 실제 팔레트 선택으로 바꾼다.
    // 고대비가 가장 세고, `system`은 OS의 밝은 앱 설정(`system_prefers_light`)을 따른다.
    [[nodiscard]] color_theme resolve_color_theme(theme_preference preference, bool high_contrast, bool system_prefers_light) noexcept;
}

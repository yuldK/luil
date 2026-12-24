#pragma once

#include "luil/ui/number_input.h"
#include "luil/ui/text_block.h"
#include "luil/ui/text_document.h"
#include "luil/ui/text_input_state.h"
#include "luil/ui/text_layout.h"
#include "luil/ui/ui_element.h"

#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace luil {
    class text_link_element;

    // 캡션을 잡아 끈 만큼 dialog를 옮기는 메시지를 만든다.
    // 이동량은 논리 픽셀이고, 무엇을 얼마나 옮길지는 앱이 정한다.
    using dialog_move_message_factory = std::function<input_action(float dx, float dy)>;

    // in-app dialog의 캡션 바 설정이다.
    // 창의 caption(`caption_element`)과 달리 창 명령을 실행하지 않는다.
    //  - 무엇을 닫고 어디로 옮길지는 앱이 액션과 factory로 정한다.
    //
    // 없는 것은 두지 않는다.
    //  - 비어 있는 항목은 그 부분을 아예 만들지 않는다는 뜻이라 불가능한 조합이 생기지 않는다.
    struct dialog_caption_config
    {
        // 같은 화면에 dialog가 여럿일 때 구분하는 키다.
        // 하나뿐이면 비워 둔다.
        std::u8string owner {};
        // 캡션에 그릴 제목이다.
        // 비어 있으면 제목 없이 닫기 버튼만 둔다.
        std::u8string title {};
        // 닫기 버튼이 실행할 액션이다.
        // 비어 있으면 닫기 버튼을 두지 않는다.
        ui_action close {};
        std::u8string close_tooltip {};
        // 캡션을 잡아 끄는 동안의 이동량을 메시지로 바꾼다.
        // 비어 있으면 캡션을 잡아도 dialog가 움직이지 않는다.
        dialog_move_message_factory move {};
        // 캡션 높이와 제목 글자 크기다 (논리 픽셀).
        float height { 34.0f };
        float title_font_size { 12.0f };
        // 닫기 단추의 접근 이름이다. 비면 툴팁이 이름이다.
        //  - "이름은 동작, 툴팁은 이름 + 단축키"를 지키는 자리다 (이름 "대화상자 닫기", 툴팁 "닫기 (Esc)").
        std::u8string close_access_name {};
        // 제목 앞에 서는 16px 글리프다 (codicon 코드포인트 — 톱니·물음표·경고). 0이면 없다.
        //  - 글리프는 캡션의 세로 가운데에 서고 제목 시작이 글리프 칸(16)과 간격(8)만큼 밀린다.
        //  - 꾸밈이다. 접근 이름(제목)에 들지 않는다.
        char32_t glyph { 0 };
        // 글리프의 색이다. 팔레트를 받으므로 고대비에서는 그 역할 색을 고른다. 비면 제목 글자색(`primary_foreground`)이다.
        std::function<ui_color(const ui_color_palette& palette)> glyph_color {};
    };

    // in-app dialog의 캡션 바다.
    // 제목과 닫기 버튼을 담고, 잡아 끌면 dialog를 옮기는 메시지를 낸다.
    // 아래쪽 구분선까지가 이 element의 몫이고 dialog 본문은 그 아래에 놓는다.
    class dialog_caption_element final : public ui_element
    {
    public:
        explicit dialog_caption_element(dialog_caption_config config);

        void arrange(const arrange_context& context) override;
        void draw(draw_context& context, const interaction_snapshot& interaction) const override;
        [[nodiscard]] access_info accessibility() const override;

        // 이 설정으로 캡션이 차지할 높이다 (논리 픽셀 — 다른 height_for와 같은 단위).
        // 본문 배치를 캡션보다 먼저 계산해야 하는 호출자가 쓴다.
        [[nodiscard]] static float height_for(const dialog_caption_config& config) noexcept;

    private:
        dialog_caption_config config_ {};
        // 닫기 액션이 없으면 nullptr다.
        ui_element* close_ { nullptr };
        float scale_ { 1.0f };
    };

    // 글자 버튼이 그려지는 모양이다.
    // 계약은 하나다 — 액션을 받아 실행한다. 갈리는 것은 그리는 모양뿐이다.
    enum class text_button_visual
    {
        // 옅은 바탕이 있는 보통 버튼이다.
        normal,
        // 강조 바탕과 강조 글자다 (확인·주 동작).
        accent,
        // 바탕 없이 링크색(`link_foreground`) 글자와 밑줄만이다.
        //  - 상자가 없어야 글 흐름 안에 놓을 수 있고, 그것이 link가 버튼과 갈리는
        //    전부다. 계약은 그대로라 별 element를 세우지 않는다.
        //  - 바탕이 없으니 hover를 **글자 색**이 말한다.
        //  - 커서는 여기서 걸지 않는다. 액션은 `set_action`으로 나중에 오므로
        //    만들 때는 누를 수 있는지 알 수 없고, 커서를 미리 걸면 아무 일도 하지
        //    않는 link가 hit의 임자가 된다. 담는 쪽이 `set_cursor(hand)`를 준다.
        link,
        // 되돌릴 수 없는 동작이다 (지우기·초기화) — 옅은 오류색 바탕과 오류색 계열 글자다.
        //  - 채움을 강조색에서 오류색으로 옮길 뿐 계약도 배치도 `accent`와 같다.
        //  - `button_visual_role::danger`와 같은 뜻이고 색의 뿌리는 같은 팔레트 역할
        //    (`error_accent`)이다. 글자 버튼은 옅은 채움 위에 서므로 그 채움에서 읽히도록
        //    합성이 본문색 쪽으로 옮긴 `danger_button_*_foreground`를 쓴다.
        danger,
    };

    // 글자 버튼 안에서 아이콘과 글 덩어리가 서는 쪽이다.
    enum class text_button_content_align
    {
        center,
        start,
        end,
    };

    // 글자 버튼의 설정이다.
    //
    // 지정 초기화로 `text`와 `visual`을 이름 있는 필드에 전달한다.
    // 호출부에서 버튼의 표시 의도를 바로 확인할 수 있다.
    struct text_button_config
    {
        std::u8string text {};
        text_button_visual visual { text_button_visual::normal };
        // 0이 아니면 글자 왼쪽에 아이콘 칸을 잡는다 (codicon 글리프).
        // 0이면 칸을 **아예 만들지 않아** 글자 전용 배치가 그대로 남는다 —
        // 지금까지의 글자 버튼이 이 설정의 특수 경우가 된다.
        char32_t glyph { 0 };
        // 기본 Enter 동작의 대상임을 강조색 채움으로 표시한다.
        // 초점 테는 현재 키보드 초점을 나타내며 기본 버튼의 채움과 구별된다.
        // 비활성 버튼은 채우지 않는다.
        // 텍스트 칸 이외의 요소에 초점이 있으면 그 요소의 Enter 처리가 우선한다.
        // link는 채울 상자가 없으므로 기본 버튼 표시와 Enter 대상 지정에서 제외한다.
        // 입력 우선순위는 enter-default-design.md를 따른다.
        bool default_button { false };
        // 서로 배타적인 값 가운데 **이것이 고른 것인가**.
        //
        // 값이 있으면 보조 기술에 라디오 항목(`radio_button`)으로 서고 그 선택
        // 상태를 함께 말한다. 비어 있으면 지금까지의 글자 버튼 그대로다.
        //  - **패턴이 Invoke에서 Select로 갈린다.** 상태를 든 것은 그 상태의
        //    패턴으로 실행한다는 기존 규칙이라(`invokable`), 값을 실은 버튼은
        //    더 이상 Invoke를 내걸지 않는다.
        //
        // **그림으로는 알 수 없어 따로 싣는다.** 강조 시각(`text_button_visual::accent`)은
        // 「Enter가 여기로 간다」에도 「이것이 고른 값이다」에도 쓰이므로, 채움만 보고
        // 선택을 추론하면 저장 버튼이 골라진 것이 된다. 아는 것은 세우는 쪽뿐이라
        // 그 답을 싣는 자리를 연다 (accessibility-action-design.md의 "상태와 기능은
        // 서로 일치해야 한다").
        //  - 담는 줄이 이름 있는 선택 container 안이어야 「무엇을 고르는 중인가」까지
        //    읽힌다 (`choice_group_config::name`).
        std::optional<bool> selected {};
        // 팔레트에서 채움과 글자 색을 직접 고른다.
        // 비어 있으면 `visual`이 정한 색 그대로다 — 지금까지의 글자 버튼이 그 특수 경우다.
        //
        // 구체 색이 아니라 **선택자**인 이유는 아이콘 버튼과 같다. `ui_color`를 건네면
        // 그 색이 테마를 따라오지 못해, 고대비에서는 사용자가 OS에서 고른 색을 이 버튼
        // 하나만 무시한다. 무엇을 고를지만 담고 고르는 시점은 여전히 그리기다
        // (`button_config`의 슬롯별 선택자·`panel_config::background`와 같은 규칙 —
        // concepts/theming.md의 "선택자" 절).
        //
        // 선택자를 준 버튼은 **hover와 눌림에도 그 색 그대로**다. 상자 하나에 색 하나를
        // 받았으니 상태마다 달라질 근거가 없고, 라이브러리가 임의로 밝기를 흔들면 앱이
        // 고른 색이 앱이 고르지 않은 색으로 변한다. 상태마다 다른 색이 필요하다면 그것은
        // 역할이 할 말이다 — 상태별 자리를 가진 쪽은 아이콘 버튼(`button_config`)뿐이고,
        // 그것도 그 다섯 자리가 이미 팔레트에 있어서 열 수 있었다.
        //  - `link`는 칠할 상자가 없어 `fill`이 설 자리도 없다. 글자 색은 `label_color`가
        //    그대로 정하고 hover의 색 변화도 함께 잠긴다.
        std::function<ui_color(const ui_color_palette&)> fill {};
        std::function<ui_color(const ui_color_palette&)> label_color {};
        // 글 크기다 (논리 픽셀). 0이면 스타일의 본문 크기다. 메뉴 줄 오른쪽의 작은 단추·밀집 도구 막대에서 줄인다.
        float font_size { 0.0f };
        // 아이콘 칸의 한 변이다 (논리 픽셀). 0이면 `text_button_icon_size`(14)다.
        float glyph_size { 0.0f };
        // 양옆 안쪽 여백과 상자가 있는 버튼의 최소 폭이다 (논리 픽셀). 음수면 `text_button_padding`(12)·
        // `text_button_minimum_width`(64)다. link는 상자가 없어 둘 다 읽지 않는다.
        float padding { -1.0f };
        float minimum_width { -1.0f };
        // 아이콘과 글 덩어리를 놓는 쪽이다. `start`·`end`는 안쪽 여백에서 시작하고 끝난다.
        text_button_content_align content_align { text_button_content_align::center };
        // 오른쪽 안쪽 여백에 붙는 흐린 글이다 (단축키·개수 같은 것). 비면 없다.
        //  - 폭(`preferred_size`)에 들고(덩어리 뒤 간격 12), 아이콘과 글 덩어리는 그 왼쪽 자리 안에서 `content_align`을 따른다.
        //  - 접근 이름에 들지 않는다. 단축키를 읽히려면 앱이 단축키 속성으로 따로 싣는다.
        std::u8string trailing_text {};
        // 글이 버튼보다 길 때 줄이는 쪽이다 (끝·가운데·앞). 경로를 단 버튼은 `start`로 파일 이름을 남긴다.
        //  - 접근 이름은 언제나 온전한 글이다. link의 밑줄은 실제로 그린(줄인) 폭만큼이다.
        text_elide elide { text_elide::end };
    };

    // 글자 버튼이 자기 상자를 어떻게 칠하는가.
    enum class text_button_fill
    {
        // link다 — 상자가 없어 아무것도 칠하지 않는다.
        none,
        // 보통 버튼의 옅은 바탕이다.
        plain,
        // `accent` 모양의 옅은 강조 바탕이다.
        soft_accent,
        // `danger` 모양의 옅은 오류색 바탕이다.
        soft_danger,
        // 기본 버튼의 강조색 채움이다 ("Enter가 여기로 간다").
        solid_accent,
    };

    // 그리기 전에 버튼의 채움 종류를 고르는 순수 함수다.
    // 기본 버튼의 강조색 채움과 키보드 초점 테를 구별한다.
    //  - `danger`도 기본 버튼이면 강조색으로 채운다. Enter가 어디로 가는지는 그 버튼이
    //    무엇을 뜻하는지보다 급한 정보이고, 한 dialog에 채운 상자가 둘이면 어느 쪽이
    //    Enter의 자리인지 사라진다. 되돌릴 수 없는 동작을 Enter에 걸지 말지는 앱의
    //    판단이라 여기서 막지 않는다.
    [[nodiscard]] text_button_fill text_button_fill_for(const text_button_config& config, bool enabled) noexcept;

    // 아이콘 칸의 폭과 글자 사이의 간격이다 (논리 픽셀).
    inline constexpr float text_button_icon_size { 14.0f };
    inline constexpr float text_button_icon_gap { 6.0f };
    // 꼬리 글(`trailing_text`)과 덩어리 사이의 간격이다 (논리 픽셀).
    inline constexpr float text_button_trailing_gap { 12.0f };
    // 글자 버튼이 원하는 크기를 답할 때의 값이다 (논리 픽셀, `text_button_element::preferred_size`).
    //  - 양옆 안쪽 여백, 상자가 있는 버튼의 최소 폭(짧은 글 "확인"·"취소"도 누를 만한 폭), 데스크톱 기본 높이다.
    //  - 실제 높이는 스타일이 정한다 (`ui_control_sizes::control_height`).
    inline constexpr float text_button_padding { 12.0f };
    inline constexpr float text_button_minimum_width { 64.0f };
    inline constexpr float text_button_height { 28.0f };

    // in-app dialog(update overlay, switch dialog)가 공유하는 글자 버튼이다.
    // 아이콘 전용 button_element와 달리 텍스트를 중앙에 그린다.
    // hover·눌림·비활성 표시는 같은 규칙을 쓴다.
    class text_button_element final : public ui_element
    {
    public:
        text_button_element(ui_element_id id, text_button_config config);

        // 글자 왼쪽에서 아이콘이 가져가는 폭이다 (논리 픽셀).
        // 0이면 아이콘이 없다.
        //  - 버튼 폭은 담는 쪽이 정하므로(측정 단계가 없다) 그 쪽이 이 값을 더해
        //    잡을 수 있어야 한다. `check_element::indicator_width_for`와 같은 자리다.
        //  - `constexpr`이 아닌 이유는 설정이 선택자(`std::function`)를 담아 상수 평가
        //    안에서 지을 수 없어서다 — `text_input_element::leading_width_for`가 같은
        //    이유로 같은 자리에 있다. 판정 자체는 그대로라 test가 값으로 잠근다.
        [[nodiscard]] static float icon_width_for(const text_button_config& config) noexcept;

        void arrange(const arrange_context& context) override;
        void draw(draw_context& context, const interaction_snapshot& interaction) const override;
        [[nodiscard]] access_info accessibility() const override;
        // 아이콘과 글 한 덩어리에 양옆 여백을 더한 폭과 스타일의 `control_height`다.
        //  - 상자가 있는 버튼은 `text_button_minimum_width`보다 좁지 않다. link는 상자가 없어 여백도 최소 폭도 없다.
        //  - 글은 스타일의 본문 글자로 잰다 (`measure_context::style_metrics`). 그리기와 같은 글꼴이다.
        [[nodiscard]] std::optional<size_f> preferred_size(const measure_context& context, float available_width) const override;

    private:
        text_button_config config_ {};
    };

    // 숫자 칸의 증감이다 (number-input-design.md).
    struct text_input_number
    {
        number_input_range range {};
        // ↑↓·PageUp/PageDown·스핀 단추가 지은 다음 글을 앱 메시지로 바꾼다. 비어 있으면 칸은 증감하지 않는다.
        //  - 앱은 받은 글로 초안 전체를 바꾼다 (`text_edit_command::replace_all`, `offset`은 글 길이).
        std::function<input_action(std::u8string text)> change_to {};
        // 칸 오른쪽 안쪽에 위·아래 화살표 단추를 세운다. `change_to`가 있어야 선다.
        bool spin_buttons { false };
        std::u8string increase_tooltip {};
        std::u8string decrease_tooltip {};
    };

    // 한 줄 텍스트 박스의 설정이다.
    //
    // 값(`text_input_view`)은 따로 받는다 — 그것은 설정이 아니라 **매 frame 바뀌는
    // 초안**이고, 설정에 섞으면 "바뀌는 것"과 "정하는 것"이 한 자리에 눕는다.
    struct text_input_config
    {
        // 비어 있고 초점이 없을 때만 그리는 흐린 안내 글이다.
        std::u8string placeholder {};
        // 0이 아니면 글 왼쪽에 아이콘 칸을 잡는다 (검색 칸의 돋보기).
        char32_t leading_glyph { 0 };
        // 비어 있으면 지우기 버튼을 만들지 않는다.
        // 무엇을 지울지는 앱이 정한다 — 라이브러리에 `text_edit_command::clear`가
        // 이미 있으므로 앱은 그 요청을 담아 돌려주면 된다.
        ui_action clear {};
        std::u8string clear_tooltip {};
        // 지우기 버튼의 글리프다. 0이면 닫기(×)다.
        // 앱이 그 자리를 다른 뜻으로 쓸 때(검색·화살표) 바꾼다 — 무엇을 하는지는
        // 위의 `clear`가 정하므로 글리프만 따라가면 된다.
        char32_t clear_glyph { 0 };
        // 암호 칸이다 (docs/concepts/text-input.md의 "암호 칸").
        //  - 글자마다 점(●)으로 그린다. 보조 기술에 넘기는 값도 같은 점이다.
        //  - 복사·잘라내기를 하지 않고, 낱말 단위 이동·지우기·고르기는 칸 끝·칸 전체로 바꾼다 —
        //    낱말 경계가 공백 자리를 알린다.
        //  - 플랫폼에 암호 칸으로 알린다. Android 키보드는 추천·학습을 끄고, Windows는 IME 조합을
        //    붙이지 않는다.
        bool secret { false };
        // 암호 칸의 글을 그대로 그린다 (앱의 "보이기" 단추). 그리기와 보조 기술의 값만 바뀌고 나머지 암호 칸의
        // 규칙은 그대로다 — 키보드를 다시 세우지 않고 켜고 끌 수 있다.
        bool reveal { false };
        // 기본은 기존의 일반/암호 키보드와 완료(Enter)다.
        text_input_options input {};
        // Android·iOS 소프트 키보드의 확정 단추를 눌렀다. 비어 있으면 done/search/go/send는
        // Enter, next/previous는 초점 이동이다. Windows의 Enter는 종전 경로를 유지한다.
        ui_action submit {};
        // 콤보의 열린 후보 탐색은 입력 칸 바깥의 키 handler가 맡는다.
        bool navigation_keys_to_parent { false };
        // 값이 받아들여지지 않는다. 테두리를 오류색으로 그리고 보조 기술에 알린다. 판단은 앱이 한다
        // (`check_number_input`) — 칸이 혼자 붉어지지 않아 "저장할 때만 보이기" 같은 앱의 규칙이 선다.
        bool invalid { false };
        // 칸 아래 줄에 그리는 오류 글이다. 비어 있지 않으면 `invalid`로도 본다.
        //  - 담는 쪽이 `text_input_element::error_height_for`만큼 칸을 키운다. 입력 상자는 slot의 위쪽이다.
        //  - 새로 생기거나 바뀌면 보조 기술이 그 글을 읽는다.
        std::u8string error {};
        // 숫자 칸의 증감이다. 있으면 ↑가 늘리고 ↓가 줄인다 (←→·Home/End는 caret의 것으로 남는다).
        std::optional<text_input_number> number {};
        // 글 안의 하이퍼링크다 (`text_area_config::links`와 같은 규칙). 공유한 vector는 게시 뒤 고치지 않는다.
        //  - 한 줄 칸은 늘 편집 칸이라 Ctrl+클릭으로 연다. 그냥 클릭은 caret을 놓는다.
        //  - 조합 중에는 링크 표시를 쉰다 — 조합 글이 끼어든 자리를 옮겨 그리지 않는다. 확정되면 다시 선다.
        //  - 암호 칸은 링크를 세우지 않는다.
        std::shared_ptr<const std::vector<text_link>> links {};
        std::function<input_action(std::u8string_view destination)> activate_link {};
        // 링크 tooltip에서 주소 뒤에 붙는 안내다 (예: "Ctrl+클릭하여 열기").
        std::u8string link_hint {};
        // 콤보처럼 오류를 칸 밖에 그리면서 같은 안내를 편집 칸에 연결할 때 쓴다.
        std::u8string accessible_error {};
        // 글을 그리는 글꼴이다. `code`면 경로·해시·식별자·패턴을 고정폭 코드 글꼴로 그린다 (`text_area_config::face`와 같다).
        //  - 그리기·caret·누른 자리(`offset_at`)·IME 질의(`text_span_bounds`)가 모두 그 글꼴로 잰다. host가 넘긴 UI 측정기
        //    대신 코드 측정기를 쓴다. 문맥에 넣은 측정기(test)는 글꼴보다 앞선다.
        //  - 문맥에 코드 글꼴이 없으면 UI 글꼴이다. 가린 칸(`secret`)의 점도 같은 글꼴이다.
        text_layout_face face { text_layout_face::ui };
        // 글 오른쪽, 지우기·스핀 단추 앞에 흐린 색으로 그리는 꼬리 글이다 (단위 "MB", 안내 "Enter", 글자 수).
        //  - 글이 보이는 안쪽 폭이 그만큼 줄고, 그리기·caret·누른 자리·IME 질의가 같은 폭을 쓴다.
        //  - 칸 폭을 정할 때는 `trailing_width_for(config, context)`가 이 글의 폭까지 더한다.
        //  - 값이 아니라 칸의 표식이라 보조 기술의 값에 들지 않는다.
        std::u8string trailing_text {};
        // "저장할 수 있지만 확인이 필요하다"는 경고 상태다. 테두리를 경고색으로 그린다.
        //  - 오류(`invalid`·`error`·`accessible_error`)와 함께면 오류가 이긴다 — 테두리도 아래 줄도 오류의 것이다.
        bool warning { false };
        // 칸 아래 줄에 경고 글리프와 함께 그리는 경고 글이다. 비어 있지 않으면 `warning`으로도 본다.
        //  - 오류 줄과 같은 자리·높이다 (`error_height_for`). 보조 기술에는 도움말(`help`)로 읽힌다.
        std::u8string warning_text {};
        // 글 크기다 (논리 픽셀). 0이면 11이다.
        //  - 스타일의 본문 크기를 따르지 않는다. 본문을 키운 앱은 같은 값을 여기에도 준다.
        //  - 안내 글과 꼬리 글도 이 크기다. 칸 아래 오류·경고 글과 그 줄의 높이는 같은 비율로 커진다 (`error_height_for`).
        //  - 칸의 높이는 앱이 준 자리 그대로다.
        float font_size { 0.0f };
    };

    // 앞 글리프와 지우기 버튼의 크기, 그리고 글과의 간격이다 (논리 픽셀). 지우기 버튼과 아래 스핀 단추의 값은 데스크톱의
    // 기본이고, 실제 크기는 스타일이 정한다 (`ui_control_sizes`). 버튼은 칸의 높이를 넘지 않게 줄어든다.
    inline constexpr float text_input_glyph_size { 14.0f };
    inline constexpr float text_input_clear_size { 18.0f };
    inline constexpr float text_input_icon_gap { 5.0f };
    // 스핀 단추 기둥의 폭과 칸 아래 오류 줄의 높이다 (논리 픽셀). 오류 줄은 글이 기본 크기(11)이고 글자 배율이 1일 때의
    // 값이다. 자리를 셀 때는 `text_input_element::error_height_for`를 쓴다.
    inline constexpr float text_input_spin_width { 14.0f };
    inline constexpr float text_input_error_height { 16.0f };

    // dialog가 공유하는 한 줄 텍스트 박스다 (환경설정의 제한 시간 칸, switch dialog의 질의 막대).
    // 상태를 담지 않는다.
    //  - 글·caret·선택은 logic의 초안이고 초점은 interaction snapshot이 가진다.
    //
    // 포인터 x를 글 안의 offset으로 옮기는 것(`offset_at`)과 가로 스크롤을
    // 이 element가 모두 계산해 그리기와 hit test가 어긋날 수 없다.
    //
    // **검색 칸은 밖에서 감쌀 수 없다.** 돋보기와 지우기 버튼을 가로 stack으로
    // 옆에 두면 글이 실제로 보이는 안쪽 폭이 두 벌이 된다 — 그리기·`offset_at`·
    // IME 질의가 모두 이 element의 `inner_width()` 하나를 쓰므로, 그 값이 밖의
    // 계산과 어긋나는 순간 caret이 글자와 어긋난다. 그래서 둘을 안으로 들인다.
    class text_input_element final : public ui_element
    {
        friend struct visible_text_ranges;

    public:
        text_input_element(ui_element_id id, text_input_view value, text_input_config config);

        [[nodiscard]] const text_input_config& config() const noexcept
        {
            return config_;
        }

        // 글의 왼쪽·오른쪽에서 아이콘이 가져가는 폭이다 (논리 픽셀).
        // 담는 쪽이 칸 폭을 정할 때 쓴다 — 측정 단계가 없으므로 그쪽이 더해 잡는다.
        //  - `constexpr`이 아닌 이유는 설정이 `std::function`을 담아 상수 평가
        //    안에서 지을 수 없어서다.
        [[nodiscard]] static float leading_width_for(const text_input_config& config) noexcept;
        //  - 단추의 폭은 `metrics`(배치에 쓸 스타일의 치수)로 센다. 주지 않으면 내장 스타일의 것이다.
        //  - 꼬리 글(`trailing_text`)의 폭은 글을 재는 문맥이 있는 판이 더한다. 단추의 폭도 그 문맥의 스타일로 센다.
        [[nodiscard]] static float trailing_width_for(const text_input_config& config) noexcept;
        [[nodiscard]] static float trailing_width_for(const text_input_config& config, const ui_metrics& metrics) noexcept;
        [[nodiscard]] static float trailing_width_for(const text_input_config& config, const measure_context& context);
        // 칸 아래 줄의 높이다 (논리 픽셀). 오류 글이 없고 보이는 경고 글도 없으면 0이다.
        //  - `text_input_config::font_size`에 비례하고 시스템 글자 배율을 따른다 (`scaled_control_height`).
        [[nodiscard]] static float error_height_for(const text_input_config& config) noexcept;
        // 오류 상태다 (`invalid`이거나 오류 글이 있다).
        [[nodiscard]] bool invalid() const noexcept;
        // 경고 상태다 (`warning`이거나 경고 글이 있고, 오류가 아니다).
        [[nodiscard]] bool warned() const noexcept;

        void arrange(const arrange_context& context) override;
        void draw(draw_context& context, const interaction_snapshot& interaction) const override;
        // 초점을 받은 동안 caret이 다음에 뒤집히는 시각이다.
        // 위상이 초점 시각 기준이라 몇 번을 물어도 뒤집힘 시점은 같다.
        [[nodiscard]] std::optional<std::chrono::steady_clock::time_point> next_update(const update_context& context, const interaction_snapshot& interaction) const override;
        [[nodiscard]] std::optional<std::size_t> offset_at(float x, const text_measurer& measurer) const override;
        [[nodiscard]] std::optional<text_input_snapshot> text_input() const override;
        [[nodiscard]] std::optional<rect_f> text_span_bounds(const text_span_query& query, const text_measurer& measurer) const override;
        [[nodiscard]] std::optional<text_caret_position> visual_caret_step(bool right, bool extend) const override;
        [[nodiscard]] access_info accessibility() const override;
        // 초점 테는 입력 상자만 두른다 — 오류 줄은 칸의 몸이 아니다.
        [[nodiscard]] std::optional<rect_f> focus_ring_bounds() const override;

    private:
        // 글자 크기(`text_input_config::font_size` × scale, 물리 픽셀)다.
        // arrange가 정하고 그리기와 hit test가 같이 쓴다.
        [[nodiscard]] float font_size() const noexcept;
        // 입력 상자다. 오류 줄이 있으면 slot에서 그 줄을 뺀 위쪽이다.
        [[nodiscard]] rect_f box() const noexcept;
        // 증감 한 걸음의 메시지다. 조합 중이거나 끝에 닿았으면 빈 목록(삼킨다)이다.
        [[nodiscard]] std::vector<input_action> step_number(value_step step) const;
        // 글 왼쪽 시작 x와 글이 보이는 안쪽 폭이다.
        [[nodiscard]] float text_left() const noexcept;
        [[nodiscard]] float inner_width() const noexcept;
        // 지금 화면에 보이는 글과 caret이다.
        // IME 조합 중에는 조합 글이 섞인 쪽이다.
        [[nodiscard]] std::u8string_view displayed_text() const noexcept;
        [[nodiscard]] std::size_t displayed_caret() const noexcept;
        // caret이 보이도록 최소한만 민 가로 스크롤이다.
        // 글·caret·폭만으로 정해진다.
        // 두 인자 overload는 IME 질의(text_span_bounds)가 다른 문서로도
        // 같은 식을 쓰기 위한 것이다.
        [[nodiscard]] float scroll_for(const std::function<float(std::u8string_view)>& measure) const;
        [[nodiscard]] float scroll_for(const std::function<float(std::u8string_view)>& measure, std::u8string_view text, std::size_t caret) const;
        // 글자 대신 점을 그리는가 (암호 칸이고 보이기가 꺼졌다).
        [[nodiscard]] text_layout layout_for(std::u8string_view text) const;
        [[nodiscard]] float scroll_for(const text_layout& layout, std::size_t caret) const;
        [[nodiscard]] bool masked() const noexcept;
        // 글 `text`의 offset이 그려진 글에서 서는 자리다. 가리지 않으면 그대로다.
        [[nodiscard]] std::size_t shown_offset(std::u8string_view text, std::size_t offset) const noexcept;

        text_input_view value_ {};
        text_input_config config_ {};
        float font_size_ { 11.0f };
        text_layout layout_ {};
        text_measurer layout_measurer_ {};

        // 가린 칸이 그리는 점들이다 (보이는 글을 가린 것). 값이 element의 수명 동안 그대로라 한 번 짓는다.
        std::u8string masked_ {};
        // 지우기 액션이 없으면 nullptr다.
        ui_element* clear_ { nullptr };
        // 배치가 정한 지우기 단추의 한 변과 스핀 단추의 폭이다 (논리 픽셀).
        float clear_size_ { text_input_clear_size };
        float spin_width_ { text_input_spin_width };
        // 단추들과 글 사이 간격까지 글의 오른쪽에서 떼어 간 폭이다 (논리 픽셀). 그리기·누른 자리·IME 질의가 함께 쓴다.
        float buttons_width_ { 0.0f };
        // 꼬리 글과 그 앞 간격의 폭이다 (논리 픽셀). arrange가 잰다.
        float trailing_text_width_ { 0.0f };
        // 스핀 단추가 없으면 nullptr다.
        ui_element* increase_ { nullptr };
        ui_element* decrease_ { nullptr };
        float scale_ { 1.0f };
        // 링크의 순번과 그 자식이다 (순번 오름차순).
        std::vector<std::pair<std::size_t, text_link_element*>> link_elements_ {};
    };
}

#pragma once

// 미리보기 카드의 공통 정의다. 카드 함수는 cards_*.cpp에, 그리기와 파일 쓰기는 preview.cpp에 있다.

#include "luil/app/app_host.h"
#include "luil/theme/ui_theme.h"
#include "luil/text/font_style.h"
#include "luil/ui/label_element.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_tree.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace preview {
    // 그림은 언제나 이 물리 픽셀이다 (16:9). 카탈로그 칸이 `object-fit: cover`로 담는다.
    inline constexpr int image_width { 640 };
    inline constexpr int image_height { 360 };
    // 확대율 1의 논리 판이다. 확대율 z면 판은 (320z × 180z)이고 배율은 2/z다.
    inline constexpr float board_width { 320.0f };
    inline constexpr float board_height { 180.0f };

    // 그리기 시각이다. 시계의 원점에서 한 시간 뒤로 고정해 결정적이다 — 열린 지 오래된 풍선·토스트·hover가
    // 다 선 모습이고, caret은 초점을 받은 그 순간(깜빡임 위상 0)이다.
    inline const std::chrono::steady_clock::time_point now { std::chrono::steady_clock::time_point {} + std::chrono::hours { 1 } };

    // 지금 짓는 카드의 판이다. 카드 함수가 배율·크기를 알아야 할 때 읽는다 (popup·이전 화면 tree를 지을 때).
    struct board
    {
        float scale { 2.0f };
        // 물리 픽셀이다.
        float width { static_cast<float>(image_width) };
        float height { static_cast<float>(image_height) };
    };
    [[nodiscard]] const board& current_board() noexcept;

    struct card
    {
        std::string id {};
        float zoom { 1.0f };
        std::function<std::unique_ptr<luil::ui_element>()> build {};
        std::function<luil::interaction_snapshot()> interaction {};
        // 주 tree 위에 겹쳐 그릴 popup이다 (모바일 host의 겹침과 같은 그림: 그림자·창 바탕·tree·테두리).
        std::function<std::vector<luil::ui_popup>(const luil::ui_tree& tree)> popups {};
        // 움직임 줄이기다. 돌아가는 표시·화면 전환처럼 시각의 그림을 보여 줄 카드만 끈다.
        bool reduce_motion { true };
    };

    [[nodiscard]] std::vector<card> layout_cards();
    [[nodiscard]] std::vector<card> control_cards();
    [[nodiscard]] std::vector<card> collection_cards();
    [[nodiscard]] std::vector<card> surface_cards();

    // ---- 카드 함수가 함께 쓰는 도우미 ----

    [[nodiscard]] luil::ui_element_id make_id(std::uint32_t index, std::u8string owner = {});

    // 앱 메시지 자리를 채우는 빈 의도다. 그림만 뽑으므로 실행되지 않는다.
    //  - 액션이 없으면 "누를 수 없음"으로 서서 모양이 달라지는 element가 있다 (check·목록 행·tree 삼각형).
    struct preview_intent
    {
    };
    [[nodiscard]] luil::input_action no_message();
    [[nodiscard]] luil::ui_action no_action();

    // 자식 하나를 정한 크기(논리 픽셀)로 판 가운데에 둔다. 높이가 0이면 그 폭에서 자식이 원하는 높이다.
    [[nodiscard]] std::unique_ptr<luil::ui_element> centered_box(std::unique_ptr<luil::ui_element> child, float width, float height);
    // 자식들을 원하는 폭으로 가로로 늘어놓고 판 가운데에 둔다.
    [[nodiscard]] std::unique_ptr<luil::ui_element> centered_row(std::vector<std::unique_ptr<luil::ui_element>> children, float row_height, float spacing = 8.0f);
    // 자식들을 세로로 쌓아 판 가운데에 둔다 (각 줄 높이·공통 폭).
    [[nodiscard]] std::unique_ptr<luil::ui_element> centered_column(std::vector<std::pair<std::unique_ptr<luil::ui_element>, float>> rows, float width, float spacing = 8.0f);
    // 판 전체를 덮는 자식이다 (여백만 둔다).
    [[nodiscard]] std::unique_ptr<luil::ui_element> padded(std::unique_ptr<luil::ui_element> child, float padding);

    [[nodiscard]] std::unique_ptr<luil::ui_element> make_label(std::u8string text, float size = 12.0f, luil::label_color_role role = luil::label_color_role::primary,
        luil::font_weight weight = luil::font_weight::regular);
    // 배치를 보여 주는 색 칸이다. 옅은 강조 바탕, 강조 테, 가운데 글이다 (팔레트 역할이라 테마를 따른다).
    [[nodiscard]] std::unique_ptr<luil::ui_element> make_swatch(std::u8string text);
    // 대화·시트 아래에 깔 평범한 화면이다 (제목과 몇 줄).
    [[nodiscard]] std::unique_ptr<luil::ui_element> make_backdrop_page();

    // 저장소의 파일 경로다 (그림 자산).
    [[nodiscard]] std::u8string repository_path(std::u8string_view relative);
}

#pragma once

#include "luil/ui/ui_element.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace luil {
    // 시트가 서는 자리다 (sheet-design.md).
    enum class sheet_kind
    {
        // 아래에서 올라오는 시트다. 끌기 손잡이가 있고 반·전체 높이에 멈춘다.
        bottom,
        // 오른쪽에서 들어오는 옆 시트다 (오른쪽에서 왼쪽으로 읽는 화면에서도 오른쪽이다).
        end,
        // 왼쪽에서 들어오는 탐색 서랍이다.
        start,
    };

    // 아래 시트의 멈춤점이다.
    enum class sheet_detent
    {
        // 화면 높이의 반이다.
        half,
        // 위에 `full_top_margin`만 남기고 끝까지다.
        full,
    };

    // 시트가 닫힐 만한 계기다. 회전과 크기 변경은 계기가 아니다 — 시트는 화면의 일부라 남는다.
    enum class sheet_dismiss_reason
    {
        // modal 시트 바깥의 scrim을 눌렀다.
        scrim,
        // 뒤로 가기다. host가 아니라 앱이 `ui_frame::back`에서 이 값으로 부른다.
        back,
        // modal 시트가 떠 있는 동안 Esc를 눌렀다.
        escape,
        // 아래 시트를 아래로 끌어 놓았다.
        drag,
    };

    // 아래 시트를 놓은 자리에서 정한 결과다.
    struct sheet_settle
    {
        sheet_detent detent { sheet_detent::half };
        // 닫는 쪽(높이 0)이 가장 가깝다.
        bool dismiss { false };

        [[nodiscard]] bool operator==(const sheet_settle&) const noexcept = default;
    };

    // 아래 시트를 놓은 순간의 상태다. 앱이 놓은 자리에서 멈출 자리까지 값을 움직이려면 높이와 속도가 함께 필요하다
    // (`sheet_host_config::release`). 높이는 모두 논리 픽셀이라 앱이 화면 높이를 몰라도 스프링을 짤 수 있다.
    struct sheet_release
    {
        // `settle_sheet`가 정한 결과다. 닫는 쪽이면 `settle.dismiss`다.
        sheet_settle settle {};
        // 놓은 순간 보이던 높이다 (마지막 이동까지 더한 값).
        float visible_height { 0.0f };
        // 멈출 자리의 높이다 (닫으면 0).
        float target_height { 0.0f };
        // 놓은 순간 높이가 변하는 속도다 (초당 논리 픽셀, 높아지는 쪽이 양수라 아래로 끌어 놓으면 음수다).
        // 취소와 입력 유실로 끝난 끌기는 끝을 모르므로 0이다.
        float velocity { 0.0f };
    };

    // 같은 표면 안에 겹쳐 그리는 시트·서랍의 설정이다.
    //
    // **열림·멈춤점·끄는 양은 앱 상태다.** 열려 있으면 앱이 매 frame tree에 담고, 닫으면 빼고, host는 받은 값으로
    // 그 frame의 자리에 배치한다. 그래서 회전·화면 분할·창 크기 변경 뒤에도 열림·멈춤점과 시트 안의 스크롤이 그대로
    // 남는다. popup(`ui_popup`)과 달리 표면이 바뀌어도 닫히지 않는다.
    struct sheet_host_config
    {
        // 같은 화면에 시트가 여럿일 때 구분하는 키다.
        std::u8string owner {};
        // 보조 기술이 시트에 들어설 때 말하는 이름이다.
        std::u8string name {};
        sheet_kind kind { sheet_kind::bottom };
        // 적응형이다. 아래 시트가 폭이 이 값(논리 픽셀) 이상인 자리에서는 오른쪽 옆 시트로 선다. 비어 있으면 바꾸지
        // 않는다. 멈춤점은 앱 상태라 옆 시트로 갔다 돌아와도 그대로다.
        std::optional<float> side_from_width {};
        // 참이면 scrim으로 뒤를 덮고 포인터를 막고, 초점을 가두고, Esc를 받는다 (modal dialog와 같다). 거짓이면
        // 뒤의 화면을 그대로 쓸 수 있는 비modal 시트다.
        bool modal { true };
        // 아래 시트의 지금 멈춤점이다 (앱 상태).
        sheet_detent detent { sheet_detent::half };
        // 아래 시트를 끄는 중인 이동량이다 (앱 상태, 논리 픽셀, 아래가 양수). `drag` 메시지를 쌓은 값이고, 놓으면
        // 앱이 0으로 되돌린다.
        float drag_offset { 0.0f };
        // 옆 시트·서랍의 폭이다. 자리가 좁으면 반대쪽 가장자리에 56을 남기고 줄인다 (옆 시트는 왼쪽, 서랍은 오른쪽).
        float side_width { 360.0f };
        // 전체 높이에서 위에 남기는 자리다. modal이면 그 자리로 뒤가 보여 시트임을 말한다.
        float full_top_margin { 24.0f };
        // 아래 시트의 최대 폭이다. 넓은 자리에서는 가운데에 선다.
        float bottom_max_width { 640.0f };
        // scrim의 진하기다 (0~1). modal일 때만 그린다.
        float scrim_opacity { 0.32f };
        // 닫힘 계기에서 낼 메시지다. 비어 있으면 계기를 감지해도 아무것도 내지 않는다.
        std::function<input_action(sheet_dismiss_reason)> dismiss {};
        // 아래 시트를 끈 만큼이다 (논리 픽셀, 아래가 양수). 앱은 `drag_offset`에 더한다.
        std::function<input_action(float delta)> drag {};
        // 끌기를 놓았고 멈출 자리가 이것이다 (`settle_sheet`). 앱은 `detent`에 넣고 `drag_offset`을 0으로 되돌린다.
        // 닫는 쪽으로 정해지면 이것 대신 `dismiss(drag)`가 나간다.
        // 손잡이를 누르거나 키·보조 기술로 멈춤점을 옮길 때도 이것이 나간다 (끌기 없이 온다).
        std::function<input_action(sheet_detent)> settle {};
        // 끌기를 놓은 순간의 높이와 속도, 멈출 자리를 한꺼번에 받는다. 앱이 놓은 속도에서 이어 움직이게 하려는 칸이다.
        //  - 있으면 놓은 결과가 `settle`과 `dismiss(drag)` 대신 이것으로 나간다. 닫는 쪽이면 `release.settle.dismiss`가 참이고
        //    닫을지는 앱이 정한다. 없으면 지금까지와 같다.
        //  - 손잡이의 누름·키·보조 기술도 이것으로 나간다. 속도는 0이고 `settle.detent`가 옮길 멈춤점이며 닫지 않는다.
        std::function<input_action(const sheet_release&)> release {};
        // 튕김으로 보는 속도다 (초당 논리 픽셀). 놓는 순간 이보다 빠르면 가장 가까운 자리 대신 그 방향의 다음 자리로
        // 간다 — 아래로 튕기면 지금 높이보다 낮은 첫 자리(없으면 닫힘), 위로 튕기면 높은 첫 자리(없으면 전체)다.
        // 0 이하면 속도를 보지 않는다.
        float fling_velocity { 300.0f };
        // modal 시트가 뜨는 순간 초점이 설 자리와 닫힌 뒤 돌아갈 바깥 자리다 (`modal_host_config`와 같다).
        ui_element_id focus_entry {};
        ui_element_id focus_return {};
        // `focus_return`을 쓸 수 없을 때(그 사이에 꺼졌거나, 숨었거나, 사라졌다) 차례로 볼 대체 자리다.
        //  - 앞에서부터 처음으로 초점을 받을 수 있는 것에 세운다. 모두 쓸 수 없으면 지금처럼 초점 없음이다.
        //  - 바깥에 다른 가둠이 서 있으면 `focus_return`과 함께 쓰이지 않는다.
        std::vector<ui_element_id> focus_return_fallbacks {};
        // 아래 시트 손잡이의 접근 이름이다. 손잡이는 `settle`이나 `release`가 있으면 초점이 서는 단추이고, 누르면 반과
        // 전체를 오가며 ↑는 전체, ↓는 반이다 (보조 기술에는 펼치기·접기이고 전체가 펼쳐진 상태다).
        //  - 비면 `name`이 이름이다. 둘 다 비면 이름 없이 선다. 기본 문구는 넣지 않는다.
        //  - 둘 다 없으면 손잡이는 끌기만 하며 초점도 접근 요소도 없다.
        std::u8string handle_access_name {};
    };

    // 이 폭(논리 픽셀)에서 실제로 설 시트의 종류다 (적응형).
    [[nodiscard]] sheet_kind resolve_sheet_kind(const sheet_host_config& config, float width) noexcept;
    // 아래 시트의 멈춤점 높이다 (논리 픽셀). 자리 높이가 `height`다.
    [[nodiscard]] float sheet_detent_height(const sheet_host_config& config, sheet_detent detent, float height) noexcept;
    // 아래 시트가 지금 보이는 높이다. 멈춤점 높이에서 끄는 양을 빼고 0과 전체 높이 사이로 다듬는다.
    [[nodiscard]] float sheet_visible_height(const sheet_host_config& config, float height) noexcept;

    // 놓은 자리와 속도로 멈출 자리를 정한다. `velocity`는 놓은 순간의 속도다 (초당 논리 픽셀, 아래가 양수).
    //  - `fling_velocity` 이상이면 지금 보이는 높이에서 그 방향의 다음 자리다 (닫힘(0)·반·전체).
    //  - 아니면 지금 보이는 높이와 가장 가까운 자리다.
    [[nodiscard]] sheet_settle settle_sheet(const sheet_host_config& config, float height, float velocity = 0.0f) noexcept;

    // 시트 표면의 자리다 (`slot` 안, 물리 픽셀). `scale`은 물리 / 논리 배율이다.
    [[nodiscard]] rect_f sheet_surface_bounds(const sheet_host_config& config, const rect_f& slot, float scale) noexcept;

    // 시트 바탕을 칠할 자리다. `sheet`가 `slot`의 가장자리에 닿은 변만 `surface`(표면 전체)의 끝까지 늘린다 — 아래
    // 시트는 아래(폭이 꽉 차면 좌우도), 옆 시트는 위·아래·오른쪽, 서랍은 위·아래·왼쪽이다. `surface`가 비면 `sheet`
    // 그대로다. 손잡이·내용의 자리와 누르는 자리는 `sheet`다.
    [[nodiscard]] rect_f sheet_background_bounds(const rect_f& sheet, const rect_f& slot, const rect_f& surface) noexcept;

    // 같은 표면 안에서 화면 위에 겹치는 시트·서랍이다 (아래 시트, 오른쪽 옆 시트, 왼쪽 서랍).
    //  - 자리를 통째로 받아 그 안에 선다. modal이면 자리 전체를 scrim이 덮는다.
    //  - 아래 시트는 위에 끌기 손잡이가 선다. 손잡이와 시트 몸의 끌기가 `drag`를, 놓으면 `settle`이나 `dismiss(drag)`를
    //    낸다 (`release`가 있으면 그것 하나를 낸다). 시트 몸의 끌기는 안쪽 세로 목록이 맨 위(`scroll_source::at_start`)일 때만 넘겨받는다.
    //  - 손잡이는 끌기 없이도 멈춤점을 옮긴다 — 한 번 누르기, Enter·Space, ↑↓, 보조 기술의 펼치기·접기
    //    (`sheet_host_config::handle_access_name`).
    //  - modal이면 초점 가둠과 dialog 역할, 아니면 pane 역할이다.
    class sheet_host_element final : public ui_element
    {
    public:
        explicit sheet_host_element(sheet_host_config config);

        // 시트의 내용이다. 표면(아래 시트는 손잡이 아래)의 자리를 통째로 받는다.
        void set_content(std::unique_ptr<ui_element> content);

        void arrange(const arrange_context& context) override;
        void draw(draw_context& context, const interaction_snapshot& interaction) const override;
        [[nodiscard]] access_info accessibility() const override;

        // 배치한 자리에서 실제로 선 종류다 (적응형이면 폭에 따라 다르다).
        [[nodiscard]] sheet_kind kind() const noexcept;
        // 배치한 시트 표면의 자리다 (물리 픽셀).
        [[nodiscard]] rect_f surface_bounds() const noexcept;

    private:
        sheet_host_config config_ {};
        ui_element* scrim_ { nullptr };
        ui_element* surface_ { nullptr };
        ui_element* handle_ { nullptr };
        ui_element* content_ { nullptr };
        sheet_kind kind_ { sheet_kind::bottom };
        // 배치에서 받은 표면 전체다. modal이면 자리 밖의 띠에도 scrim을 칠한다 (비면 자리 안만).
        rect_f screen_ {};
    };
}

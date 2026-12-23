#pragma once

#include "luil/app/app_host.h"
#include "luil/ui/field_popup.h"
#include "luil/ui/menu_bar_element.h"
#include "luil/ui/menu_element.h"

namespace luil {
    struct menu_popup_config
    {
        std::u8string id {};
        std::u8string anchor {};
        // 앵커 표면의 논리 픽셀이다. 포인터 좌표라면 해당 표면 배율로 나눈다.
        float x { 0.0f };
        float y { 0.0f };
        // 0이면 메뉴 글·아이콘·단축키 열을 측정해 정한다.
        float width { 0.0f };
        // 표면의 배율이다. tree를 이 배율로 배치하고, `width`가 0일 때 글 폭도 이 배율의 물리 글자 크기로 잰다
        // (그리는 크기와 같아야 가장 긴 항목이 말줄임되지 않는다). 0 이하거나 유한하지 않으면 1로 본다.
        float scale { 1.0f };
        std::function<input_action(popup_dismiss_reason)> dismiss {};
        // popup 창의 모서리다 (`ui_popup::corner`). 비어 있으면 `style`의 `popup.corner`다.
        //  - 둥근 창이 되면 메뉴의 사각 선을 끈다 (`menu_config::border`). 경계는 OS 테두리가 맡는다.
        std::optional<popup_corner> corner {};
        // popup의 경계다 (`ui_popup::border`). 끄면 메뉴 자신의 선도 긋지 않는다.
        bool border { true };
        // popup 뒤의 배경 효과다 (`ui_popup::backdrop`). 효과가 서면 메뉴 몸통이 효과를 비춘다. popup에는 `acrylic`만 선다.
        window_backdrop backdrop { window_backdrop::none };
        // 폭(`width`가 0일 때)을 잴 글 크기다 (논리 픽셀). 비어 있으면 `style`의 `metrics.body_font_size`다.
        //  - 항목은 popup tree의 스타일 크기로 그려진다. 다른 값을 주면 잰 폭과 그린 글이 어긋난다.
        std::optional<float> font_size {};
        // 폭을 잴 글 굵기다. 비어 있으면 `style`의 본문 굵기(`metrics.font_weights.body_text`)다.
        std::optional<font_weight> weight {};
        // 폭을 잴 함수다. 비어 있으면 `weight`를 건 UI 글꼴이다 (`styled_text_measurer`). 넣으면 `weight`는 쓰지 않는다.
        text_measurer measurer {};
        // 닫힌 필드 아래에 놓을 때의 앵커다 (`place_field_popup`). 값이 있으면 `x`·`y`는 쓰지 않는다.
        //  - 폭을 스스로 재는 곳이 `make_menu_popup`이라, 크기를 잰 뒤에 자리를 정한다. 앱이 같은 식을 되풀이하지 않는다.
        //  - `scale`은 앵커의 물리 픽셀을 논리 좌표로 옮기는 배율이기도 하다.
        std::optional<field_popup_anchor> below {};
        // 참이고 `below`가 있으면 메뉴가 `limit` 안에 서도록 높이 상한(`menu_config::maximum_height`)을 스스로 정한다
        // (docs/menu-scroll-design.md).
        //  - 아래에도 위에도 다 들지 않을 때만 정한다. 더 넓은 쪽의 높이가 상한이고, 메뉴는 그쪽에 서서 앵커를 덮지 않는다.
        //  - 앱이 `maximum_height`를 이미 주었으면 그대로 둔다. 상한이 선 메뉴는 안쪽이 흐르므로 `menu_config::scroll`을 함께 준다.
        //  - 여기서 정한 상한은 앱이 쥔 `menu_config`에 적히지 않는다. 흘린 양의 끝은 `menu_element::maximum_scroll_for(config)`가
        //    아니라 돌려받은 popup의 tree 뿌리(`menu_element::maximum_scroll()`)에서 읽는다.
        bool fit_to_limit { false };
        // 앱 스타일이다. 폭을 잴 글 크기·굵기, 모서리, popup tree의 배치와 그리기가 이 값을 쓴다. 위의 `font_size`·
        // `weight`·`corner`는 이 값을 덮는다.
        //  - 주인 tree의 것(`ui_tree::style`)이나 앱이 주 tree에 실은 포인터를 준다. 비어 있으면 내장 스타일로 재고
        //    모서리를 정하며 popup tree에 싣지 않는다. 싣지 않은 tree는 `ui_frame::style`(주 tree의 것)로 그려지므로
        //    스타일을 바꾼 앱이 비우면 잰 폭과 그린 글이 어긋난다.
        //  - 하위 메뉴(`make_submenu_popup`)는 비어 있으면 부모 popup tree의 것이다.
        std::shared_ptr<const ui_style> style {};
    };

    // 메뉴 높이·배율·분리 tree를 한곳에서 조립한다. 열림 상태와 명령 실행은 앱의 몫이다.
    // 반환한 popup을 ui_frame::popups에 싣고, 닫힘 메시지에서 목록에서 뺀다.
    [[nodiscard]] ui_popup make_menu_popup(menu_config menu, menu_popup_config popup);

    // 막대 항목 아래에 그 메뉴를 띄운다 (docs/menu-bar-design.md). 막대 상태의 `current`가 그 항목이다.
    //  - `popup.below`는 항목 자리와 `limit`(앵커 표면의 client 사각형, 물리 픽셀)으로 채운다. 간격은 0이라 메뉴가
    //    항목 바로 아래에 붙는다. 항목이 없으면 `popup.x`·`popup.y`를 그대로 쓴다.
    //  - dismiss는 Esc면 { current, false, keyboard }, 그 밖의 계기면 {}다. `menu.after_select`가 비면 {}로 채운다.
    //    막대에 `set_state`가 없으면 둘 다 건드리지 않는다.
    //  - `menu.owner`는 항목 키다. 나머지는 `make_menu_popup`이다.
    [[nodiscard]] ui_popup make_menu_bar_popup(const menu_bar_element& bar, menu_config menu, menu_popup_config popup, rect_f limit);

    // 부모 메뉴 popup의 `key` 항목 옆에 하위 메뉴 popup을 놓는다 (docs/menu-bar-design.md의 "하위 메뉴 놓기").
    //  - 항목의 자리는 부모 popup의 배치된 tree에서 읽는다. 둘레 여백·앞 항목 높이·설명 줄·구분선과 흘린 양을 앱이
    //    다시 세지 않는다. 하위 메뉴의 첫 항목 위 끝이 부모 항목의 위 끝과 같다.
    //  - 오른쪽에 들면 오른쪽, 아니면 왼쪽으로 뒤집는다. 둘 다 안 들면 오른쪽에 두고 `limit` 안으로 민다. 세로도
    //    `limit` 안으로 민다.
    //  - `limit`은 **부모 popup의 앵커 표면** 좌표(물리 픽셀)다 — 최상위 메뉴에 준 그 값이다. 하위 메뉴는 부모 popup에
    //    앵커하므로 안에서 옮겨 쓴다. 손주 메뉴에는 `limit`을 부모 popup의 자리(`x`·`y` × 배율)만큼 빼서 준다.
    //  - `popup.anchor`는 부모 popup id, `child.depth`·`parent_surface`·`anchor_key`는 부모를 따라 채운다. `child.items`가
    //    비었으면 부모 항목의 `children`이고, `child.owner`가 비었으면 `popup.id`, `show_access_underline`이 비었으면 부모 값이다.
    //    `popup.style`이 비었으면 부모 popup tree의 스타일이다.
    //  - `popup.fit_to_limit`이 참이고 하위 메뉴가 `limit`보다 길면 높이 상한을 둔다 (`maximum_height`, 안쪽이 흐른다).
    //  - `popup.x`·`y`·`below`는 쓰지 않는다. 부모 tree에 그 항목이 없으면 부모 오른쪽 위에 놓는다.
    [[nodiscard]] ui_popup make_submenu_popup(const ui_popup& parent, std::u8string_view key, menu_config child, menu_popup_config popup, rect_f limit);
}

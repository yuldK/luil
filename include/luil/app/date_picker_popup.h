#pragma once

#include "luil/app/app_host.h"
#include "luil/ui/calendar_element.h"
#include "luil/ui/field_popup.h"

#include <functional>
#include <optional>
#include <string>

namespace luil {
    // popup 안에서 달력을 두르는 여백이다 (논리 픽셀).
    inline constexpr float date_picker_popup_padding { 8.0f };

    struct date_picker_popup_config
    {
        std::u8string id {};
        // 앵커 표면이다. 비어 있으면 주 창이다.
        std::u8string anchor {};
        // 앵커 표면의 배율이다. tree를 이 배율로 배치하고 앵커의 물리 픽셀을 논리 좌표로 옮긴다.
        // 0 이하거나 유한하지 않으면 1로 본다.
        float scale { 1.0f };
        // 닫힌 칸 아래의 자리다 (`place_field_popup`). 아래가 모자라면 위로 뒤집힌다.
        field_popup_anchor below {};
        // 닫힘 계기의 메시지다. 달력 popup에는 글 칸이 없어 분할 버튼 표의 모든 계기에 닫는다 (창 이동·활성 전환도).
        //  - Esc(`escape_key`)로 닫을 때 앱은 칸으로 돌아오는 초점 요청을 싣는다. 다른 계기는 누른 자리가 초점을 가진다.
        //  - 초안이 없다. 커서는 값이 아니어서 닫아도 값은 그대로다.
        std::function<input_action(popup_dismiss_reason)> dismiss {};
        // popup 창의 모서리다. 비어 있으면 `style`의 `popup.corner`다.
        std::optional<popup_corner> corner {};
        // 앱 스타일이다. 모서리와 popup tree의 배치·그리기가 이 값을 쓴다.
        //  - 주인 tree의 것(`ui_tree::style`)이나 앱이 주 tree에 실은 포인터를 준다. 비어 있으면 모서리는 내장 스타일이고
        //    popup tree에는 싣지 않는다 (그 tree는 `ui_frame::style`로 그려진다).
        std::shared_ptr<const ui_style> style {};
    };

    // 달력 popup을 조립한다 (`make_color_picker_popup`과 같은 꼴, docs/date-picker-design.md).
    //  - 크기는 `calendar_element::size_for`에 여백을 더한 논리 상수의 합이다. 글 폭을 재지 않아 배율이 달라도 잘리지 않는다.
    //  - tree를 `scale`로 배치하고 `place_field_popup`으로 자리를 놓는다. 바탕 판이 popup 전체를 칠하고 여백의 누름을 흡수한다.
    //  - 열림 상태와 초점 요청은 앱의 몫이다. 열 때 popup 표면의 커서 날(`calendar_element::day_id`)로 초점을 옮긴다.
    //    날을 고르면(`calendar_config::select`) 앱이 값을 바꾸고 닫고 칸으로 초점을 돌린다.
    [[nodiscard]] ui_popup make_date_picker_popup(calendar_config calendar, date_picker_popup_config popup);
}

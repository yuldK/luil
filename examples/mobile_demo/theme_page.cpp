#include "mobile_demo/theme_page.h"

#include "luil/theme/ui_theme.h"
#include "luil/ui/theme_picker_element.h"

#include <algorithm>
#include <memory>
#include <string>
#include <utility>

namespace mobile_demo {
    bool theme_page::handle(const luil::app_message& message)
    {
        if (const auto* const theme { message.get<theme_intent>() }; theme != nullptr)
        {
            appearance_.theme = theme->theme;
            return true;
        }
        if (const auto* const accent { message.get<accent_intent>() }; accent != nullptr)
        {
            appearance_.accent_id = accent->id;
            return true;
        }
        return false;
    }

    page_content theme_page::build(const float width, const float scale)
    {
        static_cast<void>(scale);

        // 테마 선호는 라이브러리의 테마 카드로 그린다. 글을 주지 않아 기기 페이지에서 고른 언어의 기본 문구를 따른다.
        const float themes_width { width - 2.0f * page_padding };
        luil::theme_picker_config themes {};
        themes.owner = u8"theme";
        themes.selected = appearance_.theme;
        themes.accent_id = appearance_.accent_id;
        // 폰 폭에서도 세 장이 한 줄에 들게 줄인다. 다음 줄로 넘기면 왼쪽에 두 장만 서서 화면을 많이 먹는다.
        themes.card_width = std::min(themes.card_width, (themes_width - 2.0f * themes.gap) / 3.0f);
        themes.select = [](const luil::theme_preference value) { return luil::make_app_action(theme_intent { value }); };
        const float themes_height { luil::theme_picker_element::height_for(themes, themes_width) };

        page_column column { u8"theme" };
        column.note(u8"theme-hint", u8"테마 선호");
        column.gap(6.0f);
        column.add(std::make_unique<luil::theme_picker_element>(std::move(themes)), themes_height, themes_width);
        column.gap(8.0f);
        column.note(u8"theme-bars", u8"상태 표시줄 아이콘도 바탕을 따른다.");
        column.gap(20.0f);

        // 고른 색의 이름이다. 견본의 이름은 데스크톱에서 tooltip으로 보이지만 손가락에는 hover가 없다.
        column.note(u8"accent-hint", u8"키 컬러 — " + std::u8string { luil::accent_label(luil::accent_for(appearance_.accent_id)) });
        column.gap(8.0f);

        // 시스템 항목이 먼저, 그 뒤가 카탈로그다. Android 12부터는 배경화면에서 뽑은 동적 색이 "시스템" 항목이 된다. 읽지
        // 못한 기기에서는 항목이 서지 않는다.
        luil::accent_picker_config accents {};
        accents.owner = u8"accent";
        accents.selected = appearance_.accent_id;
        // 데스크톱에서 띄워도 손가락 크기로 보이게 스타일의 크기 대신 적는다.
        accents.swatch_size = 40.0f;
        accents.swatch_gap = 10.0f;
        accents.select = [](const std::u8string& id) { return luil::make_app_action(accent_intent { id }); };
        const float accents_height { luil::accent_picker_element::height_for(accents, themes_width) };
        column.add(std::make_unique<luil::accent_picker_element>(std::move(accents)), accents_height, themes_width);
        return column.finish();
    }
}

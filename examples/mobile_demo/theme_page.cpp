#include "mobile_demo/theme_page.h"

#include "luil/theme/ui_theme.h"
#include "luil/ui/choice_group_element.h"
#include "luil/ui/theme_picker_element.h"

#include <algorithm>
#include <memory>
#include <string>
#include <utility>

namespace mobile_demo {
    namespace {
        // 선택지의 값은 항목 id가 되므로 다른 묶음과 겹치지 않게 앞에 붙인다.
        constexpr std::u8string_view color_cell_prefix { u8"color-" };
    }

    theme_page::theme_page()
        : style_ { luil::style_preset(color_scheme_) }
    {
    }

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
        if (const auto* const scheme { message.get<color_scheme_intent>() }; scheme != nullptr)
        {
            // 모르는 id는 지금 것을 둔다.
            if (std::shared_ptr<const luil::ui_style> style { luil::style_preset(scheme->id, u8"default") }; style != nullptr)
            {
                color_scheme_ = scheme->id;
                style_ = std::move(style);
            }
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
        themes.style = style_;
        // 폰 폭에서도 세 장이 한 줄에 들게 줄인다. 다음 줄로 넘기면 왼쪽에 두 장만 서서 화면을 많이 먹는다.
        themes.card_width = std::min(themes.card_width, (themes_width - 2.0f * themes.gap) / 3.0f);
        themes.select = [](const luil::theme_preference value) { return luil::make_app_action(theme_intent { value }); };
        const float themes_height { luil::theme_picker_element::height_for(themes, themes_width) };

        page_column column { u8"theme", width, scale };
        column.note(u8"theme-hint", u8"테마 선호");
        column.gap(6.0f);
        column.add(std::make_unique<luil::theme_picker_element>(std::move(themes)), themes_height, themes_width);
        column.gap(8.0f);
        column.note(u8"theme-bars", u8"상태 표시줄 아이콘도 바탕을 따른다.");
        column.gap(20.0f);

        // 색 테마의 목록은 라이브러리에서 받는다. 앱이 등록한 것도 여기 선다.
        luil::choice_group_config schemes {};
        schemes.owner = u8"color-scheme";
        schemes.name = u8"색 테마";
        schemes.style = luil::choice_style::radio;
        for (const luil::style_preset_info& scheme : luil::color_schemes())
            schemes.items.push_back({ std::u8string { color_cell_prefix } + scheme.id, scheme.label });
        schemes.selected = std::u8string { color_cell_prefix } + color_scheme_;
        schemes.select = [](const std::u8string& value) { return luil::make_app_action(color_scheme_intent { value.substr(color_cell_prefix.size()) }); };
        const float schemes_height { luil::choice_group_element::height_for(schemes, style_->metrics) };
        column.note(u8"color-scheme-hint", u8"색 테마");
        column.gap(6.0f);
        column.add(std::make_unique<luil::choice_group_element>(std::move(schemes)), schemes_height, themes_width);
        column.gap(20.0f);

        // 고른 색의 이름이다. 견본의 이름은 데스크톱에서 tooltip으로 보이지만 손가락에는 hover가 없다.
        column.note(u8"accent-hint", u8"키 컬러 — " + std::u8string { luil::accent_label(luil::accent_for(*style_, appearance_.accent_id)) });
        column.gap(8.0f);

        // 시스템 항목이 먼저, 그 뒤가 카탈로그다. Android 12부터는 배경화면에서 뽑은 동적 색이 "시스템" 항목이 된다. 읽지
        // 못한 기기에서는 항목이 서지 않는다.
        luil::accent_picker_config accents {};
        accents.owner = u8"accent";
        accents.selected = appearance_.accent_id;
        accents.style = style_;
        // 데스크톱에서 띄워도 손가락 크기로 보이게 스타일의 크기 대신 적는다.
        accents.swatch_size = 40.0f;
        accents.swatch_gap = 10.0f;
        accents.select = [](const std::u8string& id) { return luil::make_app_action(accent_intent { id }); };
        const float accents_height { luil::accent_picker_element::height_for(accents, themes_width, style_->metrics) };
        column.add(std::make_unique<luil::accent_picker_element>(std::move(accents)), accents_height, themes_width);
        return column.finish();
    }
}

#include "mobile_demo/theme_page.h"

#include "luil/theme/ui_theme.h"
#include "luil/ui/check_element.h"
#include "luil/ui/choice_group_element.h"
#include "luil/ui/dialog_elements.h"
#include "luil/ui/dropdown_element.h"
#include "luil/ui/font_scale.h"
#include "luil/ui/stack_element.h"
#include "luil/ui/theme_picker_element.h"

#include <algorithm>
#include <memory>
#include <string>
#include <utility>

namespace mobile_demo {
    namespace {
        // 선택지의 값은 항목 id가 되므로 다른 묶음과 겹치지 않게 앞에 붙인다.
        constexpr std::u8string_view color_cell_prefix { u8"color-" };
        constexpr std::u8string_view shape_cell_prefix { u8"shape-" };
    }

    theme_page::theme_page()
    {
        // 손가락으로 쓰는 앱이라 손가락용 모양 세트로 시작한다. 내장 기본의 크기는 어느 플랫폼에서나 데스크톱의 것이다.
        // 프리셋을 넣지 않은 빌드에는 그 모양 세트가 없어 기본으로 물러선다.
        if (choose(u8"default", u8"touch") == false)
            choose(u8"default", u8"default");
    }

    bool theme_page::choose(const std::u8string& color_scheme, const std::u8string& shape_style)
    {
        std::shared_ptr<const luil::ui_style> style { luil::style_preset(color_scheme, shape_style) };
        if (style == nullptr)
            return false;
        color_scheme_ = color_scheme;
        shape_style_ = shape_style;
        style_ = std::move(style);
        return true;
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
            choose(scheme->id, shape_style_);
            return true;
        }
        if (const auto* const shape { message.get<shape_style_intent>() }; shape != nullptr)
        {
            choose(color_scheme_, shape->id);
            return true;
        }
        if (message.get<shape_sample_intent>() != nullptr)
        {
            ++sample_presses_;
            return true;
        }
        return false;
    }

    page_content theme_page::build(const float width, const float scale)
    {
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
        const luil::ui_metrics row_metrics { pressable_metrics(style_->metrics) };
        const float schemes_height { luil::choice_group_element::height_for(schemes, row_metrics) };
        column.note(u8"color-scheme-hint", u8"색 테마");
        column.gap(6.0f);
        column.add(make_pressable(std::make_unique<luil::choice_group_element>(std::move(schemes)), row_metrics), schemes_height, themes_width);
        column.gap(20.0f);

        // 모양 세트의 목록도 라이브러리에서 받는다. 고르면 모든 페이지의 줄 높이와 컨트롤 크기가 함께 바뀐다.
        luil::choice_group_config shapes {};
        shapes.owner = u8"shape-style";
        shapes.name = u8"모양 세트";
        shapes.style = luil::choice_style::radio;
        for (const luil::style_preset_info& shape : luil::shape_styles())
            shapes.items.push_back({ std::u8string { shape_cell_prefix } + shape.id, shape.label });
        shapes.selected = std::u8string { shape_cell_prefix } + shape_style_;
        shapes.select = [](const std::u8string& value) { return luil::make_app_action(shape_style_intent { value.substr(shape_cell_prefix.size()) }); };
        const float shapes_height { luil::choice_group_element::height_for(shapes, row_metrics) };
        column.note(u8"shape-style-hint", u8"모양 세트");
        column.gap(6.0f);
        column.add(make_pressable(std::make_unique<luil::choice_group_element>(std::move(shapes)), row_metrics), shapes_height, themes_width);
        column.gap(12.0f);
        column.wrapped_note(u8"shape-sample-hint", u8"견본: 모양 세트가 정한 높이 그대로 그린 컨트롤이다. 모바일에서는 그림보다 넓은 자리로 눌린다.", width, scale);
        add_shape_sample(column);
        column.note(u8"shape-sample-count", u8"견본을 누른 횟수: " + to_u8(sample_presses_));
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

    void theme_page::add_shape_sample(page_column& column) const
    {
        // 다른 줄은 `pressable_height`와 `make_pressable`이 손가락 높이까지 키우므로, 스타일을 손대지 않은 앱의 컨트롤이 어떻게 서는지는 이
        // 줄에서만 보인다. 넓힌 누름 자리가 이웃과 겹치지 않게 사이와 위아래를 띄운다.
        constexpr float sample_gap { 16.0f };
        const luil::ui_control_sizes& sizes { style_->metrics.controls };
        const float control_height { luil::scaled_control_height(sizes.control_height) };
        const luil::ui_action press { luil::make_message_action(shape_sample_intent {}) };

        luil::check_config check {};
        check.owner = u8"shape-sample-check";
        check.label = u8"확인란";
        check.checked = sample_presses_ % 2 != 0;
        check.toggle = press;
        const float check_height { luil::check_element::height_for(check, style_->metrics) };

        luil::dropdown_config dropdown {};
        dropdown.owner = u8"shape-sample-dropdown";
        dropdown.text = u8"고르기";
        dropdown.toggle = press;

        auto button_sample { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_layout, u8"shape-sample-button" }, luil::text_button_config { .text = u8"단추" }) };
        button_sample->set_action(luil::ui_trigger::left_click, press);
        button_sample->set_access_name(u8"견본 단추");
        auto check_sample { std::make_unique<luil::check_element>(std::move(check)) };
        check_sample->set_access_name(u8"견본 확인란");
        auto dropdown_sample { std::make_unique<luil::dropdown_element>(std::move(dropdown)) };
        dropdown_sample->set_access_name(u8"견본 드롭다운");

        luil::stack_config row_config {};
        row_config.direction = luil::stack_direction::row;
        row_config.spacing = sample_gap;
        row_config.cross_alignment = luil::stack_alignment::center;
        auto row { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, u8"shape-sample" }, row_config) };
        row->add(std::move(button_sample), { .weight = 1.0f, .cross_length = control_height });
        row->add(std::move(check_sample), { .weight = 1.0f, .cross_length = check_height });
        row->add(std::move(dropdown_sample), { .weight = 1.0f, .cross_length = control_height });
        column.gap(sample_gap);
        column.add(std::move(row), std::max(control_height, check_height));
        column.gap(sample_gap);
    }
}

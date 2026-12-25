#include "demo/theme_page.h"

#include "luil/app/menu_popup.h"
#include "luil/generated/codicons.h"
#include "luil/ui/caption_element.h"
#include "luil/ui/choice_group_element.h"
#include "luil/ui/dialog_elements.h"
#include "luil/ui/font_scale.h"
#include "luil/ui/split_button_element.h"
#include "luil/ui/theme_picker_element.h"

#include <algorithm>
#include <utility>

namespace demo {
    namespace {
        [[nodiscard]] std::u8string backdrop_key(const luil::window_backdrop backdrop)
        {
            switch (backdrop)
            {
            case luil::window_backdrop::mica:
                return u8"mica";
            case luil::window_backdrop::mica_alt:
                return u8"mica_alt";
            case luil::window_backdrop::acrylic:
                return u8"acrylic";
            default:
                return u8"none";
            }
        }

        // 고르기 묶음마다 키 앞에 `window-`·`popup-` 같은 머리를 붙인다 (`backdrop_choice`). 머리는 떼고 읽는다.
        [[nodiscard]] luil::window_backdrop backdrop_from_key(std::u8string_view key)
        {
            if (const std::size_t prefix { key.rfind(u8'-') }; prefix != std::u8string_view::npos)
                key.remove_prefix(prefix + 1);
            if (key == u8"mica")
                return luil::window_backdrop::mica;
            if (key == u8"mica_alt")
                return luil::window_backdrop::mica_alt;
            if (key == u8"acrylic")
                return luil::window_backdrop::acrylic;
            return luil::window_backdrop::none;
        }

        // 설정 파일에 적는 테마 선호의 이름이다.
        constexpr std::pair<luil::theme_preference, std::u8string_view> theme_keys[] {
            { luil::theme_preference::system, u8"system" },
            { luil::theme_preference::light, u8"light" },
            { luil::theme_preference::dark, u8"dark" },
        };

        // 라이브러리가 알린 상태를 사람의 말로 옮긴다. 서지 않은 까닭은 사용자가 할 수 있는 일과 함께 적는다.
        [[nodiscard]] std::u8string backdrop_status_text(const std::optional<luil::backdrop_report>& report)
        {
            if (report.has_value() == false)
                return u8"상태: 아직 알림이 없다.";
            switch (report->status)
            {
            case luil::backdrop_status::off:
                return u8"상태: 효과를 쓰지 않는다.";
            case luil::backdrop_status::applied:
                return u8"상태: 효과가 켜졌다.";
            case luil::backdrop_status::unsupported_presentation:
                return u8"상태: 레이어드 표시에서는 이 효과를 쓸 수 없다. Acrylic은 된다.";
            case luil::backdrop_status::unsupported_system:
                return u8"상태: 이 Windows는 이 효과를 지원하지 않는다.";
            case luil::backdrop_status::transparency_disabled:
                return u8"상태: Windows 설정의 투명 효과가 꺼져 있다.";
            case luil::backdrop_status::high_contrast:
                return u8"상태: 고대비에서는 효과를 깔지 않는다.";
            case luil::backdrop_status::remote_session:
                return u8"상태: 원격 데스크톱에서는 효과가 그려지지 않는다.";
            }
            return {};
        }

        // 실행 중에 더해 보이는 앱 강조색이다. 키 색 하나만 주면 테마마다 그 테마의 사다리로 선다.
        constexpr char8_t app_accent_label[] { u8"자두" };
        constexpr luil::ui_color app_accent_key { 0xFF8E4585U };
        // 색 테마와 모양 세트를 나란히 놓을 수 있는 가장 좁은 폭이다.
        constexpr float preset_columns_width { 440.0f };
        constexpr float preset_title_height { 20.0f };
        constexpr float preset_help_height { 18.0f };

        // 프리셋 목록 하나의 라디오 묶음이다. 목록은 라이브러리가 준 것이라 앱이 id를 적지 않는다. 두 묶음의 항목 id가
        // 겹치지 않게 값에 머리를 붙인다.
        [[nodiscard]] luil::choice_group_config preset_choice(std::u8string owner, std::u8string name, const std::u8string& prefix, const std::vector<luil::style_preset_info>& presets, const std::u8string& selected)
        {
            luil::choice_group_config choice {};
            choice.owner = std::move(owner);
            choice.name = std::move(name);
            for (const luil::style_preset_info& preset : presets)
                choice.items.push_back({ prefix + preset.id, preset.label });
            choice.selected = prefix + selected;
            return choice;
        }

        // 고른 프리셋의 설명이다.
        [[nodiscard]] std::u8string preset_description(const std::vector<luil::style_preset_info>& presets, const std::u8string& selected)
        {
            for (const luil::style_preset_info& preset : presets)
                if (preset.id == selected)
                    return preset.description;
            return {};
        }

        // 제목, 라디오 묶음, 고른 것의 설명을 위에서 아래로 쌓은 한 칸이다.
        [[nodiscard]] std::unique_ptr<luil::stack_element> preset_column(
            const std::u8string& owner, std::u8string title, std::u8string description, luil::choice_group_config choice, const float choice_height)
        {
            auto column { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, owner + u8"-column" }, luil::stack_config {}) };
            column->add_fit(make_sentence({ kind_text, owner + u8"-title" }, std::move(title), 12.0f, luil::label_color_role::primary, preset_title_height));
            column->add(std::make_unique<luil::choice_group_element>(std::move(choice)), choice_height);
            column->add_fit(make_sentence({ kind_text, owner + u8"-help" }, std::move(description), 11.0f, luil::label_color_role::dim, preset_help_height));
            return column;
        }

        // 견본 보조 창의 id·처음 크기다. 상태 보고의 `surface`가 이 id다.
        constexpr char8_t sample_window_id[] { u8"backdrop-sample" };
        constexpr float sample_window_width { 360.0f };
        constexpr float sample_window_height { 220.0f };

        [[nodiscard]] luil::caption_config make_sample_caption()
        {
            luil::caption_config caption {};
            caption.title = u8"배경 효과 견본";
            caption.buttons = { .minimize = false, .maximize = false, .close = true };
            caption.close_tooltip = u8"닫기";
            return caption;
        }

        // 효과 고르기 묶음이다. 항목의 접근성 id는 키에서 나오므로, 한 페이지의 묶음끼리 키가 겹치지 않게 머리를 붙인다
        // (`prefix`, 주 창 묶음은 비운다 — 지금까지의 id다).
        [[nodiscard]] luil::choice_group_config backdrop_choice(std::u8string owner, std::u8string name, const std::u8string& prefix, const luil::window_backdrop selected)
        {
            luil::choice_group_config choice {};
            choice.owner = std::move(owner);
            choice.name = std::move(name);
            choice.style = luil::choice_style::toggle;
            choice.items = { { prefix + u8"none", u8"없음" }, { prefix + u8"mica", u8"Mica" }, { prefix + u8"mica_alt", u8"Mica Alt" }, { prefix + u8"acrylic", u8"Acrylic" } };
            choice.selected = prefix + backdrop_key(selected);
            return choice;
        }
    }

    theme_page::theme_page()
    {
        compose_style();
    }

    void theme_page::compose_style()
    {
        std::shared_ptr<const luil::ui_style> style { luil::style_preset(color_scheme_, shape_style_) };
        // 고른 뒤에 등록을 거둔 프리셋은 합칠 수 없다. 기본으로 선다.
        if (style == nullptr)
            style = luil::style_preset(u8"default");
        // 강조색 목록은 색 테마마다 따로라, 테마를 바꿀 때마다 앱의 색을 다시 싣는다.
        if (app_accent_added_)
        {
            const luil::accent_key own[] { { std::u8string { app_accent_id }, app_accent_label, app_accent_key } };
            style = luil::with_accents(*style, own);
        }
        style_ = std::move(style);
    }

    std::u8string theme_page::settings_text() const
    {
        std::u8string text {};
        const auto add = [&text](const std::u8string_view name, const std::u8string_view value) {
            text += name;
            text += u8'=';
            text += value;
            text += u8'\n';
        };
        for (const auto& [theme, key] : theme_keys)
            if (theme == appearance_.theme)
                add(u8"theme", key);
        add(u8"accent", appearance_.accent_id);
        add(u8"color_scheme", color_scheme_);
        add(u8"shape_style", shape_style_);
        add(u8"app_accent", app_accent_added_ ? u8"1" : u8"0");
        return text;
    }

    void theme_page::restore_settings(std::u8string_view text)
    {
        while (text.empty() == false)
        {
            const std::size_t end { text.find(u8'\n') };
            std::u8string_view line { text.substr(0, end) };
            text.remove_prefix(end == std::u8string_view::npos ? text.size() : end + 1);
            // 편집기가 CRLF로 다시 저장한 파일도 읽는다.
            if (line.empty() == false && line.back() == u8'\r')
                line.remove_suffix(1);

            const std::size_t separator { line.find(u8'=') };
            if (separator == std::u8string_view::npos)
                continue;
            const std::u8string_view name { line.substr(0, separator) };
            const std::u8string_view value { line.substr(separator + 1) };
            if (name == u8"theme")
            {
                for (const auto& [theme, key] : theme_keys)
                    if (value == key)
                        appearance_.theme = theme;
            }
            else if (name == u8"accent")
            {
                // 모르는 강조색 id도 둔다. 화면에는 테마의 기본색이 서고 그 색이 다시 생기면 고른 색이 선다.
                appearance_.accent_id = value;
            }
            else if (name == u8"color_scheme")
            {
                if (luil::find_color_scheme(value) != nullptr)
                    color_scheme_ = value;
            }
            else if (name == u8"shape_style")
            {
                if (luil::find_shape_style(value) != nullptr)
                    shape_style_ = value;
            }
            else if (name == u8"app_accent")
            {
                if (value == u8"0" || value == u8"1")
                    app_accent_added_ = value == u8"1";
            }
        }
        compose_style();
    }

    bool theme_page::handle(const luil::app_message& message)
    {
        if (const auto* const scroll { message.get<theme_scroll_intent>() }; scroll != nullptr)
        {
            scroll_ = std::max(0.0f, scroll_ + scroll->delta);
            return true;
        }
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
            // 목록에 없는 id는 지금 것을 둔다.
            if (luil::find_color_scheme(scheme->id) != nullptr)
            {
                color_scheme_ = scheme->id;
                compose_style();
            }
            return true;
        }
        if (const auto* const shape { message.get<shape_style_intent>() }; shape != nullptr)
        {
            if (luil::find_shape_style(shape->id) != nullptr)
            {
                shape_style_ = shape->id;
                compose_style();
            }
            return true;
        }
        if (const auto* const own { message.get<app_accent_intent>() }; own != nullptr)
        {
            // 뺀 색을 골라 둔 채여도 id는 둔다. 화면에는 테마의 기본 강조색이 서고, 다시 더하면 고른 색이 선다.
            app_accent_added_ = own->added;
            compose_style();
            return true;
        }
        if (const auto* const backdrop { message.get<backdrop_intent>() }; backdrop != nullptr)
        {
            backdrop_ = backdrop->backdrop;
            return true;
        }
        if (const auto* const report { message.get<backdrop_report_intent>() }; report != nullptr)
        {
            if (report->report.surface.empty())
                report_ = report->report;
            else if (report->report.surface == sample_window_id)
                sample_report_ = report->report;
            return true;
        }
        if (const auto* const backdrop { message.get<sample_window_backdrop_intent>() }; backdrop != nullptr)
        {
            sample_window_backdrop_ = backdrop->backdrop;
            return true;
        }
        if (const auto* const backdrop { message.get<sample_popup_backdrop_intent>() }; backdrop != nullptr)
        {
            sample_popup_backdrop_ = backdrop->backdrop;
            return true;
        }
        if (const auto* const toggle { message.get<sample_window_toggle_intent>() }; toggle != nullptr)
        {
            sample_window_open_ = toggle->open;
            // 창을 다시 만들면 상태도 처음부터 다시 온다.
            if (sample_window_open_ == false)
            {
                sample_report_.reset();
                sample_metrics_ = {};
            }
            return true;
        }
        if (const auto* const metrics { message.get<sample_window_metrics_intent>() }; metrics != nullptr)
        {
            sample_metrics_ = *metrics;
            return true;
        }
        if (const auto* const toggle { message.get<sample_menu_toggle_intent>() }; toggle != nullptr)
        {
            sample_menu_open_ = toggle->open;
            return true;
        }
        return false;
    }

    std::vector<luil::ui_window> theme_page::make_windows() const
    {
        std::vector<luil::ui_window> windows {};
        if (sample_window_open_ == false)
            return windows;
        luil::ui_window window {};
        window.id = sample_window_id;
        window.caption = make_sample_caption();
        window.x = 80.0f;
        window.y = 80.0f;
        window.width = sample_window_width;
        window.height = sample_window_height;
        window.minimum_width = 240.0f;
        window.minimum_height = 160.0f;
        window.tree = make_sample_tree();
        window.metrics = [](const float width, const float height, const float scale) { return luil::app_message { sample_window_metrics_intent { width, height, scale } }; };
        window.close = [] { return luil::make_app_action(sample_window_toggle_intent { false }); };
        window.backdrop = sample_window_backdrop_;
        windows.push_back(std::move(window));
        return windows;
    }

    std::shared_ptr<const luil::ui_tree> theme_page::make_sample_tree() const
    {
        // metrics가 오기 전(창이 만들어지는 그 frame)에는 요청 크기로 배치한다.
        const float scale { sample_metrics_.scale > 0.0f ? sample_metrics_.scale : 1.0f };
        const float width { sample_metrics_.width > 0.0f ? sample_metrics_.width : sample_window_width * scale };
        const float height { sample_metrics_.height > 0.0f ? sample_metrics_.height : sample_window_height * scale };
        auto root { std::make_unique<luil::root_element>(sample_window_id) };
        root->arrange({ .slot = { 0.0f, 0.0f, width, height }, .scale = scale, .style = style_.get() });

        const luil::caption_config caption_config { make_sample_caption() };
        const float caption_height { luil::caption_element::height_for(caption_config) * scale };
        auto caption { std::make_unique<luil::caption_element>(caption_config) };
        caption->arrange({ .slot = { 0.0f, 0.0f, width, caption_height }, .scale = scale, .style = style_.get() });
        root->add(std::move(caption));

        // 창 바탕은 효과를 비추고, 입력칸 같은 표면은 그대로 불투명하다.
        luil::stack_config config {};
        config.padding = luil::edge_insets::all(16.0f);
        auto column { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, u8"backdrop-sample" }, config) };
        column->add_fit(make_sentence({ kind_text, u8"backdrop-sample-hint" }, u8"창 바탕이 효과를 비춘다. 아래 칸은 불투명하다.", 11.0f, luil::label_color_role::dim, 18.0f));
        column->add_gap(8.0f);
        column->add_fit(make_sentence({ kind_text, u8"backdrop-sample-status" }, backdrop_status_text(sample_report_), 11.0f, luil::label_color_role::dim, 18.0f));
        column->arrange({ .slot = { 0.0f, caption_height, width, height - caption_height }, .scale = scale, .style = style_.get() });
        root->add(std::move(column));
        return std::make_shared<const luil::ui_tree>(std::move(root), style_);
    }

    std::vector<luil::ui_popup> theme_page::make_popups(const float scale) const
    {
        std::vector<luil::ui_popup> popups {};
        if (sample_menu_open_ == false || sample_menu_button_ == nullptr)
            return popups;
        luil::menu_config menu {};
        menu.owner = u8"backdrop-menu";
        menu.items = {
            { u8"first", u8"메뉴 바탕이 효과를 비춘다", luil::codicons::icon_color_mode },
            { u8"second", u8"항목은 그대로 고를 수 있다", luil::codicons::icon_check },
            { u8"close", u8"닫기", luil::codicons::icon_close },
        };
        menu.select = [](const std::u8string&) { return luil::make_app_action(sample_menu_toggle_intent { false }); };
        const luil::rect_f button { sample_menu_button_->bounds() };
        luil::menu_popup_config config {};
        config.id = u8"backdrop-menu";
        config.x = button.x / scale;
        config.y = (button.y + button.height) / scale + 2.0f;
        config.scale = scale;
        config.dismiss = [](const luil::popup_dismiss_reason) { return luil::make_app_action(sample_menu_toggle_intent { false }); };
        config.backdrop = sample_popup_backdrop_;
        config.style = style_;
        popups.push_back(luil::make_menu_popup(std::move(menu), std::move(config)));
        return popups;
    }

    std::unique_ptr<luil::ui_element> theme_page::build(const float width, const float height, const float scale)
    {
        sample_menu_button_ = nullptr;
        static_cast<void>(height);
        // 카드 안의 element가 실제로 받는 폭이다. 테마 카드와 견본은 이 폭으로 줄 수를 정한다.
        const float content_width { page_layout::card_content_width(width) };
        page_layout page { u8"theme", width, scale };
        page.heading(std::u8string { navigation_label(page_theme) }, u8"고른 값은 화면 전체에 바로 적용된다.");

        page.begin_card(u8"테마");
        luil::theme_picker_config themes {};
        themes.owner = u8"theme";
        themes.selected = appearance_.theme;
        themes.accent_id = appearance_.accent_id;
        themes.style = style_;
        themes.select = [](const luil::theme_preference value) { return luil::make_app_action(theme_intent { value }); };
        const float themes_height { luil::theme_picker_element::height_for(themes, content_width) };
        page.add(std::make_unique<luil::theme_picker_element>(std::move(themes)), themes_height);
        page.gap(6.0f);
        page.add_fit(make_sentence({ kind_text, u8"theme-system-help" }, u8"'시스템'을 고르면 Windows의 앱 모드를 따른다.", 11.0f, luil::label_color_role::dim, 18.0f));
        page.end_card();

        // 색 테마와 모양 세트는 따로 고른다. 목록이 `default` 하나뿐인 빌드에서도 같은 화면이 선다.
        page.begin_card(u8"색 테마와 모양", u8"색과 치수를 따로 골라 합친다. 보조 창과 메뉴도 같은 스타일을 쓴다.");
        const std::vector<luil::style_preset_info> scheme_list { luil::color_schemes() };
        const std::vector<luil::style_preset_info> shape_list { luil::shape_styles() };
        luil::choice_group_config schemes { preset_choice(u8"color-scheme", u8"색 테마", u8"color-", scheme_list, color_scheme_) };
        schemes.select = [](const std::u8string& value) { return luil::make_app_action(color_scheme_intent { value.substr(std::u8string_view { u8"color-" }.size()) }); };
        luil::choice_group_config shapes { preset_choice(u8"shape-style", u8"모양 세트", u8"shape-", shape_list, shape_style_) };
        shapes.select = [](const std::u8string& value) { return luil::make_app_action(shape_style_intent { value.substr(std::u8string_view { u8"shape-" }.size()) }); };
        const float schemes_height { luil::choice_group_element::height_for(schemes, style_->metrics) };
        const float shapes_height { luil::choice_group_element::height_for(shapes, style_->metrics) };
        auto scheme_column { preset_column(u8"color-scheme", u8"색 테마", preset_description(scheme_list, color_scheme_), std::move(schemes), schemes_height) };
        auto shape_column { preset_column(u8"shape-style", u8"모양 세트", preset_description(shape_list, shape_style_), std::move(shapes), shapes_height) };
        if (content_width >= preset_columns_width)
        {
            constexpr float columns_spacing { 16.0f };
            const float column_width { (content_width - columns_spacing) / 2.0f };
            const float columns_height { std::max(fitted_height(*scheme_column, column_width, scale), fitted_height(*shape_column, column_width, scale)) };
            const luil::stack_config columns_config { .direction = luil::stack_direction::row, .spacing = columns_spacing };
            auto columns { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, u8"preset-columns" }, columns_config) };
            columns->add_flexible(std::move(scheme_column));
            columns->add_flexible(std::move(shape_column));
            page.add(std::move(columns), columns_height);
        }
        else
        {
            page.add_fit(std::move(scheme_column));
            page.gap(8.0f);
            page.add_fit(std::move(shape_column));
        }
        page.end_card();

        page.begin_card(u8"강조색 · " + std::u8string { luil::accent_label(luil::accent_for(*style_, appearance_.accent_id)) });
        luil::accent_picker_config accents {};
        accents.owner = u8"accent";
        accents.selected = appearance_.accent_id;
        accents.style = style_;
        accents.select = [](const std::u8string& key) { return luil::make_app_action(accent_intent { key }); };
        const float accents_height { luil::accent_picker_element::height_for(accents, content_width, style_->metrics) };
        page.add(std::make_unique<luil::accent_picker_element>(std::move(accents)), accents_height);
        page.gap(6.0f);
        page.add_fit(make_sentence({ kind_text, u8"accent-help" }, u8"강조색은 기본 단추 · 선택 · 초점 테에 함께 쓰인다.", 11.0f, luil::label_color_role::dim, 18.0f));
        page.gap(8.0f);
        luil::text_button_config own_config {};
        own_config.text = app_accent_added_ ? u8"앱 강조색 '자두' 빼기" : u8"앱 강조색 '자두' 더하기";
        auto own_button { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_tool_toggle, u8"app-accent" }, std::move(own_config)) };
        own_button->set_cursor(luil::ui_cursor::hand);
        own_button->set_action(luil::ui_trigger::left_click, luil::make_message_action(app_accent_intent { app_accent_added_ == false }));
        const float button_height { luil::scaled_control_height(style_->metrics.controls.control_height) };
        page.add(std::move(own_button), { .length = button_height, .cross_length = 200.0f });
        page.gap(6.0f);
        page.add_fit(make_sentence({ kind_text, u8"app-accent-help" }, u8"실행 중에 더한 색은 색 테마를 바꿔도 남는다.", 11.0f, luil::label_color_role::dim, 18.0f));
        page.end_card();

        // 주 창 뒤의 배경 효과다. 효과가 선 창만 바탕과 캡션이 옅어지고, 서지 않으면 까닭을 라이브러리가 알린다.
        page.begin_card(u8"창 배경 효과", u8"창 뒤에 효과를 깐다. 표면과 입력칸은 그대로 불투명하다.");
        luil::choice_group_config backdrops { backdrop_choice(u8"backdrop", u8"창 배경 효과", {}, backdrop_) };
        backdrops.select = [](const std::u8string& value) { return luil::make_app_action(backdrop_intent { backdrop_from_key(value) }); };
        const float backdrops_height { luil::choice_group_element::height_for(backdrops, style_->metrics) };
        page.add(std::make_unique<luil::choice_group_element>(std::move(backdrops)), backdrops_height);
        page.gap(6.0f);
        page.add_fit(make_sentence({ kind_text, u8"backdrop-status" }, backdrop_status_text(report_), 11.0f, luil::label_color_role::dim, 18.0f));
        page.end_card();

        // 보조 창과 popup도 같은 값으로 고른다. 길은 표면마다 라이브러리가 정한다 — popup은 활성화되지 않아 Acrylic만 선다.
        page.begin_card(u8"보조 창 · 팝업 배경 효과", u8"견본 창과 견본 메뉴에 효과를 건다.");
        luil::choice_group_config windows { backdrop_choice(u8"backdrop-window", u8"보조 창 배경 효과", u8"window-", sample_window_backdrop_) };
        windows.select = [](const std::u8string& value) { return luil::make_app_action(sample_window_backdrop_intent { backdrop_from_key(value) }); };
        const float windows_height { luil::choice_group_element::height_for(windows, style_->metrics) };
        page.add(std::make_unique<luil::choice_group_element>(std::move(windows)), windows_height);
        page.gap(6.0f);
        const std::u8string window_status { sample_window_open_ ? u8"견본 창 " + backdrop_status_text(sample_report_) : u8"견본 창을 열면 그 창의 상태가 나온다." };
        page.add_fit(make_sentence({ kind_text, u8"backdrop-window-status" }, window_status, 11.0f, luil::label_color_role::dim, 18.0f));
        page.gap(8.0f);
        luil::choice_group_config popups { backdrop_choice(u8"backdrop-popup", u8"팝업 배경 효과", u8"popup-", sample_popup_backdrop_) };
        popups.select = [](const std::u8string& value) { return luil::make_app_action(sample_popup_backdrop_intent { backdrop_from_key(value) }); };
        const float popups_height { luil::choice_group_element::height_for(popups, style_->metrics) };
        page.add(std::make_unique<luil::choice_group_element>(std::move(popups)), popups_height);
        page.gap(6.0f);
        page.add_fit(make_sentence({ kind_text, u8"backdrop-popup-help" }, u8"팝업은 상태를 알리지 않는다. Mica는 적용되지 않고 불투명하다.", 11.0f, luil::label_color_role::dim, 18.0f));
        page.gap(10.0f);

        luil::text_button_config window_config {};
        window_config.text = sample_window_open_ ? u8"견본 창 닫기" : u8"견본 창 열기";
        auto window_button { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_tool_toggle, u8"backdrop-window" }, std::move(window_config)) };
        window_button->set_cursor(luil::ui_cursor::hand);
        window_button->set_action(luil::ui_trigger::left_click, luil::make_message_action(sample_window_toggle_intent { sample_window_open_ == false }));
        page.add(std::move(window_button), { .length = button_height, .cross_length = 140.0f });
        page.gap(8.0f);

        // 메뉴를 여닫는 드롭다운 단추다. 펼침을 알려야 열린 채 다시 눌렀을 때 닫힌다.
        luil::split_button_config menu_config {};
        menu_config.owner = u8"backdrop-menu";
        menu_config.look.text = u8"견본 메뉴 열기";
        menu_config.open = sample_menu_open_;
        menu_config.set_open = [](const bool open) { return luil::make_app_action(sample_menu_toggle_intent { open }); };
        auto menu_button { std::make_unique<luil::split_button_element>(std::move(menu_config)) };
        sample_menu_button_ = menu_button.get();
        page.add(std::move(menu_button), { .length = button_height, .cross_length = 140.0f });
        page.end_card();
        return page.finish(scroll_, [](const float delta) { return luil::make_app_action(theme_scroll_intent { delta }); });
    }
}

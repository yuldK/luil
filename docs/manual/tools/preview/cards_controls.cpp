// 버튼·선택·값·피커·텍스트 카드다. 설정과 팩토리의 근거는 각 함수 위 주석의 헤더와 예제다.

#include "preview.h"

#include "demo/code_lexer.h"
#include "luil/app/date_picker_popup.h"
#include "luil/generated/codicons.h"
#include "luil/text/text_edit.h"
#include "luil/text/text_format.h"
#include "luil/ui/badge_element.h"
#include "luil/ui/button_element.h"
#include "luil/ui/calendar_element.h"
#include "luil/ui/check_element.h"
#include "luil/ui/choice_group_element.h"
#include "luil/ui/color_picker_element.h"
#include "luil/ui/command_palette.h"
#include "luil/ui/dialog_elements.h"
#include "luil/ui/glyph_element.h"
#include "luil/ui/markdown_element.h"
#include "luil/ui/panel_element.h"
#include "luil/ui/progress_element.h"
#include "luil/ui/rating_element.h"
#include "luil/ui/rich_text.h"
#include "luil/ui/slider_element.h"
#include "luil/ui/spinner_element.h"
#include "luil/ui/split_button_element.h"
#include "luil/ui/stack_element.h"
#include "luil/ui/syntax_highlighter.h"
#include "luil/ui/text_area_element.h"
#include "luil/ui/time_picker_element.h"

namespace preview {
    namespace {
        using namespace std::chrono;

        // ---- 버튼과 명령 ----

        // dialog_elements.h, examples/widgets/controls_section.cpp: 기본 버튼(강조 채움)과 보통 버튼이다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_button_pair()
        {
            std::vector<std::unique_ptr<luil::ui_element>> children {};
            children.push_back(std::make_unique<luil::text_button_element>(make_id(1, u8"save"), luil::text_button_config { .text = u8"저장", .visual = luil::text_button_visual::accent, .default_button = true }));
            children.push_back(std::make_unique<luil::text_button_element>(make_id(1, u8"cancel"), luil::text_button_config { .text = u8"Cancel" }));
            return centered_row(std::move(children), luil::text_button_height);
        }

        // 상호작용 상태: 쉬는 버튼, hover 버튼, 키보드 초점 테(ui_tree.cpp의 draw_focus_ring)가 선 버튼이다.
        const luil::ui_element_id focus_rest_id { make_id(2, u8"rest") };
        const luil::ui_element_id focus_hover_id { make_id(2, u8"hover") };
        const luil::ui_element_id focus_ring_id { make_id(2, u8"focus") };

        [[nodiscard]] std::unique_ptr<luil::ui_element> build_button_states()
        {
            std::vector<std::unique_ptr<luil::ui_element>> children {};
            children.push_back(std::make_unique<luil::text_button_element>(focus_rest_id, luil::text_button_config { .text = u8"보통" }));
            children.push_back(std::make_unique<luil::text_button_element>(focus_hover_id, luil::text_button_config { .text = u8"Hover" }));
            children.push_back(std::make_unique<luil::text_button_element>(focus_ring_id, luil::text_button_config { .text = u8"Focus" }));
            for (auto& child : children)
                child->set_action(luil::ui_trigger::left_click, no_action());
            return centered_row(std::move(children), luil::text_button_height, 12.0f);
        }

        [[nodiscard]] luil::interaction_snapshot button_states_interaction()
        {
            luil::interaction_snapshot interaction {};
            interaction.hovered = focus_hover_id;
            interaction.focused = focus_ring_id;
            interaction.focus_visible = true;
            return interaction;
        }

        // button_element.h: 아이콘 버튼 셋이다. 가운데 것은 hover, 오른쪽은 켜진 토글(`active`)이다. 칸 30은 examples/widgets다.
        const luil::ui_element_id icon_hover_id { make_id(3, u8"search") };

        [[nodiscard]] std::unique_ptr<luil::ui_element> build_icon_buttons()
        {
            luil::stack_config row_config {};
            row_config.direction = luil::stack_direction::row;
            row_config.spacing = 8.0f;
            row_config.main_alignment = luil::stack_main_alignment::center;
            auto row { std::make_unique<luil::stack_element>(make_id(900, u8"row"), row_config) };
            const auto add = [&row](const luil::ui_element_id& id, const char32_t glyph, const bool active, const luil::button_visual_role role) {
                luil::button_config config {};
                config.glyph = glyph;
                config.corner_radius = 3.0f;
                config.active = active;
                config.role = role;
                auto button { std::make_unique<luil::button_element>(id, config) };
                button->set_action(luil::ui_trigger::left_click, no_action());
                row->add(std::move(button), 30.0f);
            };
            add(make_id(3, u8"add"), luil::codicons::icon_add, false, luil::button_visual_role::toolbar);
            add(icon_hover_id, luil::codicons::icon_search, false, luil::button_visual_role::toolbar);
            add(make_id(3, u8"settings"), luil::codicons::icon_settings_gear, true, luil::button_visual_role::toolbar);
            add(make_id(3, u8"trash"), luil::codicons::icon_trash, false, luil::button_visual_role::danger);
            return centered_box(std::move(row), 320.0f, 30.0f);
        }

        [[nodiscard]] luil::interaction_snapshot icon_buttons_interaction()
        {
            luil::interaction_snapshot interaction {};
            interaction.hovered = icon_hover_id;
            return interaction;
        }

        // split_button_element.h: 본체(누르면 바로 실행)와 화살표(목록 열기) 한 쌍이다. 보통 모양과 강조 모양이다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_split_button()
        {
            std::vector<std::unique_ptr<luil::ui_element>> children {};
            const auto add = [&children](std::u8string owner, std::u8string text, const luil::text_button_visual visual, const char32_t glyph) {
                luil::split_button_config config {};
                config.owner = std::move(owner);
                config.look = luil::text_button_config { .text = std::move(text), .visual = visual, .glyph = glyph };
                config.invoke = no_action();
                config.set_open = [](bool) { return no_message(); };
                config.arrow_name = u8"다른 동작";
                children.push_back(std::make_unique<luil::split_button_element>(std::move(config)));
            };
            add(u8"export", u8"내보내기", luil::text_button_visual::normal, 0);
            add(u8"save", u8"저장", luil::text_button_visual::accent, luil::codicons::icon_save);
            return centered_row(std::move(children), luil::text_button_height, 12.0f);
        }

        // check_element.h(check_style::toggle_button): 누른 상태가 남는 글자 버튼 셋, 첫째가 켜짐이다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> make_check(std::u8string owner, std::u8string label, const luil::check_style style, const bool checked, const bool mixed = false)
        {
            luil::check_config config {};
            config.owner = std::move(owner);
            config.label = std::move(label);
            config.style = style;
            config.checked = checked;
            config.mixed = mixed;
            config.toggle = no_action();
            return std::make_unique<luil::check_element>(std::move(config));
        }

        [[nodiscard]] std::unique_ptr<luil::ui_element> build_toggle_button()
        {
            std::vector<std::unique_ptr<luil::ui_element>> children {};
            children.push_back(make_check(u8"bold", u8"굵게", luil::check_style::toggle_button, true));
            children.push_back(make_check(u8"italic", u8"기울임", luil::check_style::toggle_button, false));
            children.push_back(make_check(u8"underline", u8"밑줄", luil::check_style::toggle_button, false));
            return centered_row(std::move(children), luil::text_button_height, 6.0f);
        }

        // command_palette.h: 명령 목록을 "파일"로 거른 팔레트다. 단축키는 app_command의 key_chord다.
        [[nodiscard]] luil::command_palette_config palette_config()
        {
            luil::command_palette_config config {};
            config.owner = u8"palette";
            config.commands = {
                { .id = u8"open", .label = u8"파일 열기", .shortcut = { .key = luil::key_code::key_o, .control = true } },
                { .id = u8"save", .label = u8"파일 저장", .shortcut = { .key = luil::key_code::key_s, .control = true } },
                { .id = u8"close", .label = u8"파일 닫기", .shortcut = { .key = luil::key_code::key_w, .control = true } },
                { .id = u8"recent", .label = u8"최근 파일 비우기" },
                { .id = u8"theme", .label = u8"테마 바꾸기" },
            };
            config.query.text = u8"파일";
            config.query.caret = config.query.text.size();
            config.query.anchor = config.query.caret;
            config.placeholder = u8"명령 찾기";
            config.empty_label = u8"맞는 명령이 없다";
            config.run = [](const std::u8string&) { return no_message(); };
            config.close = no_action();
            return config;
        }

        [[nodiscard]] std::unique_ptr<luil::ui_element> build_command_palette()
        {
            luil::command_palette_config config { palette_config() };
            const float height { luil::command_palette_height(config) };
            // 팔레트가 바탕과 테두리를 스스로 그린다. 앱이 popup이나 겹친 판에 담는다.
            return centered_box(luil::make_command_palette(std::move(config)), 300.0f, height);
        }

        // ---- 선택 ----

        // check_element.h: 켜짐·꺼짐·일부(mixed) 체크박스다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_checkbox()
        {
            std::vector<std::pair<std::unique_ptr<luil::ui_element>, float>> rows {};
            rows.emplace_back(make_check(u8"wrap", u8"줄 바꿈", luil::check_style::checkbox, true), luil::check_row_height);
            rows.emplace_back(make_check(u8"autosave", u8"자동 저장", luil::check_style::checkbox, false), luil::check_row_height);
            rows.emplace_back(make_check(u8"all", u8"모두 선택 (일부)", luil::check_style::checkbox, false, true), luil::check_row_height);
            return centered_column(std::move(rows), 150.0f, 4.0f);
        }

        // check_element.h(check_style::radio): 낱개 라디오 셋, 둘째가 켜짐이다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_radio_button()
        {
            std::vector<std::pair<std::unique_ptr<luil::ui_element>, float>> rows {};
            rows.emplace_back(make_check(u8"small", u8"작게", luil::check_style::radio, false), luil::check_row_height);
            rows.emplace_back(make_check(u8"medium", u8"보통", luil::check_style::radio, true), luil::check_row_height);
            rows.emplace_back(make_check(u8"large", u8"크게", luil::check_style::radio, false), luil::check_row_height);
            return centered_column(std::move(rows), 120.0f, 4.0f);
        }

        // choice_group_element.h: 이름 있는 배타 선택 묶음이다.
        [[nodiscard]] luil::choice_group_config make_choices(const luil::choice_style style)
        {
            luil::choice_group_config config {};
            config.owner = style == luil::choice_style::radio ? u8"sort" : u8"range";
            config.style = style;
            config.name = style == luil::choice_style::radio ? u8"정렬" : u8"기간";
            if (style == luil::choice_style::radio)
            {
                config.items = { { u8"name", u8"이름순" }, { u8"date", u8"날짜순" }, { u8"size", u8"크기순" } };
                config.selected = u8"date";
            }
            else
            {
                config.items = { { u8"day", u8"일" }, { u8"week", u8"주" }, { u8"month", u8"월" }, { u8"year", u8"Year" } };
                config.selected = u8"week";
            }
            config.select = [](const std::u8string&) { return no_message(); };
            return config;
        }

        [[nodiscard]] std::unique_ptr<luil::ui_element> build_radio_group()
        {
            luil::choice_group_config config { make_choices(luil::choice_style::radio) };
            const float height { luil::choice_group_element::height_for(config) };
            return centered_box(std::make_unique<luil::choice_group_element>(std::move(config)), 120.0f, height);
        }

        [[nodiscard]] std::unique_ptr<luil::ui_element> build_segmented_control()
        {
            std::vector<std::unique_ptr<luil::ui_element>> children {};
            luil::choice_group_config config { make_choices(luil::choice_style::toggle) };
            const float height { luil::choice_group_element::height_for(config) };
            children.push_back(std::make_unique<luil::choice_group_element>(std::move(config)));
            return centered_row(std::move(children), height);
        }

        // check_element.h(check_style::toggle_switch): 켬·끔 한 쌍이다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_toggle_switch()
        {
            std::vector<std::pair<std::unique_ptr<luil::ui_element>, float>> rows {};
            rows.emplace_back(make_check(u8"wifi", u8"Wi-Fi", luil::check_style::toggle_switch, true), luil::check_row_height);
            rows.emplace_back(make_check(u8"bluetooth", u8"블루투스", luil::check_style::toggle_switch, false), luil::check_row_height);
            return centered_column(std::move(rows), 140.0f, 8.0f);
        }

        // check_element.h(check_style::toggle_chip): 따로 켜고 끄는 칩 셋, 둘이 켜짐이다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_chip()
        {
            std::vector<std::unique_ptr<luil::ui_element>> children {};
            children.push_back(make_check(u8"unread", u8"안 읽음", luil::check_style::toggle_chip, true));
            children.push_back(make_check(u8"flag", u8"깃발", luil::check_style::toggle_chip, true));
            children.push_back(make_check(u8"attach", u8"첨부", luil::check_style::toggle_chip, false));
            return centered_row(std::move(children), luil::text_button_height, 6.0f);
        }

        // ---- 값 입력과 표시 ----

        // slider_element.h, examples/widgets/status_section.cpp
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_slider()
        {
            luil::slider_config config {};
            config.value = 0.6f;
            config.change = [](float) { return no_message(); };
            config.change_to = [](float) { return no_message(); };
            return centered_box(std::make_unique<luil::slider_element>(make_id(4), std::move(config)), 220.0f, luil::slider_element::height_for(luil::slider_config {}));
        }

        // rating_element.h: 반 칸 정밀도의 별점 3.5다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_rating()
        {
            luil::rating_config config {};
            config.owner = u8"rating";
            config.value = 3.5f;
            config.precision = luil::rating_precision::half;
            config.change_to = [](float) { return no_message(); };
            config.name = u8"별점";
            const float width { luil::rating_element::width_for(config) };
            const float height { luil::rating_element::height_for(config) };
            return centered_box(std::make_unique<luil::rating_element>(std::move(config)), width, height);
        }

        // progress_element.h, examples/widgets/status_section.cpp
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_progress()
        {
            luil::progress_config config {};
            config.value = 0.6f;
            config.thickness = 6.0f;
            return centered_box(std::make_unique<luil::progress_element>(make_id(5), config), 220.0f, luil::progress_element::height_for(config));
        }

        // spinner_element.h: 돌아가는 표시와 설명이다. 움직임 줄이기를 끈 카드라 고정 시각의 한 장이다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_spinner()
        {
            luil::stack_config row_config {};
            row_config.direction = luil::stack_direction::row;
            row_config.spacing = 10.0f;
            row_config.main_alignment = luil::stack_main_alignment::center;
            row_config.cross_alignment = luil::stack_alignment::center;
            auto row { std::make_unique<luil::stack_element>(make_id(31, u8"row"), row_config) };
            row->add(std::make_unique<luil::spinner_element>(make_id(31), luil::spinner_config { .name = u8"불러오는 중", .size = 24.0f }), { .length = 24.0f, .cross_length = 24.0f });
            row->add_fit(make_label(u8"불러오는 중…", 13.0f, luil::label_color_role::dim));
            return centered_box(std::move(row), 320.0f, 28.0f);
        }

        // dialog_elements.h(text_input_number), number_input.h: 스핀 단추가 선 숫자 칸이다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_number_input()
        {
            luil::text_input_config config {};
            config.number = luil::text_input_number {
                .range = { .minimum = 0.0, .maximum = 100.0, .step = 1.0 },
                .change_to = [](std::u8string) { return no_message(); },
                .spin_buttons = true,
                .increase_tooltip = u8"하나 올리기",
                .decrease_tooltip = u8"하나 내리기",
            };
            luil::text_input_view view {};
            view.text = u8"42";
            std::vector<std::pair<std::unique_ptr<luil::ui_element>, float>> rows {};
            rows.emplace_back(make_label(u8"수량", 12.0f, luil::label_color_role::dim), 18.0f);
            rows.emplace_back(std::make_unique<luil::text_input_element>(make_id(32), std::move(view), std::move(config)), 28.0f);
            return centered_column(std::move(rows), 120.0f, 4.0f);
        }

        // ---- 피커 ----

        // time_picker_element.h, examples/selected_nodes/scene.cpp: 시·분 칸과 오전·오후 단추(12시간제)다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_time_picker()
        {
            luil::time_picker_config config {};
            config.owner = u8"time";
            config.hour.text = u8"09";
            config.minute.text = u8"30";
            config.twelve_hour = true;
            config.pm = false;
            config.hour_to = [](std::u8string) { return no_message(); };
            config.minute_to = [](std::u8string) { return no_message(); };
            config.toggle_period = no_action();
            config.hour_name = u8"시";
            config.minute_name = u8"분";
            config.am_label = u8"오전";
            config.pm_label = u8"오후";
            std::vector<std::unique_ptr<luil::ui_element>> children {};
            children.push_back(std::make_unique<luil::time_picker_element>(std::move(config)));
            return centered_row(std::move(children), 28.0f);
        }

        // calendar_element.h, examples/demo/popups_page.cpp: 고른 날 20일, 오늘 29일이다.
        [[nodiscard]] luil::calendar_config make_calendar_config(std::u8string owner)
        {
            luil::calendar_config config {};
            config.owner = std::move(owner);
            config.value = year_month_day { year { 2026 }, month { 11 }, day { 20 } };
            config.cursor = *config.value;
            config.today = year_month_day { year { 2026 }, month { 11 }, day { 29 } };
            config.select = [](year_month_day) { return no_message(); };
            config.move_to = [](year_month_day) { return no_message(); };
            config.turn_month = [](year_month_day) { return no_message(); };
            return config;
        }

        [[nodiscard]] std::unique_ptr<luil::ui_element> build_calendar()
        {
            luil::calendar_config config { make_calendar_config(u8"calendar") };
            const luil::size_f size { luil::calendar_element::size_for(config) };
            return centered_box(std::make_unique<luil::calendar_element>(std::move(config)), size.width, size.height);
        }

        // calendar_element.h(date_field_element), app/date_picker_popup.h: 열린 날짜 칸과 그 아래 달력 popup이다.
        //  - popup의 자리는 `field_popup_anchor`(칸의 물리 픽셀 자리)로 라이브러리가 정한다.
        const luil::ui_element* date_field { nullptr };

        [[nodiscard]] std::unique_ptr<luil::ui_element> build_date_picker()
        {
            luil::date_field_config config {};
            config.owner = u8"due";
            config.value = year_month_day { year { 2026 }, month { 11 }, day { 20 } };
            config.open = true;
            config.set_open = [](bool) { return no_message(); };
            config.name = u8"마감일";
            auto field { std::make_unique<luil::date_field_element>(std::move(config)) };
            date_field = field.get();
            luil::stack_config column_config {};
            column_config.padding = { .top = 14.0f };
            column_config.cross_alignment = luil::stack_alignment::center;
            auto column { std::make_unique<luil::stack_element>(make_id(33, u8"column"), column_config) };
            column->add(std::move(field), { .length = 28.0f, .cross_length = 200.0f });
            return column;
        }

        [[nodiscard]] std::vector<luil::ui_popup> date_picker_popups(const luil::ui_tree&)
        {
            if (date_field == nullptr)
                return {};
            const board& surface { current_board() };
            luil::date_picker_popup_config popup {};
            popup.id = u8"due-calendar";
            popup.scale = surface.scale;
            popup.below = luil::field_popup_anchor { .field = date_field->bounds(), .limit = { 0.0f, 0.0f, surface.width, surface.height } };
            return { luil::make_date_picker_popup(make_calendar_config(u8"due-calendar"), std::move(popup)) };
        }

        // color_picker_element.h
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_color_picker()
        {
            luil::color_picker_config config {};
            config.owner = u8"color";
            config.value = { .hue = 160.0f, .saturation = 0.7f, .value = 0.6f };
            config.change_to = [](luil::hsv_color) { return no_message(); };
            const luil::size_f size { luil::color_picker_element::size_for(config) };
            return centered_box(std::make_unique<luil::color_picker_element>(std::move(config)), size.width, size.height);
        }

        // ---- 텍스트 ----

        // label_element.h: 글자 크기·굵기·색 역할이 다른 라벨 넷이다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_label()
        {
            std::vector<std::pair<std::unique_ptr<luil::ui_element>, float>> rows {};
            rows.emplace_back(make_label(u8"제목 라벨 Title", 18.0f, luil::label_color_role::primary, luil::font_weight::semibold), 26.0f);
            rows.emplace_back(make_label(u8"본문 라벨은 primary 역할이다.", 12.0f, luil::label_color_role::primary), 18.0f);
            rows.emplace_back(make_label(u8"보조 설명은 dim 역할이다.", 12.0f, luil::label_color_role::dim), 18.0f);
            rows.emplace_back(make_label(u8"오류 문구는 error 역할이다.", 12.0f, luil::label_color_role::error), 18.0f);
            return centered_column(std::move(rows), 240.0f, 4.0f);
        }

        // markdown_element.h: 제목·강조·코드·링크·목록이다. 높이는 폭에서 잰다 (preferred_size).
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_markdown()
        {
            luil::markdown_config config {};
            config.text = u8"### 마크다운\n**굵게**, *기울임*, `코드`와 [링크](https://example.com)를 그린다.\n\n- 목록 하나\n- 목록 둘";
            config.activate_link = [](std::u8string_view) { return no_message(); };
            return centered_box(std::make_unique<luil::markdown_element>(make_id(34), std::move(config)), 260.0f, 0.0f);
        }

        // glyph_element.h: 내장 Codicons 글리프 여섯이다 (typeface가 비면 draw_context의 codicon).
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_icon()
        {
            std::vector<std::unique_ptr<luil::ui_element>> children {};
            std::uint32_t index { 0 };
            for (const char32_t glyph : { luil::codicons::icon_home, luil::codicons::icon_folder, luil::codicons::icon_search, luil::codicons::icon_mail, luil::codicons::icon_bell, luil::codicons::icon_settings_gear })
                children.push_back(std::make_unique<luil::glyph_element>(make_id(35, std::u8string(1, static_cast<char8_t>(u8'a' + index++))), luil::glyph_config { .glyph = glyph, .font_size = 24.0f }));
            return centered_row(std::move(children), 32.0f, 18.0f);
        }

        // badge_element.h, examples/widgets/status_section.cpp: 톤 넷이다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_badges()
        {
            std::vector<std::unique_ptr<luil::ui_element>> children {};
            const struct
            {
                std::u8string_view text {};
                luil::badge_tone tone {};
            } samples[] {
                { u8"진행 중", luil::badge_tone::neutral },
                { u8"New", luil::badge_tone::accent },
                { u8"확인 필요", luil::badge_tone::warning },
                { u8"실패", luil::badge_tone::error },
            };
            float height { 0.0f };
            for (const auto& sample : samples)
            {
                luil::badge_config badge {};
                badge.text = std::u8string { sample.text };
                badge.tone = sample.tone;
                height = luil::badge_element::height_for(badge);
                children.push_back(std::make_unique<luil::badge_element>(make_id(7, std::u8string { sample.text }), std::move(badge)));
            }
            return centered_row(std::move(children), height);
        }

        // 폰트 카드다. 서비스(load_typeface_*)는 그림이 없어 라벨로 UI 글꼴의 크기·굵기·기울임 견본을 그린다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_font()
        {
            std::vector<std::pair<std::unique_ptr<luil::ui_element>, float>> rows {};
            rows.emplace_back(make_label(u8"Aa 가나다 123", 26.0f, luil::label_color_role::primary), 34.0f);
            rows.emplace_back(make_label(u8"굵게 Bold 가나다", 15.0f, luil::label_color_role::primary, luil::font_weight::bold), 22.0f);
            luil::label_config italic {};
            italic.text = u8"기울임 Italic 가나다";
            italic.font_size = 15.0f;
            italic.slant = luil::font_slant::italic;
            italic.color = luil::label_color_role::primary;
            rows.emplace_back(std::make_unique<luil::label_element>(make_id(36, u8"italic"), std::move(italic)), 22.0f);
            rows.emplace_back(make_label(u8"작은 글 11 — 시스템 UI 글꼴과 한글 대체", 11.0f, luil::label_color_role::dim), 16.0f);
            return centered_column(std::move(rows), 260.0f, 4.0f);
        }

        // dialog_elements.h, examples/widgets/inputs_section.cpp: 빈 검색 칸과 초점·caret이 선 칸이다.
        const luil::ui_element_id input_focus_id { make_id(6, u8"filled") };

        [[nodiscard]] std::unique_ptr<luil::ui_element> build_text_inputs()
        {
            std::vector<std::pair<std::unique_ptr<luil::ui_element>, float>> rows {};
            luil::text_input_config search {};
            search.placeholder = u8"검색어를 입력한다";
            search.leading_glyph = luil::codicons::icon_search;
            rows.emplace_back(std::make_unique<luil::text_input_element>(make_id(6, u8"empty"), luil::text_input_view {}, std::move(search)), 28.0f);

            luil::text_input_view filled {};
            filled.text = u8"luil 설명서";
            filled.caret = filled.text.size();
            filled.anchor = filled.caret;
            luil::text_input_config name {};
            name.clear = no_action();
            rows.emplace_back(std::make_unique<luil::text_input_element>(input_focus_id, std::move(filled), std::move(name)), 28.0f);
            return centered_column(std::move(rows), 240.0f, 12.0f);
        }

        [[nodiscard]] luil::interaction_snapshot text_inputs_interaction()
        {
            luil::interaction_snapshot interaction {};
            interaction.focused = input_focus_id;
            interaction.focused_input = input_focus_id;
            // caret 깜빡임의 위상이 0이라 caret이 켜진 장이다.
            interaction.focus_started_at = now;
            return interaction;
        }

        // dialog_elements.h(text_input_config::secret·reveal): 점으로 가린 칸과 보이기를 켠 칸이다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_password_input()
        {
            std::vector<std::pair<std::unique_ptr<luil::ui_element>, float>> rows {};
            rows.emplace_back(make_label(u8"비밀번호", 12.0f, luil::label_color_role::dim), 18.0f);
            luil::text_input_view value {};
            value.text = u8"luil-2026";
            luil::text_input_config hidden {};
            hidden.secret = true;
            rows.emplace_back(std::make_unique<luil::text_input_element>(make_id(37, u8"hidden"), value, std::move(hidden)), 28.0f);
            luil::text_input_config shown {};
            shown.secret = true;
            shown.reveal = true;
            rows.emplace_back(std::make_unique<luil::text_input_element>(make_id(37, u8"shown"), value, std::move(shown)), 28.0f);
            return centered_column(std::move(rows), 220.0f, 6.0f);
        }

        // text_area_element.h: 칸 폭에서 줄을 바꾸는 여러 줄 칸이다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_text_area()
        {
            luil::text_input_view view {};
            view.text = u8"여러 줄 입력 칸은 폭에서 줄을 바꾼다.\n한국어는 어절 단위로 접고, 긴 영어 낱말 internationalization도 글자 경계에서 접는다.\n\n빈 줄도 그대로 남는다.";
            luil::text_area_config config {};
            config.placeholder = u8"메모";
            config.scroll = [](float) { return no_message(); };
            config.scroll_to = [](float) { return no_message(); };
            return centered_box(std::make_unique<luil::text_area_element>(make_id(38), std::move(view), std::move(config)), 260.0f, 120.0f);
        }

        // text_area_element.h(text_face::code, gutters), syntax_highlighter.h, examples/demo/code_lexer.h: 줄 번호와 구문 강조다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_code_editor()
        {
            luil::text_input_view view {};
            view.text = std::u8string { demo::code_sample };
            luil::syntax_highlighter highlighter { demo::code_highlighter_config() };
            highlighter.update(view.text);
            luil::text_area_config config {};
            config.face = luil::text_face::code;
            config.wrap = false;
            config.scroll = [](float) { return no_message(); };
            config.scroll_to = [](float) { return no_message(); };
            config.spans = highlighter.spans();
            config.gutters.push_back({ .kind = luil::gutter_kind::line_number });
            return centered_box(std::make_unique<luil::text_area_element>(make_id(39), std::move(view), std::move(config)), 420.0f, 244.0f);
        }

        // rich_text.h, examples/demo/rich_text_sample.h: 서식 토글 줄과 서식 있는 글 칸이다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_rich_text_editor()
        {
            const std::u8string text { u8"굵게 기울임 밑줄 코드 링크\n범위를 골라 서식을 켜고 끈다." };
            luil::text::text_format format {};
            const auto mark = [&](const std::u8string_view word, const luil::text::text_mark marks) {
                const std::size_t at { text.find(word) };
                format.runs.push_back({ at, at + word.size(), marks });
            };
            mark(u8"굵게", luil::text::text_mark::bold);
            mark(u8"기울임", luil::text::text_mark::italic);
            mark(u8"밑줄", luil::text::text_mark::underline);
            mark(u8"코드", luil::text::text_mark::code);
            const std::size_t link { text.find(u8"링크") };
            format.links.push_back({ link, link + std::u8string_view { u8"링크" }.size(), u8"https://example.com/" });
            luil::text::text_edit_state state {};
            luil::text::text_edit_set_formatted_text(state, text, std::make_shared<const luil::text::text_format>(std::move(format)));
            // caret을 "굵게" 안에 둔다 — 도구 막대의 굵게가 켜진 모습이다.
            state.caret = 3;
            state.anchor = 3;
            luil::rich_text_presenter presenter {};
            presenter.update(state);
            const luil::rich_text_state on { luil::rich_text_state_of(state) };

            luil::stack_config toolbar_config {};
            toolbar_config.direction = luil::stack_direction::row;
            toolbar_config.spacing = 4.0f;
            auto toolbar { std::make_unique<luil::stack_element>(make_id(40, u8"toolbar"), toolbar_config) };
            toolbar->add_fit(make_check(u8"rich-bold", u8"굵게", luil::check_style::toggle_button, on.bold));
            toolbar->add_fit(make_check(u8"rich-italic", u8"기울임", luil::check_style::toggle_button, on.italic));
            toolbar->add_fit(make_check(u8"rich-underline", u8"밑줄", luil::check_style::toggle_button, on.underline));
            toolbar->add_fit(make_check(u8"rich-code", u8"코드", luil::check_style::toggle_button, on.code));
            toolbar->add_fit(make_check(u8"rich-link", u8"링크", luil::check_style::toggle_button, on.link));

            luil::text_input_view view {};
            view.text = state.text;
            view.caret = state.caret;
            view.anchor = state.anchor;
            luil::text_area_config config {};
            config.placeholder = u8"서식 있는 글";
            config.scroll = [](float) { return no_message(); };
            config.scroll_to = [](float) { return no_message(); };
            config.spans = presenter.spans();
            config.links = presenter.links();
            std::vector<std::pair<std::unique_ptr<luil::ui_element>, float>> rows {};
            rows.emplace_back(std::move(toolbar), luil::text_button_height);
            rows.emplace_back(std::make_unique<luil::text_area_element>(make_id(40, u8"editor"), std::move(view), std::move(config)), 64.0f);
            return centered_column(std::move(rows), 340.0f, 6.0f);
        }
    }

    std::vector<card> control_cards()
    {
        return {
            { .id = "button", .build = build_button_pair },
            { .id = "button-states", .build = build_button_states, .interaction = button_states_interaction },
            { .id = "icon-button", .build = build_icon_buttons, .interaction = icon_buttons_interaction },
            { .id = "split-button", .build = build_split_button },
            { .id = "toggle-button", .build = build_toggle_button },
            { .id = "command-palette", .zoom = 1.25f, .build = build_command_palette },
            { .id = "checkbox", .build = build_checkbox },
            { .id = "radio-button", .build = build_radio_button },
            { .id = "radio-group", .build = build_radio_group },
            { .id = "segmented-control", .build = build_segmented_control },
            { .id = "toggle-switch", .build = build_toggle_switch },
            { .id = "chip", .build = build_chip },
            { .id = "slider", .build = build_slider },
            { .id = "rating", .build = build_rating },
            { .id = "progress-bar", .build = build_progress },
            { .id = "spinner", .build = build_spinner, .reduce_motion = false },
            { .id = "number-input", .build = build_number_input },
            { .id = "time-picker", .build = build_time_picker },
            { .id = "calendar", .zoom = 1.75f, .build = build_calendar },
            { .id = "date-picker", .zoom = 2.0f, .build = build_date_picker, .popups = date_picker_popups },
            { .id = "color-picker", .zoom = 1.75f, .build = build_color_picker },
            { .id = "label", .build = build_label },
            { .id = "markdown", .build = build_markdown },
            { .id = "icon", .build = build_icon },
            { .id = "badge", .build = build_badges },
            { .id = "font", .build = build_font },
            { .id = "text-input", .build = build_text_inputs, .interaction = text_inputs_interaction },
            { .id = "password-input", .build = build_password_input },
            { .id = "text-area", .build = build_text_area },
            { .id = "code-editor", .zoom = 1.5f, .build = build_code_editor },
            { .id = "rich-text-editor", .zoom = 1.25f, .build = build_rich_text_editor },
        };
    }
}

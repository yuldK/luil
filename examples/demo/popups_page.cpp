#include "demo/popups_page.h"

#include "luil/app/color_picker_popup.h"
#include "luil/app/date_picker_popup.h"
#include "luil/app/menu_popup.h"
#include "luil/generated/codicons.h"
#include "luil/ui/calendar_element.h"
#include "luil/ui/check_element.h"
#include "luil/ui/choice_group_element.h"
#include "luil/ui/color_picker_element.h"
#include "luil/ui/dialog_elements.h"
#include "luil/ui/markdown_element.h"

#include "luil/ui/dropdown_element.h"
#include "luil/ui/menu_element.h"
#include "luil/ui/split_button_element.h"
#include "luil/ui/stack_element.h"
#include "luil/ui/ui_tree.h"
#include <algorithm>
#include <array>
#include <ctime>
#include <string_view>

#include <utility>

namespace demo {
    namespace {
        constexpr float dropdown_width { 200.0f };
        // 문서 미리 보기가 적어도 갖는 높이다. 글이 더 길면 글을 따른다.
        constexpr float preview_minimum_height { 180.0f };
        // 분할 버튼과 드롭다운 단추의 폭이다 (논리 픽셀). 분할 버튼은 이 가운데 화살표 몫(28)이 오른쪽에 선다.
        [[nodiscard]] float field_button_width() noexcept
        {
            return text_column_width(12.0f, 160.0f);
        }

        inline constexpr std::u8string_view presentation_values[] { u8"자세히", u8"간결하게" };
        // 색 칸 popup의 임자(`open_popup_`)와 popup id, 그 안 색 고르기의 owner다.
        inline constexpr std::u8string_view color_owner { u8"color-field" };
        inline constexpr std::u8string_view color_popup_id { u8"color-popup" };
        inline constexpr std::u8string_view color_picker_owner { u8"popups/color" };
        inline constexpr std::u8string_view color_field_owner { u8"popups/color-field" };
        // 날짜 칸 popup의 임자와 popup id, 그 안 달력의 owner, 칸의 owner, 인라인 달력의 owner다.
        inline constexpr std::u8string_view date_owner { u8"date-field" };
        inline constexpr std::u8string_view date_popup_id { u8"date-popup" };
        inline constexpr std::u8string_view date_calendar_owner { u8"popups/date" };
        inline constexpr std::u8string_view date_field_owner { u8"popups/date-field" };
        inline constexpr std::u8string_view inline_calendar_owner { u8"popups/calendar" };
        // test가 쓰는 고정 오늘이다.
        constexpr std::chrono::year_month_day fixed_today { std::chrono::year { 2026 }, std::chrono::November, std::chrono::day { 3 } };

        // "2026년 11월 3일"이다. 날짜 칸이 그리는 기본 글과 같은 꼴로 label을 짓는다.
        [[nodiscard]] std::u8string korean_date(const std::chrono::year_month_day day)
        {
            const int month { static_cast<int>(static_cast<unsigned>(day.month())) };
            const int date { static_cast<int>(static_cast<unsigned>(day.day())) };
            return to_u8(static_cast<int>(day.year())) + u8"년 " + to_u8(month) + u8"월 " + to_u8(date) + u8"일";
        }

        // 상태 줄에 적는 요일 이름이다.
        [[nodiscard]] std::u8string_view weekday_name(const std::chrono::weekday day) noexcept
        {
            constexpr std::array<std::u8string_view, 7> names { u8"일요일", u8"월요일", u8"화요일", u8"수요일", u8"목요일", u8"금요일", u8"토요일" };
            return day.ok() ? names[day.c_encoding()] : std::u8string_view {};
        }

        [[nodiscard]] bool weekday_only(const std::chrono::year_month_day day)
        {
            const std::chrono::weekday weekday { std::chrono::sys_days { day } };
            return weekday != std::chrono::Saturday && weekday != std::chrono::Sunday;
        }

        // 달력 하나의 커서·단추·고르기 메시지다. `owner`가 어느 달력인지 가른다.
        [[nodiscard]] luil::calendar_config calendar_messages(const std::u8string_view owner)
        {
            luil::calendar_config calendar {};
            calendar.owner = std::u8string { owner };
            calendar.select = [owner](const std::chrono::year_month_day day) { return luil::make_app_action(date_select_intent { std::u8string { owner }, day }); };
            calendar.move_to = [owner](const std::chrono::year_month_day day) { return luil::make_app_action(date_move_intent { std::u8string { owner }, day }); };
            calendar.turn_month = [owner](const std::chrono::year_month_day day) { return luil::make_app_action(date_turn_intent { std::u8string { owner }, day }); };
            return calendar;
        }

        // 필드 메뉴의 항목 키가 마지막 동작 label에 적히는 글이다.
        [[nodiscard]] std::u8string field_menu_action_text(const std::u8string_view key)
        {
            if (key == u8"save")
                return u8"저장";
            if (key == u8"save-as")
                return u8"다른 이름으로 저장";
            if (key == u8"mail")
                return u8"메일로 보내기";
            return u8"링크 복사";
        }

        // 필드 아래에 놓는 메뉴 popup이다. 자리는 `below`가 메뉴 크기를 잰 뒤에 정하고, 아래가 창 밖으로 넘치면 위로 뒤집힌다.
        [[nodiscard]] luil::ui_popup make_field_menu(std::u8string owner, std::vector<luil::menu_item_config> items, const luil::rect_f& field, const luil::rect_f& surface, const float scale,
            const luil::popup_corner corner, const bool border, const std::shared_ptr<const luil::ui_style>& style)
        {
            luil::menu_config menu {};
            menu.owner = owner;
            menu.items = std::move(items);
            menu.select = [owner](const std::u8string& key) { return luil::make_app_action(field_menu_select_intent { owner, key }); };
            // 고르면 닫힌다. 닫기는 절대 메시지라 바깥 누름 닫기와 겹쳐 두 번 와도 같다.
            menu.after_select = luil::make_message_action(field_menu_intent { owner, false });

            luil::menu_popup_config popup {};
            popup.id = owner + u8"-menu";
            popup.scale = scale;
            popup.below = luil::field_popup_anchor { .field = field, .limit = surface };
            popup.dismiss = [owner](const luil::popup_dismiss_reason) { return luil::make_app_action(field_menu_intent { owner, false }); };
            popup.corner = corner;
            popup.border = border;
            popup.style = style;
            return luil::make_menu_popup(std::move(menu), std::move(popup));
        }
    }

    popups_page::popups_page() noexcept
        : popups_page { fixed_today }
    {
    }

    popups_page::popups_page(const std::chrono::year_month_day today) noexcept
        : today_ { today.ok() ? today : fixed_today }
    {
        // 날짜 칸은 오늘을 고른 채로, 인라인 달력은 오늘을 고르고 커서를 한 주 뒤에 둔 채로 시작한다.
        const std::chrono::sys_days now { today_ };
        date_value_ = today_;
        date_cursor_ = today_;
        calendar_value_ = today_;
        calendar_bounds_ = { std::chrono::year_month_day { now - std::chrono::days { 30 } }, std::chrono::year_month_day { now + std::chrono::days { 60 } } };
        calendar_cursor_ = std::chrono::year_month_day { now + std::chrono::days { 7 } };
    }

    std::chrono::weekday popups_page::first_day() const noexcept
    {
        return use_os_first_day_ ? os_first_day_.value_or(std::chrono::Sunday) : std::chrono::Sunday;
    }

    std::chrono::year_month_day popups_page::local_today() noexcept
    {
        // 데모가 시작할 때 한 번 읽는다. 자정을 넘겨도 바꾸지 않는다 (데모라 다시 읽을 까닭이 없다).
        const std::time_t now { std::time(nullptr) };
        std::tm local {};
        // 이 페이지는 Android의 기기 test에도 실려 빌드된다. 그쪽은 POSIX `localtime_r`이다.
#if defined(_WIN32)
        if (localtime_s(&local, &now) != 0)
            return fixed_today;
#else
        if (localtime_r(&now, &local) == nullptr)
            return fixed_today;
#endif
        const std::chrono::year year { local.tm_year + 1900 };
        const std::chrono::month month { static_cast<unsigned>(local.tm_mon + 1) };
        return std::chrono::year_month_day { year, month, std::chrono::day { static_cast<unsigned>(local.tm_mday) } };
    }

    void popups_page::show_popup(std::u8string owner)
    {
        if (open_popup_ != owner)
        {
            // 색 칸 popup이 열린 채 다른 임자로 바뀌면 바깥 누름 닫기가 이미 임자를 바꾼 뒤에 와 16진 초안을 확정할 길이
            // 없다. 임자가 바뀌는 자리에서 초안을 확정해 닫는 길마다 같은 값이 남는다.
            if (open_popup_ == color_owner)
                commit_color_hex();
            search_ = { .edit_revision = search_.edit_revision + 1 };
            composition_.reset();
        }
        open_popup_ = std::move(owner);
    }

    void popups_page::close_popup(const std::u8string_view owner)
    {
        if (open_popup_ == owner)
            show_popup({});
    }

    void popups_page::close_popups()
    {
        if (open_popup_ == color_owner)
            commit_color_hex();
        open_popup_.clear();
        search_ = { .edit_revision = search_.edit_revision + 1 };
        composition_.reset();
    }

    void popups_page::commit_color_hex()
    {
        // 읽히면 지금 값을 keep으로 넘겨 회색·검정에서도 색상과 채도를 지킨다.
        const luil::hex_color_check check { luil::check_hex_color(field_hex_.text, false) };
        field_hex_invalid_ = check.valid() == false;
        if (check.valid())
        {
            field_color_ = luil::hsv_from_color(*check.color, field_color_);
            reset_color_hex();
        }
    }

    void popups_page::reset_color_hex()
    {
        luil::text_edit_request request {};
        request.target = target_popups_color_hex;
        request.command = luil::text::text_edit_command::replace_all;
        request.text = luil::format_hex_color(luil::color_from_hsv(field_color_), false);
        request.offset = request.text.size();
        luil::apply_text_edit(field_hex_, request);
        field_composition_.reset();
        field_hex_invalid_ = false;
    }

    void popups_page::request_focus(std::u8string surface, luil::ui_element_id target)
    {
        ++focus_revision_;
        focus_surface_ = std::move(surface);
        focus_target_ = std::move(target);
    }

    std::optional<luil::focus_request> popups_page::make_focus_request() const
    {
        if (focus_revision_ == 0)
            return std::nullopt;
        // popup은 활성화를 받지 않는 표면이라 초점만 옮긴다. popup이 서는 frame을 기다린다 (timeout).
        return luil::focus_request { .id = focus_revision_, .surface = focus_surface_, .target = focus_target_ };
    }

    bool popups_page::handle(const luil::app_message& message)
    {
        if (const auto* const scroll { message.get<popups_scroll_intent>() }; scroll != nullptr)
        {
            scroll_ = std::max(0.0f, scroll_ + scroll->delta);
            return true;
        }
        if (const auto* const shape { message.get<popup_shape_intent>() }; shape != nullptr)
        {
            if (shape->setting == u8"corner")
                corner_ = shape->value == u8"round" ? luil::popup_corner::round
                    : shape->value == u8"small"     ? luil::popup_corner::round_small
                    : shape->value == u8"square"    ? luil::popup_corner::square
                                                    : luil::popup_corner::system;
            else if (shape->setting == u8"border")
                popup_border_ = shape->value == u8"on";
            return true;
        }
        if (const auto* const select { message.get<card_menu_select_intent>() }; select != nullptr)
        {
            close_popup(u8"card");
            if (select->key == u8"열기")
                preview_ = !preview_;
            if (select->key == u8"즐겨찾기")
                pinned_ = !pinned_;
            if (select->key == u8"편집 잠금")
                locked_ = !locked_;
            if (select->key == u8"지우기" && locked_ == false)
                deleted_ = true;
            if (select->key == u8"복원")
                deleted_ = false;
            return true;
        }
        if (const auto* const toggle { message.get<dropdown_toggle_intent>() }; toggle != nullptr)
        {
            // 한 번에 하나만 띄운다. 다른 popup이 떠 있으면 이 열기가 그것을 대신한다.
            if (toggle->open)
                show_popup(u8"presentation");
            else
                close_popup(u8"presentation");
            return true;
        }
        if (const auto* const select { message.get<dropdown_select_intent>() }; select != nullptr)
        {
            presentation_ = select->value;
            close_popup(u8"presentation");
            return true;
        }
        // 분할 버튼과 드롭다운 단추다. 열기·닫기는 절대 메시지 하나로 오고, 닫기는 자기 popup이 떠 있을 때만 듣는다.
        if (const auto* const menu { message.get<field_menu_intent>() }; menu != nullptr)
        {
            if (menu->open)
                show_popup(menu->owner);
            else
                close_popup(menu->owner);
            return true;
        }
        // 색 칸이다. 열면 초안을 지금 색의 글로 다시 쓰고 판으로 초점을 옮긴다. 닫는 모든 길은 초안을 먼저 확정한다.
        if (const auto* const field { message.get<color_field_intent>() }; field != nullptr)
        {
            if (field->open)
            {
                if (open_popup_ != color_owner)
                {
                    show_popup(std::u8string { color_owner });
                    reset_color_hex();
                    request_focus(std::u8string { color_popup_id }, luil::color_picker_element::plane_id(color_picker_owner));
                }
            }
            else if (open_popup_ == color_owner)
            {
                commit_color_hex();
                close_popup(color_owner);
            }
            return true;
        }
        if (const auto* const dismiss { message.get<color_field_dismiss_intent>() }; dismiss != nullptr)
        {
            if (open_popup_ != color_owner)
                return true;
            commit_color_hex();
            close_popup(color_owner);
            // popup이 사라지면 그 안의 초점은 지워질 뿐이다. Esc로 닫았을 때만 칸으로 돌린다. 다른 계기는 누른 자리가 초점을 가진다.
            if (dismiss->reason == luil::popup_dismiss_reason::escape_key)
                request_focus({}, luil::ui_element_id { luil::ui_element_kind::color_field, std::u8string { color_field_owner } });
            return true;
        }
        if (const auto* const color { message.get<color_field_value_intent>() }; color != nullptr)
        {
            field_color_ = luil::clamp_hsv(color->value);
            reset_color_hex();
            return true;
        }
        if (message.get<color_field_commit_intent>() != nullptr)
        {
            commit_color_hex();
            return true;
        }
        // 날짜 칸이다. 열면 커서를 시작 커서로 두고 popup의 커서 날로 초점을 옮긴다. 다시 누른 닫기는 초점을 옮기지 않는다.
        if (message.get<date_clear_intent>() != nullptr)
        {
            date_value_.reset();
            return true;
        }
        if (const auto* const os_first_day { message.get<date_os_first_day_intent>() }; os_first_day != nullptr)
        {
            os_first_day_ = os_first_day->value;
            return true;
        }
        if (const auto* const use_os_first_day { message.get<date_use_os_first_day_intent>() }; use_os_first_day != nullptr)
        {
            use_os_first_day_ = use_os_first_day->use;
            return true;
        }
        if (const auto* const date { message.get<date_field_intent>() }; date != nullptr)
        {
            if (date->open)
            {
                if (open_popup_ != date_owner)
                {
                    show_popup(std::u8string { date_owner });
                    date_cursor_ = luil::calendar_start_cursor(date_value_, today_, {});
                    request_focus(std::u8string { date_popup_id }, luil::calendar_element::day_id(date_calendar_owner, date_cursor_));
                }
            }
            else
                close_popup(date_owner);
            return true;
        }
        if (const auto* const dismiss { message.get<date_field_dismiss_intent>() }; dismiss != nullptr)
        {
            if (open_popup_ != date_owner)
                return true;
            close_popup(date_owner);
            // Esc로 닫았을 때만 칸으로 돌린다. 다른 계기는 누른 자리가 초점을 가진다. 초안이 없어 값은 그대로다.
            if (dismiss->reason == luil::popup_dismiss_reason::escape_key)
                request_focus({}, luil::ui_element_id { luil::ui_element_kind::date_field, std::u8string { date_field_owner } });
            return true;
        }
        // 달력의 커서다. 커서를 옮기고 그 날로 초점 요청을 싣는다.
        if (const auto* const move { message.get<date_move_intent>() }; move != nullptr)
        {
            if (move->owner == date_calendar_owner)
            {
                if (open_popup_ != date_owner)
                    return true;
                date_cursor_ = move->day;
                request_focus(std::u8string { date_popup_id }, luil::calendar_element::day_id(date_calendar_owner, move->day));
            }
            else
            {
                calendar_cursor_ = move->day;
                request_focus({}, luil::calendar_element::day_id(inline_calendar_owner, move->day));
            }
            return true;
        }
        // 단추의 달 넘기기는 커서만 옮긴다. 초점 요청이 없어 초점이 단추에 남는다 (날짜 고르기 결정 8).
        if (const auto* const turn { message.get<date_turn_intent>() }; turn != nullptr)
        {
            if (turn->owner == date_calendar_owner)
                date_cursor_ = turn->day;
            else
                calendar_cursor_ = turn->day;
            return true;
        }
        // 날 고르기다. popup이면 값을 바꾸고 닫고 칸으로 초점을 돌린다. 인라인이면 값만 바꾼다 (커서는 클릭의 `move_to`가 옮겼다).
        if (const auto* const select { message.get<date_select_intent>() }; select != nullptr)
        {
            if (select->owner == date_calendar_owner)
            {
                if (open_popup_ != date_owner)
                    return true;
                date_value_ = select->day;
                date_cursor_ = select->day;
                close_popup(date_owner);
                request_focus({}, luil::ui_element_id { luil::ui_element_kind::date_field, std::u8string { date_field_owner } });
            }
            else
            {
                calendar_value_ = select->day;
                calendar_cursor_ = select->day;
            }
            return true;
        }
        if (const auto* const picked { message.get<field_menu_select_intent>() }; picked != nullptr)
        {
            last_action_ = field_menu_action_text(picked->key);
            return true;
        }
        if (message.get<split_invoke_intent>() != nullptr)
        {
            last_action_ = u8"저장";
            return true;
        }
        // 검색 칸의 편집·조합이다.
        // popup 안이라고 다른 경로가 아니다 — target으로 자기 것만 갖는다.
        if (const auto* const edit { message.get<edit_intent>() }; edit != nullptr)
        {
            // 색 칸 popup의 16진 칸은 16진 글자만 받는다.
            if (edit->request.target == target_popups_color_hex)
            {
                luil::apply_text_edit(field_hex_, edit->request, luil::hex_color_filter());
                return true;
            }
            if (edit->request.target != target_dropdown_search)
                return false;
            luil::apply_text_edit(search_, edit->request);
            return true;
        }
        if (const auto* const composition { message.get<composition_intent>() }; composition != nullptr)
        {
            if (composition->event.target == target_popups_color_hex)
            {
                if (composition->event.composing)
                    field_composition_ = composition->event;
                else
                    field_composition_.reset();
                return true;
            }
            if (composition->event.target != target_dropdown_search)
                return false;
            if (composition->event.composing)
                composition_ = composition->event;
            else
                composition_.reset();
            return true;
        }
        if (const auto* const open { message.get<card_menu_intent>() }; open != nullptr)
        {
            show_popup(u8"card");
            menu_x_ = open->x;
            menu_y_ = open->y;
            return true;
        }
        if (message.get<card_menu_close_intent>() != nullptr)
        {
            close_popup(u8"card");
            return true;
        }
        return false;
    }

    std::unique_ptr<luil::ui_element> popups_page::build(const float width, const float height, const float scale)
    {
        static_cast<void>(height);
        dropdown_ = nullptr;
        split_ = nullptr;
        send_ = nullptr;
        color_field_ = nullptr;
        date_field_ = nullptr;
        page_layout page { u8"popups", width, scale };
        page.heading(std::u8string { navigation_label(page_popups) }, u8"우클릭 또는 Shift+F10으로 문서 작업을 열고, 선택 결과를 확인한다.");

        luil::dropdown_config dropdown {};
        dropdown.owner = u8"presentation";
        dropdown.text = presentation_;
        dropdown.open = open_popup_ == u8"presentation";
        dropdown.set_open = [](const bool open) { return luil::make_app_action(dropdown_toggle_intent { open }); };
        auto field { std::make_unique<luil::dropdown_element>(std::move(dropdown)) };
        field->set_access_name(u8"문서 표시 방식");
        dropdown_ = field.get();
        page.add_fit(make_sentence({ kind_text, u8"presentation-label" }, u8"문서 표시 방식 (검색 가능)", 15.0f, luil::label_color_role::primary, 28.0f, section_title_level));
        page.add(std::move(field), button_row_height(app_metrics()));
        page.gap(24.0f);

        luil::text_button_config menu_button_config { .text = deleted_ ? u8"문서 복원" : u8"문서 작업…", .glyph = luil::codicons::icon_ellipsis };
        auto menu_button { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_layout, u8"card-menu-button" }, std::move(menu_button_config)) };
        menu_button->set_cursor(luil::ui_cursor::hand);
        if (deleted_)
            menu_button->set_action(luil::ui_trigger::left_click, luil::make_message_action(card_menu_select_intent { u8"복원" }));
        else
            menu_button->set_action(luil::ui_trigger::left_click,
                [](const luil::ui_action_context& context) { return std::vector<luil::input_action> { luil::make_app_action(card_menu_intent { context.x, context.y }) }; });
        page.add(std::move(menu_button), button_row_height(app_metrics()));
        page.gap();
        if (deleted_)
            page.add_fit(make_sentence({ kind_text, u8"card-deleted" }, u8"보고서.md를 지웠다. 위 단추로 복원할 수 있다.", 13.0f, luil::label_color_role::dim, 72.0f));
        else
        {
            luil::panel_config panel {};
            panel.corner_radius = 8.0f;
            panel.border = [](const luil::ui_color_palette& palette) { return palette.control_border; };
            panel.hover_fill = true;
            auto card { std::make_unique<luil::panel_element>(luil::ui_element_id { kind_card }, std::move(panel)) };
            card->set_access_name(u8"보고서.md");
            card->set_cursor(luil::ui_cursor::hand);
            card->set_tooltip(u8"클릭해서 미리 보기 · 우클릭 또는 Shift+F10으로 문서 작업");
            card->set_action(luil::ui_trigger::left_click, luil::make_message_action(card_menu_select_intent { u8"열기" }));
            card->set_action(luil::ui_trigger::right_click,
                [](const luil::ui_action_context& context) { return std::vector<luil::input_action> { luil::make_app_action(card_menu_intent { context.x, context.y }) }; });
            luil::stack_config body_config {};
            body_config.padding = luil::edge_insets::all(16.0f);
            auto body { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, u8"card-body" }, body_config) };
            body->add_fit(make_sentence({ kind_text, u8"card-title" }, (pinned_ ? u8"★  " : u8"") + std::u8string { u8"보고서.md" } + (locked_ ? u8"  · 잠김" : u8""), 16.0f, luil::label_color_role::primary, 28.0f));
            if (presentation_ == u8"자세히")
                body->add_fit(make_sentence({ kind_text, u8"card-description" }, u8"문서 / 보고서.md · 즐겨찾기와 편집 잠금을 메뉴에서 변경할 수 있다.", 12.0f, luil::label_color_role::dim, 24.0f));
            // 설명이 서면 글 아래에 숨 쉴 자리를 조금 더 둔다.
            const float card_height { fitted_height(*body, page_layout::content_width(width), scale) + (presentation_ == u8"자세히" ? 4.0f : 0.0f) };
            card->set_content(std::move(body));
            page.add(std::move(card), card_height);
        }
        page.gap(16.0f);
        if (preview_ && deleted_ == false)
        {
            luil::markdown_config markdown {};
            markdown.text = u8"## 보고서 미리 보기\n공용 메뉴에서 **열기**를 실행했다.\n\n- 즐겨찾기: 체크 메뉴 상태로 표시\n- 편집 잠금: 지우기 명령의 활성 상태와 연결\n\n표시 방식과 메뉴 "
                            u8"선택은 페이지를 이동해도 유지된다.";
            auto preview { std::make_unique<luil::markdown_element>(luil::ui_element_id { kind_text, u8"document-preview" }, std::move(markdown)) };
            const float preview_height { std::max(preview_minimum_height, fitted_height(*preview, page_layout::content_width(width), scale)) };
            page.add(std::move(preview), preview_height);
        }
        page.add_fit(make_sentence({ kind_text, u8"popups-help" }, u8"검색 중에는 IME 조합을 지원한다. Esc 또는 바깥 클릭으로 팝업을 닫을 수 있다.", 12.0f, luil::label_color_role::dim, 28.0f));
        page.gap(16.0f);

        // 분할 버튼과 드롭다운 단추다. 본체를 누르면 동작이 나가고, 화살표를 누르면(Alt+↓·F4도) 필드 아래에 메뉴가 뜬다.
        // 열림과 마지막 동작은 label로도 그려 보조 기술과 자동화가 되읽는다.
        page.add_fit(make_sentence({ kind_text, u8"split-title" }, u8"분할 단추와 드롭다운 단추", 15.0f, luil::label_color_role::primary, 28.0f, section_title_level));
        luil::split_button_config save {};
        save.owner = u8"save";
        save.look.text = u8"저장";
        save.look.glyph = luil::codicons::icon_save;
        save.invoke = luil::make_message_action(split_invoke_intent {});
        save.open = open_popup_ == u8"save";
        save.set_open = [](const bool open) { return luil::make_app_action(field_menu_intent { u8"save", open }); };
        save.tooltip = u8"문서를 저장한다";
        save.arrow_tooltip = u8"저장 옵션";
        auto split { std::make_unique<luil::split_button_element>(std::move(save)) };
        split_ = split.get();
        page.add(std::move(split), luil::stack_item { .length = button_row_height(app_metrics()), .cross_length = field_button_width() });
        page.gap(8.0f);

        // 본체가 없는 분할 버튼이 드롭다운 단추다. 버튼 전체가 메뉴를 연다.
        luil::split_button_config send {};
        send.owner = u8"send";
        send.look.text = u8"보내기";
        send.look.glyph = luil::codicons::icon_send;
        send.open = open_popup_ == u8"send";
        send.set_open = [](const bool open) { return luil::make_app_action(field_menu_intent { u8"send", open }); };
        send.tooltip = u8"보내는 방법을 고른다";
        auto dropdown_button { std::make_unique<luil::split_button_element>(std::move(send)) };
        send_ = dropdown_button.get();
        page.add(std::move(dropdown_button), luil::stack_item { .length = button_row_height(app_metrics()), .cross_length = field_button_width() });
        page.gap(8.0f);

        const auto state_text = [this](const std::u8string_view owner, const std::u8string_view name) { return std::u8string { name } + u8" 메뉴 열림: " + (open_popup_ == owner ? u8"열림" : u8"닫힘"); };
        page.add_fit(make_sentence({ kind_text, u8"split-state-save" }, state_text(u8"save", u8"저장"), 12.0f, luil::label_color_role::dim, 22.0f));
        page.add_fit(make_sentence({ kind_text, u8"split-state-send" }, state_text(u8"send", u8"보내기"), 12.0f, luil::label_color_role::dim, 22.0f));
        page.add_fit(make_sentence({ kind_text, u8"split-last-action" }, std::u8string { u8"마지막 동작: " } + (last_action_.empty() ? std::u8string { u8"없음" } : last_action_), 12.0f, luil::label_color_role::dim, 22.0f));
        page.gap(16.0f);

        // 색 칸이다. 누르면(Alt+↓·F4·↓도) 칸 아래에 색 고르기 popup이 뜨고 초점이 판으로 간다. Esc로 닫으면 칸으로 돌아온다.
        page.add_fit(make_sentence({ kind_text, u8"color-field-title" }, u8"색 칸 (팝업에서 판·막대·16진 칸으로 고르기)", 15.0f, luil::label_color_role::primary, 28.0f, section_title_level));
        luil::color_field_config color {};
        color.owner = std::u8string { color_field_owner };
        color.value = field_color_;
        color.open = open_popup_ == color_owner;
        color.set_open = [](const bool open) { return luil::make_app_action(color_field_intent { open }); };
        color.name = u8"글자 색";
        auto color_field { std::make_unique<luil::color_field_element>(std::move(color)) };
        color_field_ = color_field.get();
        page.add(std::move(color_field), luil::stack_item { .length = button_row_height(app_metrics()), .cross_length = field_button_width() });
        page.gap(8.0f);
        const std::u8string color_state { std::u8string { u8"색 칸: " } + (open_popup_ == color_owner ? u8"열림" : u8"닫힘") + u8" · " + luil::format_hex_color(luil::color_from_hsv(field_color_), false) };
        page.add_fit(make_sentence({ kind_text, u8"popups/color-state" }, color_state, 12.0f, luil::label_color_role::dim, 22.0f));
        page.gap(16.0f);

        // 날짜 칸이다. 누르면(Alt+↓·F4·↓도) 칸 아래에 달력 popup이 뜨고 초점이 커서 날로 간다. Esc나 날 고르기로 닫으면 칸으로 돌아온다.
        page.add_fit(make_sentence({ kind_text, u8"date-field-title" }, u8"날짜 칸 (팝업 달력에서 화살표·Page·Home·End로 고르기)", 15.0f, luil::label_color_role::primary, 28.0f, section_title_level));
        luil::date_field_config date {};
        date.owner = std::u8string { date_field_owner };
        date.value = date_value_;
        date.open = open_popup_ == date_owner;
        date.set_open = [](const bool open) { return luil::make_app_action(date_field_intent { open }); };
        date.name = u8"마감 날짜";
        auto date_field { std::make_unique<luil::date_field_element>(std::move(date)) };
        date_field_ = date_field.get();
        page.add(std::move(date_field), luil::stack_item { .length = button_row_height(app_metrics()), .cross_length = field_button_width() });
        page.gap(8.0f);
        const std::u8string date_shown { date_value_.has_value() ? korean_date(*date_value_) : std::u8string { u8"없음" } };
        const std::u8string date_state { std::u8string { u8"날짜 칸: " } + (open_popup_ == date_owner ? u8"열림" : u8"닫힘") + u8" · " + date_shown };
        page.add_fit(make_sentence({ kind_text, u8"popups/date-state" }, date_state, 12.0f, luil::label_color_role::dim, 22.0f));
        page.gap(6.0f);
        auto date_clear { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_layout, u8"popups/date-clear" }, luil::text_button_config { .text = u8"날짜 비우기" }) };
        date_clear->set_action(luil::ui_trigger::left_click, luil::make_message_action(date_clear_intent {}));
        page.add(std::move(date_clear), luil::stack_item { .length = button_row_height(app_metrics()), .cross_length = 104.0f });
        page.gap(16.0f);

        // 주 첫 요일이다. 라이브러리는 OS를 읽지 않고 앱이 칸에 넣는다. 값은 셸이 시작할 때 읽어 메시지로 넣었다.
        luil::check_config os_first_day {};
        os_first_day.owner = u8"date-os-first-day";
        os_first_day.label = u8"OS 첫 요일";
        os_first_day.checked = use_os_first_day_;
        os_first_day.toggle = luil::make_message_action(date_use_os_first_day_intent { use_os_first_day_ == false });
        const float os_first_day_height { luil::check_element::height_for(os_first_day, app_metrics()) };
        page.add(std::make_unique<luil::check_element>(std::move(os_first_day)), luil::stack_item { .length = os_first_day_height, .cross_length = field_button_width() });
        const std::u8string first_day_source { use_os_first_day_ == false ? u8"기본" : (os_first_day_.has_value() ? u8"OS" : u8"OS가 답하지 않음") };
        page.add_fit(make_sentence({ kind_text, u8"date-first-day" }, u8"주 첫 요일: " + std::u8string { weekday_name(first_day()) } + u8" · " + first_day_source, 12.0f, luil::label_color_role::dim, 22.0f));
        page.gap(16.0f);

        // 인라인 달력이다. 범위(오늘 앞 30일, 뒤 60일) 밖과 주말은 고를 수 없다. 커서와 고른 날은 label로도 그린다.
        page.add_fit(make_sentence({ kind_text, u8"calendar-title" }, u8"인라인 달력 (주말과 범위 밖은 고를 수 없음)", 15.0f, luil::label_color_role::primary, 28.0f, section_title_level));
        luil::calendar_config calendar { calendar_messages(inline_calendar_owner) };
        calendar.value = calendar_value_;
        calendar.cursor = calendar_cursor_;
        calendar.today = today_;
        calendar.bounds = calendar_bounds_;
        calendar.available = weekday_only;
        calendar.first_day = first_day();
        const luil::size_f calendar_size { luil::calendar_element::size_for(calendar) };
        page.add(std::make_unique<luil::calendar_element>(std::move(calendar)), luil::stack_item { .length = calendar_size.height, .cross_length = calendar_size.width });
        page.gap(8.0f);
        const std::u8string chosen { calendar_value_.has_value() ? luil::format_iso_date(*calendar_value_) : std::u8string { u8"없음" } };
        const std::u8string calendar_state { u8"고른 날: " + chosen + u8" · 커서: " + luil::format_iso_date(calendar_cursor_) };
        page.add_fit(make_sentence({ kind_text, u8"popups/calendar-state" }, calendar_state, 12.0f, luil::label_color_role::dim, 22.0f));
        page.gap(16.0f);

        // popup 창의 모양이다. 앱마다 고르는 렌더링 선택지이고, 고르지 않으면 OS 기본이다. 둥근 모서리를 못 쓰는 OS·원격
        // 세션에서는 무엇을 골라도 직각과 처음부터의 경계다.
        const auto shape_choice = [](std::u8string setting, std::u8string name, std::vector<luil::choice_item> items, std::u8string selected) {
            luil::choice_group_config choices {};
            choices.owner = u8"popup-shape/" + setting;
            choices.name = std::move(name);
            choices.style = luil::choice_style::toggle;
            choices.items = std::move(items);
            choices.selected = std::move(selected);
            choices.select = [setting](const std::u8string& value) { return luil::make_app_action(popup_shape_intent { setting, value }); };
            return std::make_unique<luil::choice_group_element>(std::move(choices));
        };
        std::u8string corner_value { u8"system" };
        switch (corner_)
        {
        case luil::popup_corner::round:
            corner_value = u8"round";
            break;
        case luil::popup_corner::round_small:
            corner_value = u8"small";
            break;
        case luil::popup_corner::square:
            corner_value = u8"square";
            break;
        case luil::popup_corner::system:
            break;
        }
        page.add_fit(make_sentence({ kind_text, u8"popup-shape-title" }, u8"팝업 모양 (드롭다운·문서 작업 메뉴)", 15.0f, luil::label_color_role::primary, 28.0f, section_title_level));
        page.add(shape_choice(u8"corner", u8"팝업 모서리", { { u8"system", u8"OS 기본" }, { u8"round", u8"둥글게" }, { u8"small", u8"작게 둥글게" }, { u8"square", u8"직각" } }, corner_value),
            choice_row_height(app_metrics()));
        page.gap(4.0f);
        page.add(shape_choice(u8"border", u8"팝업 경계", { { u8"on", u8"경계 있음" }, { u8"off", u8"경계 없음" } }, popup_border_ ? u8"on" : u8"off"), choice_row_height(app_metrics()));
        const std::u8string radius { to_u8(static_cast<int>(luil::popup_corner_radius(corner_))) };
        page.add_fit(make_sentence({ kind_text, u8"popup-shape-radius" }, u8"이 OS에서 고른 모서리의 반지름: " + radius + u8" 논리 픽셀", 12.0f, luil::label_color_role::dim, 24.0f));
        return page.finish(scroll_, [](const float delta) { return luil::make_app_action(popups_scroll_intent { delta }); });
    }
    std::vector<luil::ui_popup> popups_page::make_popups(const float scale, const luil::rect_f& surface, const std::shared_ptr<const luil::ui_style>& style) const
    {
        std::vector<luil::ui_popup> popups {};

        if (open_popup_ == u8"presentation" && dropdown_ != nullptr)
        {
            const luil::text_input_view search { luil::make_text_input_view(search_, composition_, target_dropdown_search) };

            std::vector<luil::menu_item_config> values {};
            for (const std::u8string_view value : presentation_values)
            {
                luil::menu_item_config item {};
                item.key = std::u8string { value };
                item.label = std::u8string { value };
                if (item.key == presentation_)
                    item.icon = luil::codicons::icon_check;
                values.push_back(std::move(item));
            }

            luil::menu_config menu {};
            menu.owner = u8"presentation";
            menu.items = narrow_menu_items(std::move(values), search);
            menu.select = [](const std::u8string& value) { return luil::make_app_action(dropdown_select_intent { value }); };
            // 둥근 창에서는 메뉴의 사각 선이 모서리에서 튀어나온다. 경계는 OS 테두리가 긋는다.
            menu.border = popup_border_ && luil::popup_corner_radius(corner_) <= 0.0f;

            // 칸 바로 아래에 붙인다.
            const luil::rect_f field { dropdown_->bounds() };
            luil::ui_popup popup {};
            popup.id = u8"dropdown";
            popup.width = dropdown_width;
            popup.height = search_menu_height(menu, metrics_of(style));
            popup.x = field.x / scale;
            popup.y = (field.y + field.height) / scale + 2.0f;
            popup.tree = make_search_menu_tree(std::move(menu), kind_dropdown_search_input, search, u8"검색", popup.width, scale, style);
            popup.corner = corner_;
            popup.border = popup_border_;
            popup.dismiss = [](const luil::popup_dismiss_reason reason) {
                // 검색 중이던 목록이다 — 계기를 가려서 남는다.
                if (search_popup_stays(reason))
                    return luil::input_action {};
                return luil::make_app_action(dropdown_toggle_intent { false });
            };
            popups.push_back(std::move(popup));
        }

        if (open_popup_ == u8"save" && split_ != nullptr)
        {
            std::vector<luil::menu_item_config> items {};
            items.push_back({ u8"save", u8"저장", luil::codicons::icon_save });
            items.push_back({ u8"save-as", u8"다른 이름으로 저장…", luil::codicons::icon_save_as });
            popups.push_back(make_field_menu(u8"save", std::move(items), split_->bounds(), surface, scale, corner_, popup_border_, style));
        }
        if (open_popup_ == u8"send" && send_ != nullptr)
        {
            std::vector<luil::menu_item_config> items {};
            items.push_back({ u8"mail", u8"메일로 보내기", luil::codicons::icon_mail });
            items.push_back({ u8"link", u8"링크 복사", luil::codicons::icon_link });
            popups.push_back(make_field_menu(u8"send", std::move(items), send_->bounds(), surface, scale, corner_, popup_border_, style));
        }

        if (open_popup_ == color_owner && color_field_ != nullptr)
        {
            luil::color_picker_config picker {};
            picker.owner = std::u8string { color_picker_owner };
            picker.value = field_color_;
            picker.change_to = [](const luil::hsv_color value) { return luil::make_app_action(color_field_value_intent { value }); };
            picker.hex = luil::color_picker_hex {
                .id = { kind_popups_color_hex_input, u8"popups/color-hex" },
                .value = luil::make_text_input_view(field_hex_, field_composition_, target_popups_color_hex),
                .invalid = field_hex_invalid_,
                .commit = luil::make_message_action(color_field_commit_intent {}),
            };
            picker.presets = { { luil::make_ui_color(0x33, 0x66, 0xFF), u8"파랑" }, { luil::make_ui_color(0xE5, 0x39, 0x35), u8"빨강" }, { luil::make_ui_color(0x80, 0x80, 0x80), u8"회색" } };

            luil::color_picker_popup_config popup {};
            popup.id = std::u8string { color_popup_id };
            popup.scale = scale;
            popup.below = luil::field_popup_anchor { .field = color_field_->bounds(), .limit = surface };
            // 16진 칸을 실은 popup은 글을 치는 popup이다. 창 이동·활성 전환에는 남는다 (검색 칸이 있는 드롭다운과 같다).
            popup.dismiss = [](const luil::popup_dismiss_reason reason) {
                if (search_popup_stays(reason))
                    return luil::input_action {};
                return luil::make_app_action(color_field_dismiss_intent { reason });
            };
            popup.corner = corner_;
            popup.style = style;
            popups.push_back(luil::make_color_picker_popup(std::move(picker), std::move(popup)));
        }

        if (open_popup_ == date_owner && date_field_ != nullptr)
        {
            luil::calendar_config calendar { calendar_messages(date_calendar_owner) };
            calendar.value = date_value_;
            calendar.cursor = date_cursor_;
            calendar.today = today_;
            calendar.first_day = first_day();

            luil::date_picker_popup_config popup {};
            popup.id = std::u8string { date_popup_id };
            popup.scale = scale;
            popup.below = luil::field_popup_anchor { .field = date_field_->bounds(), .limit = surface };
            // 글 칸이 없어 글을 치는 popup이 아니다. 창 이동·활성 전환을 포함한 모든 계기에 닫는다.
            popup.dismiss = [](const luil::popup_dismiss_reason reason) { return luil::make_app_action(date_field_dismiss_intent { reason }); };
            popup.corner = corner_;
            popup.style = style;
            popups.push_back(luil::make_date_picker_popup(std::move(calendar), std::move(popup)));
        }

        if (open_popup_ == u8"card")
        {
            luil::menu_config menu {};
            menu.owner = u8"card";
            menu.items.push_back({ u8"열기", u8"열기", luil::codicons::icon_go_to_file });
            menu.items.push_back({ u8"복사", u8"경로 복사", luil::codicons::icon_copy });
            luil::menu_item_config remove {};
            remove.key = u8"지우기";
            remove.label = u8"지우기";
            remove.icon = luil::codicons::icon_trash;
            remove.enabled = locked_ == false;
            remove.separator_above = true;
            menu.items.push_back({ .key = u8"즐겨찾기", .label = u8"즐겨찾기", .kind = luil::menu_item_kind::check, .checked = pinned_ });
            menu.items.push_back({ .key = u8"편집 잠금", .label = u8"편집 잠금", .kind = luil::menu_item_kind::check, .checked = locked_ });
            menu.items.push_back(std::move(remove));
            // 선택이 메뉴를 닫는 것도 앱 몫이다.
            // 셸이 이 메시지를 받아 토스트 알림으로 잇는다.
            menu.select = [](const std::u8string& key) { return luil::make_app_action(card_menu_select_intent { key }); };

            luil::menu_popup_config popup {};
            popup.id = u8"card-menu";
            popup.x = menu_x_ / scale;
            popup.y = menu_y_ / scale;
            popup.scale = scale;
            popup.dismiss = [](const luil::popup_dismiss_reason) { return luil::make_app_action(card_menu_close_intent {}); };
            popup.corner = corner_;
            popup.border = popup_border_;
            popup.style = style;
            popups.push_back(luil::make_menu_popup(std::move(menu), std::move(popup)));
        }
        return popups;
    }
}

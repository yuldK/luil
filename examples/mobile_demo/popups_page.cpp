#include "mobile_demo/popups_page.h"

#include "luil/app/date_picker_popup.h"
#include "luil/app/menu_popup.h"
#include "luil/generated/codicons.h"
#include "luil/ui/calendar_element.h"
#include "luil/ui/dropdown_element.h"
#include "luil/ui/menu_element.h"
#include "luil/ui/split_button_element.h"
#include "luil/ui/stack_element.h"
#include "luil/ui/ui_tree.h"

#include <algorithm>
#include <ctime>
#include <utility>

namespace mobile_demo {
    namespace {
        constexpr float dropdown_width { 200.0f };
        // 분할 버튼과 드롭다운 단추의 폭이다 (논리 픽셀). 손가락으로 누르는 화살표라 기본(28)보다 넓다.
        constexpr float field_button_width { 220.0f };
        constexpr float field_arrow_width { 48.0f };
        inline constexpr std::u8string_view renderer_values[] { u8"자동", u8"CPU", u8"Vulkan" };
        // 날짜 칸 popup의 임자와 popup id, 그 안 달력의 owner, 칸의 owner다. 칸은 손가락 칸 44로 키운다.
        inline constexpr std::u8string_view date_owner { u8"date-field" };
        inline constexpr std::u8string_view date_popup_id { u8"date-popup" };
        inline constexpr std::u8string_view date_calendar_owner { u8"date" };
        inline constexpr std::u8string_view date_field_owner { u8"date-field" };
        constexpr float date_cell_size { 44.0f };
        // test가 쓰는 고정 오늘이다.
        constexpr std::chrono::year_month_day fixed_today { std::chrono::year { 2026 }, std::chrono::November, std::chrono::day { 3 } };

        // "2026년 11월 3일"이다. 날짜 칸이 그리는 기본 글과 같은 꼴로 label을 짓는다.
        [[nodiscard]] std::u8string korean_date(const std::chrono::year_month_day day)
        {
            const int month { static_cast<int>(static_cast<unsigned>(day.month())) };
            const int date { static_cast<int>(static_cast<unsigned>(day.day())) };
            return to_u8(static_cast<int>(day.year())) + u8"년 " + to_u8(month) + u8"월 " + to_u8(date) + u8"일";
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

        // 필드 아래에 놓는 메뉴 popup이다. 자리는 `below`가 메뉴 크기를 잰 뒤에 정하고, 아래가 내용 영역 밖으로 넘치면 위로 뒤집힌다.
        [[nodiscard]] luil::ui_popup make_field_menu(std::u8string owner, std::vector<luil::menu_item_config> items, const luil::rect_f& field, const luil::rect_f& surface, const float scale,
            const std::shared_ptr<const luil::ui_style>& style)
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
            popup.style = style;
            popup.below = luil::field_popup_anchor { .field = field, .limit = surface };
            popup.dismiss = [owner](const luil::popup_dismiss_reason) { return luil::make_app_action(field_menu_intent { owner, false }); };
            return luil::make_menu_popup(std::move(menu), std::move(popup));
        }
    }

    popups_page::popups_page() noexcept
        : popups_page { fixed_today }
    {
    }

    popups_page::popups_page(const std::chrono::year_month_day today) noexcept
        : today_ { today.ok() ? today : fixed_today }
        , date_value_ { today_ }
        , date_cursor_ { today_ }
    {
    }

    std::chrono::year_month_day popups_page::local_today() noexcept
    {
        // 데모가 시작할 때 한 번 읽는다. 자정을 넘겨도 바꾸지 않는다.
        const std::time_t now { std::time(nullptr) };
        std::tm local {};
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
        // popup은 overlay라 초점만 옮긴다. popup이 서는 frame을 기다린다 (timeout).
        return luil::focus_request { .id = focus_revision_, .surface = focus_surface_, .target = focus_target_ };
    }

    void popups_page::show_popup(std::u8string owner)
    {
        if (open_popup_ != owner)
        {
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

    bool popups_page::handle(const luil::app_message& message)
    {
        if (const auto* const toggle { message.get<dropdown_toggle_intent>() }; toggle != nullptr)
        {
            // 한 번에 하나만 띄운다. 다른 popup이 떠 있으면 이 열기가 그것을 대신한다.
            if (toggle->open)
                show_popup(u8"dropdown");
            else
                close_popup(u8"dropdown");
            return true;
        }
        if (const auto* const select { message.get<dropdown_select_intent>() }; select != nullptr)
        {
            renderer_ = select->value;
            close_popup(u8"dropdown");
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
        // 날짜 칸이다. 열면 커서를 시작 커서로 두고 popup의 커서 날로 초점을 옮긴다.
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
            if (dismiss->reason == luil::popup_dismiss_reason::escape_key)
                request_focus({}, luil::ui_element_id { luil::ui_element_kind::date_field, std::u8string { date_field_owner } });
            return true;
        }
        if (const auto* const move { message.get<date_move_intent>() }; move != nullptr)
        {
            if (open_popup_ != date_owner)
                return true;
            date_cursor_ = move->day;
            request_focus(std::u8string { date_popup_id }, luil::calendar_element::day_id(date_calendar_owner, move->day));
            return true;
        }
        if (const auto* const turn { message.get<date_turn_intent>() }; turn != nullptr)
        {
            date_cursor_ = turn->day;
            return true;
        }
        // 날을 고르면 값을 바꾸고 닫고 칸으로 초점을 돌린다.
        if (const auto* const select { message.get<date_select_intent>() }; select != nullptr)
        {
            if (open_popup_ != date_owner)
                return true;
            date_value_ = select->day;
            date_cursor_ = select->day;
            close_popup(date_owner);
            request_focus({}, luil::ui_element_id { luil::ui_element_kind::date_field, std::u8string { date_field_owner } });
            return true;
        }
        // 검색 칸의 편집·조합이다.
        // popup 안이라고 다른 경로가 아니다 — target으로 자기 것만 갖는다.
        if (const auto* const edit { message.get<edit_intent>() }; edit != nullptr)
        {
            if (edit->request.target != target_dropdown_search)
                return false;
            luil::apply_text_edit(search_, edit->request);
            return true;
        }
        if (const auto* const composition { message.get<composition_intent>() }; composition != nullptr)
        {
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
        if (message.get<card_menu_close_intent>() != nullptr || message.get<card_menu_select_intent>() != nullptr)
        {
            close_popup(u8"card");
            return true;
        }
        return false;
    }

    page_content popups_page::build(const float width, const float scale, const std::shared_ptr<const luil::ui_style>& style)
    {
        const float button_height { pressable_height(metrics_of(style).controls.control_height) };
        dropdown_ = nullptr;
        split_ = nullptr;
        send_ = nullptr;
        date_field_ = nullptr;

        page_column column { u8"popups", width, scale };
        column.wrapped_note(u8"popups-hint", u8"팝업은 화면 위에 겹쳐 뜬다. 바깥을 누르거나 뒤로 가기로 닫는다.", width, scale);
        column.gap(16.0f);

        column.note(u8"dropdown-label", u8"렌더러 (드롭다운)");
        column.gap(4.0f);
        luil::dropdown_config dropdown {};
        dropdown.owner = u8"renderer";
        dropdown.text = renderer_;
        dropdown.open = open_popup_ == u8"dropdown";
        // 절대 메시지 하나로 누름(지금 상태의 반대)과 보조 기술의 Expand·Collapse가 함께 선다.
        dropdown.set_open = [](const bool open) { return luil::make_app_action(dropdown_toggle_intent { open }); };
        auto field { std::make_unique<luil::dropdown_element>(std::move(dropdown)) };
        dropdown_ = field.get();
        column.add(std::move(field), button_height, std::min(width - 2.0f * page_padding, dropdown_width));
        column.gap(24.0f);

        // 컨텍스트 메뉴를 여는 카드다. 누르거나 길게 누르면(마우스는 오른쪽 클릭) 메뉴가 뜬다. 길게 누르기는 라이브러리가
        // 오른쪽 클릭으로 옮겨 준다. 이름과 왼쪽 누름이 있어야 Tab으로 닿고 보조 기술에 단추로 읽히며, 초점이 선 카드의
        // Shift+F10·메뉴 키는 오른쪽 클릭의 액션을 낸다.
        column.wrapped_note(u8"card-label", u8"누르거나 길게 누르면 메뉴가 뜬다. 키보드는 Shift+F10이다.", width, scale);
        column.gap(4.0f);
        luil::panel_config surface_panel {};
        surface_panel.background = [](const luil::ui_color_palette& palette) { return palette.surface_background; };
        surface_panel.corner_radius = 8.0f;
        surface_panel.hover_fill = true;
        auto card { std::make_unique<luil::panel_element>(luil::ui_element_id { kind_card }, std::move(surface_panel)) };
        card->set_cursor(luil::ui_cursor::hand);
        card->set_access_name(u8"보고서.md");
        const luil::ui_action open_menu { [](const luil::ui_action_context& context) -> std::vector<luil::input_action> { return { luil::make_app_action(card_menu_intent { context.x, context.y }) }; } };
        card->set_action(luil::ui_trigger::left_click, open_menu);
        card->set_action(luil::ui_trigger::right_click, open_menu);
        luil::stack_config card_config {};
        card_config.padding = luil::edge_insets::all(16.0f);
        auto card_content { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, u8"card" }, card_config) };
        card_content->add_fit(demo::make_sentence(luil::ui_element_id { kind_text, u8"card-title" }, u8"보고서.md", body_text_size, luil::label_color_role::primary, body_line_height));
        card_content->add_fit(demo::make_sentence(luil::ui_element_id { kind_text, u8"card-body" }, u8"고르면 토스트로 알려 준다.", note_text_size, luil::label_color_role::dim, note_line_height));
        card_content->add_fit(demo::make_sentence(luil::ui_element_id { kind_text, u8"card-body-2" }, u8"항목 하나는 비활성이다.", note_text_size, luil::label_color_role::dim, note_line_height));
        const float card_height { demo::fitted_height(*card_content, width - 2.0f * page_padding, scale) };
        card->set_content(std::move(card_content));
        column.add(std::move(card), card_height);
        column.gap(24.0f);

        // 분할 버튼과 드롭다운 단추다. 본체를 누르면 동작이 나가고, 화살표를 누르면 필드 아래에 메뉴가 뜬다.
        // 열림과 마지막 동작은 label로도 그려 접근성과 자동화가 되읽는다. 손가락으로 누르므로 높이와 화살표 폭을 키웠다.
        column.note(u8"split-label", u8"분할 단추와 드롭다운 단추");
#if defined(__APPLE__)
        column.note(u8"split-save-help", u8"선택한 렌더러를 luil.txt에 저장한다. 다른 이름으로 저장은 luil-copy.txt를 만든다.");
#endif
        column.gap(4.0f);
        luil::split_button_config save {};
        save.owner = u8"save";
        save.look.text = u8"저장";
        save.look.glyph = luil::codicons::icon_save;
        save.invoke = luil::make_message_action(split_invoke_intent {});
        save.open = open_popup_ == u8"save";
        save.set_open = [](const bool open) { return luil::make_app_action(field_menu_intent { u8"save", open }); };
        save.arrow_tooltip = u8"저장 옵션";
        save.arrow_width = field_arrow_width;
        auto split { std::make_unique<luil::split_button_element>(std::move(save)) };
        split_ = split.get();
        column.add(std::move(split), button_height, std::min(width - 2.0f * page_padding, field_button_width));
        column.gap(8.0f);

        // 본체가 없는 분할 버튼이 드롭다운 단추다. 버튼 전체가 메뉴를 연다.
        luil::split_button_config send {};
        send.owner = u8"send";
        send.look.text = u8"보내기";
        send.look.glyph = luil::codicons::icon_send;
        send.open = open_popup_ == u8"send";
        send.set_open = [](const bool open) { return luil::make_app_action(field_menu_intent { u8"send", open }); };
        send.arrow_width = field_arrow_width;
        auto dropdown_button { std::make_unique<luil::split_button_element>(std::move(send)) };
        send_ = dropdown_button.get();
        column.add(std::move(dropdown_button), button_height, std::min(width - 2.0f * page_padding, field_button_width));
        column.gap(8.0f);

        const auto state_text = [this](const std::u8string_view owner, const std::u8string_view name) { return std::u8string { name } + u8" 메뉴 열림: " + (open_popup_ == owner ? u8"열림" : u8"닫힘"); };
        column.note(u8"split-state-save", state_text(u8"save", u8"저장"));
        column.note(u8"split-state-send", state_text(u8"send", u8"보내기"));
        column.note(u8"split-last-action", std::u8string { u8"마지막 동작: " } + (last_action_.empty() ? std::u8string { u8"없음" } : last_action_));
        column.gap(24.0f);

        // 날짜 칸이다. 누르면 아래에 손가락 칸(44)의 달력 popup이 뜬다. 날을 누르면 고르고 닫는다.
        column.note(u8"date-label", u8"마감 날짜 (달력 팝업)");
        column.gap(4.0f);
        luil::date_field_config date {};
        date.owner = std::u8string { date_field_owner };
        date.value = date_value_;
        date.open = open_popup_ == date_owner;
        date.set_open = [](const bool open) { return luil::make_app_action(date_field_intent { open }); };
        date.name = u8"마감 날짜";
        auto date_field { std::make_unique<luil::date_field_element>(std::move(date)) };
        date_field_ = date_field.get();
        column.add(std::move(date_field), button_height, std::min(width - 2.0f * page_padding, field_button_width));
        column.gap(8.0f);
        const std::u8string date_shown { date_value_.has_value() ? korean_date(*date_value_) : std::u8string { u8"없음" } };
        column.note(u8"date-state", std::u8string { u8"날짜 칸: " } + (open_popup_ == date_owner ? u8"열림" : u8"닫힘") + u8" · " + date_shown);
        return column.finish();
    }

    std::vector<luil::ui_popup> popups_page::make_popups(const float scale, const luil::rect_f& surface, const std::shared_ptr<const luil::ui_style>& style) const
    {
        std::vector<luil::ui_popup> popups {};

        if (open_popup_ == u8"dropdown" && dropdown_ != nullptr)
        {
            const luil::text_input_view search { luil::make_text_input_view(search_, composition_, target_dropdown_search) };

            std::vector<luil::menu_item_config> values {};
            for (const std::u8string_view value : renderer_values)
            {
                luil::menu_item_config item {};
                item.key = std::u8string { value };
                item.label = std::u8string { value };
                if (item.key == renderer_)
                    item.icon = luil::codicons::icon_check;
                values.push_back(std::move(item));
            }

            luil::menu_config menu {};
            menu.owner = u8"renderer";
            menu.items = narrow_menu_items(std::move(values), search);
            menu.select = [](const std::u8string& value) { return luil::make_app_action(dropdown_select_intent { value }); };

            // 칸 아래에 붙이고, 아래가 모자라면 위로 뒤집는다. 검색 칸이 있는 목록은 메뉴 조립을 직접 하므로 자리만
            // 라이브러리에 맡긴다.
            luil::ui_popup popup {};
            popup.id = u8"dropdown";
            popup.width = dropdown_width;
            popup.height = search_menu_height(menu, metrics_of(style));
            const luil::field_popup_position position { luil::place_field_popup({ .field = dropdown_->bounds(), .limit = surface }, { popup.width, popup.height }, scale) };
            popup.x = position.x;
            popup.y = position.y;
            popup.tree = make_search_menu_tree(std::move(menu), kind_dropdown_search_input, search, u8"검색", popup.width, scale, style);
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
            popups.push_back(make_field_menu(u8"save", std::move(items), split_->bounds(), surface, scale, style));
        }
        if (open_popup_ == u8"send" && send_ != nullptr)
        {
            std::vector<luil::menu_item_config> items {};
            items.push_back({ u8"mail", u8"메일로 보내기", luil::codicons::icon_mail });
            items.push_back({ u8"link", u8"링크 복사", luil::codicons::icon_link });
            popups.push_back(make_field_menu(u8"send", std::move(items), send_->bounds(), surface, scale, style));
        }

        if (open_popup_ == date_owner && date_field_ != nullptr)
        {
            luil::calendar_config calendar {};
            calendar.owner = std::u8string { date_calendar_owner };
            calendar.value = date_value_;
            calendar.cursor = date_cursor_;
            calendar.today = today_;
            calendar.cell_size = date_cell_size;
            calendar.select = [](const std::chrono::year_month_day day) { return luil::make_app_action(date_select_intent { day }); };
            calendar.move_to = [](const std::chrono::year_month_day day) { return luil::make_app_action(date_move_intent { day }); };
            calendar.turn_month = [](const std::chrono::year_month_day day) { return luil::make_app_action(date_turn_intent { day }); };

            luil::date_picker_popup_config popup {};
            popup.id = std::u8string { date_popup_id };
            popup.scale = scale;
            popup.style = style;
            popup.below = luil::field_popup_anchor { .field = date_field_->bounds(), .limit = surface };
            popup.dismiss = [](const luil::popup_dismiss_reason reason) { return luil::make_app_action(date_field_dismiss_intent { reason }); };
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
            remove.enabled = false;
            remove.separator_above = true;
            menu.items.push_back(std::move(remove));
            // 선택이 메뉴를 닫는 것도 앱 몫이다.
            // 셸이 이 메시지를 받아 토스트 알림으로 잇는다.
            menu.select = [](const std::u8string& key) { return luil::make_app_action(card_menu_select_intent { key }); };

            // 누른 자리를 넓이 없는 칸으로 주면 화면 끝에서 위와 왼쪽으로 옮겨 선다. 폭은 글을 재어 정한다.
            luil::menu_popup_config popup {};
            popup.id = u8"card-menu";
            popup.scale = scale;
            popup.style = style;
            popup.below = luil::field_popup_anchor { .field = { menu_x_, menu_y_, 0.0f, 0.0f }, .limit = surface, .gap = 0.0f };
            popup.dismiss = [](luil::popup_dismiss_reason) { return luil::make_app_action(card_menu_close_intent {}); };
            popups.push_back(luil::make_menu_popup(std::move(menu), std::move(popup)));
        }
        return popups;
    }
}

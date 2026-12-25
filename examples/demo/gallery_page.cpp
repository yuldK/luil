#include "demo/gallery_page.h"

#include "luil/text/string_table.h"
#include "luil/theme/ui_theme.h"
#include "luil/ui/badge_element.h"
#include "luil/ui/breadcrumb_element.h"
#include "luil/ui/check_element.h"
#include "luil/ui/choice_group_element.h"
#include "luil/ui/color_picker_element.h"
#include "luil/ui/dialog_elements.h"
#include "luil/ui/grid_element.h"
#include "luil/ui/label_element.h"
#include "luil/ui/layer_element.h"
#include "luil/ui/markdown_element.h"
#include "luil/ui/palette_scope_element.h"
#include "luil/ui/progress_element.h"
#include "luil/ui/rating_element.h"
#include "luil/ui/slider_element.h"
#include "luil/ui/spinner_element.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace demo {
    namespace {
        // 기능 색인 카드의 설명이다. 카드의 이름과 차례는 사이드바 목록(`navigation_pages`)을 따른다.
        struct feature_note
        {
            std::u8string_view page {};
            std::u8string_view description {};
        };

        constexpr std::array feature_notes {
            feature_note { page_controls, u8"토글 · 스위치 · 툴팁 · 슬라이더 · 스피너" },
            feature_note { page_basics, u8"IME · 여러 줄 편집 · 기본 단추" },
            feature_note { page_lists, u8"순서 바꾸기 · 트리 · 가상 목록 · 고정 머리행" },
            feature_note { page_files, u8"여럿 선택 · 끌어 놓기 · 클립보드" },
            feature_note { page_tabs, u8"순서 이동 · 키보드 전환 · 메뉴" },
            feature_note { page_groups, u8"접이식 섹션 · 배타 선택 · 체크" },
            feature_note { page_toasts, u8"심각도 · 실행 취소 · 만료" },
            feature_note { page_popups, u8"검색 · 명령 · 컨텍스트 메뉴 · 분할 단추" },
            feature_note { page_windows, u8"보조 창 · 전체 화면 · 창 명령" },
            feature_note { page_images, u8"가져오기 · 애니메이션 · 미리보기" },
            feature_note { page_network, u8"요청 · 취소 · 스트리밍 · 재시도" },
            feature_note { page_webview, u8"내장 웹뷰 · 로컬 문서" },
            feature_note { page_zoom, u8"확대 · 축소 · 화면 맞춤" },
            feature_note { page_ink, u8"펜 · 지우개 · 견본 획" },
            feature_note { page_inspector, u8"요소 윤곽 · 정보 상자 · 조상 선택" },
            feature_note { page_theme, u8"시각적 테마 카드 · 시스템 강조색" },
            feature_note { page_workbench, u8"비동기 트리 · 표 정렬 · 차이 보기 · 편집형 콤보" },
            feature_note { page_rich_text, u8"굵게·기울임 · 링크 · 서식 복사" },
        };

        [[nodiscard]] std::u8string_view feature_description(const std::u8string_view page) noexcept
        {
            for (const feature_note& note : feature_notes)
                if (note.page == page)
                    return note.description;
            return {};
        }

        // 막대(슬라이더·진행률)가 차지하는 폭이다 (논리 픽셀).
        // 카드 폭을 다 채우지 않는다 — 막대가 길수록 한 칸의 값이 흐려지고 손잡이까지 멀어진다.
        constexpr float bar_width { 360.0f };
        // 한 줄에 선 컨트롤 사이의 간격이다.
        constexpr float row_spacing { 8.0f };
        // 모양을 견주는 칸 하나의 최대 폭이다. 두 칸과 사이 간격이 막대 하나의 폭이다.
        constexpr float sample_width { (bar_width - row_spacing) / 2.0f };
        // 기능 색인은 카드를 세 열로 놓아야 하므로 다른 페이지보다 넓게 둔다.
        constexpr float overview_max_width { 960.0f };

        // 별점 줄의 평균이다. 표시 전용이라 앱 상태가 아니라 정해진 값이다.
        constexpr float rating_average { 4.3f };

        // 별점 값을 "3 / 5", 소수 첫째 자리가 있으면 "3.5 / 5"로 적는다. 라이브러리의 기본 접근 값 글과 같은 꼴이라
        // 화면의 글과 보조 기술이 읽는 값이 같다.
        [[nodiscard]] std::u8string rating_text(const float value, const int count)
        {
            const int tenths { static_cast<int>(std::lround(value * 10.0f)) };
            std::u8string text { to_u8(tenths / 10) };
            if (tenths % 10 != 0)
                text += u8"." + to_u8(tenths % 10);
            return text + u8" / " + to_u8(count);
        }

        // 색 고르기의 처음 값이다. 8비트로 #3366FF80이다.
        constexpr luil::hsv_color color_start { 225.0f, 0.8f, 1.0f, 0.5f };

        [[nodiscard]] int percent_of(const float unit)
        {
            return static_cast<int>(std::lround(unit * 100.0f));
        }

        // "색: #3366FF80 · 색상 225° · 채도 80% · 명도 100% · 알파 50%"다. 16진 글은 `format_hex_color`라 대문자다.
        [[nodiscard]] std::u8string color_text(const luil::hsv_color& color)
        {
            return u8"색: " + luil::format_hex_color(luil::color_from_hsv(color), true) + u8" · 색상 " + to_u8(static_cast<int>(std::lround(color.hue))) + u8"° · 채도 "
                + to_u8(percent_of(color.saturation)) + u8"% · 명도 " + to_u8(percent_of(color.value)) + u8"% · 알파 " + to_u8(percent_of(color.alpha)) + u8"%";
        }

        // 초안 전체를 바꾼다. 색이 바뀌면 16진 칸이 그 색의 글로 돌아간다.
        void replace_text(luil::text::text_edit_state& state, const std::u8string_view text, const luil::text_input_target target)
        {
            luil::text_edit_request request {};
            request.target = target;
            request.command = luil::text::text_edit_command::replace_all;
            request.text = std::u8string { text };
            request.offset = request.text.size();
            luil::apply_text_edit(state, request);
        }

        // 같은 컨트롤의 모양 하나다. 위에 고른 값을 적고 아래에 컨트롤을 둔다. 글이 비면 바로 위 견본의 글을 함께 쓴다.
        struct style_sample
        {
            std::u8string key {};
            std::u8string caption {};
            std::unique_ptr<luil::ui_element> element {};
        };

        // 견본들을 한 줄에 같은 폭으로 나란히 세운다. `height`는 컨트롤의 높이다.
        void add_samples(page_layout& page, const std::u8string& owner, const float height, std::vector<style_sample> samples)
        {
            const float caption_height { samples.empty() || samples.front().caption.empty() ? 0.0f : text_row_height(12.0f, 22.0f) };
            luil::stack_config line_config {};
            line_config.direction = luil::stack_direction::row;
            line_config.spacing = row_spacing;
            auto line { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, u8"gallery/" + owner }, line_config) };
            for (style_sample& sample : samples)
            {
                const std::u8string key { u8"gallery/" + owner + u8"-" + sample.key };
                auto column { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, key + u8"-column" }, luil::stack_config {}) };
                if (caption_height > 0.0f)
                    column->add(make_label({ kind_text, key + u8"-caption" }, std::move(sample.caption), 12.0f, luil::label_color_role::primary), caption_height);
                column->add(std::move(sample.element), height);
                line->add(std::move(column), luil::stack_item { .weight = 1.0f, .maximum = sample_width });
            }
            page.add(std::move(line), caption_height + height);
        }

        // 두 칸짜리 견본 묶음이다. 모든 견본이 `selected` 하나를 함께 쓴다.
        //  - 항목의 id에는 묶음이 들지 않으므로 항목 값 앞에 견본의 키를 붙이고, 메시지에서 뗀다.
        [[nodiscard]] luil::choice_group_config sample_choice(const std::u8string& key, std::u8string name, const std::u8string& selected)
        {
            const std::u8string prefix { key + u8"/" };
            luil::choice_group_config config {};
            config.owner = u8"gallery/" + key;
            config.name = std::move(name);
            config.style = luil::choice_style::toggle;
            config.items = { { prefix + u8"day", u8"낮" }, { prefix + u8"night", u8"밤" } };
            config.selected = prefix + selected;
            config.select = [length = prefix.size()](const std::u8string& value) { return luil::make_app_action(gallery_choice_intent { value.substr(length), u8"sample" }); };
            return config;
        }

        [[nodiscard]] luil::input_action follow_link(const std::u8string_view destination)
        {
            if (destination == u8"app:theme")
                return luil::make_app_action(navigate_intent { std::u8string { page_theme } });
            if (destination == u8"app:tabs")
                return luil::make_app_action(navigate_intent { std::u8string { page_tabs } });
            return luil::make_app_action(toast_request_intent { u8"마크다운 링크를 실행했다.", luil::toast_severity::success });
        }

        [[nodiscard]] std::unique_ptr<luil::text_button_element> button(std::u8string key, std::u8string text, const luil::text_button_visual visual, luil::ui_action action)
        {
            luil::text_button_config config {};
            config.text = std::move(text);
            config.visual = visual;
            auto element { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_layout, std::move(key) }, std::move(config)) };
            element->set_cursor(luil::ui_cursor::hand);
            element->set_action(luil::ui_trigger::left_click, std::move(action));
            return element;
        }

        [[nodiscard]] std::unique_ptr<luil::stack_element> row(std::u8string owner)
        {
            luil::stack_config config {};
            config.direction = luil::stack_direction::row;
            config.spacing = row_spacing;
            return std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, std::move(owner) }, config);
        }

        // "기본 문구 선호: en · 강조색 이름: Blue" 꼴이다. 시작할 때는 정하지 않은 상태라 "시스템"을 가리켜도 한국어다.
        [[nodiscard]] std::u8string language_state_text()
        {
            std::u8string text { u8"기본 문구 선호: " };
            if (const std::optional<std::vector<std::u8string>> chosen { luil::text_languages() }; chosen.has_value() == false)
                text += u8"정하지 않음";
            else if (chosen->empty())
                text += u8"빈 목록";
            else
            {
                for (std::size_t index { 0 }; index < chosen->size(); ++index)
                    text += (index == 0u ? std::u8string {} : std::u8string { u8", " }) + (*chosen)[index];
            }
            return text + u8" · 강조색 이름: " + std::u8string { luil::accent_label(luil::accent_for(u8"blue")) };
        }

        [[nodiscard]] std::unique_ptr<luil::check_element> toggle(std::u8string key, std::u8string label, const bool checked, const luil::check_style style)
        {
            luil::check_config config {};
            config.owner = u8"gallery/" + key;
            config.style = style;
            config.label = std::move(label);
            config.checked = checked;
            config.toggle = luil::make_message_action(gallery_toggle_intent { std::move(key) });
            return std::make_unique<luil::check_element>(std::move(config));
        }
    }

    gallery_page::gallery_page()
    {
        replace_text(color_hex_, luil::format_hex_color(luil::color_from_hsv(color_), true), target_gallery_color_hex);
    }

    void gallery_page::set_app_style(std::shared_ptr<const luil::ui_style> style) noexcept
    {
        app_style_ = std::move(style);
    }

    bool gallery_page::handle(const luil::app_message& message)
    {
        if (const auto* const color { message.get<gallery_color_intent>() }; color != nullptr)
        {
            // 범위 다듬기는 값을 가진 앱의 몫이다. 16진 칸은 그 색의 글로 다시 쓴다.
            color_ = luil::clamp_hsv(color->value);
            replace_text(color_hex_, luil::format_hex_color(luil::color_from_hsv(color_), true), target_gallery_color_hex);
            color_hex_invalid_ = false;
            return true;
        }
        if (message.get<gallery_color_commit_intent>() != nullptr)
        {
            // 읽히면 지금 값을 keep으로 넘겨 회색·검정에서도 색상과 채도를 지킨다. 읽히지 않으면 칸을 붉게 둔다.
            const luil::hex_color_check check { luil::check_hex_color(color_hex_.text, true) };
            color_hex_invalid_ = check.valid() == false;
            if (check.valid())
            {
                color_ = luil::hsv_from_color(*check.color, color_);
                replace_text(color_hex_, luil::format_hex_color(luil::color_from_hsv(color_), true), target_gallery_color_hex);
            }
            return true;
        }
        if (const auto* const edit { message.get<edit_intent>() }; edit != nullptr)
        {
            // 남의 칸이면 다음 페이지가 받는다. 넣는 글은 16진 글자만 남긴다.
            if (edit->request.target != target_gallery_color_hex)
                return false;
            luil::apply_text_edit(color_hex_, edit->request, luil::hex_color_filter());
            return true;
        }
        if (const auto* const composition { message.get<composition_intent>() }; composition != nullptr)
        {
            if (composition->event.target != target_gallery_color_hex)
                return false;
            if (composition->event.composing)
                color_composition_ = composition->event;
            else
                color_composition_.reset();
            return true;
        }
        if (const auto* const toggle { message.get<gallery_toggle_intent>() }; toggle != nullptr)
        {
            if (toggle->key == u8"autosave")
                autosave_ = !autosave_;
            if (toggle->key == u8"bold")
                bold_ = !bold_;
            if (toggle->key == u8"italic")
                italic_ = !italic_;
            if (toggle->key == u8"pinned")
                pinned_ = !pinned_;
            return true;
        }
        if (const auto* const value { message.get<gallery_value_intent>() }; value != nullptr)
        {
            // 범위 다듬기는 값을 가진 앱의 몫이다 (slider_config).
            const auto apply = [value](float& target, const float minimum, const float maximum) { target = std::clamp(value->relative ? target + value->value : value->value, minimum, maximum); };
            if (value->key == u8"volume")
                apply(volume_, 0.0f, 150.0f);
            else if (value->key == u8"balance")
                apply(balance_, -100.0f, 100.0f);
            else if (value->key == u8"position")
                apply(position_, 0.0f, 1440.0f);
            else
                apply(value_, 0.0f, 100.0f);
            return true;
        }
        if (const auto* const rating { message.get<gallery_rating_intent>() }; rating != nullptr)
        {
            // 범위 다듬기는 값을 가진 앱의 몫이다 (rating_config).
            const float value { std::clamp(rating->value, 0.0f, 5.0f) };
            if (rating->key == u8"whole")
                rating_whole_ = value;
            else if (rating->key == u8"half")
                rating_half_ = value;
            else if (rating->key == u8"reset")
                rating_whole_ = rating_half_ = 0.0f;
            return true;
        }
        if (const auto* const shortcut { message.get<gallery_shortcut_intent>() }; shortcut != nullptr)
        {
            // 예약 키는 정하지 않고 그렇다고 보여 준다. 저장할 때는 글로 왕복한다 (shortcut_label·parse_shortcut).
            if (luil::system_reserved_chord(shortcut->chord))
            {
                shortcut_note_ = u8"시스템 예약 키라 정할 수 없다 — " + luil::shortcut_label(shortcut->chord);
                return true;
            }
            shortcut_ = luil::parse_shortcut(luil::shortcut_label(shortcut->chord)).value_or(luil::key_chord {});
            shortcut_note_.clear();
            return true;
        }
        if (const auto* const preview { message.get<gallery_preview_intent>() }; preview != nullptr)
        {
            preview_open_ = preview->open;
            return true;
        }
        if (const auto* const toolbar { message.get<gallery_toolbar_intent>() }; toolbar != nullptr)
        {
            toolbar_shown_ = toolbar->shown;
            return true;
        }
        if (const auto* const scroll { message.get<gallery_scroll_intent>() }; scroll != nullptr)
        {
            float& offset { scroll->controls ? controls_scroll_ : overview_scroll_ };
            offset = std::max(0.0f, offset + scroll->delta);
            return true;
        }
        if (const auto* const choice { message.get<gallery_choice_intent>() }; choice != nullptr)
        {
            (choice->group == u8"language" ? language_ : choice->group == u8"sample" ? sample_ : choice_) = choice->value;
            return true;
        }
        if (message.get<gallery_reset_intent>() != nullptr)
        {
            autosave_ = true;
            bold_ = false;
            italic_ = false;
            pinned_ = true;
            value_ = 65.0f;
            volume_ = 72.0f;
            balance_ = -18.0f;
            position_ = 400.0f;
            rating_whole_ = 3.0f;
            rating_half_ = 3.5f;
            color_ = color_start;
            replace_text(color_hex_, luil::format_hex_color(luil::color_from_hsv(color_), true), target_gallery_color_hex);
            color_hex_invalid_ = false;
            choice_ = u8"comfortable";
            language_ = u8"system";
            sample_ = u8"day";
            return true;
        }
        return false;
    }

    std::unique_ptr<luil::ui_element> gallery_page::build_overview(const float width, const float scale)
    {
        page_layout page { u8"overview", width, scale, overview_max_width };
        page.heading(u8"luil UI 갤러리", u8"기능을 직접 조작해 보고 필요한 페이지부터 프로젝트에 가져간다.");
        auto actions { row(u8"overview/actions") };
        actions->add_fit(button(u8"overview/start", u8"컨트롤 둘러보기", luil::text_button_visual::accent, luil::make_message_action(navigate_intent { std::u8string { page_controls } })));
        actions->add_fit(button(u8"overview/theme", u8"모양 설정", luil::text_button_visual::normal, luil::make_message_action(navigate_intent { std::u8string { page_theme } })));
        page.add(std::move(actions), button_row_height(metrics_of(app_style_)));
        page.gap(24.0f);

        // 색인 페이지 자신은 카드로 두지 않는다.
        std::vector<navigation_page> features {};
        for (const navigation_page& item : navigation_pages)
            if (item.key != page_overview)
                features.push_back(item);

        const float content_width { page_layout::content_width(width, overview_max_width) };
        const std::size_t columns { content_width >= 720.0f ? 3u : (content_width >= 460.0f ? 2u : 1u) };
        const std::size_t rows { (features.size() + columns - 1) / columns };
        luil::grid_config config {};
        config.column_spacing = 12.0f;
        config.row_spacing = 12.0f;
        config.columns.assign(columns, luil::grid_track::flexible());

        // 카드의 높이는 모두 같고 설명이 가장 길게 선 카드를 따른다.
        const float card_width { std::max(0.0f, (content_width - config.column_spacing * static_cast<float>(columns - 1)) / static_cast<float>(columns)) };
        constexpr float card_slack { 12.0f };
        float card_height { 0.0f };
        std::vector<std::unique_ptr<luil::ui_element>> cards {};
        for (const navigation_page& item : features)
        {
            const std::u8string key { item.key };
            const std::u8string title { item.label };
            const std::u8string description { feature_description(item.key) };
            luil::stack_config body_config {};
            body_config.padding = luil::edge_insets::all(16.0f);
            auto body { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, u8"feature-body/" + key }, body_config) };
            body->add_fit(make_sentence({ kind_text, key + u8"/title" }, title, 15.0f, luil::label_color_role::primary, 26.0f));
            body->add_fit(make_sentence({ kind_text, key + u8"/description" }, description, 11.0f, luil::label_color_role::dim, 24.0f));
            card_height = std::max(card_height, fitted_height(*body, card_width, scale) + card_slack);

            luil::panel_config card {};
            card.corner_radius = 8.0f;
            card.border = [](const luil::ui_color_palette& palette) { return palette.control_border; };
            card.hover_fill = true;
            auto panel { std::make_unique<luil::panel_element>(luil::ui_element_id { kind_layout, u8"feature/" + key }, std::move(card)) };
            panel->set_access_name(title);
            panel->set_search_label(title);
            panel->set_cursor(luil::ui_cursor::hand);
            panel->set_tooltip(description);
            panel->set_action(luil::ui_trigger::left_click, luil::make_message_action(navigate_intent { key }));
            panel->set_content(std::move(body));
            cards.push_back(std::move(panel));
        }
        config.rows.assign(rows, luil::grid_track::fixed(card_height));
        auto grid { std::make_unique<luil::grid_element>(luil::ui_element_id { kind_layout, u8"feature-index" }, config) };
        for (std::size_t index = 0; index < cards.size(); ++index)
            grid->add(std::move(cards[index]), { .row = index / columns, .column = index % columns });
        page.add(std::move(grid), static_cast<float>(rows) * (card_height + 12.0f) - 12.0f);
        page.gap(16.0f);
        page.add_fit(make_sentence({ kind_text, u8"overview/keyboard" }, u8"Tab으로 이동 · 방향키로 그룹 선택 · Enter/Space로 실행 · Esc로 닫기", 12.0f, luil::label_color_role::dim, 24.0f));
        return page.finish(overview_scroll_, [](const float delta) { return luil::make_app_action(gallery_scroll_intent { false, delta }); });
    }

    std::unique_ptr<luil::ui_element> gallery_page::build_controls(const float width, const float scale)
    {
        page_layout page { u8"controls", width, scale };
        page.heading(std::u8string { navigation_label(page_controls) }, u8"상태가 실제로 바뀌는 공용 컨트롤이다. 직접 눌러 본다.");

        page.begin_card(u8"단추");
        auto buttons { row(u8"gallery/buttons") };
        buttons->add_fit(button(u8"gallery/notify", u8"알림 보내기", luil::text_button_visual::accent,
            luil::make_message_action(toast_request_intent { u8"공용 단추에서 보낸 알림이다.", luil::toast_severity::success })));
        buttons->add_fit(button(u8"gallery/reset", u8"상태 초기화", luil::text_button_visual::danger, luil::make_message_action(gallery_reset_intent {})));
        buttons->add_fit(button(u8"gallery/theme", u8"모양 설정", luil::text_button_visual::link, luil::make_message_action(navigate_intent { std::u8string { page_theme } })));
        auto disabled { button(u8"gallery/disabled", u8"비활성 단추", luil::text_button_visual::normal, {}) };
        disabled->set_enabled(false);
        buttons->add_fit(std::move(disabled));
        page.add(std::move(buttons), button_row_height(metrics_of(app_style_)));
        page.end_card();

        page.begin_card(u8"토글 칩", u8"칩마다 따로 켜고 끈다.");
        auto toggles { row(u8"gallery/toggles") };
        toggles->add_fit(toggle(u8"bold", u8"굵게", bold_, luil::check_style::toggle_chip));
        toggles->add_fit(toggle(u8"italic", u8"기울임", italic_, luil::check_style::toggle_chip));
        toggles->add_fit(toggle(u8"pinned", u8"상단 고정", pinned_, luil::check_style::toggle_chip));
        page.add(std::move(toggles), button_row_height(metrics_of(app_style_)));
        page.gap(4.0f);

        luil::markdown_config preview {};
        preview.text = u8"선택한 서식: ";
        if (bold_)
            preview.text += u8"**굵은 글씨** ";
        if (italic_)
            preview.text += u8"*기울임 글씨* ";
        if (bold_ == false && italic_ == false)
            preview.text += u8"기본 글씨";
        preview.text += pinned_ ? u8" · 상단 고정 켜짐" : u8" · 상단 고정 꺼짐";
        auto format_preview { std::make_unique<luil::markdown_element>(luil::ui_element_id { kind_text, u8"gallery/format-preview" }, std::move(preview)) };
        const float preview_height { std::max(32.0f, fitted_height(*format_preview, page_layout::card_content_width(width), scale)) };
        page.add(std::move(format_preview), preview_height);
        page.end_card();

        // 굵기마다 진짜 face로 선다. 설치되지 않은 굵기는 가장 가까운 face이고, semibold 이상이 모자라면 획을 덧칠한다.
        page.begin_card(u8"글 굵기", u8"글자 굵기와 기울임을 골라 그린 견본이다.");
        auto weights { std::make_unique<flow_row_element>(luil::ui_element_id { kind_layout, u8"gallery/weights" }, row_spacing, text_row_height(14.0f, 26.0f)) };
        const std::pair<luil::font_weight, std::u8string_view> ladder[] {
            { luil::font_weight::light, u8"Light 가벼움" },
            { luil::font_weight::regular, u8"Regular 보통" },
            { luil::font_weight::semibold, u8"Semibold 조금 굵게" },
            { luil::font_weight::bold, u8"Bold 굵게" },
            { luil::font_weight::black, u8"Black 아주 굵게" },
        };
        for (const auto& [weight, text] : ladder)
        {
            luil::label_config weighted { .text = std::u8string { text }, .font_size = 14.0f, .weight = weight, .color = luil::label_color_role::primary };
            const std::u8string key { u8"gallery/weight/" + std::u8string { text.substr(0, text.find(u8' ')) } };
            weights->add(std::make_unique<luil::label_element>(luil::ui_element_id { kind_text, key }, std::move(weighted)));
        }
        page.add_fit(std::move(weights));
        sentence_config leaning { .text = u8"Italic 기울임 — 기울임 글꼴이 없는 한글은 눕혀 그린다", .font_size = 14.0f, .color = luil::label_color_role::primary, .row_height = 26.0f, .slant = luil::font_slant::italic };
        page.add_fit(std::make_unique<sentence_element>(luil::ui_element_id { kind_text, u8"gallery/weight/italic" }, std::move(leaning)));
        page.end_card();

        page.begin_card(u8"즉시 적용 스위치");
        page.add(toggle(u8"autosave", u8"자동 저장", autosave_, luil::check_style::toggle_switch), check_line_height(metrics_of(app_style_)));
        page.add_fit(make_sentence({ kind_text, u8"gallery/autosave-status" }, autosave_ ? u8"바뀐 내용을 자동으로 저장한다." : u8"저장 단추를 눌러야 저장한다.", 11.0f, luil::label_color_role::dim, 18.0f));
        page.end_card();

        luil::choice_group_config choices {};
        choices.owner = u8"gallery/density";
        choices.name = u8"표시 밀도";
        choices.style = luil::choice_style::toggle;
        choices.items = { { u8"compact", u8"간결하게" }, { u8"comfortable", u8"여유롭게" }, { u8"wide", u8"넓게" } };
        choices.selected = choice_;
        choices.select = [](const std::u8string& value) { return luil::make_app_action(gallery_choice_intent { value }); };
        page.begin_card(u8"선택 묶음", u8"여럿 가운데 하나를 고른다. 고른 칸만 판이 떠오른다.");
        // 기본은 맞춤이다 — 칸이 가장 긴 글에 맞춘 같은 폭이라 화면이 넓어도 고른 칸이 멀어지지 않는다.
        page.add(std::make_unique<luil::choice_group_element>(std::move(choices)), choice_row_height(metrics_of(app_style_)));
        page.gap(14.0f);
        // 설정 화면처럼 줄을 맞출 때는 앱이 판 폭 채움을 고른다.
        page.add_fit(make_sentence({ kind_text, u8"gallery/language-title" }, u8"판 폭에 채움 — 언어", 11.0f, luil::label_color_role::dim, 18.0f));
        luil::choice_group_config languages {};
        languages.owner = u8"gallery/language";
        languages.name = u8"언어";
        languages.style = luil::choice_style::toggle;
        languages.width = luil::choice_width::fill;
        languages.items = { { u8"system", u8"시스템" }, { u8"ko", u8"한국어" }, { u8"en", u8"English" } };
        languages.selected = language_;
        languages.select = [](const std::u8string& value) { return luil::make_app_action(gallery_choice_intent { value, u8"language" }); };
        page.add(std::make_unique<luil::choice_group_element>(std::move(languages)), choice_row_height(metrics_of(app_style_)));
        page.gap(6.0f);
        // 고른 언어는 셸이 `set_text_languages`로 잇는다. 라이브러리가 지금 무엇을 쓰는지를 그대로 그린다.
        page.add_fit(make_sentence({ kind_text, u8"gallery/language-state" }, language_state_text(), 11.0f, luil::label_color_role::dim, 18.0f));
        page.gap(14.0f);
        // 앱 스타일이 정하는 모양을 여기서는 config로 덮어 나란히 견준다.
        page.add_fit(make_sentence({ kind_text, u8"gallery/choice-outline-title" }, u8"트랙의 테 — 앱 스타일이나 묶음 하나에서 고른다", 11.0f, luil::label_color_role::dim, 18.0f));
        std::vector<style_sample> choice_outlines {};
        const auto add_choice_outline = [this, &choice_outlines](std::u8string key, std::u8string caption, const luil::track_outline outline) {
            luil::choice_group_config config { sample_choice(u8"choice-outline-" + key, u8"견본 시간대, " + caption, sample_) };
            config.outline = outline;
            choice_outlines.push_back({ std::move(key), std::move(caption), std::make_unique<luil::choice_group_element>(std::move(config)) });
        };
        add_choice_outline(u8"border", u8"가는 테 (기본)", luil::track_outline::control_border);
        add_choice_outline(u8"none", u8"테 없음", luil::track_outline::none);
        add_samples(page, u8"choice-outline", choice_row_height(metrics_of(app_style_)), std::move(choice_outlines));
        page.gap(14.0f);
        page.add_fit(make_sentence({ kind_text, u8"gallery/choice-edge-title" }, u8"고른 칸의 가장자리 — 더 또렷한 색을 고를 수 있다", 11.0f, luil::label_color_role::dim, 18.0f));
        std::vector<style_sample> choice_edges {};
        const auto add_choice_edge = [this, &choice_edges](std::u8string key, std::u8string caption, const luil::segment_edge edge) {
            luil::choice_group_config config { sample_choice(u8"choice-edge-" + key, u8"견본 시간대, " + caption, sample_) };
            config.selected_edge = edge;
            choice_edges.push_back({ std::move(key), std::move(caption), std::make_unique<luil::choice_group_element>(std::move(config)) });
        };
        add_choice_edge(u8"divider", u8"구분선 (기본)", luil::segment_edge::divider);
        add_choice_edge(u8"border", u8"컨트롤 테두리", luil::segment_edge::control_border);
        add_choice_edge(u8"accent", u8"강조색", luil::segment_edge::accent);
        add_samples(page, u8"choice-edge", choice_row_height(metrics_of(app_style_)), std::move(choice_edges));
        page.end_card();

        page.begin_card(u8"진행률 · " + to_u8(static_cast<int>(value_)) + u8"%");
        luil::slider_config slider {};
        slider.maximum = 100.0f;
        slider.value = value_;
        slider.change = [](const float delta) { return luil::make_app_action(gallery_value_intent { delta, true }); };
        slider.change_to = [](const float value) { return luil::make_app_action(gallery_value_intent { value, false }); };
        page.add(std::make_unique<luil::slider_element>(luil::ui_element_id { kind_layout, u8"gallery/slider" }, std::move(slider)), { .length = metrics_of(app_style_).controls.slider_row_height, .cross_length = bar_width });
        page.gap();
        page.add(std::make_unique<luil::progress_element>(luil::ui_element_id { kind_layout, u8"gallery/progress" }, luil::progress_config { .value = value_ / 100.0f }),
            { .length = 8.0f, .cross_length = bar_width });
        page.gap();
        // 슬라이더와 진행 막대의 빈 트랙이 갖는 두 모양이다. 네 막대가 위의 값 하나를 함께 보인다.
        page.add_fit(make_sentence({ kind_text, u8"gallery/bar-outline-title" }, u8"빈 트랙의 테 — 앱 스타일이나 막대 하나에서 고른다", 11.0f, luil::label_color_role::dim, 18.0f));
        std::vector<style_sample> slider_outlines {};
        std::vector<style_sample> progress_outlines {};
        const auto add_bar_outline = [this, &slider_outlines, &progress_outlines](const std::u8string& key, const std::u8string& caption, const luil::track_outline outline) {
            luil::slider_config bar {};
            bar.maximum = 100.0f;
            bar.value = value_;
            bar.change = [](const float delta) { return luil::make_app_action(gallery_value_intent { delta, true }); };
            bar.change_to = [](const float value) { return luil::make_app_action(gallery_value_intent { value, false }); };
            bar.outline = outline;
            auto handle { std::make_unique<luil::slider_element>(luil::ui_element_id { kind_layout, u8"gallery/slider-outline-" + key }, std::move(bar)) };
            handle->set_access_name(u8"견본 슬라이더, " + caption);
            slider_outlines.push_back({ key, caption, std::move(handle) });

            luil::progress_config filled { .value = value_ / 100.0f };
            filled.outline = outline;
            auto shown { std::make_unique<luil::progress_element>(luil::ui_element_id { kind_layout, u8"gallery/progress-outline-" + key }, std::move(filled)) };
            shown->set_access_name(u8"견본 진행 막대, " + caption);
            progress_outlines.push_back({ key, {}, std::move(shown) });
        };
        add_bar_outline(u8"border", u8"가는 테 (기본)", luil::track_outline::control_border);
        add_bar_outline(u8"none", u8"테 없음", luil::track_outline::none);
        add_samples(page, u8"slider-outline", metrics_of(app_style_).controls.slider_row_height, std::move(slider_outlines));
        page.gap(6.0f);
        add_samples(page, u8"progress-outline", 8.0f, std::move(progress_outlines));
        page.gap();
        // 끝을 모르는 진행은 값 없이 도는 스피너다. 움직임 줄이기 설정에서는 멈춘 모양으로 그린다.
        auto busy { row(u8"gallery/busy") };
        busy->add(std::make_unique<luil::spinner_element>(luil::ui_element_id { kind_layout, u8"gallery/spinner" }, luil::spinner_config { .name = u8"동기화 중" }),
            luil::stack_item { .length = 20.0f, .cross_length = 20.0f });
        busy->add_fit(make_label({ kind_text, u8"gallery/busy-text" }, u8"동기화하는 중… 끝을 모르는 작업", 12.0f, luil::label_color_role::dim));
        page.add(std::move(busy), text_row_height(12.0f, 24.0f));
        page.end_card();

        // 별점: 정수 별과 반 별은 조작하고 평균은 같은 모양의 표시 전용이다. 줄마다 값을 label로 그려 화면과 보조 기술이 같은 말을 한다.
        page.begin_card(u8"별점", u8"별을 누르거나 끌고 ← →로 옮긴다. 같은 별을 다시 누르면 지운다. 평균은 표시 전용이다.");
        const auto rating_line = [&page](std::u8string key, std::u8string name, std::u8string title, const float value, const luil::rating_precision precision, const bool editable) {
            luil::rating_config config {};
            config.owner = u8"gallery/rating-" + key;
            config.name = std::move(name);
            config.value = value;
            config.precision = precision;
            if (editable)
                config.change_to = [key](const float target) { return luil::make_app_action(gallery_rating_intent { key, target }); };
            const float width { luil::rating_element::width_for(config) };
            const float height { luil::rating_element::height_for(config) };
            auto line { row(u8"gallery/rating-" + key + u8"-row") };
            line->add(std::make_unique<luil::rating_element>(std::move(config)), luil::stack_item { .length = width, .cross_length = height });
            line->add_fit(make_label({ kind_text, u8"gallery/rating-" + key + u8"-value" }, std::move(title) + u8": " + rating_text(value, 5), 13.0f, luil::label_color_role::primary));
            page.add(std::move(line), std::max(height, text_row_height(13.0f, 18.0f)));
            page.gap();
        };
        rating_line(u8"whole", u8"별점", u8"별점", rating_whole_, luil::rating_precision::whole, true);
        rating_line(u8"half", u8"반 별 점수", u8"반 별", rating_half_, luil::rating_precision::half, true);
        rating_line(u8"average", u8"평균 점수", u8"평균", rating_average, luil::rating_precision::whole, false);
        auto rating_actions { row(u8"gallery/rating-actions") };
        rating_actions->add_fit(button(u8"gallery/rating-reset", u8"별점 초기화", luil::text_button_visual::normal, luil::make_message_action(gallery_rating_intent { u8"reset", 0.0f })));
        page.add(std::move(rating_actions), button_row_height(metrics_of(app_style_)));
        page.end_card();

        // 색 고르기: 판·막대·견본·16진 칸을 한 본체에 담는다. 값은 label로도 그려 화면과 보조 기술이 같은 말을 한다.
        page.begin_card(u8"색 고르기", u8"판을 누르거나 끌고 막대와 화살표 키로 고른다. 16진 칸은 Enter나 칸을 떠날 때 확정한다.");
        luil::color_picker_config picker {};
        picker.owner = u8"gallery/color";
        picker.value = color_;
        picker.alpha = true;
        picker.change_to = [](const luil::hsv_color value) { return luil::make_app_action(gallery_color_intent { value }); };
        picker.hex = luil::color_picker_hex {
            .id = { kind_gallery_color_hex_input, u8"gallery/color-hex" },
            .value = luil::make_text_input_view(color_hex_, color_composition_, target_gallery_color_hex),
            .invalid = color_hex_invalid_,
            .commit = luil::make_message_action(gallery_color_commit_intent {}),
        };
        // 첫 견본은 처음 색이다. 원래 색 되돌리기를 앱이 이렇게 준다.
        picker.presets = {
            { luil::color_from_hsv(color_start), u8"처음 색" }, { luil::make_ui_color(0xE5, 0x39, 0x35), u8"빨강" },
            { luil::make_ui_color(0x80, 0x80, 0x80), u8"회색" }, { luil::make_ui_color(0, 0, 0, 0), u8"투명" }
        };
        const luil::size_f picker_size { luil::color_picker_element::size_for(picker, metrics_of(app_style_)) };
        page.add(std::make_unique<luil::color_picker_element>(std::move(picker)), luil::stack_item { .length = picker_size.height, .cross_length = picker_size.width });
        page.gap(8.0f);
        page.add_fit(make_sentence({ kind_text, u8"gallery/color-value" }, color_text(color_), 13.0f, luil::label_color_role::primary, 24.0f));
        page.end_card();

        // 자석 막대: 앱이 정한 지점 근처에서 손잡이가 붙고, Ctrl을 누른 채 끌면 자석 없이 놓는다.
        page.begin_card(u8"자석 막대", u8"표식 근처에서 손잡이가 붙는다. Ctrl을 누른 채 끌면 자석 없이 놓는다.");
        const float slider_row { metrics_of(app_style_).controls.slider_row_height };
        const auto magnet_slider = [&page, slider_row](std::u8string key, std::u8string name, std::u8string caption, const float minimum, const float maximum, const float value, std::vector<float> magnets) {
            page.add_fit(make_sentence({ kind_text, u8"gallery/" + key + u8"-value" }, std::move(caption), 12.0f, luil::label_color_role::primary, 24.0f));
            luil::slider_config config {};
            config.minimum = minimum;
            config.maximum = maximum;
            config.value = value;
            config.magnets = std::move(magnets);
            config.change = [key](const float delta) { return luil::make_app_action(gallery_value_intent { delta, true, key }); };
            config.change_to = [key](const float target) { return luil::make_app_action(gallery_value_intent { target, false, key }); };
            auto element { std::make_unique<luil::slider_element>(luil::ui_element_id { kind_layout, u8"gallery/" + key }, std::move(config)) };
            element->set_tooltip(std::move(name));
            page.add(std::move(element), { .length = slider_row, .cross_length = bar_width });
            page.gap();
        };
        const int balance { static_cast<int>(std::lround(balance_)) };
        const std::u8string balance_text { balance == 0 ? std::u8string { u8"가운데" } : (balance < 0 ? u8"왼쪽 " + to_u8(-balance) : u8"오른쪽 " + to_u8(balance)) };
        const int position { static_cast<int>(std::lround(position_)) };
        const int seconds { position % 60 };
        const std::u8string position_text { to_u8(position / 60) + u8":" + (seconds < 10 ? u8"0" : u8"") + to_u8(seconds) + u8" / 24:00" };
        magnet_slider(u8"volume", u8"볼륨", u8"볼륨  " + to_u8(static_cast<int>(std::lround(volume_))) + u8"% — 100%에 붙는다", 0.0f, 150.0f, volume_, { 100.0f });
        magnet_slider(u8"balance", u8"좌우 균형", u8"좌우 균형  " + balance_text + u8" — 가운데에 붙는다", -100.0f, 100.0f, balance_, { 0.0f });
        magnet_slider(u8"position", u8"재생 위치", u8"재생 위치  " + position_text + u8" — 장이 시작하는 자리에 붙는다", 0.0f, 1440.0f, position_, { 192.0f, 580.0f, 905.0f, 1290.0f });
        page.end_card();

        page.begin_card(u8"마크다운 도움말", u8"도움말 안으로 마우스를 옮겨도 유지된다. 링크를 누르거나 Esc로 닫아 본다.");

        // 단축키 잡기 칸: 초점을 가진 동안 Tab·Esc·Alt 조합까지 모든 키가 이 칸의 것이다.
        page.add_fit(make_sentence({ kind_text, u8"gallery/shortcut-title" }, u8"단축키 잡기", 15.0f, luil::label_color_role::primary, 28.0f, section_title_level));
        page.add_fit(make_sentence({ kind_text, u8"gallery/shortcut-help" }, u8"칸을 누르고 키를 누른다. Tab·Esc도 잡힌다. 빠져나가려면 다른 곳을 누른다.", 12.0f, luil::label_color_role::dim, 24.0f));
        auto shortcut_row { row(u8"gallery/shortcut-row") };
        const std::u8string current { luil::shortcut_label(shortcut_) };
        // 눌러서 초점을 받는 자리라 누름 자체는 아무 일도 하지 않는다.
        const luil::ui_action focus_only { [](const luil::ui_action_context&) -> std::vector<luil::input_action> { return {}; } };
        auto capture { button(u8"gallery/shortcut", current.empty() ? u8"(없음)" : current, luil::text_button_visual::normal, focus_only) };
        capture->set_tooltip(luil::label_with_shortcut(u8"명령 팔레트 열기", shortcut_));
        capture->set_key_capture(luil::key_capture_target {
            .on_key = [](const luil::key_pressed_event& event) -> std::vector<luil::input_action> { return { luil::make_app_action(gallery_shortcut_intent { luil::chord_of(event) }) }; },
        });
        shortcut_row->add(std::move(capture), luil::stack_item { .length = 160.0f, .cross_length = button_row_height(metrics_of(app_style_)) });
        shortcut_row->add(button(u8"gallery/shortcut-clear", u8"지우기", luil::text_button_visual::normal, luil::make_message_action(gallery_shortcut_intent {})),
            luil::stack_item { .length = 72.0f, .cross_length = button_row_height(metrics_of(app_style_)) });
        page.add(std::move(shortcut_row), button_row_height(metrics_of(app_style_)));
        if (shortcut_note_.empty() == false)
            page.add_fit(make_sentence({ kind_text, u8"gallery/shortcut-note" }, shortcut_note_, 12.0f, luil::label_color_role::dim, 24.0f));
        page.gap(24.0f);

        // 경로 조각 막대: 폭이 모자라면 앞부터 "…"로 접는다. 꺾쇠는 아래 단계, "…"는 접힌 조각을 연다.
        luil::breadcrumb_config path {};
        path.owner = u8"gallery/path";
        path.segments = {
            { u8"c", u8"C:", true },
            { u8"users", u8"Users", true },
            { u8"someone", u8"someone", true },
            { u8"documents", u8"Documents", true },
            { u8"projects", u8"Projects", true },
            { u8"luil", u8"luil", false },
        };
        path.navigate = [](const std::u8string& key) { return luil::make_app_action(toast_request_intent { u8"이동: " + key }); };
        path.open_children = [](const std::u8string& key, const luil::ui_action_context&) { return luil::make_app_action(toast_request_intent { u8"하위 항목 메뉴: " + key }); };
        path.open_collapsed = [](const std::vector<std::u8string>& keys, const luil::ui_action_context&) {
            std::u8string listed {};
            for (const std::u8string& key : keys)
                listed += (listed.empty() ? u8"" : u8" · ") + key;
            return luil::make_app_action(toast_request_intent { u8"접힌 경로: " + listed });
        };
        path.name = u8"경로";
        path.current_label = u8"현재 위치";
        path.children_label = u8"하위 항목";
        path.collapsed_label = u8"앞 경로";
        page.add_fit(make_sentence({ kind_text, u8"gallery/path-title" }, u8"경로 조각 — 창 폭을 줄이면 앞부터 접힌다", 12.0f, luil::label_color_role::dim, 24.0f));
        page.add(std::make_unique<luil::breadcrumb_element>(std::move(path)), luil::breadcrumb_element::height_for({}, metrics_of(app_style_)));
        page.gap(24.0f);

        // 여러 줄 라벨: 폭에서 줄을 바꾸고 두 줄을 넘으면 마지막 줄 끝을 줄인다. 창 폭을 줄여 보세요.
        luil::label_config description {};
        description.text = u8"설명 글은 칸의 폭에서 줄을 바꾼다. 공백에서 먼저 바꾸고, 공백이 없는 긴 낱말은 글자 경계에서 바꾼다. "
                           u8"두 줄을 넘으면 마지막 줄의 끝을 줄여 아래 내용이 밀리지 않는다.";
        description.font_size = 12.0f;
        description.wrap = true;
        description.max_lines = 2;
        page.add(std::make_unique<luil::label_element>(luil::ui_element_id { kind_text, u8"gallery/wrapped-description" }, description), 2.0f * luil::label_element::height_for(description));
        page.gap(24.0f);

        // 가지 단위 팔레트: 안의 기본 컨트롤을 옅게 그린다 (잠긴 판·미리 보기). 고대비에서는 바꾸지 않는다.
        //  - 강조 단추(`text_button_visual::accent`)는 옅은 강조 바탕(`soft_button_*`)과 강조 글자색
        //    (`accent_emphasis_foreground`)을 읽고, 채운 기본 단추는 `accent`·`accent_hover`를 읽는다. 둘 다 옅게 한다.
        //  - `with_alpha`는 알파를 곱하지 않고 **바꾼다.** 옅은 강조 바탕은 이미 반투명(기본 0.25, hover 0.35,
        //    `accent_tones`)이라 0.45로 바꾸면 오히려 짙어진다. 그래서 지금 알파에 비율을 곱한다 — 불투명한 글자·강조색은
        //    0.55·0.45가 되고(전과 같다) 옅은 바탕은 약 0.11·0.16이 된다.
        luil::palette_scope_config faded {};
        faded.palette = [](luil::ui_color_palette colors, luil::color_theme) {
            const auto fade = [](const luil::ui_color color, const float ratio) {
                return luil::with_alpha(color, static_cast<float>((color >> 24U) & 0xFFU) / 255.0f * ratio);
            };
            colors.primary_foreground = fade(colors.primary_foreground, 0.55f);
            colors.secondary_foreground = fade(colors.secondary_foreground, 0.55f);
            colors.accent = fade(colors.accent, 0.45f);
            colors.accent_hover = fade(colors.accent_hover, 0.45f);
            colors.soft_button_background = fade(colors.soft_button_background, 0.45f);
            colors.soft_button_hover_background = fade(colors.soft_button_hover_background, 0.45f);
            colors.accent_emphasis_foreground = fade(colors.accent_emphasis_foreground, 0.55f);
            return colors;
        };
        auto faded_scope { std::make_unique<luil::palette_scope_element>(luil::ui_element_id { kind_layout, u8"gallery/faded" }, std::move(faded)) };
        auto faded_row { std::make_unique<flow_row_element>(luil::ui_element_id { kind_layout, u8"gallery/faded-row" }, row_spacing, button_row_height(metrics_of(app_style_))) };
        faded_row->add(button(u8"gallery/faded-primary", u8"옅게 그린 기본 단추", luil::text_button_visual::accent, luil::make_message_action(toast_request_intent { u8"옅은 판 안의 단추" })));
        faded_row->add(make_sentence({ kind_text, u8"gallery/faded-text" }, u8"판 안의 글과 강조색이 함께 옅어진다.", 12.0f, luil::label_color_role::primary, 24.0f));
        faded_scope->set_content(std::move(faded_row));
        page.add_fit(std::move(faded_scope));
        page.gap(24.0f);

        // 변을 고른 테두리: 위·아래만 그어 목록 띠처럼 앞뒤 내용과 가른다.
        luil::panel_config strip {};
        strip.background = [](const luil::ui_color_palette& palette) { return palette.window_background; };
        strip.border = [](const luil::ui_color_palette& palette) { return palette.divider; };
        strip.border_sides = { .top = true, .right = false, .bottom = true, .left = false };
        auto strip_panel { std::make_unique<luil::panel_element>(luil::ui_element_id { kind_layout, u8"gallery/border-strip" }, std::move(strip)) };
        strip_panel->set_content(make_label({ kind_text, u8"gallery/border-strip-text" }, u8"위·아래 변만 긋는 판이다.", 12.0f, luil::label_color_role::primary));
        page.add(std::move(strip_panel), text_row_height(12.0f, 32.0f));
        page.gap(24.0f);

        // 머무름: 카드 위에 0.35초 머무르면 미리보기가 열리고, 떠나거나 누르면 닫힌다.
        luil::panel_config card_config {};
        card_config.corner_radius = 6.0f;
        card_config.border = [](const luil::ui_color_palette& palette) { return palette.control_border; };
        auto dwell_card { std::make_unique<luil::panel_element>(luil::ui_element_id { kind_layout, u8"gallery/dwell-card" }, std::move(card_config)) };
        dwell_card->set_content(make_label({ kind_text, u8"gallery/dwell-card-text" }, u8"여기에 포인터를 잠시 머무른다", 12.0f, luil::label_color_role::primary));
        dwell_card->set_hover_dwell(luil::hover_dwell_target {
            .delay = std::chrono::milliseconds { 350 },
            .on_dwell = luil::make_message_action(gallery_preview_intent { true }),
            .on_end = luil::make_message_action(gallery_preview_intent { false }),
        });
        page.add(std::move(dwell_card), text_row_height(12.0f, 36.0f));
        page.add_fit(make_sentence({ kind_text, u8"gallery/dwell-preview" }, preview_open_ ? u8"미리보기가 열렸다 — 떠나거나 누르면 닫힌다." : u8"(미리보기 닫힘)", 12.0f, preview_open_ ? luil::label_color_role::primary : luil::label_color_role::dim, 24.0f));
        page.gap();

        // hover 영역: hit를 받지 않는 띠에 포인터가 들면 도구 막대가 드러난다. 띠 아래의 글은 그대로 고를 수 있다.
        auto reveal_layer { std::make_unique<luil::layer_element>(luil::ui_element_id { kind_layout, u8"gallery/reveal-layer" }) };
        auto reveal_row { row(u8"gallery/reveal-row") };
        float reveal_height { button_row_height(metrics_of(app_style_)) };
        if (toolbar_shown_)
        {
            reveal_row->add_fit(button(u8"gallery/reveal-cut", u8"잘라내기", luil::text_button_visual::normal, luil::make_message_action(toast_request_intent { u8"잘라내기" })));
            reveal_row->add_fit(button(u8"gallery/reveal-copy", u8"복사", luil::text_button_visual::normal, luil::make_message_action(toast_request_intent { u8"복사" })));
        }
        else
        {
            auto hint { make_sentence({ kind_text, u8"gallery/reveal-hint" }, u8"이 띠 위로 포인터를 올리면 도구 막대가 드러난다.", 12.0f, luil::label_color_role::dim, 24.0f) };
            reveal_height = std::max(reveal_height, fitted_height(*hint, page_layout::card_content_width(width), scale));
            reveal_row->add_flexible(std::move(hint));
        }
        reveal_layer->add(std::move(reveal_row));
        auto reveal_region { std::make_unique<luil::layer_element>(luil::ui_element_id { kind_layout, u8"gallery/reveal-region" }) };
        reveal_region->set_hover_region(luil::hover_region_target {
            .on_enter = [] { return luil::make_app_action(gallery_toolbar_intent { true }); },
            .on_leave = [] { return luil::make_app_action(gallery_toolbar_intent { false }); },
        });
        reveal_layer->add(std::move(reveal_region));
        page.add(std::move(reveal_layer), reveal_height);
        page.gap(24.0f);

        luil::ui_action hover_action { luil::make_message_action(toast_request_intent { u8"툴팁 안의 링크도 눌러 본다." }) };
        auto hover { button(u8"gallery/hover", u8"여기에 마우스를 올려 본다", luil::text_button_visual::normal, std::move(hover_action)) };
        hover->set_tooltip(u8"마크다운 도움말: 팝업 안으로 마우스를 옮겨 링크를 누를 수 있다.");
        luil::markdown_config markdown {};
        markdown.text = u8"### 마크다운 도움말\n**굵게**, *기울임*, 인라인 코드와 링크를 지원한다.\n\n- 팝업 위에서도 열린 상태 유지\n- 긴 내용은 휠로 스크롤\n\n[테마 설정](app:theme) · [탭 "
                        u8"예제](app:tabs) · [링크 실행](app:sample)";
        markdown.activate_link = follow_link;
        hover->set_tooltip_content(luil::make_markdown_tooltip(std::move(markdown), 340.0f, {}, app_style_));
        auto hover_row { row(u8"gallery/hover-row") };
        hover_row->add_fit(std::move(hover));
        page.add(std::move(hover_row), button_row_height(metrics_of(app_style_)));
        page.end_card();
        return page.finish(controls_scroll_, [](const float delta) { return luil::make_app_action(gallery_scroll_intent { true, delta }); });
    }
}

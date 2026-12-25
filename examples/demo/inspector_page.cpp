#include "demo/inspector_page.h"

#include "luil/ui/dialog_elements.h"
#include "luil/ui/panel_element.h"
#include "luil/ui/scroll_area_element.h"
#include "luil/ui/stack_element.h"
#include "luil/ui/ui_inspect.h"

#include <algorithm>
#include <utility>

namespace demo {
    namespace {
        // 단추 줄의 높이와 줄 사이 간격이다 (논리 픽셀).
        constexpr float controls_height { 32.0f };
        constexpr float row_spacing { 8.0f };

        // 검사기가 앱 kind에 붙이는 이름이다. 라이브러리 kind는 이름표가 알고 있다.
        [[nodiscard]] std::vector<luil::inspector_kind_name> demo_kind_names()
        {
            return { { kind_layout, u8"layout" }, { kind_text, u8"text" } };
        }
    }

    bool inspector_page::handle(const luil::app_message& message)
    {
        if (const auto* const scroll { message.get<inspector_scroll_intent>() }; scroll != nullptr)
        {
            scroll_ = std::clamp(scroll_ + scroll->delta, 0.0f, std::max(0.0f, content_height_ - height_));
            return true;
        }
        const auto* const intent { message.get<inspector_command_intent>() };
        if (intent == nullptr)
            return false;
        // 선택 이동은 방금 지은 이 페이지의 tree 위에서 움직인다.
        if (inspector_state::moves_selection(intent->command))
        {
            const luil::ui_tree tree { page_tree() };
            state_.apply(intent->command, &tree);
        }
        else
            state_.apply(intent->command, nullptr);
        return true;
    }

    luil::inspector_config inspector_page::config() const
    {
        return state_.config(demo_kind_names());
    }

    const inspector_state& inspector_page::state() const noexcept
    {
        return state_;
    }

    luil::ui_tree inspector_page::page_tree() const
    {
        float content_height { 0.0f };
        return luil::make_arranged_tree(assemble(content_height), { 0.0f, 0.0f, width_ * scale_, height_ * scale_ }, scale_, {}, style_);
    }

    std::unique_ptr<luil::ui_element> inspector_page::build(const float width, const float height, const float scale)
    {
        width_ = width;
        height_ = height;
        scale_ = scale > 0.0f ? scale : 1.0f;
        // 요소 수는 이 페이지의 tree를 지어 센 값이다. 상태 글이 달라져도 요소 수는 같으므로 한 번 센 뒤 다시 짓는다.
        state_.note_elements(luil::inspect_nodes(page_tree()).size());
        return assemble(content_height_);
    }

    std::unique_ptr<luil::ui_element> inspector_page::assemble(float& content_height) const
    {
        const luil::inspector_config names { config() };
        auto column { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, u8"inspector-page" }, luil::stack_config { .spacing = row_spacing, .padding = page_padding }) };
        add_page_header(*column, page_inspector, u8"inspector-help", u8"Ctrl+Shift+I로 켠다 / 마우스를 올린 요소에 윤곽과 정보 상자가 얹힌다 / 단추로 조상과 선택을 옮긴다", row_spacing);

        constexpr float status_spacing { 16.0f };
        auto status { std::make_unique<flow_row_element>(luil::ui_element_id { kind_layout, u8"inspector-status" }, status_spacing) };
        status->add(make_sentence({ kind_text, u8"inspector-state" }, state_.state_text(), 14.0f, luil::label_color_role::primary, 24.0f), text_column_width(14.0f, 112.0f));
        status->add(make_sentence({ kind_text, u8"inspector-pick" }, state_.pick_text(), 14.0f, luil::label_color_role::primary, 24.0f), text_column_width(14.0f, 136.0f));
        status->add(make_sentence({ kind_text, u8"inspector-levels" }, state_.levels_text(), 14.0f, luil::label_color_role::primary, 24.0f), text_column_width(14.0f, 128.0f));
        status->add(make_sentence({ kind_text, u8"inspector-count" }, state_.count_text(), 14.0f, luil::label_color_role::primary, 24.0f), text_column_width(14.0f, 96.0f));
        column->add_fit(std::move(status));
        column->add_fit(make_sentence({ kind_text, u8"inspector-selected" }, state_.selected_text(names), 14.0f, luil::label_color_role::primary, 24.0f));

        luil::stack_config row_config {};
        row_config.direction = luil::stack_direction::row;
        row_config.spacing = 8.0f;
        const auto add_button = [](luil::stack_element& row, std::u8string owner, std::u8string text, const inspector_command command, const float button_width) {
            auto button { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_layout, std::move(owner) }, luil::text_button_config { .text = std::move(text) }) };
            button->set_action(luil::ui_trigger::left_click, luil::make_message_action(inspector_command_intent { command }));
            row.add(std::move(button), button_width);
        };
        auto switches { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, u8"inspector-switches" }, row_config) };
        add_button(*switches, u8"inspector-toggle", u8"검사기 켜기·끄기", inspector_command::toggle, 128.0f);
        add_button(*switches, u8"inspector-up", u8"조상 위로", inspector_command::levels_up, 96.0f);
        add_button(*switches, u8"inspector-down", u8"조상 아래로", inspector_command::levels_down, 96.0f);
        add_button(*switches, u8"inspector-outline", state_.outline_text(), inspector_command::toggle_outline, 128.0f);
        add_button(*switches, u8"inspector-palette", state_.palette_text(), inspector_command::toggle_palette, 144.0f);
        column->add(std::move(switches), control_slot(metrics_of(style_), controls_height));

        auto moves { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, u8"inspector-moves" }, row_config) };
        add_button(*moves, u8"inspector-parent", u8"부모", inspector_command::select_parent, 80.0f);
        add_button(*moves, u8"inspector-child", u8"첫 자식", inspector_command::select_child, 80.0f);
        add_button(*moves, u8"inspector-prev", u8"이전", inspector_command::select_previous, 80.0f);
        add_button(*moves, u8"inspector-next", u8"다음", inspector_command::select_next, 80.0f);
        column->add(std::move(moves), control_slot(metrics_of(style_), controls_height));

        // 들여다볼 견본이다. 안쪽 여백(padding)과 간격(spacing)이 있는 stack이라 안쪽 여백 띠와 inset 수치가 보인다.
        luil::panel_config sample_config {};
        sample_config.corner_radius = 6.0f;
        sample_config.border = [](const luil::ui_color_palette& palette) { return palette.control_border; };
        auto sample { std::make_unique<luil::panel_element>(luil::ui_element_id { kind_layout, u8"inspector-sample" }, std::move(sample_config)) };
        luil::stack_config sample_stack_config {};
        sample_stack_config.spacing = 8.0f;
        sample_stack_config.padding = luil::edge_insets::symmetric(12.0f, 8.0f);
        auto sample_stack { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, u8"inspector-sample-stack" }, sample_stack_config) };
        const float sample_line { text_row_height(14.0f, 22.0f) };
        sample_stack->add(make_label({ kind_text, u8"inspector-sample-a" }, u8"견본 첫째 줄", 14.0f, luil::label_color_role::primary), sample_line);
        sample_stack->add(make_label({ kind_text, u8"inspector-sample-b" }, u8"견본 둘째 줄", 14.0f, luil::label_color_role::dim), sample_line);
        auto sample_button { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_layout, u8"inspector-sample-button" }, luil::text_button_config { .text = u8"견본 단추" }) };
        // 아무 일도 하지 않는 단추다. 눌러서 검사 대상의 상태가 달라지지 않게 하면서도 hover와 초점을 받는다.
        sample_button->set_action(luil::ui_trigger::left_click, [](const luil::ui_action_context&) { return std::vector<luil::input_action> {}; });
        sample_stack->add(std::move(sample_button), button_row_height(metrics_of(style_)));
        // 줄 셋과 간격 둘, 안쪽 여백을 더한 높이다. 줄은 모두 고정 길이라 폭을 묻지 않는다.
        const float sample_height { fitted_height(*sample_stack, 0.0f, scale_) };
        sample->set_content(std::move(sample_stack));
        column->add(std::move(sample), sample_height);

        // 데모 셸의 지금 상태다. 글이 비어도 label은 늘 세운다 — 요소 수와 선택 이동이 글에 따라 달라지지 않는다.
        column->add_fit(make_sentence({ kind_text, u8"inspector-shell-title" }, u8"데모 셸의 지금 상태", 12.0f, luil::label_color_role::dim, 20.0f));
        auto menu_status { std::make_unique<flow_row_element>(luil::ui_element_id { kind_layout, u8"inspector-shell-menu" }, status_spacing) };
        menu_status->add(make_sentence({ kind_text, u8"shell-menu-state" }, shell_status_.menu_state, 14.0f, luil::label_color_role::primary, 24.0f), text_column_width(14.0f, 160.0f));
        menu_status->add(make_sentence({ kind_text, u8"shell-menu-last" }, shell_status_.menu_last, 14.0f, luil::label_color_role::primary, 24.0f), text_column_width(14.0f, 240.0f));
        column->add_fit(std::move(menu_status));
        auto motion_status { std::make_unique<flow_row_element>(luil::ui_element_id { kind_layout, u8"inspector-shell-motion" }, status_spacing) };
        motion_status->add(make_sentence({ kind_text, u8"sidebar-motion" }, shell_status_.sidebar_motion, 14.0f, luil::label_color_role::primary, 24.0f), text_column_width(14.0f, 160.0f));
        motion_status->add(make_sentence({ kind_text, u8"page-transition-state" }, shell_status_.page_transition, 14.0f, luil::label_color_role::primary, 24.0f), text_column_width(14.0f, 280.0f));
        column->add_fit(std::move(motion_status));

        // 막대가 서면 본문이 그만큼 좁아진다. 줄이 가장 많아지는 폭에서 세어 내용이 잘리지 않게 한다.
        content_height = fitted_height(*column, std::max(0.0f, width_ - luil::scroll_area_bar_width), scale_);
        luil::scroll_area_config scroll_config {};
        scroll_config.owner = u8"inspector-page";
        scroll_config.content_height = content_height;
        scroll_config.scroll_offset = scroll_;
        scroll_config.scroll = [](const float delta) { return luil::make_app_action(inspector_scroll_intent { delta }); };
        auto area { std::make_unique<luil::scroll_area_element>(std::move(scroll_config)) };
        // 막대는 영역의 이름을 물려받는다. 이름이 없으면 보조 기술에서 무엇을 흘리는지 모른다.
        area->set_access_name(u8"검사기");
        area->set_content(std::move(column));
        return area;
    }
}

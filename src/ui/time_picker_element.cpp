#include "luil/ui/time_picker_element.h"

#include "luil/ui/draw_primitives.h"
#include "luil/ui/number_input.h"
#include "luil/ui/stack_element.h"
#include "luil/ui/text_block.h"
#include "ui/default_text.h"

#include "include/core/SkPaint.h"

#include <utility>

namespace luil {
    namespace {
        // 시와 분 사이의 ':'이다. 두 칸의 이름이 시와 분을 말하므로 그리기만 하고 접근 tree에는 서지 않는다
        // (`label_element`는 글로 읽힌다).
        class time_separator final : public ui_element
        {
        public:
            explicit time_separator(ui_element_id id)
                : ui_element { std::move(id) }
            {
            }

            void arrange(const arrange_context& context) override
            {
                set_bounds(context.slot);
            }

            void draw(draw_context& context, const interaction_snapshot&) const override
            {
                static_cast<void>(draw_text_block(context, u8":", bounds(), {}, solid_paint(context.palette.secondary_foreground)));
            }
        };
    }

    std::optional<time_of_day> read_time_picker(const std::u8string_view hour, const std::u8string_view minute, const bool twelve_hour, const bool pm)
    {
        const auto hours { check_number_input(hour, { .minimum = twelve_hour ? 1.0 : 0.0, .maximum = twelve_hour ? 12.0 : 23.0 }) };
        const auto minutes { check_number_input(minute, { .minimum = 0.0, .maximum = 59.0 }) };
        if (hours.valid() == false || minutes.valid() == false)
            return std::nullopt;
        const int value { static_cast<int>(*hours.value) };
        return time_of_day { twelve_hour ? value % 12 + (pm ? 12 : 0) : value, static_cast<int>(*minutes.value) };
    }

    std::u8string format_time_part(const int value)
    {
        if (value < 0 || value > 59)
            return {};
        return { static_cast<char8_t>(u8'0' + value / 10), static_cast<char8_t>(u8'0' + value % 10) };
    }

    time_picker_element::time_picker_element(time_picker_config config)
        : ui_element { { ui_element_kind::time_picker, config.owner } }
        , twelve_hour_ { config.twelve_hour }
    {
        if (config.hour_name.empty()) config.hour_name = default_text::time_hour();
        if (config.minute_name.empty()) config.minute_name = default_text::time_minute();
        if (config.am_label.empty()) config.am_label = default_text::time_am();
        if (config.pm_label.empty()) config.pm_label = default_text::time_pm();
        // 부품의 id는 owner로 가른다. 빈 id끼리는 한 tree 안에서 모두 겹친다.
        auto row { std::make_unique<stack_element>(ui_element_id { ui_element_kind::time_picker, config.owner + u8"/row" }, stack_config { .direction = stack_direction::row, .spacing = 4.0f }) };
        const auto field = [&](const bool hour) {
            text_input_config input {};
            input.invalid = config.invalid;
            text_input_number number {};
            number.range = { .minimum = hour && config.twelve_hour ? 1.0 : 0.0, .maximum = hour ? (config.twelve_hour ? 12.0 : 23.0) : 59.0 };
            number.spin_buttons = true;
            number.increase_tooltip = hour ? default_text::time_hour_increase() : default_text::time_minute_increase();
            number.decrease_tooltip = hour ? default_text::time_hour_decrease() : default_text::time_minute_decrease();
            const auto change { hour ? config.hour_to : config.minute_to };
            if (change != nullptr)
                number.change_to = [change, range = number.range](std::u8string text) {
                    const auto checked { check_number_input(text, range) };
                    return change(checked.valid() ? format_time_part(static_cast<int>(*checked.value)) : std::move(text));
                };
            input.number = std::move(number);
            // 칸 안의 스핀 단추는 칸의 owner로 id를 짓는다. 두 칸이 owner를 나눠 쓰면 시·분의 단추 id가 겹쳐
            // 보조 기술 tree에서 분의 단추가 접히므로 칸마다 owner를 가른다.
            const ui_element_id id { hour ? ui_element_kind::time_picker_hour : ui_element_kind::time_picker_minute, config.owner + (hour ? u8"/hour" : u8"/minute") };
            auto element { std::make_unique<text_input_element>(id, hour ? std::move(config.hour) : std::move(config.minute), std::move(input)) };
            element->set_access_name(hour ? config.hour_name : config.minute_name);
            return element;
        };
        row->add(field(true), 64.0f);
        row->add(std::make_unique<time_separator>(ui_element_id { ui_element_kind::time_picker, config.owner + u8"/separator" }), 12.0f);
        row->add(field(false), 64.0f);
        if (config.twelve_hour)
        {
            auto period { std::make_unique<text_button_element>(ui_element_id { ui_element_kind::time_picker_period, config.owner }, text_button_config { .text = config.pm ? config.pm_label : config.am_label }) };
            period->set_action(ui_trigger::left_click, std::move(config.toggle_period));
            row->add(std::move(period), 64.0f);
        }
        row_ = row.get();
        add_child(std::move(row));
    }

    void time_picker_element::arrange(const arrange_context& context)
    {
        set_bounds(context.slot);
        // 비활성은 저절로 번지지 않아 조립한 부품에 전한다. 칸 안의 스핀 단추는 칸이 자기 배치에서 잇는다.
        row_->set_parent_enabled(enabled());
        for (const auto& part : row_->children())
            part->set_parent_enabled(enabled());
        row_->arrange(context);
    }

    void time_picker_element::draw(draw_context& context, const interaction_snapshot& interaction) const
    {
        draw_children(context, interaction);
    }

    std::optional<size_f> time_picker_element::preferred_size(const measure_context&, float) const
    {
        return size_f { twelve_hour_ ? 216.0f : 148.0f, 28.0f };
    }
}

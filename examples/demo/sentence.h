#pragma once

// 두 데모(데스크톱과 모바일)가 함께 쓰는 글 줄이다. 줄의 높이와 문장의 줄 수가 시스템 글자 크기를 따른다.
//  - 페이지는 줄의 높이를 담을 때 정한다. 글자 크기 1배에서 맞춘 숫자를 그대로 쓰면 글자를 키운 사용자에게는 글이 줄 밖으로
//    나가 이웃 줄과 겹친다. 이름·값처럼 한 줄에 두는 글은 `text_row_height`로 그 줄의 높이를 낸다.
//  - 문장은 폭이 모자라면 끝을 줄이지 않고 줄을 바꾼다 (`sentence_element`). 글자가 커지면 1배에서 한 줄이던 문장도 넘친다.

#include "luil/ui/draw_primitives.h"
#include "luil/ui/font_scale.h"
#include "luil/ui/label_element.h"
#include "luil/ui/text_area_element.h"
#include "luil/ui/text_block.h"
#include "luil/ui/ui_element.h"

#include "include/core/SkPaint.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace demo {
    // 글자 `font_size`의 글 한 줄이 서는 줄의 높이다 (논리 픽셀). `base`는 글자 크기 1배에서의 높이다.
    //  - 글자가 커지면 글의 몫만 커지고 위아래 여백은 그대로다. 글의 몫은 글자 크기가 아니라 글꼴의 줄 높이다. 글자 크기만큼만
    //    키우면 여백이 좁은 줄에서 글자의 위아래 끝이 줄 밖으로 나간다.
    [[nodiscard]] inline float text_row_height(const float font_size, const float base) noexcept
    {
        constexpr float face_line_ratio { 1.35f };
        const float text_share { std::min(base, font_size * face_line_ratio) };
        return base + text_share * (luil::scaled_font_size(font_size) / font_size - 1.0f);
    }

    struct sentence_config
    {
        std::u8string text {};
        float font_size { 12.0f };
        luil::label_color_role color { luil::label_color_role::dim };
        // 한 줄일 때의 줄 높이다 (글자 크기 1배, 논리 픽셀).
        float row_height { 18.0f };
        // 0보다 크면 그 수준의 제목이다 (`label_config::heading_level`과 같다).
        int heading_level { 0 };
        luil::font_slant slant { luil::font_slant::upright };
    };

    // 폭에서 줄을 바꾸는 글이다. 맞춤 항목(`stack_element::add_fit`)으로 담으면 줄 수만큼 자리를 받는다.
    //  - 한 줄에 드는 동안은 같은 높이의 줄에 놓은 한 줄 label과 그림이 같다. 여러 줄 label은 글을 위에 붙여 한 줄일 때의 자리가
    //    달라지므로 쓰지 않는다.
    class sentence_element final : public luil::ui_element
    {
    public:
        sentence_element(luil::ui_element_id id, sentence_config config)
            : luil::ui_element { std::move(id) }
            , config_ { std::move(config) }
        {
        }

        [[nodiscard]] std::optional<luil::size_f> preferred_size(const luil::measure_context& context, const float available_width) const override
        {
            const float row { text_row_height(config_.font_size, config_.row_height) };
            const luil::text_block_layout measured { measure(context, available_width) };
            if (measured.lines.size() < 2)
                return luil::size_f { std::ceil(measured.width), row };
            // 줄이 늘어도 한 줄일 때 글 위아래에 두던 여백은 그대로 둔다.
            const float line { luil::text_block_line_height(style()) };
            return luil::size_f { std::isfinite(available_width) ? available_width : std::ceil(measured.width), measured.height + std::max(0.0f, row - line) };
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
            layout_ = measure(context.measure(), context.slot.width / (context.scale > 0.0f ? context.scale : 1.0f));
        }

        void draw(luil::draw_context& context, const luil::interaction_snapshot& interaction) const override
        {
            static_cast<void>(interaction);
            if (config_.text.empty())
                return;
            const luil::ui_color color {
                config_.color == luil::label_color_role::error ? context.palette.error_accent
                    : config_.color == luil::label_color_role::dim ? context.palette.secondary_foreground
                    : context.palette.primary_foreground
            };
            const SkPaint paint { luil::solid_paint(color) };
            static_cast<void>(luil::draw_text_block(context, config_.text, bounds(), style(), paint, layout_));
        }

        [[nodiscard]] luil::access_info accessibility() const override
        {
            if (config_.heading_level > 0)
                return { .role = luil::access_role::heading, .name = config_.text, .heading_level = config_.heading_level };
            return { .role = luil::access_role::static_text, .name = config_.text };
        }

    private:
        [[nodiscard]] luil::text_block_style style() const
        {
            return luil::text_block_style {
                .font = { .size = config_.font_size, .slant = config_.slant },
                .vertical = luil::text_vertical_align::center,
                .wrap = true,
                // 줄 나눔 규칙을 스타일에 맡기면 높이를 셀 때와 배치할 때의 규칙이 갈려 줄 수가 달라질 수 있다.
                .line_break = luil::text::line_break_policy::hangul_words,
            };
        }

        [[nodiscard]] luil::text_block_layout measure(const luil::measure_context& context, const float available_width) const
        {
            // 폭을 모르는 자리(0 이하)에서는 한 줄로 잰다. 글자마다 줄을 바꾼 높이는 쓸 데가 없다.
            const float width { available_width > 0.0f ? available_width : std::numeric_limits<float>::infinity() };
            return luil::measure_text_block(context, config_.text, style(), width);
        }

        sentence_config config_ {};
        luil::text_block_layout layout_ {};
    };

    // 폭에서 줄을 바꾸는 글이다. 제목도 이 함수로 세운다.
    //  - `heading_level`이 0보다 크면 화면 읽기가 건너뛰어 서는 제목이다 (`sentence_config::heading_level`). 데스크톱 데모의 페이지
    //    제목은 `page_title_level`, 카드와 구역의 제목은 `section_title_level`이다 (`demo/common.h`).
    [[nodiscard]] inline std::unique_ptr<sentence_element> make_sentence(luil::ui_element_id id, std::u8string text, const float font_size, const luil::label_color_role color, const float row_height,
        const int heading_level = 0)
    {
        return std::make_unique<sentence_element>(std::move(id)
            , sentence_config { .text = std::move(text), .font_size = font_size, .color = color, .row_height = row_height, .heading_level = heading_level }
        );
    }

    // 글자 `font_size`에 맞춘 폭 `base`(글자 크기 1배)를 지금 글자 크기로 늘린 폭이다 (논리 픽셀).
    //  - `padding`은 `base` 가운데 글이 쓰지 않는 몫이라 늘지 않는다.
    [[nodiscard]] inline float text_column_width(const float font_size, const float base, const float padding = 0.0f) noexcept
    {
        return padding + (base - padding) * luil::scaled_font_size(font_size) / font_size;
    }

    // 여러 줄 칸의 높이다 (논리 픽셀). `base`는 글자 크기 1배에서의 높이이고, 글자가 커져도 보이는 줄 수가 같다.
    [[nodiscard]] inline float text_area_height(const float base) noexcept
    {
        const float lines { (base - 2.0f * luil::text_area_padding_y) / luil::text_area_line_height };
        return 2.0f * luil::text_area_padding_y + lines * luil::text_area_element::line_height_for();
    }

    // 스크롤하지 않는 여러 줄 칸의 높이다. `base`에 보이는 줄보다 글이 길면 넘친 줄만큼 높아 글이 모두 보인다.
    //  - 줄 수는 칸을 그 폭에 배치해 센다. 칸은 배치한 채로 tree에 넣어도 된다 (부모가 다시 배치한다).
    [[nodiscard]] inline float whole_text_height(luil::text_area_element& area, const float base, const float width, const float scale)
    {
        const float height { text_area_height(base) };
        area.arrange({ .slot = { 0.0f, 0.0f, width * scale, height * scale }, .scale = scale });
        const float shown { std::round((base - 2.0f * luil::text_area_padding_y) / luil::text_area_line_height) };
        return height + std::max(0.0f, static_cast<float>(area.lines().size()) - shown) * luil::text_area_element::line_height_for();
    }

    // 짧은 글이나 단추 여럿을 한 줄에 늘어놓고, 폭이 모자라면 다음 줄로 넘기는 배치다. 높이는 줄 수를 따른다.
    //  - 크기는 칸마다 `preferred_size`로 묻는다. `wrap_element`는 크기가 모두 같은 항목만 받아 폭과 줄 수가 저마다 다른 글을 담지 못한다.
    //  - 한 줄에 드는 동안은 같은 간격의 가로 stack과 자리가 같다.
    class flow_row_element final : public luil::ui_element
    {
    public:
        // `spacing`은 한 줄 안의 칸 사이 간격이고 `line_height`는 줄 하나가 적어도 갖는 높이다 (논리 픽셀).
        flow_row_element(luil::ui_element_id id, const float spacing, const float line_height = 0.0f)
            : luil::ui_element { std::move(id) }
            , spacing_ { spacing }
            , line_height_ { line_height }
        {
        }

        // `width`가 0이면 칸이 바라는 폭이다. 칸보다 긴 문장은 칸 안에서 줄을 바꾼다.
        void add(std::unique_ptr<luil::ui_element> element, const float width = 0.0f)
        {
            widths_.push_back(width);
            add_child(std::move(element));
        }

        [[nodiscard]] std::optional<luil::size_f> preferred_size(const luil::measure_context& context, const float available_width) const override
        {
            luil::size_f size {};
            for (const luil::rect_f& cell : place(context, available_width))
            {
                size.width = std::max(size.width, cell.x + cell.width);
                size.height = std::max(size.height, cell.y + cell.height);
            }
            return size;
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
            const float scale { context.scale > 0.0f ? context.scale : 1.0f };
            const std::vector<luil::rect_f> cells { place(context.measure(), context.slot.width / scale) };
            for (std::size_t index { 0 }; index < cells.size(); ++index)
            {
                const luil::rect_f& cell { cells[index] };
                children()[index]->arrange(context.for_child({ context.slot.x + cell.x * scale, context.slot.y + cell.y * scale, cell.width * scale, cell.height * scale }));
            }
        }

        void draw(luil::draw_context& context, const luil::interaction_snapshot& interaction) const override
        {
            draw_children(context, interaction);
        }

    private:
        // 칸마다의 자리다 (이 element의 왼쪽 위에서 잰 논리 픽셀). 한 줄의 칸은 높이가 같다.
        [[nodiscard]] std::vector<luil::rect_f> place(const luil::measure_context& context, const float available_width) const
        {
            const float unlimited { std::numeric_limits<float>::infinity() };
            const float limit { available_width > 0.0f ? available_width : unlimited };
            std::vector<luil::rect_f> cells {};
            std::size_t first { 0 };
            float x { 0.0f };
            float y { 0.0f };
            float line { line_height_ };
            const auto close_line = [&] {
                for (std::size_t index { first }; index < cells.size(); ++index)
                    cells[index].height = line;
                first = cells.size();
            };
            for (std::size_t index { 0 }; index < widths_.size(); ++index)
            {
                const luil::ui_element& child { *children()[index] };
                const float wanted { widths_[index] > 0.0f ? widths_[index] : child.preferred_size(context, unlimited).value_or(luil::size_f {}).width };
                const float width { std::min(wanted, limit) };
                if (x > 0.0f && x + width > limit)
                {
                    close_line();
                    x = 0.0f;
                    y += line;
                    line = line_height_;
                }
                line = std::max(line, child.preferred_size(context, width).value_or(luil::size_f {}).height);
                cells.push_back({ x, y, width, 0.0f });
                x += width + spacing_;
            }
            close_line();
            return cells;
        }

        float spacing_ { 0.0f };
        float line_height_ { 0.0f };
        // 칸마다의 폭이다. 0이면 칸이 바라는 폭이다.
        std::vector<float> widths_ {};
    };

    // 그 폭(논리 픽셀)에서 element가 바라는 높이다. 답하지 않는 element는 0이다.
    [[nodiscard]] inline float fitted_height(const luil::ui_element& element, const float width, const float scale)
    {
        return element.preferred_size(luil::measure_context { .scale = scale > 0.0f ? scale : 1.0f }, width).value_or(luil::size_f {}).height;
    }
}

#include "luil/ui/table_element.h"

#include "luil/generated/codicons.h"
#include "luil/theme/ui_style.h"
#include "luil/ui/draw_primitives.h"
#include "luil/ui/font_scale.h"
#include "luil/ui/text_block.h"
#include "ui/control_fit.h"
#include "ui/hover_ink.h"
#include "ui/palette_fallback.h"
#include "ui/reorder_drop.h"
#include "ui/tree_expander.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRect.h"
#include "include/core/SkTypeface.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <optional>
#include <utility>

namespace luil {
    namespace {
        // 막대 판정의 입력이다. 표 config의 값이거나, 배치에서는 지은 표가 쥔 값이다 (행 모델은 본문으로 옮겨 갔다).
        struct table_scrollbar_inputs
        {
            scrollbar_visibility vertical { scrollbar_visibility::never };
            bool horizontal_present { false };
            scrollbar_visibility horizontal { scrollbar_visibility::never };
        };

        [[nodiscard]] bool weighted_column(const table_column& column) noexcept
        {
            return column.weight > 0.0f && std::isfinite(column.weight);
        }

        [[nodiscard]] float minimum_column_width(const table_column& column) noexcept
        {
            return std::max(0.0f, weighted_column(column) ? column.min_width : column.width);
        }

        [[nodiscard]] float minimum_table_width(const std::span<const table_column> columns) noexcept
        {
            float total { 0.0f };
            for (const table_column& column : columns)
                total += minimum_column_width(column);
            return total;
        }

        [[nodiscard]] table_scrollbars decide_table_scrollbars(
            const table_scrollbar_inputs& inputs, const std::span<const table_column> columns, const float body_content_height, const float width, const float height, float scale, const ui_metrics& metrics)
        {
            scale = scale > 0.0f ? scale : 1.0f;
            const float header_height { std::min(scaled_control_height(metrics.controls.header_height) * scale, height) };
            const float rows_height { height - header_height };
            const float vertical_width { std::min(scroll_area_bar_width * scale, width) };
            const float horizontal_full { std::min(scroll_area_bar_width * scale, rows_height) };
            // 비율 열이 최소 폭까지 줄어도 넘칠 때만 막대가 필요하다. 픽셀에 맞춘 경계의 반올림은 판정에 넣지 않는다.
            const float minimum_width { minimum_table_width(columns) };
            const auto vertical_over = [&](const float rows) {
                return inputs.vertical == scrollbar_visibility::always || (inputs.vertical == scrollbar_visibility::automatic && body_content_height > rows / scale);
            };
            const auto horizontal_over = [&](const float view_width) {
                return inputs.horizontal_present && (inputs.horizontal == scrollbar_visibility::always || minimum_width > view_width / scale);
            };
            // 막대가 서면 상대의 자리는 줄기만 하므로 넘치던 쪽이 다시 들어가는 일은 없다. 두 번이면 정해진다.
            //  - 세로 막대가 뒤늦게 서면 비율 열은 줄어든 창으로 다시 재지만, 최소 폭으로 넘친 배치는 창이 줄어도 넘치므로
            //    가로의 판정은 그대로다.
            bool vertical { vertical_over(rows_height) };
            const bool horizontal { horizontal_over(width - (vertical ? vertical_width : 0.0f)) };
            if (horizontal && vertical == false)
                vertical = vertical_over(rows_height - horizontal_full);
            return { vertical, horizontal };
        }

        // 표의 부품 자리표다. 표 owner와 부품 키 사이에 단위 구분자(U+001F)를 둔다 — 앱의 키에 들 수 없는
        // 글자라, 같은 화면의 다른 표나 같은 키의 다른 열과 겹치지 않는다.
        [[nodiscard]] std::u8string part_owner(const std::u8string& table, const std::u8string& part)
        {
            return table + u8"\u001f" + part;
        }

        // 열의 물리 픽셀 가로 자리다. 가로 스크롤만큼 왼쪽으로 민다.
        [[nodiscard]] rect_f column_rect(const rect_f& row, const table_column_span& span, const float scroll_x, const float scale) noexcept
        {
            return { row.x + (span.begin - scroll_x) * scale, row.y, span.width * scale, row.height };
        }

        // 구성 때 정한 고정 열 수를 열 수로 다듬은 값이다.
        [[nodiscard]] std::size_t clamped_frozen(const table_config& config) noexcept
        {
            return std::min(config.frozen_columns, config.columns.size());
        }

        // 레인이 서는 고정 열 수다. 고정이 없거나 모든 열이 고정이면 흐르는 열이 없어 0이다.
        //  - 창 폭은 레인의 있고 없음을 정하지 않는다. tree 모양이 frame마다 달라지지 않는다.
        [[nodiscard]] std::size_t lane_split(const table_config& config) noexcept
        {
            const std::size_t frozen { clamped_frozen(config) };
            return frozen < config.columns.size() ? frozen : 0u;
        }

        // 열이 가로 스크롤을 따라 가는 양이다. 서 있는 고정 열은 제자리다.
        [[nodiscard]] float column_scroll(const table_element& table, const std::size_t column) noexcept
        {
            return column < table.frozen_columns() ? 0.0f : table.scroll_x();
        }

        // `element`와 그 자손 가운데 눌러도 초점이 본문에 남는 것의 누름에 `message`를 덧붙인다. 초점을 스스로 받는 것
        // (앱이 지은 칸의 단추)은 그대로다.
        //  - 한 번 누르는 데 쓰지 않지만 누를 수 있는 행(더블 클릭·우클릭·끌기만 받는다)에도 단다. 초점이 본문에 서는
        //    것은 같다.
        void append_body_press(ui_element& element, const ui_element_id& body, const std::function<input_action()>& message)
        {
            if (element.pointer_focus_target() == body)
            {
                if (const ui_action* const press { element.action(ui_trigger::left_click) }; press != nullptr)
                    element.set_action(ui_trigger::left_click, [press = *press, message](const ui_action_context& context) -> std::vector<input_action> {
                        std::vector<input_action> actions { press(context) };
                        actions.push_back(message());
                        return actions;
                    });
                else if (element.id().kind == ui_element_kind::virtual_list_row && element.interactive())
                    element.set_action(ui_trigger::left_click, [message](const ui_action_context&) -> std::vector<input_action> { return { message() }; });
            }
            for (const std::unique_ptr<ui_element>& child : element.children())
                append_body_press(*child, body, message);
        }

        // 머리글 칸을 끌어 놓을 수 있는 구역 규칙이다. 고정 열과 흐르는 열은 서로 자리를 받지 않는다 (결정 3).
        //  - 고정 열 키 목록을 값으로 든다. 기존 놓기 판정과 같이 표를 가리키는 포인터는 담지 않는다.
        struct drop_zone
        {
            // 레인이 없으면 비어 있고 모든 놓기가 같은 구역이다.
            std::shared_ptr<const std::vector<std::u8string>> frozen_keys {};
            // 이 칸이 고정 열인가.
            bool frozen { false };

            [[nodiscard]] bool same_zone(const std::u8string& dragged) const
            {
                if (frozen_keys == nullptr)
                    return true;
                const bool dragged_frozen { std::find(frozen_keys->begin(), frozen_keys->end(), dragged) != frozen_keys->end() };
                return dragged_frozen == frozen;
            }
        };

        // 흐르는 열의 부품을 담아 고정 구역 밖으로 자르는 레인이다. 구조일 뿐이다 (접근 역할 `none`).
        //  - 자기 자리만 정한다. 부품의 배치는 행과 머리글이 한다 — 흐르는 칸의 x는 레인 원점이 아니라 지금 식
        //    그대로(`column_rect`)라 머리글 칸과 행 칸의 bounds가 같다는 약속이 유지된다.
        //  - 그리기·hit·놓을 자리·`visible_bounds`·접근 좌표 질의·휠과 팬 임자가 모두 `clip_children`과 `bounds()`를
        //    따르므로 한 번 세우면 가려진 칸이 함께 잘린다.
        class table_lane_element final : public ui_element
        {
        public:
            explicit table_lane_element(ui_element_id id)
                : ui_element { std::move(id) }
            {
                set_clip_children(true);
            }

            void add(std::unique_ptr<ui_element> part)
            {
                add_child(std::move(part));
            }

            void arrange(const arrange_context& context) override
            {
                set_bounds(context.slot);
            }

            void draw(draw_context& context, const interaction_snapshot& interaction) const override
            {
                draw_children(context, interaction);
            }
        };

        // 칸 글 한 줄을 그린다. 끝 정렬은 글이 들어갈 때만 오른쪽에 붙고, 넘치면 시작에서 잘라 그린다 —
        // 넘친 숫자를 오른쪽에 붙이면 앞자리가 잘려 다른 숫자로 읽힌다.
        //  - 가운데 말줄임은 label과 같은 도우미(`elide_text_middle`)로 줄인 뒤 그린다. 줄인 글은 언제나 들어가므로
        //    끝 정렬이면 오른쪽에 붙는다.
        //  - 뒤 말줄임은 지금까지의 `draw_text_within` 길 그대로다. 글리프 자리와 raster가 바뀌지 않는다.
        //  - 가운데 정렬은 글이 들어갈 때만 가운데에 서고, 넘치면 끝 정렬과 같이 시작에서 잘라 그린다.
        //  - `logical_padding`은 그 열의 여백이다 (`table_column_padding`).
        void draw_cell_text(SkCanvas& canvas, const std::u8string_view text, const rect_f& cell, const column_align align, const text_elide elide, const float scale,
            const SkFont& font, const SkPaint& paint, const float logical_padding)
        {
            if (text.empty())
                return;
            const float padding { logical_padding * scale };
            const float available { cell.width - padding * 2.0f };
            if (available <= 0.0f)
                return;
            const float baseline { cell.y + centered_text_baseline(font, cell.height) };
            if (elide == text_elide::middle || elide == text_elide::start)
            {
                const std::u8string drawn { elide == text_elide::middle ? elide_text_middle(text, available, font) : elide_text_start(text, available, font) };
                if (drawn.empty())
                    return;
                draw_text(canvas, drawn, table_cell_text_left(align, cell.x, cell.width, padding, measure_text(drawn, font)), baseline, font, paint);
                return;
            }
            const float width { align == column_align::start ? 0.0f : measure_text(text, font) };
            static_cast<void>(draw_text_within(canvas, text, table_cell_text_left(align, cell.x, cell.width, padding, width), baseline, available, font, paint));
        }

        // 편집 중인 칸의 자리다. 앱의 편집기를 담고 초점을 그 안에 가둔다.
        //
        // 초점을 옮기는 길은 가둠의 진입·복귀다 (focus-entry-design.md). 편집기가 서면 controller가 본문에 있던
        // 초점을 거두고 편집기에 세우며, 편집이 끝나 이 자리가 사라지면 본문으로 돌려보낸다 — 앱은 초점을 다루지
        // 않는다. 같은 길을 dialog가 쓴다.
        //  - Enter·Esc는 이 자리의 키다. 편집기(텍스트 칸)가 쓰지 않는 Enter가 여기로 올라와 확정이 되고, Esc는 취소다.
        //    가둠의 Esc(`dismiss_action`)보다 키 처리기가 앞이라 Esc가 두 번 나지 않는다.
        class table_editor_host_element final : public ui_element
        {
        public:
            table_editor_host_element(ui_element_id id, std::unique_ptr<ui_element> editor, table_cell_ref cell, const table_cell_message_factory& commit,
                const table_cell_message_factory& cancel, ui_element_id body)
                : ui_element { std::move(id) }
            {
                set_focus_trap(true);
                set_focus_entry(editor->id());
                set_focus_return(std::move(body));
                add_child(std::move(editor));
                if (cancel != nullptr)
                    set_dismiss_action([cell, cancel](const ui_action_context&) -> std::vector<input_action> { return { cancel(cell) }; });
                set_key_handler([cell, commit, cancel](const key_pressed_event& event) -> std::optional<std::vector<input_action>> {
                    if (event.shortcut_modifier_down() || event.shift)
                        return std::nullopt;
                    if (event.key == key_code::enter && commit != nullptr)
                        return std::vector<input_action> { commit(cell) };
                    if (event.key == key_code::escape && cancel != nullptr)
                        return std::vector<input_action> { cancel(cell) };
                    return std::nullopt;
                });
            }

            void arrange(const arrange_context& context) override
            {
                set_bounds(context.slot);
                for (const std::unique_ptr<ui_element>& child : children())
                    child->arrange(context.for_child(context.slot));
            }

            void draw(draw_context& context, const interaction_snapshot& interaction) const override
            {
                draw_children(context, interaction);
            }
        };

        // 체크 칸에서 상자 양옆에 두는 여백의 합이다 (논리 픽셀). 체크박스는 자기 bounds 안 4 들여서 그린다.
        constexpr float check_slot_padding { 8.0f };

        // 행 하나의 칸들이다. 가상 목록의 행이 이것을 내용으로 담는다.
        //
        // 칸을 앱이 지었으면(`build_cell`) 그 element를 열 자리에 앉히고, 아니면 글 한 줄을 직접 그린다 —
        // 칸마다 label element를 두면 칸마다 자리표가 필요하고, 그 수가 행 수 × 열 수다.
        //  - 트리 열은 칸 앞에 깊이만큼 들여쓰고 삼각형을, 체크 열은 체크박스를 둔다. 글과 앱의 칸은 그 뒤에 선다.
        class table_row_element final : public ui_element
        {
        public:
            table_row_element(const table_element& table, const virtual_list_item& item, const std::size_t index, const bool selected, const row_fill_shape hover_shape)
                : ui_element { ui_element_id { ui_element_kind::table_row, part_owner(table.config().owner, item.key) } }
                , table_ { &table }
                , key_ { item.key }
                , depth_ { item.depth }
                , body_ { ui_element_kind::virtual_list, table.config().owner }
                , row_id_ { virtual_list_row_id(table.config().owner, item.key) }
                , hover_shape_ { hover_shape }
            {
                set_clip_children(true);
                const table_config& config { table.config() };
                texts_.resize(config.columns.size());
                leads_.resize(config.columns.size(), 0.0f);
                lead_parts_.resize(config.columns.size());
                // 고른 행과 고를 수 없는 행에는 hover 채움이 서지 않는다.
                if (selected == false && virtual_list_item_selectable(item))
                    fill_row_ = row_id_;
                // 고정 열이 있으면 흐르는 열의 부품은 레인에 담긴다. 자식 순서는 고정 부품, 레인이라 Tab 순서가 열 순서와 맞는다.
                const std::size_t split { lane_split(config) };
                std::unique_ptr<table_lane_element> lane {};
                if (split > 0u)
                    lane = std::make_unique<table_lane_element>(ui_element_id { ui_element_kind::table_row_lane, part_owner(config.owner, item.key) });
                const auto add_part = [this, &lane, split](std::unique_ptr<ui_element> part, const std::size_t column, const part_kind kind) {
                    places_.push_back({ part.get(), column, kind });
                    if (lane != nullptr && column >= split)
                        lane->add(std::move(part));
                    else
                        add_child(std::move(part));
                };
                for (std::size_t column = 0; column < config.columns.size(); ++column)
                {
                    const table_column& info { config.columns[column] };
                    // 트리 열의 들여쓰기와 삼각형이다. 잎도 삼각형 자리를 비워 글이 줄을 맞춘다.
                    if (config.tree_column.empty() == false && info.key == config.tree_column)
                    {
                        lead_parts_[column].tree = true;
                        if (item.expansion != list_expansion::none && table.expand_message() != nullptr)
                        {
                            const ui_element_id expander_id { ui_element_kind::table_expander, part_owner(config.owner, item.key) };
                            auto expander { std::make_unique<tree_expander_element>(expander_id, item.key, item.expansion == list_expansion::expanded, table.expand_message(), body_) };
                            expander->set_fill_row(fill_row_);
                            add_part(std::move(expander), column, part_kind::expander);
                        }
                    }
                    // 체크 칸이다. 눌러도 초점은 본문에 남는다 — 체크박스가 초점을 가져가면 그 뒤의 ↓가 표의 것이 아니다.
                    //  - 항목이 아닌 줄(`virtual_list_item::role`)에는 서지 않는다.
                    if (config.check_column.empty() == false && info.key == config.check_column && config.check_state_of != nullptr && virtual_list_item_is_entry(item))
                    {
                        const check_state state { config.check_state_of(item, index) };
                        lead_parts_[column].check = true;
                        // 상자가 없는 행은 칸 자리만 비운다. 글과 지은 칸이 다른 행과 줄을 맞춘다.
                        if (state != check_state::none)
                        {
                            check_config check {};
                            check.owner = part_owner(config.owner, item.key);
                            check.checked = state == check_state::checked;
                            check.mixed = state == check_state::mixed;
                            // 라벨이 칸 밖(행)에 있으므로 보조 기술의 이름은 행 이름이다.
                            check.tooltip = item.label;
                            if (config.toggle_check != nullptr && item.enabled)
                                check.toggle = [key = item.key, toggle = config.toggle_check](const ui_action_context&) -> std::vector<input_action> { return { toggle(key) }; };
                            auto box { std::make_unique<check_element>(std::move(check)) };
                            box->set_enabled(item.enabled);
                            box->set_tab_stop(false);
                            box->set_pointer_focus_target(body_);
                            add_part(std::move(box), column, part_kind::check);
                        }
                    }
                    // 편집 중인 칸이면 그 자리에 편집기가 선다. 글과 앱의 칸은 그리지 않는다.
                    if (config.editing.has_value() && config.editing->row == item.key && config.editing->column == info.key && config.build_editor != nullptr)
                        if (std::unique_ptr<ui_element> editor { config.build_editor(item, index, info) }; editor != nullptr)
                        {
                            add_part(std::make_unique<table_editor_host_element>(ui_element_id { ui_element_kind::table_editor, part_owner(config.owner, item.key) }, std::move(editor),
                                         *config.editing, config.commit_edit, config.cancel_edit, body_),
                                column, part_kind::cell);
                            continue;
                        }
                    std::unique_ptr<ui_element> cell { config.build_cell != nullptr ? config.build_cell(item, index, info, selected) : nullptr };
                    if (cell != nullptr)
                    {
                        add_part(std::move(cell), column, part_kind::cell);
                        if (config.inset_built_cells)
                            places_.back().inset = table_column_padding(info);
                        continue;
                    }
                    if (config.cell_text != nullptr)
                        texts_[column] = config.cell_text(item, index, config.columns[column]);
                    else if (column == 0u)
                        // 글을 주지 않은 표는 첫 열에 행 이름을 보인다 (가상 목록의 기본 행과 같다).
                        texts_[column] = item.label;
                }
                if (lane != nullptr)
                {
                    lane_ = lane.get();
                    add_child(std::move(lane));
                }
            }

            void arrange(const arrange_context& context) override
            {
                set_bounds(context.slot);
                const float scale { context.scale > 0.0f ? context.scale : 1.0f };
                const std::vector<table_column_span>& spans { table_->spans() };
                const measure_context measure { context.measure() };
                const ui_metrics& metrics { measure.style_metrics() };
                measure_leads(metrics.controls);
                // 삼각형과 체크 칸은 표의 부품이라 표가 꺼지면 함께 꺼진다. 앱이 지은 칸과 편집기에는 번지지 않는다.
                for (const part_place& place : places_)
                    if (place.kind == part_kind::expander || place.kind == part_kind::check)
                        place.part->set_parent_enabled(table_->enabled());
                // 레인은 경계에서 행의 오른쪽 끝까지다. 고정이 풀렸으면 경계가 행의 왼쪽 끝이라 레인이 행 전체다.
                if (lane_ != nullptr)
                {
                    const float edge { context.slot.x + table_->frozen_width() * scale };
                    lane_->arrange(context.for_child({ edge, context.slot.y, std::max(0.0f, context.slot.x + context.slot.width - edge), context.slot.height }));
                }
                for (const part_place& place : places_)
                {
                    if (place.column >= spans.size())
                    {
                        place.part->arrange(context.for_child({}));
                        continue;
                    }
                    const rect_f cell { column_rect(context.slot, spans[place.column], column_scroll(*table_, place.column), scale) };
                    switch (place.kind)
                    {
                    case part_kind::expander:
                        place.part->arrange(context.for_child(
                            { cell.x + (table_cell_padding + static_cast<float>(depth_) * list_indent_step) * scale, cell.y, metrics.controls.expander_width * scale, cell.height }));
                        break;
                    case part_kind::check: {
                        // 체크박스는 자기 줄 높이를 정한다. 행 높이와 다르면 가운데에 앉힌다.
                        const float height { fitted_extent(check_element::height_for({}, metrics), check_row_height, cell.height / scale) * scale };
                        const float left { cell.x + (table_cell_padding - 4.0f + lead_parts_[place.column].check_left) * scale };
                        place.part->arrange(context.for_child({ left, cell.y + (cell.height - height) / 2.0f, (metrics.controls.check_size + check_slot_padding) * scale, height }));
                        break;
                    }
                    case part_kind::cell: {
                        const float lead { (leads_[place.column] + place.inset) * scale };
                        place.part->arrange(context.for_child({ cell.x + lead, cell.y, std::max(0.0f, cell.width - lead - place.inset * scale), cell.height }));
                        break;
                    }
                    }
                }
            }

            void draw(draw_context& context, const interaction_snapshot& interaction) const override
            {
                const float scale { context.scale > 0.0f ? context.scale : 1.0f };
                const rect_f box { bounds() };
                const std::vector<table_column_span>& spans { table_->spans() };
                const std::vector<table_column>& columns { table_->config().columns };
                const SkFont font { make_text_font(context, { .size = context.metrics.body_font_size, .weight = context.metrics.font_weights.body_text }) };
                const bool filled { row_filled(context, interaction) };
                const ui_color ink { ink_over_hover_fill(context, filled, context.palette.primary_foreground) };
                const SkPaint foreground { solid_paint(enabled() ? ink : context.palette.disabled_foreground) };
                // 글은 구역마다 따로 자른다. 레인이 없으면 행 전체 한 번이다.
                const auto draw_columns = [&](const std::size_t first, const std::size_t last, const rect_f& zone) {
                    context.canvas.save();
                    context.canvas.clipRect(SkRect::MakeXYWH(zone.x, zone.y, zone.width, zone.height));
                    for (std::size_t column = first; column < last && column < texts_.size() && column < spans.size(); ++column)
                    {
                        rect_f cell { column_rect(box, spans[column], column_scroll(*table_, column), scale) };
                        const float lead { leads_[column] * scale };
                        cell.x += lead;
                        cell.width = std::max(0.0f, cell.width - lead);
                        draw_cell_text(context.canvas, texts_[column], cell, columns[column].align, columns[column].elide, scale, font, foreground, table_column_padding(columns[column]));
                    }
                    context.canvas.restore();
                };
                const std::size_t split { lane_ != nullptr ? lane_split(table_->config()) : 0u };
                if (split > 0u)
                    draw_columns(0u, split, zone_of(0u, box, scale));
                draw_columns(split, texts_.size(), zone_of(split, box, scale));
                if (filled && context.theme == color_theme::high_contrast)
                    draw_parts_on_fill(context, interaction);
                else
                    draw_children(context, interaction);
                draw_cell_cursor(context, interaction, scale);
            }

            // 표가 행 위에 그은 세로 선(`line`) 가운데 이 행의 채움에 덮인 구간을 `ink`로 덧긋는다.
            //  - 채움의 모양 그대로 덧긋는다. 고른 자리 모양의 채움은 행의 위아래를 비우고, 그 틈의 바탕은 창 바탕이라
            //    짝 색이 묻힌다.
            void draw_line_on_fill(draw_context& context, const interaction_snapshot& interaction, const rect_f& line, const ui_color ink) const
            {
                if (row_filled(context, interaction) == false)
                    return;
                context.canvas.save();
                context.canvas.clipRect(SkRect::MakeXYWH(line.x, line.y, line.width, line.height));
                // 놓을 자리의 채움은 언제나 행 전체다.
                draw_row_fill(context, bounds(), solid_paint(ink), dropping_here(interaction) ? row_fill_shape::full : hover_shape_);
                context.canvas.restore();
            }

            [[nodiscard]] access_info accessibility() const override
            {
                // 구조다. 행 자신(DataItem)은 가상 목록의 행이 낸다.
                return {};
            }

        private:
            enum class part_kind
            {
                cell,
                expander,
                check,
            };

            // 부품 하나가 선 열과 그 쓰임이다. 흐르는 열의 부품은 레인의 자식이라 자식 순서가 아니라 부품을 직접 든다.
            struct part_place
            {
                ui_element* part { nullptr };
                std::size_t column { 0 };
                part_kind kind { part_kind::cell };
                // 칸 글과 같은 여백 안쪽에 앉힐 지은 칸이다 (`table_config::inset_built_cells`). 논리 픽셀.
                float inset { 0.0f };
            };

            // 끌던 것을 이 행에 놓을 수 있어 놓을 자리의 채움이 섰는가다.
            [[nodiscard]] bool dropping_here(const interaction_snapshot& interaction) const noexcept
            {
                const std::optional<drag_visual>& drag { interaction.drag };
                return drag.has_value() && drag->payload.suppress_drop_highlight == false && drag->hovered_drop_target == row_id_;
            }

            // 이 행의 글, 커서 테, 부품, 그 위를 지나는 고정 열의 경계선이 채움의 짝 색이어야 하는가다. 채움은 가상 목록의
            // 행이 깔며 판정 차례도 그것과 같다.
            //  - 놓을 자리의 채움은 고른 행에도 서고 고대비에서만 highlight다.
            //  - 끌려 나간 행의 hover·눌림 채움은 흐려 쉼의 색이 읽힌다. 끄는 동안에도 hover는 포인터를 따라가므로
            //    다른 행의 채움은 온전하다.
            [[nodiscard]] bool row_filled(const draw_context& context, const interaction_snapshot& interaction) const noexcept
            {
                if (dropping_here(interaction))
                    return drop_fill_takes_pair(context, true);
                if (interaction.drag.has_value() && interaction.drag->payload.carries(body_, key_))
                    return false;
                return fill_row_.has_value() && hover_fill_shown(interaction, *fill_row_, enabled());
            }

            // 고대비의 채움 위에서 자식을 그린다. 삼각형과 체크 상자는 표의 부품이라 짝 색의 팔레트를 받고, 앱이 지은 칸과
            // 편집기는 앱의 것이라 그대로다.
            //  - 흐르는 열의 부품은 레인의 자식이라, 행이 부품을 하나씩 그리며 레인이 자르는 자리를 함께 좁힌다.
            void draw_parts_on_fill(draw_context& context, const interaction_snapshot& interaction) const
            {
                const ui_color_palette paired { paired_part_palette(context.palette) };
                draw_context marked { derive_draw_context(context, paired, context.scale) };
                const std::size_t split { lane_ != nullptr ? lane_split(table_->config()) : 0u };
                for (const part_place& place : places_)
                {
                    if (place.part->visible() == false)
                        continue;
                    const rect_f zone { split > 0u && place.column >= split ? lane_->bounds() : bounds() };
                    context.canvas.save();
                    context.canvas.clipRect(SkRect::MakeXYWH(zone.x, zone.y, zone.width, zone.height));
                    place.part->draw(place.kind == part_kind::cell ? context : marked, interaction);
                    context.canvas.restore();
                }
            }

            // 열이 앉는 구역의 물리 사각형이다. 레인이 없으면 행 전체다.
            [[nodiscard]] rect_f zone_of(const std::size_t column, const rect_f& box, const float scale) const noexcept
            {
                if (lane_ == nullptr)
                    return box;
                const float edge { box.x + table_->frozen_width() * scale };
                if (column < lane_split(table_->config()))
                    // 고정이 풀렸으면 모든 열이 흐르는 중이라 고정 열의 구역도 행 전체다.
                    return table_->frozen_columns() > 0u ? rect_f { box.x, box.y, edge - box.x, box.height } : box;
                return { edge, box.y, std::max(0.0f, box.x + box.width - edge), box.height };
            }

            // 셀 커서의 테다. 행의 커서 표시와 같은 규칙으로 **본문에 키보드 초점이 있을 때만** 선다.
            //  - 칸이 속한 구역 안에서만 그린다. 고정 구역 아래로 흘러든 칸의 테가 고정 칸 위에 비치지 않는다.
            void draw_cell_cursor(draw_context& context, const interaction_snapshot& interaction, const float scale) const
            {
                const table_config& config { table_->config() };
                if (config.cell_column.empty() || key_ != table_->cursor_key() || interaction.focus_visible == false)
                    return;
                if (interaction.focused != ui_element_id { ui_element_kind::virtual_list, config.owner })
                    return;
                const std::vector<table_column_span>& spans { table_->spans() };
                for (std::size_t column = 0; column < config.columns.size() && column < spans.size(); ++column)
                {
                    if (config.columns[column].key != config.cell_column)
                        continue;
                    const rect_f cell { column_rect(bounds(), spans[column], column_scroll(*table_, column), scale) };
                    // 초점 표시라 색은 초점 테의 것이다 (바탕과 3:1 이상). 고대비의 hover 채움은 그 색과 같은 highlight라
                    // 채움 위에서는 짝 색이다.
                    SkPaint outline { solid_paint(ink_over_hover_fill(context, row_filled(context, interaction), focus_ring_color_of(context.palette))) };
                    outline.setStyle(SkPaint::kStroke_Style);
                    outline.setStrokeWidth(2.0f * scale);
                    context.canvas.save();
                    if (lane_ != nullptr)
                    {
                        const rect_f zone { zone_of(column, bounds(), scale) };
                        context.canvas.clipRect(SkRect::MakeXYWH(zone.x, zone.y, zone.width, zone.height));
                    }
                    context.canvas.drawRect(SkRect::MakeXYWH(cell.x + scale, cell.y + scale, cell.width - 2.0f * scale, cell.height - 2.0f * scale), outline);
                    context.canvas.restore();
                    return;
                }
            }

            // 열 앞의 삼각형과 체크 칸을 스타일의 크기로 잰다. 글과 앱의 칸은 그 뒤에 선다.
            void measure_leads(const ui_control_sizes& sizes)
            {
                for (std::size_t column = 0; column < lead_parts_.size(); ++column)
                {
                    lead_part& part { lead_parts_[column] };
                    float lead { part.tree ? static_cast<float>(depth_) * list_indent_step + sizes.expander_width : 0.0f };
                    part.check_left = lead;
                    if (part.check)
                        lead += sizes.check_size + check_slot_padding;
                    leads_[column] = lead;
                }
            }

            // 열 앞에 무엇이 서는가와, 체크박스가 서는 거리다 (트리 열과 겹치면 삼각형 뒤, 논리 픽셀).
            struct lead_part
            {
                bool tree { false };
                bool check { false };
                float check_left { 0.0f };
            };

            const table_element* table_ { nullptr };
            std::u8string key_ {};
            int depth_ { 0 };
            // 행을 담은 본문 목록과, 이 행을 그리는 가상 목록 행의 자리표다.
            ui_element_id body_ {};
            ui_element_id row_id_ {};
            // hover·눌림 채움을 깔 수 있는 행이면 그 가상 목록 행의 자리표다.
            std::optional<ui_element_id> fill_row_ {};
            // 그 채움의 모양이다. 행 모델은 본문으로 옮겨 가 표의 config에 남지 않으므로 행이 든다.
            row_fill_shape hover_shape_ { row_fill_shape::selection };
            std::vector<std::u8string> texts_ {};
            // 열마다 글과 앱의 칸이 밀리는 거리다 (들여쓰기·삼각형·체크박스, 논리 픽셀).
            std::vector<float> leads_ {};
            std::vector<lead_part> lead_parts_ {};
            std::vector<part_place> places_ {};
            // 흐르는 열의 부품을 담은 레인이다 (고정 열이 있을 때만 서고, 자식 끝에 있다).
            table_lane_element* lane_ { nullptr };
        };

        // 본문에 지어진 행들 위의 세로 선을 채움이 깔린 구간만 덧긋는다. 행은 본문의 스크롤 창과 레인 아래에 있다.
        void draw_line_on_filled_rows(const ui_element& from, draw_context& context, const interaction_snapshot& interaction, const rect_f& line, const ui_color ink)
        {
            for (const std::unique_ptr<ui_element>& child : from.children())
            {
                if (child->visible() == false)
                    continue;
                if (const auto* const row { dynamic_cast<const table_row_element*>(child.get()) }; row != nullptr)
                    row->draw_line_on_fill(context, interaction, line, ink);
                else
                    draw_line_on_filled_rows(*child, context, interaction, line, ink);
            }
        }

        // 머리글의 부품을 누르면 초점이 본문 목록에 선다.
        // 자리가 아닌 것을 누르면 초점이 거둬지는데(`apply_press_focus`), 정렬하려고 머리글을 누른 뒤 ↓가 죽으면
        // 그것은 표가 아니라 그림이다. 가상 목록의 행이 같은 이유로 목록을 가리킨다.
        [[nodiscard]] ui_element_id body_id(const std::u8string& table)
        {
            return { ui_element_kind::virtual_list, table };
        }

        // 열 폭 변화량을 끌기와 키가 함께 지키는 범위로 다듬는다. `width`는 지금 차지한 폭이다 (비율 열의 최소 폭은
        // 이 폭으로 잰다).
        //  - `frozen_table`은 고정 열일 때만 준다. 고정이 서 있으면 흐르는 창이 한 걸음(`table_key_scroll_step`) 아래로
        //    좁아지는 폭까지 넓힐 수 없다 — 넘으면 고정이 풀려 열이 한꺼번에 움직인다.
        [[nodiscard]] float limited_resize_delta(const table_column& column, const float width, const float delta, const table_element* const frozen_table)
        {
            table_column measured { column };
            measured.width = width;
            const float limited { table_resize_delta(measured, delta) };
            if (frozen_table == nullptr || frozen_table->frozen_columns() == 0u)
                return limited;
            return std::min(limited, std::max(0.0f, frozen_table->viewport_width() - table_key_scroll_step - frozen_table->frozen_width()));
        }

        // 열의 오른쪽 경계를 끄는 손잡이다.
        //  - 변화량만 나른다 (`split_handle_element`와 같은 규약). 폭을 가진 것은 앱이다.
        //  - 최소 폭 아래로 가는 몫은 미리 잘라 낸다 (`table_resize_delta`).
        //  - Tab의 자리가 아니다. 열마다 자리가 서면 표 하나에 자리가 열 수만큼 는다. 키로 바꾸는 길은 머리글 커서다.
        //  - 고정 열의 손잡이(`frozen_table`)는 표를 가리키는 포인터를 들고 넓히는 몫만 막는다 (`limited_resize_delta`).
        //    끌기가 한도에서 멈춰도 끝 알림은 끌기마다 한 번 온다.
        class table_column_grip_element final : public ui_element
        {
        public:
            table_column_grip_element(ui_element_id id, const std::u8string& table, const table_column& column, const table_resize_message_factory& resize,
                const table_column_message_factory& finish, std::function<input_action(const std::u8string&, float)> resize_to, const table_element* const frozen_table,
                const table_element& owner, const std::size_t index)
                : ui_element { std::move(id) }
                , body_ { body_id(table) }
                , header_ { table_column_access_name(column) }
                , key_ { column.key }
                , width_ { std::max(0.0f, column.width) }
                , min_width_ { std::max(0.0f, column.min_width) }
                , resize_to_ { std::move(resize_to) }
                , frozen_table_ { frozen_table }
                , weighted_ { weighted_column(column) ? &owner : nullptr }
                , index_ { index }
            {
                set_tab_stop(false);
                set_cursor(ui_cursor::resize_horizontal);
                pointer_drag_target target {};
                // 끄는 동안 머리글이 다시 배치되며 손잡이가 경계를 따라 옮겨 간다.
                target.follows_pointer = true;
                target.on_move = [this, column, resize](const ui_action_context& previous, const ui_action_context& current) -> std::vector<input_action> {
                    const float delta { limited_resize_delta(column, width(), (current.x - previous.x) / scale_, frozen_table_) };
                    if (delta == 0.0f)
                        return {};
                    return { resize(column.key, delta) };
                };
                if (finish != nullptr)
                    target.on_release = [key = column.key, finish](const ui_action_context&, drag_velocity) -> std::vector<input_action> { return { finish(key) }; };
                set_pointer_drag_target(std::move(target));
            }

            [[nodiscard]] const ui_element_id& pointer_focus_target() const noexcept override
            {
                return body_;
            }

            void arrange(const arrange_context& context) override
            {
                set_bounds(context.slot);
                scale_ = context.scale > 0.0f ? context.scale : 1.0f;
            }

            void draw(draw_context& context, const interaction_snapshot& interaction) const override
            {
                if (interaction.hovered != id() && interaction.pressed != id())
                    return;
                const rect_f box { bounds() };
                const float line { 2.0f * scale_ };
                context.canvas.drawRect(SkRect::MakeXYWH(box.x + (box.width - line) / 2.0f, box.y, line, box.height), solid_paint(context.palette.accent));
            }

            [[nodiscard]] access_info accessibility() const override
            {
                // 앱이 최소 폭보다 좁게 준 열도 실제 폭을 읽고, 끌기처럼 지금 폭보다 더 줄이지 못한다.
                const float current { width() };
                return { .role = access_role::handle
                    , .name = header_
                    , .range = access_range { .minimum = std::min(current, min_width_), .maximum = std::max(current, table_access_max_width), .value = current }
                };
            }

            [[nodiscard]] std::optional<std::vector<input_action>> access_actions(const access_request& request) const override
            {
                if (request.command != access_command::set_value)
                    return ui_element::access_actions(request);
                // 값 정하기는 절대 메시지만 탄다 (`table_config::resize_column_to`). 없으면 폭이 읽기 전용이다.
                if (resize_to_ == nullptr || std::isfinite(request.value) == false)
                    return std::nullopt;
                const float current { width() };
                float target { std::max(request.value, std::min(current, min_width_)) };
                // 고정 열은 끌기와 같은 한도까지만 넓힌다 (끌기의 `on_move`와 같은 식).
                if (frozen_table_ != nullptr && frozen_table_->frozen_columns() > 0u && target > current)
                    target = std::min(target, current + std::max(0.0f, frozen_table_->viewport_width() - table_key_scroll_step - frozen_table_->frozen_width()));
                if (target == current)
                    return std::vector<input_action> {};
                return std::vector<input_action> { resize_to_(key_, target) };
            }

        private:
            ui_element_id body_ {};
            std::u8string header_ {};
            std::u8string key_ {};
            float width_ { 0.0f };
            float min_width_ { 0.0f };
            std::function<input_action(const std::u8string&, float)> resize_to_ {};
            // 고정 열의 손잡이면 표다. 아니면 nullptr이다.
            const table_element* frozen_table_ { nullptr };
            // 비율 열의 손잡이면 표다. 폭을 배치가 잰 자리(`spans`)에서 읽는다. 고정 폭 열은 nullptr이다.
            const table_element* weighted_ { nullptr };
            std::size_t index_ { 0 };
            float scale_ { 1.0f };

            // 지금 열의 폭이다 (논리 픽셀). 고정 폭 열은 앱이 준 값 그대로다.
            [[nodiscard]] float width() const noexcept
            {
                if (weighted_ != nullptr && index_ < weighted_->spans().size())
                    return weighted_->spans()[index_].width;
                return width_;
            }
        };

        // 열이 선 자리를 보조 기술이 읽고 바꾸는 값이다. 머리글 칸을 끌어 놓는 일의 짝이다.
        //  - 화면에 그리지 않고 누름도 받지 않는다. 머리글 칸 아래쪽의 가는 띠에 선다.
        //  - 값은 1부터 세는 열의 자리고, 범위는 끌어 놓을 수 있는 구역(고정 열, 흐르는 열)이다. 값을 정하면 그 자리의
        //    열을 대상으로 `reorder_column`을 낸다.
        class table_column_position_element final : public ui_element
        {
        public:
            // [`first`, `last`)가 그 열의 구역이다.
            table_column_position_element(ui_element_id id, const table_config& config, const std::size_t index, const std::size_t first, const std::size_t last)
                : ui_element { std::move(id) }
                , name_ { table_column_access_name(config.columns[index]) }
                , reorder_ { config.reorder_column }
                , index_ { index }
                , first_ { first }
            {
                set_tab_stop(false);
                zone_keys_.reserve(last - first);
                for (std::size_t column = first; column < last; ++column)
                    zone_keys_.push_back(config.columns[column].key);
            }

            void arrange(const arrange_context& context) override
            {
                set_bounds(context.slot);
            }

            void draw(draw_context&, const interaction_snapshot&) const override
            {
            }

            [[nodiscard]] access_info accessibility() const override
            {
                return { .role = access_role::slider
                    , .name = name_
                    , .range = access_range { .minimum = static_cast<float>(first_ + 1u)
                        , .maximum = static_cast<float>(first_ + zone_keys_.size())
                        , .value = static_cast<float>(index_ + 1u)
                        , .step = 1.0f
                        , .page = 1.0f
                    }
                };
            }

            [[nodiscard]] std::optional<std::vector<input_action>> access_actions(const access_request& request) const override
            {
                if (request.command != access_command::set_value)
                    return ui_element::access_actions(request);
                if (std::isfinite(request.value) == false)
                    return std::nullopt;
                const float position { std::clamp(std::round(request.value), static_cast<float>(first_ + 1u), static_cast<float>(first_ + zone_keys_.size())) };
                const std::size_t target { static_cast<std::size_t>(position) - 1u };
                // 지금 자리로 묻는 것은 옮김이 아니라 빗장을 걸지 않는다. 플랫폼 다리가 읽기 전용인지 지금 값으로 묻는다.
                if (target == index_)
                    return std::vector<input_action> {};
                // 이 발행본에서 이미 옮긴 열이다. 두 번째 옮김은 옛 순서로 셈한 것이라 앞의 옮김을 되돌릴 수 있다.
                if (access_moved_.exchange(true))
                    return std::vector<input_action> {};
                return std::vector<input_action> { reorder_(zone_keys_[index_ - first_], zone_keys_[target - first_]) };
            }

        private:
            std::u8string name_ {};
            std::vector<std::u8string> zone_keys_ {};
            std::function<input_action(const std::u8string&, const std::u8string&)> reorder_ {};
            std::size_t index_ { 0 };
            std::size_t first_ { 0 };
            // 옮김을 낸 적이 있는가다. element는 발행본마다 새로 서므로 새 발행본에서는 다시 받는다.
            //  - 게시한 element는 바뀌지 않는다는 규칙의 예외다. 여러 thread가 물어도 되게 atomic이다.
            //  - 낸 메시지가 버려져도(app inbox가 찼을 때) 새 tree가 올 때까지 걸려 있다 (keyboard-reorder-design.md).
            mutable std::atomic<bool> access_moved_ { false };
        };

        // 머리글 칸이다. 눌러서 정렬을 청하고, 지금 정렬 방향을 화살표로 보인다.
        class table_header_cell_element final : public ui_element
        {
        public:
            // `cursor`는 머리글의 키보드 커서가 이 칸에 섰는가다 (`table_config::header_column`).
            table_header_cell_element(ui_element_id id, const table_config& config, const std::size_t index, drop_zone zone, const bool cursor)
                : ui_element { std::move(id) }
                , body_ { body_id(config.owner) }
                , header_ { config.columns[index].header }
                , access_name_ { table_column_access_name(config.columns[index]) }
                , align_ { config.columns[index].align }
                , padding_ { table_column_padding(config.columns[index]) }
                , sort_ { config.columns[index].sort }
                , sort_glyph_ { table_sort_glyph(config.sort_glyphs, config.columns[index].sort) }
                , separator_ { config.header_separators == table_header_separators::all
                    || (config.header_separators == table_header_separators::resizable_only && config.columns[index].resizable && config.resize_column != nullptr)
                }
                , cursor_ { cursor }
            {
                const table_column& column { config.columns[index] };
                set_tab_stop(false);
                if (config.build_header != nullptr)
                    if (std::unique_ptr<ui_element> built { config.build_header(column) }; built != nullptr)
                    {
                        built_ = built.get();
                        add_child(std::move(built));
                    }
                // 옮길 자리가 없는 열(구역에 혼자다)에는 순서의 값을 두지 않는다.
                const std::size_t split { lane_split(config) };
                const std::size_t first { index < split ? 0u : split };
                const std::size_t last { index < split ? split : config.columns.size() };
                if (config.reorder_column != nullptr && last - first > 1u)
                {
                    auto position { std::make_unique<table_column_position_element>(
                        ui_element_id { ui_element_kind::table_column_position, part_owner(config.owner, column.key) }, config, index, first, last)
                    };
                    position_ = position.get();
                    add_child(std::move(position));
                }
                const ui_element_id header { ui_element_kind::table_header, config.owner };
                // 머리글 칸을 끌어 다른 칸에 놓으면 열 순서를 바꾸자는 메시지다. 규칙은 탭·목록 행과 한 벌이다
                // (reorder_drop.h) — 같은 표의 머리글 칸만 받고, 자기 자리는 받지 않는다. 고정 열이 있으면 거기에
                // 구역 판정이 더해진다: 구역 경계를 넘는 놓기는 받지 않는다. 표가 고정 집합을 바꾸지 않으니 N이 늘 맞는다.
                if (const auto& reorder { config.reorder_column }; reorder != nullptr)
                {
                    const ui_element* const self { this };
                    drag_source source {};
                    source.make_payload = [self, key = column.key, label = column.header, header](const ui_action_context& context) {
                        drag_payload payload {};
                        payload.source = context.element;
                        payload.container = header;
                        payload.dragged_owner = key;
                        payload.label = label;
                        payload.grab_offset_x = context.x - self->bounds().x;
                        payload.grab_offset_y = context.y - self->bounds().y;
                        return payload;
                    };
                    set_drag_source(std::move(source));
                    drop_target drop {};
                    drop.accepts = [key = column.key, header, zone = std::move(zone)](const drag_payload& payload) {
                        return accepts_reorder_drop(payload, ui_element_kind::table_header_cell, header, key) && zone.same_zone(payload.dragged_owner);
                    };
                    drop.on_drop = [key = column.key, reorder](const drag_payload& payload, const ui_action_context&) -> std::vector<input_action> {
                        return { reorder(payload.dragged_owner, key) };
                    };
                    set_drop_target(std::move(drop));
                }
                if (const auto& menu { config.column_menu }; menu != nullptr)
                    set_action(ui_trigger::right_click,
                        [key = column.key, menu](const ui_action_context& context) -> std::vector<input_action> { return { menu(key, context) }; });
                if (column.sortable == false || config.sort_request == nullptr)
                    return;
                set_cursor(ui_cursor::hand);
                set_action(ui_trigger::left_click,
                    [key = column.key, sort_request = config.sort_request](const ui_action_context&) -> std::vector<input_action> { return { sort_request(key) }; });
            }

            [[nodiscard]] const ui_element_id& pointer_focus_target() const noexcept override
            {
                return body_;
            }

            void arrange(const arrange_context& context) override
            {
                set_bounds(context.slot);
                const float scale { context.scale > 0.0f ? context.scale : 1.0f };
                if (position_ != nullptr)
                {
                    // 순서의 값은 머리글 칸의 부품이라 표가 꺼지면 함께 꺼진다. 앱이 지은 머리글에는 번지지 않는다.
                    position_->set_parent_enabled(enabled());
                    position_->arrange(context.for_child({ context.slot.x, context.slot.y + context.slot.height - scale, context.slot.width, scale }));
                }
                if (built_ == nullptr)
                    return;
                // 지은 요소는 글과 같은 여백 안쪽이다. 정렬 화살표가 서면 그 몫(14 + 간격 4)만큼 좁아진다.
                const float trailing { sort_ != sort_direction::none ? (14.0f + 4.0f) * scale : 0.0f };
                const float padding { padding_ * scale };
                built_->arrange(context.for_child(
                    { context.slot.x + padding, context.slot.y, std::max(0.0f, context.slot.width - padding * 2.0f - trailing), context.slot.height }));
            }

            void draw(draw_context& context, const interaction_snapshot& interaction) const override
            {
                const float scale { context.scale > 0.0f ? context.scale : 1.0f };
                const rect_f box { bounds() };
                if (action(ui_trigger::left_click) != nullptr)
                    draw_hover_fill(context, box, id(), interaction, enabled());
                const bool filled { action(ui_trigger::left_click) != nullptr && hover_fill_shown(interaction, id(), enabled()) };

                // 열 사이의 세로 선이다. 끌 수 있는 경계가 어디인지 보인다 (`table_config::header_separators`).
                if (separator_)
                    context.canvas.drawRect(SkRect::MakeXYWH(box.x + box.width - scale, box.y + 4.0f * scale, scale, box.height - 8.0f * scale),
                        solid_paint(ink_over_hover_fill(context, filled, context.palette.divider))
                    );

                // 정렬 화살표는 칸의 끝에 선다. 그만큼 글 자리가 준다.
                rect_f text_box { box };
                if (sort_ != sort_direction::none)
                {
                    const float glyph { 14.0f * scale };
                    const rect_f mark { box.x + box.width - padding_ * scale - glyph, box.y, glyph, box.height };
                    const SkFont glyph_font { sk_ref_sp(context.codicon_typeface), glyph };
                    draw_centered_glyph(context.canvas, sort_glyph_, mark, glyph_font,
                        solid_paint(ink_over_hover_fill(context, filled, context.palette.primary_foreground)));
                    text_box.width -= glyph + 4.0f * scale;
                }
                if (built_ != nullptr)
                    draw_children(context, interaction);
                else
                {
                    const SkFont font { make_text_font(context, { .size = context.metrics.small_font_size, .weight = context.metrics.font_weights.small_text }) };
                    const SkPaint foreground { solid_paint(ink_over_hover_fill(context, filled, sort_ != sort_direction::none ? context.palette.primary_foreground : context.palette.secondary_foreground)) };
                    draw_cell_text(context.canvas, header_, text_box, align_, text_elide::end, scale, font, foreground, padding_);
                }
                // 머리글 커서의 테다. 셀 커서처럼 **본문에 키보드 초점이 있을 때만** 선다.
                if (cursor_ == false || interaction.focus_visible == false || interaction.focused != body_)
                    return;
                SkPaint ring { solid_paint(ink_over_hover_fill(context, filled, focus_ring_color_of(context.palette))) };
                ring.setStyle(SkPaint::kStroke_Style);
                ring.setStrokeWidth(2.0f * scale);
                context.canvas.drawRect(SkRect::MakeXYWH(box.x + scale, box.y + scale, box.width - 2.0f * scale, box.height - 2.0f * scale), ring);
            }

            [[nodiscard]] access_info accessibility() const override
            {
                // 눌러서 정렬하는 칸이면 지금 정렬을 싣는다. 실행(Invoke)이 정렬을 청하는 누름이다.
                std::optional<access_sort> sort {};
                if (action(ui_trigger::left_click) != nullptr)
                    sort = sort_ == sort_direction::ascending ? access_sort::ascending : sort_ == sort_direction::descending ? access_sort::descending
                                                                                                                             : access_sort::none;
                return { .role = access_role::header_item, .name = access_name_, .sort = sort };
            }

        private:
            ui_element_id body_ {};
            std::u8string header_ {};
            std::u8string access_name_ {};
            column_align align_ { column_align::start };
            float padding_ { table_cell_padding };
            sort_direction sort_ { sort_direction::none };
            char32_t sort_glyph_ { 0 };
            bool separator_ { true };
            bool cursor_ { false };
            // 앱이 지은 내용이다 (`table_config::build_header`). 없으면 머리글 글을 그린다.
            ui_element* built_ { nullptr };
            // 보조 기술이 열 순서를 읽고 바꾸는 값이다 (`reorder_column`이 있을 때).
            ui_element* position_ { nullptr };
        };

        // 머리글 줄이다. 칸과 경계 손잡이를 열 자리에 앉힌다.
        //
        // 고정 열이 있으면 자식 순서는 고정 칸, 레인(흐르는 칸, 흐르는 손잡이), 고정 손잡이다. hit와 접근 질의는 뒤 자식이
        // 이기므로, 경계에 걸친 마지막 고정 열 손잡이의 흐르는 쪽 절반이 흐르는 칸을 이긴다. 칸(HeaderItem)이 손잡이보다
        // 앞이고 칸끼리는 열 순서라 보조 기술이 읽는 머리글 칸의 순서는 고정이 없을 때와 같다. 머리글의 부품은 Tab의
        // 자리가 아니라 순서가 초점에 닿지 않는다. 고정 열이 없으면 칸들, 손잡이들 순서 그대로다.
        class table_header_element final : public ui_element
        {
        public:
            table_header_element(const table_element& table, const std::optional<std::size_t> cursor)
                : ui_element { ui_element_id { ui_element_kind::table_header, table.config().owner } }
                , table_ { &table }
            {
                set_clip_children(true);
                const table_config& config { table.config() };
                const std::size_t split { lane_split(config) };
                const std::size_t frozen { clamped_frozen(config) };
                drop_zone zone {};
                if (split > 0u)
                {
                    std::vector<std::u8string> keys {};
                    keys.reserve(split);
                    for (std::size_t index = 0; index < split; ++index)
                        keys.push_back(config.columns[index].key);
                    zone.frozen_keys = std::make_shared<const std::vector<std::u8string>>(std::move(keys));
                }

                // 부품은 구역별로 모아 두었다가 순서대로 담는다.
                std::vector<std::unique_ptr<ui_element>> fixed_cells {};
                std::vector<std::unique_ptr<ui_element>> fixed_grips {};
                std::vector<std::unique_ptr<ui_element>> flowing {};
                const auto place = [this, split, &fixed_cells, &fixed_grips, &flowing](std::unique_ptr<ui_element> part, const std::size_t column, const bool grip) {
                    places_.push_back({ part.get(), column, grip });
                    if (split > 0u && column >= split)
                        flowing.push_back(std::move(part));
                    else if (grip)
                        fixed_grips.push_back(std::move(part));
                    else
                        fixed_cells.push_back(std::move(part));
                };
                for (std::size_t index = 0; index < config.columns.size(); ++index)
                {
                    const table_column& column { config.columns[index] };
                    zone.frozen = index < split;
                    place(std::make_unique<table_header_cell_element>(
                              ui_element_id { ui_element_kind::table_header_cell, part_owner(config.owner, column.key) }, config, index, zone, cursor == index),
                        index, false);
                }
                // 손잡이는 칸 **뒤에** 담는다. 경계에 절반씩 걸쳐 다음 칸 위에도 서므로, 나중에 그려진 것이 hit에서 이긴다.
                for (std::size_t index = 0; index < config.columns.size(); ++index)
                {
                    const table_column& column { config.columns[index] };
                    if (column.resizable == false || config.resize_column == nullptr)
                        continue;
                    place(std::make_unique<table_column_grip_element>(ui_element_id { ui_element_kind::table_column_grip, part_owner(config.owner, column.key) }, config.owner, column,
                              config.resize_column, config.resize_column_end, config.resize_column_to, index < frozen ? &table : nullptr, table, index),
                        index, true);
                }
                for (std::unique_ptr<ui_element>& part : fixed_cells)
                    add_child(std::move(part));
                if (split > 0u)
                {
                    auto lane { std::make_unique<table_lane_element>(ui_element_id { ui_element_kind::table_header_lane, part_owner(config.owner, u8"lane") }) };
                    for (std::unique_ptr<ui_element>& part : flowing)
                        lane->add(std::move(part));
                    lane_ = lane.get();
                    add_child(std::move(lane));
                }
                for (std::unique_ptr<ui_element>& part : fixed_grips)
                    add_child(std::move(part));
            }

            void arrange(const arrange_context& context) override
            {
                set_bounds(context.slot);
                const float scale { context.scale > 0.0f ? context.scale : 1.0f };
                const std::vector<table_column_span>& spans { table_->spans() };
                // 레인은 경계에서 머리글의 오른쪽 끝까지다. 고정이 풀렸으면 경계가 왼쪽 끝이라 머리글 전체다.
                if (lane_ != nullptr)
                {
                    const float edge { context.slot.x + table_->frozen_width() * scale };
                    lane_->arrange(context.for_child({ edge, context.slot.y, std::max(0.0f, context.slot.x + context.slot.width - edge), context.slot.height }));
                }
                const float grip { table_grip_width * scale };
                for (const part_place& place : places_)
                {
                    // 머리글 칸과 손잡이는 표의 부품이라 표가 꺼지면 함께 꺼진다.
                    place.part->set_parent_enabled(table_->enabled());
                    if (place.column >= spans.size())
                    {
                        place.part->arrange(context.for_child({}));
                        continue;
                    }
                    const rect_f cell { column_rect(context.slot, spans[place.column], column_scroll(*table_, place.column), scale) };
                    if (place.grip)
                        place.part->arrange(context.for_child({ cell.x + cell.width - grip / 2.0f, cell.y, grip, cell.height }));
                    else
                        place.part->arrange(context.for_child(cell));
                }
            }

            void draw(draw_context& context, const interaction_snapshot& interaction) const override
            {
                const float scale { context.scale > 0.0f ? context.scale : 1.0f };
                const rect_f box { bounds() };
                context.canvas.drawRect(SkRect::MakeXYWH(box.x, box.y, box.width, box.height), solid_paint(context.palette.surface_background));
                draw_children(context, interaction);
                // 머리글과 본문 사이의 선이다.
                context.canvas.drawRect(SkRect::MakeXYWH(box.x, box.y + box.height - scale, box.width, scale), solid_paint(context.palette.divider));
                draw_line_on_fill(context, interaction, scale);
            }

            [[nodiscard]] access_info accessibility() const override
            {
                return { .role = access_role::header, .name = table_->access_name() };
            }

        private:
            // 아래 선 가운데 hover 채움이 깔린 머리 칸을 지나는 구간을 채움의 짝 색으로 덧긋는다. 선은 칸들 위에 긋는 것이라
            // 칸이 긋지 못한다.
            //  - 짝 색이 선의 색과 같은 테마에서는 덧긋지 않는다. 반투명한 선을 두 번 겹치면 진해진다.
            void draw_line_on_fill(draw_context& context, const interaction_snapshot& interaction, const float scale) const
            {
                const ui_color ink { ink_over_hover_fill(context, true, context.palette.divider) };
                if (ink == context.palette.divider)
                    return;
                const rect_f box { bounds() };
                const std::size_t split { lane_ != nullptr ? lane_split(table_->config()) : 0u };
                for (const part_place& place : places_)
                {
                    const ui_element& part { *place.part };
                    if (place.grip || part.action(ui_trigger::left_click) == nullptr || hover_fill_shown(interaction, part.id(), part.enabled()) == false)
                        continue;
                    // 흐르는 칸의 선은 레인 밖으로 나간 만큼 자른다.
                    const rect_f zone { split > 0u && place.column >= split ? lane_->bounds() : box };
                    const float left { std::max(part.bounds().x, zone.x) };
                    const float right { std::min(part.bounds().x + part.bounds().width, zone.x + zone.width) };
                    if (right > left)
                        context.canvas.drawRect(SkRect::MakeXYWH(left, box.y + box.height - scale, right - left, scale), solid_paint(ink));
                }
            }

            // 부품 하나가 선 열과 쓰임이다. 흐르는 열의 부품은 레인의 자식이라 부품을 직접 든다.
            struct part_place
            {
                ui_element* part { nullptr };
                std::size_t column { 0 };
                bool grip { false };
            };

            const table_element* table_ { nullptr };
            std::vector<part_place> places_ {};
            // 흐르는 열의 부품을 담은 레인이다 (고정 열이 있을 때만 서고, 고정 칸 뒤 고정 손잡이 앞이다).
            table_lane_element* lane_ { nullptr };
        };
    }

    std::vector<table_column_span> table_column_spans(const std::span<const table_column> columns)
    {
        std::vector<table_column_span> spans {};
        spans.reserve(columns.size());
        float begin { 0.0f };
        for (const table_column& column : columns)
        {
            const float width { column.width > 0.0f ? column.width : 0.0f };
            spans.push_back({ begin, width });
            begin += width;
        }
        return spans;
    }

    std::vector<float> table_column_widths(const std::span<const table_column> columns, const float available, const float scale)
    {
        std::vector<float> widths(columns.size(), 0.0f);
        float fixed { 0.0f };
        std::size_t last_weighted { columns.size() };
        for (std::size_t index = 0; index < columns.size(); ++index)
        {
            if (weighted_column(columns[index]))
            {
                last_weighted = index;
                continue;
            }
            widths[index] = columns[index].width > 0.0f ? columns[index].width : 0.0f;
            fixed += widths[index];
        }
        if (last_weighted == columns.size())
            return widths;
        // 나머지를 비율로 나눈다. 몫이 최소 폭에 못 미치는 열은 최소 폭에 묶고 남은 열끼리 다시 나눈다.
        const float room { std::isfinite(available) ? std::max(0.0f, available - fixed) : 0.0f };
        std::vector<bool> pinned(columns.size(), false);
        for (;;)
        {
            float weights { 0.0f };
            float taken { 0.0f };
            for (std::size_t index = 0; index < columns.size(); ++index)
            {
                if (weighted_column(columns[index]) == false)
                    continue;
                if (pinned[index])
                    taken += widths[index];
                else
                    weights += columns[index].weight;
            }
            if (weights <= 0.0f)
                break;
            const float rest { std::max(0.0f, room - taken) };
            bool pinned_now { false };
            for (std::size_t index = 0; index < columns.size(); ++index)
            {
                if (weighted_column(columns[index]) == false || pinned[index])
                    continue;
                const float floor { minimum_column_width(columns[index]) };
                const float share { rest * columns[index].weight / weights };
                if (share < floor)
                {
                    widths[index] = floor;
                    pinned[index] = true;
                    pinned_now = true;
                }
                else
                    widths[index] = share;
            }
            if (pinned_now == false)
                break;
        }
        // 반올림 전의 누적 위치로 경계를 정해야 앞 열의 반올림 오차가 다음 열로 쌓이지 않는다.
        // 뒤 열의 최소 폭과 고정 폭을 남기고, 마지막 비율 열이 창 끝의 소수 픽셀까지 맡는다.
        const float physical { scale > 0.0f && std::isfinite(scale) ? scale : 1.0f };
        float reserved { minimum_table_width(columns) };
        const float total { std::isfinite(available) ? std::max(reserved, available) : reserved };
        float ideal_end { 0.0f };
        float begin { 0.0f };
        for (std::size_t index = 0; index <= last_weighted; ++index)
        {
            const float minimum { minimum_column_width(columns[index]) };
            reserved -= minimum;
            ideal_end += widths[index];
            if (weighted_column(columns[index]))
            {
                const float limit { total - reserved };
                const float edge { index == last_weighted ? limit : std::min(limit, std::round(ideal_end * physical) / physical) };
                widths[index] = std::max(minimum, edge - begin);
            }
            begin += widths[index];
        }
        return widths;
    }

    float table_content_width(const std::span<const table_column> columns) noexcept
    {
        float total { 0.0f };
        for (const table_column& column : columns)
            total += column.width > 0.0f ? column.width : 0.0f;
        return total;
    }

    float table_column_padding(const table_column& column) noexcept
    {
        return column.cell_padding >= 0.0f && std::isfinite(column.cell_padding) ? column.cell_padding : table_cell_padding;
    }

    const std::u8string& table_column_access_name(const table_column& column) noexcept
    {
        return column.access_name.empty() ? column.header : column.access_name;
    }

    char32_t table_sort_glyph(const table_sort_glyphs& glyphs, const sort_direction direction) noexcept
    {
        switch (direction)
        {
        case sort_direction::ascending:
            return glyphs.ascending != 0 ? glyphs.ascending : codicons::icon_arrow_up;
        case sort_direction::descending:
            return glyphs.descending != 0 ? glyphs.descending : codicons::icon_arrow_down;
        case sort_direction::none:
            break;
        }
        return 0;
    }

    float table_cell_text_left(const column_align align, const float cell_x, const float cell_width, const float padding, const float text_width) noexcept
    {
        const float start { cell_x + padding };
        const float available { cell_width - padding * 2.0f };
        if (align == column_align::start || !(text_width <= available))
            return start;
        return align == column_align::end ? cell_x + cell_width - padding - text_width : start + (available - text_width) / 2.0f;
    }

    float table_resize_delta(const table_column& column, const float delta) noexcept
    {
        // 지금 폭이 이미 최소보다 작으면(앱이 그렇게 주었다) 줄이는 쪽만 막는다.
        const float room { std::min(0.0f, column.min_width - column.width) };
        return std::max(delta, room);
    }

    float table_clamp_scroll(const float scroll_x, const float content_width, const float viewport_width) noexcept
    {
        const float maximum { std::max(0.0f, content_width - viewport_width) };
        return std::clamp(scroll_x, 0.0f, maximum);
    }

    float table_frozen_width(const std::span<const table_column> columns, const std::size_t count) noexcept
    {
        float total { 0.0f };
        const std::size_t end { std::min(count, columns.size()) };
        for (std::size_t index = 0; index < end; ++index)
            total += columns[index].width > 0.0f ? columns[index].width : 0.0f;
        return total;
    }

    bool table_frozen_fits(const float frozen_width, const float viewport_width) noexcept
    {
        return viewport_width - frozen_width >= table_key_scroll_step;
    }

    float table_reveal_delta(const table_column_span& span, const float scroll_x, const float frozen_width, const float viewport_width) noexcept
    {
        // 흐르는 창은 [고정 폭 + 스크롤, 스크롤 + 창]이다. 고정 폭이 0이면 고정 없는 표의 창과 같다.
        const float left { span.begin };
        const float right { left + span.width };
        const float window_left { frozen_width + scroll_x };
        if (left < window_left)
            return left - window_left;
        if (right > scroll_x + viewport_width)
            // 창보다 넓은 열은 시작을 맞춘다.
            return std::min(left - frozen_width, right - viewport_width) - scroll_x;
        return 0.0f;
    }

    table_element::table_element(table_config config)
        : ui_element { ui_element_id { ui_element_kind::table, config.owner } }
        , config_ { std::move(config) }
    {
        spans_ = table_column_spans(config_.columns);
        content_width_ = table_content_width(config_.columns);
        weighted_ = std::ranges::any_of(config_.columns, weighted_column);
        // 비율 열은 창 폭을 모르는 지금 최소 폭으로 둔다. 배치가 창 폭으로 다시 잰다.
        if (weighted_)
            resolve_columns(0.0f, 1.0f);
        configured_frozen_ = clamped_frozen(config_);
        header_keys_ = config_.move_header_column != nullptr && config_.editing.has_value() == false;
        if (header_keys_)
            header_cursor_ = column_index(config_.header_column);

        auto header { std::make_unique<table_header_element>(*this, header_cursor_) };
        header_ = header.get();
        add_child(std::move(header));

        // 본문은 가상 목록이다. 표가 정하는 것은 owner·행 내용·역할뿐이다.
        //  - 행 모델은 옮긴다. 표는 열만 읽고 행은 목록이 읽는다 — 두 벌로 두면 큰 모델이 frame마다 두 번 복사된다.
        virtual_list_config rows { std::move(config_.rows) };
        config_.rows = {};
        expand_ = rows.set_expanded;
        // 본문의 영역은 흘릴 메시지가 없으면 막대를 짓지 않는다 (`scroll_area_element`와 같은 판정).
        vertical_bar_ = rows.scroll != nullptr ? rows.bar : scrollbar_visibility::never;
        rows.owner = config_.owner;
        // 계층은 트리 열 안에 그린다. 행 앞에 따로 자리를 두지 않는다.
        rows.tree_gutter = false;
        // 셀 탐색이 켜지면 ←·→는 표가 먼저 해석한다. 셀 커서가 트리 열에 있을 때만 계층 키로 넘긴다 (`move_cell`).
        rows.tree_keys = config_.move_column == nullptr;
        // 머리글에 선 동안 본문에서 키보드로 연 메뉴는 그 열의 것이다 (포인터의 행 메뉴와 칸 안 단추에서 연 메뉴는 그대로다).
        if (header_cursor_.has_value() && rows.context_menu != nullptr)
            rows.context_menu = [this, row_menu = std::move(rows.context_menu)](const std::u8string& key, const ui_action_context& context) -> input_action {
                if (context.origin == action_origin::keyboard_context_menu && context.focused == body_->id())
                    return open_header_menu(context);
                return row_menu(key, context);
            };
        rows.role = access_role::table;
        rows.row_role = access_role::data_item;
        // 행 내용이 표의 열 자리를 읽는다. 표는 그 행들을 담은 본문을 소유하므로 행보다 먼저 사라지지 않는다.
        rows.build_row = [this, hover_shape = rows.hover_shape](const virtual_list_item& item, const std::size_t index, const bool selected) -> std::unique_ptr<ui_element> {
            return std::make_unique<table_row_element>(*this, item, index, selected, hover_shape);
        };
        auto body { std::make_unique<virtual_list_element>(std::move(rows)) };
        body_ = body.get();
        add_child(std::move(body));
        // 본문이 Tab의 자리가 아닌 표(행 동작이 없는 읽기 전용 표)는 머리글에 닿을 길이 없다. 본문을 자리로 세워 거기서
        // ↑로 올라가게 한다.
        //  - 편집 중에도 세운다. 편집이 끝난 초점이 본문으로 돌아온다.
        if (config_.move_header_column != nullptr && config_.columns.empty() == false && body_->tab_stop() == false)
            body_->set_tab_stop(true);
        if (header_keys_)
            install_header_keys();

        // 가로 막대다. 보임과 자리는 창 폭을 아는 `arrange`가 정한다.
        //  - 자리표는 본문의 세로 막대(`scroll_area_bar`, 표 owner)와 겹치지 않게 부품 자리표로 둔다.
        //  - Tab의 자리가 아니다. 본문이 이미 ←·→를 가진 자리라, 막대까지 자리가 되면 같은 표에 자리가 둘 선다.
        //  - 눌러도 초점은 본문에 선다 (머리글·체크 칸과 같은 이유). 막대를 끈 뒤에도 ↓·←·→가 표의 것이다.
        if (config_.scroll_horizontal != nullptr && config_.horizontal_bar != scrollbar_visibility::never)
        {
            scrollbar_config bar {};
            bar.axis = scrollbar_axis::horizontal;
            bar.scroll = config_.scroll_horizontal;
            bar.scroll_to = config_.scroll_horizontal_to;
            auto element { std::make_unique<scrollbar_element>(ui_element_id { ui_element_kind::scroll_area_bar, part_owner(config_.owner, u8"scroll-x") }, std::move(bar)) };
            element->set_tab_stop(false);
            element->set_pointer_focus_target(body_id(config_.owner));
            element->set_visible(false);
            horizontal_bar_ = element.get();
            add_child(std::move(element));
        }

        const bool checks { config_.check_column.empty() == false && config_.toggle_check != nullptr && config_.check_space == table_check_space::toggle };
        if (config_.scroll_horizontal != nullptr || checks || config_.move_column != nullptr || config_.begin_edit != nullptr)
            set_key_handler([this](const key_pressed_event& event) { return handle_key(event); });
    }

    void table_element::install_header_keys()
    {
        if (const key_step_target* const row_steps { body_->key_step() }; row_steps != nullptr)
        {
            key_step_target steps { *row_steps };
            if (steps.on_step_with != nullptr)
                steps.on_step_with = [this, rows = steps.on_step_with](const value_step step, const key_step_context& keys) -> std::optional<std::vector<input_action>> {
                    if (std::optional<std::vector<input_action>> taken { step_header(step, keys.extend || keys.keep_selection) }; taken.has_value())
                        return taken;
                    return rows(step, keys);
                };
            if (steps.on_step != nullptr)
                steps.on_step = [this, rows = steps.on_step](const value_step step) -> std::optional<std::vector<input_action>> {
                    if (std::optional<std::vector<input_action>> taken { step_header(step, false) }; taken.has_value())
                        return taken;
                    return rows(step);
                };
            body_->set_key_step_target(std::move(steps));
        }
        // 나머지 머리글 키다. 초점이 본문 자신에 있을 때만 받는다. 머리글의 테가 그때만 서므로, 칸 안 단추에서 올라온
        // 키까지 받으면 보이지 않는 커서가 키를 먹는다.
        //  - 본문의 행 키(계층의 ←·→, Ctrl+Space)보다 앞이라 머리글에 선 동안 그 키들은 쉰다.
        //  - 본문이 걸음 키를 받지 않는 표는 머리글로 들어가는 ↑도 여기로 온다.
        body_->set_focused_key_handler([this](const key_pressed_event& event) -> std::optional<std::vector<input_action>> {
            if (header_cursor_.has_value())
                return handle_header_key(event);
            if (event.key == key_code::arrow_up && event.shortcut_modifier_down() == false && event.shift == false && body_->key_step() == nullptr)
                return step_header(value_step::decrease, false);
            return std::nullopt;
        });
        if (header_cursor_.has_value() == false)
            return;

        // 본문의 실행(Enter·Space)은 머리글에서 정렬이다. 보조 기술의 실행은 그대로 커서 행이다.
        if (const ui_action* const row_run { body_->action(ui_trigger::left_click) }; row_run != nullptr)
            body_->set_action(ui_trigger::left_click, [this, run_row = *row_run](const ui_action_context& context) -> std::vector<input_action> {
                if (context.origin == action_origin::keyboard_enter || context.origin == action_origin::keyboard_space)
                    return sort_header_column();
                return run_row(context);
            });
        // 행 메뉴가 없거나 행이 없는 본문의 메뉴 키다. 목록은 누름의 답이 아니라(`hit_test`) 포인터는 여기 오지 않는다.
        //  - 행 메뉴가 없는 표의 칸 안 단추에서 온 키는 본문을 지나 표를 감싼 요소의 메뉴로 간다.
        if (config_.column_menu != nullptr)
        {
            body_->set_context_menu_key_needs_focus(true);
            body_->set_action(ui_trigger::right_click, [this](const ui_action_context& context) -> std::vector<input_action> {
                // 칸 안 단추에서 연 메뉴는 머리글의 것이 아니다.
                if (context.origin == action_origin::keyboard_context_menu && context.focused != body_->id())
                    return {};
                return { open_header_menu(context) };
            });
        }
        // 글자 탐색은 행의 것이라 쉰다. 글자가 앱 단축키로 새지 않게 자리는 그대로 둔다.
        if (const key_search_target* const row_search { body_->key_search() }; row_search != nullptr)
        {
            key_search_target search { *row_search };
            search.on_search = [](std::u8string_view, bool) -> std::optional<std::vector<input_action>> { return std::nullopt; };
            body_->set_key_search_target(std::move(search));
        }
        set_focus_leave_action([move = config_.move_header_column](const ui_action_context&) -> std::vector<input_action> { return { move(std::u8string {}) }; });
        // 열 순서 키는 행·탭의 순서 바꾸기와 같은 길로 받는다. 앱이 쓰지 않은 키만 오고, 발행본 하나에 한 번만 낸다
        // (keyboard-reorder-design.md).
        if (config_.reorder_column != nullptr)
            body_->set_key_reorder_target(key_reorder_target {
                .axis = focus_axis::horizontal,
                .on_move = [this](const bool next) { return reorder_header_column(next); },
                .position = header_cursor_,
            });
    }

    std::optional<std::vector<input_action>> table_element::handle_key(const key_pressed_event& event) const
    {
        // 본문 목록이 쓰지 않은 키가 여기로 올라온다 (key-propagation-design.md).
        //  - ←·→는 셀 탐색이 켜졌으면 열 이동, 아니면 가로 스크롤이다. 계층 목록의 ←·→는 본문이 먼저 쓴다.
        //  - Space는 커서 행의 체크다. 본문이 Space를 실행 키로 쓰면(`rows.activate`·`activate_with`) 여기까지 오지 않는다.
        //  - F2는 커서 칸의 편집이다.
        //  - 머리글 커서의 키는 본문이 먼저 받는다 (`install_header_keys`). 칸 안 단추에서 올라온 키만 커서와 상관없이 온다.
        if (event.shortcut_modifier_down() || event.shift)
            return std::nullopt;
        if (event.key == key_code::f2)
            return start_edit();
        if (event.key == key_code::space && config_.check_column.empty() == false && config_.toggle_check != nullptr && config_.check_space == table_check_space::toggle)
        {
            const std::optional<std::size_t>& cursor { body_->cursor() };
            if (cursor.has_value() == false || *cursor >= body_->model().size() || virtual_list_item_selectable(body_->model()[*cursor]) == false)
                return std::vector<input_action> {};
            // 상자가 없는 행은 체크할 것이 없다. 키는 삼킨다 — 같은 표의 Space가 행마다 다른 일을 하지 않는다.
            if (config_.check_state_of != nullptr && config_.check_state_of(body_->model()[*cursor], *cursor) == check_state::none)
                return std::vector<input_action> {};
            return std::vector<input_action> { config_.toggle_check(body_->model()[*cursor].key) };
        }
        if (event.key != key_code::arrow_left && event.key != key_code::arrow_right)
            return std::nullopt;
        const bool forward { event.key == key_code::arrow_right };
        if (config_.move_column != nullptr)
            return move_cell(forward);
        if (config_.scroll_horizontal == nullptr)
            return std::nullopt;
        const float step { forward ? table_key_scroll_step : -table_key_scroll_step };
        const float delta { table_clamp_scroll(scroll_x_ + step, content_width_, viewport_width_) - scroll_x_ };
        // 끝에 닿았으면 키만 삼킨다 — 끝에서 →를 누를 때마다 앱 단축키가 터지지 않게 한다.
        if (delta == 0.0f)
            return std::vector<input_action> {};
        return std::vector<input_action> { config_.scroll_horizontal(delta) };
    }

    std::optional<std::vector<input_action>> table_element::step_header(const value_step step, const bool modified) const
    {
        if (header_cursor_.has_value())
        {
            // 머리글에는 고를 것이 없다. 수식 키의 걸음과 Page는 삼킨다.
            if (modified)
                return std::vector<input_action> {};
            switch (step)
            {
            case value_step::increase:
                return std::vector<input_action> { config_.move_header_column(std::u8string {}) };
            case value_step::minimum:
                return go_header(0u);
            case value_step::maximum:
                return go_header(config_.columns.size() - 1u);
            case value_step::decrease:
            case value_step::decrease_page:
            case value_step::increase_page:
                break;
            }
            return std::vector<input_action> {};
        }

        // 본문에서는 첫 행의 ↑만 가져간다. 행이 없는 표도 첫 행이다.
        if (modified || step != value_step::decrease || config_.columns.empty())
            return std::nullopt;
        // 위로 갈 행이 없으면 첫 행이다. 걸음 키를 받지 않는 본문에는 행 커서의 이동이 없으므로 어디서든 올라간다.
        if (body_->key_step() != nullptr && virtual_list_step_target(body_->model(), body_->cursor(), value_step::decrease, 1).has_value())
            return std::nullopt;
        // 들어가는 열은 셀 커서의 열이고, 없으면 창에 보이는 첫 열이다. 고정 열이 서 있으면 첫 열이 늘 보인다.
        std::optional<std::size_t> column { column_index(config_.cell_column) };
        if (column.has_value() == false && frozen_columns_ == 0u)
            for (std::size_t index = 0; index < spans_.size(); ++index)
                if (spans_[index].begin + spans_[index].width > scroll_x_)
                {
                    column = index;
                    break;
                }
        return go_header(column.value_or(0u));
    }

    std::optional<std::vector<input_action>> table_element::handle_header_key(const key_pressed_event& event) const
    {
        const std::size_t column { *header_cursor_ };
        const bool horizontal { event.key == key_code::arrow_left || event.key == key_code::arrow_right };
        const bool forward { event.key == key_code::arrow_right };
        // Enter·Space는 본문의 실행처럼 Shift를 가리지 않는다.
        if ((event.key == key_code::enter || event.key == key_code::space) && event.shortcut_modifier_down() == false)
            return sort_header_column();
        if (event.shortcut_modifier_down() || event.shift)
        {
            if (horizontal && event.alt && event.control == false && event.shift == false && event.meta == false && event.primary_shortcut_down() == false)
                return resize_header_column(forward);
            // Ctrl+Space는 보이지 않는 행 커서를 고르게 두지 않는다. 나머지 조합은 앱 단축키로 흐른다.
            // Ctrl+Shift+←·→도 흘린다. 앱이 쓰지 않으면 본문의 `key_reorder_target`이 받는다.
            if (event.key == key_code::space && event.control)
                return std::vector<input_action> {};
            return std::nullopt;
        }
        switch (event.key)
        {
        case key_code::arrow_left:
        case key_code::arrow_right:
            // 끝에서는 키만 삼킨다 (셀 커서와 같은 규약).
            if (forward ? column + 1u >= config_.columns.size() : column == 0u)
                return std::vector<input_action> {};
            return go_header(forward ? column + 1u : column - 1u);
        // 걸음 키는 본문이 받는 표에서는 `step_header`로 먼저 간다. 받지 않는 본문에서만 여기로 온다.
        case key_code::arrow_up:
            return step_header(value_step::decrease, false);
        case key_code::arrow_down:
            return step_header(value_step::increase, false);
        case key_code::home:
            return step_header(value_step::minimum, false);
        case key_code::end:
            return step_header(value_step::maximum, false);
        case key_code::page_up:
        case key_code::page_down:
        case key_code::f2:
            return std::vector<input_action> {};
        default:
            return std::nullopt;
        }
    }

    std::vector<input_action> table_element::go_header(const std::size_t column) const
    {
        std::vector<input_action> actions { config_.move_header_column(config_.columns[column].key) };
        if (column < spans_.size())
            append_reveal(actions, spans_[column], column);
        return actions;
    }

    std::vector<input_action> table_element::sort_header_column() const
    {
        const table_column& column { config_.columns[*header_cursor_] };
        if (column.sortable == false || config_.sort_request == nullptr)
            return {};
        return { config_.sort_request(column.key) };
    }

    std::vector<input_action> table_element::resize_header_column(const bool wider) const
    {
        const std::size_t index { *header_cursor_ };
        const table_column& column { config_.columns[index] };
        // 손잡이가 서는 열과 같다 (`table_header_element`).
        if (column.resizable == false || config_.resize_column == nullptr || index >= spans_.size())
            return {};
        const float width { spans_[index].width };
        const float delta { limited_resize_delta(column, width, wider ? table_key_resize_step : -table_key_resize_step, index < configured_frozen_ ? this : nullptr) };
        if (delta == 0.0f)
            return {};
        // 절대 메시지가 있으면 그것이다 — 키를 누른 채 두면 다음 frame 전에 같은 폭을 기준으로 두 번 올 수 있다.
        std::vector<input_action> actions {
            config_.resize_column_to != nullptr ? config_.resize_column_to(column.key, width + delta) : config_.resize_column(column.key, delta)
        };
        if (config_.resize_column_end != nullptr)
            actions.push_back(config_.resize_column_end(column.key));
        append_reveal(actions, { spans_[index].begin, width + delta }, index);
        return actions;
    }

    std::vector<input_action> table_element::reorder_header_column(const bool forward) const
    {
        const std::size_t index { *header_cursor_ };
        if (index >= spans_.size() || (forward ? index + 1u >= config_.columns.size() : index == 0u))
            return {};
        const std::size_t target { forward ? index + 1u : index - 1u };
        // 끌어 놓기처럼 고정 열과 흐르는 열은 서로 자리를 바꾸지 않는다 (`drop_zone`).
        const std::size_t split { lane_split(config_) };
        if ((index < split) != (target < split))
            return {};
        std::vector<input_action> actions { config_.reorder_column(config_.columns[index].key, config_.columns[target].key) };
        const float width { spans_[index].width };
        append_reveal(actions, { forward ? spans_[target].begin + spans_[target].width - width : spans_[target].begin, width }, target);
        return actions;
    }

    input_action table_element::open_header_menu(const ui_action_context& context) const
    {
        if (config_.column_menu == nullptr)
            return std::monostate {};
        // 메뉴는 머리글 칸에 선다. 칸이 창 밖이면 머리글 줄의 가운데다.
        const rect_f header { header_->bounds() };
        const rect_f cell { visible_cell_bounds(header, *header_cursor_).value_or(header) };
        ui_action_context at { context };
        at.x = cell.x + cell.width / 2.0f;
        at.y = cell.y + cell.height / 2.0f;
        return config_.column_menu(config_.columns[*header_cursor_].key, at);
    }

    void table_element::append_reveal(std::vector<input_action>& actions, const table_column_span& span, const std::size_t column) const
    {
        // 서 있는 고정 열은 흘러도 제자리라 들일 것이 없다.
        if (config_.scroll_horizontal == nullptr || column < frozen_columns_)
            return;
        if (const float delta { table_reveal_delta(span, scroll_x_, frozen_width_, viewport_width_) }; delta != 0.0f)
            actions.push_back(config_.scroll_horizontal(delta));
    }

    std::vector<key_hint> table_element::key_hints() const
    {
        // `handle_header_key`와 순서 바꾸기 역할(`install_header_keys`)이 서는 조건과 같다. 표가 받는 키만 답한다.
        std::vector<key_hint> hints {};
        if (header_cursor_.has_value() == false)
            return hints;
        if (config_.resize_column != nullptr)
        {
            hints.push_back({ { .key = key_code::arrow_left, .alt = true }, u8"resize-column" });
            hints.push_back({ { .key = key_code::arrow_right, .alt = true }, u8"resize-column" });
        }
        if (config_.reorder_column != nullptr)
        {
            hints.push_back({ { .key = key_code::arrow_left, .control = true, .shift = true }, u8"move-column" });
            hints.push_back({ { .key = key_code::arrow_right, .control = true, .shift = true }, u8"move-column" });
        }
        return hints;
    }

    std::optional<std::vector<input_action>> table_element::move_cell(const bool forward) const
    {
        const std::optional<std::size_t> current { column_index(config_.cell_column) };
        // 트리 열에 선 셀 커서는 계층 키가 먼저다 (탐색기와 같다). 갈 곳이 없을 때만 옆 열로 간다.
        if (current.has_value() && config_.tree_column.empty() == false && config_.columns[*current].key == config_.tree_column)
            if (std::optional<std::vector<input_action>> tree { body_->step_tree(forward) }; tree.has_value())
                return tree;
        if (config_.columns.empty())
            return std::nullopt;
        std::size_t target { 0 };
        if (current.has_value())
        {
            // 끝에서는 키만 삼킨다 (가로 스크롤 키와 같은 규약).
            if ((forward && *current + 1u >= config_.columns.size()) || (forward == false && *current == 0u))
                return std::vector<input_action> {};
            target = forward ? *current + 1u : *current - 1u;
        }
        std::vector<input_action> actions { config_.move_column(config_.columns[target].key) };
        // 옮긴 칸이 창 밖이면 들인다. 셀 커서는 앱 상태라 다음 frame에 선다 — 들이는 것은 지금 알고 있는 열 자리로 한다.
        if (const float delta { reveal_delta(target) }; delta != 0.0f && config_.scroll_horizontal != nullptr)
            actions.push_back(config_.scroll_horizontal(delta));
        return actions;
    }

    std::optional<std::vector<input_action>> table_element::start_edit() const
    {
        if (config_.begin_edit == nullptr)
            return std::nullopt;
        const std::optional<std::size_t>& cursor { body_->cursor() };
        if (cursor.has_value() == false || *cursor >= body_->model().size() || virtual_list_item_selectable(body_->model()[*cursor]) == false)
            return std::nullopt;
        // 셀 커서가 있으면 그 열, 없으면 첫 편집 가능 열이다.
        std::optional<std::size_t> column { column_index(config_.cell_column) };
        if (column.has_value() == false)
            for (std::size_t index = 0; index < config_.columns.size(); ++index)
                if (config_.columns[index].editable)
                {
                    column = index;
                    break;
                }
        if (column.has_value() == false || config_.columns[*column].editable == false)
            return std::nullopt;
        std::vector<input_action> actions { config_.begin_edit({ body_->model()[*cursor].key, config_.columns[*column].key }) };
        if (const float delta { reveal_delta(*column) }; delta != 0.0f && config_.scroll_horizontal != nullptr)
            actions.push_back(config_.scroll_horizontal(delta));
        return actions;
    }

    float table_element::reveal_delta(const std::size_t column) const noexcept
    {
        // 서 있는 고정 열은 흘러도 제자리라 들일 것이 없다.
        if (column >= spans_.size() || column < frozen_columns_)
            return 0.0f;
        return table_reveal_delta(spans_[column], scroll_x_, frozen_width_, viewport_width_);
    }

    float table_element::scroll_delta_to_reveal(const rect_f& target) const
    {
        // 왼쪽 끝이 경계 이상인 대상에만 답한다. 본문·행·머리글(왼쪽 끝이 표의 시작)과 고정 칸은 모두 0이다.
        // 경계와 맞춰 답하면 본문에 초점이 갈 때 -고정 폭이 나와 표가 0으로 되돌아간다.
        const float edge { bounds().x + frozen_width_ * scale_ };
        if (target.x < edge - 0.5f)
            return 0.0f;
        const table_column_span span { (target.x - bounds().x) / scale_ + scroll_x_, target.width / scale_ };
        return table_reveal_delta(span, scroll_x_, frozen_width_, viewport_width_);
    }

    std::optional<std::size_t> table_element::column_index(const std::u8string_view key) const noexcept
    {
        if (key.empty())
            return std::nullopt;
        for (std::size_t index = 0; index < config_.columns.size(); ++index)
            if (config_.columns[index].key == key)
                return index;
        return std::nullopt;
    }

    std::u8string_view table_element::cursor_key() const noexcept
    {
        // 앱이 커서를 비워 두면 본문이 고른 행이나 첫 행으로 정한다. 그 다듬은 값을 따른다.
        const std::optional<std::size_t>& cursor { body_->cursor() };
        if (cursor.has_value() == false || *cursor >= body_->model().size())
            return {};
        return body_->model()[*cursor].key;
    }

    float table_element::scroll_x() const noexcept
    {
        return scroll_x_;
    }

    float table_element::content_width() const noexcept
    {
        return content_width_;
    }

    const virtual_list_element& table_element::body() const noexcept
    {
        return *body_;
    }

    const scrollbar_element* table_element::horizontal_bar() const noexcept
    {
        return horizontal_bar_;
    }

    std::size_t table_element::frozen_columns() const noexcept
    {
        return frozen_columns_;
    }

    float table_element::frozen_width() const noexcept
    {
        return frozen_width_;
    }

    float table_element::viewport_width() const noexcept
    {
        return viewport_width_;
    }

    const table_config& table_element::config() const noexcept
    {
        return config_;
    }

    const std::vector<table_column_span>& table_element::spans() const noexcept
    {
        return spans_;
    }

    const std::function<input_action(const std::u8string& key, bool expanded)>& table_element::expand_message() const noexcept
    {
        return expand_;
    }

    void table_element::arrange(const arrange_context& context)
    {
        set_bounds(context.slot);
        const float scale { context.scale > 0.0f ? context.scale : 1.0f };
        const measure_context measure { context.measure() };
        const ui_metrics& metrics { measure.style_metrics() };
        const float header_height { std::min(scaled_control_height(metrics.controls.header_height) * scale, context.slot.height) };
        const float rows_height { context.slot.height - header_height };

        // 두 막대가 서로의 자리를 줄인다. 세로 막대가 서면 가로 창이 좁아져 열이 넘치고, 가로 막대가 서면 본문 창이
        // 낮아져 행이 넘친다. 그래서 본문을 배치하기 **전에** 둘을 함께 정한다 — 본문은 높이가 있는 첫 배치에서
        // 행을 지으므로(`virtual_list_element::arrange`) 한 번 배치해 보고 다시 배치할 수 없다.
        //  - 세로의 판정은 본문 영역이 막대를 세우는 식(`scroll_area_element::bar_takes_space`)과 같다. 어긋나면 구석이
        //    비었는데 세로 막대가 없거나, 세로 막대 밑으로 가로 막대가 지난다.
        //  - 막대가 서면 상대의 자리는 줄기만 하므로 넘치던 쪽이 다시 들어가는 일은 없다. 두 번이면 정해진다.
        //  - 판정은 공개 순수 함수(`table_scrollbars_for`)와 같은 식이다. 앱이 미리 셈한 답과 배치가 어긋나지 않는다.
        const float vertical_width { std::min(scroll_area_bar_width * scale, context.slot.width) };
        const float horizontal_full { std::min(scroll_area_bar_width * scale, rows_height) };
        const table_scrollbars bars { decide_table_scrollbars(
            { vertical_bar_, horizontal_bar_ != nullptr, config_.horizontal_bar }, config_.columns, body_->content_height(), context.slot.width, context.slot.height, scale, metrics)
        };
        const bool vertical { bars.vertical };
        const bool horizontal { bars.horizontal };
        // 비율 열은 세로 막대를 뺀 가로 창 폭을 나눠 가진다.
        resolve_columns((context.slot.width - (vertical ? vertical_width : 0.0f)) / scale, scale);
        const float horizontal_height { horizontal ? horizontal_full : 0.0f };
        // 가로 창은 본문이 실제로 글을 보이는 폭이다. 세로 막대 밑으로 들어간 열은 보이지 않으므로 창이 아니다.
        const float view_width { context.slot.width - (vertical ? vertical_width : 0.0f) };
        viewport_width_ = view_width / scale;
        scroll_x_ = table_clamp_scroll(config_.scroll_x, content_width_, viewport_width_);
        scale_ = scale;

        // 고정 열은 흐르는 창이 한 걸음(48) 이상 남을 때만 선다. 거짓이면 그 배치에서 모든 열이 흐른다 (결정 4).
        //  - 판정은 창 폭만 본다. 가로 막대는 열 폭의 합으로 정해지므로 고정과 맞물려 돌지 않는다.
        //  - 스크롤 값(`config_.scroll_x`)은 앱 상태 그대로다. 창이 넓어지면 고정이 돌아온다.
        frozen_columns_ = 0u;
        frozen_width_ = 0.0f;
        float frozen_width { table_frozen_width(config_.columns, configured_frozen_) };
        if (weighted_)
        {
            frozen_width = 0.0f;
            for (std::size_t index = 0; index < configured_frozen_ && index < spans_.size(); ++index)
                frozen_width += spans_[index].width;
        }
        if (configured_frozen_ > 0u && table_frozen_fits(frozen_width, viewport_width_))
        {
            frozen_columns_ = configured_frozen_;
            frozen_width_ = frozen_width;
        }

        // 가로 휠의 임자다. 세로 휠은 안쪽 본문이 가지고, 가로 휠은 축이 다른 본문을 지나 여기로 온다
        // (`route_wheel`의 이벤트 짝).
        if (config_.scroll_horizontal != nullptr)
        {
            scroll_source source {};
            source.axis = scroll_axis::horizontal;
            source.scale = scale;
            source.at_start = scroll_x_ <= 0.0f;
            source.at_end = scroll_x_ >= std::max(0.0f, content_width_ - viewport_width_);
            // 끌기 자동 스크롤의 왼쪽 띠가 고정 경계에 선다. 고정이 서지 않은 배치에서는 0이다.
            source.leading_inset = frozen_width_;
            // 오른쪽 띠는 세로 막대 앞, 열이 실제로 보이는 끝에 선다. 막대 폭은 물리 픽셀이라 논리로 옮겨 싣는다.
            source.trailing_inset = vertical ? vertical_width / scale : 0.0f;
            source.scroll = [scroll = config_.scroll_horizontal, current = scroll_x_, content = content_width_, viewport = viewport_width_](const float delta) {
                // 범위 밖으로 가는 몫은 잘라 낸다. 앱이 다듬지 않아도 머리글과 본문이 빈 자리로 흐르지 않는다.
                return scroll(table_clamp_scroll(current + delta, content, viewport) - current);
            };
            set_scroll_source(std::move(source));
        }

        header_->arrange(context.for_child({ context.slot.x, context.slot.y, context.slot.width, header_height }));
        // 가로 막대의 높이만큼 본문 창이 준다. 마지막 행이 막대 밑에 숨지 않는다.
        const float body_height { rows_height - horizontal_height };
        // 이름은 본문(`access_role::table`)을 지나 세로 막대까지 이어진다. 앱은 표에만 이름을 단다.
        body_->set_access_name(access_name());
        body_->set_parent_enabled(enabled());
        body_->arrange(context.for_child({ context.slot.x, context.slot.y + header_height, context.slot.width, body_height }));
        // 머리글에 커서가 선 채 본문을 누르면 초점은 본문에 그대로라 떠남이 없고, 이미 커서가 선 행이면 행 메시지도 없다.
        // 누름마다 빈 키를 함께 내 다음 키가 본문의 것이 되게 한다.
        //  - 행은 본문이 높이가 있는 첫 배치에서 한 번 짓는다. 그 뒤에 한 번만 단다.
        if (header_cursor_.has_value() && body_height > 0.0f && std::exchange(body_presses_, true) == false)
            for (const std::unique_ptr<ui_element>& part : body_->children())
                append_body_press(*part, body_->id(), [move = config_.move_header_column] { return move(std::u8string {}); });

        if (horizontal_bar_ == nullptr)
            return;
        // 넘치지 않는 배치에서는 숨긴다. 숨긴 막대는 그려지지도 눌리지도 않는다 (`scroll_area_element`의 세로 막대와 같다).
        horizontal_bar_->set_visible(horizontal);
        horizontal_bar_->set_enabled(horizontal);
        horizontal_bar_->set_parent_enabled(enabled());
        if (horizontal == false)
            return;
        horizontal_bar_->set_access_name(access_name());
        horizontal_bar_->set_metrics(content_width_, viewport_width_, scroll_x_);
        // 세로 막대의 폭만큼 짧게 세워 구석을 비운다. 두 막대의 끝이 겹치면 구석의 누름이 어느 막대의 것인지 모른다.
        horizontal_bar_->arrange(context.for_child({ context.slot.x, context.slot.y + header_height + body_height, view_width, horizontal_height }));
    }

    table_scrollbars table_scrollbars_for(const table_config& config, const float body_content_height, const float width, const float height, const float scale)
    {
        return table_scrollbars_for(config, body_content_height, width, height, scale, default_ui_style().metrics);
    }

    table_scrollbars table_scrollbars_for(const table_config& config, const float body_content_height, const float width, const float height, const float scale, const ui_metrics& metrics)
    {
        const table_scrollbar_inputs inputs {
            .vertical = config.rows.scroll != nullptr ? config.rows.bar : scrollbar_visibility::never,
            .horizontal_present = config.scroll_horizontal != nullptr && config.horizontal_bar != scrollbar_visibility::never,
            .horizontal = config.horizontal_bar,
        };
        return decide_table_scrollbars(inputs, config.columns, body_content_height, width, height, scale, metrics);
    }

    void table_element::resolve_columns(const float available, const float scale)
    {
        if (weighted_ == false)
            return;
        const std::vector<float> widths { table_column_widths(config_.columns, available, scale) };
        spans_.clear();
        float begin { 0.0f };
        for (const float width : widths)
        {
            spans_.push_back({ begin, width });
            begin += width;
        }
        // 수십 개의 열 폭을 다시 더한 미세한 오차로 가로 휠이 살아나지 않게 막대와 같은 기준을 쓴다.
        content_width_ = std::max(minimum_table_width(config_.columns), available);
    }

    void table_element::draw(draw_context& context, const interaction_snapshot& interaction) const
    {
        // 머리글에 커서가 서 있는 동안 본문은 초점이 없는 것처럼 그린다 — 행 커서와 셀 커서의 테가 머리글의 테와
        // 함께 서면 어디에 선 것인지 읽히지 않는다.
        if (header_cursor_.has_value() && interaction.focused == body_->id())
        {
            interaction_snapshot unfocused { interaction };
            unfocused.focused = {};
            for (const std::unique_ptr<ui_element>& child : children())
                if (child->visible())
                    child->draw(context, child.get() == body_ ? unfocused : interaction);
        }
        else
            draw_children(context, interaction);
        // 고정 경계선이다. 머리글과 본문을 함께 가로지르는 곳이 여기뿐이라 표가 자식 뒤에 긋는다 (결정 6).
        //  - 머리글 마지막 고정 칸의 오른쪽 선(`box.x + box.width - scale`)과 같은 x에서 본문 높이만큼 이어진다.
        //  - 흐르는 열이 없으면(레인이 없으면) 경계가 아니다.
        if (frozen_columns_ == 0u || lane_split(config_) == 0u)
            return;
        const rect_f rows { body_->bounds() };
        const float edge { bounds().x + frozen_width_ * scale_ };
        const rect_f line { edge - scale_, rows.y, scale_, rows.height };
        context.canvas.drawRect(SkRect::MakeXYWH(line.x, line.y, line.width, line.height), solid_paint(context.palette.divider));
        // 고대비의 행 채움은 highlight라 쉼의 선이 묻힌다. 채움에 덮인 구간만 짝 색으로 덧긋는다.
        //  - 짝 색이 선의 색과 같은 테마에서는 덧긋지 않는다. 반투명한 선을 두 번 겹치면 진해진다.
        if (const ui_color ink { ink_over_hover_fill(context, true, context.palette.divider) }; ink != context.palette.divider)
            draw_line_on_filled_rows(*body_, context, interaction, line, ink);
    }

    std::optional<rect_f> table_element::visible_cell_bounds(const rect_f row, const std::size_t column) const noexcept
    {
        if (column >= spans_.size())
            return std::nullopt;
        const bool frozen { column < frozen_columns() };
        const auto& span { spans_[column] };
        const float start { bounds().x + (span.begin - (frozen ? 0.0f : scroll_x_)) * scale_ };
        const float lane { bounds().x + (frozen ? 0.0f : frozen_width_) * scale_ };
        const float left { std::max({ row.x, lane, start }) };
        const float right { std::min({ row.x + row.width, bounds().x + viewport_width_ * scale_, start + span.width * scale_ }) };
        if (left >= right)
            return std::nullopt;
        return rect_f { left, row.y, right - left, row.height };
    }

    access_info table_element::accessibility() const
    {
        // 구조다. 머리글(Header)과 본문(DataGrid)이 이 자리로 올라온다.
        return {};
    }
}

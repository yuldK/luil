#include "luil/ui/virtual_list_element.h"

#include "luil/text/case_fold.h"
#include "luil/theme/ui_style.h"
#include "luil/ui/draw_primitives.h"
#include "luil/ui/text_block.h"
#include "ui/hover_ink.h"
#include "ui/palette_fallback.h"
#include "ui/tree_expander.h"
#include "ui/virtual_list_probe.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRect.h"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace luil {
    namespace {
        // 행 높이를 읽은 횟수다 (`virtual_list_height_reads_for_test`).
        thread_local std::size_t height_reads { 0 };

        // 항목 하나가 차지하는 높이다 (논리 픽셀).
        // 0은 "없음"이라 기본값으로 물러선다 (`stack_item`과 같은 규칙).
        [[nodiscard]] float item_height(const virtual_list_item& item, const float row_height) noexcept
        {
            ++height_reads;
            return item.height > 0.0f ? item.height : row_height;
        }

        // 그 항목이 키보드가 설 수 있는 자리인가.
        [[nodiscard]] bool selectable(const virtual_list_item& item) noexcept
        {
            return virtual_list_item_selectable(item);
        }

        // 항목이 아닌 줄의 역할인가 (`virtual_list_item::role`이 받는 값).
        [[nodiscard]] constexpr bool structural_item_role(const access_role role) noexcept
        {
            return role == access_role::header || role == access_role::group || role == access_role::static_text || role == access_role::separator;
        }

        // 창 `[top, top + viewport_height)`에 걸치는 행에 overscan을 더한 구간이다. `offsets`는 행의 시작점을 모델 차례로
        // 담고 마지막이 전체 높이다. 높이를 다시 읽지 않고 이분 탐색으로 찾는다.
        //  - 걸침의 판정은 `virtual_list_visible_range`와 같다 (반열린 구간, 높이 0인 행은 걸치지 않는다).
        [[nodiscard]] virtual_list_range range_within(
            const std::vector<float>& offsets, const float scroll_offset, const float viewport_height, const int overscan) noexcept
        {
            if (offsets.size() < 2u || viewport_height <= 0.0f)
                return {};
            const std::size_t count { offsets.size() - 1u };
            const float top { scroll_offset > 0.0f ? scroll_offset : 0.0f };
            // 첫 행은 아래 끝이 창 위를 넘는 것이고, 끝은 시작점이 창 아래(또는 내용 끝)에 닿는 첫 행이다.
            const auto first_bottom { std::upper_bound(offsets.begin() + 1, offsets.end(), top) };
            const std::size_t begin { static_cast<std::size_t>(first_bottom - (offsets.begin() + 1)) };
            const float bottom { std::min(top + viewport_height, offsets.back()) };
            const std::size_t end { static_cast<std::size_t>(std::lower_bound(offsets.begin(), offsets.end(), bottom) - offsets.begin()) };
            if (begin >= end)
                return {};
            const std::size_t margin { overscan > 0 ? static_cast<std::size_t>(overscan) : 0u };
            return { begin > margin ? begin - margin : 0u, end + margin < count ? end + margin : count };
        }

        // `from`에서 시작해 `direction` 방향으로 `count`칸 옮긴 활성 항목이다.
        // 끝에 닿으면 거기서 멈춘다 (돌지 않는다).
        [[nodiscard]] std::optional<std::size_t> stepped(const std::span<const virtual_list_item> items, const std::size_t from, const int direction, const int count) noexcept
        {
            std::optional<std::size_t> best {};
            std::size_t current { from };
            for (int moved = 0; moved < count; ++moved)
            {
                bool advanced { false };
                // 비활성 항목은 칸으로 세지 않는다 — 건너뛰는 것이지 멈추는 것이 아니다.
                while (true)
                {
                    if (direction < 0)
                    {
                        if (current == 0u)
                            break;
                        --current;
                    }
                    else
                    {
                        if (current + 1u >= items.size())
                            break;
                        ++current;
                    }
                    if (selectable(items[current]))
                    {
                        advanced = true;
                        break;
                    }
                }
                if (advanced == false)
                    break;
                best = current;
            }
            return best;
        }

        // 처음(또는 끝)의 활성 항목이다.
        [[nodiscard]] std::optional<std::size_t> edge_item(const std::span<const virtual_list_item> items, const bool front) noexcept
        {
            for (std::size_t step = 0; step < items.size(); ++step)
            {
                const std::size_t index { front ? step : items.size() - 1u - step };
                if (selectable(items[index]))
                    return index;
            }
            return std::nullopt;
        }

        // 행 하나다.
        //
        // 내용은 앱이 짓고 자리표·선택 표시·누름·글자 탐색 이름은 이 행이 쥔다.
        // 그 나눔이 요점이다 — 앱이 행을 통째로 만들면 앱마다 선택과 키보드를
        // 다시 짜고 그중 하나를 반드시 틀린다 (list-view-design.md).
        class virtual_row_element final : public ui_element
        {
        public:
            virtual_row_element(ui_element_id id, ui_element_id list, std::u8string key, std::u8string label, const bool enabled, const bool selected, const bool cursor,
                const access_role role, const bool entry)
                : ui_element { std::move(id) }
                , list_ { std::move(list) }
                , key_ { std::move(key) }
                , label_ { std::move(label) }
                , role_ { role }
                , selected_ { selected }
                , cursor_ { cursor }
                , entry_ { entry }
            {
                set_enabled(enabled);
                // 행은 Tab의 자리가 아니다. 자리는 목록 자신이다 — 창에 걸치지
                // 않는 행은 tree에 없으므로 자리가 될 수 없고, 걸치는 것만 자리가
                // 되면 자리의 수가 스크롤에 따라 달라진다.
                set_tab_stop(false);
                set_search_label(label_);
            }

            void set_hover_shape(const row_fill_shape shape) noexcept
            {
                hover_shape_ = shape;
            }

            void set_content(std::unique_ptr<ui_element> content)
            {
                if (content == nullptr)
                    return;
                content_ = content.get();
                add_child(std::move(content));
            }

            // 계층의 자리다. `gutter`가 참이면 내용과 글이 깊이 × 들여쓰기 + 삼각형 폭만큼 밀린다.
            void set_tree(const bool gutter, const int depth, const list_expansion expansion, std::unique_ptr<ui_element> expander)
            {
                gutter_ = gutter;
                depth_ = depth;
                expansion_ = expansion;
                if (expander == nullptr)
                    return;
                expander_ = expander.get();
                add_child(std::move(expander));
            }

            [[nodiscard]] const ui_element_id& pointer_focus_target() const noexcept override
            {
                return list_;
            }

            void arrange(const arrange_context& context) override
            {
                set_bounds(context.slot);
                const float scale { context.scale > 0.0f ? context.scale : 1.0f };
                const float expander_width { context.measure().style_metrics().controls.expander_width };
                indent_ = gutter_ ? static_cast<float>(depth_) * list_indent_step + expander_width : 0.0f;
                const float indent { indent_ * scale };
                if (content_ != nullptr)
                    content_->arrange(context.for_child({ context.slot.x + indent, context.slot.y, std::max(0.0f, context.slot.width - indent), context.slot.height }));
                if (expander_ == nullptr)
                    return;
                // 삼각형은 `list_element`의 행과 같은 자리다 (왼쪽 여백 + 깊이 × 들여쓰기).
                const float expander_x { context.slot.x + (8.0f + static_cast<float>(depth_) * list_indent_step) * scale };
                expander_->arrange(context.for_child({ expander_x, context.slot.y, expander_width * scale, context.slot.height }));
            }

            void draw(draw_context& context, const interaction_snapshot& interaction) const override
            {
                const float scale { context.scale > 0.0f ? context.scale : 1.0f };
                const rect_f box { bounds() };
                const SkRect shape { SkRect::MakeXYWH(box.x, box.y, box.width, box.height) };
                // 함께 끌리는 행과 놓을 자리다 (`list_element`와 같은 규칙). 키는 목록 안에서만 유일하므로 출발 목록까지 견준다.
                const bool dragged { interaction.drag.has_value() && interaction.drag->payload.carries(list_, key_) };
                const bool drop_here { interaction.drag.has_value() && interaction.drag->payload.suppress_drop_highlight == false && interaction.drag->hovered_drop_target == id() };

                // 놓을 자리 · 고른 행 · 눌린 행 · hover의 순서다 (`list_element`와 같은 규칙).
                // 고름은 앱 상태라 포인터 상태보다 오래가고, 놓을 자리는 지금 끄는 손이 묻는 것이라 그보다도 앞선다.
                ui_color background { 0 };
                bool fill { false };
                if (drop_here)
                {
                    background = context.palette.drop_target_background;
                    fill = true;
                }
                else if (selected_)
                {
                    // 고른 행의 모양은 `list_element`와 같은 primitive 하나다.
                    // 끌려 나간 행은 제자리에 흐리게 남는다.
                    if (dragged)
                        context.canvas.saveLayerAlphaf(&shape, 0.35f);
                    draw_row_selection(context, box);
                    if (dragged)
                        context.canvas.restore();
                }
                else if (enabled() && entry_ && interaction.pressed == id())
                {
                    background = context.palette.button_pressed_background;
                    fill = true;
                }
                else if (enabled() && entry_ && interaction.hovered == id())
                {
                    background = context.palette.button_hover_background;
                    fill = true;
                }
                if (fill)
                {
                    SkPaint paint { solid_paint(background) };
                    // 고르지 않은 행 하나를 끌어도 제자리에 흐리게 남는다 (끄는 동안 hover가 그 행에 머문다).
                    if (dragged && drop_here == false)
                        paint.setAlphaf(0.35f);
                    // 놓을 자리는 행 전체이고, hover·눌림은 목록이 고른 모양이다 (`row_fill_shape`).
                    if (drop_here)
                        context.canvas.drawRect(shape, paint);
                    else
                        draw_row_fill(context, box, paint, hover_shape_);
                }

                // 고대비의 놓을 자리 채움은 highlight라 그 위의 글, 테, 삼각형은 짝 색이다.
                const bool drop_pair { drop_fill_takes_pair(context, drop_here) };

                // 커서는 **초점이 목록에 있을 때만** 보인다.
                // 초점 테는 `ui_tree`가 목록 전체에 두르므로, 그 안의 어느 행에
                // 서 있는지는 이 표시가 말한다 — 둘 다 테면 한 화면에서
                // 구별되지 않는다 (기본 버튼의 채움과 초점 테를 가른 것과 같은 판단이다).
                if (cursor_ && interaction.focus_visible && interaction.focused == list_)
                {
                    // 초점 표시라 색은 초점 테의 것이다 (바탕과 3:1 이상). 행 전체를 칠한 채움은 테 밑까지 깔리고 고대비의
                    // 채움은 그 색과 같은 highlight라 짝 색이다. 고른 자리 모양의 채움은 테보다 안쪽이라 테가 바탕 위에 남는다.
                    //  - 놓을 자리의 채움은 언제나 행 전체다.
                    const bool under { drop_pair || (fill && drop_here == false && dragged == false && hover_shape_ == row_fill_shape::full) };
                    SkPaint outline { solid_paint(ink_over_hover_fill(context, under, focus_ring_color_of(context.palette))) };
                    outline.setStyle(SkPaint::kStroke_Style);
                    outline.setStrokeWidth(scale);
                    const float inset { scale * 0.5f };
                    context.canvas.drawRect(SkRect::MakeXYWH(box.x + inset, box.y + inset, box.width - scale, box.height - scale), outline);
                }

                // 앱이 내용을 짓지 않았으면 이름 한 줄이 기본 행이다.
                // 안쪽 여백은 `list_row_element`의 글 자리와 같은 값이라, 두 목록을
                // 나란히 놓아도 글의 왼쪽 끝이 맞는다.
                //  - 구분 줄은 가운데 가로선이고, 제목 같은 항목 아닌 줄은 보조 글 색이다.
                if (content_ == nullptr && role_ == access_role::separator)
                {
                    const float inset { 8.0f * scale };
                    const float line_y { box.y + std::floor((box.height - scale) / 2.0f) };
                    if (box.width > inset * 2.0f)
                        context.canvas.drawRect(SkRect::MakeXYWH(box.x + inset, line_y, box.width - inset * 2.0f, scale), solid_paint(context.palette.divider));
                }
                else if (content_ == nullptr)
                {
                    const SkFont font { make_text_font(context, { .size = context.metrics.body_font_size, .weight = context.metrics.font_weights.body_text }) };
                    const ui_color rest { enabled() == false ? context.palette.disabled_foreground
                            : entry_                         ? context.palette.primary_foreground
                            : context.palette.secondary_foreground
                        };
                    // 고대비의 hover 채움은 highlight라 그 위의 글은 짝 색이다. 흐린 끌림 채움은 두고 본다.
                    const bool filled { drop_pair || (fill && drop_here == false && dragged == false) };
                    const SkPaint foreground { solid_paint(ink_over_hover_fill(context, filled, rest)) };
                    const float text_left { box.x + (8.0f + indent_) * scale };
                    if (const float text_width { box.x + box.width - 8.0f * scale - text_left }; text_width > 0.0f)
                        static_cast<void>(draw_text_within(context.canvas, label_, text_left, box.y + centered_text_baseline(font, box.height), text_width, font, foreground));
                }

                if (drop_pair == false || expander_ == nullptr)
                {
                    draw_children(context, interaction);
                    return;
                }
                // 삼각형만 짝 색의 팔레트를 받는다. 앱이 지은 내용은 앱의 것이라 그대로 그린다.
                const ui_color_palette paired { paired_glyph_palette(context.palette) };
                draw_context marked { derive_draw_context(context, paired, context.scale) };
                for (const std::unique_ptr<ui_element>& child : children())
                {
                    if (child->visible())
                        child->draw(child.get() == expander_ ? marked : context, interaction);
                }
            }

            [[nodiscard]] access_info accessibility() const override
            {
                // 항목이 아닌 줄은 고름 상태를 싣지 않는다 — 실으면 SelectionItem이 서서 고를 수 있는 것처럼 읽힌다.
                access_info info { .role = role_, .name = label_ };
                if (entry_)
                    info.selected = selected_;
                // 가지만 펼침 상태가 있다. 잎에 "접힘"을 알리면 화면 읽기가 펼칠 수 있는 것처럼 말한다.
                if (expansion_ != list_expansion::none)
                    info.expanded = expansion_ == list_expansion::expanded;
                return info;
            }

        private:
            // 이 행을 담은 목록의 자리표다.
            // 커서 표시는 **그 목록에 초점이 있을 때만** 선다 — kind만 견주면 한 화면에
            // 놓인 다른 가상 목록의 커서까지 함께 그려진다 (자리표는 언제나 전부를 견준다).
            ui_element_id list_ {};
            // 항목 키다. 자리표의 owner는 목록 owner가 붙은 값이라 끌기 payload(키)와 견줄 때는 이것을 쓴다.
            std::u8string key_ {};
            std::u8string label_ {};
            access_role role_ { access_role::list_item };
            bool selected_ { false };
            bool cursor_ { false };
            // 고를 수 있는 항목 자리인가다. 제목·구분 줄은 거짓이다 (`virtual_list_item::role`).
            bool entry_ { true };
            row_fill_shape hover_shape_ { row_fill_shape::selection };
            // 앱이 지은 내용과 삼각형이다 (없으면 nullptr).
            ui_element* content_ { nullptr };
            ui_element* expander_ { nullptr };
            bool gutter_ { false };
            // 배치가 정한, 내용과 글이 밀리는 거리다 (논리 픽셀).
            float indent_ { 0.0f };
            int depth_ { 0 };
            list_expansion expansion_ { list_expansion::none };
        };

        // 지어진 행들을 모델 자리에 그대로 앉히는 레인이다.
        //
        // `stack_element`가 아니라 이것인 이유는 **비어 있는 앞뒤** 때문이다.
        // 스택은 자식을 차례로 쌓으므로 첫 자식이 언제나 맨 위에 서는데, 가상
        // 목록의 첫 자식은 3만 번째 행일 수 있다. 자리를 모델이 정하므로 레인은
        // 받은 slot의 원점에 각 행의 시작점을 더하기만 한다.
        class virtual_lane_element final : public ui_element
        {
        public:
            explicit virtual_lane_element(ui_element_id id) noexcept
                : ui_element { std::move(id) }
            {
            }

            // 격자 모드에서는 줄 안의 칸 자리(`column`/`columns`)를 함께 받는다. 한 줄에 하나면 0/1이다.
            void add_row(std::unique_ptr<ui_element> row, const virtual_list_span& span, const std::size_t column = 0, const std::size_t columns = 1)
            {
                cells_.push_back(cell { span, column, columns > 0 ? columns : 1 });
                add_child(std::move(row));
            }

            void arrange(const arrange_context& context) override
            {
                set_bounds(context.slot);
                const float scale { context.scale > 0.0f ? context.scale : 1.0f };
                const std::span<const std::unique_ptr<ui_element>> rows { children() };
                for (std::size_t index = 0; index < rows.size(); ++index)
                {
                    const cell& placed { cells_[index] };
                    // 칸의 왼쪽·오른쪽을 따로 반올림하지 않고 비율로 나눈다 — 칸 사이에 틈이나 겹침이 생기지 않는다.
                    const float left { context.slot.x + context.slot.width * static_cast<float>(placed.column) / static_cast<float>(placed.columns) };
                    const float right { context.slot.x + context.slot.width * static_cast<float>(placed.column + 1) / static_cast<float>(placed.columns) };
                    rows[index]->arrange(context.for_child({ left, context.slot.y + placed.span.begin * scale, right - left, placed.span.length * scale }));
                }
            }

            void draw(draw_context& context, const interaction_snapshot& interaction) const override
            {
                draw_children(context, interaction);
            }

        private:
            struct cell
            {
                virtual_list_span span {};
                std::size_t column { 0 };
                std::size_t columns { 1 };
            };
            std::vector<cell> cells_ {};
        };

        // 격자의 줄 수다.
        [[nodiscard]] std::size_t grid_rows(const std::size_t count, const std::size_t columns) noexcept
        {
            return columns > 0 ? (count + columns - 1) / columns : count;
        }
    }

    std::size_t virtual_list_grid_columns(const virtual_list_config& config, const float width) noexcept
    {
        if (config.minimum_column_width > 0.0f)
        {
            if (width <= 0.0f)
                return 1;
            const auto fitting { static_cast<std::size_t>(width / config.minimum_column_width) };
            return fitting > 0 ? fitting : 1;
        }
        return config.columns > 0 ? config.columns : 1;
    }

    float virtual_list_grid_offset_keeping(const float scroll_offset, const std::size_t old_columns, const float old_row_height, const std::size_t new_columns, const float new_row_height) noexcept
    {
        if (old_row_height <= 0.0f || new_row_height <= 0.0f || old_columns == 0 || new_columns == 0)
            return scroll_offset;
        // 옛 배치의 맨 위 줄 첫 항목이 새 배치에서 서는 줄의 위다. 줄 안에서 흘러간 만큼은 줄 높이의 비율로 옮긴다.
        const float top { scroll_offset > 0.0f ? scroll_offset : 0.0f };
        const auto old_row { static_cast<std::size_t>(top / old_row_height) };
        const float within { (top - static_cast<float>(old_row) * old_row_height) / old_row_height };
        const std::size_t first { old_row * old_columns };
        return (static_cast<float>(first / new_columns) + within) * new_row_height;
    }

    float virtual_list_reveal_offset(const float begin, const float length, const float scroll_offset, const float viewport_height, const virtual_list_reveal reveal) noexcept
    {
        const float end { begin + length };
        if (begin >= scroll_offset && end <= scroll_offset + viewport_height)
            return scroll_offset;
        if (reveal == virtual_list_reveal::center)
        {
            const float centered { begin + length / 2.0f - viewport_height / 2.0f };
            return centered > 0.0f ? centered : 0.0f;
        }
        return scroll_offset + luil::scroll_delta_to_reveal(begin, length, scroll_offset, viewport_height);
    }

    std::size_t virtual_list_height_reads_for_test() noexcept
    {
        return height_reads;
    }

    float virtual_list_content_height(const std::span<const virtual_list_item> items, const float row_height) noexcept
    {
        float total { 0.0f };
        for (const virtual_list_item& item : items)
            total += item_height(item, row_height);
        return total;
    }

    access_role virtual_list_item_role(const virtual_list_item& item, const access_role row_role) noexcept
    {
        return item.role.has_value() && structural_item_role(*item.role) ? *item.role : row_role;
    }

    bool virtual_list_item_is_entry(const virtual_list_item& item) noexcept
    {
        return item.role.has_value() == false || structural_item_role(*item.role) == false;
    }

    bool virtual_list_item_selectable(const virtual_list_item& item) noexcept
    {
        return item.enabled && virtual_list_item_is_entry(item);
    }

    ui_element_id virtual_list_row_id(const std::u8string_view list_owner, const std::u8string_view key)
    {
        std::u8string owner { list_owner };
        owner.push_back(u8'\u001f');
        owner.append(key);
        return { ui_element_kind::virtual_list_row, std::move(owner) };
    }

    ui_element_id virtual_list_expander_id(const std::u8string_view list_owner, const std::u8string_view key)
    {
        ui_element_id id { virtual_list_row_id(list_owner, key) };
        id.kind = ui_element_kind::virtual_list_expander;
        return id;
    }

    virtual_list_span virtual_list_row_span(const std::span<const virtual_list_item> items, const float row_height, const std::size_t index) noexcept
    {
        if (index >= items.size())
            return {};
        float begin { 0.0f };
        for (std::size_t step = 0; step < index; ++step)
            begin += item_height(items[step], row_height);
        return { begin, item_height(items[index], row_height) };
    }

    virtual_list_range virtual_list_visible_range(
        const std::span<const virtual_list_item> items, const float row_height, const float scroll_offset, const float viewport_height, const int overscan) noexcept
    {
        if (items.empty() || viewport_height <= 0.0f)
            return {};
        const float top { scroll_offset > 0.0f ? scroll_offset : 0.0f };
        const float bottom { top + viewport_height };

        // 반열린 구간이라 경계에 정확히 닿은 행은 **다음** 행의 것이다
        // (`animation_frame_at`이 장 경계에 세운 규칙과 같다). 그러지 않으면
        // 창 높이가 행 높이의 배수일 때 언제나 한 줄을 더 짓는다.
        std::size_t begin { items.size() };
        std::size_t end { 0 };
        float offset { 0.0f };
        for (std::size_t index = 0; index < items.size(); ++index)
        {
            const float height { item_height(items[index], row_height) };
            const float row_bottom { offset + height };
            // 높이가 0인 행은 어떤 창에도 걸치지 않는다 (그리는 것이 없다).
            if (height > 0.0f && row_bottom > top && offset < bottom)
            {
                if (index < begin)
                    begin = index;
                end = index + 1u;
            }
            offset = row_bottom;
            // 창 아래에서 시작하는 행부터는 걸칠 것이 없다.
            if (offset >= bottom)
                break;
        }
        if (begin >= end)
            return {};

        const std::size_t margin { overscan > 0 ? static_cast<std::size_t>(overscan) : 0u };
        begin = begin > margin ? begin - margin : 0u;
        end = end + margin < items.size() ? end + margin : items.size();
        return { begin, end };
    }

    std::optional<std::size_t> virtual_list_step_target(const std::span<const virtual_list_item> items, const std::optional<std::size_t> from, const value_step step, const int page_rows) noexcept
    {
        if (items.empty())
            return std::nullopt;
        if (step == value_step::minimum)
            return edge_item(items, true);
        if (step == value_step::maximum)
            return edge_item(items, false);

        // 서 있던 자리를 모르면 첫 활성 항목에서 시작한 것으로 본다.
        // 그러면 아직 아무 데도 서지 않은 목록에서 ↓ 한 번이 첫 항목을 집는다.
        const std::optional<std::size_t> start { from.has_value() && *from < items.size() ? from : edge_item(items, true) };
        if (start.has_value() == false)
            return std::nullopt;
        if (from.has_value() == false || *from >= items.size())
            return start;

        const int rows { page_rows > 0 ? page_rows : 1 };
        switch (step)
        {
        case value_step::decrease:
            return stepped(items, *start, -1, 1);
        case value_step::increase:
            return stepped(items, *start, 1, 1);
        case value_step::decrease_page:
            return stepped(items, *start, -1, rows);
        case value_step::increase_page:
            return stepped(items, *start, 1, rows);
        case value_step::minimum:
        case value_step::maximum:
            break;
        }
        return std::nullopt;
    }

    std::optional<std::size_t> virtual_list_search_target(
        const std::span<const virtual_list_item> items, const std::optional<std::size_t> from, const std::u8string_view query, const bool first) noexcept
    {
        if (items.empty() || query.empty())
            return std::nullopt;
        const std::size_t current { from.has_value() && *from < items.size() ? *from : 0u };
        const std::size_t start { first ? current + 1u : current };
        for (std::size_t step = 0; step < items.size(); ++step)
        {
            const std::size_t index { (start + step) % items.size() };
            const virtual_list_item& item { items[index] };
            // 대소문자는 가리지 않는다 — 묶음의 글자 찾기와 같은 규칙이다 (case-fold-design.md).
            if (selectable(item) && text::starts_with_folded(item.label, query))
                return index;
        }
        return std::nullopt;
    }

    virtual_list_element::virtual_list_element(virtual_list_config config)
        : ui_element(ui_element_id { ui_element_kind::virtual_list, config.owner })
        , config_(std::move(config))
    {
        // 목록 자신은 Tab의 자리일 뿐 누르는 자리가 아니다 (`hit_test`).
        set_hit_expandable(false);
        // 찾기 표는 element마다 한 번 짓는다. 행 짓기·선택 읽기·항목 물음이 같은 표를 쓴다.
        if (config_.multiple_selection && config_.selection_view.has_value() == false)
            selection_keys_.insert(config_.selection.begin(), config_.selection.end());
        // 격자는 칸이 모두 한 줄 높이라 줄 수로 잰다. 폭으로 열을 정하는 격자는 배치가 다시 잰다.
        if (grid())
        {
            columns_ = virtual_list_grid_columns(config_, 0.0f);
            content_height_ = static_cast<float>(grid_rows(model().size(), columns_)) * config_.row_height;
        }
        else
        {
            // 모델의 높이를 읽는 것은 여기 한 번이다. 행의 시작점을 남겨 배치·행 짓기·되살리기가 다시 더하지 않는다.
            offsets_.reserve(model().size() + 1u);
            float total { 0.0f };
            offsets_.push_back(total);
            for (const virtual_list_item& item : model())
            {
                total += item_height(item, config_.row_height);
                offsets_.push_back(total);
            }
            content_height_ = total;
        }

        // 커서는 앱이 이름 댄 항목이고, 없으면 고른 항목이며, 그것도 없으면
        // 첫 활성 항목이다. 세 단계가 한곳에 있어야 키보드·그리기·접근성이
        // 같은 행을 가리킨다.
        const std::u8string& wanted { config_.cursor.empty() ? config_.selected : config_.cursor };
        if (wanted.empty() == false)
            for (std::size_t index = 0; index < model().size(); ++index)
                if (model()[index].key == wanted)
                {
                    cursor_ = index;
                    break;
                }
        if (cursor_.has_value() == false)
            cursor_ = edge_item(model(), true);

        // 흘리기·막대·치수·휠은 영역이 한다.
        // 목록이 더하는 것은 **모델 위의 키보드**뿐이다.
        scroll_area_config area {};
        area.owner = config_.owner;
        area.content_height = content_height_;
        area.scroll_offset = config_.scroll_offset;
        area.scroll = config_.scroll;
        area.scroll_to = config_.scroll_to;
        area.bar = config_.bar;
        area.edges = config_.edges;
        // 막대는 Tab의 자리가 아니다. 목록 자신이 ↑/↓·Page·Home/End를 가진 자리라,
        // 막대까지 자리가 되면 같은 목록에 자리가 둘 선다 (`list_element`와 같은 판단).
        area.bar_tab_stop = false;
        auto scroll { std::make_unique<scroll_area_element>(std::move(area)) };
        area_ = scroll.get();
        auto lane { std::make_unique<virtual_lane_element>(ui_element_id { ui_element_kind::virtual_list_lane, config_.owner }) };
        lane_ = lane.get();
        area_->set_content(std::move(lane));
        add_child(std::move(scroll));

        // 목록이 Tab의 자리다 — 안의 행이 아니다.
        // `tab_stop`의 기본값("누를 수 있으면 자리")은 여기서 답이 될 수 없다.
        // 목록에는 누를 것이 없고, 누를 수 있는 행은 tree에서 나고 사라진다.
        set_tab_stop(moves_cursor() || config_.activate != nullptr || config_.activate_with != nullptr);

        // Space·Enter가 커서 행을 실행한다.
        //
        // controller는 초점을 가진 element의 `left_click`을 그 두 키로 실행한다
        // (`process_activation_key`). 그래서 이 액션은 **키보드의 문**이고,
        // 포인터로는 닿지 않는다 — `hit_test`가 목록 자신을 답하지 않는다.
        //  - `activate_with`가 있으면 그 문맥(어느 키였는지 — Enter·Space·보조 기술)까지 넘긴다.
        if (config_.activate != nullptr || config_.activate_with != nullptr)
            set_action(ui_trigger::left_click, [this](const ui_action_context& context) -> std::vector<input_action> {
                if (cursor_.has_value() == false || *cursor_ >= model().size() || selectable(model()[*cursor_]) == false)
                    return {};
                const std::u8string& key { model()[*cursor_].key };
                return { config_.activate_with != nullptr ? config_.activate_with(key, context) : config_.activate(key) };
            });

        // Ctrl+A와 Ctrl+Space다. 둘 다 **목록의 키**라 초점이 행 안의 부품에 있어도 그 부품이 쓰지 않으면
        // 여기까지 올라온다 (key-propagation-design.md). 쓰지 않는 키는 nullopt로 흘린다.
        //  - 계층 목록(`set_expanded`)의 ←·→도 여기다. 갈 곳이 없는 ←·→는 흘려서 감싼 표가 가로로 흐르게 한다.
        const bool selection_keys { config_.multiple_selection && (config_.select_all != nullptr || config_.toggle_at_cursor != nullptr) };
        if (selection_keys || config_.set_expanded != nullptr || (grid() && moves_cursor()))
            set_key_handler([this](const key_pressed_event& event) -> std::optional<std::vector<input_action>> {
                // Alt와 Meta는 앱 단축키라 흘린다. 주 단축키를 맡은 Meta(macOS의 Command)의 A만은 받는다 — `meta`만 보고
                // 흘리면 macOS의 Command+A가 `select_all`에 닿지 않는다. Command+화살표의 뜻은 정하지 않아 지금처럼 흘린다.
                const bool primary_meta_select_all { event.key == key_code::key_a && event.non_primary_meta_down() == false };
                if (event.alt || (event.meta && primary_meta_select_all == false))
                    return std::nullopt;
                // 격자의 ←/→는 한 칸이다. Shift는 범위, Ctrl은 커서만 옮기기다 (↑/↓와 같은 수식 키 뜻).
                if (grid() && moves_cursor() && (event.key == key_code::arrow_left || event.key == key_code::arrow_right))
                {
                    const value_step step { event.key == key_code::arrow_left ? value_step::decrease : value_step::increase };
                    const std::optional<std::size_t> target { grid_step_target(step, true) };
                    if (target.has_value() == false)
                        return std::vector<input_action> {};
                    return move_cursor(*target, { step, event.shift, event.control });
                }
                if ((event.key == key_code::arrow_left || event.key == key_code::arrow_right) && event.control == false && event.shift == false)
                    return config_.tree_keys ? step_tree(event.key == key_code::arrow_right) : std::nullopt;
                if (config_.multiple_selection == false)
                    return std::nullopt;
                if (event.key == key_code::key_a && event.primary_shortcut_down() && event.shift == false && config_.select_all != nullptr)
                    return std::vector<input_action> { config_.select_all() };
                if (event.key == key_code::space && event.control && event.shift == false && config_.toggle_at_cursor != nullptr)
                {
                    // 커서가 없거나 비활성 항목이면 삼키기만 한다 — 그 자리에서 앱 단축키가 대신 실행되면 안 된다.
                    if (cursor_.has_value() == false || *cursor_ >= model().size() || selectable(model()[*cursor_]) == false)
                        return std::vector<input_action> {};
                    return std::vector<input_action> { config_.toggle_at_cursor(model()[*cursor_].key) };
                }
                return std::nullopt;
            });

        if (moves_cursor() == false)
            return;

        // 화살표·Page·Home/End다. 묶음보다 앞에 선 경로라 감싼 묶음이 있어도
        // 목록이 먼저 가진다 (`process_step_key`가 `process_group_key`보다 앞이다).
        //  - `move_with`가 있으면 수식 키의 뜻까지 받는다. Ctrl+화살표도 이 목록의 키가 된다.
        //  - `move`만 있으면 지금처럼 걸음만 받는다 (Shift는 보이지 않고 Ctrl+화살표는 앱 단축키다).
        key_step_target steps {};
        steps.axis = focus_axis::vertical;
        const auto step_to = [this](const value_step step, const virtual_list_move_context& context) -> std::optional<std::vector<input_action>> {
            // 격자의 ↑/↓·Page는 줄 단위다. 한 줄에 하나인 목록은 지금처럼 모델 위의 걸음이다.
            const std::optional<std::size_t> target { grid() ? grid_step_target(step, false) : virtual_list_step_target(model(), cursor_, step, page_rows(step)) };
            if (target.has_value() == false)
                return std::vector<input_action> {};
            return move_cursor(*target, context);
        };
        if (config_.move_with != nullptr)
            steps.on_step_with = [step_to](const value_step step, const key_step_context& keys) { return step_to(step, { step, keys.extend, keys.keep_selection }); };
        else
            steps.on_step = [step_to](const value_step step) { return step_to(step, { step, false, false }); };
        set_key_step_target(std::move(steps));

        // 글자 탐색이다. 질의를 잇고 끊는 규칙은 controller가 쥐고, 모델에서
        // 무엇이 맞는지는 목록이 답한다.
        //  - `first`(같은 글자를 거듭 쳐 도는가)도 controller가 준다. 질의의 길이로
        //    되짚으면 UTF-8에서 한글 한 글자가 세 byte라 첫 글자부터 "이어 친 글자"가
        //    되고, 같은 글자를 거듭 쳐도 후보가 돌지 않는다.
        key_search_target search {};
        search.on_search = [this](const std::u8string_view query, const bool first) -> std::optional<std::vector<input_action>> {
            const std::optional<std::size_t> target { virtual_list_search_target(model(), cursor_, query, first) };
            if (target.has_value() == false)
                return std::nullopt;
            return move_cursor(*target, {});
        };
        set_key_search_target(std::move(search));
    }

    int virtual_list_element::page_rows(const value_step step) const noexcept
    {
        // 커서가 선 자리에서 창 하나에 들어가는 줄 수다.
        //
        // **기본 높이로 나누지 않는다.** 높이가 섞인 모델(`virtual_list_item::height`)에서
        // 그렇게 재면 200 픽셀짜리 행들이 늘어선 자리에서 Page 한 번이 다섯 화면을
        // 건너뛴다 — 화면 하나만큼 움직인다는 Page의 뜻이 지켜지지 않는다.
        // 커서에서부터 실제 높이를 더해 가며 세면 뜻이 그대로 남는다.
        //  - 배치 전에는 창을 모르므로 한 줄로 본다. 키가 멈추지는 않는다.
        if (viewport_height_ <= 0.0f || model().empty() || (step != value_step::decrease_page && step != value_step::increase_page))
            return 1;
        // 격자는 칸이 모두 한 줄 높이라 창에 드는 줄 수 그대로다.
        if (grid())
        {
            const auto rows { config_.row_height > 0.0f ? static_cast<int>(viewport_height_ / config_.row_height) : 1 };
            return rows > 0 ? rows : 1;
        }
        float used { 0.0f };
        int rows { 0 };
        std::size_t index { cursor_.value_or(0u) };
        const bool backwards { step == value_step::decrease_page };
        while (true)
        {
            // 행 시작점 사이의 거리를 센다. 위로 갈 때는 이전 행의 높이다.
            if (backwards)
            {
                if (index == 0u)
                    break;
                --index;
                used += item_height(model()[index], config_.row_height);
            }
            else
            {
                if (index + 1u >= model().size())
                    break;
                used += item_height(model()[index], config_.row_height);
                ++index;
            }
            if (used > viewport_height_)
                break;
            // stepped()도 활성 행만 이동 칸으로 센다. 높이는 모든 행이 차지한다.
            if (selectable(model()[index]))
                ++rows;
        }
        return rows > 0 ? rows : 1;
    }

    std::optional<std::vector<input_action>> virtual_list_element::step_tree(const bool forward) const
    {
        if (config_.set_expanded == nullptr || cursor_.has_value() == false || *cursor_ >= model().size())
            return std::nullopt;
        const std::size_t index { *cursor_ };
        const virtual_list_item& item { model()[index] };
        if (forward)
        {
            if (item.expansion == list_expansion::collapsed)
                return std::vector<input_action> { config_.set_expanded(item.key, true) };
            if (item.expansion != list_expansion::expanded)
                return std::nullopt;
            // 로딩 행과 비활성 가지의 손자에는 서지 않는다. 첫 활성 직계 자식이 없으면 키만 삼킨다.
            if (moves_cursor())
            {
                for (std::size_t child { index + 1u }; child < model().size() && model()[child].depth > item.depth; ++child)
                    if (model()[child].depth == item.depth + 1 && selectable(model()[child]))
                        return move_cursor(child, {});
            }
            return std::vector<input_action> {};
        }
        if (item.expansion == list_expansion::expanded)
            return std::vector<input_action> { config_.set_expanded(item.key, false) };
        // 접혔거나 잎이면 부모로 간다. 부모는 앞쪽에서 처음 만나는 더 얕은 항목이다 (평탄화의 순서).
        //  - 제목·구분 줄과 흐린 가지에는 서지 않는다 (→가 그런 자식에 서지 않는 것과 같다). 그 부모는 갈 곳이 아니다.
        if (item.depth > 0 && moves_cursor())
        {
            for (std::size_t parent = index; parent > 0u; --parent)
            {
                if (model()[parent - 1u].depth >= item.depth)
                    continue;
                if (selectable(model()[parent - 1u]) == false)
                    break;
                return move_cursor(parent - 1u, {});
            }
        }
        return std::nullopt;
    }

    bool virtual_list_element::moves_cursor() const noexcept
    {
        return config_.move != nullptr || config_.move_with != nullptr;
    }

    std::vector<input_action> virtual_list_element::move_cursor(const std::size_t index, const virtual_list_move_context& context) const
    {
        if (moves_cursor() == false || index >= model().size())
            return {};
        std::vector<input_action> actions {};
        // **이미 그 자리면 커서 메시지를 내지 않는다.** Home을 첫 항목에서 누르면
        // 옮길 것이 없는데도 앱이 깨어나 tree를 통째로 다시 짓는다 — 아래 스크롤의
        // 0 방벽과 같은 이유다. 다만 키는 여전히 목록이 가지고(빈 목록도 "삼켰다"이다),
        // **화면은 들인다** — 커서는 제자리여도 스크롤로 밀려 나가 있을 수 있다.
        //  - `move_with`는 예외다. 커서가 제자리여도 고른 것이 바뀌는 걸음(그냥·Shift)이 있으므로 낸다. 커서만
        //    옮기는 Ctrl 걸음만 제자리에서 멈춘다.
        const bool moved { cursor_.has_value() == false || *cursor_ != index };
        if (config_.move_with != nullptr)
        {
            if (moved || context.keep_selection == false || context.extend)
                actions.push_back(config_.move_with(model()[index].key, context));
        }
        else if (moved)
            actions.push_back(config_.move(model()[index].key));

        // 옮긴 자리를 함께 화면 안으로 들인다.
        //
        // **되살리기를 앱에 미루지 않는다.** `on_focus_moved`는 초점이 옮겨 갔을
        // 때 불리는데, 여기서 초점은 목록에 그대로 서 있다 — 옮겨 간 것은 앱
        // 상태인 커서뿐이라 그 계기가 아예 오지 않는다. 얼마나 흘릴지를 아는
        // 것은 모델과 창 높이를 함께 쥔 이쪽뿐이다.
        if (config_.scroll == nullptr)
            return actions;
        // 이미 보이면 메시지를 내지 않는다 — 0짜리 스크롤이 logic을 깨워 tree를
        // 통째로 다시 짓는다 (`route_reveal`의 방벽과 같은 자리).
        if (const float delta { reveal_delta(index) }; delta != 0.0f)
            actions.push_back(config_.scroll(delta));
        return actions;
    }

    float virtual_list_element::reveal_delta(const std::size_t index) const
    {
        const virtual_list_span span { span_of(index) };
        // 지금 흘러간 자리는 **다듬은 값**이다. 앱이 준 원값으로 재면 범위를 벗어난
        // 상태에서 키를 눌렀을 때 화면에 보이는 것과 다른 자리를 기준으로 삼는다.
        const float offset { area_->metrics().scroll_offset };
        // 가운데 맞춤이면 그 항목의 줄을 창 가운데에 둔다. 끝 근처는 영역이 범위 안으로 다듬는다.
        const float target { virtual_list_reveal_offset(span.begin, span.length, offset, viewport_height_, config_.reveal) };
        const float limit { std::max(0.0f, content_height_ - viewport_height_) };
        return std::min(target, limit) - offset;
    }

    bool virtual_list_element::grid() const noexcept
    {
        return config_.columns > 0 || config_.minimum_column_width > 0.0f;
    }

    std::size_t virtual_list_element::columns() const noexcept
    {
        return columns_;
    }

    virtual_list_span virtual_list_element::span_of(const std::size_t index) const noexcept
    {
        if (grid() == false)
        {
            if (index >= model().size())
                return {};
            return { offsets_[index], item_height(model()[index], config_.row_height) };
        }
        if (index >= model().size())
            return {};
        return { static_cast<float>(index / columns_) * config_.row_height, config_.row_height };
    }

    std::optional<std::size_t> virtual_list_element::grid_step_target(const value_step step, const bool sideways) const noexcept
    {
        const std::span<const virtual_list_item> items { model() };
        if (items.empty())
            return std::nullopt;
        if (step == value_step::minimum)
            return edge_item(items, true);
        if (step == value_step::maximum)
            return edge_item(items, false);
        if (cursor_.has_value() == false || *cursor_ >= items.size())
            return edge_item(items, true);

        const std::size_t index { *cursor_ };
        const std::size_t columns { columns_ > 0 ? columns_ : 1 };
        const bool backwards { step == value_step::decrease || step == value_step::decrease_page };
        const bool page { step == value_step::decrease_page || step == value_step::increase_page };
        const std::size_t count { sideways ? 1 : columns * static_cast<std::size_t>(page ? page_rows(step) : 1) };
        std::size_t target { index };
        if (backwards)
            target = index >= count ? index - count : (page ? index % columns : index);
        else if (index + count < items.size())
            target = index + count;
        // 아래 줄이 있는데 그 칸이 비었으면(마지막 줄이 덜 찼다) 마지막 항목으로 간다 — 파일 관리자와 같다.
        else if (sideways == false && index / columns + 1 < grid_rows(items.size(), columns))
            target = items.size() - 1;
        // 비활성 칸에 서지 않는다. 같은 방향으로 가장 가까운 활성 칸이고, 없으면 제자리다.
        if (selectable(items[target]) == false)
            return stepped(items, target, backwards ? -1 : 1, 1).value_or(index);
        return target;
    }

    float virtual_list_element::content_height() const noexcept
    {
        return content_height_;
    }

    const scroll_metrics& virtual_list_element::metrics() const noexcept
    {
        return area_->metrics();
    }

    const virtual_list_range& virtual_list_element::realized() const noexcept
    {
        return realized_;
    }

    std::vector<key_hint> virtual_list_element::key_hints() const
    {
        // 키 처리기(`set_key_handler`의 선택 키)와 같은 조건이다. 처리기가 받는 키만 답한다.
        std::vector<key_hint> hints {};
        if (config_.multiple_selection == false)
            return hints;
        if (config_.select_all != nullptr)
            hints.push_back({ { .key = key_code::key_a, .control = true }, u8"select-all" });
        if (config_.toggle_at_cursor != nullptr)
            hints.push_back({ { .key = key_code::space, .control = true }, u8"toggle-selection" });
        return hints;
    }

    std::optional<context_menu_target> virtual_list_element::keyboard_context_menu_target() const
    {
        if (config_.context_menu == nullptr)
            return std::nullopt;
        const rect_f view { area_ != nullptr ? area_->bounds() : bounds() };
        // 커서가 없으면 목록 자신을 답한다. 초점이 목록에 있으면 바깥의 메뉴로 새지 않고 끝나고, 행 안의 부품에 있으면
        // 목록을 지나 위로 간다 (`context_menu_target::element`).
        context_menu_target target { .x = view.x + view.width / 2.0f, .y = view.y + view.height / 2.0f };
        if (cursor_.has_value() == false || *cursor_ >= model().size())
            return target;
        target.element = virtual_list_row_id(config_.owner, model()[*cursor_].key);
        if (lane_ == nullptr)
            return target;
        for (const std::unique_ptr<ui_element>& row : lane_->children())
        {
            if (row->id() != target.element)
                continue;
            const rect_f box { row->bounds() };
            const float left { std::max(box.x, view.x) };
            const float top { std::max(box.y, view.y) };
            const float right { std::min(box.x + box.width, view.x + view.width) };
            const float bottom { std::min(box.y + box.height, view.y + view.height) };
            if (right > left && bottom > top)
            {
                target.x = (left + right) / 2.0f;
                target.y = (top + bottom) / 2.0f;
            }
            break;
        }
        return target;
    }

    const std::optional<std::size_t>& virtual_list_element::cursor() const noexcept
    {
        return cursor_;
    }

    const std::vector<virtual_list_item>& virtual_list_element::model() const noexcept
    {
        // 공유 모델이 있으면 그것이다. 모델을 읽는 자리는 전부 여기를 지난다 — 한 자리라도 `items`를 직접 읽으면
        // 공유 모델을 준 목록에서 그 자리만 빈 모델을 본다.
        return config_.shared_items != nullptr ? *config_.shared_items : config_.items;
    }

    float virtual_list_element::scroll_delta_to_reveal(const rect_f& target) const
    {
        // 커스텀 행 안의 컨트롤이 초점을 받았을 때의 되살리기다.
        // 안쪽 영역이 답한다 (그쪽이 다시 안쪽 창에 넘긴다).
        return area_->scroll_delta_to_reveal(target);
    }

    const ui_element* virtual_list_element::hit_test(const float x, const float y) const
    {
        // 자식만 본다 — 목록 자신은 답이 아니다.
        //
        // 기본 구현은 자식을 먼저 훑고 자기 bounds를 검사하는데, `activate`가 세운
        // `left_click` 때문에 목록이 `interactive()`가 되어 그 검사가 목록을 답한다.
        // 그러면 행 아래 빈 자리를 누른 것이 **커서 행의 실행**이 된다 — 누른 자리와
        // 실행된 자리가 다른, 설명할 수 없는 클릭이다. 그 액션은 키보드의 문이지
        // 포인터의 문이 아니다.
        //
        // **숨긴 목록은 답하지 않는다.** 기본 구현의 첫 줄이 그 검사인데, 자식
        // 훑기만 가져오면서 함께 빠지기 쉽다. 부모는 보이는지 묻지 않고 자식의
        // `hit_test`를 부르므로, 빠뜨리면 접힌 탭의 목록이 그려지지도 않은 채 눌린다.
        if (visible() == false)
            return nullptr;
        const std::span<const std::unique_ptr<ui_element>> parts { children() };
        for (std::size_t index = parts.size(); index > 0u; --index)
            if (const ui_element* const found { parts[index - 1u]->hit_test(x, y) }; found != nullptr)
                return found;
        return nullptr;
    }

    void virtual_list_element::arrange(const arrange_context& context)
    {
        set_bounds(context.slot);
        const float scale { context.scale > 0.0f ? context.scale : 1.0f };
        viewport_height_ = context.slot.height / scale;

        // 지을 행을 정하는 것은 **배치 시점**이다. 창 높이를 알아야 어디까지
        // 걸치는지 답할 수 있고, 창 높이는 slot이 정해져야 안다.
        //  - `arrange`가 자식을 만드는 유일한 자리다. tree는 아직 게시되지
        //    않았으므로 만드는 것이 허용된다 (`tab_bar_element`가 넘침 버튼의
        //    보임을 자기 arrange에서 정하는 것과 같은 걸음이다).
        // 행은 **높이가 있는 첫 배치**에서 한 번만 짓는다.
        //  - 자식은 tree 하나에 한 벌이라 두 번 지으면 같은 자리표가 둘 선다.
        //  - 높이가 0인 배치를 계기로 삼지 않는 이유는, 담는 쪽이 자리를 잡기
        //    전에 한 번 0으로 배치해 볼 수 있어서다. 그때 지으면 아무 행도 걸치지
        //    않아 빈 목록이 굳는다.
        if (realized_built_ == false && context.slot.height > 0.0f)
        {
            realized_built_ = true;
            // 폭으로 열을 정하는 격자는 지금 폭에서 열과 내용 높이를 다시 잰다.
            if (grid())
            {
                // 칸은 막대를 뺀 내용 폭에 선다. 막대가 서는지는 내용 높이가 정하고 그것은 열 수가 정하므로, 막대 없이
                // 세어 넘치면 막대 폭을 빼고 다시 센다 (열이 줄면 더 넘칠 뿐이라 한 번이면 된다).
                const float width { context.slot.width / scale };
                const bool bar_possible { config_.scroll != nullptr && config_.bar != scrollbar_visibility::never };
                columns_ = virtual_list_grid_columns(config_, width);
                content_height_ = static_cast<float>(grid_rows(model().size(), columns_)) * config_.row_height;
                if (bar_possible && (config_.bar == scrollbar_visibility::always || content_height_ > viewport_height_))
                {
                    columns_ = virtual_list_grid_columns(config_, width - scroll_area_bar_width);
                    content_height_ = static_cast<float>(grid_rows(model().size(), columns_)) * config_.row_height;
                }
                area_->set_content_height(content_height_);
            }
            const float offset { clamp_scroll(content_height_, viewport_height_, config_.scroll_offset) };
            if (grid())
            {
                // 걸치는 줄의 반열린 구간을 항목 구간으로 옮긴다. 줄 단위로 위아래를 더 짓는다.
                const std::size_t rows { grid_rows(model().size(), columns_) };
                if (rows > 0 && config_.row_height > 0.0f && viewport_height_ > 0.0f)
                {
                    const auto first_row { static_cast<std::size_t>(offset / config_.row_height) };
                    const auto end_row { std::min(rows, static_cast<std::size_t>(std::ceil((offset + viewport_height_) / config_.row_height))) };
                    const std::size_t margin { config_.overscan > 0 ? static_cast<std::size_t>(config_.overscan) : 0u };
                    const std::size_t begin_row { first_row > margin ? first_row - margin : 0u };
                    const std::size_t last_row { std::min(rows, end_row + margin) };
                    realized_ = { begin_row * columns_, std::min(model().size(), last_row * columns_) };
                }
                else
                    realized_ = {};
            }
            else
                realized_ = range_within(offsets_, offset, viewport_height_, config_.overscan);
            build_rows();
        }
        // 이름은 안쪽 영역을 지나 막대까지 이어진다 (`list_element`와 같은 줄).
        area_->set_access_name(access_name());
        area_->set_parent_enabled(enabled());
        area_->arrange(context.for_child(context.slot));
    }

    std::unique_ptr<ui_element> virtual_list_element::make_row(const std::size_t index, const bool selected, const bool with_content) const
    {
        const virtual_list_item& item { model()[index] };
        const bool at_cursor { cursor_.has_value() && *cursor_ == index };
        auto row { std::make_unique<virtual_row_element>(virtual_list_row_id(config_.owner, item.key), id(), item.key, item.label, item.enabled, selected, at_cursor
            , virtual_list_item_role(item, config_.row_role), virtual_list_item_is_entry(item))
        };
        row->set_hover_shape(config_.hover_shape);
        // 행과 삼각형은 목록이 조립한 부품이라 목록의 비활성을 따른다. 앱이 지은 내용에는 번지지 않는다.
        //  - 화면에 없는 행의 접근성 탐침(`access_item_probe`)도 같은 길이라 여기서 전한다.
        row->set_parent_enabled(enabled());
        if (item.tooltip.empty() == false)
            row->set_tooltip(item.tooltip);
        if ((config_.select != nullptr || config_.pick != nullptr || moves_cursor()) && selectable(item))
        {
            // 누른 행은 **고르는 것이자 커서가 서는 곳**이다.
            //
            // 커서를 함께 옮기지 않으면, 누른 다음 누른 화살표가 눌린 행이 아니라
            // 커서가 있던 옛 자리에서 출발한다 — 화면에서는 "방금 누른 곳에서
            // 한 칸"으로 보여야 하는 몸짓이 엉뚱한 데로 뛴다. 그것을 앱이 자기
            // `select` 처리에서 챙기게 두면 반드시 한 앱이 빠뜨린다.
            //  - 이미 커서가 선 행이면 커서 메시지를 내지 않는다 (`move_cursor`의
            //    방벽과 같은 이유).
            //  - **factory를 값으로 담는다.** 지역 참조를 잡으면 그 참조가 죽은 뒤에
            //    액션이 실행되고(행은 tree가 사는 동안 산다), 목록을 가리키는 `this`를
            //    잡으면 행이 목록보다 오래 살 수 없다는 사실에 기대게 된다.
            //  - `move_with`만 든 목록은 커서만 옮기는 문맥(`keep_selection`)으로 낸다. 고르기는 위의 `pick`·`select`가
            //    이미 정했다.
            row->set_action(ui_trigger::left_click,
                [key = item.key, select = config_.select, pick = config_.pick, move = at_cursor ? virtual_list_message_factory {} : config_.move,
                    move_with = at_cursor || config_.move != nullptr ? virtual_list_move_with_factory {} : config_.move_with](
                    const ui_action_context& context) -> std::vector<input_action> {
                    std::vector<input_action> actions {};
                    if (pick != nullptr)
                        actions.push_back(pick(key, context));
                    else if (select != nullptr)
                        actions.push_back(select(key));
                    if (move != nullptr)
                        actions.push_back(move(key));
                    else if (move_with != nullptr)
                        actions.push_back(move_with(key, virtual_list_move_context { std::nullopt, false, true }));
                    return actions;
                });
        }
        // 두 번 누름은 그 행의 키로 앱에 간다. 누름과 같은 까닭으로 factory를 값으로 담는다.
        if (config_.double_click != nullptr && selectable(item))
            row->set_action(ui_trigger::double_click, [key = item.key, double_click = config_.double_click](const ui_action_context&) -> std::vector<input_action> {
                return { double_click(key) };
            });
        // 가운데 누름은 그 행의 키로 앱에 간다. 고르기·커서·초점은 건드리지 않는다 (가운데 버튼의 규약).
        if (config_.middle_click != nullptr && selectable(item))
            row->set_action(ui_trigger::middle_click, [key = item.key, middle_click = config_.middle_click](const ui_action_context&) -> std::vector<input_action> {
                return { middle_click(key) };
            });
        // 우클릭은 그 행의 키와 문맥으로 앱에 간다. 누름과 같은 까닭으로 factory를 값으로 담는다.
        if (config_.context_menu != nullptr && selectable(item))
            row->set_action(ui_trigger::right_click,
                [key = item.key, context_menu = config_.context_menu](const ui_action_context& context) -> std::vector<input_action> { return { context_menu(key, context) }; });
        // 행을 끌고 행에 놓는 것은 앱의 factory다 (여러 항목을 함께 끄는 drag & drop).
        if (config_.drag != nullptr && selectable(item))
        {
            drag_source source {};
            source.make_payload = [key = item.key, list = id(), drag = config_.drag](const ui_action_context& context) {
                drag_payload payload { drag(key, context) };
                if (payload.source == ui_element_id {})
                    payload.source = context.element;
                // 출발 목록이다. 받는 쪽이 같은 키의 다른 목록 행과 가른다 (`drag_payload::carries`).
                if (payload.container == ui_element_id {})
                    payload.container = list;
                return payload;
            };
            row->set_drag_source(std::move(source));
        }
        if (config_.accepts_drop != nullptr && config_.drop != nullptr && selectable(item))
            row->set_drop_target(drop_target {
                [key = item.key, accepts = config_.accepts_drop](const drag_payload& payload) { return accepts(key, payload); },
                [key = item.key, drop = config_.drop](const drag_payload& payload, const ui_action_context& context) -> std::vector<input_action> { return { drop(key, payload, context) }; },
            });
        // 다중 선택의 더하기·빼기는 앱의 메시지다. 고르기는 행의 누름(기본 실행)이 맡는다.
        //  - 앱이 그 메시지를 주지 않았으면 `pick`의 Ctrl+누름으로 대신한다. 포인터로 하나 더 고르거나 빼는 몸짓이
        //    그것이라, 보조 기술도 같은 길을 탄다. 그냥 누름(이것 하나만)으로는 대신하지 않는다.
        //  - 이미 그 상태인 명령은 `plan_access_request`가 먼저 거르므로 Ctrl+누름의 뒤집기가 목표 상태와 어긋나지
        //    않는다 — 고르지 않은 행에만 더하기가, 고른 행에만 빼기가 온다.
        //  - 둘 다 없으면 지금처럼 무효다.
        const virtual_list_message_factory add { config_.add_to_selection };
        const virtual_list_message_factory remove { config_.remove_from_selection };
        const virtual_list_pick_factory pick { config_.pick };
        //  - 가지의 펼치기·접기도 여기서 절대 메시지(`set_expanded`)로 간다.
        const bool selection_access { config_.multiple_selection && selectable(item) && (add != nullptr || remove != nullptr || pick != nullptr) };
        const bool expand_access { config_.set_expanded != nullptr && item.expansion != list_expansion::none };
        if (selection_access || expand_access)
            row->set_access_handler([key = item.key, row_id = row->id(), add, remove, pick, selection_access,
                                        set_expanded = expand_access ? config_.set_expanded : std::function<input_action(const std::u8string&, bool)> {}](
                                        const access_request& request) -> std::optional<std::vector<input_action>> {
                if (request.command == access_command::expand || request.command == access_command::collapse)
                {
                    if (set_expanded == nullptr)
                        return std::nullopt;
                    return std::vector<input_action> { set_expanded(key, request.command == access_command::expand) };
                }
                if (selection_access == false)
                    return std::nullopt;
                const bool adding { request.command == access_command::add_to_selection };
                if (adding == false && request.command != access_command::remove_from_selection)
                    return std::nullopt;
                if (adding && add != nullptr)
                    return std::vector<input_action> { add(key) };
                if (adding == false && remove != nullptr)
                    return std::vector<input_action> { remove(key) };
                if (pick == nullptr)
                    return std::nullopt;
                // 보조 기술이 시킨 것이라 좌표는 없다.
                ui_action_context context { row_id };
                context.control = true;
                context.origin = action_origin::assistive_technology;
                context.focused = request.focused;
                return std::vector<input_action> { pick(key, context) };
            });
        // 기본 행의 글은 행이 **직접** 그린다.
        // `label_element`를 자식으로 두면 그 자식에게도 자리표가 필요한데, 항목
        // 키로 지으면 같은 키를 보여 주는 두 목록에서 겹치고(`duplicate_ids`),
        // 비워 두면 모든 행의 글이 한 자리표를 나눠 갖는다. 글 한 줄을 그리려고
        // 자리표 문제를 만들 이유가 없다 (`list_row_element`도 같은 자리에서
        // 글을 직접 그린다).
        if (with_content && config_.build_row != nullptr)
            row->set_content(config_.build_row(item, index, selected));
        // 계층의 들여쓰기와 삼각형이다. 삼각형은 내용 **뒤에** 담는다 — 내용과 겹치는 가장자리에서 삼각형이
        // hit에서 이긴다. 잎도 삼각형 자리를 비워 글이 줄을 맞춘다 (`list_element`와 같은 규칙).
        //  - `tree_gutter`를 끈 목록(표)은 자리를 두지 않고 펼침 상태만 행의 접근성에 싣는다.
        if (config_.tree_gutter && config_.set_expanded != nullptr)
        {
            std::unique_ptr<ui_element> expander {};
            if (with_content && item.expansion != list_expansion::none)
            {
                const ui_element_id expander_id { virtual_list_expander_id(config_.owner, item.key) };
                auto built { std::make_unique<tree_expander_element>(expander_id, item.key, item.expansion == list_expansion::expanded, config_.set_expanded, id()) };
                // 고른 행과 고를 수 없는 행에는 hover 채움이 서지 않는다.
                if (selected == false && virtual_list_item_selectable(item))
                    built->set_fill_row(virtual_list_row_id(config_.owner, item.key));
                built->set_parent_enabled(enabled());
                expander = std::move(built);
            }
            row->set_tree(true, item.depth, item.expansion, std::move(expander));
        }
        else
            row->set_tree(false, item.depth, item.expansion, nullptr);
        return row;
    }

    void virtual_list_element::build_rows()
    {
        auto* const lane { static_cast<virtual_lane_element*>(lane_) };
        const auto realize = [this, lane](const std::size_t index) {
            const virtual_list_item& item { model()[index] };
            const bool selected { chosen(item) };
            // 격자는 줄 안의 칸 자리를 함께 준다. 줄의 위는 색인에서 바로 나온다.
            if (grid())
                lane->add_row(make_row(index, selected, true), span_of(index), index % columns_, columns_);
            else
                lane->add_row(make_row(index, selected, true), span_of(index));
        };

        // 창에 걸치지 않아도 짓는 행이다.
        //  - 커서 행: 보조 기술이 "지금 어디에 서 있는가"를 물었을 때 답할 자리가 있어야 하고, 커스텀 행 안의
        //    컨트롤이 스크롤 한 번에 사라지지 않는다.
        //  - 고른 행: 보조 기술의 선택 읽기(`GetSelection`)와 선택 알림은 tree에 선 행만 본다. 창 밖의 고른 행이
        //    없으면 고른 것을 셋 두고 흘린 순간 하나만 골라진 목록으로 읽힌다. 창에 가까운 것부터
        //    `virtual_list_offscreen_selection_limit`개까지다 — 모두 고르기에 행이 모델만큼 지어지지 않게 한다.
        const bool outside_window_cursor { cursor_.has_value() && (*cursor_ < realized_.begin || *cursor_ >= realized_.end) };
        std::vector<std::size_t> offscreen {};
        if (outside_window_cursor)
            offscreen.push_back(*cursor_);
        if (const std::size_t total { chosen_count() }; total > 0u)
        {
            // 창 안(과 커서)에서 이미 찾은 만큼은 바깥에서 찾지 않는다. 다 찾으면 훑기를 멈춘다.
            std::size_t found { 0 };
            for (std::size_t index = realized_.begin; index < realized_.end && index < model().size(); ++index)
                if (chosen(model()[index]))
                    ++found;
            if (outside_window_cursor && chosen(model()[*cursor_]))
                ++found;
            const std::size_t wanted { std::min(virtual_list_offscreen_selection_limit, total > found ? total - found : std::size_t { 0 }) };
            // 창에서 바깥으로, 가까운 쪽부터 훑는다. 위아래가 같은 거리면 위가 먼저다.
            //  - 모두 고른 목록은 창 바로 곁에서 상한을 채우고 멈춘다. 모델 전체를 훑지 않는다.
            std::size_t above { std::min(realized_.begin, model().size()) };
            std::size_t below { std::min(std::max(realized_.end, realized_.begin), model().size()) };
            std::size_t taken { 0 };
            while (taken < wanted && (above > 0u || below < model().size()))
            {
                const std::size_t up_distance { above > 0u ? realized_.begin - (above - 1u) : std::numeric_limits<std::size_t>::max() };
                const std::size_t down_distance { below < model().size() ? below + 1u - realized_.end : std::numeric_limits<std::size_t>::max() };
                const std::size_t index { up_distance <= down_distance ? --above : below++ };
                if (outside_window_cursor && index == *cursor_)
                    continue;
                if (chosen(model()[index]))
                {
                    offscreen.push_back(index);
                    ++taken;
                }
            }
        }
        std::sort(offscreen.begin(), offscreen.end());

        // 행은 모델 차례로 짓는다 — 보조 기술이 형제를 따라 읽는 차례가 화면의 차례와 같다. 창 밖의 행은 창의 앞뒤에
        // 나뉘어 선다 (위에서 모은 것은 창의 구간과 겹치지 않는다).
        auto next_offscreen { offscreen.begin() };
        for (; next_offscreen != offscreen.end() && *next_offscreen < realized_.begin; ++next_offscreen)
            realize(*next_offscreen);
        for (std::size_t index = realized_.begin; index < realized_.end && index < model().size(); ++index)
            realize(index);
        for (; next_offscreen != offscreen.end(); ++next_offscreen)
            realize(*next_offscreen);
    }

    void virtual_list_element::draw(draw_context& context, const interaction_snapshot& interaction) const
    {
        // 목록 자체는 바탕을 칠하지 않는다.
        // 표면 색과 모서리는 담는 쪽(panel)의 몫이다 (`list_element`와 같다).
        draw_children(context, interaction);
    }

    access_info virtual_list_element::accessibility() const
    {
        access_info info { .role = config_.role, .name = access_name() };
        info.multiple_selection = config_.multiple_selection;
        // 커서가 선 항목의 이름을 목록의 "지금 값"으로 답한다.
        // 형제 순회는 지어진 행 안이라, 창 밖의 항목은 그 순회로 닿지 않는다 —
        // 그래서 지금 어디에 서 있는지는 목록 자신이 말해야 한다.
        if (cursor_.has_value() && *cursor_ < model().size())
            info.value = model()[*cursor_].label;
        return info;
    }

    const access_item_model* virtual_list_element::access_items() const noexcept
    {
        return this;
    }

    std::size_t virtual_list_element::access_item_count() const noexcept
    {
        return model().size();
    }

    ui_element_id virtual_list_element::access_item_id(const std::size_t index) const
    {
        if (index >= model().size())
            return {};
        return virtual_list_row_id(config_.owner, model()[index].key);
    }

    std::optional<std::size_t> virtual_list_element::access_item_index(const ui_element_id& id) const
    {
        // 이 목록의 행 자리표여야 한다 — owner가 `목록 owner + U+001F`로 시작한다. 나머지가 키다.
        if (id.kind != ui_element_kind::virtual_list_row || id.owner.size() <= config_.owner.size() || id.owner.starts_with(config_.owner) == false
            || id.owner[config_.owner.size()] != u8'\u001f')
            return std::nullopt;
        const std::u8string_view key { std::u8string_view { id.owner }.substr(config_.owner.size() + 1u) };
        // 모델은 키로 색인되지 않는다. 찾기 한 번이 모델 길이에 비례하지만 행을 짓지 않으므로 비교뿐이다.
        const std::vector<virtual_list_item>& items { model() };
        const auto found { std::find_if(items.begin(), items.end(), [key](const virtual_list_item& item) { return item.key == key; }) };
        if (found == items.end())
            return std::nullopt;
        return static_cast<std::size_t>(found - items.begin());
    }

    std::u8string_view virtual_list_element::access_item_name(const std::size_t index) const
    {
        if (index >= model().size())
            return {};
        return model()[index].label;
    }

    std::vector<std::size_t> virtual_list_element::access_selected_indices() const
    {
        // 행을 지을 때와 같은 술어다 (`build_rows`) — 비활성 항목은 키가 있어도 골라진 것이 아니다.
        //  - 답이 곧 고른 항목 전부라 모델을 한 번 훑는다. 묻는 것은 O(1)이라 선택 크기가 곱해지지 않는다.
        std::vector<std::size_t> selected {};
        if (chosen_count() == 0u)
            return selected;
        const std::vector<virtual_list_item>& items { model() };
        for (std::size_t index = 0; index < items.size(); ++index)
            if (chosen(items[index]))
                selected.push_back(index);
        return selected;
    }

    access_item_position virtual_list_element::access_item_position_of(const std::size_t index) const
    {
        const std::vector<virtual_list_item>& items { model() };
        if (index >= items.size())
            return {};
        // 형제는 같은 부모 아래 같은 깊이의 줄이다. 평탄화한 모델에서 부모는 앞쪽의 더 얕은 첫 줄이고, 형제 범위는
        // 다음의 더 얕은 줄 앞에서 끝난다 (`step_tree`가 부모를 찾는 것과 같은 규칙).
        //  - 항목이 아닌 줄(제목·구분 줄)은 세지 않고, 그 줄 자신은 자리가 없다 (`size` 0).
        const int depth { items[index].depth };
        access_item_position position { .depth = depth };
        if (virtual_list_item_is_entry(items[index]) == false)
            return position;
        std::size_t first { index };
        while (first > 0u && items[first - 1u].depth >= depth)
            --first;
        for (std::size_t at = first; at < items.size() && items[at].depth >= depth; ++at)
        {
            if (items[at].depth != depth || virtual_list_item_is_entry(items[at]) == false)
                continue;
            ++position.size;
            if (at <= index)
                ++position.position;
        }
        return position;
    }

    std::unique_ptr<ui_element> virtual_list_element::access_item_probe(const std::size_t index) const
    {
        if (index >= model().size())
            return nullptr;
        const virtual_list_item& item { model()[index] };
        return make_row(index, chosen(item), false);
    }

    bool virtual_list_element::chosen(const virtual_list_item& item) const
    {
        if (selectable(item) == false)
            return false;
        if (config_.selected.empty() == false && item.key == config_.selected)
            return true;
        return in_multiple_selection(item.key);
    }

    bool virtual_list_element::in_multiple_selection(const std::u8string& key) const
    {
        if (config_.multiple_selection == false)
            return false;
        if (config_.selection_view.has_value())
            return config_.selection_view->count > 0u && config_.selection_view->contains != nullptr && config_.selection_view->contains(key);
        return selection_keys_.contains(key);
    }

    std::size_t virtual_list_element::chosen_count() const
    {
        std::size_t count { selection_keys_.size() };
        if (config_.multiple_selection && config_.selection_view.has_value() && config_.selection_view->contains != nullptr)
            count = config_.selection_view->count;

        // 커서를 찾을 때 이미 확인한 누락·비활성 키를 창 밖에서 또 찾지 않는다.
        if (config_.selected.empty())
            return count;
        if (config_.cursor.empty() || config_.cursor == config_.selected)
        {
            if (cursor_.has_value() == false || model()[*cursor_].key != config_.selected || selectable(model()[*cursor_]) == false)
                return count;
        }
        // 고름 판정과 같은 합집합이다. 겹친 키를 또 세면 없는 행 하나를 찾느라 끝까지 훑는다.
        if (count >= model().size() || in_multiple_selection(config_.selected))
            return count;
        return count + 1u;
    }

    virtual_list_selection_view virtual_list_selection_of(std::shared_ptr<const std::unordered_set<std::u8string>> keys)
    {
        const std::size_t count { keys != nullptr ? keys->size() : 0u };
        return { [keys = std::move(keys)](const std::u8string& key) { return keys != nullptr && keys->contains(key); }, count };
    }

    virtual_list_selection_view virtual_list_selection_all_except(std::shared_ptr<const std::unordered_set<std::u8string>> excluded, const std::size_t total)
    {
        const std::size_t left_out { excluded != nullptr ? excluded->size() : 0u };
        return { [excluded = std::move(excluded)](const std::u8string& key) { return excluded == nullptr || excluded->contains(key) == false; },
            total > left_out ? total - left_out : 0u
        };
    }

    std::optional<std::vector<input_action>> virtual_list_element::access_realize(const std::size_t index) const
    {
        if (index >= model().size() || config_.scroll == nullptr)
            return std::nullopt;
        // 키보드 되살리기와 같은 계산이다 (`move_cursor`).
        if (const float delta { reveal_delta(index) }; delta != 0.0f)
            return std::vector<input_action> { config_.scroll(delta) };
        return std::vector<input_action> {};
    }
}

#include "luil/ui/table_element.h"

#include "luil/theme/ui_theme.h"
#include "luil/ui/accessibility.h"
#include "luil/ui/app_message.h"
#include "luil/ui/draw_primitives.h"
#include "luil/ui/panel_element.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_interaction.h"
#include "luil/ui/ui_tree.h"
#include "desktop_controls.h"
#include "raster_probe.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkRect.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace {
    using luil_test::desktop_metrics;
    using luil_test::desktop_slot;

    constexpr luil::ui_element_kind kind_cell { luil::application_element_kind(0) };

    struct sort_intent
    {
        std::u8string column {};
    };

    struct resize_intent
    {
        std::u8string column {};
        float delta { 0.0f };
    };

    struct resize_end_intent
    {
        std::u8string column {};
    };

    struct scroll_x_intent
    {
        float delta { 0.0f };
    };

    struct scroll_x_to_intent
    {
        float offset { 0.0f };
    };

    struct scroll_y_intent
    {
        float delta { 0.0f };
    };

    struct move_intent
    {
        std::u8string key {};
    };

    struct select_all_intent
    {
    };

    // 앱이 지은 머리글 내용이다. 받은 자리의 앞 20(논리)만 차지하고, 누르면 전체 선택을 청한다.
    class header_probe final : public luil::ui_element
    {
    public:
        explicit header_probe(std::u8string owner)
            : ui_element { luil::ui_element_id { kind_cell, std::move(owner) } }
        {
            set_action(luil::ui_trigger::left_click, luil::make_message_action(select_all_intent {}));
            set_tab_stop(false);
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds({ context.slot.x, context.slot.y, 20.0f * context.scale, context.slot.height });
            slot_ = context.slot;
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }

        [[nodiscard]] luil::access_info accessibility() const override
        {
            return { .role = luil::access_role::check_box, .name = u8"Select all" };
        }

        luil::rect_f slot_ {};
    };

    // 앱이 지은 칸이다. 자리표에 행과 열을 함께 담는다.
    class cell_probe final : public luil::ui_element
    {
    public:
        explicit cell_probe(std::u8string owner)
            : ui_element { luil::ui_element_id { kind_cell, std::move(owner) } }
        {
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }
    };

    [[nodiscard]] std::u8string part(const std::u8string& key)
    {
        return u8"files" + std::u8string { u8"\u001f" } + key;
    }

    [[nodiscard]] std::chrono::steady_clock::time_point at(const int milliseconds)
    {
        return std::chrono::steady_clock::time_point {} + std::chrono::milliseconds { milliseconds };
    }

    template<typename message_type>
    [[nodiscard]] const message_type* message_at(const std::vector<luil::input_action>& actions, const std::size_t index)
    {
        if (index >= actions.size())
            return nullptr;
        const auto* const message { std::get_if<luil::app_message>(&actions[index]) };
        return message != nullptr ? message->get<message_type>() : nullptr;
    }

    [[nodiscard]] std::vector<luil::table_column> make_columns()
    {
        luil::table_column name {};
        name.key = u8"name";
        name.header = u8"이름";
        name.width = 160.0f;
        name.min_width = 80.0f;
        luil::table_column author {};
        author.key = u8"author";
        author.header = u8"작성자";
        author.width = 90.0f;
        luil::table_column revision {};
        revision.key = u8"revision";
        revision.header = u8"리비전";
        revision.width = 70.0f;
        revision.align = luil::column_align::end;
        revision.sort = luil::sort_direction::descending;
        revision.sortable = false;
        return { name, author, revision };
    }

    // 열 폭의 합은 320이고 표는 200 폭이다. 스무 행(400)이 넘쳐 세로 막대(16)가 서므로 가로 창은 184다 —
    // 가로로 136만큼 흐를 수 있다.
    [[nodiscard]] luil::table_config make_config(const bool custom_cells = false)
    {
        luil::table_config config {};
        config.owner = u8"files";
        config.columns = make_columns();
        for (std::size_t index = 0; index < 20u; ++index)
        {
            luil::virtual_list_item item {};
            item.key = u8"row-" + std::u8string(1u, static_cast<char8_t>(u8'a' + index));
            item.label = item.key;
            config.rows.items.push_back(std::move(item));
        }
        config.rows.row_height = 20.0f;
        config.rows.move = [](const std::u8string& key) { return luil::make_app_action(move_intent { key }); };
        config.rows.scroll = [](const float delta) { return luil::make_app_action(scroll_y_intent { delta }); };
        config.cell_text = [](const luil::virtual_list_item& row, std::size_t, const luil::table_column& column) { return row.key + u8"." + column.key; };
        if (custom_cells)
            config.build_cell = [](const luil::virtual_list_item& row, std::size_t, const luil::table_column& column, bool) -> std::unique_ptr<luil::ui_element> {
                return std::make_unique<cell_probe>(row.key + u8"/" + column.key);
            };
        config.scroll_horizontal = [](const float delta) { return luil::make_app_action(scroll_x_intent { delta }); };
        config.sort_request = [](const std::u8string& column) { return luil::make_app_action(sort_intent { column }); };
        config.resize_column = [](const std::u8string& column, const float delta) { return luil::make_app_action(resize_intent { column, delta }); };
        config.resize_column_end = [](const std::u8string& column) { return luil::make_app_action(resize_end_intent { column }); };
        return config;
    }

    [[nodiscard]] std::shared_ptr<const luil::ui_tree> published(luil::table_config config, const float scale = 1.0f)
    {
        return std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::make_unique<luil::table_element>(std::move(config)), { 0.0f, 0.0f, 200.0f * scale, 300.0f * scale }, scale, {}, &desktop_metrics()));
    }

    constexpr luil::ui_element_kind kind_editor { luil::application_element_kind(1) };

    struct cell_intent
    {
        std::u8string verb {};
        luil::table_cell_ref cell {};
    };

    struct column_intent
    {
        std::u8string column {};
    };

    // 칸 편집기다. 앱 정책이 텍스트 칸으로 알아본다.
    class test_editor final : public luil::ui_element
    {
    public:
        explicit test_editor(std::u8string owner)
            : ui_element { luil::ui_element_id { kind_editor, std::move(owner) } }
        {
            set_action(luil::ui_trigger::left_click, [](const luil::ui_action_context&) -> std::vector<luil::input_action> { return {}; });
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }

        [[nodiscard]] std::optional<luil::text_input_snapshot> text_input() const override
        {
            return luil::text_input_snapshot { u8"row-b.name", 0u, 0u };
        }
    };

    class editor_policy final : public luil::interaction_policy
    {
    public:
        [[nodiscard]] std::optional<luil::text_input_target> text_target_of(const luil::ui_element_kind kind) const override
        {
            return kind == kind_editor ? std::optional<luil::text_input_target> { luil::text_input_target { 1 } } : std::nullopt;
        }

        [[nodiscard]] std::vector<luil::input_action> on_key(const luil::ui_tree*, const luil::key_pressed_event&, const luil::interaction_snapshot&) override
        {
            ++keys;
            return {};
        }

        int keys { 0 };
    };

    // 셀 탐색과 편집을 켠 표다. 이름·작성자 열을 편집할 수 있다.
    [[nodiscard]] luil::table_config editable_config(const std::u8string& cell_column)
    {
        luil::table_config config { make_config() };
        config.columns[0].editable = true;
        config.columns[1].editable = true;
        config.rows.cursor = u8"row-b";
        config.cell_column = cell_column;
        config.move_column = [](const std::u8string& column) { return luil::make_app_action(column_intent { column }); };
        config.begin_edit = [](const luil::table_cell_ref& cell) { return luil::make_app_action(cell_intent { u8"begin", cell }); };
        config.commit_edit = [](const luil::table_cell_ref& cell) { return luil::make_app_action(cell_intent { u8"commit", cell }); };
        config.cancel_edit = [](const luil::table_cell_ref& cell) { return luil::make_app_action(cell_intent { u8"cancel", cell }); };
        config.build_editor = [](const luil::virtual_list_item& row, std::size_t, const luil::table_column& column) -> std::unique_ptr<luil::ui_element> {
            return std::make_unique<test_editor>(row.key + u8"/" + column.key);
        };
        return config;
    }

    void focus_body(luil::interaction_controller& controller)
    {
        static_cast<void>(controller.process(luil::key_pressed_event { luil::key_code::tab, false, false, false, false, at(0) }));
        REQUIRE(controller.snapshot().focused == luil::ui_element_id { luil::ui_element_kind::virtual_list, u8"files" });
    }

    [[nodiscard]] luil::key_pressed_event press(const luil::key_code key, const int milliseconds)
    {
        return luil::key_pressed_event { key, false, false, false, false, at(milliseconds) };
    }

    [[nodiscard]] const luil::ui_element& find(const luil::ui_tree& tree, const luil::ui_element_id& id)
    {
        const luil::ui_element* const element { tree.find(id) };
        REQUIRE(element != nullptr);
        return *element;
    }

    constexpr luil::ui_color fixed_color { luil::make_ui_color(255, 0, 0) };
    constexpr luil::ui_color flowing_color { luil::make_ui_color(0, 255, 0) };

    // 누를 수 있고 이름이 있는 칸이다 (고정 구역의 hit와 접근 질의가 이 칸에 닿는지 본다).
    // 색을 주면 자리를 그 색으로 채운다 — 흐르는 칸이 고정 구역에 비치는지를 픽셀로 본다.
    class swatch_probe final : public luil::ui_element
    {
    public:
        swatch_probe(std::u8string owner, const luil::ui_color fill)
            : ui_element { luil::ui_element_id { kind_cell, owner } }
            , fill_ { fill }
        {
            set_action(luil::ui_trigger::left_click, [](const luil::ui_action_context&) -> std::vector<luil::input_action> { return {}; });
            set_access_name(std::move(owner));
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
        }

        void draw(luil::draw_context& context, const luil::interaction_snapshot&) const override
        {
            if (fill_ == 0u)
                return;
            const luil::rect_f box { bounds() };
            context.canvas.drawRect(SkRect::MakeXYWH(box.x, box.y, box.width, box.height), luil::solid_paint(fill_));
        }

    private:
        luil::ui_color fill_ { 0u };
    };

    // 열 폭의 합이 280이다. 이름이 100이라 앞 한 열을 고정하면 흐르는 열은 180이다.
    [[nodiscard]] std::vector<luil::table_column> frozen_layout_columns()
    {
        luil::table_column name {};
        name.key = u8"name";
        name.header = u8"이름";
        name.width = 100.0f;
        name.min_width = 60.0f;
        luil::table_column alpha {};
        alpha.key = u8"alpha";
        alpha.header = u8"알파";
        alpha.width = 60.0f;
        luil::table_column beta {};
        beta.key = u8"beta";
        beta.header = u8"베타";
        beta.width = 60.0f;
        luil::table_column gamma {};
        gamma.key = u8"gamma";
        gamma.header = u8"감마";
        gamma.width = 60.0f;
        gamma.align = luil::column_align::end;
        return { name, alpha, beta, gamma };
    }

    // 앞 열 `frozen`개를 고정한 표다. 표는 200 폭이고 스무 행이 넘쳐 세로 막대(16)가 서므로 가로 창은 184다 —
    // 가로로 96까지 흐르고, 고정 100을 두고도 흐르는 창이 84 남는다. 칸은 누를 수 있는 probe다.
    [[nodiscard]] luil::table_config frozen_config(const std::size_t frozen = 1u, const bool paint = false)
    {
        luil::table_config config { make_config() };
        config.columns = frozen_layout_columns();
        config.frozen_columns = frozen;
        config.build_cell = [paint](const luil::virtual_list_item& row, std::size_t, const luil::table_column& column, bool) -> std::unique_ptr<luil::ui_element> {
            const luil::ui_color fill { paint ? (column.key == u8"name" ? fixed_color : flowing_color) : 0u };
            return std::make_unique<swatch_probe>(row.key + u8"/" + column.key, fill);
        };
        return config;
    }

    struct table_view
    {
        std::shared_ptr<const luil::ui_tree> tree {};
        const luil::table_element* table { nullptr };
    };

    [[nodiscard]] table_view arrange_table(luil::table_config config, const float width = 200.0f, const float scale = 1.0f)
    {
        auto owned { std::make_unique<luil::table_element>(std::move(config)) };
        const luil::table_element* const table { owned.get() };
        return { std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(owned), { 0.0f, 0.0f, width * scale, 300.0f * scale }, scale, {}, &desktop_metrics())), table };
    }

    [[nodiscard]] std::vector<luil::ui_element_id> child_ids(const luil::ui_element& element)
    {
        std::vector<luil::ui_element_id> ids {};
        for (const std::unique_ptr<luil::ui_element>& child : element.children())
            ids.push_back(child->id());
        return ids;
    }

    // 반투명한 색을 불투명한 바탕 위에 얹은 색이다. 경계선의 divider는 알파가 있어 바탕과 섞여 그려진다.
    [[nodiscard]] luil::ui_color over(const luil::ui_color foreground, const luil::ui_color background) noexcept
    {
        const std::uint32_t alpha { foreground >> 24U };
        const auto channel = [&](const std::uint32_t shift) {
            const std::uint32_t top { (foreground >> shift) & 0xFFU };
            const std::uint32_t bottom { (background >> shift) & 0xFFU };
            return (top * alpha + bottom * (255U - alpha) + 127U) / 255U;
        };
        return 0xFF000000U | (channel(16U) << 16U) | (channel(8U) << 8U) | channel(0U);
    }

    // 반올림 오차(채널당 둘)까지는 같은 색이다.
    [[nodiscard]] bool near_color(const luil::ui_color actual, const luil::ui_color expected) noexcept
    {
        for (const std::uint32_t shift : { 0U, 8U, 16U })
        {
            const int difference { static_cast<int>((actual >> shift) & 0xFFU) - static_cast<int>((expected >> shift) & 0xFFU) };
            if (difference > 2 || difference < -2)
                return false;
        }
        return true;
    }

    // 화면 전체 픽셀의 지문이다. 두 그림이 한 픽셀도 다르지 않은지 견준다.
    [[nodiscard]] std::uint64_t fingerprint(const luil::testing::raster_frame& frame, const int width, const int height)
    {
        std::uint64_t hash { 14695981039346656037ull };
        for (int y = 0; y < height; ++y)
        {
            for (int x = 0; x < width; ++x)
            {
                hash ^= frame.pixel_at(x, y);
                hash *= 1099511628211ull;
            }
        }
        return hash;
    }

    // 머리글 칸(HeaderItem)의 이름을 보조 기술이 읽는 순서대로 모은다.
    [[nodiscard]] std::vector<std::u8string> header_item_names(const luil::ui_tree& tree)
    {
        std::vector<std::u8string> names {};
        for (const luil::ui_element* const item : tree.access_children_of(find(tree, { luil::ui_element_kind::table_header, u8"files" })))
            if (item->accessibility().role == luil::access_role::header_item)
                names.push_back(item->accessibility().name);
        return names;
    }

    // 고정 열이 있는 표의 셀 탐색과 편집이다. 칸은 글로만 그려 Tab의 자리를 만들지 않는다.
    [[nodiscard]] luil::table_config frozen_nav_config(const std::size_t frozen, const std::u8string& cell_column, const float scroll_x)
    {
        luil::table_config config { frozen_config(frozen) };
        config.build_cell = {};
        config.scroll_x = scroll_x;
        for (luil::table_column& column : config.columns)
            column.editable = true;
        config.rows.cursor = u8"row-b";
        config.cell_column = cell_column;
        config.move_column = [](const std::u8string& column) { return luil::make_app_action(column_intent { column }); };
        config.begin_edit = [](const luil::table_cell_ref& cell) { return luil::make_app_action(cell_intent { u8"begin", cell }); };
        return config;
    }
}

TEST_CASE("Column geometry is a running sum and clamps stay in range", "[ui][table]")
{
    const std::vector<luil::table_column> columns { make_columns() };
    const std::vector<luil::table_column_span> spans { luil::table_column_spans(columns) };
    REQUIRE(spans == std::vector<luil::table_column_span> { { 0.0f, 160.0f }, { 160.0f, 90.0f }, { 250.0f, 70.0f } });
    REQUIRE(luil::table_content_width(columns) == 320.0f);

    REQUIRE(luil::table_clamp_scroll(500.0f, 320.0f, 200.0f) == 120.0f);
    REQUIRE(luil::table_clamp_scroll(-10.0f, 320.0f, 200.0f) == 0.0f);
    // 내용이 창보다 좁으면 흐르지 않는다.
    REQUIRE(luil::table_clamp_scroll(30.0f, 150.0f, 200.0f) == 0.0f);

    // 이름 열은 160에서 최소 80까지 줄 수 있다.
    REQUIRE(luil::table_resize_delta(columns[0], -50.0f) == -50.0f);
    REQUIRE(luil::table_resize_delta(columns[0], -120.0f) == -80.0f);
    REQUIRE(luil::table_resize_delta(columns[0], 30.0f) == 30.0f);
}

TEST_CASE("Header cells and body cells share column boundaries at every scale", "[ui][table]")
{
    for (const float scale : { 1.0f, 1.5f, 2.0f })
    {
        luil::table_config config { make_config(true) };
        config.scroll_x = 40.0f;
        const std::shared_ptr<const luil::ui_tree> tree { published(std::move(config), scale) };
        REQUIRE(tree->duplicate_ids().empty());
        REQUIRE(tree->unarranged().empty());
        for (const std::u8string column : { u8"name", u8"author", u8"revision" })
        {
            const luil::rect_f header { find(*tree, { luil::ui_element_kind::table_header_cell, part(column) }).bounds() };
            const luil::rect_f cell { find(*tree, { kind_cell, u8"row-a/" + column }).bounds() };
            REQUIRE(header.x == cell.x);
            REQUIRE(header.width == cell.width);
        }
        // 가로 스크롤만큼 왼쪽으로 밀렸다.
        REQUIRE(find(*tree, { luil::ui_element_kind::table_header_cell, part(u8"name") }).bounds().x == -40.0f * scale);
    }
}

TEST_CASE("Table rows keep their shared model across published frames", "[ui][table][shared-items]")
{
    auto config { make_config(true) };
    const auto first { std::make_shared<const std::vector<luil::virtual_list_item>>(std::move(config.rows.items)) };
    config.rows.shared_items = first;
    const auto old { published(config) };
    auto replacement { *first };
    replacement.front().key = u8"replacement";
    config.rows.shared_items = std::make_shared<const std::vector<luil::virtual_list_item>>(std::move(replacement));
    const auto next { published(config) };
    REQUIRE(&static_cast<const luil::table_element&>(*old->root()).body().model() == first.get());
    REQUIRE(&static_cast<const luil::table_element&>(*next->root()).body().model() == config.rows.shared_items.get());
    REQUIRE(old->find({ kind_cell, u8"row-a/name" }) != nullptr);
    REQUIRE(next->find({ kind_cell, u8"replacement/name" }) != nullptr);
    REQUIRE(next->find({ kind_cell, u8"row-a/name" }) == nullptr);
}

TEST_CASE("A table clamps its horizontal scroll and only realises the visible rows", "[ui][table]")
{
    luil::table_config config { make_config() };
    config.scroll_x = 1000.0f;
    auto owned { std::make_unique<luil::table_element>(std::move(config)) };
    const luil::table_element* const table { owned.get() };
    const luil::ui_tree tree { luil::make_arranged_tree(std::move(owned), { 0.0f, 0.0f, 200.0f, 120.0f }, 1.0f) };
    REQUIRE(table->content_width() == 320.0f);
    // 가로 창은 세로 막대를 뺀 184다. 끝까지 흘리면 마지막 열의 끝이 세로 막대 앞에 선다.
    REQUIRE(table->scroll_x() == 136.0f);
    // 머리글 28과 가로 막대 16을 뺀 76 높이에 20짜리 행 넷과 overscan이다. 모델 스무 줄을 다 짓지 않는다.
    REQUIRE(table->body().realized().end - table->body().realized().begin < 10u);
}

TEST_CASE("Pressing a header asks the app to sort and keeps focus on the body", "[ui][table]")
{
    luil::interaction_controller controller {};
    controller.set_tree(published(make_config()));

    static_cast<void>(controller.process(luil::pointer_pressed_event { 100.0f, 14.0f, luil::pointer_button::left, at(0) }));
    const auto clicked { controller.process(luil::pointer_released_event { 100.0f, 14.0f, luil::pointer_button::left, at(5) }) };
    REQUIRE(message_at<sort_intent>(clicked, 0) != nullptr);
    REQUIRE(message_at<sort_intent>(clicked, 0)->column == u8"name");
    REQUIRE(controller.snapshot().focused == luil::ui_element_id { luil::ui_element_kind::virtual_list, u8"files" });

    // 정렬할 수 없는 열의 머리글은 누를 것이 없다.
    const luil::table_config config { make_config() };
    const std::shared_ptr<const luil::ui_tree> tree { published(config) };
    REQUIRE(find(*tree, { luil::ui_element_kind::table_header_cell, part(u8"revision") }).action(luil::ui_trigger::left_click) == nullptr);
}

TEST_CASE("A header cell can hold app content and still sort outside it", "[ui][table][build-header]")
{
    for (const float scale : { 1.0f, 1.5f, 2.0f })
    {
        luil::table_config config { make_config() };
        config.columns[0].sort = luil::sort_direction::ascending;
        config.build_header = [](const luil::table_column& column) -> std::unique_ptr<luil::ui_element> {
            if (column.key != u8"name")
                return nullptr;
            return std::make_unique<header_probe>(u8"select-all");
        };
        const std::shared_ptr<const luil::ui_tree> tree { published(config, scale) };
        REQUIRE(tree->duplicate_ids().empty());

        // 칸 여백 안쪽에 서고, 정렬 화살표 몫(14 + 4)만큼 좁다.
        const luil::ui_element& cell { find(*tree, { luil::ui_element_kind::table_header_cell, part(u8"name") }) };
        const auto& probe { static_cast<const header_probe&>(find(*tree, { kind_cell, u8"select-all" })) };
        REQUIRE(probe.slot_.x == cell.bounds().x + luil::table_cell_padding * scale);
        REQUIRE(probe.slot_.width == (160.0f - 2.0f * luil::table_cell_padding - 18.0f) * scale);
        REQUIRE(probe.slot_.height == cell.bounds().height);

        // 보조 기술은 머리글 칸 아래에 그 요소를 읽는다. 칸 이름은 열 이름이다.
        REQUIRE(cell.accessibility().name == u8"이름");
        const std::vector<const luil::ui_element*> children { tree->access_children_of(cell) };
        REQUIRE(children.size() == 1u);
        REQUIRE(children.front()->id() == luil::ui_element_id { kind_cell, u8"select-all" });

        luil::interaction_controller controller {};
        controller.set_tree(tree);
        // 요소 안의 누름은 그것의 동작이고 정렬을 청하지 않는다.
        const float inside { probe.bounds().x + 10.0f * scale };
        const float y { 14.0f * scale };
        static_cast<void>(controller.process(luil::pointer_pressed_event { inside, y, luil::pointer_button::left, at(0) }));
        const auto selected { controller.process(luil::pointer_released_event { inside, y, luil::pointer_button::left, at(5) }) };
        REQUIRE(message_at<select_all_intent>(selected, 0) != nullptr);
        REQUIRE(message_at<sort_intent>(selected, 0) == nullptr);
        REQUIRE(selected.size() == 1u);

        // 요소 밖 자리는 지금처럼 정렬이다.
        const float outside { 100.0f * scale };
        static_cast<void>(controller.process(luil::pointer_pressed_event { outside, y, luil::pointer_button::left, at(400) }));
        const auto sorted { controller.process(luil::pointer_released_event { outside, y, luil::pointer_button::left, at(405) }) };
        REQUIRE(message_at<sort_intent>(sorted, 0) != nullptr);
        REQUIRE(message_at<sort_intent>(sorted, 0)->column == u8"name");

        // 짓지 않은 열은 그대로다.
        REQUIRE(find(*tree, { luil::ui_element_kind::table_header_cell, part(u8"author") }).children().empty());
    }
}

TEST_CASE("Dragging a column boundary reports width changes without going below the minimum", "[ui][table]")
{
    luil::interaction_controller controller {};
    controller.set_tree(published(make_config()));

    // 이름 열의 오른쪽 경계는 x = 160이다.
    static_cast<void>(controller.process(luil::pointer_pressed_event { 160.0f, 14.0f, luil::pointer_button::left, at(0) }));
    const auto widened { controller.process(luil::pointer_moved_event { 175.0f, 14.0f, at(10) }) };
    REQUIRE(message_at<resize_intent>(widened, 0) != nullptr);
    REQUIRE(message_at<resize_intent>(widened, 0)->column == u8"name");
    REQUIRE(message_at<resize_intent>(widened, 0)->delta == 15.0f);

    // 폭은 앱 상태라 이 tree에서는 여전히 160이다. 160에서 최소 80까지만 줄 수 있다.
    const auto narrowed { controller.process(luil::pointer_moved_event { 10.0f, 14.0f, at(20) }) };
    REQUIRE(message_at<resize_intent>(narrowed, 0) != nullptr);
    REQUIRE(message_at<resize_intent>(narrowed, 0)->delta == -80.0f);

    const auto released { controller.process(luil::pointer_released_event { 10.0f, 14.0f, luil::pointer_button::left, at(30) }) };
    REQUIRE(message_at<resize_end_intent>(released, 0) != nullptr);
    REQUIRE(message_at<resize_end_intent>(released, 0)->column == u8"name");
}

TEST_CASE("A horizontal wheel scrolls the table and a vertical wheel scrolls its body", "[ui][table][wheel]")
{
    const std::shared_ptr<const luil::ui_tree> tree { published(make_config()) };
    const luil::mouse_wheel_event right { .x = 100.0f, .y = 100.0f, .delta = 120.0f, .horizontal = true };
    const auto sideways { luil::route_wheel(*tree, right, -(right.delta / 120.0f) * luil::input_wheel_scroll_step) };
    REQUIRE(message_at<scroll_x_intent>(sideways, 0) != nullptr);
    REQUIRE(message_at<scroll_x_intent>(sideways, 0)->delta == luil::input_wheel_scroll_step);

    const luil::mouse_wheel_event down { .x = 100.0f, .y = 100.0f, .delta = -120.0f };
    const auto downward { luil::route_wheel(*tree, down, -(down.delta / 120.0f) * luil::input_wheel_scroll_step) };
    REQUIRE(message_at<scroll_y_intent>(downward, 0) != nullptr);
}

TEST_CASE("Left and right scroll the table sideways once the body leaves them", "[ui][table][keys]")
{
    luil::interaction_controller controller {};
    controller.set_tree(published(make_config()));
    static_cast<void>(controller.process(luil::key_pressed_event { luil::key_code::tab, false, false, false, false, at(0) }));
    REQUIRE(controller.snapshot().focused == luil::ui_element_id { luil::ui_element_kind::virtual_list, u8"files" });

    const auto right { controller.process(luil::key_pressed_event { luil::key_code::arrow_right, false, false, false, false, at(10) }) };
    REQUIRE(message_at<scroll_x_intent>(right, 0) != nullptr);
    REQUIRE(message_at<scroll_x_intent>(right, 0)->delta == luil::table_key_scroll_step);

    // 이미 왼쪽 끝이라 ←는 키만 삼킨다.
    REQUIRE(controller.process(luil::key_pressed_event { luil::key_code::arrow_left, false, false, false, false, at(20) }).empty());

    // ↓는 여전히 본문의 것이다.
    const auto down { controller.process(luil::key_pressed_event { luil::key_code::arrow_down, false, false, false, false, at(30) }) };
    REQUIRE(message_at<move_intent>(down, 0) != nullptr);
}

TEST_CASE("Assistive technology reads a data grid with header items and data items", "[ui][table][accessibility]")
{
    luil::table_config config { make_config() };
    config.rows.selected = u8"row-b";
    const std::shared_ptr<const luil::ui_tree> tree { published(std::move(config)) };
    REQUIRE(find(*tree, { luil::ui_element_kind::table, u8"files" }).accessibility().role == luil::access_role::none);
    REQUIRE(find(*tree, { luil::ui_element_kind::table_header, u8"files" }).accessibility().role == luil::access_role::header);
    const luil::access_info header { find(*tree, { luil::ui_element_kind::table_header_cell, part(u8"author") }).accessibility() };
    REQUIRE(header.role == luil::access_role::header_item);
    REQUIRE(header.name == u8"작성자");
    REQUIRE(find(*tree, { luil::ui_element_kind::virtual_list, u8"files" }).accessibility().role == luil::access_role::table);
    const luil::access_info row { find(*tree, luil::virtual_list_row_id(u8"files", u8"row-b")).accessibility() };
    REQUIRE(row.role == luil::access_role::data_item);
    REQUIRE(row.selected == true);
}

TEST_CASE("The tree column indents its cells and holds the triangles", "[ui][table][tree]")
{
    luil::table_config config { make_config(true) };
    config.tree_column = u8"name";
    config.rows.items[0].expansion = luil::list_expansion::expanded;
    config.rows.items[1].depth = 1;
    config.rows.items[1].expansion = luil::list_expansion::collapsed;
    config.rows.items[2].depth = 2;
    config.rows.set_expanded = [](const std::u8string& key, const bool expanded) { return luil::make_app_action(sort_intent { key + (expanded ? u8"+" : u8"-") }); };
    const std::shared_ptr<const luil::ui_tree> tree { published(std::move(config)) };
    REQUIRE(tree->duplicate_ids().empty());

    // 삼각형은 트리 열 안, 깊이만큼 들여 선다. 행 앞의 가상 목록 삼각형은 서지 않는다.
    const luil::ui_element& top { find(*tree, { luil::ui_element_kind::table_expander, part(u8"row-a") }) };
    const luil::ui_element& child { find(*tree, { luil::ui_element_kind::table_expander, part(u8"row-b") }) };
    REQUIRE(top.bounds().x == luil::table_cell_padding);
    REQUIRE(child.bounds().x - top.bounds().x == luil::list_indent_step);
    REQUIRE(tree->find(luil::virtual_list_expander_id(u8"files", u8"row-a")) == nullptr);
    REQUIRE(tree->find({ luil::ui_element_kind::table_expander, part(u8"row-c") }) == nullptr);

    // 앱의 칸은 들여쓰기와 삼각형 뒤에 선다. 다른 열은 밀리지 않는다.
    const float lead { 2.0f * luil::list_indent_step + luil::list_expander_width };
    REQUIRE(find(*tree, { kind_cell, u8"row-c/name" }).bounds().x == lead);
    REQUIRE(find(*tree, { kind_cell, u8"row-c/author" }).bounds().x == 160.0f);

    // 펼침 상태는 행(DataItem)이 알린다.
    REQUIRE(find(*tree, luil::virtual_list_row_id(u8"files", u8"row-b")).accessibility().expanded == false);
}

TEST_CASE("Weighted columns share the room left by fixed columns", "[ui][table][column-weight]")
{
    const auto column = [](const float width, const float weight, const float min_width = 40.0f) {
        luil::table_column made {};
        made.width = width;
        made.weight = weight;
        made.min_width = min_width;
        return made;
    };
    const std::vector<luil::table_column> columns { column(100.0f, 0.0f), column(999.0f, 1.0f), column(999.0f, 2.0f) };
    // 고정 100을 뺀 300을 1:2로 나눈다. 비율 열의 `width`는 읽지 않는다.
    REQUIRE(luil::table_column_widths(columns, 400.0f) == std::vector<float> { 100.0f, 100.0f, 200.0f });
    // 몫이 최소 폭에 못 미치면 최소 폭에 묶이고 남은 열끼리 다시 나눈다.
    REQUIRE(luil::table_column_widths(columns, 220.0f) == std::vector<float> { 100.0f, 40.0f, 80.0f });
    // 모두 최소 폭이면 창보다 넓어 가로로 넘친다.
    REQUIRE(luil::table_column_widths(columns, 160.0f) == std::vector<float> { 100.0f, 40.0f, 40.0f });
    // 비율 열이 없으면 지금의 폭이다.
    const std::vector<luil::table_column> fixed { column(100.0f, 0.0f), column(-5.0f, 0.0f), column(30.0f, 0.0f) };
    REQUIRE(luil::table_column_widths(fixed, 1000.0f) == std::vector<float> { 100.0f, 0.0f, 30.0f });
    // 안쪽 경계는 물리 픽셀에 선다. 창 끝이 반 픽셀에 있어도 마지막 열은 그 끝과 일치한다.
    for (const float scale : { 1.0f, 1.5f, 2.0f })
    {
        const std::vector<float> widths { luil::table_column_widths(columns, 401.0f, scale) };
        float end { 0.0f };
        for (std::size_t index = 0; index < widths.size(); ++index)
        {
            end += widths[index];
            if (index > 0u && index + 1u < widths.size())
                REQUIRE(std::abs(end * scale - std::round(end * scale)) < 0.001f);
        }
        REQUIRE(end == 401.0f);
    }
}

TEST_CASE("A weighted column follows the table width in the same arrange", "[ui][table][column-weight]")
{
    for (const float scale : { 1.0f, 1.5f, 2.0f })
        for (const float width : { 400.0f, 300.0f })
        {
            luil::table_config config { make_config(true) };
            config.columns[0].weight = 1.0f;
            // 좁은 쪽은 비율 열을 고정 열로 세운다. 고정 폭도 차지한 폭이다.
            config.frozen_columns = width < 400.0f ? 1u : 0u;
            const std::shared_ptr<const luil::ui_tree> tree { std::make_shared<const luil::ui_tree>(
                luil::make_arranged_tree(std::make_unique<luil::table_element>(std::move(config)), { 0.0f, 0.0f, width * scale, 300.0f * scale }, scale))
            };
            // 스무 행이 넘쳐 세로 막대가 선다. 이름 열은 창(폭 - 16)에서 고정 열 160을 뺀 나머지다.
            const float name { width - luil::scroll_area_bar_width - 160.0f };
            const auto& table { static_cast<const luil::table_element&>(*tree->root()) };
            REQUIRE(table.spans()[0].width == name);
            REQUIRE(table.content_width() == table.viewport_width());
            REQUIRE(table.horizontal_bar()->visible() == false);
            REQUIRE(table.frozen_width() == (width < 400.0f ? name : 0.0f));
            // 머리글과 본문의 경계가 같다.
            const luil::rect_f header { find(*tree, { luil::ui_element_kind::table_header_cell, part(u8"name") }).bounds() };
            REQUIRE(header.width == name * scale);
            REQUIRE(find(*tree, { kind_cell, u8"row-a/name" }).bounds().width == name * scale);
            REQUIRE(find(*tree, { luil::ui_element_kind::table_header_cell, part(u8"author") }).bounds().x == name * scale);
            REQUIRE(find(*tree, { kind_cell, u8"row-a/author" }).bounds().x == name * scale);
            // 경계 손잡이는 차지한 폭을 알린다.
            const luil::access_info grip { find(*tree, { luil::ui_element_kind::table_column_grip, part(u8"name") }).accessibility() };
            REQUIRE(grip.range.has_value());
            REQUIRE(grip.range->value == name);
        }
}

TEST_CASE("Built cells can sit inside the same padding as the table's text", "[ui][table][tree][inset-built-cells]")
{
    for (const float scale : { 1.0f, 1.5f, 2.0f })
    {
        luil::table_config config { make_config(true) };
        config.tree_column = u8"name";
        config.check_column = u8"name";
        config.check_state_of = [](const luil::virtual_list_item&, std::size_t) { return luil::check_state::unchecked; };
        config.rows.items[2].depth = 2;
        config.columns[1].cell_padding = 4.0f;

        // 기본은 지금처럼 칸 전체다. 들여쓰기·삼각형·체크 칸 뒤에서 바로 선다.
        const float lead { 2.0f * luil::list_indent_step + luil::list_expander_width + luil::check_box_size + 8.0f };
        const std::shared_ptr<const luil::ui_tree> plain { published(config, scale) };
        REQUIRE(find(*plain, { kind_cell, u8"row-c/name" }).bounds().x == lead * scale);
        REQUIRE(find(*plain, { kind_cell, u8"row-c/author" }).bounds().x == 160.0f * scale);

        // 참이면 같은 열 글의 왼쪽(칸 + 앞 자리 + 열 여백)에 서고, 오른쪽도 여백만큼 준다.
        config.inset_built_cells = true;
        const std::shared_ptr<const luil::ui_tree> inset { published(config, scale) };
        const luil::rect_f name { find(*inset, { kind_cell, u8"row-c/name" }).bounds() };
        REQUIRE(name.x == (lead + luil::table_cell_padding) * scale);
        REQUIRE(name.width == (160.0f - lead - 2.0f * luil::table_cell_padding) * scale);
        const luil::rect_f author { find(*inset, { kind_cell, u8"row-c/author" }).bounds() };
        REQUIRE(author.x == (160.0f + 4.0f) * scale);
        REQUIRE(author.width == (90.0f - 8.0f) * scale);
        // 글이 서는 자리와 같다 (시작 정렬).
        REQUIRE(author.x == luil::table_cell_text_left(luil::column_align::start, 160.0f * scale, 90.0f * scale, 4.0f * scale, 10.0f));
        // 체크 칸과 삼각형은 그대로다.
        REQUIRE(find(*inset, { luil::ui_element_kind::check, part(u8"row-c") }).bounds() == find(*plain, { luil::ui_element_kind::check, part(u8"row-c") }).bounds());
    }
}

TEST_CASE("The check column shows each row's state and toggles without stealing focus", "[ui][table][check]")
{
    luil::table_config config { make_config() };
    config.check_column = u8"name";
    config.check_state_of = [](const luil::virtual_list_item& row, std::size_t) {
        return row.key == u8"row-a" ? luil::check_state::mixed : row.key == u8"row-b" ? luil::check_state::checked : luil::check_state::unchecked;
    };
    config.toggle_check = [](const std::u8string& row) { return luil::make_app_action(resize_end_intent { row }); };
    const std::shared_ptr<const luil::ui_tree> tree { published(config) };
    REQUIRE(tree->duplicate_ids().empty());

    const luil::ui_element& mixed { find(*tree, { luil::ui_element_kind::check, part(u8"row-a") }) };
    REQUIRE(mixed.accessibility().mixed);
    REQUIRE(mixed.accessibility().name == u8"row-a");
    REQUIRE(find(*tree, { luil::ui_element_kind::check, part(u8"row-b") }).accessibility().checked == true);
    REQUIRE(mixed.tab_stop() == false);

    luil::interaction_controller controller {};
    controller.set_tree(tree);
    const luil::rect_f box { mixed.bounds() };
    static_cast<void>(controller.process(luil::pointer_pressed_event { box.x + 10.0f, box.y + box.height / 2.0f, luil::pointer_button::left, at(0) }));
    const auto clicked { controller.process(luil::pointer_released_event { box.x + 10.0f, box.y + box.height / 2.0f, luil::pointer_button::left, at(5) }) };
    REQUIRE(message_at<resize_end_intent>(clicked, 0) != nullptr);
    REQUIRE(message_at<resize_end_intent>(clicked, 0)->column == u8"row-a");
    REQUIRE(controller.snapshot().focused == luil::ui_element_id { luil::ui_element_kind::virtual_list, u8"files" });

    // 본문이 Space를 실행 키로 쓰지 않으므로 Space는 커서 행의 체크다.
    config.rows.cursor = u8"row-c";
    controller.set_tree(published(config));
    const auto spaced { controller.process(luil::key_pressed_event { luil::key_code::space, false, false, false, false, at(20) }) };
    REQUIRE(message_at<resize_end_intent>(spaced, 0) != nullptr);
    REQUIRE(message_at<resize_end_intent>(spaced, 0)->column == u8"row-c");
}

TEST_CASE("Rows without a check box keep the slot and ignore Space", "[ui][table][check][check-none]")
{
    luil::table_config config { make_config(true) };
    config.check_column = u8"name";
    config.check_state_of = [](const luil::virtual_list_item& row, std::size_t) { return row.key == u8"row-b" ? luil::check_state::none : luil::check_state::checked; };
    config.toggle_check = [](const std::u8string& row) { return luil::make_app_action(resize_end_intent { row }); };
    config.rows.cursor = u8"row-b";
    const std::shared_ptr<const luil::ui_tree> tree { published(config) };
    REQUIRE(tree->duplicate_ids().empty());

    // 상자도 접근 항목도 없다. 칸 자리는 비어 지은 칸이 다른 행과 같은 자리에 선다.
    REQUIRE(tree->find({ luil::ui_element_kind::check, part(u8"row-b") }) == nullptr);
    REQUIRE(tree->find({ luil::ui_element_kind::check, part(u8"row-a") }) != nullptr);
    REQUIRE(find(*tree, { kind_cell, u8"row-b/name" }).bounds().x == find(*tree, { kind_cell, u8"row-a/name" }).bounds().x);
    REQUIRE(find(*tree, { kind_cell, u8"row-b/name" }).bounds().x == luil::check_box_size + 8.0f);

    // Space는 아무 일도 하지 않는다 (키는 삼킨다).
    luil::interaction_controller controller {};
    controller.set_tree(tree);
    focus_body(controller);
    REQUIRE(controller.process(press(luil::key_code::space, 10)).empty());

    // 상자가 있는 행은 지금처럼 Space가 체크다.
    config.rows.cursor = u8"row-a";
    controller.set_tree(published(config));
    const auto toggled { controller.process(press(luil::key_code::space, 20)) };
    REQUIRE(message_at<resize_end_intent>(toggled, 0) != nullptr);
    REQUIRE(message_at<resize_end_intent>(toggled, 0)->column == u8"row-a");
}

TEST_CASE("A table can leave Space to other commands and still toggle by click", "[ui][table][check][check-space]")
{
    luil::table_config config { make_config() };
    config.check_column = u8"name";
    config.check_state_of = [](const luil::virtual_list_item&, std::size_t) { return luil::check_state::unchecked; };
    config.toggle_check = [](const std::u8string& row) { return luil::make_app_action(resize_end_intent { row }); };
    config.check_space = luil::table_check_space::ignore;
    config.rows.cursor = u8"row-c";
    const std::shared_ptr<const luil::ui_tree> tree { published(config) };

    luil::interaction_controller controller {};
    controller.set_tree(tree);
    focus_body(controller);
    // 표가 Space를 쓰지 않는다. 위(앱 단축키)로 흐른다.
    const auto spaced { controller.process(press(luil::key_code::space, 10)) };
    REQUIRE(message_at<resize_end_intent>(spaced, 0) == nullptr);

    // 상자 클릭은 지금처럼 체크다.
    const luil::rect_f box { find(*tree, { luil::ui_element_kind::check, part(u8"row-c") }).bounds() };
    static_cast<void>(controller.process(luil::pointer_pressed_event { box.x + 10.0f, box.y + box.height / 2.0f, luil::pointer_button::left, at(20) }));
    const auto clicked { controller.process(luil::pointer_released_event { box.x + 10.0f, box.y + box.height / 2.0f, luil::pointer_button::left, at(25) }) };
    REQUIRE(message_at<resize_end_intent>(clicked, 0) != nullptr);
    REQUIRE(message_at<resize_end_intent>(clicked, 0)->column == u8"row-c");
}

TEST_CASE("With cell navigation left and right move the cell cursor and reveal it", "[ui][table][cells]")
{
    luil::interaction_controller controller {};
    controller.set_tree(published(editable_config(u8"author")));
    focus_body(controller);

    const auto right { controller.process(press(luil::key_code::arrow_right, 10)) };
    REQUIRE(message_at<column_intent>(right, 0) != nullptr);
    REQUIRE(message_at<column_intent>(right, 0)->column == u8"revision");
    // 리비전 열(250~320)은 창(세로 막대를 뺀 0~184) 밖이라 끝을 맞춰 들인다.
    REQUIRE(message_at<scroll_x_intent>(right, 1) != nullptr);
    REQUIRE(message_at<scroll_x_intent>(right, 1)->delta == 136.0f);

    const auto left { controller.process(press(luil::key_code::arrow_left, 20)) };
    REQUIRE(message_at<column_intent>(left, 0) != nullptr);
    REQUIRE(message_at<column_intent>(left, 0)->column == u8"name");
    // 이미 보이는 열은 흘리지 않는다.
    REQUIRE(left.size() == 1u);

    // 끝 열에서 →는 키만 삼킨다.
    controller.set_tree(published(editable_config(u8"revision")));
    REQUIRE(controller.process(press(luil::key_code::arrow_right, 30)).empty());
}

TEST_CASE("A cell cursor in the tree column walks the hierarchy before it leaves the column", "[ui][table][cells][tree]")
{
    luil::table_config config { editable_config(u8"name") };
    config.tree_column = u8"name";
    config.rows.items[1].expansion = luil::list_expansion::expanded;
    config.rows.set_expanded = [](const std::u8string& key, const bool expanded) { return luil::make_app_action(cell_intent { expanded ? u8"expand" : u8"collapse", { key, {} } }); };
    luil::interaction_controller controller {};
    controller.set_tree(published(std::move(config)));
    focus_body(controller);

    const auto collapsed { controller.process(press(luil::key_code::arrow_left, 10)) };
    REQUIRE(message_at<cell_intent>(collapsed, 0) != nullptr);
    REQUIRE(message_at<cell_intent>(collapsed, 0)->verb == u8"collapse");
    // 펼친 가지 위의 →는 첫 자식으로 가려 하지만 자식이 없어 키만 삼킨다 (계층 키가 이긴다).
    REQUIRE(controller.process(press(luil::key_code::arrow_right, 20)).empty());
}

TEST_CASE("F2 starts editing an editable cell and nothing else", "[ui][table][edit]")
{
    editor_policy policy {};
    luil::interaction_controller controller { &policy };
    controller.set_tree(published(editable_config(u8"author")));
    focus_body(controller);
    const auto started { controller.process(press(luil::key_code::f2, 10)) };
    REQUIRE(message_at<cell_intent>(started, 0) != nullptr);
    REQUIRE(message_at<cell_intent>(started, 0)->verb == u8"begin");
    REQUIRE(message_at<cell_intent>(started, 0)->cell == luil::table_cell_ref { u8"row-b", u8"author" });

    // 편집할 수 없는 열에서 F2는 앱으로 흐른다.
    controller.set_tree(published(editable_config(u8"revision")));
    static_cast<void>(controller.process(press(luil::key_code::f2, 20)));
    REQUIRE(policy.keys == 1);
}

TEST_CASE("An editor takes focus, commits on Enter, cancels on Escape and hands focus back", "[ui][table][edit]")
{
    editor_policy policy {};
    luil::interaction_controller controller { &policy };
    controller.set_tree(published(editable_config(u8"name")));
    focus_body(controller);

    luil::table_config editing { editable_config(u8"name") };
    editing.editing = luil::table_cell_ref { u8"row-b", u8"name" };
    const std::shared_ptr<const luil::ui_tree> with_editor { published(editing) };
    REQUIRE(with_editor->duplicate_ids().empty());
    controller.set_tree(with_editor);
    REQUIRE(controller.snapshot().focused == luil::ui_element_id { kind_editor, u8"row-b/name" });
    REQUIRE(controller.snapshot().focused_input == luil::ui_element_id { kind_editor, u8"row-b/name" });
    // 편집기는 그 칸 자리에 선다.
    REQUIRE(find(*with_editor, { kind_editor, u8"row-b/name" }).bounds().x == 0.0f);
    // 편집기는 초점만 가둔다. 편집 전에 읽히던 것은 접근 tree에 그대로 있다.
    const std::shared_ptr<const luil::ui_tree> without_editor { published(editable_config(u8"name")) };
    const luil::access_snapshot readable { luil::make_access_snapshot(*without_editor) };
    REQUIRE(readable.entries.empty() == false);
    for (const luil::access_snapshot_entry& entry : readable.entries)
    {
        CAPTURE(std::string { entry.id.owner.begin(), entry.id.owner.end() });
        REQUIRE(with_editor->access_contains(entry.id));
    }

    const auto committed { controller.process(press(luil::key_code::enter, 10)) };
    REQUIRE(message_at<cell_intent>(committed, 0) != nullptr);
    REQUIRE(message_at<cell_intent>(committed, 0)->verb == u8"commit");
    REQUIRE(message_at<cell_intent>(committed, 0)->cell == luil::table_cell_ref { u8"row-b", u8"name" });

    const auto cancelled { controller.process(press(luil::key_code::escape, 20)) };
    REQUIRE(cancelled.size() == 1u);
    REQUIRE(message_at<cell_intent>(cancelled, 0) != nullptr);
    REQUIRE(message_at<cell_intent>(cancelled, 0)->verb == u8"cancel");

    // 앱이 편집을 끝내면 편집기가 사라지고 초점이 본문으로 돌아온다.
    controller.set_tree(published(editable_config(u8"name")));
    REQUIRE(controller.snapshot().focused == luil::ui_element_id { luil::ui_element_kind::virtual_list, u8"files" });
    REQUIRE(policy.keys == 0);
}

TEST_CASE("Dragging a header onto another asks the app to reorder the columns", "[ui][table][columns]")
{
    luil::table_config config { make_config() };
    config.reorder_column = [](const std::u8string& moved, const std::u8string& target) { return luil::make_app_action(resize_intent { moved + u8">" + target, 0.0f }); };
    config.column_menu = [](const std::u8string& column, const luil::ui_action_context&) { return luil::make_app_action(column_intent { column }); };
    const std::shared_ptr<const luil::ui_tree> tree { published(std::move(config)) };
    const luil::ui_element& name { find(*tree, { luil::ui_element_kind::table_header_cell, part(u8"name") }) };
    const luil::ui_element& author { find(*tree, { luil::ui_element_kind::table_header_cell, part(u8"author") }) };

    REQUIRE(author.drag() != nullptr);
    const luil::drag_payload payload { author.drag()->make_payload({ author.id(), 170.0f, 10.0f }) };
    REQUIRE(payload.dragged_owner == u8"author");
    REQUIRE(payload.grab_offset_x == 10.0f);
    // 자기 자리에는 놓지 않는다. 다른 표의 머리글 칸은 받지 않는다.
    REQUIRE(author.drop()->accepts(payload) == false);
    REQUIRE(name.drop()->accepts(payload));
    luil::drag_payload foreign { payload };
    foreign.container.owner = u8"other";
    REQUIRE(name.drop()->accepts(foreign) == false);
    const auto dropped { name.drop()->on_drop(payload, { name.id(), 0.0f, 0.0f }) };
    REQUIRE(message_at<resize_intent>(dropped, 0) != nullptr);
    REQUIRE(message_at<resize_intent>(dropped, 0)->column == u8"author>name");

    // 정렬할 수 없는 열의 머리글도 끌고 메뉴를 열 수 있다.
    const luil::ui_element& revision { find(*tree, { luil::ui_element_kind::table_header_cell, part(u8"revision") }) };
    REQUIRE(revision.drag() != nullptr);
    const luil::ui_action* const menu { revision.action(luil::ui_trigger::right_click) };
    REQUIRE(menu != nullptr);
    const auto opened { (*menu)({ revision.id(), 260.0f, 10.0f }) };
    REQUIRE(message_at<column_intent>(opened, 0) != nullptr);
    REQUIRE(message_at<column_intent>(opened, 0)->column == u8"revision");
}

TEST_CASE("A horizontal bar stands under the rows only while the columns overflow", "[ui][table][scrollbar]")
{
    luil::table_config config { make_config() };
    config.scroll_x = 50.0f;
    config.scroll_horizontal_to = [](const float offset) { return luil::make_app_action(scroll_x_to_intent { offset }); };
    auto owned { std::make_unique<luil::table_element>(std::move(config)) };
    const luil::table_element* const table { owned.get() };
    const luil::ui_tree tree { luil::make_arranged_tree(std::move(owned), { 0.0f, 0.0f, 200.0f, 300.0f }, 1.0f, {}, &desktop_metrics()) };
    REQUIRE(tree.duplicate_ids().empty());
    REQUIRE(tree.unarranged().empty());

    // 열(320)이 창(세로 막대를 뺀 184)보다 넓어 막대가 선다. 범위와 값이 표의 가로 스크롤 그대로다.
    const luil::scrollbar_element* const bar { table->horizontal_bar() };
    REQUIRE(bar != nullptr);
    REQUIRE(bar->visible());
    REQUIRE(bar->tab_stop() == false);
    REQUIRE(bar->pointer_focus_target() == luil::ui_element_id { luil::ui_element_kind::virtual_list, u8"files" });
    const luil::access_info info { bar->accessibility() };
    REQUIRE(info.role == luil::access_role::scroll_bar);
    REQUIRE(info.orientation == luil::access_orientation::horizontal);
    REQUIRE(table->scroll_x() == 50.0f);
    REQUIRE(info.range == luil::access_range { 0.0f, 136.0f, table->scroll_x() });

    // 막대는 본문 아래에 서고, 세로 막대의 폭만큼 짧아 구석을 비운다.
    const luil::rect_f box { bar->bounds() };
    REQUIRE(box.x == 0.0f);
    REQUIRE(box.y == 300.0f - luil::scroll_area_bar_width);
    REQUIRE(box.width == 200.0f - luil::scroll_area_bar_width);
    REQUIRE(box.height == luil::scroll_area_bar_width);
    // 본문 창은 머리글과 막대를 뺀 높이다. 마지막 행이 막대 밑에 숨지 않는다.
    const float rows { 300.0f - luil::table_header_height - luil::scroll_area_bar_width };
    REQUIRE(table->body().bounds().height == rows);
    REQUIRE(table->body().metrics().viewport_height == rows);

    // 보조 기술의 값 설정은 절대 메시지다. 범위 밖 값은 막대가 다듬는다.
    const std::optional<std::vector<luil::input_action>> set { bar->access_actions({ luil::access_command::set_value, 500.0f }) };
    REQUIRE(set.has_value());
    REQUIRE(message_at<scroll_x_to_intent>(*set, 0) != nullptr);
    REQUIRE(message_at<scroll_x_to_intent>(*set, 0)->offset == 136.0f);

    // 열이 창 안에 들어가면 막대가 숨고 본문이 그 자리를 되찾는다.
    luil::table_config narrow_config { make_config() };
    narrow_config.columns[0].width = 60.0f;
    narrow_config.columns[1].width = 50.0f;
    narrow_config.columns[2].width = 40.0f;
    auto narrow_owned { std::make_unique<luil::table_element>(std::move(narrow_config)) };
    const luil::table_element* const narrow { narrow_owned.get() };
    const luil::ui_tree narrow_tree { luil::make_arranged_tree(std::move(narrow_owned), { 0.0f, 0.0f, 200.0f, 300.0f }, 1.0f, {}, &desktop_metrics()) };
    REQUIRE(narrow_tree.unarranged().empty());
    REQUIRE(narrow->horizontal_bar() != nullptr);
    REQUIRE(narrow->horizontal_bar()->visible() == false);
    REQUIRE(narrow->body().bounds().height == 300.0f - luil::table_header_height);

    // 가로로 흐르지 않는 표와 막대를 끈 표에는 막대가 없다.
    luil::table_config fixed { make_config() };
    fixed.scroll_horizontal = {};
    REQUIRE(luil::table_element { std::move(fixed) }.horizontal_bar() == nullptr);
    luil::table_config hidden { make_config() };
    hidden.horizontal_bar = luil::scrollbar_visibility::never;
    REQUIRE(luil::table_element { std::move(hidden) }.horizontal_bar() == nullptr);
}

TEST_CASE("A horizontal bar that pushes the rows into overflow still leaves the corner", "[ui][table][scrollbar]")
{
    // 열세 행(260)은 머리글만 뺀 창(272)에 들어가지만, 가로 막대가 선 창(256)에는 넘친다.
    luil::table_config config { make_config() };
    config.rows.items.resize(13u);
    config.scroll_x = 1000.0f;
    auto owned { std::make_unique<luil::table_element>(std::move(config)) };
    const luil::table_element* const table { owned.get() };
    const luil::ui_tree tree { luil::make_arranged_tree(std::move(owned), { 0.0f, 0.0f, 200.0f, 300.0f }, 1.0f) };
    REQUIRE(tree.unarranged().empty());
    REQUIRE(table->body().metrics().overflowing());
    REQUIRE(find(tree, { luil::ui_element_kind::scroll_area_bar, u8"files" }).visible());
    // 세로 막대가 서므로 가로 창도 그만큼 준다. 막대와 다듬기가 같은 창을 본다.
    REQUIRE(table->horizontal_bar()->bounds().width == 200.0f - luil::scroll_area_bar_width);
    REQUIRE(table->scroll_x() == 320.0f - (200.0f - luil::scroll_area_bar_width));
}

TEST_CASE("A named table reads its name on the rows and both bars, and an unnamed one stays unnamed", "[ui][table][accessibility]")
{
    // 세로로도 가로로도 넘치는 표다. 부품은 앱이 손댈 수 없어 표의 이름을 물려받는다.
    const auto names_of = [](const std::u8string& name) {
        luil::table_config config { make_config() };
        config.scroll_x = 50.0f;
        auto owned { std::make_unique<luil::table_element>(std::move(config)) };
        owned->set_access_name(name);
        const luil::ui_tree tree { luil::make_arranged_tree(std::move(owned), { 0.0f, 0.0f, 200.0f, 300.0f }, 1.0f) };
        REQUIRE(tree.unarranged().empty());
        const luil::ui_element& rows { find(tree, { luil::ui_element_kind::virtual_list, u8"files" }) };
        REQUIRE(rows.accessibility().role == luil::access_role::table);
        const luil::ui_element& vertical { find(tree, { luil::ui_element_kind::scroll_area_bar, u8"files" }) };
        REQUIRE(vertical.visible());
        REQUIRE(vertical.accessibility().role == luil::access_role::scroll_bar);
        const luil::ui_element* const horizontal { dynamic_cast<const luil::table_element&>(*tree.root()).horizontal_bar() };
        REQUIRE(horizontal != nullptr);
        REQUIRE(horizontal->visible());
        return std::vector<std::u8string> {
            find(tree, { luil::ui_element_kind::table_header, u8"files" }).accessibility().name,
            rows.accessibility().name,
            vertical.accessibility().name,
            horizontal->accessibility().name,
        };
    };
    REQUIRE(names_of(u8"변경 파일") == std::vector<std::u8string>(4u, u8"변경 파일"));
    REQUIRE(names_of(std::u8string {}) == std::vector<std::u8string>(4u, std::u8string {}));
}

TEST_CASE("A column can shorten its text in the middle", "[ui][table][elide]")
{
    // 기본은 지금처럼 뒤를 줄인다.
    REQUIRE(luil::table_column {}.elide == luil::text_elide::end);

    // 이 test 실행 파일은 글꼴 관리자가 비어 있어(`core_platform_stub.cpp`) 글 폭을 잴 수 없다. 줄인 글의 앞뒤는
    // `elide_text_middle`이 맡고, 여기서는 열의 값이 그리기까지 닿아 그 길이 끝까지 도는지를 본다.
    luil::table_config config { make_config() };
    config.columns[0].elide = luil::text_elide::middle;
    config.columns[2].elide = luil::text_elide::middle;
    config.cell_text = [](const luil::virtual_list_item& row, std::size_t, const luil::table_column& column) {
        return u8"trunk/source/very/deep/folder/" + row.key + u8"." + column.key;
    };
    auto owned { std::make_unique<luil::table_element>(std::move(config)) };
    const luil::table_element* const table { owned.get() };
    const auto tree { std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(owned), { 0.0f, 0.0f, 400.0f, 600.0f }, 2.0f)) };
    REQUIRE(table->config().columns[0].elide == luil::text_elide::middle);
    REQUIRE(table->config().columns[1].elide == luil::text_elide::end);

    luil::testing::raster_frame frame { 400, 600, luil::color_palette_for(luil::color_theme::dark), 2.0f };
    // 가운데 말줄임 길을 지나 끝까지 그린다. 픽셀은 글꼴에 매이므로 보지 않는다.
    frame.draw(*tree, {});
    REQUIRE(tree->unarranged().empty());
}

TEST_CASE("Frozen width, fit and reveal are plain functions of the columns", "[ui][table][frozen]")
{
    const std::vector<luil::table_column> columns { frozen_layout_columns() };
    REQUIRE(luil::table_frozen_width(columns, 0u) == 0.0f);
    REQUIRE(luil::table_frozen_width(columns, 1u) == 100.0f);
    REQUIRE(luil::table_frozen_width(columns, 3u) == 220.0f);
    // 열 수보다 크면 열 수로 다듬는다.
    REQUIRE(luil::table_frozen_width(columns, 99u) == 280.0f);
    // 폭이 음수인 열은 0으로 본다.
    std::vector<luil::table_column> negative { columns };
    negative[0].width = -30.0f;
    REQUIRE(luil::table_frozen_width(negative, 2u) == 60.0f);
    // 앞 N열의 폭 합은 N번째 열의 시작이다 (같은 누적이라 경계가 어긋나지 않는다).
    const std::vector<luil::table_column_span> spans { luil::table_column_spans(columns) };
    for (std::size_t count = 0; count < columns.size(); ++count)
        REQUIRE(luil::table_frozen_width(columns, count) == spans[count].begin);

    // 고정 폭을 두고도 흐르는 창이 한 걸음(48) 이상 남아야 고정이 선다.
    REQUIRE(luil::table_frozen_fits(100.0f, 148.0f));
    REQUIRE(luil::table_frozen_fits(100.0f, 147.5f) == false);
    REQUIRE(luil::table_frozen_fits(0.0f, luil::table_key_scroll_step));
    REQUIRE(luil::table_frozen_fits(300.0f, 200.0f) == false);

    // 창은 [고정 폭 + 스크롤, 스크롤 + 창 폭]이다. 고정 100, 창 184.
    const luil::table_column_span alpha { 100.0f, 60.0f };
    const luil::table_column_span gamma { 220.0f, 60.0f };
    // 이미 보인다.
    REQUIRE(luil::table_reveal_delta(alpha, 0.0f, 100.0f, 184.0f) == 0.0f);
    // 오른쪽 밖은 끝을 창 끝에 맞춘다.
    REQUIRE(luil::table_reveal_delta(gamma, 0.0f, 100.0f, 184.0f) == 96.0f);
    // 고정 구역 아래로 간 칸은 창 시작(고정 폭 뒤)에 맞춘다.
    REQUIRE(luil::table_reveal_delta(alpha, 96.0f, 100.0f, 184.0f) == -96.0f);
    // 창보다 넓은 열은 시작을 맞춘다.
    REQUIRE(luil::table_reveal_delta({ 120.0f, 200.0f }, 0.0f, 100.0f, 184.0f) == 20.0f);

    // 고정 폭이 0이면 고정 없는 표의 들이기와 같은 값이다.
    const auto without_freeze = [](const luil::table_column_span& span, const float scroll, const float viewport) {
        const float left { span.begin };
        const float right { left + span.width };
        if (left < scroll)
            return left - scroll;
        if (right > scroll + viewport)
            return std::min(left, right - viewport) - scroll;
        return 0.0f;
    };
    const luil::table_column_span spans_to_try[] { { 0.0f, 100.0f }, { 100.0f, 60.0f }, { 220.0f, 60.0f }, { 50.0f, 400.0f } };
    for (const float scroll : { 0.0f, 40.0f, 96.0f })
        for (const luil::table_column_span& span : spans_to_try)
            REQUIRE(luil::table_reveal_delta(span, scroll, 0.0f, 184.0f) == without_freeze(span, scroll, 184.0f));
}

TEST_CASE("A frozen column stays put while the others flow and every part shares one edge", "[ui][table][frozen]")
{
    const std::u8string keys[] { u8"name", u8"alpha", u8"beta", u8"gamma" };
    const float begins[] { 0.0f, 100.0f, 160.0f, 220.0f };
    for (const float scale : { 1.0f, 1.5f, 2.0f })
    {
        luil::table_config config { frozen_config() };
        config.scroll_x = 40.0f;
        const table_view view { arrange_table(std::move(config), 200.0f, scale) };
        const luil::ui_tree& tree { *view.tree };
        REQUIRE(tree.duplicate_ids().empty());
        REQUIRE(tree.unarranged().empty());
        REQUIRE(view.table->frozen_columns() == 1u);
        REQUIRE(view.table->frozen_width() == 100.0f);
        REQUIRE(view.table->scroll_x() == 40.0f);
        // 끌기 자동 스크롤의 왼쪽 띠가 고정 경계에 서도록 가로 창이 고정 폭(논리)을 싣는다.
        REQUIRE(view.table->scroll() != nullptr);
        REQUIRE(view.table->scroll()->leading_inset == 100.0f);
        // 오른쪽 띠는 세로 막대 앞에 서도록 막대 폭을 싣는다. 물리 폭을 그대로 실으면 배율마다 값이 달라진다.
        REQUIRE(view.table->scroll()->trailing_inset == luil::scroll_area_bar_width);

        for (std::size_t index = 0; index < 4u; ++index)
        {
            const luil::rect_f header { find(tree, { luil::ui_element_kind::table_header_cell, part(keys[index]) }).bounds() };
            const luil::rect_f cell { find(tree, { kind_cell, u8"row-a/" + keys[index] }).bounds() };
            // 머리글 칸과 행 칸의 bounds가 같다.
            REQUIRE(header.x == cell.x);
            REQUIRE(header.width == cell.width);
            // 고정 열은 제자리에 서고 흐르는 열만 스크롤만큼 밀린다.
            const float shift { index == 0u ? 0.0f : 40.0f };
            REQUIRE(header.x == (begins[index] - shift) * scale);
        }

        // 레인의 왼쪽은 마지막 고정 칸의 오른쪽이고 오른쪽은 머리글·행의 오른쪽 끝이다.
        const luil::rect_f last_fixed { find(tree, { luil::ui_element_kind::table_header_cell, part(u8"name") }).bounds() };
        const luil::rect_f header_lane { find(tree, { luil::ui_element_kind::table_header_lane, part(u8"lane") }).bounds() };
        const luil::rect_f row { find(tree, { luil::ui_element_kind::table_row, part(u8"row-a") }).bounds() };
        const luil::rect_f row_lane { find(tree, { luil::ui_element_kind::table_row_lane, part(u8"row-a") }).bounds() };
        REQUIRE(header_lane.x == last_fixed.x + last_fixed.width);
        REQUIRE(row_lane.x == header_lane.x);
        REQUIRE(header_lane.x + header_lane.width == 200.0f * scale);
        REQUIRE(row_lane.x + row_lane.width == row.x + row.width);
        REQUIRE(row_lane.y == row.y);
        REQUIRE(row_lane.height == row.height);
    }
}

TEST_CASE("The horizontal scroll source carries the vertical bar width only while that bar stands", "[ui][table][auto-scroll]")
{
    // 세로 막대가 서면 가로 창이 그만큼 좁다. 싣는 폭과 가로 창이 같은 막대를 본다.
    for (const float scale : { 1.0f, 2.0f })
    {
        const table_view barred { arrange_table(frozen_config(0u), 200.0f, scale) };
        REQUIRE(barred.table->scroll()->trailing_inset == luil::scroll_area_bar_width);
        REQUIRE(barred.table->scroll()->leading_inset == 0.0f);

        // 막대가 서지 않는 표는 창 끝까지 내용이 보이므로 0이다.
        luil::table_config plain { frozen_config(0u) };
        plain.rows.bar = luil::scrollbar_visibility::never;
        const table_view unbarred { arrange_table(std::move(plain), 200.0f, scale) };
        REQUIRE(unbarred.table->scroll()->trailing_inset == 0.0f);
    }
}

TEST_CASE("A freeze lets go when the window leaves less than one key step and returns when it widens", "[ui][table][frozen]")
{
    luil::table_config config { frozen_config() };
    config.scroll_x = 20.0f;

    // 창 140에서 가로 창은 124이고 흐르는 몫이 24라 고정이 풀린다. 스크롤 값은 앱 상태 그대로다.
    const table_view narrow { arrange_table(config, 140.0f) };
    REQUIRE(narrow.tree->unarranged().empty());
    REQUIRE(narrow.table->frozen_columns() == 0u);
    REQUIRE(narrow.table->frozen_width() == 0.0f);
    REQUIRE(narrow.table->scroll_x() == 20.0f);
    REQUIRE(narrow.table->scroll()->leading_inset == 0.0f);
    // 머리글이 스크롤을 따라 움직인다. 레인은 서 있되 머리글과 행 전체를 덮는다 (구조는 창 폭과 무관하다).
    REQUIRE(find(*narrow.tree, { luil::ui_element_kind::table_header_cell, part(u8"name") }).bounds().x == -20.0f);
    REQUIRE(find(*narrow.tree, { kind_cell, u8"row-a/name" }).bounds().x == -20.0f);
    const luil::rect_f lane { find(*narrow.tree, { luil::ui_element_kind::table_header_lane, part(u8"lane") }).bounds() };
    REQUIRE(lane.x == 0.0f);
    REQUIRE(lane.width == 140.0f);
    const luil::rect_f row_lane { find(*narrow.tree, { luil::ui_element_kind::table_row_lane, part(u8"row-a") }).bounds() };
    REQUIRE(row_lane.x == find(*narrow.tree, { luil::ui_element_kind::table_row, part(u8"row-a") }).bounds().x);

    // 넓히면 고정이 돌아온다.
    const table_view wide { arrange_table(config, 200.0f) };
    REQUIRE(wide.table->frozen_columns() == 1u);
    REQUIRE(wide.table->scroll()->leading_inset == 100.0f);
    REQUIRE(find(*wide.tree, { luil::ui_element_kind::table_header_cell, part(u8"name") }).bounds().x == 0.0f);

    // 가로 막대의 판정과 값은 고정 열이 없을 때와 같다 (열 폭의 합으로 정해져 고정과 맞물려 돌지 않는다).
    luil::table_config plain_config { frozen_config(0u) };
    plain_config.scroll_x = 20.0f;
    const table_view plain { arrange_table(std::move(plain_config), 200.0f) };
    REQUIRE(plain.table->scroll()->leading_inset == 0.0f);
    REQUIRE(wide.table->content_width() == plain.table->content_width());
    REQUIRE(wide.table->scroll_x() == plain.table->scroll_x());
    REQUIRE(wide.table->horizontal_bar() != nullptr);
    REQUIRE(wide.table->horizontal_bar()->visible());
    REQUIRE(wide.table->horizontal_bar()->accessibility().range == plain.table->horizontal_bar()->accessibility().range);
    REQUIRE(wide.table->horizontal_bar()->bounds().x == plain.table->horizontal_bar()->bounds().x);
    REQUIRE(wide.table->horizontal_bar()->bounds().width == plain.table->horizontal_bar()->bounds().width);
}

TEST_CASE("With no frozen columns the tree has no lanes and a released freeze draws exactly like none", "[ui][table][frozen]")
{
    const std::u8string keys[] { u8"name", u8"alpha", u8"beta", u8"gamma" };

    // 고정 수가 0이면 tree는 지금과 같다: 머리글은 칸들 뒤에 손잡이들이고 행은 칸들이다. 레인이 없다.
    const table_view plain { arrange_table(frozen_config(0u)) };
    REQUIRE(plain.tree->find({ luil::ui_element_kind::table_header_lane, part(u8"lane") }) == nullptr);
    REQUIRE(plain.tree->find({ luil::ui_element_kind::table_row_lane, part(u8"row-a") }) == nullptr);
    std::vector<luil::ui_element_id> header_children {};
    for (const std::u8string& key : keys)
        header_children.push_back({ luil::ui_element_kind::table_header_cell, part(key) });
    for (const std::u8string& key : keys)
        header_children.push_back({ luil::ui_element_kind::table_column_grip, part(key) });
    REQUIRE(child_ids(find(*plain.tree, { luil::ui_element_kind::table_header, u8"files" })) == header_children);
    std::vector<luil::ui_element_id> row_children {};
    for (const std::u8string& key : keys)
        row_children.push_back({ kind_cell, u8"row-a/" + key });
    REQUIRE(child_ids(find(*plain.tree, { luil::ui_element_kind::table_row, part(u8"row-a") })) == row_children);
    // 열 수 이상으로 고정해도 흐르는 열이 없어 레인이 서지 않는다. 열 수보다 큰 수는 열 수로 본다.
    for (const std::size_t frozen : { std::size_t { 4u }, std::size_t { 99u } })
    {
        const table_view all { arrange_table(frozen_config(frozen)) };
        REQUIRE(all.tree->find({ luil::ui_element_kind::table_header_lane, part(u8"lane") }) == nullptr);
        REQUIRE(all.tree->find({ luil::ui_element_kind::table_row_lane, part(u8"row-a") }) == nullptr);
        REQUIRE(child_ids(find(*all.tree, { luil::ui_element_kind::table_header, u8"files" })) == header_children);
        REQUIRE(all.table->frozen_columns() == 0u);
    }

    // 창이 좁아 고정이 풀린 배치는 고정이 없는 표와 한 픽셀도 다르지 않다 (레인은 서 있되 행 전체를 덮는다).
    luil::table_config frozen { frozen_config(1u, true) };
    frozen.scroll_x = 30.0f;
    luil::table_config none { frozen_config(0u, true) };
    none.scroll_x = 30.0f;
    const table_view released { arrange_table(std::move(frozen), 140.0f, 2.0f) };
    const table_view free_view { arrange_table(std::move(none), 140.0f, 2.0f) };
    REQUIRE(released.table->frozen_columns() == 0u);
    for (const std::u8string& key : keys)
    {
        REQUIRE(find(*released.tree, { luil::ui_element_kind::table_header_cell, part(key) }).bounds().x == find(*free_view.tree, { luil::ui_element_kind::table_header_cell, part(key) }).bounds().x);
        REQUIRE(find(*released.tree, { kind_cell, u8"row-a/" + key }).bounds().x == find(*free_view.tree, { kind_cell, u8"row-a/" + key }).bounds().x);
    }
    luil::testing::raster_frame released_frame { 280, 600, luil::color_palette_for(luil::color_theme::dark), 2.0f };
    released_frame.draw(*released.tree, {});
    luil::testing::raster_frame free_frame { 280, 600, luil::color_palette_for(luil::color_theme::dark), 2.0f };
    free_frame.draw(*free_view.tree, {});
    REQUIRE(fingerprint(released_frame, 280, 600) == fingerprint(free_frame, 280, 600));
}

TEST_CASE("A frozen table keeps the fixed parts first and the flowing ones in a lane", "[ui][table][frozen]")
{
    const table_view view { arrange_table(frozen_config(1u)) };
    const luil::ui_tree& tree { *view.tree };
    REQUIRE(tree.duplicate_ids().empty());
    const auto header_cell = [](const std::u8string& key) { return luil::ui_element_id { luil::ui_element_kind::table_header_cell, part(key) }; };
    const auto grip = [](const std::u8string& key) { return luil::ui_element_id { luil::ui_element_kind::table_column_grip, part(key) }; };
    const luil::ui_element_id header_lane { luil::ui_element_kind::table_header_lane, part(u8"lane") };

    // 머리글: 고정 칸, 레인(흐르는 칸, 흐르는 손잡이), 고정 손잡이. 뒤 자식이 이기므로 경계에 걸친 마지막 고정 열의
    // 손잡이가 흐르는 칸을 이긴다. 칸(HeaderItem)은 어느 쪽이든 열 순서다.
    REQUIRE(child_ids(find(tree, { luil::ui_element_kind::table_header, u8"files" }))
        == std::vector<luil::ui_element_id> { header_cell(u8"name"), header_lane, grip(u8"name") });
    REQUIRE(child_ids(find(tree, header_lane))
        == std::vector<luil::ui_element_id> { header_cell(u8"alpha"), header_cell(u8"beta"), header_cell(u8"gamma"), grip(u8"alpha"), grip(u8"beta"), grip(u8"gamma") });

    // 행: 고정 부품, 레인. Tab 순서(tree의 앞에서 뒤)가 열 순서와 맞는다.
    const luil::ui_element_id row_lane { luil::ui_element_kind::table_row_lane, part(u8"row-a") };
    REQUIRE(child_ids(find(tree, { luil::ui_element_kind::table_row, part(u8"row-a") }))
        == std::vector<luil::ui_element_id> { { kind_cell, u8"row-a/name" }, row_lane });
    REQUIRE(child_ids(find(tree, row_lane))
        == std::vector<luil::ui_element_id> { { kind_cell, u8"row-a/alpha" }, { kind_cell, u8"row-a/beta" }, { kind_cell, u8"row-a/gamma" } });
    REQUIRE(find(tree, row_lane).clip_children());
    REQUIRE(find(tree, header_lane).clip_children());
}

TEST_CASE("Hit and assistive queries stop at the frozen edge and skip the flowing cells beneath it", "[ui][table][frozen][accessibility]")
{
    luil::table_config config { frozen_config() };
    config.scroll_x = 96.0f;
    const table_view view { arrange_table(std::move(config)) };
    const luil::ui_tree& tree { *view.tree };
    REQUIRE(tree.unarranged().empty());
    REQUIRE(view.table->scroll_x() == 96.0f);

    const luil::ui_element_id name_cell { kind_cell, u8"row-a/name" };
    const luil::ui_element_id alpha_cell { kind_cell, u8"row-a/alpha" };
    const luil::ui_element_id beta_cell { kind_cell, u8"row-a/beta" };
    const luil::ui_element_id gamma_cell { kind_cell, u8"row-a/gamma" };

    // 알파 칸은 [4, 64]에서 고정 구역 아래로 통째로 숨었다. 그 자리의 hit와 접근 질의는 고정 칸이 답한다.
    REQUIRE(find(tree, alpha_cell).bounds().x == 4.0f);
    REQUIRE(tree.hit_test(30.0f, 38.0f) != nullptr);
    REQUIRE(tree.hit_test(30.0f, 38.0f)->id() == name_cell);
    REQUIRE(luil::access_element_at(tree, 30.0f, 38.0f) != nullptr);
    REQUIRE(luil::access_element_at(tree, 30.0f, 38.0f)->id() == name_cell);
    // 베타 칸은 [64, 124]에서 일부만 가렸다. 경계 오른쪽 조각은 베타 칸이 답한다.
    REQUIRE(tree.hit_test(110.0f, 38.0f) != nullptr);
    REQUIRE(tree.hit_test(110.0f, 38.0f)->id() == beta_cell);

    // 가려진 칸은 화면 밖으로 읽힌다. 일부만 가리면 교집합이다.
    REQUIRE(tree.visible_bounds(find(tree, alpha_cell)).has_value() == false);
    const std::optional<luil::rect_f> beta_visible { tree.visible_bounds(find(tree, beta_cell)) };
    REQUIRE(beta_visible.has_value());
    REQUIRE(beta_visible->x == 100.0f);
    REQUIRE(beta_visible->width == 24.0f);
    const std::optional<luil::rect_f> gamma_visible { tree.visible_bounds(find(tree, gamma_cell)) };
    REQUIRE(gamma_visible.has_value());
    REQUIRE(gamma_visible->x == find(tree, gamma_cell).bounds().x);
    REQUIRE(gamma_visible->width == find(tree, gamma_cell).bounds().width);

    // 머리글도 같다. 가려진 흐르는 칸의 손잡이는 잡히지 않고, 마지막 고정 열 손잡이는 흐르는 쪽 절반도 잡힌다.
    const auto header_cell = [](const std::u8string& key) { return luil::ui_element_id { luil::ui_element_kind::table_header_cell, part(key) }; };
    const auto grip = [](const std::u8string& key) { return luil::ui_element_id { luil::ui_element_kind::table_column_grip, part(key) }; };
    REQUIRE(tree.hit_test(30.0f, 14.0f)->id() == header_cell(u8"name"));
    REQUIRE(tree.hit_test(64.0f, 14.0f)->id() == header_cell(u8"name"));
    REQUIRE(tree.hit_test(97.0f, 14.0f)->id() == grip(u8"name"));
    REQUIRE(tree.hit_test(103.0f, 14.0f)->id() == grip(u8"name"));
    REQUIRE(tree.hit_test(110.0f, 14.0f)->id() == header_cell(u8"beta"));
    REQUIRE(tree.hit_test(124.0f, 14.0f)->id() == grip(u8"beta"));
    REQUIRE(luil::access_element_at(tree, 30.0f, 14.0f)->id() == header_cell(u8"name"));
    REQUIRE(luil::access_element_at(tree, 110.0f, 14.0f)->id() == header_cell(u8"beta"));
    REQUIRE(luil::access_element_at(tree, 103.0f, 14.0f)->id() == grip(u8"name"));

    // 레인은 구조다. DataGrid·Header·HeaderItem·DataItem의 역할과 이름, 머리글 칸의 순서는 고정이 없을 때와 같다.
    REQUIRE(find(tree, { luil::ui_element_kind::table_header_lane, part(u8"lane") }).accessibility().role == luil::access_role::none);
    REQUIRE(find(tree, { luil::ui_element_kind::table_row_lane, part(u8"row-a") }).accessibility().role == luil::access_role::none);
    REQUIRE(find(tree, { luil::ui_element_kind::virtual_list, u8"files" }).accessibility().role == luil::access_role::table);
    REQUIRE(find(tree, { luil::ui_element_kind::table_header, u8"files" }).accessibility().role == luil::access_role::header);
    REQUIRE(find(tree, luil::virtual_list_row_id(u8"files", u8"row-a")).accessibility().role == luil::access_role::data_item);

    luil::table_config plain_config { frozen_config(0u) };
    plain_config.scroll_x = 96.0f;
    const table_view plain { arrange_table(std::move(plain_config)) };
    REQUIRE(header_item_names(tree) == std::vector<std::u8string> { u8"이름", u8"알파", u8"베타", u8"감마" });
    REQUIRE(header_item_names(tree) == header_item_names(*plain.tree));
    const luil::ui_element& row { find(tree, luil::virtual_list_row_id(u8"files", u8"row-a")) };
    const luil::ui_element& plain_row { find(*plain.tree, luil::virtual_list_row_id(u8"files", u8"row-a")) };
    REQUIRE(tree.access_children_of(row).size() == 4u);
    for (std::size_t index = 0; index < 4u; ++index)
    {
        REQUIRE(tree.access_children_of(row)[index]->id() == plain.tree->access_children_of(plain_row)[index]->id());
        REQUIRE(tree.access_parent_of(tree.access_children_of(row)[index]->id()) == &row);
    }
}

TEST_CASE("Frozen columns follow the same pointer paths as any other column", "[ui][table][frozen]")
{
    luil::table_config config { frozen_config() };
    config.scroll_x = 40.0f;
    luil::interaction_controller controller {};
    controller.set_tree(published(config));

    // 가로 휠은 고정 칸 위에서 시작해도 표가 받는다.
    const std::shared_ptr<const luil::ui_tree> tree { published(config) };
    const luil::mouse_wheel_event sideways { .x = 30.0f, .y = 100.0f, .delta = 120.0f, .horizontal = true };
    const auto wheeled { luil::route_wheel(*tree, sideways, -(sideways.delta / 120.0f) * luil::input_wheel_scroll_step) };
    REQUIRE(message_at<scroll_x_intent>(wheeled, 0) != nullptr);

    // 고정 칸의 머리글을 눌러도 정렬을 청한다. 초점은 본문에 선다.
    static_cast<void>(controller.process(luil::pointer_pressed_event { 50.0f, 14.0f, luil::pointer_button::left, at(0) }));
    const auto clicked { controller.process(luil::pointer_released_event { 50.0f, 14.0f, luil::pointer_button::left, at(5) }) };
    REQUIRE(message_at<sort_intent>(clicked, 0) != nullptr);
    REQUIRE(message_at<sort_intent>(clicked, 0)->column == u8"name");
    REQUIRE(controller.snapshot().focused == luil::ui_element_id { luil::ui_element_kind::virtual_list, u8"files" });
}

TEST_CASE("Widening a frozen column stops where the flowing window keeps one key step", "[ui][table][frozen][columns]")
{
    // 이름 열 오른쪽 경계는 x = 100이다. 창 184에서 고정을 세운 채 넓힐 수 있는 한도는 184 - 48 - 100 = 36이다.
    luil::interaction_controller controller {};
    controller.set_tree(published(frozen_config()));
    static_cast<void>(controller.process(luil::pointer_pressed_event { 100.0f, 14.0f, luil::pointer_button::left, at(0) }));
    const auto widened { controller.process(luil::pointer_moved_event { 150.0f, 14.0f, at(10) }) };
    REQUIRE(message_at<resize_intent>(widened, 0) != nullptr);
    REQUIRE(message_at<resize_intent>(widened, 0)->column == u8"name");
    REQUIRE(message_at<resize_intent>(widened, 0)->delta == 36.0f);
    // 줄이는 몫은 최소 폭(60)까지다.
    const auto narrowed { controller.process(luil::pointer_moved_event { 0.0f, 14.0f, at(20) }) };
    REQUIRE(message_at<resize_intent>(narrowed, 0) != nullptr);
    REQUIRE(message_at<resize_intent>(narrowed, 0)->delta == -40.0f);

    // 이미 한도(136)면 더 넓히는 끌기는 메시지가 없고, 줄이는 끌기는 나간다. 끝 알림은 끌기마다 한 번이다.
    luil::table_config at_limit { frozen_config() };
    at_limit.columns[0].width = 136.0f;
    controller.set_tree(published(std::move(at_limit)));
    static_cast<void>(controller.process(luil::pointer_pressed_event { 136.0f, 14.0f, luil::pointer_button::left, at(30) }));
    REQUIRE(controller.process(luil::pointer_moved_event { 170.0f, 14.0f, at(40) }).empty());
    const auto shrunk { controller.process(luil::pointer_moved_event { 100.0f, 14.0f, at(50) }) };
    REQUIRE(message_at<resize_intent>(shrunk, 0) != nullptr);
    REQUIRE(message_at<resize_intent>(shrunk, 0)->delta == -70.0f);
    const auto finished { controller.process(luil::pointer_released_event { 100.0f, 14.0f, luil::pointer_button::left, at(60) }) };
    REQUIRE(message_at<resize_end_intent>(finished, 0) != nullptr);
    REQUIRE(message_at<resize_end_intent>(finished, 0)->column == u8"name");
    REQUIRE(finished.size() == 1u);

    // 흐르는 열은 한도가 없다. 알파 열의 오른쪽 경계는 x = 160이다.
    controller.set_tree(published(frozen_config()));
    static_cast<void>(controller.process(luil::pointer_pressed_event { 160.0f, 14.0f, luil::pointer_button::left, at(70) }));
    const auto flowing { controller.process(luil::pointer_moved_event { 260.0f, 14.0f, at(80) }) };
    REQUIRE(message_at<resize_intent>(flowing, 0) != nullptr);
    REQUIRE(message_at<resize_intent>(flowing, 0)->column == u8"alpha");
    REQUIRE(message_at<resize_intent>(flowing, 0)->delta == 100.0f);
}

TEST_CASE("The cell cursor reveals into the flowing window and never scrolls for a frozen column", "[ui][table][frozen][cells]")
{
    // 알파에서 →: 베타(160~220)는 흐르는 창(100~184) 밖이라 끝을 맞춰 36 들인다.
    {
        luil::interaction_controller controller {};
        controller.set_tree(published(frozen_nav_config(1u, u8"alpha", 0.0f)));
        focus_body(controller);
        const auto right { controller.process(press(luil::key_code::arrow_right, 10)) };
        REQUIRE(message_at<column_intent>(right, 0) != nullptr);
        REQUIRE(message_at<column_intent>(right, 0)->column == u8"beta");
        REQUIRE(message_at<scroll_x_intent>(right, 1) != nullptr);
        REQUIRE(message_at<scroll_x_intent>(right, 1)->delta == 36.0f);
    }
    // 이름(고정)에서 →: 알파(100~160)는 이미 보인다.
    {
        luil::interaction_controller controller {};
        controller.set_tree(published(frozen_nav_config(1u, u8"name", 0.0f)));
        focus_body(controller);
        const auto right { controller.process(press(luil::key_code::arrow_right, 10)) };
        REQUIRE(message_at<column_intent>(right, 0) != nullptr);
        REQUIRE(right.size() == 1u);
    }
    // 흘러간 뒤 알파에서 ←: 고정 열이 목표면 스크롤 메시지가 없다.
    {
        luil::interaction_controller controller {};
        controller.set_tree(published(frozen_nav_config(1u, u8"alpha", 96.0f)));
        focus_body(controller);
        const auto left { controller.process(press(luil::key_code::arrow_left, 10)) };
        REQUIRE(message_at<column_intent>(left, 0) != nullptr);
        REQUIRE(message_at<column_intent>(left, 0)->column == u8"name");
        REQUIRE(left.size() == 1u);
    }
    // 흘러간 뒤 베타에서 ←: 알파가 고정 구역 아래에 있으니 흐르는 창의 시작에 맞춰 96 되돌린다.
    {
        luil::interaction_controller controller {};
        controller.set_tree(published(frozen_nav_config(1u, u8"beta", 96.0f)));
        focus_body(controller);
        const auto left { controller.process(press(luil::key_code::arrow_left, 10)) };
        REQUIRE(message_at<column_intent>(left, 0) != nullptr);
        REQUIRE(message_at<column_intent>(left, 0)->column == u8"alpha");
        REQUIRE(message_at<scroll_x_intent>(left, 1) != nullptr);
        REQUIRE(message_at<scroll_x_intent>(left, 1)->delta == -96.0f);
    }
    // F2도 같다: 흐르는 열의 편집은 들이고 고정 열의 편집은 들이지 않는다.
    {
        luil::interaction_controller controller {};
        controller.set_tree(published(frozen_nav_config(1u, u8"alpha", 96.0f)));
        focus_body(controller);
        const auto started { controller.process(press(luil::key_code::f2, 10)) };
        REQUIRE(message_at<cell_intent>(started, 0) != nullptr);
        REQUIRE(message_at<cell_intent>(started, 0)->cell == luil::table_cell_ref { u8"row-b", u8"alpha" });
        REQUIRE(message_at<scroll_x_intent>(started, 1) != nullptr);
        REQUIRE(message_at<scroll_x_intent>(started, 1)->delta == -96.0f);
    }
    {
        luil::interaction_controller controller {};
        controller.set_tree(published(frozen_nav_config(1u, u8"name", 96.0f)));
        focus_body(controller);
        const auto started { controller.process(press(luil::key_code::f2, 10)) };
        REQUIRE(message_at<cell_intent>(started, 0) != nullptr);
        REQUIRE(started.size() == 1u);
    }
}

TEST_CASE("A header cell only accepts a drop from its own side of the frozen edge", "[ui][table][frozen][columns]")
{
    const auto drop_checks = [](const std::size_t frozen, const std::vector<std::pair<std::u8string, std::u8string>>& accepted, const std::vector<std::pair<std::u8string, std::u8string>>& refused) {
        luil::table_config config { frozen_config(frozen) };
        config.reorder_column = [](const std::u8string& moved, const std::u8string& target) { return luil::make_app_action(resize_intent { moved + u8">" + target, 0.0f }); };
        const std::shared_ptr<const luil::ui_tree> tree { published(std::move(config)) };
        const auto accepts = [&tree](const std::u8string& moved, const std::u8string& target) {
            const luil::ui_element& source { find(*tree, { luil::ui_element_kind::table_header_cell, part(moved) }) };
            const luil::ui_element& destination { find(*tree, { luil::ui_element_kind::table_header_cell, part(target) }) };
            REQUIRE(source.drag() != nullptr);
            REQUIRE(destination.drop() != nullptr);
            return destination.drop()->accepts(source.drag()->make_payload({ source.id(), 10.0f, 10.0f }));
        };
        for (const auto& [moved, target] : accepted)
            REQUIRE(accepts(moved, target));
        for (const auto& [moved, target] : refused)
            REQUIRE(accepts(moved, target) == false);
    };
    // 앞 한 열 고정: 이름은 고정이고 나머지는 흐른다.
    drop_checks(1u, { { u8"alpha", u8"beta" }, { u8"gamma", u8"alpha" }, { u8"beta", u8"gamma" } }, { { u8"alpha", u8"name" }, { u8"name", u8"alpha" }, { u8"gamma", u8"name" } });
    // 앞 두 열 고정: 이름과 알파가 서로 놓을 수 있고 흐르는 열로는 놓지 못한다.
    drop_checks(2u, { { u8"name", u8"alpha" }, { u8"alpha", u8"name" }, { u8"beta", u8"gamma" } }, { { u8"beta", u8"alpha" }, { u8"name", u8"beta" }, { u8"alpha", u8"gamma" } });
    // 고정이 없으면 지금처럼 같은 표 안이면 어디든 받는다.
    drop_checks(0u, { { u8"alpha", u8"name" }, { u8"name", u8"gamma" } }, {});
}

TEST_CASE("Focus on a control inside a flowing cell reveals it in the flowing window only", "[ui][table][frozen][reveal]")
{
    const luil::ui_element_id table_id { luil::ui_element_kind::table, u8"files" };
    luil::scroll_route route {};
    route.id = table_id;
    route.scroll = [](const float delta) { return luil::make_app_action(scroll_x_intent { delta }); };
    const std::vector<luil::scroll_route> routes { route };
    const luil::ui_element_id body { luil::ui_element_kind::virtual_list, u8"files" };
    const luil::ui_element_id header { luil::ui_element_kind::table_header, u8"files" };
    const luil::ui_element_id row { luil::virtual_list_row_id(u8"files", u8"row-a") };
    const luil::ui_element_id name_cell { kind_cell, u8"row-a/name" };
    const luil::ui_element_id alpha_cell { kind_cell, u8"row-a/alpha" };
    const luil::ui_element_id beta_cell { kind_cell, u8"row-a/beta" };
    const luil::ui_element_id gamma_cell { kind_cell, u8"row-a/gamma" };

    // 고정이 서 있고 흘러가지 않은 표: 오른쪽 밖의 감마는 흐르는 창(100~184)에 들인다.
    {
        const table_view view { arrange_table(frozen_config()) };
        const auto revealed { luil::route_reveal(*view.tree, gamma_cell, routes) };
        REQUIRE(message_at<scroll_x_intent>(revealed, 0) != nullptr);
        REQUIRE(message_at<scroll_x_intent>(revealed, 0)->delta == 96.0f);
        REQUIRE(luil::route_reveal(*view.tree, alpha_cell, routes).empty());
        REQUIRE(luil::route_reveal(*view.tree, name_cell, routes).empty());
    }
    // 흘러간 표: 본문·행·머리글·고정 칸·고정 구역에 걸친 칸·이미 보이는 칸은 모두 빈 목록이다.
    // 본문의 왼쪽 끝을 경계에 맞춰 답하면 -고정 폭이 나와 Tab마다 표가 되돌아간다.
    {
        luil::table_config config { frozen_config() };
        config.scroll_x = 40.0f;
        const table_view view { arrange_table(std::move(config)) };
        REQUIRE(view.table->frozen_columns() == 1u);
        for (const luil::ui_element_id& target : { body, header, row, name_cell, alpha_cell, beta_cell })
            REQUIRE(luil::route_reveal(*view.tree, target, routes).empty());
        REQUIRE(view.table->scroll_delta_to_reveal(find(*view.tree, body).bounds()) == 0.0f);
        const auto revealed { luil::route_reveal(*view.tree, gamma_cell, routes) };
        REQUIRE(message_at<scroll_x_intent>(revealed, 0) != nullptr);
        REQUIRE(message_at<scroll_x_intent>(revealed, 0)->delta == 56.0f);
    }
    // 고정이 없는 표(결정 8): 오른쪽 밖에 숨은 칸은 이제 흐른다. 변화량은 고정 없는 표의 들이기와 같고 본문은 빈 목록이다.
    {
        luil::table_config config { frozen_config(0u) };
        config.scroll_x = 40.0f;
        const table_view view { arrange_table(std::move(config)) };
        for (const luil::ui_element_id& target : { body, header, row, name_cell, alpha_cell, beta_cell })
            REQUIRE(luil::route_reveal(*view.tree, target, routes).empty());
        const auto revealed { luil::route_reveal(*view.tree, gamma_cell, routes) };
        REQUIRE(message_at<scroll_x_intent>(revealed, 0) != nullptr);
        REQUIRE(message_at<scroll_x_intent>(revealed, 0)->delta == luil::table_reveal_delta({ 220.0f, 60.0f }, 40.0f, 0.0f, 184.0f));
        REQUIRE(luil::table_reveal_delta({ 220.0f, 60.0f }, 40.0f, 0.0f, 184.0f) == 56.0f);
    }
    // 배율이 있어도 같은 논리 변화량이다.
    {
        luil::table_config config { frozen_config() };
        const table_view view { arrange_table(std::move(config), 200.0f, 1.5f) };
        const auto revealed { luil::route_reveal(*view.tree, gamma_cell, routes) };
        REQUIRE(message_at<scroll_x_intent>(revealed, 0) != nullptr);
        REQUIRE(message_at<scroll_x_intent>(revealed, 0)->delta == 96.0f);
    }
}

TEST_CASE("The frozen zone shows no flowing cell and the edge line stands", "[ui][table][frozen][raster]")
{
    luil::table_config config { frozen_config(1u, true) };
    config.scroll_x = 96.0f;
    const table_view view { arrange_table(std::move(config), 200.0f, 2.0f) };
    REQUIRE(view.tree->unarranged().empty());
    luil::testing::raster_frame frame { 400, 600, luil::color_palette_for(luil::color_theme::dark), 2.0f };
    frame.draw(*view.tree, {});

    // 본문은 머리글(56) 아래 가로 막대(32) 위다. 고정 구역은 물리 [0, 200)이고 경계선은 [198, 200)이다.
    const luil::rect_f fixed_zone { 0.0f, 56.0f, 198.0f, 512.0f };
    const luil::rect_f flowing_zone { 200.0f, 56.0f, 168.0f, 512.0f };
    REQUIRE(frame.count_color(fixed_zone, flowing_color) == 0);
    REQUIRE(frame.count_color(fixed_zone, fixed_color) > 0);
    REQUIRE(frame.count_color(flowing_zone, flowing_color) > 0);
    REQUIRE(frame.count_color(flowing_zone, fixed_color) == 0);
    // 경계선은 마지막 고정 칸의 오른쪽 끝 한 획(물리 2픽셀)이고 본문 높이만큼 이어진다.
    const luil::rect_f line { 198.0f, 56.0f, 2.0f, 512.0f };
    const luil::ui_color drawn_line { over(frame.palette().divider, fixed_color) };
    int line_pixels { 0 };
    for (int y = 56; y < 568; ++y)
        for (int x = 198; x < 200; ++x)
            if (near_color(frame.pixel_at(x, y), drawn_line))
                ++line_pixels;
    REQUIRE(line_pixels == 2 * 512);
    REQUIRE(frame.count_color(line, fixed_color) == 0);

    // 고정이 없으면 같은 자리에 선이 없다.
    luil::table_config plain_config { frozen_config(0u, true) };
    plain_config.scroll_x = 96.0f;
    const table_view plain { arrange_table(std::move(plain_config), 200.0f, 2.0f) };
    luil::testing::raster_frame plain_frame { 400, 600, luil::color_palette_for(luil::color_theme::dark), 2.0f };
    plain_frame.draw(*plain.tree, {});
    REQUIRE(plain_frame.count_color(line, flowing_color) == 2 * 512);
    // 고정 없는 표에서는 흐르는 칸이 같은 자리에 비친다 (레인이 자르는 것이다).
    REQUIRE(plain_frame.count_color(fixed_zone, flowing_color) > 0);
}

TEST_CASE("A sortable header cell carries its sort and runs the sort request when assistive technology invokes it", "[ui][table][accessibility][table-access]")
{
    luil::table_config config { make_config() };
    config.columns[0].sort = luil::sort_direction::ascending;
    const std::shared_ptr<const luil::ui_tree> tree { published(std::move(config)) };

    const luil::ui_element& name { find(*tree, { luil::ui_element_kind::table_header_cell, part(u8"name") }) };
    REQUIRE(name.accessibility().sort == luil::access_sort::ascending);
    REQUIRE(find(*tree, { luil::ui_element_kind::table_header_cell, part(u8"author") }).accessibility().sort == luil::access_sort::none);
    const std::optional<std::vector<luil::input_action>> invoked { luil::plan_access_request(name, { luil::access_command::invoke }) };
    REQUIRE(invoked.has_value());
    REQUIRE(message_at<sort_intent>(*invoked, 0) != nullptr);
    REQUIRE(message_at<sort_intent>(*invoked, 0)->column == u8"name");

    // 정렬할 수 없는 열은 방향이 그려져 있어도 정렬 상태를 싣지 않고 실행이 없다.
    const luil::ui_element& revision { find(*tree, { luil::ui_element_kind::table_header_cell, part(u8"revision") }) };
    REQUIRE_FALSE(revision.accessibility().sort.has_value());
    REQUIRE_FALSE(luil::plan_access_request(revision, { luil::access_command::invoke }).has_value());

    // 표가 정렬을 받지 않으면(`sort_request`가 없으면) 어느 칸도 정렬할 수 없다.
    luil::table_config unsorted { make_config() };
    unsorted.sort_request = nullptr;
    const std::shared_ptr<const luil::ui_tree> plain { published(std::move(unsorted)) };
    REQUIRE_FALSE(find(*plain, { luil::ui_element_kind::table_header_cell, part(u8"name") }).accessibility().sort.has_value());
}

TEST_CASE("A column grip reads its width as a range and sets an absolute width", "[ui][table][accessibility][table-access]")
{
    struct width_intent
    {
        std::u8string column {};
        float width { 0.0f };
    };
    luil::table_config config { make_config() };
    config.resize_column_to = [](const std::u8string& column, const float width) { return luil::make_app_action(width_intent { column, width }); };
    const std::shared_ptr<const luil::ui_tree> tree { published(std::move(config)) };
    const luil::ui_element& grip { find(*tree, { luil::ui_element_kind::table_column_grip, part(u8"name") }) };

    const luil::access_info info { grip.accessibility() };
    REQUIRE(info.role == luil::access_role::handle);
    REQUIRE(info.name == u8"이름");
    REQUIRE(info.range.has_value());
    REQUIRE(info.range->minimum == 80.0f);
    REQUIRE(info.range->value == 160.0f);
    REQUIRE(info.range->maximum == luil::table_access_max_width);

    const auto set = [&grip](const float value) { return luil::plan_access_request(grip, { luil::access_command::set_value, value }); };
    const std::optional<std::vector<luil::input_action>> widened { set(220.0f) };
    REQUIRE(widened.has_value());
    REQUIRE(message_at<width_intent>(*widened, 0) != nullptr);
    REQUIRE(message_at<width_intent>(*widened, 0)->column == u8"name");
    REQUIRE(message_at<width_intent>(*widened, 0)->width == 220.0f);
    // 최소 폭 아래는 최소 폭이다. 지금 폭과 같으면 할 일이 없다 (값을 정할 수 있다는 답이다).
    REQUIRE(message_at<width_intent>(*set(10.0f), 0)->width == 80.0f);
    REQUIRE(set(160.0f).has_value());
    REQUIRE(set(160.0f)->empty());
    REQUIRE_FALSE(set(std::numeric_limits<float>::quiet_NaN()).has_value());

    // 최소 폭보다 작게 시작한 열도 지금 폭을 읽고 최소 폭으로 넓힐 수 있다.
    luil::table_config narrow { make_config() };
    narrow.columns.front().width = 20.0f;
    narrow.columns.front().min_width = 40.0f;
    narrow.resize_column_to = [](const std::u8string& column, const float width) {
        return luil::make_app_action(width_intent { column, width });
    };
    const auto narrow_tree { published(std::move(narrow)) };
    const auto& narrow_grip { find(*narrow_tree, { luil::ui_element_kind::table_column_grip, part(u8"name") }) };
    const auto range { narrow_grip.accessibility().range };
    REQUIRE(range.has_value());
    REQUIRE(range->minimum == 20.0f);
    REQUIRE(range->value == 20.0f);
    const auto restore { luil::plan_access_request(narrow_grip, { luil::access_command::set_value, 40.0f }) };
    REQUIRE(restore.has_value());
    REQUIRE(message_at<width_intent>(*restore, 0) != nullptr);
    REQUIRE(message_at<width_intent>(*restore, 0)->width == 40.0f);
    const auto shrink { luil::plan_access_request(narrow_grip, { luil::access_command::set_value, 10.0f }) };
    REQUIRE(shrink.has_value());
    REQUIRE(shrink->empty());

    // 절대 메시지가 없으면 폭은 읽기 전용이다. 범위는 그대로 읽힌다.
    const std::shared_ptr<const luil::ui_tree> plain { published(make_config()) };
    const luil::ui_element& fixed { find(*plain, { luil::ui_element_kind::table_column_grip, part(u8"name") }) };
    REQUIRE(fixed.accessibility().range.has_value());
    REQUIRE_FALSE(luil::plan_access_request(fixed, { luil::access_command::set_value, 200.0f }).has_value());
}

TEST_CASE("A frozen column grip widens only as far as a drag can", "[ui][table][accessibility][table-access][frozen]")
{
    struct width_intent
    {
        std::u8string column {};
        float width { 0.0f };
    };
    luil::table_config config { frozen_config() };
    config.resize_column_to = [](const std::u8string& column, const float width) { return luil::make_app_action(width_intent { column, width }); };
    const table_view view { arrange_table(std::move(config)) };
    const luil::ui_element& grip { find(*view.tree, { luil::ui_element_kind::table_column_grip, part(u8"name") }) };
    // 고정 100, 가로 창 184라 흐르는 창이 한 걸음(48)까지 좁아지는 폭 136이 한도다. 줄이는 것은 막지 않는다.
    const std::optional<std::vector<luil::input_action>> widened { luil::plan_access_request(grip, { luil::access_command::set_value, 300.0f }) };
    REQUIRE(message_at<width_intent>(*widened, 0)->width == 136.0f);
    const std::optional<std::vector<luil::input_action>> narrowed { luil::plan_access_request(grip, { luil::access_command::set_value, 70.0f }) };
    REQUIRE(message_at<width_intent>(*narrowed, 0)->width == 70.0f);
}

TEST_CASE("Header separators stand on every column, only on draggable edges, or nowhere", "[ui][table][raster][table-look]")
{
    REQUIRE(luil::table_config {}.header_separators == luil::table_header_separators::all);
    // 열 경계는 논리 160·250·320이다. 표가 400 폭이라 모두 보인다. 작성자 열은 끌 수 없다.
    const auto separators = [](const luil::table_header_separators mode, const bool resizable_table, const float scale) {
        luil::table_config config { make_config() };
        config.columns[1].resizable = false;
        config.header_separators = mode;
        if (!resizable_table)
            config.resize_column = nullptr;
        const table_view view { arrange_table(std::move(config), 400.0f, scale) };
        luil::testing::raster_frame frame { static_cast<int>(400.0f * scale), static_cast<int>(300.0f * scale), luil::color_palette_for(luil::color_theme::dark), scale };
        frame.draw(*view.tree, {});
        // 선은 칸 오른쪽 끝 한 획이고 칸 높이에서 위아래 4씩 비운다. 세 칸 왼쪽 바탕과 다른 줄을 센다.
        std::vector<bool> drawn {};
        for (const float edge : { 160.0f, 250.0f, 320.0f })
        {
            const int x { static_cast<int>(edge * scale) - 1 };
            int lines { 0 };
            for (int y = static_cast<int>(6.0f * scale); y < static_cast<int>(22.0f * scale); ++y)
                if (frame.pixel_at(x, y) != frame.pixel_at(x - static_cast<int>(3.0f * scale), y))
                    ++lines;
            drawn.push_back(lines == static_cast<int>(16.0f * scale));
            REQUIRE((lines == 0 || lines == static_cast<int>(16.0f * scale)));
        }
        return drawn;
    };
    for (const float scale : { 1.0f, 1.5f, 2.0f })
    {
        CAPTURE(scale);
        REQUIRE(separators(luil::table_header_separators::all, true, scale) == std::vector<bool> { true, true, true });
        REQUIRE(separators(luil::table_header_separators::resizable_only, true, scale) == std::vector<bool> { true, false, true });
        // 표가 끌기를 받지 않으면 끌 수 있는 경계가 없다.
        REQUIRE(separators(luil::table_header_separators::resizable_only, false, scale) == std::vector<bool> { false, false, false });
        REQUIRE(separators(luil::table_header_separators::none, true, scale) == std::vector<bool> { false, false, false });
    }

    // 선이 없어도 손잡이는 그대로 끌 수 있다.
    luil::table_config config { make_config() };
    config.header_separators = luil::table_header_separators::none;
    const std::shared_ptr<const luil::ui_tree> tree { published(std::move(config)) };
    REQUIRE(find(*tree, { luil::ui_element_kind::table_column_grip, part(u8"name") }).pointer_drag() != nullptr);
}

TEST_CASE("A column access name reads on its header cell and grip instead of the visible header", "[ui][table][accessibility][table-access]")
{
    luil::table_config config { make_config() };
    config.columns[0].header = u8"";
    config.columns[0].access_name = u8"선택";
    config.columns[1].access_name = u8"올린 사람";
    const std::shared_ptr<const luil::ui_tree> tree { published(std::move(config)) };
    REQUIRE(find(*tree, { luil::ui_element_kind::table_header_cell, part(u8"name") }).accessibility().name == u8"선택");
    REQUIRE(find(*tree, { luil::ui_element_kind::table_column_grip, part(u8"name") }).accessibility().name == u8"선택");
    REQUIRE(find(*tree, { luil::ui_element_kind::table_header_cell, part(u8"author") }).accessibility().name == u8"올린 사람");
    // 비우면 머리글 글이다.
    REQUIRE(find(*tree, { luil::ui_element_kind::table_header_cell, part(u8"revision") }).accessibility().name == u8"리비전");

    luil::table_column column {};
    column.header = u8"상태";
    REQUIRE(luil::table_column_access_name(column) == u8"상태");
    column.access_name = u8"빌드 상태";
    REQUIRE(luil::table_column_access_name(column) == u8"빌드 상태");
}

TEST_CASE("A column padding replaces the shared cell padding and bad values fall back", "[ui][table][table-look]")
{
    luil::table_column column {};
    REQUIRE(luil::table_column_padding(column) == luil::table_cell_padding);
    column.cell_padding = 4.0f;
    REQUIRE(luil::table_column_padding(column) == 4.0f);
    column.cell_padding = 0.0f;
    REQUIRE(luil::table_column_padding(column) == 0.0f);
    column.cell_padding = -3.0f;
    REQUIRE(luil::table_column_padding(column) == luil::table_cell_padding);
    column.cell_padding = std::numeric_limits<float>::infinity();
    REQUIRE(luil::table_column_padding(column) == luil::table_cell_padding);
    column.cell_padding = std::numeric_limits<float>::quiet_NaN();
    REQUIRE(luil::table_column_padding(column) == luil::table_cell_padding);

    // 폭 22인 글은 30 폭 칸에 여백 4로는 들어가고 8로는 넘친다 — 넘치면 시작에 서서 잘린다.
    REQUIRE(luil::table_cell_text_left(luil::column_align::center, 0.0f, 30.0f, 4.0f, 22.0f) == 4.0f);
    REQUIRE(luil::table_cell_text_left(luil::column_align::end, 0.0f, 30.0f, 4.0f, 22.0f) == 4.0f);
    REQUIRE(luil::table_cell_text_left(luil::column_align::end, 0.0f, 30.0f, 8.0f, 22.0f) == 8.0f);
    REQUIRE(luil::table_cell_text_left(luil::column_align::center, 0.0f, 30.0f, 8.0f, 22.0f) == 8.0f);
}

TEST_CASE("Center alignment puts fitting text in the middle of the padded cell and overflow at the start", "[ui][table][table-look]")
{
    for (const float scale : { 1.0f, 1.5f, 2.0f })
    {
        CAPTURE(scale);
        const float padding { luil::table_cell_padding * scale };
        const float cell_x { 100.0f * scale };
        const float cell_width { 60.0f * scale };
        const float text { 10.0f * scale };
        // 글 자리(여백 안쪽) 가운데다.
        REQUIRE(luil::table_cell_text_left(luil::column_align::center, cell_x, cell_width, padding, text) == cell_x + (cell_width - text) / 2.0f);
        REQUIRE(luil::table_cell_text_left(luil::column_align::start, cell_x, cell_width, padding, text) == cell_x + padding);
        REQUIRE(luil::table_cell_text_left(luil::column_align::end, cell_x, cell_width, padding, text) == cell_x + cell_width - padding - text);
        REQUIRE(luil::table_cell_text_left(luil::column_align::center, cell_x, cell_width, padding, cell_width) == cell_x + padding);
    }

    // 가운데 정렬 열과 머리글이 그리기 끝까지 돈다 (글꼴이 없어 픽셀은 보지 않는다).
    luil::table_config config { make_config() };
    config.columns[1].align = luil::column_align::center;
    config.columns[1].cell_padding = 2.0f;
    config.columns[2].align = luil::column_align::center;
    config.columns[2].elide = luil::text_elide::middle;
    const table_view view { arrange_table(std::move(config), 400.0f, 1.5f) };
    luil::testing::raster_frame frame { 600, 450, luil::color_palette_for(luil::color_theme::dark), 1.5f };
    frame.draw(*view.tree, {});
    REQUIRE(view.tree->unarranged().empty());
}

TEST_CASE("The scrollbar decision a table publishes matches the bars its arrange stands", "[ui][table][scrollbar][table-scrollbars]")
{
    struct shape
    {
        std::size_t rows { 20u };
        float columns { 0.0f };
        bool scroll_rows { true };
        bool scroll_columns { true };
        bool weighted { false };
        float width { 200.0f };
        luil::table_scrollbars expected {};
    };
    const std::vector<shape> shapes {
        // 행(400)이 본문(272)보다 길고, 열(320)이 세로 막대를 뺀 창(184)보다 넓다.
        { .expected = { true, true } },
        // 열 150·행 200은 둘 다 들어간다.
        { .rows = 10u, .columns = 150.0f, .expected = { false, false } },
        // 행만 넘친다.
        { .columns = 150.0f, .expected = { true, false } },
        // 열만 넘쳐 가로 막대가 서고, 그 막대가 본문을 낮춰 행(260)이 넘친다.
        { .rows = 13u, .expected = { true, true } },
        // 열(310)이 넘쳐도 행(200)은 막대가 선 본문(256)에 들어간다.
        { .rows = 10u, .columns = 310.0f, .expected = { false, true } },
        // 열 190은 창(200)에 들어가지만, 행이 넘쳐 세로 막대가 서면 창(184)을 넘친다.
        { .columns = 190.0f, .expected = { true, true } },
        { .rows = 10u, .columns = 190.0f, .expected = { false, false } },
        // 흘릴 메시지가 없으면 그 막대는 서지 않는다.
        { .scroll_rows = false, .expected = { false, true } },
        { .scroll_columns = false, .expected = { true, false } },
        // 비율 열은 창을 나눠 가지므로 최소 폭(80 + 160) 밑으로 눌릴 때만 넘친다.
        { .weighted = true, .expected = { true, true } },
        { .weighted = true, .width = 400.0f, .expected = { true, false } },
    };
    for (const shape& entry : shapes)
    {
        for (const float scale : { 1.0f, 1.5f, 2.0f })
        {
            luil::table_config config { make_config() };
            config.rows.items.resize(entry.rows);
            // 열 폭의 합을 바꾼다 (뒤 두 열 50씩, 나머지는 첫 열). 0이면 기본 열(320)이다.
            if (entry.columns > 0.0f)
            {
                config.columns[0].width = entry.columns - 100.0f;
                config.columns[1].width = 50.0f;
                config.columns[2].width = 50.0f;
            }
            if (entry.weighted)
                config.columns[0].weight = 1.0f;
            if (entry.scroll_rows == false)
                config.rows.scroll = {};
            if (entry.scroll_columns == false)
                config.scroll_horizontal = {};
            const float body_height { static_cast<float>(entry.rows) * config.rows.row_height };
            const luil::table_scrollbars decided { luil::table_scrollbars_for(config, body_height, entry.width * scale, 300.0f * scale, scale) };
            CAPTURE(entry.rows, entry.columns, entry.scroll_rows, entry.scroll_columns, entry.weighted, entry.width, scale);
            REQUIRE(decided == entry.expected);

            auto owned { std::make_unique<luil::table_element>(std::move(config)) };
            const luil::table_element* const table { owned.get() };
            const luil::ui_tree tree { luil::make_arranged_tree(std::move(owned), { 0.0f, 0.0f, entry.width * scale, 300.0f * scale }, scale) };
            REQUIRE(tree.unarranged().empty());
            const bool horizontal { table->horizontal_bar() != nullptr && table->horizontal_bar()->visible() };
            const luil::ui_element* const vertical { tree.find({ luil::ui_element_kind::scroll_area_bar, u8"files" }) };
            REQUIRE(horizontal == decided.horizontal);
            REQUIRE((vertical != nullptr && vertical->visible()) == decided.vertical);
        }
    }

    // 막대를 끈 표는 가로 막대를 세우지 않고, 늘 세우는 표는 열이 들어가도 세운다.
    luil::table_config never { make_config() };
    never.horizontal_bar = luil::scrollbar_visibility::never;
    REQUIRE(luil::table_scrollbars_for(never, 400.0f, 200.0f, 300.0f).horizontal == false);
    luil::table_config always { make_config() };
    always.columns[0].width = 20.0f;
    always.horizontal_bar = luil::scrollbar_visibility::always;
    always.rows.bar = luil::scrollbar_visibility::always;
    REQUIRE(luil::table_scrollbars_for(always, 0.0f, 200.0f, 300.0f) == luil::table_scrollbars { true, true });
    always.rows.bar = luil::scrollbar_visibility::never;
    REQUIRE(luil::table_scrollbars_for(always, 4000.0f, 200.0f, 300.0f) == luil::table_scrollbars { false, true });
}

TEST_CASE("Three equal columns divide the available width without an extra bar", "[ui][table][column-weight][scrollbar]")
{
    auto config { make_config() };
    REQUIRE(config.columns.size() == 3u);
    for (auto& column : config.columns)
    {
        column.weight = 1.0f;
        column.min_width = 40.0f;
    }
    config.rows.items.resize(16);
    config.rows.row_height = 17.0f;
    for (const float scale : { 1.0f, 1.25f, 1.5f, 2.0f })
    {
        for (const float available : { 301.0f, 302.0f })
        {
            const auto widths { luil::table_column_widths(config.columns, available, scale) };
            const auto bars { luil::table_scrollbars_for(config, 272.0f, available * scale, 300.0f * scale, scale, desktop_metrics()) };
            CAPTURE(available, scale, widths, bars.horizontal, bars.vertical);
            REQUIRE(widths.size() == 3u);
            CHECK(widths[0] == std::round(available * scale / 3.0f) / scale);
            CHECK(widths[0] + widths[1] == std::round(2.0f * available * scale / 3.0f) / scale);
            CHECK(widths[0] + widths[1] + widths[2] == available);
            CHECK_FALSE(bars.horizontal);
            CHECK_FALSE(bars.vertical);
            const table_view view { arrange_table(config, available, scale) };
            CHECK(view.table->viewport_width() == available);
            CHECK(view.table->content_width() == available);
            CHECK_FALSE(view.table->horizontal_bar()->visible());
        }
    }

    // 소수인 최소 폭과 뒤의 고정 폭도 앞 경계를 반올림할 때 남겨 둔다.
    config.columns[0].min_width = 40.25f;
    config.columns[1].min_width = 40.75f;
    config.columns[2].weight = 0.0f;
    config.columns[2].width = 19.5f;
    const std::vector<float> minimum { 40.25f, 40.75f, 19.5f };
    REQUIRE(luil::table_column_widths(config.columns, 100.5f) == minimum);
    REQUIRE(luil::table_column_widths(config.columns, 100.0f) == minimum);
    REQUIRE(luil::table_scrollbars_for(config, 272.0f, 100.5f, 300.0f, 1.0f, desktop_metrics()) == luil::table_scrollbars { false, false });
    REQUIRE(luil::table_scrollbars_for(config, 272.0f, 100.0f, 300.0f, 1.0f, desktop_metrics()) == luil::table_scrollbars { true, true });
}

namespace {
    struct header_intent
    {
        std::u8string column {};
    };

    struct reorder_intent
    {
        std::u8string moved {};
        std::u8string target {};
    };

    struct resize_to_intent
    {
        std::u8string column {};
        float width { 0.0f };
    };

    struct menu_intent
    {
        std::u8string column {};
        float x { 0.0f };
        float y { 0.0f };
    };

    struct row_menu_intent
    {
        std::u8string key {};
    };

    // 머리글 줄이 화살표 이동에 드는 표다. `header`가 비었으면 커서는 본문에 있다.
    [[nodiscard]] luil::table_config header_config(const std::u8string& header)
    {
        luil::table_config config { make_config() };
        config.header_column = header;
        config.move_header_column = [](const std::u8string& column) { return luil::make_app_action(header_intent { column }); };
        config.reorder_column = [](const std::u8string& moved, const std::u8string& target) { return luil::make_app_action(reorder_intent { moved, target }); };
        return config;
    }

    // 새로 지은 표의 본문에 초점을 두고 키 하나를 보낸다.
    [[nodiscard]] std::vector<luil::input_action> keyed(luil::table_config config, const luil::key_code key, const bool control = false, const bool shift = false, const bool alt = false)
    {
        luil::interaction_controller controller {};
        controller.set_tree(published(std::move(config)));
        focus_body(controller);
        return controller.process(luil::key_pressed_event { key, control, shift, alt, false, at(10) });
    }

    // Ctrl+Shift+→다. `repeat`이면 누르고 있는 동안의 자동 반복이다.
    [[nodiscard]] luil::key_pressed_event reorder_chord(const bool repeat = false)
    {
        luil::key_pressed_event event { luil::key_code::arrow_right, true, true, false, false, at(10) };
        event.repeat = repeat;
        return event;
    }

    // 작성자 열을 앞으로 옮긴 순서의 표다. 머리글 커서는 옮겨진 이름 열을 따라간다.
    [[nodiscard]] luil::table_config moved_header_config()
    {
        luil::table_config config { header_config(u8"name") };
        std::swap(config.columns[0], config.columns[1]);
        return config;
    }

    // 모든 키를 자기 명령으로 쓰는 앱이다.
    class command_policy final : public luil::interaction_policy
    {
    public:
        [[nodiscard]] std::vector<luil::input_action> on_key(const luil::ui_tree*, const luil::key_pressed_event&, const luil::interaction_snapshot&) override
        {
            return { luil::make_app_action(select_all_intent {}) };
        }
    };

    // 행을 고르거나 옮기거나 실행하지 않고 정렬만 되는 표다.
    [[nodiscard]] luil::table_config read_only_config(const std::u8string& header)
    {
        luil::table_config config { header_config(header) };
        config.rows.move = nullptr;
        return config;
    }

    // 그 자리를 누르고 뗀다. 두 이벤트가 낸 것을 차례로 담는다.
    [[nodiscard]] std::vector<luil::input_action> click(luil::interaction_controller& controller, const float x, const float y)
    {
        std::vector<luil::input_action> actions { controller.process(luil::pointer_pressed_event { x, y, luil::pointer_button::left, at(20) }) };
        for (luil::input_action& action : controller.process(luil::pointer_released_event { x, y, luil::pointer_button::left, at(25) }))
            actions.push_back(std::move(action));
        return actions;
    }

    // 낸 것이 머리글 커서를 `column`으로 옮기자는 메시지인가.
    [[nodiscard]] bool moves_header(const std::vector<luil::input_action>& actions, const std::u8string& column)
    {
        const header_intent* const moved { message_at<header_intent>(actions, 0) };
        return moved != nullptr && moved->column == column;
    }
}

TEST_CASE("Up on the first row enters the table header", "[ui][table][keys][table-header-keys]")
{
    REQUIRE(moves_header(keyed(header_config({}), luil::key_code::arrow_up), u8"name"));

    // 셀 커서가 있으면 그 열로 들어간다.
    luil::table_config cells { header_config({}) };
    cells.cell_column = u8"author";
    REQUIRE(moves_header(keyed(std::move(cells), luil::key_code::arrow_up), u8"author"));

    // 첫 행이 아니면 ↑는 행의 것이다.
    luil::table_config second { header_config({}) };
    second.rows.cursor = u8"row-b";
    const std::vector<luil::input_action> upward { keyed(std::move(second), luil::key_code::arrow_up) };
    REQUIRE(message_at<move_intent>(upward, 0) != nullptr);
    REQUIRE(message_at<move_intent>(upward, 0)->key == u8"row-a");

    // 고를 수 없는 줄이 앞에 있으면 첫 활성 행이 첫 행이다.
    luil::table_config titled { header_config({}) };
    titled.rows.items[0].enabled = false;
    titled.rows.cursor = u8"row-b";
    REQUIRE(moves_header(keyed(std::move(titled), luil::key_code::arrow_up), u8"name"));

    // 수식 키와 함께인 ↑는 들어가지 않는다.
    REQUIRE(keyed(header_config({}), luil::key_code::arrow_up, true).empty());
    REQUIRE(keyed(header_config({}), luil::key_code::arrow_up, false, false, true).empty());

    // 행이 없는 표도 머리글에 닿는다.
    luil::table_config empty { header_config({}) };
    empty.rows.items.clear();
    REQUIRE(moves_header(keyed(std::move(empty), luil::key_code::arrow_up), u8"name"));

    // 행 커서를 옮기지 않고 실행만 받는 본문도 같다.
    luil::table_config run_only { header_config({}) };
    run_only.rows.move = nullptr;
    run_only.rows.activate = [](const std::u8string& key) { return luil::make_app_action(move_intent { key }); };
    REQUIRE(moves_header(keyed(std::move(run_only), luil::key_code::arrow_up), u8"name"));

    // 머리글 이동을 켜지 않았거나 편집 중이면 지금과 같다.
    REQUIRE(keyed(make_config(), luil::key_code::arrow_up).empty());
    luil::table_config editing { header_config(u8"name") };
    editing.editing = luil::table_cell_ref { u8"row-a", u8"name" };
    const std::shared_ptr<const luil::ui_tree> editing_tree { published(std::move(editing)) };
    REQUIRE(find(*editing_tree, { luil::ui_element_kind::table, u8"files" }).key_hints().empty());
    REQUIRE(find(*editing_tree, { luil::ui_element_kind::table, u8"files" }).focus_leave_action() == nullptr);
}

TEST_CASE("Entering the header brings the first column in sight into view", "[ui][table][keys][table-header-keys]")
{
    // 앞 열이 80이라 끝까지(76) 흘려도 창 왼쪽에 걸치고, 더 좁히면(40) 창 밖으로 나간다.
    luil::table_config scrolled { header_config({}) };
    scrolled.columns[0].width = 40.0f;
    scrolled.columns[0].min_width = 20.0f;
    scrolled.columns[1].width = 120.0f;
    scrolled.columns[2].width = 120.0f;
    scrolled.scroll_x = 60.0f;
    const std::vector<luil::input_action> entered { keyed(std::move(scrolled), luil::key_code::arrow_up) };
    REQUIRE(moves_header(entered, u8"author"));
    REQUIRE(message_at<scroll_x_intent>(entered, 1) != nullptr);
    REQUIRE(message_at<scroll_x_intent>(entered, 1)->delta == -20.0f);
}

TEST_CASE("Header keys move between columns, sort, and return to the rows", "[ui][table][keys][table-header-keys]")
{
    // → 는 옆 열이고, 창 밖으로 넘친 열은 들인다. 작성자 열의 끝(250)이 창(184)보다 66 뒤다.
    const std::vector<luil::input_action> right { keyed(header_config(u8"name"), luil::key_code::arrow_right) };
    REQUIRE(moves_header(right, u8"author"));
    REQUIRE(message_at<scroll_x_intent>(right, 1) != nullptr);
    REQUIRE(message_at<scroll_x_intent>(right, 1)->delta == 66.0f);
    REQUIRE(moves_header(keyed(header_config(u8"author"), luil::key_code::arrow_left), u8"name"));
    // 끝에서는 키만 삼킨다.
    REQUIRE(keyed(header_config(u8"name"), luil::key_code::arrow_left).empty());
    REQUIRE(keyed(header_config(u8"revision"), luil::key_code::arrow_right).empty());
    REQUIRE(moves_header(keyed(header_config(u8"author"), luil::key_code::home), u8"name"));
    REQUIRE(moves_header(keyed(header_config(u8"name"), luil::key_code::end), u8"revision"));

    // ↓는 본문으로 돌아간다. 행 커서는 그대로다.
    const std::vector<luil::input_action> down { keyed(header_config(u8"author"), luil::key_code::arrow_down) };
    REQUIRE(down.size() == 1u);
    REQUIRE(moves_header(down, u8""));

    // 머리글에 선 동안 행의 키는 쉰다.
    for (const luil::key_code key : { luil::key_code::arrow_up, luil::key_code::page_up, luil::key_code::page_down, luil::key_code::f2 })
        REQUIRE(keyed(header_config(u8"name"), key).empty());

    // Enter와 Space는 정렬이다. 정렬할 수 없는 열은 삼킨다.
    for (const luil::key_code key : { luil::key_code::enter, luil::key_code::space })
    {
        const std::vector<luil::input_action> sorted { keyed(header_config(u8"author"), key) };
        REQUIRE(message_at<sort_intent>(sorted, 0) != nullptr);
        REQUIRE(message_at<sort_intent>(sorted, 0)->column == u8"author");
        REQUIRE(keyed(header_config(u8"revision"), key).empty());

        // 본문이 Enter·Space를 실행으로 쓰는 표에서도 같고, 본문에서는 그대로 실행이다.
        luil::table_config runs { header_config(u8"author") };
        runs.rows.activate = [](const std::u8string& row) { return luil::make_app_action(cell_intent { u8"run", { row, {} } }); };
        luil::table_config rows { runs };
        rows.header_column.clear();
        REQUIRE(message_at<sort_intent>(keyed(std::move(runs), key), 0) != nullptr);
        const std::vector<luil::input_action> ran { keyed(std::move(rows), key) };
        REQUIRE(message_at<cell_intent>(ran, 0) != nullptr);
    }

    // 없는 열을 가리키면 커서는 본문에 있다.
    const std::vector<luil::input_action> stale { keyed(header_config(u8"gone"), luil::key_code::arrow_down) };
    REQUIRE(message_at<move_intent>(stale, 0) != nullptr);

    // 셀 탐색이 켜진 표의 머리글에서 ←·→는 셀 커서가 아니라 머리글 커서다.
    luil::table_config cells { header_config(u8"name") };
    cells.cell_column = u8"name";
    cells.move_column = [](const std::u8string& column) { return luil::make_app_action(column_intent { column }); };
    REQUIRE(moves_header(keyed(std::move(cells), luil::key_code::arrow_right), u8"author"));
}

TEST_CASE("The table header adds no Tab stop and typing does not move the rows", "[ui][table][keys][table-header-keys]")
{
    const std::shared_ptr<const luil::ui_tree> tree { published(header_config(u8"name")) };
    for (const std::u8string key : { u8"name", u8"author", u8"revision" })
    {
        REQUIRE_FALSE(find(*tree, { luil::ui_element_kind::table_header_cell, part(key) }).focusable());
        REQUIRE_FALSE(find(*tree, { luil::ui_element_kind::table_column_position, part(key) }).focusable());
    }

    editor_policy policy {};
    luil::interaction_controller controller { &policy };
    controller.set_tree(tree);
    focus_body(controller);
    REQUIRE(controller.process(luil::character_typed_event { U'r', at(10) }).empty());
    // 같은 글자가 본문에서는 행 커서를 옮긴다.
    luil::interaction_controller rows {};
    rows.set_tree(published(header_config({})));
    focus_body(rows);
    REQUIRE(message_at<move_intent>(rows.process(luil::character_typed_event { U'r', at(10) }), 0) != nullptr);
    REQUIRE(policy.keys == 0);
}

TEST_CASE("A table without row actions is a Tab stop when its header takes keys", "[ui][table][keys][table-header-keys]")
{
    const luil::ui_element_id body { luil::ui_element_kind::virtual_list, u8"files" };
    luil::interaction_controller controller {};
    controller.set_tree(published(read_only_config({})));
    focus_body(controller);
    REQUIRE(moves_header(controller.process(press(luil::key_code::arrow_up, 10)), u8"name"));

    controller.set_tree(published(read_only_config(u8"name")));
    const std::vector<luil::input_action> sorted { controller.process(press(luil::key_code::enter, 20)) };
    REQUIRE(sorted.size() == 1u);
    REQUIRE(message_at<sort_intent>(sorted, 0) != nullptr);
    REQUIRE(message_at<sort_intent>(sorted, 0)->column == u8"name");
    REQUIRE(moves_header(controller.process(press(luil::key_code::arrow_right, 30)), u8"author"));
    REQUIRE(moves_header(controller.process(press(luil::key_code::arrow_down, 40)), u8""));

    // 머리글을 키로 다루지 않는 표와, 갈 열이 없는 표는 자리가 아니다.
    luil::table_config silent { read_only_config({}) };
    silent.move_header_column = nullptr;
    REQUIRE(published(std::move(silent))->focus_order().empty());
    luil::table_config bare { read_only_config({}) };
    bare.columns.clear();
    REQUIRE(published(std::move(bare))->focus_order().empty());

    // 행 동작이 있는 표의 Tab 차례는 머리글 키와 상관없이 같다.
    REQUIRE(published(make_config())->focus_order() == std::vector<luil::ui_element_id> { body });
    REQUIRE(published(header_config({}))->focus_order() == std::vector<luil::ui_element_id> { body });

    // 보조 기술이 읽는 역할과 이름은 자리가 되어도 같다.
    luil::table_config unnamed { read_only_config({}) };
    unnamed.move_header_column = nullptr;
    const luil::access_info before { find(*published(std::move(unnamed)), body).accessibility() };
    const luil::access_info after { find(*published(read_only_config({})), body).accessibility() };
    REQUIRE(after.role == before.role);
    REQUIRE(after.name == before.name);
}

TEST_CASE("Alt and an arrow resize the header column within the drag limits", "[ui][table][keys][table-header-keys]")
{
    const auto resize = [](luil::table_config config, const luil::key_code key) { return keyed(std::move(config), key, false, false, true); };
    const std::vector<luil::input_action> wider { resize(header_config(u8"name"), luil::key_code::arrow_right) };
    REQUIRE(wider.size() == 2u);
    REQUIRE(message_at<resize_intent>(wider, 0) != nullptr);
    REQUIRE(message_at<resize_intent>(wider, 0)->column == u8"name");
    REQUIRE(message_at<resize_intent>(wider, 0)->delta == luil::table_key_resize_step);
    REQUIRE(message_at<resize_end_intent>(wider, 1) != nullptr);
    REQUIRE(message_at<resize_end_intent>(wider, 1)->column == u8"name");
    REQUIRE(message_at<resize_intent>(resize(header_config(u8"name"), luil::key_code::arrow_left), 0)->delta == -luil::table_key_resize_step);

    // 최소 폭(80)까지만 줄이고, 닿았으면 키만 삼킨다.
    luil::table_config near { header_config(u8"name") };
    near.columns[0].width = 84.0f;
    REQUIRE(message_at<resize_intent>(resize(std::move(near), luil::key_code::arrow_left), 0)->delta == -4.0f);
    luil::table_config narrowest { header_config(u8"name") };
    narrowest.columns[0].width = 80.0f;
    REQUIRE(resize(std::move(narrowest), luil::key_code::arrow_left).empty());

    // 절대 메시지가 있으면 그 폭을 낸다.
    luil::table_config absolute { header_config(u8"name") };
    absolute.resize_column_to = [](const std::u8string& column, const float width) { return luil::make_app_action(resize_to_intent { column, width }); };
    const std::vector<luil::input_action> set { resize(std::move(absolute), luil::key_code::arrow_right) };
    REQUIRE(message_at<resize_to_intent>(set, 0) != nullptr);
    REQUIRE(message_at<resize_to_intent>(set, 0)->width == 168.0f);
    REQUIRE(message_at<resize_end_intent>(set, 1) != nullptr);

    // 넓힌 열의 끝이 창 밖이면 들인다. 작성자 열의 끝(258)이 창(184)보다 74 뒤다.
    luil::table_config outside { header_config(u8"author") };
    const std::vector<luil::input_action> revealed { resize(std::move(outside), luil::key_code::arrow_right) };
    REQUIRE(message_at<scroll_x_intent>(revealed, 2) != nullptr);
    REQUIRE(message_at<scroll_x_intent>(revealed, 2)->delta == 74.0f);

    // 고정 열은 끌기처럼 흐르는 창이 한 걸음(48)까지 좁아지는 폭(136)에서 멈춘다.
    const auto frozen = [&resize](const float width) {
        luil::table_config config { header_config(u8"name") };
        config.columns = frozen_layout_columns();
        config.columns[0].width = width;
        config.frozen_columns = 1u;
        return resize(std::move(config), luil::key_code::arrow_right);
    };
    REQUIRE(message_at<resize_intent>(frozen(130.0f), 0)->delta == 6.0f);
    REQUIRE(frozen(136.0f).empty());

    // 끌 수 없는 열과 폭 메시지가 없는 표는 삼킨다.
    luil::table_config fixed { header_config(u8"name") };
    fixed.columns[0].resizable = false;
    REQUIRE(resize(std::move(fixed), luil::key_code::arrow_right).empty());
    luil::table_config deaf { header_config(u8"name") };
    deaf.resize_column = nullptr;
    REQUIRE(resize(std::move(deaf), luil::key_code::arrow_right).empty());

    // 본문에 선 Alt+←·→는 앱 단축키로 흐른다.
    editor_policy policy {};
    luil::interaction_controller controller { &policy };
    controller.set_tree(published(header_config({})));
    focus_body(controller);
    static_cast<void>(controller.process(luil::key_pressed_event { luil::key_code::arrow_left, false, false, true, false, at(10) }));
    REQUIRE(policy.keys == 1);
}

TEST_CASE("Control, Shift and an arrow reorder the header column inside its zone", "[ui][table][keys][table-header-keys]")
{
    const auto reorder = [](luil::table_config config, const luil::key_code key) { return keyed(std::move(config), key, true, true); };
    const std::vector<luil::input_action> right { reorder(header_config(u8"name"), luil::key_code::arrow_right) };
    REQUIRE(message_at<reorder_intent>(right, 0) != nullptr);
    REQUIRE(message_at<reorder_intent>(right, 0)->moved == u8"name");
    REQUIRE(message_at<reorder_intent>(right, 0)->target == u8"author");
    // 옮긴 뒤의 자리(90에서 250)가 창(184) 밖이라 들인다.
    REQUIRE(message_at<scroll_x_intent>(right, 1) != nullptr);
    REQUIRE(message_at<scroll_x_intent>(right, 1)->delta == 66.0f);
    const std::vector<luil::input_action> left { reorder(header_config(u8"author"), luil::key_code::arrow_left) };
    REQUIRE(message_at<reorder_intent>(left, 0) != nullptr);
    REQUIRE(message_at<reorder_intent>(left, 0)->target == u8"name");

    REQUIRE(reorder(header_config(u8"name"), luil::key_code::arrow_left).empty());
    REQUIRE(reorder(header_config(u8"revision"), luil::key_code::arrow_right).empty());
    luil::table_config deaf { header_config(u8"name") };
    deaf.reorder_column = nullptr;
    REQUIRE(reorder(std::move(deaf), luil::key_code::arrow_right).empty());

    // 고정 열과 흐르는 열은 서로 자리를 바꾸지 않는다.
    const auto frozen = [&reorder](const std::u8string& column, const luil::key_code key) {
        luil::table_config config { header_config(column) };
        config.columns = frozen_layout_columns();
        config.frozen_columns = 1u;
        return reorder(std::move(config), key);
    };
    REQUIRE(frozen(u8"name", luil::key_code::arrow_right).empty());
    REQUIRE(frozen(u8"alpha", luil::key_code::arrow_left).empty());
    REQUIRE(message_at<reorder_intent>(frozen(u8"alpha", luil::key_code::arrow_right), 0) != nullptr);
}

TEST_CASE("A column moves by key once per published order", "[ui][table][keys][table-header-keys][reorder]")
{
    luil::interaction_controller controller {};
    controller.set_tree(published(header_config(u8"name")));
    focus_body(controller);
    REQUIRE(message_at<reorder_intent>(controller.process(reorder_chord()), 0) != nullptr);

    // 새 tree가 오기 전에는 새로 누른 키도 삼킨다. 옛 순서에서 다시 보내면 첫 옮김이 되돌아간다.
    REQUIRE(controller.process(reorder_chord()).empty());
    REQUIRE(controller.last_key_handled());

    // 옮기기 전에 지은 tree가 끼어도 누르고 있는 키는 더 기다린다.
    controller.set_tree(published(header_config(u8"name")));
    REQUIRE(controller.follow_moved_item().empty());
    REQUIRE(controller.process(reorder_chord(true)).empty());
    REQUIRE(controller.last_key_handled());

    SECTION("the moved order lets the held key go on")
    {
        controller.set_tree(published(moved_header_config()));
        REQUIRE(controller.follow_moved_item().empty());
        const std::vector<luil::input_action> next { controller.process(reorder_chord(true)) };
        REQUIRE(message_at<reorder_intent>(next, 0) != nullptr);
        REQUIRE(message_at<reorder_intent>(next, 0)->moved == u8"name");
        REQUIRE(message_at<reorder_intent>(next, 0)->target == u8"revision");
    }

    SECTION("a new press asks again for a move the app refused")
    {
        REQUIRE(message_at<reorder_intent>(controller.process(reorder_chord()), 0) != nullptr);
    }
}

TEST_CASE("App shortcuts come before the column reorder keys", "[ui][table][keys][table-header-keys][reorder]")
{
    command_policy policy {};
    luil::interaction_controller controller { &policy };
    controller.set_tree(published(header_config(u8"name")));
    focus_body(controller);
    const std::vector<luil::input_action> taken { controller.process(reorder_chord()) };
    REQUIRE(taken.size() == 1u);
    REQUIRE(message_at<select_all_intent>(taken, 0) != nullptr);

    // 순서를 바꿀 수 없는 표의 그 조합은 아무도 쓰지 않은 키다.
    luil::table_config fixed { header_config(u8"name") };
    fixed.reorder_column = nullptr;
    editor_policy passive {};
    luil::interaction_controller plain { &passive };
    plain.set_tree(published(std::move(fixed)));
    focus_body(plain);
    REQUIRE(plain.process(reorder_chord()).empty());
    REQUIRE(passive.keys == 1);
    REQUIRE_FALSE(plain.last_key_handled());
}

TEST_CASE("A moved column does not ask the app to reveal the whole table body", "[ui][table][keys][table-header-keys][reorder]")
{
    // 옮긴 열은 표가 스스로 들인다. 초점이 선 본문을 들이면 표를 담은 화면이 열을 옮길 때마다 뛴다.
    class reveal_policy final : public luil::interaction_policy
    {
    public:
        [[nodiscard]] std::vector<luil::input_action> on_focus_moved(const luil::ui_tree&, const luil::ui_element_id&) override
        {
            ++reveals;
            return {};
        }

        int reveals { 0 };
    };

    reveal_policy policy {};
    luil::interaction_controller controller { &policy };
    controller.set_tree(published(header_config(u8"name")));
    focus_body(controller);
    REQUIRE(message_at<reorder_intent>(controller.process(reorder_chord()), 0) != nullptr);
    const int before { policy.reveals };
    controller.set_tree(published(moved_header_config()));
    REQUIRE(controller.follow_moved_item().empty());
    REQUIRE(policy.reveals == before);
}

TEST_CASE("The header cursor answers its key hints", "[ui][table][keys][table-header-keys]")
{
    const std::shared_ptr<const luil::ui_tree> header { published(header_config(u8"name")) };
    const std::vector<luil::key_hint> hints { find(*header, { luil::ui_element_kind::table, u8"files" }).key_hints() };
    REQUIRE(hints.size() == 4u);
    REQUIRE(hints[0].identifier == u8"resize-column");
    REQUIRE(hints[0].keys.alt);
    REQUIRE(hints[2].identifier == u8"move-column");
    REQUIRE(hints[2].keys.control);
    REQUIRE(hints[2].keys.shift);

    const std::shared_ptr<const luil::ui_tree> rows { published(header_config({})) };
    REQUIRE(find(*rows, { luil::ui_element_kind::table, u8"files" }).key_hints().empty());
}

TEST_CASE("The keyboard context menu in the header opens the column menu at its cell", "[ui][table][keys][table-header-keys]")
{
    const auto with_menus = [](const std::u8string& column) {
        luil::table_config config { header_config(column) };
        config.column_menu = [](const std::u8string& key, const luil::ui_action_context& context) { return luil::make_app_action(menu_intent { key, context.x, context.y }); };
        config.rows.context_menu = [](const std::u8string& key, const luil::ui_action_context&) { return luil::make_app_action(row_menu_intent { key }); };
        return config;
    };
    const auto menu = [](luil::table_config config) { return keyed(std::move(config), luil::key_code::f10, false, true); };

    const std::vector<luil::input_action> header { menu(with_menus(u8"name")) };
    REQUIRE(message_at<menu_intent>(header, 0) != nullptr);
    REQUIRE(message_at<menu_intent>(header, 0)->column == u8"name");
    REQUIRE(message_at<menu_intent>(header, 0)->x == 80.0f);
    REQUIRE(message_at<menu_intent>(header, 0)->y == luil::table_header_height / 2.0f);

    // 본문에서는 행의 메뉴다.
    REQUIRE(message_at<row_menu_intent>(menu(with_menus({})), 0) != nullptr);

    // 행 메뉴가 없거나 행이 없어도 머리글의 메뉴는 열린다.
    luil::table_config plain { with_menus(u8"name") };
    plain.rows.context_menu = nullptr;
    REQUIRE(message_at<menu_intent>(menu(std::move(plain)), 0) != nullptr);
    luil::table_config empty { with_menus(u8"name") };
    empty.rows.items.clear();
    REQUIRE(message_at<menu_intent>(menu(std::move(empty)), 0) != nullptr);
}

TEST_CASE("Focus leaving the table sends the header cursor back", "[ui][table][keys][table-header-keys]")
{
    luil::interaction_controller controller {};
    controller.set_tree(published(header_config(u8"name")));
    focus_body(controller);
    const std::vector<luil::input_action> left { controller.process(luil::pointer_pressed_event { 500.0f, 500.0f, luil::pointer_button::left, at(10) }) };
    REQUIRE(controller.snapshot().focused == luil::ui_element_id {});
    REQUIRE(moves_header(left, u8""));
}

TEST_CASE("Pressing a body row sends the header cursor back", "[ui][table][keys][table-header-keys]")
{
    // 첫 행(커서)의 가운데는 머리글(28) 아래 10이다.
    const auto pressed = [](luil::table_config config, const float x = 100.0f, const float y = 38.0f) {
        luil::interaction_controller controller {};
        controller.set_tree(published(std::move(config)));
        focus_body(controller);
        return click(controller, x, y);
    };

    // 이미 커서가 선 행이라 행 메시지가 없다. 그래도 머리글 커서는 돌아온다.
    const std::vector<luil::input_action> same { pressed(header_config(u8"name")) };
    REQUIRE(same.size() == 1u);
    REQUIRE(moves_header(same, u8""));

    // 다른 행이면 행 메시지가 먼저다.
    const std::vector<luil::input_action> other { pressed(header_config(u8"name"), 100.0f, 58.0f) };
    REQUIRE(other.size() == 2u);
    REQUIRE(message_at<move_intent>(other, 0) != nullptr);
    REQUIRE(message_at<header_intent>(other, 1) != nullptr);
    REQUIRE(message_at<header_intent>(other, 1)->column.empty());

    // 커서가 본문에 있으면 지금과 같다.
    REQUIRE(pressed(header_config({})).empty());

    // 초점을 본문에 두는 행 안의 부품도 같다.
    luil::table_config checks { header_config(u8"name") };
    checks.check_column = u8"name";
    checks.check_state_of = [](const luil::virtual_list_item&, std::size_t) { return luil::check_state::unchecked; };
    checks.toggle_check = [](const std::u8string& row) { return luil::make_app_action(resize_end_intent { row }); };
    const luil::rect_f box { find(*published(checks), { luil::ui_element_kind::check, part(u8"row-a") }).bounds() };
    const std::vector<luil::input_action> toggled { pressed(std::move(checks), box.x + 10.0f, box.y + box.height / 2.0f) };
    REQUIRE(toggled.size() == 2u);
    REQUIRE(message_at<resize_end_intent>(toggled, 0) != nullptr);
    REQUIRE(message_at<header_intent>(toggled, 1) != nullptr);

    // 한 번 누르는 것에 메시지가 없는 행도 초점이 본문에 남으면 같다.
    luil::table_config opens { read_only_config(u8"name") };
    opens.rows.double_click = [](const std::u8string& row) { return luil::make_app_action(move_intent { row }); };
    REQUIRE(moves_header(pressed(std::move(opens)), u8""));
    // 누를 것이 없는 행은 초점이 표를 떠나므로 그때 돌아온다.
    REQUIRE(moves_header(pressed(read_only_config(u8"name")), u8""));

    // 표를 두 번 배치해도 메시지는 하나다.
    auto twice { std::make_unique<luil::table_element>(header_config(u8"name")) };
    twice->arrange(desktop_slot({ 0.0f, 0.0f, 200.0f, 300.0f }));
    luil::interaction_controller controller {};
    controller.set_tree(std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(twice), { 0.0f, 0.0f, 200.0f, 300.0f }, 1.0f, {}, &desktop_metrics())));
    focus_body(controller);
    REQUIRE(click(controller, 100.0f, 38.0f).size() == 1u);
}

TEST_CASE("Keys from a control inside the table are not the header cursor's", "[ui][table][keys][table-header-keys]")
{
    // 머리글 커서가 선 채 표 안의 단추(`target`)에 초점을 두고 키 하나를 보낸다.
    editor_policy policy {};
    const auto from = [&policy](luil::table_config config, const std::u8string& target, const luil::key_code key, const bool alt = false, const bool shift = false) {
        luil::interaction_controller controller { &policy };
        controller.set_tree(published(std::move(config)));
        static_cast<void>(controller.process(luil::access_focus_event { { kind_cell, target }, {}, at(5) }));
        REQUIRE(controller.snapshot().focused == luil::ui_element_id { kind_cell, target });
        policy.keys = 0;
        return controller.process(luil::key_pressed_event { key, false, shift, alt, false, at(10) });
    };
    const auto with_buttons = [] {
        luil::table_config config { header_config(u8"author") };
        config.build_cell = [](const luil::virtual_list_item& row, std::size_t, const luil::table_column& column, bool) -> std::unique_ptr<luil::ui_element> {
            return std::make_unique<swatch_probe>(row.key + u8"/" + column.key, 0u);
        };
        config.build_header = [](const luil::table_column& column) -> std::unique_ptr<luil::ui_element> { return std::make_unique<swatch_probe>(u8"head/" + column.key, 0u); };
        return config;
    };

    for (const std::u8string target : { u8"row-a/name", u8"head/name" })
    {
        // ←·→는 표의 가로 스크롤이다. 왼쪽 끝에서는 키만 삼킨다.
        const std::vector<luil::input_action> right { from(with_buttons(), target, luil::key_code::arrow_right) };
        REQUIRE(right.size() == 1u);
        REQUIRE(message_at<scroll_x_intent>(right, 0) != nullptr);
        REQUIRE(from(with_buttons(), target, luil::key_code::arrow_left).empty());

        // 표가 쓰지 않는 키는 앱까지 간다.
        for (const luil::key_code key : { luil::key_code::arrow_up, luil::key_code::arrow_down, luil::key_code::home, luil::key_code::end, luil::key_code::page_down, luil::key_code::f2 })
        {
            REQUIRE(from(with_buttons(), target, key).empty());
            REQUIRE(policy.keys == 1);
        }
        REQUIRE(from(with_buttons(), target, luil::key_code::arrow_left, true).empty());
        REQUIRE(policy.keys == 1);
    }

    // 본문이 걸음 키를 받지 않는 표에서도 ↑는 머리글로 들어가지 않는다.
    luil::table_config read_only { with_buttons() };
    read_only.rows.move = nullptr;
    read_only.header_column.clear();
    REQUIRE(from(std::move(read_only), u8"row-a/name", luil::key_code::arrow_up).empty());
    REQUIRE(policy.keys == 1);

    // 트리 표의 칸에서 올라온 ←는 그대로 계층 키다.
    luil::table_config tree { with_buttons() };
    tree.tree_column = u8"name";
    tree.rows.items[0].expansion = luil::list_expansion::expanded;
    tree.rows.set_expanded = [](const std::u8string& key, const bool expanded) { return luil::make_app_action(cell_intent { expanded ? u8"open" : u8"close", { key, {} } }); };
    const std::vector<luil::input_action> closed { from(std::move(tree), u8"row-a/name", luil::key_code::arrow_left) };
    REQUIRE(message_at<cell_intent>(closed, 0) != nullptr);

    // 칸에서 연 메뉴는 행의 것이다.
    luil::table_config menus { with_buttons() };
    menus.column_menu = [](const std::u8string& key, const luil::ui_action_context& context) { return luil::make_app_action(menu_intent { key, context.x, context.y }); };
    menus.rows.context_menu = [](const std::u8string& key, const luil::ui_action_context&) { return luil::make_app_action(row_menu_intent { key }); };
    luil::table_config columns_only { menus };
    columns_only.rows.context_menu = nullptr;
    REQUIRE(message_at<row_menu_intent>(from(std::move(menus), u8"row-a/name", luil::key_code::f10, false, true), 0) != nullptr);
    // 바깥에 메뉴 임자가 없으면 키는 앱까지 간다.
    REQUIRE(from(columns_only, u8"row-a/name", luil::key_code::f10, false, true).empty());
    REQUIRE(policy.keys == 1);

    // 행 메뉴 없는 표의 칸 안 단추에서는 표를 감싼 요소의 메뉴가 열린다. 머리글에 선 본문에서는 열의 메뉴다.
    auto wrapper { std::make_unique<luil::panel_element>(luil::ui_element_id { kind_editor, u8"wrapper" }, luil::panel_config {}) };
    wrapper->set_content(std::make_unique<luil::table_element>(columns_only));
    wrapper->set_action(luil::ui_trigger::right_click, [](const luil::ui_action_context&) -> std::vector<luil::input_action> { return { luil::make_app_action(row_menu_intent { u8"wrapper" }) }; });
    luil::interaction_controller controller { &policy };
    controller.set_tree(std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(wrapper), { 0.0f, 0.0f, 200.0f, 300.0f }, 1.0f, {}, &desktop_metrics())));
    const auto menu_key = [&controller](const luil::ui_element_id& focus) {
        static_cast<void>(controller.process(luil::access_focus_event { focus, {}, at(5) }));
        REQUIRE(controller.snapshot().focused == focus);
        return controller.process(luil::key_pressed_event { luil::key_code::f10, false, true, false, false, at(10) });
    };
    const std::vector<luil::input_action> outer { menu_key({ kind_cell, u8"row-a/name" }) };
    REQUIRE(message_at<row_menu_intent>(outer, 0) != nullptr);
    CHECK(message_at<row_menu_intent>(outer, 0)->key == u8"wrapper");
    const std::vector<luil::input_action> own { menu_key({ luil::ui_element_kind::virtual_list, u8"files" }) };
    CHECK(message_at<menu_intent>(own, 0) != nullptr);
}

TEST_CASE("The menu key of a control in a cell opens a row menu or goes on past the table", "[ui][table][keys][keyboard-context-menu]")
{
    // 행 메뉴와 열 메뉴를 함께 주고 행 커서는 주지 않은 표다. 바깥 판에도 메뉴가 있다.
    const auto with_menus = [] {
        luil::table_config config { header_config({}) };
        config.build_cell = [](const luil::virtual_list_item& row, std::size_t, const luil::table_column& column, bool) -> std::unique_ptr<luil::ui_element> {
            return std::make_unique<swatch_probe>(row.key + u8"/" + column.key, 0u);
        };
        config.column_menu = [](const std::u8string& key, const luil::ui_action_context& context) { return luil::make_app_action(menu_intent { key, context.x, context.y }); };
        config.rows.context_menu = [](const std::u8string& key, const luil::ui_action_context&) { return luil::make_app_action(row_menu_intent { key }); };
        return config;
    };
    // 메뉴를 연 행의 키다. 바깥 판의 메뉴면 "wrapper", 아무것도 열리지 않으면 빈 값이다.
    const auto opened = [](luil::table_config config, const luil::ui_element_id& focus) -> std::u8string {
        auto wrapper { std::make_unique<luil::panel_element>(luil::ui_element_id { kind_editor, u8"wrapper" }, luil::panel_config {}) };
        wrapper->set_content(std::make_unique<luil::table_element>(std::move(config)));
        wrapper->set_action(luil::ui_trigger::right_click, luil::make_message_action(row_menu_intent { u8"wrapper" }));
        luil::interaction_controller controller {};
        controller.set_tree(std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(std::move(wrapper), { 0.0f, 0.0f, 200.0f, 300.0f }, 1.0f, {}, &desktop_metrics())));
        static_cast<void>(controller.process(luil::access_focus_event { focus, {}, at(5) }));
        REQUIRE(controller.snapshot().focused == focus);
        const std::vector<luil::input_action> actions { controller.process(luil::key_pressed_event { luil::key_code::context_menu, false, false, false, false, at(10) }) };
        const row_menu_intent* const menu { message_at<row_menu_intent>(actions, 0) };
        return menu != nullptr ? menu->key : std::u8string {};
    };
    const luil::ui_element_id button { kind_cell, u8"row-b/name" };
    const luil::ui_element_id body { luil::ui_element_kind::virtual_list, u8"files" };

    // 고를 수 있는 행의 단추에서는 그 행의 메뉴다.
    CHECK(opened(with_menus(), button) == u8"row-b");

    // 고를 수 없는 행(제목 줄)에는 자기 메뉴가 없어 본문의 커서 행이 답한다. 커서를 주지 않은 표의 커서는 고를 수 있는 첫 행이다.
    luil::table_config heading { with_menus() };
    heading.rows.items[1].role = luil::access_role::group;
    CHECK(opened(heading, button) == u8"row-a");

    // 고를 수 있는 행이 하나도 없으면 표를 감싼 요소의 메뉴로 넘어간다.
    luil::table_config headings { with_menus() };
    for (luil::virtual_list_item& item : headings.rows.items)
        item.role = luil::access_role::group;
    CHECK(opened(headings, button) == u8"wrapper");
    // 머리글에 선 커서의 열 메뉴도 단추의 것이 아니다.
    luil::table_config under_header { headings };
    under_header.header_column = u8"name";
    CHECK(opened(under_header, button) == u8"wrapper");
    // 초점이 본문 자신에 있으면 바깥의 메뉴로 새지 않는다.
    CHECK(opened(headings, body).empty());
}

TEST_CASE("The header cursor ring replaces the row cursor ring", "[ui][table][raster][table-header-keys]")
{
    const luil::ui_color_palette palette { luil::color_palette_for(luil::color_theme::dark) };
    luil::interaction_snapshot focused {};
    focused.focused = { luil::ui_element_kind::virtual_list, u8"files" };
    focused.focus_visible = true;
    const auto draw = [&focused](luil::table_config config, luil::testing::raster_frame& frame) {
        config.cell_text = nullptr;
        config.rows.cursor = u8"row-b";
        for (luil::virtual_list_item& item : config.rows.items)
            item.label.clear();
        for (luil::table_column& column : config.columns)
            column.header.clear();
        frame.draw(*published(std::move(config), 2.0f), focused);
    };
    // 머리글의 이름 칸은 물리 [0, 320) × [0, 56), 커서 행(둘째 줄)은 [96, 136)이다. 본문의 초점 테가 닿는 가장자리(본문
    // 위로 번지는 몫까지)는 뺀다.
    const luil::rect_f cell { 0.0f, 0.0f, 318.0f, 46.0f };
    const luil::rect_f row { 20.0f, 96.0f, 300.0f, 40.0f };

    luil::testing::raster_frame header_frame { 400, 600, palette, 2.0f };
    draw(header_config(u8"name"), header_frame);
    REQUIRE(header_frame.count_color(cell, palette.focus_ring) > 0);
    REQUIRE(header_frame.count_color(row, palette.focus_ring) == 0);

    luil::testing::raster_frame row_frame { 400, 600, palette, 2.0f };
    draw(header_config({}), row_frame);
    REQUIRE(row_frame.count_color(cell, palette.focus_ring) == 0);
    REQUIRE(row_frame.count_color(row, palette.focus_ring) > 0);

    // 행 동작이 없어 머리글 키 때문에 자리가 된 표도 앱이 준 행 커서에는 테를 세운다. ↓는 아무것도 옮기지 않는다
    // (docs/table-design.md의 한계).
    luil::testing::raster_frame read_only_frame { 400, 600, palette, 2.0f };
    draw(read_only_config({}), read_only_frame);
    CHECK(read_only_frame.count_color(row, palette.focus_ring) > 0);
    // 행 커서를 비우면 테가 서지 않는다.
    luil::testing::raster_frame empty_frame { 400, 600, palette, 2.0f };
    empty_frame.draw(*published(read_only_config({}), 2.0f), focused);
    CHECK(empty_frame.count_color(row, palette.focus_ring) == 0);
    luil::table_config read_only { read_only_config({}) };
    read_only.rows.cursor = u8"row-b";
    luil::interaction_controller controller {};
    controller.set_tree(published(std::move(read_only)));
    focus_body(controller);
    CHECK(controller.process(press(luil::key_code::arrow_down, 10)).empty());
}

TEST_CASE("Assistive technology reads a column position and sets it to reorder", "[ui][table][accessibility][table-access][table-header-keys]")
{
    const std::shared_ptr<const luil::ui_tree> tree { published(header_config({})) };
    const auto position_of = [](const luil::ui_tree& shown) -> const luil::ui_element& { return find(shown, { luil::ui_element_kind::table_column_position, part(u8"name") }); };
    const luil::access_info info { position_of(*tree).accessibility() };
    REQUIRE(info.role == luil::access_role::slider);
    REQUIRE(info.name == u8"이름");
    REQUIRE(info.range.has_value());
    REQUIRE(info.range->minimum == 1.0f);
    REQUIRE(info.range->maximum == 3.0f);
    REQUIRE(info.range->value == 1.0f);

    const auto set_on = [&position_of](const luil::ui_tree& shown, const float value) { return luil::plan_access_request(position_of(shown), { luil::access_command::set_value, value }); };
    // 물을 때마다 새로 지은 tree다. 옮김은 발행본 하나에 한 번만 나간다.
    const auto set = [&set_on](const float value) { return set_on(*published(header_config({})), value); };
    const std::optional<std::vector<luil::input_action>> moved { set(2.0f) };
    REQUIRE(moved.has_value());
    REQUIRE(message_at<reorder_intent>(*moved, 0) != nullptr);
    REQUIRE(message_at<reorder_intent>(*moved, 0)->moved == u8"name");
    REQUIRE(message_at<reorder_intent>(*moved, 0)->target == u8"author");
    // 범위 밖은 끝 자리고, 지금 자리는 할 일이 없다.
    REQUIRE(message_at<reorder_intent>(*set(10.0f), 0)->target == u8"revision");
    REQUIRE(set(1.0f)->empty());
    REQUIRE_FALSE(set(std::numeric_limits<float>::quiet_NaN()).has_value());

    // 지금 자리로 묻는 것은 옮김이 아니다. 플랫폼 다리가 읽기 전용인지 이렇게 물으므로, 그 뒤에도 옮김은 나간다.
    REQUIRE(set_on(*tree, 1.0f)->empty());
    REQUIRE(set_on(*tree, 1.2f)->empty());
    const std::optional<std::vector<luil::input_action>> first { set_on(*tree, 3.0f) };
    REQUIRE(first.has_value());
    REQUIRE(message_at<reorder_intent>(*first, 0) != nullptr);
    CHECK(message_at<reorder_intent>(*first, 0)->target == u8"revision");
    // 같은 발행본의 두 번째 옮김은 할 수 있지만 할 일이 없는 것이다. 옛 순서로 셈해 앞의 옮김을 되돌리기 때문이다.
    const std::optional<std::vector<luil::input_action>> again { set_on(*tree, 2.0f) };
    REQUIRE(again.has_value());
    CHECK(again->empty());
    CHECK(set_on(*tree, 1.0f).has_value());
    // 빗장은 열마다의 것이다.
    const luil::ui_element& author { find(*tree, { luil::ui_element_kind::table_column_position, part(u8"author") }) };
    CHECK(message_at<reorder_intent>(*luil::plan_access_request(author, { luil::access_command::set_value, 3.0f }), 0) != nullptr);

    // 순서를 바꿀 수 없는 표에는 값이 없다.
    REQUIRE(published(make_config())->find({ luil::ui_element_kind::table_column_position, part(u8"name") }) == nullptr);

    // 값의 범위는 끌어 놓을 수 있는 구역이다. 구역에 혼자인 열에는 값이 없다.
    luil::table_config frozen { header_config({}) };
    frozen.columns = frozen_layout_columns();
    frozen.frozen_columns = 1u;
    const std::shared_ptr<const luil::ui_tree> zoned { published(std::move(frozen)) };
    REQUIRE(zoned->find({ luil::ui_element_kind::table_column_position, part(u8"name") }) == nullptr);
    const luil::access_info alpha { find(*zoned, { luil::ui_element_kind::table_column_position, part(u8"alpha") }).accessibility() };
    REQUIRE(alpha.range->minimum == 2.0f);
    REQUIRE(alpha.range->maximum == 4.0f);
    REQUIRE(alpha.range->value == 2.0f);
}

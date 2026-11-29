// 레이아웃·스크롤 카드다. 설정과 팩토리의 근거는 각 함수 위 주석의 헤더와 예제다.

#include "preview.h"

#include "luil/generated/codicons.h"
#include "luil/ui/dock_element.h"
#include "luil/ui/grid_element.h"
#include "luil/ui/group_element.h"
#include "luil/ui/image_decode.h"
#include "luil/ui/image_element.h"
#include "luil/ui/layer_element.h"
#include "luil/ui/list_element.h"
#include "luil/ui/page_transition_element.h"
#include "luil/ui/pager_element.h"
#include "luil/ui/panel_element.h"
#include "luil/ui/scroll_area_element.h"
#include "luil/ui/scrollbar_element.h"
#include "luil/ui/sidebar_element.h"
#include "luil/ui/split_handle_element.h"
#include "luil/ui/stack_element.h"
#include "luil/ui/strip_element.h"
#include "luil/ui/wrap_element.h"
#include "luil/ui/zoom_view_element.h"

#include <string>

namespace preview {
    namespace {
        [[nodiscard]] std::u8string number(const int value)
        {
            const std::string digits { std::to_string(value) };
            return std::u8string { digits.begin(), digits.end() };
        }

        // stack_element.h: 고정·유연·고정 세 칸을 가로로, 그 아래 맞춤 칸 줄을 쌓는다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_stack()
        {
            luil::stack_config column_config {};
            column_config.spacing = 8.0f;
            auto column { std::make_unique<luil::stack_element>(make_id(10, u8"column"), column_config) };

            luil::stack_config row_config {};
            row_config.direction = luil::stack_direction::row;
            row_config.spacing = 8.0f;
            auto row { std::make_unique<luil::stack_element>(make_id(10, u8"row"), row_config) };
            row->add(make_swatch(u8"고정 64"), 64.0f);
            row->add_flexible(make_swatch(u8"유연 1"));
            row->add(make_swatch(u8"고정 64"), 64.0f);
            column->add(std::move(row), 48.0f);

            auto second { std::make_unique<luil::stack_element>(make_id(10, u8"row2"), row_config) };
            second->add_flexible(make_swatch(u8"유연 1"));
            second->add_flexible(make_swatch(u8"유연 2"), 2.0f);
            column->add(std::move(second), 48.0f);
            return centered_box(std::move(column), 264.0f, 104.0f);
        }

        // wrap_element.h: 같은 크기 칸이 폭을 넘으면 다음 줄로 넘어간다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_wrap()
        {
            const luil::wrap_config config { .item_width = 56.0f, .item_height = 32.0f, .spacing = 6.0f, .line_spacing = 6.0f };
            auto wrap { std::make_unique<luil::wrap_element>(make_id(11), config) };
            constexpr std::size_t count { 10 };
            for (std::size_t index { 0 }; index < count; ++index)
                wrap->add(make_swatch(number(static_cast<int>(index) + 1)));
            // 네 칸이 딱 들어가는 폭이다 (4 × 56 + 3 × 6).
            constexpr float width { 242.0f };
            return centered_box(std::move(wrap), width, luil::wrap_height_for(config, width, count));
        }

        // grid_element.h: 고정·유연 열과 칸 넘김(머리 줄이 세 열을 차지)이다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_grid()
        {
            luil::grid_config config {};
            config.columns = { luil::grid_track::fixed(72.0f), luil::grid_track::flexible(1.0f), luil::grid_track::flexible(2.0f) };
            config.rows = { luil::grid_track::fixed(30.0f), luil::grid_track::fixed(30.0f), luil::grid_track::fixed(30.0f) };
            config.column_spacing = 6.0f;
            config.row_spacing = 6.0f;
            auto grid { std::make_unique<luil::grid_element>(make_id(12), config) };
            grid->add(make_swatch(u8"머리 — 세 열"), { .row = 0, .column = 0, .column_span = 3 });
            grid->add(make_swatch(u8"고정 72"), { .row = 1, .column = 0 });
            grid->add(make_swatch(u8"1fr"), { .row = 1, .column = 1 });
            grid->add(make_swatch(u8"2fr"), { .row = 1, .column = 2 });
            grid->add(make_swatch(u8"두 줄"), { .row = 2, .column = 0 });
            grid->add(make_swatch(u8"두 열 넘김"), { .row = 2, .column = 1, .column_span = 2 });
            return centered_box(std::move(grid), 264.0f, 102.0f);
        }

        // layer_element.h: 자식을 겹쳐 두고 자식마다 가로·세로 맞춤을 정한다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_layer()
        {
            auto layer { std::make_unique<luil::layer_element>(make_id(13)) };
            luil::panel_config base {};
            base.background = [](const luil::ui_color_palette& palette) { return palette.surface_background; };
            base.border = [](const luil::ui_color_palette& palette) { return palette.control_border; };
            base.corner_radius = 6.0f;
            layer->add(std::make_unique<luil::panel_element>(make_id(13, u8"base"), std::move(base)));
            using luil::layout_alignment;
            layer->add(make_swatch(u8"위·왼쪽"), { .horizontal = layout_alignment::start, .vertical = layout_alignment::start, .width = 72.0f, .height = 28.0f, .margin = luil::edge_insets::all(10.0f) });
            layer->add(make_swatch(u8"가운데"), { .horizontal = layout_alignment::center, .vertical = layout_alignment::center, .width = 72.0f, .height = 28.0f });
            layer->add(make_swatch(u8"아래·오른쪽"), { .horizontal = layout_alignment::end, .vertical = layout_alignment::end, .width = 84.0f, .height = 28.0f, .margin = luil::edge_insets::all(10.0f) });
            return centered_box(std::move(layer), 264.0f, 132.0f);
        }

        // panel_element.h, examples/widgets/controls_section.cpp: 팔레트 역할로 칠한 바탕·테두리에 내용을 담는다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_panel()
        {
            luil::panel_config config {};
            config.background = [](const luil::ui_color_palette& palette) { return palette.surface_background; };
            config.border = [](const luil::ui_color_palette& palette) { return palette.control_border; };
            config.corner_radius = 8.0f;
            // 그림자는 넣지 않는다. 창 없이 그리면 shadow가 짙은 검은 테로 나와 실제 화면과 같은지 확인하지 못했다.
            auto panel { std::make_unique<luil::panel_element>(make_id(14), std::move(config)) };
            luil::stack_config inner {};
            inner.padding = luil::edge_insets::all(14.0f);
            inner.spacing = 6.0f;
            auto column { std::make_unique<luil::stack_element>(make_id(14, u8"inner"), inner) };
            column->add(make_label(u8"패널", 14.0f, luil::label_color_role::primary, luil::font_weight::semibold), 20.0f);
            column->add(make_label(u8"바탕·테두리·모서리·그림자를", 12.0f, luil::label_color_role::dim), 18.0f);
            column->add(make_label(u8"팔레트 역할로 고른다.", 12.0f, luil::label_color_role::dim), 18.0f);
            panel->set_content(std::move(column));
            return centered_box(std::move(panel), 232.0f, 100.0f);
        }

        // group_element.h: 펼친 섹션 하나와 접힌 섹션 하나다. 높이는 height_for다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_expander()
        {
            std::vector<std::pair<std::unique_ptr<luil::ui_element>, float>> rows {};
            const auto add = [&rows](std::u8string owner, std::u8string title, const bool collapsed, std::unique_ptr<luil::ui_element> content, const float content_height) {
                luil::group_config config {};
                config.owner = std::move(owner);
                config.title = std::move(title);
                config.collapsed = collapsed;
                config.toggle = no_action();
                config.content_height = content_height;
                const float height { luil::group_element::height_for(config) };
                rows.emplace_back(std::make_unique<luil::group_element>(std::move(config), collapsed ? nullptr : std::move(content)), height);
            };
            luil::stack_config inner {};
            inner.padding = { .left = 12.0f, .top = 4.0f, .right = 12.0f, .bottom = 4.0f };
            auto content { std::make_unique<luil::stack_element>(make_id(15, u8"content"), inner) };
            content->add(make_label(u8"글꼴 크기: 12", 12.0f, luil::label_color_role::dim), 20.0f);
            content->add(make_label(u8"줄 간격: 1.4", 12.0f, luil::label_color_role::dim), 20.0f);
            add(u8"text", u8"글자", false, std::move(content), 48.0f);
            add(u8"advanced", u8"고급 설정", true, nullptr, 48.0f);
            return centered_column(std::move(rows), 240.0f, 8.0f);
        }

        // split_handle_element.h, examples/demo/lists_page.cpp: 두 판 사이의 손잡이다. hover로 손잡이가 드러난 모습이다.
        const luil::ui_element_id split_id { make_id(16, u8"handle") };

        [[nodiscard]] std::unique_ptr<luil::ui_element> make_pane(std::u8string title, const std::uint32_t index)
        {
            luil::panel_config config {};
            config.background = [](const luil::ui_color_palette& palette) { return palette.surface_background; };
            config.corner_radius = 4.0f;
            auto panel { std::make_unique<luil::panel_element>(make_id(index, title), std::move(config)) };
            luil::stack_config inner {};
            inner.padding = luil::edge_insets::all(10.0f);
            auto column { std::make_unique<luil::stack_element>(make_id(index, title + u8"/inner"), inner) };
            column->add(make_label(std::move(title), 12.0f, luil::label_color_role::primary, luil::font_weight::semibold), 18.0f);
            panel->set_content(std::move(column));
            return panel;
        }

        [[nodiscard]] std::unique_ptr<luil::ui_element> build_splitter()
        {
            luil::stack_config row_config {};
            row_config.direction = luil::stack_direction::row;
            auto row { std::make_unique<luil::stack_element>(make_id(16, u8"row"), row_config) };
            row->add(make_pane(u8"탐색", 17), 96.0f);
            luil::split_handle_config config {};
            config.axis = luil::split_axis::horizontal;
            config.resize = [](float) { return no_message(); };
            config.resting_divider = true;
            row->add(std::make_unique<luil::split_handle_element>(split_id, config), 8.0f);
            row->add_flexible(make_pane(u8"편집", 18));
            return centered_box(std::move(row), 272.0f, 128.0f);
        }

        [[nodiscard]] luil::interaction_snapshot splitter_interaction()
        {
            luil::interaction_snapshot interaction {};
            interaction.hovered = split_id;
            return interaction;
        }

        // sidebar_element.h, examples/demo_main.cpp: 왼쪽 사이드바(머리 줄·접기 단추·내용)와 본문이다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_sidebar()
        {
            luil::sidebar_config config {};
            config.owner = u8"nav";
            config.expanded_width = 132.0f;
            config.toggle = no_action();
            config.toggle_tooltip = u8"사이드바 접기";
            config.resize = [](float) { return no_message(); };
            const float width { luil::sidebar_element::width_for(config) };

            luil::list_config nav {};
            nav.owner = u8"nav-list";
            nav.items = {
                { .key = u8"home", .label = u8"홈", .icon = luil::codicons::icon_home },
                { .key = u8"files", .label = u8"파일", .icon = luil::codicons::icon_files },
                { .key = u8"search", .label = u8"검색", .icon = luil::codicons::icon_search },
                { .key = u8"settings", .label = u8"설정", .icon = luil::codicons::icon_settings_gear },
            };
            nav.selected = u8"files";
            nav.select = [](const std::u8string&) { return no_message(); };

            luil::stack_config row_config {};
            row_config.direction = luil::stack_direction::row;
            auto row { std::make_unique<luil::stack_element>(make_id(19, u8"shell"), row_config) };
            row->add(std::make_unique<luil::sidebar_element>(config, std::make_unique<luil::list_element>(std::move(nav))), width);
            row->add_flexible(padded(make_pane(u8"본문", 20), 8.0f));
            return row;
        }

        // dock_element.h, examples/selected_nodes/scene.h: 탭 그룹 셋으로 나눈 배치다 (오른쪽·아래로 나눈 initial_layout과 같은 명령).
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_dock()
        {
            luil::dock_config config {};
            config.owner = u8"dock";
            config.layout.root.panels = { u8"editor", u8"outline", u8"inspector", u8"console" };
            config.layout.root.selected = u8"editor";
            (void)luil::apply_dock_command(config.layout, { .panel = u8"inspector", .target = u8"root", .placement = luil::dock_placement::right });
            (void)luil::apply_dock_command(config.layout, { .panel = u8"console", .target = u8"root", .placement = luil::dock_placement::bottom });
            config.panels = { { u8"editor", u8"편집기" }, { u8"outline", u8"개요" }, { u8"inspector", u8"속성" }, { u8"console", u8"콘솔" } };
            config.change = [](luil::dock_command) { return no_message(); };
            config.content = [](const std::u8string& panel) -> std::unique_ptr<luil::ui_element> {
                std::u8string text { panel == u8"editor" ? u8"main.cpp" : panel == u8"inspector" ? u8"폭: 240" : panel == u8"console" ? u8"> 빌드 성공" : u8"개요" };
                return padded(make_label(std::move(text), 12.0f, luil::label_color_role::dim), 8.0f);
            };
            return padded(std::make_unique<luil::dock_element>(std::move(config)), 6.0f);
        }

        // scroll_area_element.h: 내용이 창보다 길어 흘린 모습이다. 막대를 늘 보인다 (`scrollbar_visibility::always`).
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_scroll_view()
        {
            constexpr int rows { 14 };
            constexpr float row_height { 22.0f };
            luil::scroll_area_config config {};
            config.owner = u8"scroll";
            config.content_height = rows * row_height;
            config.scroll_offset = 52.0f;
            config.scroll = [](float) { return no_message(); };
            config.scroll_to = [](float) { return no_message(); };
            config.bar = luil::scrollbar_visibility::always;
            config.edges = { .shadows = true };
            auto area { std::make_unique<luil::scroll_area_element>(config) };
            luil::stack_config inner {};
            inner.padding = { .left = 10.0f, .right = 10.0f };
            auto column { std::make_unique<luil::stack_element>(make_id(21, u8"content"), inner) };
            for (int index { 1 }; index <= rows; ++index)
                column->add(make_label(u8"줄 " + number(index) + u8" — 흘러가는 내용", 12.0f, luil::label_color_role::primary), row_height);
            area->set_content(std::move(column));

            luil::panel_config frame {};
            frame.border = [](const luil::ui_color_palette& palette) { return palette.control_border; };
            auto panel { std::make_unique<luil::panel_element>(make_id(21, u8"frame"), std::move(frame)) };
            panel->set_content(std::move(area));
            return centered_box(std::move(panel), 240.0f, 132.0f);
        }

        // scrollbar_element.h: 테두리 친 창의 오른쪽에 세로 막대, 아래에 가로 막대를 세운다 (내용 1000, 창 200, 300·500만큼 흘림).
        //  - 막대는 홈 없이 손잡이만 그린다. 창을 함께 그려야 막대로 읽힌다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_scrollbar()
        {
            auto layer { std::make_unique<luil::layer_element>(make_id(22, u8"layer")) };
            luil::panel_config frame {};
            frame.background = [](const luil::ui_color_palette& palette) { return palette.surface_background; };
            frame.border = [](const luil::ui_color_palette& palette) { return palette.control_border; };
            layer->add(std::make_unique<luil::panel_element>(make_id(22, u8"frame"), std::move(frame)));
            luil::stack_config lines_config {};
            lines_config.padding = luil::edge_insets::all(10.0f);
            auto lines { std::make_unique<luil::stack_element>(make_id(22, u8"lines"), lines_config) };
            for (int index { 31 }; index <= 34; ++index)
                lines->add(make_label(u8"긴 내용의 " + number(index) + u8"번째 줄 — 옆으로도 길다", 12.0f, luil::label_color_role::primary), 22.0f);
            layer->add(std::move(lines));
            luil::scrollbar_config vertical {};
            vertical.scroll = [](float) { return no_message(); };
            vertical.content_height = 1000.0f;
            vertical.viewport_height = 200.0f;
            vertical.scroll_offset = 300.0f;
            layer->add(std::make_unique<luil::scrollbar_element>(make_id(22, u8"vertical"), vertical),
                { .horizontal = luil::layout_alignment::end, .vertical = luil::layout_alignment::stretch, .width = luil::scroll_area_bar_width, .margin = { .bottom = luil::scroll_area_bar_width } });
            luil::scrollbar_config horizontal { vertical };
            horizontal.axis = luil::scrollbar_axis::horizontal;
            horizontal.scroll_offset = 500.0f;
            layer->add(std::make_unique<luil::scrollbar_element>(make_id(22, u8"horizontal"), horizontal),
                { .horizontal = luil::layout_alignment::stretch, .vertical = luil::layout_alignment::end, .height = luil::scroll_area_bar_width, .margin = { .right = luil::scroll_area_bar_width } });
            return centered_box(std::move(layer), 260.0f, 128.0f);
        }

        // zoom_view_element.h: 그림을 1.8배로 키워 일부를 본다. 그림은 examples/video/assets/ridge.jpg다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_zoom_view()
        {
            luil::image_decode_error error {};
            luil::image_config image {};
            image.image = luil::load_image_file(repository_path(u8"examples/video/assets/ridge.jpg"), error);
            image.fit = luil::image_fit::cover;
            luil::zoom_view_config config {};
            config.owner = u8"zoom";
            // 원점은 창 가운데 기준 논리 픽셀이고 내용 점 p는 origin + zoom × p에 선다 (zoom_view_element.h).
            //  - 내용 경계를 그림 크기로 주고, 내용 점 (150, 70)을 창 가운데에 둔다.
            config.zoom = 1.8f;
            config.content_bounds = luil::rect_f { 0.0f, 0.0f, 240.0f, 135.0f };
            config.origin = { -150.0f * 1.8f, -70.0f * 1.8f };
            config.zoom_by = [](float, luil::zoom_point) { return no_message(); };
            config.pan_by = [](luil::zoom_point) { return no_message(); };
            config.zoom_to = [](float) { return no_message(); };
            auto view { std::make_unique<luil::zoom_view_element>(config) };
            view->set_content(std::make_unique<luil::image_element>(make_id(23, u8"image"), std::move(image)));
            return centered_box(std::move(view), 240.0f, 135.0f);
        }

        // strip_element.h: 폭이 넘치는 가로 줄을 옆으로 흘린 모습이다 (내용 폭 520, 60만큼 흘림).
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_horizontal_scroll()
        {
            luil::strip_config config {};
            config.content_width = 520.0f;
            config.scroll_offset = 60.0f;
            config.scroll = [](float) { return no_message(); };
            auto strip { std::make_unique<luil::strip_element>(make_id(24), config) };
            luil::stack_config row_config {};
            row_config.direction = luil::stack_direction::row;
            row_config.spacing = 8.0f;
            auto row { std::make_unique<luil::stack_element>(make_id(24, u8"row"), row_config) };
            for (int index { 1 }; index <= 8; ++index)
                row->add(make_swatch(u8"항목 " + number(index)), 58.0f);
            strip->set_content(std::move(row));
            return centered_box(std::move(strip), 260.0f, 40.0f);
        }

        // pager_element.h, examples/selected_nodes/scene.cpp: 둘째 장에서 셋째 장으로 0.35만큼 넘기는 중이다 (offset은 페이지 단위).
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_pager()
        {
            luil::pager_config config {};
            config.offset = 1.35f;
            config.change = [](luil::pager_command) { return no_message(); };
            config.name = u8"넘기는 페이지";
            auto pager { std::make_unique<luil::pager_element>(make_id(25), std::move(config)) };
            for (const char8_t* text : { u8"첫째 장", u8"둘째 장", u8"셋째 장" })
                pager->add_page(make_swatch(text));
            return centered_box(std::move(pager), 220.0f, 110.0f);
        }

        // page_transition.h·page_transition_element.h: 앞 화면(이전 tree)에서 새 화면으로 미끄러지는 중간이다.
        //  - 이전 화면은 같은 판에 배치한 tree다 (`page_transition::prior`). 시작은 그리기 시각보다 110ms 앞이다 (250ms 중).
        //  - 떠나는 화면은 글을 오른쪽에 붙여, 왼쪽으로 반쯤 밀려난 판에서도 글이 보이게 한다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> make_transition_page(std::u8string title, std::u8string body, const std::uint32_t index, const luil::text_align align)
        {
            luil::panel_config config {};
            config.background = [](const luil::ui_color_palette& palette) { return palette.surface_background; };
            config.border = [](const luil::ui_color_palette& palette) { return palette.control_border; };
            config.corner_radius = 6.0f;
            auto panel { std::make_unique<luil::panel_element>(make_id(index, title), std::move(config)) };
            luil::stack_config inner {};
            inner.padding = luil::edge_insets::all(16.0f);
            inner.spacing = 6.0f;
            auto column { std::make_unique<luil::stack_element>(make_id(index, title + u8"/inner"), inner) };
            luil::label_config heading { .text = std::move(title), .font_size = 16.0f, .weight = luil::font_weight::semibold, .color = luil::label_color_role::primary, .align = align };
            luil::label_config line { .text = std::move(body), .font_size = 12.0f, .color = luil::label_color_role::dim, .align = align };
            column->add(std::make_unique<luil::label_element>(make_id(index, u8"heading"), std::move(heading)), 24.0f);
            column->add(std::make_unique<luil::label_element>(make_id(index, u8"line"), std::move(line)), 18.0f);
            panel->set_content(std::move(column));
            return padded(std::move(panel), 24.0f);
        }

        [[nodiscard]] std::unique_ptr<luil::ui_element> build_page_transition()
        {
            const board& surface { current_board() };
            const luil::rect_f area { 0.0f, 0.0f, surface.width, surface.height };
            auto prior { std::make_shared<const luil::ui_tree>(luil::make_arranged_tree(make_transition_page(u8"목록", u8"떠나는 화면", 26, luil::text_align::end), area, surface.scale, area)) };
            luil::page_transition transition {};
            transition.prior = std::move(prior);
            transition.started = now - std::chrono::milliseconds { 110 };
            transition.style.effect = luil::page_transition_effect::slide;
            return std::make_unique<luil::page_transition_element>(luil::page_transition_config { u8"page", transition }, make_transition_page(u8"상세", u8"들어오는 화면", 27, luil::text_align::start));
        }
    }

    std::vector<card> layout_cards()
    {
        return {
            { .id = "stack", .build = build_stack },
            { .id = "wrap", .build = build_wrap },
            { .id = "grid", .build = build_grid },
            { .id = "layer", .build = build_layer },
            { .id = "panel", .build = build_panel },
            { .id = "expander", .build = build_expander },
            { .id = "splitter", .build = build_splitter, .interaction = splitter_interaction },
            { .id = "sidebar", .build = build_sidebar },
            { .id = "dock", .zoom = 1.25f, .build = build_dock },
            { .id = "scroll-view", .build = build_scroll_view },
            { .id = "scrollbar", .build = build_scrollbar },
            { .id = "zoom-view", .build = build_zoom_view },
            { .id = "horizontal-scroll", .build = build_horizontal_scroll },
            { .id = "pager", .build = build_pager },
            { .id = "page-transition", .build = build_page_transition, .reduce_motion = false },
        };
    }
}

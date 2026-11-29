// 리스트·테이블·탭·메뉴 카드다. 설정과 팩토리의 근거는 각 함수 위 주석의 헤더와 예제다.

#include "preview.h"

#include "luil/app/menu_popup.h"
#include "luil/generated/codicons.h"
#include "luil/ui/breadcrumb_element.h"
#include "luil/ui/combo_box_element.h"
#include "luil/ui/dropdown_element.h"
#include "luil/ui/grouped_list_element.h"
#include "luil/ui/layer_element.h"
#include "luil/ui/list_element.h"
#include "luil/ui/menu_bar_element.h"
#include "luil/ui/menu_element.h"
#include "luil/ui/stack_element.h"
#include "luil/ui/tab_bar_element.h"
#include "luil/ui/table_element.h"
#include "luil/ui/virtual_list_element.h"

#include <cstdio>
#include <map>

namespace preview {
    namespace {
        // list_element.h: 평평한 목록 다섯 줄, 셋째를 고른다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_list()
        {
            luil::list_config config {};
            config.owner = u8"list";
            config.items = {
                { .key = u8"inbox", .label = u8"받은 편지함", .icon = luil::codicons::icon_mail },
                { .key = u8"drafts", .label = u8"임시 보관함", .icon = luil::codicons::icon_edit },
                { .key = u8"sent", .label = u8"보낸 편지함", .icon = luil::codicons::icon_check },
                { .key = u8"archive", .label = u8"Archive", .icon = luil::codicons::icon_save },
                { .key = u8"trash", .label = u8"휴지통", .icon = luil::codicons::icon_trash },
            };
            config.selected = u8"sent";
            config.select = [](const std::u8string&) { return no_message(); };
            const float height { config.row_height * static_cast<float>(config.items.size()) };
            return centered_box(std::make_unique<luil::list_element>(std::move(config)), 240.0f, height);
        }

        // virtual_list_element.h, examples/demo/files_page.cpp: 1000줄 가운데 창에 걸친 줄만 tree에 서는 목록을 흘린 모습이다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_virtual_list()
        {
            luil::virtual_list_config config {};
            config.owner = u8"many";
            for (int index { 1 }; index <= 1000; ++index)
            {
                char text[32] {};
                std::snprintf(text, sizeof(text), "%04d", index);
                const std::u8string digits { reinterpret_cast<const char8_t*>(text) };
                config.items.push_back({ .key = u8"item-" + digits, .label = u8"항목 " + digits + u8" / 1000" });
            }
            config.selected = u8"item-0243";
            config.row_height = 24.0f;
            config.scroll_offset = 24.0f * 240.0f;
            config.select = [](const std::u8string&) { return no_message(); };
            config.scroll = [](float) { return no_message(); };
            config.scroll_to = [](float) { return no_message(); };
            config.bar = luil::scrollbar_visibility::always;
            return centered_box(std::make_unique<luil::virtual_list_element>(std::move(config)), 240.0f, 132.0f);
        }

        // list_element.h의 tree 모드: 앱이 평탄화한 줄에 깊이·펼침을 싣고, `toggle`이 있어 삼각형이 선다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_tree_view()
        {
            luil::list_config config {};
            config.owner = u8"tree";
            config.items = {
                { .key = u8"luil", .label = u8"luil", .icon = luil::codicons::icon_folder_opened, .depth = 0, .expansion = luil::list_expansion::expanded },
                { .key = u8"src", .label = u8"src", .icon = luil::codicons::icon_folder_opened, .depth = 1, .expansion = luil::list_expansion::expanded },
                { .key = u8"app", .label = u8"app.cpp", .icon = luil::codicons::icon_file_code, .depth = 2 },
                { .key = u8"tree", .label = u8"ui_tree.cpp", .icon = luil::codicons::icon_file_code, .depth = 2 },
                { .key = u8"docs", .label = u8"문서", .icon = luil::codicons::icon_folder, .depth = 1, .expansion = luil::list_expansion::collapsed },
                { .key = u8"readme", .label = u8"README.md", .icon = luil::codicons::icon_file, .depth = 1 },
            };
            config.selected = u8"tree";
            config.select = [](const std::u8string&) { return no_message(); };
            config.toggle = [](const std::u8string&) { return no_message(); };
            config.set_expanded = [](const std::u8string&, bool) { return no_message(); };
            const float height { config.row_height * static_cast<float>(config.items.size()) };
            return centered_box(std::make_unique<luil::list_element>(std::move(config)), 240.0f, height);
        }

        // grouped_list_element.h: 머리 줄이 있는 묶음 둘이다. 묶음의 내용은 라벨 줄이다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> group_content(std::initializer_list<const char8_t*> lines, const std::u8string& key)
        {
            luil::stack_config config {};
            config.padding = { .left = 12.0f };
            auto column { std::make_unique<luil::stack_element>(make_id(41, key), config) };
            for (const char8_t* line : lines)
                column->add(make_label(line, 12.0f, luil::label_color_role::primary), 22.0f);
            return column;
        }

        [[nodiscard]] std::unique_ptr<luil::ui_element> build_grouped_list()
        {
            luil::grouped_list_config config {};
            config.owner = u8"contacts";
            config.activate = [](const std::u8string&) { return no_message(); };
            std::vector<luil::list_group> groups {};
            groups.push_back({ .key = u8"g", .title = u8"ㄱ", .content_height = 44.0f, .content = group_content({ u8"강민준", u8"김서연" }, u8"g") });
            groups.push_back({ .key = u8"n", .title = u8"ㄴ", .content_height = 22.0f, .content = group_content({ u8"남지우" }, u8"n") });
            groups.push_back({ .key = u8"l", .title = u8"L", .content_height = 22.0f, .content = group_content({ u8"Lee, Alex" }, u8"l") });
            auto list { std::make_unique<luil::grouped_list_element>(std::move(config), std::move(groups)) };
            return centered_box(std::move(list), 220.0f, 3.0f * luil::list_header_height + 88.0f);
        }

        // table_element.h: 머리 행(이름은 오름차순 정렬 표시)과 네 줄, 둘째 줄을 고른다. 칸 글은 cell_text가 준다.
        struct file_row
        {
            std::u8string name {};
            std::u8string size {};
            std::u8string modified {};
        };

        [[nodiscard]] const std::map<std::u8string, file_row>& file_rows()
        {
            static const std::map<std::u8string, file_row> rows {
                { u8"a", { u8"보고서.pdf", u8"1.2 MB", u8"11월 28일" } },
                { u8"b", { u8"사진.jpg", u8"3.4 MB", u8"11월 27일" } },
                { u8"c", { u8"설계.md", u8"18 KB", u8"11월 20일" } },
                { u8"d", { u8"notes.txt", u8"2 KB", u8"10월 3일" } },
                { u8"src", { u8"src", u8"—", u8"11월 29일" } },
                { u8"main", { u8"main.cpp", u8"4 KB", u8"11월 29일" } },
                { u8"tree", { u8"ui_tree.cpp", u8"52 KB", u8"11월 28일" } },
                { u8"docs", { u8"docs", u8"—", u8"11월 12일" } },
            };
            return rows;
        }

        [[nodiscard]] luil::table_config make_table(std::u8string owner)
        {
            luil::table_config config {};
            config.owner = std::move(owner);
            config.columns = {
                { .key = u8"name", .header = u8"이름", .width = 128.0f, .sort = luil::sort_direction::ascending },
                { .key = u8"size", .header = u8"크기", .width = 72.0f, .align = luil::column_align::end },
                { .key = u8"modified", .header = u8"수정한 날", .width = 90.0f },
            };
            config.cell_text = [](const luil::virtual_list_item& row, std::size_t, const luil::table_column& column) -> std::u8string {
                const auto found { file_rows().find(row.key) };
                if (found == file_rows().end())
                    return {};
                if (column.key == u8"name")
                    return found->second.name;
                if (column.key == u8"size")
                    return found->second.size;
                return found->second.modified;
            };
            config.rows.select = [](const std::u8string&) { return no_message(); };
            config.sort_request = [](const std::u8string&) { return no_message(); };
            return config;
        }

        [[nodiscard]] std::unique_ptr<luil::ui_element> build_table()
        {
            luil::table_config config { make_table(u8"files") };
            config.rows.items = { { .key = u8"a", .label = u8"보고서.pdf" }, { .key = u8"b", .label = u8"사진.jpg" }, { .key = u8"c", .label = u8"설계.md" }, { .key = u8"d", .label = u8"notes.txt" } };
            config.rows.selected = u8"b";
            return centered_box(std::make_unique<luil::table_element>(std::move(config)), 292.0f, luil::table_header_height + 4.0f * 24.0f + 2.0f);
        }

        // table_element.h(tree_column): 이름 열에 깊이·펼침 삼각형이 서는 트리 테이블이다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_tree_table()
        {
            luil::table_config config { make_table(u8"tree-files") };
            config.tree_column = u8"name";
            config.rows.items = {
                { .key = u8"src", .label = u8"src", .depth = 0, .expansion = luil::list_expansion::expanded },
                { .key = u8"main", .label = u8"main.cpp", .depth = 1 },
                { .key = u8"tree", .label = u8"ui_tree.cpp", .depth = 1 },
                { .key = u8"docs", .label = u8"docs", .depth = 0, .expansion = luil::list_expansion::collapsed },
            };
            config.rows.selected = u8"tree";
            config.rows.set_expanded = [](const std::u8string&, bool) { return no_message(); };
            return centered_box(std::make_unique<luil::table_element>(std::move(config)), 292.0f, luil::table_header_height + 4.0f * 24.0f + 2.0f);
        }

        // tab_bar_element.h, examples/demo/tabs_page.cpp(높이 36): 탭 넷, 둘째를 골랐고 닫기 단추가 있다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_tabs()
        {
            luil::tab_bar_config config {};
            config.owner = u8"tabs";
            config.items = {
                { .key = u8"home", .label = u8"홈" },
                { .key = u8"docs", .label = u8"문서", .closable = true },
                { .key = u8"settings", .label = u8"설정" },
                { .key = u8"help", .label = u8"Help" },
            };
            config.selected = u8"docs";
            config.tab_width = 72.0f;
            config.select = [](const std::u8string&) { return no_message(); };
            config.close = [](const std::u8string&) { return no_message(); };
            return centered_box(std::make_unique<luil::tab_bar_element>(std::move(config)), 288.0f, 36.0f);
        }

        // menu_element.h, examples/demo/shell_menu.cpp: 아이콘·단축키·비활성·구분선·체크 항목이다.
        [[nodiscard]] luil::menu_config edit_menu()
        {
            luil::menu_config config {};
            config.owner = u8"edit";
            config.items = {
                { .key = u8"cut", .label = u8"잘라내기", .shortcut_text = u8"⌘X" },
                { .key = u8"copy", .label = u8"복사", .icon = luil::codicons::icon_copy, .shortcut_text = u8"⌘C" },
                { .key = u8"paste", .label = u8"붙여넣기", .enabled = false, .shortcut_text = u8"⌘V" },
                { .key = u8"wrap", .label = u8"줄 바꿈", .separator_above = true, .kind = luil::menu_item_kind::check, .checked = true },
                { .key = u8"delete", .label = u8"삭제", .icon = luil::codicons::icon_trash },
            };
            config.select = [](const std::u8string&) { return no_message(); };
            return config;
        }

        [[nodiscard]] std::unique_ptr<luil::ui_element> build_menu()
        {
            luil::menu_config config { edit_menu() };
            const float height { luil::menu_element::height_for(config) };
            return centered_box(std::make_unique<luil::menu_element>(std::move(config)), 200.0f, height);
        }

        // app/menu_popup.h(make_menu_popup): 우클릭한 자리에 뜨는 메뉴 popup이다. 아래는 평범한 화면이다.
        [[nodiscard]] std::vector<luil::ui_popup> context_menu_popups(const luil::ui_tree&)
        {
            luil::menu_popup_config popup {};
            popup.id = u8"context";
            popup.x = 120.0f;
            popup.y = 46.0f;
            popup.scale = current_board().scale;
            return { luil::make_menu_popup(edit_menu(), std::move(popup)) };
        }

        // menu_bar_element.h, app/menu_popup.h(make_menu_bar_popup): "편집"을 연 메뉴 막대다.
        const luil::menu_bar_element* menu_bar { nullptr };

        [[nodiscard]] std::unique_ptr<luil::ui_element> build_menu_bar()
        {
            luil::menu_bar_config config {};
            config.owner = u8"main-menu";
            config.items = { { u8"file", u8"파일", U'F' }, { u8"edit", u8"편집", U'E' }, { u8"view", u8"보기", U'V' }, { u8"help", u8"도움말", U'H' } };
            config.state = { .current = u8"edit", .open = true };
            config.set_state = [](const luil::menu_bar_state&) { return no_message(); };
            auto bar { std::make_unique<luil::menu_bar_element>(std::move(config)) };
            menu_bar = bar.get();
            luil::stack_config column_config {};
            auto column { std::make_unique<luil::stack_element>(make_id(42, u8"column"), column_config) };
            column->add(std::move(bar), luil::menu_bar_height);
            column->add_flexible(make_backdrop_page());
            return column;
        }

        [[nodiscard]] std::vector<luil::ui_popup> menu_bar_popups(const luil::ui_tree&)
        {
            if (menu_bar == nullptr)
                return {};
            const board& surface { current_board() };
            luil::menu_popup_config popup {};
            popup.id = u8"menu-bar";
            popup.scale = surface.scale;
            return { luil::make_menu_bar_popup(*menu_bar, edit_menu(), std::move(popup), { 0.0f, 0.0f, surface.width, surface.height }) };
        }

        // breadcrumb_element.h: 네 조각 경로, 가운데 조각은 하위 목록 화살표가 있다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_breadcrumb()
        {
            luil::breadcrumb_config config {};
            config.owner = u8"path";
            config.segments = {
                { .key = u8"home", .label = u8"홈", .has_children = true },
                { .key = u8"docs", .label = u8"문서", .has_children = true },
                { .key = u8"2026", .label = u8"2026", .has_children = true },
                { .key = u8"report", .label = u8"보고서.md" },
            };
            config.navigate = [](const std::u8string&) { return no_message(); };
            config.open_children = [](const std::u8string&, const luil::ui_action_context&) { return no_message(); };
            config.name = u8"경로";
            const float height { luil::breadcrumb_element::height_for(config) };
            std::vector<std::unique_ptr<luil::ui_element>> children {};
            children.push_back(std::make_unique<luil::breadcrumb_element>(std::move(config)));
            return centered_row(std::move(children), height);
        }

        // dropdown_element.h, app/menu_popup.h(below): 열린 드롭다운 칸과 그 아래 라디오 메뉴 popup이다.
        const luil::ui_element* dropdown { nullptr };

        [[nodiscard]] std::unique_ptr<luil::ui_element> build_dropdown()
        {
            luil::dropdown_config config {};
            config.owner = u8"size";
            config.text = u8"보통";
            config.open = true;
            config.set_open = [](bool) { return no_message(); };
            auto field { std::make_unique<luil::dropdown_element>(std::move(config)) };
            dropdown = field.get();
            luil::stack_config column_config {};
            column_config.padding = { .top = 24.0f };
            column_config.cross_alignment = luil::stack_alignment::center;
            auto column { std::make_unique<luil::stack_element>(make_id(43, u8"column"), column_config) };
            column->add(std::move(field), { .length = luil::dropdown_height, .cross_length = 160.0f });
            return column;
        }

        [[nodiscard]] std::vector<luil::ui_popup> dropdown_popups(const luil::ui_tree&)
        {
            if (dropdown == nullptr)
                return {};
            const board& surface { current_board() };
            luil::menu_config menu {};
            menu.owner = u8"size-menu";
            menu.items = {
                { .key = u8"small", .label = u8"작게", .kind = luil::menu_item_kind::radio },
                { .key = u8"medium", .label = u8"보통", .kind = luil::menu_item_kind::radio, .checked = true },
                { .key = u8"large", .label = u8"크게", .kind = luil::menu_item_kind::radio },
                { .key = u8"huge", .label = u8"아주 크게", .kind = luil::menu_item_kind::radio },
            };
            menu.select = [](const std::u8string&) { return no_message(); };
            luil::menu_popup_config popup {};
            popup.id = u8"size-menu";
            popup.scale = surface.scale;
            popup.width = dropdown->bounds().width / surface.scale;
            popup.below = luil::field_popup_anchor { .field = dropdown->bounds(), .limit = { 0.0f, 0.0f, surface.width, surface.height } };
            return { luil::make_menu_popup(std::move(menu), std::move(popup)) };
        }

        // combo_box_element.h: "서"를 친 칸과 후보 popup(`suggestion_popup`)이다. 둘째 후보가 강조다.
        const luil::combo_box_element* combo { nullptr };
        const luil::ui_element_id combo_id { make_id(44, u8"city") };

        [[nodiscard]] std::unique_ptr<luil::ui_element> build_combo_box()
        {
            luil::combo_box_config config {};
            config.input.placeholder = u8"도시";
            config.suggestions.query = u8"서";
            config.suggestions.items = std::make_shared<const std::vector<luil::combo_suggestion>>(std::vector<luil::combo_suggestion> {
                { u8"seoul", u8"서울" },
                { u8"seogwipo", u8"서귀포" },
                { u8"seosan", u8"서산" },
                { u8"seocheon", u8"서천" },
            });
            config.highlighted = u8"seogwipo";
            config.open = true;
            config.popup_height = 104.0f;
            config.set_open = [](bool) { return no_message(); };
            config.move = [](const std::u8string&) { return no_message(); };
            config.select = [](const std::u8string&) { return no_message(); };
            config.commit = [](const std::u8string&) { return no_message(); };
            luil::text_input_view view {};
            view.text = u8"서";
            view.caret = view.text.size();
            view.anchor = view.caret;
            auto field { std::make_unique<luil::combo_box_element>(combo_id, std::move(view), std::move(config)) };
            combo = field.get();
            luil::stack_config column_config {};
            column_config.padding = { .top = 24.0f };
            column_config.cross_alignment = luil::stack_alignment::center;
            auto column { std::make_unique<luil::stack_element>(make_id(44, u8"column"), column_config) };
            column->add(std::move(field), { .length = 28.0f, .cross_length = 180.0f });
            return column;
        }

        [[nodiscard]] std::vector<luil::ui_popup> combo_box_popups(const luil::ui_tree&)
        {
            if (combo == nullptr)
                return {};
            return { combo->suggestion_popup() };
        }

        [[nodiscard]] luil::interaction_snapshot combo_box_interaction()
        {
            luil::interaction_snapshot interaction {};
            interaction.focused = combo_id;
            interaction.focused_input = combo_id;
            interaction.focus_started_at = now;
            return interaction;
        }
    }

    std::vector<card> collection_cards()
    {
        return {
            { .id = "list", .build = build_list },
            { .id = "virtual-list", .build = build_virtual_list },
            { .id = "tree-view", .build = build_tree_view },
            { .id = "grouped-list", .build = build_grouped_list },
            { .id = "table", .build = build_table },
            { .id = "tree-table", .build = build_tree_table },
            { .id = "tab", .build = build_tabs },
            { .id = "menu", .zoom = 1.25f, .build = build_menu },
            { .id = "context-menu", .zoom = 1.25f, .build = make_backdrop_page, .popups = context_menu_popups },
            { .id = "menu-bar", .zoom = 1.25f, .build = build_menu_bar, .popups = menu_bar_popups },
            { .id = "breadcrumb", .build = build_breadcrumb },
            { .id = "dropdown", .zoom = 1.25f, .build = build_dropdown, .popups = dropdown_popups },
            { .id = "combo-box", .zoom = 1.25f, .build = build_combo_box, .interaction = combo_box_interaction, .popups = combo_box_popups },
        };
    }
}

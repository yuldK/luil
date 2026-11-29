// 팝업·알림·미디어·창 틀·테마 카드다. 설정과 팩토리의 근거는 각 함수 위 주석의 헤더와 예제다.

#include "preview.h"

#include "luil/generated/codicons.h"
#include "luil/theme/appearance.h"
#include "luil/ui/app_bar_element.h"
#include "luil/ui/caption_element.h"
#include "luil/ui/dialog_elements.h"
#include "luil/ui/grid_element.h"
#include "luil/ui/image_decode.h"
#include "luil/ui/image_element.h"
#include "luil/ui/info_bar_element.h"
#include "luil/ui/ink.h"
#include "luil/ui/ink_canvas_element.h"
#include "luil/ui/layer_element.h"
#include "luil/ui/list_element.h"
#include "luil/ui/message_box.h"
#include "luil/ui/modal_host_element.h"
#include "luil/ui/palette_scope_element.h"
#include "luil/ui/panel_element.h"
#include "luil/ui/progress_element.h"
#include "luil/ui/button_element.h"
#include "luil/ui/sheet_host_element.h"
#include "luil/ui/stack_element.h"
#include "luil/ui/teaching_tip_element.h"
#include "luil/ui/theme_picker_element.h"
#include "luil/ui/toast_element.h"
#include "luil/ui/video_element.h"
#include "luil/ui/webview_element.h"

#include <cmath>

namespace preview {
    namespace {
        [[nodiscard]] std::unique_ptr<luil::ui_element> over_backdrop(std::unique_ptr<luil::ui_element> top)
        {
            auto layer { std::make_unique<luil::layer_element>(make_id(50, u8"overlay")) };
            layer->add(make_backdrop_page());
            layer->add(std::move(top));
            return layer;
        }

        [[nodiscard]] luil::ui_image ridge_image()
        {
            luil::image_decode_error error {};
            return luil::load_image_file(repository_path(u8"examples/video/assets/ridge.jpg"), error);
        }

        // ---- 팝업과 다이얼로그 ----

        // teaching_tip_element.h, examples/demo/toasts_page.cpp: 단추를 가리키는 덮개 없는 풍선이다.
        //  - 대상 자리는 물리 픽셀, tree 좌표다. 단추를 판 위 가운데(위 여백 16)에 두어 자리를 셈으로 안다.
        constexpr float tip_button_width { 96.0f };
        constexpr float tip_button_top { 16.0f };

        [[nodiscard]] std::unique_ptr<luil::ui_element> build_teaching_tip()
        {
            const board& surface { current_board() };
            auto layer { std::make_unique<luil::layer_element>(make_id(51, u8"layer")) };
            auto button { std::make_unique<luil::text_button_element>(make_id(51, u8"new"), luil::text_button_config { .text = u8"새 기능", .glyph = luil::codicons::icon_star_full }) };
            button->set_action(luil::ui_trigger::left_click, no_action());
            layer->add(std::move(button), { .horizontal = luil::layout_alignment::center, .vertical = luil::layout_alignment::start, .width = tip_button_width, .height = luil::text_button_height, .margin = { .top = tip_button_top } });

            luil::teaching_tip_config config {};
            config.owner = u8"tip";
            const float scale { surface.scale };
            config.target = luil::rect_f { (surface.width - tip_button_width * scale) / 2.0f, tip_button_top * scale, tip_button_width * scale, luil::text_button_height * scale };
            config.side = luil::field_popup_side::below;
            config.modal = false;
            config.title = u8"새 기능";
            config.body = u8"이 단추로 바로 시작할 수 있다. 바깥을 누르거나 Esc를 치면 닫힌다.";
            config.primary = luil::teaching_tip_button { u8"써 보기", no_action() };
            config.secondary = luil::teaching_tip_button { u8"나중에", no_action() };
            config.dismiss = [](luil::teaching_tip_dismiss_reason) { return no_message(); };
            config.close_tooltip = u8"닫기";
            config.width = 280.0f;
            layer->add(std::make_unique<luil::teaching_tip_element>(std::move(config)));
            return layer;
        }

        // modal_host_element.h, dialog_elements.h(dialog_caption_element): 덮개 위의 판에 캡션·본문·단추를 담은 대화다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_dialog()
        {
            luil::modal_host_config host_config {};
            host_config.owner = u8"rename";
            host_config.name = u8"이름 바꾸기";
            host_config.outside = no_action();
            host_config.dismiss = no_action();
            host_config.surface = luil::panel_config {
                .background = [](const luil::ui_color_palette& palette) { return palette.window_background; },
                .corner_radius = 8.0f,
                .border = [](const luil::ui_color_palette& palette) { return palette.tooltip_border; },
            };
            host_config.content_width = 280.0f;
            host_config.content_height = 150.0f;
            auto host { std::make_unique<luil::modal_host_element>(host_config) };

            luil::dialog_caption_config caption {};
            caption.owner = u8"rename";
            caption.title = u8"이름 바꾸기";
            caption.close = no_action();
            caption.close_tooltip = u8"닫기";
            const float caption_height { luil::dialog_caption_element::height_for(caption) };

            luil::stack_config column_config {};
            auto column { std::make_unique<luil::stack_element>(make_id(52, u8"column"), column_config) };
            column->add(std::make_unique<luil::dialog_caption_element>(std::move(caption)), caption_height);

            luil::stack_config body_config {};
            body_config.padding = luil::edge_insets::all(12.0f);
            body_config.spacing = 8.0f;
            auto body { std::make_unique<luil::stack_element>(make_id(52, u8"body"), body_config) };
            body->add(make_label(u8"새 이름을 적는다.", 12.0f, luil::label_color_role::dim), 18.0f);
            luil::text_input_view value {};
            value.text = u8"보고서 최종.md";
            body->add(std::make_unique<luil::text_input_element>(make_id(52, u8"name"), std::move(value), luil::text_input_config {}), 28.0f);

            luil::stack_config row_config {};
            row_config.direction = luil::stack_direction::row;
            row_config.spacing = 8.0f;
            row_config.main_alignment = luil::stack_main_alignment::end;
            auto row { std::make_unique<luil::stack_element>(make_id(52, u8"buttons"), row_config) };
            row->add_fit(std::make_unique<luil::text_button_element>(make_id(52, u8"cancel"), luil::text_button_config { .text = u8"취소" }));
            row->add_fit(std::make_unique<luil::text_button_element>(make_id(52, u8"ok"), luil::text_button_config { .text = u8"바꾸기", .visual = luil::text_button_visual::accent, .default_button = true }));
            body->add(std::move(row), luil::text_button_height);
            column->add_flexible(std::move(body));
            host->set_content(std::move(column));
            return over_backdrop(std::move(host));
        }

        // message_box.h, examples/demo/basics_page.cpp: 경고 심각도·제목·본문·취소와 위험 단추다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_message_box()
        {
            luil::message_box_config config {};
            config.owner = u8"reset";
            config.severity = luil::ui_severity::warning;
            config.title = u8"카운터를 0으로 되돌릴까요?";
            config.body = u8"누른 횟수가 사라진다. 되돌릴 수 없다.";
            config.buttons = { luil::message_box_cancel(u8"취소"), luil::message_box_button { .key = u8"reset", .text = u8"초기화", .role = luil::message_box_role::destructive } };
            config.result = [](std::u8string_view) { return no_message(); };
            config.width = 300.0f;
            return over_backdrop(luil::make_message_box(std::move(config)));
        }

        // sheet_host_element.h, examples/mobile_demo/sheets_page.cpp: 아래에서 반쯤 올라온 덮개 시트다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_sheet()
        {
            luil::sheet_host_config config {};
            config.owner = u8"share";
            config.name = u8"공유";
            config.kind = luil::sheet_kind::bottom;
            config.detent = luil::sheet_detent::half;
            config.dismiss = [](luil::sheet_dismiss_reason) { return no_message(); };
            config.drag = [](float) { return no_message(); };
            config.settle = [](luil::sheet_detent) { return no_message(); };
            auto host { std::make_unique<luil::sheet_host_element>(config) };
            luil::stack_config content_config {};
            content_config.padding = { .left = 16.0f, .top = 8.0f, .right = 16.0f };
            content_config.spacing = 4.0f;
            auto content { std::make_unique<luil::stack_element>(make_id(53, u8"content"), content_config) };
            content->add(make_label(u8"공유", 15.0f, luil::label_color_role::primary, luil::font_weight::semibold), 24.0f);
            // 반 높이(sheet_detent::half)에 다 드는 두 줄이다.
            for (const char8_t* line : { u8"링크 복사", u8"메일로 보내기" })
                content->add(make_label(line, 13.0f, luil::label_color_role::primary), 26.0f);
            host->set_content(std::move(content));
            return over_backdrop(std::move(host));
        }

        // 툴팁 카드다 (ui_element::set_tooltip, ui_tree.cpp의 draw_tooltip). hover가 지연을 지난 모습이다.
        const luil::ui_element_id tooltip_button_id { make_id(54, u8"copy") };

        [[nodiscard]] std::unique_ptr<luil::ui_element> build_tooltip()
        {
            luil::button_config config {};
            config.glyph = luil::codicons::icon_copy;
            config.corner_radius = 3.0f;
            auto button { std::make_unique<luil::button_element>(tooltip_button_id, config) };
            button->set_action(luil::ui_trigger::left_click, no_action());
            button->set_tooltip(u8"클립보드에 복사 (⌘C)");
            luil::stack_config column_config {};
            column_config.padding = { .top = 52.0f };
            column_config.cross_alignment = luil::stack_alignment::center;
            auto column { std::make_unique<luil::stack_element>(make_id(54, u8"column"), column_config) };
            column->add(std::move(button), { .length = 30.0f, .cross_length = 30.0f });
            return column;
        }

        [[nodiscard]] luil::interaction_snapshot tooltip_interaction()
        {
            luil::interaction_snapshot interaction {};
            interaction.hovered = tooltip_button_id;
            interaction.hover_started_at = now - std::chrono::seconds { 2 };
            return interaction;
        }

        // ---- 알림과 피드백 ----

        // toast_element.h: 성공 토스트와 동작 단추다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_toast()
        {
            luil::toast_config config {};
            config.id = u8"saved";
            config.text = u8"저장했습니다";
            config.severity = luil::ui_severity::success;
            config.action_label = u8"되돌리기";
            config.action = no_action();
            return centered_box(std::make_unique<luil::toast_element>(std::move(config)), 280.0f, luil::toast_height);
        }

        // info_bar_element.h: 정보 심각도·제목·본문·닫기다. 높이는 폭에서 잰다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_info_bar()
        {
            luil::info_bar_config config {};
            config.owner = u8"update";
            config.severity = luil::ui_severity::info;
            config.title = u8"업데이트";
            config.message = u8"새 판이 준비되었습니다.";
            config.close = no_action();
            config.close_tooltip = u8"닫기";
            return centered_box(std::make_unique<luil::info_bar_element>(std::move(config)), 296.0f, 0.0f);
        }

        // ---- 미디어 ----

        // image_element.h, image_decode.h: 사진 파일을 읽어 칸을 채운다 (image_fit::cover).
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_image()
        {
            luil::image_config config {};
            config.image = ridge_image();
            config.fit = luil::image_fit::cover;
            config.description = u8"산등성이 사진";
            return centered_box(std::make_unique<luil::image_element>(make_id(55), std::move(config)), 256.0f, 144.0f);
        }

        // video_element.h: 재생기가 건넨 한 장(frame)과 그 위에 겹친 조작 줄이다.
        //  - 네이티브 표면으로 재생하는 플랫폼은 frame이 비고 그 자리에 OS 표면이 선다. 여기는 정지 그림 한 장을 넣었다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_video()
        {
            luil::stack_config overlay_config {};
            overlay_config.padding = luil::edge_insets::all(8.0f);
            auto overlay { std::make_unique<luil::stack_element>(make_id(56, u8"overlay"), overlay_config) };
            overlay->add_flexible_gap();
            luil::stack_config row_config {};
            row_config.direction = luil::stack_direction::row;
            row_config.spacing = 8.0f;
            row_config.cross_alignment = luil::stack_alignment::center;
            auto row { std::make_unique<luil::stack_element>(make_id(56, u8"controls"), row_config) };
            luil::button_config play {};
            play.glyph = luil::codicons::icon_play;
            play.rest_background = [](const luil::ui_color_palette& palette) { return palette.window_background; };
            auto play_button { std::make_unique<luil::button_element>(make_id(56, u8"play"), play) };
            play_button->set_action(luil::ui_trigger::left_click, no_action());
            row->add(std::move(play_button), { .length = 28.0f, .cross_length = 28.0f });
            row->add_flexible(std::make_unique<luil::progress_element>(make_id(56, u8"position"), luil::progress_config { .value = 0.35f, .thickness = 4.0f }));
            overlay->add(std::move(row), 28.0f);
            luil::video_config config {};
            config.name = u8"동영상";
            config.placeholder = u8"동영상을 불러오는 중";
            config.frame = ridge_image();
            return centered_box(std::make_unique<luil::video_element>(make_id(56), std::move(config), std::move(overlay)), 256.0f, 144.0f);
        }

        // webview_element.h: 창 없이 그리면 자리 표시 글만 선다 (웹 내용은 OS의 웹뷰 표면이 그린다).
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_webview()
        {
            luil::webview_config config {};
            config.webview = u8"docs";
            config.name = u8"도움말 웹뷰";
            config.placeholder = u8"웹 페이지가 이 자리에 선다";
            luil::panel_config frame {};
            frame.border = [](const luil::ui_color_palette& palette) { return palette.control_border; };
            auto panel { std::make_unique<luil::panel_element>(make_id(57, u8"frame"), std::move(frame)) };
            panel->set_content(std::make_unique<luil::webview_element>(make_id(57), std::move(config)));
            return centered_box(std::move(panel), 256.0f, 144.0f);
        }

        // ink_canvas_element.h, ink.h: 필압이 바뀌는 획 둘이다 (점은 칸 안의 논리 픽셀).
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_ink_canvas()
        {
            std::vector<luil::ink_point> wave {};
            for (int step { 0 }; step <= 60; ++step)
            {
                const float t { static_cast<float>(step) / 60.0f };
                wave.push_back({ 20.0f + 220.0f * t, 56.0f + 26.0f * std::sin(t * 9.0f), 0.3f + 0.7f * std::sin(t * 3.14159f) });
            }
            std::vector<luil::ink_point> underline {};
            for (int step { 0 }; step <= 20; ++step)
            {
                const float t { static_cast<float>(step) / 20.0f };
                underline.push_back({ 40.0f + 180.0f * t, 100.0f + 3.0f * t, 0.6f });
            }
            luil::ink_layer layer {};
            layer = layer.with(luil::make_ink_stroke(1, std::move(wave), { .width = 4.0f }));
            layer = layer.with(luil::make_ink_stroke(2, std::move(underline), { .width = 3.0f }));
            luil::ink_canvas_config config {};
            config.owner = u8"ink";
            config.strokes = std::move(layer);
            config.on_stroke = [](const luil::ink_stroke_input&) { return no_message(); };
            config.access_name = u8"그림판";
            luil::panel_config frame {};
            frame.background = [](const luil::ui_color_palette& palette) { return palette.surface_background; };
            frame.border = [](const luil::ui_color_palette& palette) { return palette.control_border; };
            frame.corner_radius = 6.0f;
            auto panel { std::make_unique<luil::panel_element>(make_id(58, u8"frame"), std::move(frame)) };
            panel->set_content(std::make_unique<luil::ink_canvas_element>(std::move(config)));
            return centered_box(std::move(panel), 260.0f, 128.0f);
        }

        // ---- 창과 앱 틀 ----

        // caption_element.h: 앱 아이콘·제목·앱 단추·창 단추가 선 캡션 줄과 그 아래 화면이다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_title_bar()
        {
            luil::caption_config config {};
            config.title = u8"문서 1 — 편집기";
            config.application_icon = luil::codicons::icon_file;
            config.minimize_tooltip = u8"최소화";
            config.maximize_tooltip = u8"최대화";
            config.close_tooltip = u8"닫기";
            config.app_buttons = { { .key = u8"settings", .glyph = luil::codicons::icon_settings_gear, .tooltip = u8"설정", .action = no_action() } };
            const float height { static_cast<float>(config.metrics.height) };
            luil::stack_config column_config {};
            auto column { std::make_unique<luil::stack_element>(make_id(59, u8"column"), column_config) };
            column->add(std::make_unique<luil::caption_element>(std::move(config)), height);
            column->add_flexible(make_backdrop_page());
            return column;
        }

        // app_bar_element.h: 모바일 앱 막대(탐색 단추·제목·동작 단추)와 그 아래 화면이다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_app_bar()
        {
            luil::app_bar_config config {};
            config.title = u8"받은 편지함";
            config.navigation = luil::app_bar_button { .glyph = luil::codicons::icon_menu, .label = u8"메뉴", .action = no_action() };
            config.actions = {
                { .glyph = luil::codicons::icon_search, .label = u8"검색", .action = no_action() },
                { .glyph = luil::codicons::icon_kebab_vertical, .label = u8"더 보기", .action = no_action() },
            };
            const float height { luil::app_bar_element::height_for(config) };
            luil::stack_config column_config {};
            auto column { std::make_unique<luil::stack_element>(make_id(60, u8"column"), column_config) };
            column->add(std::make_unique<luil::app_bar_element>(std::move(config)), height);
            column->add_flexible(make_backdrop_page());
            return column;
        }

        // ---- 테마와 스타일 ----

        // palette_scope_element.h, examples/demo/gallery_page.cpp: 같은 줄을 기본 팔레트와 옅게 바꾼 가지에 하나씩 둔다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> make_palette_row(std::u8string owner)
        {
            luil::stack_config row_config {};
            row_config.direction = luil::stack_direction::row;
            row_config.spacing = 10.0f;
            row_config.cross_alignment = luil::stack_alignment::center;
            auto row { std::make_unique<luil::stack_element>(make_id(61, owner + u8"/row"), row_config) };
            row->add_fit(std::make_unique<luil::text_button_element>(make_id(61, owner + u8"/button"), luil::text_button_config { .text = u8"기본 단추", .visual = luil::text_button_visual::accent, .default_button = true }));
            row->add_fit(make_label(u8"글과 강조색", 12.0f, luil::label_color_role::primary));
            return row;
        }

        [[nodiscard]] std::unique_ptr<luil::ui_element> build_palette_scope()
        {
            luil::palette_scope_config faded {};
            faded.palette = [](luil::ui_color_palette colors, luil::color_theme) {
                colors.primary_foreground = luil::with_alpha(colors.primary_foreground, 0.55f);
                colors.secondary_foreground = luil::with_alpha(colors.secondary_foreground, 0.55f);
                colors.accent = luil::with_alpha(colors.accent, 0.45f);
                colors.accent_hover = luil::with_alpha(colors.accent_hover, 0.45f);
                return colors;
            };
            auto scope { std::make_unique<luil::palette_scope_element>(make_id(61, u8"faded"), std::move(faded)) };
            scope->set_content(make_palette_row(u8"inside"));
            std::vector<std::pair<std::unique_ptr<luil::ui_element>, float>> rows {};
            rows.emplace_back(make_label(u8"기본 팔레트", 11.0f, luil::label_color_role::dim), 16.0f);
            rows.emplace_back(make_palette_row(u8"outside"), luil::text_button_height);
            rows.emplace_back(make_label(u8"palette_scope 안 — 옅게 바꾼 팔레트", 11.0f, luil::label_color_role::dim), 16.0f);
            rows.emplace_back(std::move(scope), luil::text_button_height);
            return centered_column(std::move(rows), 220.0f, 6.0f);
        }

        // theme_picker_element.h, examples/demo/theme_page.cpp: 시스템·밝게·어둡게 견본 셋, 시스템을 골랐다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_theme_picker()
        {
            luil::theme_picker_config config {};
            config.owner = u8"theme";
            config.selected = luil::theme_preference::system;
            config.name = u8"테마";
            // 밝게·시스템·어둡게 순서다 (theme_picker_element.h).
            config.labels = { u8"밝게", u8"시스템", u8"어둡게" };
            config.select = [](luil::theme_preference) { return no_message(); };
            constexpr float width { 360.0f };
            const float height { luil::theme_picker_element::height_for(config, width) };
            return centered_box(std::make_unique<luil::theme_picker_element>(std::move(config)), width, height);
        }

        // theme_picker_element.h(accent_picker_element), examples/demo/theme_page.cpp: 강조색 견본 줄이다.
        [[nodiscard]] std::unique_ptr<luil::ui_element> build_accent_picker()
        {
            luil::accent_picker_config config {};
            config.owner = u8"accent";
            config.name = u8"강조색";
            config.select = [](const std::u8string&) { return no_message(); };
            // 견본 칸은 32에 간격 8이다 (src/ui/theme_picker_element.cpp). 다섯 열이면 견본 25개가 다섯 줄을 꽉 채운다.
            constexpr float width { 5.0f * 40.0f - 8.0f };
            const float height { luil::accent_picker_element::height_for(config, width) };
            return centered_box(std::make_unique<luil::accent_picker_element>(std::move(config)), width, height);
        }

        // 테마 카드다. 테마 설정(appearance.h)은 그림이 없어 팔레트 역할 색 견본을 그린다 (색은 그리는 때 팔레트에서 고른다).
        [[nodiscard]] std::unique_ptr<luil::ui_element> make_role_swatch(std::u8string name, std::function<luil::ui_color(const luil::ui_color_palette&)> color)
        {
            luil::stack_config column_config {};
            column_config.spacing = 3.0f;
            auto column { std::make_unique<luil::stack_element>(make_id(62, name + u8"/column"), column_config) };
            luil::panel_config chip {};
            chip.background = std::move(color);
            chip.border = [](const luil::ui_color_palette& palette) { return palette.control_border; };
            chip.corner_radius = 4.0f;
            column->add(std::make_unique<luil::panel_element>(make_id(62, name), std::move(chip)), 26.0f);
            luil::label_config label {};
            label.text = std::move(name);
            label.font_size = 9.0f;
            label.color = luil::label_color_role::dim;
            label.align = luil::text_align::center;
            column->add(std::make_unique<luil::label_element>(make_id(62, label.text + u8"/label"), std::move(label)), 13.0f);
            return column;
        }

        [[nodiscard]] std::unique_ptr<luil::ui_element> build_theme()
        {
            luil::grid_config config {};
            config.columns = std::vector<luil::grid_track>(4, luil::grid_track::flexible());
            config.rows = std::vector<luil::grid_track>(3, luil::grid_track::fixed(42.0f));
            config.column_spacing = 8.0f;
            config.row_spacing = 6.0f;
            auto grid { std::make_unique<luil::grid_element>(make_id(62), config) };
            using palette = luil::ui_color_palette;
            const std::pair<const char8_t*, std::function<luil::ui_color(const palette&)>> roles[] {
                { u8"window_background", [](const palette& p) { return p.window_background; } },
                { u8"surface_background", [](const palette& p) { return p.surface_background; } },
                { u8"primary_foreground", [](const palette& p) { return p.primary_foreground; } },
                { u8"secondary_foreground", [](const palette& p) { return p.secondary_foreground; } },
                { u8"accent", [](const palette& p) { return p.accent; } },
                { u8"accent_soft", [](const palette& p) { return p.accent_soft; } },
                { u8"selection_background", [](const palette& p) { return p.selection_background; } },
                { u8"divider", [](const palette& p) { return p.divider; } },
                { u8"warning_accent", [](const palette& p) { return p.warning_accent; } },
                { u8"error_accent", [](const palette& p) { return p.error_accent; } },
                { u8"syntax_keyword", [](const palette& p) { return p.syntax_keyword; } },
                { u8"syntax_string", [](const palette& p) { return p.syntax_string; } },
            };
            std::size_t index { 0 };
            for (const auto& [name, color] : roles)
            {
                grid->add(make_role_swatch(name, color), { .row = index / 4, .column = index % 4 });
                ++index;
            }
            return centered_box(std::move(grid), 520.0f, 3.0f * 42.0f + 2.0f * 6.0f);
        }

        // 드래그 앤 드롭 카드다 (interaction_snapshot::drag, ui_tree.cpp의 draw_drag_visual).
        // 목록의 항목을 오른쪽 판 위로 끌고 온 순간이다: 놓을 자리의 강조 테와 끌리는 항목의 유령 상자가 선다.
        const luil::ui_element_id drop_panel_id { make_id(63, u8"archive") };

        [[nodiscard]] std::unique_ptr<luil::ui_element> build_drag_and_drop()
        {
            luil::list_config files {};
            files.owner = u8"drag-files";
            files.items = {
                { .key = u8"report", .label = u8"보고서.pdf", .icon = luil::codicons::icon_file },
                { .key = u8"photo", .label = u8"사진.jpg", .icon = luil::codicons::icon_file },
                { .key = u8"notes", .label = u8"메모.txt", .icon = luil::codicons::icon_file },
            };
            files.select = [](const std::u8string&) { return no_message(); };
            luil::panel_config drop {};
            drop.background = [](const luil::ui_color_palette& palette) { return palette.drop_target_background; };
            drop.corner_radius = 6.0f;
            auto panel { std::make_unique<luil::panel_element>(drop_panel_id, std::move(drop)) };
            luil::stack_config inner {};
            inner.padding = luil::edge_insets::all(10.0f);
            auto column { std::make_unique<luil::stack_element>(make_id(63, u8"inner"), inner) };
            column->add(make_label(u8"보관함", 12.0f, luil::label_color_role::primary, luil::font_weight::semibold), 18.0f);
            panel->set_content(std::move(column));

            luil::stack_config row_config {};
            row_config.direction = luil::stack_direction::row;
            row_config.spacing = 16.0f;
            auto row { std::make_unique<luil::stack_element>(make_id(63, u8"row"), row_config) };
            row->add(std::make_unique<luil::list_element>(std::move(files)), 130.0f);
            row->add_flexible(std::move(panel));
            return centered_box(std::move(row), 280.0f, 96.0f);
        }

        [[nodiscard]] luil::interaction_snapshot drag_and_drop_interaction()
        {
            const board& surface { current_board() };
            luil::interaction_snapshot interaction {};
            luil::drag_visual drag {};
            drag.payload.dragged_owner = u8"report";
            drag.payload.label = u8"보고서.pdf";
            drag.x = surface.width * 0.56f;
            drag.y = surface.height * 0.52f;
            drag.hovered_drop_target = drop_panel_id;
            interaction.drag = std::move(drag);
            return interaction;
        }
    }

    std::vector<card> surface_cards()
    {
        return {
            { .id = "teaching-tip", .zoom = 1.5f, .build = build_teaching_tip },
            { .id = "dialog", .zoom = 1.5f, .build = build_dialog },
            { .id = "message-box", .zoom = 1.5f, .build = build_message_box },
            { .id = "sheet", .zoom = 1.5f, .build = build_sheet },
            { .id = "tooltip", .build = build_tooltip, .interaction = tooltip_interaction },
            { .id = "toast", .build = build_toast },
            { .id = "info-bar", .build = build_info_bar },
            { .id = "image", .build = build_image },
            { .id = "video", .build = build_video },
            { .id = "webview", .build = build_webview },
            { .id = "ink-canvas", .build = build_ink_canvas },
            { .id = "title-bar", .zoom = 1.25f, .build = build_title_bar },
            { .id = "app-bar", .zoom = 1.25f, .build = build_app_bar },
            { .id = "palette-scope", .build = build_palette_scope },
            { .id = "theme-picker", .zoom = 1.25f, .build = build_theme_picker },
            { .id = "accent-picker", .zoom = 1.25f, .build = build_accent_picker },
            { .id = "theme", .zoom = 1.75f, .build = build_theme },
            { .id = "drag-and-drop", .build = build_drag_and_drop, .interaction = drag_and_drop_interaction },
        };
    }
}

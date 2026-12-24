#include "selected_nodes/scene.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkRect.h"

#include <algorithm>

namespace selected_nodes {
    namespace {
        // 글과 배치의 id다. 빈 id를 여럿 쓰면 tree의 id가 겹쳐(`ui_tree::duplicate_ids`) 초점·보조 기술이 둘을 가르지 못한다.
        constexpr auto kind_text { luil::application_element_kind(502) };
        constexpr auto kind_layout { luil::application_element_kind(503) };
        constexpr auto kind_floating_close { luil::application_element_kind(506) };

        std::unique_ptr<luil::label_element> label(std::u8string owner, std::u8string text)
        {
            return std::make_unique<luil::label_element>(luil::ui_element_id { kind_text, std::move(owner) }, luil::label_config { .text = std::move(text), .font_size = 14.0f, .color = luil::label_color_role::primary, .wrap = true });
        }

        // 화살표 키 한 번이 손잡이를 옮기는 거리다 (논리 픽셀).
        constexpr float floating_key_step { 16.0f };

        // 끌거나 화살표 키로 떠 있는 패널을 옮기거나 키우는 손잡이다. 도킹은 머리 자리만 내므로 모양과 입력은 여기서 정한다.
        class floating_handle final : public luil::ui_element
        {
        public:
            floating_handle(const luil::ui_element_id& id, std::u8string label_owner, std::u8string text, std::u8string access_name, const luil::input_action& raise
                , std::function<luil::input_action(float, float)> drag)
                : ui_element { id }
            {
                add_child(label(std::move(label_owner), std::move(text)));
                // 키로도 다루는 손잡이다. Tab으로 오면 tree가 초점 테를 얹는다.
                set_tab_stop(true);
                set_access_name(std::move(access_name));
                set_focused_key_handler([this, raise, drag](const luil::key_pressed_event& event) -> std::optional<std::vector<luil::input_action>> {
                    // 수정 키와 함께면 앱 단축키의 자리다.
                    if (event.shortcut_modifier_down())
                        return std::nullopt;
                    // 끌기와 같은 물리 픽셀로 옮긴다. 배율로 나누기는 dock이 한다.
                    const float step { floating_key_step * scale_ };
                    switch (event.key)
                    {
                    case luil::key_code::arrow_left:
                        return std::vector<luil::input_action> { raise, drag(-step, 0.0f) };
                    case luil::key_code::arrow_right:
                        return std::vector<luil::input_action> { raise, drag(step, 0.0f) };
                    case luil::key_code::arrow_up:
                        return std::vector<luil::input_action> { raise, drag(0.0f, -step) };
                    case luil::key_code::arrow_down:
                        return std::vector<luil::input_action> { raise, drag(0.0f, step) };
                    default:
                        return std::nullopt;
                    }
                });
                set_cursor(luil::ui_cursor::grab);
                set_active_cursor(luil::ui_cursor::grabbing);
                luil::pointer_drag_target target {};
                // 손잡이가 끄는 대로 자리를 옮기므로 누른 자리를 벗어나도 끌기가 이어지게 한다.
                target.follows_pointer = true;
                // 누르기만 해도 그 패널이 앞에 선다.
                target.on_press = [raise](const luil::ui_action_context&) -> std::vector<luil::input_action> { return { raise }; };
                target.on_move = [drag = std::move(drag)](const luil::ui_action_context& previous, const luil::ui_action_context& current) -> std::vector<luil::input_action> {
                    return { drag(current.x - previous.x, current.y - previous.y) };
                };
                set_pointer_drag_target(std::move(target));
            }

            // `set_access_role`은 구조의 역할만 받으므로 손잡이는 자기 역할을 직접 답한다.
            [[nodiscard]] luil::access_info accessibility() const override
            {
                return { .role = luil::access_role::handle, .name = access_name() };
            }
            void arrange(const luil::arrange_context& context) override
            {
                set_bounds(context.slot);
                scale_ = context.scale > 0.0f ? context.scale : 1.0f;
                const float inset { 8.0f * context.scale };
                children()[0]->arrange(context.for_child({ context.slot.x + inset, context.slot.y, std::max(0.0f, context.slot.width - inset * 2.0f), context.slot.height }));
            }

            void draw(luil::draw_context& context, const luil::interaction_snapshot& interaction) const override
            {
                const auto box { bounds() };
                context.canvas.drawRect(SkRect::MakeXYWH(box.x, box.y, box.width, box.height), luil::solid_paint(context.palette.raised_background));
                draw_children(context, interaction);
            }

        private:
            float scale_ { 1.0f };
        };

        // 떠 있는 패널의 제목줄이다. 왼쪽을 끌면 옮기고, "크기"를 끌면 오른쪽 위 가장자리가 따라온다.
        // 둘 다 Tab으로 가서 화살표 키로도 같은 일을 한다.
        std::unique_ptr<luil::ui_element> floating_title(const luil::dock_floating_context& context, const std::vector<luil::dock_panel>& panels)
        {
            const std::u8string key { context.group.key };
            const luil::dock_node* leaf { &context.group };
            while (leaf->children.empty() == false)
                leaf = &leaf->children.front();
            const std::u8string selected { leaf->selected.empty() && leaf->panels.empty() == false ? leaf->panels.front() : leaf->selected };
            const auto panel { std::ranges::find_if(panels, [&](const luil::dock_panel& item) { return item.key == selected; }) };
            const auto raise { luil::make_app_action(luil::dock_command { .operation = luil::dock_operation::raise, .target = key }) };
            const std::u8string title { panel != panels.end() ? panel->label : selected };

            auto row { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, u8"floating/" + key }, luil::stack_config { .direction = luil::stack_direction::row }) };
            row->add_flexible(std::make_unique<floating_handle>(luil::ui_element_id { kind_floating_move, key }, u8"floating-title/" + key
                , title, title + u8" 옮기기", raise, context.move)
            );
            row->add(std::make_unique<floating_handle>(luil::ui_element_id { kind_floating_resize, key }, u8"floating-size/" + key, u8"크기", title + u8" 크기", raise
                , [resize = context.resize](const float dx, const float dy) { return resize({ 0.0f, dy, dx, -dy }); }), 52.0f
            );
            auto close { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_floating_close, key }, luil::text_button_config { .text = u8"닫기" }) };
            close->set_action(luil::ui_trigger::left_click, luil::make_message_action(close_floating { key }));
            row->add(std::move(close), 56.0f);
            return row;
        }
    }

    std::unique_ptr<luil::ui_element> make_scene(const scene_state& state)
    {
        auto column { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, u8"column" }, luil::stack_config { .spacing = 12.0f, .padding = luil::edge_insets::all(20.0f) }) };
        column->add(label(u8"title", u8"선택 노드 · 도킹 / 페이지 / 시·분 / 합자 caret"), 30.0f);
        luil::dock_config dock {};
        dock.owner = u8"selected";
        dock.layout = state.dock;
        dock.panels = { { u8"editor", u8"편집기" }, { u8"inspector", u8"속성" }, { u8"console", u8"콘솔" }, { u8"notes", u8"메모" } };
        dock.change = [](luil::dock_command command) { return luil::make_app_action(std::move(command)); };
        dock.floating_header = [panels = dock.panels](const luil::dock_floating_context& context) { return floating_title(context, panels); };
        dock.content = [&state](const std::u8string& panel) -> std::unique_ptr<luil::ui_element> {
            if (panel == u8"editor")
                return std::make_unique<luil::text_input_element>(luil::ui_element_id { kind_sample }, luil::make_text_input_view(state.sample, state.composition, target_sample), luil::text_input_config {});
            if (panel == u8"inspector")
                return label(u8"dock/inspector", u8"탭을 끌어 합치거나 패널 가장자리에 놓아 분할합니다.");
            if (panel == u8"notes")
                return label(u8"dock/notes", u8"떠 있는 패널입니다. 제목줄을 끌거나 Tab으로 가서 화살표 키로 옮기고, 탭을 다른 그룹에 놓으면 다시 붙습니다.");
            return label(u8"dock/" + panel, u8"합자 caret: LUIL_ENABLE_TEXT_SHAPING을 켠 글꼴의 GDEF 좌표를 사용합니다.");
        };
        column->add_flexible(std::make_unique<luil::dock_element>(std::move(dock)));
        luil::time_picker_config time {};
        time.owner = u8"time";
        time.hour = luil::make_text_input_view(state.hour, state.composition, target_hour);
        time.minute = luil::make_text_input_view(state.minute, state.composition, target_minute);
        time.invalid = luil::read_time_picker(state.hour.text, state.minute.text).has_value() == false;
        const auto replace = [](const luil::text_input_target target, std::u8string text) {
            const auto end { text.size() };
            return luil::make_app_action(luil::text_edit_request { .target = target, .command = luil::text::text_edit_command::replace_all, .offset = end, .text = std::move(text) });
        };
        time.hour_to = [replace](std::u8string text) { return replace(target_hour, std::move(text)); };
        time.minute_to = [replace](std::u8string text) { return replace(target_minute, std::move(text)); };
        column->add(std::make_unique<luil::time_picker_element>(std::move(time)), { .length = luil::scaled_control_height(luil::default_ui_style().metrics.controls.control_height), .cross_length = 148.0f });
        auto pages { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, u8"pages" }, luil::stack_config { .direction = luil::stack_direction::row, .spacing = 8.0f }) };
        for (const int direction : { -1, 1 })
        {
            if (direction == 1)
            {
                luil::pager_config config {};
                config.offset = state.page;
                config.change = [](luil::pager_command command) { return luil::make_app_action(command); };
                config.name = u8"넘기는 페이지";
                auto pager { std::make_unique<luil::pager_element>(luil::ui_element_id { luil::ui_element_kind::pager, u8"pages" }, std::move(config)) };
                int page { 0 };
                for (const auto* text : { u8"첫 번째 장 — 터치로 넘기세요", u8"두 번째 장 — ← / → 키로도 넘깁니다", u8"세 번째 장 — 손을 떼면 페이지에 정착합니다" })
                    pager->add_page(label(u8"page-" + std::u8string(1, static_cast<char8_t>(u8'1' + page++)), text));
                pages->add_flexible(std::move(pager));
            }
            auto button { std::make_unique<luil::text_button_element>(luil::ui_element_id { luil::application_element_kind(501), direction < 0 ? u8"previous" : u8"next" }, luil::text_button_config { .text = direction < 0 ? u8"이전" : u8"다음" }) };
            button->set_action(luil::ui_trigger::left_click, luil::make_message_action(luil::pager_command { .operation = luil::pager_operation::step, .delta = static_cast<float>(direction) }));
            pages->add(std::move(button), 72.0f);
        }
        column->add(std::move(pages), 68.0f);
        column->add(label(u8"note", u8"WebSocket과 Windows 미디어 재생 API의 사용법은 selected-nodes 문서를 참고하세요. 이 화면에서는 외부 연결이나 재생을 시작하지 않습니다."), 44.0f);
        return column;
    }
}

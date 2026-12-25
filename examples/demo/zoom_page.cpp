#include "demo/zoom_page.h"

#include "luil/ui/accessibility.h"
#include "luil/ui/dialog_elements.h"
#include "luil/ui/stack_element.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace demo {
    namespace {
        // 도면 전체의 경계다 (내용 좌표, 가운데가 원점). 돌리면 앱이 이것의 `rotated_bounds`를 보기에 준다.
        const luil::rect_f page_bounds { -500.0f, -350.0f, 1000.0f, 700.0f };
        // 단추 줄의 높이와 줄 사이 간격이다 (논리 픽셀).
        constexpr float controls_height { 34.0f };
        constexpr float row_spacing { 8.0f };
        // 단추 글의 크기다 (글자 크기 1배). 글에 맞춘 단추의 폭은 글자와 함께 는다.
        constexpr float button_font_size { 12.0f };

        // 노드 이름의 글자 크기다. 노드의 상자는 글자 크기 1배에서 120x60이고 글자와 함께 는다.
        constexpr float node_font_size { 18.0f };

        // 노드의 글자는 선 채 자리만 돌고 격자는 돌려 그린다 (rotate-gesture-design.md의 결정 1).
        class diagram final : public luil::ui_element
        {
        public:
            explicit diagram(const float rotation)
                : ui_element { { kind_layout, u8"diagram" } }
                , rotation_ { rotation }
            {
                for (int index { 0 }; index < 4; ++index)
                    add_child(std::make_unique<luil::label_element>(luil::ui_element_id { kind_text, to_u8(index) },
                        luil::label_config {
                            .text = u8"노드 " + to_u8(index + 1),
                            .font_size = node_font_size,
                            .color = luil::label_color_role::primary,
                            .background = luil::label_background_role::notice,
                            .padding = 8.0f,
                        }));
            }
            void arrange(const luil::arrange_context& context) override
            {
                set_bounds(context.slot);
                scale_ = context.scale;
                // slot은 돌린 경계의 자리다. 내용 원점의 화면 자리는 거기서 돌린 경계의 왼쪽 위를 뺀 곳이다.
                const luil::rect_f turned { luil::rotated_bounds(page_bounds, rotation_) };
                origin_ = { context.slot.x - turned.x * scale_, context.slot.y - turned.y * scale_ };
                const float node_width { text_column_width(node_font_size, 120.0f) * scale_ };
                const float node_height { text_row_height(node_font_size, 60.0f) * scale_ };
                int index { 0 };
                for (const auto& child : children())
                {
                    // 가운데만 돌리고 글자는 세운 채 둔다. 회전한 자리의 축 정렬 slot이라 hit test와 접근성 bounds가 그대로 맞는다.
                    const luil::zoom_point center { luil::rotate_point({ -240.0f + index * 160.0f, index % 2 == 0 ? -70.0f : 60.0f }, rotation_) };
                    child->arrange(context.for_child({ origin_.x + center.x * scale_ - node_width * 0.5f, origin_.y + center.y * scale_ - node_height * 0.5f, node_width, node_height }));
                    ++index;
                }
            }
            void draw(luil::draw_context& context, const luil::interaction_snapshot& interaction) const override
            {
                SkPaint paint {};
                paint.setColor(context.palette.divider);
                paint.setStrokeWidth(scale_);
                // 격자만 돌려 그린다: 원점을 옮기고 돌린 캔버스 위에 내용 좌표대로 긋는다.
                context.canvas.save();
                context.canvas.translate(origin_.x, origin_.y);
                context.canvas.rotate(rotation_);
                const float right { page_bounds.x + page_bounds.width };
                const float bottom { page_bounds.y + page_bounds.height };
                for (float x { page_bounds.x }; x <= right; x += 50.0f)
                    context.canvas.drawLine(x * scale_, page_bounds.y * scale_, x * scale_, bottom * scale_, paint);
                for (float y { page_bounds.y }; y <= bottom; y += 50.0f)
                    context.canvas.drawLine(page_bounds.x * scale_, y * scale_, right * scale_, y * scale_, paint);
                context.canvas.restore();
                draw_children(context, interaction);
            }

        private:
            float rotation_ { 0.0f };
            float scale_ { 1.0f };
            luil::zoom_point origin_ {};
        };

        // 지금 각도를 바늘로 보이고 키로 돌리는 다이얼이다. 라이브러리에 없는 요소라 보조 기술에 내줄 정보(`accessibility`),
        // 보조 기술의 실행(`access_actions`), 키 걸음(`set_key_step_target`)을 스스로 답한다.
        class rotation_dial final : public luil::ui_element
        {
        public:
            rotation_dial(const float rotation, const float step)
                : ui_element { { kind_layout, u8"zoom-rotation-dial" } }
                , rotation_ { rotation }
                , step_ { step }
            {
                // 누름 동작이 없는 요소라 Tab의 자리를 스스로 정한다.
                set_tab_stop(true);
                set_access_name(u8"회전 다이얼");
                set_tooltip(u8"화살표 " + to_u8(static_cast<int>(step_)) + u8"°, Page " + to_u8(static_cast<int>(page())) + u8"°, Home 0°, End 180°");
                // 화살표 두 축을 모두 받는다. 오른쪽과 위가 시계 방향이다. 초점은 다이얼에 남는다.
                luil::key_step_target steps {};
                steps.axis = luil::focus_axis::both;
                steps.up_increases = true;
                steps.on_step = [this](const luil::value_step step) { return std::optional { actions_of(step) }; };
                set_key_step_target(std::move(steps));
            }

            void arrange(const luil::arrange_context& context) override
            {
                scale_ = context.scale;
                const float side { std::min(context.slot.width, context.slot.height) };
                set_bounds({ context.slot.x, context.slot.y, side, side });
            }

            void draw(luil::draw_context& context, const luil::interaction_snapshot& interaction) const override
            {
                static_cast<void>(interaction);
                const luil::rect_f box { bounds() };
                const float center_x { box.x + box.width / 2.0f };
                const float center_y { box.y + box.height / 2.0f };
                const float radius { std::max(0.0f, box.width / 2.0f - 2.0f * scale_) };
                const float angle { rotation_ * std::numbers::pi_v<float> / 180.0f };
                SkPaint paint {};
                paint.setAntiAlias(true);
                paint.setStyle(SkPaint::kStroke_Style);
                paint.setStrokeWidth(2.0f * scale_);
                paint.setColor(context.palette.secondary_foreground);
                context.canvas.drawCircle(center_x, center_y, radius, paint);
                // 0도는 위이고 양수가 시계 방향이다 (확대 보기의 회전과 같다).
                paint.setColor(context.palette.accent);
                context.canvas.drawLine(center_x, center_y, center_x + radius * std::sin(angle), center_y - radius * std::cos(angle), paint);
            }

            // 보조 기술에는 범위가 있는 값(slider)이다. 값 글은 화면의 각도 label과 같은 말이다.
            [[nodiscard]] luil::access_info accessibility() const override
            {
                luil::access_info info { .role = luil::access_role::slider };
                info.name = access_name();
                info.range = luil::access_range { -180.0f, 180.0f, rotation_, step_, page() };
                info.value = to_u8(static_cast<int>(std::lround(rotation_))) + u8"°";
                return info;
            }

            // 값 정하기만 스스로 답한다. 범위 밖의 값은 끝으로 자른다. 그 밖의 명령은 기본에 맡긴다.
            [[nodiscard]] std::optional<std::vector<luil::input_action>> access_actions(const luil::access_request& request) const override
            {
                if (request.command != luil::access_command::set_value)
                    return ui_element::access_actions(request);
                if (std::isnan(request.value))
                    return std::vector<luil::input_action> {};
                return turn_to(std::clamp(request.value, -180.0f, 180.0f));
            }

        private:
            [[nodiscard]] float page() const noexcept
            {
                return 3.0f * step_;
            }

            // 화살표와 Page는 변화량을, Home과 End는 목표 각도를 낸다.
            [[nodiscard]] std::vector<luil::input_action> actions_of(const luil::value_step step) const
            {
                switch (step)
                {
                case luil::value_step::decrease:
                    return turn_by(-step_);
                case luil::value_step::increase:
                    return turn_by(step_);
                case luil::value_step::decrease_page:
                    return turn_by(-page());
                case luil::value_step::increase_page:
                    return turn_by(page());
                case luil::value_step::minimum:
                    return turn_to(0.0f);
                case luil::value_step::maximum:
                    return turn_to(180.0f);
                }
                return {};
            }

            // 걸음은 단추와 같은 상대 각도다. 다음 frame이 서기 전에 겹친 걸음도 저마다 한 걸음이다.
            // 180도를 넘는 값은 확대 보기의 계산이 접는다.
            [[nodiscard]] std::vector<luil::input_action> turn_by(const float degrees) const
            {
                return { luil::make_app_action(rotate_intent { degrees, {} }) };
            }

            // 목표가 정해진 요청은 절대 각도를 낸다. 여기서 변화량으로 바꾸면 이 요소가 그려진 때의 각도를 기준으로 재므로,
            // 다음 frame이 서기 전에 같은 요청이 두 번 오면 두 배로 돈다.
            // 지금 각도면 빈 목록이라 키를 삼키되 할 일이 없다.
            [[nodiscard]] std::vector<luil::input_action> turn_to(const float target) const
            {
                if (target == rotation_)
                    return {};
                return { luil::make_app_action(rotate_to_intent { target }) };
            }

            float rotation_ { 0.0f };
            float step_ { 0.0f };
            float scale_ { 1.0f };
        };
    }

    luil::zoom_view_config zoom_page::config() const
    {
        return {
            .owner = u8"diagram",
            .zoom = state_.zoom,
            .origin = state_.origin,
            .minimum_zoom = 0.1f,
            .maximum_zoom = 5.0f,
            .content_bounds = luil::rotated_bounds(page_bounds, state_.rotation),
            .zoom_by = [](const float factor, const luil::zoom_point anchor) { return luil::make_app_action(zoom_intent { factor, anchor }); },
            .pan_by = [](const luil::zoom_point delta) { return luil::make_app_action(pan_intent { delta }); },
            .zoom_to = [](const float value) { return luil::make_app_action(zoom_to_intent { value }); },
            .rotate_by = [](const float degrees, const luil::zoom_point anchor) { return luil::make_app_action(rotate_intent { degrees, anchor }); },
            .rotation = state_.rotation,
        };
    }

    bool zoom_page::handle(const luil::app_message& message)
    {
        if (const auto* const zoom { message.get<zoom_intent>() }; zoom != nullptr)
            state_ = luil::zoom_about(config(), viewport_, zoom->factor, zoom->anchor);
        else if (const auto* const pan { message.get<pan_intent>() }; pan != nullptr)
            state_ = luil::pan_by(config(), viewport_, pan->delta);
        else if (const auto* const target { message.get<zoom_to_intent>() }; target != nullptr)
            state_ = luil::zoom_about(config(), viewport_, target->value / state_.zoom, {});
        else if (const auto* const rotate { message.get<rotate_intent>() }; rotate != nullptr)
            state_ = luil::rotate_about(config(), viewport_, rotate->degrees, rotate->anchor);
        else if (const auto* const turned { message.get<rotate_to_intent>() }; turned != nullptr)
            state_ = luil::rotate_about(config(), viewport_, turned->degrees - state_.rotation, {});
        else if (const auto* const labels { message.get<zoom_labels_intent>() }; labels != nullptr)
            english_labels_ = labels->english;
        else
            return false;
        return true;
    }

    std::unique_ptr<luil::ui_element> zoom_page::build(const float width, const float height, const float scale)
    {
        const float controls_row { control_slot(app_metrics(), controls_height) };
        const float content_width { std::max(0.0f, width - page_padding.left - page_padding.right) };
        auto column { std::make_unique<luil::stack_element>(luil::ui_element_id { kind_layout, u8"zoom-page" }, luil::stack_config { .spacing = row_spacing, .padding = page_padding }) };
        add_page_header(*column, page_zoom, u8"zoom-help", u8"휠·두 손가락: 확대·회전 / 빈 곳 끌기: 이동 / 초점에서 +, -, 0, 화살표, Page, Shift+←→·Home: 회전 / 멈추면 커서가 숨는다", row_spacing);
        // 바깥 여백과 머리, 단추 줄 둘과 그 사이의 간격을 뺀 나머지가 도면의 창이다. 단추 줄은 폭이 모자라면 두 줄이 되므로 지어서 잰다.
        //  - 줌 단추의 동작이 창의 크기를 실으므로 창을 정한 뒤에 한 번 더 짓는다. 줄의 높이는 창의 크기와 무관하다.
        const float rows_height { fitted_height(*make_zoom_controls(controls_row), content_width, scale) + fitted_height(*make_rotation_controls(controls_row), content_width, scale) };
        viewport_ = { content_width, std::max(0.0f, height - (fitted_height(*column, width, scale) + rows_height + 3.0f * row_spacing)) };
        state_ = luil::zoom_about(config(), viewport_, 1.0f, {});
        column->add_fit(make_zoom_controls(controls_row));
        column->add_fit(make_rotation_controls(controls_row));
        auto view { std::make_unique<luil::zoom_view_element>(config()) };
        view->set_access_name(u8"도면 확대 보기");
        // 그림 위에서 포인터가 1.5초 멈추면 커서를 감춘다. 움직이거나 누르면 곧바로 돌아온다.
        view->set_cursor_idle_hide(std::chrono::milliseconds { 1500 });
        view->set_content(std::make_unique<diagram>(state_.rotation));
        column->add_flexible(std::move(view));
        return column;
    }

    std::unique_ptr<luil::ui_element> zoom_page::make_zoom_controls(const float row_height) const
    {
        // 축 맞춤 단추 둘이다 (image-frames-scaling-design.md). 계산은 라이브러리의 `zoom_fit_actions`이고 단추 글은 앱이 단다.
        //  - 맞추지 않는 축은 지금 창 가운데에 있는 도면 자리를 지킨다.
        auto controls { std::make_unique<flow_row_element>(luil::ui_element_id { kind_layout, u8"zoom-controls" }, 8.0f, row_height) };
        // 영어 앱은 세 칸을 채운다. 비워 두면 단추 이름이 기본 문구(축소·확대·맞춤)다.
        // 단추 폭이 56dp로 정해져 있어 "Zoom out"은 잘린다. 모바일 데모와 같이 세 글자 안팎으로 짧게 쓴다.
        luil::zoom_controls_config zoom_buttons { .view = config(), .viewport = viewport_ };
        if (english_labels_)
        {
            zoom_buttons.decrease_label = u8"Out";
            zoom_buttons.increase_label = u8"In";
            zoom_buttons.fit_label = u8"Fit";
        }

        controls->add(std::make_unique<luil::zoom_controls_element>(std::move(zoom_buttons)), 244.0f);
        const auto fit_button = [this](std::u8string owner, std::u8string text, const luil::zoom_fit axis) {
            auto button { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_layout, std::move(owner) }, luil::text_button_config { .text = std::move(text) }) };
            button->set_action(
                luil::ui_trigger::left_click, [view = config(), viewport = viewport_, axis](const luil::ui_action_context&) { return luil::zoom_fit_actions(view, viewport, 16.0f, 5.0f, axis); });
            return button;
        };
        controls->add(fit_button(u8"zoom-fit-width", u8"폭 맞춤", luil::zoom_fit::width), text_column_width(button_font_size, 72.0f));
        controls->add(fit_button(u8"zoom-fit-height", u8"높이 맞춤", luil::zoom_fit::height), text_column_width(button_font_size, 80.0f));
        // 줌 단추 글의 언어를 바꾸는 단추와 지금 언어다. 누르면 반대 언어를 절대 값으로 보낸다.
        auto language_toggle { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_layout, u8"zoom-label-toggle" }, luil::text_button_config { .text = u8"줌 단추 글 바꾸기" }) };
        language_toggle->set_action(luil::ui_trigger::left_click, luil::make_message_action(zoom_labels_intent { english_labels_ == false }));
        controls->add(std::move(language_toggle), text_column_width(button_font_size, 136.0f));
        controls->add(make_label({ kind_text, u8"zoom-label-language" }, english_labels_ ? u8"줌 단추 글: English" : u8"줌 단추 글: 기본", 13.0f, luil::label_color_role::primary), text_column_width(13.0f, 148.0f));
        return controls;
    }

    std::unique_ptr<luil::ui_element> zoom_page::make_rotation_controls(const float row_height) const
    {
        // 회전 단추 셋과 지금 각도다. 단추는 확대 보기의 키(Shift+←/→/Home)와 같은 `rotate_by` 메시지를 보내 UIA가 Invoke로 되풀이한다.
        //  - 0도 복귀는 지금 각도를 되돌리는 상대 각도다. 이미 0도면 할 일이 없으므로 단추를 끈다. 켜 둔 채 빈 동작을 내면
        //    보조 기술의 Invoke가 오류로 끝난다.
        auto rotation_controls { std::make_unique<flow_row_element>(luil::ui_element_id { kind_layout, u8"zoom-rotation-controls" }, 8.0f, row_height) };
        const luil::zoom_view_config settings { config() };
        const auto rotate_button = [&settings](std::u8string owner, std::u8string text, const float degrees) {
            auto button { std::make_unique<luil::text_button_element>(luil::ui_element_id { kind_layout, std::move(owner) }, luil::text_button_config { .text = std::move(text) }) };
            button->set_action(luil::ui_trigger::left_click, [view = settings, degrees](const luil::ui_action_context&) {
                return std::vector<luil::input_action> { view.rotate_by(degrees, {}) };
            });
            button->set_enabled(degrees != 0.0f);
            return button;
        };
        rotation_controls->add(rotate_button(u8"zoom-rotate-left", u8"-15°", -settings.rotation_step), text_column_width(button_font_size, 56.0f));
        rotation_controls->add(rotate_button(u8"zoom-rotate-right", u8"+15°", settings.rotation_step), text_column_width(button_font_size, 56.0f));
        rotation_controls->add(rotate_button(u8"zoom-rotate-reset", u8"0°", -state_.rotation), text_column_width(button_font_size, 48.0f));
        rotation_controls->add(std::make_unique<rotation_dial>(state_.rotation, settings.rotation_step), row_height);
        rotation_controls->add(
            make_label({ kind_text, u8"zoom-rotation" }, u8"회전 " + to_u8(static_cast<int>(std::lround(state_.rotation))) + u8"°", 13.0f, luil::label_color_role::primary), text_column_width(13.0f, 120.0f)
        );
        return rotation_controls;
    }
}

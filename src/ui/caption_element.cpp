#include "luil/ui/caption_element.h"

#include "luil/generated/codicons.h"
#include "luil/ui/button_element.h"
#include "luil/ui/draw_primitives.h"
#include "luil/ui/text_block.h"
#include "luil/ui/ui_platform.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRect.h"
#include "include/core/SkTypeface.h"

#include <memory>
#include <utility>

namespace luil {
    namespace {
        ui_action make_command_action(const ui_command command)
        {
            return [command](const ui_action_context&) -> std::vector<input_action> { return { input_action { command } }; };
        }

        // 비활성 창의 제목과 글리프의 색이다. 합성한 팔레트는 언제나 이 역할을 채운다.
        //  - 비운 것은 합성 없이 손으로 채운 팔레트다. 그대로 그리면 창이 뒤로 갈 때 제목과 단추가 투명해진다.
        [[nodiscard]] ui_color inactive_caption_ink(const ui_color_palette& palette) noexcept
        {
            if (palette.caption.inactive_foreground != 0)
                return palette.caption.inactive_foreground;
            return palette.disabled_foreground != 0 ? palette.disabled_foreground : palette.caption.foreground;
        }

        std::unique_ptr<button_element> make_caption_button(const ui_element_kind kind, const button_config config, const ui_command command, std::u8string tooltip)
        {
            auto button { std::make_unique<button_element>(ui_element_id { kind }, config) };
            // 창 chrome이다. 시스템 창도 Tab으로 창 버튼에 가지 않는다
            // (Alt+Space의 시스템 메뉴가 그 자리다).
            button->set_tab_stop(false);
            button->set_action(ui_trigger::left_click, make_command_action(command));
            button->set_tooltip(std::move(tooltip));
            return button;
        }
    }

    ui_element_id caption_button_element_id(const caption_button_hover hover) noexcept
    {
        switch (hover)
        {
        case caption_button_hover::minimize:
            return { ui_element_kind::caption_minimize };
        case caption_button_hover::maximize:
            return { ui_element_kind::caption_maximize };
        case caption_button_hover::close:
            return { ui_element_kind::caption_close };
        case caption_button_hover::none:
            break;
        }
        return {};
    }

    caption_element::caption_element(caption_config config)
        : ui_element { ui_element_id { ui_element_kind::caption } }
        , config_ { std::move(config) }
    {
        const button_config window_button {
            .glyph = codicons::icon_chrome_minimize,
            .icon_size = static_cast<float>(config_.metrics.button_icon_size),
            .corner_radius = 0.0f,
            .role = button_visual_role::caption,
        };

        // 앱 단추가 창 버튼보다 먼저 담긴다 — 화면에서 왼쪽에 서므로 보조 기술이 형제를 읽는 차례도
        // 화면의 차례와 같아야 한다.
        for (const caption_app_button& app : config_.app_buttons)
        {
            if (app.action == nullptr)
                continue;
            button_config app_config { window_button };
            app_config.glyph = app.glyph;
            auto button { std::make_unique<button_element>(ui_element_id { ui_element_kind::caption_app_button, app.key }, app_config) };
            button->set_action(ui_trigger::left_click, app.action);
            button->set_tooltip(app.tooltip);
            button->set_enabled(app.enabled);
            // 끌기 띠 위의 단추라 그 자리는 client다.
            button->set_caption_client(true);
            app_buttons_.push_back(button.get());
            add_child(std::move(button));
        }

        // 설정에서 빠진 버튼은 아예 만들지 않는다.
        // 자리도 차지하지 않고 그 창 스타일도 함께 빠진다
        // (caption-button-design.md).
        if (config_.buttons.minimize)
        {
            button_config minimize_config { window_button };
            auto minimize { make_caption_button(ui_element_kind::caption_minimize, minimize_config, ui_command::window_minimize, config_.minimize_tooltip) };
            minimize_ = minimize.get();
            add_child(std::move(minimize));
        }

        if (config_.buttons.maximize)
        {
            button_config maximize_config { window_button };
            maximize_config.glyph = codicons::icon_chrome_maximize;
            maximize_config.maximized_glyph = codicons::icon_chrome_restore;
            auto maximize { make_caption_button(ui_element_kind::caption_maximize, maximize_config, ui_command::window_toggle_maximize, config_.maximize_tooltip) };
            maximize_ = maximize.get();
            add_child(std::move(maximize));
        }

        if (config_.buttons.close)
        {
            button_config close_config { window_button };
            close_config.glyph = codicons::icon_chrome_close;
            close_config.role = button_visual_role::caption_close;
            auto close { make_caption_button(ui_element_kind::caption_close, close_config, ui_command::window_close, config_.close_tooltip) };
            close_ = close.get();
            add_child(std::move(close));
        }

        // 창 caption이 없는 플랫폼(macOS·모바일)에서는 보이지 않는다. 자리가 0이라 그려지지도 눌리지도 않지만, 보이는 경로에
        // 남으면 보조 기술이 화면에 없는 창 단추를 읽는다 (접근 색인은 보이는 경로 위의 것만 담는다).
        if (current_ui_platform().window_caption == false)
            set_visible(false);
    }

    // 오른쪽 끝에서 닫기 → 최대화 → 최소화 → 앱 단추 순으로 쌓는다.
    // 빠진 버튼은 자리를 차지하지 않아 남은 버튼이 오른쪽으로 당겨진다.
    const ui_element* caption_element::leftmost_button() const noexcept
    {
        if (app_buttons_.empty() == false)
            return app_buttons_.front();
        if (minimize_ != nullptr)
            return minimize_;
        if (maximize_ != nullptr)
            return maximize_;
        return close_;
    }

    void caption_element::arrange(const arrange_context& context)
    {
        const float scale { context.scale > 0.0f ? context.scale : 1.0f };
        const float caption_height { height_for(config_) * scale };
        set_bounds({ context.slot.x, context.slot.y, context.slot.width, caption_height });
        // 단추는 caption의 부품이라 caption이 꺼지면 함께 꺼진다.
        for (const std::unique_ptr<ui_element>& part : children())
            part->set_parent_enabled(enabled());

        const float button_width { static_cast<float>(config_.metrics.button_width) * scale };
        const float app_button_width { static_cast<float>(config_.metrics.app_button_width > 0 ? config_.metrics.app_button_width : config_.metrics.button_width) * scale };
        float edge { context.slot.x + context.slot.width };
        const auto place = [&edge, &context, caption_height](ui_element* const button, const float width) {
            if (button == nullptr)
                return;
            edge -= width;
            button->arrange(context.for_child({ edge, context.slot.y, width, caption_height }));
        };
        place(close_, button_width);
        place(maximize_, button_width);
        place(minimize_, button_width);
        // 앱 단추는 목록 차례대로 왼쪽에서 오른쪽이다. 오른쪽부터 놓으므로 거꾸로 돈다.
        for (auto app { app_buttons_.rbegin() }; app != app_buttons_.rend(); ++app)
            place(*app, app_button_width);
    }

    void caption_element::draw(draw_context& context, const interaction_snapshot& interaction) const
    {
        const float scale { context.scale > 0.0f ? context.scale : 1.0f };
        const rect_f box { bounds() };
        // 창 caption이 없는 플랫폼에서는 높이가 0이다. 그리지 않는다.
        if (box.height <= 0.0f)
            return;
        const SkPaint fill { solid_paint(context.palette.caption.background) };
        context.canvas.drawRect(SkRect::MakeXYWH(box.x, box.y, box.width, box.height), fill);

        // 비활성 창은 글과 글리프만 흐리게 그린다. 바탕은 그대로다.
        const bool active { context.window_active };
        const SkPaint foreground { solid_paint(active ? context.palette.caption.foreground : inactive_caption_ink(context.palette)) };
        const SkFont title_font { make_text_font(context, { .size = static_cast<float>(config_.metrics.title_font_size), .weight = context.metrics.font_weights.title }) };

        float title_left { box.x + static_cast<float>(config_.metrics.title_left_padding) * scale };
        if (context.codicon_typeface != nullptr && config_.application_icon != 0)
        {
            const SkFont icon_font { sk_ref_sp(context.codicon_typeface), static_cast<float>(config_.metrics.application_icon_size) * scale };
            const rect_f icon_slot { box.x, box.y, static_cast<float>(config_.metrics.application_icon_slot_width) * scale, box.height };
            const SkPaint icon_paint { active && config_.application_icon_color != nullptr ? solid_paint(config_.application_icon_color(context.palette)) : foreground };
            draw_centered_glyph(context.canvas, config_.application_icon, icon_slot, icon_font, icon_paint);
            title_left = box.x + static_cast<float>(config_.metrics.application_icon_slot_width + config_.metrics.title_icon_gap) * scale;
        }
        // 제목이 창 버튼을 침범하지 않도록 버튼 왼쪽까지만 그린다.
        // 버튼이 하나도 없으면 캡션 오른쪽 끝까지다.
        const ui_element* const leftmost { leftmost_button() };
        const float title_right { leftmost != nullptr ? leftmost->bounds().x - static_cast<float>(config_.metrics.title_icon_gap) * scale : box.x + box.width };
        const float title_limit { title_right - title_left };
        const float baseline { box.y + centered_text_baseline(title_font, box.height) };
        // 제목이 먼저 자리를 갖고 보조 글은 남은 자리다 — 모자라면 보조 글이 먼저 줄고, 제목이 다 차면 보조 글은 그리지 않는다.
        const float title_drawn { draw_text_within(context.canvas, config_.title, title_left, baseline, title_limit, title_font, foreground) };
        const float subtitle_limit { title_limit - title_drawn };
        // 줄인 제목 뒤에는 보조 글을 잇지 않는다 — "luil d… — 문서"처럼 남은 몇 픽셀에 `…`가 붙지 않게 한다.
        if (config_.subtitle.empty() == false && subtitle_limit >= 1.0f * scale && measure_text(config_.title, title_font) <= title_limit)
        {
            const SkFont subtitle_font { make_text_font(context, { .size = static_cast<float>(config_.metrics.title_font_size), .weight = context.metrics.font_weights.body_text }) };
            // 비활성에서 보조 글자색을 두면 흐려진 제목보다 밝게 선다.
            const SkPaint dim { active ? solid_paint(context.palette.secondary_foreground) : foreground };
            static_cast<void>(draw_text_within(context.canvas, config_.subtitle, title_left + title_drawn, baseline, subtitle_limit, subtitle_font, dim));
        }

        if (active)
        {
            draw_children(context, interaction);
            return;
        }
        // 단추는 쉬는 글리프를 caption 글자색으로 그린다. 그 역할만 바꾼 팔레트를 내려 준다. hover·눌림의 색은 다른 역할이라
        // 활성일 때와 같다.
        ui_color_palette dimmed { context.palette };
        dimmed.caption.foreground = inactive_caption_ink(context.palette);
        draw_context inactive { derive_draw_context(context, dimmed, context.scale) };
        draw_children(inactive, interaction);
    }

    // 창 caption이 없는 플랫폼(모바일)에서는 0이다. 앱이 caption을 넣어도 자리를 차지하지 않고,
    // 버튼도 크기 0으로 놓여 눌리지 않는다. 모바일의 맨 위는 앱 바(app_bar_element)의 자리다.
    float caption_element::height_for(const caption_config& config) noexcept
    {
        if (current_ui_platform().window_caption == false)
            return 0.0f;
        return static_cast<float>(config.metrics.height);
    }

    ui_tree make_caption_tree(const float window_width, const float scale, caption_config config)
    {
        auto caption { std::make_unique<caption_element>(std::move(config)) };
        caption->arrange({ { 0.0f, 0.0f, window_width, 0.0f }, scale });
        return ui_tree { std::move(caption) };
    }
    access_info caption_element::accessibility() const
    {
        if (config_.subtitle.empty())
            return { .role = access_role::title_bar, .name = config_.title };
        // 제목 + 공백 + 보조 글이다. 보조 글이 이미 공백(" — 문서")으로 시작하면 하나를 더하지 않는다.
        const bool spaced { config_.title.empty() || config_.subtitle.front() == u8' ' };
        return { .role = access_role::title_bar, .name = config_.title + (spaced ? u8"" : u8" ") + config_.subtitle };
    }
}

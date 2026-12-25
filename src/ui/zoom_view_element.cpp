#include "luil/ui/zoom_view_element.h"

#include "luil/ui/dialog_elements.h"
#include "luil/ui/label_element.h"
#include "ui/control_fit.h"
#include "ui/default_text.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace luil {
    namespace {
        [[nodiscard]] bool finite_point(const zoom_point point) noexcept
        {
            return std::isfinite(point.x) && std::isfinite(point.y);
        }

        // 도를 (-180, 180]로 접는다. 유한한 값만 받는다.
        [[nodiscard]] double fold_degrees(const double degrees) noexcept
        {
            const double folded { std::remainder(degrees, 360.0) };
            return folded <= -180.0 ? folded + 360.0 : folded;
        }

        struct rotation_terms
        {
            double cosine { 1.0 };
            double sine { 0.0 };
        };

        // 접은 각도의 코사인과 사인이다. 90도의 배수는 정확한 값을 줘서 가로세로 교환 같은 결과가 오차 없이 선다.
        [[nodiscard]] rotation_terms rotation_terms_of(const double folded) noexcept
        {
            if (folded == 0.0)
                return { 1.0, 0.0 };
            if (folded == 90.0)
                return { 0.0, 1.0 };
            if (folded == -90.0)
                return { 0.0, -1.0 };
            if (folded == 180.0)
                return { -1.0, 0.0 };
            const double radians { folded * std::numbers::pi / 180.0 };
            return { std::cos(radians), std::sin(radians) };
        }

        // 줌 단추 줄의 폭이다 (논리 픽셀, 글자 배율 1).
        constexpr float control_button_width { 56.0f };
        constexpr float control_label_width { 64.0f };
        constexpr float control_gap { 4.0f };

        // 배율의 글이다. 정수로 옮겨 적는다. 실수를 글로 바꾸면 소수점이 앱의 C 로캘을 따라 '.'이 아닐 수 있다.
        //  - 정수에 담을 수 없는 배율은 상한에서 멈춘다.
        [[nodiscard]] std::u8string percent_text(const float zoom)
        {
            const std::string digits { std::to_string(std::llround(std::min(static_cast<double>(zoom) * 100.0, 1.0e18))) };
            std::u8string text { digits.begin(), digits.end() };
            text += u8'%';
            return text;
        }

        [[nodiscard]] bool valid_config(const zoom_view_config& config) noexcept
        {
            if (std::isfinite(config.zoom) == false || config.zoom <= 0.0f || finite_point(config.origin) == false || std::isfinite(config.minimum_zoom) == false || config.minimum_zoom <= 0.0f
                || std::isfinite(config.maximum_zoom) == false || config.maximum_zoom < config.minimum_zoom || std::isfinite(config.rotation) == false || std::isfinite(config.rotation_step) == false
                || config.rotation_step <= 0.0f || config.rotation_step > 180.0f)
                return false;
            const zoom_double_tap& tap { config.double_tap };
            if (tap.enabled
                && (std::isfinite(tap.factor) == false || tap.factor <= 0.0f || std::isfinite(tap.fit_margin) == false || tap.fit_margin < 0.0f || std::isfinite(tap.maximum_fit_zoom) == false
                    || tap.maximum_fit_zoom <= 0.0f))
                return false;
            if (config.content_bounds.has_value() == false)
                return true;
            const rect_f& box { *config.content_bounds };
            return finite_point({ box.x, box.y }) && std::isfinite(box.width) && std::isfinite(box.height) && box.width > 0.0f && box.height > 0.0f && std::isfinite(box.x + box.width)
                && std::isfinite(box.y + box.height);
        }

        [[nodiscard]] zoom_view_state clamp_state(const zoom_view_config& config, const zoom_point viewport, zoom_view_state value) noexcept
        {
            if (valid_config(config) == false)
                return {};
            value.zoom = std::clamp(value.zoom, config.minimum_zoom, config.maximum_zoom);
            if (finite_point(value.origin) == false)
                value.origin = config.origin;
            value.rotation = std::isfinite(value.rotation) ? static_cast<float>(fold_degrees(value.rotation)) : 0.0f;
            if (config.content_bounds.has_value() == false || finite_point(viewport) == false || viewport.x <= 0.0f || viewport.y <= 0.0f)
                return value;
            const rect_f& box { *config.content_bounds };
            const auto clamp_axis = [zoom = value.zoom, contain = config.bounds == zoom_bounds::contain](const float origin, const float extent, const float start, const float length) {
                const double size { static_cast<double>(length) * zoom };
                if (contain)
                {
                    // 창보다 작으면 가운데, 크면 빈 곳이 보이지 않는 범위다.
                    if (size <= extent)
                        return static_cast<float>(-(static_cast<double>(start) + length / 2.0) * zoom);
                    const double low { extent / 2.0 - (static_cast<double>(start) + length) * zoom };
                    const double high { -extent / 2.0 - static_cast<double>(start) * zoom };
                    return static_cast<float>(std::clamp(static_cast<double>(origin), low, high));
                }
                // 1 논리 픽셀을 남긴다. 아주 작은 내용·창에서는 그 작은 쪽 전부다.
                const double overlap { std::min({ 1.0, static_cast<double>(extent), size }) };
                const double low { -extent / 2.0 - (static_cast<double>(start) + length) * zoom + overlap };
                const double high { extent / 2.0 - static_cast<double>(start) * zoom - overlap };
                return static_cast<float>(std::clamp(static_cast<double>(origin), low, high));
            };
            value.origin.x = clamp_axis(value.origin.x, viewport.x, box.x, box.width);
            value.origin.y = clamp_axis(value.origin.y, viewport.y, box.y, box.height);
            return value;
        }

        [[nodiscard]] std::vector<input_action> fit_actions(
            const zoom_view_config& config, const zoom_point viewport, const float margin = 16.0f, const float maximum = 1.0f, const zoom_fit axis = zoom_fit::whole)
        {
            if (config.content_bounds.has_value() == false || config.zoom_by == nullptr || config.pan_by == nullptr)
                return {};
            const zoom_view_state current { zoom_about(config, viewport, 1.0f, {}) };
            const zoom_view_state next { zoom_to_fit(config, viewport, margin, maximum, axis) };
            // 먼저 중앙에서 확대하면 원점도 비율만큼 움직인다. 이동은 그 뒤 원점과의 차이다.
            const float ratio { next.zoom / current.zoom };
            std::vector<input_action> result {};
            if (ratio != 1.0f)
                result.push_back(config.zoom_by(ratio, {}));
            // 확대의 경계 다듬기도 같은 식으로 반영한다.
            const zoom_view_state scaled { zoom_about(config, viewport, ratio, {}) };
            const zoom_point delta { next.origin.x - scaled.origin.x, next.origin.y - scaled.origin.y };
            if (delta != zoom_point {})
                result.push_back(config.pan_by(delta));
            return result;
        }
    }

    zoom_view_state zoom_about(const zoom_view_config& config, const zoom_point viewport, const float factor, const zoom_point anchor) noexcept
    {
        zoom_view_state current { clamp_state(config, viewport, { config.zoom, config.origin, config.rotation }) };
        if (valid_config(config) == false || std::isfinite(factor) == false || factor <= 0.0f || finite_point(anchor) == false)
            return current;
        const float next { static_cast<float>(std::clamp(static_cast<double>(current.zoom) * factor, static_cast<double>(config.minimum_zoom), static_cast<double>(config.maximum_zoom))) };
        if (next == current.zoom)
            return current;
        const double ratio { static_cast<double>(next) / current.zoom };
        const zoom_point origin {
            static_cast<float>(anchor.x - (anchor.x - static_cast<double>(current.origin.x)) * ratio),
            static_cast<float>(anchor.y - (anchor.y - static_cast<double>(current.origin.y)) * ratio),
        };
        return clamp_state(config, viewport, { next, origin, current.rotation });
    }

    zoom_view_state rotate_about(const zoom_view_config& config, const zoom_point viewport, const float degrees, const zoom_point anchor) noexcept
    {
        const zoom_view_state current { clamp_state(config, viewport, { config.zoom, config.origin, config.rotation }) };
        if (valid_config(config) == false || std::isfinite(degrees) == false || finite_point(anchor) == false)
            return current;
        const double folded { fold_degrees(degrees) };
        if (folded == 0.0)
            return current;
        const rotation_terms terms { rotation_terms_of(folded) };
        const double across { anchor.x - static_cast<double>(current.origin.x) };
        const double down { anchor.y - static_cast<double>(current.origin.y) };
        const zoom_point origin {
            static_cast<float>(anchor.x - (across * terms.cosine - down * terms.sine)),
            static_cast<float>(anchor.y - (across * terms.sine + down * terms.cosine)),
        };
        if (finite_point(origin) == false)
            return current;
        return { current.zoom, origin, static_cast<float>(fold_degrees(static_cast<double>(current.rotation) + folded)) };
    }

    zoom_point rotate_point(const zoom_point point, const float degrees) noexcept
    {
        if (std::isfinite(degrees) == false || finite_point(point) == false)
            return point;
        const double folded { fold_degrees(degrees) };
        if (folded == 0.0)
            return point;
        const rotation_terms terms { rotation_terms_of(folded) };
        return { static_cast<float>(point.x * terms.cosine - point.y * terms.sine), static_cast<float>(point.x * terms.sine + point.y * terms.cosine) };
    }

    rect_f rotated_bounds(const rect_f& bounds, const float degrees) noexcept
    {
        if (std::isfinite(degrees) == false || fold_degrees(degrees) == 0.0)
            return bounds;
        const std::array<zoom_point, 4> corners {
            rotate_point({ bounds.x, bounds.y }, degrees),
            rotate_point({ bounds.x + bounds.width, bounds.y }, degrees),
            rotate_point({ bounds.x, bounds.y + bounds.height }, degrees),
            rotate_point({ bounds.x + bounds.width, bounds.y + bounds.height }, degrees),
        };
        float left { corners[0].x };
        float top { corners[0].y };
        float right { corners[0].x };
        float bottom { corners[0].y };
        for (const zoom_point corner : corners)
        {
            left = std::min(left, corner.x);
            top = std::min(top, corner.y);
            right = std::max(right, corner.x);
            bottom = std::max(bottom, corner.y);
        }
        return { left, top, right - left, bottom - top };
    }

    zoom_view_state pan_by(const zoom_view_config& config, const zoom_point viewport, const zoom_point delta) noexcept
    {
        zoom_view_state current { clamp_state(config, viewport, { config.zoom, config.origin, config.rotation }) };
        if (finite_point(delta) == false)
            return current;
        current.origin.x += delta.x;
        current.origin.y += delta.y;
        return clamp_state(config, viewport, current);
    }

    zoom_point pan_blocked(const zoom_view_config& config, const zoom_point viewport, const zoom_point delta) noexcept
    {
        if (finite_point(delta) == false)
            return {};
        const zoom_view_state current { clamp_state(config, viewport, { config.zoom, config.origin, config.rotation }) };
        const zoom_view_state next { pan_by(config, viewport, delta) };
        return { delta.x - (next.origin.x - current.origin.x), delta.y - (next.origin.y - current.origin.y) };
    }

    zoom_edge_swipe judge_edge_swipe(const zoom_edge_swipe_config& config, const zoom_point moved, const zoom_point blocked, const zoom_point velocity) noexcept
    {
        zoom_edge_swipe result { blocked, velocity, 0, 0 };
        if (finite_point(moved) == false || finite_point(blocked) == false || finite_point(velocity) == false)
            return result;
        // 막힌 쪽(손가락 방향)으로 충분히 막혔고, 그 축은 거의 옮겨지지 않았고(이미 끝이었다), 그쪽으로 빨랐다.
        const auto judge = [&config](const float axis_moved, const float axis_blocked, const float axis_velocity) {
            const float direction { axis_blocked < 0.0f ? -1.0f : 1.0f };
            if (std::abs(axis_blocked) < config.minimum_distance || std::abs(axis_moved) >= config.minimum_distance || axis_velocity * direction < config.minimum_velocity)
                return 0;
            return axis_blocked < 0.0f ? -1 : 1;
        };
        result.horizontal = judge(moved.x, blocked.x, velocity.x);
        result.vertical = judge(moved.y, blocked.y, velocity.y);
        return result;
    }

    std::vector<input_action> double_tap_zoom(const zoom_view_config& config, const zoom_point viewport, const zoom_point anchor)
    {
        if (config.zoom_by == nullptr || valid_config(config) == false)
            return {};
        const zoom_double_tap& tap { config.double_tap };
        const zoom_view_state current { zoom_about(config, viewport, 1.0f, {}) };
        const bool fit { config.content_bounds.has_value() };
        const float base { fit ? zoom_to_fit(config, viewport, tap.fit_margin, tap.maximum_fit_zoom).zoom : 1.0f };
        // 손가락 두 개로 조금 움직였어도 기준이라고 본다. 1%보다 작은 차이는 눈에 보이지 않는다.
        if (std::abs(current.zoom - base) <= base * 0.01f)
        {
            const float target { std::clamp(base * tap.factor, config.minimum_zoom, config.maximum_zoom) };
            if (target == current.zoom || finite_point(anchor) == false)
                return {};
            return { config.zoom_by(target / current.zoom, anchor) };
        }
        if (fit)
            return fit_actions(config, viewport, tap.fit_margin, tap.maximum_fit_zoom);
        return { config.zoom_by(1.0f / current.zoom, {}) };
    }

    zoom_view_state zoom_to_fit(const zoom_view_config& config, const zoom_point viewport, const float margin, const float maximum_fit_zoom, const zoom_fit axis) noexcept
    {
        const zoom_view_state current { clamp_state(config, viewport, { config.zoom, config.origin, config.rotation }) };
        // 맞출 축의 창만 여백보다 넓으면 된다 — 폭 맞춤은 낮은 창에서도 선다.
        const bool needs_width { axis != zoom_fit::height };
        const bool needs_height { axis != zoom_fit::width };
        if (valid_config(config) == false || config.content_bounds.has_value() == false || finite_point(viewport) == false || std::isfinite(margin) == false || margin < 0.0f
            || std::isfinite(maximum_fit_zoom) == false || maximum_fit_zoom <= 0.0f || (needs_width && viewport.x <= margin * 2.0f) || (needs_height && viewport.y <= margin * 2.0f))
            return current;
        const rect_f& box { *config.content_bounds };
        const float across { (viewport.x - margin * 2.0f) / box.width };
        const float down { (viewport.y - margin * 2.0f) / box.height };
        const float fitted { axis == zoom_fit::whole ? std::min(across, down) : (axis == zoom_fit::width ? across : down) };
        const float zoom { std::clamp(std::min(fitted, maximum_fit_zoom), config.minimum_zoom, config.maximum_zoom) };
        const zoom_point centered { -(box.x + box.width / 2.0f) * zoom, -(box.y + box.height / 2.0f) * zoom };
        // 맞추지 않는 축은 지금 창 가운데의 내용 자리를 지킨다. 원점은 창 가운데 기준이라 배율의 비만큼 늘면 그 자리다.
        const float ratio { zoom / current.zoom };
        const zoom_point origin { axis == zoom_fit::height ? current.origin.x * ratio : centered.x, axis == zoom_fit::width ? current.origin.y * ratio : centered.y };
        return clamp_state(config, viewport, { zoom, origin, current.rotation });
    }

    std::vector<input_action> zoom_fit_actions(const zoom_view_config& config, const zoom_point viewport, const float margin, const float maximum_fit_zoom, const zoom_fit axis)
    {
        return fit_actions(config, viewport, margin, maximum_fit_zoom, axis);
    }

    zoom_view_element::zoom_view_element(zoom_view_config config)
        : ui_element { { ui_element_kind::zoom_view, config.owner } }
        , config_ { std::move(config) }
    {
        if (valid_config(config_) == false)
            throw std::invalid_argument { "Invalid zoom view configuration" };
        set_clip_children(true);
        set_tab_stop(true);
        set_hit_opaque(true);
        zoom_source source { config_.zoom_by, config_.pan_by, 1.0f, config_.wheel, [this](const key_pressed_event& event) { return keys(event); } };
        source.rotate_by = config_.rotate_by;
        set_zoom_source(std::move(source));
    }

    zoom_source zoom_view_element::make_source(const zoom_point viewport) const
    {
        zoom_source source { config_.zoom_by, config_.pan_by, scale_, config_.wheel, [this](const key_pressed_event& event) { return keys(event); } };
        source.rotate_by = config_.rotate_by;
        if (config_.edge_swipe)
        {
            // 배치한 상태의 사본으로 잰다. 그 뒤 앱이 상태를 바꿔도 이 접촉의 기준은 누를 때의 것이다.
            source.pan_room = [config = config_, viewport](const zoom_point offset, const zoom_point delta) {
                zoom_view_config moved { config };
                moved.origin = { config.origin.x + offset.x, config.origin.y + offset.y };
                const zoom_point blocked { pan_blocked(moved, viewport, delta) };
                return zoom_point { delta.x - blocked.x, delta.y - blocked.y };
            };
            source.edge_swipe = config_.edge_swipe;
            source.edge_swipe_config = config_.edge_swipe_config;
        }
        if (config_.double_tap.enabled && config_.zoom_by && config_.pan_by)
            source.double_tap = [config = config_, viewport](const zoom_point anchor) { return double_tap_zoom(config, viewport, anchor); };
        return source;
    }

    void zoom_view_element::set_content(std::unique_ptr<ui_element> content)
    {
        if (content_ != nullptr)
            throw std::logic_error { "Zoom view accepts one content element" };
        if (content == nullptr)
            return;
        content_ = content.get();
        add_child(std::move(content));
    }

    void zoom_view_element::arrange(const arrange_context& context)
    {
        set_bounds(context.slot);
        scale_ = std::isfinite(context.scale) && context.scale > 0.0f ? context.scale : 1.0f;
        const zoom_point viewport { bounds().width / scale_, bounds().height / scale_ };
        const zoom_view_state value { zoom_about(config_, viewport, 1.0f, {}) };
        config_.zoom = value.zoom;
        config_.origin = value.origin;
        config_.rotation = value.rotation;
        set_zoom_source(make_source(viewport));
        if (content_ == nullptr)
            return;
        const rect_f content { config_.content_bounds.value_or(rect_f { 0.0f, 0.0f, viewport.x / value.zoom, viewport.y / value.zoom }) };
        const float scale { scale_ * value.zoom };
        const rect_f slot {
            bounds().x + bounds().width / 2.0f + value.origin.x * scale_ + content.x * scale,
            bounds().y + bounds().height / 2.0f + value.origin.y * scale_ + content.y * scale,
            content.width * scale,
            content.height * scale,
        };
        arrange_context child { context.for_child(slot) };
        child.scale = scale;
        child.scroll_offset = 0.0f;
        content_->arrange(child);
    }

    void zoom_view_element::draw(draw_context& context, const interaction_snapshot& interaction) const
    {
        draw_context child { derive_draw_context(context, context.palette, scale_ * config_.zoom) };
        draw_children(child, interaction);
    }

    zoom_view_state zoom_view_element::state() const noexcept
    {
        return { config_.zoom, config_.origin, config_.rotation };
    }

    access_info zoom_view_element::accessibility() const
    {
        return { .role = access_role::pane, .name = access_name(), .range = access_range { config_.minimum_zoom, config_.maximum_zoom, config_.zoom } };
    }

    std::optional<std::vector<input_action>> zoom_view_element::access_actions(const access_request& request) const
    {
        if (request.command != access_command::set_value || config_.zoom_to == nullptr || std::isfinite(request.value) == false)
            return std::nullopt;
        const float value { std::clamp(request.value, config_.minimum_zoom, config_.maximum_zoom) };
        // 절대 명령은 낡은 frame에서도 같은 목표를 보낸다.
        return std::vector<input_action> { config_.zoom_to(value) };
    }

    std::optional<std::vector<input_action>> zoom_view_element::keys(const key_pressed_event& event) const
    {
        if (event.shortcut_modifier_down())
            return std::nullopt;
        // Shift+←/→는 한 걸음씩, Shift+Home은 0도 복귀다. 회전을 켠 보기만 쓰고, 아니면 Shift+화살표는 이동으로 남는다.
        // 이미 0도면 키만 소비하고 메시지는 없다.
        if (config_.rotate_by && event.shift && (event.key == key_code::arrow_left || event.key == key_code::arrow_right || event.key == key_code::home))
        {
            const float degrees { event.key == key_code::home ? -config_.rotation : (event.key == key_code::arrow_right ? config_.rotation_step : -config_.rotation_step) };
            if (degrees == 0.0f)
                return std::vector<input_action> {};
            return std::vector<input_action> { config_.rotate_by(degrees, {}) };
        }
        if (event.key == key_code::zoom_in || event.key == key_code::zoom_out)
            return config_.zoom_by ? std::vector<input_action> { config_.zoom_by(event.key == key_code::zoom_in ? 1.2f : 1.0f / 1.2f, {}) } : std::vector<input_action> {};
        const zoom_point viewport { bounds().width / scale_, bounds().height / scale_ };
        if (event.key == key_code::key_0)
        {
            if (config_.content_bounds.has_value())
                return fit_actions(config_, viewport);
            return config_.zoom_by ? std::vector<input_action> { config_.zoom_by(1.0f / config_.zoom, {}) } : std::vector<input_action> {};
        }
        zoom_point delta {};
        switch (event.key)
        {
        case key_code::arrow_left:
            delta.x = 32.0f;
            break;
        case key_code::arrow_right:
            delta.x = -32.0f;
            break;
        case key_code::arrow_up:
            delta.y = 32.0f;
            break;
        case key_code::arrow_down:
            delta.y = -32.0f;
            break;
        case key_code::page_up:
            delta.y = viewport.y * 0.9f;
            break;
        case key_code::page_down:
            delta.y = -viewport.y * 0.9f;
            break;
        default:
            return std::nullopt;
        }
        return config_.pan_by ? std::vector<input_action> { config_.pan_by(delta) } : std::vector<input_action> {};
    }

    zoom_controls_element::zoom_controls_element(zoom_controls_config config)
        : ui_element { { ui_element_kind::zoom_controls, config.view.owner } }
    {
        if (valid_config(config.view) == false)
            throw std::invalid_argument { "Invalid zoom controls configuration" };
        set_clip_children(true);
        // 글은 앱이 준 칸이고 비면 기본 문구다. 단추의 글이 곧 접근 이름이다.
        const auto button = [this, &config](const ui_element_kind kind, const std::u8string& configured, const std::u8string_view fallback, ui_action action, const bool enabled) {
            const std::u8string text { default_text::text_or_default(configured, fallback) };
            auto element { std::make_unique<text_button_element>(ui_element_id { kind, config.view.owner }, text_button_config { .text = text }) };
            element->set_access_name(text);
            element->set_action(ui_trigger::left_click, std::move(action));
            element->set_enabled(enabled);
            add_child(std::move(element));
        };
        const auto zoom_action = [change = config.view.zoom_by](const float factor) -> ui_action {
            if (change == nullptr)
                return {};
            return [change, factor](const ui_action_context&) -> std::vector<input_action> { return { change(factor, {}) }; };
        };
        button(ui_element_kind::zoom_decrease, config.decrease_label, default_text::zoom_decrease(), zoom_action(1.0f / 1.2f), config.view.zoom_by != nullptr && config.view.zoom > config.view.minimum_zoom);
        longest_percent_ = percent_text(config.view.maximum_zoom);
        std::u8string percent { percent_text(std::clamp(config.view.zoom, config.view.minimum_zoom, config.view.maximum_zoom)) };
        add_child(std::make_unique<label_element>(ui_element_id { ui_element_kind::zoom_label, config.view.owner }, label_config { .text = std::move(percent) }));
        button(ui_element_kind::zoom_increase, config.increase_label, default_text::zoom_increase(), zoom_action(1.2f), config.view.zoom_by != nullptr && config.view.zoom < config.view.maximum_zoom);
        if (config.view.content_bounds.has_value())
            button(
                ui_element_kind::zoom_fit, config.fit_label, default_text::zoom_fit(), [config](const ui_action_context&) { return fit_actions(config.view, config.viewport, config.fit_margin, config.maximum_fit_zoom); },
                config.view.zoom_by != nullptr && config.view.pan_by != nullptr);
    }

    void zoom_controls_element::arrange(const arrange_context& context)
    {
        set_bounds(context.slot);
        const float scale { std::isfinite(context.scale) && context.scale > 0.0f ? context.scale : 1.0f };
        const float gaps { static_cast<float>(children().size() - 1u) };
        // 글자 배율 1의 폭만큼을 받지 못한 줄은 모든 부품을 같은 비율로 줄인다.
        const float usual { (control_label_width + gaps * (control_button_width + control_gap)) * scale };
        const float fit { std::clamp(context.slot.width / usual, 0.0f, 1.0f) };

        const measure_context measure { context.measure() };
        std::vector<float> widths {};
        float label { 0.0f };
        float buttons { 0.0f };
        for (const std::unique_ptr<ui_element>& child : children())
        {
            const float width { wanted_width(*child, measure) };
            widths.push_back(width);
            (child->id().kind == ui_element_kind::zoom_label ? label : buttons) += width;
        }
        // 글자가 커져 늘어난 몫이 자리에 다 들지 않으면 단추만 더 줄인다. 배율 값은 줄이면 다른 값으로 읽힌다.
        float button_fit { fit };
        if (label > control_label_width || buttons > gaps * control_button_width)
        {
            const float room { context.slot.width - (label + gaps * control_gap) * scale * fit };
            button_fit = std::clamp(room / (buttons * scale), 0.0f, 1.0f);
        }

        float x { context.slot.x };
        for (std::size_t index { 0 }; index < widths.size(); ++index)
        {
            ui_element& child { *children()[index] };
            const float width { widths[index] * scale * (child.id().kind == ui_element_kind::zoom_label ? fit : button_fit) };
            child.set_parent_enabled(enabled());
            child.arrange(context.for_child({ x, context.slot.y, width, context.slot.height }));
            x += width + control_gap * scale * fit;
        }
    }

    float zoom_controls_element::wanted_width(const ui_element& child, const measure_context& context) const
    {
        const float unlimited { std::numeric_limits<float>::infinity() };
        const bool label { child.id().kind == ui_element_kind::zoom_label };
        const float usual { label ? control_label_width : control_button_width };
        const float growth { text_growth(label ? label_config {}.font_size : context.style_metrics().body_font_size) };
        if (growth <= 1.0f)
            return usual;
        if (label == false)
            return std::clamp(child.preferred_size(context, unlimited).value_or(size_f {}).width, usual, usual * growth);

        // 자릿수가 같아도 숫자마다 폭이 다른 글꼴이 있다. 가장 넓은 숫자로 채운 글이 가장 긴 글이다.
        float widest { usual };
        for (char8_t digit { u8'0' }; digit <= u8'9'; ++digit)
        {
            std::u8string text { longest_percent_ };
            std::fill(text.begin(), text.end() - 1, digit);
            const label_element sample { child.id(), label_config { .text = std::move(text) } };
            widest = std::max(widest, sample.preferred_size(context, unlimited).value_or(size_f {}).width);
        }
        return std::min(widest, usual * growth);
    }

    std::optional<size_f> zoom_controls_element::preferred_size(const measure_context& context, const float available_width) const
    {
        static_cast<void>(available_width);
        size_f size { control_gap * static_cast<float>(children().size() - 1u), 0.0f };
        for (const std::unique_ptr<ui_element>& child : children())
        {
            size.width += wanted_width(*child, context);
            size.height = std::max(size.height, child->preferred_size(context, std::numeric_limits<float>::infinity()).value_or(size_f {}).height);
        }
        return size;
    }

    void zoom_controls_element::draw(draw_context& context, const interaction_snapshot& interaction) const
    {
        draw_children(context, interaction);
    }
}

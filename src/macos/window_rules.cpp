#include "macos/window_rules.h"

#include "host/screen_position.h"
#include "luil/ui/caption_element.h"
#include "luil/ui/ui_tree.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace luil::macos {
    std::optional<window_placement> accepted_initial_placement(
        const window_placement& placement, const int minimum_width, const int minimum_height, const std::span<const display_info> displays) noexcept
    {
        if (placement.valid() == false || placement_end_in_range(placement) == false)
            return std::nullopt;
        if (placement.width < minimum_width || placement.height < minimum_height)
            return std::nullopt;
        const screen_rect bounds { placement.x, placement.y, placement.x + placement.width, placement.y + placement.height };
        const auto overlaps = [&bounds](const display_info& display) {
            const screen_rect& screen { display.bounds };
            return bounds.left < screen.right && screen.left < bounds.right && bounds.top < screen.bottom && screen.top < bounds.bottom;
        };
        if (std::ranges::none_of(displays, overlaps))
            return std::nullopt;
        return placement;
    }

    screen_rect first_window_bounds(
        const screen_rect& requested, const int minimum_width, const int minimum_height, const std::span<const display_info> displays) noexcept
    {
        // 두 구간이 겹친 길이다. 떨어져 있으면 그 거리의 음수다.
        const auto overlap = [](const int first, const int last, const int from, const int to) {
            return static_cast<std::int64_t>(std::min(last, to)) - std::max(first, from);
        };
        const display_info* chosen { nullptr };
        std::int64_t chosen_area { 0 };
        std::int64_t chosen_distance { 0 };
        for (const display_info& display : displays)
        {
            const std::int64_t across { overlap(requested.left, requested.right, display.bounds.left, display.bounds.right) };
            const std::int64_t down { overlap(requested.top, requested.bottom, display.bounds.top, display.bounds.bottom) };
            const std::int64_t area { std::max<std::int64_t>(across, 0) * std::max<std::int64_t>(down, 0) };
            const std::int64_t distance { std::max<std::int64_t>(-across, 0) + std::max<std::int64_t>(-down, 0) };
            if (chosen == nullptr || area > chosen_area || (area == chosen_area && distance < chosen_distance))
            {
                chosen = &display;
                chosen_area = area;
                chosen_distance = distance;
            }
        }
        int width { requested.right - requested.left };
        int height { requested.bottom - requested.top };
        if (chosen == nullptr)
            return { requested.left, requested.top, requested.left + std::max(width, minimum_width), requested.top + std::max(height, minimum_height) };
        const screen_rect& work { chosen->work_area };
        width = std::max(std::min(width, work.right - work.left), minimum_width);
        height = std::max(std::min(height, work.bottom - work.top), minimum_height);
        const auto [x, y] { clamp_popup_position(requested.left, requested.top, width, height, { work.left, work.top, work.right, work.bottom }) };
        return { x, y, x + width, y + height };
    }

    window_placement placement_to_return(zoom_memory& memory, const window_placement& current) noexcept
    {
        if (current.maximized)
            memory.zooming_in = false;
        else if (memory.zooming_in == false)
            memory.normal = current;
        window_placement placement { memory.normal.value_or(current) };
        placement.maximized = current.maximized;
        return placement;
    }

    caption_hit custom_caption_hit(const ui_tree* const tree, const float x, const float y, const int client_width, const float scale) noexcept
    {
        if (tree == nullptr)
            return caption_hit::client;
        const auto* const caption { dynamic_cast<const caption_element*>(tree->find(ui_element_id { ui_element_kind::caption })) };
        if (caption == nullptr)
            return caption_hit::client;
        const caption_config& config { caption->config() };
        const std::uint32_t dpi { static_cast<std::uint32_t>(std::lround(std::max(scale, 0.01f) * 96.0f)) };
        const caption_band band { caption_band_in(tree, client_width, dpi, config.metrics) };
        const caption_layout layout { make_caption_layout(band, dpi, config.metrics, config.buttons) };
        const int pixel_x { static_cast<int>(std::floor(x)) };
        const int pixel_y { static_cast<int>(std::floor(y)) };
        const caption_hit hit { hit_test_caption(layout, pixel_x, pixel_y) };
        if (hit == caption_hit::drag && tree->caption_client_at(x, y))
            return caption_hit::client;
        return hit;
    }

    title_double_click parse_title_double_click(const std::u8string_view value) noexcept
    {
        if (value == u8"Minimize")
            return title_double_click::minimize;
        if (value == u8"None")
            return title_double_click::none;
        return title_double_click::zoom;
    }

    screen_rect dragged_window_bounds(const screen_rect& start, const screen_point pressed, const screen_point pointer) noexcept
    {
        const int dx { pointer.x - pressed.x };
        const int dy { pointer.y - pressed.y };
        return { start.left + dx, start.top + dy, start.right + dx, start.bottom + dy };
    }

    screen_rect moving_bounds_kept_size(const screen_rect& proposed, const screen_rect& adjusted) noexcept
    {
        return { adjusted.left, adjusted.top, adjusted.left + proposed.width(), adjusted.top + proposed.height() };
    }

    bool application_shown(const bool application_hidden, const std::span<const window_presence> windows) noexcept
    {
        if (application_hidden)
            return false;
        return std::ranges::any_of(windows, [](const window_presence& window) { return window.visible && window.miniaturized == false && window.occluded == false; });
    }

    std::optional<app_lifecycle> lifecycle_change(const std::optional<app_lifecycle> reported, const bool shown) noexcept
    {
        if (shown && reported != app_lifecycle::foreground)
            return app_lifecycle::foreground;
        if (shown == false && reported == app_lifecycle::foreground)
            return app_lifecycle::background;
        return std::nullopt;
    }

    terminate_step terminate_step_for(const bool quitting, const bool session_ending) noexcept
    {
        if (quitting)
            return terminate_step::end_run;
        return session_ending ? terminate_step::quit_now : terminate_step::ask_app;
    }

    bool terminate_allowed(const bool session_ending, const bool closed) noexcept
    {
        return session_ending && closed;
    }

    popup_screen_frame place_popup_on_screen(
        const screen_point origin, const int offset_x, const int offset_y, const int width, const int height, const screen_area& work, const bool anchor_is_popup) noexcept
    {
        int x { origin.x + offset_x };
        const int y { origin.y + offset_y };
        const int visible { std::min(height, std::max(1, work.bottom - work.top)) };
        // 하위 메뉴가 오른쪽 끝을 넘으면 앵커 popup의 왼쪽에 선다.
        if (anchor_is_popup && x + width > work.right)
            x = origin.x - width;
        const auto [clamped_x, clamped_y] { clamp_popup_position(x, y, width, visible, work) };
        return { clamped_x, clamped_y, width, visible };
    }
}

#include "host/popup_reconcile.h"

#include "luil/app/app_host.h"

#include <algorithm>

namespace luil {
    namespace {
        [[nodiscard]] const popup_placement* find_by_id(const std::span<const popup_placement> placements, const std::u8string& id)
        {
            for (const popup_placement& placement : placements)
                if (placement.id == id)
                    return &placement;
            return nullptr;
        }

        [[nodiscard]] bool visible(const popup_placement& placement) noexcept
        {
            return placement.width > 0 && placement.height > 0;
        }

        struct popup_order
        {
            std::vector<std::size_t> indices {};
            std::vector<bool> placed {};
        };

        [[nodiscard]] popup_order resolve_popup_order(const std::span<const popup_placement> wanted, const std::span<const std::u8string> roots)
        {
            popup_order result {};
            result.placed.resize(wanted.size());
            for (std::size_t pass { 0 }; pass < wanted.size(); ++pass)
            {
                bool changed { false };
                for (std::size_t index { 0 }; index < wanted.size(); ++index)
                {
                    const auto& item { wanted[index] };
                    if (result.placed[index] || item.id.empty() || visible(item) == false
                        || std::count_if(wanted.begin(), wanted.end(), [&item](const auto& other) { return other.id == item.id; }) != 1
                        || std::find(roots.begin(), roots.end(), item.id) != roots.end())
                        continue;
                    const bool root { std::find(roots.begin(), roots.end(), item.anchor) != roots.end() };
                    const bool parent { std::any_of(result.indices.begin(), result.indices.end(), [&](const auto previous) { return wanted[previous].id == item.anchor; }) };
                    if (root || parent)
                    {
                        result.placed[index] = true;
                        result.indices.push_back(index);
                        changed = true;
                    }
                }
                if (changed == false)
                    break;
            }
            return result;
        }
    }

    std::vector<std::size_t> order_popup_placements(const std::span<const popup_placement> wanted, const std::span<const std::u8string> roots)
    {
        return resolve_popup_order(wanted, roots).indices;
    }

    std::vector<bool> input_popup_mask(const ui_frame& frame, const ui_platform& platform)
    {
        if (frame.popups.empty())
            return {};

        // 모바일의 overlay는 주 표면에서 끝나는 사슬에만 선다. 데스크톱도 크기가 없는 보조 창에는 붙지 못한다.
        std::vector<std::u8string> roots { u8"" };
        if (platform.form_factor == ui_form_factor::desktop)
        {
            for (const ui_window& window : frame.windows)
            {
                if (window.width > 0.0f && window.height > 0.0f)
                    roots.push_back(window.id);
            }
            for (const ui_docked_surface& docked : frame.docked_surfaces)
                roots.push_back(docked.id);
        }

        std::vector<popup_placement> logical {};
        logical.reserve(frame.popups.size());
        for (const ui_popup& popup : frame.popups)
        {
            // 시스템 항목은 보통 앵커를 무시한다. 지원하더라도 트레이가 없는 frame에는 사슬이 서지 않는다.
            const bool system { popup.system_anchor.has_value() };
            const bool anchored { system == false || (platform.capabilities.system_item_popups && frame.tray.has_value()) };
            const bool drawable { popup.tree != nullptr || platform.form_factor == ui_form_factor::desktop };
            logical.push_back({ popup.id, 0, 0, anchored && drawable && popup.width > 0.0f ? 1 : 0, popup.height > 0.0f ? 1 : 0
                , system ? std::u8string {} : popup.anchor
            });
        }
        return resolve_popup_order(logical, roots).placed;
    }

    popup_corner resolve_popup_corner(const popup_corner requested, const bool rounded_supported) noexcept
    {
        if (rounded_supported == false)
            return popup_corner::square;
        // OS 기본은 이 OS가 popup에 쓰는 모양이다 — Windows 11의 메뉴·tooltip은 작게 둥글다.
        return requested == popup_corner::system ? popup_corner::round_small : requested;
    }

    popup_shape resolve_popup_shape(const popup_corner requested, const bool border, const bool rounded_supported) noexcept
    {
        const popup_corner corner { resolve_popup_corner(requested, rounded_supported) };
        const bool rounded { corner != popup_corner::square };
        return popup_shape {
            .corner = corner,
            .drop_shadow = rounded == false,
            .line = border && rounded == false,
            .system_border = border && rounded,
        };
    }

    popup_shape resolve_popup_shape_for(const ui_frame& frame, const ui_popup& popup, const bool rounded_supported) noexcept
    {
        // 그 popup을 그리는 것과 같은 차례다 (`frame_style`): popup tree의 스타일, frame의 스타일, 내장 스타일.
        const ui_style* const own { popup.tree != nullptr ? popup.tree->style().get() : nullptr };
        const ui_style& style { own != nullptr ? *own : frame.style != nullptr ? *frame.style : default_ui_style() };
        if (popup.transparent)
            return { .drop_shadow = false, .line = false };
        return resolve_popup_shape(popup.corner.value_or(style.popup.corner), popup.border, rounded_supported);
    }

    std::u8string file_dialog_owner_root(const ui_frame& frame)
    {
        if (frame.file_dialog.has_value() == false)
            return {};
        std::u8string owner_id { frame.file_dialog->owner_surface };
        for (std::size_t depth { 0 }; depth < frame.popups.size(); ++depth)
        {
            const auto parent { std::find_if(frame.popups.begin(), frame.popups.end(), [&owner_id](const ui_popup& popup) { return popup.id == owner_id; }) };
            if (parent == frame.popups.end())
                break;
            owner_id = parent->anchor;
        }
        return owner_id;
    }

    float popup_corner_logical_radius(const popup_corner resolved) noexcept
    {
        switch (resolved)
        {
        case popup_corner::round:
            return 8.0f;
        case popup_corner::round_small:
            return 4.0f;
        case popup_corner::system:
        case popup_corner::square:
            break;
        }
        return 0.0f;
    }

    float popup_corner_radius(const popup_corner corner, const ui_platform& platform) noexcept
    {
        return popup_corner_logical_radius(resolve_popup_corner(corner, platform.rounded_popup_corners));
    }

    popup_reconcile_result reconcile_popups(const std::span<const popup_placement> alive, const std::span<const popup_placement> wanted)
    {
        popup_reconcile_result result {};
        for (std::size_t index = 0; index < wanted.size(); ++index)
        {
            const popup_placement& want { wanted[index] };
            // 크기 없는 popup은 만들지 않는다.
            if (visible(want) == false)
                continue;
            const popup_placement* const existing { find_by_id(alive, want.id) };
            // 앵커가 바뀌면 창의 소유자를 고칠 수 없으므로 다시 만든다. 둥근 창과 직각 창 사이를 오가도 같다 —
            // 그림자가 창 클래스의 것이다. 없애는 쪽은 아래 순회가 같은 판정으로 낸다.
            if (existing == nullptr || existing->anchor != want.anchor || existing->rounded != want.rounded || existing->transparent != want.transparent)
            {
                result.create.push_back(index);
                continue;
            }
            if (*existing != want)
                result.move.push_back(index);
        }

        for (const popup_placement& current : alive)
        {
            const popup_placement* const still { find_by_id(wanted, current.id) };
            if (still == nullptr || visible(*still) == false || still->anchor != current.anchor || still->rounded != current.rounded || still->transparent != current.transparent)
                result.destroy.push_back(current.id);
        }
        // 부모 창이 다시 만들어지면 그 소유 창인 자식도 다시 만든다.
        for (std::size_t pass { 0 }; pass < alive.size(); ++pass)
            for (const auto& current : alive)
            {
                if (std::find(result.destroy.begin(), result.destroy.end(), current.anchor) == result.destroy.end()
                    || std::find(result.destroy.begin(), result.destroy.end(), current.id) != result.destroy.end())
                    continue;
                result.destroy.push_back(current.id);
                const auto* const want { find_by_id(wanted, current.id) };
                if (want != nullptr && visible(*want))
                {
                    const auto index { static_cast<std::size_t>(want - wanted.data()) };
                    result.move.erase(std::remove(result.move.begin(), result.move.end(), index), result.move.end());
                    if (std::find(result.create.begin(), result.create.end(), index) == result.create.end())
                        result.create.push_back(index);
                }
            }
        std::sort(result.create.begin(), result.create.end());
        return result;
    }

    window_reconcile_result reconcile_windows(const std::span<const std::u8string> alive, const std::span<const std::u8string> wanted)
    {
        const auto contains = [](const std::span<const std::u8string> ids, const std::u8string& id) {
            for (const std::u8string& entry : ids)
                if (entry == id)
                    return true;
            return false;
        };

        window_reconcile_result result {};
        for (std::size_t index = 0; index < wanted.size(); ++index)
            if (contains(alive, wanted[index]) == false)
                result.create.push_back(index);
        for (const std::u8string& id : alive)
            if (contains(wanted, id) == false)
                result.destroy.push_back(id);
        return result;
    }

    webview_reconcile_result reconcile_webviews(const std::span<const webview_placement> alive, const std::span<const webview_placement> wanted)
    {
        const auto find = [](const std::span<const webview_placement> list, const std::u8string& id) -> const webview_placement* {
            for (const webview_placement& entry : list)
                if (entry.id == id)
                    return &entry;
            return nullptr;
        };

        webview_reconcile_result result {};
        for (std::size_t index = 0; index < wanted.size(); ++index)
        {
            const webview_placement* const existing { find(alive, wanted[index].id) };
            // 앵커나 프로필 자리가 바뀌면 다시 만든다. 없애는 쪽은 아래 순회가 같은 판정으로 낸다.
            if (existing == nullptr || *existing != wanted[index])
                result.create.push_back(index);
        }

        for (const webview_placement& current : alive)
        {
            const webview_placement* const still { find(wanted, current.id) };
            if (still == nullptr || *still != current)
                result.destroy.push_back(current.id);
        }
        return result;
    }

    std::vector<std::pair<const ui_webview*, webview_event>> report_unhosted_webviews(
        std::vector<webview_placement>& told, const std::span<const unhosted_webview> wanted, const std::u8string_view error)
    {
        // 앱이 목록에서 뺐다가 다시 싣거나 `anchor`·`user_data_folder`를 바꾸면 다시 알린다.
        std::erase_if(told, [&wanted](const webview_placement& entry) {
            for (const unhosted_webview& want : wanted)
                if (want.source != nullptr && want.source->id == entry.id && want.source->anchor == entry.anchor && want.source->user_data_folder == entry.user_data_folder)
                    return false;
            return true;
        });

        std::vector<std::pair<const ui_webview*, webview_event>> result {};
        for (const unhosted_webview& want : wanted)
        {
            if (want.source == nullptr || want.anchored == false)
                continue;
            const ui_webview& source { *want.source };
            if (source.id.empty() || source.user_data_folder.empty())
                continue;
            if (std::any_of(told.begin(), told.end(), [&source](const webview_placement& entry) { return entry.id == source.id; }))
                continue;
            told.push_back(webview_placement { source.id, source.anchor, source.user_data_folder });
            webview_event event {};
            event.id = source.id;
            event.kind = webview_event_kind::creation_failed;
            event.error = error;
            event.failure = webview_creation_failure::not_built;
            result.emplace_back(&source, std::move(event));
        }
        return result;
    }

    std::pair<int, int> clamp_popup_position(int x, int y, const int width, const int height, const screen_area& area) noexcept
    {
        if (x + width > area.right)
            x = area.right - width;
        if (x < area.left)
            x = area.left;
        if (y + height > area.bottom)
            y = area.bottom - height;
        if (y < area.top)
            y = area.top;
        return { x, y };
    }
}

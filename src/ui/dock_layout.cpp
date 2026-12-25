#include "luil/ui/dock_element.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace luil {
    namespace {
        dock_node* find(dock_node& node, const std::u8string& key)
        {
            if (node.key == key)
                return &node;
            for (auto& child : node.children)
                if (auto* found { find(child, key) }; found != nullptr)
                    return found;
            return nullptr;
        }

        dock_node* find(dock_layout& layout, const std::u8string& key)
        {
            if (auto* found { find(layout.root, key) }; found != nullptr)
                return found;
            for (auto& item : layout.floating)
                if (auto* found { find(item.group, key) }; found != nullptr)
                    return found;
            return nullptr;
        }

        bool remove(dock_node& node, const std::u8string& panel)
        {
            const auto count { std::erase(node.panels, panel) };
            if (count != 0)
            {
                if (node.selected == panel)
                    node.selected = node.panels.empty() ? std::u8string {} : node.panels.front();
                return true;
            }
            for (auto& child : node.children)
                if (remove(child, panel))
                    return true;
            return false;
        }

        bool prune(dock_node& node)
        {
            for (auto it { node.children.begin() }; it != node.children.end();)
                if (prune(*it))
                    it = node.children.erase(it);
                else
                    ++it;
            if (node.children.size() == 1)
            {
                dock_node remaining { std::move(node.children.front()) };
                node = std::move(remaining);
            }
            return node.children.empty() && node.panels.empty();
        }

        std::u8string fresh_key(dock_layout& layout)
        {
            for (;;)
            {
                const auto number { std::to_string(layout.next_key++) };
                std::u8string key { u8"dock-" };
                for (const char digit : number)
                    key += static_cast<char8_t>(digit);
                if (find(layout, key) == nullptr)
                    return key;
            }
        }

        // 떠 있는 묶음의 한 축을 옮긴다. area가 0 이하면 dock의 크기를 모르는 것이라 다듬지 않는다.
        void move_axis(float& position, const float length, const float delta, const float area)
        {
            if (area <= 0.0f)
            {
                position += delta;
                return;
            }
            // 배치가 보이는 자리를 dock 안으로 들이므로 거기서 셈한다. 저장한 값에서 셈하면 밖에 남은 만큼 되끌어도
            // 움직이지 않는다.
            const float room { area - std::min(length, area) };
            position = std::clamp(std::clamp(position, 0.0f, room) + delta, 0.0f, room);
        }

        // 떠 있는 묶음의 한 축에서 앞 가장자리를 `shift`만큼, 길이를 `grow`만큼 바꾼다.
        void resize_axis(float& position, float& length, const float shift, const float grow, const float minimum, const float area)
        {
            if (shift == 0.0f && grow == 0.0f)
                return;
            float size { area > 0.0f ? std::min(length, area) : length };
            float start { area > 0.0f ? std::clamp(position, 0.0f, area - size) : position };
            float end { start + size + shift + grow };
            start += shift;
            if (area > 0.0f)
            {
                start = std::max(start, 0.0f);
                end = std::min(end, area);
            }
            size = end - start;
            if (size < minimum)
            {
                // 끄는 쪽이 멈추고 반대쪽 가장자리는 제자리다.
                if (shift != 0.0f)
                    start = end - minimum;
                size = minimum;
            }
            if (area > 0.0f)
            {
                size = std::min(size, area);
                start = std::clamp(start, 0.0f, area - size);
            }
            position = start;
            length = size;
        }

        bool valid_node(const dock_node& node, std::set<std::u8string>& keys, std::set<std::u8string>& panels)
        {
            if (node.key.empty() || keys.insert(node.key).second == false || std::isfinite(node.ratio) == false)
                return false;
            if (node.children.empty() == false && (node.children.size() != 2 || node.panels.empty() == false))
                return false;
            if (node.selected.empty() == false && std::ranges::find(node.panels, node.selected) == node.panels.end())
                return false;
            for (const auto& panel : node.panels)
                if (panel.empty() || panels.insert(panel).second == false)
                    return false;
            for (const auto& child : node.children)
                if (valid_node(child, keys, panels) == false)
                    return false;
            return true;
        }
    }

    bool valid_dock_layout(const dock_layout& layout)
    {
        std::set<std::u8string> keys {};
        std::set<std::u8string> panels {};
        if (valid_node(layout.root, keys, panels) == false)
            return false;
        for (const auto& item : layout.floating)
        {
            const auto& box { item.bounds };
            if (std::isfinite(box.x) == false || std::isfinite(box.y) == false || std::isfinite(box.width) == false || std::isfinite(box.height) == false
                || box.width <= 0.0f || box.height <= 0.0f || valid_node(item.group, keys, panels) == false)
                return false;
        }
        return true;
    }

    bool apply_dock_command(dock_layout& layout, const dock_command& command)
    {
        if (valid_dock_layout(layout) == false)
            return false;
        dock_layout next { layout };
        auto* target { find(next, command.target) };
        if (command.operation == dock_operation::select)
        {
            if (target == nullptr || std::ranges::find(target->panels, command.panel) == target->panels.end())
                return false;
            target->selected = command.panel;
            for (auto it { next.floating.begin() }; it != next.floating.end(); ++it)
                if (find(it->group, command.target) != nullptr)
                {
                    auto item { std::move(*it) };
                    next.floating.erase(it);
                    next.floating.push_back(std::move(item));
                    break;
                }
        }
        else if (command.operation == dock_operation::resize)
        {
            if (target == nullptr || target->children.size() != 2 || std::isfinite(command.delta) == false)
                return false;
            target->ratio = std::clamp(target->ratio + command.delta, 0.05f, 0.95f);
        }
        else if (command.operation == dock_operation::resize_to)
        {
            if (target == nullptr || target->children.size() != 2 || std::isfinite(command.ratio) == false)
                return false;
            target->ratio = std::clamp(command.ratio, 0.05f, 0.95f);
        }
        else if (command.operation == dock_operation::raise || command.operation == dock_operation::reposition || command.operation == dock_operation::resize_floating)
        {
            const auto found { std::ranges::find_if(next.floating, [&](const auto& item) { return item.group.key == command.target; }) };
            if (found == next.floating.end())
                return false;
            auto item { std::move(*found) };
            next.floating.erase(found);
            const auto& change { command.bounds };
            const auto& area { command.area };
            if (command.operation != dock_operation::raise
                && (std::isfinite(change.x) == false || std::isfinite(change.y) == false || std::isfinite(area.width) == false || std::isfinite(area.height) == false))
                return false;
            if (command.operation == dock_operation::reposition)
            {
                move_axis(item.bounds.x, item.bounds.width, change.x, area.width);
                move_axis(item.bounds.y, item.bounds.height, change.y, area.height);
            }
            else if (command.operation == dock_operation::resize_floating)
            {
                if (std::isfinite(change.width) == false || std::isfinite(change.height) == false || std::isfinite(command.minimum) == false)
                    return false;
                const float minimum { command.minimum > 0.0f ? command.minimum : dock_floating_minimum };
                resize_axis(item.bounds.x, item.bounds.width, change.x, change.width, minimum, area.width);
                resize_axis(item.bounds.y, item.bounds.height, change.y, change.height, minimum, area.height);
            }
            next.floating.push_back(std::move(item));
        }
        else
        {
            if (command.operation == dock_operation::move && (target == nullptr || target->children.empty() == false))
                return false;
            if (command.panel == command.relative_to)
                return false;
            bool removed { remove(next.root, command.panel) };
            for (auto& item : next.floating)
                removed = remove(item.group, command.panel) || removed;
            if (removed == false)
                return false;
            if (command.operation == dock_operation::detach)
            {
                const auto key { fresh_key(next) };
                const rect_f box { command.bounds.width > 0.0f && command.bounds.height > 0.0f ? command.bounds : rect_f { 24.0f, 24.0f, 360.0f, 240.0f } };
                next.floating.push_back({ { .key = key, .panels = { command.panel }, .selected = command.panel }, box });
            }
            else if (command.placement == dock_placement::center)
            {
                auto at { std::ranges::find(target->panels, command.relative_to) };
                if (at != target->panels.end() && command.side == drop_side::after)
                    ++at;
                target->panels.insert(at, command.panel);
                target->selected = command.panel;
            for (auto it { next.floating.begin() }; it != next.floating.end(); ++it)
                if (find(it->group, command.target) != nullptr)
                {
                    auto item { std::move(*it) };
                    next.floating.erase(it);
                    next.floating.push_back(std::move(item));
                    break;
                }
            }
            else
            {
                const auto new_key { fresh_key(next) };
                const auto split_key { fresh_key(next) };
                dock_node existing { std::move(*target) };
                dock_node added { .key = new_key, .panels = { command.panel }, .selected = command.panel };
                const bool first { command.placement == dock_placement::left || command.placement == dock_placement::top };
                *target = { .key = split_key, .axis = command.placement == dock_placement::left || command.placement == dock_placement::right ? split_axis::horizontal : split_axis::vertical };
                target->children.push_back(first ? std::move(added) : std::move(existing));
                target->children.push_back(first ? std::move(existing) : std::move(added));
            }
            (void)prune(next.root);
            std::erase_if(next.floating, [](auto& item) { return prune(item.group); });
        }
        if (valid_dock_layout(next) == false)
            return false;
        layout = std::move(next);
        return true;
    }
}

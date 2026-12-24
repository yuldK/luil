#include "luil/ui/accessibility.h"

#include "luil/ui/menu_bar_element.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_tree.h"
#include "ui/ui_element_id_hash.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace luil {
    namespace {
        void collect_access_children(const ui_element& element, std::vector<const ui_element*>& children)
        {
            for (const std::unique_ptr<ui_element>& child : element.children())
            {
                if (child->visible() == false)
                    continue;
                // 구조는 접히고 그 자식이 이 자리로 승격된다. 잎(`access_leaf`)인 구조는 가지째 빠진다.
                if (child->accessibility().role == access_role::none)
                {
                    if (child->access_leaf() == false)
                        collect_access_children(*child, children);
                    continue;
                }
                children.push_back(child.get());
            }
        }

        // 좌표 질의다.
        // nullopt는 "여기에는 없다", 값이 nullptr이면 "가려졌다"다 — scrim이
        // 흡수한 좌표를 그 아래에서 다시 찾으면 보이지 않는 것이 읽힌다.
        [[nodiscard]] std::optional<const ui_element*> find_access_at(const ui_element& element, const float x, const float y)
        {
            if (element.visible() == false)
                return std::nullopt;

            const bool inside { element.bounds().contains(x, y) };
            // 자르는 컨테이너 밖 좌표는 그 안을 보지 않는다 (hit test와 같은 규칙).
            if (element.clip_children() && inside == false)
                return std::nullopt;

            // 뒤에 추가된 자식이 위에 그려지므로 역순으로 검사한다.
            // 잎(`access_leaf`)은 안을 보지 않는다 — 그 안의 어느 점이든 이 요소의 자리다.
            const std::span<const std::unique_ptr<ui_element>> children { element.access_leaf() ? std::span<const std::unique_ptr<ui_element>> {} : element.children() };
            for (std::size_t index = children.size(); index > 0; --index)
            {
                if (const std::optional<const ui_element*> found { find_access_at(*children[index - 1], x, y) }; found.has_value())
                    return found;
            }

            if (inside == false)
                return std::nullopt;
            if (element.accessibility().role != access_role::none)
                return &element;
            if (element.hit_opaque())
                return nullptr;
            return std::nullopt;
        }
    }

    std::optional<std::vector<input_action>> plan_access_request(const ui_element& element, const access_request& request)
    {
        const access_info info { element.accessibility() };
        switch (request.command)
        {
        case access_command::invoke:
            // 누름에는 "이미"가 없다 — 할 수 있는지는 요소가 답한다.
            break;
        case access_command::toggle:
            // 뒤집기라 방향이 없다.
            if (info.checked.has_value() == false)
                return std::nullopt;
            break;
        case access_command::select:
            if (info.selected.has_value() == false)
                return std::nullopt;
            // 이미 골라져 있으면 할 일이 없다. 실행은 클릭 하나라 뒤집기이므로
            // 그대로 흘리면 도리어 고름이 풀리는 자리가 있다.
            //  - 다중 선택에서는 "이것 하나만"이라 다른 항목이 함께 골라져 있을 수 있다. 그것을 아는 앱에 맡긴다.
            if (*info.selected && request.multiple_selection == false)
                return std::vector<input_action> {};
            break;
        case access_command::add_to_selection:
        case access_command::remove_from_selection:
            if (info.selected.has_value() == false)
                return std::nullopt;
            // 목표 상태를 나르는 명령이다 — 이미 그 상태면 할 일이 없다.
            if (*info.selected == (request.command == access_command::add_to_selection))
                return std::vector<input_action> {};
            break;
        case access_command::expand:
        case access_command::collapse: {
            if (info.expanded.has_value() == false)
                return std::nullopt;
            // UIA의 Expand는 "펼쳐진 상태로 만들라"이지 "펼침을 뒤집으라"가 아니다.
            if (*info.expanded == (request.command == access_command::expand))
                return std::vector<input_action> {};
            break;
        }
        case access_command::set_value:
            if (info.range.has_value() == false)
                return std::nullopt;
            break;
        case access_command::set_scroll_percent:
            // 흘리는 창이 아니면 할 수 없는 일이다. 같은 자리로의 명령도 요소에 간다 — 내용이 늘어나는 창의 100은
            // 지금 자리가 100이어도 "끝에 붙어 있으라"는 뜻이 있다.
            if (info.scroll.has_value() == false)
                return std::nullopt;
            break;
        case access_command::show_context_menu:
            // 메뉴를 여는 것에는 "이미"가 없다. 열 메뉴가 있는지는 요소가 답한다 (`right_click` 액션).
            break;
        case access_command::move_previous:
        case access_command::move_next:
            if (info.move.has_value() == false || (request.command == access_command::move_previous ? info.move->previous : info.move->next) == false)
                return std::nullopt;
            break;
        }
        return element.access_actions(request);
    }

    access_info access_info_of(const ui_element& element)
    {
        access_info info { element.accessibility() };
        info.enabled = element.enabled();
        // 요소가 도움말을 따로 답하지 않았으면 tooltip 글이 도움말이다 — 눈으로 읽는 설명이 귀로도 읽힌다.
        if (info.help.empty())
            info.help = element.tooltip();
        if (const std::optional<access_live> live { element.live_region() }; live.has_value())
            info.live = *live;
        else if (info.live == access_live::off && info.role == access_role::alert)
            info.live = access_live::assertive;
        return info;
    }

    int access_heading_level(const access_info& info) noexcept
    {
        return info.role == access_role::heading ? std::clamp(info.heading_level, 1, 9) : 0;
    }

    std::vector<const ui_element*> access_children(const ui_element& element)
    {
        std::vector<const ui_element*> children {};
        if (element.access_leaf() == false)
            collect_access_children(element, children);
        return children;
    }

    bool access_reachable(const ui_tree& tree, const ui_element_id& id)
    {
        // 보이는 자리도 접근 잎의 자손이면 보조 기술이 따로 실행할 수 없다.
        if (tree.access_contains(id) == false)
            return false;
        // 가둠이 없으면 어디든 안이다 (`within_focus_trap`의 규약).
        if (tree.within_focus_trap(id))
            return true;

        // **가둠 밖이어도 포인터가 닿으면 자리다.**
        //
        // modal은 자기가 받은 자리만 덮는다. 그 밖에 남는 캡션 단추는 scrim이
        // 가리지 않아 사람이 그대로 누르는데, 가둠만 보고 거절하면 보조 기술만
        // 창을 닫지 못한다 — 규약이 뒤집힌다 ("보조 기술로 할 수 있는 일은
        // 사람이 할 수 있는 일의 부분집합"). 그래서 남은 질문을 포인터에게
        // 그대로 묻는다: 이 자리를 눌렀을 때 답이 이것인가.
        //  - **묻는 술어가 포인터의 것이어야 한다** (`ui_tree::hit_test`). 좌표
        //    질의(`access_element_at`)는 역할이 있는 것에서 멈추므로, 눌러도
        //    그대로 통과하는 이름표가 위에 떠 있기만 해도 사람은 누르는데 보조
        //    기술만 거절당한다. 같은 규약을 두 술어로 물으면 답이 갈린다.
        //  - 창 전체를 덮는 modal에서는 scrim이 답이라 여전히 거절이다 —
        //    `hit_opaque`라 hit을 흡수하고, 그래서 두 답이 저절로 갈린다.
        //  - **한 점으로는 모자란다.** 덮인 자리가 절반이면 사람은 드러난 쪽을
        //    누르므로, 가운데 한 점만 보면 그 단추를 거절한다. 상자를 아홉 자리로
        //    훑어 한 자리라도 닿으면 자리로 친다 — 가둠 밖이라는 드문 길에서만
        //    묻는 질문이라 훑는 값이 싸다.
        //  - 잘려서 화면 밖에 있는 것은 여기 오지 않는다. 가둠이 서 있고 그 밖에
        //    있다는 것은 이미 다른 것이 화면을 쥐고 있다는 뜻이다.
        const ui_element* const target { tree.find(id) };
        if (target == nullptr)
            return false;
        const std::optional<rect_f> box { tree.visible_bounds(*target) };
        if (box.has_value() == false || box->width <= 0.0f || box->height <= 0.0f)
            return false;
        constexpr std::array<float, 3> samples { 0.1f, 0.5f, 0.9f };
        for (const float along : samples)
        {
            for (const float down : samples)
            {
                const ui_element* const hit { tree.hit_test(box->x + box->width * along, box->y + box->height * down) };
                if (hit != nullptr && (hit->id() == id || tree.within(id, hit->id())))
                    return true;
            }
        }
        return false;
    }

    ui_element_id access_focus_target(const ui_tree& tree, const ui_element_id& id)
    {
        if (tree.access_contains(id))
            return id;
        // 잎 아래에서는 접근 부모가 바깥 잎에서 멈춘다. 구조 잎은 그 자신도 줄에 서지 않는다.
        const ui_element* const parent { tree.access_parent_of(id) };
        if (parent != nullptr && parent->access_leaf())
            return parent->id();
        return {};
    }

    ui_element_id access_announced_focus(const ui_tree& tree, const interaction_snapshot& interaction)
    {
        if (interaction.menu_highlight != ui_element_id {})
            if (const ui_element_id highlighted { access_focus_target(tree, interaction.menu_highlight) }; highlighted != ui_element_id {})
                return highlighted;
        if (const menu_bar_element* const bar { active_menu_bar(tree) }; bar != nullptr && bar->config().state.keyboard && bar->config().state.current.empty() == false)
            return access_focus_target(tree, ui_element_id { ui_element_kind::menu_bar_item, bar->config().state.current });
        return access_focus_target(tree, interaction.focused);
    }

    const ui_element* access_parent(const ui_tree& tree, const ui_element_id& id)
    {
        // tree가 생성 때 지은 색인이 답한다 — 여기서 root부터 다시 찾으면
        // 부모를 묻는 자리마다 tree 전체를 걷는다.
        return tree.access_parent_of(id);
    }

    const ui_element* access_sibling(const ui_tree& tree, const ui_element_id& id, const bool forward)
    {
        return tree.access_sibling_of(id, forward);
    }

    bool access_selection_container(const access_role role) noexcept
    {
        return role == access_role::list || role == access_role::tab_list || role == access_role::radio_group || role == access_role::tree || role == access_role::table;
    }

    bool access_selection_container(const access_info& info) noexcept
    {
        return info.selection_container || access_selection_container(info.role);
    }

    bool access_scroll_item(const ui_tree& tree, const ui_element_id& id)
    {
        // 흘리는 창 **안**에 있을 때만 뜻이 있다. 창이 없으면 들일 자리가 없다.
        const ui_element* const container { tree.scroll_container_of(id) };
        if (container == nullptr)
            return false;
        // **그 창이 자기 안에 세운 손잡이는 내용이 아니다.** 자기를 자기 안으로
        // 들이라는 명령은 없는 일이라 거른다. 거르는 것은 **그 창의** 막대뿐이라
        // 창의 직계 자식만 묻는다 — 내용은 언제나 안쪽 창(`scroll_view_element`)
        // 아래에 살고, 짧아서 스스로 창이 되지 못한 안쪽 목록의 막대는 바깥 창이
        // 들일 수 있는 자리라 그대로 대상이다.
        for (const std::unique_ptr<ui_element>& child : container->children())
        {
            if (child->id() == id)
                return child->accessibility().role != access_role::scroll_bar;
        }
        return true;
    }

    const ui_element* access_selection_container_of(const ui_tree& tree, const ui_element_id& id)
    {
        // 감싸는 접근 요소를 바깥으로 걷는다. 항목과 container 사이에 다른 접근
        // 요소가 끼는 조립(항목을 감싼 group 등)에서도 container를 찾는다.
        for (const ui_element* ancestor { access_parent(tree, id) }; ancestor != nullptr; ancestor = access_parent(tree, ancestor->id()))
        {
            if (access_selection_container(ancestor->accessibility()))
                return ancestor;
        }
        return nullptr;
    }

    bool access_multiple_selection(const ui_tree& tree, const ui_element_id& id)
    {
        const ui_element* const container { access_selection_container_of(tree, id) };
        return container != nullptr && container->accessibility().multiple_selection;
    }

    std::vector<const ui_element*> access_selected_items(const ui_element& container)
    {
        std::vector<const ui_element*> selected {};
        for (const ui_element* const child : access_children(container))
        {
            if (child->accessibility().selected == true)
                selected.push_back(child);
        }
        return selected;
    }

    const ui_element* access_item_container_of(const ui_tree& tree, const ui_element_id& id)
    {
        const ui_element* const container { access_selection_container_of(tree, id) };
        if (container == nullptr)
            return nullptr;
        const access_item_model* const items { container->access_items() };
        // 감싼 container가 모델을 들어도 그 모델의 항목이 아닐 수 있다 (행 안의 체크박스처럼 행 속 부품).
        if (items == nullptr || items->access_item_index(id).has_value() == false)
            return nullptr;
        return container;
    }

    std::vector<ui_element_id> access_selected_ids(const ui_element& container)
    {
        std::vector<ui_element_id> ids {};
        if (container.access_leaf())
            return ids;
        if (const access_item_model* const items { container.access_items() }; items != nullptr)
        {
            for (const std::size_t index : items->access_selected_indices())
                ids.push_back(items->access_item_id(index));
            return ids;
        }
        for (const ui_element* const item : access_selected_items(container))
            ids.push_back(item->id());
        return ids;
    }

    namespace {
        // 탐색이 읽는 것과 같은 줄(`ui_tree::access_children_of`)을 편다. 알림과 탐색이 갈리지 않는다.
        void collect_access_snapshot(const ui_tree& tree, const ui_element& element, const ui_element_id& parent, access_snapshot& snapshot)
        {
            snapshot.entries.push_back({ element.id(), parent, access_info_of(element) });
            for (const ui_element* const child : tree.access_children_of(element))
                collect_access_snapshot(tree, *child, element.id(), snapshot);
        }

        // 발행 순서를 지킨 부모별 자식 목록이다 (빈 id 부모가 표면 root다).
        [[nodiscard]] std::unordered_map<ui_element_id, std::vector<ui_element_id>, ui_element_id_hash> children_by_parent(const access_snapshot& snapshot)
        {
            std::unordered_map<ui_element_id, std::vector<ui_element_id>, ui_element_id_hash> children {};
            for (const access_snapshot_entry& entry : snapshot.entries)
                children[entry.parent].push_back(entry.id);
            return children;
        }
    }

    access_snapshot make_access_snapshot(const ui_tree& tree)
    {
        access_snapshot snapshot {};
        // fragment root의 자식과 같은 규칙이다 — tree root가 구조(none)면 접혀
        // 그 자식이 최상위가 된다. 가둠이 덮어 막은 것은 줄에 없어 발행본에도 없다.
        for (const ui_element* const element : tree.access_top_level())
            collect_access_snapshot(tree, *element, {}, snapshot);
        return snapshot;
    }

    std::vector<access_change> diff_access_snapshots(const access_snapshot& previous, const access_snapshot& current)
    {
        std::vector<access_change> changes {};

        std::unordered_map<ui_element_id, const access_snapshot_entry*, ui_element_id_hash> previous_by_id {};
        previous_by_id.reserve(previous.entries.size());
        for (const access_snapshot_entry& entry : previous.entries)
            previous_by_id.emplace(entry.id, &entry);
        std::unordered_map<ui_element_id, const access_snapshot_entry*, ui_element_id_hash> current_by_id {};
        current_by_id.reserve(current.entries.size());
        for (const access_snapshot_entry& entry : current.entries)
            current_by_id.emplace(entry.id, &entry);

        // 그 항목을 감싼 가장 안쪽 선택 container다 (`access_selection_container_of`의 발행본 판).
        const auto container_of = [&current_by_id](const access_snapshot_entry& entry) -> const access_snapshot_entry* {
            for (ui_element_id parent { entry.parent }; parent != ui_element_id {};)
            {
                const auto found { current_by_id.find(parent) };
                if (found == current_by_id.end())
                    return nullptr;
                if (access_selection_container(found->second->info))
                    return found->second;
                parent = found->second->parent;
            }
            return nullptr;
        };

        // 다중 선택 container마다 골라짐이 바뀐 항목들이다 (처음 나타난 차례).
        struct selection_delta
        {
            const access_snapshot_entry* container { nullptr };
            std::vector<ui_element_id> added {};
            std::vector<ui_element_id> removed {};
        };
        std::vector<selection_delta> selections {};
        // 단일 선택에서 풀린 항목과, 새로 골라진 항목이 선 선택 container다.
        struct cleared_selection
        {
            ui_element_id container {};
            ui_element_id item {};
        };
        std::vector<cleared_selection> cleared {};
        std::vector<ui_element_id> reselected {};

        for (const access_snapshot_entry& entry : current.entries)
        {
            const auto found { previous_by_id.find(entry.id) };
            // 새 요소는 부모의 structure 변화가 말한다.
            if (found == previous_by_id.end())
                continue;
            const access_info& before { found->second->info };
            if (before == entry.info)
                continue;
            // 역할이 바뀐 요소는 다른 요소다 — 부모의 structure 변화로 접는다
            // (자식 목록 비교가 그것을 잡지 못하므로 여기서 잡는다).
            if (before.role != entry.info.role)
            {
                changes.push_back({ access_change_kind::structure, entry.parent, {}, {} });
                continue;
            }
            if (before.selected != entry.info.selected)
            {
                const access_snapshot_entry* const container { container_of(entry) };
                // 다중 선택 container의 항목은 container마다 모아 뒤에서 알린다.
                if (container != nullptr && container->info.multiple_selection)
                {
                    auto delta { std::find_if(selections.begin(), selections.end(), [container](const selection_delta& value) { return value.container == container; }) };
                    if (delta == selections.end())
                        delta = selections.insert(selections.end(), selection_delta { container, {}, {} });
                    (entry.info.selected == true ? delta->added : delta->removed).push_back(entry.id);
                }
                // 새로 골라진 항목은 선택 알림이다 — 단일 선택이라 같은 자리의 풀린
                // 쪽은 이 알림이 곧 말한다.
                else if (entry.info.selected == true)
                {
                    changes.push_back({ access_change_kind::selected, entry.id, {}, {} });
                    if (container != nullptr)
                        reselected.push_back(container->id);
                }
                // container 밖의 항목은 어느 것끼리 하나를 나눠 갖는지 알 수 없어 풀림을 따로 알리지 않는다.
                else if (container != nullptr && before.selected == true && entry.info.selected == false)
                    cleared.push_back({ container->id, entry.id });
            }
            // 선택 밖의 정보가 하나라도 바뀌었으면 property 하나로 알린다.
            // 어느 낱말들이 바뀌었는지는 받는 쪽이 이 짝에서 편다.
            access_info before_rest { before };
            access_info current_rest { entry.info };
            before_rest.selected.reset();
            current_rest.selected.reset();
            if (before_rest != current_rest)
                changes.push_back({ access_change_kind::property, entry.id, before, entry.info });
        }

        // 고른 것이 하나도 없게 풀린 자리는 말해 줄 새 항목이 없어, 풀린 항목이 스스로 알린다.
        for (const cleared_selection& selection : cleared)
            if (std::ranges::find(reselected, selection.container) == reselected.end())
                changes.push_back({ access_change_kind::removed_from_selection, selection.item, {}, {} });

        for (const selection_delta& delta : selections)
        {
            // 한꺼번에 많이 바뀌었으면(전부 고르기) 항목마다 알리지 않고 다시 읽으라고 한다.
            if (delta.added.size() + delta.removed.size() > access_selection_burst)
            {
                changes.push_back({ access_change_kind::selection_invalidated, delta.container->id, {}, {} });
                continue;
            }
            // 바뀐 끝에 하나만 골라진 상태가 됐으면 ElementSelected의 뜻이다 (클릭으로 하나만 고르기 — 나머지가
            // 풀린 것을 함께 말한다). 지금 골라진 것을 센다. 원래 골라져 있던 것이 함께 남았으면 더하기·빼기다.
            if (delta.added.size() <= 1u)
            {
                std::size_t selected_now { 0 };
                const access_snapshot_entry* only { nullptr };
                for (const access_snapshot_entry& entry : current.entries)
                    if (entry.info.selected == true && container_of(entry) == delta.container)
                    {
                        ++selected_now;
                        only = &entry;
                    }
                if (selected_now == 1u && (delta.added.empty() || delta.added.front() == only->id))
                {
                    changes.push_back({ access_change_kind::selected, only->id, {}, {} });
                    continue;
                }
            }
            for (const ui_element_id& id : delta.added)
                changes.push_back({ access_change_kind::added_to_selection, id, {}, {} });
            for (const ui_element_id& id : delta.removed)
                changes.push_back({ access_change_kind::removed_from_selection, id, {}, {} });
        }

        // 자식 목록(순서 포함)이 달라진 부모마다 structure 하나다.
        // 현재 발행본에 있는 부모만 알린다 — 사라진 부모는 그 조상의 변화가 말한다.
        const std::unordered_map<ui_element_id, std::vector<ui_element_id>, ui_element_id_hash> before_children { children_by_parent(previous) };
        const std::unordered_map<ui_element_id, std::vector<ui_element_id>, ui_element_id_hash> after_children { children_by_parent(current) };
        // 후보는 표면 root(빈 id — 최상위가 통째로 바뀌는 frame이 있다)와 현재
        // 발행본의 모든 요소다. 자식을 전부 잃은 부모도 여기서 잡힌다.
        std::vector<ui_element_id> parents { ui_element_id {} };
        for (const access_snapshot_entry& entry : current.entries)
            parents.push_back(entry.id);
        const std::vector<ui_element_id> empty {};
        for (const ui_element_id& parent : parents)
        {
            const auto after { after_children.find(parent) };
            const auto before { before_children.find(parent) };
            const std::vector<ui_element_id>& new_list { after != after_children.end() ? after->second : empty };
            const std::vector<ui_element_id>& old_list { before != before_children.end() ? before->second : empty };
            // structure 기록이 중복되지 않게, 위(property 걸음)에서 이미 낸 부모는
            // 건너뛴다 — role 변화가 이미 그 부모의 변화를 말했다.
            const bool already {
                std::find_if(changes.begin(), changes.end(),
                    [&parent](const access_change& change) { return change.kind == access_change_kind::structure && change.id == parent; })
                != changes.end(),
            };
            if (already == false && old_list != new_list)
                changes.push_back({ access_change_kind::structure, parent, {}, {} });
        }

        // live region은 글이 바뀐 요소에서 가장 안쪽 live region으로 걸어 올라가 그 자리에서 한 번 알린다.
        // 들고 난 요소도 글이 바뀐 것이다 — 상태 막대에 줄 하나가 새로 서는 것이 그 예다.
        const auto live_owner = [&current_by_id](ui_element_id id) -> const access_snapshot_entry* {
            while (id != ui_element_id {})
            {
                const auto found { current_by_id.find(id) };
                if (found == current_by_id.end())
                    return nullptr;
                if (found->second->info.live != access_live::off)
                    return found->second;
                id = found->second->parent;
            }
            return nullptr;
        };
        const auto has_text = [](const access_info& info) {
            return info.name.empty() == false || info.value.empty() == false || info.help.empty() == false || info.error.empty() == false;
        };
        const auto text_changed = [](const access_info& before, const access_info& after) {
            return before.name != after.name || before.value != after.value || before.help != after.help || before.error != after.error;
        };
        // id가 차례인 요소는 앞에 하나가 끼면 뒤가 모두 다른 글이 된다. 제자리에서 밀려난 이전 글을 부모마다 세어 두고,
        // 같은 글을 만나면 옮겨 온 것으로 보아 하나씩 지운다.
        using spoken_text = std::array<std::u8string_view, 4>;
        const auto text_of = [](const access_info& info) {
            return spoken_text { info.name, info.value, info.help, info.error };
        };
        std::unordered_map<ui_element_id, std::map<spoken_text, std::size_t>, ui_element_id_hash> displaced {};
        for (const access_snapshot_entry& entry : previous.entries)
            if (entry.info.positional_id)
            {
                const auto found { current_by_id.find(entry.id) };
                if (found == current_by_id.end() || text_changed(entry.info, found->second->info))
                    ++displaced[entry.parent][text_of(entry.info)];
            }
        const auto moved_here = [&displaced, &text_of](const access_snapshot_entry& entry) {
            if (entry.info.positional_id == false || entry.info.live == access_live::off)
                return false;
            const auto siblings { displaced.find(entry.parent) };
            if (siblings == displaced.end())
                return false;
            const auto found { siblings->second.find(text_of(entry.info)) };
            if (found == siblings->second.end() || found->second == 0)
                return false;
            --found->second;
            return true;
        };

        std::vector<ui_element_id> live {};
        const auto announce_live = [&live](const access_snapshot_entry* owner) {
            if (owner != nullptr && std::find(live.begin(), live.end(), owner->id) == live.end())
                live.push_back(owner->id);
        };
        for (const access_snapshot_entry& entry : current.entries)
        {
            if (entry.info.mirrors_text)
                continue;
            const auto found { previous_by_id.find(entry.id) };
            const bool spoke { found == previous_by_id.end() ? has_text(entry.info) : text_changed(found->second->info, entry.info) };
            if (spoke && moved_here(entry) == false)
                announce_live(live_owner(entry.id));
        }
        for (const access_snapshot_entry& entry : previous.entries)
            if (current_by_id.contains(entry.id) == false && has_text(entry.info))
            {
                // 다른 글에 든 글과, 차례로만 불리는 live region이 빠진 것은 바깥에 새로 읽을 글을 남기지 않는다.
                if (entry.info.mirrors_text || (entry.info.positional_id && entry.info.live != access_live::off && current_by_id.contains(entry.parent)))
                    continue;
                // 부모도 함께 사라졌으면 이전 경로를 따라 살아 있는 조상까지 간다.
                ui_element_id parent { entry.parent };
                while (parent != ui_element_id {} && current_by_id.contains(parent) == false)
                {
                    const auto found { previous_by_id.find(parent) };
                    if (found == previous_by_id.end())
                        break;
                    parent = found->second->parent;
                }
                announce_live(live_owner(parent));
            }
        for (const ui_element_id& id : live)
            changes.push_back({ access_change_kind::live_region, id, {}, {} });
        return changes;
    }

    const ui_element* access_element_at(const ui_tree& tree, const float x, const float y)
    {
        const ui_element* const root { tree.root() };
        if (root == nullptr)
            return nullptr;
        const ui_element* const found { find_access_at(*root, x, y).value_or(nullptr) };
        // 가둠이 덮어 막은 것은 덮은 자리의 끝(반 픽셀 여유)에 걸쳐도 답하지 않는다 — 그 id로는 읽을 것이 없다.
        return found != nullptr && tree.access_contains(found->id()) ? found : nullptr;
    }
}

#include "luil/ui/accessibility.h"
#include "luil/ui/ui_element.h"
#include "luil/ui/ui_tree.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// 접근 잎(`ui_element::set_access_leaf`): 자식으로 지어 그린 카드가 보조 기술에는 단추 하나다.
namespace {
    constexpr luil::ui_element_kind kind_card { luil::application_element_kind(0) };
    constexpr luil::ui_element_kind kind_part { luil::application_element_kind(1) };

    class test_panel final : public luil::ui_element
    {
    public:
        using ui_element::ui_element;

        void add(std::unique_ptr<ui_element> child)
        {
            add_child(std::move(child));
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }
    };

    [[nodiscard]] luil::ui_element_id part_id(const std::u8string_view name)
    {
        return luil::ui_element_id { kind_part, std::u8string { name } };
    }

    // 이름 있고 누를 수 있는 요소 — 기본 접근 역할이 단추다.
    [[nodiscard]] std::unique_ptr<test_panel> make_button(const luil::ui_element_id& id, const luil::rect_f& slot)
    {
        auto button { std::make_unique<test_panel>(id) };
        button->set_access_name(id.owner);
        button->set_action(luil::ui_trigger::left_click, [](const luil::ui_action_context&) -> std::vector<luil::input_action> { return {}; });
        button->arrange({ slot, 1.0f });
        return button;
    }

    // 카드(0..200 × 0..100) 안에 "더 보기" 단추(150..190 × 10..30)와 "삭제" 단추(150..190 × 60..80).
    // `inner_leaf`면 "더 보기"도 잎이다 (잎 안의 잎).
    [[nodiscard]] std::shared_ptr<const luil::ui_tree> build(const bool leaf, const bool structural = false, const bool inner_leaf = false)
    {
        auto root { std::make_unique<test_panel>(luil::ui_element_id { luil::ui_element_kind::root }) };
        root->arrange({ { 0.0f, 0.0f, 400.0f, 200.0f }, 1.0f });
        std::unique_ptr<test_panel> card {};
        if (structural)
        {
            card = std::make_unique<test_panel>(luil::ui_element_id { kind_card, u8"card" });
            card->arrange({ { 0.0f, 0.0f, 200.0f, 100.0f }, 1.0f });
        }
        else
            card = make_button(luil::ui_element_id { kind_card, u8"card" }, { 0.0f, 0.0f, 200.0f, 100.0f });
        card->set_access_leaf(leaf);
        auto more { make_button(part_id(u8"more"), { 150.0f, 10.0f, 40.0f, 20.0f }) };
        more->set_access_leaf(inner_leaf);
        more->add(make_button(part_id(u8"glyph"), { 155.0f, 12.0f, 10.0f, 10.0f }));
        card->add(std::move(more));
        card->add(make_button(part_id(u8"delete"), { 150.0f, 60.0f, 40.0f, 20.0f }));
        root->add(std::move(card));
        root->add(make_button(part_id(u8"next"), { 250.0f, 0.0f, 100.0f, 30.0f }));
        return std::make_shared<const luil::ui_tree>(std::move(root));
    }

    [[nodiscard]] std::vector<luil::ui_element_id> ids_of(const std::vector<const luil::ui_element*>& elements)
    {
        std::vector<luil::ui_element_id> ids {};
        for (const luil::ui_element* const element : elements)
            ids.push_back(element->id());
        return ids;
    }
}

TEST_CASE("An access leaf hides its children from the accessibility tree", "[ui][accessibility][access-leaf]")
{
    const luil::ui_element_id card { kind_card, u8"card" };

    // 잎이 아니면 카드 아래 두 단추가 접근 자식이다.
    const std::shared_ptr<const luil::ui_tree> plain { build(false) };
    REQUIRE(ids_of(luil::access_children(*plain->find(card))) == std::vector { part_id(u8"more"), part_id(u8"delete") });
    REQUIRE(ids_of(plain->access_children_of(*plain->find(card))) == std::vector { part_id(u8"more"), part_id(u8"delete") });
    REQUIRE(luil::access_element_at(*plain, 185.0f, 25.0f)->id() == part_id(u8"more"));
    REQUIRE(luil::access_element_at(*plain, 157.0f, 15.0f)->id() == part_id(u8"glyph"));

    const std::shared_ptr<const luil::ui_tree> tree { build(true) };
    const luil::ui_element& leaf { *tree->find(card) };
    REQUIRE(leaf.access_leaf());
    REQUIRE(leaf.accessibility().role == luil::access_role::button);
    REQUIRE(luil::access_children(leaf).empty());
    REQUIRE(tree->access_children_of(leaf).empty());
    // 최상위 줄은 카드와 다음 단추다 — 자식이 위로 올라오지 않는다.
    REQUIRE(ids_of(tree->access_top_level()) == std::vector { card, part_id(u8"next") });
    REQUIRE(tree->access_sibling_of(part_id(u8"more"), true) == nullptr);
    REQUIRE(tree->access_sibling_of(card, true)->id() == part_id(u8"next"));

    // 좌표 질의는 카드 안 어디든 카드에서 멈춘다. 밖은 그대로다.
    REQUIRE(luil::access_element_at(*tree, 160.0f, 20.0f) == &leaf);
    REQUIRE(luil::access_element_at(*tree, 157.0f, 15.0f) == &leaf);
    REQUIRE(luil::access_element_at(*tree, 10.0f, 10.0f) == &leaf);
    REQUIRE(luil::access_element_at(*tree, 260.0f, 10.0f)->id() == part_id(u8"next"));

    // 화면과 사람의 손은 그대로다 — hit test는 안쪽 단추를 찾고, 자식은 보이는 자리다.
    REQUIRE(tree->hit_test(185.0f, 25.0f)->id() == part_id(u8"more"));
    REQUIRE(tree->visibly_contains(part_id(u8"delete")));
    REQUIRE(tree->access_contains(card));
    REQUIRE_FALSE(tree->access_contains(part_id(u8"delete")));
    REQUIRE_FALSE(luil::access_reachable(*tree, part_id(u8"delete")));
    REQUIRE(luil::access_reachable(*plain, part_id(u8"delete")));
}

TEST_CASE("Focus inside an access leaf is reported on the leaf", "[ui][accessibility][access-leaf]")
{
    const luil::ui_element_id card { kind_card, u8"card" };
    const std::shared_ptr<const luil::ui_tree> tree { build(true, false, true) };
    REQUIRE(luil::access_focus_target(*tree, part_id(u8"delete")) == card);
    // 잎 안의 잎도 바깥 잎이 받는다.
    REQUIRE(luil::access_focus_target(*tree, part_id(u8"glyph")) == card);
    REQUIRE(luil::access_focus_target(*tree, part_id(u8"more")) == card);
    REQUIRE(luil::access_focus_target(*tree, card) == card);
    // 잎 밖은 그대로다.
    REQUIRE(luil::access_focus_target(*tree, part_id(u8"next")) == part_id(u8"next"));

    const std::shared_ptr<const luil::ui_tree> plain { build(false) };
    REQUIRE(luil::access_focus_target(*plain, part_id(u8"delete")) == part_id(u8"delete"));
}

TEST_CASE("A structural access leaf drops its whole branch", "[ui][accessibility][access-leaf]")
{
    // 구조(`none`)인 요소는 접혀 자식이 올라오지만, 잎이면 가지째 빠진다.
    const std::shared_ptr<const luil::ui_tree> plain { build(false, true) };
    REQUIRE(ids_of(plain->access_top_level()) == std::vector { part_id(u8"more"), part_id(u8"delete"), part_id(u8"next") });
    REQUIRE(ids_of(luil::access_children(*plain->root())) == std::vector { part_id(u8"more"), part_id(u8"delete"), part_id(u8"next") });

    const std::shared_ptr<const luil::ui_tree> tree { build(true, true) };
    REQUIRE(ids_of(tree->access_top_level()) == std::vector { part_id(u8"next") });
    REQUIRE(ids_of(luil::access_children(*tree->root())) == std::vector { part_id(u8"next") });
    REQUIRE(luil::access_element_at(*tree, 160.0f, 20.0f) == nullptr);
}

TEST_CASE("Focus cannot name a structural leaf absent from the access tree", "[ui][accessibility][access-leaf]")
{
    const auto tree { build(true, true) };
    REQUIRE(ids_of(tree->access_top_level()) == std::vector { part_id(u8"next") });
    CHECK(luil::access_focus_target(*tree, part_id(u8"delete")) == luil::ui_element_id {});
    CHECK(luil::access_focus_target(*tree, { kind_card, u8"card" }) == luil::ui_element_id {});
    CHECK(luil::access_focus_target(*tree, part_id(u8"gone")) == luil::ui_element_id {});
    const auto nested { build(true, true, true) };
    CHECK(luil::access_focus_target(*nested, part_id(u8"glyph")) == luil::ui_element_id {});
    // 잎이 아니어도 구조 요소는 접근 tree에 서지 않는다. 접혀 올라온 그 자식은 제 id 그대로다.
    const auto folded { build(false, true) };
    CHECK(luil::access_focus_target(*folded, { kind_card, u8"card" }) == luil::ui_element_id {});
    CHECK(luil::access_focus_target(*folded, part_id(u8"delete")) == part_id(u8"delete"));
}

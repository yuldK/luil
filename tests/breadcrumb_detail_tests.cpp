#include "luil/theme/ui_theme.h"
#include "luil/ui/app_message.h"
#include "luil/ui/breadcrumb_element.h"
#include "luil/ui/stack_element.h"
#include "luil/ui/ui_tree.h"

#include "raster_probe.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

// 경로 막대의 앞 조각 고정·접은 뒤의 폭·조각 글리프·지금 자리 칩과, 줄어드는 맞춤 항목이다
// (breadcrumb-design.md, stack-expressiveness-design.md). 글 폭은 바이트마다 글자 크기의 절반이라 글꼴이 없어도 같다.
namespace {
    [[nodiscard]] float half_size_width(const std::u8string_view text, const float pixel_size)
    {
        return static_cast<float>(text.size()) * pixel_size / 2.0f;
    }

    const luil::text_measurer half_size_measurer { half_size_width };

    struct collapsed_intent
    {
        std::vector<std::u8string> keys {};
    };

    // 조각 넷: "C:"(24) "Users"(42) "Documents"(66) "report"(48). 마지막을 뺀 셋 뒤에 꺾쇠(16)가 선다. 접지 않으면 228이다.
    [[nodiscard]] luil::breadcrumb_config make_config(const std::size_t pinned = 0)
    {
        luil::breadcrumb_config config {};
        config.owner = u8"path";
        config.segments = {
            { u8"c", u8"C:", true },
            { u8"users", u8"Users", true },
            { u8"documents", u8"Documents", true },
            { u8"report", u8"report", false },
        };
        config.navigate = [](const std::u8string& key) { return luil::make_app_action(collapsed_intent { { key } }); };
        config.open_children = [](const std::u8string& key, const luil::ui_action_context&) { return luil::make_app_action(collapsed_intent { { key } }); };
        config.open_collapsed = [](const std::vector<std::u8string>& keys, const luil::ui_action_context&) { return luil::make_app_action(collapsed_intent { keys }); };
        config.pinned_leading = pinned;
        return config;
    }

    [[nodiscard]] luil::measure_context measure()
    {
        return luil::measure_context { .scale = 1.0f, .measurer = &half_size_measurer };
    }

    [[nodiscard]] std::shared_ptr<const luil::ui_tree> bar_tree(luil::breadcrumb_config config, const float width, const float scale = 1.0f)
    {
        auto element { std::make_unique<luil::breadcrumb_element>(std::move(config)) };
        element->arrange({ .slot = { 0.0f, 0.0f, width * scale, 24.0f * scale }, .scale = scale, .measurer = &half_size_measurer });
        return std::make_shared<const luil::ui_tree>(std::move(element));
    }

    [[nodiscard]] const luil::breadcrumb_element& bar_of(const luil::ui_tree& tree)
    {
        return static_cast<const luil::breadcrumb_element&>(*tree.root());
    }

    // 원하는 크기를 늘 같게 답하는 자식이다 (글자 단추처럼 다시 물어도 같은 답).
    class fixed_answer final : public luil::ui_element
    {
    public:
        fixed_answer(luil::ui_element_id id, const float width)
            : ui_element { std::move(id) }
            , width_ { width }
        {
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }

        [[nodiscard]] std::optional<luil::size_f> preferred_size(const luil::measure_context&, float) const override
        {
            return luil::size_f { width_, 20.0f };
        }

    private:
        float width_ { 0.0f };
    };
} // namespace

TEST_CASE("Pinned leading breadcrumb segments never fold and the overflow button follows them", "[ui][breadcrumb][breadcrumb-detail]")
{
    // 고정이 없으면 지금과 같다.
    REQUIRE(luil::breadcrumb_element::collapsed_count(make_config(), measure(), 227.0f) == 2u);

    // "C:"를 고정하면 접기는 Users부터다. Users(58)를 접은 단추(40)로 바꾸면 210, Documents(82)까지 접으면 128이다.
    const luil::breadcrumb_config pinned { make_config(1) };
    REQUIRE(luil::breadcrumb_element::collapsed_count(pinned, measure(), 228.0f) == 0u);
    REQUIRE(luil::breadcrumb_element::collapsed_count(pinned, measure(), 227.0f) == 1u);
    REQUIRE(luil::breadcrumb_element::collapsed_count(pinned, measure(), 210.0f) == 1u);
    REQUIRE(luil::breadcrumb_element::collapsed_count(pinned, measure(), 209.0f) == 2u);
    // 고정 조각과 지금 자리는 끝까지 남는다.
    REQUIRE(luil::breadcrumb_element::collapsed_count(pinned, measure(), 10.0f) == 2u);
    // 지금 자리 앞까지 다 고정하면 접을 것이 없다.
    REQUIRE(luil::breadcrumb_element::collapsed_count(make_config(10), measure(), 10.0f) == 0u);

    for (const float scale : { 1.0f, 1.5f, 2.0f })
    {
        CAPTURE(scale);
        const auto tree { bar_tree(pinned, 150.0f, scale) };
        REQUIRE(bar_of(*tree).collapsed() == 2u);
        const luil::ui_element* const first { tree->find(luil::breadcrumb_segment_id(u8"path", u8"c")) };
        const luil::ui_element* const overflow { tree->find(luil::breadcrumb_collapsed_id(u8"path")) };
        const luil::ui_element* const current { tree->find(luil::breadcrumb_segment_id(u8"path", u8"report")) };
        REQUIRE(tree->visibly_contains(first->id()));
        REQUIRE(tree->visibly_contains(overflow->id()));
        REQUIRE_FALSE(tree->visibly_contains(luil::breadcrumb_segment_id(u8"path", u8"users")));
        // 고정 조각(24)과 그 꺾쇠(16) 뒤에 접은 단추가, 그 꺾쇠(16) 뒤에 지금 자리가 선다.
        REQUIRE(first->bounds().x == 0.0f);
        REQUIRE(overflow->bounds().x == Catch::Approx(40.0f * scale));
        REQUIRE(current->bounds().x == Catch::Approx(80.0f * scale));
        // 화면의 차례가 자식(←/→·보조 기술)의 차례다.
        const auto& children { tree->root()->children() };
        REQUIRE(children[0]->id() == first->id());
        REQUIRE(children[1]->id() == luil::breadcrumb_chevron_id(u8"path", u8"c"));
        REQUIRE(children[2]->id() == overflow->id());
        // 접은 단추는 고정 조각을 뺀 접힌 키를 앞에서부터 낸다.
        const std::vector<luil::input_action> actions { (*overflow->action(luil::ui_trigger::left_click))({}) };
        REQUIRE(std::get<luil::app_message>(actions.front()).get<collapsed_intent>()->keys == std::vector<std::u8string> { u8"users", u8"documents" });
    }
}

TEST_CASE("width_for answers the folded width the arranged breadcrumb uses", "[ui][breadcrumb][breadcrumb-detail]")
{
    const luil::breadcrumb_config config { make_config() };
    REQUIRE(luil::breadcrumb_element::width_for(config, measure(), std::numeric_limits<float>::infinity()) == 228.0f);
    REQUIRE(luil::breadcrumb_element::width_for(config, measure(), 228.0f) == 228.0f);
    // 둘을 접으면 170, 셋을 접으면 88이다.
    REQUIRE(luil::breadcrumb_element::width_for(config, measure(), 180.0f) == 170.0f);
    REQUIRE(luil::breadcrumb_element::width_for(config, measure(), 100.0f) == 88.0f);
    // 다 접어도 넘치면 받은 폭이다 (끝 글을 줄인다).
    REQUIRE(luil::breadcrumb_element::width_for(config, measure(), 60.0f) == 60.0f);

    // 맞춤 항목의 물음도 같은 답이다. 폭 제한이 없으면 접지 않은 폭이다.
    const luil::breadcrumb_element bar { config };
    REQUIRE(bar.preferred_size(measure(), std::numeric_limits<float>::infinity())->width == 228.0f);
    REQUIRE(bar.preferred_size(measure(), 180.0f)->width == 170.0f);

    // 배치한 막대의 마지막 자식 끝이 그 폭이다.
    for (const float width : { 228.0f, 180.0f, 100.0f })
    {
        CAPTURE(width);
        const auto tree { bar_tree(config, width) };
        float right { 0.0f };
        for (const auto& child : tree->root()->children())
            if (child->visible())
                right = std::max(right, child->bounds().x + child->bounds().width);
        // 마지막 조각(지금 자리)은 꺾쇠가 없어 그 끝이 막대의 끝이다.
        REQUIRE(right == Catch::Approx(luil::breadcrumb_element::width_for(config, measure(), width)));
    }
}

TEST_CASE("A shrinking fit item gives up room down to its minimum and a breadcrumb folds into it", "[ui][stack][breadcrumb-detail]")
{
    const auto arrange = [](const bool shrink, const float width, const float minimum = 0.0f) {
        auto stack { std::make_unique<luil::stack_element>(luil::ui_element_id { luil::ui_element_kind::root }, luil::stack_config { .direction = luil::stack_direction::row }) };
        stack->add(std::make_unique<luil::breadcrumb_element>(make_config()), luil::stack_item { .minimum = minimum, .fit = true, .shrink = shrink });
        stack->add(std::make_unique<fixed_answer>(luil::ui_element_id { luil::application_element_kind(0), u8"tail" }, 50.0f), 100.0f);
        stack->arrange({ .slot = { 0.0f, 0.0f, width, 24.0f }, .scale = 1.0f, .measurer = &half_size_measurer });
        return std::make_shared<const luil::ui_tree>(std::move(stack));
    };
    const auto bar_width = [](const luil::ui_tree& tree) { return tree.find({ luil::ui_element_kind::breadcrumb, u8"path" })->bounds().width; };
    const auto tail_x = [](const luil::ui_tree& tree) { return tree.find({ luil::application_element_kind(0), u8"tail" })->bounds().x; };

    // 넉넉하면 원하는 폭 그대로다.
    REQUIRE(bar_width(*arrange(true, 400.0f)) == 228.0f);
    // 줄지 않으면 지금처럼 넘친다.
    const auto overflowing { arrange(false, 250.0f) };
    REQUIRE(bar_width(*overflowing) == 228.0f);
    REQUIRE(tail_x(*overflowing) == 228.0f);
    // 줄면 남는 150에 맞춰 다시 묻고 접힌 폭(셋 접음 88)에 선다. 뒤 항목이 그 끝에 붙는다.
    const auto shrunk { arrange(true, 250.0f) };
    REQUIRE(bar_width(*shrunk) == 88.0f);
    REQUIRE(tail_x(*shrunk) == 88.0f);
    REQUIRE(static_cast<const luil::breadcrumb_element*>(shrunk->find({ luil::ui_element_kind::breadcrumb, u8"path" }))->collapsed() == 3u);
    // 하한 아래로는 줄지 않는다 (다시 물은 답이 더 작아도).
    REQUIRE(bar_width(*arrange(true, 250.0f, 180.0f)) == 180.0f);

    // 다시 물어도 같은 답인 자식은 줄어든 폭에 선다. 줄어드는 항목 둘은 여유에 비례해 나눠 낸다.
    auto stack { std::make_unique<luil::stack_element>(luil::ui_element_id { luil::ui_element_kind::root }, luil::stack_config { .direction = luil::stack_direction::row }) };
    stack->add(std::make_unique<fixed_answer>(luil::ui_element_id { luil::application_element_kind(0), u8"a" }, 200.0f), luil::stack_item { .fit = true, .shrink = true });
    stack->add(std::make_unique<fixed_answer>(luil::ui_element_id { luil::application_element_kind(0), u8"b" }, 100.0f), luil::stack_item { .minimum = 50.0f, .fit = true, .shrink = true });
    stack->arrange({ .slot = { 0.0f, 0.0f, 400.0f, 48.0f }, .scale = 2.0f, .measurer = &half_size_measurer });
    const luil::ui_tree pair { std::move(stack) };
    // 원하는 합 300(물리 600)에서 100(물리 200)이 모자란다. 여유는 200과 50이라 4:1로 낸다.
    REQUIRE(pair.find({ luil::application_element_kind(0), u8"a" })->bounds().width == Catch::Approx(2.0f * (200.0f - 80.0f)));
    REQUIRE(pair.find({ luil::application_element_kind(0), u8"b" })->bounds().width == Catch::Approx(2.0f * (100.0f - 20.0f)));
}

TEST_CASE("A breadcrumb segment glyph widens the segment and keeps a spoken name", "[ui][breadcrumb][breadcrumb-detail]")
{
    luil::breadcrumb_config config { make_config() };
    // 글리프만 있는 첫 조각(12 + 12)과 글리프가 붙은 둘째 조각(16 + 30 + 12)이다.
    config.segments[0] = { .key = u8"home", .label = u8"", .has_children = true, .glyph = 0xEB06, .access_name = u8"홈" };
    config.segments[1].glyph = 0xEA83;
    // 228에서 "C:"(24)가 24로, Users(42)가 58로 바뀐다.
    REQUIRE(luil::breadcrumb_element::width_for(config, measure(), std::numeric_limits<float>::infinity()) == 244.0f);
    for (const float scale : { 1.0f, 1.5f, 2.0f })
    {
        CAPTURE(scale);
        const auto tree { bar_tree(config, 400.0f, scale) };
        const luil::ui_element* const home { tree->find(luil::breadcrumb_segment_id(u8"path", u8"home")) };
        const luil::ui_element* const users { tree->find(luil::breadcrumb_segment_id(u8"path", u8"users")) };
        REQUIRE(home->bounds().width == Catch::Approx(24.0f * scale));
        REQUIRE(users->bounds().x == Catch::Approx(40.0f * scale));
        REQUIRE(users->bounds().width == Catch::Approx(58.0f * scale));
        // 누르는 자리는 조각 칸 전체다 (글리프 위도 그 조각이다).
        REQUIRE(tree->hit_test(home->bounds().x + 6.0f * scale + 1.0f, 12.0f * scale) == home);
        // 이름은 글리프 없이 읽힌다. 라벨이 빈 조각은 따로 받은 이름이다.
        REQUIRE(home->accessibility().name == u8"홈");
        REQUIRE(users->accessibility().name == u8"Users");
        REQUIRE(tree->find(luil::breadcrumb_chevron_id(u8"path", u8"home"))->tooltip() == u8"홈");
    }
    // 접힘도 글리프 폭으로 센다: 244에서 하나라도 모자라면 접는다.
    REQUIRE(luil::breadcrumb_element::collapsed_count(config, measure(), 243.0f) > 0u);
}

TEST_CASE("The current breadcrumb segment can sit on a background chip", "[ui][breadcrumb][breadcrumb-detail][raster]")
{
    constexpr luil::ui_color chip { 0xFFC03030u };
    const auto centre_of = [](const luil::ui_tree& tree, const luil::breadcrumb_config& config, const float width) {
        const luil::ui_element* const current { tree.find(luil::breadcrumb_segment_id(u8"path", config.segments.back().key)) };
        luil::testing::raster_frame frame { static_cast<int>(width), 24, luil::color_palette_for(luil::color_theme::dark), 1.0f };
        frame.draw(tree, {});
        const luil::rect_f box { current->bounds() };
        return std::pair { frame.pixel_at(static_cast<int>(box.x + box.width / 2.0f), 12), frame.pixel_at(static_cast<int>(width) - 1, 12) };
    };

    // 비우면 바탕이 없다 (지금과 같다).
    const luil::breadcrumb_config plain { make_config() };
    const auto [plain_centre, plain_outside] { centre_of(*bar_tree(plain, 300.0f), plain, 300.0f) };
    REQUIRE(plain_centre == plain_outside);

    luil::breadcrumb_config chipped { make_config() };
    chipped.current_background = [](const luil::ui_color_palette&) { return chip; };
    for (const float width : { 300.0f, 100.0f })
    {
        CAPTURE(width);
        const auto tree { bar_tree(chipped, width) };
        REQUIRE(centre_of(*tree, chipped, width).first == chip);
        // 지나온 조각에는 칩이 없다.
        const luil::ui_element* const documents { tree->find(luil::breadcrumb_segment_id(u8"path", u8"documents")) };
        luil::testing::raster_frame frame { static_cast<int>(width), 24, luil::color_palette_for(luil::color_theme::dark), 1.0f };
        frame.draw(*tree, {});
        REQUIRE(frame.pixel_at(static_cast<int>(documents->bounds().x + documents->bounds().width / 2.0f), 12) != chip);
    }
    // 조각이 하나뿐인 막대도 칩이 선다.
    luil::breadcrumb_config single { chipped };
    single.segments.resize(1);
    single.segments[0].has_children = false;
    REQUIRE(centre_of(*bar_tree(single, 100.0f), single, 100.0f).first == chip);
}

#include "win32/update_schedule.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {
    using namespace std::chrono_literals;

    using time_point = std::chrono::steady_clock::time_point;

    constexpr time_point base { std::chrono::seconds { 1000 } };
    constexpr std::chrono::milliseconds interval { 33 };

    const luil::ui_element_id field { luil::ui_element_kind::root };

    // 초점이 자기에게 있을 때만 다음 시각을 예고한다 (caret 깜빡임의 모양이다).
    class blinking_element final : public luil::ui_element
    {
    public:
        explicit blinking_element(const time_point next)
            : ui_element { field }
            , next_ { next }
        {
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
        }

        void draw(luil::draw_context&, const luil::interaction_snapshot&) const override
        {
        }

        [[nodiscard]] std::optional<time_point> next_update(const luil::update_context&, const luil::interaction_snapshot& interaction) const override
        {
            if (interaction.focused != field)
                return std::nullopt;
            return next_;
        }

    private:
        time_point next_ {};
    };

    [[nodiscard]] luil::ui_tree make_tree(const time_point next)
    {
        return luil::ui_tree { std::make_unique<blinking_element>(next) };
    }

    // 그 표면의 칸이 초점을 가진 발행본이다.
    [[nodiscard]] luil::interaction_snapshot focused_on(std::u8string surface)
    {
        luil::interaction_snapshot snapshot {};
        snapshot.focused = field;
        snapshot.focused_surface = std::move(surface);
        return snapshot;
    }

    struct surface
    {
        const luil::ui_tree* tree { nullptr };
        std::u8string id {};
    };

    [[nodiscard]] std::optional<unsigned int> collect(luil::win32::update_schedule& schedule, const time_point now, const std::vector<surface>& surfaces
        , const luil::interaction_snapshot& published, const std::u8string* const caller = nullptr, const luil::interaction_snapshot* const own = nullptr, int* const reads = nullptr
    )
    {
        return schedule.collect(luil::update_context { .now = now }, interval, caller, own, surfaces.size()
            , [&surfaces](const auto& ask) {
                for (const surface& item : surfaces)
                    ask(item.tree, item.id);
            }
            , [&published, reads] {
                if (reads != nullptr)
                    ++*reads;
                return published;
            }
        );
    }
}

TEST_CASE("Only the surface that owns the focus is asked with it", "[win32][update-schedule]")
{
    const luil::ui_tree main { make_tree(base + 100ms) };
    const luil::ui_tree popup { make_tree(base + 500ms) };
    luil::win32::update_schedule schedule {};

    // 초점은 popup의 것이다. 같은 id의 칸이 주 창에 있어도 주 창은 예고하지 않는다.
    const std::optional<unsigned int> delay { collect(schedule, base, { { &main, u8"" }, { &popup, u8"popup" } }, focused_on(u8"popup")) };
    REQUIRE(delay.has_value());
    CHECK(*delay >= 500);
    CHECK(schedule.wake() == std::vector<std::u8string> { u8"popup" });
}

TEST_CASE("A schedule without deadlines asks for no timer", "[win32][update-schedule]")
{
    const luil::ui_tree main { make_tree(base + 100ms) };
    luil::win32::update_schedule schedule {};

    CHECK(collect(schedule, base, { { &main, u8"" }, { nullptr, u8"window" } }, luil::interaction_snapshot {}).has_value() == false);
    CHECK(schedule.wake().empty());
}

TEST_CASE("The published interaction is read only when another surface is asked", "[win32][update-schedule]")
{
    const luil::ui_tree main { make_tree(base + 100ms) };
    const luil::ui_tree window { make_tree(base + 200ms) };
    const std::u8string caller {};
    const luil::interaction_snapshot own { focused_on(u8"") };
    luil::win32::update_schedule schedule {};

    int reads { 0 };
    CHECK(collect(schedule, base, { { &main, u8"" } }, luil::interaction_snapshot {}, &caller, &own, &reads).has_value());
    CHECK(reads == 0);
    static_cast<void>(collect(schedule, base, { { &main, u8"" }, { &window, u8"a" }, { &window, u8"b" } }, luil::interaction_snapshot {}, &caller, &own, &reads));
    CHECK(reads == 1);
}

TEST_CASE("A deadline that only the drawing surface knew survives until it passes", "[win32][update-schedule]")
{
    const luil::ui_tree main { make_tree(base + 500ms) };
    const std::u8string caller {};
    // 부르는 표면만 아는 상태다. 발행본에는 실리지 않는다 (caption hover가 이 모양이다).
    const luil::interaction_snapshot own { focused_on(u8"") };
    const luil::interaction_snapshot published {};
    const std::vector<surface> surfaces { { &main, u8"" } };
    luil::win32::update_schedule schedule {};

    REQUIRE(collect(schedule, base, surfaces, published, &caller, &own).has_value());

    // 부르는 표면이 없는 되걸기가 이전 예고를 잇는다.
    const std::optional<unsigned int> rearmed { collect(schedule, base + 200ms, surfaces, published) };
    REQUIRE(rearmed.has_value());
    CHECK(*rearmed >= 300);
    CHECK(*rearmed < 500);
    CHECK(schedule.wake() == std::vector<std::u8string> { u8"" });

    // 지난 예고는 잇지 않는다.
    CHECK(collect(schedule, base + 500ms, surfaces, published).has_value() == false);

    // 되걸 때 표면이 더 늦은 예고를 답해도 이어 온 이른 것이 이긴다.
    REQUIRE(collect(schedule, base, surfaces, published, &caller, &own).has_value());
    const luil::ui_tree later { make_tree(base + 900ms) };
    const std::optional<unsigned int> earliest { collect(schedule, base + 200ms, { { &later, u8"" } }, focused_on(u8"")) };
    REQUIRE(earliest.has_value());
    CHECK(*earliest >= 300);
    CHECK(*earliest < 500);
}

TEST_CASE("A closed surface leaves no deadline behind", "[win32][update-schedule]")
{
    const luil::ui_tree main { make_tree(base + 100ms) };
    const luil::ui_tree window { make_tree(base + 500ms) };
    const std::u8string caller { u8"window" };
    const luil::interaction_snapshot own { focused_on(u8"window") };
    const luil::interaction_snapshot published {};
    luil::win32::update_schedule schedule {};

    REQUIRE(collect(schedule, base, { { &main, u8"" }, { &window, u8"window" } }, published, &caller, &own).has_value());
    CHECK(collect(schedule, base, { { &main, u8"" } }, published).has_value() == false);
    // 같은 id의 창이 다시 서도 닫힌 창의 예고는 돌아오지 않는다.
    CHECK(collect(schedule, base, { { &main, u8"" }, { &window, u8"window" } }, published).has_value() == false);
}

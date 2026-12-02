#include "host/system_popup.h"

#include "luil/app/app_host.h"
#include "luil/ui/ui_platform.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <memory>
#include <string>
#include <vector>

// 시스템 항목(알림 영역 아이콘)에 붙는 popup의 자리와 미지원 플랫폼의 결과다 (src/host/system_popup.h, popup-system-anchor-design.md).
namespace {
    using luil::popup_alignment;
    using luil::popup_edge;
    using luil::popup_system_anchor;
    using luil::screen_rect;
    using luil::system_popup_frame;

    // 2560×1600 화면의 맨 위에 48픽셀 메뉴 막대가 있다. 작업 영역은 그 아래다.
    constexpr screen_rect work { 0, 48, 2560, 1600 };
    // 메뉴 막대 안의 항목이다 (오른쪽 가까이).
    constexpr screen_rect item { 2000, 4, 2100, 44 };

    [[nodiscard]] popup_system_anchor rule(const popup_edge edge, const popup_alignment alignment = popup_alignment::start, const float gap = 0.0f, const bool flip = true)
    {
        return { .item = luil::popup_system_item::tray, .edge = edge, .alignment = alignment, .gap = gap, .flip = flip };
    }

    [[nodiscard]] luil::ui_popup make_popup(std::u8string id, const bool system, std::u8string anchor = {})
    {
        luil::ui_popup popup {};
        popup.id = std::move(id);
        popup.anchor = std::move(anchor);
        popup.width = 100.0f;
        popup.height = 50.0f;
        if (system)
            popup.system_anchor = popup_system_anchor {};
        return popup;
    }
}

TEST_CASE("A system popup stands outside the chosen edge of its item", "[popup][system]")
{
    // 아래 변, 시작 맞춤, 간격 4. 크기와 간격은 배율을 곱한다.
    CHECK(luil::place_system_popup(item, work, 2.0f, 120.0f, 80.0f, rule(popup_edge::bottom, popup_alignment::start, 4.0f))
        == system_popup_frame { 2000, 52, 240, 160, popup_edge::bottom });
    // 끝 맞춤은 오른쪽 끝을, 가운데 맞춤은 가운데를 맞춘다.
    CHECK(luil::place_system_popup(item, work, 2.0f, 120.0f, 80.0f, rule(popup_edge::bottom, popup_alignment::end, 4.0f))
        == system_popup_frame { 1860, 52, 240, 160, popup_edge::bottom });
    CHECK(luil::place_system_popup(item, work, 2.0f, 120.0f, 80.0f, rule(popup_edge::bottom, popup_alignment::center, 4.0f))
        == system_popup_frame { 1930, 52, 240, 160, popup_edge::bottom });

    // 왼쪽·오른쪽 변은 세로로 맞춘다.
    constexpr screen_rect side { 400, 600, 440, 640 };
    CHECK(luil::place_system_popup(side, work, 1.0f, 100.0f, 60.0f, rule(popup_edge::right, popup_alignment::start, 2.0f)) == system_popup_frame { 442, 600, 100, 60, popup_edge::right });
    CHECK(luil::place_system_popup(side, work, 1.0f, 100.0f, 60.0f, rule(popup_edge::left, popup_alignment::end, 2.0f)) == system_popup_frame { 298, 580, 100, 60, popup_edge::left });
    CHECK(luil::place_system_popup(side, work, 1.0f, 100.0f, 60.0f, rule(popup_edge::top, popup_alignment::center)) == system_popup_frame { 370, 540, 100, 60, popup_edge::top });
}

TEST_CASE("A system popup flips to the opposite edge when its edge has no room", "[popup][system]")
{
    // 메뉴 막대 위에는 자리가 없다. 위 변을 골라도 아래에 선다.
    CHECK(luil::place_system_popup(item, work, 2.0f, 120.0f, 80.0f, rule(popup_edge::top, popup_alignment::start, 4.0f))
        == system_popup_frame { 2000, 52, 240, 160, popup_edge::bottom });

    // 화면 아래 끝의 항목(아래 작업 표시줄)이면 아래 변을 골라도 위로 뒤집는다.
    constexpr screen_rect bottom_work { 0, 0, 1920, 1040 };
    constexpr screen_rect bottom_item { 1800, 1044, 1832, 1076 };
    CHECK(luil::place_system_popup(bottom_item, bottom_work, 1.0f, 200.0f, 300.0f, rule(popup_edge::bottom, popup_alignment::end, 8.0f))
        == system_popup_frame { 1632, 736, 200, 300, popup_edge::top });

    // 오른쪽 끝의 항목에서 오른쪽 변은 왼쪽으로 뒤집는다.
    constexpr screen_rect right_item { 1880, 500, 1910, 530 };
    CHECK(luil::place_system_popup(right_item, bottom_work, 1.0f, 100.0f, 40.0f, rule(popup_edge::right)).edge == popup_edge::left);

    // 뒤집기를 끄면 변을 지키고 작업 영역 안으로 밀기만 한다.
    const system_popup_frame kept { luil::place_system_popup(bottom_item, bottom_work, 1.0f, 200.0f, 300.0f, rule(popup_edge::bottom, popup_alignment::end, 8.0f, false)) };
    CHECK(kept.edge == popup_edge::bottom);
    CHECK(kept.y == 1040 - 300);

    // 반대 변이 더 넓지 않으면 뒤집지 않는다.
    constexpr screen_rect tight_work { 0, 0, 1000, 300 };
    constexpr screen_rect middle { 400, 140, 440, 160 };
    CHECK(luil::place_system_popup(middle, tight_work, 1.0f, 100.0f, 200.0f, rule(popup_edge::bottom)).edge == popup_edge::bottom);
}

TEST_CASE("A system popup is pushed inside the work area", "[popup][system]")
{
    // 화면 오른쪽 끝의 항목에 시작 맞춤이면 안쪽으로 민다.
    constexpr screen_rect edge_item { 2520, 4, 2560, 44 };
    CHECK(luil::place_system_popup(edge_item, work, 2.0f, 120.0f, 80.0f, rule(popup_edge::bottom)) == system_popup_frame { 2320, 48, 240, 160, popup_edge::bottom });
    // 작업 영역보다 긴 popup은 그 높이로 줄어 흘린다.
    const system_popup_frame tall { luil::place_system_popup(item, work, 2.0f, 120.0f, 2000.0f, rule(popup_edge::bottom)) };
    CHECK(tall.height == work.bottom - work.top);
    CHECK(tall.y == work.top);
    // 크기가 0이어도 한 픽셀은 선다. 배율을 모르면 1이다.
    CHECK(luil::place_system_popup(item, work, 0.0f, 0.0f, 0.0f, rule(popup_edge::bottom)) == system_popup_frame { 2000, 48, 1, 1, popup_edge::bottom });
}

TEST_CASE("A system popup uses the scale and work area of the display its item is on", "[popup][system]")
{
    // 왼쪽은 200% 주 화면, 오른쪽은 100% 화면이다. 둘 다 위에 메뉴 막대가 있다.
    const std::array<luil::display_info, 2> displays {
        luil::display_info { .id = u8"primary", .bounds = { 0, 0, 2560, 1600 }, .work_area = { 0, 48, 2560, 1600 }, .scale = 2.0f, .primary = true },
        luil::display_info { .id = u8"side", .bounds = { 2560, 0, 4480, 1080 }, .work_area = { 2560, 24, 4480, 1080 }, .scale = 1.0f },
    };
    constexpr screen_rect primary_item { 2000, 4, 2100, 44 };
    constexpr screen_rect side_item { 4300, 2, 4350, 22 };
    REQUIRE(luil::display_for_anchor(primary_item, displays) == 0u);
    REQUIRE(luil::display_for_anchor(side_item, displays) == 1u);

    // 같은 논리 크기가 화면마다 그 배율의 픽셀이 된다.
    const popup_system_anchor below { rule(popup_edge::bottom, popup_alignment::end, 4.0f) };
    const luil::display_info& first { displays[0] };
    const luil::display_info& second { displays[1] };
    CHECK(luil::place_system_popup(primary_item, first.work_area, first.scale, 120.0f, 80.0f, below) == system_popup_frame { 1860, 52, 240, 160, popup_edge::bottom });
    CHECK(luil::place_system_popup(side_item, second.work_area, second.scale, 120.0f, 80.0f, below) == system_popup_frame { 4230, 26, 120, 80, popup_edge::bottom });
    // 150% 화면도 반올림해 곱한다.
    CHECK(luil::place_system_popup({ 100, 0, 130, 30 }, { 0, 30, 1920, 1080 }, 1.5f, 101.0f, 21.0f, rule(popup_edge::bottom, popup_alignment::start, 3.0f))
        == system_popup_frame { 100, 35, 152, 32, popup_edge::bottom });

    // 두 화면에 걸친 항목은 더 많이 걸친 화면의 것이다. 어디에도 없으면 가장 가까운 화면이다. 목록이 비면 없다.
    CHECK(luil::display_for_anchor({ 2540, 4, 2600, 44 }, displays) == 1u);
    CHECK(luil::display_for_anchor({ 5000, 100, 5010, 110 }, displays) == 1u);
    CHECK(luil::display_for_anchor({ -300, 100, -290, 110 }, displays) == 0u);
    CHECK(luil::display_for_anchor(primary_item, {}).has_value() == false);
}

TEST_CASE("A system popup lands on the same item whether it was opened by pointer or keyboard", "[popup][system]")
{
    // 자리는 항목 사각형과 규칙만으로 정한다. 사건의 자리(커서·단추 가운데)는 쓰지 않으므로 여는 길과 무관하다.
    const luil::tray_icon_event pointer { luil::tray_icon_action::select, false, luil::screen_point { 2017, 30 } };
    const luil::tray_icon_event keyboard { luil::tray_icon_action::select, true, luil::screen_point { 2050, 24 } };
    REQUIRE(pointer.point != keyboard.point);
    const popup_system_anchor below { rule(popup_edge::bottom, popup_alignment::end, 4.0f) };
    CHECK(luil::place_system_popup(item, work, 2.0f, 120.0f, 80.0f, below) == luil::place_system_popup(item, work, 2.0f, 120.0f, 80.0f, below));
}

TEST_CASE("Platforms without system item popups never build them", "[popup][system][platform]")
{
    auto frame { std::make_shared<luil::ui_frame>() };
    frame->popups.push_back(make_popup(u8"menu", false));
    frame->popups.push_back(make_popup(u8"tray-panel", true));
    frame->popups.push_back(make_popup(u8"tray-submenu", false, u8"tray-panel"));
    const std::shared_ptr<const luil::ui_frame> source { frame };

    SECTION("An unsupported platform drops the system popup and silently loses its children")
    {
        const std::shared_ptr<const luil::ui_frame> result { luil::drop_unsupported_system_popups(source, luil::ui_platform_capabilities {}) };
        REQUIRE(result != source);
        REQUIRE(result->popups.size() == 2);
        CHECK(result->popups[0].id == u8"menu");
        CHECK(result->popups[1].id == u8"tray-submenu");
        // 앱의 frame은 그대로다.
        CHECK(source->popups.size() == 3);

        // 남은 하위 popup은 앵커가 없어 어느 플랫폼에서도 서지 않는다.
        std::vector<luil::popup_placement> placements {};
        for (const luil::ui_popup& popup : result->popups)
            placements.push_back({ popup.id, 0, 0, 1, 1, popup.anchor });
        const std::array<std::u8string, 1> roots { u8"" };
        CHECK(luil::order_popup_placements(placements, roots) == std::vector<std::size_t> { 0 });
    }

    SECTION("A supporting platform keeps the frame as it is")
    {
        luil::ui_platform_capabilities capabilities {};
        capabilities.system_item_popups = true;
        CHECK(luil::drop_unsupported_system_popups(source, capabilities) == source);
    }

    SECTION("A frame without system popups is not copied")
    {
        auto plain { std::make_shared<luil::ui_frame>() };
        plain->popups.push_back(make_popup(u8"menu", false));
        const std::shared_ptr<const luil::ui_frame> plain_source { plain };
        CHECK(luil::drop_unsupported_system_popups(plain_source, luil::ui_platform_capabilities {}) == plain_source);
        CHECK(luil::drop_unsupported_system_popups(nullptr, luil::ui_platform_capabilities {}) == nullptr);
    }
}

TEST_CASE("A popup anchors to a window unless it names a system item", "[popup][system]")
{
    const luil::ui_popup popup {};
    CHECK(popup.system_anchor.has_value() == false);
    CHECK(popup.anchor.empty());
    // 기본 규칙은 아래 변, 시작 맞춤, 간격 없음, 뒤집기다.
    const popup_system_anchor defaults {};
    CHECK(defaults.item == luil::popup_system_item::tray);
    CHECK(defaults.edge == popup_edge::bottom);
    CHECK(defaults.alignment == popup_alignment::start);
    CHECK(defaults.gap == 0.0f);
    CHECK(defaults.flip);
    CHECK(luil::ui_platform_capabilities {}.system_item_popups == false);
}

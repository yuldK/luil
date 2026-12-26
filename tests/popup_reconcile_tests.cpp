#include "host/popup_reconcile.h"

#include "luil/app/app_host.h"
#include "luil/app/file_dialog.h"
#include "luil/app/menu_popup.h"
#include "luil/theme/ui_style.h"
#include "luil/ui/font_scale.h"
#include "luil/ui/ui_platform.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>
#include <memory>
#include <optional>
#include <vector>

namespace {
    using luil::popup_placement;
}

TEST_CASE("Popup reconciliation creates, moves, and destroys by id", "[win32][popup]")
{
    const std::vector<popup_placement> alive {
        { u8"menu", 10, 10, 100, 200 },
        { u8"tip", 50, 50, 80, 30 },
    };
    const std::vector<popup_placement> wanted {
        { u8"menu", 10, 40, 100, 200 },
        { u8"select", 0, 0, 120, 90 },
    };

    const auto plan { luil::reconcile_popups(alive, wanted) };
    REQUIRE(plan.create == std::vector<std::size_t> { 1 });
    REQUIRE(plan.move == std::vector<std::size_t> { 0 });
    REQUIRE(plan.destroy == std::vector<std::u8string> { u8"tip" });
}

TEST_CASE("Popup reconciliation leaves an unchanged popup alone", "[win32][popup]")
{
    const std::vector<popup_placement> same {
        { u8"menu", 10, 10, 100, 200 },
    };
    const auto plan { luil::reconcile_popups(same, same) };
    REQUIRE(plan.create.empty());
    REQUIRE(plan.move.empty());
    REQUIRE(plan.destroy.empty());
}

TEST_CASE("Popup reconciliation treats a sizeless popup as absent", "[win32][popup]")
{
    // 크기 없는 popup은 만들지 않는다.
    const std::vector<popup_placement> alive {};
    const std::vector<popup_placement> wanted {
        { u8"empty", 10, 10, 0, 40 },
    };
    REQUIRE(luil::reconcile_popups(alive, wanted).create.empty());

    // 살아 있던 popup이 크기를 잃으면 없앤다.
    const std::vector<popup_placement> shrunk {
        { u8"empty", 10, 10, 0, 40 },
    };
    const std::vector<popup_placement> existing {
        { u8"empty", 10, 10, 100, 40 },
    };
    const auto plan { luil::reconcile_popups(existing, shrunk) };
    REQUIRE(plan.destroy == std::vector<std::u8string> { u8"empty" });
}

TEST_CASE("A popup that changes anchor is rebuilt rather than moved", "[win32][popup]")
{
    // Win32의 창 소유자는 만든 뒤 바꾸는 것이 정식 경로가 아니라
    // 없앴다가 다시 만든다 (popup-anchor-design.md).
    const std::vector<popup_placement> alive {
        { u8"menu", 10, 10, 100, 200, {} },
    };
    const std::vector<popup_placement> wanted {
        { u8"menu", 10, 10, 100, 200, u8"tool" },
    };

    const auto plan { luil::reconcile_popups(alive, wanted) };
    REQUIRE(plan.create == std::vector<std::size_t> { 0 });
    REQUIRE(plan.move.empty());
    REQUIRE(plan.destroy == std::vector<std::u8string> { u8"menu" });
}

TEST_CASE("A transparent popup replaces the previous window with the same id", "[win32][popup]")
{
    const std::vector<popup_placement> opaque { { u8"sample", 10, 20, 50, 40 } };
    auto layered { opaque };
    layered.front().transparent = true;
    const auto plan { luil::reconcile_popups(opaque, layered) };
    REQUIRE(plan.create == std::vector<std::size_t> { 0 });
    REQUIRE(plan.destroy == std::vector<std::u8string> { u8"sample" });
    REQUIRE(plan.move.empty());
    REQUIRE(luil::reconcile_popups(layered, layered).create.empty());
}

TEST_CASE("A popup that turns rounded or square is rebuilt with its new window class", "[win32][popup]")
{
    // 그림자가 창 클래스의 것이라 둥근 창과 직각 창 사이는 옮길 수 없다. 둥근 정도만 바뀐 것은 같은 창이다.
    const std::vector<popup_placement> alive {
        { u8"menu", 10, 10, 100, 200, {}, false },
        { u8"list", 10, 10, 100, 200, {}, true },
    };
    const std::vector<popup_placement> wanted {
        { u8"menu", 10, 10, 100, 200, {}, true },
        { u8"list", 10, 10, 100, 200, {}, true },
    };
    const auto plan { luil::reconcile_popups(alive, wanted) };
    REQUIRE(plan.create == std::vector<std::size_t> { 0 });
    REQUIRE(plan.move.empty());
    REQUIRE(plan.destroy == std::vector<std::u8string> { u8"menu" });
}

TEST_CASE("A popup or window that only changes its backdrop keeps its window", "[win32][popup][backdrop]")
{
    // 효과는 창의 정체에 들지 않는다. popup·보조 창은 효과와 상관없이 표준 표시라 같은 창에서 효과만 다시 건다
    // (`surface_backdrop`) — 표시 방식이 바뀌지 않으니 다시 만들 까닭이 없다.
    luil::menu_config menu {};
    menu.items.push_back(luil::menu_item_config { .key = u8"open", .label = u8"Open" });
    luil::menu_popup_config plain {};
    plain.id = u8"menu";
    plain.width = 120.0f;
    luil::menu_popup_config glass { plain };
    glass.backdrop = luil::window_backdrop::acrylic;
    const luil::ui_popup before { luil::make_menu_popup(menu, plain) };
    const luil::ui_popup after { luil::make_menu_popup(menu, glass) };
    REQUIRE(after.backdrop == luil::window_backdrop::acrylic);
    const auto placement_of = [](const luil::ui_popup& popup) { return popup_placement { popup.id, 0, 0, static_cast<int>(popup.width), static_cast<int>(popup.height), popup.anchor, false }; };
    const std::vector<popup_placement> alive { placement_of(before) };
    const std::vector<popup_placement> wanted { placement_of(after) };
    const auto plan { luil::reconcile_popups(alive, wanted) };
    REQUIRE(plan.create.empty());
    REQUIRE(plan.move.empty());
    REQUIRE(plan.destroy.empty());

    const std::vector<std::u8string> windows { u8"tool" };
    const auto window_plan { luil::reconcile_windows(windows, windows) };
    REQUIRE(window_plan.create.empty());
    REQUIRE(window_plan.destroy.empty());
}

TEST_CASE("A popup shape follows the corner, the border and what the OS supports", "[win32][popup]")
{
    using luil::popup_corner;
    using luil::popup_shape;

    SECTION("rounded corners where the OS cuts them")
    {
        // OS 기본은 이 OS가 popup에 쓰는 모양이다 — Windows 11의 메뉴처럼 작게 둥글다.
        REQUIRE(luil::resolve_popup_corner(popup_corner::system, true) == popup_corner::round_small);
        // 둥근 창은 클래스 그림자도 사각 선도 쓰지 않고, OS 테두리를 팔레트 색으로 긋는다.
        REQUIRE(luil::resolve_popup_shape(popup_corner::round, true, true) == popup_shape { .corner = popup_corner::round, .drop_shadow = false, .line = false, .system_border = true });
        REQUIRE(luil::resolve_popup_shape(popup_corner::system, true, true) == popup_shape { .corner = popup_corner::round_small, .drop_shadow = false, .line = false, .system_border = true });
        // 경계를 끄면 OS 테두리도 없앤다 (`DWMWA_COLOR_NONE`).
        REQUIRE(luil::resolve_popup_shape(popup_corner::round_small, false, true) == popup_shape { .corner = popup_corner::round_small, .drop_shadow = false, .line = false, .system_border = false });
    }

    SECTION("a square popup keeps the original edge")
    {
        // 꼬리 달린 말풍선처럼 모양을 스스로 그리는 popup이 고르는 직각은 지원하는 OS에서도 처음부터의 모양이다.
        REQUIRE(luil::resolve_popup_shape(popup_corner::square, true, true) == popup_shape { .corner = popup_corner::square, .drop_shadow = true, .line = true, .system_border = false });
        REQUIRE(luil::resolve_popup_shape(popup_corner::square, false, true) == popup_shape { .corner = popup_corner::square, .drop_shadow = true, .line = false, .system_border = false });
    }

    SECTION("an OS without corner preference falls back to the square edge")
    {
        // Windows 10 이하와 원격 세션은 무엇을 골라도 직각, 클래스 그림자, 1px 선이다 — 경계가 사라지지 않는다.
        for (const popup_corner corner : { popup_corner::system, popup_corner::round, popup_corner::round_small, popup_corner::square })
        {
            REQUIRE(luil::resolve_popup_shape(corner, true, false) == popup_shape { .corner = popup_corner::square, .drop_shadow = true, .line = true, .system_border = false });
            REQUIRE(luil::resolve_popup_shape(corner, false, false) == popup_shape { .corner = popup_corner::square, .drop_shadow = true, .line = false, .system_border = false });
        }
    }
}

TEST_CASE("The popup corner radius is what the OS actually cuts", "[win32][popup]")
{
    using luil::popup_corner;
    luil::ui_platform rounded {};
    rounded.rounded_popup_corners = true;
    REQUIRE(luil::popup_corner_radius(popup_corner::round, rounded) == 8.0f);
    REQUIRE(luil::popup_corner_radius(popup_corner::round_small, rounded) == 4.0f);
    REQUIRE(luil::popup_corner_radius(popup_corner::system, rounded) == 4.0f);
    REQUIRE(luil::popup_corner_radius(popup_corner::square, rounded) == 0.0f);
    // 둥근 모서리를 못 쓰면 tree도 직각으로 그린다.
    const luil::ui_platform square {};
    REQUIRE(luil::popup_corner_radius(popup_corner::round, square) == 0.0f);
    REQUIRE(luil::popup_corner_radius(popup_corner::system, square) == 0.0f);
}

TEST_CASE("A menu popup drops its own line inside a rounded window and when the border is off", "[win32][popup]")
{
    const auto menu_border = [](const std::optional<luil::popup_corner> corner, const bool border) {
        luil::menu_config menu {};
        menu.items.push_back({ u8"open", u8"Open" });
        luil::menu_popup_config config {};
        config.id = u8"menu";
        config.corner = corner;
        config.border = border;
        const luil::ui_popup popup { luil::make_menu_popup(std::move(menu), std::move(config)) };
        REQUIRE(popup.border == border);
        REQUIRE(popup.corner.has_value());
        return static_cast<const luil::menu_element*>(popup.tree->root())->config().border;
    };
    luil::ui_platform previous { luil::current_ui_platform() };
    luil::ui_platform rounded { previous };
    rounded.rounded_popup_corners = true;
    luil::set_ui_platform(rounded);
    // 둥근 창은 OS 테두리가 경계다.
    REQUIRE(menu_border(luil::popup_corner::round, true) == false);
    // 직각 창은 처음처럼 메뉴가 선을 긋는다. 경계를 끄면 긋지 않는다.
    REQUIRE(menu_border(luil::popup_corner::square, true));
    REQUIRE(menu_border(luil::popup_corner::square, false) == false);
    // 둥근 모서리를 못 쓰는 플랫폼은 무엇을 골라도 직각이라 선을 긋는다.
    luil::ui_platform square { previous };
    square.rounded_popup_corners = false;
    luil::set_ui_platform(square);
    REQUIRE(menu_border(luil::popup_corner::round, true));
    luil::set_ui_platform(previous);
}

TEST_CASE("A menu popup measures its width at the font size its items are drawn with", "[win32][popup]")
{
    const auto width = [](const std::optional<float> font_size) {
        luil::menu_config menu {};
        menu.items.push_back({ u8"open", u8"Open" });
        luil::menu_popup_config config {};
        config.id = u8"menu";
        config.font_size = font_size;
        config.measurer = [](const std::u8string_view text, const float size) { return static_cast<float>(text.size()) * size; };
        return luil::make_menu_popup(std::move(menu), std::move(config)).width;
    };
    // 글 4자 × 크기 + 여백(2 × 4) + 아이콘 열(22) + 오른쪽 여유(16)다. 비우면 내장 스타일의 본문 글자로 잰다.
    REQUIRE(width(std::nullopt) == 4.0f * luil::default_ui_style().metrics.body_font_size + 46.0f);
    // 큰 글자로 그리는 앱은 그 크기를 넘겨 글이 잘리지 않는 폭을 받는다.
    REQUIRE(width(24.0f) == 4.0f * 24.0f + 46.0f);
}

TEST_CASE("A menu popup measures its width at the physical size its items draw with at the popup scale", "[host][popup][font-scale]")
{
    // 한 글자가 정수 픽셀 폭인 글꼴이다 (12는 6, 13.2는 7). 크기가 늘어도 폭이 같은 비율로 늘지 않는다.
    const luil::text_measurer hinted { [](const std::u8string_view text, const float size) { return static_cast<float>(text.size()) * std::ceil(size * 0.5f); } };
    const std::u8string label { u8"Export the selection as a PDF file" };
    const auto make = [&](const float scale) {
        luil::menu_config menu {};
        menu.items.push_back({ .key = u8"open", .label = u8"Open" });
        menu.items.push_back({ .key = u8"export", .label = label });
        luil::menu_popup_config config {};
        config.id = u8"menu";
        config.scale = scale;
        config.measurer = hinted;
        return luil::make_menu_popup(std::move(menu), std::move(config));
    };
    const float font_size { luil::default_ui_style().metrics.body_font_size };

    for (const float scale : { 1.0f, 1.1f, 1.5f })
    {
        const luil::ui_popup popup { make(scale) };
        const luil::ui_element* const item { popup.tree->find({ luil::ui_element_kind::menu_item, u8"export" }) };
        REQUIRE(item != nullptr);
        // 항목 글이 앉는 자리는 항목 폭에서 안쪽 여백 둘(8)과 아이콘 열(22)을 뺀 것이다. 모두 논리 픽셀에 배율을 곱한다.
        const float slot { item->bounds().width - (2.0f * 8.0f + 22.0f) * scale };
        REQUIRE(slot >= hinted(label, luil::scaled_font_size(font_size, scale)) - 0.001f);
    }

    // 유효하지 않은 배율은 tree도 1로 배치하므로 폭도 1로 잰다.
    REQUIRE(make(std::numeric_limits<float>::quiet_NaN()).width == make(1.0f).width);
}

TEST_CASE("An anchored popup still moves inside its own surface", "[win32][popup]")
{
    const std::vector<popup_placement> alive {
        { u8"menu", 10, 10, 100, 200, u8"tool" },
    };
    const std::vector<popup_placement> wanted {
        { u8"menu", 10, 40, 100, 200, u8"tool" },
    };

    const auto plan { luil::reconcile_popups(alive, wanted) };
    REQUIRE(plan.create.empty());
    REQUIRE(plan.move == std::vector<std::size_t> { 0 });
    REQUIRE(plan.destroy.empty());
}

TEST_CASE("Window reconciliation creates and destroys by id without moving", "[win32][window]")
{
    const std::vector<std::u8string> alive { u8"tools", u8"log" };
    const std::vector<std::u8string> wanted { u8"tools", u8"inspector" };

    const auto plan { luil::reconcile_windows(alive, wanted) };
    // 없던 id는 만들고 사라진 id는 없앤다.
    REQUIRE(plan.create == std::vector<std::size_t> { 1 });
    REQUIRE(plan.destroy == std::vector<std::u8string> { u8"log" });

    // 같은 목록이면 아무 일도 내지 않는다.
    // 배치는 만들 때 한 번이라 옮기라는 지시 자체가 없다.
    const auto unchanged { luil::reconcile_windows(alive, alive) };
    REQUIRE(unchanged.create.empty());
    REQUIRE(unchanged.destroy.empty());
}

TEST_CASE("Popup clamping pushes the popup inside the work area", "[win32][popup]")
{
    const luil::screen_area work { 0, 0, 1920, 1080 };

    // 오른쪽 아래로 넘치면 안쪽으로 민다.
    const auto [right_x, bottom_y] { luil::clamp_popup_position(1900, 1060, 100, 100, work) };
    REQUIRE(right_x == 1820);
    REQUIRE(bottom_y == 980);

    // 왼쪽 위로 넘치면 경계에 맞춘다.
    const auto [left_x, top_y] { luil::clamp_popup_position(-30, -5, 100, 100, work) };
    REQUIRE(left_x == 0);
    REQUIRE(top_y == 0);

    // 영역보다 크면 왼쪽 위를 맞춰 시작 부분이 보인다.
    const auto [wide_x, wide_y] { luil::clamp_popup_position(500, 20, 3000, 100, work) };
    REQUIRE(wide_x == 0);
    REQUIRE(wide_y == 20);

    // 이미 안에 있으면 그대로다.
    const auto [kept_x, kept_y] { luil::clamp_popup_position(400, 300, 100, 100, work) };
    REQUIRE(kept_x == 400);
    REQUIRE(kept_y == 300);
}

TEST_CASE("Webview reconciliation creates and destroys by id", "[win32][webview]")
{
    using luil::webview_placement;

    const std::vector<webview_placement> alive {
        { u8"docs", {}, {} },
        { u8"help", {}, {} },
    };
    const std::vector<webview_placement> wanted {
        { u8"docs", {}, {} },
        { u8"preview", {}, {} },
    };

    const auto plan { luil::reconcile_webviews(alive, wanted) };
    REQUIRE(plan.create == std::vector<std::size_t> { 1 });
    REQUIRE(plan.destroy == std::vector<std::u8string> { u8"help" });
}

TEST_CASE("Webview reconciliation leaves an unchanged webview alone", "[win32][webview]")
{
    using luil::webview_placement;

    // 자리는 목록이 갖지 않으므로 같은 id·같은 앵커면 할 일이 없다 —
    // 자리가 바뀌어도 여기서는 아무 일도 나지 않는다 (tree가 그 답을 갖는다).
    const std::vector<webview_placement> same {
        { u8"docs", u8"tools", {} },
    };
    const auto plan { luil::reconcile_webviews(same, same) };
    REQUIRE(plan.create.empty());
    REQUIRE(plan.destroy.empty());
}

TEST_CASE("Webview reconciliation rebuilds a webview whose anchor changed", "[win32][webview]")
{
    using luil::webview_placement;

    // 웹뷰는 그 표면의 합성 visual과 parentWindow에 매여 있어 옮기지 못한다.
    const std::vector<webview_placement> alive {
        { u8"docs", {}, {} },
    };
    const std::vector<webview_placement> wanted {
        { u8"docs", u8"tools", {} },
    };

    const auto plan { luil::reconcile_webviews(alive, wanted) };
    REQUIRE(plan.create == std::vector<std::size_t> { 0 });
    REQUIRE(plan.destroy == std::vector<std::u8string> { u8"docs" });
}

TEST_CASE("Webview reconciliation rebuilds a webview whose user-data folder changed", "[win32][webview]")
{
    using luil::webview_placement;

    // 프로필은 컨트롤러를 세울 때 정해진다. 앱이 계정을 바꾸며 자리를 바꾸면 옛 것은 없어져야 한다.
    const std::vector<webview_placement> alive {
        { u8"docs", {}, u8"profile-a" },
        { u8"help", {}, u8"shared" },
    };
    const std::vector<webview_placement> wanted {
        { u8"docs", {}, u8"profile-b" },
        { u8"help", {}, u8"shared" },
    };

    const auto plan { luil::reconcile_webviews(alive, wanted) };
    REQUIRE(plan.create == std::vector<std::size_t> { 0 });
    REQUIRE(plan.destroy == std::vector<std::u8string> { u8"docs" });
}

TEST_CASE("A host without web views reports each one as not built once", "[host][webview][platform]")
{
    const std::vector<luil::ui_webview> webviews {
        { .id = u8"docs", .user_data_folder = u8"profile-a" },
        { .id = u8"help", .anchor = u8"tool", .user_data_folder = u8"profile-b" },
        // 실제 host가 만들지 않는 것은 알리지도 않는다.
        { .id = u8"no-profile" },
        { .user_data_folder = u8"profile-c" },
    };
    const auto rows_of = [](const std::vector<luil::ui_webview>& list) {
        std::vector<luil::unhosted_webview> rows {};
        for (const luil::ui_webview& want : list)
            rows.push_back(luil::unhosted_webview { &want });
        return rows;
    };
    std::vector<luil::webview_placement> told {};

    const auto first { luil::report_unhosted_webviews(told, rows_of(webviews), u8"no host") };
    REQUIRE(first.size() == 2);
    CHECK(first[0].first == &webviews[0]);
    CHECK(first[0].second.id == u8"docs");
    CHECK(first[0].second.kind == luil::webview_event_kind::creation_failed);
    CHECK(first[0].second.failure == luil::webview_creation_failure::not_built);
    CHECK(first[0].second.error == u8"no host");
    CHECK(first[0].second.hresult == 0);
    CHECK(first[1].second.id == u8"help");

    // 같은 목록이 다시 오면 알리지 않는다.
    CHECK(luil::report_unhosted_webviews(told, rows_of(webviews), u8"no host").empty());

    // 앵커나 프로필 자리를 바꾸어 실으면 그것만 다시 알린다.
    std::vector<luil::ui_webview> changed { webviews };
    changed[0].user_data_folder = u8"profile-d";
    changed[1].anchor = {};
    const auto again { luil::report_unhosted_webviews(told, rows_of(changed), u8"no host") };
    REQUIRE(again.size() == 2);
    CHECK(again[0].second.id == u8"docs");
    CHECK(again[1].second.id == u8"help");

    // 목록에서 뺐다가 다시 실어도 다시 알린다.
    CHECK(luil::report_unhosted_webviews(told, {}, u8"no host").empty());
    CHECK(told.empty());
    CHECK(luil::report_unhosted_webviews(told, rows_of(changed), u8"no host").size() == 2);
}

TEST_CASE("A web view waiting for its surface is reported when the surface stands", "[host][webview][platform]")
{
    const luil::ui_webview webview { .id = u8"docs", .user_data_folder = u8"profile-a" };
    std::vector<luil::webview_placement> told {};
    const std::vector<luil::unhosted_webview> waiting { { &webview, false } };
    const std::vector<luil::unhosted_webview> standing { { &webview, true } };

    CHECK(luil::report_unhosted_webviews(told, waiting, u8"no host").empty());
    CHECK(luil::report_unhosted_webviews(told, standing, u8"no host").size() == 1);
    // 알린 뒤에 표면이 잠깐 없어져도 기록은 남는다.
    CHECK(luil::report_unhosted_webviews(told, waiting, u8"no host").empty());
    CHECK(luil::report_unhosted_webviews(told, standing, u8"no host").empty());
}

TEST_CASE("Popup chains are ordered before their children and reject broken topology", "[host][popup]")
{
    const std::vector<std::u8string> roots { u8"", u8"window" };
    const std::vector<luil::popup_placement> wanted {
        { u8"leaf", 0, 0, 100, 100, u8"child" }, { u8"parent", 0, 0, 100, 100, u8"window" },
        { u8"child", 0, 0, 100, 100, u8"parent" }, { u8"cycle", 0, 0, 100, 100, u8"cycle" },
        { u8"missing", 0, 0, 100, 100, u8"absent" }
    };
    REQUIRE(luil::order_popup_placements(wanted, roots) == std::vector<std::size_t> { 1, 2, 0 });
}

TEST_CASE("Popup input follows frame order and the available roots on each platform", "[host][popup]")
{
    const auto tree { std::make_shared<const luil::ui_tree>(nullptr) };
    luil::ui_frame frame {};
    frame.windows.push_back({ .id = u8"tool", .width = 120.0f, .height = 80.0f });
    frame.docked_surfaces.push_back({ .id = u8"dock" });
    frame.popups = {
        { .id = u8"child", .anchor = u8"parent", .width = 20.0f, .height = 20.0f, .tree = tree },
        { .id = u8"tools", .anchor = u8"tool", .width = 20.0f, .height = 20.0f, .tree = tree },
        { .id = u8"parent", .width = 20.0f, .height = 20.0f, .tree = tree },
        { .id = u8"docked", .anchor = u8"dock", .width = 20.0f, .height = 20.0f, .tree = tree },
    };
    CHECK(luil::input_popup_mask(frame, {}) == std::vector<bool> { true, true, true, true });
    CHECK(luil::input_popup_mask(frame, { .form_factor = luil::ui_form_factor::mobile }) == std::vector<bool> { true, false, true, false });
    frame.windows.front().height = 0.0f;
    CHECK(luil::input_popup_mask(frame, {}) == std::vector<bool> { true, false, true, true });

    frame.popups[2].system_anchor = luil::popup_system_anchor {};
    frame.popups[2].anchor = u8"ignored";
    luil::ui_platform supported {};
    supported.capabilities.system_item_popups = true;
    CHECK(luil::input_popup_mask(frame, supported) == std::vector<bool> { false, false, false, true });
    frame.tray.emplace();
    CHECK(luil::input_popup_mask(frame, supported) == std::vector<bool> { true, false, true, true });
    CHECK(luil::input_popup_mask(frame, {}) == std::vector<bool> { false, false, false, true });
}

TEST_CASE("Reparenting a popup recreates all of its owned descendants", "[host][popup]")
{
    std::vector<luil::popup_placement> before {
        { u8"parent", 0, 0, 100, 100 }, { u8"child", 100, 0, 100, 100, u8"parent" }
    };
    auto after { before };
    after[0].anchor = u8"other";
    const auto result { luil::reconcile_popups(before, after) };
    REQUIRE(result.destroy.size() == 2u);
    REQUIRE(result.create == std::vector<std::size_t> { 0, 1 });
    REQUIRE(result.move.empty());
}

TEST_CASE("A menu popup anchored below a field is placed after its size is measured", "[host][popup][field-popup]")
{
    luil::menu_config menu {};
    menu.items.push_back({ u8"open", u8"Open" });
    menu.items.push_back({ u8"copy", u8"Copy" });
    const float height { luil::menu_element::height_for(menu) };

    // 배율 2에서 논리 (100, 50) 80x28인 필드다. 창은 1600x1200이다.
    luil::field_popup_anchor anchor {};
    anchor.field = { 200.0f, 100.0f, 160.0f, 56.0f };
    anchor.limit = { 0.0f, 0.0f, 1600.0f, 1200.0f };
    const auto make = [&menu](const luil::field_popup_anchor& below) {
        luil::menu_popup_config config {};
        config.id = u8"below";
        config.scale = 2.0f;
        config.width = 120.0f;
        // 앵커가 있으면 이 자리는 쓰지 않는다.
        config.x = 999.0f;
        config.y = 999.0f;
        config.below = below;
        return luil::make_menu_popup(menu, std::move(config));
    };

    // 필드 아래에 간격 2를 두고 필드 왼쪽에 맞춘다. 좌표는 논리 픽셀이다.
    const luil::ui_popup under { make(anchor) };
    REQUIRE(under.x == 100.0f);
    REQUIRE(under.y == (100.0f + 56.0f + 4.0f) / 2.0f);
    REQUIRE(under.width == 120.0f);
    REQUIRE(under.height == height);

    // 아래가 모자라면 위로 뒤집는다. 크기를 잰 값(popup의 높이)으로 견주므로 앱이 높이를 되풀이하지 않는다.
    anchor.field.y = 1180.0f - 56.0f;
    const luil::ui_popup flipped { make(anchor) };
    REQUIRE(flipped.y == (anchor.field.y - 4.0f - height * 2.0f) / 2.0f);

    // 오른쪽 정렬은 popup의 오른쪽을 필드의 오른쪽에 맞춘다.
    anchor.field.y = 100.0f;
    anchor.alignment = luil::field_popup_alignment::end;
    const luil::ui_popup aligned { make(anchor) };
    REQUIRE(aligned.x == (200.0f + 160.0f) / 2.0f - 120.0f);
}

TEST_CASE("An anchored menu popup measures its own width before it aligns to the field end", "[host][popup][field-popup]")
{
    luil::menu_config menu {};
    menu.items.push_back({ u8"open", u8"Open" });
    luil::menu_popup_config config {};
    config.id = u8"below";
    config.measurer = [](const std::u8string_view text, const float size) { return static_cast<float>(text.size()) * size; };
    config.below = luil::field_popup_anchor {
        .field = { 300.0f, 20.0f, 100.0f, 28.0f },
        .limit = { 0.0f, 0.0f, 800.0f, 600.0f },
        .alignment = luil::field_popup_alignment::end,
    };
    const luil::ui_popup popup { luil::make_menu_popup(std::move(menu), std::move(config)) };
    // 폭은 잰 값이고, 그 폭으로 오른쪽 끝을 맞춘다.
    REQUIRE(popup.width > 0.0f);
    REQUIRE(popup.x == 400.0f - popup.width);
    REQUIRE(popup.y == 20.0f + 28.0f + 2.0f);
}

TEST_CASE("A menu popup without an anchor keeps the position it was given", "[host][popup][field-popup]")
{
    luil::menu_config menu {};
    menu.items.push_back({ u8"open", u8"Open" });
    luil::menu_popup_config config {};
    config.id = u8"plain";
    config.width = 120.0f;
    config.x = 33.0f;
    config.y = 44.0f;
    const luil::ui_popup popup { luil::make_menu_popup(std::move(menu), std::move(config)) };
    REQUIRE(popup.x == 33.0f);
    REQUIRE(popup.y == 44.0f);
}

TEST_CASE("A frame popup's shape follows the style unless the popup picks a corner", "[host][popup]")
{
    const luil::ui_frame frame {};
    luil::ui_popup popup {};
    // 모서리를 고르지 않았고 frame에 스타일이 없으면 내장 스타일의 모서리다.
    const luil::popup_corner builtin { luil::default_ui_style().popup.corner };
    REQUIRE(luil::resolve_popup_shape_for(frame, popup, true) == luil::resolve_popup_shape(builtin, true, true));

    popup.corner = luil::popup_corner::round;
    REQUIRE(luil::resolve_popup_shape_for(frame, popup, true).corner == luil::popup_corner::round);
    // 둥근 창을 못 쓰는 환경에서는 무엇을 골라도 직각이다.
    REQUIRE(luil::resolve_popup_shape_for(frame, popup, false).corner == luil::popup_corner::square);

    // 투명 popup은 tree의 픽셀 알파가 모양이라 그림자도 선도 없다.
    popup.transparent = true;
    const luil::popup_shape transparent { luil::resolve_popup_shape_for(frame, popup, true) };
    REQUIRE(transparent.drop_shadow == false);
    REQUIRE(transparent.line == false);
}

TEST_CASE("A popup that leaves the corner empty takes it from its own tree's style first", "[host][popup][tree-style]")
{
    const auto style_with = [](const luil::popup_corner corner) {
        auto style { std::make_shared<luil::ui_style>(luil::default_ui_style()) };
        style->popup.corner = corner;
        return std::shared_ptr<const luil::ui_style> { std::move(style) };
    };
    luil::ui_frame frame {};
    frame.style = style_with(luil::popup_corner::round);
    luil::ui_popup popup {};
    // 스타일을 싣지 않은 popup tree는 frame의 스타일이다.
    popup.tree = std::make_shared<const luil::ui_tree>(std::unique_ptr<luil::ui_element> {});
    REQUIRE(luil::resolve_popup_shape_for(frame, popup, true).corner == luil::popup_corner::round);

    popup.tree = std::make_shared<const luil::ui_tree>(std::unique_ptr<luil::ui_element> {}, style_with(luil::popup_corner::square));
    REQUIRE(luil::resolve_popup_shape_for(frame, popup, true).corner == luil::popup_corner::square);

    // popup이 고른 모서리는 어느 스타일보다 앞선다.
    popup.corner = luil::popup_corner::round_small;
    REQUIRE(luil::resolve_popup_shape_for(frame, popup, true).corner == luil::popup_corner::round_small);
}

TEST_CASE("A file dialog owned by a popup is owned by the root of its chain", "[host][popup][file_dialog]")
{
    const auto popup_of = [](const std::u8string& id, const std::u8string& anchor) {
        luil::ui_popup popup {};
        popup.id = id;
        popup.anchor = anchor;
        return popup;
    };
    const auto owned_by = [](const std::u8string& owner) {
        luil::file_dialog_request request {};
        request.id = 1;
        request.owner_surface = owner;
        return request;
    };

    luil::ui_frame frame {};
    // 요청이 없으면 주 창이다.
    REQUIRE(luil::file_dialog_owner_root(frame).empty());

    frame.file_dialog = owned_by(u8"window");
    REQUIRE(luil::file_dialog_owner_root(frame) == u8"window");

    // 여러 단계의 popup 사슬은 뿌리 창까지 오른다.
    frame.popups = { popup_of(u8"leaf", u8"child"), popup_of(u8"parent", u8"window"), popup_of(u8"child", u8"parent") };
    frame.file_dialog = owned_by(u8"leaf");
    REQUIRE(luil::file_dialog_owner_root(frame) == u8"window");
    frame.file_dialog = owned_by(u8"parent");
    REQUIRE(luil::file_dialog_owner_root(frame) == u8"window");

    // 고리는 popup 수만큼만 오르고 끝난다.
    frame.popups = { popup_of(u8"a", u8"b"), popup_of(u8"b", u8"a") };
    frame.file_dialog = owned_by(u8"a");
    const std::u8string looped { luil::file_dialog_owner_root(frame) };
    REQUIRE((looped == u8"a" || looped == u8"b"));
}

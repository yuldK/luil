#include "luil/app/frame_render.h"
#include "luil/text/fonts.h"
#include "luil/theme/ui_theme.h"
#include "luil/ui/draw_primitives.h"
#include "luil/ui/panel_element.h"
#include "luil/ui/ui_tree.h"

#include "ui/image_backing.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkRect.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// 창 없이 `ui_frame` 한 장을 그린다 (`render_frame`). 창의 `draw_frame`과 같은 경로다.
namespace {
    constexpr luil::ui_element_kind kind_box { luil::application_element_kind(0) };

    // 자식을 논리 자리에 그대로 놓는 판이다.
    class absolute_layer final : public luil::ui_element
    {
    public:
        using ui_element::ui_element;

        void place(std::unique_ptr<ui_element> child, const luil::rect_f& logical)
        {
            places_.push_back(logical);
            placed_.push_back(child.get());
            add_child(std::move(child));
        }

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
            const float scale { context.scale };
            for (std::size_t index { 0 }; index < places_.size(); ++index)
            {
                const luil::rect_f& place { places_[index] };
                placed_[index]->arrange(context.for_child({ context.slot.x + place.x * scale, context.slot.y + place.y * scale, place.width * scale, place.height * scale }));
            }
        }

        void draw(luil::draw_context& context, const luil::interaction_snapshot& interaction) const override
        {
            draw_children(context, interaction);
        }

    private:
        std::vector<luil::rect_f> places_ {};
        std::vector<ui_element*> placed_ {};
    };

    constexpr luil::ui_color red { luil::make_ui_color(200, 30, 30) };
    constexpr luil::ui_color green { luil::make_ui_color(30, 160, 60) };
    constexpr luil::ui_color blue { luil::make_ui_color(40, 60, 210) };

    [[nodiscard]] std::unique_ptr<luil::panel_element> make_fill(const std::u8string& name, const luil::ui_color color)
    {
        luil::panel_config config {};
        config.background = [color](const luil::ui_color_palette&) { return color; };
        return std::make_unique<luil::panel_element>(luil::ui_element_id { kind_box, name }, std::move(config));
    }

    // 그림의 시각(`render_options::now`)이 이 시각을 지났는지가 `clock_probe`의 색을 가른다.
    constexpr std::chrono::steady_clock::time_point turn { std::chrono::seconds { 1 } };

    // 받은 시각과 hover를 색으로 답하는 상자다. `turn` 전이면 빨강, 지났으면 초록이고 hover면 파랑이다.
    //  - 내장 element의 시각 의존(tooltip 지연·caret·spinner)은 글꼴이나 글리프가 있어야 보인다. 색 하나로 답하는
    //    상자라야 넘긴 시각과 상호작용이 그리기까지 닿았는지를 픽셀 하나로 읽는다.
    class clock_probe final : public luil::ui_element
    {
    public:
        using ui_element::ui_element;

        void arrange(const luil::arrange_context& context) override
        {
            set_bounds(context.slot);
        }

        void draw(luil::draw_context& context, const luil::interaction_snapshot& interaction) const override
        {
            luil::ui_color color { context.now < turn ? red : green };
            if (interaction.hovered == id())
                color = blue;
            const luil::rect_f box { bounds() };
            context.canvas.drawRect(SkRect::MakeXYWH(box.x, box.y, box.width, box.height), luil::solid_paint(color));
        }
    };

    [[nodiscard]] int physical(const float logical, const float scale)
    {
        return static_cast<int>(std::lround(logical * scale));
    }

    // 200×120 논리 창. (10, 10)에서 50×30의 빨간 상자.
    [[nodiscard]] std::shared_ptr<const luil::ui_tree> main_tree(const float scale)
    {
        auto root { std::make_unique<absolute_layer>(luil::ui_element_id { luil::ui_element_kind::root }) };
        root->place(make_fill(u8"box", red), { 10.0f, 10.0f, 50.0f, 30.0f });
        return std::make_shared<const luil::ui_tree>(
            luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, float(physical(200.0f, scale)), float(physical(120.0f, scale)) }, scale));
    }

    [[nodiscard]] luil::ui_popup make_popup(std::u8string id, std::u8string anchor, const luil::rect_f& logical, const luil::ui_color color, const float scale)
    {
        luil::ui_popup popup {};
        popup.id = std::move(id);
        popup.anchor = std::move(anchor);
        popup.x = logical.x;
        popup.y = logical.y;
        popup.width = logical.width;
        popup.height = logical.height;
        popup.tree = std::make_shared<const luil::ui_tree>(
            luil::make_arranged_tree(make_fill(popup.id, color), { 0.0f, 0.0f, float(physical(logical.width, scale)), float(physical(logical.height, scale)) }, scale));
        return popup;
    }

    [[nodiscard]] luil::render_options options_for(const float scale)
    {
        luil::render_options options {};
        options.width = physical(200.0f, scale);
        options.height = physical(120.0f, scale);
        options.scale = scale;
        return options;
    }

    // 그림의 물리 픽셀 하나다 (`ui_color`와 같은 ARGB).
    [[nodiscard]] luil::ui_color pixel(const luil::ui_image& image, const int x, const int y)
    {
        std::uint8_t rgba[4] {};
        const SkImageInfo info { SkImageInfo::Make(1, 1, kRGBA_8888_SkColorType, kUnpremul_SkAlphaType) };
        REQUIRE(image.backing()->image->readPixels(info, rgba, 4, x, y));
        return luil::make_ui_color(rgba[0], rgba[1], rgba[2], rgba[3]);
    }

    // 그림 전체의 RGBA 바이트다.
    [[nodiscard]] std::vector<std::uint8_t> bytes_of(const luil::ui_image& image)
    {
        const std::size_t row_bytes { static_cast<std::size_t>(image.width()) * 4u };
        std::vector<std::uint8_t> bytes(row_bytes * static_cast<std::size_t>(image.height()));
        const SkImageInfo info { SkImageInfo::Make(image.width(), image.height(), kRGBA_8888_SkColorType, kUnpremul_SkAlphaType) };
        REQUIRE(image.backing()->image->readPixels(info, bytes.data(), row_bytes, 0, 0));
        return bytes;
    }

    // 두 그림이 크기와 픽셀까지 같은가다. 다르면 바이트 전체를 찍지 않도록 참·거짓만 답한다.
    [[nodiscard]] bool same_image(const luil::ui_image& first, const luil::ui_image& second)
    {
        return first.width() == second.width() && first.height() == second.height() && bytes_of(first) == bytes_of(second);
    }
}

TEST_CASE("Render frame draws the main tree at every scale", "[app][render-frame]")
{
    for (const float scale : { 1.0f, 1.5f, 2.0f })
    {
        INFO("scale " << scale);
        luil::ui_frame frame {};
        frame.tree = main_tree(scale);
        const luil::ui_image image { luil::render_frame(frame, options_for(scale)) };
        REQUIRE(image.valid());
        REQUIRE(image.width() == physical(200.0f, scale));
        REQUIRE(image.height() == physical(120.0f, scale));
        const luil::ui_color_palette dark { luil::color_palette_for(luil::color_theme::dark) };
        // 상자 안은 빨강, 밖은 창 바탕이다. 그림은 불투명이다.
        REQUIRE(pixel(image, physical(35.0f, scale), physical(25.0f, scale)) == red);
        REQUIRE(pixel(image, physical(100.0f, scale), physical(100.0f, scale)) == (dark.window_background | 0xff000000U));
        REQUIRE(pixel(image, physical(10.0f, scale) - 1, physical(25.0f, scale)) == (dark.window_background | 0xff000000U));
    }
}

TEST_CASE("Render frame follows the theme and the frame appearance", "[app][render-frame]")
{
    const luil::ui_color_palette light { luil::color_palette_for(luil::color_theme::light) };
    luil::ui_frame frame {};
    frame.tree = main_tree(1.0f);

    luil::render_options options { options_for(1.0f) };
    options.theme = luil::color_theme::light;
    REQUIRE(pixel(luil::render_frame(frame, options), 150, 100) == (light.window_background | 0xff000000U));

    // 비우면 frame의 설정을 푼다.
    frame.appearance.theme = luil::theme_preference::light;
    REQUIRE(pixel(luil::render_frame(frame, options_for(1.0f)), 150, 100) == (light.window_background | 0xff000000U));
}

TEST_CASE("Render frame composites popups over the main tree", "[app][render-frame]")
{
    for (const float scale : { 1.0f, 1.5f, 2.0f })
    {
        INFO("scale " << scale);
        luil::ui_frame frame {};
        frame.tree = main_tree(scale);
        // 메뉴는 (100, 20)에서 40×30, 그 하위 메뉴는 메뉴 기준 (30, 10)에서 20×20 → 창 기준 (130, 30).
        // 하위가 목록에서 먼저 와도 부모 먼저 놓는다. 오른쪽 끝을 넘는 popup은 그림 안으로 민다.
        frame.popups.push_back(make_popup(u8"sub", u8"menu", { 30.0f, 10.0f, 20.0f, 20.0f }, blue, scale));
        frame.popups.push_back(make_popup(u8"menu", {}, { 100.0f, 20.0f, 40.0f, 30.0f }, green, scale));
        frame.popups.push_back(make_popup(u8"edge", {}, { 190.0f, 80.0f, 40.0f, 30.0f }, blue, scale));
        // 보조 창에 붙은 popup은 이 그림에 없다.
        frame.popups.push_back(make_popup(u8"elsewhere", u8"inspector-window", { 0.0f, 0.0f, 200.0f, 120.0f }, red, scale));

        const luil::ui_image image { luil::render_frame(frame, options_for(scale)) };
        REQUIRE(pixel(image, physical(110.0f, scale), physical(35.0f, scale)) == green);
        REQUIRE(pixel(image, physical(140.0f, scale), physical(40.0f, scale)) == blue);
        // 미는 자리: 오른쪽 변이 그림 끝에 닿는다.
        REQUIRE(pixel(image, physical(200.0f, scale) - physical(20.0f, scale), physical(95.0f, scale)) == blue);
        REQUIRE(pixel(image, physical(200.0f, scale) - physical(40.0f, scale) - physical(6.0f, scale), physical(95.0f, scale)) != blue);
        // 주 tree는 그대로다.
        REQUIRE(pixel(image, physical(35.0f, scale), physical(25.0f, scale)) == red);

        // popup을 끄면 주 tree만이다.
        luil::render_options options { options_for(scale) };
        options.popups = false;
        REQUIRE(pixel(luil::render_frame(frame, options), physical(110.0f, scale), physical(35.0f, scale)) != green);
    }
}

TEST_CASE("Render frame is a function of its inputs", "[app][render-frame]")
{
    constexpr float scale { 1.5f };
    // 주 상자 아래 (20, 70)에서 40×30에 시각과 hover를 색으로 답하는 상자를 둔다. popup과 그 그림자에서 떨어진 자리다.
    const luil::ui_element_id probe_id { kind_box, u8"probe" };
    auto root { std::make_unique<absolute_layer>(luil::ui_element_id { luil::ui_element_kind::root }) };
    root->place(make_fill(u8"box", red), { 10.0f, 10.0f, 50.0f, 30.0f });
    root->place(std::make_unique<clock_probe>(probe_id), { 20.0f, 70.0f, 40.0f, 30.0f });
    luil::ui_frame frame {};
    frame.tree = std::make_shared<const luil::ui_tree>(
        luil::make_arranged_tree(std::move(root), { 0.0f, 0.0f, float(physical(200.0f, scale)), float(physical(120.0f, scale)) }, scale));
    frame.popups.push_back(make_popup(u8"menu", {}, { 100.0f, 20.0f, 40.0f, 30.0f }, green, scale));
    const int probe_x { physical(40.0f, scale) };
    const int probe_y { physical(85.0f, scale) };

    // 같은 입력이면 픽셀까지 같은 그림이다. 시각의 기본값은 시계의 원점이라 `turn` 전이다.
    const luil::render_options base { options_for(scale) };
    const luil::ui_image first { luil::render_frame(frame, base) };
    REQUIRE(pixel(first, probe_x, probe_y) == red);
    REQUIRE(same_image(luil::render_frame(frame, base), first));

    // 시각을 바꾸면 시각을 읽는 자리가 달라진다. 실제 시계가 아니라 넘긴 시각으로 그린다.
    luil::render_options later { base };
    later.now = turn + std::chrono::seconds { 1 };
    const luil::ui_image after { luil::render_frame(frame, later) };
    REQUIRE(pixel(after, probe_x, probe_y) == green);
    REQUIRE_FALSE(same_image(after, first));
    // 같은 시각이면 다시 그려도 같은 그림이고, 시각을 읽지 않는 자리는 그대로다.
    REQUIRE(same_image(luil::render_frame(frame, later), after));
    REQUIRE(pixel(after, physical(35.0f, scale), physical(25.0f, scale)) == red);
    REQUIRE(pixel(after, physical(110.0f, scale), physical(35.0f, scale)) == green);

    // 상호작용 상태도 입력이다. 주 표면의 hover는 그 element에 닿는다.
    luil::render_options hovering { base };
    hovering.interaction.hovered = probe_id;
    REQUIRE(pixel(luil::render_frame(frame, hovering), probe_x, probe_y) == blue);
    // 다른 표면에서 난 hover는 주 tree에 닿지 않는다 — 처음 그림과 같다.
    hovering.interaction.hovered_surface = u8"menu";
    REQUIRE(same_image(luil::render_frame(frame, hovering), first));

    // 다른 입력으로 그린 뒤에도 처음 입력은 처음 그림이다. 호출 사이에 남는 상태가 없다.
    REQUIRE(same_image(luil::render_frame(frame, base), first));
    // 크기가 없으면 빈 그림이다.
    REQUIRE(luil::render_frame(frame, luil::render_options {}).valid() == false);
}

TEST_CASE("Render frame draws popups at scale one when the scale is not positive", "[app][render-frame]")
{
    // tree와 popup은 배율 1로 배치한다. 선택의 배율만 0 이하다.
    luil::ui_frame frame {};
    frame.tree = main_tree(1.0f);
    frame.popups.push_back(make_popup(u8"menu", {}, { 100.0f, 20.0f, 40.0f, 30.0f }, green, 1.0f));
    const luil::ui_image expected { luil::render_frame(frame, options_for(1.0f)) };
    REQUIRE(pixel(expected, 110, 35) == green);

    for (const float scale : { 0.0f, -2.0f })
    {
        INFO("scale " << scale);
        luil::render_options options { options_for(1.0f) };
        options.scale = scale;
        const luil::ui_image image { luil::render_frame(frame, options) };
        REQUIRE(image.valid());
        // 주 tree가 배율 1로 그려지듯 popup도 배율 1의 자리와 크기다. 배율을 그대로 곱하면 크기가 0 이하라 사라진다.
        REQUIRE(pixel(image, 35, 25) == red);
        REQUIRE(pixel(image, 110, 35) == green);
        REQUIRE(pixel(image, 135, 45) == green);
        REQUIRE(pixel(image, 95, 35) != green);
        REQUIRE(same_image(image, expected));
    }
}

TEST_CASE("Scoped registry font fallback installs and restores", "[text][font-fallback-scope]")
{
    const luil::font_fallback* const before { luil::installed_font_fallback() };
    {
        const luil::scoped_registry_font_fallback outer {};
        REQUIRE(luil::installed_font_fallback() == &luil::scoped_registry_font_fallback::resolver());
        {
            const luil::scoped_registry_font_fallback inner {};
            REQUIRE(luil::installed_font_fallback() == &luil::scoped_registry_font_fallback::resolver());
        }
        REQUIRE(luil::installed_font_fallback() == &luil::scoped_registry_font_fallback::resolver());
    }
    REQUIRE(luil::installed_font_fallback() == before);
}

TEST_CASE("Scoped registry font fallback leaves a resolver installed during its life", "[text][font-fallback-scope]")
{
    // 창이 제 해석기를 세우는 것을 흉내 낸다. 아무 글자도 찾지 못하는 해석기다.
    struct window_resolver final : luil::font_fallback
    {
        [[nodiscard]] sk_sp<SkTypeface> for_codepoint(char32_t) const override
        {
            return nullptr;
        }
    };

    const luil::font_fallback* const before { luil::installed_font_fallback() };
    const window_resolver window {};
    {
        const luil::scoped_registry_font_fallback scope {};
        luil::set_font_fallback(&window);
    }
    // 범위가 사라질 때 앞의 것으로 덮으면 산 창의 글자 대체가 꺼진다.
    REQUIRE(luil::installed_font_fallback() == &window);
    luil::set_font_fallback(before);
}
